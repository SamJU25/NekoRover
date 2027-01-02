# NekoRover

An open-source 4WD autonomous desk companion robot built on an ESP32-S3-CAM (N16R8), a 1.69" rounded ST7789V2 IPS display, four N20 metal-gear motors, a VL53L0X laser sensor, dual bottom cliff IR sensors, an optional GY-521 MPU6050 IMU, I2S audio, and a rechargeable 9V 2S Li-ion battery with rear USB-C charging.

<p align="left">
  <a href="https://samju25.github.io/NekoRover/">
    <img src="https://img.shields.io/badge/3D%20Viewer-Open%20Interactive%20Model-14161a?style=flat-square" alt="Open Interactive 3D Model" />
  </a>
  <img src="https://img.shields.io/badge/MCU-ESP32--S3--CAM%20N16R8-49505e?style=flat-square" alt="ESP32-S3-CAM N16R8" />
  <img src="https://img.shields.io/badge/Drive-4WD%20N20%20200RPM-49505e?style=flat-square" alt="4WD N20 200RPM" />
  <img src="https://img.shields.io/badge/CAD-6%20Verified%20STLs-49505e?style=flat-square" alt="6 Verified STLs" />
</p>

<p align="center">
  <img src="renders/hero.png" width="48%" alt="NekoRover Hero View" />
  <img src="renders/front.png" width="48%" alt="NekoRover Front View" />
</p>
<p align="center">
  <img src="renders/side.png" width="48%" alt="NekoRover Side View" />
  <img src="renders/rear.png" width="48%" alt="NekoRover Rear View" />
</p>

## Features

