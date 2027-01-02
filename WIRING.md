# NekoRover 4WD — Pin-to-Pin Wiring & Power Guide

This guide covers the **exact 17/17 conflict-free wiring** for the **ESP32-S3-CAM N16R8** (RoboticsBD `RBD-2789` / Freenove dual USB-C board with onboard `OV2640` and 8 MB Octal PSRAM). Zero extra parts are needed beyond the ordered BOM.

---

## 1. Critical Rules Before Soldering

1. **Adjust Mini MP1584EN to exact `5.00 V` FIRST:** Power the MP1584EN from the 2S battery and turn the trimmer pot with a multimeter connected *before* wiring the ESP32-S3 or MAX98357A.
2. **Power `DRV8833 VM` directly from `2S VBAT` (`7.4–8.4 V`, AFTER the SPDT switch):** Do **not** power the motors from the 1.5 A MP1584EN 5V buck (stall peaks would brown out the ESP32-S3). Firmware caps motor PWM at `70%` (`≤ 5.88 V` RMS) for the 6V N20 motors.
3. **Power `2× TCRT5000` cliff IR modules from `3.3 V` (NOT `5 V`):** Their `DOUT` pins connect to ESP32-S3 ADC1 and must never exceed `3.3 V`.
4. **Flash strictly via the `UART` USB-C port (`GPIO 43/44`):** Leave the second `OTG` USB-C port (`GPIO 19/20`) permanently unplugged during normal use (it is reclaimed for `VL53L0X` I2C).
5. **Keep the Micro-SD card slot empty:** `GPIO 38, 39, 40` are reclaimed for ST7789V2 SPI and MAX98357A audio.

---

## 2. Power Distribution Architecture

```text
[2× RBD-1073 3.7V 600mAh 25C LiPo] ──► [RBD-3448 2S 5A Round BMS (B+/BM/B-)]
                                                │
                                          P+ / P- (7.4V–8.4V)
                                                ├──► RBD-3162 2S Type-C 2A Charger (B+/B-)
                                                └──► [SPDT Slide Switch] ──► VBAT+ (7.4V–8.4V)
                                                                                 │
                                                                                 ├──► DRV8833 VM / VCC (Motors)
                                                                                 ├──► 2S Battery Divider (3× 15kΩ -> GPIO 1)
                                                                                 └──► Mini MP1584EN Buck IN+
                                                                                             │
                                                                                      OUT+ (5.00 V) ──┬── [1000µF 50V Cap + / -]
                                                                                                      ├──► ESP32-S3 5V Pin
                                                                                                      ├──► MAX98357A VIN
                                                                                                      ├──► GY-521 MPU6050 VCC (onboard 3.3V LDO)
                                                                                                      └──► 2× WS2812B VCC (5V)

ESP32-S3 3.3V Pin ──► ST7789V2 VCC & BLK, DRV8833 EEP, VL53L0X VCC,
                      INMP441 VDD, 2× TCRT5000 VCC, TTP223 VCC

Star Ground (GND) ──► Tie Battery-, Buck GND, 1000µF-, ESP32 GND, DRV8833 GND,
                      MAX98357A GND, ST7789V2 GND & CS, INMP441 GND & L/R,
                      VL53L0X GND, GY-521 MPU6050 GND, 2× TCRT5000 GND,
                      TTP223 GND, WS2812B GND together.
```

---

## 3. Resistor Networks (Uses 6× 15 kΩ + 1× 220 Ω From Ordered Pack)

### A. 2S Battery Voltage Divider (`3× 15 kΩ` → `GPIO 1`)
```text
VBAT+ (AFTER SPDT Switch) ──[ 15kΩ ]──[ 15kΩ ]──┬──► ESP32-S3 GPIO 1 (ADC1_CH0)
                                                │
                                             [ 15kΩ ]
                                                │
                                               GND
```
- `8.40 V (100%)` → `2.80 V` · `6.40 V (0%)` → `2.13 V` · Quiescent draw: `0.19 mA` (0 µA when switch is OFF).

### B. Dual Cliff IR Asymmetric Ladder (`3× 15 kΩ` → `GPIO 2`)
```text
TCRT5000 Left  DOUT ──[ 15kΩ ]─────────┬──► ESP32-S3 GPIO 2 (ADC1_CH1)
                                       │
TCRT5000 Right DOUT ──[ 15kΩ ]──[ 15kΩ ]┘   (30kΩ series)
```
- Safe (both see floor): `~0.10 V` · Right Cliff: `~0.97 V` · Left Cliff: `~1.85 V` · Both Cliffs: `~3.30 V`.

### C. WS2812B Data Protection (`1× 220 Ω` → `GPIO 48`)
```text
ESP32-S3 GPIO 48 ──[ 220Ω ]──► LED #1 DIN  |  LED #1 DOUT ──► LED #2 DIN
```

---

## 4. Complete 17/17 GPIO Pin-to-Pin Table

