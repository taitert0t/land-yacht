#include <Arduino.h>

// ============================================================
//  LandYacht — CYD Main Dashboard
//  Hardware : ESP32-2432S028 (CYD) — ILI9341 320×240, XPT2046 touch
//  Author   : LandYacht Project
//  Version  : 0.2 — direct TFT draw, no sprite
// ============================================================

#include <SPI.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <XPT2046_Touchscreen.h>
#include <math.h>

// ══════════════════════════════════════════════════════════════
//  TEST MODE — set false for production
// ══════════════════════════════════════════════════════════════
#define TEST_MODE true

// ── WIFI & MQTT ──────────────────────────────────────────────
const char* WIFI_SSID = "Ellis";
const char* WIFI_PASS = "REDACTED";
const char* MQTT_HOST = "491fd4afa44e46ef912df6aa56b58868.s1.eu.hivemq.cloud";
const int   MQTT_PORT = 8883;
const char* MQTT_USER = "landyacht";
const char* MQTT_PASS = "REDACTED_use_secrets.h";

// ── CYD PIN DEFINITIONS ──────────────────────────────────────
#define TOUCH_CS   33
#define TOUCH_IRQ  36
#define PIN_BL     21
#define PIN_LED_R  4
#define PIN_LED_G  16
#define PIN_LED_B  17

// ── DISPLAY ──────────────────────────────────────────────────
TFT_eSPI tft = TFT_eSPI();

static const int SCR_W = 320;
static const int SCR_H = 240;

// ── TOUCH ────────────────────────────────────────────────────
SPIClass touchSPI(HSPI);
XPT2046_Touchscreen touch(TOUCH_CS, TOUCH_IRQ);

#define TOUCH_X_MIN  340
#define TOUCH_X_MAX  3860
#define TOUCH_Y_MIN  260
#define TOUCH_Y_MAX  3840

// ── COLORS ───────────────────────────────────────────────────
#define C_BG         0x0841
#define C_SURFACE    0x10A2
#define C_BORDER     0x1484
#define C_MUTED      0x52CD
#define C_DIM        0x2945
#define C_WHITE      0xFFFF
#define C_AMBER      0xF940
#define C_GREEN      0x4DF3
#define C_BLUE       0x4D9F
#define C_RED        0xF8A0
#define C_ORANGE     0xFD80
#define C_STEEL      0x7DD8
#define C_YELLOW     0xFFE0

// ── LAYOUT CONSTANTS ─────────────────────────────────────────
static const int Y_STATUS  = 0;
static const int H_STATUS  = 18;
static const int Y_ALERT   = 18;
static const int H_ALERT   = 14;
static const int Y_TILES   = 32;
static const int H_TILES   = 190;
static const int H_TOP_ROW = 114;
static const int H_BOT_ROW = 76;
static const int Y_BOT_ROW = 146;
static const int Y_MODEBAR = 222;
static const int H_MODEBAR = 18;

static const int W_DIESEL = 110;
static const int W_FRESH  = 105;
static const int W_GRAY   = 105;
static const int W_TEMP   = 107;
static const int W_BATT   = 107;
static const int W_SYS    = 106;

// ── SENSOR DATA ──────────────────────────────────────────────
struct SensorData {
  int   fuelPct     = -1;
  bool  fuelFilling = false;
  int   freshPct    = -1;
  int   grayPct     = -1;
  int   battPct     = -1;
  float tempInF     = -999;
  float tempOutF    = -999;
  float tempBattF   = -999;
  float pitch = 0.0f;
  float roll  = 0.0f;
  bool  gyroLevel = false;
  uint32_t lastSeen_fuel   = 0;
  uint32_t lastSeen_water  = 0;
  uint32_t lastSeen_gyro   = 0;
  uint32_t lastSeen_temp   = 0;
  uint32_t lastSeen_door   = 0;
  uint32_t lastSeen_power  = 0;
  uint32_t lastStatusDraw = 0;
} data;

// ── REDRAW TRACKING ──────────────────────────────────────────
int   lastFuelPct  = -2;
bool  lastFilling  = false;
int   lastFreshPct = -2;
int   lastGrayPct  = -2;
int   lastBattPct  = -2;
float lastTempIn   = -1000;
float lastTempOut  = -1000;
float lastTempBatt = -1000;
bool forceRedraw = false;
enum Screen { SCREEN_MAIN, SCREEN_LEVEL };
Screen currentScreen = SCREEN_MAIN;

// ── BACKLIGHT ────────────────────────────────────────────────
static const uint32_t DIM_MS   = 60000UL;
static const uint32_t SLEEP_MS = 120000UL;
uint32_t lastTouchMs = 0;
uint32_t lastStatusDraw = 0;
uint8_t  blLevel     = 255;

void setBacklight(uint8_t level) {
  blLevel = level;
  analogWrite(PIN_BL, level);
}

void wakeScreen() {
  setBacklight(255);
  lastTouchMs = millis();
}

void tickBacklight(uint32_t now) {
  uint32_t idle = now - lastTouchMs;

  if (idle >= SLEEP_MS) {
    if (blLevel != 0)   setBacklight(0);
  } else if (idle >= DIM_MS) {
    if (blLevel != 50)  setBacklight(50);
  } else {
    if (blLevel != 255) setBacklight(255);
  }
}

// ── WIFI & MQTT ──────────────────────────────────────────────
WiFiClientSecure wifiClient;
PubSubClient mqtt(wifiClient);

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) return;
  Serial.print("WiFi connecting to "); Serial.println(WIFI_SSID);
  wifiClient.setInsecure();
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

