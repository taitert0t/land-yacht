// ============================================================
//  LandYacht — brain config store implementation (§1)
//  Atomic write: serialize to /config.tmp, remove /config.json,
//  rename tmp over it. On boot, if /config.json is missing but
//  /config.tmp exists, promote the tmp (crash recovery).
// ============================================================
#include "config_store.h"
#include <LittleFS.h>
#include <ArduinoJson.h>

namespace cfg {

static const char* CFG_PATH = "/config.json";
static const char* TMP_PATH = "/config.tmp";
static const size_t MAX_ROSTER = 12;

// ---- RAM state (defaults = virgin unit) ----
static uint32_t    s_ver = 0;
static char        s_ssid[33]  = "";
static char        s_pass[65]  = "";
static char        s_tz[48]    = "";
static long        s_tzOffset  = 0;
static long        s_dst       = 0;
static char        s_units[2]  = "F";
static RosterEntry s_roster[MAX_ROSTER];
static size_t      s_rosterN   = 0;

bool begin() {
  // Mount WITHOUT format first: a transient mount failure must not wipe
  // /config.json (and the future history rings). Format only as a last
  // resort, loudly.
  if (!LittleFS.begin(false)) {
    Serial.println("[cfg] !!! LittleFS mount FAILED — attempting FORMAT (data loss) !!!");
    if (!LittleFS.begin(true)) {
      Serial.println("[cfg] LittleFS format-mount FAILED too — no config store");
      return false;
    }
    Serial.println("[cfg] LittleFS formatted + mounted (fresh, empty)");
  }
  // Crash recovery: a save() that died between remove and rename
  // leaves only the tmp — promote it.
  if (!LittleFS.exists(CFG_PATH) && LittleFS.exists(TMP_PATH)) {
    LittleFS.rename(TMP_PATH, CFG_PATH);
    Serial.println("[cfg] recovered /config.json from /config.tmp");
  }
  return load();
}

bool load() {
  File f = LittleFS.open(CFG_PATH, "r");
  if (!f) {
    Serial.println("[cfg] no /config.json — RAM defaults (virgin)");
    return false;
  }
  StaticJsonDocument<2048> doc;   // sized for MAX_ROSTER=12
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) {
    Serial.printf("[cfg] /config.json parse error: %s — RAM defaults\n", err.c_str());
    return false;
  }
  s_ver = doc["cfg_ver"] | 0;
  strlcpy(s_ssid, doc["wifi"]["ssid"] | "", sizeof(s_ssid));
  strlcpy(s_pass, doc["wifi"]["pass"] | "", sizeof(s_pass));
  strlcpy(s_tz,   doc["locale"]["tz"] | "", sizeof(s_tz));
  s_tzOffset = doc["locale"]["tz_offset_s"] | 0L;
  s_dst      = doc["locale"]["dst_s"] | 0L;
  strlcpy(s_units, doc["locale"]["units"] | "F", sizeof(s_units));
  s_rosterN = 0;
  for (JsonObject e : doc["roster"].as<JsonArray>()) {
    if (s_rosterN >= MAX_ROSTER) break;
    RosterEntry& r = s_roster[s_rosterN++];
    strlcpy(r.name,  e["name"]  | "", sizeof(r.name));
    strlcpy(r.label, e["label"] | "", sizeof(r.label));
    r.expected = e["expected"] | false;
  }
  Serial.printf("[cfg] loaded cfg_ver=%lu ssid='%s' roster=%u\n",
                (unsigned long)s_ver, s_ssid, (unsigned)s_rosterN);
  return true;
}

bool save() {
  StaticJsonDocument<2048> doc;   // sized for MAX_ROSTER=12
  doc["cfg_ver"] = s_ver + 1;           // bump on every successful write
  JsonObject wifi = doc.createNestedObject("wifi");
  wifi["ssid"] = s_ssid;
  wifi["pass"] = s_pass;
  JsonObject loc = doc.createNestedObject("locale");
  loc["tz"]          = s_tz;
  loc["tz_offset_s"] = s_tzOffset;
  loc["dst_s"]       = s_dst;
  loc["units"]       = s_units;
  JsonArray ros = doc.createNestedArray("roster");
  for (size_t i = 0; i < s_rosterN; i++) {
    JsonObject e = ros.createNestedObject();
    e["name"]     = s_roster[i].name;
    e["label"]    = s_roster[i].label;
    e["expected"] = s_roster[i].expected;
  }

  File f = LittleFS.open(TMP_PATH, "w");
  if (!f) { Serial.println("[cfg] save: tmp open FAILED"); return false; }
  size_t n = serializeJson(doc, f);
  f.close();
  if (n == 0) { Serial.println("[cfg] save: serialize FAILED"); return false; }

  LittleFS.remove(CFG_PATH);            // atomic swap (see crash recovery in begin())
  if (!LittleFS.rename(TMP_PATH, CFG_PATH)) {
    Serial.println("[cfg] save: rename FAILED");
    return false;
  }
  s_ver++;
  Serial.printf("[cfg] saved cfg_ver=%lu\n", (unsigned long)s_ver);
  return true;
}

uint32_t version() { return s_ver; }

const char* wifiSsid() { return s_ssid; }
const char* wifiPass() { return s_pass; }
void setWifi(const char* ssid, const char* pass) {
  strlcpy(s_ssid, ssid ? ssid : "", sizeof(s_ssid));
  strlcpy(s_pass, pass ? pass : "", sizeof(s_pass));
}

const char* tz()      { return s_tz; }
long tzOffsetSec()    { return s_tzOffset; }
long dstSec()         { return s_dst; }
const char* units()   { return s_units; }
void setLocale(const char* tz, long offset_s, long dst_s, const char* units) {
  strlcpy(s_tz, tz ? tz : "", sizeof(s_tz));
  s_tzOffset = offset_s;
  s_dst      = dst_s;
  strlcpy(s_units, units ? units : "F", sizeof(s_units));
}

size_t rosterCount() { return s_rosterN; }
const RosterEntry& rosterAt(size_t i) { return s_roster[i]; }

RosterEntry* findRoster(const char* name) {
  for (size_t i = 0; i < s_rosterN; i++)
    if (strcmp(s_roster[i].name, name) == 0) return &s_roster[i];
  return nullptr;
}

void upsertRoster(const char* name, const char* label, bool expected) {
  RosterEntry* r = findRoster(name);
  if (!r) {
    if (s_rosterN >= MAX_ROSTER) return;
    r = &s_roster[s_rosterN++];
    strlcpy(r->name, name, sizeof(r->name));
  }
  strlcpy(r->label, label ? label : "", sizeof(r->label));
  r->expected = expected;
}

}  // namespace cfg
