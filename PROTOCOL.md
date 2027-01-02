# NekoRover 4WD — Flutter App & Unified Control Protocol (`v1`)

NekoRover speaks the **exact same JSON protocol** over **Wi-Fi (WebSocket + HTTP)** and **Bluetooth Low Energy (NimBLE GATT)** so your Flutter mobile app works both at home (with live FPV camera) and anywhere offline (zero Wi-Fi router needed!).

---

## 1. Pairing & Authentication

1. **Tap, then hold** NekoRover's roof touch sensor (`TTP223`) for **2.5–5.0 seconds** and release → the `1.69"` IPS displays your unique **6-digit PIN** (and starts `NekoRover-Setup` WPA2-PSK SoftAP with password `NR<6-digit-PIN>`; open **`http://192.168.4.1/`** for Wi-Fi setup & Rescue OTA UI). *(A plain hold without tapping first is unlimited Cuddle mode; tap-then-hold `5.0–8.0 s` triggers Factory Reset.)*
2. **Over Wi-Fi (`http://nekorover.local` or IP):**
   - `POST /api/login` with `{"pin":"123456"}` → returns `{"ok":true,"token":"<32-hex>"}` (and sets `HttpOnly` cookie `neko_sid`).
   - Pass `Authorization: Bearer <token>` on HTTP requests (`/api/capture`, `/api/ota`, `:81/stream`) and `?token=<token>` on WebSocket (`ws://nekorover.local/ws?token=<token>`).
3. **Over Bluetooth (Flutter `flutter_blue_plus`):**
   - Scan for device name **`NekoRover`** advertising Service UUID `6e400001-b5a3-f393-e0a9-e50e24dcca9e`.
   - Connect & bond using **LE Secure Connections 6-digit Passkey** (enter the PIN shown on the `1.69"` IPS). Negotiate **MTU 247**.

---

## 2. BLE GATT Characteristics

| Characteristic | UUID | Properties | Purpose |
| :--- | :--- | :--- | :--- |
| `CMD_RX` | `6e400002-b5a3-f393-e0a9-e50e24dcca9e` | Write No Response (Encrypted) | 20 Hz joystick `move` frames |
| `SYS_RX` | `6e400003-b5a3-f393-e0a9-e50e24dcca9e` | Write (Encrypted) | Emotions, mode, Wi-Fi setup, calibration |
| `TEL_TX` | `6e400004-b5a3-f393-e0a9-e50e24dcca9e` | Notify (Encrypted) | 5 Hz live telemetry + command acks (`< 225 B`) |

---

## 3. Unified JSON Commands (WebSocket & BLE)

```json
// 20 Hz Joystick Drive (x = turn -1..+1, y = throttle -1..+1, spd = 0..1)
{"v":1,"t":"move","p":{"x":0.0,"y":0.6,"spd":0.8}}

// Immediate Stop
{"v":1,"id":1,"t":"stop","p":{}}

// Mode Switch ("auto" | "manual" | "follow" | "dance" | "sleep")
{"v":1,"id":2,"t":"mode","p":{"m":"dance"}}

// Trigger Any of 16 Canonical Emotions (legacy aliases like "funny"/"surprised"/"thinking" still accepted):
// "neutral","happy","laughing","loving","kissy","cool","winking","relaxed",
// "confused","shocked","angry","embarrassed","sad","crying","sleepy","dizzy"
// (Legacy v1.0 aliases like "excited","curious","startled","grumpy","sleeping","shy","alert","exploring" also accepted)
{"v":1,"id":3,"t":"pet.emo","p":{"e":"happy","dur":4000}}

// Play Procedural Voice Cue ("chirp","purr","excited","gasp","grumpy","yawn")
{"v":1,"id":4,"t":"pet.sfx","p":{"id":"purr"}}

// Volume & Mute (0..100)
{"v":1,"id":5,"t":"pet.vol","p":{"vol":70,"mute":false}}

// Top WS2812B Mood Bar ("off" | "solid" | "breath" | "chase", bri <= 96)
{"v":1,"id":6,"t":"pet.led","p":{"m":"breath","rgb":[0,229,255],"bri":72}}

// Camera Config (res: "QQVGA"|"QVGA"|"VGA", q: 10..63, bri: -2..+2, cv: "off"|"motion" -> AutoCv runs TFLite Micro person_detect + motion)
{"v":1,"id":7,"t":"cam.cfg","p":{"fpv":true,"res":"QVGA","q":14,"vflip":0,"hmirror":0,"bri":0}}

// Remote Wi-Fi Setup (slot 0..2 saved in NVS)
{"v":1,"id":8,"t":"wifi.set","p":{"ssid":"MyWiFi","pass":"MyPass","slot":0}}

// Live Movement & Sensor Calibration (saved in NVS immediately, no reboot!)
{"v":1,"id":9,"t":"sys.cal","p":{"trim_l":0,"trim_r":0,"inv_l":0,"inv_r":0,"min_pwm":330,"turn90_ms":340,"tof_stop":75,"tof_off":0,"cliff_en":true,"vbat_cal":1.0}}

// Remote Hardware Self-Test (probes ToF, MPU6050 IMU, Cliff ADC, VBAT, OV2640 soft-sleep, RAM/PSRAM)
{"v":1,"id":10,"t":"sys.selftest","p":{}}

// Personality & Bond Memory Read / Reset ("get" | "reset") -> returns aff/play/cud/bold (0..100), bond (0..2), pets, voice, up_m
{"v":1,"id":11,"t":"pet.mem","p":{"action":"get"}}

// Firmware Version & System Info -> returns fw, board, up_s, voice, ap, ip
{"v":1,"id":12,"t":"sys.info","p":{}}

// Toggle Offline Direct Wi-Fi SoftAP ("NekoRover-Setup", 192.168.4.1) over BLE for router-free FPV & Live Audio
{"v":1,"id":13,"t":"wifi.ap","p":{"en":true}}
```