void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  StaticJsonDocument<256> doc;
  deserializeJson(doc, payload, length);

  if (strcmp(topic, "landyacht/fuel/level") == 0) {
    data.fuelPct     = doc["pct"] | -1;
    const char* mode = doc["mode"] | "standby";
    data.fuelFilling = (strcmp(mode, "filling") == 0);
    data.lastSeen_fuel = millis();
    Serial.printf("MQTT fuel: %d%%\n", data.fuelPct);
  }
  else if (strcmp(topic, "landyacht/water/fresh") == 0) {
    data.freshPct = doc["pct"] | -1;
    data.lastSeen_water = millis();
  }
  else if (strcmp(topic, "landyacht/water/gray") == 0) {
    data.grayPct = doc["pct"] | -1;
    data.lastSeen_water = millis();
  }
  else if (strcmp(topic, "landyacht/temp/inside") == 0) {
    float c = doc["avg_c"] | -999.0f;
    data.tempInF = (c > -999) ? (c * 9.0f / 5.0f + 32.0f) : -999;
    data.lastSeen_temp = millis();
  }
  else if (strcmp(topic, "landyacht/temp/outside") == 0) {
    float c = doc["c"] | -999.0f;
    data.tempOutF = (c > -999) ? (c * 9.0f / 5.0f + 32.0f) : -999;
    data.lastSeen_temp = millis();
  }
  else if (strcmp(topic, "landyacht/temp/battery") == 0) {
    float c = doc["c"] | -999.0f;
    data.tempBattF = (c > -999) ? (c * 9.0f / 5.0f + 32.0f) : -999;
  }
  else if (strcmp(topic, "landyacht/gyro/level") == 0) {
    data.pitch     = doc["pitch"] | 0.0f;
    data.roll      = doc["roll"]  | 0.0f;
    data.gyroLevel = doc["level"] | false;
    data.lastSeen_gyro = millis();
    Serial.printf("MQTT gyro: pitch=%.1f roll=%.1f\n", data.pitch, data.roll);
  }
  else if (strcmp(topic, "landyacht/system/heartbeat") == 0) {
    const char* node = doc["node"] | "";
    uint32_t now = millis();
    if      (strcmp(node, "fuel")  == 0) data.lastSeen_fuel  = now;
    else if (strcmp(node, "water") == 0) data.lastSeen_water = now;
    else if (strcmp(node, "gyro")  == 0) data.lastSeen_gyro  = now;
    else if (strcmp(node, "temp")  == 0) data.lastSeen_temp  = now;
    else if (strcmp(node, "door")  == 0) data.lastSeen_door  = now;
    else if (strcmp(node, "power") == 0) data.lastSeen_power = now;
  }
}

void connectMQTT() {
  int attempts = 0;
  while (!mqtt.connected() && attempts < 3) {
    Serial.print("MQTT connecting...");
    if (mqtt.connect("landyacht-cyd", MQTT_USER, MQTT_PASS)) {
      Serial.println(" connected");
      mqtt.subscribe("landyacht/fuel/level");
      mqtt.subscribe("landyacht/water/fresh");
      mqtt.subscribe("landyacht/water/gray");
      mqtt.subscribe("landyacht/temp/inside");
      mqtt.subscribe("landyacht/temp/outside");
      mqtt.subscribe("landyacht/temp/battery");
      mqtt.subscribe("landyacht/gyro/level");
      mqtt.subscribe("landyacht/system/heartbeat");
    } else {
      Serial.printf(" failed rc=%d\n", mqtt.state());
      delay(2000); attempts++;
    }
  }
}

// ── HELPERS ──────────────────────────────────────────────────
static uint16_t colorForFuelPct(int pct) {
  if (pct < 0)  return C_MUTED;
  if (pct < 15) return C_RED;
  if (pct < 25) return C_ORANGE;
  if (pct < 50) return C_AMBER;
  return C_GREEN;
}

static uint16_t colorForFreshPct(int pct) {
  if (pct < 0)  return C_MUTED;
  if (pct < 15) return C_RED;
  if (pct < 25) return C_ORANGE;
  return C_BLUE;
}

static uint16_t colorForGrayPct(int pct) {
  if (pct < 0)   return C_MUTED;
  if (pct >= 85) return C_RED;
  if (pct >= 75) return C_ORANGE;
  return C_STEEL;
}

static uint16_t colorForBattPct(int pct) {
  if (pct < 0)  return C_MUTED;
  if (pct < 15) return C_RED;
  if (pct < 25) return C_ORANGE;
  return C_GREEN;
}

int levelDisplayVal(float deg) {
  float a = fabsf(deg);
  if (a < 1.5f) return 0;
  if (a < 2.5f) return 2;
  if (a < 3.5f) return 3;
  if (a < 4.5f) return 4;
  if (a < 5.5f) return 5;
  return 6;  // MAX
}

uint16_t levelColor(int displayVal) {
  if (displayVal == 0) return C_GREEN;
  if (displayVal <= 3) return C_AMBER;
  return C_RED;
}
static bool nodeOnline(uint32_t lastSeen) {
  if (lastSeen == 0) return false;
  return (millis() - lastSeen) < 90000UL;
}

// ── DRAWING: STATUS BAR ──────────────────────────────────────
void drawStatusBar() {
  tft.fillRect(0, Y_STATUS, SCR_W, H_STATUS, C_SURFACE);
  tft.drawFastHLine(0, Y_STATUS + H_STATUS - 1, SCR_W, C_BORDER);

  tft.setTextSize(1);
  tft.setTextColor(C_WHITE, C_SURFACE);
  tft.setCursor(6, 5);
  tft.print("LAND");

  tft.setTextColor(C_AMBER, C_SURFACE);
  tft.setCursor(34, 5);
  tft.print("YACHT");

  tft.setTextColor(C_MUTED, C_SURFACE);
  tft.setCursor(290, 5);
  tft.print("[zz]");

  char timeBuf[6];
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", t->tm_hour, t->tm_min);
  tft.setTextColor(C_MUTED, C_SURFACE);
  int tw = tft.textWidth(timeBuf);
  tft.setCursor(290 - tw - 6, 5);
  tft.print(timeBuf);
}

