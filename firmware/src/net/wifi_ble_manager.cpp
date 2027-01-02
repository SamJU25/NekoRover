#include "net/wifi_ble_manager.h"
#include "config/nvs_store.h"
#include "core/shared_state.h"
#include "net/protocol.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <NimBLEDevice.h>
#include <WiFi.h>
#include <atomic>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

// Custom 128-bit NekoRover BLE GATT Service & Characteristics (Flutter flutter_blue_plus ready!)
constexpr const char* kBleSvcUuid   = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
constexpr const char* kBleCmdRxUuid = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";  // Write Without Response (20 Hz move)
constexpr const char* kBleSysRxUuid = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";  // Write (offloaded config/Wi-Fi/selftest)
constexpr const char* kBleTelTxUuid = "6e400004-b5a3-f393-e0a9-e50e24dcca9e";  // Notify (5 Hz telemetry + acks)

struct BleSysCmdMsg {
    uint16_t len;
    char     data[245];  // Fits full 244 B ATT payload on MTU 247 + NUL
};

NimBLEServer*         g_ble_server = nullptr;
NimBLECharacteristic* g_tel_char   = nullptr;
QueueHandle_t         g_ble_sys_q  = nullptr;
QueueHandle_t         g_ble_tx_q   = nullptr;  // Single-writer notify queue (only RadioMgr calls setValue/notify!)
std::atomic<uint8_t>  g_radio_state{static_cast<uint8_t>(RadioState::BleOffline)};
std::atomic<bool>     g_ble_ready{false};
std::atomic<bool>     g_ble_connected{false};
std::atomic<bool>     g_ble_authed{false};
std::atomic<bool>     g_fpv_active{false};
std::atomic<bool>     g_req_reconnect{false};
std::atomic<bool>     g_req_pairing{false};
std::atomic<bool>     g_req_direct_ap{false};
std::atomic<bool>     g_direct_ap_active{false};
std::atomic<uint32_t> g_pairing_until_ms{0};

class NekoBleServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* /*pServer*/, NimBLEConnInfo& connInfo) override {
        g_ble_connected.store(true);
        g_ble_authed.store(connInfo.isAuthenticated());
        Serial.println("[BLE] Phone connected.");
    }
    void onDisconnect(NimBLEServer* /*pServer*/, NimBLEConnInfo& /*connInfo*/, int /*reason*/) override {
        g_ble_connected.store(false);
        g_ble_authed.store(false);
        Serial.println("[BLE] Phone disconnected.");
        if (!g_fpv_active.load()) {
            NimBLEDevice::startAdvertising();
        }
    }
    void onAuthenticationComplete(NimBLEConnInfo& connInfo) override {
        const bool ok = connInfo.isAuthenticated();
        g_ble_authed.store(ok);
        Serial.printf("[BLE] Auth complete: %s\n", ok ? "MITM_OK" : "FAILED");
    }
    uint32_t onPassKeyDisplay() override {
        const NekoConfig cfg = g_state.config.read();
        return static_cast<uint32_t>(strtoul(cfg.setup_pin_plain, nullptr, 10));
    }
};

// Fast-path callback for CMD_RX (20 Hz joystick move/stop inline; heavy NVS/camera cmds offloaded to RadioMgr!)
class NekoBleCmdCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo) override {
        if (!connInfo.isAuthenticated()) return;
        const std::string val = pChar->getValue();
        if (val.empty() || val.size() > 244) return;
        const bool fast_path = (val.find("\"move\"") != std::string::npos) ||
                               (val.find("\"stop\"") != std::string::npos);
        if (!fast_path && g_ble_sys_q) {
            BleSysCmdMsg msg{};
            msg.len = static_cast<uint16_t>(val.size());
            memcpy(msg.data, val.data(), msg.len);
            msg.data[msg.len] = '\0';
            xQueueSend(g_ble_sys_q, &msg, 0);
            return;
        }
        char         reply[240]{};
        const size_t rlen = Protocol::handleCommand(val.data(), val.size(), reply, sizeof(reply));
        if (rlen > 0 && rlen <= 240 && g_ble_tx_q && g_ble_authed.load()) {
            // Queue reply for RadioMgr task so setValue/notify is strictly single-threaded
            BleSysCmdMsg tx{};
            tx.len = static_cast<uint16_t>(rlen);
            memcpy(tx.data, reply, rlen);
            tx.data[rlen] = '\0';
            xQueueSend(g_ble_tx_q, &tx, 0);
        }
    }
};

