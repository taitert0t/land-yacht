# Land Yacht — Temp/Humidity Battery Node (design draft for discussion)

Status: **DRAFT — for the design session with Tai** (2026-07-11). This hashes out the
firmware/system side as far as it goes without him; the **circuit design is Tai's**, and
several forks below are deliberately left as his calls. Builds on
`docs/logging-design.md` §5 (the sleepy-node burst contract was designed around this
unit) and `docs/config-design.md` §6 (wake-on-demand/periodic cadence classes).

## 1. Concept

A **small self-contained unit** — ESP32 + temp/humidity sensor + lithium cell — that a
user sticks anywhere. No wiring, no mains. It is the fleet's first true battery node and
the primary customer of the brain's data logging.

**One hardware design, deployed multiple times.** The existing topics already imply three
placements (`temp/inside`, `temp/outside`, `temp/battery`); the same unit covers all of
them, each instance configured with its location. This makes it the first *product-like*
node: build several, label them, stick them where needed.

## 2. Duty cycle & battery budget (the core tradeoff)

The unit spends its life in deep sleep (~10 µA), waking only to sample and (sometimes)
transmit. Sampling is nearly free (µA-class I2C sensor, no radio); **transmitting is the
battery killer** — a WiFi wake (associate + DHCP + MQTT connect + publish) costs ~2–4 s
at ~100–150 mA. So the design separates **sample cadence** from **publish cadence**,
which the logging design's batch contract exists for:

| Strategy | Sample | Publish | Tile staleness | Est. life (3000 mAh 18650) |
|---|---|---|---|---|
| A: publish every sample | 1/min | 1/min | none | **weeks** — dead on arrival |
| B: batch, frequent | 1/min | every 10 min (batch of 10, `age_s`) | ≤10 min | ~1 year |
| C: batch, thrifty | 1/min | hourly (batch of 60) | ≤1 h | **multi-year** |

**[LEAN] Strategy B** — a ≤10-minute-stale temperature tile is honest for a van (temps
move slowly), a year between charges is a real product experience, and the CYD's 24h
graph (1/min raw tier) stays fully populated because *every sample* still arrives via
the batch. C is the fallback if the circuit ends up with a smaller cell. (Note: a batch
of 10 readings fits one 512B publish; hourly batches need 2–3 chunked publishes — both
within the logging design's contract.)

## 3. Radio: two credible architectures

- **(a) WiFi burst — v1, works today.** Wake → join LandYacht AP → MQTT publish batch →
  sleep. Zero brain changes; the ingest contract already handles it. Cost: the ~2–4 s
  association is 90% of the energy budget.
- **(b) ESP-NOW → brain gateway — the battery-life endgame.** Wake → fire an ESP-NOW
  frame at the brain's MAC (~50 ms awake, **no association**) → sleep; the brain
  republishes onto its own broker as normal MQTT. 10–50× less awake time per publish →
  Strategy B stretches toward multi-year. Cost: a small ESP-NOW receiver in brain
  firmware + channel pinning (ESP-NOW must use the AP's channel — which the brain
  controls, so this is tractable). ⚑ Tai has a prior ESP32 project using an
  ESP-NOW/BLE-wake pattern — review it in the design session; this is the same family.

**[LEAN] Ship v1 as (a)** — it exercises the whole logging pipeline with zero new brain
code — **and design the PCB so (b) is a firmware-only upgrade** (it is: same chip, same
antenna; ESP-NOW is software).

## 4. Sensor options (for the session)

| Sensor | Measures | Accuracy | Sleep current | Notes |
|---|---|---|---|---|
| **SHT40** [LEAN] | temp + RH | ±0.2 °C / ±1.8 %RH | ~0.1 µA | modern default, tiny, I2C |
| BME280 | temp + RH + pressure | ±0.5 °C / ±3 %RH | ~0.1 µA | adds barometer (weather trend — fun on the CYD someday) |
| DHT22 | temp + RH | ±0.5 °C / ±2–5 %RH | higher | cheap but slow, dated protocol; not worth it |

## 5. What the firmware reports

Per the logging-design §5 contract (all additive fields):
```json
{"batch":[{"c":21.5,"rh":48.2,"age_s":540}, ...], "vbat":3.91, "batt_pct":76}
```
- `rh` lands in the humidity slot already reserved in the brain's record format.
- **`vbat`/`batt_pct`** — battery self-reporting on every publish (ADC divider on the
  cell; firmware needs to know the divider ratio → circuit input). The CYD/roster can
  then surface "temp-inside battery low" — a node that dies silently in a wall cavity is
  the failure mode to design against.
- Heartbeat: a sleepy node publishes its heartbeat only when awake — the roster's
  wake-on-demand/periodic class (config-design §6) tells the CYD its silence is normal.
  Liveness window for this class = ~2× publish cadence.

## 6. Identity & placement (needs the config system)

Each physical unit must know *which* placement it is (`inside` / `outside` / `battery` /
user-defined). Options for the session:
- **(i) Per-unit NVS set once at first boot** via a tiny setup flow (long-press button →
  unit raises its own micro-AP → pick placement) — self-contained but duplicates portal
  machinery on a battery node.
- **(ii) Brain-assigned:** unit ships with its MAC as identity; the brain's interview
  page assigns placement to MACs (roster maps MAC → label/topic); unit asks the brain
  once per wake (or caches in NVS after first assignment). Fits the "nodes are dumb,
  brain is memory" doctrine. **[LEAN]**
- (iii) Compile-time — fine for Tai's own three units, dead end for the product story.

## 7. Open questions for the design session (Tai)

1. Strategy B vs C (publish every 10 min vs hourly) — or per-unit choice?
2. Sensor: SHT40 vs BME280 (is pressure/weather-trend worth it?)
3. Radio v1: agree WiFi-burst first, ESP-NOW as the upgrade path? (And dig out the prior
   ESP-NOW project as reference.)
4. Circuit (all Tai's domain): cell format (18650 vs LiPo pouch), charging (USB-C +
   TP4056-class?), vbat divider ratio, physical enclosure, and whether a wake/setup
   button exists on the case.
5. Placement identity: (i) vs (ii) above.
6. How many units for the bus? (3 implied by existing topics; spares?)
