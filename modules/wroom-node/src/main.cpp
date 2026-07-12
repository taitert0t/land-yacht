// ============================================================
//  LandYacht — WROOM Node (fleet hub/brain — BENCH phase)
//  Hardware : ESP32-S3-WROOM-1 devkit (8MB flash + 8MB PSRAM, native USB)
//  Version  : 0.4.2 — data-logging build (logging-design.md)
//             (0.4.1: portal roster rows rebuilt via DOM — static
//              name text + property-set values; attribute-only
//              values didn't render in the phone's captive WebView)
//
//  fw 0.3.0 added: LittleFS config store (/config.json), captive-
//  portal setup interview, config distribution + roster discovery.
//  fw 0.4.0 adds the logging engine: 9 series (temps, tanks, fuel,
//  batt soc/volts/amps — gyro deliberately not logged), tiered
//  PSRAM rings (48h/1min, 7d/10min, 30d/hourly) with hourly
//  batched LittleFS flush, boot_epoch time anchor with read-time
//  NTP correction, and the CYD history query protocol (chunked
//  replies on landyacht/history/reply/<req>). All ADDITIVE; the
//  fleet rides this broker LIVE; mode-0 cutover is a later step.
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <PicoMQTT.h>
#include <LandYachtNet.h>   // also pulls in secrets.h (LY_AP_SSID/LY_AP_PASS)
#include "config_store.h"
#include "config_dist.h"
#include "setup_portal.h"
#include "history_store.h"
#include "history_ingest.h"
#include "history_query.h"

static const char* FW_VERSION    = "0.4.2";
static const int   MAX_CLIENTS   = 8;   // fleet is ~3-6 nodes (same as hub-node)
static const int   SETUP_CHANNEL = 1;   // AP channel when no STA dictates one
static const uint32_t CONNECT_TIMEOUT_MS = 5UL * 60UL * 1000UL;   // §2 fallback

LandYachtNet net("wroom", "0.4.2");
PicoMQTT::Server broker;            // local van broker, port 1883

// ---- state machine (§2) ----
enum State { ST_CONNECTING, ST_RUNNING, ST_SETUP };
static State    state = ST_CONNECTING;
static uint32_t connectStart = 0;
static int      apChannel = 0;      // 0 = AP not up; else its current channel
static uint32_t lastLocalHb = 0;

// ------------------------------------------------------------------
// Creds resolution order (§0): store -> compile-time bench -> SETUP.
// Rule 2 is the implicit migration: bench mode 2/3 has WIFI_SSID
// (the home SSID) != LY_AP_SSID, so a virgin 0.3.0 boot behaves exactly
// like 0.2.1. Only a production-virgin unit (mode 0, WIFI_SSID ==
// LY_AP_SSID) auto-raises the portal.
// ------------------------------------------------------------------
static bool resolveUpstream() {
  if (cfg::wifiSsid()[0]) {
    net.setStaCredentials(cfg::wifiSsid(), cfg::wifiPass());
    Serial.printf("[brain] upstream: stored creds ('%s')\n", cfg::wifiSsid());
    return true;
  }
  if (strcmp(WIFI_SSID, LY_AP_SSID) != 0) {
    // Compile-time bench fallback. Call the setter with the SAME values the
    // defines would supply: behaviorally identical creds, but it also clears
    // _staSuspended — without this, a setup -> setup_exit cycle on the bench
    // leaves suspension latched (masked while connected, fatal on the next
    // sustained STA drop).
    net.setStaCredentials(WIFI_SSID, WIFI_PASS);
    Serial.printf("[brain] upstream: compile-time bench creds ('%s')\n", WIFI_SSID);
    return true;
  }
  Serial.println("[brain] upstream: NONE — entering SETUP");
  return false;
}

