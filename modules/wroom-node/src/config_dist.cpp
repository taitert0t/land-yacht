// ============================================================
//  LandYacht — brain config distribution implementation (§5/§6)
//  Seen-set notes:
//   - dedup is BY NAME (a sim and a real node with the same
//     node:"x" collapse into one identity — correct).
//   - the brain itself ("wroom") is seeded into the seen-set and
//     auto-expected in the RAM roster (role=brain, not user-
//     removable; the interview lists it read-only).
//   - PicoMQTT does not deliver locally-published messages to
//     server-side subscriptions, but the brain's own LandYachtNet
//     client arrives over TCP like any node, so its heartbeats
//     ARE seen normally in bench mode.
// ============================================================
#include "config_dist.h"
#include "config_store.h"
#include <ArduinoJson.h>

namespace dist {

static PicoMQTT::Server* s_broker = nullptr;

static const size_t MAX_SEEN = 12;
static Seen   s_seen[MAX_SEEN];
static size_t s_seenN = 0;

const Seen* findSeen(const char* name) {
  for (size_t i = 0; i < s_seenN; i++)
    if (strcmp(s_seen[i].name, name) == 0) return &s_seen[i];
  return nullptr;
}

static void markSeen(const char* name, int rssi, const char* ip) {
  if (!name || !name[0]) return;
  Seen* s = const_cast<Seen*>(findSeen(name));
  if (!s) {
    if (s_seenN >= MAX_SEEN) return;
    s = &s_seen[s_seenN++];
    memset(s, 0, sizeof(*s));
    strlcpy(s->name, name, sizeof(s->name));
    Serial.printf("[dist] new node seen: %s\n", name);
  }
  s->last_ms = millis();
  if (rssi) s->rssi = rssi;
  if (ip && ip[0]) strlcpy(s->ip, ip, sizeof(s->ip));
}

void publishLocale() {
  if (!s_broker) return;
  StaticJsonDocument<256> doc;
  doc["cfg_ver"]     = cfg::version();
  doc["tz"]          = cfg::tz();
  doc["tz_offset_s"] = cfg::tzOffsetSec();
  doc["dst_s"]       = cfg::dstSec();
  doc["units"]       = cfg::units();
  char buf[256];
  serializeJson(doc, buf);
  s_broker->publish("landyacht/config/locale", buf);
}

void publishRoster() {
  if (!s_broker) return;
  StaticJsonDocument<2048> doc;   // sized for MAX_ROSTER=12
  doc["cfg_ver"] = cfg::version();
  JsonArray nodes = doc.createNestedArray("nodes");
  for (size_t i = 0; i < cfg::rosterCount(); i++) {
    const cfg::RosterEntry& r = cfg::rosterAt(i);
    JsonObject e = nodes.createNestedObject();
    e["name"]     = r.name;
    e["label"]    = r.label;
    e["expected"] = r.expected;
  }
  char buf[2048];
  serializeJson(doc, buf, sizeof(buf));
  s_broker->publish("landyacht/config/roster", buf);
}

void announceChange() {
  publishLocale();
  publishRoster();
}

static CommandCb s_cmdCb = nullptr;

void begin(PicoMQTT::Server& broker, CommandCb onCommand) {
  s_broker = &broker;
  s_cmdCb  = onCommand;

  // The brain itself: always in the seen-set + auto-expected (read-only in UI).
  markSeen("wroom", 0, "");
  cfg::upsertRoster("wroom", "Brain", true);   // RAM only; persisted on next save

  // Command path — AUTHORITATIVE on the brain: its own PubSubClient can't
  // connect to its own IP (no lwIP self-loopback), so commands published to
  // this broker must be handled server-side. The client-path onMqtt handler
  // stays for mode-2 scenarios (external broker); dispatch is idempotent
  // (setup while SETUP / setup_exit while RUNNING = no-ops), so theoretical
  // double delivery is harmless.
  broker.subscribe("landyacht/wroom/command", [](const char* topic, const char* payload) {
    (void)topic;
    if (s_cmdCb && payload) s_cmdCb(payload, strlen(payload));
  });

  // Boot handshake reply: node subscribed first, then requests. Default = all areas.
  broker.subscribe("landyacht/config/request", [](const char* topic, const char* payload) {
    (void)topic;
    bool wantLocale = true, wantRoster = true;
    StaticJsonDocument<192> doc;
    if (deserializeJson(doc, payload ? payload : "") == DeserializationError::Ok &&
        doc["areas"].is<JsonArray>()) {
      wantLocale = wantRoster = false;
      for (JsonVariant a : doc["areas"].as<JsonArray>()) {
        const char* s = a | "";
        if (strcmp(s, "locale") == 0) wantLocale = true;
        if (strcmp(s, "roster") == 0) wantRoster = true;
      }
    }
    if (wantLocale) publishLocale();
    if (wantRoster) publishRoster();
  });

  // Roster auto-discovery: the broker sees every node's traffic.
  broker.subscribe("landyacht/system/heartbeat", [](const char* topic, const char* payload) {
    (void)topic;
    StaticJsonDocument<256> doc;
    if (deserializeJson(doc, payload ? payload : "")) return;
    markSeen(doc["node"] | "", doc["rssi"] | 0, doc["ip"] | "");
  });

  broker.subscribe("landyacht/+/status", [](const char* topic, const char* payload) {
    (void)payload;
    // topic = landyacht/<node>/status
    const char* p = strchr(topic, '/');
    if (!p) return;
    p++;
    const char* q = strchr(p, '/');
    if (!q) return;
    char name[16];
    size_t n = (size_t)(q - p);
    if (n >= sizeof(name)) n = sizeof(name) - 1;
    memcpy(name, p, n);
    name[n] = '\0';
    if (strcmp(name, "system") == 0 || strcmp(name, "config") == 0) return;
    markSeen(name, 0, "");
  });
}

size_t seenCount() { return s_seenN; }
const Seen& seenAt(size_t i) { return s_seen[i]; }

}  // namespace dist