// ── DRAWING: ALERT BAR ───────────────────────────────────────
void drawAlertBar() {
  tft.fillRect(0, Y_ALERT, SCR_W, H_ALERT, C_BG);
  tft.drawFastHLine(0, Y_ALERT + H_ALERT - 1, SCR_W, C_BORDER);

  struct Alert { const char* label; uint16_t color; };
  Alert alerts[8];
  int count = 0;

  if (data.fuelPct >= 0 && data.fuelPct < 15)
    alerts[count++] = {"~DIESEL", C_RED};
  else if (data.fuelPct >= 0 && data.fuelPct < 25)
    alerts[count++] = {"^DIESEL", C_ORANGE};

  if (data.freshPct >= 0 && data.freshPct < 15)
    alerts[count++] = {"~FRESH", C_RED};
  else if (data.freshPct >= 0 && data.freshPct < 25)
    alerts[count++] = {"^FRESH", C_ORANGE};

  if (data.grayPct >= 85)
    alerts[count++] = {"~GRAY", C_RED};
  else if (data.grayPct >= 75)
    alerts[count++] = {"^GRAY", C_ORANGE};

  if (data.battPct >= 0 && data.battPct < 15)
    alerts[count++] = {"~BATT", C_RED};
  else if (data.battPct >= 0 && data.battPct < 25)
    alerts[count++] = {"^BATT", C_ORANGE};

  if (data.tempBattF > 113)
    alerts[count++] = {"~BATT TEMP", C_RED};

  tft.setTextSize(1);
  if (count == 0) {
    tft.setTextColor(C_DIM, C_BG);
    tft.setCursor(6, Y_ALERT + 3);
    tft.print("-- ALL SYSTEMS OK --");
  } else {
    int x = 4;
    for (int i = 0; i < count; i++) {
      tft.setTextColor(alerts[i].color, C_BG);
      tft.setCursor(x, Y_ALERT + 3);
      tft.print(alerts[i].label);
      x += tft.textWidth(alerts[i].label) + 8;
      if (i < count - 1) {
        tft.setTextColor(C_BORDER, C_BG);
        tft.setCursor(x - 5, Y_ALERT + 3);
        tft.print("|");
      }
    }
  }
}

// ── DRAWING: DIESEL TILE ─────────────────────────────────────
void drawDieselTile() {
  int tx = 0;
  int ty = Y_TILES;
  int tw = W_DIESEL;
  int th = H_TOP_ROW;

  tft.fillRect(tx, ty, tw, th, C_BG);
  tft.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);
  tft.drawFastHLine(tx, ty + th - 1, tw, C_BORDER);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(tx + 4, ty + 4);
  tft.print("DIESEL");

  int pct = data.fuelPct;
  uint16_t col = colorForFuelPct(pct);

  int cx = tx + 55;
  int cy = ty + 75;
  int r  = 42;
  int thickness = 7;

  // Draw track (dim)
  for (float a = 0; a <= M_PI; a += 0.02f) {
    for (int t = 0; t < thickness; t++) {
      int rr = r - t;
      int px2 = cx + (int)(rr * cosf(M_PI - a));
      int py2 = cy - (int)(rr * sinf(a));
      tft.drawPixel(px2, py2, C_DIM);
    }
  }

  // Draw fill arc
  float fillSweep = (pct >= 0) ? ((float)pct / 100.0f * M_PI) : 0.0f;
  for (float a = 0; a <= fillSweep; a += 0.02f) {
    for (int t = 0; t < thickness; t++) {
      int rr = r - t;
      int px = cx + (int)(rr * cosf(M_PI - a));
      int py = cy - (int)(rr * sinf(a));
      tft.drawPixel(px, py, col);
    }
  }

  // Needle
  float needleRad = M_PI - fillSweep;
  int nx = cx + (int)((r - thickness / 2) * cosf(needleRad));
  int ny = cy - (int)((r - thickness / 2) * sinf(fillSweep));
  tft.drawLine(cx, cy, nx, ny, col);
  tft.fillCircle(cx, cy, 4, C_BG);
  tft.drawCircle(cx, cy, 4, col);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(tx + 4,  ty + th - 22);
  tft.print("E");
  tft.setCursor(tx + tw - 12, ty + th - 22);
  tft.print("F");

  char buf[8];
  if (pct >= 0) snprintf(buf, sizeof(buf), "%d%%", pct);
  else strcpy(buf, "--");
  tft.setTextSize(2);
  tft.setTextColor(col, C_BG);
  int numW = tft.textWidth(buf);
  tft.setCursor(cx - numW / 2, ty + th - 18);
  tft.print(buf);

  if (data.fuelFilling) {
    tft.fillRoundRect(tx + 4, ty + th - 14, tw - 8, 10, 2, C_GREEN);
    tft.setTextSize(1);
    tft.setTextColor(C_BG, C_GREEN);
    tft.setCursor(tx + 18, ty + th - 12);
    tft.print("FILLING");
  }
}

// ── DRAWING: FRESH WATER TILE ────────────────────────────────
void drawFreshTile() {
  int tx = W_DIESEL;
  int ty = Y_TILES;
  int tw = W_FRESH;
  int th = H_TOP_ROW;

  tft.fillRect(tx, ty, tw, th, C_BG);
  tft.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);
  tft.drawFastHLine(tx, ty + th - 1, tw, C_BORDER);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(tx + 4, ty + 4);
  tft.print("FRESH");

  int pct = data.freshPct;
  uint16_t col = colorForFreshPct(pct);

  char buf[6];
  if (pct >= 0) {
    const char* icon = pct < 15 ? "~ " : pct < 25 ? "^ " : "";
    snprintf(buf, sizeof(buf), "%s%d%%", icon, pct);
  } else {
    strcpy(buf, "--");
  }
  tft.setTextSize(1);
  tft.setTextColor(col, C_BG);
  int bw = tft.textWidth(buf);
  tft.setCursor(tx + tw - bw - 4, ty + 4);
  tft.print(buf);