// Offloaded callback for SYS_RX (NVS/Wi-Fi/Camera/Selftest run on RadioMgr task, never blocking NimBLE host!)
class NekoBleSysCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* pChar, NimBLEConnInfo& connInfo) override {
        if (!connInfo.isAuthenticated() || !g_ble_sys_q) return;
        const std::string val = pChar->getValue();
        if (val.empty() || val.size() > 244) return;
        BleSysCmdMsg msg{};
        msg.len = static_cast<uint16_t>(val.size());
        memcpy(msg.data, val.data(), msg.len);
        msg.data[msg.len] = '\0';
        xQueueSend(g_ble_sys_q, &msg, 0);
    }
};

NekoBleServerCallbacks g_server_cb;
NekoBleCmdCallbacks    g_cmd_cb;
NekoBleSysCallbacks    g_sys_cb;

void initNimBle() {
    g_ble_sys_q = xQueueCreate(4, sizeof(BleSysCmdMsg));
    g_ble_tx_q  = xQueueCreate(6, sizeof(BleSysCmdMsg));

    const NekoConfig cfg = g_state.config.read();
    NimBLEDevice::init("NekoRover");
    NimBLEDevice::setMTU(247);  // Single-packet JSON telemetry notify
    NimBLEDevice::setPower(3);  // +3 dBm (NimBLE-Arduino v2.x takes dBm integer)

    // LE Secure Connections + MITM 6-digit Passkey + NVS Bonding (max 2 trusted phones)
    NimBLEDevice::setSecurityAuth(true, true, true);  // bond=true, mitm=true, sc=true
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
    NimBLEDevice::setSecurityPasskey(static_cast<uint32_t>(strtoul(cfg.setup_pin_plain, nullptr, 10)));

    g_ble_server = NimBLEDevice::createServer();
    g_ble_server->setCallbacks(&g_server_cb);

    NimBLEService* svc = g_ble_server->createService(kBleSvcUuid);
    NimBLECharacteristic* cmd_rx = svc->createCharacteristic(
        kBleCmdRxUuid, NIMBLE_PROPERTY::WRITE_NR | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN);
    NimBLECharacteristic* sys_rx = svc->createCharacteristic(
        kBleSysRxUuid, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN);
    g_tel_char = svc->createCharacteristic(
        kBleTelTxUuid, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN);

    cmd_rx->setCallbacks(&g_cmd_cb);
    sys_rx->setCallbacks(&g_sys_cb);
    g_ble_server->start();

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(kBleSvcUuid);
    // Low-power 500 ms slow advertising (~5-10 mA!)
    adv->setMinInterval(800);   // 800 * 0.625 ms = 500 ms
    adv->setMaxInterval(960);   // 600 ms
    adv->start();
    g_ble_ready.store(true);
}

bool tryConnectSavedWifi(const NekoConfig& cfg) {
    for (int i = 0; i < 3; ++i) {
        if (cfg.wifi_slots[i].ssid[0] == '\0') continue;
        Serial.printf("[WIFI] Trying slot %d: %s\n", i, cfg.wifi_slots[i].ssid);
        WiFi.mode(WIFI_STA);
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);  // Mandatory for ESP-IDF Wi-Fi/BLE SW Coex!
        WiFi.begin(cfg.wifi_slots[i].ssid, cfg.wifi_slots[i].pass);

        const uint32_t start = millis();
        while (WiFi.status() != WL_CONNECTED && (millis() - start) < 6000u) {
            vTaskDelay(pdMS_TO_TICKS(150));
        }
        if (WiFi.status() == WL_CONNECTED) {
            Serial.printf("[WIFI] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
            MDNS.end();
            MDNS.begin("nekorover");
            return true;
        }
    }
    return false;
}

