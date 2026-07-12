# Land Yacht — Configuration & Brain-Memory Design

Status: **IMPLEMENTED through §8 step 5** (brain fw 0.4.2, cyd 1.3.0) — remaining:
step 6 mode-0 AP cutover. As-built deltas: broker-side command dispatch (no client
loopback), setup auto-recovery, AP channel-hop re-softAP.

Original status: DRAFT for Tai's review (brainstormed 2026-07-11, Tai + orchestrator session).
Scope: the "configuration" section of the project — how the system gets set up by an end
user, where settings live, and how the brain remembers/logs for the fleet. Builds on the
bench-phase brain (`modules/wroom-node/`, fw 0.2.1) and the decisions in
`docs/DECISIONS.md` (no-Pi core, stay on PicoMQTT, brain = ESP32-S3).

> Items marked **[LEAN]** are the orchestrator's recommendation, flagged for Tai's
> confirmation at review — everything else was decided in conversation.

---

## 1. Doctrine (the principles everything below follows)

- **Config moves from compile-time to runtime.** Today every node bakes WiFi/broker/mode
  into firmware via gitignored `secrets.h`; changing anything = re-flash. Target: nodes
  are permanently dumb appliances — "join the LandYacht AP, talk to 192.168.4.1" burned
  in once — and every *variable* lives on the brain, changeable at runtime.
  ⚑ This is also the chip-agnosticism strategy: the less config baked into node firmware,
  the less any node cares what silicon it runs on (S3/C3 split already proved code
  portability; runtime config removes the last baked-in variance).
- **The brain is the only WAN face.** Nodes never touch the internet, ever. The brain's
  STA side connects to whatever provides internet (campground WiFi, phone hotspot) and
  fetches on the fleet's behalf (NTP now; update images, weather, notifications later).
  No NAT/routing on the ESP32 — the fleet LAN stays offline-pure. OTA remains a LAN-side
  push (dev machine joins the LandYacht AP), and future cloud-fetched updates are a
  brain job (brain downloads via STA, pushes on the LAN).
- **CYD = renderer + buttons. Brain = memory + calculator.** The CYD displays and offers
  the physical touch surface for display-adjacent settings; the brain stores config,
  keeps history, and computes anything that needs memory (min/max, trends, graphs).
- **Safety limits are NOT configurable.** Users configure convenience (timezone, names,
  upstream WiFi). Safety-critical thresholds (battery-temp alert 113°F, etc.) stay
  compiled-in constants. ⚑ Liability: no user-set limit may enable a dangerous condition.

## 2. Beta scope

**In:** the three config buckets that make first-install work faithfully:
1. **Network** — upstream WiFi credentials for the brain's STA side (user-set, runtime,
   re-settable every campground).
2. **Locale** — timezone (set at install; adjustable later from the CYD — the existing
   "tap the clock to configure" earmark). Units (°F etc.) if the interview wants it.
3. **Fleet roster** — which nodes exist on this system. **[LEAN]** brain auto-discovers
   from heartbeats and the interview only confirms/names what it saw, instead of making
   the user declare hardware manually. Roster is what lets the system say "gray-water
   node is MISSING" rather than silently not rendering it.

**Out (deferred, deliberately thin when it comes):** behavior config — publish
intervals, display preferences, logging windows. Will be a short whitelist, never
safety limits (see Doctrine).

## 3. First-install interview (captive portal)

- User assembles hardware, powers up, joins the **"LandYacht" AP from a phone** → the
  brain hijacks the first web lookup (DNS catch-all) so the phone **auto-pops the
  interview page** — no address to type. Same pattern as Tasmota/WLED onboarding.
- **⚠ Firmware change required (review finding):** the bench build (fw 0.2.1) brings the
  AP up only *after* the STA associates — a virgin unit has no upstream creds, so the AP
  would never rise and the interview could never start. The config build needs a **setup
  mode**: AP comes up STA-independently whenever no upstream creds are stored (and as a
  fallback after prolonged STA failure); once creds exist, the AP follows the STA channel
  as today. UX note: when creds are first saved and the STA associates, the AP hops to
  the STA's channel and briefly drops the phone — the interview page should say so.
