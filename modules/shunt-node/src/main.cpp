// ============================================================
//  LandYacht — Shunt Node ("power")
//  Hardware : Seeed XIAO ESP32-C3 + INA226 + 75mV shunt (planned
//             300A, pending inverter wattage — DECISIONS §2) in
//             the main negative, OUTSIDE the BMS fuse
//  Version  : 0.1.0 — SCAFFOLD (INA226 behind HAVE_HARDWARE, off)
//
//  Node name "power" — lights the SYSTEM screen's Power row
//  (DECISIONS §8). Publishes {"volts","amps","watts"} to
//  landyacht/power/status every 10s. Without -DHAVE_HARDWARE the
//  stub publishes plausible fixed-ish numbers so the CYD side can
//  integrate before parts arrive. Sign convention: negative amps
//  = discharging.
// ============================================================

#include <Arduino.h>
#include <ArduinoJson.h>
#include <LandYachtNet.h>

#ifdef HAVE_HARDWARE
#include <Wire.h>
#include <INA226.h>
// XIAO C3 dedicated I2C: D4 (SDA/GPIO6), D5 (SCL/GPIO7) — hardware-lessons.
static const int PIN_SDA = 6;
static const int PIN_SCL = 7;
INA226 ina(0x40);
static const float SHUNT_OHMS = 0.075f / 300.0f;   // 300A / 75mV class
static const float MAX_AMPS   = 300.0f;
#endif

#define PUBLISH_MS 10000UL

LandYachtNet net("power", "0.1.0");
static uint32_t lastPublishMs = 0;

static void readPower(float& volts, float& amps, float& watts) {
#ifdef HAVE_HARDWARE
  volts = ina.getBusVoltage();
  amps  = ina.getCurrent();
  watts = ina.getPower();
#else
  // STUB — plausible bench numbers (slight wander so graphs move).
  float w = sinf((millis() % 120000UL) / 120000.0f * 2.0f * PI);
  volts = 13.2f + 0.05f * w;
  amps  = -8.5f + 1.5f  * w;    // negative = discharging
  watts = volts * amps;
#endif
}

static void publishStatus() {
  if (!net.mqttConnected()) return;
  float volts, amps, watts;
  readPower(volts, amps, watts);
  StaticJsonDocument<128> doc;
  doc["volts"] = round(volts * 100) / 100.0;
  doc["amps"]  = round(amps  * 10)  / 10.0;
  doc["watts"] = round(watts);
  char buf[128];
  serializeJson(doc, buf);
  net.mqtt().publish("landyacht/power/status", buf);
}

void onMqtt(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, "landyacht/power/command") != 0) return;
  StaticJsonDocument<64> doc;
  deserializeJson(doc, payload, length);
  if (strcmp(doc["cmd"] | "", "reboot") == 0) {
    Serial.println("MQTT >> reboot");
    delay(100);
    ESP.restart();
  }
}

void onConnect(PubSubClient& mqtt) {
  mqtt.subscribe("landyacht/power/command");
}

void setup() {
  Serial.begin(115200);
#ifdef HAVE_HARDWARE
  Wire.begin(PIN_SDA, PIN_SCL);
  if (ina.begin()) {
    ina.setMaxCurrentShunt(MAX_AMPS, SHUNT_OHMS);
    Serial.println("LandYacht Power Node — INA226 ready");
  } else {
    Serial.println("LandYacht Power Node — INA226 NOT FOUND");
  }
#else
  Serial.println("LandYacht Power Node — boot (SCAFFOLD, stub data)");
#endif
  net.setCallback(onMqtt);
  net.onConnect(onConnect);
  net.begin();
}

void loop() {
  net.loop();
  uint32_t now = millis();
  if (now - lastPublishMs >= PUBLISH_MS) {
    lastPublishMs = now;
    publishStatus();
  }
}
