# Land Yacht — Rollback Procedures

How to put any node back to a known-good state. Written before the first
brain-cutover test (2026-07-11) and kept current as cutover proceeds.

> **Branches -> tags (2026-07-11):** the historical branches were pruned after
> consolidation into `main`; the rollback anchors live on as git **tags**
> (`git checkout rollback/phase1-fleet` etc.). Same commits, immutable names.

## The one principle

A node's behavior = **(git branch it was built from) + (LY_TEST_MODE in
`shared/LandYachtNet/src/secrets.h`)**. The branch is preserved in git forever;
`secrets.h` is **gitignored**, so its mode at flash time must be recorded here,
not assumed from the branch.

**Known-good baseline (the whole fleet, verified on hardware 2026-07-10/11):**

| Node | Branch | secrets mode | fw | Flash command |
|------|--------|--------------|----|---------------|
| bms  | `rollback/phase1-fleet` (tag) | 2 (bench: Mac broker) | 0.2.0 | `pio run -e bms_ota -t upload` |
| cyd  | `rollback/phase1-fleet` (tag) | 2 | 1.0.0 | `pio run -e cyd_ota -t upload` |
| fuel | `rollback/phase1-fleet` (tag) | 2 | 0.11.0 | `pio run -e fuel_ota -t upload` |
| gyro | `rollback/phase1-fleet` (tag) | 2 | 0.2.0 | `pio run -e gyro_ota -t upload` |
| wroom (brain) | `rollback/wroom-0.2.1` (tag) | 2 | 0.2.1 | `pio run -e wroom_ota -t upload` |

## Procedure A — roll back a node that was pointed at the brain (mode 3 → mode 2)

Use when a mode-3/brain-cutover test needs undoing. OTA works regardless of
which broker the node points at (ArduinoOTA is direct to the node, independent
of MQTT), so no cable is needed as long as the node is on the same WiFi as you.

1. `git checkout <branch from the table above>`
2. In `shared/LandYachtNet/src/secrets.h`: set `LY_TEST_MODE 2`
3. From the node's module dir: `pio run -e <node>_ota -t upload`
4. Verify: `mosquitto_sub -h 127.0.0.1 -t 'landyacht/system/heartbeat' -v`
   on the Mac → the node's heartbeat reappears on the **Mac** broker within ~60s.

## Procedure B — roll a node back to an older firmware/branch

1. `git checkout <known-good branch>` (per node, see table)
2. Confirm `LY_TEST_MODE` in secrets.h matches the mode recorded for that state
3. `pio run -e <node>_ota -t upload` (or USB env if the node is unreachable:
   see `NODES.md` / `FLASHING.md` for ports and cables)
4. Verify heartbeat `fw` field matches the expected version.

## Procedure C — brain (wroom) rollback or removal

- **Rollback:** earlier brain firmwares live as commits on `rollback/wroom-0.2.1` (tag)
  (0.1.1 minimal node → 0.2.1 broker+AP). Checkout the commit, `pio run -e
  wroom_ota -t upload`.
- **Removal (bench):** just power it off. While the fleet runs mode 2 (Mac
  broker), the brain is a *passenger* — bms/cyd/fuel/gyro don't depend on it,
  so unplugging it cannot break the dashboard.
- After the REAL cutover (fleet on mode 0 / LandYacht AP) the brain is
  load-bearing: rollback then = revert the fleet to mode 2 per Procedure A,
  node by node, CYD last.

## If OTA won't reach a node

- Same WiFi? OTA needs the dev machine on the node's network (post-cutover:
  join the LandYacht AP first).
- Node listening? OTA runs only while its current firmware is alive — a
  crash-looping node needs the USB env (`NODES.md` for the port; micro-USB
  nodes need a DATA cable).
- Wrong-chip safety: PlatformIO refuses to flash the wrong env onto the wrong
  chip, so a mistaken command fails loudly rather than bricking.

## Current deviations from baseline (update this section whenever one is made)

- _2026-07-11:_ **FULL BENCH CUTOVER TO THE BRAIN (Tai's call — mode 3 is the
  new standing bench state).** bms / cyd / fuel / gyro all re-flashed via OTA
  with `LY_TEST_MODE 3` (home WiFi, broker = wroom at `192.168.8.156`, which
  has a DHCP reservation on the home router). Verified: all four + the sims +
  the brain's local heartbeat live on the brain broker; Mac broker retains only
  stale LWT "offline" statuses and the wroom's own client heartbeat (the brain
  was built at mode 2 and still reports to the Mac — harmless; optional cleanup
  is rebuilding wroom at mode 3 so it reports to itself). Bench mock publishers
  (temp/water sims) repointed to `192.168.8.156`. The baseline table above is
  the way back: branch `rollback/phase1-fleet` (tag) + `LY_TEST_MODE 2` per
  node, Procedure A — the Mac Mosquitto stays installed and ready.
- _2026-07-11 (later):_ **brain OTA'd to fw 0.3.0** (`brain-config` @ `814cee1`:
  setup mode + captive portal + config store/distribution). Do-no-harm verified
  live (fleet zero heartbeat gaps through the flash). Brain rollback target is
  now fw 0.2.1 on `rollback/wroom-0.2.1` (tag) (Procedure C). **fuel** also reflashed with the
  rebuilt (behaviorally identical) LandYachtNet — same branch/mode as the fleet.
- _2026-07-11 (evening):_ **brain OTA'd to fw 0.4.0** (`brain-config` @ `6978252`:
  data-logging engine — PSRAM tier rings, `qio_opi` memory_type, LittleFS flush)
  and **cyd reflashed** with the TEMP HISTORY graph screen (+1KB MQTT buffer;
  version string still says 1.0.0 — cosmetic, bump next flash). Both verified
  heartbeating; logging verified end-to-end (query returned a real sample).
  Brain rollback ladder: 0.3.0 = `814cee1`, 0.2.1 = `rollback/wroom-0.2.1` (tag) (Procedure C).
  CYD rollback = its previous build on `rollback/wroom-0.2.1` (tag)/`phase1` branches.
  ⚠ fw 0.3.0+ pending: phone captive-portal auto-popup test (7d) — the only
  unverified piece; everything Mac-testable passed.
- _2026-07-11 (night):_ phone portal test PASSED (auto-pop + interview submit;
  cfg_ver=1). Brain then **0.4.1** (portal roster-name fix + password toggle)
  → **0.4.2** (batch/age_s ingest fixes; 24h backfill verified 300/300). Fleet
  merged to **main** (= brain-cutover state) and all branches pushed. Then on
  `leveling-gyro`: **gyro 0.3.1** (NVS zero offset + duty cycle + state
  announce; boots IDLE) and **cyd 1.2.0** (SET LEVEL/RESET, gyro lease, SETUP
  button) — both OTA'd + verified. OTA auth now comes from the **LY_OTA_PASS
  env var** (`export LY_OTA_PASS=<pass from secrets.h>` before any `*_ota`
  upload — required change to the table commands above).
