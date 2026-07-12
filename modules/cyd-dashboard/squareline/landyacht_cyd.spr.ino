// ============================================================
//  LandYacht — CYD Main Dashboard
//  Hardware : ESP32-2432S028 (CYD) — ILI9341 320×240, XPT2046 touch
//  Author   : LandYacht Project
//  Version  : 0.1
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
const char* WIFI_SSID = "REDACTED_see_secrets.h";
const char* WIFI_PASS = "REDACTED";
const char* MQTT_HOST = "REDACTED_see_secrets.h";
const int   MQTT_PORT = 8883;
const char* MQTT_USER = "REDACTED_see_secrets.h";
const char* MQTT_PASS = "REDACTED_see_secrets.h";

// ── CYD PIN DEFINITIONS ──────────────────────────────────────
// TFT managed by TFT_eSPI via User_Setup.h
// Touch
#define TOUCH_CS   33
#define TOUCH_IRQ  36
// CYD backlight — active LOW via GPIO 21 (or direct PWM on some boards)
#define PIN_BL     21
// CYD has onboard RGB LED
#define PIN_LED_R  4
#define PIN_LED_G  16
#define PIN_LED_B  17

// ── DISPLAY ──────────────────────────────────────────────────
TFT_eSPI tft = TFT_eSPI();
TFT_eSprite spr = TFT_eSprite(&tft);

static const int SCR_W = 320;
static const int SCR_H = 240;

// ── TOUCH ────────────────────────────────────────────────────
SPIClass touchSPI(HSPI);
XPT2046_Touchscreen touch(TOUCH_CS, TOUCH_IRQ);

// Touch calibration — adjust after running calibration routine
#define TOUCH_X_MIN  340
#define TOUCH_X_MAX  3860
#define TOUCH_Y_MIN  260
#define TOUCH_Y_MAX  3840

// ── COLORS ───────────────────────────────────────────────────
#define C_BG         0x0841   // #0d0e12
#define C_SURFACE    0x10A2   // #16181c
#define C_BORDER     0x1484   // #1e2128
#define C_MUTED      0x52CD   // #5a5f6e
#define C_DIM        0x2945   // #2a2d35
#define C_WHITE      0xFFFF
#define C_AMBER      0xF940   // #f0a500
#define C_GREEN      0x4DF3   // #4ddf99
#define C_BLUE       0x4D9F   // #4db8ff
#define C_RED        0xF8A0   // #ff4d4d
#define C_ORANGE     0xFD80   // #ffb347
#define C_STEEL      0x7DD8   // #7fb3c8 — gray water
#define C_YELLOW     0xFFE0

// ── LAYOUT CONSTANTS ─────────────────────────────────────────
// Status bar: y=0, h=18
// Alert bar:  y=18, h=14
// Tile area:  y=32, h=190
//   Top row:  y=32, h=114  (60% of 190)
//   Bot row:  y=146, h=76  (40% of 190)
// Mode bar:   y=222, h=18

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

// Top row tile widths (3 tiles, total 320)
// Diesel: 110, Fresh: 105, Gray: 105
static const int W_DIESEL = 110;
static const int W_FRESH  = 105;
static const int W_GRAY   = 105;

// Bottom row tile widths (3 tiles)
// Temp: 107, Battery: 107, System: 106
static const int W_TEMP   = 107;
static const int W_BATT   = 107;
static const int W_SYS    = 106;

// ── SENSOR DATA ──────────────────────────────────────────────
struct SensorData {
  int   fuelPct     = -1;    // -1 = no data
  bool  fuelFilling = false;
  int   freshPct    = -1;
  int   grayPct     = -1;
  int   battPct     = -1;
  float tempInF     = -999;
  float tempOutF    = -999;
  float tempBattF   = -999;
  // Node online status (last heartbeat within 90s)
  uint32_t lastSeen_fuel   = 0;
  uint32_t lastSeen_water  = 0;
  uint32_t lastSeen_gyro   = 0;
  uint32_t lastSeen_temp   = 0;
  uint32_t lastSeen_door   = 0;
  uint32_t lastSeen_power  = 0;
} data;

// ── SCREEN STATE ─────────────────────────────────────────────
enum ScreenState { SCREEN_MAIN, SCREEN_DETAIL_FUEL, SCREEN_DETAIL_WATER,
                   SCREEN_DETAIL_TEMP, SCREEN_LEVEL, SCREEN_ACCESS };
