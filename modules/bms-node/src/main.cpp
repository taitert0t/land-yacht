// ============================================================
//  LandYacht — BMS Node  v0.1.0
//  Hardware : XIAO ESP32-C3 (BLE)
//  Target   : JK_B2A8S20P, hw V11A / sw V11.55, 8S LiFePO4
//
//  Reads the JK BMS over BLE (NimBLE) and republishes battery
//  data to MQTT via the shared LandYachtNet connection manager.
//
//  Decode path is HARDCODED to JK02_32S (hw 11.x per the JK
//  compatibility table). On every BLE connect we still send a
//  0x97 device-info request first; if the reported hardware
//  version doesn't start with "11" the decode table is wrong for
//  the connected unit, so we set proto_ok:false in the summary
//  and SUPPRESS all numeric publishing (plus a loud Serial warn).
//
//  BLE runs on its own FreeRTOS task (bleTask) so a slow/blocking
//  NimBLE connect() call never stalls the Arduino loop() task —
//  LandYachtNet keeps servicing WiFi/MQTT the whole time, and
//  vice versa. The two tasks share state through g_state/g_info
//  guarded by g_stateMutex, plus a couple of single-writer
//  volatile flags for connection/pause status.
// ============================================================

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <ArduinoJson.h>
#include <LandYachtNet.h>
#include "secrets.h"   // LY_BMS_BLE_ADDR / LY_BMS_NAME_PREFIX

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

// ---------- BLE protocol constants (see jk-bms-research.md) ----------
static const char*   BLE_SERVICE_UUID = "ffe0";
static const char*   BLE_CHAR_UUID    = "ffe1";
// Candidate RSSI floor (dBm). The JK BMS has a WEAK transmitter (very short
// range in the field), so this must be permissive — even inches away it can be
// ~-70/-75. connect-and-probe rejects any non-JK device we reach, so a low
// floor just means we try a few more neighbours before locking the real BMS.
static const int     LY_BMS_MIN_RSSI  = -90;
static const size_t  FRAME_LEN        = 300;
static const uint8_t CMD_CELL_INFO    = 0x96;
static const uint8_t CMD_DEVICE_INFO  = 0x97;

// JK02_32S byte offsets. offset_16 = 16 applies to the cell-voltage-count
// dependent block (enabled mask / resistances); offset = offset_16*2 = 32
// applies to everything from byte 112 onward. Verified against the actual
// syssi/esphome-jk-bms decode_jk02_cell_info_() source (every field in that
// range — including the 32S-exclusive ones — uses "+offset" uniformly; the
// research doc's shorthand table was ambiguous on this point, so this was
// cross-checked directly against the cited upstream .cpp before use).
static const int OFF_ENABLED_MASK = 54 + 16;   // 70, 4 bytes
static const int OFF_MOSFET_T     = 112 + 32;  // 144, int16 x0.1C
static const int OFF_TOTAL_V      = 118 + 32;  // 150, uint32 x0.001V
static const int OFF_CURRENT      = 126 + 32;  // 158, int32 x0.001A
static const int OFF_T1           = 130 + 32;  // 162, int16 x0.1C
static const int OFF_T2           = 132 + 32;  // 164, int16 x0.1C
static const int OFF_ERRORS       = 134 + 32;  // 166, uint32 (32S errors bitmask)
static const int OFF_BAL_A        = 138 + 32;  // 170, int16 x0.001A
static const int OFF_BAL_ACTION   = 140 + 32;  // 172, uint8 0/1/2
static const int OFF_SOC          = 141 + 32;  // 173, uint8
static const int OFF_REMAIN_AH    = 142 + 32;  // 174, uint32 x0.001Ah
static const int OFF_FULL_AH      = 146 + 32;  // 178, uint32 x0.001Ah
static const int OFF_CYCLES       = 150 + 32;  // 182, uint32
static const int OFF_SOH          = 158 + 32;  // 190, uint8
static const int OFF_CHG_EN       = 166 + 32;  // 198, bool
static const int OFF_DIS_EN       = 167 + 32;  // 199, bool

// Device-info frame (register 0x97) offsets, common to all variants.
static const int OFF_INFO_VENDOR = 6;    // 16 bytes
static const int OFF_INFO_HW     = 22;   // 8 bytes
static const int OFF_INFO_SW     = 30;   // 8 bytes

