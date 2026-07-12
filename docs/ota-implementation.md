# OTA — As Built (2026-07-11)

How wireless firmware updates actually work in the fleet today. (This replaces the
old Arduino-IDE + Pi-Flask-server plan — no Pi, no HTTP pull; push OTA proved
sufficient fleet-wide.)

## The mechanism

- **ArduinoOTA lives in `shared/LandYachtNet`** — every node gets it for free via
  `net.begin()/loop()`. It starts once WiFi is up and re-arms after reconnects.
- **Hostname:** `landyacht-<node>` → mDNS `landyacht-<node>.local`.
- **Password:** `LY_OTA_PASS` in gitignored `shared/LandYachtNet/src/secrets.h`.
- **Heartbeat carries `fw` + `ip`** (`landyacht/system/heartbeat`) — the broker feed
  is the live fleet/version registry.

## Flashing a node

Every module has a `[env:<node>_ota]` espota env. The `--auth` flag reads the
**`LY_OTA_PASS` environment variable** (must match secrets.h):

```bash
export LY_OTA_PASS=<value from secrets.h>
cd modules/<module>
pio run -e <node>_ota -t upload            # e.g. gyro_ota, wroom_ota, cyd_ota
# mDNS flaky? add: --upload-port <node-ip>
```

## Rules

- **First flash of every node MUST be USB** — OTA only exists once LandYachtNet
  firmware is on the board.
- Two OTA app slots are required: `min_spiffs.csv` on the 4MB boards,
  `default_8MB.csv` on the brain (S3, 8MB).
- OTA is signal-sensitive; the CYD's PCB antenna is the weakest in the fleet —
  flash it with decent RSSI.
- **Rollback:** see `docs/ROLLBACK.md` (the S3 keeps the prior image until the new
  one commits; a crash-looping build needs a USB reflash).
