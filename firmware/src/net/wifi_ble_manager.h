#pragma once
#include <stdint.h>

enum class RadioState : uint8_t {
    RadioSleep = 0,  // Wi-Fi OFF + BLE OFF (zero radio drain when napping/idle)
    BleOffline,      // Wi-Fi OFF + BLE slow-adv/connected (~5-25 mA, zero router needed!)
    WifiNormal,      // Wi-Fi STA + mDNS + BLE (pauses BLE adv during FPV)
    Provisioning     // WPA2-PSK SoftAP + BLE pairing (triggered by 3-5s roof touch)
};

namespace WifiBleManager {

// Starts Core 0 Radio Manager (tries 3 NVS Wi-Fi slots -> falls back to BLE_OFFLINE;
// initializes NimBLE v2.1.2 with LESC 6-digit Passkey + 2-phone bonding).
bool start();

void enterPairingMode(uint32_t duration_ms = 180000u);
void setDirectAp(bool enable);
void requestWifiReconnect();
void notifyFpvStreaming(bool streaming);
void clearAllBonds();

RadioState getState();
bool       isWifiConnected();
bool       isBleConnected();
bool       isDirectApActive();

}  // namespace WifiBleManager