static const int MAX_CELLS = 8;  // owner's pack is 8S; extras (if any) are dropped

// Bit table from research.md §8 (applies to both 16/32-bit forms; 32S uses
// the full 32 bits). nullptr = reserved/unused bit.
static const char* ALARM_NAMES[32] = {
  "wire_res", "mosfet_ot", "cell_count_mismatch", nullptr,
  "full", "pack_ov", "chg_oc", "chg_short",
  "chg_ot", "chg_ut", "coproc_err", "cell_uv",
  "pack_uv", "dis_oc", "dis_short", "dis_ot",
  "chg_mosfet_err", "dis_mosfet_err", "gps_disconnected", "pw_change_needed",
  "dis_on_fail", "batt_ot", "temp_sensor_err", "pl_module_err",
  "scp_release_fail", "dis_ocp2", "dis_ocp3", "dis_ut",
  "gps_lock", nullptr, nullptr, nullptr
};
static const int MAX_ALARMS_PUBLISHED = 8;  // bounds the summary JSON to fit 512B

// ---------- shared state (bleTask writes, loop() reads) ----------
struct CellInfo {
  uint16_t mv[MAX_CELLS] = {0};
  uint8_t  cellCount     = 0;
  uint16_t deltaMv       = 0;
  uint8_t  minIdx        = 0;
  uint8_t  maxIdx        = 0;

  float    soc      = 0;
  float    packV    = 0;
  float    ampsA    = 0;
  float    wattsW   = 0;
  float    t1       = 0;
  float    t2       = 0;
  float    tmos     = 0;
  float    remainAh = 0;
  float    fullAh   = 0;
  uint32_t cycles   = 0;
  uint8_t  soh      = 0;
  bool     chgEn    = false;
  bool     disEn    = false;
  bool     balancing = false;
  float    balanceA  = 0;
  uint32_t errorsBitmask = 0;

  uint32_t lastValidMs = 0;
};

struct DeviceInfo {
  char vendor[17] = {0};
  char hw[9]      = {0};
  char sw[9]      = {0};
  bool valid      = false;
  bool protoOk    = true;   // false once device-info reports a non-11.x hw version
};

static SemaphoreHandle_t g_stateMutex;
static CellInfo    g_state;
static bool         g_haveState = false;
static DeviceInfo  g_info;
static bool         g_infoDirty = false;  // set under mutex on device-info decode, cleared under mutex after publish

static volatile bool     g_bleConnected      = false;
static volatile uint32_t g_lastNotifyMs      = 0;
static volatile uint32_t g_blePauseUntil     = 0;   // 0 = not paused
static volatile uint32_t g_badFrames         = 0;   // CRC-valid frames rejected by the range sanity gates

LandYachtNet net("bms", "0.2.0");

// ---------- little-endian frame readers ----------
static inline uint16_t rd16(const uint8_t* d, int o) {
  return (uint16_t)d[o] | ((uint16_t)d[o + 1] << 8);
}
static inline uint32_t rd32(const uint8_t* d, int o) {
  return (uint32_t)rd16(d, o) | ((uint32_t)rd16(d, o + 2) << 16);
}

