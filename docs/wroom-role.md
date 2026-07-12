# ESP32-WROOM — Role & Implementation Plan

> **SUPERSEDED / DECIDED:** built as `modules/wroom-node` (the brain, fw 0.4.2 live);
> the hub/brain role is FIRM in `DECISIONS.md` §1. Kept for the original reasoning.

## TL;DR
The strongest role for the spare board is the **fleet HUB ("the brain")**: an
always-on node running the on-board **MQTT broker + WiFi access point** that the
whole van connects to — the piece that makes the system fully self-contained
(no Mac, no Pi). Its extra RAM/flash over the C3s is exactly what a broker plus
always-on services want. Two credible alternatives (bigger dashboard, water
node) are below.

> The bring-up handoff intentionally kept the role "open" so we could prove the
> board joins the fleet first. This doc is the role I'd steer it toward once it's
> capable — decide before assigning it.

## Recommended role — Hub / Broker ("the brain")
**What it does:** hosts the production MQTT broker on the van's own network, so
every node (bms / gyro / fuel / cyd / water) talks to it directly — no laptop,
no cloud, no Pi. This is the "no-Pi core" from the architecture pivot: a local
broker living on an ESP32 hub.

**Why this board and not a C3:**
- A broker holds many client connections + retained messages + a topic tree —
  more headroom than a single-core C3 is comfortable giving up.
- It's the one box that's *always powered*, so it's the natural home for the AP,
  the broker, and (later) a bridge/logger.
- It retires the Mac's Mosquitto (today's bench broker under `LY_TEST_MODE 2`)
  in favor of a permanent, van-resident brain.

**Builds on what already exists:** the repo already has `modules/hub-node/` — a
C3 SoftAP "LandYacht" (192.168.4.1:1883) running **PicoMQTT**. The WROOM hub is
that exact concept promoted to the bigger board.

### Implementation
1. **Base it on `modules/hub-node/`.** Reuse its PicoMQTT SoftAP broker (SSID
   "LandYacht", 192.168.4.1:1883, anonymous allowed); retarget the env to the
   WROOM board + UART flashing. Keep it a NEW module so no C3 firmware is
   touched.
2. **Network mode — two phases:**
   - *Bench (now):* leave the Mac's Mosquitto as the broker; the WROOM stays a
     plain STA heartbeat node. Do NOT cut the fleet over yet.
   - *Production:* the WROOM becomes the **SoftAP** "LandYacht", broker at
     192.168.4.1 — which is already what every node's `LY_TEST_MODE 0` config
     targets. This is the self-contained van network.
3. **Broker hardening:** persistent AP, watchdog / auto-restart, LWT-aware,
   enough client slots for the whole fleet (~6–8), retained-message support (the
   nodes publish retained `status`). PicoMQTT covers most of this.
4. **OTA caveat:** an AP-only hub can't be reached over home WiFi. Either keep it
   STA on the bench for OTA, or run it AP+STA (joined to home WiFi too) so
   `landyacht-hub` stays OTA-able.
5. **Cutover (later, deliberate):** prove the WROOM broker by pointing ONE spare
   node at it, then flip the fleet's broker target from the Mac to the van AP.
   The C3s only change *where they connect* — no logic rewrite.

### Open questions
- AP-only vs AP+STA (AP+STA keeps OTA working and lets it bridge to home
  WiFi/internet when parked).
- Should the broker also log to SD (Tai has a card) or bridge to the CYD? Later.
- Confirm it's wired to the always-powered rail (it never sleeps).

## Alternative A — Bigger dashboard brain
Tai wants a larger panel (~800×480) eventually. **If this board has PSRAM**
(confirm the exact variant on bring-up — several WROOM/S3 modules do), it can
hold the big LVGL framebuffer the CYD can't. Implementation = the existing
`cyd-dashboard-lvgl` app retargeted to this board + an 800×480 panel; the UI is
already `ui_scale` dual-resolution for exactly this. Competes with the hub role
for the board — pick one.

## Alternative B — Water node
Simplest, but underuses the board: a fuel-node clone + ultrasonic = one of the
two water tanks. It works, but a plain C3 does this fine — better to spend a C3
on a tank sensor and reserve the beefier board for the brain.

## Recommendation
Make it **the hub / brain**. Highest leverage (unlocks the fully self-contained
van), matches how Tai already refers to it, and best uses the extra headroom.
Keep the water tanks on cheap C3s. Revisit "bigger dashboard" only if you'd
rather this board drive a screen than run the network.
