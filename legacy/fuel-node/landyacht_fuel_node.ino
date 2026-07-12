// >>> SUPERSEDED: this Arduino-IDE sketch has been converted to a
// >>> PlatformIO project at src/main.cpp. Build with `pio run`. Kept for
// >>> reference/diff only. Credentials now live in shared/.../secrets.h.

// ============================================================
//  LandYacht — Fuel Gauge Node
//  Hardware : TTGO T-Display (ESP32 + ST7789V 1.14" TFT)
//  Author   : LandYacht Project
//  Version  : 0.10 (unified test/prod networking, all features)
// ============================================================

#include <TFT_eSPI.h>
#include <SPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <math.h>

#define TEST_MODE true

#if TEST_MODE
  #define USE_POT             true
  #define FORCE_FILL_MODE     true
  #define PUBLISH_NORMAL_MS   15000UL
  #define PUBLISH_FILL_MS     5000UL
  #define USE_TEST_BUTTONS    true
#else
  #define USE_POT             false
  #define FORCE_FILL_MODE     false
  #define PUBLISH_NORMAL_MS   600000UL
  #define PUBLISH_FILL_MS     5000UL
  #define USE_TEST_BUTTONS    false
#endif

#define SCREEN_TIMEOUT_MS   60000UL

#if TEST_MODE
  const char* WIFI_SSID = "REDACTED_see_secrets.h";
  const char* WIFI_PASS = "REDACTED";
  const char* MQTT_HOST = "REDACTED_see_secrets.h";
  const int   MQTT_PORT = 8883;
  const char* MQTT_USER = "REDACTED_see_secrets.h";
  const char* MQTT_PASS = "REDACTED_see_secrets.h";
#else
  const char* WIFI_SSID = "REDACTED_see_secrets.h";
  const char* WIFI_PASS = "REDACTED";
  const char* MQTT_HOST = "REDACTED_see_secrets.h";
  const int   MQTT_PORT = 1883;
  const char* MQTT_USER = "REDACTED_see_secrets.h";
  const char* MQTT_PASS = "";
#endif

static const int PIN_ADC    = 32;
static const int PIN_BTN1   = 0;
static const int PIN_BTN2   = 35;
static const int PIN_SWITCH = 13;

static const float VREF              = 3.3f;
static const float PULLUP_OHMS       = 100.0f;
static const float SENDER_EMPTY_OHMS = 10.0f;
static const float SENDER_FULL_OHMS  = 90.0f;
static const float MAX_DISPLAY_PCT   = 99.0f;

static const uint32_t HEARTBEAT_MS = 30000UL;

TFT_eSPI tft = TFT_eSPI();
TFT_eSprite spr = TFT_eSprite(&tft);

static const int SCR_W = 240;
static const int SCR_H = 135;

#define C_BG        0x0841
#define C_SURFACE   0x1082
#define C_AMBER     0xFD00
#define C_AMBER_DIM 0x8280
#define C_GREEN     0x07E0
#define C_RED       0xF800
#define C_WHITE     0xFFFF
#define C_MUTED     0x632C
#define C_YELLOW    0xFFE0

bool     fillingMode      = FORCE_FILL_MODE;
bool     lastSwitchState  = false;
bool     screenOn         = true;
uint32_t lastScreenMs     = 0;
uint32_t lastPublishMs    = 0;
uint32_t lastHeartbeatMs  = 0;
uint32_t lastActivityMs   = 0;
float    lastDisplayedPct = -1.0f;
float    lastRawPct       = -1.0f;

#if USE_TEST_BUTTONS
  bool     btn1WasDown = false;
  uint32_t btn1DownMs  = 0;
  bool     btn2WasDown = false;
#endif

#if TEST_MODE
  WiFiClientSecure wifiClient;
#else
  WiFiClient wifiClient;
#endif
PubSubClient mqtt(wifiClient);

void wakeScreen() {
  if (!screenOn) {
    tft.writecommand(0x29);
    screenOn = true;
  }
  lastActivityMs = millis();
}

void sleepScreen() {
  if (screenOn) {
    tft.writecommand(0x28);
    screenOn = false;
  }
}