ScreenState currentScreen = SCREEN_MAIN;

// ── BACKLIGHT ────────────────────────────────────────────────
static const uint32_t DIM_MS   = 60000UL;   // 60s → dim
static const uint32_t SLEEP_MS = 120000UL;  // 120s → off
uint32_t lastTouchMs = 0;
uint8_t  blLevel     = 255;   // 0–255

void setBacklight(uint8_t level) {
  blLevel = level;
  // CYD backlight — some boards use GPIO 21 as simple on/off,
  // others support LEDC PWM. Try PWM first, fall back to digital.
ledcWrite(PIN_BL, level);
}

void wakeScreen() {
  setBacklight(255);
  lastTouchMs = millis();
}

void tickBacklight(uint32_t now) {
  uint32_t idle = now - lastTouchMs;
  if (idle >= SLEEP_MS) {
    if (blLevel != 0) setBacklight(0);
  } else if (idle >= DIM_MS) {
    if (blLevel != 50) setBacklight(50);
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
  if (pct < 0)  return C_MUTED;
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

static bool nodeOnline(uint32_t lastSeen) {
  if (lastSeen == 0) return false;
  return (millis() - lastSeen) < 90000UL;
}

// Draw a value string centered in a rect — used for "--" placeholders
static void drawCentered(TFT_eSprite& s, const char* str, int x, int y, int w,
                         uint8_t size, uint16_t color) {
  s.setTextSize(size);
  s.setTextColor(color, C_BG);
  int tw = s.textWidth(str);
  s.setCursor(x + (w - tw) / 2, y);
  s.print(str);
}

// ── DRAWING: STATUS BAR ──────────────────────────────────────
void drawStatusBar() {
  spr.fillRect(0, Y_STATUS, SCR_W, H_STATUS, C_SURFACE);
  spr.drawFastHLine(0, Y_STATUS + H_STATUS - 1, SCR_W, C_BORDER);

  // LAND in white Barlow-style (size 1 = 8px, size 2 = 16px — use size 1 bold)
  spr.setTextSize(1);
  spr.setTextColor(C_WHITE, C_SURFACE);
  spr.setCursor(6, 5);
  spr.print("LAND");

  // YACHT in amber monospace
  spr.setTextColor(C_AMBER, C_SURFACE);
  spr.setCursor(34, 5);
  spr.print("YACHT");

  // Sleep button — small icon top right
  spr.setTextColor(C_MUTED, C_SURFACE);
  spr.setCursor(290, 5);
  spr.print("[zz]");

  // Time HH:MM
  char timeBuf[6];
  time_t now = time(nullptr);
  struct tm* t = localtime(&now);
  snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d", t->tm_hour, t->tm_min);
  spr.setTextColor(C_MUTED, C_SURFACE);
  int tw = spr.textWidth(timeBuf);
  spr.setCursor(290 - tw - 6, 5);
  spr.print(timeBuf);
}

// ── DRAWING: ALERT BAR ───────────────────────────────────────
void drawAlertBar() {
  spr.fillRect(0, Y_ALERT, SCR_W, H_ALERT, C_BG);
  spr.drawFastHLine(0, Y_ALERT + H_ALERT - 1, SCR_W, C_BORDER);

  // Collect active alerts left to right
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

  if (data.tempBattF > 113)  // > 45°C
    alerts[count++] = {"~BATT TEMP", C_RED};

  spr.setTextSize(1);
  if (count == 0) {
    spr.setTextColor(C_DIM, C_BG);
    spr.setCursor(6, Y_ALERT + 3);
    spr.print("-- ALL SYSTEMS OK --");
  } else {
    int x = 4;
    for (int i = 0; i < count; i++) {
      spr.setTextColor(alerts[i].color, C_BG);
      spr.setCursor(x, Y_ALERT + 3);
      spr.print(alerts[i].label);
      x += spr.textWidth(alerts[i].label) + 8;
      if (i < count - 1) {
        spr.setTextColor(C_BORDER, C_BG);
        spr.setCursor(x - 5, Y_ALERT + 3);
        spr.print("|");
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

  spr.fillRect(tx, ty, tw, th, C_BG);
  spr.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);
  spr.drawFastHLine(tx, ty + th - 1, tw, C_BORDER);

  // Label
  spr.setTextSize(1);
  spr.setTextColor(C_MUTED, C_BG);
  spr.setCursor(tx + 4, ty + 4);
  spr.print("DIESEL");

  int pct = data.fuelPct;
  uint16_t col = colorForFuelPct(pct);

  // Arc gauge — center of arc at (tx+55, ty+95), radius 38
  int cx = tx + 55;
  int cy = ty + 98;
  int r  = 38;
  int thickness = 7;

  // Arc: 180° to 0° (left to right across top semicircle)
  // startDeg=180, sweepDeg=180
  float startRad = M_PI;      // left end (E)
  float endRad   = 0.0f;      // right end (F)

  // Draw track (dim)
  for (float a = 0; a <= M_PI; a += 0.02f) {
    float rad = M_PI - a;  // go left to right
    for (int t = 0; t < thickness; t++) {
      int rr = r - t;
      int px = cx + (int)(rr * cos(rad));
      int py = cy + (int)(rr * sin(rad)) * -1 + (int)(rr * sin(rad));
      // Use drawArc-style: arc sits above cy
      int px2 = cx + (int)(rr * cosf(rad));
      int py2 = cy - (int)(rr * sinf(a));  // above pivot
      spr.drawPixel(px2, py2, C_DIM);
    }
  }

  // Draw fill arc
  float fillSweep = (pct >= 0) ? ((float)pct / 100.0f * M_PI) : 0.0f;
  for (float a = 0; a <= fillSweep; a += 0.02f) {
    for (int t = 0; t < thickness; t++) {
      int rr = r - t;
      int px = cx + (int)(rr * cosf(M_PI - a));
      int py = cy - (int)(rr * sinf(a));
      spr.drawPixel(px, py, col);
    }
  }

  // Needle
  float needleRad = M_PI - fillSweep;  // angle from positive x-axis
  int nx = cx + (int)((r - thickness / 2) * cosf(needleRad));
  int ny = cy - (int)((r - thickness / 2) * sinf(fillSweep));
  spr.drawLine(cx, cy, nx, ny, col);
  spr.fillCircle(cx, cy, 4, C_BG);
  spr.drawCircle(cx, cy, 4, col);

  // E and F labels
  spr.setTextSize(1);
  spr.setTextColor(C_MUTED, C_BG);
  spr.setCursor(tx + 4,  ty + th - 22);
  spr.print("E");
  spr.setCursor(tx + tw - 12, ty + th - 22);
  spr.print("F");

  // Percentage number
  char buf[8];
  if (pct >= 0) snprintf(buf, sizeof(buf), "%d%%", pct);
  else strcpy(buf, "--");
  spr.setTextSize(2);
  spr.setTextColor(col, C_BG);
  int numW = spr.textWidth(buf);
  spr.setCursor(cx - numW / 2, ty + th - 18);
  spr.print(buf);

  // FILLING badge
  if (data.fuelFilling) {
    spr.fillRoundRect(tx + 4, ty + th - 14, tw - 8, 10, 2, C_GREEN);
    spr.setTextSize(1);
    spr.setTextColor(C_BG, C_GREEN);
    spr.setCursor(tx + 18, ty + th - 12);
    spr.print("FILLING");
  }
}

// ── DRAWING: FRESH WATER TILE ────────────────────────────────
void drawFreshTile() {
  int tx = W_DIESEL;
  int ty = Y_TILES;
  int tw = W_FRESH;
  int th = H_TOP_ROW;

  spr.fillRect(tx, ty, tw, th, C_BG);
  spr.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);
  spr.drawFastHLine(tx, ty + th - 1, tw, C_BORDER);

  spr.setTextSize(1);
  spr.setTextColor(C_MUTED, C_BG);
  spr.setCursor(tx + 4, ty + 4);
  spr.print("FRESH");

  int pct = data.freshPct;
  uint16_t col = colorForFreshPct(pct);

  // Percentage top right
  char buf[6];
  if (pct >= 0) {
    const char* icon = pct < 15 ? "~ " : pct < 25 ? "^ " : "";
    snprintf(buf, sizeof(buf), "%s%d%%", icon, pct);
  } else {
    strcpy(buf, "--");
  }
  spr.setTextSize(1);
  spr.setTextColor(col, C_BG);
  int bw = spr.textWidth(buf);
  spr.setCursor(tx + tw - bw - 4, ty + 4);
  spr.print(buf);

  // Water droplet — draw fill then outline
  // Droplet center x = tx+52, top y = ty+18, height ~72
  int dx = tx + 52;
  int dy = ty + 18;

  // Total fill height = 68px, bottom at dy+68
  int dropH   = 68;
  int dropBot = dy + dropH;
  int fillH   = (pct >= 0) ? (int)(dropH * pct / 100.0f) : 0;
  int fillY   = dropBot - fillH;

  // Draw fill as colored rect, will be clipped by redrawing outline bg
  // Approximate clip by drawing only within droplet shape
  // Simple approach: draw fill pixels only inside droplet bounds
  // Droplet is ~36px wide at widest (y ~ dy+44)
  if (pct > 0) {
    for (int fy = fillY; fy <= dropBot; fy++) {
      // Calculate droplet width at this y
      float t = (float)(fy - dy) / dropH;  // 0 at top, 1 at bottom
      float halfW;
      if (t < 0.6f) {
        // Upper portion — narrows to point at top
        halfW = 28.0f * sinf(t / 0.6f * M_PI * 0.7f);
      } else {
        // Lower bulge — max width ~28, rounds to bottom
        float bt = (t - 0.6f) / 0.4f;  // 0..1 in lower section
        halfW = 28.0f * sqrtf(1.0f - bt * bt);
      }
      if (halfW > 0) {
        spr.drawFastHLine((int)(dx - halfW), fy, (int)(halfW * 2), col);
      }
    }
  }

  // Droplet outline — draw over fill
  // Use a series of lines to approximate the outline in bg color
  // Top point
  for (int oy = dy; oy <= dropBot; oy++) {
    float t = (float)(oy - dy) / dropH;
    float halfW;
    if (t < 0.6f) {
      halfW = 28.0f * sinf(t / 0.6f * M_PI * 0.7f);
    } else {
      float bt = (t - 0.6f) / 0.4f;
      halfW = 28.0f * sqrtf(1.0f - bt * bt);
    }
    // Draw 2px border on each side
    for (int bpx = 0; bpx < 2; bpx++) {
      spr.drawPixel((int)(dx - halfW) - bpx, oy, C_MUTED);
      spr.drawPixel((int)(dx + halfW) + bpx, oy, C_MUTED);
    }
  }
}

// ── DRAWING: GRAY WATER TILE ─────────────────────────────────
void drawGrayTile() {
  int tx = W_DIESEL + W_FRESH;
  int ty = Y_TILES;
  int tw = W_GRAY;
  int th = H_TOP_ROW;

  spr.fillRect(tx, ty, tw, th, C_BG);
  spr.drawFastHLine(tx, ty + th - 1, tw, C_BORDER);

  spr.setTextSize(1);
  spr.setTextColor(C_MUTED, C_BG);
  spr.setCursor(tx + 4, ty + 4);
  spr.print("GRAY");

  int pct = data.grayPct;
  uint16_t col = colorForGrayPct(pct);

  // Warning icon in label area
  char buf[6];
  if (pct >= 0) {
    const char* icon = pct >= 85 ? "~ " : pct >= 75 ? "^ " : "";
    snprintf(buf, sizeof(buf), "%s%d%%", icon, pct);
  } else {
    strcpy(buf, "--");
  }
  spr.setTextSize(1);
  spr.setTextColor(col, C_BG);
  int bw = spr.textWidth(buf);
  spr.setCursor(tx + tw - bw - 4, ty + 4);
  spr.print(buf);

  // ── POO SHAPE ────────────────────────────────────────────
  // Simplified poo drawn with TFT primitives
  // Scale from mockup viewBox 0 0 114 95 → fit in ~80×85px
  // Center x = tx+52, top reference y = ty+14
  float scaleX = 72.0f / 114.0f;
  float scaleY = 80.0f / 95.0f;
  int   pooX   = tx + 52;   // center
  int   pooY   = ty + 14;   // top reference

  // Fill height logic: total poo height ~85px scaled
  int pooH   = (int)(95.0f * scaleY);  // ~80
  int pooBot = pooY + pooH;
  int fillH  = (pct >= 0) ? (int)(pooH * pct / 100.0f) : 0;
  int fillY  = pooBot - fillH;

  // Draw fill — approximate poo cross-section width at each y
  if (pct > 0) {
    for (int fy = fillY; fy <= pooBot; fy++) {
      float ry = (float)(fy - pooY) / pooH;  // 0..1 top to bottom
      float halfW = 0;

      if (ry >= 0.85f) {
        // Wide base — curved bottom
        float bt = (ry - 0.85f) / 0.15f;
        halfW = 36.0f * sqrtf(1.0f - bt * bt) + 4.0f;
      } else if (ry >= 0.55f) {
        // Mid section — wide body
        float mt = (ry - 0.55f) / 0.30f;
        halfW = 28.0f + 8.0f * sinf(mt * M_PI);
      } else if (ry >= 0.30f) {
        // Upper body
        halfW = 20.0f + 8.0f * (ry - 0.30f) / 0.25f;
      } else if (ry >= 0.08f) {
        // Narrow waist / swirl
        halfW = 12.0f + 8.0f * sinf((ry - 0.08f) / 0.22f * M_PI);
      } else {
        // Tip — small
        halfW = 6.0f * sinf(ry / 0.08f * M_PI * 0.5f);
      }

      if (halfW > 0) {
        spr.drawFastHLine((int)(pooX - halfW), fy, (int)(halfW * 2), col);
      }
    }
  }

  // Poo outline
  for (int oy = pooY; oy <= pooBot; oy++) {
    float ry = (float)(oy - pooY) / pooH;
    float halfW = 0;
    if (ry >= 0.85f) {
      float bt = (ry - 0.85f) / 0.15f;
      halfW = 36.0f * sqrtf(1.0f - bt * bt) + 4.0f;
    } else if (ry >= 0.55f) {
      float mt = (ry - 0.55f) / 0.30f;
      halfW = 28.0f + 8.0f * sinf(mt * M_PI);
    } else if (ry >= 0.30f) {
      halfW = 20.0f + 8.0f * (ry - 0.30f) / 0.25f;
    } else if (ry >= 0.08f) {
      halfW = 12.0f + 8.0f * sinf((ry - 0.08f) / 0.22f * M_PI);
    } else {
      halfW = 6.0f * sinf(ry / 0.08f * M_PI * 0.5f);
    }
    if (halfW > 0) {
      spr.drawPixel((int)(pooX - halfW), oy, C_MUTED);
      spr.drawPixel((int)(pooX + halfW), oy, C_MUTED);
    }
  }

  // Face — drawn in upper 40% of poo
  int faceY = pooY + (int)(pooH * 0.62f);  // eye level
  int eyeL  = pooX - 10;
  int eyeR  = pooX + 10;

  if (pct < 0 || pct < 75) {
    // HAPPY — dot eyes + smile
    spr.fillCircle(eyeL, faceY, 2, C_SURFACE);
    spr.fillCircle(eyeR, faceY, 2, C_SURFACE);
    // Smile arc — 5 points
    for (int i = -4; i <= 4; i++) {
      int sx = pooX + i * 2;
      int sy = faceY + 8 + (int)(4.0f * (1.0f - (float)(i*i) / 16.0f));
      spr.drawPixel(sx, sy, C_SURFACE);
      spr.drawPixel(sx, sy + 1, C_SURFACE);
    }
  } else if (pct < 85) {
    // SURPRISED — X eyes + O mouth
    spr.drawLine(eyeL - 3, faceY - 3, eyeL + 3, faceY + 3, C_SURFACE);
    spr.drawLine(eyeL + 3, faceY - 3, eyeL - 3, faceY + 3, C_SURFACE);
    spr.drawLine(eyeR - 3, faceY - 3, eyeR + 3, faceY + 3, C_SURFACE);
    spr.drawLine(eyeR + 3, faceY - 3, eyeR - 3, faceY + 3, C_SURFACE);
    spr.drawCircle(pooX, faceY + 10, 4, C_SURFACE);
  } else {
    // ANGRY — furrowed brows + frown
    spr.drawLine(eyeL - 4, faceY - 5, eyeL + 3, faceY - 2, C_SURFACE);
    spr.drawLine(eyeR - 3, faceY - 2, eyeR + 4, faceY - 5, C_SURFACE);
    spr.fillCircle(eyeL, faceY, 2, C_SURFACE);
    spr.fillCircle(eyeR, faceY, 2, C_SURFACE);
    // Frown
    for (int i = -4; i <= 4; i++) {
      int sx = pooX + i * 2;
      int sy = faceY + 12 - (int)(4.0f * (1.0f - (float)(i*i) / 16.0f));
      spr.drawPixel(sx, sy, C_SURFACE);
      spr.drawPixel(sx, sy + 1, C_SURFACE);
    }
  }
}

// ── DRAWING: TEMP TILE ───────────────────────────────────────
void drawTempTile() {
  int tx = 0;
  int ty = Y_BOT_ROW;
  int tw = W_TEMP;
  int th = H_BOT_ROW;

  spr.fillRect(tx, ty, tw, th, C_BG);
  spr.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);

  spr.setTextSize(1);
  spr.setTextColor(C_MUTED, C_BG);
  spr.setCursor(tx + 4, ty + 4);
  spr.print("TEMP");

  // Three rows: Inside, Outside, Battery
  struct TempRow { const char* label; float val; uint16_t col; };
  TempRow rows[2] = {
    { "INSIDE",  data.tempInF,  C_BLUE   },
    { "OUTSIDE", data.tempOutF, C_GREEN  },
  };

  // Color overrides for extremes
  if (data.tempInF  > 85)  rows[0].col = C_RED;
  if (data.tempInF  < 60)  rows[0].col = 0x8C1F; // lavender
  if (data.tempOutF < 32)  rows[1].col = 0x8C1F;
  if (data.tempOutF > 95)  rows[1].col = C_RED;

  int rowH = (th - 18) / 2;
  for (int i = 0; i < 2; i++) {
    int ry = ty + 16 + i * (rowH + 2);
    spr.fillRoundRect(tx + 3, ry, tw - 6, rowH, 2, C_SURFACE);
    spr.setTextSize(1);
    spr.setTextColor(C_MUTED, C_SURFACE);
    spr.setCursor(tx + 7, ry + 3);
    spr.print(rows[i].label);

    char vbuf[8];
    if (rows[i].val > -999) snprintf(vbuf, sizeof(vbuf), "%.0f°F", rows[i].val);
    else strcpy(vbuf, "--");

    spr.setTextSize(1);
    spr.setTextColor(rows[i].col, C_SURFACE);
    int vw = spr.textWidth(vbuf);
    spr.setCursor(tx + tw - vw - 7, ry + 3);
    spr.print(vbuf);
  }
}

// ── DRAWING: BATTERY TILE ────────────────────────────────────
void drawBattTile() {
  int tx = W_TEMP;
  int ty = Y_BOT_ROW;
  int tw = W_BATT;
  int th = H_BOT_ROW;

  spr.fillRect(tx, ty, tw, th, C_BG);
  spr.drawFastVLine(tx + tw - 1, ty, th, C_BORDER);

  spr.setTextSize(1);
  spr.setTextColor(C_MUTED, C_BG);
  spr.setCursor(tx + 4, ty + 4);
  spr.print("BATTERY");

  int pct = data.battPct;
  uint16_t col = colorForBattPct(pct);

  // Battery icon — centered
  int bx = tx + 8;
  int by = ty + 22;
  int bw2 = tw - 16;
  int bh  = 22;

  // Outer shell
  spr.drawRoundRect(bx, by, bw2, bh, 3, C_DIM);
  // Terminal nub
  spr.fillRoundRect(bx + bw2, by + bh / 2 - 4, 5, 8, 1, C_DIM);

  // Fill
  if (pct >= 0) {
    int fillW = (int)((bw2 - 4) * pct / 100.0f);
    if (fillW > 0)
      spr.fillRoundRect(bx + 2, by + 2, fillW, bh - 4, 2, col);
  }

  // Percentage overlay
  char buf[6];
  if (pct >= 0) snprintf(buf, sizeof(buf), "%d%%", pct);
  else strcpy(buf, "--");
  spr.setTextSize(1);
  spr.setTextColor(pct > 30 ? C_BG : col, pct >= 0 ? col : C_BG);
  int numW = spr.textWidth(buf);
  spr.setCursor(bx + (bw2 - numW) / 2, by + (bh - 8) / 2);
  spr.print(buf);

  // Voltage estimate
  if (pct >= 0) {
    float v = 20.0f + (pct / 100.0f) * 9.6f;
    char vbuf[8];
    snprintf(vbuf, sizeof(vbuf), "%.1fV", v);
    spr.setTextSize(1);
    spr.setTextColor(C_MUTED, C_BG);
    int vw = spr.textWidth(vbuf);
    spr.setCursor(tx + (tw - vw) / 2, ty + th - 12);
    spr.print(vbuf);
  }
}

// ── DRAWING: SYSTEM TILE ─────────────────────────────────────
void drawSystemTile() {
  int tx = W_TEMP + W_BATT;
  int ty = Y_BOT_ROW;
  int tw = W_SYS;
  int th = H_BOT_ROW;

  spr.fillRect(tx, ty, tw, th, C_BG);

  spr.setTextSize(1);
  spr.setTextColor(C_MUTED, C_BG);
  spr.setCursor(tx + 4, ty + 4);
  spr.print("SYSTEM");

  // 4 rows × 2 columns of node status dots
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
  spr.setTextSize(1);

  for (int i = 0; i < 8; i++) {
    int col2 = i % 2;
    int row2 = i / 2;
    int cx2 = tx + 3 + col2 * cellW;
    int cy2 = ty + 16 + row2 * cellH;

    spr.fillRoundRect(cx2, cy2, cellW - 2, cellH - 2, 2, C_SURFACE);

    // Dot
    uint16_t dotCol = nodes[i].online ? C_GREEN : C_RED;
    spr.fillCircle(cx2 + 5, cy2 + cellH / 2 - 1, 3, dotCol);

    // Label
    spr.setTextColor(C_MUTED, C_SURFACE);
    spr.setCursor(cx2 + 11, cy2 + (cellH - 8) / 2);
    spr.print(nodes[i].name);
  }
}

// ── DRAWING: MODE BAR ────────────────────────────────────────
void drawModeBar() {
  spr.fillRect(0, Y_MODEBAR, SCR_W, H_MODEBAR, C_SURFACE);
  spr.drawFastHLine(0, Y_MODEBAR, SCR_W, C_BORDER);

  const char* labels[] = { "LEVEL", "LIGHTING", "ACCESS", "+ MORE" };
  int btnW = SCR_W / 4;
  for (int i = 0; i < 4; i++) {
    int bx = i * btnW;
    if (i < 3) spr.drawFastVLine(bx + btnW - 1, Y_MODEBAR, H_MODEBAR, C_BORDER);
    spr.setTextSize(1);
    spr.setTextColor(i < 3 ? C_MUTED : C_DIM, C_SURFACE);
    int lw = spr.textWidth(labels[i]);
    spr.setCursor(bx + (btnW - lw) / 2, Y_MODEBAR + 5);
    spr.print(labels[i]);
  }
}

// ── DRAWING: FULL SCREEN ─────────────────────────────────────
void drawMainScreen() {
  spr.fillSprite(C_BG);
  drawStatusBar();
  drawAlertBar();
  drawDieselTile();
  drawFreshTile();
  drawGrayTile();
  drawTempTile();
  drawBattTile();
  drawSystemTile();
  drawModeBar();
  spr.pushSprite(0, 0);
}

// ── TOUCH HANDLING ───────────────────────────────────────────
void handleTouch() {
  if (!touch.tirqTouched() || !touch.touched()) return;

  TS_Point p = touch.getPoint();
  // Map raw touch to screen coordinates
  int sx = map(p.x, TOUCH_X_MIN, TOUCH_X_MAX, 0, SCR_W);
  int sy = map(p.y, TOUCH_Y_MIN, TOUCH_Y_MAX, 0, SCR_H);
  sx = constrain(sx, 0, SCR_W - 1);
  sy = constrain(sy, 0, SCR_H - 1);

  wakeScreen();

  // Sleep button — top right "[zz]"
  if (sx > 288 && sy < H_STATUS) {
    setBacklight(0);
    Serial.println("TOUCH >> sleep button");
    return;
  }

  // Tile tap identification (for future detail screens)
  if (sy >= Y_TILES && sy < Y_BOT_ROW) {
    // Top row
    if (sx < W_DIESEL)                Serial.println("TOUCH >> DIESEL tile");
    else if (sx < W_DIESEL + W_FRESH) Serial.println("TOUCH >> FRESH tile");
    else                               Serial.println("TOUCH >> GRAY tile");
  } else if (sy >= Y_BOT_ROW && sy < Y_MODEBAR) {
    // Bottom row
    if (sx < W_TEMP)                  Serial.println("TOUCH >> TEMP tile");
    else if (sx < W_TEMP + W_BATT)    Serial.println("TOUCH >> BATTERY tile");
    else                               Serial.println("TOUCH >> SYSTEM tile");
  } else if (sy >= Y_MODEBAR) {
    // Mode bar
    int btn = sx / (SCR_W / 4);
    const char* names[] = { "LEVEL", "LIGHTING", "ACCESS", "MORE" };
    if (btn < 4) Serial.printf("TOUCH >> mode: %s\n", names[btn]);
  }
}

// ── SERIAL TEST MODE ─────────────────────────────────────────
#if TEST_MODE
void handleSerial() {
  if (!Serial.available()) return;
  String line = Serial.readStringUntil('\n');
  line.trim();

  // Format: key:value  e.g. fuel:45  fresh:72  gray:88  batt:60
  //         tempin:72  tempout:55  tempbatt:95
  int colon = line.indexOf(':');
  if (colon < 0) return;

  String key = line.substring(0, colon);
  int val    = line.substring(colon + 1).toInt();

  if      (key == "fuel")     { data.fuelPct = val; data.lastSeen_fuel = millis(); }
  else if (key == "fresh")    { data.freshPct = val; data.lastSeen_water = millis(); }
  else if (key == "gray")     { data.grayPct = val; data.lastSeen_water = millis(); }
  else if (key == "batt")     { data.battPct = val; }
  else if (key == "tempin")   { data.tempInF = val; data.lastSeen_temp = millis(); }
  else if (key == "tempout")  { data.tempOutF = val; data.lastSeen_temp = millis(); }
  else if (key == "tempbatt") { data.tempBattF = val; }
  else if (key == "fill")     { data.fuelFilling = (val == 1); }

  Serial.printf("SET %s = %d\n", key.c_str(), val);
}
#endif

// ── SETUP ────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  Serial.println("LandYacht CYD Dashboard — boot");

  spr.createSprite(SCR_W, SCR_H);
  spr.setColorDepth(16);
  Serial.printf("Sprite created: %d  Heap: %d\n", spr.created(), ESP.getFreeHeap());

  // Backlight PWM
  ledcAttach(PIN_BL, 5000, 8);
  setBacklight(255);

  // RGB LED off (active LOW on CYD)
  pinMode(PIN_LED_R, OUTPUT); digitalWrite(PIN_LED_R, HIGH);
  pinMode(PIN_LED_G, OUTPUT); digitalWrite(PIN_LED_G, HIGH);
  pinMode(PIN_LED_B, OUTPUT); digitalWrite(PIN_LED_B, HIGH);

  // TFT
  tft.init();
  tft.setRotation(1);   // landscape
  tft.invertDisplay(true);
  tft.fillScreen(C_BG);

  // Touch
  touchSPI.begin(25, 39, 32, 33);  // SCLK, MISO, MOSI, CS
  touch.begin(touchSPI);
  touch.setRotation(1);
  tft.invertDisplay(true);

  // Splash
  tft.setTextSize(2);
  tft.setTextColor(C_AMBER);
  tft.setCursor(80, 100);
  tft.print("LAND");
  tft.setTextColor(C_WHITE);
  tft.print("YACHT");
  tft.setTextSize(1);
  tft.setTextColor(C_MUTED);
  tft.setCursor(110, 124);
  tft.print("connecting...");
  delay(500);

  // WiFi + MQTT
  connectWiFi();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqttMessage);
  connectMQTT();

  lastTouchMs = millis();
  tft.fillScreen(C_BG);   // clear splash before first draw
  drawMainScreen();

  Serial.println("Ready. Test commands: fuel:45  fresh:72  gray:88  batt:60  tempin:72  tempout:55");
}

// ── LOOP ─────────────────────────────────────────────────────
void loop() {
  uint32_t now = millis();

  // Network
  if (WiFi.status() != WL_CONNECTED) connectWiFi();
  if (!mqtt.connected()) connectMQTT();
  mqtt.loop();

  // Touch
  // Touch — only poll every 50ms to prevent phantom repeats
  static uint32_t lastTouchPoll = 0;
  if (now - lastTouchPoll >= 50) {
    lastTouchPoll = now;
    handleTouch();
  }

  // Backlight timer
  tickBacklight(now);

  // Redraw every 250ms when screen is on
  static uint32_t lastDraw = 0;
  if (blLevel > 0 && now - lastDraw >= 250) {
    lastDraw = now;
    drawMainScreen();
  }

  #if TEST_MODE
    handleSerial();
  #endif
}
