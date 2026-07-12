// ============================================================
//  LandYacht — brain history query implementation (§6)
//  window -> tier (24h=T0, 7d=T1, 30d=T2); uniform-grid bucket
//  downsample to ≤300 points; ~80 int16 values per chunk so each
//  reply message stays well under the CYD's 1KB buffer. Values-
//  only replies: the CYD reconstructs x as t0 + i*dt.
// ============================================================
#include "history_query.h"
#include "history_store.h"
#include <ArduinoJson.h>

namespace query {

static PicoMQTT::Server* s_broker = nullptr;

static const uint16_t MAX_POINTS  = 300;
static const uint16_t CHUNK_VALS  = 80;

struct WindowDef { const char* name; hist::Tier tier; uint32_t span_s; };
static const WindowDef WINDOWS[] = {
  { "24h", hist::T0, 24UL * 3600UL },
  { "7d",  hist::T1, 7UL  * 86400UL },
  { "30d", hist::T2, 30UL * 86400UL },
};

// bucket accumulator for the uniform grid
struct Bucket { int32_t sum = 0; uint32_t cnt = 0; };

static void handleRequest(const char* payload) {
  if (!s_broker) return;
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, payload ? payload : "")) return;

  int req = doc["req"] | 0;
  int sid = hist::seriesIdByName(doc["series"] | "");
  if (sid < 0) return;

  const WindowDef* w = nullptr;
  const char* win = doc["window"] | "24h";
  for (auto& cand : WINDOWS)
    if (strcmp(cand.name, win) == 0) { w = &cand; break; }
  if (!w) return;

  uint16_t points = doc["points"] | MAX_POINTS;
  if (points > MAX_POINTS) points = MAX_POINTS;
  if (points < 10) points = 10;

  // Aggregate tiers: field ∈ {mean,min,max}, default mean. v index in Rec.
  const char* field = doc["field"] | "mean";
  int vIdx = 1;                                    // agg mean
  if (strcmp(field, "min") == 0) vIdx = 0;
  else if (strcmp(field, "max") == 0) vIdx = 2;
  if (w->tier == hist::T0) vIdx = 0;               // raw value

  // Uniform grid over [now - span, now], corrected wall-clock (§4/§6).
  uint32_t tNow = hist::correctedTs(hist::nowEpoch());
  uint32_t dt   = w->span_s / points;
  if (dt == 0) dt = 1;
  uint32_t t0   = tNow - (uint32_t)points * dt;

  static Bucket buckets[MAX_POINTS];               // static: keep off the stack
  for (uint16_t i = 0; i < points; i++) buckets[i] = Bucket();

  size_t n = hist::recCount((uint8_t)sid, w->tier);
  for (size_t i = 0; i < n; i++) {
    hist::Rec r = hist::recAt((uint8_t)sid, w->tier, i);
    if (r.v[vIdx] == hist::SENTINEL) continue;
    uint32_t cts = hist::correctedTs(r.ts);
    if (cts < t0 || cts >= tNow) continue;
    uint32_t b = (cts - t0) / dt;
    if (b >= points) b = points - 1;
    buckets[b].sum += r.v[vIdx];
    buckets[b].cnt++;
  }

  // Chunked replies on the per-request topic (resolved decision).
  char topic[48];
  snprintf(topic, sizeof(topic), "landyacht/history/reply/%d", req);
  uint16_t tot = (points + CHUNK_VALS - 1) / CHUNK_VALS;

  static char out[1024];
  for (uint16_t c = 0; c < tot; c++) {
    uint16_t from = c * CHUNK_VALS;
    uint16_t to   = min<uint16_t>(from + CHUNK_VALS, points);
    int len = snprintf(out, sizeof(out),
                       "{\"req\":%d,\"s\":%u,\"tot\":%u,\"t0\":%lu,\"dt\":%lu,"
                       "\"unit\":\"%s\",\"v\":[",
                       req, c, tot, (unsigned long)(t0 + (uint32_t)from * dt),
                       (unsigned long)dt, hist::SERIES[sid].unit);
    for (uint16_t i = from; i < to; i++) {
      int16_t v = buckets[i].cnt
                    ? (int16_t)(buckets[i].sum / (int32_t)buckets[i].cnt)
                    : hist::SENTINEL;               // -32768 renders as a gap
      len += snprintf(out + len, sizeof(out) - len, "%s%d",
                      (i == from) ? "" : ",", (int)v);
      if (len >= (int)sizeof(out) - 12) break;      // paranoia; can't hit at 80 vals
    }
    len += snprintf(out + len, sizeof(out) - len, "]}");
    s_broker->publish(topic, out);
  }
}

void begin(PicoMQTT::Server& broker) {
  s_broker = &broker;
  broker.subscribe("landyacht/history/request",
                   [](const char* topic, const char* payload) {
                     (void)topic;
                     handleRequest(payload);
                   });
  Serial.println("[query] history request handler up");
}

}  // namespace query
