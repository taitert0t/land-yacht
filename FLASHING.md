# FLASHING.md — Off-Grid Flash Guide

> **Historical pre-trip guide (2026-07-03) — module paths updated 2026-07-11; for
> current state see `NODES.md` + `docs/ROLLBACK.md`.**

_Written 2026-07-03 for the camping-trip flash. Everything below was compile-verified but NOT hardware-tested. Read "Before You Leave" tonight — it's 10 minutes and it's the difference between this working and not._

---

## The Picture (what changed)

Old world: every node phoned home to a cloud broker over the internet. No internet = blind dashboard.

New world: your **spare XIAO C3 becomes the "hub"** — it broadcasts its own WiFi network called **`LandYacht`** (password `<LY_AP_PASS from secrets.h>`) and runs the message broker itself at `192.168.4.1`. Gyro, fuel, and CYD all join *that* network and talk to *that* broker. **No internet, no One0 router, no Pi — the sensor network is self-contained.** One0 stays your personal WiFi; the sensor net doesn't touch it.

So the bring-up order at camp is: **power the hub first, then everything else just finds it.**

---

## Before You Leave (do this tonight — seriously)

1. **Pack:**
   - Laptop + charger
   - **USB-C data cable** (hub + gyro if it's a XIAO)
   - **Micro-USB DATA cable** (TTGO fuel + CYD). ⚠️ Many micro-USB cables are charge-only and will silently not work. Test: plug the CYD in and run step 3. If no port appears, the cable is the #1 suspect.
   - A USB power source for the hub (any 12V→USB adapter or power bank)

2. **Everything is pre-downloaded.** I built all five firmware images tonight, so PlatformIO has every toolchain and library cached on this Mac. At camp, `pio run` works fully offline. **Do not delete `~/.platformio` or run `pio system prune`.**

3. **Port check (2 min, catches 90% of camp failures):** plug in each board you can reach, one at a time, and run:
   ```
   ls /dev/cu.usb*
   ```
   A new entry like `/dev/cu.usbmodem…` or `/dev/cu.usbserial…` should appear when plugged and vanish when unplugged. If a board shows nothing → wrong cable or missing CH340 driver (macOS has it built-in these days, so cable first).

4. **If the port check passes, honestly, just flash at home.** The commands are identical, and the nodes don't need the hub present to accept firmware — they'll simply wait for the LandYacht network to exist at camp.

---

## Flashing (the actual thing)

**Golden rule: ONE board plugged into the laptop at a time.** PlatformIO auto-detects the port; with one board there's nothing to get wrong.

Open Terminal. Each board is: `cd` into its folder → one command → wait for `SUCCESS` → unplug. ~2 minutes each.

**OTA (wireless) flashing:** the `*_ota` envs read the OTA password from the
`LY_OTA_PASS` environment variable (must match `LY_OTA_PASS` in
`shared/LandYachtNet/src/secrets.h`). Before any `pio run -e <node>_ota -t upload`:
`export LY_OTA_PASS=<value from secrets.h>`

### 1. HUB/BRAIN — the ESP32-S3-WROOM-1 devkit (do this one first)
```
cd ~/Projects/active/land-yacht/modules/wroom-node
pio run -e wroom -t upload
```
_(The XIAO-C3 `modules/hub-node` prototype is superseded — the brain is the S3 wroom node.)_
**Instant test, no other hardware needed:** unplug it, plug it into any USB power, and within ~5 seconds a WiFi network called **LandYacht** appears on your phone. That's the whole health check. (The XIAO has no controllable LED — the network appearing IS the heartbeat.)

**Backup hub:** any spare ESP32-C3 board can become the hub with this exact same command — same network, same broker address, the rest of the fleet won't know the difference. (If you ever use a bigger two-USB-port S3 devkit instead, the command is `pio run -e hub_s3 -t upload`.)

### 2. GYRO — the ESP32-C3 bolted under the bus (flash in place via USB-C)
```
cd ~/Projects/active/land-yacht/modules/gyro-node
pio run -e gyro -t upload
```
If it's also wired to bus 12V and the upload won't connect, disconnect the 12V feed during the flash, reconnect after. (If the flasher ever complains "this chip is ESP32-S3, not ESP32-C3", the board is an S3 devkit — use `pio run -e gyro_s3 -t upload` instead. The refusal writes nothing; it's harmless.)

### 3. FUEL — TTGO T-Display (the little board with the 1.14" screen)
```
cd ~/Projects/active/land-yacht/modules/landyacht_fuel_node
pio run -t upload
```

### 4. CYD — the touchscreen dashboard
```
cd ~/Projects/active/land-yacht/modules/cyd-dashboard-lvgl
pio run -e cyd -t upload
```

---

## Bring-Up at Camp (order matters)

1. **Hub on USB power.** Phone sees "LandYacht" network → hub is alive.
2. **Power the CYD.** Within ~30s its SYSTEM screen should show MQTT connected (it now connects in the background — the screen comes up immediately instead of freezing during connect, which is new and normal).
3. **Power gyro and fuel.** Within ~30s their tiles on the CYD main screen come alive.
4. Fuel node's own little screen works standalone regardless — it reads the sender directly.

---

## If Something Goes Wrong

| Symptom | Fix |
|---|---|
| `pio run -t upload` says "no serial port found" | Wrong/charge-only cable, or board not in bootloader. Try the other cable first. |
| Upload starts then fails ("Failed to connect / timed out") | Classic ESP32 bootloader shyness: **hold the BOOT button** (CYD/TTGO/devkit have one; XIAO: hold the tiny B button while plugging in), re-run the command, release when "Connecting…" turns to writing. |
| esptool says **"This chip is ESP32-S3, not ESP32-C3"** (or similar) | You used the wrong gyro env — run the other one (`-e gyro_s3` or `-e gyro`). Refusal is harmless; nothing was written. |
| CYD flashes fine but screen is black | Screen data is fine over MQTT even if backlight config is off. Tap the screen once. If still black, run `pio device monitor` — if you see log lines, firmware is alive and it's a backlight/driver flag issue (see below). |
| CYD colors inverted / image mirrored | Some CYD batches use a different panel. In `modules/cyd-dashboard/platformio.ini` change `-DTFT_INVERSION_OFF=1` to `-DTFT_INVERSION_ON=1`, then `pio run -t upload` again. **Rebuilding works offline** — everything is cached. |
| A node never shows on the CYD | Get within WiFi range of the hub. Check the hub is powered. Nodes retry forever on their own — no reboot needed. |
| Total disaster, need old behavior back | The old firmware is gone from the boards once flashed (that's why the port check tonight matters), but every old source file is preserved in `legacy/` and git history. Nothing is unrecoverable. |
| Watch any board's logs | Plug it in and: `pio device monitor` (Ctrl+C to exit). Every node prints what it's doing. |

---

## What Was NOT Tested (honesty section)

- No board has run this firmware on real hardware — all five images are compile-verified only.
- The gyro and fuel **sensor math is byte-identical** to what's deployed, so readings should match exactly; the only new behavior is where they connect.
- CYD is the biggest change (new build system + non-blocking networking + two touch fixes: the wake-tap no longer presses buttons underneath, and holding REBOOT no longer spams). All drawing code is byte-identical to the running v0.2.
- The hub firmware is brand new (~60 lines). Its failure mode is boring: no LandYacht network appears. If so, `pio device monitor` on it tells you why.
- The CYD clock will be blank (there's no time source off-grid — that's deliberate; a garbage clock was worse).