// ---------- decode ----------
// Fills `out` from a CRC-checked 0x02 frame. No Serial/blocking calls here —
// callers may hold no lock, but keep it pure anyway. Returns the total
// enabled-cell count from the bitmask (callers warn if != 8).
static uint8_t decodeCellInfo(const uint8_t* d, CellInfo& out) {
  uint32_t mask = rd32(d, OFF_ENABLED_MASK);
  uint8_t n = 0;
  uint16_t minMv = 0xFFFF, maxMv = 0;
  int8_t minIdx = 0, maxIdx = 0;
  for (int i = 0; i < 32 && n < MAX_CELLS; i++) {
    if (mask & (1UL << i)) {
      uint16_t mv = rd16(d, 6 + i * 2);
      out.mv[n] = mv;
      // min/max are 0-based positions in the PUBLISHED mv array (the
      // enabled-cell list), not absolute BMS cell-slot numbers.
      if (mv < minMv) { minMv = mv; minIdx = n; }
      if (mv > maxMv) { maxMv = mv; maxIdx = n; }
      n++;
    }
  }
  out.cellCount = n;
  out.minIdx = (uint8_t)minIdx;
  out.maxIdx = (uint8_t)maxIdx;
  out.deltaMv = (n > 0) ? (uint16_t)(maxMv - minMv) : 0;

  out.tmos   = (float)(int16_t) rd16(d, OFF_MOSFET_T) * 0.1f;
  out.packV  = (float) rd32(d, OFF_TOTAL_V) * 0.001f;
  out.ampsA  = (float)(int32_t) rd32(d, OFF_CURRENT) * 0.001f;
  out.wattsW = out.packV * out.ampsA;   // compute V*I — don't trust the raw power field
  out.t1     = (float)(int16_t) rd16(d, OFF_T1) * 0.1f;
  out.t2     = (float)(int16_t) rd16(d, OFF_T2) * 0.1f;
  out.errorsBitmask = rd32(d, OFF_ERRORS);
  out.balanceA  = (float)(int16_t) rd16(d, OFF_BAL_A) * 0.001f;
  out.balancing = d[OFF_BAL_ACTION] != 0x00;
  out.soc       = d[OFF_SOC];
  out.remainAh  = (float) rd32(d, OFF_REMAIN_AH) * 0.001f;
  out.fullAh    = (float) rd32(d, OFF_FULL_AH) * 0.001f;
  out.cycles    = rd32(d, OFF_CYCLES);
  out.soh       = d[OFF_SOH];
  out.chgEn     = d[OFF_CHG_EN] != 0;
  out.disEn     = d[OFF_DIS_EN] != 0;

  return (uint8_t)__builtin_popcountl(mask);
}

// Range sanity gates: a CRC-valid frame can still be garbage (or decoded
// with the wrong protocol table). Reject anything physically implausible
// instead of publishing it.
static bool cellInfoSane(const CellInfo& s) {
  if (s.packV < 0.0f || s.packV > 120.0f) return false;
  if (s.ampsA < -600.0f || s.ampsA > 600.0f) return false;
  if (s.soc < 0.0f || s.soc > 100.0f) return false;
  if (s.t1 < -60.0f || s.t1 > 200.0f) return false;
  if (s.t2 < -60.0f || s.t2 > 200.0f) return false;
  if (s.tmos < -60.0f || s.tmos > 200.0f) return false;
  return true;
}

// Pure decode — no Serial here (called both in and out of lock contexts).
static void decodeDeviceInfo(const uint8_t* d, DeviceInfo& info) {
  memcpy(info.vendor, d + OFF_INFO_VENDOR, 16); info.vendor[16] = 0;
  memcpy(info.hw,     d + OFF_INFO_HW,     8);  info.hw[8]      = 0;
  memcpy(info.sw,     d + OFF_INFO_SW,     8);  info.sw[8]      = 0;
  info.valid   = true;
  info.protoOk = (strncmp(info.hw, "11", 2) == 0);
}

static uint8_t frameChecksum(const uint8_t* d) {
  uint32_t sum = 0;
  for (int i = 0; i < 299; i++) sum += d[i];
  return (uint8_t)(sum & 0xFF);
}

