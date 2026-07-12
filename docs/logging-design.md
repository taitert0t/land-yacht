# Land Yacht — Brain Data-Logging Subsystem Design

Status: **IMPLEMENTED fw 0.4.2**. §9 reply-topic question answered in code:
per-request `landyacht/history/reply/<req>`. Ingest fixes: 2048 parse doc,
backdated-within-48h accepted.

Original status: DRAFT for Tai's review (brainstormed 2026-07-11, orchestrator session).
Scope: how the **brain** (`modules/wroom-node/`, ESP32-S3, 8MB flash + 8MB PSRAM,
PicoMQTT broker) caches and logs fleet topics so the CYD can graph **24h / week /
30d**, and so battery-powered nodes can sleep instead of streaming. Builds on
`docs/config-design.md` §6 (cadence classes + history/graph contract — this doc
*is* that contract's implementation) and §4 (config request/reply pattern, reused
here). This **supersedes `docs/data-logging.md`** (the old Pi/InfluxDB/Grafana
stack, dead under the no-Pi pivot — see `DECISIONS.md` §1).

> Items marked **[LEAN]** are the orchestrator's recommendation, flagged for Tai's
> confirmation. ⚑ marks the *why* on anything load-bearing. Open questions for Tai
> are collected in §9.

---

## 1. Doctrine (inherited, don't re-litigate)

- **Brain = memory. CYD = renderer.** The brain logs; the CYD only *asks and draws*
  (config-design §1). No node ever reads history — data flows node → brain (sink).
- **Flash-wear rule is absolute** (config-design §6): append-only, batched, **~hourly
  flush, never per-sample rewrites.** A reboot may lose only the samples buffered
  since the last flush — that's the entire acceptable loss budget.
- **Logging is app-level**, unrelated to MQTT QoS/retention. PicoMQTT stays QoS-0,
  no retention (DECISIONS §1).
- **Store UTC, render local.** Timezone is a *display* concern on the CYD; storage is
  timezone-agnostic epoch. Logging adds **zero** to the config surface for beta (§7).

---

## 2. What gets logged (per cadence class)

Fleet topics today (from `modules/*/src` + DECISIONS §6). "Log?" is the beta decision.

| Class | Topic | Payload | Native rate | Log? | Ingest policy |
|---|---|---|---|---|---|
| Always-alive | `battery/bms` | `{soc,volts,amps,watts,...}` | 5 s | **soc, volts, amps** | **decimate** — chatty; keep last value, sample at the 1/min raw-tier boundary |
| Always-alive | `battery/bms/cells` | `{mv[8],delta_mv,min,max}` | 30 s | no | live-only; 8-wide, not a graph series (min/max already shown live) |
| Periodic | `temp/inside` | `{avg_c}` | ≤1/min | **yes** | log every message (already at target rate) |
| Periodic | `temp/outside` | `{c}` | ≤1/min | **yes** | log every message |
| Periodic | `temp/battery` | `{c}` | ≤1/min | **yes** | log every message |
| Periodic | `water/fresh` | `{pct}` | slow | **yes** | log every message |
| Periodic | `water/gray` | `{pct}` | slow | **yes** | log every message |
| Periodic | `fuel/level` | `{pct,mode}` | 600 s / 5 s filling | **yes** | log every message (filling bursts are fine — still ≥5 s) |
| Wake-on-demand | `gyro/level` | `{pitch,roll,level}` | only while LEVEL active | **no** | ⚑ ephemeral, live-only. Pitch/roll has no historical value — you level *now*. Not logged. |
| — | `system/heartbeat` | node liveness | 30 s | no | roster/liveness, not a graph series |

**Beta logged series (8):** `temp/inside`, `temp/outside`, `temp/battery`,
`water/fresh`, `water/gray`, `fuel/level`, `batt/soc`, `batt/volts`.
(`batt/amps` optional — cheap to add, useful for solar-recovery graphs. **[LEAN]** include it → 9 series.)

⚑ **Decimate vs log-every-message:** the only chatty topic is `battery/bms` (12×/min).
Logging every message would 12× its storage for no graph benefit at 24h/300px
resolution. The raw tier is 1/min, so the brain keeps the most-recent BMS value in
RAM and commits one sample per minute (with min/mean/max already available for the
aggregate tiers — see §3). Everything else is already ≤1/min → logged verbatim.

