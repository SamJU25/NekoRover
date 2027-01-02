# NekoRover

An open-source 4WD autonomous desk companion robot built on an ESP32-S3-CAM (N16R8), a 1.69" rounded ST7789V2 IPS display, four N20 metal-gear motors, a VL53L0X laser sensor, dual bottom cliff IR sensors, an optional GY-521 MPU6050 IMU, I2S audio, and a dual-cell 2S (7.4V / 8.4V) 25C LiPo battery pack with a 5A BMS and rear USB-C charging.

<p align="left">
  <a href="https://samju25.github.io/NekoRover/">
    <img src="https://img.shields.io/badge/3D%20Manual-Interactive%20Assembly-14161a?style=flat-square" alt="Open Interactive 3D Assembly Manual" />
  </a>
  <a href="https://samju25.github.io/NekoRover/simulator.html">
    <img src="https://img.shields.io/badge/3D%20Simulator-Expressions%20%26%20Roam-14161a?style=flat-square" alt="Open 3D Simulator" />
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

<p align="center">
  <img src="renders/expressions.png" width="100%" alt="All 16 NekoRover cyan-blue animated expressions" />
</p>

| Feature | Description |
| :--- | :--- |
| 16 animated expressions | Neutral, happy, laughing, loving, kissy, cool, winking, relaxed, confused, shocked, angry, embarrassed, sad, crying, sleepy, and dizzy in cyan-blue on the 1.69" IPS display, 4× supersampled on a unified squircle rig with natural per-emotion timing (80–140 ms, 60 ms dizzy), drawn from a 280×240 Octal PSRAM canvas with ping-pong DMA at 40 MHz SPI, clean loop wraps, occasional double-blinks, and subtle voice bounce |
| Autonomous pet brain | 50 Hz behavior loop with five drives (energy, curiosity, affection, arousal, boredom), varied idle habits (scanning the desk, zoomies, wiggles, curious arcs, asking for attention), looking in the turn direction before moving, and looking down when picked up |
| Operating modes | Auto, Manual, Follow, Dance (moves and flashes LEDs to music beats), and Sleep (slows ToF polling from 20 ms to 200 ms, sleeps after 20 s in a dark room or on low energy, and wakes when lights return or when tapped) |
| Persistent personality | Evolves playful, cuddly, and bold traits gradually with diminishing returns and gentle drift, driving roam speed, cadence, startle recoil, and affection thresholds; saves traits, pet count, voice command count, and uptime to NVS v2 every 3 min after interactions (or 15 min idle), on Sleep/USB-C plug-in, and before low-battery deep sleep, with automatic migration from v1 |
| Offline voice commands | Custom-trained on-device `"Hey Neko"` microWakeWord int8 TFLite detector (61 KB flash, 72 KB Octal PSRAM) paired with ESP-SR MultiNet English recognition supporting 10 commands (17 phrases) over full-duplex 16 kHz I2S audio; pauses the wheels while listening and filters out speaker echo and motor noise |
| Offline person detection | On-device TensorFlow Lite Micro int8 MobileNetV1 person detector using a 192 KB Octal PSRAM arena (no internal SRAM used), combined with YCbCr skin-tone and motion filtering so it follows hands and people rather than mugs or desks; powers the OV2640 off when idle |
| Sound reactions | Laughs and wiggles on a double clap, wakes startled on loud sudden sounds, dances to music beats, and falls back to simple voice activity chirps when ESP-SR models are not flashed |
| Sound effects and LEDs | Plays 12 offline Klatt 3-formant and 26 Hz cat-purr voice clips (4-bit IMA-ADPCM, 75.4 KB flash, instant t=0 preemption to stay synced with expressions, 1:1 shared with the simulator), lowers volume automatically at <= 20% battery or during FPV, and drives two top WS2812B LEDs capped at 96/255 brightness to limit heat |
| Cliff and obstacle safety | 100 Hz safety loop reading both bottom TCRT5000 IR sensors and the front VL53L0X laser sensor; slows smoothly near obstacles, caps speed at 45% if ToF fails, uses a 40 ms electromagnetic brake and 45 ms gear dead-time on reversals, pauses for 5 s if trapped on a ledge (3 hits in 6 s), and brakes immediately when lifted |
| Fall, flip, and shake IMU | Optional auto-detected GY-521 MPU6050 on the shared Wire1 I2C bus; learns upright orientation from gravity so it works chip-up or chip-down, tracks 3-axis gyro bias, cuts motors on free-fall (< 0.35 g for 120 ms), locks motors when flipped (> 115° for 250 ms), reacts to bumps (> 2.6 g) and shaking, turns 90°/180° using gyro yaw on cliff escape, verifies config register readback, and re-probes every 5 s after bus loss |
| Battery and power protection | 2S Li-ion voltage lookup table with 16× trimmed ADC reads and load-sag compensation; cuts drive on motor stalls (> 0.65 V drop for 600 ms), warns at 20%, caps PWM at 40% at 10%, halts into deep sleep with motor pins held LOW at 5% or below 6.50 V (waking on a roof tap or a 15-minute retry), caps PWM at 50% after a brownout, and locks motors while USB-C charging with a green bolt icon and happy snack face |
| Wi-Fi and BLE fallback | Stores up to three Wi-Fi networks and falls back to low-power BLE_OFFLINE when no router is around; sends 5 Hz telemetry packets under 244 bytes over WebSocket and BLE Notify |
| Live FPV and audio bridge | On-demand Port 81 MJPEG video stream (shows a red LIVE dot on the face), JPEG photo capture, and dedicated Port 82 endpoints for raw 16 kHz mono PCM speaker playback (/api/tts) and mic capture (/api/mic) so audio never stalls driving |
| Security and safe OTA | Displays a 6-digit pairing PIN on the screen, uses NimBLE LESC bonding and 32-character random session tokens, checks Bearer and Cookie boundaries strictly, restricts query tokens to WS and MJPEG, verifies WebSocket Origin, locks out PIN guesses for 30 s after 5 failures, stops motors if control drops for 300 ms, and serves dual-slot OTA on Port 82 (requires roof tap plus >= 25% battery) with 10 s rollback |
| Calibration and bench console | Adjusts motor trim, direction inversion, minimum PWM, turn90 timing, ToF offset and stop distance, cliff toggle, and battery calibration live in NVS over Wi-Fi, BLE, or the 115200 baud USB Serial JSON console, plus a remote self-test command |
| Interactive 3D assembly manual | Browser manual ([`index.html`](https://samju25.github.io/NekoRover/)) with Shell, X-Ray, Exploded, and 7-step Build Steps views, 24 numbered hardware parts, 13 fasteners, 7-resistor carrier, 57 zero-collision pin-accurate wires, and a searchable 17-GPIO wiring & pre-power checklist |
| Interactive 3D simulator | Browser simulator ([`simulator.html`](https://samju25.github.io/NekoRover/simulator.html)) with two modes: **Normal** (1.69" IPS expression bench, 16 sprites, 12 offline WAV voice clips, gaze, blink/charging, top LED) and **Roam** (elevated 1.50 × 1.05 m desk with solid props, hard circle + AABB collision physics, draggable anatomical hand & test mug, cliff/ToF reflexes, 2S battery sag, voice commands, and live personality trait readout) |

### Offline voice commands

Say `"Hey Neko"` (or fallback `"Hi ESP"`), wait for the quick chime, and speak one of these phrases. Recognition runs 100% offline directly on the ESP32-S3.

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
| Single tap | Happy glance and curious warble (Devoted bond tier purrs lovingly; also confirms pending OTA) |
| 2 to 5 taps | Petting reaction, raises affection and cuddly traits, and clears grumpy pokes |
| Hold `>= 1.0 s` | Unlimited cuddle mode with loving eyes, purr/sigh, and soft blue breathing LED until released |
| 6+ rapid taps in 1.8 s | Grumpy reaction |
| Tap, then hold `2.5–5.0 s` | Pairing mode with a 6-digit PIN shown on the display |
| Tap, then hold `5.0–8.0 s` | Factory reset countdown (releasing early cancels; reaching 8 s resets) |

## Specifications

| Parameter | Value |
| :--- | :--- |
| Body dimensions | 84.0 × 109.0 × 74.5 mm (123 mm overall width across tires) |
| Ground clearance | 9.0 mm (front tires sit 3.5 mm ahead of the lower chin) |
| Controller | ESP32-S3-CAM N16R8 (57 × 28 mm, bundled 20 mm OV2640 camera) |
| Display | 1.69" ST7789V2 IPS (240 × 280, 8-pin SPI, rounded corners) |
| Drive | 4× N20 DC 6V 200RPM metal-gear motors, 44 × 18 mm rubber tires, DRV8833 driver |
| Obstacle and cliff sensing | 1× VL53L0X laser ToF (front), 2× TCRT5000 cliff IR modules (bottom) |
| Motion sensing (optional) | 1× GY-521 MPU6050 6-DOF IMU (shared Wire1 I2C, fall, flip, shake, gyro turns) |
| Audio and interaction | MAX98357A I2S amp, 3W 8Ω enclosed speaker, INMP441 I2S mic, TTP223 touch, 2× WS2812B LEDs |
| Power | 2× 3.7V 600mAh 25C LiPo (`802540`) + 2S 5A BMS (`RBD-3448`), 2S Type-C 2A charger, MP1584EN 5V buck |

## Enclosure design

<p align="center">
  <img src="renders/exploded.png" width="90%" alt="NekoRover v6.0 exploded teardown showing all 23 internal components" />
</p>

The enclosure splits horizontally into a matte black lower chassis base and a matte white upper shell joined by four bottom M2.5 × 8 mm screws. A single flush front faceplate (`04_visor_bezel_BLACK.stl`) houses both the 1.69" IPS display (33.0 × 28.4 mm visible window) and the upper optical bay for the OV2640 camera and VL53L0X ToF sensor.

The ESP32-S3-CAM mounts lengthwise on the internal deck so the bundled 20 mm camera ribbon reaches the front visor in roughly 11 mm without an extension cable. Both cliff IR boards slide into 10.8 mm guide channels along the bottom center corridor, and the rear panel provides external access to the USB-C charging port, charge status LED, SPDT power switch, and a single-screw battery door.

All six printable meshes (v6.0, rebuilt against exact RoboticsBD SKU specs) were audited across all 34 modeled parts (23 hardware components, 6 STLs, acrylic visor, and 4 wheels — 557 checked pairs) with 0 non-manifold edges, 1 solid island per STL, and 0.000 mm³ interference ([cad/fit_audit.json](cad/fit_audit.json)). The interactive Rev 6.7 showcase model adds real pin-accurate PCB silkscreens, 13 fasteners, a 7-resistor perfboard carrier (`3× 15 kΩ` VBAT divider, `3× 15 kΩ` cliff ladder, `1× 220 Ω` LED), and 57 routed wires verified for 0 collisions across both assembled and exploded states ([cad/wire_audit.json](cad/wire_audit.json), [cad/exploded_audit.json](cad/exploded_audit.json)).

## 3D printed parts

All four wheels are off-the-shelf 44 × 18 mm rubber tires (3PI miniQ, 3 mm D-shaft), so only six parts need to be printed. Every STL is pre-oriented flat on Z = 0 for FDM printing in PLA+ at 0.20 mm layer height and 3 walls.

| # | Part | Color | Infill | Bounding Box (W × D × H) |
| :-: | :--- | :---: | :---: | :--- |
| 1 | [stl/01_chassis_base_BLACK.stl](stl/01_chassis_base_BLACK.stl) | Black | 20% | 84.0 × 107.3 × 17.9 mm |
| 2 | [stl/02_upper_shell_WHITE.stl](stl/02_upper_shell_WHITE.stl) | White | 20% | 83.6 × 108.3 × 58.0 mm |
| 3 | [stl/03_battery_door_BLACK.stl](stl/03_battery_door_BLACK.stl) | Black | 20% | 59.2 × 31.3 × 2.2 mm |
| 4 | [stl/04_visor_bezel_BLACK.stl](stl/04_visor_bezel_BLACK.stl) | Black | 20% | 60.2 × 48.6 × 5.6 mm |
| 5 | [stl/05_internal_deck_GREY.stl](stl/05_internal_deck_GREY.stl) | Grey / Black | 20% | 67.2 × 70.0 × 19.9 mm |
| 6 | [stl/06_top_light_diffuser_WHITE.stl](stl/06_top_light_diffuser_WHITE.stl) | White | 10% | 31.2 × 6.8 × 4.1 mm |

## Bill of materials

### Electronics and drive

- 1× ESP32-S3-CAM N16R8 development board (57 × 28 mm, with 20 mm OV2640 camera)
- 1× 1.69" ST7789V2 TFT IPS display (240 × 280, 8-pin SPI)
- 4× N20 DC 6V 200RPM mini metal-gear motors (3 mm D-shaft)
- 4× 44 × 18 mm N20 rubber wheels (3PI miniQ, 3 mm D-shaft)
- 1× DRV8833 dual DC motor driver (left pair and right pair wired in parallel)
- 1× Mini MP1584EN DC-DC 5V buck converter (22.2 × 17 mm; verify `5.00 V ± 0.05 V` before wiring ESP32-S3)
- 1× 2S 8.4V Type-C 2A lithium battery charging board
- 2× 3.7V 600mAh 25C LiPo pouch (`802540`, `RBD-1073`) + 1× 2S 5A round BMS (`RBD-3448`, wired in series for `7.4V / 8.4V`)
- 1× SPDT mini slide switch (3.0 mm pin spacing)
- 1× 1000µF 50V electrolytic capacitor (5V rail buffer)
- 1× VL53L0X laser Time-of-Flight ranging sensor
- 1× GY-521 MPU6050 6-DOF IMU module (optional, RBD-0104; shares `GPIO 19/20` with VL53L0X, solder wires directly without pin headers)
- 2× TCRT5000 infrared line/cliff tracker modules (42 × 10 × 10 mm, `RBD-0693`)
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

1. Place all four N20 motors into the cradles in `01_chassis_base_BLACK.stl` and slide both cliff IR boards into the 10.8 mm center guide channels.
2. Fasten `05_internal_deck_GREY.stl` across the four motor cradles using 8× M2 × 6 mm screws. Mount the DRV8833, MP1584EN buck, MAX98357A amp, and horizontal 1000µF capacitor on the deck. If using the optional GY-521 MPU6050, solder four thin wires directly to `VCC` (`5V`), `GND`, `SCL` (`GPIO 20`), and `SDA` (`GPIO 19`) without header pins and stick it flat in the empty front-right bay with 1–2 mm double-sided foam tape. Seat the ESP32-S3-CAM lengthwise in the upper rails and flash the firmware over the `UART` USB-C port.
3. Invert `02_upper_shell_WHITE.stl` and install `06_top_light_diffuser_WHITE.stl`, the two WS2812B LEDs, the INMP441 mic, the TTP223 touch sensor, the 3W speaker between the roof stops, the 2S Type-C charger board, and the SPDT slide switch. Lower the shell onto the chassis base and secure it with 4× M2.5 × 8 mm screws from underneath.
4. Seat the 1.69" IPS display into the rear guide rails of `04_visor_bezel_BLACK.stl` together with the OV2640 camera and VL53L0X sensor. Route the 20 mm camera ribbon into the ESP32-S3-CAM and connect the display harness through the front opening, then press the bezel flush into the shell.
5. Press the four 44 mm rubber wheels onto the N20 D-shafts, tuck the insulated `2× RBD-1073` 25C LiPo pack and `RBD-3448` 2S 5A BMS (angled in the side pocket) into the rear bay, and close `03_battery_door_BLACK.stl` with 1× M2 × 6 mm screw.

## Firmware and flashing

The ESP32-S3 firmware (`v1.4`) lives in [`firmware/`](firmware/) and builds with PlatformIO (`pioarduino` / ESP-IDF 5.3). It splits work across both cores so networking and AI never stall driving or expressions: Core 1 runs the 100 Hz safety and motor loop, 60 Hz display renderer, and 50 Hz behavior brain, while Core 0 handles Wi-Fi, BLE, HTTP/WebSocket servers, ESP-SR voice recognition, and TFLite Micro person detection. It builds cleanly at 29.3% RAM and 65.1% flash, and passes 39/39 native C++ host-simulation checks in `firmware/sim/` (motor, safety sensors, IMU, auth, protocol, renderer, and concurrency modules linked; audio, camera, and BLE stubbed).

Flash over the `UART` USB-C port with the SPDT power switch turned OFF (no `uploadfs` step is needed):

```powershell
cd firmware
pio run -e nekorover_s3_n16r8 -t upload
.\flash_voice_models.ps1 -Port COMx
```

The second command flashes the offline ESP-SR voice models to `0xC90000` and only needs to be run once.

Check [`WIRING.md`](WIRING.md) for the 17-pin wiring map and multimeter checklist, [`PROTOCOL.md`](PROTOCOL.md) for the Wi-Fi and BLE API, the [interactive 3D assembly manual](https://samju25.github.io/NekoRover/) for step-by-step build and pinout inspection, and the [interactive 3D simulator](https://samju25.github.io/NekoRover/simulator.html) to test expressions, voice clips, and desk roaming in a browser. A Flutter companion app (covering BLE offline driving, Wi-Fi FPV, calibration, and OTA) and a cloud AI voice chat bridge on top of the existing Port 82 `/api/mic` and `/api/tts` endpoints are planned next.

## Repository layout

```text
├── index.html                          # Interactive 3D assembly manual & pinout reference (GitHub Pages)
├── simulator.html                      # Interactive 3D expression bench & desk-roam simulator
├── WIRING.md                           # Exact 17-GPIO hardware wiring and resistor ladders
├── PROTOCOL.md                         # Unified Wi-Fi + BLE GATT API for Flutter app
├── assets/                             # Shared 16-expression cyan sprite sheets and 12 offline WAV voice clips
├── firmware/                           # PlatformIO ESP32-S3 v1.4 firmware (Cores 0 & 1)
│   └── flash_voice_models.ps1          # One-time ESP-SR WakeNet+MultiNet flasher (0xC90000)
├── cad/
│   ├── build_printable_stls.py         # Parametric Blender script for the 6 STLs and fit audit
│   ├── build_showcase.py               # Parametric Blender script for .blend, .glb, harness & renders
│   ├── hw_parts_realistic.py           # Detailed PCB, fastener, resistor-carrier & wire harness geometry
│   ├── gen_hw_textures.py              # Pin-accurate PCB silkscreen and component texture generator
│   ├── neko_rover_assembly.blend       # Full internal assembly with hardware, fasteners & harness
│   ├── neko_rover_showcase.blend       # Exterior studio scene
│   ├── neko_rover_cad.glb              # 3D CAD preview model (mm, Z-up)
│   ├── neko_rover_web.glb              # 3D web model (meters, Y-up, Basis + Exploded morphs)
│   ├── part_callouts.json              # 24-part callout positions and metadata for index.html
│   ├── fit_audit.json                  # Automated manifold and all-pairs overlap report
│   ├── wire_audit.json                 # 57-wire collision audit (assembled + exploded)
│   └── exploded_audit.json             # Exploded-state clearance and floor-clip audit
├── stl/                                # 6 FDM-ready STL files oriented flat on Z = 0
└── renders/                            # Studio turnaround, expression sheet & exploded views
```