- Served by the brain (S3 has the headroom for a pleasant page, not a 1998 form). Port
  sanity (reviewed): DNS 53, HTTP 80, MQTT 1883, OTA 3232/mDNS 5353 — no clashes; the
  no-NAT stance actually *helps* phones detect the portal. The interview page runs plain
  HTTP with no page auth — acceptable because it's only reachable on the WPA2 AP; note
  it, don't over-engineer it.
- Interview collects: upstream WiFi (scan + pick + password), timezone, roster
  confirm/name (from auto-discovery), and any beta-minimal extras (units).
- Writes to the brain's config store; re-runnable later (e.g. from a "setup mode").
- Config UI is **brain-served web page, full stop** (decided). The CYD is the second
  surface only for display-adjacent, living adjustments (below).

## 4. Config storage & distribution

- **Store:** brain NVS (or a small LittleFS JSON) = single source of truth.
- **Distribution = how a stored value reaches the device that acts on it.** PicoMQTT has
  no retained messages (decided: staying with it anyway), so:
  - On boot, a device **subscribes to its `landyacht/config/<area>` topics first**, then
    publishes `landyacht/config/request` → brain replies on those topics (order matters —
    request-before-subscribe is a reply race).
  - On change, brain announces the new value on the same topics.
  - Devices hold a working copy in RAM; brain is authoritative.
  - **Schema versioning (review finding):** every config payload carries a `cfg_ver`
    field from day one — mixed-firmware fleets are inevitable mid-upgrade, and unversioned
    replay is how they break silently.
  - **Brain reboot mid-trip:** config survives (NVS); the fleet is briefly broker-less and
    the CYD goes blank until reconnect — acceptable, nodes already auto-reconnect.
  - PicoMQTT feasibility confirmed in review: the request/reply pattern works on the
    plain `Server` API (server-side subscribe sees client publishes; server publishes
    reach subscribers).
  ⚑ This is the first real use of the "brain remembers" machinery — config replay and
  data-cache replay are the same mechanism (PicoMQTT server hooks).

## 5. CYD-owned settings (display-adjacent)

- **Leveling offset** — driver manually levels the bus to the position they want as
  reference, presses "SET LEVEL" on the CYD's leveling screen; bubbles thereafter render
  relative to that offset. Ownership **[LEAN]**: *CYD is the button, gyro node is the
  keeper, brain is the backup* — the gyro stores the offset in its own flash and
  publishes **corrected** pitch/roll (every consumer everywhere agrees on "level"; the
  old Phase-4 "MQTT calibration command" sketch becomes this), and the brain backs the
  offset up so a replaced gyro board can be restored.
- **Timezone adjust** — the clock screen can correct timezone mid-trip (install
  interview sets the initial value).

## 6. Node cadence classes & brain logging (phase 2 of this section)

Three classes, from Tai's power/reporting notes:

| Class | Nodes | Cadence | Why |
|---|---|---|---|
| **Always-alive** | bms (battery), cyd, brain | continuous / real-time | battery status must be exact at a glance |
| **Periodic** | temp (≤1/min), tanks (slow) | minutes | nothing changes fast; saves power/traffic |
| **Wake-on-demand** | gyro (future: lithium + deep sleep) | only while the LEVEL screen is active | battery-powered; radio off in deep sleep |

- **History/graphs:** brain logs periodic topics so the CYD can graph **24h / week / 30
  days** (temp first). Sizing: 30d @ 1/min ≈ 43k samples ≈ ~350KB — trivial for 8MB
  PSRAM. **[LEAN]** persist ring buffers to the brain's flash (LittleFS) so graphs
  survive power loss; SD card is a future expansion, not a beta need.
  **Flash-wear caveat (review finding):** persistence must be append-only with periodic
  flushes (e.g. hourly), never per-sample rewrites — naive 1/min writes would wear the
  flash. A brain reboot loses only the samples since the last flush; fine.