**Future field:** the real temp node is **temp+humidity** (DECISIONS "temp/humidity
node"). The record layout reserves a second value slot per sample (§3) so humidity
lands without a format break.

---

## 3. Storage: tiered rings, PSRAM working set, hourly LittleFS flush

### 3.1 Backing store
- **PSRAM (8MB):** the live working set — full rings for every series/tier. Trivially
  small (below), so PSRAM is never the constraint.
- **LittleFS on the `spiffs` partition** (`default_8MB.csv`: `0x180000` = **1.5MB**,
  ~1.4MB usable after FS overhead). Persistence so graphs survive power loss.
- **SD card:** future cold archive (§8), not a beta dependency.

### 3.2 Record format — compact fixed-width binary
⚑ **Reject JSON-lines:** 3–5× larger, slow to parse, and defeats fixed-slot ring math.
Binary fixed-width records give O(1) indexing and predictable budgets.

Values stored as **int16 centi-units** (×100): covers temp −327.68..327.67 °C,
pct 0–100, centivolts to 655 V, deci-amps. `0x8000` = sentinel "no data / gap".

```
Raw sample record (6 bytes):
  u32  ts_epoch      // seconds, UTC (see §4 for the unsynced case)
  i16  value         // centi-units

Aggregate record (10 bytes):
  u32  ts_epoch      // bucket start
  i16  min
  i16  mean
  i16  max
```
When humidity lands, the temp series' record grows a second `i16` (raw → 8 B); the
file header's `fmt_ver` (below) gates the reader. ⚑ **[LEAN]** reserve the slot now
by shipping temp raw records at 8 B from day one (humidity = sentinel until the node
exists) — avoids a migration. (Open Q for Tai: reserve-now vs version-bump-later.)

### 3.3 Tiers (the actual retention plan)

| Tier | Resolution | Retention | Slots/series | Rec size | Bytes/series |
|---|---|---|---|---|---|
| **T0 raw** | 1 / min | **48 h** | 2 880 | 6 B | 17.3 KB |
| **T1** | 10-min min/mean/max | **7 d** | 1 008 | 10 B | 10.1 KB |
| **T2** | hourly min/mean/max | **30 d** | 720 | 10 B | 7.2 KB |

**Per series ≈ 34.6 KB.** Rollup: T0 samples roll into a T1 bucket every 10 min, T1
into T2 every hour — the brain computes the aggregate as samples arrive, no re-scan.

### 3.4 Budget math (the ~1.4MB partition)
- 9 series × 34.6 KB ≈ **312 KB** on flash. **~22%** of the 1.4MB partition.
- Headroom is deliberate: leaves ~1MB for LittleFS metadata, config JSON (config-design
  §4), captive-portal assets, and future series. **[LEAN]** cap the logging store at a
  **512 KB soft budget**; a series-count guard refuses new series past it rather than
  starving config.
- PSRAM mirror ≈ same 312 KB of 8MB → **~4%.** Non-issue.

### 3.5 Flush model (append-mostly, hourly)
Each series/tier is a **fixed, pre-allocated ring file** (header + N slots). Writes
accumulate in the PSRAM ring; **once per hour** the brain commits the ~60 new raw
slots (and any closed aggregate slots) plus the tiny header to flash in one batched
write. ⚑ This is append-mostly: a 48h ring rewrites ~one 4KB LittleFS block/hour/series
(24 writes/day/block) — well inside wear tolerance, and LittleFS wear-levels beneath
that. **No per-sample write ever touches flash.**

File header (per file):
```
u16 fmt_ver   u16 series_id   u16 slot_size   u16 slot_count
u32 head      u32 count       u32 base_epoch  u8 flags(synced,...)
```

### 3.6 Startup recovery
On boot the brain reads every tier file into its PSRAM ring and rebuilds the in-memory
index from the header. **History lost = only what was buffered since the last flush**
(≤1h of raw T0; closed aggregates are already on flash). The current partial-hour
aggregate is recomputed as new live samples arrive. Matches config-design §6's
"reboot loses only samples since the last flush; fine."

---

## 4. Timestamps: brain stamps arrival; graceful with no internet

Nodes have **no synced RTC** (sleepy nodes especially). **The brain is the clock** and
stamps every sample. The brain gets NTP via its STA/upstream link *when a campground/
hotspot is present* — but must log correctly with **no internet at all**.

**Chosen model — single mutable `boot_epoch` anchor + read-time re-anchor:**
- The brain holds `boot_epoch` = the UTC time at `millis()==0`. Every stamp =
  `boot_epoch + uptime_s`, stored as the u32 `ts_epoch`.
- **NTP available:** `boot_epoch = ntp_now − uptime_s`. Samples are born `synced`.
  Persist `boot_epoch` to NVS. Typical campground case → most data is born correct.
- **No NTP this session:** seed `boot_epoch` from the last-persisted NVS anchor (best
  guess; the reboot gap is unknowable). Samples are stamped and flagged **`unsynced`**
  in their flush segment's header. Time is *monotonic and internally consistent* within
  the session, just not proven wall-clock.
- **NTP lands mid-session:** compute the true `boot_epoch`, store the **correction
  offset** (Δ = true − provisional) against the unsynced segments. ⚑ **Do NOT rewrite
  stored timestamps** — that violates the no-rewrite/wear rule. The **query layer (§5)
  applies Δ at read time.** Future samples are stamped with the corrected anchor.

⚑ **Why this over pure monotonic uptime:** uptime resets every reboot and can't align
multi-boot history on one axis; epoch-with-anchor keeps a single continuous timeline,
degrades to "relative time" only while unsynced, and **snaps to wall-clock** the moment
NTP appears — at zero flash cost. Graphs of unsynced data render on a relative axis
("−24h → now") until first sync, which is exactly what a user without internet expects.

---

## 5. Sleepy-node ingest contract

Two behaviors, one contract, fully backward-compatible.

**Plain node** (fuel, tanks, wired temp): publishes normally, e.g. `{"c":21.5}`.
Brain stamps arrival = `now`. Unchanged.

**Burst-capable node** (the battery temp/humidity unit): wakes, publishes buffered
readings, sleeps. It has **no clock**, so it reports **relative age**:
```
Single:  {"c":21.5,"age_s":540}                 // taken 540 s before this publish
Batch:   {"batch":[{"c":21.5,"age_s":540},
                   {"c":21.6,"age_s":480}, ...]} // one wake, one publish
```
- Brain timestamps each reading at `now − age_s`. ⚑ **Relative, not absolute** — this
  is *why* the node needs nothing from the brain to log correctly.
- **`age_s` absent ⇒ 0.** Plain nodes are unaffected; the field is purely additive.
- **Batch** preferred (one radio wake, one publish). ~12 readings of
  `{"c":NN.N,"age_s":NNN}` fit the 512B publish budget; the node caps batch size to
  stay under it (same discipline as the BMS 484-byte cap, DECISIONS §6).
- **Idempotency:** brain dedupes by `(series, computed_ts)` at minute resolution, so a
  node that re-bursts after a failed sleep/ack doesn't double-log.

**"What did I miss?" — the brain does NOT answer this, by design.** ⚑ History flows
one way (node → brain). A waking temp node is a *producer*, not a consumer — it has
nothing to catch up on. The only history consumer is the CYD (always-alive) via §6.
The *one* thing a sleepy node may want on wake is fresh **config**, and that already
has a mechanism (config-design §4 request/reply) — out of scope here. So: no
backfill-to-node protocol. This keeps sleepy nodes maximally dumb.

---

## 6. Query protocol for the CYD (the 512B constraint)

**Request** — CYD publishes `landyacht/history/request`:
```json
{"req":7,"series":"temp/inside","window":"24h","points":300}
```
`window ∈ {24h,7d,30d}` → selects tier T0/T1/T2. `points` optional (default 300, sized
for the 320px graph). For aggregate tiers, optional `field ∈ {mean,min,max}` (default
mean; a min/max band is a future nicety).

**Downsample to a uniform grid.** The brain buckets the tier into ≤`points` evenly
spaced buckets. ⚑ Because the grid is uniform, the reply ships **values only** — the
CYD reconstructs each x as `t0 + i·dt`. Halves the payload vs per-point objects.

**The hard constraint: CYD PubSubClient buffer is 512B.** A 300-point series cannot
fit in one 512B message. Decision:

- **Chunk the reply, and modestly raise the CYD buffer to 1 KB** (`setBufferSize(1024)`).
  ⚑ Not to 4KB+: the CYD's heap is precious (LVGL OOM-freeze work, DECISIONS §4) —
  1 KB is a safe bump. And not staying at 512: too tight to be worth micro-fitting.
- **Reply** on `landyacht/history/reply` (or `.../reply/<req>`), one message per chunk:
```json
{"req":7,"s":0,"tot":4,"t0":1720000000,"dt":288,"unit":"c","v":[2135,2140,...]}
```
  `s`=chunk seq, `tot`=total chunks, `t0`+`dt` define the grid, `v`=int16 centi-units
  (sentinel `-32768` = gap). ~80 values ≈ ~500B payload < 1KB buffer → **300 points ≈ 4
  chunks.**
- **Unsynced re-anchor (§4):** the brain applies the correction offset to `t0` before
  replying, so the CYD always receives wall-clock (or honestly-relative) time and never
  sees the raw storage anchor.
- **Loss handling (PicoMQTT is QoS-0):** the CYD tracks a received-`s` bitmap; if all
  `tot` chunks haven't arrived within ~2 s, it **re-requests the whole series** (simple,
  beta-adequate). A single missing bucket also renders as a gap rather than blocking.