// Teardrop point array — symmetric, right side only, mirrored for left
  // Offsets from (dropCX, ty)
  static const int8_t dropR[][2] = {
    {  0, 18 },   //  0 tip top (center point)
    {  4, 24 },   //  1 upper narrow
    {  8, 30 },   //  2 widening
    { 14, 38 },   //  3 shoulder
    { 20, 46 },   //  4 upper bulge
    { 24, 54 },   //  5 widest point
    { 26, 62 },   //  6 mid bulge
    { 26, 70 },   //  7 lower wide
    { 24, 78 },   //  8 lower curve
    { 18, 86 },   //  9 near bottom
    {  8, 94 },   // 10 bottom curve
    {  0, 98 },   // 11 bottom center
  };
  static const int NDR = 12;

  int dropCX  = tx + 52;
  int dropTopY = ty + dropR[0][1];
  int dropBotY = ty + dropR[NDR-1][1];
  int dropH   = dropBotY - dropTopY;

  int fillH = (pct >= 0) ? (int)(dropH * pct / 100.0f) : 0;
  int fillY = dropBotY - fillH;

  for (int oy = dropTopY; oy <= dropBotY; oy++) {
    int ry = oy - ty;

    float rx = 0;
    for (int i = 0; i < NDR - 1; i++) {
      int y0 = dropR[i][1];
      int y1 = dropR[i+1][1];
      if (ry >= y0 && ry <= y1) {
        float t = (float)(ry - y0) / (float)(y1 - y0);
        rx = dropR[i][0] + t * (dropR[i+1][0] - dropR[i][0]);
        break;
      }
    }

    int lxi = dropCX - (int)rx;
    int rxi = dropCX + (int)rx;
    if (rxi <= lxi) { rxi = lxi + 1; }

    if (pct > 0 && oy >= fillY) {
      tft.drawFastHLine(lxi + 1, oy, rxi - lxi - 1, col);
    }
    tft.drawPixel(lxi,     oy, C_MUTED);
    tft.drawPixel(lxi - 1, oy, C_MUTED);
    tft.drawPixel(rxi,     oy, C_MUTED);
    tft.drawPixel(rxi + 1, oy, C_MUTED);
  }
}

// ── DRAWING: GRAY WATER TILE ─────────────────────────────────
void drawGrayTile() {
  int tx = W_DIESEL + W_FRESH;
  int ty = Y_TILES;
  int tw = W_GRAY;
  int th = H_TOP_ROW;

  tft.fillRect(tx, ty, tw, th, C_BG);
  tft.drawFastHLine(tx, ty + th - 1, tw, C_BORDER);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(tx + 4, ty + 4);
  tft.print("GRAY");

  int pct = data.grayPct;
  uint16_t col = colorForGrayPct(pct);
  uint16_t fillCol = (pct >= 85) ? C_RED :
                   (pct >= 75) ? C_ORANGE :
                   0x41a6;  // brown

  char buf[6];
  if (pct >= 0) {
    const char* icon = pct >= 85 ? "~ " : pct >= 75 ? "^ " : "";
    snprintf(buf, sizeof(buf), "%s%d%%", icon, pct);
  } else {
    strcpy(buf, "--");
  }
  tft.setTextSize(1);
  tft.setTextColor(col, C_BG);
  int bw = tft.textWidth(buf);
  tft.setCursor(tx + tw - bw - 4, ty + 4);
  tft.print(buf);

  // ── POO OUTLINE POINTS ───────────────────────────────────
  // Right-side half only — left is mirrored around cx
  // Coordinates are offsets from (cx, ty)
  // Traced from tip (top) down to base right, then base bottom
  // y increases downward, x is rightward offset from center
  static const int8_t pooR[][2] = {
    {  2,  6 },   //  0 tip top
    {  8, 11 },   //  1 swirl curl right
    { 12, 16 },   //  2 swirl right side
    {  8, 22 },   //  3 swirl base right
    { 16, 27 },   //  4 middle mound right peak
    { 26, 33 },   //  5 middle mound widest right
    { 28, 39 },   //  6 middle mound lower right
    { 24, 44 },   //  7 middle mound bottom
    { 18, 48 },   //  8 waist
    { 28, 53 },   //  9 base shoulder right
    { 40, 58 },   // 10 base widest right
    { 42, 65 },   // 11 base lower right
    { 36, 71 },   // 12 base bottom-right curve
    {  0, 74 },   // 13 base bottom center
  };
  static const int NPR = 14;

  // Left side is mirror of right (x negated), tip shared
  // Full point count: NPR right + NPR-1 left (skip shared tip and bottom)
  // But we process scanlines directly so just use the array

  int cx = tx + 50;  // horizontal center of poo
  int pooOffsetY = 20;  // shift whole shape down
  int pooTopY  = ty + pooR[0][1] + pooOffsetY;
  int pooBotY  = ty + pooR[NPR-1][1] + pooOffsetY;
  int totalH   = pooBotY - pooTopY;
  int fillH    = (pct >= 0) ? (int)(totalH * pct / 100.0f) : 0;
  int fillY    = pooBotY - fillH;

  // For each scanline, find the right-side x by interpolating between
  // the two points that straddle this y
  for (int oy = pooTopY; oy <= pooBotY; oy++) {
    int ry = oy - ty - pooOffsetY;  // y relative to ty

    // Find which segment straddles this y on the right side
    float rx = 0;
    for (int i = 0; i < NPR - 1; i++) {
      int y0 = pooR[i][1];
      int y1 = pooR[i+1][1];
      if (ry >= y0 && ry <= y1) {
        float t = (float)(ry - y0) / (float)(y1 - y0);
        rx = pooR[i][0] + t * (pooR[i+1][0] - pooR[i][0]);
        break;
      }
    }

    int lxi = cx - (int)rx;
    int rxi = cx + (int)rx;
    if (rxi <= lxi) { rxi = lxi + 1; }

    // Fill
    if (pct > 0 && oy >= fillY) {
      tft.drawFastHLine(lxi + 1, oy, rxi - lxi - 1, fillCol);
    }
    // Outline
    tft.drawPixel(lxi,     oy, C_MUTED);
    tft.drawPixel(lxi - 1, oy, C_MUTED);
    tft.drawPixel(rxi,     oy, C_MUTED);
    tft.drawPixel(rxi + 1, oy, C_MUTED);
  }

  // ── FACE ─────────────────────────────────────────────────
  // Face lives at waist level — between point 7 and 11
  int faceY = ty + 74;
  int eyeL  = cx - 10;
  int eyeR  = cx + 10;

  if (pct < 75) {
    // Happy — dot eyes + smile
    tft.fillCircle(eyeL, faceY, 2, C_SURFACE);
    tft.fillCircle(eyeR, faceY, 2, C_SURFACE);
    for (int i = -3; i <= 3; i++) {
      int sx = cx + i * 3;
      int sy = faceY + 6 + (int)(3.0f * (1.0f - (float)(i*i) / 9.0f));
      tft.drawPixel(sx, sy,     C_SURFACE);
      tft.drawPixel(sx, sy + 1, C_SURFACE);
    }
  } else if (pct < 85) {
    // Surprised — X eyes + circle mouth
    tft.drawLine(eyeL - 3, faceY - 3, eyeL + 3, faceY + 3, C_SURFACE);
    tft.drawLine(eyeL + 3, faceY - 3, eyeL - 3, faceY + 3, C_SURFACE);
    tft.drawLine(eyeR - 3, faceY - 3, eyeR + 3, faceY + 3, C_SURFACE);
    tft.drawLine(eyeR + 3, faceY - 3, eyeR - 3, faceY + 3, C_SURFACE);
    tft.drawCircle(cx, faceY + 8, 3, C_SURFACE);
  } else {
    // Angry — furrowed brows + frown
    tft.drawLine(eyeL - 4, faceY - 4, eyeL + 3, faceY - 1, C_SURFACE);
    tft.drawLine(eyeR - 3, faceY - 1, eyeR + 4, faceY - 4, C_SURFACE);
    tft.fillCircle(eyeL, faceY + 2, 2, C_SURFACE);
    tft.fillCircle(eyeR, faceY + 2, 2, C_SURFACE);
    for (int i = -3; i <= 3; i++) {
      int sx = cx + i * 3;
      int sy = faceY + 10 - (int)(3.0f * (1.0f - (float)(i*i) / 9.0f));
      tft.drawPixel(sx, sy,     C_SURFACE);
      tft.drawPixel(sx, sy + 1, C_SURFACE);
    }
  }
}

