# Land Yacht — Node Registry

The fleet, as brought up on real hardware **2026-07-10** (bench mode, `LY_TEST_MODE 2`).

> **Track nodes by their mDNS name, not their IP.** The `.local` names are stable;
> the IPs are DHCP and can change. Every node also self-reports its current IP in
> its MQTT heartbeat (`landyacht/system/heartbeat`), so the broker feed is always
> the live source of truth. To see it live:
> `mosquitto_sub -h <mac-ip> -t 'landyacht/system/heartbeat' -v`

| Node | mDNS name | Role | Board | First-flash env (USB) | OTA env (WiFi) |
|------|-----------|------|-------|-----------------------|----------------|
| **bms**  | `landyacht-bms.local`  | JK BMS → battery data | XIAO ESP32-C3 (USB-C) | `pio run -e bms -t upload` | `pio run -e bms_ota -t upload` |
| **cyd**  | `landyacht-cyd.local`  | Touchscreen dashboard | CYD ESP32-2432S028 (micro-USB **data**) | `pio run -e cyd -t upload` | `pio run -e cyd_ota -t upload` |
| **fuel** | `landyacht-fuel.local` | Diesel tank level | TTGO T-Display (micro-USB **data**) | `pio run -e fuel -t upload` | `pio run -e fuel_ota -t upload` |
| **gyro** | `landyacht-gyro.local` | Leveling (pitch/roll) | XIAO ESP32-C3 (USB-C) | `pio run -e gyro -t upload` | `pio run -e gyro_ota -t upload` |
| **wroom** | `landyacht-wroom.local` | hub/brain — BENCH phase: local PicoMQTT broker :1883 + van AP; fleet still on Mac Mosquitto (cutover pending) | ESP32-S3-WROOM-1 devkit (USB-C native, 8MB flash + 8MB PSRAM) | `pio run -e wroom -t upload` | `pio run -e wroom_ota -t upload` |
| **fresh** | `landyacht-fresh.local` | Fresh tank level (scaffold — not built/flashed; parts pending) | XIAO ESP32-C3 (USB-C) | `pio run -e water_fresh -t upload` | `pio run -e water_fresh_ota -t upload` |
| **gray** | `landyacht-gray.local` | Gray tank level (scaffold — not built/flashed; parts pending) | XIAO ESP32-C3 (USB-C) | `pio run -e water_gray -t upload` | `pio run -e water_gray_ota -t upload` |
| **power** | `landyacht-shunt.local` | Battery shunt (INA226) (scaffold — not built/flashed; parts pending) | XIAO ESP32-C3 (USB-C) | `pio run -e shunt -t upload` | `pio run -e shunt_ota -t upload` |

_(Last-seen IPs 2026-07-10, informational only: bms .196, cyd .159, fuel .100, gyro .171, wroom .156 (as of 2026-07-11) on the 192.168.8.x home net.)_

## Notes
- **OTA (wireless updates)** work once a node has been flashed **once over USB** with
  the current firmware (which includes `LandYachtNet`'s ArduinoOTA). The dev machine
  must be on the same network as the node. OTA password = `LY_OTA_PASS` in
  `shared/LandYachtNet/src/secrets.h` (must match each `*_ota` env's `--auth`).
- The **micro-USB nodes (cyd, fuel)** need a micro-USB cable that carries **data**
  (many are charge-only). On the CYD the USB-C port is **power-only** — flash via micro-USB.
- **Bench broker:** Mosquitto on the Mac (`listener 1883 0.0.0.0`, `allow_anonymous true`),
  reachable at the Mac's LAN IP (matches `MQTT_HOST` in shared secrets, mode 2).
- **wroom broker (bench):** the wroom runs its own PicoMQTT broker at its LAN IP :1883
  (production: 192.168.4.1:1883 on the LandYacht AP). NOTE: PicoMQTT ignores retained
  messages and LWT wills (QoS 0 only) — the fleet's retained-status pattern won't
  persist on it; decide before cutover.
- **Before a trip:** flip `LY_TEST_MODE` 2 → 0 (van AP + hub broker), then re-flash/OTA each node.
