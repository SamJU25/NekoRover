#include "net/web_server.h"
#include "behavior/behavior_brain.h"
#include "core/shared_state.h"
#include "drivers/audio_full_duplex.h"
#include "drivers/camera_ov2640.h"
#include "net/auth_session.h"
#include "net/ota_manager.h"
#include "net/protocol.h"
#include "net/wifi_ble_manager.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <esp_http_server.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

struct WsAsyncMsg {
    int    fd;
    size_t len;
    char   payload[256];
};

httpd_handle_t    g_srv_ctrl   = nullptr;  // Port 80: Control / WS / Login / Rescue UI
httpd_handle_t    g_srv_stream = nullptr;  // Port 81: Dedicated MJPEG FPV Stream
httpd_handle_t    g_srv_audio  = nullptr;  // Port 82: Dedicated Media & OTA Server (/api/tts, /api/mic, /api/ota)
std::atomic<bool> g_fpv_live{false};
std::atomic<bool> g_tts_busy{false};
std::atomic<bool> g_mic_busy{false};
std::atomic<int>  g_ws_fd{-1};
std::atomic<int>  g_audio_ws_fd{-1};

void noopFreeCtx(void* /*ctx*/) {}

void onHttpdClose(httpd_handle_t /*hd*/, int sockfd) {
    int expected = sockfd;
    g_ws_fd.compare_exchange_strong(expected, -1);
}

void onAudioHttpdClose(httpd_handle_t /*hd*/, int sockfd) {
    int expected = sockfd;
    g_audio_ws_fd.compare_exchange_strong(expected, -1);
}

// Runs safely on the Port 80 httpd task thread via httpd_queue_work()
void wsAsyncSendCb(void* arg) {
    WsAsyncMsg* msg = static_cast<WsAsyncMsg*>(arg);
    if (!msg) return;
    if (g_srv_ctrl && msg->fd >= 0 &&
        httpd_ws_get_fd_info(g_srv_ctrl, msg->fd) == HTTPD_WS_CLIENT_WEBSOCKET) {
        httpd_ws_frame_t out{};
        out.type    = HTTPD_WS_TYPE_TEXT;
        out.payload = reinterpret_cast<uint8_t*>(msg->payload);
        out.len     = msg->len;
        if (httpd_ws_send_frame_async(g_srv_ctrl, msg->fd, &out) != ESP_OK) {
            int expected = msg->fd;
            g_ws_fd.compare_exchange_strong(expected, -1);
        }
    } else {
        int expected = msg->fd;
        g_ws_fd.compare_exchange_strong(expected, -1);
    }
    free(msg);
}