static void processFrame(const uint8_t* d) {
  if (frameChecksum(d) != d[299]) {
    Serial.println("[bms] frame checksum mismatch, dropping");
    return;
  }

  // Decode into locals OUTSIDE the mutex; hold the lock only for the copy.
  uint8_t type = d[4];
  if (type == 0x02) {
    CellInfo tmp;
    uint8_t enabledTotal = decodeCellInfo(d, tmp);
    if (!cellInfoSane(tmp)) {
      g_badFrames = g_badFrames + 1;
      Serial.printf("[bms] frame failed range sanity (V=%.2f A=%.2f soc=%.0f t1=%.1f t2=%.1f tmos=%.1f), dropped (bad_frames=%lu)\n",
                    tmp.packV, tmp.ampsA, tmp.soc, tmp.t1, tmp.t2, tmp.tmos,
                    (unsigned long)g_badFrames);
      return;
    }
    tmp.lastValidMs = millis();
    if (xSemaphoreTake(g_stateMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
      g_state = tmp;
      g_haveState = true;
      xSemaphoreGive(g_stateMutex);
    }
    if (enabledTotal != 8) {
      Serial.printf("[bms] WARNING: enabled-cell bitmask reports %u cells, expected 8 (8S pack)\n",
                    enabledTotal);
    }
  } else if (type == 0x03) {
    DeviceInfo tmp;
    decodeDeviceInfo(d, tmp);
    if (xSemaphoreTake(g_stateMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
      g_info = tmp;
      g_infoDirty = true;   // fresh data — loop() republishes /info
      xSemaphoreGive(g_stateMutex);
    }
    if (!tmp.protoOk) {
      Serial.printf("[bms] !!!! WARNING: BMS hardware version '%s' does not start with '11' — "
                    "this firmware hardcodes the JK02_32S decode table (hw 11.x). Numeric "
                    "publishing is SUPPRESSED (proto_ok:false). !!!!\n", tmp.hw);
    } else {
      Serial.printf("[bms] device info: vendor=%s hw=%s sw=%s\n", tmp.vendor, tmp.hw, tmp.sw);
    }
  }
}

// ---------- BLE notification reassembly ----------
static uint8_t s_frameBuf[FRAME_LEN];
static size_t  s_frameLen = 0;
static bool    s_frameActive = false;

// Set true the instant a valid JK frame header arrives — used to CONFIRM a
// freshly-connected peer really is the JK BMS (vs. the BYD heater, which also
// exposes ffe0/ffe1 but never answers the JK protocol).
static volatile bool g_gotJkFrame = false;

static void notifyCB(NimBLERemoteCharacteristic* /*chr*/, uint8_t* pData, size_t length, bool /*isNotify*/) {
  g_lastNotifyMs = millis();
  if (length >= 4 && pData[0] == 0x55 && pData[1] == 0xAA && pData[2] == 0xEB && pData[3] == 0x90) {
    g_gotJkFrame = true;
    s_frameLen = 0;
    s_frameActive = true;
  }
  if (!s_frameActive) return;

  size_t room = FRAME_LEN - s_frameLen;
  size_t take = length < room ? length : room;
  memcpy(s_frameBuf + s_frameLen, pData, take);
  s_frameLen += take;

  if (s_frameLen >= FRAME_LEN) {
    s_frameActive = false;
    processFrame(s_frameBuf);
  }
}

static void sendCommand(NimBLERemoteCharacteristic* chr, uint8_t address) {
  uint8_t frame[20] = {0};
  frame[0] = 0xAA; frame[1] = 0x55; frame[2] = 0x90; frame[3] = 0xEB;
  frame[4] = address; frame[5] = 0x00;   // length=0, value=0 (read request)
  uint32_t sum = 0;
  for (int i = 0; i < 19; i++) sum += frame[i];
  frame[19] = (uint8_t)(sum & 0xFF);
  chr->writeValue(frame, sizeof(frame), false);  // no-response write, per spec
}

// ---------- BLE scan/connect state (bleTask only, except g_found*) ----------
static volatile bool  g_found = false;
static NimBLEAddress  g_foundAddr;

// --- probe blacklist: peers we connected to that turned out NOT to be the JK
// BMS (the BYD heater, phones, etc.). Keeps the acquisition loop from
// re-grabbing the same decoy every scan. The heater's address is stable so it
// sticks; the BMS's own rotating addresses never land here (only failures do).
static NimBLEAddress g_blacklist[16];
static int           g_blacklistN = 0;
static bool isBlacklisted(const NimBLEAddress& a) {
  for (int i = 0; i < g_blacklistN; i++) if (g_blacklist[i] == a) return true;
  return false;
}
static void addBlacklist(const NimBLEAddress& a) {
  if (isBlacklisted(a)) return;
  if (g_blacklistN < 16) { g_blacklist[g_blacklistN++] = a; return; }
  for (int i = 1; i < 16; i++) g_blacklist[i - 1] = g_blacklist[i];  // ring, drop oldest
  g_blacklist[15] = a;
}

// Candidate = something worth CONNECTING to and probing for the JK protocol.
// The JK BMS advertises no "JK" name, no ffe0 in its beacon, and a rotating
// address (its neighbour, a BYD heater, is the one that DOES advertise ffe0) —
// so it can't be fingerprinted from the advertisement. Instead, treat any
// strong, not-yet-ruled-out peer as a candidate and let the post-connect
// JK-frame probe confirm or reject it.
static bool isCandidate(const NimBLEAdvertisedDevice* dev) {
  if (strlen(LY_BMS_BLE_ADDR) > 0) {
    return strcasecmp(dev->getAddress().toString().c_str(), LY_BMS_BLE_ADDR) == 0;
  }
  if (isBlacklisted(dev->getAddress())) return false;
  return dev->getRSSI() > LY_BMS_MIN_RSSI;
}

// BLE acquisition diagnostics, surfaced over MQTT because this board's USB
// serial is silent in steady state. Written by the BLE task, read by loop().
static volatile int g_bestRssi = -127;       // strongest RSSI seen this scan
static char         g_bestSeen[48] = "none"; // "<addr> <rssi> <name>" of it
static char         g_dbgAct[24]   = "boot"; // what the BLE task is doing

class ScanCB : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* dev) override {
    if (g_found) return;
    int r = dev->getRSSI();
    if (r > g_bestRssi) {              // diag: track the strongest device seen
      g_bestRssi = r;
      snprintf(g_bestSeen, sizeof(g_bestSeen), "%s %d %.14s",
               dev->getAddress().toString().c_str(), r,
               dev->haveName() ? dev->getName().c_str() : "-");
    }
    if (isCandidate(dev)) {
      g_foundAddr = dev->getAddress();
      g_found = true;
      NimBLEDevice::getScan()->stop();
    }
  }
};

