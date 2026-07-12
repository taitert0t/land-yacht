# Land Yacht — Gyro Node Battery / Deep-Sleep Endgame (design draft)

Status: **phase 1 (wired duty cycle) SHIPPED in gyro 0.3.2** incl. per-axis zeroing;
phase 2 battery pending Tai's circuit.

Original status: DRAFT — for the design session with Tai (2026-07-11). Firmware/system side is
worked as far as it goes without him; the **battery circuit is Tai's** and the forks below
are deliberately his calls. Builds on `docs/config-design.md` §5 (leveling-offset ownership,
gyro-as-keeper) + §6 (the layering rule + wake-on-demand cadence class), harmonises with
`docs/temp-node-design.md` (shared radio endgame + battery-math style), and treats the
current phase-1 work (NVS zero-offset + software ACTIVE/IDLE duty commands with a 5-min
lease, on wired power) as **done — it is phase 1 of this roadmap**.

> Items marked **[LEAN]** are the recommendation, flagged for Tai's confirmation. ⚑ marks a
> *why*.

---

## 1. The problem

A leveling gyro is used **minutes per week** — you open the CYD's LEVEL screen on arriving
at camp, chase the bubbles for a few minutes, done. Yet today's node runs **WiFi + MQTT
24/7** (`modules/gyro-node/src/main.cpp`, publishing `landyacht/gyro/level` every 500 ms
forever). On a battery that is a non-starter: it must sleep nearly always and still wake
**within an acceptable time** when the driver opens LEVEL.

The hard part is the **wake path**. A deep-sleeping ESP32's radios are OFF, so the CYD's
"wake up" intent has to cross:

```
CYD  →(MQTT)→  brain broker  →( ??? )→  deep-sleeping gyro (radios off)
```

That `???` is a node that must **receive** a signal while asleep. ⚑ This is the exact
inverse of the temp node, which only ever **transmits** a burst and sleeps. Receiving-while-
asleep is fundamentally more expensive — you can't catch a frame you're not awake to hear —
and that asymmetry drives every number below.

The **[LEAN]** layering rule from config-design §6 is the frame: the gyro's **data contract
is invariant** (same `landyacht/gyro/level` topic, same corrected pitch/roll per §5, same
route to the CYD). Only the **duty cycle** changes. The CYD already speaks the wake-on-demand
vocabulary ("asleep by design," not "missing") and already shows a **"waking gyro…"** state.
Verifying that claim is design goal (d) below.

---

## 2. Latency budget — how long may "waking gyro…" spin?

Opening LEVEL is a **deliberate, attended action** at the end of a drive: you've just parked,
you're about to spend several minutes leveling, and the CYD gives you honest feedback
("waking gyro…") the whole time. That tolerance is the lever that buys battery life.

- **Instant (<1 s):** only light-sleep (option 3) delivers this, and it costs the most standby.
- **≤5 s:** achievable but forces an aggressive wake cadence → short battery life.
- **≤12–15 s [LEAN target]:** comfortable for an attended action, and the sweet spot where a
  single 18650 lasts a useful number of months. A spinner for ten seconds while you're still
  climbing out of the cab to look at the bubble is a non-event.
- **>30 s:** starts to feel broken even when attended. Ceiling.

**[LEAN] Target ≤12 s** ("waking gyro…" resolves to live bubbles within ~12 s of opening
LEVEL). This is the number the rest of the doc optimises against.

---

## 3. Wake mechanisms, compared honestly

Four candidates. Shared assumptions for the math (§4): ESP32-C3, deep sleep ~10 µA,
active leveling session draws ~80 mA (WiFi associated + light 2 Hz publish + MPU6050), a
"radio bring-up + short ESP-NOW receive" costs ~80 ms at ~70 mA, a full "WiFi join + DHCP +
MQTT check" costs ~3 s at ~90 mA.

### Option 1 — Timer-wake + brief ESP-NOW listen  *(temp-node endgame pattern, inverted)*
Deep sleep; RTC timer wakes every **N seconds**; radio comes up for ~80 ms and listens for a
**wake ping** the brain repeats (every ~20 ms) while any LEVEL lease is active. Ping heard →
gyro joins full WiFi/MQTT and streams normally. No ping → straight back to sleep.
- **Latency:** ≈ N (next wake) — the brain is already pinging, so a ping lands inside the
  first listen window. N=10 s → ≤10 s. Meets the ≤12 s target.