// Minimal built-in Rescue / Wi-Fi Setup / OTA page (< 3 KB, zero LittleFS dependency!)
const char kRescueHtml[] = R"rawliteral(<!DOCTYPE html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>NekoRover Setup</title>
<style>
body{font-family:system-ui,sans-serif;background:#111418;color:#eef2f6;margin:0;padding:20px;max-width:460px;margin:auto}
h2{margin:0 0 6px;color:#00e5ff}p{color:#9aa4b2;font-size:13px;margin:0 0 18px}
.card{background:#1a1f26;border:1px solid #2b323d;border-radius:10px;padding:16px;margin-bottom:14px}
input,button{width:100%;box-sizing:border-box;padding:10px;margin:6px 0;border-radius:7px;border:1px solid #303846;background:#111418;color:#fff;font-size:14px}
button{background:#00e5ff;color:#081014;font-weight:700;border:none;cursor:pointer}
#st{font-size:12px;color:#7ee8fa;margin-top:8px}
</style></head><body>
<h2>NekoRover</h2><p>Setup, Wi-Fi Provisioning &amp; OTA Rescue (Use Flutter App for full control)</p>
<div class="card"><b>1. Login with 6-digit PIN</b>
<input id="pin" placeholder="6-digit PIN from NekoRover screen" maxlength="6">
<button onclick="login()">Unlock</button></div>
<div class="card"><b>2. Save Wi-Fi Network</b>
<input id="ssid" placeholder="Wi-Fi SSID"><input id="pass" type="password" placeholder="Wi-Fi Password">
<button onclick="saveWifi()">Save &amp; Connect</button></div>
<div class="card"><b>3. Firmware OTA (.bin)</b>
<input id="fw" type="file" accept=".bin"><button onclick="uploadOta()">Upload OTA (Tap Roof)</button></div>
<div id="st"></div>
<script>
let tok='';
async function login(){
 const r=await fetch('/api/login',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({pin:pin.value})});
 const j=await r.json(); if(j.ok){tok=j.token; st.textContent='Unlocked!';} else st.textContent='Login failed';
}
async function saveWifi(){
 const ws=new WebSocket(`ws://${location.host}/ws?token=${tok}`);
 ws.onopen=()=>{ws.send(JSON.stringify({v:1,id:1,t:'wifi.set',p:{ssid:ssid.value,pass:pass.value,slot:0}})); st.textContent='Wi-Fi saved, connecting...'; setTimeout(()=>ws.close(),500);};
 ws.onmessage=()=>{ws.close();};
}
async function uploadOta(){
 const f=fw.files[0]; if(!f)return;
 st.textContent='Tap NekoRover roof within 15s to confirm OTA...';
 const url=`${location.protocol}//${location.hostname}:82/api/ota`;
 const r=await fetch(url,{method:'POST',headers:{'Authorization':'Bearer '+tok},body:f});
 st.textContent=r.ok?'OTA Complete! Rebooting...':'OTA failed: '+await r.text();
}
</script></body></html>)rawliteral";

void addCorsHeaders(httpd_req_t* req) {
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Authorization, Content-Type");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
}

esp_err_t handleRoot(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_send(req, kRescueHtml, HTTPD_RESP_USE_STRLEN);
}

esp_err_t handleOptions(httpd_req_t* req) {
    addCorsHeaders(req);
    return httpd_resp_send(req, nullptr, 0);
}

// Note: No wildcard CORS on /api/login to block cross-origin LAN browser PIN brute-force
// (Native Flutter http/dio and same-origin Rescue UI do not require CORS!)
esp_err_t handleLogin(httpd_req_t* req) {
    char buf[96]{};
    const int r = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (r <= 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body");
        return ESP_FAIL;
    }

    JsonDocument doc;
    if (deserializeJson(doc, buf, static_cast<size_t>(r)) != DeserializationError::Ok) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
        return ESP_FAIL;
    }

    const char* pin       = doc["pin"] | "";
    char        token[33] = {};
    uint32_t    retry_sec = 0;

    if (!AuthSession::loginWithPin(pin, token, sizeof(token), &retry_sec)) {
        char err[64];
        snprintf(err, sizeof(err), "{\"ok\":false,\"retry_sec\":%lu}", static_cast<unsigned long>(retry_sec));
        httpd_resp_set_status(req, retry_sec ? "429 Too Many Requests" : "401 Unauthorized");
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, err);
    }

    char cookie_hdr[96];
    snprintf(cookie_hdr, sizeof(cookie_hdr), "neko_sid=%s; HttpOnly; Path=/; SameSite=Lax", token);
    httpd_resp_set_hdr(req, "Set-Cookie", cookie_hdr);
    httpd_resp_set_type(req, "application/json");

    char resp[96];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"token\":\"%s\"}", token);
    return httpd_resp_sendstr(req, resp);
}