// ── DRAWING: TEMP TILE ───────────────────────────────────────
void drawTempTile() {
  int tx = 0;
  int ty = Y_BOT_ROW;
  int tw = W_TEMP;
  int th = H_BOT_ROW;

  tft.fillRect(tx, ty, tw, th, C_BG);
  tft.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(tx + 4, ty + 4);
  tft.print("TEMP");

  struct TempRow { const char* label; float val; uint16_t col; };
  TempRow rows[3] = {
    { "IN",   data.tempInF,   C_BLUE   },
    { "OUT",  data.tempOutF,  C_GREEN  },
    { "BATT", data.tempBattF, C_ORANGE },
  };

  if (data.tempInF   > 85)  rows[0].col = C_RED;
  if (data.tempInF   < 60)  rows[0].col = 0x8C1F;
  if (data.tempOutF  < 32)  rows[1].col = 0x8C1F;
  if (data.tempOutF  > 95)  rows[1].col = C_RED;
  if (data.tempBattF > 113) rows[2].col = C_RED;

  int rowH = (th - 16) / 3;
  for (int i = 0; i < 3; i++) {
    int ry = ty + 14 + i * rowH;
    tft.fillRoundRect(tx + 3, ry, tw - 6, rowH - 2, 2, C_SURFACE);
    tft.setTextSize(1);
    tft.setTextColor(C_MUTED, C_SURFACE);
    tft.setCursor(tx + 7, ry + 3);
    tft.print(rows[i].label);

    char vbuf[8];
    if (rows[i].val > -999) snprintf(vbuf, sizeof(vbuf), "%.0f°F", rows[i].val);
    else strcpy(vbuf, "--");

    tft.setTextColor(rows[i].col, C_SURFACE);
    int vw = tft.textWidth(vbuf);
    tft.setCursor(tx + tw - vw - 7, ry + 3);
    tft.print(vbuf);
  }
}

// ── DRAWING: BATTERY TILE ────────────────────────────────────
void drawBattTile() {
  int tx = W_TEMP;
  int ty = Y_BOT_ROW;
  int tw = W_BATT;
  int th = H_BOT_ROW;

  tft.fillRect(tx, ty, tw, th, C_BG);
  tft.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(tx + 4, ty + 4);
  tft.print("BATTERY");

  int pct = data.battPct;
  uint16_t col = colorForBattPct(pct);

  int bx  = tx + 8;
  int by  = ty + 22;
  int bw2 = tw - 16;
  int bh  = 22;

  tft.drawRoundRect(bx, by, bw2, bh, 3, C_DIM);
  tft.fillRoundRect(bx + bw2, by + bh / 2 - 4, 5, 8, 1, C_DIM);

  if (pct >= 0) {
    int fillW = (int)((bw2 - 4) * pct / 100.0f);
    if (fillW > 0) tft.fillRoundRect(bx + 2, by + 2, fillW, bh - 4, 2, col);
  }

  char buf[6];
  if (pct >= 0) snprintf(buf, sizeof(buf), "%d%%", pct);
  else strcpy(buf, "--");
  tft.setTextSize(1);
  tft.setTextColor(pct > 30 ? C_BG : col, pct >= 0 ? col : C_BG);
  int numW = tft.textWidth(buf);
  tft.setCursor(bx + (bw2 - numW) / 2, by + (bh - 8) / 2);
  tft.print(buf);

  if (pct >= 0) {
    float v = 20.0f + (pct / 100.0f) * 9.6f;
    char vbuf[8];
    snprintf(vbuf, sizeof(vbuf), "%.1fV", v);
    tft.setTextSize(1);
    tft.setTextColor(C_MUTED, C_BG);
    int vw = tft.textWidth(vbuf);
    tft.setCursor(tx + (tw - vw) / 2, ty + th - 12);
    tft.print(vbuf);
  }
}

