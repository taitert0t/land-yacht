// ============================================================
//  LandYacht — brain history store implementation (§3/§4)
//  - PSRAM rings via heap_caps_malloc(MALLOC_CAP_SPIRAM); if the
//    board reports no PSRAM the T0 tier degrades to 6h on internal
//    heap (loud log) instead of refusing to boot.
//  - Ring files /h<sid>_t<tier>.bin: 21B packed header + N slots.
//    Hourly flush writes header + only the slots dirtied since the
//    last flush (append-mostly, ≤2 contiguous writes on wrap).
//  - 512KB soft budget guard (§3.4): series allocation stops (and
//    logs) rather than starving config/portal storage.
// ============================================================
#include "history_store.h"
#include <LittleFS.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <time.h>

namespace hist {

// ---- series table (§2, resolved: 9 series incl. batt/amps) ----
const SeriesDef SERIES[NUM_SERIES] = {
  { "temp/inside",  "c",   true  },   // 0
  { "temp/outside", "c",   true  },   // 1
  { "temp/battery", "c",   true  },   // 2
  { "water/fresh",  "pct", false },   // 3
  { "water/gray",   "pct", false },   // 4
  { "fuel/level",   "pct", false },   // 5
  { "batt/soc",     "pct", false },   // 6
  { "batt/volts",   "v",   false },   // 7
  { "batt/amps",    "a",   false },   // 8
};

int seriesIdByName(const char* name) {
  if (!name) return -1;
  for (uint8_t i = 0; i < NUM_SERIES; i++)
    if (strcmp(SERIES[i].name, name) == 0) return i;
  return -1;
}

// ---- tier geometry (§3.3; T0 degraded if no PSRAM) ----
static const uint32_t T0_FULL_SLOTS = 2880;   // 48h @ 1/min
static const uint32_t T0_DEGR_SLOTS = 360;    // 6h fallback, internal heap
static const uint32_t T1_SLOTS      = 1008;   // 7d @ 10min
static const uint32_t T2_SLOTS      = 720;    // 30d @ hourly
static const uint32_t T1_BUCKET_S   = 600;
static const uint32_t T2_BUCKET_S   = 3600;
static const uint32_t FLUSH_MS      = 3600UL * 1000UL;
static const uint32_t SOFT_BUDGET   = 512UL * 1024UL;   // §3.4 [LEAN] cap

struct __attribute__((packed)) Raw6  { uint32_t ts; int16_t v; };
struct __attribute__((packed)) Raw8  { uint32_t ts; int16_t v; int16_t v2; };
struct __attribute__((packed)) Agg10 { uint32_t ts; int16_t mn; int16_t mean; int16_t mx; };

struct __attribute__((packed)) FileHdr {   // §3.5
  uint16_t fmt_ver;
  uint16_t series_id;
  uint16_t slot_size;
  uint16_t slot_count;
  uint32_t head;        // next write index
  uint32_t count;       // filled slots
  uint32_t base_epoch;  // boot anchor at flush time
  uint8_t  flags;       // bit0 = anchor was NTP-synced at flush
};

struct Ring {
  uint8_t* buf = nullptr;
  uint16_t slotSize = 0;
  uint32_t slotCount = 0;
  uint32_t head = 0;         // next write index
  uint32_t count = 0;
  uint32_t written = 0;      // monotonic slots written this session
  uint32_t flushed = 0;      // monotonic slots flushed
};

static Ring     s_ring[NUM_SERIES][TIER_COUNT];
static bool     s_ok = false;
static uint32_t s_t0Slots = T0_FULL_SLOTS;
static uint32_t s_lastFlushMs = 0;

// open aggregate buckets (recomputed after reboot as samples arrive, §3.6)
struct OpenAgg { uint32_t start = 0; int16_t mn = 0; int32_t sum = 0; uint32_t cnt = 0; int16_t mx = 0; };
static OpenAgg  s_t1open[NUM_SERIES];
static OpenAgg  s_t2open[NUM_SERIES];
static uint32_t s_lastMinute[NUM_SERIES] = {0};

// ---- time anchor (§4) ----
static Preferences s_prefs;
static uint32_t s_bootEpoch = 0;   // UTC at millis()==0 (provisional until sync)
static bool     s_synced    = false;
static int32_t  s_delta     = 0;   // true - provisional, for pre-sync stamps
static uint32_t s_syncRaw   = 0;   // provisional epoch at the moment sync landed

uint32_t nowEpoch()   { return s_bootEpoch + millis() / 1000UL; }
bool     timeSynced() { return s_synced; }

uint32_t correctedTs(uint32_t rawTs) {
  // Session-local re-anchor: stamps made before this session's NTP sync get
  // Δ added at READ time (stored bytes never rewritten — wear rule §4).
  // Unsynced stamps from PRIOR sessions keep the NVS best-guess anchor.
  if (s_delta != 0 && rawTs < s_syncRaw) return (uint32_t)((int64_t)rawTs + s_delta);
  return rawTs;
}

// ------------------------------------------------------------------
static const char* ringPath(uint8_t sid, uint8_t tier, char* buf, size_t n) {
  snprintf(buf, n, "/h%u_t%u.bin", sid, tier);
  return buf;
}

static void* ringAlloc(size_t n, bool preferPsram) {
  if (preferPsram && psramFound()) {
    void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (p) return p;
  }
  return heap_caps_malloc(n, MALLOC_CAP_8BIT);
}

static uint16_t slotSizeFor(uint8_t sid, uint8_t tier) {
  if (tier == T0) return SERIES[sid].twoVals ? sizeof(Raw8) : sizeof(Raw6);
  return sizeof(Agg10);
}
static uint32_t slotCountFor(uint8_t tier) {
  if (tier == T0) return s_t0Slots;
  return (tier == T1) ? T1_SLOTS : T2_SLOTS;
}

// §3.6 startup recovery: read header+slots back into the PSRAM ring.
static void recoverRing(uint8_t sid, uint8_t tier, Ring& r) {
  char path[24];
  File f = LittleFS.open(ringPath(sid, tier, path, sizeof(path)), "r");
  if (!f) return;
  FileHdr h;
  if (f.read((uint8_t*)&h, sizeof(h)) != sizeof(h) ||
      h.fmt_ver != FMT_VER || h.series_id != sid ||
      h.slot_size != r.slotSize || h.slot_count != r.slotCount ||
      h.head > r.slotCount || h.count > r.slotCount) {
    Serial.printf("[hist] %s: stale/mismatched header — reinit\n", path);
    f.close();
    return;
  }
  size_t want = (size_t)r.slotCount * r.slotSize;
  if (f.read(r.buf, want) == want) {
    r.head = h.head;
    r.count = h.count;
  } else {
    Serial.printf("[hist] %s: short read — reinit\n", path);
    r.head = r.count = 0;
  }
  f.close();
}

bool begin() {
  // -- time anchor first: every stamp needs it --
  s_prefs.begin("hist", false);
  uint32_t anchor = s_prefs.getULong("anchor", 1767225600UL);  // 2026-01-01 floor
  s_bootEpoch = anchor;             // best guess; unsynced until NTP (§4)
  s_synced = false;

  if (!psramFound()) {
    s_t0Slots = T0_DEGR_SLOTS;
    Serial.println("[hist] !!! no PSRAM found — T0 degraded to 6h on internal heap !!!");
  }

  // -- budget guard (§3.4): flash footprint must stay under the soft cap --
  uint32_t flashBytes = 0;
  for (uint8_t s = 0; s < NUM_SERIES; s++)
    for (uint8_t t = 0; t < TIER_COUNT; t++)
      flashBytes += sizeof(FileHdr) + slotSizeFor(s, t) * slotCountFor(t);
  if (flashBytes > SOFT_BUDGET) {
    Serial.printf("[hist] REFUSED: %lu B exceeds 512KB soft budget — no logging\n",
                  (unsigned long)flashBytes);
    return false;
  }

  // -- allocate rings (PSRAM working set) + recover from flash --
  for (uint8_t s = 0; s < NUM_SERIES; s++) {
    for (uint8_t t = 0; t < TIER_COUNT; t++) {
      Ring& r = s_ring[s][t];
      r.slotSize  = slotSizeFor(s, t);
      r.slotCount = slotCountFor(t);
      size_t bytes = (size_t)r.slotSize * r.slotCount;
      r.buf = (uint8_t*)ringAlloc(bytes, true);
      if (!r.buf) {
        Serial.printf("[hist] alloc FAILED s%u t%u (%u B) — no logging\n", s, t, (unsigned)bytes);
        // Free everything allocated so far — no internal-heap leak on the
        // no-PSRAM fallback path.
        for (uint8_t fs = 0; fs < NUM_SERIES; fs++)
          for (uint8_t ft = 0; ft < TIER_COUNT; ft++)
            if (s_ring[fs][ft].buf) { heap_caps_free(s_ring[fs][ft].buf); s_ring[fs][ft].buf = nullptr; }
        return false;
      }
      memset(r.buf, 0, bytes);
      recoverRing(s, t, r);
    }
  }
  s_ok = true;
  s_lastFlushMs = millis();
  Serial.printf("[hist] up: %u series, %lu B flash budget, PSRAM=%s, anchor=%lu (unsynced)\n",
                NUM_SERIES, (unsigned long)flashBytes,
                psramFound() ? "yes" : "NO", (unsigned long)s_bootEpoch);
  return true;
}

// ------------------------------------------------------------------
static void writeSlot(Ring& r, const void* rec) {
  memcpy(r.buf + (size_t)r.head * r.slotSize, rec, r.slotSize);
  r.head = (r.head + 1) % r.slotCount;
  if (r.count < r.slotCount) r.count++;
  r.written++;
}

static void closeT2(uint8_t sid) {
  OpenAgg& o = s_t2open[sid];
  if (!o.cnt) return;
  Agg10 a{ o.start, o.mn, (int16_t)(o.sum / (int32_t)o.cnt), o.mx };
  writeSlot(s_ring[sid][T2], &a);
  o.cnt = 0;
}

static void foldT2(uint8_t sid, uint32_t ts, int16_t mn, int16_t mean, int16_t mx) {
  uint32_t b = ts - ts % T2_BUCKET_S;
  OpenAgg& o = s_t2open[sid];
  if (o.cnt && o.start != b) closeT2(sid);
  if (!o.cnt) { o.start = b; o.mn = mn; o.mx = mx; o.sum = 0; }
  if (mn < o.mn) o.mn = mn;
  if (mx > o.mx) o.mx = mx;
  o.sum += mean;
  o.cnt++;
}

static void closeT1(uint8_t sid) {
  OpenAgg& o = s_t1open[sid];
  if (!o.cnt) return;
  int16_t mean = (int16_t)(o.sum / (int32_t)o.cnt);
  Agg10 a{ o.start, o.mn, mean, o.mx };
  writeSlot(s_ring[sid][T1], &a);
  foldT2(sid, o.start, o.mn, mean, o.mx);   // closed 10-min buckets roll up hourly
  o.cnt = 0;
}

static void foldT1(uint8_t sid, uint32_t ts, int16_t mn, int16_t mean, int16_t mx) {
  uint32_t b = ts - ts % T1_BUCKET_S;
  OpenAgg& o = s_t1open[sid];
  if (o.cnt && o.start != b) closeT1(sid);
  if (!o.cnt) { o.start = b; o.mn = mn; o.mx = mx; o.sum = 0; }
  if (mn < o.mn) o.mn = mn;
  if (mx > o.mx) o.mx = mx;
  o.sum += mean;
  o.cnt++;
}

void commit(uint8_t sid, uint32_t ts, int16_t v,
            int16_t mn, int16_t mean, int16_t mx, int16_t v2) {
  if (!s_ok || sid >= NUM_SERIES) return;
  uint32_t minuteTs = ts - ts % 60;
  Ring& r = s_ring[sid][T0];

  if (r.count && minuteTs == s_lastMinute[sid]) {
    // Burst update / (series, minute-ts) dedupe: overwrite the last slot's
    // value in place (fuel 5s fill bursts; sleepy-node re-bursts, §5).
    uint32_t last = (r.head + r.slotCount - 1) % r.slotCount;
    uint8_t* p = r.buf + (size_t)last * r.slotSize;
    ((Raw6*)p)->v = v;
    if (SERIES[sid].twoVals) ((Raw8*)p)->v2 = v2;
    return;
  }

  if (r.count && minuteTs < s_lastMinute[sid]) {
    // BACKDATED sample (batch/age_s backfill, §5) — 0.4.2: these used to be
    // dropped as "stale". Accept them into T0 if inside the ring's window;
    // queries bucket by ts, so out-of-order ring order is harmless.
    // T0-only: no T1/T2 folding (the open-bucket rollup assumes time-ordered
    // arrival; backfill thrashing it would spray spurious aggregates).
    uint32_t spanS = r.slotCount * 60UL;
    if (minuteTs + spanS <= s_lastMinute[sid]) {
      Serial.printf("[hist] s%u: dropped backdated %lu (outside T0 window)\n",
                    sid, (unsigned long)minuteTs);
      return;
    }
    for (uint32_t i = 0; i < r.count; i++) {   // (series, minute-ts) dedupe
      uint32_t phys = (r.head + r.slotCount - r.count + i) % r.slotCount;
      if (((Raw6*)(r.buf + (size_t)phys * r.slotSize))->ts == minuteTs) return;
    }
    if (SERIES[sid].twoVals) { Raw8 rec{ minuteTs, v, v2 }; writeSlot(r, &rec); }
    else                     { Raw6 rec{ minuteTs, v };     writeSlot(r, &rec); }
    return;
  }
  s_lastMinute[sid] = minuteTs;

  if (SERIES[sid].twoVals) { Raw8 rec{ minuteTs, v, v2 }; writeSlot(r, &rec); }
  else                     { Raw6 rec{ minuteTs, v };     writeSlot(r, &rec); }
  foldT1(sid, minuteTs, mn, mean, mx);
}

// ------------------------------------------------------------------
// §3.5 hourly batched flush: only the slots written since the last
// flush (≤2 contiguous writes on ring wrap). Never per-sample.
// Torn-write safety: slot runs are written FIRST, the header LAST
// (commit-by-header) — a mid-flush power cut leaves the OLD valid
// header, which recovery already tolerates, instead of a lying new
// one pointing at half-written slots.
static void flushRing(uint8_t sid, uint8_t tier) {
  Ring& r = s_ring[sid][tier];
  uint32_t dirty = r.written - r.flushed;
  if (!dirty && r.flushed) return;              // nothing new since last flush
  if (dirty > r.slotCount) dirty = r.slotCount; // lapped: full rewrite

  char path[24];
  ringPath(sid, tier, path, sizeof(path));
  File f = LittleFS.open(path, LittleFS.exists(path) ? "r+" : "w+");
  if (!f) { Serial.printf("[hist] flush open FAILED %s\n", path); return; }

  if (r.flushed == 0 && r.count) dirty = r.count;    // first flush: everything
  uint32_t start = (r.head + r.slotCount - dirty) % r.slotCount;
  uint32_t first = min(dirty, r.slotCount - start);  // run 1: start..end-of-buf
  if (first) {
    f.seek(sizeof(FileHdr) + (size_t)start * r.slotSize);
    f.write(r.buf + (size_t)start * r.slotSize, (size_t)first * r.slotSize);
  }
  if (dirty > first) {                               // run 2: wrapped remainder
    f.seek(sizeof(FileHdr));
    f.write(r.buf, (size_t)(dirty - first) * r.slotSize);
  }

  FileHdr h{ FMT_VER, sid, r.slotSize, (uint16_t)r.slotCount,
             r.head, r.count, s_bootEpoch, (uint8_t)(s_synced ? 1 : 0) };
  f.seek(0);
  f.write((uint8_t*)&h, sizeof(h));                  // header LAST = commit point
  f.close();
  r.flushed = r.written;
}

// ---- incremental hourly flush: one ring file per loop() tick so
// broker.loop() runs between every file (no ~1-2s synchronous stall);
// the NVS anchor write is the final step. flushNow() stays as the
// FORCED synchronous path for the commanded-reboot flush.
static const uint8_t FLUSH_STEPS = NUM_SERIES * TIER_COUNT;   // 27 files + NVS
static bool    s_flushPending = false;
static uint8_t s_flushCursor  = 0;

static void flushStep() {
  if (s_flushCursor < FLUSH_STEPS) {
    flushRing(s_flushCursor / TIER_COUNT, s_flushCursor % TIER_COUNT);
    s_flushCursor++;
    return;
  }
  s_prefs.putULong("anchor", nowEpoch());   // wall-clock best guess for next boot
  s_flushPending = false;
  Serial.println("[hist] incremental flush complete");
}

void flushNow() {
  if (!s_ok) return;
  uint32_t t0 = millis();
  for (uint8_t s = 0; s < NUM_SERIES; s++)
    for (uint8_t t = 0; t < TIER_COUNT; t++)
      flushRing(s, t);
  s_prefs.putULong("anchor", nowEpoch());
  s_flushPending = false;                   // supersedes any in-flight spread
  s_flushCursor  = 0;
  Serial.printf("[hist] full flush done in %lu ms\n", (unsigned long)(millis() - t0));
}

void loop() {
  if (!s_ok) return;

  // §4: NTP lands mid-session -> re-anchor via read-time Δ, never rewrite.
  if (!s_synced) {
    time_t now = time(nullptr);
    if (now > 1735689600) {                 // sanity: past 2025-01-01 = real NTP
      uint32_t provisionalNow = nowEpoch();
      uint32_t trueBoot = (uint32_t)now - millis() / 1000UL;
      s_delta   = (int32_t)((int64_t)((uint32_t)now) - (int64_t)provisionalNow);
      s_syncRaw = provisionalNow;
      s_bootEpoch = trueBoot;
      s_synced  = true;
      s_prefs.putULong("anchor", (uint32_t)now);
      Serial.printf("[hist] NTP synced: Δ=%ld s applied at read time\n", (long)s_delta);
    }
  }

  // Hourly trip arms the spread; each tick then flushes ONE file.
  if (!s_flushPending && millis() - s_lastFlushMs >= FLUSH_MS) {
    s_lastFlushMs  = millis();
    s_flushPending = true;
    s_flushCursor  = 0;
  }
  if (s_flushPending) flushStep();
}

// ---- query access ----
size_t recCount(uint8_t sid, Tier t) {
  if (!s_ok || sid >= NUM_SERIES) return 0;
  return s_ring[sid][t].count;
}

Rec recAt(uint8_t sid, Tier t, size_t idx) {
  Rec out{ 0, { SENTINEL, SENTINEL, SENTINEL } };
  if (!s_ok || sid >= NUM_SERIES) return out;
  Ring& r = s_ring[sid][t];
  if (idx >= r.count) return out;
  uint32_t phys = (r.head + r.slotCount - r.count + idx) % r.slotCount;
  uint8_t* p = r.buf + (size_t)phys * r.slotSize;
  if (t == T0) {
    out.ts = ((Raw6*)p)->ts;
    out.v[0] = ((Raw6*)p)->v;
    if (SERIES[sid].twoVals) out.v[1] = ((Raw8*)p)->v2;
  } else {
    Agg10* a = (Agg10*)p;
    out.ts = a->ts; out.v[0] = a->mn; out.v[1] = a->mean; out.v[2] = a->mx;
  }
  return out;
}

}  // namespace hist