void tickScreenTimeout(uint32_t now) {
  if (fillingMode) { wakeScreen(); return; }
  if (screenOn && SCREEN_TIMEOUT_MS > 0 &&
     (now - lastActivityMs) >= SCREEN_TIMEOUT_MS) {
    sleepScreen();
  }
}

void connectWiFi() {
  Serial.print("WiFi connecting to ");
  Serial.println(WIFI_SSID);
  #if TEST_MODE
    wifiClient.setInsecure();
  #endif
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500); Serial.print("."); attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nConnected! IP: ");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nWiFi failed — will retry");
  }
}

void connectMQTT() {
  int attempts = 0;
  while (!mqtt.connected() && attempts < 5) {
    Serial.print("MQTT connecting...");
    if (mqtt.connect("landyacht-fuel", MQTT_USER, MQTT_PASS)) {
      Serial.println(" connected");
      mqtt.subscribe("landyacht/fuel/request");
      mqtt.subscribe("landyacht/fuel/command");
    } else {
      Serial.print(" failed rc="); Serial.println(mqtt.state());
      delay(3000); attempts++;
    }
  }
}

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  StaticJsonDocument<128> doc;
  deserializeJson(doc, payload, length);
  if (strcmp(topic, "landyacht/fuel/command") == 0) {
    const char* cmd = doc["cmd"];
    if (cmd) {
      if (strcmp(cmd, "fill_start") == 0) {
        fillingMode = true; lastPublishMs = 0;
        wakeScreen();
        Serial.println("MQTT >> fill_start");
      } else if (strcmp(cmd, "fill_stop") == 0) {
        fillingMode = false; lastPublishMs = 0;
        Serial.println("MQTT >> fill_stop");
      }
    }
  }
  if (strcmp(topic, "landyacht/fuel/request") == 0) {
    lastPublishMs = 0;
  }
}

static float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

static float readSimulatedOhms(uint16_t adc) {
  return 10.0f + (adc / 4095.0f) * 80.0f;
}

static bool computeSenderOhms(float vout, float &outOhms) {
  if (vout <= 0.001f || vout >= VREF - 0.001f) return false;
  outOhms = PULLUP_OHMS * (vout / (VREF - vout));
  return isfinite(outOhms) && outOhms >= 0.0f;
}

static float ohmsToPercent(float ohms) {
  float pct = (ohms - SENDER_EMPTY_OHMS) /
              (SENDER_FULL_OHMS - SENDER_EMPTY_OHMS) * 100.0f;
  pct = clampf(pct, 0.0f, 100.0f);
  return pct > MAX_DISPLAY_PCT ? MAX_DISPLAY_PCT : pct;
}

static float stabilizeLower(float newPct, float prevPct, float tol = 1.0f) {
  if (prevPct < 0.0f) return newPct;
  if (fabsf(newPct - prevPct) <= tol)
    return newPct < prevPct ? newPct : prevPct;
  return newPct;
}

static bool sampleFuel(float &outPct) {
  const int N = 10;
  uint32_t sum = 0;
  for (int i = 0; i < N; i++) {
    sum += (uint16_t)analogRead(PIN_ADC);
    delay(2);
  }
  uint16_t adc = (uint16_t)(sum / N);
  float ohms = 0.0f;
  #if USE_POT
    ohms = readSimulatedOhms(adc);
    Serial.print("[TEST] ADC="); Serial.print(adc);
    Serial.print(" SimOhms="); Serial.println(ohms, 1);
  #else
    float vout = adc * (VREF / 4095.0f);
    if (!computeSenderOhms(vout, ohms)) {
      Serial.println("Sender read error");
      return false;
    }
    Serial.print("[LIVE] ADC="); Serial.print(adc);
    Serial.print(" V="); Serial.print(vout, 3);
    Serial.print(" Ohms="); Serial.println(ohms, 1);
  #endif
  outPct = ohmsToPercent(ohms);
  return true;
}

static void publishFuel(float pct) {
  if (!mqtt.connected()) return;
  StaticJsonDocument<128> doc;
  doc["pct"]  = (int)pct;
  doc["mode"] = fillingMode ? "filling" : "standby";
  char buf[128];
  serializeJson(doc, buf);
  mqtt.publish("landyacht/fuel/level", buf);
  Serial.print("MQTT >> landyacht/fuel/level  ");
  Serial.println(buf);
}