// ── DRAWING: SYSTEM TILE ─────────────────────────────────────
void drawSystemTile() {
  int tx = W_TEMP + W_BATT;
  int ty = Y_BOT_ROW;
  int tw = W_SYS;
  int th = H_BOT_ROW;

  tft.fillRect(tx, ty, tw, th, C_BG);

  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(tx + 4, ty + 4);
  tft.print("SYSTEM");

  struct NodeStatus { const char* name; bool online; };
  NodeStatus nodes[8] = {
    { "WiFi",  WiFi.status() == WL_CONNECTED },
    { "MQTT",  mqtt.connected() },
    { "Fuel",  nodeOnline(data.lastSeen_fuel)  },
    { "Water", nodeOnline(data.lastSeen_water) },
    { "Door",  nodeOnline(data.lastSeen_door)  },
    { "Gyro",  nodeOnline(data.lastSeen_gyro)  },
    { "Temp",  nodeOnline(data.lastSeen_temp)  },
    { "Power", nodeOnline(data.lastSeen_power) },
  };

  int cellW = (tw - 6) / 2;
  int cellH = (th - 18) / 4;
  tft.setTextSize(1);

  for (int i = 0; i < 8; i++) {
    int col2 = i % 2;
    int row2 = i / 2;
    int cx2  = tx + 3 + col2 * cellW;
    int cy2  = ty + 16 + row2 * cellH;

    tft.fillRoundRect(cx2, cy2, cellW - 2, cellH - 2, 2, C_SURFACE);
    uint16_t dotCol = nodes[i].online ? C_GREEN : C_RED;
    tft.fillCircle(cx2 + 5, cy2 + cellH / 2 - 1, 3, dotCol);
    tft.setTextColor(C_MUTED, C_SURFACE);
    tft.setCursor(cx2 + 11, cy2 + (cellH - 8) / 2);
    tft.print(nodes[i].name);
  }
}

// ── DRAWING: MODE BAR ────────────────────────────────────────
void drawModeBar() {
  tft.fillRect(0, Y_MODEBAR, SCR_W, H_MODEBAR, C_SURFACE);
  tft.drawFastHLine(0, Y_MODEBAR, SCR_W, C_BORDER);

  const char* labels[] = { "LEVEL", "LIGHTING", "ACCESS", "+ MORE" };
  int btnW = SCR_W / 4;
  for (int i = 0; i < 4; i++) {
    int bx = i * btnW;
    if (i < 3) tft.drawFastVLine(bx + btnW - 1, Y_MODEBAR, H_MODEBAR, C_BORDER);
    tft.setTextSize(1);
    tft.setTextColor(i < 3 ? C_MUTED : C_DIM, C_SURFACE);
    int lw = tft.textWidth(labels[i]);
    tft.setCursor(bx + (btnW - lw) / 2, Y_MODEBAR + 5);
    tft.print(labels[i]);
  }
}

// ── DRAWING: LEVEL SCREEN STATIC ─────────────────────────────


// ── DRAWING: LEVEL SCREEN LIVE ────────────────────────────────
void drawLevelScreenStatic() {
  tft.fillScreen(C_BG);

  // Header
  tft.fillRect(0, 0, SCR_W, 18, C_SURFACE);
  tft.drawFastHLine(0, 18, SCR_W, C_BORDER);
  tft.setTextSize(1);
  tft.setTextColor(C_WHITE, C_SURFACE);
  tft.setCursor(6, 5);
  tft.print("LAND");
  tft.setTextColor(C_AMBER, C_SURFACE);
  tft.setCursor(34, 5);
  tft.print("YACHT");
  tft.setTextColor(C_MUTED, C_SURFACE);
  tft.setCursor(110, 5);
  tft.print("LEVEL");
  tft.fillRoundRect(265, 3, 50, 12, 2, C_DIM);
  tft.setTextColor(C_MUTED, C_DIM);
  tft.setCursor(272, 5);
  tft.print("< BACK");

  // Status bar
  tft.fillRoundRect(240, 170, 60, 14, 2, C_DIM);
  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_DIM);
  tft.setCursor(248, 173);
  tft.print("REBOOT");
  tft.drawFastHLine(0, 210, SCR_W, C_BORDER);
  tft.fillRect(0, 211, SCR_W, 29, C_SURFACE);

  // Left panel divider (implied, no line)
  // Pitch tube — left 1/3, centered
  // x: 38 to 68 (30px wide), y: 40 to 190 (150px tall)
  tft.drawRect(38, 40, 30, 150, C_MUTED);
  tft.drawFastHLine(42, 115, 22, C_DIM);  // center tick

  // Roll tube — right 2/3, upper portion
  // x: 113 to 303 (190px wide), y: 55 to 105 (50px tall)
  tft.drawRect(113, 55, 190, 50, C_MUTED);
  tft.drawFastVLine(208, 59, 42, C_DIM);  // center tick
}