⚑ **Why chunk-plus-1KB over one big buffer:** it respects the CYD's real RAM ceiling,
degrades gracefully under QoS-0 loss, and the value-only uniform grid keeps chunk count
low. Tradeoff accepted: ~4 messages per graph load and a reassembly buffer on the CYD.

---

## 7. Config surface: zero knobs for beta (agreed)

Per config-design §2 ("behavior config… deferred, deliberately thin") and §1 (safety
limits never configurable): **all logging parameters are compiled-in constants in
brain firmware — tiers, retentions, cadences, the logged-series list, flush interval,
downsample defaults. No runtime logging knobs ship in beta.** ⚑ Justification: none of
it is safety-relevant, the defaults serve every user, and adding knobs now is pure
surface area with no beta payoff. The one adjacent config that already exists —
**timezone** — touches only *display* (CYD renders local from stored UTC), never
storage. When behavior config eventually lands (config-design §9), the natural first
logging knob is **retention window / which series**; explicitly *not now*.

---

## 8. Future: SD card + schema migration

- **SD expansion path:** same tier/record format, larger backing store → longer
  retention (finer raw tier, months–year of aggregates) and the bulk store for a future
  camera/security Pi tier (DECISIONS §8). Model: **LittleFS = hot cache, SD = cold
  archive** — the brain writes both; the SD holds extended T2/older tiers. No format
  change, just more slots and an extra storage tier under the same query API.