static void publishHeartbeat() {
  if (!mqtt.connected()) return;
  StaticJsonDocument<128> doc;
  doc["node"]     = "fuel";
  doc["uptime_s"] = millis() / 1000;
  doc["rssi"]     = WiFi.RSSI();
  char buf[128];
  serializeJson(doc, buf);
  mqtt.publish("landyacht/system/heartbeat", buf);
  Serial.println("MQTT >> heartbeat");
}

void drawArcGauge(float pct) {
  const int   cx        = 105;
  const int   cy        = 125;
  const int   r         = 80;
  const int   thickness = 12;
  const float startDeg  = 195.0f;
  const float sweepDeg  = 150.0f;
  float fillDeg = startDeg + (pct / 100.0f) * sweepDeg;

  for (float a = startDeg; a <= startDeg + sweepDeg; a += 0.6f) {
    float rad = a * DEG_TO_RAD;
    for (int t = 0; t < thickness; t++) {
      int rr = r - t;
      spr.drawPixel(cx + rr*cos(rad), cy + rr*sin(rad), C_AMBER_DIM);
    }
  }

  uint16_t fillColor = pct < 15.0f ? C_RED :
                       pct < 30.0f ? C_YELLOW : C_AMBER;
  for (float a = startDeg; a <= fillDeg; a += 0.6f) {
    float rad = a * DEG_TO_RAD;
    for (int t = 0; t < thickness; t++) {
      int rr = r - t;
      spr.drawPixel(cx + rr*cos(rad), cy + rr*sin(rad), fillColor);
    }
  }

  float tipRad = fillDeg * DEG_TO_RAD;
  spr.fillCircle(cx + (r - thickness/2)*cos(tipRad),
                 cy + (r - thickness/2)*sin(tipRad), 5, C_WHITE);

  spr.setTextSize(2);
  spr.setTextColor(C_MUTED, C_BG);
  float eRad = (startDeg + 5) * DEG_TO_RAD;
  spr.setCursor(cx + (r+18)*cos(eRad)-5, cy + (r+18)*sin(eRad)-4);
  spr.print("E");
  float fRad = (startDeg + sweepDeg - 5) * DEG_TO_RAD;
  spr.setCursor(cx + (r+18)*cos(fRad)-5, cy + (r+18)*sin(fRad)-4);
  spr.print("F");

  float hRad = (startDeg + sweepDeg/2.0f) * DEG_TO_RAD;
  spr.drawLine(cx+(r+2)*cos(hRad), cy+(r+2)*sin(hRad),
               cx+(r+9)*cos(hRad), cy+(r+9)*sin(hRad), C_MUTED);
}

void drawScreen(float pct, bool okReading) {
  spr.fillSprite(C_BG);

  if (okReading) {
    drawArcGauge(pct);
  } else {
    spr.setTextColor(C_RED, C_BG);
    spr.setTextSize(2);
    spr.setCursor(20, 55);
    spr.print("ERR");
  }

  if (okReading) {
    spr.setTextSize(1);
    spr.setTextColor(C_MUTED, C_BG);
    spr.setCursor(168, 8);
    spr.print("DIESEL");

    uint16_t pctColor = pct < 15.0f ? C_RED :
                        pct < 30.0f ? C_YELLOW : C_WHITE;
    spr.setTextColor(pctColor, C_BG);
    spr.setTextSize(5);
    int shown = (int)floorf(pct + 0.0001f);
    if (shown > 99) shown = 99;
    spr.setCursor(shown < 10 ? 195 : 158, 22);
    spr.print(shown);

    spr.setTextSize(2);
    spr.setTextColor(C_MUTED, C_BG);
    spr.setCursor(218, 28);
    spr.print("%");

    if (pct < 15.0f) {
      spr.setTextColor(C_RED, C_BG);
      spr.setTextSize(1);
      spr.setCursor(163, 110);
      spr.print("!! LOW !!");
    }
  }

  if (fillingMode) {
    spr.fillRoundRect(158, 112, 76, 18, 4, C_GREEN);
    spr.setTextColor(C_BG, C_GREEN);
    spr.setTextSize(1);
    spr.setCursor(165, 117);
    spr.print(">> FILLING <<");
  } else {
    spr.fillRoundRect(158, 112, 76, 18, 4, C_SURFACE);
    spr.setTextColor(C_MUTED, C_SURFACE);
    spr.setTextSize(1);
    spr.setCursor(170, 117);
    spr.print("STANDBY");
  }

  uint16_t dotColor = mqtt.connected() ? C_GREEN : C_RED;
  spr.fillCircle(6, 128, 4, dotColor);

  #if TEST_MODE
    spr.setTextSize(1);
    spr.setTextColor(C_MUTED, C_BG);
    spr.setCursor(168, 95);
    spr.print("~ TEST ~");
  #endif

  spr.pushSprite(0, 0);
}

