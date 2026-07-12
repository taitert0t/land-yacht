// >>> SUPERSEDED: this Arduino-IDE sketch has been converted to a
// >>> PlatformIO project at src/main.cpp. Build with `pio run`. Kept for
// >>> reference/diff only. Credentials now live in shared/.../secrets.h.

// ============================================================
//  LandYacht — Gyro Node
//  Hardware : ESP32-S3-WROOM-1 (temporary) → XIAO ESP32-S3
//  Sensor   : MPU6050 via I2C (SDA=GPIO7, SCL=GPIO8)
//  Version  : 0.1
// ============================================================

#include <Wire.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <math.h>

// ══════════════════════════════════════════════════════════════
//  TEST MODE — set false for production
// ══════════════════════════════════════════════════════════════
#define TEST_MODE true

// ── WIFI & MQTT ──────────────────────────────────────────────
#if TEST_MODE
  const char* WIFI_SSID = "REDACTED_see_secrets.h";
  const char* WIFI_PASS = "REDACTED";
  const char* MQTT_HOST = "REDACTED_see_secrets.h";
  const int   MQTT_PORT = 8883;
  const char* MQTT_USER = "REDACTED_see_secrets.h";
  const char* MQTT_PASS = "REDACTED_see_secrets.h";
#else
  const char* WIFI_SSID = "REDACTED_see_secrets.h";
  const char* WIFI_PASS = "";
  const char* MQTT_HOST = "REDACTED_see_secrets.h";
  const int   MQTT_PORT = 8883;
  const char* MQTT_USER = "REDACTED_see_secrets.h";
  const char* MQTT_PASS = "REDACTED_see_secrets.h";
#endif

// ── TIMING ───────────────────────────────────────────────────
#define PUBLISH_MS    500UL
#define HEARTBEAT_MS  30000UL

// ── LEVELING THRESHOLD ───────────────────────────────────────
#define LEVEL_THRESHOLD  2.5f   // degrees — tune this on the bed

// ── HARDWARE ─────────────────────────────────────────────────
Adafruit_MPU6050 mpu;

#if TEST_MODE
  WiFiClientSecure wifiClient;
#else
  WiFiClient wifiClient;
#endif
PubSubClient mqtt(wifiClient);

uint32_t lastPublishMs   = 0;
uint32_t lastHeartbeatMs = 0;

// ── WIFI ─────────────────────────────────────────────────────
void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  Serial.print("WiFi connecting to "); Serial.println(WIFI_SSID);
  #if TEST_MODE
    wifiClient.setInsecure();
  #endif
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500); Serial.print("."); attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nConnected! IP: "); Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nWiFi failed — will retry");
  }
}

// ── MQTT ─────────────────────────────────────────────────────
void connectMQTT() {
  int attempts = 0;
  while (!mqtt.connected() && attempts < 3) {
    Serial.print("MQTT connecting...");
    if (mqtt.connect("landyacht-gyro", MQTT_USER, MQTT_PASS)) {
      Serial.println(" connected");
      mqtt.subscribe("landyacht/gyro/command");
    } else {
      Serial.printf(" failed rc=%d\n", mqtt.state());
      delay(2000); attempts++;
    }
  }
}

// ── PUBLISH ──────────────────────────────────────────────────
void publishLevel(float pitch, float roll) {
  if (!mqtt.connected()) return;
  StaticJsonDocument<128> doc;
  doc["pitch"] = round(pitch * 10) / 10.0;  // 1 decimal place
  doc["roll"]  = round(roll  * 10) / 10.0;
  doc["level"] = (fabsf(pitch) <= LEVEL_THRESHOLD && 
                  fabsf(roll)  <= LEVEL_THRESHOLD);
  char buf[128];
  serializeJson(doc, buf);
  mqtt.publish("landyacht/gyro/level", buf);
  Serial.printf("MQTT >> pitch=%.1f roll=%.1f level=%s\n", 
                pitch, roll, doc["level"].as<bool>() ? "YES" : "no");
}

void publishHeartbeat() {
  if (!mqtt.connected()) return;
  StaticJsonDocument<128> doc;
  doc["node"]     = "gyro";
  doc["uptime_s"] = millis() / 1000;
  doc["rssi"]     = WiFi.RSSI();
  char buf[128];
  serializeJson(doc, buf);
  mqtt.publish("landyacht/system/heartbeat", buf);
  Serial.println("MQTT >> heartbeat");
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, "landyacht/gyro/command") == 0) {
    StaticJsonDocument<64> doc;
    deserializeJson(doc, payload, length);
    const char* cmd = doc["cmd"] | "";
    if (strcmp(cmd, "reboot") == 0) {
      Serial.println("MQTT >> reboot command received");
      delay(100);
      ESP.restart();
    }
  }
}

// ── SETUP ────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial.println("LandYacht Gyro Node — boot");

  Wire.begin(20, 10);  // SDA=GPIO7, SCL=GPIO8

  if (!mpu.begin()) {
    Serial.println("ERROR: MPU6050 not found — check wiring");
    while (1) delay(100);
  }
  Serial.println("MPU6050 ready");

  mpu.setAccelerometerRange(MPU6050_RANGE_2_G);
  mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);  // smooth out noise

  connectWiFi();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  connectMQTT();

  Serial.println("Ready");
}

// ── LOOP ─────────────────────────────────────────────────────
void loop() {
  uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqtt.connected()) connectMQTT();
  mqtt.loop();

  if (now - lastPublishMs >= PUBLISH_MS) {
    lastPublishMs = now;

    sensors_event_t accel, gyro, temp;
    mpu.getEvent(&accel, &gyro, &temp);

    float pitch = -atan2(accel.acceleration.x,
                        sqrt(accel.acceleration.y * accel.acceleration.y +
                             accel.acceleration.z * accel.acceleration.z))
                  * 180.0f / M_PI;

    float roll = -atan2(accel.acceleration.y, accel.acceleration.z)
                 * 180.0f / M_PI;
    // normalize to -180..180 based on mounting orientation
    if (roll > 90)  roll -= 180.0f;
    if (roll < -90) roll += 180.0f;
    roll = -roll;

    publishLevel(pitch, roll);
  }

  if (now - lastHeartbeatMs >= HEARTBEAT_MS) {
    lastHeartbeatMs = now;
    publishHeartbeat();
  }
}