| Feature | Description |
| :--- | :--- |
| 22 animated expressions | Neutral, happy, laughing, loving, kissy, funny, cool, winking, silly, confident, relaxed, delicious, thinking, confused, surprised, shocked, angry, embarrassed, sad, crying, sleepy, and dizzy in cyan-blue on the 1.69" IPS via 280×240 Octal PSRAM canvas, ping-pong DMA, 40 MHz SPI, zero-flash loop wrap, 15% natural double-blink, and voice-synced micro-bounce |
| Autonomous pet brain | 50 Hz 5-drive behavior engine (energy, curiosity, affection, arousal, boredom) with utility-weighted habits (scan desk, playful zoomie, wiggle, curious arc, beg attention), Pixar-style 90 ms gaze anticipation before turns, and look-down reaction when picked up |
| Operating modes | Auto, Manual, Follow, Dance (beat-reactive wiggles and LED chase), and Sleep (throttles ToF from 20 ms to 200 ms, auto-sleeps in dark rooms after 20 s or low energy, and wakes cleanly when lights turn on or tapped) |
| Persistent personality | NVS v2 stores evolving playful, cuddly, and bold traits plus pet count, voice command count, and uptime every 15 min while stationary; survives reboots and OTA updates with automatic v1-to-v2 migration |
| Offline voice commands | On-device ESP-SR WakeNet ("Hi ESP") and MultiNet English recognition with 10 commands (17 phrases) over echo-gated, motor-noise-gated full-duplex 16 kHz I2S audio; wheels pause during command listening |
| Offline person detection | On-device TensorFlow Lite Micro int8 MobileNetV1 person detector (192 KB Octal PSRAM arena, 0 B internal SRAM) fused with YCbCr skin-tone clustering and ego-motion-gated tracking to follow real hands/people instead of static objects, with automatic OV2640 wake/off power control |
| Sound reactions | Double-clap triggers laugh and wiggle, loud sudden noises trigger startled wake-up, music beats drive Dance mode, and fallback VAD chirps work when ESP-SR models are not flashed |
| Expressive sound and LEDs | Procedural offline cues (wake chirp, purr, excited chirp, curious warble, gasp, grumble, yawn, sigh, whimper, shutter click, low-battery chime, pairing chime) with auto audio ducking when battery is <= 20% or FPV is active, plus dual WS2812B top bar patterns thermally capped at <= 96/255 brightness |
| Cliff and obstacle safety | 100 Hz reflex using dual bottom TCRT5000 IR sensors and front VL53L0X laser ToF with proportional slowdown, 45% speed cap on ToF fault, 40 ms active electromagnetic brake, 45 ms reversal gear dead-time, ledge-trap lockout (3 triggers in 6 s -> 5 s pause), and picked-up in-air brake |
| Fall, flip, and shake IMU | Optional auto-detected GY-521 MPU6050 on shared Wire1 I2C adds mounting-agnostic upright calibration (works chip-up or chip-down), 3-axis gyro bias tracking, free-fall motor cut (< 0.35 g for 120 ms), upside-down flip lock (> 115° for 250 ms), impact bump (> 2.6 g), shake-to-dizzy, gyro-accurate 90°/180° escape turns, config readback guard, and 5 s I2C auto-recovery |
| Battery and power protection | Non-linear 2S Li-ion voltage LUT with 16× trimmed-mean ADC, sag-compensated SoC, motor-stall sag lockout (> 0.65 V drop for 600 ms), 3-tier low-battery tiers (20% warning, 10% 40% PWM cap, 5% deep-sleep halt with motor pins latched LOW), post-brownout 50% PWM cap, and USB-C charging interlock with green bolt icon and snack animation |
| Dual Wi-Fi and BLE control | 3-slot saved Wi-Fi with automatic fallback to low-power BLE_OFFLINE so control works without a router; compact < 244 B telemetry pushes at 5 Hz over WebSocket and BLE Notify |
| Live FPV and audio bridge | On-demand Port 81 MJPEG stream (displays a red LIVE privacy dot on screen), high-res JPEG snapshot API, and dedicated Port 82 raw 16 kHz mono PCM endpoints (/api/tts for MAX98357A speaker playback and /api/mic for INMP441 capture) that never stall driving controls |
| Security and safe OTA | 6-digit pairing PIN displayed on the IPS screen, NimBLE LESC MITM bonding, 32-char hex TRNG session tokens, strict Bearer and Cookie boundary validation, 5-attempt / 30 s brute-force lockout, 300 ms teleop deadman, and roof-tap-confirmed dual-slot OTA (>= 25% battery required) with 10 s rollback |
| Calibration and bench console | Live NVS tuning for motor trim, inversion, minimum PWM, turn90 timing, ToF offset/stop distance, cliff enable, and battery multiplier over Wi-Fi, BLE, or 115200 baud USB Serial JSON console plus remote hardware self-test |
| Interactive 3D simulator | Browser-based digital twin loading the real CAD GLB with live expressions, Web Audio sound cues, cliff and ToF physics, human-hand vs static-object CV simulation, offline voice buttons, live NVS trait bars, and auto-sleep parity |

### Offline voice commands

Say `"Hi ESP"`, then speak any command below (recognized on-device, no internet needed):

| Command | Accepted phrases |
| :--- | :--- |
| Come here | "Come here" |
| Dance | "Dance now", "Dance for me" |
| Spin | "Do a spin", "Spin around" |
| Good boy | "Good boy", "Good kitty" |
| Follow me | "Follow me" |
| Be cool | "Be cool", "Show me off" |
| Explore | "Explore", "Go play" |
| Sleep | "Go to sleep", "Sleep now" |
| Wake up | "Wake up" |
| Stop | "Stop now", "Stop moving" |

### Roof touch gestures

| Gesture | Action |
| :--- | :--- |
| Single tap | Surprised glance and curious warble (also confirms pending OTA update) |
| 2–4 taps | Petting reaction, affection and cuddly trait boost, forgiving grumpy pokes |
| Hold 1.2–3.0 s | Cuddle mode with loving eyes, affection sigh, and soft blue breathing LED |
| 5+ rapid taps in 2 s | Grumpy poke reaction |
| Release at 3.0–5.5 s | Pairing mode with 6-digit PIN shown on the IPS display |
| Hold 5.5–8.0 s | Factory reset countdown (8 s triggers reset; release early to cancel) |

## Specifications