#if USE_TEST_BUTTONS
void tickTestButtons(uint32_t now) {
  bool b1 = (digitalRead(PIN_BTN1) == LOW);
  if (b1 && !btn1WasDown) { btn1WasDown = true; btn1DownMs = now; }
  if (!b1 && btn1WasDown) {
    btn1WasDown = false;
    if (now - btn1DownMs < 1500) {
      fillingMode   = !fillingMode;
      lastPublishMs = 0;
      wakeScreen();
      Serial.println(fillingMode ? "BTN1 >> FILL ON" : "BTN1 >> STANDBY");
    }
  }
  bool b2 = (digitalRead(PIN_BTN2) == LOW);
  if (b2 && !btn2WasDown) {
    btn2WasDown   = true;
    lastPublishMs = 0;
    Serial.println("BTN2 >> force publish");
  }
  if (!b2) btn2WasDown = false;
}
#endif

void setup() {
  Serial.begin(115200);

  #if USE_TEST_BUTTONS
    pinMode(PIN_BTN1, INPUT_PULLUP);
    pinMode(PIN_BTN2, INPUT_PULLUP);
  #endif
  pinMode(PIN_SWITCH, INPUT_PULLUP);

  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);

  tft.init();
  tft.setRotation(1);
  tft.fillScreen(C_BG);
  spr.createSprite(SCR_W, SCR_H);
  spr.setColorDepth(16);

  float pct = 0.0f;
  bool  ok  = sampleFuel(pct);
  if (ok) { lastRawPct = pct; lastDisplayedPct = pct; }
  lastActivityMs = millis();
  drawScreen(lastDisplayedPct, ok);

  Serial.println("LandYacht Fuel Node — boot");
  connectWiFi();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  connectMQTT();
  publishFuel(lastDisplayedPct);
}

void loop() {
  uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqtt.connected()) connectMQTT();
  mqtt.loop();

  #if USE_TEST_BUTTONS
    tickTestButtons(now);
  #endif

  #if !TEST_MODE
    bool switchOn = (digitalRead(PIN_SWITCH) == LOW);
    if (switchOn != lastSwitchState) {
      lastSwitchState = switchOn;
      fillingMode     = switchOn;
      lastPublishMs   = 0;
      lastActivityMs  = now;
      if (fillingMode) wakeScreen();
      Serial.println(fillingMode ? "SWITCH >> FILL ON" : "SWITCH >> STANDBY");
    }
  #endif

  tickScreenTimeout(now);

  if (now - lastHeartbeatMs >= HEARTBEAT_MS) {
    lastHeartbeatMs = now;
    publishHeartbeat();
  }

  if (now - lastScreenMs >= 100UL) {
    lastScreenMs = now;
    float pct = 0.0f;
    bool  ok  = sampleFuel(pct);
    if (ok) {
      lastRawPct       = pct;
      lastDisplayedPct = fillingMode
                         ? pct
                         : stabilizeLower(pct, lastDisplayedPct);
    }
    if (screenOn) drawScreen(lastDisplayedPct, ok);
  }

  uint32_t publishInterval = fillingMode
                             ? (uint32_t)PUBLISH_FILL_MS
                             : (uint32_t)PUBLISH_NORMAL_MS;
  if (now - lastPublishMs >= publishInterval) {
    lastPublishMs = now;
    publishFuel(lastDisplayedPct);
  }
}