// ============================================================
//  LandYacht — brain captive-portal setup interview (§3)
//  Sync WebServer + DNSServer (both bundled with arduino-esp32;
//  deliberately NOT ESPAsyncWebServer — no second async TCP
//  stack alongside the load-bearing PicoMQTT broker).
//  Plain HTTP, no page auth — only reachable on the WPA2 AP.
// ============================================================
#pragma once
#include <Arduino.h>

namespace portal {

void begin();        // start DNS catch-all (:53) + WebServer (:80)
void stop();
void loop();         // dns.processNextRequest() + server.handleClient()
bool active();

// /save handshake with the main state machine: the POST handler
// persists the config and raises this flag; main polls it to
// transition SETUP -> CONNECTING (and clears it).
bool saved();
void clearSaved();

}  // namespace portal
