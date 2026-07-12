// ============================================================
//  LandYacht — brain config distribution + roster discovery
//  (brain-config-impl.md §5/§6). Subscribe-first-then-request:
//  nodes subscribe to landyacht/config/<area>, then publish
//  landyacht/config/request; the brain replies per area with
//  cfg_ver stamped. No retain (DECISIONS: PicoMQTT, QoS 0).
// ============================================================
#pragma once
#include <Arduino.h>
#include <PicoMQTT.h>

namespace dist {

struct Seen {
  char     name[16];
  uint32_t last_ms;    // millis() of last heartbeat/status
  int      rssi;       // last reported, 0 if unknown
  char     ip[16];     // last reported, "" if unknown
};

// Command dispatch callback: main.cpp owns the implementation; the broker-
// side "landyacht/wroom/command" subscription (the AUTHORITATIVE path — the
// brain's own PubSubClient cannot reach its own IP, no lwIP self-loopback)
// calls back into it.
typedef void (*CommandCb)(const char* payload, unsigned int length);

void begin(PicoMQTT::Server& broker, CommandCb onCommand);  // wire subscriptions (command/request/heartbeat/status)
void publishLocale();
void publishRoster();
void announceChange();                 // call after any cfg::save()

size_t seenCount();
const Seen& seenAt(size_t i);
const Seen* findSeen(const char* name);

}  // namespace dist
