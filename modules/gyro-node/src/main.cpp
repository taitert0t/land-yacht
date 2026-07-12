// ============================================================
//  LandYacht — Gyro Node
//  Hardware : XIAO ESP32-C3 + MPU6050 (I2C)
//  Version  : 0.3.2 — leveling offset (set_zero) + duty cycle
//
//  0.3.0 adds (config-design.md §5 — the gyro is the KEEPER of
//  its zero offset):
//   - set_zero / clear_zero: capture the current smoothed pitch/
//     roll as the zero plane, stored in NVS ("gyro"), survives
//     reboot. Published pitch/roll are CORRECTED (raw - offset);
//     "zeroed" flags a stored offset. Sensor math UNCHANGED —
//     the offset is applied at publish time only.
//   - Duty cycle: boots IDLE (no gyro/level publishes, MPU in
//     sleep via enableSleep). {"cmd":"active"} starts the 500ms
//     cadence with a 5-min lease (CYD re-leases every 60s while
//     the LEVEL screen is open); lease expiry or {"cmd":"idle"}
//     reverts. LandYachtNet heartbeat runs in BOTH states.
// ============================================================

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <math.h>
#include <LandYachtNet.h>

#define PUBLISH_MS       500UL
#define LEVEL_THRESHOLD  2.5f            // degrees — tune on the bed
#define ACTIVE_LEASE_MS  (5UL * 60UL * 1000UL)   // auto-revert to IDLE
#define SMOOTH_SAMPLES   8               // set_zero capture burst

// XIAO ESP32-C3: SDA = D7 (GPIO20), SCL = D10 (GPIO10).
// Non-standard pins, chosen for wiring convenience (see hardware notes).
static const int PIN_SDA = 20;
static const int PIN_SCL = 10;

Adafruit_MPU6050 mpu;
LandYachtNet net("gyro", "0.3.2");
Preferences prefs;                       // NVS namespace "gyro"

uint32_t lastPublishMs = 0;
uint32_t lastMpuTry    = 0;
bool     mpuOk         = false;

// ---- duty cycle ----
enum GyroState { GS_IDLE, GS_ACTIVE };
static GyroState state = GS_IDLE;        // boot default: IDLE, no publishes
static uint32_t  leaseUntil = 0;
static bool      publishNow = false;     // one immediate publish on ACTIVE

// ---- zero offset (KEEPER: lives here, not on the CYD) ----
static float zeroPitch = 0.0f;
static float zeroRoll  = 0.0f;
static bool  zeroed    = false;

static void mpuSleep(bool sleep) {
  if (mpuOk) mpu.enableSleep(sleep);     // clean lib support — used directly
}

// Sensor math UNCHANGED from v0.1/0.2 — do not touch (see header).
static void computeAngles(float& pitch, float& roll) {
  sensors_event_t accel, gyro, temp;
  mpu.getEvent(&accel, &gyro, &temp);

  pitch = -atan2(accel.acceleration.x,
                 sqrt(accel.acceleration.y * accel.acceleration.y +
                      accel.acceleration.z * accel.acceleration.z))
          * 180.0f / M_PI;

  roll = -atan2(accel.acceleration.y, accel.acceleration.z)
         * 180.0f / M_PI;
  if (roll > 90)  roll -= 180.0f;
  if (roll < -90) roll += 180.0f;
  roll = -roll;
}

// Smoothed capture for set_zero: short averaging burst; wakes the MPU
// if IDLE and restores sleep after. ~120ms block in the MQTT callback
// is acceptable (human-paced command).
static bool smoothedAngles(float& pitch, float& roll) {
  if (!mpuOk) return false;
  bool wasSleeping = (state == GS_IDLE);
  if (wasSleeping) { mpuSleep(false); delay(50); }   // MPU wake time
  float ps = 0, rs = 0;
  for (int i = 0; i < SMOOTH_SAMPLES; i++) {
    float p, r;
    computeAngles(p, r);
    ps += p; rs += r;
    delay(10);
  }
  if (wasSleeping) mpuSleep(true);
  pitch = ps / SMOOTH_SAMPLES;
  roll  = rs / SMOOTH_SAMPLES;
  return true;
}

static void publishLevel() {
  if (!mpuOk || !net.mqttConnected()) return;
  float pitch, roll;
  computeAngles(pitch, roll);
  pitch -= zeroPitch;                    // correction at publish time only
  roll  -= zeroRoll;

  StaticJsonDocument<160> doc;
  doc["pitch"]  = round(pitch * 10) / 10.0;
  doc["roll"]   = round(roll  * 10) / 10.0;
  doc["level"]  = (fabsf(pitch) <= LEVEL_THRESHOLD &&
                   fabsf(roll)  <= LEVEL_THRESHOLD);
  doc["zeroed"] = zeroed;                // additive field (0.3.0)
  char buf[160];
  serializeJson(doc, buf);
  net.mqtt().publish("landyacht/gyro/level", buf);
  Serial.printf("MQTT >> pitch=%.1f roll=%.1f zeroed=%d\n", pitch, roll, zeroed);
}