| Parameter | Value |
| :--- | :--- |
| Body dimensions | 78.0 × 109.0 × 71.5 mm (117 mm overall width across tires) |
| Ground clearance | 9.0 mm (front tires sit 3.0 mm ahead of the lower chin) |
| Controller | ESP32-S3-CAM N16R8 (57 × 28 mm, bundled 20 mm OV2640 camera) |
| Display | 1.69" ST7789V2 IPS (240 × 280, 8-pin SPI, rounded corners) |
| Drive | 4× N20 DC 6V 200RPM metal-gear motors, 44 × 18 mm rubber tires, DRV8833 driver |
| Obstacle and cliff sensing | 1× VL53L0X laser ToF (front), 2× TCRT5000 cliff IR modules (bottom) |
| Motion sensing (optional) | 1× GY-521 MPU6050 6-DOF IMU (shared Wire1 I2C, fall, flip, shake, gyro turns) |
| Audio and interaction | MAX98357A I2S amp, 3W 8Ω enclosed speaker, INMP441 I2S mic, TTP223 touch, 2× WS2812B LEDs |
| Power | 9V rechargeable 2S (7.4V / 8.4V) Li-ion battery, 2S Type-C 2A charger, MP1584EN 5V buck |

## Enclosure design

The enclosure splits horizontally into a matte black lower chassis base and a matte white upper shell joined by four bottom M2.5 × 8 mm screws. A single flush front faceplate (`04_visor_bezel_BLACK.stl`) houses both the 1.69" IPS display (33.0 × 28.4 mm visible window) and the upper optical bay for the OV2640 camera and VL53L0X ToF sensor.

The ESP32-S3-CAM mounts lengthwise on the internal deck so the bundled 20 mm camera ribbon reaches the front visor in roughly 11 mm without an extension cable. Both cliff IR boards slide into 10.4 mm guide channels along the bottom center corridor, and the rear panel provides external access to the USB-C charging port, charge status LED, SPDT power switch, and a single-screw battery door.

All six printable meshes were audited across all 32 modeled parts and 496 part pairs with 0 non-manifold edges, 1 solid island per STL, and 0.000 mm³ interference ([cad/fit_audit.json](cad/fit_audit.json)).

## 3D printed parts

All four wheels are off-the-shelf 44 × 18 mm rubber tires (3PI miniQ, 3 mm D-shaft), so only six parts need to be printed. Every STL is pre-oriented flat on Z = 0 for FDM printing in PLA+ at 0.20 mm layer height and 3 walls.

| # | Part | Color | Infill | Bounding Box (W × D × H) |
| :-: | :--- | :---: | :---: | :--- |
| 1 | [stl/01_chassis_base_BLACK.stl](stl/01_chassis_base_BLACK.stl) | Black | 20% | 78.0 × 107.3 × 17.9 mm |
| 2 | [stl/02_upper_shell_WHITE.stl](stl/02_upper_shell_WHITE.stl) | White | 20% | 77.6 × 108.3 × 55.0 mm |
| 3 | [stl/03_battery_door_BLACK.stl](stl/03_battery_door_BLACK.stl) | Black | 20% | 59.2 × 34.4 × 2.2 mm |
| 4 | [stl/04_visor_bezel_BLACK.stl](stl/04_visor_bezel_BLACK.stl) | Black | 20% | 55.6 × 46.6 × 5.6 mm |
| 5 | [stl/05_internal_deck_GREY.stl](stl/05_internal_deck_GREY.stl) | Grey / Black | 20% | 64.0 × 70.0 × 19.9 mm |
| 6 | [stl/06_top_light_diffuser_WHITE.stl](stl/06_top_light_diffuser_WHITE.stl) | White | 10% | 27.6 × 6.8 × 4.1 mm |

## Bill of materials

### Electronics and drive