// ------------------------------------------------------------------
// Channel-aware van AP (§2 RUNNING channel-hop; replaces the old
// apStarted latch). While STA is associated the AP must sit on the
// STA's channel; re-softAP on change (clients briefly drop+rejoin).
// With no STA (SETUP virgin) the AP sits on SETUP_CHANNEL — but only
// if it isn't already up (orchestrator amendment).
// ------------------------------------------------------------------
static void serviceVanAp() {
  int wantCh;
  if (WiFi.status() == WL_CONNECTED) {
    wantCh = WiFi.channel();
  } else if (state == ST_SETUP && apChannel == 0) {
    wantCh = SETUP_CHANNEL;               // no STA, AP not yet up
  } else {
    return;                               // nothing to (re)establish yet
  }
  if (apChannel == wantCh) return;

  WiFi.mode(WIFI_AP_STA);                 // never AP-only: STA must survive
  bool apOk = WiFi.softAP(LY_AP_SSID, LY_AP_PASS, wantCh, 0, MAX_CLIENTS);
  Serial.printf("[brain] AP '%s' %s (ch %d%s), IP %s\n", LY_AP_SSID,
                apOk ? "up" : "FAILED", wantCh,
                apChannel ? " — channel hop" : "",
                WiFi.softAPIP().toString().c_str());
  apChannel = apOk ? wantCh : 0;          // on failure, retry next loop
}

// ------------------------------------------------------------------
// State transitions. AMENDMENT (overrides §2 ambiguity): SETUP always
// runs WIFI_AP_STA and NEVER calls WiFi.disconnect() — an established
// bench STA survives {"cmd":"setup"} untouched (the fleet reaches the
// broker through it). setStaCredentials("","") only stops NEW
// WiFi.begin attempts.
// ------------------------------------------------------------------
static bool setupAutoRecover = false;   // true only for the CONNECTING 5-min fallback

static void enterSetup(bool suspendSta) {
  state = ST_SETUP;
  // Fallback entry (no suspend) keeps STA retrying and may auto-exit to
  // RUNNING if the network recovers; a deliberate {"cmd":"setup"} (or a
  // virgin boot) must NOT auto-exit mid-interview.
  setupAutoRecover = !suspendSta;
  WiFi.mode(WIFI_AP_STA);
  if (suspendSta) net.setStaCredentials("", "");   // no new begins; STA link untouched
  serviceVanAp();                                  // AP up on ch 1 only if not already up
  portal::begin();
}

static void enterConnecting() {
  state = ST_CONNECTING;
  connectStart = millis();
  // Portal (if up) keeps serving the "phone will drop" page until the
  // channel hop; it is stopped on RUNNING.
}

static void enterRunning() {
  state = ST_RUNNING;
  portal::stop();
  // NTP (§4): LandYachtNet does no SNTP of its own — start it here, once.
  // hist::loop() watches time() and re-anchors at read time when it lands.
  static bool ntpStarted = false;
  if (!ntpStarted) {
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");   // store UTC, render local
    ntpStarted = true;
  }
  Serial.println("[brain] RUNNING — STA up, broker live");
}

// ------------------------------------------------------------------
// Command dispatch (extends the fw 0.2.x reboot handler, §2 re-entry):
//   {"cmd":"reboot"}      — existing
//   {"cmd":"setup"}       — RUNNING -> SETUP, portal up, creds NOT wiped
//   {"cmd":"setup_exit"}  — leave SETUP without saving, resume prior creds
// ONE implementation, TWO delivery paths: the broker-side PicoMQTT
// subscription (authoritative — the brain's own PubSubClient cannot
// connect to its own IP, no lwIP self-loopback, so the client path is
// expected-dead whenever MQTT_HOST is self: mode 3 and mode 0) and the
// legacy client-path onMqtt (kept for mode-2 / external-broker use).
// Idempotent: setup while SETUP and setup_exit while RUNNING are
// no-ops, so a theoretical double delivery is harmless.
// ------------------------------------------------------------------
void handleCommand(const char* payload, unsigned int length) {
  StaticJsonDocument<96> doc;
  deserializeJson(doc, payload, length);
  const char* cmd = doc["cmd"] | "";
  if (strcmp(cmd, "reboot") == 0) {
    Serial.println("MQTT >> reboot");
    hist::flushNow();   // forced FULL flush: a commanded reboot must not
                        // lose the buffered hour (synchronous is fine here)
    delay(100);
    ESP.restart();
  } else if (strcmp(cmd, "setup") == 0) {
    Serial.println("MQTT >> setup (portal up, creds kept, STA untouched)");
    if (state != ST_SETUP) enterSetup(true);
  } else if (strcmp(cmd, "setup_exit") == 0) {
    Serial.println("MQTT >> setup_exit (portal down, resume prior creds)");
    if (state == ST_SETUP) {
      portal::stop();
      if (resolveUpstream()) {
        (WiFi.status() == WL_CONNECTED) ? enterRunning() : enterConnecting();
      }
      // no creds at all -> stay in SETUP (portal comes right back up)
      if (state == ST_SETUP) portal::begin();
    }
  }
}

