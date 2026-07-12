// ============================================================
//  LandYacht — Hub Node  v0.1.0
//  Hardware : Seeed XIAO ESP32-C3 (no sensors, no display)
//
//  The bus's local "brain": broadcasts the LandYacht WiFi access
//  point and runs the MQTT broker every other node talks to.
//  Broker address is always 192.168.4.1:1883 (SoftAP default IP),
//  which is what secrets.h production mode points the nodes at.
//
//  Power it from any USB source. Health check: the "LandYacht"
//  WiFi network appears on your phone within ~5s of power-up.
//  (XIAO C3 has no user LED — power LED only shows USB power.)
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <PicoMQTT.h>
#include "secrets.h"   // WIFI_SSID / WIFI_PASS — production ("LandYacht") AP

static const char* FW_VERSION = "0.1.0";
static const int   MAX_CLIENTS = 8;            // fleet is ~3-6 nodes

// The hub always creates the van AP regardless of LY_TEST_MODE.
static const char* AP_SSID = LY_AP_SSID;
static const char* AP_PASS = LY_AP_PASS;

PicoMQTT::Server mqtt;

uint32_t lastHb = 0;

void setup() {
  Serial.begin(115200);

  WiFi.mode(WIFI_AP);
  // channel 1, not hidden, MAX_CLIENTS stations
  bool apOk = WiFi.softAP(AP_SSID, AP_PASS, 1, 0, MAX_CLIENTS);
  Serial.printf("[hub] AP '%s' %s, IP %s\n", AP_SSID,
                apOk ? "up" : "FAILED",
                WiFi.softAPIP().toString().c_str());

  mqtt.begin();
  Serial.println("[hub] MQTT broker listening on 1883");
}

void loop() {
  mqtt.loop();

  uint32_t now = millis();

  // Hub heartbeat onto its own broker so the CYD can show hub health
  if (now - lastHb >= 30000) {
    lastHb = now;
    char buf[160];
    snprintf(buf, sizeof(buf),
             "{\"node\":\"hub\",\"fw\":\"%s\",\"uptime_s\":%lu,\"clients\":%d}",
             FW_VERSION, (unsigned long)(now / 1000), WiFi.softAPgetStationNum());
    mqtt.publish("landyacht/system/heartbeat", buf);
  }
}