- **Schema migration:** every file header carries **`fmt_ver`** (mirrors config-design
  §4's `cfg_ver` discipline — versioned from day one). Migration is append-only: new
  fields extend the record (e.g. humidity's second `i16`, §3.2); a newer reader handles
  older `fmt_ver` files; a format break bumps `fmt_ver` and migrates lazily on read.
- **Adding a series** = allocate its ring files against the §3.4 budget guard; no
  migration of existing series.

---

## 9. Open questions (Tai's call)

- **Confirm the [LEAN]s:** (a) include `batt/amps` as a 9th logged series; (b) reserve
  the humidity `i16` slot in temp records *now* (8B raw) vs version-bump when the
  temp/humidity node lands; (c) 512 KB soft budget cap on the logging store.
- **Tiers:** are 48h-raw / 7d-10min / 30d-hourly the right resolutions, or do you want
  finer raw (e.g. 30s) given the huge PSRAM/flash headroom?
- **CYD buffer bump to 1 KB** — acceptable given the LVGL heap pressure, or keep 512 and
  accept more/smaller chunks?
- **`gyro` truly not logged?** Confirm pitch/roll history has no value (leveling is a
  live, attended action — this doc assumes yes).
- **Reply topic shape:** shared `landyacht/history/reply` (one CYD consumer today) vs
  per-request `.../reply/<req>` (future multi-consumer, e.g. brain web page).
