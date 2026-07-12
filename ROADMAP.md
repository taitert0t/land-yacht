# Land Yacht — Development Roadmap
_Drafted 2026-07-02 from full-repo review. Supersedes the phase table in SESSION_START.md; keeps the same phase intent but adds the hub node and the hardware (PCB + enclosure) tracks._

---

## North Star

An inexpensive, no-internet-required camper-van sensor product:
- One ESP32 board per sensor, publishing MQTT. No node depends on another being alive.
- **Core tier has no Raspberry Pi** — local MQTT broker on a ~$5 ESP32 hub node.
- Pi is an optional **Pro tier** (cameras, InfluxDB/Grafana history, HA).
- Custom LVGL touchscreen dashboard is the product differentiator.
- Ship path: custom carrier PCBs + 3D-printed enclosures, JLCPCB fab.

## Current State (verified 2026-07-02)

**Working / built:**
- `shared/LandYachtNet/` — genuinely non-blocking WiFi+MQTT manager, auto-reconnect, auto-heartbeat (`landyacht/system/heartbeat`, 30s), TLS behind `LY_USE_TLS` compile flag, `secrets.h` pattern (gitignored, confirmed). This is good code — keep it as the backbone.
- `gyro-node` and `landyacht_fuel_node` converted to PlatformIO (`src/main.cpp` canonical), both previously compiled green. Brick command removed from fuel `src/`, MPU-absent hang fixed, TLS bug fixed via shared lib.
- `brain/` mock broker (Mosquitto) — superseded 2026-07-11: the real brain is **`modules/wroom-node/` fw 0.4.2** (ESP32-S3, PicoMQTT broker live with the whole fleet on it, van AP, captive-portal config, data logging); Mac Mosquitto retired to spectator/rollback.
- CYD dashboard v0.2 (`landyacht_cyd_tft.ino`) deployed and working, but carries known bugs (no NTP, wake-tap falls through to buttons, no touch debounce → REBOOT spam, TEST_MODE doesn't gate creds).

**Critical risks (fix before any new development):**
1. **NOTHING from Phase 0 is committed.** `shared/`, both PlatformIO conversions, `brain/`, `website/`, SESSION_START.md are all untracked; the credential redactions are uncommitted working-tree edits. This is the exact failure mode that lost the first PlatformIO migration.
2. The **stale superseded `.ino` files still contain the original bugs** — fuel `.ino` still has `tft.writecommand(0x28)` (the TTGO brick command) at `sleepScreen()`, gyro `.ino` still has the plain-socket-vs-8883 TLS bug and blocking connect loops. The tracked gyro file in git is the *buggy pre-conversion version*.
3. SSID (`<home-ssid>`), HiveMQ hostname, and MQTT username are still in tracked files (passwords are redacted; these should go to `secrets.h` too).
4. Personal eNom billing PDFs are sitting in the repo root.

---

## Phase Map (dependency order)

```
P0 Lockdown ──► P1 LVGL Dashboard ──► P3 Battery ──► P4 Sensor polish ──► P5 OTA & fleet ops
      │              │
      └──► P2 Hub Node (local broker) ── feeds every later phase
      │
      └──► H-track (PCBs)  ──► E-track (enclosures)   [parallel, gated by P0]
```

P1 and P2 can interleave (LVGL work happens in the SDL simulator on the Mac; hub work is hardware). H/E hardware tracks run in parallel from Phase 0 onward — order boards early, iterate while firmware phases proceed, since fab shipping (1–2 weeks) is the natural bottleneck.

---

## Phase 0 — Foundation Lockdown (1–2 sessions, do first)

**Goal:** nothing lose-able, nothing brick-able, end-to-end MQTT proven locally.

0.1 **Commit everything to private `origin`** (in this order so history is clean):
   - Move eNom PDFs out of the repo (e.g., `~/Documents/land-yacht-admin/`).
   - Delete or move the superseded `.ino` sketches (`modules/gyro-node/LY_Gyro_Node.ino`, the fuel `.ino`) to `legacy/` — they must not remain the tracked "canonical" versions while containing the brick command and TLS bug. `src/main.cpp` is canonical.
   - Archive old bench sketches (`diesel-gauge/Working_Diesel_Gauge.ino`, `tank-gauges/Tank_Gauge_Stabilized.ino`) → `sandbox/`.
   - Commit: `.gitignore`, `shared/`, `modules/gyro-node/{src,platformio.ini}`, `modules/landyacht_fuel_node/`, `brain/`, `website/`, `SESSION_START.md`, this file.
   - Move remaining SSID/broker-host/username literals into `secrets.h` before committing the CYD sketches.

0.2 **Shared lib hardening** (small, high leverage):
   - Add MQTT **Last Will**: retained `landyacht/<node>/status` = `online`/`offline`. Right now a dead node just silently stops heartbeating; LWT gives the dashboard instant, correct stale-data marking.
   - `setBufferSize(512)` explicitly (documents the contract; BMS payloads in P3 will exceed 256B default).
   - Add `FW_VERSION` constant published in heartbeat — needed for OTA fleet management later.

0.3 **Stand up the mock brain**: `brew install mosquitto` (fastest, no Docker), run with `brain/mosquitto/config/mosquitto.conf`. Point gyro-node's `secrets.h` at the Mac's IP, confirm heartbeat + `gyro/level` arrive (`mosquitto_sub -t 'landyacht/#' -v`).

0.4 **Hardware parity flash**: flash gyro + fuel `src/` builds on the bench; confirm sensor math matches pre-migration behavior. (Sensor math was intentionally unchanged — this is the verification step.)

0.5 **Partition table now, OTA later**: both nodes sit at ~84–86% of the default single-app partition — OTA needs two app slots. Set `board_build.partitions = min_spiffs.csv` (or a custom two-app CSV) in both `platformio.ini` files *now*, and check the builds still fit. Doing this later forces a re-layout right when OTA work starts.

0.6 ~~Convert `door-servo` to PlatformIO~~ — on inspection it's a serial-only bench test (no WiFi/MQTT), so it was archived to `sandbox/` with the other bench sketches. The real MQTT door node is built fresh in Phase 4.

**Exit criteria:** `git status` clean; `pio run` green on all converted nodes with OTA-capable partitions; a live node publishing to local Mosquitto visible in `mosquitto_sub`; no brick command or TLS bug anywhere in tracked code.

---

## Phase 1 — CYD LVGL Dashboard Rebuild ✅ DONE

_As built: `modules/cyd-dashboard-lvgl` fw 1.3.0 live on hardware — LVGL 9, dual-resolution `ui_scale`, sim-first workflow, all screens incl. water fill/dump + history graphs._

**Goal:** replace the v0.2 TFT_eSPI sketch with an LVGL 9 app that is resolution-portable.

1.1 **LVGL SDL simulator on Mac first.** Build every screen in the simulator; flash to hardware only for integration passes. This is 10× iteration speed and removes flash-cycle risk.
1.2 Architecture rules (all learned the hard way, in the code review or hardware-lessons):
   - Partial buffer ~25KB, allocated **before** WiFi init (never the 150KB full-frame sprite).
   - Backlight via `analogWrite(PIN_BL=21)` only.
   - Screen layouts driven by a size table so the same screens run on 320×240 CYD now and the planned ~800×480 ESP32-S3 panel later. Test both sizes in the simulator from day one.
1.3 Screens: main grid, LEVEL, BATTERY (new — feeds from P3 topics), FUEL (with FILL MODE button + refresh — the fuel node already supports `fuel/command` fill_start/fill_stop and `fuel/request`; nothing uses them today), WATER, SYSTEM.
1.4 Fixes carried in from v0.2 bug list: call `configTime()` (NTP — or hub-published time once P2 lands, since no-internet is the design case); wake-tap consumes the touch (no fall-through to buttons); touch debounce/repeat-gate (kills REBOOT spam); creds via shared lib `secrets.h`; TEST_MODE gates only what it should.
1.5 Node liveness UI: use the P0.2 LWT `status` topics to grey out stale tiles.
1.6 Convert cyd-dashboard to PlatformIO in the process (platformio.ini + build_flags).

**Exit criteria:** all screens run in simulator at both resolutions; flashed CYD shows live data from local broker; 24h soak without heap degradation (`ESP.getFreeHeap()` logged on heartbeat).

---

## Phase 2 — Hub Node (kills the internet dependency) ✅ DONE

_As built: the brain = `modules/wroom-node` fw 0.4.2 (ESP32-S3, not a C3) — PicoMQTT broker LIVE with the fleet on it (mode 3), van AP, captive-portal setup interview, config store/distribution, tiered data logging. Mode-0 AP cutover pending._

**Goal:** dashboard works while boondocking with zero internet. This is product-fatal today; only Mac-Mosquitto masks it.

2.1 Hardware: plain ESP32 or ESP32-S3 devkit (~$5). Runs **PicoMQTT** broker + SoftAP `LandYacht` at `192.168.4.1:1883` — the fuel node's prod config was already written for exactly this target.
2.2 Migration is one `secrets.h` change per node (host/port/TLS already behind the shared lib — this was the point of the design).
2.3 Hub extras, in priority order (each is optional, don't block on them):
   - WebSocket listener → phone browser dashboard (replaces the Pi in `docs/mobile-dashboard.md` Phase 1).
   - HTTP firmware server from LittleFS/SD (replaces the Pi Flask server in `docs/ota-implementation.md`).
   - SD-card CSV ring-buffer logging (core-tier stand-in for the Pi InfluxDB stack in `docs/data-logging.md`).
2.4 **Rewrite the five `docs/*.md` for core-vs-pro**: every one currently assumes a Pi in the core. Battery doc path 2 (shunt node) and lighting doc port cleanly; OTA serving, batmon-ha, Influx/Grafana, and the mobile bridge move to the Pro-tier section.

**Exit criteria:** van-realistic bench: hub + gyro + fuel + CYD, router unplugged, everything works; power-cycle the hub and all nodes re-attach unaided.

---

## Phase 3 — Battery (top new feature) ✅ BMS HALF DONE

_As built: `modules/bms-node` fw 0.2.0 live — JK BMS over BLE (connect-and-probe), 4S/12V confirmed. Shunt node = scaffold only (`modules/shunt-node`, parts pending)._

3.1 **BMS node**: ESP32 + NimBLE → JK BMS over BLE → publishes SOC/V/I/cell voltages/temps. Constraint: JK BMS accepts one BLE client — phone app is locked out while the node is connected; consider a connect-on-interval poll cycle so the phone can grab slots.
3.2 **Shunt node**: XIAO ESP32-C3 + INA226 + 75mV/300A shunt in the main negative cable, *outside* the BMS fuse — true terminal current vs the BMS's claim. (Confirm inverter wattage before finalizing shunt rating; 300A/75mV is the safe 12V default.) ~$20 BOM. This node is also the natural home for shore-power detect (PC817) per README.
3.3 Topics: `landyacht/battery/bms` and `landyacht/battery/shunt` (keep both raw; let the dashboard reconcile). BATTERY screen from P1 consumes them.

**Exit criteria:** CYD BATTERY screen shows live SOC/V/I from both sources on the bench; values sanity-match a clamp meter.

---

## Phase 4 — Sensor Polish

- **Gyro**: EMA smoothing on pitch/roll (raw accel = jittery bubble), MQTT calibration command (`gyro/command` → store offsets in NVS). The absent-MPU hang, TLS bug, and wrong pin comment are already fixed in `src/`.
- **Fuel**: fill-mode end-to-end test with the P1 FILL button; replace the 10×`analogRead`+`delay(2)` sample burst with spread sampling if it ever matters.
- **New nodes** (each is a weekend now that the shared-lib pattern exists): temp ×4 (XIAO C3 + SHT31), tank ×2 (JSN-SR04T), door servo productionizing.

---

## Phase 5 — OTA & Fleet Ops ✅ DONE (ArduinoOTA path)

_As built: ArduinoOTA in LandYachtNet fleet-wide, `[env:<node>_ota]` per module, auth via `LY_OTA_PASS` env var, heartbeat carries fw+ip, rollback per `docs/ROLLBACK.md`. (HTTP-pull-from-hub variant not built — push OTA proved sufficient.)_

Deliberately last: it needs the P0.5 partition table, P2 hub firmware server, and `FW_VERSION` heartbeat already in place — after which it's small.
- ArduinoOTA (push from Mac) for the bench; HTTP-pull from hub for deployed nodes.
- Fleet page on hub/CYD SYSTEM screen: node, version, uptime, RSSI (all already in heartbeat).
- Rollback story: two-slot partitions + `esp_ota_mark_app_valid` after a successful MQTT connect.

---

# Hardware Track H — Custom PCBs (your pinch point)

**Strategy decision that de-risks everything: build *carrier boards*, not custom ESP32 boards.** A custom board with the ESP32 module/chip on it means RF keep-outs, antenna placement, USB circuitry, and cert exposure. A carrier that sockets a $5 XIAO on female headers means your PCB is just connectors, power, and a sensor — nearly impossible to get fatally wrong, and a dead board never strands the MCU. Ship carriers through rev B; only consider on-board modules (ESP32-C3 module is the easiest) if BOM cost at volume demands it.

### H0 — Decisions & setup (one evening)
- **Tool: EasyEDA** (Std is fine to start) — browser-based, LCSC parts library has ready-made XIAO symbols/footprints, one-click order to JLCPCB. (KiCad 9 is the open-source long-term option; migrate later if EasyEDA chafes. Don't start there — the integration friction is what makes PCBs feel hard.)
- **Fab: JLCPCB** — 2-layer, 1.6mm FR-4, HASL, any solder-mask color: ~$2/5 boards + ~1–2 wk shipping.
- Search **OSHWHub** for "XIAO ESP32C3 carrier" — start from a proven footprint rather than drawing pin 1 wrong.
- Repo: create `hardware/<board>/revA/` holding schematic PDF, gerber zip, BOM.csv, EasyEDA source JSON, and **STEP export** (feeds the enclosure track).

### H1 — Board 1: Gyro carrier, rev A (the learning board)
Scope it as a *soldering-jig replacement*, nothing clever:
- XIAO ESP32-C3 on 2×7 female headers (socketed, not soldered down).
- MPU6050 **breakout** socketed on a header row — rev A does not place the bare IC (the breakout's SOT-23 parts and the IC's heat sensitivity are known casualties; socketing sidesteps both).
- **I2C on the dedicated pins D4(SDA/GPIO6)/D5(SCL/GPIO7)** — the PCB is the moment to retire the non-standard D7/D10 wiring (one-line `Wire.begin` change).
- Power: 12V screw-terminal or JST-VH in → socketed **Mini560 5V buck module** → XIAO 5V pin. Plus: reverse-polarity P-FET (or even just a diode rev A), 500mA polyfuse, bulk cap. USB-C on the XIAO stays available for flashing.
- 2× M2.5 mounting holes; board outline **50×35mm** (see "standard outline" below); silkscreen: name, rev, pin labels, orientation arrow ("COMPONENT SIDE UP = LEVEL" — the natural-zero orientation).
- Checklist per board, every rev: ERC → DRC → 3D preview → **print 1:1 on paper and sit the real parts on it** → order 5.
- Bring-up ritual: visual inspection → continuity on power rails → current-limited 12V, no XIAO seated → seat XIAO, flash blink → seat MPU, `mpu.begin()` true → full gyro firmware.

### H2 — Board 2: "LY-Node-1" generic carrier, rev A (the product board)
One PCB that becomes gyro/temp/shore/door node by stuffing options:
- XIAO socket + same 12V input stage as H1 (now with proper P-FET reverse protection).
- **Qwiic/JST-SH 4-pin I2C connector** (instant compatibility with SHT31, INA226, MPU6050 boards from Adafruit/SparkFun) + 0.1" I2C header.
- 4× screw terminals on protected GPIO (servo, optocoupler, ultrasonic trigger/echo, tank sender).
- Same 50×35mm outline and hole pattern as H1 → same enclosure fits.

### H3 — Specialized boards, only as needed
- **Shunt node**: the one board with real analog care — INA226 sense lines routed as a **Kelvin pair** to dedicated terminals, away from the buck. Do this as rev A of its own board, not a stuffing option.
- Hub node: a devkit + LY-Node-1-style power carrier is fine; no custom board needed.
- CYD/dashboard: no PCB (it *is* a PCB).

### Rev discipline
- Rev letter on silkscreen + `hardware/<board>/CHANGELOG.md`.
- One class of change per rev (power fix OR connector move, not both).
- **Freeze rule:** board outline, mounting-hole pattern, and connector edge are frozen after rev A ships to the enclosure track; moving any of them bumps the case's major version too.

---

# Hardware Track E — 3D-Printed Enclosures (your pinch point)

### E0 — Setup (one evening)
- **Tool: Fusion 360** (free personal license) — parametric, imports the PCB **STEP** from EasyEDA so the case is modeled around the actual board, connectors included. (OnShape if you prefer browser; FreeCAD if you want fully open.)
- **Material: PETG, not PLA** — a van interior exceeds PLA's glass temperature on a summer day. Black or grey, 0.2mm layers, 3–4 perimeters.

### E1 — Master parametric case template (the multiplier)
Design ONE template driven by parameters, not per-node one-offs:
- Inputs: PCB length/width, hole pattern, wall clearance, component headroom, connector cutout list (side, offset, w×h).
- Base: PCB standoffs with **M2.5 heat-set inserts** (buy an insert kit + soldering-iron tip; screws into bosses strip after ~3 cycles, inserts don't).
- Lid: 4× M2.5 screws into inserts rev A (snap-fit is a later refinement — screws always work).
- Cable exit with strain-relief tunnel + zip-tie anchor point inside.
- Mounting: two external screw tabs **and** a flat VHB-tape face — vans have both wood and metal surfaces.
- Recessed label area on lid (node name sticker or embossed text).
- Because H-track standardized on one 50×35mm outline, **this single template encloses almost every node**.

### E2 — First article: gyro case
- Gyro-specific requirements: the case's mounting face defines the level reference — model the mounting plane explicitly, no textured/curved base; orientation arrow embossed on lid; MPU sits component-side up.
- Before printing the case, print a **tolerance coupon** (holes/slots at 0.1/0.2/0.3/0.4mm clearance) on *your* printer and pick clearances from that — this replaces 3 wasted case iterations.

### E3 — Iterate & systemize
- Expect 2–3 prints to dial lid fit and connector cutouts; that's normal, each is <2hr.
- Publish per node: STL + 3MF + STEP + the Fusion parameter table into `hardware/<board>/enclosure/`.
- Customers-without-printers path: JLCPCB 3D-print service accepts the same STLs (matches the fab you're already using).

---

## Shopping List (everything above)

| Item | For | ~Cost |
|---|---|---|
| ESP32/S3 devkit | P2 hub | $5–8 |
| INA226 breakout + 75mV/300A shunt | P3 shunt node | ~$20 |
| Spare XIAO ESP32-C3 ×2–3 | H-track bring-up | $5 ea |
| Mini560 5V buck modules ×5 | H1/H2 | ~$8 |
| JST-SH/Qwiic cable kit, JST-VH + screw terminals | H1/H2 | ~$10 |
| M2.5 heat-set insert kit + iron tip | E-track | ~$15 |
| PETG spool | E-track | ~$20 |
| JLCPCB order (5× gyro carrier) | H1 | ~$2 + ship |

---

## Standing Rules (carry into every session)

1. **Commit at the end of every working session.** Uncommitted work has already been lost once.
2. Hardware-lessons file is law: `analogWrite` for backlights, never `writecommand(0x28)`, no full-screen sprites post-WiFi, D4/D5 for I2C on new XIAO wiring, test screens before soldering.
3. New node code always goes through `shared/LandYachtNet` — no hand-rolled connect loops.
4. Secrets only in `secrets.h`; that now includes SSIDs, broker hostnames, and usernames.
5. Board outline / hole pattern / connector edge are frozen interfaces between H-track and E-track.