class ClientCB : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient* /*pClient*/, int reason) override {
    Serial.printf("[bms] BLE disconnected, reason=%d\n", reason);
    g_bleConnected = false;
  }
};

static ScanCB   g_scanCB;
static ClientCB g_clientCB;

// ---------- BLE task ----------
static void bleTaskFn(void* /*pv*/) {
  NimBLEDevice::init("landyacht-bms-client");

  NimBLEScan* pScan = NimBLEDevice::getScan();
  pScan->setScanCallbacks(&g_scanCB);
  pScan->setActiveScan(true);
  pScan->setInterval(100);
  pScan->setWindow(100);

  for (;;) {
    // --- paused: stay disconnected, free the BLE slot for the phone app ---
    if (g_blePauseUntil != 0) {
      if ((int32_t)(millis() - g_blePauseUntil) < 0) {
        if (g_bleConnected) {
          NimBLEClient* pClient = NimBLEDevice::getClientByPeerAddress(g_foundAddr);
          if (pClient) pClient->disconnect();
          g_bleConnected = false;
        }
        vTaskDelay(pdMS_TO_TICKS(500));
        continue;
      } else {
        Serial.println("[bms] ble_pause window elapsed, resuming");
        g_blePauseUntil = 0;
      }
    }

    if (!g_bleConnected) {
      g_found = false;
      g_bestRssi = -127;
      snprintf(g_dbgAct, sizeof(g_dbgAct), "scanning");
      pScan->start(5000, false);
      uint32_t waitStart = millis();
      while (!g_found && (millis() - waitStart) < 5500 && g_blePauseUntil == 0) {
        vTaskDelay(pdMS_TO_TICKS(100));
      }
      pScan->stop();
      if (g_blePauseUntil != 0) continue;   // pause requested mid-scan

      if (!g_found) {
        snprintf(g_dbgAct, sizeof(g_dbgAct), "no-cand best=%d", g_bestRssi);
        vTaskDelay(pdMS_TO_TICKS(4500));    // ~10s total scan/retry cadence
        continue;
      }

      snprintf(g_dbgAct, sizeof(g_dbgAct), "probing");
      Serial.printf("[bms] probing candidate %s ...\n", g_foundAddr.toString().c_str());
      NimBLEClient* pClient = NimBLEDevice::getClientByPeerAddress(g_foundAddr);
      if (!pClient) pClient = NimBLEDevice::createClient(g_foundAddr);
      pClient->setClientCallbacks(&g_clientCB, false);
      pClient->setConnectTimeout(5000);

      if (!pClient->connect(g_foundAddr)) {
        Serial.println("[bms] connect failed — blacklisting candidate");
        addBlacklist(g_foundAddr);
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }

      NimBLERemoteService* svc = pClient->getService(BLE_SERVICE_UUID);
      NimBLERemoteCharacteristic* chr = svc ? svc->getCharacteristic(BLE_CHAR_UUID) : nullptr;
      if (!chr || !chr->canNotify() || !chr->subscribe(true, notifyCB)) {
        Serial.println("[bms] no ffe0/ffe1 notify here — not the BMS, blacklisting");
        pClient->disconnect();
        addBlacklist(g_foundAddr);
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }

      // Probe: ONLY the real JK BMS answers with a 0x55AAEB90 frame. The BYD
      // heater exposes ffe0/ffe1 and subscribes fine, but never sends a JK
      // frame — so it fails here and gets blacklisted, and the loop moves on.
      g_gotJkFrame = false;
      vTaskDelay(pdMS_TO_TICKS(300));
      sendCommand(chr, CMD_DEVICE_INFO);
      vTaskDelay(pdMS_TO_TICKS(300));
      sendCommand(chr, CMD_CELL_INFO);
      uint32_t probeStart = millis();
      while (!g_gotJkFrame && (millis() - probeStart) < 7000) {
        vTaskDelay(pdMS_TO_TICKS(100));
      }
      if (!g_gotJkFrame) {
        snprintf(g_dbgAct, sizeof(g_dbgAct), "reject-nojk");
        Serial.printf("[bms] %s exposes ffe0 but sent no JK frame (BYD heater?) — blacklisting\n",
                      g_foundAddr.toString().c_str());
        pClient->disconnect();
        addBlacklist(g_foundAddr);
        vTaskDelay(pdMS_TO_TICKS(1000));
        continue;
      }

      g_bleConnected  = true;
      g_lastNotifyMs  = millis();
      snprintf(g_dbgAct, sizeof(g_dbgAct), "LOCKED");
      Serial.printf("[bms] CONFIRMED JK BMS at %s — locked on\n", g_foundAddr.toString().c_str());
    } else {
      // connected: watchdog on notification liveness
      if (millis() - g_lastNotifyMs > 20000) {
        Serial.println("[bms] notification timeout, forcing reconnect");
        NimBLEClient* pClient = NimBLEDevice::getClientByPeerAddress(g_foundAddr);
        if (pClient) pClient->disconnect();
        g_bleConnected = false;
      }
      vTaskDelay(pdMS_TO_TICKS(500));
    }
  }
}