- 1× ESP32-S3-CAM N16R8 development board (57 × 28 mm, with 20 mm OV2640 camera)
- 1× 1.69" ST7789V2 TFT IPS display (240 × 280, 8-pin SPI)
- 4× N20 DC 6V 200RPM mini metal-gear motors (3 mm D-shaft)
- 4× 44 × 18 mm N20 rubber wheels (3PI miniQ, 3 mm D-shaft)
- 1× DRV8833 dual DC motor driver (left pair and right pair wired in parallel)
- 1× Mini MP1584EN DC-DC 5V buck converter (22.2 × 17 mm; verify `5.00 V ± 0.05 V` before wiring ESP32-S3)
- 1× 2S 8.4V Type-C 2A lithium battery charging board
- 1× 9V rechargeable 2S (7.4V / 8.4V) Li-ion battery (6F22) and 9V snap connector
- 1× SPDT mini slide switch (3.0 mm pin spacing)
- 1× 1000µF 50V electrolytic capacitor (5V rail buffer)
- 1× VL53L0X laser Time-of-Flight ranging sensor
- 1× GY-521 MPU6050 6-DOF IMU module (optional, RBD-0104; shares `GPIO 19/20` with VL53L0X, solder wires directly without pin headers)
- 2× slim black TCRT5000 infrared line/cliff tracker modules (32 × 10 mm)
- 1× MAX98357A I2S Class-D mono amplifier and 1× 3W 8Ω enclosed speaker
- 1× INMP441 omnidirectional I2S MEMS microphone
- 1× TTP223 capacitive touch sensor module
- 2× WS2812B 5050 RGB LEDs
- 220 Ω and 15 kΩ 1/4W resistors, 40-pcs 20 cm jumper wire set, and 22 AWG power wire

### Fasteners and supplies

- 4× M2.5 × 8 mm screws (chassis base to upper shell)
- 9× M2 × 6 mm screws (8× internal deck to N20 motor cradles, 1× battery door)
- 4× 0.1 µF (104) ceramic capacitors (optional motor noise suppression), heat-shrink tubing, and B-7000 adhesive or thin double-sided foam tape

## Assembly

1. Place all four N20 motors into the cradles in `01_chassis_base_BLACK.stl` and slide both cliff IR boards into the 10.4 mm center guide channels.
2. Fasten `05_internal_deck_GREY.stl` across the four motor cradles using 8× M2 × 6 mm screws. Mount the DRV8833, MP1584EN buck, MAX98357A amp, and horizontal 1000µF capacitor on the deck. If using the optional GY-521 MPU6050, solder four thin wires directly to `VCC` (`5V`), `GND`, `SCL` (`GPIO 20`), and `SDA` (`GPIO 19`) without header pins and stick it flat in the empty front-right bay with 1–2 mm double-sided foam tape. Seat the ESP32-S3-CAM lengthwise in the upper rails and flash the firmware over the `UART` USB-C port.
3. Invert `02_upper_shell_WHITE.stl` and install `06_top_light_diffuser_WHITE.stl`, the two WS2812B LEDs, the INMP441 mic, the TTP223 touch sensor, the 3W speaker between the roof stops, the 2S Type-C charger board, and the SPDT slide switch. Lower the shell onto the chassis base and secure it with 4× M2.5 × 8 mm screws from underneath.
4. Seat the 1.69" IPS display into the rear guide rails of `04_visor_bezel_BLACK.stl` together with the OV2640 camera and VL53L0X sensor. Route the 20 mm camera ribbon into the ESP32-S3-CAM and connect the display harness through the front opening, then press the bezel flush into the shell.
5. Press the four 44 mm rubber wheels onto the N20 D-shafts, plug in the 9V 2S battery, and close `03_battery_door_BLACK.stl` with 1× M2 × 6 mm screw.

## Firmware, AI and mobile app

The ESP32-S3 PlatformIO firmware (`v1.4`) lives in [`firmware/`](firmware/) (built on `pioarduino` / ESP-IDF 5.3 with FreeRTOS dual-core separation, verified with 34/34 native C++ HIL tests).