---

## 4. Telemetry Push (`5 Hz` over WebSocket & BLE `TEL_TX`)

```json
{
  "v": 1,
  "t": "tel",
  "p": {
    "tof": 245,
    "cl": [0, 0],
    "imu": 1,
    "bat": { "v": 7.82, "pct": 76, "chg": 0 },
    "emo": "happy",
    "drv": [82, 55, 74, 30, 18],
    "mode": "auto",
    "rssi": -58,
    "fps": 60,
    "heap": 142,
    "psram": 7820
  }
}
```

---

## 5. HTTP Media & OTA Endpoints (Wi-Fi Only)

- **Live MJPEG FPV Stream:** `GET http://nekorover.local:81/stream?token=<token>` (shows red `LIVE` dot on NekoRover's screen!)
- **High-Res Photo Snapshot:** `GET http://nekorover.local/api/capture` (with `Authorization: Bearer <token>`) → `image/jpeg`
- **Live TTS Speaker Playback:** `POST http://nekorover.local:82/api/tts` (dedicated Port 82 so Port 80 `/ws` driving never stalls! Raw **16 kHz, 16-bit signed mono PCM**, `1..524288 B`, `Authorization: Bearer <token>`).
- **Continuous Live Audio Stream (Music / Phone Audio Cast):** `WS ws://nekorover.local:82/audio?token=<token>` (dedicated Port 82 binary WebSocket; send **16 kHz, 16-bit signed mono PCM** frames up to `4096 B` continuously with zero 512 KB cap — works on both Home Wi-Fi and Offline Direct Wi-Fi SoftAP `192.168.4.1`).
- **Live Mic Stream:** `GET http://nekorover.local:82/api/mic?ms=3000` (dedicated Port 82, `500..8000 ms`, `Authorization: Bearer <token>`) → streams raw **16 kHz, 16-bit signed mono PCM** from `INMP441`.
- **Safe Wireless OTA Update:** `POST http://nekorover.local:82/api/ota` (dedicated Port 82 Media/OTA server so Port 80 `/ws` driving and telemetry never block during upload; clients must POST directly to `:82/api/ota` because cross-port HTTP `307` redirects strip `Authorization` headers. Raw `.bin` body + `Authorization: Bearer <token>`, requires `battery >= 25%` or confirmed charging `>= 7.20 V` + **physical tap on NekoRover's roof within 15 s**).
- **Query Token Restriction:** `?token=<token>` is accepted **only** on WebSocket (`/ws`, `:82/audio`) and MJPEG FPV (`:81/stream`). All REST/media/OTA endpoints require `Authorization: Bearer <token>` or `Cookie: neko_sid=<token>`.
- **USB Serial Bench Console (`115200` baud):** Send any newline-terminated JSON command above over the `UART` USB-C cable for Day-1 calibration and self-testing without Wi-Fi or BLE.
