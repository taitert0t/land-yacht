# Land Yacht — Hardware Overview

## Core Philosophy
- One board per sensor — non-negotiable for OTA, toolchain, and documentation consistency
- Off-the-shelf hardware only — no proprietary lock-in
- Flash once with universal credentials — never change in production
- Solar out of scope — builders with serious solar have Victron etc.

## Deployed / Working Nodes

| Node | Board | Display | Notes |
|---|---|---|---|
| Brain (wroom) | ESP32-S3-WROOM-1 devkit | None (headless) | `modules/wroom-node` — fleet MQTT broker (PicoMQTT), LandYacht AP, captive-portal setup, config distribution, tiered data logging |
| CYD Dashboard | ESP32-2432S028 | ILI9341 320x240 touch | `modules/cyd-dashboard-lvgl` — LVGL 9, dual-resolution, deployed and live; XPT2046 touch on HSPI |
| BMS | XIAO ESP32-C3 | None (headless) | `modules/bms-node` — JK BMS over BLE (connect-and-probe), publishes SOC/volts/amps/cells |
| Fuel | TTGO T-Display | ST7789V 1.14" | Resistive sender GPIO32, 10Ω empty / 90Ω full / 100Ω pullup, fill mode GPIO13 |
| Gyro | XIAO ESP32-C3 | None (headless) | MPU6050 I2C SDA=D7(GPIO20) SCL=D10(GPIO10), duty-cycled leveling with per-axis zeroing |

## Planned Nodes

| Node | Board | Purpose |
|---|---|---|
| Tank x2 (fresh/gray) | XIAO ESP32-C3 + ultrasonic | **Scaffold built** (`modules/water-node`, one codebase two envs); sensor stubbed, parts pending |
| Shunt ("power") | XIAO ESP32-C3 + INA226 | **Scaffold built** (`modules/shunt-node`); stub data, 300A/75mV shunt pending |
| Shore power | PC817 optocoupler | AC detection, shares shunt node board |
| Temp x4 | XIAO ESP32-C3 + SHT31 | 4 zones: tempa/b/c/d |
| Door servo | ESP32-C3 SuperMini | GX-QY3240MG servo at 330Hz |

_(`modules/hub-node` — the XIAO-C3 hub prototype — is a superseded prototype; the brain above replaced it.)_

## Key Hardware Lessons Learned

- Full-screen sprite (150KB) fails on CYD after WiFi init — heap fragmentation. Use direct TFT draw with selective tile redraw
- XIAO ESP32-C3 D8/D9 have boot-state issues — avoid for I2C
- XIAO ESP32-C3 dedicated I2C pins are D4(SDA/GPIO6) and D5(SCL/GPIO7) — but D7/D10 used for wiring convenience on current gyro node
- MPU6050 runs hot if overheated during soldering — LED on doesn't confirm IC health
- SOT-23 components on MPU6050 breakout are fragile under heat
- Test screen before soldering any connections (learned from TTGO fuel node incident)
- TTGO T-Display: NEVER use `tft.writecommand(0x28)` — permanently bricks display. Use `analogWrite(4,0)` for backlight off
- CYD backlight: use `analogWrite(PIN_BL, level)` — not ledcWrite or digitalWrite
- ESP32-S3-WROOM-1 has separate USB and UART ports — use USB for flashing

## PCB Design (Planned)
- **Manufacturer:** JLCPCB ($2 for 5 boards)
- **Design tool:** EasyEDA (browser-based, integrates with JLCPCB)
- **Community files:** OSHWHub for XIAO project files to adapt
- **First board:** Gyro-specific XIAO ESP32-C3 + MPU6050
- **Power:** USB-C (XIAO has onboard regulator)
- **Mounting:** Via enclosure, not PCB holes
- **Enclosure:** 3D printed — JLCPCB prints cases too

## Open Questions
- BLE wake for gyro node — deferred to v2
- Gyro calibration via MQTT command — deferred until after camping trip
- Gyro mounting orientation — natural zero is component-side up
- Enclosure strategy — 3D printed vs potted epoxy
- Generic sensor node PCB (XIAO + I2C header) — deferred until after gyro board
- CYD credential screen (touchscreen WiFi setup) — critical for commercial product

## Power Notes
- XIAO ESP32-C3: 80–160mA with WiFi active, under 0.5W
- Gyro node wired to 12V house power — always-on acceptable
- Van battery impact of always-on XIAO: ~1–2Ah per night — negligible

## Required Libraries
Install via Arduino Library Manager or PlatformIO `lib_deps`:

| Library | Source | Used By |
|---|---|---|
| Adafruit BusIO | Arduino Library Manager | Adafruit sensor deps |
| Adafruit GFX Library | Arduino Library Manager | OLED / display drivers |
| Adafruit MPU6050 | Arduino Library Manager | Gyro node |
| Adafruit SSD1306 | Arduino Library Manager | OLED display nodes |
| Adafruit Unified Sensor | Arduino Library Manager | Adafruit sensor deps |
| ArduinoJson | Arduino Library Manager | MQTT payloads |
| DHT sensor library | Arduino Library Manager | Temp/humidity nodes |
| ESP32Servo | Arduino Library Manager | Door servo node |
| LovyanGFX | GitHub: lovyan03/LovyanGFX | CYD dashboard (alt driver) |
| PubSubClient | Arduino Library Manager | MQTT on all nodes |
| TFT_eSPI | Arduino Library Manager | CYD dashboard (primary driver) |
| U8g2 | Arduino Library Manager | OLED fallback |
| XPT2046_Touchscreen | Arduino Library Manager | CYD touch input |

**Note:** TFT_eSPI requires manual `User_Setup.h` configuration for the CYD board — copy from `modules/cyd-dashboard/` if it exists, or use the CYD preset (ILI9341 240x320, HSPI for touch).

## Docs
- [Data Logging](docs/data-logging.md)
- [Battery Monitoring](docs/battery-monitoring.md)
- [Lighting Controls](docs/lighting-controls.md)
- [OTA Implementation](docs/ota-implementation.md)
- [Mobile Dashboard](docs/mobile-dashboard.md)