esp_err_t handleCapture(httpd_req_t* req) {
    addCorsHeaders(req);
    if (!AuthSession::isRequestAuthorized(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
        return ESP_FAIL;
    }
    uint8_t* jpg = nullptr;
    size_t   len = 0;
    if (!CameraOv2640::captureSnapshot(&jpg, &len) || !jpg || len == 0) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Capture failed");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "image/jpeg");
    httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=nekorover.jpg");
    const esp_err_t res = httpd_resp_send(req, reinterpret_cast<const char*>(jpg), len);
    heap_caps_free(jpg);
    return res;
}

// Non-blocking Port 80 redirect -> dedicated Port 83 OTA server (keeps /ws & login alive during uploads!)
esp_err_t handleOtaRedirect(httpd_req_t* req) {
    addCorsHeaders(req);
    if (!AuthSession::isRequestAuthorized(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
        return ESP_FAIL;
    }
    char host[64]{};
    if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK || host[0] == '\0') {
        strncpy(host, "nekorover.local", sizeof(host) - 1);
    }
    // Strip any existing ":port" suffix from Host
    char* colon = strchr(host, ':');
    if (colon) *colon = '\0';
    char loc[96];
    snprintf(loc, sizeof(loc), "http://%s:82/api/ota", host);
    httpd_resp_set_status(req, "307 Temporary Redirect");
    httpd_resp_set_hdr(req, "Location", loc);
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_set_type(req, "application/json");
    char body[128];
    snprintf(body, sizeof(body), "{\"ok\":false,\"redirect\":\"%s\"}", loc);
    return httpd_resp_sendstr(req, body);
}

esp_err_t handleOta(httpd_req_t* req) {
    addCorsHeaders(req);
    if (!AuthSession::isRequestAuthorized(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
        return ESP_FAIL;
    }
    return OtaManager::handleHttpOtaUpload(req);
}

// Block Cross-Site WebSocket Hijacking: allow native clients (no Origin) or same-host browser Origins only
bool isWsOriginAllowed(httpd_req_t* req) {
    // Missing Origin = native Flutter / CLI client. Present-but-truncated or malformed = fail closed!
    const size_t origin_len = httpd_req_get_hdr_value_len(req, "Origin");
    if (origin_len == 0) {
        return true;
    }
    char origin[128]{};
    if (origin_len >= sizeof(origin) ||
        httpd_req_get_hdr_value_str(req, "Origin", origin, sizeof(origin)) != ESP_OK) {
        return false;
    }
    const char* oh = strstr(origin, "://");
    oh = oh ? (oh + 3) : origin;
    const size_t host_len = httpd_req_get_hdr_value_len(req, "Host");
    char host[64]{};
    if (host_len == 0 || host_len >= sizeof(host) ||
        httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) {
        return false;
    }
    // Compare host (ignoring port) case-insensitively
    size_t hlen = strcspn(host, ":");
    size_t olen = strcspn(oh, ":/");
    return (hlen > 0) && (hlen == olen) && (strncasecmp(host, oh, hlen) == 0);
}

esp_err_t handleWs(httpd_req_t* req) {
    if (req->method == HTTP_GET) {
        if (!isWsOriginAllowed(req) || !AuthSession::isRequestAuthorized(req, true)) {
            // Post-101 handshake: send proper WS Close frame instead of raw HTTP 401!
            httpd_ws_frame_t close_pkt{};
            close_pkt.type = HTTPD_WS_TYPE_CLOSE;
            httpd_ws_send_frame(req, &close_pkt);
            return ESP_FAIL;
        }
        req->sess_ctx = reinterpret_cast<void*>(static_cast<uintptr_t>(1));
        req->free_ctx = noopFreeCtx;
        g_ws_fd.store(httpd_req_to_sockfd(req));
        return ESP_OK;
    }

    // Verify per-socket auth state on every incoming frame
    if (req->sess_ctx == nullptr) {
        return ESP_FAIL;
    }

    httpd_ws_frame_t pkt{};
    pkt.type = HTTPD_WS_TYPE_TEXT;
    if (httpd_ws_recv_frame(req, &pkt, 0) != ESP_OK) {
        return ESP_FAIL;
    }
    if (pkt.len == 0) {
        return ESP_OK;
    }
    if (pkt.len > 512) {
        // Must close socket so undrained bytes never desync TCP/WS framing!
        return ESP_FAIL;
    }

    char payload[516]{};
    pkt.payload = reinterpret_cast<uint8_t*>(payload);
    if (httpd_ws_recv_frame(req, &pkt, pkt.len) != ESP_OK) {
        return ESP_FAIL;
    }

    char         reply[256]{};
    const size_t rlen = Protocol::handleCommand(payload, pkt.len, reply, sizeof(reply));
    if (rlen > 0) {
        httpd_ws_frame_t out{};
        out.type    = HTTPD_WS_TYPE_TEXT;
        out.payload = reinterpret_cast<uint8_t*>(reply);
        out.len     = rlen;
        httpd_ws_send_frame(req, &out);
    }
    return ESP_OK;
}

// Port 81 Authenticated MJPEG FPV Stream (single-client guarded)
esp_err_t handleStream(httpd_req_t* req) {
    addCorsHeaders(req);
    if (!AuthSession::isRequestAuthorized(req, true)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
        return ESP_FAIL;
    }
    if (g_fpv_live.exchange(true)) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "FPV stream already active");
        return ESP_FAIL;
    }

    static constexpr const char* kBoundary = "frame";
    httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=frame");

    CameraOv2640::setMode(CameraMode::FpvJpeg);
    WifiBleManager::notifyFpvStreaming(true);

    // Wait up to 1000 ms for CameraTask to enter FpvJpeg mode
    for (int i = 0; i < 20 && CameraOv2640::getMode() != CameraMode::FpvJpeg; ++i) {
        vTaskDelay(pdMS_TO_TICKS(50));
    }

    esp_err_t res  = ESP_OK;
    int       miss = 0;
    char      part_hdr[96];

    while (res == ESP_OK && CameraOv2640::getRequestedMode() == CameraMode::FpvJpeg) {
        camera_fb_t* fb = CameraOv2640::grabFpvFrame(250);
        if (!fb) {
            if (++miss > 30) break;  // Exit cleanly if camera stalls (never lock Port 81 forever!)
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }
        miss = 0;
        const int hlen = snprintf(part_hdr, sizeof(part_hdr),
                                  "\r\n--%s\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                                  kBoundary, static_cast<unsigned>(fb->len));
        res = httpd_resp_send_chunk(req, part_hdr, hlen);
        if (res == ESP_OK) {
            res = httpd_resp_send_chunk(req, reinterpret_cast<const char*>(fb->buf), fb->len);
        }
        CameraOv2640::releaseFpvFrame(fb);
        vTaskDelay(pdMS_TO_TICKS(45));  // ~15-20 FPS smooth cap
    }

    WifiBleManager::notifyFpvStreaming(false);
    CameraOv2640::setMode(BehaviorBrain::wantsAutoCv() ? CameraMode::AutoCv : CameraMode::Off);
    g_fpv_live.store(false);
    return res;
}

// POST :82/api/tts — Streams 16 kHz, 16-bit signed mono PCM directly to MAX98357A speaker!
esp_err_t handleTts(httpd_req_t* req) {
    addCorsHeaders(req);
    if (!AuthSession::isRequestAuthorized(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
        return ESP_FAIL;
    }
    if (!AudioFullDuplex::isAudioBridgeReady() || g_tts_busy.exchange(true)) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "TTS unavailable or busy");
        return ESP_FAIL;
    }
    if (req->content_len <= 0 || req->content_len > (512 * 1024)) {
        g_tts_busy.store(false);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid PCM length (1..524288 B)");
        return ESP_FAIL;
    }

    uint8_t raw_buf[514];  // 1-byte carry + 512 B TCP read -> preserves 16-bit PCM alignment across odd TCP chunks!
    uint8_t carry     = 0;
    bool    has_carry = false;
    int     remaining = req->content_len;
    int     timeouts  = 0;
    bool    ok        = true;
    while (remaining > 0) {
        const int off  = has_carry ? 1 : 0;
        const int want = (remaining > 512) ? 512 : remaining;
        const int got  = httpd_req_recv(req, reinterpret_cast<char*>(raw_buf + off), want);
        if (got <= 0) {
            if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts <= 2) continue;
            ok = false;
            break;
        }
        timeouts = 0;
        if (has_carry) raw_buf[0] = carry;
        const int total_bytes = got + off;
        has_carry             = ((total_bytes & 1) != 0);
        if (has_carry) carry = raw_buf[total_bytes - 1];
        remaining -= got;

        const size_t   n_samp = static_cast<size_t>(total_bytes) / sizeof(int16_t);
        const int16_t* pcm    = reinterpret_cast<const int16_t*>(raw_buf);
        size_t         sent   = 0;
        const uint32_t t0     = millis();
        while (sent < n_samp && (millis() - t0) < 1000u) {
            sent += AudioFullDuplex::writeTtsPcm(pcm + sent, n_samp - sent);
            if (sent < n_samp) vTaskDelay(pdMS_TO_TICKS(8));
        }
        if (sent < n_samp) {
            ok = false;
            break;
        }
    }

    g_tts_busy.store(false);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, ok ? "{\"ok\":true}" : "{\"ok\":false,\"err\":\"stream\"}");
    return ok ? ESP_OK : ESP_FAIL;
}