- **Real-time Core 1:** 100 Hz cliff and ToF obstacle safety reflex (`DRV8833` 20 kHz PWM capped at 70% on 2S `VBAT`, 45 ms reversal brake dead-time, USB-C charging interlock), optional auto-detected **GY-521 MPU6050 IMU** (mounting-agnostic upright calibration, free-fall motor cut, upside-down flip lock, impact bump, shake-to-dizzy, gyro-accurate 90°/180° cliff escape turns, and automatic I2C fault recovery), 60 Hz **22 XiaoZhi Otto cyan-blue animated expressions** decoded into a `280×240` Octal PSRAM canvas with ping-pong DMA + smooth Pixar gaze, and 50 Hz 5-drive autonomous pet brain with **persistent NVS v2 personality traits** (`playful`, `cuddly`, `bold`).
- **Offline On-Device AI (Core 0, Zero Cloud Required):**
  - **Voice AI (`ESP_SR` WakeNet + MultiNet):** 16 kHz full-duplex `I2S0` audio (`MAX98357A` + `INMP441`) with echo-gating and motor-noise gating. Say `"Hi ESP"` followed by `"Come here"`, `"Dance now"`, `"Do a spin"`, `"Good boy"`, `"Follow me"`, `"Be cool"`, `"Explore"`, `"Go to sleep"`, `"Wake up"`, or `"Stop now"`.
  - **Vision AI (`TensorFlow Lite Micro` int8 MobileNetV1 `person_detect`):** Runs on `OV2640` with a `192 KB` Octal PSRAM tensor arena (`0 B` internal SRAM), fused with spatial YCbCr + ego-motion-gated tracking to distinguish real humans from static mugs/books/desks.
- **Network Core 0:** Automatic 3-slot Wi-Fi with fallback to low-power `BLE_OFFLINE` (works without any router), NimBLE LESC 6-digit passkey + MITM bonding, WebSocket + HTTP Bearer/Cookie auth, on-demand Port 81 MJPEG FPV stream with red `LIVE` privacy dot, dedicated Port 82 two-way 16 kHz PCM audio bridge (`/api/tts` + `/api/mic`), `115200` baud USB Serial JSON bench console, and roof-tap confirmed dual-slot OTA with 10 s rollback protection.
- **Day-1 Flashing (via `UART` USB-C port with SPDT power switch OFF; no `uploadfs` needed):**
  1. `cd firmware && pio run -e nekorover_s3_n16r8 -t upload`
  2. One-time offline voice model flash (`0xC90000`): `.\flash_voice_models.ps1 -Port COMx`
- **Documentation & Live 3D Simulator:** See [`WIRING.md`](WIRING.md) for the exact 17-pin ESP32-S3-CAM wiring map, [`PROTOCOL.md`](PROTOCOL.md) for the Flutter mobile app API, and [`simulator.html`](https://samju25.github.io/NekoRover/simulator.html) for the interactive 3D digital twin.
- **Planned next:** Flutter companion mobile app (BLE offline + Wi-Fi FPV + calibration + OTA) and cloud AI voice chat bridge built on the existing Port 82 `/api/mic` and `/api/tts` endpoints.

## Repository layout

```text
├── index.html                          # Interactive 3D web viewer (GitHub Pages)
├── simulator.html                      # Interactive 3D electrical, AI & pet-brain simulator
├── WIRING.md                           # Exact 17-GPIO hardware wiring and resistor ladders
├── PROTOCOL.md                         # Unified Wi-Fi + BLE GATT API for Flutter app
├── firmware/                           # PlatformIO ESP32-S3 v1.4 firmware (Cores 0 & 1)
│   └── flash_voice_models.ps1          # One-time ESP-SR WakeNet+MultiNet flasher (0xC90000)
├── cad/
│   ├── build_printable_stls.py         # Parametric Blender script for the 6 STLs and fit audit
│   ├── build_showcase.py               # Parametric Blender script for .blend, .glb and renders
│   ├── neko_rover_assembly.blend       # Full internal assembly with all 21 components
│   ├── neko_rover_showcase.blend       # Exterior studio scene
│   ├── neko_rover_cad.glb              # 3D CAD preview model (mm, Z-up)
│   ├── neko_rover_web.glb              # 3D web and mobile AR model (meters, Y-up)
│   └── fit_audit.json                  # Automated manifold and all-pairs overlap report
├── stl/                                # 6 FDM-ready STL files oriented flat on Z = 0
└── renders/                            # Studio turnaround and build-plate verification views
```