| ESP32-S3 GPIO | Connected Module | Module Pin | Notes |
| :---: | :--- | :--- | :--- |
| **`GPIO 0`** | `1.69"` ST7789V2 IPS | `DC` (RS) | High-Z CMOS input; boot-safe |
| **`GPIO 1`** | 2S Battery Divider | Center tap | `30kΩ / 15kΩ` divider (`ADC1_CH0`) |
| **`GPIO 2`** | `2×` TCRT5000 Ladder | Ladder node | `15kΩ` Left + `30kΩ` Right (`ADC1_CH1`) |
| **`GPIO 3`** | INMP441 Mic | `SD` | Tie INMP441 `L/R` → `GND` |
| **`GPIO 14`** | TTP223 Touch | `I/O` | Active HIGH roof touch |
| **`GPIO 19`** | VL53L0X ToF + GY-521 MPU6050 | `SDA` | Shared `Wire1` (`0x29` + `0x68`, keep OTG USB-C unplugged) |
| **`GPIO 20`** | VL53L0X ToF + GY-521 MPU6050 | `SCL` | Shared `Wire1` (`0x29` + `0x68`, keep OTG USB-C unplugged) |
| **`GPIO 21`** | MAX98357A + INMP441 | `LRC` + `WS` | Shared full-duplex I2S Word Select |
| **`GPIO 38`** | `1.69"` ST7789V2 IPS | `SDA` (MOSI) | Keep Micro-SD slot empty |
| **`GPIO 39`** | `1.69"` ST7789V2 IPS | `SCL` (SCLK) | Keep Micro-SD slot empty |
| **`GPIO 40`** | MAX98357A Amp | `DIN` | Keep Micro-SD slot empty; leave `GAIN` floating (9 dB) |
| **`GPIO 41`** | DRV8833 Motor Driver | `BIN1` | Right motor pair (front-right + rear-right in parallel) |
| **`GPIO 42`** | DRV8833 Motor Driver | `BIN2` | Right motor pair |
| **`GPIO 45`** | DRV8833 Motor Driver | `AIN1` | Left motor pair (front-left + rear-left in parallel); boot-safe |
| **`GPIO 46`** | DRV8833 Motor Driver | `AIN2` | Left motor pair; boot-safe |
| **`GPIO 47`** | MAX98357A + INMP441 | `BCLK` + `SCK` | Shared full-duplex I2S Bit Clock (keep wires `< 10 cm`) |
| **`GPIO 48`** | `2×` WS2812B LED Bar | `DIN` | Through `220 Ω` series resistor (shared with onboard RGB LED, mirrors LED #1) |
| **`EN / RST`** | `1.69"` ST7789V2 IPS | `RES` | Synced hardware reset |
| **`3.3V`** | ST7789V2 / DRV8833 | `BLK`, `EEP` | Tie `ST7789 BLK` & `DRV8833 EEP` to `3.3V` |
| **`GND`** | ST7789V2 / INMP441 | `CS`, `L/R` | Tie `ST7789 CS` & `INMP441 L/R` to `GND` |

### Forbidden GPIOs (Never Connect)
- **`GPIO 4–13, 15–18`**: Hardwired to onboard `OV2640` camera.
- **`GPIO 26–37`**: Internal QIO Flash (`26–32`) and 8 MB Octal PSRAM (`33–37`).
- **`GPIO 43, 44`**: Dedicated `UART` USB-C flashing & serial monitor.

---

## 5. Pre-Power-On Multimeter Checklist

1. Continuity check: `VBAT+` to `GND`, `5V` to `GND`, `3.3V` to `GND` — verify **no dead shorts**.
2. Disconnect ESP32-S3, power battery + MP1584EN, verify buck output = **`5.00 V ± 0.05 V`**.
3. Verify `GPIO 1` battery divider output = **`≤ 2.85 V`** with battery connected.
4. Verify both `TCRT5000` `VCC` pins measure **`3.3 V`** (not `5 V`).
5. **TCRT5000 Potentiometer Calibration:** Place NekoRover flat on your desk and adjust both blue sensitivity pots until `GPIO 2` reads **`< 0.50 V`** on the desk, and jumps to **`~0.97 V`** (right lifted), **`~1.85 V`** (left lifted), or **`~3.30 V`** (both lifted).
6. **GY-521 MPU6050 (`RBD-0104`) Mounting:** Do **not** solder vertical pin headers — solder 4 thin wires directly to `VCC` (`5V`), `GND`, `SCL` (`GPIO 20`), and `SDA` (`GPIO 19`), leave `AD0/XDA/XCL/INT` unconnected, and mount flat on the empty **Front-Right bay of `05_internal_deck`** (mirror side of `MAX98357A`) using 1–2 mm double-sided foam tape (damps N20 gear vibration).
7. **Safe UART Flashing & `GPIO 0` Strapping Check:** Turn the **SPDT power switch OFF** (prevents USB-5V vs MP1584EN back-feed and bench motor spin) and verify `GPIO 0 (TFT_DC)` measures **`>= 2.5 V`** with `ST7789V2` wired (if a breakout board has an onboard pull-down on `DC`, add a `4.7–10 kΩ` pull-up to `3.3 V` so ESP32-S3 boots normally instead of entering Download Mode). Plug USB-C into the **`UART`** port (not `OTG`), run `pio run -e nekorover_s3_n16r8 -t upload`, then run `firmware\flash_voice_models.ps1 -Port COMx` once to flash offline ESP-SR voice models to `0xC90000`!