void onMqtt(char* topic, byte* payload, unsigned int length) {
  if (strcmp(topic, "landyacht/wroom/command") != 0) return;
  handleCommand((const char*)payload, length);
}

void onConnect(PubSubClient& mqtt) {
  // Bound reconnect blocking (default 15s would starve broker.loop());
  // the first-ever connect still uses the default — acceptable.
  mqtt.setSocketTimeout(2);
  mqtt.subscribe("landyacht/wroom/command");
}

void setup() {
  Serial.begin(115200);
  Serial.printf("LandYacht Brain — boot (fw %s)\n", FW_VERSION);

  cfg::begin();                 // LittleFS + /config.json (or RAM defaults)

  // NOTE: the LandYachtNet client is expected-DEAD when MQTT_HOST is the
  // brain itself (mode 3/0 — no lwIP self-loopback); it fails fast and the
  // LOCAL broker heartbeat below is the authoritative one.
  net.setCallback(onMqtt);
  net.onConnect(onConnect);
  net.begin();                  // WIFI_STA, non-blocking

  broker.begin();
  Serial.println("[brain] local MQTT broker listening on 1883");
  dist::begin(broker, handleCommand);  // command/config/heartbeat/status subscriptions

  hist::begin();                // PSRAM rings + LittleFS recovery (logging §3.6)
  ingest::begin(broker);        // logged-topic subscriptions (logging §2)
  query::begin(broker);         // CYD history request handler (logging §6)

  if (resolveUpstream()) enterConnecting();
  else                   enterSetup(true);   // production virgin only
}

void loop() {
  net.loop();
  broker.loop();
  portal::loop();               // no-op unless the portal is active
  serviceVanAp();
  hist::loop();                 // NTP-sync watch + hourly flush tick
  ingest::loop();               // 1-min BMS decimation boundary

  // ---- state machine tick (§2) ----
  switch (state) {
    case ST_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        enterRunning();
      } else if (millis() - connectStart > CONNECT_TIMEOUT_MS) {
        // Wrong campground password etc.: raise the portal so the user can
        // fix it. Creds NOT wiped (pre-filled default in the form); STA
        // keeps retrying underneath (no suspend) so a slow network recovers.
        Serial.println("[brain] STA failed > 5 min — SETUP fallback");
        enterSetup(false);
      }
      break;

    case ST_SETUP:
      if (portal::saved()) {    // interview submitted: store now has creds
        portal::clearSaved();
        resolveUpstream();      // rule 1 fires -> setter with the new creds
        enterConnecting();
      } else if (setupAutoRecover && WiFi.status() == WL_CONNECTED) {
        // Fallback-entered SETUP only: the slow network came back on its
        // own — resume normal service (explicit setup sessions stay put).
        Serial.println("[brain] STA recovered during SETUP fallback — RUNNING");
        enterRunning();
      }
      break;

    case ST_RUNNING:
      if (WiFi.status() != WL_CONNECTED) enterConnecting();  // STA dropped: retry window
      break;
  }

  // Hub heartbeat onto the LOCAL broker (mirrors hub-node), separate
  // from LandYachtNet's own heartbeat upstream — keep both.
  uint32_t now = millis();
  if (now - lastLocalHb >= 30000UL) {
    lastLocalHb = now;
    char buf[192];
    snprintf(buf, sizeof(buf),
             "{\"node\":\"wroom\",\"fw\":\"%s\",\"uptime_s\":%lu,"
             "\"clients\":%d,\"role\":\"hub-bench\",\"cfg_ver\":%lu}",
             FW_VERSION, (unsigned long)(now / 1000),
             WiFi.softAPgetStationNum(), (unsigned long)cfg::version());
    broker.publish("landyacht/system/heartbeat", buf);
  }
}