// 0.3.1: state announce on landyacht/gyro/state — published on every MQTT
// (re)connect and state/zero change. Root cause of the "active does
// nothing" report was a command sent during the post-reboot resubscribe
// window (QoS-0, no retain => silently lost); this makes readiness and
// state remotely observable so a lost command is distinguishable.
static void announceState() {
  if (!net.mqttConnected()) return;
  char buf[96];
  snprintf(buf, sizeof(buf), "{\"state\":\"%s\",\"zeroed\":%s}",
           state == GS_ACTIVE ? "active" : "idle", zeroed ? "true" : "false");
  net.mqtt().publish("landyacht/gyro/state", buf);
}

static void enterActive() {
  leaseUntil = millis() + ACTIVE_LEASE_MS;   // (re-)lease
  if (state == GS_ACTIVE) return;
  state = GS_ACTIVE;
  mpuSleep(false);
  delay(50);                             // MPU wake before first reading
  publishNow = true;                     // CYD shows data fast
  Serial.println("state >> ACTIVE (5-min lease)");
  announceState();
}

static void enterIdle(const char* why) {
  if (state == GS_IDLE) return;
  state = GS_IDLE;
  mpuSleep(true);
  Serial.printf("state >> IDLE (%s)\n", why);
  announceState();
}

static void saveZero() {
  prefs.putFloat("zp", zeroPitch);
  prefs.putFloat("zr", zeroRoll);
}

void onMqtt(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, "landyacht/gyro/command") != 0) return;
  StaticJsonDocument<96> doc;
  deserializeJson(doc, payload, length);
  const char* cmd = doc["cmd"] | "";

  if (strcmp(cmd, "reboot") == 0) {
    Serial.println("MQTT >> reboot");
    delay(100);
    ESP.restart();
  } else if (strcmp(cmd, "active") == 0) {
    enterActive();
  } else if (strcmp(cmd, "idle") == 0) {
    enterIdle("commanded");
  } else if (strcmp(cmd, "set_zero") == 0) {
    // 0.3.2 axis-split: "lr" = roll only, "fb" = pitch only,
    // "both"/ABSENT = both (backward compatible with CYD 1.2.0).
    const char* axis = doc["axis"] | "both";
    bool doPitch = (strcmp(axis, "fb") == 0) || (strcmp(axis, "both") == 0);
    bool doRoll  = (strcmp(axis, "lr") == 0) || (strcmp(axis, "both") == 0);
    float p, r;
    if ((doPitch || doRoll) && smoothedAngles(p, r)) {   // fresh 8-sample capture
      if (doPitch) zeroPitch = p;
      if (doRoll)  zeroRoll  = r;
      zeroed = (zeroPitch != 0.0f || zeroRoll != 0.0f);
      saveZero();
      Serial.printf("MQTT >> set_zero[%s]: pitch=%.2f roll=%.2f (NVS)\n",
                    axis, zeroPitch, zeroRoll);
      announceState();
    }
  } else if (strcmp(cmd, "clear_zero") == 0) {
    const char* axis = doc["axis"] | "both";
    bool doPitch = (strcmp(axis, "fb") == 0) || (strcmp(axis, "both") == 0);
    bool doRoll  = (strcmp(axis, "lr") == 0) || (strcmp(axis, "both") == 0);
    if (doPitch) zeroPitch = 0.0f;
    if (doRoll)  zeroRoll  = 0.0f;
    zeroed = (zeroPitch != 0.0f || zeroRoll != 0.0f);
    saveZero();
    Serial.printf("MQTT >> clear_zero[%s]\n", axis);
    announceState();
  }
}

void onConnect(PubSubClient& mqtt) {
  mqtt.subscribe("landyacht/gyro/command");
  announceState();   // "I'm listening now" — closes the lost-command blind spot
}

void initMpu() {
  mpuOk = mpu.begin();
  if (mpuOk) {
    mpu.setAccelerometerRange(MPU6050_RANGE_2_G);
    mpu.setFilterBandwidth(MPU6050_BAND_21_HZ);
    if (state == GS_IDLE) mpuSleep(true);   // boot default: standby until leased
    Serial.println("MPU6050 ready");
  } else {
    Serial.println("MPU6050 not found — will retry");
  }
}

void setup() {
  Serial.begin(115200);
  Serial.println("LandYacht Gyro Node — boot (fw 0.3.2)");

  prefs.begin("gyro", false);
  zeroPitch = prefs.getFloat("zp", 0.0f);
  zeroRoll  = prefs.getFloat("zr", 0.0f);
  zeroed    = (zeroPitch != 0.0f || zeroRoll != 0.0f);
  if (zeroed) Serial.printf("zero offset from NVS: pitch=%.2f roll=%.2f\n",
                            zeroPitch, zeroRoll);

  Wire.begin(PIN_SDA, PIN_SCL);
  initMpu();

  net.setCallback(onMqtt);
  net.onConnect(onConnect);
  net.begin();
}

void loop() {
  net.loop();
  uint32_t now = millis();

  // Retry the sensor in the background instead of hanging forever.
  if (!mpuOk) {
    if (now - lastMpuTry >= 2000UL) { lastMpuTry = now; initMpu(); }
    return;
  }

  if (state == GS_ACTIVE) {
    // Lease safety net: revert unless the CYD re-leased (every 60s).
    if ((int32_t)(now - leaseUntil) >= 0) {
      enterIdle("lease expired");
      return;
    }
    if (publishNow || now - lastPublishMs >= PUBLISH_MS) {
      publishNow    = false;
      lastPublishMs = now;
      publishLevel();
    }
  }
  // GS_IDLE: no gyro/level publishes; LandYachtNet heartbeat continues.
}