- **Sleep floor:** deep sleep ~10 µA, but the **per-wake radio bring-up dominates** standby
  (see §4) — this is the receiver tax, not a leak.
- **Complexity:** gyro gains an ESP-NOW RX doorbell + wake-cause handling; brain gains a
  ping-repeater (tiny, shared with the temp node's gateway — §5).
- ⚑ ESP-NOW is only the **doorbell**. The actual leveling stream stays full WiFi/MQTT, so the
  CYD's consumption path is byte-for-byte unchanged.

### Option 2 — Timer-wake + full WiFi + MQTT check
Deep sleep; wake every N seconds; **join WiFi, check `landyacht/gyro/command` for a pending
`active`, sleep**. Zero brain changes, no ESP-NOW.
- **Latency:** ≈ N. But each check costs a **full ~3 s association**, so N must be large or
  standby explodes.
- **Battery:** brutal. At N=60 s standby ≈ 3200 mAh/mo — **dead in under a month**. Only
  survivable at multi-minute N, which blows the latency target (a 5-min poll is unusable for
  "open LEVEL and wait"). ⚑ **Ruled out** — the 20× per-wake cost of associating vs. an
  ESP-NOW listen is exactly why option 1 exists.
- **Complexity:** lowest (no brain changes) — its only virtue, and not enough.

### Option 3 — Light sleep, WiFi modem-sleep maintained (stay associated)
Never fully sleeps; stays associated, DTIM-beacon modem-sleep between packets. A downlink
(MQTT or ESP-NOW) arrives within a beacon interval.
- **Latency:** **~instant (<1 s)** — the killer feature.
- **Sleep floor:** ~1–3 mA average (beacon wakeups). Call it ~1.5 mA.
- **Battery:** ~2.5 months on a 3000 mAh cell (§4). Real, but the shortest of the credible
  options.
- **Complexity:** low firmware, **but** requires the AP/brain to stay up and reachable and the
  gyro to hold association through parking/RF fade near the axle. ⚑ **This becomes the
  outright winner IF the gyro can trickle-charge while driving** (§6 open fork) — instant
  wake and battery life stops mattering.

### Option 4 — Physical button (EXT/RTC-GPIO wake)
Deep sleep ~10 µA; a **button on the gyro box** wakes it (RTC GPIO / ext wake). Driver taps it.
- **Latency:** instant on press. But **requires physical access** to a box mounted near the
  axle line — you'd be leveling from the cab, not crawling under the van.
- **Battery:** effectively **usage-limited (~22 months, §4)** — standby is a rounding error.
- **Complexity:** trivial.
- ⚑ **[LEAN] Keep it as a mandatory fallback + "hard hibernate" story regardless of the primary
  mechanism** — a manual override for when RF fails, and a true off-switch for storage. Poor
  as the *primary* wake (access), excellent as insurance.

**[LEAN] Recommendation: Option 1 (timer-wake + ESP-NOW listen) at N≈10 s as the primary
remote-wake path, ≤12 s latency, plus Option 4 button as fallback/hibernate.** Reconsider in
favour of Option 3 only if the trickle-charge fork (§6) lands, in which case Option 3's
instant wake wins outright.

---

## 4. Battery math (same style as temp-node-design §2)

**Usage is constant across all options** — it's the actual leveling work, independent of how
the node was woken: 10 sessions/mo × 10 min = 100 min/mo active @ ~80 mA ≈ **~130 mAh/mo**.
The wake mechanism only moves the **standby** term. Cell: one **18650 ≈ 3000 mAh usable**.

| Option | Wake latency | Standby drain | + usage | **Est. life (3000 mAh)** |
|---|---|---|---|---|
| **1 — ESP-NOW listen, N=10 s** [LEAN] | ≤10 s | ~400 mAh/mo | ~530 mAh/mo | **~5–6 months** |
| 1 — ESP-NOW listen, N=20 s | ≤20 s | ~200 mAh/mo | ~330 mAh/mo | ~9 months |
| 2 — WiFi check, N=60 s | ≤60 s | ~3200 mAh/mo | — | **<1 month (dead on arrival)** |
| 3 — light sleep, associated | **~instant** | ~1080 mAh/mo | ~1210 mAh/mo | ~2.5 months |
| 4 — button only | instant (on press) | ~7 mAh/mo | ~137 mAh/mo | **~22 months (usage-limited)** |

Notes / honest caveats:
- Option 1's standby is **the receiver tax** (per-wake radio bring-up × wakes/hour), not a
  leak — halving N roughly doubles standby, so N trades latency against months linearly. The
  N=10/N=20 rows bracket the usable band.
- **A bigger cell scales option 1 linearly:** 2× 18650 or a 5000 mAh LiPo → ~10–12 months at
  the ≤12 s target. If ~5–6 months per charge is unacceptable, the answer is a bigger cell,
  not a cleverer wake — the physics of receiving-while-asleep won't give more.
- Option 2 is shown at N=60 s to make the ruling-out concrete; useful-latency N makes it worse.
- MPU6050 active current (~3.9 mA) is inside the ~80 mA active figure; in deep sleep it must be
  gated or self-slept to ~10 µA or it dominates standby (§6).

---

## 5. Brain-side: argue for ONE common gateway (design goal c)

The temp node's endgame (temp-node-design §3b) is an **ESP-NOW → brain gateway**: sleepy nodes
fire ESP-NOW frames at the brain's MAC; the brain republishes them onto its own PicoMQTT
broker as normal MQTT. The gyro needs the **same infrastructure, one direction added**:

| Concern | Temp node needs | Gyro node needs | Shared? |
|---|---|---|---|
| Channel pinning to the AP channel | yes (RX) | yes (RX + TX ping) | **same — brain owns the AP channel** |
| ESP-NOW RX → MQTT republish | yes (sensor bursts) | not for the stream (gyro uses WiFi) | brain code shared |
| ESP-NOW **TX** to a node's MAC | no | **yes — the wake ping** | new, small, brain-side |
| MAC ↔ node identity registry | yes (roster maps MAC→label) | yes (ping target) | **same registry** |

So the gyro adds exactly one thing to the temp node's gateway: a **ping-repeater** that emits
a wake frame at the gyro's MAC every ~20 ms **while a LEVEL lease is active** (the CYD renews
the lease; when it lapses, pinging stops and the gyro is free to sleep). Everything else — the
channel pin, the MAC registry, the ESP-NOW receive-and-republish path — is literally the same
service.

