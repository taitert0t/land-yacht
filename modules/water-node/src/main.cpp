// ============================================================
//  LandYacht — Water Tank Node (fresh | gray)
//  Hardware : Seeed XIAO ESP32-C3 + ultrasonic level sensor (TBD)
//  Version  : 0.1.0 — SCAFFOLD (sensor stubbed, wiring TBD)
//
//  ONE codebase, TWO boards: build with -DTANK_FRESH or
//  -DTANK_GRAY (env:water_fresh / env:water_gray). Publishes
//  {"pct":N,"mode":"filling"|"emptying"|"standby"} on
//  landyacht/water/<tank> every 30s (immediately on command or
//  landyacht/water/request). The CYD FILL/DUMP screens flip their
//  mode indicator on this ECHO, never optimistically (DECISIONS
//  §5) — so mode must always ride along with pct.
//
//  SENSOR IS A STUB (sensor.h) — replace readTankPct() with the
//  ultrasonic driver when the hardware arrives.
// ============================================================

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LandYachtNet.h>
#include "sensor.h"

#if defined(TANK_FRESH)
  #define TANK_NAME "fresh"
#elif defined(TANK_GRAY)
  #define TANK_NAME "gray"
#else
  #error "Build with -DTANK_FRESH or -DTANK_GRAY (env:water_fresh / env:water_gray)"
#endif

#define PUBLISH_MS 30000UL

static const char* TOPIC_STATE   = "landyacht/water/" TANK_NAME;
static const char* TOPIC_COMMAND = "landyacht/water/" TANK_NAME "/command";
static const char* TOPIC_REQUEST = "landyacht/water/request";

LandYachtNet net(TANK_NAME, "0.1.0");

// Mode is reported state, driven by fill_start/fill_stop (fresh) and
// empty_start/empty_stop (gray dump). The scaffold just tracks and
// echoes it; valve/pump control lands with the real hardware.
enum Mode { M_STANDBY, M_FILLING, M_EMPTYING };
static Mode     mode = M_STANDBY;
static uint32_t lastPublishMs = 0;
static bool     publishNow    = true;   // one publish as soon as MQTT is up

static const char* modeStr() {
  switch (mode) {
    case M_FILLING:  return "filling";
    case M_EMPTYING: return "emptying";
    default:         return "standby";
  }
}

static void publishState() {
  if (!net.mqttConnected()) return;
  StaticJsonDocument<96> doc;
  doc["pct"]  = round(readTankPct() * 10) / 10.0;
  doc["mode"] = modeStr();
  char buf[96];
  serializeJson(doc, buf);
  net.mqtt().publish(TOPIC_STATE, buf);
}

void onMqtt(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, TOPIC_REQUEST) == 0) {   // "what's your level?" → answer now
    publishNow = true;
    return;
  }
  if (strcmp(topic, TOPIC_COMMAND) != 0) return;

  StaticJsonDocument<96> doc;
  deserializeJson(doc, payload, length);
  const char* cmd = doc["cmd"] | "";

  if (strcmp(cmd, "reboot") == 0) {
    Serial.println("MQTT >> reboot");
    delay(100);
    ESP.restart();
  } else if (strcmp(cmd, "fill_start") == 0) {
    mode = M_FILLING;
  } else if (strcmp(cmd, "fill_stop") == 0 || strcmp(cmd, "empty_stop") == 0) {
    mode = M_STANDBY;
  } else if (strcmp(cmd, "empty_start") == 0) {
    mode = M_EMPTYING;
  } else {
    return;                                  // unknown: no echo
  }
  Serial.printf("MQTT >> %s -> mode=%s\n", cmd, modeStr());
  publishNow = true;                         // echo immediately (CYD flips on this)
}

void onConnect(PubSubClient& mqtt) {
  mqtt.subscribe(TOPIC_COMMAND);
  mqtt.subscribe(TOPIC_REQUEST);
  publishNow = true;                         // announce level on every (re)connect
}

void setup() {
  Serial.begin(115200);
  Serial.println("LandYacht Water Node [" TANK_NAME "] — boot (SCAFFOLD, sensor stubbed)");
  net.setCallback(onMqtt);
  net.onConnect(onConnect);
  net.begin();
}

void loop() {
  net.loop();
  uint32_t now = millis();
  if (publishNow || now - lastPublishMs >= PUBLISH_MS) {
    publishNow    = false;
    lastPublishMs = now;
    publishState();
  }
}