void drawLevelScreenLive() {
  int pd = levelDisplayVal(data.pitch);
  int rd = levelDisplayVal(data.roll);
  uint16_t pitchCol = levelColor(pd);
  uint16_t rollCol  = levelColor(rd);

  // ── PITCH TUBE (left panel) ───────────────────────────────
  // Tube: x=38, y=40, w=30, h=150
  // Interior: x=39..66, y=41..188
  // Center: x=53, y=115
  int ptx = 38; int pty = 40; int ptw = 30; int pth = 150;
  int ptcx = ptx + ptw/2;
  int ptcy = pty + pth/2;
  int pbr  = 10;  // bubble radius

  // Clear interior
  tft.fillRect(ptx+1, pty+1, ptw-2, pth-2, C_BG);
  tft.drawFastHLine(ptx+4, ptcy, ptw-8, C_DIM);  // redraw center tick

  // Bubble offset — max travel = half tube height minus bubble radius minus margin
  int pmaxOff = pth/2 - pbr - 4;
  int pOff = 0;
  if (pd > 0) {
    pOff = (int)((float)pd / 6.0f * pmaxOff);
    if (data.pitch > 0) pOff = -pOff;  // front high = bubble moves up
  }
  tft.fillCircle(ptcx, ptcy + pOff, pbr, pitchCol);

  // Degree above tube
  tft.fillRect(ptx, pty - 14, ptw + 20, 12, C_BG);
  tft.setTextSize(1);
  tft.setTextColor(pitchCol, C_BG);
  tft.setCursor(ptx, pty - 12);
  if (pd == 6)     { tft.print("MAX"); }
  else if (pd == 0){ char b[8]; snprintf(b,sizeof(b),"%.1f",fabsf(data.pitch)); tft.print(b); }
  else             { tft.print(pd); }
  tft.print("\xF7");

  // ── ROLL TUBE (right panel) ───────────────────────────────
  // Tube: x=113, y=55, w=190, h=50
  // Center: x=208, y=80
  int rtx = 113; int rty = 55; int rtw = 190; int rth = 50;
  int rtcx = rtx + rtw/2;
  int rtcy = rty + rth/2;
  int rbr  = 16;  // bubble radius

  // Clear interior
  tft.fillRect(rtx+1, rty+1, rtw-2, rth-2, C_BG);
  tft.drawFastVLine(rtcx, rty+4, rth-8, C_DIM);  // redraw center tick

  // Bubble offset
  int rmaxOff = rtw/2 - rbr - 4;
  int rOff = 0;
  if (rd > 0) {
    rOff = (int)((float)rd / 6.0f * rmaxOff);
    if (data.roll < 0) rOff = -rOff;
  }
  tft.fillCircle(rtcx + rOff, rtcy, rbr, rollCol);

  // Degree left of tube
  tft.fillRect(rtx, rty - 14, 60, 12, C_BG);
  tft.setTextSize(1);
  tft.setTextColor(rollCol, C_BG);
  tft.setCursor(rtx, rty - 12);
  if (rd == 6)     { tft.print("MAX"); }
  else if (rd == 0){ char b[8]; snprintf(b,sizeof(b),"%.1f",fabsf(data.roll)); tft.print(b); }
  else             { tft.print(rd); }
  tft.print("\xF7");

  // ── INFO TEXT (below roll tube, right panel) ──────────────
  int infoY = rty + rth + 12;
  tft.fillRect(113, infoY, 207, 50, C_BG);
  tft.setTextSize(1);
  if (pd > 0) {
    tft.setTextColor(pitchCol, C_BG);
    tft.setCursor(rtx, infoY);
    tft.print(data.pitch > 0 ? "^ RAISE FRONT" : "^ RAISE REAR");
  }
  if (rd > 0) {
    tft.setTextColor(rollCol, C_BG);
    tft.setCursor(rtx, infoY + 14);
    tft.print(data.roll > 0 ? "> RAISE RIGHT" : "< RAISE LEFT");
  }

  // ── STATUS BAR ───────────────────────────────────────────
  tft.fillRect(1, 212, SCR_W-2, 27, C_SURFACE);
  int worst = max(pd, rd);
  if (worst == 0) {
    tft.setTextSize(2);
    tft.setTextColor(C_GREEN, C_SURFACE);
    int lw = tft.textWidth("VEHICLE LEVEL");
    tft.setCursor((SCR_W-lw)/2, 218);
    tft.print("VEHICLE LEVEL");
  } else if (worst <= 3) {
    tft.setTextSize(2);
    tft.setTextColor(C_AMBER, C_SURFACE);
    int lw = tft.textWidth("ALMOST LEVEL");
    tft.setCursor((SCR_W-lw)/2, 218);
    tft.print("ALMOST LEVEL");
  } else {
    tft.setTextSize(1);
    tft.setTextColor(C_RED, C_SURFACE);
    int lw = tft.textWidth("ADJUST LEVELING BLOCKS");
    tft.setCursor((SCR_W-lw)/2, 222);
    tft.print("ADJUST LEVELING BLOCKS");
  }
}

// ── DRAWING: FULL SCREEN ─────────────────────────────────────
void drawMainScreen() {
  tft.startWrite();
  //tft.fillScreen(C_BG);
  drawStatusBar();
  drawAlertBar();
  drawDieselTile();
  drawFreshTile();
  drawGrayTile();
  drawTempTile();
  drawBattTile();
  drawSystemTile();
  drawModeBar();
  tft.endWrite();
}

