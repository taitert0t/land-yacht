# Land Yacht — Node Registry

The fleet, as brought up on real hardware **2026-07-10** (bench-brain mode, `LY_TEST_MODE 3`
— fleet cut over to the wroom brain's broker 2026-07-11).

> **Track nodes by their mDNS name, not their IP.** The `.local` names are stable;
> the IPs are DHCP and can change. Every node also self-reports its current IP in
> its MQTT heartbeat (`landyacht/system/heartbeat`), so the broker feed is always
> the live source of truth. To see it live:
> `mosquitto_sub -h <brain-ip> -t 'landyacht/system/heartbeat' -v`

| Node | mDNS name | Role | Board | First-flash env (USB) | OTA env (WiFi) |
|------|-----------|------|-------|-----------------------|----------------|
| **bms**  | `landyacht-bms.local`  | JK BMS → battery data | XIAO ESP32-C3 (USB-C) | `pio run -e bms -t upload` | `pio run -e bms_ota -t upload` |
| **cyd**  | `landyacht-cyd.local`  | Touchscreen dashboard | CYD ESP32-2432S028 (micro-USB **data**) | `pio run -e cyd -t upload` | `pio run -e cyd_ota -t upload` |
| **fuel** | `landyacht-fuel.local` | Diesel tank level | TTGO T-Display (micro-USB **data**) | `pio run -e fuel -t upload` | `pio run -e fuel_ota -t upload` |
| **gyro** | `landyacht-gyro.local` | Leveling (pitch/roll) | XIAO ESP32-C3 (USB-C) | `pio run -e gyro -t upload` | `pio run -e gyro_ota -t upload` |
| **wroom** | `landyacht-wroom.local` | hub/brain — LIVE: fleet cut over (mode 3); production AP cutover (mode 0) pending | ESP32-S3-WROOM-1 devkit (USB-C native, 8MB flash + 8MB PSRAM) | `pio run -e wroom -t upload` | `pio run -e wroom_ota -t upload` |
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
- **Fleet broker = the brain:** the wroom runs the fleet's PicoMQTT broker at its LAN
  IP `:1883` (mode 3; production: 192.168.4.1:1883 on the LandYacht AP). Mac Mosquitto
  is retired to spectator/rollback duty only. NOTE: PicoMQTT ignores retained messages
  and LWT wills (QoS 0 only) — decided (DECISIONS §1): stay on PicoMQTT, liveness is
  heartbeat-age based.
- **Before a trip:** flip `LY_TEST_MODE` 3 → 0 (van AP + brain broker at 192.168.4.1), then re-flash/OTA each node.
