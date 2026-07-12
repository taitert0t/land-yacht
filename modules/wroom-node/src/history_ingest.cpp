// ============================================================
//  LandYacht — brain history ingest implementation (§2/§5)
//  Brain stamps arrival (it IS the clock, §4): ts = nowEpoch() -
//  age_s. Dedupe by (series, minute-ts) happens in hist::commit.
// ============================================================
#include "history_ingest.h"
#include "history_store.h"
#include <ArduinoJson.h>

namespace ingest {

// centi-unit conversion with clamp (int16, 0x8000 reserved as sentinel)
static int16_t cv(float x) {
  float c = roundf(x * 100.0f);
  if (c >  32767.0f) return  32767;
  if (c < -32767.0f) return -32767;
  return (int16_t)c;
}

// ---- periodic topics: log every message (already ≤1/min) ----
struct PeriodicMap {
  const char* topic;   // broker topic
  const char* field;   // JSON value field
  uint8_t     sid;     // hist series id
};
static const PeriodicMap PERIODIC[] = {
  { "landyacht/temp/inside",  "avg_c", 0 },
  { "landyacht/temp/outside", "c",     1 },
  { "landyacht/temp/battery", "c",     2 },
  { "landyacht/water/fresh",  "pct",   3 },
  { "landyacht/water/gray",   "pct",   4 },
  { "landyacht/fuel/level",   "pct",   5 },
};

static void commitReading(uint8_t sid, JsonVariantConst obj, const char* field) {
  JsonVariantConst val = obj[field];
  if (val.isNull()) return;
  int16_t  v   = cv(val.as<float>());
  uint32_t age = obj["age_s"] | 0UL;          // absent => 0 (§5, additive)
  uint32_t ts  = hist::nowEpoch() - age;
  hist::commit(sid, ts, v, v, v, v);          // plain series: mn=mean=mx=v
}

static void onPeriodic(size_t mapIdx, const char* payload) {
  const PeriodicMap& m = PERIODIC[mapIdx];
  // 2KB: a 12-item batch is ~500B of JSON but needs ~1.5KB of ArduinoJson
  // pool (array slots + 2 copied keys per item). 768 was silently dropping
  // every batch with NoMemory — parse failures now always log.
  StaticJsonDocument<2048> doc;
  DeserializationError err = deserializeJson(doc, payload ? payload : "");
  if (err) {
    Serial.printf("[ingest] %s: parse error: %s\n", m.topic, err.c_str());
    return;
  }
  if (doc["batch"].is<JsonArrayConst>()) {    // one wake, one publish
    for (JsonVariantConst r : doc["batch"].as<JsonArrayConst>())
      commitReading(m.sid, r, m.field);
  } else {
    commitReading(m.sid, doc.as<JsonVariantConst>(), m.field);
  }
}

// ---- battery/bms: chatty (5s) -> decimate to 1/min (§2) ----
struct BmsAcc {
  bool  has = false;
  float last = 0, mn = 0, mx = 0, sum = 0;
  uint32_t cnt = 0;
  void add(float x) {
    if (!has) { has = true; mn = mx = x; sum = 0; cnt = 0; }
    if (x < mn) mn = x;
    if (x > mx) mx = x;
    last = x; sum += x; cnt++;
  }
  void reset() { has = false; }
};
static BmsAcc s_soc, s_volts, s_amps;         // sids 6, 7, 8
static uint32_t s_lastBmsTick = 0;

static void onBms(const char* payload) {
  StaticJsonDocument<1024> doc;               // raw capped at 484B; pool needs ~2x
  DeserializationError err = deserializeJson(doc, payload ? payload : "");
  if (err) {
    Serial.printf("[ingest] battery/bms: parse error: %s\n", err.c_str());
    return;
  }
  if (!doc["soc"].isNull())   s_soc.add(doc["soc"].as<float>());
  if (!doc["volts"].isNull()) s_volts.add(doc["volts"].as<float>());
  if (!doc["amps"].isNull())  s_amps.add(doc["amps"].as<float>());
}

static void commitBms(uint8_t sid, BmsAcc& a, uint32_t ts) {
  if (!a.has || !a.cnt) return;
  hist::commit(sid, ts, cv(a.last),           // T0 keeps the LAST value (§2)
               cv(a.mn), cv(a.sum / a.cnt), cv(a.mx));
  a.reset();
}

void begin(PicoMQTT::Server& broker) {
  // Fixed-size map + per-entry lambdas: PicoMQTT hands us topic+payload.
  for (size_t i = 0; i < sizeof(PERIODIC) / sizeof(PERIODIC[0]); i++) {
    broker.subscribe(PERIODIC[i].topic,
                     [i](const char* topic, const char* payload) {
                       (void)topic;
                       onPeriodic(i, payload);
                     });
  }
  broker.subscribe("landyacht/battery/bms",
                   [](const char* topic, const char* payload) {
                     (void)topic;
                     onBms(payload);
                   });
  // NOT subscribed by design: gyro/level (ephemeral, live-only, §2),
  // battery/bms/cells (8-wide, not a graph series), system/heartbeat
  // (liveness, handled by config_dist's roster discovery).
  Serial.println("[ingest] logging 9 series (gyro excluded by design)");
}

void loop() {
  // 1-min decimation boundary for the BMS accumulators.
  uint32_t now = millis();
  if (now - s_lastBmsTick < 60000UL) return;
  s_lastBmsTick = now;
  uint32_t ts = hist::nowEpoch();
  commitBms(6, s_soc, ts);
  commitBms(7, s_volts, ts);
  commitBms(8, s_amps, ts);
}

}  // namespace ingest
