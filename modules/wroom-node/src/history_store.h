// ============================================================
//  LandYacht — brain history store (logging-design.md §3/§4)
//  Tiered rings: T0 raw 1/min 48h, T1 10-min agg 7d, T2 hourly
//  agg 30d. Working set lives in PSRAM; LittleFS ring files are
//  flushed HOURLY, batched (flash-wear rule: no per-sample write
//  ever touches flash). int16 centi-units; 0x8000 = gap sentinel.
//  Temp series ship 8B raw records from day one (humidity slot
//  reserved, sentinel until the temp/humidity node exists).
// ============================================================
#pragma once
#include <Arduino.h>

namespace hist {

static const uint16_t FMT_VER  = 1;
static const int16_t  SENTINEL = (int16_t)0x8000;   // -32768 = gap / no data

enum Tier : uint8_t { T0 = 0, T1 = 1, T2 = 2, TIER_COUNT = 3 };

struct SeriesDef {
  const char* name;     // query name (§6), e.g. "temp/inside"
  const char* unit;     // reply "unit" field
  bool        twoVals;  // temp series: reserved humidity i16 (8B raw)
};

static const uint8_t NUM_SERIES = 9;   // gyro deliberately NOT logged (§2)
extern const SeriesDef SERIES[NUM_SERIES];
int seriesIdByName(const char* name);  // -1 if unknown

bool begin();     // PSRAM rings + §3.6 startup recovery from LittleFS
void loop();      // NTP-sync watch + hourly flush tick
void flushNow();  // §3.5 batched commit of unflushed slots

// Commit one 1-min sample. mn/mean/mx feed the open T1 bucket (pass v
// three times for plain series). Same-minute recommit overwrites the
// slot (burst update + (series, minute-ts) dedupe); older-minute
// arrivals are dropped (idempotent re-burst, §5).
void commit(uint8_t sid, uint32_t ts, int16_t v,
            int16_t mn, int16_t mean, int16_t mx, int16_t v2 = SENTINEL);

// ---- time anchor (§4): boot_epoch + uptime; NVS-persisted; Δ at read ----
uint32_t nowEpoch();
bool     timeSynced();
uint32_t correctedTs(uint32_t rawTs);   // read-time correction, never rewrites

// ---- query access (downsampling lives in history_query) ----
struct Rec {
  uint32_t ts;
  int16_t  v[3];   // T0: v[0] value (+v[1] humidity slot); T1/T2: min/mean/max
};
size_t recCount(uint8_t sid, Tier t);
Rec    recAt(uint8_t sid, Tier t, size_t idxFromOldest);

}  // namespace hist
