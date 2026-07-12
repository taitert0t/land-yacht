// ============================================================
//  LandYacht — brain config store (brain-config-impl.md §1)
//  LittleFS + a single JSON file (/config.json). cfg_ver bumps
//  on every successful save(); it stamps every distribution
//  payload so mixed-firmware nodes reject stale replays.
//
//  ⚑ Secret-on-flash: the upstream WiFi password is user-set at
//  runtime and lives in /config.json in PLAINTEXT (accepted for
//  beta — brain's own soldered flash, physical access only).
//  Compile-time secrets (LY_AP_PASS, LY_OTA_PASS) stay in
//  gitignored secrets.h and are NEVER stored here.
// ============================================================
#pragma once
#include <Arduino.h>

namespace cfg {

struct RosterEntry {
  char name[16];
  char label[24];
  bool expected;
};

bool     begin();     // LittleFS.begin(true) + crash-recovery + load or seed defaults
bool     load();      // parse /config.json into RAM struct; false => defaults in RAM
bool     save();      // atomic: /config.tmp then rename over /config.json; bumps cfg_ver
uint32_t version();   // cfg_ver

const char* wifiSsid();   // "" if unset
const char* wifiPass();
void setWifi(const char* ssid, const char* pass);   // RAM only; caller then save()

const char* tz();         // POSIX TZ string, "" if unset
long tzOffsetSec();
long dstSec();
const char* units();      // "F" or "C"
void setLocale(const char* tz, long offset_s, long dst_s, const char* units);

size_t rosterCount();
const RosterEntry& rosterAt(size_t i);
void upsertRoster(const char* name, const char* label, bool expected);  // RAM only
RosterEntry* findRoster(const char* name);          // nullptr if absent

}  // namespace cfg
