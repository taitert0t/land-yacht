# Land Yacht — Decisions Log

The durable record of **choices already made** (and *why*), so any session can get
sharp fast without re-litigating settled questions. This is decisions, not status —
for current state / next steps read `SESSION_START.md`; for running history read the
`next-steps` memory. When a decision here is reversed, edit it here.

> **How to use:** skim the section headers, read the ⚑ *why* on anything you're about
> to touch. "FIRM" = settled, don't undo without asking Tai. "OPEN" = still Tai's call.

---

## 1. Architecture & system
- **LVGL 9 rewrite for the CYD dashboard** (FIRM) — chosen over a TFT_eSPI facelift of
  the legacy sketch. ⚑ The legacy per-pixel arc was the flicker source; LVGL widgets fixed it.
- **No-Pi core** (FIRM) — the production MQTT broker runs on an **ESP32 hub node ("the
  brain")**, SoftAP "LandYacht" @ 192.168.4.1:1883 (PicoMQTT, in `modules/hub-node/`). A
  Raspberry Pi is only an *optional Pro tier*, never required. ⚑ Fully self-contained van:
  no laptop, no cloud, no Pi.
- **Spare ESP32 board → role: the hub/brain** (FIRM, decided 2026-07-11). Full
  reasoning + implementation in `docs/wroom-role.md`. Board turned out to be an **ESP32-S3
  (8MB flash + 8MB PSRAM)**, not a classic WROOM. Bench phase implemented in
  `modules/wroom-node/` (fw 0.2.1 — STA to the Mac broker + local PicoMQTT `:1883` +
  LandYacht AP, AP_STA; fleet cutover still pending). ⚑ PicoMQTT **ignores retained msgs +
  LWT wills (QoS 0 only)** — resolve before cutover (accept heartbeat-age liveness vs swap
  broker lib). Decision (2026-07-11): **stay on PicoMQTT, no retention** — fleet liveness is
  already heartbeat-age based, all traffic is QoS 0; revisit only if the CYD's
  blank-until-first-publish moment bothers in practice.
- **Dual-resolution UI** (FIRM) — every screen/widget goes through the `ui_scale` table so
  the same code drives the **320×240 CYD now** and an **~800×480 panel later**. ⚑ Don't
  hardcode pixel positions; use `sc->…`.
- **Shared `LandYachtNet` library** (FIRM) — non-blocking WiFi/MQTT + auto-heartbeat + OTA,
  used by every node. Nodes pull it via `lib_extra_dirs = ../../shared`.

## 2. Hardware & fleet
- **All C3 fleet nodes are ESP32-C3** (single USB-C, native USB). Boards: `seeed_xiao_esp32c3`.
- **JK BMS over BLE via a bridge node** (FIRM) — `modules/bms-node`, NimBLE, no RS485. Uses
  **connect-and-probe**, NOT pin-by-MAC. ⚑ The pack advertises weakly (~-80 dBm), its name is
  its serial (no "JK"), and a "BYD" heater decoy sits on the same `ffe0` service; MAC is a
  rotating private address. So: scan → connect → confirm a JK frame → blacklist non-matches.
  Confirmed 4S / 12V LiFePO4. `ble_pause`/`ble_resume` frees the single BLE slot for the phone app.
- **Two SEPARATE water nodes** (FIRM) — fresh and gray tanks may be far apart and **cannot
  share a board**. Each = a fuel-node clone + ultrasonic sensor. Keep water on cheap C3s, not
  the beefy spare board.
- **Shunt node planned — sizing DECIDED (2026-07-11): 300A/75mV** — XIAO C3 + INA226 + shunt
  in the main negative, outside the BMS fuse. Inverter confirmed: **Samlex 2000W pure sine**
  → ~167A nominal, ~214A worst-case continuous (11V sag, 85% eff) + DC house loads ≈ 240A
  ceiling = 80% of a 300A shunt; ~3500W surge is transient and tolerated. ⚑ 300A/75mV keeps
  INA226 resolution (~10mA/LSB); a 500A shunt would waste range. Build remains unscheduled.

## 3. Firmware / LandYachtNet conventions
- **`LY_TEST_MODE`** (FIRM) — `2` = bench (home WiFi "<home-ssid>" + Mosquitto on the Mac
  `192.168.8.107:1883`); `0` = production (van SoftAP broker). ⚑ **Flip 2→0 before any trip**,
  then re-flash the fleet. Lives in gitignored `shared/LandYachtNet/src/secrets.h`.
- **OTA** (FIRM) — ArduinoOTA, host `landyacht-<node>`, password `LY_OTA_PASS`
  (`<LY_OTA_PASS from secrets.h>`); each module has an `[env:<node>_ota]` espota env. Heartbeat carries `ip`
  → the broker feed is a live address registry. ⚑ **First flash of every node MUST be USB**;
  OTA is signal-sensitive (the CYD's weaker PCB antenna needs decent RSSI).
- **Node identity** — heartbeat `{"node":"<name>",...}`; the CYD's SYSTEM table keys off it.
- **Simulator-first UI** (FIRM) — iterate in `env:sim` (SDL) with
  `./.pio/build/sim/program --size small|large --screen NAME --screenshot out.bmp --static`;
  flash `env:cyd` only for integration. ⚑ Review screenshots before shipping.

## 4. CYD device specifics
- **Display color inversion** (FIRM) — `tft.invertDisplay(true)`. ⚑ Without it the panel shows
  a white background + inverted colors (green→purple).
- **OOM freeze fix** (FIRM) — `LV_STDLIB_CLIB` (use the full ~200KB ESP heap, drop LVGL's 64KB
  pool) + **destroy-on-leave** (only ONE screen alive: navigating builds the target and deletes
  the previous screen; each screen frees its timer on `LV_EVENT_DELETE`, each tank frees its
  malloc'd A8 masks the same way) + heap-malloc'd tank masks. ⚑ Building all screens up front
  (~150KB) exhausted draw buffers → white-screen crash loop. Stress-tested ~250 nav cycles flat.
- **Clock** — NTP set to **Pacific** (`LY_TZ_OFFSET_SEC = -8h`, `LY_TZ_DST_SEC = +1h`),
  started once WiFi is up. "Tap the clock to configure timezone" is earmarked, not built.
- **Backlight** `analogWrite(21, 255)`; touch = XPT2046 on HSPI, default cal (no NVS cal screen yet).

## 5. Dashboard UI design language  ← the big one; honor these
- **Tanks are intentional emoji-style, not bugs** (FIRM) — FRESH = a water **droplet**, GRAY =
  a **poo pile**, drawn as anti-aliased **A8/SDF masks** (a fill rect behind a smooth stencil;
  Tai's idea, fixed the old jagged silhouettes). Poo warms brown → orange → red as it fills.
  See the `dashboard-tank-design-intent` memory.
- **Faces are BLACK** (`C_SURFACE`), rotated 90° upright, and **bigger on the WATER screen**
  (`font_value`) so the rotated emoticon isn't cramped/"smooshed". Sense is opposite per tank:
  FRESH happy >40% / neutral 20–40% / sad <20% (low water = bad); GRAY happy <75% / surprised
  <85% / angry ≥85% (full = bad).
- **Fill EXAGGERATION** (FIRM, subtle) — the drawn fill height is remapped non-linearly so the
  warning end of the range is discernible on a tiny tank. ⚑ **Only the fill height uses this —
  the displayed % number and the face thresholds use the REAL pct.** Curves: FRESH gentle
  low-end lift (10%→~15%, 20%→~30% fill, near-linear above — honest, not half-full); GRAY
  stretches the top (70→40, 80→60, 90→80). Fresh droplet body widened ~25% (`fresh_tank_w`
  0.5→0.62).
- **Gauge = `lv_arc` semicircle**, thin (`w/11`), the knob styled as the needle (auto-sits on
  the fill's leading edge — no separate needle geometry). **Per-tank color law** via a settable
  `color_fn`: **fuel & fresh red = LOW (warning); gray red = HIGH / needs-dumping (inverted)**.
  Each fill-screen gauge matches its overview tank's law (fresh→`colorForFreshPct`,
  gray→`colorForGrayPct`).
- **Water FILL/DUMP screens** (FIRM) — dedicated gauge screens mirroring the FUEL page, reached
  by **tapping the droplet/poo on the WATER overview (2-tap; collapsible to 1-tap later if it
  feels deep)**. Cute tanks stay for MAIN + overview; the fill screens use the accurate gauge
  ("more responsible for filling"). FILL (fresh) / DUMP (gray) buttons publish
  `landyacht/water/fresh|gray/command`. ⚑ The mode indicator flips when the **node echoes state
  back**, NOT optimistically (same as fuel) — so buttons won't visibly toggle until real nodes
  exist. A 2-line optimistic flip is available if bench feedback is wanted.
- **Battery min/max = colored cell VOLTAGE LABELS** (min blue, max orange) + a matching
  "min cN / max cN" color legend. ⚑ The bar **fills stay single steel** — coloring the fills was
  confusing; the labels + legend carry the info.
- **BATTERY TEMP tile = compartment probe** (`landyacht/temp/battery`, alert ≥113°F), NOT the
  BMS internal temp. ⚑ BMS cell/MOS temps live on the BATTERY screen; the MAIN temp tile is the
  battery *compartment*.
- **Orientation icons** top-right on each fill screen (gas-pump / droplet / poo), plain LVGL
  primitives, one muted color — just a "which screen am I on" cue, deliberately simple (not the
  detailed silhouettes).
- **Whole-tile touch** — tiles/tanks are tappable anywhere (children get `EVENT_BUBBLE` or have
  their clicks stripped so the tap reaches the tile root).
- **Gyro "flashing" fix** (FIRM) — capture `now = millis()` **AFTER `net.loop()`**, because MQTT
  callbacks stamp `last_seen` during `net.loop()`; capturing before caused an unsigned underflow
  (age ≈ 4.29e9 ms) that flickered the dot. GYRO online window is **600s** (green if a heartbeat
  landed in the last 10 min OR it was active on the leveling screen); other nodes use 90s.

## 6. MQTT / data contract (pointers, don't duplicate)
- Legacy contract + JSON shapes: `modules/cyd-dashboard/src/main.cpp` (reference only, never build).
- BMS topics/contract: `modules/bms-node/README.md`.
- Water: `landyacht/water/fresh|gray` `{"pct":N}`; commands `.../command`
  (`fill_start`/`fill_stop`, `empty_start`/`empty_stop`) + `landyacht/water/request`.
- Temps (°C in, converted to °F): `landyacht/temp/inside` `{"avg_c":C}`, `.../outside` `{"c":C}`,
  `.../battery` `{"c":C}`.
- **Bench demo data is FAKED** from the Mac (`mosquitto_pub` loop) for topics with no real node
  yet (water, temps). ⚑ If the CYD's tanks/temp go blank, the demo publisher was stopped —
  restart it; it's not a firmware bug.

## 7. Workflow conventions
- **Feature branches off `main`; commit each iteration; push when Tai says.** Current:
  `phase1-bms-bringup-cyd-port` (pushed, NOT merged — merge flow is Tai's call, leaning PR+review);
  `wroom-bringup` (in review, may be local).
- **Two remotes:** `origin` = private dev (`taitert0t/land-yacht-dev`), `public` = scrubbed public
  mirror. Secrets never leave gitignore; `**/secrets.h` ignored.
- **Orchestrator pattern** — the top model plans + reviews; cheaper agents build; verify by
  reading screenshots / running builds before "done."

## 8. OPEN decisions (Tai's call — don't assume)
- Merge `phase1-bms-bringup-cyd-port` → `main`: PR + review vs direct.
- Brain cutover: **bench flip DONE 2026-07-11** (whole fleet on mode 3 → wroom broker; see
  `ROLLBACK.md`). Still open: when to do the REAL cutover (mode 0, LandYacht AP) — after
  the setup-mode AP + interview exist.
- Website configurator (Tai, planned — website track): a page on the project site where a
  user inputs their system (system voltage, inverter wattage — generic input, with an
  optional common-inverter dropdown as convenience; tanks; nodes wanted) and it outputs
  their build: parts list (boards, shunt size, sensors) + configuration. ⚑ Shunt sizing
  is deliberately GENERIC — the shunt is external measurement, so only watts/volts matter
  (wattage-tier table, e.g. 2000W@12V → 300A/75mV); no per-brand data needed. Smart
  (BT/WiFi) inverters are out of scope unless we ever integrate with them directly.
  ⚑ BMS is the OPPOSITE of generic: the bms-node speaks the JK BLE protocol specifically,
  and every other brand (Daly/JBD/Renogy/…) is a separate reverse-engineered protocol
  needing the physical unit on the bench. Configurator lists **JK = supported (tested on
  JK_B2A8S20P)**; other brands = "donate hardware to the project to get yours supported."
- Bench-test as a product feature (Tai, future — revisit once the system works the way he
  wants): ship bench-test capability in the distribution so end users can validate their
  own nodes before van install. Likely NOT a special mode — the brain IS the network, so
  "bench" = power the brain + node on a table and watch it appear. Needs: a
  node-diagnostics surface (brain web page and/or CYD SYSTEM screen) on top of roster
  auto-discovery — heartbeat seen, signal strength, data plausibility, live sensor
  readout to poke at (wave a hand at the ultrasonic, watch the level move).
- Brain data logging (Tai, planned): the brain should CACHE/LOG certain topics for a window
  so battery-powered nodes can sleep instead of publishing continuously (app-level, unrelated
  to QoS/retention). Design session soon. Distant future: cameras/security — likely a Pi tier
  (Pi 4-class vs Pi Zero 2W undecided).
- User-changeable LandYacht AP password (Tai, planned — post-beta): ⚑ NOT a simple form
  field. In production every NODE joins the AP with `LY_AP_PASS` baked into its firmware —
  a naive brain-side change locks the whole fleet out until each node is reflashed. Doing
  it right = distribute new AP creds over the config channel first (nodes store to NVS via
  a LandYachtNet extension), then the brain switches the AP, nodes reconnect with the
  stored creds. Design before building; until then the AP password stays compile-time.
- Temp/humidity node (Tai, 2026-07-11): options are breadboard temp nodes now, or build the
  real thing — a **small self-contained battery unit** (ESP32 + temp/humidity sensor +
  lithium cell) users can stick anywhere. The PRIMARY data-logging customer (sleepy,
  burst-reporting). Hardware/circuit is Tai's; firmware waits on the logging design.
- Water sensing: two boards (leaning) vs one board + two ultrasonic sensors.
- Whether to collapse the water nav from 2-tap to 1-tap after living with it.
- CYD "Setup" button (small, planned): a SYSTEM-screen button that publishes
  `{"cmd":"setup"}` to `landyacht/wroom/command` so an owner can re-open the brain's
  interview without MQTT tools (found as a UX gap when Tai asked "how do I get back in?").
- Optimistic mode-button flip on the bench (vs faithful "wait for node echo").
- ~~Shunt sizing~~ DECIDED: 300A/75mV (see §2 — Samlex 2000W confirmed). Open: when to build
  the shunt node (it's also the future occupant of the SYSTEM screen's "Power" row).