**Verdict: YES, build ONE common wake/gateway service serving both nodes.** ⚑ Two separate
ESP-NOW stacks on the brain fighting over the same radio/channel would be worse in every way;
the temp node justifies the gateway's existence and the gyro rides it for the cost of one
outbound ping loop. **[LEAN] build order:** temp node lands the gateway (RX path) first; the
gyro phase-2 work adds the ping-repeater on top. Dig out Tai's prior ESP-NOW/BT wake project
here — its channel/timing choices likely transplant directly.

One honesty note: the brain **cannot pre-warm** the gyro — it only learns a session is coming
when the CYD opens LEVEL and starts the lease. So the **first** wake always costs up to a full
latency window; there's no anticipatory ping. Fine for an attended action, but worth stating.

---

## 6. Phase roadmap + verifying the "CYD unchanged" claim (design goal d)

| | **Phase 1 — software duty cycle on wired power** *(being built now)* | **Phase 2 — battery + chosen wake mechanism** |
|---|---|---|
| Power | mains/DC, always powered | lithium cell, deep sleep by default |
| Duty | NVS zero-offset + ACTIVE/IDLE commands, 5-min lease; stays associated, just streams fast/slow | lease now gates **stay-awake-in-WiFi vs. drop-to-deep-sleep**; wakes via ESP-NOW doorbell |
| Gyro firmware | lease logic, zero-offset keeper, corrected pitch/roll | **+** deep-sleep manager, ESP-NOW RX doorbell, wake-cause handling, vbat ADC, MPU6050 power-gate; **reuses** the phase-1 lease |
| Brain | none (broker only) | **+** shared ESP-NOW gateway (§5) with ping-repeater-while-lease-active |
| CYD | shows "waking gyro…", renews lease, treats wake-on-demand silence as normal | **UNCHANGED** |