void startWpa2SoftAp(const NekoConfig& cfg) {
    char ap_pass[16];
    snprintf(ap_pass, sizeof(ap_pass), "NR%s", cfg.setup_pin_plain);  // 8-char WPA2-PSK per-device passphrase
    WiFi.mode(WIFI_AP);
    WiFi.softAP("NekoRover-Setup", ap_pass);
    Serial.printf("[WIFI] Provisioning WPA2 SoftAP 'NekoRover-Setup' started (IP: %s)\n",
                  WiFi.softAPIP().toString().c_str());
}

void radioManagerTask(void* /*param*/) {
    initNimBle();

    // 1. Try saved Wi-Fi slots at boot; if none available, turn Wi-Fi completely OFF -> BLE_OFFLINE!
    const NekoConfig cfg = g_state.config.read();
    if (tryConnectSavedWifi(cfg)) {
        g_radio_state.store(static_cast<uint8_t>(RadioState::WifiNormal));
    } else {
        WiFi.disconnect(true);
        WiFi.mode(WIFI_OFF);  // Saves ~100 mA when away from router!
        g_radio_state.store(static_cast<uint8_t>(RadioState::BleOffline));
        Serial.println("[RADIO] No saved Wi-Fi -> Wi-Fi OFF, BLE_OFFLINE active.");
    }

    uint32_t last_tel_ms        = 0;
    uint32_t wifi_lost_since_ms = 0;

    while (true) {
        const uint32_t now_ms = millis();

        // Monitor Wi-Fi link in WifiNormal: if router drops for > 15 s, retry saved slots or fall back to BLE_OFFLINE!
        if (static_cast<RadioState>(g_radio_state.load()) == RadioState::WifiNormal) {
            if (WiFi.status() == WL_CONNECTED) {
                wifi_lost_since_ms = 0u;
            } else {
                if (wifi_lost_since_ms == 0u) wifi_lost_since_ms = now_ms;
                if ((now_ms - wifi_lost_since_ms) >= 15000u) {
                    wifi_lost_since_ms = 0u;
                    Serial.println("[WIFI] Link lost >15 s -> retrying saved slots or falling back to BLE_OFFLINE.");
                    if (!tryConnectSavedWifi(g_state.config.read())) {
                        WiFi.disconnect(true);
                        WiFi.mode(WIFI_OFF);
                        g_radio_state.store(static_cast<uint8_t>(RadioState::BleOffline));
                        Serial.println("[RADIO] Wi-Fi OFF, BLE_OFFLINE active.");
                    }
                }
            }
        } else {
            wifi_lost_since_ms = 0u;
        }

        // Drain offloaded BLE SYS_RX commands safely on RadioMgr task
        BleSysCmdMsg smsg{};
        while (g_ble_sys_q && xQueueReceive(g_ble_sys_q, &smsg, 0) == pdTRUE) {
            char         reply[240]{};
            const size_t rlen = Protocol::handleCommand(smsg.data, smsg.len, reply, sizeof(reply));
            if (rlen > 0 && g_tel_char && g_ble_authed.load()) {
                g_tel_char->setValue(reinterpret_cast<const uint8_t*>(reply), rlen);
                g_tel_char->notify();
            }
        }

        // Drain queued fast-path CMD_RX replies exclusively on RadioMgr (eliminates NimBLE race!)
        BleSysCmdMsg tmsg{};
        while (g_ble_tx_q && xQueueReceive(g_ble_tx_q, &tmsg, 0) == pdTRUE) {
            if (tmsg.len > 0 && g_tel_char && g_ble_authed.load()) {
                g_tel_char->setValue(reinterpret_cast<const uint8_t*>(tmsg.data), tmsg.len);
                g_tel_char->notify();
            }
        }

        if (g_req_pairing.exchange(false)) {
            const NekoConfig fresh = g_state.config.read();
            NimBLEDevice::setSecurityPasskey(static_cast<uint32_t>(strtoul(fresh.setup_pin_plain, nullptr, 10)));
            startWpa2SoftAp(fresh);
            g_direct_ap_active.store(true);
            if (!g_ble_connected.load()) NimBLEDevice::startAdvertising();
            g_radio_state.store(static_cast<uint8_t>(RadioState::Provisioning));
        }

        if (g_req_direct_ap.exchange(false)) {
            const NekoConfig fresh = g_state.config.read();
            g_pairing_until_ms.store(0u);  // Stay active until user disables Direct Wi-Fi
            startWpa2SoftAp(fresh);
            g_direct_ap_active.store(true);
            g_radio_state.store(static_cast<uint8_t>(RadioState::Provisioning));
        }

        if (g_req_reconnect.exchange(false)) {
            g_direct_ap_active.store(false);
            const NekoConfig fresh = g_state.config.read();
            if (tryConnectSavedWifi(fresh)) {
                g_radio_state.store(static_cast<uint8_t>(RadioState::WifiNormal));
            } else {
                WiFi.mode(WIFI_OFF);
                g_radio_state.store(static_cast<uint8_t>(RadioState::BleOffline));
            }
        }

        // Exit Provisioning SoftAP automatically after timeout
        const uint32_t pair_end = g_pairing_until_ms.load();
        if (pair_end != 0u && static_cast<int32_t>(now_ms - pair_end) >= 0) {
            g_pairing_until_ms.store(0u);
            if (static_cast<RadioState>(g_radio_state.load()) == RadioState::Provisioning) {
                g_req_reconnect.store(true);
            }
        }

        // Push 5 Hz compact telemetry over BLE GATT Notify ONLY after MITM authentication!
        if (g_ble_authed.load() && g_tel_char && (now_ms - last_tel_ms >= 200u)) {
            last_tel_ms = now_ms;
            char         buf[244]{};
            const size_t n = Protocol::buildTelemetryJson(buf, sizeof(buf));
            if (n > 0) {
                g_tel_char->setValue(reinterpret_cast<const uint8_t*>(buf), n);
                g_tel_char->notify();
            }
        }

        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

}  // namespace

namespace WifiBleManager {

bool start() {
    const BaseType_t ok = xTaskCreatePinnedToCore(
        radioManagerTask, "RadioMgr", 6144, nullptr, 3, nullptr, 0);
    return ok == pdPASS;
}

void enterPairingMode(uint32_t duration_ms) {
    g_pairing_until_ms.store(millis() + duration_ms);
    g_req_pairing.store(true);
}

void setDirectAp(bool enable) {
    if (enable) {
        g_req_direct_ap.store(true);
    } else {
        g_pairing_until_ms.store(0u);
        g_direct_ap_active.store(false);
        g_req_reconnect.store(true);
    }
}

void requestWifiReconnect() {
    g_req_reconnect.store(true);
}

void notifyFpvStreaming(bool streaming) {
    g_fpv_active.store(streaming);
    if (!g_ble_ready.load()) return;
    if (streaming) {
        if (!g_ble_connected.load()) {
            NimBLEDevice::stopAdvertising();  // Eliminate 2.4 GHz airtime contention during MJPEG FPV
        }
    } else {
        if (!g_ble_connected.load()) {
            NimBLEDevice::startAdvertising();
        }
    }
}

void clearAllBonds() {
    if (g_ble_ready.load()) {
        NimBLEDevice::deleteAllBonds();
    }
}

RadioState getState() {
    return static_cast<RadioState>(g_radio_state.load());
}

bool isWifiConnected() {
    return WiFi.status() == WL_CONNECTED;
}

bool isBleConnected() {
    return g_ble_connected.load();
}

bool isDirectApActive() {
    return g_direct_ap_active.load();
}

}  // namespace WifiBleManager