// ── TOUCH HANDLING ───────────────────────────────────────────
void handleTouch() {
  if (!touch.touched()) return;

  TS_Point p = touch.getPoint();
  int sx = map(p.x, TOUCH_X_MIN, TOUCH_X_MAX, 0, SCR_W);
  int sy = map(p.y, TOUCH_Y_MIN, TOUCH_Y_MAX, 0, SCR_H);
  sx = constrain(sx, 0, SCR_W - 1);
  sy = constrain(sy, 0, SCR_H - 1);

  lastTouchMs = millis();
  if (blLevel == 0) forceRedraw = true;
  if (blLevel < 255) setBacklight(255);

if (currentScreen == SCREEN_LEVEL) {
    if (sy < 18 && sx > 260) {
      currentScreen = SCREEN_MAIN;
      forceRedraw = true;
      tft.fillScreen(C_BG);
      drawMainScreen();
    }
    // Reboot gyro button
    if (sx >= 240 && sx <= 300 && sy >= 170 && sy <= 184) {
      if (mqtt.connected()) {
        mqtt.publish("landyacht/gyro/command", "{\"cmd\":\"reboot\"}");
        Serial.println("TOUCH >> gyro reboot sent");
      }
    }
    return;
  }

  if (sx > 288 && sy < H_STATUS) {
    setBacklight(0);
    Serial.println("TOUCH >> sleep button");
    return;
  }

  if (sy >= Y_TILES && sy < Y_BOT_ROW) {
    if (sx < W_DIESEL)                Serial.println("TOUCH >> DIESEL tile");
    else if (sx < W_DIESEL + W_FRESH) Serial.println("TOUCH >> FRESH tile");
    else                               Serial.println("TOUCH >> GRAY tile");
  } else if (sy >= Y_BOT_ROW && sy < Y_MODEBAR) {
    if (sx < W_TEMP)               Serial.println("TOUCH >> TEMP tile");
    else if (sx < W_TEMP + W_BATT) Serial.println("TOUCH >> BATTERY tile");
    else                            Serial.println("TOUCH >> SYSTEM tile");
  } else if (sy >= Y_MODEBAR) {
    int btn = sx / (SCR_W / 4);
    if (btn == 0) {
      currentScreen = SCREEN_LEVEL;
      lastTouchMs = millis();
      drawLevelScreenStatic();
      drawLevelScreenLive();
    } else {
      const char* names[] = { "LEVEL", "LIGHTING", "ACCESS", "MORE" };
      if (btn < 4) Serial.printf("TOUCH >> mode: %s\n", names[btn]);
    }
  }
}

// ── SERIAL TEST MODE ─────────────────────────────────────────
#if TEST_MODE
void handleSerial() {
  if (!Serial.available()) return;
  Serial.println("GOT INPUT");
  String line = Serial.readStringUntil('\n');
  line.trim();

  int colon = line.indexOf(':');
  if (colon < 0) return;

  String key = line.substring(0, colon);
  int val    = line.substring(colon + 1).toInt();

  if      (key == "fuel")     { data.fuelPct = val;    data.lastSeen_fuel  = millis(); }
  else if (key == "fresh")    { data.freshPct = val;   data.lastSeen_water = millis(); }
  else if (key == "gray")     { data.grayPct = val;    data.lastSeen_water = millis(); }
  else if (key == "batt")     { data.battPct = val; }
  else if (key == "tempin")   { data.tempInF = val;    data.lastSeen_temp  = millis(); }
  else if (key == "tempout")  { data.tempOutF = val;   data.lastSeen_temp  = millis(); }
  else if (key == "tempbatt") { data.tempBattF = val; }
  else if (key == "fill")     { data.fuelFilling = (val == 1); }

  Serial.printf("SET %s = %d\n", key.c_str(), val);
}
#endif

// ── SETUP ────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial.println("LandYacht CYD Dashboard — boot");

//  ledcAttach(PIN_BL, 5000, 8);
  setBacklight(255);

  pinMode(PIN_LED_R, OUTPUT); digitalWrite(PIN_LED_R, HIGH);
  pinMode(PIN_LED_G, OUTPUT); digitalWrite(PIN_LED_G, HIGH);
  pinMode(PIN_LED_B, OUTPUT); digitalWrite(PIN_LED_B, HIGH);

  tft.init();
  tft.setRotation(1);
  tft.invertDisplay(true);
  tft.fillScreen(C_BG);

  // Splash
  tft.setTextSize(2);
  tft.setTextColor(C_AMBER, C_BG);
  tft.setCursor(80, 100);
  tft.print("LAND");
  tft.setTextColor(C_WHITE, C_BG);
  tft.print("YACHT");
  tft.setTextSize(1);
  tft.setTextColor(C_MUTED, C_BG);
  tft.setCursor(110, 124);
  tft.print("connecting...");

  touchSPI.begin(25, 39, 32, 33);
  touch.begin(touchSPI);
  touch.setRotation(1);
  pinMode(PIN_BL, OUTPUT);

  connectWiFi();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  connectMQTT();

  lastTouchMs = millis();
  tft.fillScreen(C_BG);
  drawMainScreen();

  Serial.println("Ready. Test commands: fuel:45  fresh:72  gray:88  batt:60  tempin:72  tempout:55");
}

// ── LOOP ─────────────────────────────────────────────────────
void loop() {
  uint32_t now = millis();

  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqtt.connected()) connectMQTT();
  mqtt.loop();

static uint32_t lastDraw = 0;
  static uint32_t lastSystemDraw = 0;

//  if (blLevel > 0 && (forceRedraw || now - lastDraw >= 250)) {
  if (currentScreen == SCREEN_LEVEL) {
    if (now - lastDraw >= 500) {
      lastDraw = now;
      drawLevelScreenLive();
    }
  } else if (forceRedraw || now - lastDraw >= 250) {
    forceRedraw = false;
    lastDraw = now;
    tft.startWrite();

  if (now - lastStatusDraw >= 1000UL) {
        lastStatusDraw = now;
        drawStatusBar();
        drawAlertBar();
      }

    if (data.fuelPct != lastFuelPct || data.fuelFilling != lastFilling) {
      lastFuelPct = data.fuelPct;
      lastFilling = data.fuelFilling;
      drawDieselTile();
    }

    if (data.freshPct != lastFreshPct) {
      lastFreshPct = data.freshPct;
      drawFreshTile();
    }

    if (data.grayPct != lastGrayPct) {
      lastGrayPct = data.grayPct;
      drawGrayTile();
    }

    if (data.battPct != lastBattPct) {
      lastBattPct = data.battPct;
      drawBattTile();
    }

    if (data.tempInF != lastTempIn || data.tempOutF != lastTempOut || data.tempBattF != lastTempBatt) {
      lastTempIn   = data.tempInF;
      lastTempOut  = data.tempOutF;
      lastTempBatt = data.tempBattF;
      drawTempTile();
    }

    if (now - lastSystemDraw >= 30000UL) {
      lastSystemDraw = now;
      drawSystemTile();
      drawModeBar();
    }

    tft.endWrite();
  }

  handleTouch();
  tickBacklight(now);

  #if TEST_MODE
    handleSerial();
  #endif
}