**Does the CYD really stay unchanged? Verified — yes, with one thing to confirm:**
- The CYD only ever talks **MQTT to the brain**. Whether the gyro is *wired-and-idle* or
  *battery-and-asleep* is invisible on the wire — the data contract (`landyacht/gyro/level`,
  corrected pitch/roll, §5) is identical. ✓ Exactly the config-design §6 layering promise.
- The **"waking gyro…"** state, the **lease renewal** from the LEVEL screen, and the
  **wake-on-demand liveness** (silence = asleep, not missing; the 600 s GYRO online window
  from DECISIONS §5) are **all already built in phase 1** on wired power. Phase 2 changes what
  produces the latency, not what the CYD renders during it. ✓
- **The one thing to confirm at review:** the phase-1 "waking…" timeout must be ≥ the phase-2
  real wake latency (≤12 s) so it never gives up early. It's a presentation-layer constant
  already on the CYD — set it once in phase 1 with phase-2 headroom and the claim holds fully.

So phase 2 is a **node-and-brain** change; the CYD is touched zero. That is the layering rule
paying off exactly as designed.

---

## 7. Circuit requirements list (for Tai's session)

- **Cell:** 18650 (~3000 mAh) **[LEAN]** for capacity + replaceability; a LiPo pouch works if
  the enclosure wants it flatter. Sizing sets the §4 months directly — 2× cell ≈ 2× life.
- **Charging:** USB-C + TP4056-class linear charger **[LEAN] — harmonise with the temp node's
  charging circuit** (same part, same layout). See the trickle-charge fork below.
- **Vbat divider on an ADC pin:** report `vbat` / `batt_pct` on the level stream, same as the
  temp node (temp-node-design §5). Firmware needs the **divider ratio** → circuit input. ⚑ A
  gyro that dies silently near the axle is the failure mode to design against — surface it on
  the roster.
- **Physical wake button:** RTC-GPIO / EXT wake, **[LEAN] include it** — fallback wake +
  hard-hibernate for storage (option 4).
- **Enclosure / mounting near the axle line:** rigid, known orientation (the NVS zero-offset
  absorbs the mounting angle, so "square to the world" isn't required — but it must not shift).
  Vibration + moisture resistance. ⚑ **Antenna clearance is the real risk:** a metal chassis
  near the axle is an RF sink, and the CYD already taught us weak-antenna pain (DECISIONS §3).
  The ESP-NOW wake ping *must* reach the box — **bench an RSSI check at the real mount location
  before committing to remote wake** (if RF is hopeless there, the button becomes primary).
- **MPU6050 power management:** it's only needed during active sessions. **[LEAN] gate its
  power via a high-side load switch on a GPIO** so deep sleep is a true ~10 µA total; relying on
  the MPU's own sleep (~10 µA) also works but gating removes even that and any leakage.

---

## 8. Open questions (Tai's call)

1. ~~THE big fork — can the gyro trickle-charge while driving?~~ **ANSWERED (Tai,
   2026-07-11): NO trickle charge.** The design intent is a **sizeable battery** charged
   infrequently — long standby is the point, not a workaround. ⚑ Consequence: **Option 1
   (timer-wake + ESP-NOW doorbell) stands as the recommendation**, and the cell-size
   question below becomes the lever: at Option 1's budget, capacity scales life nearly
   linearly (1×18650 ≈ 5–6 mo → 2× ≈ ~1 yr → a 4-cell pack ≈ multi-year). Size the pack
   to the recharge interval Tai wants, not the other way around.
2. **Latency tolerance:** is ≤12 s ("waking…" spinner) genuinely fine, or is instant wanted
   (→ Option 3, ~2.5 mo unless trickle-charged), or is ~5–6 mo per charge acceptable (→ Option
   1)?
3. **Cell size / format** and the target months-between-charges (drives Option 1 vs. a bigger
   cell).
4. **One common gateway with the temp node — confirm** (§5), and the build order (temp node
   lands the RX gateway; gyro adds the ping-repeater).
5. **Physical button** — include as fallback/hibernate? (Recommended yes.)
6. **RF at the axle** — will the ping reach the box? Needs a bench RSSI check at the real mount
   before committing to remote wake.
7. **Prior art:** dig out Tai's prior ESP32 radio/BT-wake project — confirm which pattern it
   used (radio-wake → WiFi-for-commands is exactly this) and transplant its channel/timing
   choices into the gateway.
