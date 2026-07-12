// ============================================================
//  LandYacht — brain history query API (logging-design.md §6)
//  landyacht/history/request {"req":N,"series":"temp/inside",
//  "window":"24h|7d|30d","points":300,"field":"mean|min|max"}
//  -> chunked replies on landyacht/history/reply/<req> with a
//  uniform grid (t0 + i*dt), int16 centi-unit values, ~80 values
//  per chunk (fits the CYD's 1KB PubSubClient buffer). The §4
//  correction offset is applied to t0 at read time.
// ============================================================
#pragma once
#include <Arduino.h>
#include <PicoMQTT.h>

namespace query {

void begin(PicoMQTT::Server& broker);

}  // namespace query