// ---------- MQTT ----------
static void onMqttMessage(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, "landyacht/battery/command") != 0) return;
  // Trim trailing CR/LF/whitespace/NUL — lots of tooling appends a newline.
  while (length > 0) {
    byte c = payload[length - 1];
    if (c == '\r' || c == '\n' || c == ' ' || c == '\t' || c == '\0') length--;
    else break;
  }
  if (length == 9 && memcmp(payload, "ble_pause", 9) == 0) {
    g_blePauseUntil = millis() + 300000UL;   // 5 minutes
    Serial.println("[bms] MQTT >> ble_pause (5 min)");
  } else if (length == 10 && memcmp(payload, "ble_resume", 10) == 0) {
    g_blePauseUntil = 0;
    Serial.println("[bms] MQTT >> ble_resume");
  }
}

static void onMqttConnect(PubSubClient& mqtt) {
  mqtt.subscribe("landyacht/battery/command");
}

static uint32_t g_lastSummaryMs = 0;
static uint32_t g_lastCellsMs = 0;
static int32_t  g_lastPublishedDeltaMv = -1000;

// protoOk=false (device-info hw version isn't 11.x) means the JK02_32S
// decode table is likely wrong for this unit: suppress ALL numeric fields
// so we never publish plausible-but-shifted garbage. The skeleton
// (proto_ok / ble / stale / bad_frames) keeps flowing so the dashboard can
// show a protocol-error state instead of a dead tile.
static void publishSummary(const CellInfo& s, bool haveState, bool bleUp,
                           bool stale, bool protoOk, uint32_t badFrames) {
  StaticJsonDocument<512> doc;
  doc["proto_ok"] = protoOk;
  if (protoOk) {
    doc["soc"]       = haveState ? (int) s.soc : 0;
    doc["volts"]     = haveState ? roundf(s.packV * 100) / 100.0f : 0;
    doc["amps"]      = haveState ? roundf(s.ampsA * 100) / 100.0f : 0;
    doc["watts"]     = haveState ? roundf(s.wattsW * 10) / 10.0f : 0;
    doc["temp_t1"]   = haveState ? s.t1 : 0;
    doc["temp_t2"]   = haveState ? s.t2 : 0;
    doc["temp_mos"]  = haveState ? s.tmos : 0;
    doc["remain_ah"] = haveState ? s.remainAh : 0;
    doc["full_ah"]   = haveState ? s.fullAh : 0;
    doc["cycles"]    = haveState ? s.cycles : 0;
    doc["soh"]       = haveState ? s.soh : 0;
    doc["chg_en"]    = haveState ? s.chgEn : false;
    doc["dis_en"]    = haveState ? s.disEn : false;
    doc["balancing"] = haveState ? s.balancing : false;

    JsonArray arr = doc.createNestedArray("alarms");
    if (haveState) {
      int count = 0;
      for (int b = 0; b < 32 && count < MAX_ALARMS_PUBLISHED; b++) {
        if ((s.errorsBitmask & (1UL << b)) && ALARM_NAMES[b]) {
          arr.add(ALARM_NAMES[b]);
          count++;
        }
      }
    }
  }
  doc["ble"]        = bleUp ? "up" : "down";
  doc["stale"]      = stale;
  doc["bad_frames"] = badFrames;

  char buf[512];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  net.mqtt().publish("landyacht/battery/bms", (const uint8_t*)buf, n, false);
}