- **Gyro power redesign — RESOLVED as a layering rule (Tai, 2026-07-11):** the gyro's
  *data contract* is invariant across the power redesign — same topics, same corrected
  pitch/roll (§5), same route to the CYD. What the deep-sleep architecture changes is
  only the *duty cycle*, which touches two presentation-layer things: (1) **liveness
  semantics** — the CYD must read a sleeping gyro as "asleep by design," not "missing";
  the roster's cadence class (wake-on-demand) gives it that vocabulary, replacing the
  blanket 600s window; (2) **wake latency budget** — opening the LEVEL screen triggers
  the wake, and the screen shows a "waking gyro…" state until the first sample lands
  (duty-cycled ESP-NOW listening = multi-second latency; acceptable because it's a
  deliberate, attended action). Shape: deep asleep by default → full-WiFi streaming
  while the LEVEL screen is active → generous shutdown grace. Circuit + exact wake
  mechanism decided in the gyro design session (Tai's prior ESP-NOW project as reference).
- **CYD graph access:** CYD asks (`landyacht/history/request` with window), brain
  answers with a downsampled series — CYD stays a renderer.
- **Gyro wake path (future build, circuit is Tai's):** deep-sleeping ESP32 radios are
  OFF, so "wake by radio" = wake briefly on a timer, listen for a fast **ESP-NOW** ping
  (no WiFi association needed, ms-fast), stay up in full WiFi mode while leveling is
  active. Tai has a prior ESP32 project using this radio-wake pattern — review it when
  this builds.

## 7. secrets.h untangling

Current `secrets.h` conflates true secrets with plumbing. Target split:
- **Stays secret (gitignored, tiny):** OTA password, AP password, bench WiFi creds.
- **Becomes committed defaults:** mode selection, broker addresses, tunables — repo
  builds out-of-the-box.
- **New `LY_TEST_MODE 3` = "bench-brain":** home WiFi as today, but broker = the wroom's
  IP instead of the Mac. Cheapest possible cutover proof: flash ONE node with mode 3,
  watch it talk through the brain; rollback = flip back. No AP dependency, no fleet risk.
  **Prerequisite (review finding):** the wroom's home-LAN IP is DHCP-assigned — give it a
  **DHCP reservation on the home router** (or a static-IP bench config) so mode 3 has a
  stable address to bake. Accepted baked config; mode 3 is bench-only by definition.
  ⚑ **End users never need this.** The reservation is a bench-only artifact of nodes
  reaching the brain across a *home router's* network. In production the brain IS the
  network: it runs the AP and hands out the addresses, and it always lives at the fixed
  SoftAP address **192.168.4.1** — a constant burned into every node. No discovery, no
  router settings, nothing for a user to configure.

## 8. Sequencing (each step on its own branch, per the rollback rule)

1. **This doc** reviewed/committed (`config-design` branch).
2. **Mode-3 one-node brain proof** — first C3 talking through the brain's broker.
3. **Config store + boot-sync protocol** on the brain (bench).
4. **Captive-portal interview** (bench: join the AP with a phone, run the interview).
5. **History logging** (temp first) + CYD graph screen.
6. **True cutover:** nodes onto the LandYacht AP + 192.168.4.1 (`LY_TEST_MODE 0`), one
   node first, then the fleet. Pre-brain firmware stays recoverable on
   `phase1-bms-bringup-cyd-port`; brain-bench milestone on `wroom-bringup`.

## 9. Open questions (Tai's call)

- Confirm the three **[LEAN]**s: leveling-offset ownership (gyro-as-keeper), roster
  auto-discover-then-confirm, flash-persisted history.
- Interview extras: units? tank sizes? (beta-minimal vs collect-once-now)
- Gyro battery circuit + wake pattern — separate design session (Tai's prior ESP-NOW/BLE
  wake project as reference).
- When behavior config eventually lands: the whitelist of what's user-tunable.
