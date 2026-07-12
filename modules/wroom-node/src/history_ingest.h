// ============================================================
//  LandYacht — brain history ingest (logging-design.md §2/§5)
//  Broker-side subscriptions to the logged fleet topics. Periodic
//  topics log every message; battery/bms is decimated to 1/min
//  (last value + min/mean/max tracked for the aggregate tiers).
//  Sleepy-node contract: optional age_s (absent => 0) and batch[]
//  are honored on every periodic topic — purely additive (§5).
// ============================================================
#pragma once
#include <Arduino.h>
#include <PicoMQTT.h>

namespace ingest {

void begin(PicoMQTT::Server& broker);
void loop();   // 1-min decimation tick for battery/bms

}  // namespace ingest