static void publishCells(const CellInfo& s) {
  StaticJsonDocument<256> doc;
  JsonArray mv = doc.createNestedArray("mv");
  for (int i = 0; i < s.cellCount; i++) mv.add(s.mv[i]);
  doc["delta_mv"] = s.deltaMv;
  doc["min"] = s.minIdx;
  doc["max"] = s.maxIdx;

  char buf[256];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  net.mqtt().publish("landyacht/battery/bms/cells", (const uint8_t*)buf, n, false);
}

static void publishInfo(const DeviceInfo& info) {
  StaticJsonDocument<192> doc;
  doc["vendor"] = info.vendor;
  doc["hw"] = info.hw;
  doc["sw"] = info.sw;

  char buf[192];
  size_t n = serializeJson(doc, buf, sizeof(buf));
  net.mqtt().publish("landyacht/battery/bms/info", (const uint8_t*)buf, n, true);  // retained
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("LandYacht BMS Node — boot");

  g_stateMutex = xSemaphoreCreateMutex();

  xTaskCreate(bleTaskFn, "bleTask", 8192, nullptr, 1, nullptr);

  net.setCallback(onMqttMessage);
  net.onConnect(onMqttConnect);
  net.begin();
}

void loop() {
  net.loop();
  uint32_t now = millis();

  CellInfo   state;
  bool       haveState;
  DeviceInfo info;
  bool       infoDirty;
  if (xSemaphoreTake(g_stateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    state = g_state;
    haveState = g_haveState;
    info = g_info;
    infoDirty = g_infoDirty;
    xSemaphoreGive(g_stateMutex);
  } else {
    return;  // couldn't get the lock this cycle, try again next loop()
  }

  bool paused  = (g_blePauseUntil != 0);
  bool bleUp   = g_bleConnected && !paused;
  bool stale   = !bleUp || !haveState || (now - state.lastValidMs > 30000UL);
  // Unknown-until-proven: treat proto as OK until a device-info frame says
  // otherwise (info.protoOk defaults true, set false on hw-prefix mismatch).
  bool protoOk = info.protoOk;

  if (!net.mqttConnected()) return;

  if (now - g_lastSummaryMs >= 5000UL) {
    g_lastSummaryMs = now;
    publishSummary(state, haveState, bleUp, stale, protoOk, g_badFrames);
    char dbg[128];
    int dn = snprintf(dbg, sizeof(dbg), "{\"act\":\"%s\",\"best\":\"%s\",\"bl\":%d}",
                      g_dbgAct, g_bestSeen, g_blacklistN);
    net.mqtt().publish("landyacht/battery/bms/debug", (const uint8_t*)dbg, dn, false);
  }

  if (haveState && protoOk) {
    int32_t deltaDiff = (int32_t) state.deltaMv - g_lastPublishedDeltaMv;
    if (deltaDiff < 0) deltaDiff = -deltaDiff;
    if ((now - g_lastCellsMs >= 30000UL) || deltaDiff > 5) {
      g_lastCellsMs = now;
      g_lastPublishedDeltaMv = state.deltaMv;
      publishCells(state);
    }
  }

  if (info.valid && infoDirty) {
    publishInfo(info);
    if (xSemaphoreTake(g_stateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      g_infoDirty = false;
      xSemaphoreGive(g_stateMutex);
    }
  }
}