// WS :82/audio?token=<token> — Continuous live 16 kHz, 16-bit signed mono PCM audio stream
// (Live Phone Audio Cast & Local Music playback over Wi-Fi / Direct AP, zero 512 KB cap!)
esp_err_t handleAudioWs(httpd_req_t* req) {
    if (req->method == HTTP_GET) {
        if (!isWsOriginAllowed(req) || !AuthSession::isRequestAuthorized(req, true) ||
            !AudioFullDuplex::isAudioBridgeReady()) {
            httpd_ws_frame_t close_pkt{};
            close_pkt.type = HTTPD_WS_TYPE_CLOSE;
            httpd_ws_send_frame(req, &close_pkt);
            return ESP_FAIL;
        }
        req->sess_ctx = reinterpret_cast<void*>(static_cast<uintptr_t>(1));
        req->free_ctx = noopFreeCtx;
        g_audio_ws_fd.store(httpd_req_to_sockfd(req));
        return ESP_OK;
    }

    if (req->sess_ctx == nullptr) {
        return ESP_FAIL;
    }

    httpd_ws_frame_t pkt{};
    if (httpd_ws_recv_frame(req, &pkt, 0) != ESP_OK) {
        return ESP_FAIL;
    }
    if (pkt.type == HTTPD_WS_TYPE_CLOSE) {
        int expected = httpd_req_to_sockfd(req);
        g_audio_ws_fd.compare_exchange_strong(expected, -1);
        return ESP_OK;
    }
    if (pkt.len == 0 || pkt.len > 4096u) {
        return ESP_OK;
    }

    uint8_t* buf = static_cast<uint8_t*>(
        heap_caps_malloc(pkt.len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buf) {
        return ESP_ERR_NO_MEM;
    }
    pkt.payload = buf;
    const esp_err_t r = httpd_ws_recv_frame(req, &pkt, pkt.len);
    if (r == ESP_OK && pkt.type == HTTPD_WS_TYPE_BINARY && pkt.len >= sizeof(int16_t)) {
        const size_t   n_samp = pkt.len / sizeof(int16_t);
        const int16_t* pcm    = reinterpret_cast<const int16_t*>(buf);
        size_t         sent   = 0;
        const uint32_t t0     = millis();
        while (sent < n_samp && (millis() - t0) < 250u) {
            sent += AudioFullDuplex::writeTtsPcm(pcm + sent, n_samp - sent);
            if (sent < n_samp) vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    heap_caps_free(buf);
    return r;
}

// GET :82/api/mic?ms=3000 — Streams live 16 kHz, 16-bit signed mono INMP441 mic PCM (500..8000 ms)!
esp_err_t handleMic(httpd_req_t* req) {
    addCorsHeaders(req);
    if (!AuthSession::isRequestAuthorized(req)) {
        httpd_resp_send_err(req, HTTPD_401_UNAUTHORIZED, "Unauthorized");
        return ESP_FAIL;
    }
    if (!AudioFullDuplex::isAudioBridgeReady() || g_mic_busy.exchange(true)) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        httpd_resp_sendstr(req, "Mic stream unavailable or busy");
        return ESP_FAIL;
    }

    uint32_t dur_ms = 3000u;
    char     qbuf[96]{};
    if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) == ESP_OK) {
        char val[16]{};
        if (httpd_query_key_value(qbuf, "ms", val, sizeof(val)) == ESP_OK) {
            const long v = strtol(val, nullptr, 10);
            if (v >= 500 && v <= 8000) dur_ms = static_cast<uint32_t>(v);
        }
    }

    httpd_resp_set_type(req, "application/octet-stream");
    AudioFullDuplex::setMicStreamEnabled(true);

    int16_t        chunk[256];
    const uint32_t end_ms = millis() + dur_ms;
    esp_err_t      res    = ESP_OK;
    while (res == ESP_OK && static_cast<int32_t>(end_ms - millis()) > 0) {
        const size_t n = AudioFullDuplex::readMicStreamPcm(chunk, 256);
        if (n > 0) {
            res = httpd_resp_send_chunk(req, reinterpret_cast<const char*>(chunk), n * sizeof(int16_t));
        } else {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
    AudioFullDuplex::setMicStreamEnabled(false);
    if (res == ESP_OK) {
        httpd_resp_send_chunk(req, nullptr, 0);
    }
    g_mic_busy.store(false);
    return res;
}

void wsTelemetryTask(void* /*param*/) {
    while (true) {
        const int fd = g_ws_fd.load();
        if (g_srv_ctrl && fd >= 0) {
            WsAsyncMsg* msg = static_cast<WsAsyncMsg*>(malloc(sizeof(WsAsyncMsg)));
            if (msg) {
                msg->fd  = fd;
                msg->len = Protocol::buildTelemetryJson(msg->payload, sizeof(msg->payload));
                if (msg->len == 0 || httpd_queue_work(g_srv_ctrl, wsAsyncSendCb, msg) != ESP_OK) {
                    free(msg);
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(200));  // 5 Hz live telemetry push
    }
}

}  // namespace

namespace WebServer {

bool start() {
    // 1. Port 80 Control / WS / Auth / Capture Server (tight max_open_sockets preserves LwIP pool!)
    httpd_config_t cfg80     = HTTPD_DEFAULT_CONFIG();
    cfg80.server_port        = 80;
    cfg80.ctrl_port          = 32768;
    cfg80.stack_size         = 8192;
    cfg80.max_open_sockets   = 3;
    cfg80.max_uri_handlers   = 12;
    cfg80.lru_purge_enable   = true;
    cfg80.send_wait_timeout  = 4;
    cfg80.recv_wait_timeout  = 4;
    cfg80.close_fn           = onHttpdClose;

    if (httpd_start(&g_srv_ctrl, &cfg80) != ESP_OK) {
        Serial.println("[HTTP] Port 80 start failed!");
        return false;
    }

    const httpd_uri_t uris[] = {
        {"/", HTTP_GET, handleRoot, nullptr, false, false, nullptr},
        {"/api/login", HTTP_POST, handleLogin, nullptr, false, false, nullptr},
        {"/api/capture", HTTP_GET, handleCapture, nullptr, false, false, nullptr},
        {"/api/capture", HTTP_OPTIONS, handleOptions, nullptr, false, false, nullptr},
        {"/api/ota", HTTP_POST, handleOtaRedirect, nullptr, false, false, nullptr},
        {"/api/ota", HTTP_OPTIONS, handleOptions, nullptr, false, false, nullptr},
        {"/ws", HTTP_GET, handleWs, nullptr, true, false, nullptr},
    };
    for (const auto& u : uris) {
        httpd_register_uri_handler(g_srv_ctrl, &u);
    }

    // 2. Port 81 Dedicated MJPEG FPV Stream Server
    httpd_config_t cfg81     = HTTPD_DEFAULT_CONFIG();
    cfg81.server_port        = 81;
    cfg81.ctrl_port          = 32769;
    cfg81.stack_size         = 4096;
    cfg81.max_open_sockets   = 1;
    cfg81.max_uri_handlers   = 4;
    cfg81.send_wait_timeout  = 2;  // Short timeout so stalled clients release g_cam_mutex fast!
    cfg81.recv_wait_timeout  = 2;
    cfg81.lru_purge_enable   = true;

    if (httpd_start(&g_srv_stream, &cfg81) == ESP_OK) {
        const httpd_uri_t stream_get = {"/stream", HTTP_GET, handleStream, nullptr, false, false, nullptr};
        const httpd_uri_t stream_opt = {"/stream", HTTP_OPTIONS, handleOptions, nullptr, false, false, nullptr};
        httpd_register_uri_handler(g_srv_stream, &stream_get);
        httpd_register_uri_handler(g_srv_stream, &stream_opt);
    } else {
        Serial.println("[HTTP] Port 81 FPV stream server start failed!");
    }

    // 3. Port 82 Dedicated Media & OTA Server (/api/tts, /api/mic, /api/ota — isolated so Port 80 /ws never stalls!)
    httpd_config_t cfg82     = HTTPD_DEFAULT_CONFIG();
    cfg82.server_port        = 82;
    cfg82.ctrl_port          = 32770;
    cfg82.stack_size         = 6144;
    cfg82.max_open_sockets   = 2;
    cfg82.max_uri_handlers   = 8;
    cfg82.send_wait_timeout  = 4;
    cfg82.recv_wait_timeout  = 4;
    cfg82.lru_purge_enable   = true;
    cfg82.close_fn           = onAudioHttpdClose;

    if (httpd_start(&g_srv_audio, &cfg82) == ESP_OK) {
        const httpd_uri_t media_uris[] = {
            {"/api/tts", HTTP_POST, handleTts, nullptr, false, false, nullptr},
            {"/api/tts", HTTP_OPTIONS, handleOptions, nullptr, false, false, nullptr},
            {"/api/mic", HTTP_GET, handleMic, nullptr, false, false, nullptr},
            {"/api/mic", HTTP_OPTIONS, handleOptions, nullptr, false, false, nullptr},
            {"/api/ota", HTTP_POST, handleOta, nullptr, false, false, nullptr},
            {"/api/ota", HTTP_OPTIONS, handleOptions, nullptr, false, false, nullptr},
            {"/audio", HTTP_GET, handleAudioWs, nullptr, true, false, nullptr},
        };
        for (const auto& u : media_uris) {
            httpd_register_uri_handler(g_srv_audio, &u);
        }
    } else {
        Serial.println("[HTTP] Port 82 Media/OTA server start failed!");
    }

    xTaskCreatePinnedToCore(wsTelemetryTask, "WsTel", 4096, nullptr, 2, nullptr, 0);
    return true;
}

bool isFpvStreaming() {
    return g_fpv_live.load();
}

}  // namespace WebServer
