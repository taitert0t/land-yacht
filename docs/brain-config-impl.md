# Brain Config — Implementation Design (as-built through fw 0.4.2)

Status: **as-built through fw 0.4.2** (originally the fw 0.3.0 implementation design;
shipped with the §7 verifications passed, plus the 0.4.x logging build on top).

Original status: IMPLEMENTATION-READY (design, 2026-07-11). A separate implementer builds
from this; it makes `config-design.md` §3 (captive-portal interview + setup mode) and
§4 (config storage/distribution) buildable. All changes land in `modules/wroom-node/`
plus one **additive** setter in `shared/LandYachtNet`. Honors `docs/DECISIONS.md` (FIRM):
PicoMQTT, no retain, heartbeat-age liveness, brain = ESP32-S3, `LY_TEST_MODE`.

> **Load-bearing warning.** The whole fleet is on **mode 3 → the brain's PicoMQTT broker**
> (`ROLLBACK.md`, 2026-07-11). fw 0.3.0 must keep the broker on `:1883` and the STA on the
> home LAN (DHCP-reserved `192.168.8.156`) unbroken. Every new subsystem here is **additive
> and default-off on the bench** — see §0 "Do no harm."

---

## 0. Do no harm — why this deploys safely onto a live fleet

The one failure that matters: fw 0.3.0 boots, finds no stored creds, enters setup mode,
**suspends STA**, and the fleet loses its broker mid-trip. We prevent it with a **creds
resolution order** that keeps the bench behaving exactly as today:

```
resolveUpstream():                                       // called once at boot + on config change
  1. config store has wifi.ssid?      -> use it          (user-configured, production)
  2. else compile WIFI_SSID != LY_AP_SSID?  -> use compile-time  (bench mode 2/3 fallback)
  3. else -> NONE  -> enter SETUP (production virgin, mode 0)
```

- **Bench (mode 3):** config store is empty on first 0.3.0 boot, but rule 2 fires
  (`WIFI_SSID="<home-ssid>"` ≠ `LY_AP_SSID="LandYacht"`), so the brain uses the home creds and
  behaves **byte-identically to fw 0.2.1**: STA up, AP follows on the STA channel, broker
  live, no portal. The fleet never notices the upgrade.
- **Production virgin (mode 0):** `WIFI_SSID == LY_AP_SSID` (compile-time is the AP's own
  SSID, useless as upstream) → rule 3 → SETUP. This is the only path that raises the portal
  automatically, and it only happens on a unit that has no fleet depending on it yet.

⚑ This is why we do **not** need a first-boot migration writer. The compile-time fallback
*is* the migration: the bench keeps its creds implicitly until a user runs the interview,
at which point the store takes over (rule 1).

---

## 1. Config store — choice & schema

### Choice: **LittleFS + a single JSON file** (`/config.json`), not NVS.

| | NVS | **LittleFS-JSON (chosen)** |
|---|---|---|
| Space | `nvs` partition = **0x5000 / 20 KB**, shared with WiFi calibration etc. | `spiffs`-subtype partition = **0x180000 / 1.5 MB** (from `default_8MB.csv`) |
| Nested roster (list of node→label→expected) | flat key/value; must flatten + index by hand | native JSON array |
| Schema versioning | manual per-key | one `cfg_ver` int at the doc root |
| Atomic write | per-key, no multi-key transaction | write temp + rename (below) |
| Inspectable / portable | opaque blob | human-readable, dumpable over serial |
| **Already required anyway** | no | **yes** — §6 history ring buffers live on LittleFS; the brain mounts it regardless |

The decider is the last row: `config-design.md` §6 already mandates LittleFS on the brain
for flash-persisted history, so the config store adds **zero new storage subsystem**. NVS
would be a second mechanism for a payload that is small but *structured* (the roster) and
*versioned* — exactly what JSON is good at and NVS is clumsy at.

⚑ **Secret-on-flash flag:** the upstream WiFi password is user-set at runtime, so it lives
in `/config.json` in **plaintext** (NVS default is unencrypted too, so this is not a
regression). Accepted for beta — it's on the brain's own soldered flash, reachable only by
physical access. Note it in the file header comment; revisit if flash encryption is ever
enabled. **Do not** move the compile-time secrets (`LY_AP_PASS`, `LY_OTA_PASS`) into the
store — they stay in gitignored `secrets.h` (§7 of config-design.md).

### Schema (`/config.json`)

```json
{
  "cfg_ver": 3,
  "wifi":   { "ssid": "CampgroundGuest", "pass": "hunter2" },
  "locale": { "tz": "PST8PDT,M3.2.0,M11.1.0", "tz_offset_s": -28800,
              "dst_s": 3600, "units": "F" },
  "roster": [
    { "name": "bms",  "label": "Battery",     "expected": true  },
    { "name": "cyd",  "label": "Dashboard",   "expected": true  },
    { "name": "fuel", "label": "Fuel",        "expected": true  },
    { "name": "gyro", "label": "Leveling",    "expected": true  },
    { "name": "fresh","label": "Fresh Water", "expected": false }
  ]
}
```

- `cfg_ver` — **monotonic int**, bumped on *every* successful write. It is the value stamped
  into every distribution payload (§5) so mixed-firmware nodes reject stale replays.
- `wifi` — upstream STA creds. Empty/absent `ssid` ⇒ rule 1 above does not fire.
- `locale.tz` — POSIX **TZ string** (preferred; `configTzTime()` consumes it directly and
  it carries DST rules). `tz_offset_s`/`dst_s` are kept as a redundant convenience for the
  CYD's existing `LY_TZ_OFFSET_SEC`/`LY_TZ_DST_SEC` earmark (DECISIONS §4) and for nodes
  that don't parse TZ strings. Interview writes both; consumers prefer `tz` when present.
- `roster[]` — one entry per node. `expected` = user confirmed "this node belongs to my
  system" in the interview → drives MISSING detection. Nodes seen but not yet confirmed are
  **not** persisted here until the user accepts them (they live in the RAM seen-set, §6).

### Store API (`config_store.h`)

```cpp
namespace cfg {
  bool  begin();                       // LittleFS.begin(true) (format-on-fail) + load or seed defaults
  bool  load();                        // parse /config.json into RAM struct; false => defaults in RAM
  bool  save();                        // atomic: write /config.tmp, then LittleFS.rename() over /config.json; bumps cfg_ver
  uint32_t version();                  // cfg_ver

  const char* wifiSsid();              // "" if unset
  const char* wifiPass();
  void  setWifi(const char* ssid, const char* pass);   // RAM only; caller then save()

  const char* tz();                    // POSIX TZ string, "" if unset
  long  tzOffsetSec(); long dstSec(); const char* units();
  void  setLocale(const char* tz, long offset_s, long dst_s, const char* units);

  size_t rosterCount();
  const RosterEntry& rosterAt(size_t i);
  void  upsertRoster(const char* name, const char* label, bool expected);
  RosterEntry* findRoster(const char* name);           // nullptr if absent
}
```

- **Atomic write** avoids a half-written config surviving a power cut mid-`save()`:
  serialize to `/config.tmp`, `LittleFS.remove("/config.json")`, `LittleFS.rename`. On boot,
  if `/config.json` is missing but `/config.tmp` exists, promote the tmp (crash recovery).
- Struct sizing: use `StaticJsonDocument<1024>` (roster ≤ ~8 nodes × ~64 B + locale + wifi
  fits comfortably; bump to `<2048>` if the roster grows). Not `DynamicJsonDocument` — the
  brain has PSRAM but a fixed doc is simpler and the payload is tiny.

---

## 2. Setup-mode state machine

Four states, driven in `main.cpp::loop()`. The AP + broker stay up across all of them in
production (the AP *is* the fleet network); what changes is whether STA is running and
whether the captive portal is being served.

```
                 creds resolved (rule 1 or 2)          STA associated
   ┌────────┐   ───────────────────────────────►  ┌───────────┐  ────────►  ┌─────────┐
   │  BOOT  │                                      │ CONNECTING│             │ RUNNING │
   └────────┘   ───────────────────────────────►  └───────────┘  ◄────────  └─────────┘
        │        no creds (rule 3)  │                    │  STA fail > 5 min      │
        │                           ▼                    ▼   (portal raised,      │
        │                     ┌──────────┐          ┌──────────┐  AP+broker kept) │
        └────────────────────►│  SETUP   │◄─────────┤  (fallback / re-entry)      │
                              └──────────┘   {"cmd":"setup"} from RUNNING ────────┘
```

**BOOT** → mount LittleFS + `cfg::begin()`; start PicoMQTT `broker.begin()`; call
`resolveUpstream()`.
- creds present → **CONNECTING**.
- no creds → **SETUP**.

**SETUP** (portal live):
- `WiFi.mode(WIFI_AP)` (or `WIFI_AP_STA` if we still want STA retries — see fallback);
  `WiFi.softAP(LY_AP_SSID, LY_AP_PASS, SETUP_CHANNEL=1, 0, MAX_CLIENTS)`.
- `net.setStaCredentials("", "")` → **STA suspended** (§4): LandYachtNet stops calling
  `WiFi.begin`, so it can't fight the AP for the radio.
- `portal.begin()` → DNSServer catch-all + WebServer on `:80` (§3).
- **broker.loop() keeps running** — the fleet (if any) is still served on the AP. This is
  what makes the `{"cmd":"setup"}` re-entry safe: raising the portal never tears down the
  broker.
- Exit: user submits WiFi in the interview → `cfg::setWifi()` + `cfg::save()` →
  `net.setStaCredentials(new ssid, new pass)` → **CONNECTING**. Portal keeps serving the
  "reconnecting, your phone will briefly drop" page until the channel hop (below).

**CONNECTING**:
- `net.setStaCredentials(resolved ssid, pass)`; ensure `net.begin()` has run once (idempotent
  — begin only sets mode/params). LandYachtNet's `serviceWifi()` now drives `WiFi.begin` with
  the runtime creds.
- AP: if not up, bring it up on `SETUP_CHANNEL` so the portal is still reachable; mark
  `apChannel = 1`.
- On `WL_CONNECTED` → **RUNNING**.
- **Prolonged failure:** if `millis()-connectStart > 5 min` with no association → back to
  **SETUP** (portal raised so the user can fix a wrong campground password) **without wiping
  `wifi` from the store** — the bad creds stay as the pre-filled default in the form; the AP
  + broker never dropped. (Use `WIFI_AP_STA` here so STA can keep retrying while the portal
  is up, letting a campground that was merely slow recover on its own.)

**RUNNING** (= today's fw 0.2.1 behavior + config distribution):
- **AP channel-hop:** compare `WiFi.channel()` to `apChannel`. If different, `WiFi.softAP(...,
  newCh, ...)` again → clients (incl. the setup phone) briefly drop and rejoin. Un-latch the
  old `apStarted` logic: track `apChannel` and re-`softAP` on change (the current code latches
  `apStarted=true` forever — replace with channel-compare). ⚑ The interview page **must**
  pre-warn about this drop (per config-design.md §3 UX note).
- `portal.stop()` once RUNNING and the STA is stable, **unless** re-entered by command.
- Config distribution (§5) active; roster accumulation (§6) always running (it just watches
  heartbeats, harmless in every state where the broker is up).

**Re-entry trigger** (extends the existing `landyacht/wroom/command` handler in
`onMqtt`/broker subscription):
```json
{ "cmd": "setup" }      // -> transition RUNNING -> SETUP, portal up, creds NOT wiped
{ "cmd": "setup_exit" } // -> leave SETUP without saving (portal down, resume prior creds)
{ "cmd": "reboot" }     // existing
```
`{"cmd":"setup"}` is the **safe test path** (§7): it exercises the whole portal without
touching stored creds and without dropping the fleet's broker.

---

## 3. Captive-portal stack

### Web server: **built-in `WebServer` (sync) + `DNSServer`**, NOT ESPAsyncWebServer.

| | ESPAsyncWebServer | **WebServer (chosen)** |
|---|---|---|
| lib_deps | adds `ESPAsyncWebServer` + `AsyncTCP` | **none** — both bundled with `framework=arduino` (esp32) |
| RAM | higher; per-connection async buffers | minimal |
| Coexistence | a **second** async TCP stack alongside PicoMQTT's own sockets → two event loops competing; documented ESP32 stability edge-cases | one blocking poll, no async stack to fight PicoMQTT |
| Blocking | none | `handleClient()` blocks only while serving one request (ms) |

The tie-breaker is coexistence: PicoMQTT (load-bearing) runs its own TCP servicing in
`broker.loop()`. Adding AsyncTCP puts a second asynchronous socket engine in the same
firmware — the classic ESP32 crash surface. The sync `WebServer` is a **poll** we call from
our own loop, so it can never race PicoMQTT's servicing. The interview is human-paced and
low-traffic; a few-ms block while rendering a form is irrelevant, and in SETUP the STA is
suspended anyway so nothing time-critical is waiting.

**`lib_deps` additions: NONE.** `WebServer.h`, `DNSServer.h`, and `LittleFS.h` all ship in
arduino-esp32; `ArduinoJson` is already a dep. This is a strong reason on its own — no new
supply-chain surface on the load-bearing box.

### DNS catch-all + captive detection

```cpp
dns.start(53, "*", WiFi.softAPIP());     // 192.168.4.1 — every lookup -> the brain
```
Serve the portal on `/` and **redirect the OS probe URLs** so the phone auto-pops the page:

| Path | Client | Action |
|---|---|---|
| `/generate_204`, `/gen_204` | Android | `302 -> http://192.168.4.1/` |
| `/hotspot-detect.html`, `/library/test/success.html` | iOS/macOS | `302 -> /` |
| `/ncsi.txt`, `/connecttest.txt`, `/redirect` | Windows | `302 -> /` |
| `onNotFound` (everything else) | all | `302 -> /` |

Ports (reviewed in config-design.md §3): DNS 53, HTTP 80, MQTT 1883, OTA 3232 / mDNS 5353 —
no clashes.

### Endpoints (`setup_portal.cpp`)

| Method | Path | Purpose |
|---|---|---|
| GET | `/` | interview page (self-contained HTML in `PROGMEM`) |
| GET | `/scan` | JSON: `[{"ssid":"..","rssi":-52,"lock":true}, ...]` from `WiFi.scanNetworks()` |
| GET | `/roster` | JSON: auto-discovered seen-set + current roster (name, label, expected, seen_ms_ago) |
| POST | `/save` | body: `ssid,pass,tz,units,roster[]` → `cfg::setWifi/setLocale/upsertRoster` + `cfg::save()` → returns the "reconnecting / phone will drop" page → transition to CONNECTING |

- `/scan`: run `WiFi.scanNetworks(false, true)` (blocking ~2 s) lazily on first `/scan` hit;
  cache the result ~15 s so repeated polls don't re-scan. In SETUP with STA suspended a scan
  is safe; the AP client stays associated across a scan on the S3.
- **Self-contained page** (no CDN, per config-design.md §3): inline `<style>` + a few dozen
  lines of vanilla JS (fetch `/scan`, render the network list, fetch `/roster`, POST
  `/save`). No external fonts/scripts/images. Plain HTTP, no page auth — accepted because
  it's only reachable on the WPA2 AP (note it, don't harden it).

### Page content (per config-design.md §3 interview)
1. **Upstream WiFi** — network list from `/scan` (tap to pick) + password field. Explains
   "the brain uses this to fetch time and updates; your nodes never touch it."
2. **Timezone** — dropdown of common US zones mapped to POSIX TZ strings (America/Los_Angeles
   → `PST8PDT,M3.2.0,M11.1.0`, etc.) + a "units: °F/°C" toggle.
3. **Roster confirm** — from `/roster`: each auto-discovered node pre-checked "expected",
   with an editable friendly label; unseen-but-previously-expected nodes shown as MISSING; a
   note that new nodes can be added by powering them on and re-opening setup.
4. **Save** — POSTs `/save`; response page **warns the phone will briefly disconnect** while
   the AP moves to the upstream channel, and to rejoin "LandYacht" if it doesn't auto-return.

---

## 4. Runtime STA creds — the minimal additive LandYachtNet change

LandYachtNet reads `WIFI_SSID`/`WIFI_PASS` (compile-time `#define`s) inside `serviceWifi()`.
The brain needs to override those at runtime **without changing behavior for any other node**.

### Additive API (one setter + one internal guard)

```cpp
// LandYachtNet.h  (additions only)
public:
  // Override the compile-time WIFI_SSID/WIFI_PASS at runtime. Copies the strings.
  //  - Call BEFORE the creds are needed (before or right after begin()); may be called
  //    again anytime to switch upstream networks — forces an immediate reconnect.
  //  - ssid == nullptr or "" => SUSPEND the STA: serviceWifi() stops calling WiFi.begin
  //    until a non-empty ssid is set again (used by the brain's SETUP state).
  //  - NEVER CALLED => zero behavioral change: falls back to compile-time defines exactly
  //    as today (this is what every other node does).
  void setStaCredentials(const char* ssid, const char* pass);

private:
  String _staSsid;             // empty => not overridden
  String _staPass;
  bool   _staOverride = false; // true once setStaCredentials() has been called
  bool   _staSuspended = false;// true when override ssid is empty
```

```cpp
// LandYachtNet.cpp
void LandYachtNet::setStaCredentials(const char* ssid, const char* pass) {
  _staOverride  = true;
  _staSsid      = ssid ? ssid : "";
  _staPass      = pass ? pass : "";
  _staSuspended = _staSsid.isEmpty();
  _wifiBegun    = false;       // force serviceWifi() to re-attempt with the new creds
  _lastWifiTry  = 0;           //   on the very next loop()
}

// serviceWifi(): change ONLY the WiFi.begin() line's arguments + the suspend guard
void LandYachtNet::serviceWifi(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED) { _wifiBegun = false; return; }
  if (_staSuspended) return;                                   // <-- new: SETUP holds STA off
  if (_wifiBegun && (now - _lastWifiTry) < WIFI_RETRY_MS) return;
  _lastWifiTry = now ? now : 1;
  _wifiBegun   = true;
  const char* ssid = _staOverride ? _staSsid.c_str() : WIFI_SSID;   // <-- new
  const char* pass = _staOverride ? _staPass.c_str() : WIFI_PASS;   // <-- new
  WiFi.begin(ssid, pass);
}
```

**Why other nodes are 100% unaffected:** `_staOverride` initializes `false`, so the ternaries
select `WIFI_SSID`/`WIFI_PASS` — the exact expression compiled today. `_staSuspended` is
`false`, so the new guard is a no-op. bms/cyd/fuel/gyro never call the setter, so their STA
path is behaviorally identical (they rebuild with the same runtime behavior; the two added
member Strings are default-empty and untouched).

**Risk flags:**
- ⚑ *Not byte-identical binaries.* The struct grows by two `String`s + two bools and the
  method exists in the TU, so the other nodes' `.bin` will differ trivially. The task's bar
  is **behaviorally** identical, which holds. If literal binary reproducibility is ever
  required, guard the additions behind `#ifdef LY_ENABLE_RUNTIME_STA` and define it only in
  the brain's `platformio.ini` — but that's over-engineering for beta; recommend not doing it.
- ⚑ *`begin()` still sets `WIFI_STA`.* The brain must set `WIFI_AP`/`WIFI_AP_STA` itself
  (it already does in `serviceVanAp`). Order: in SETUP call `setStaCredentials("","")`
  before/after `begin()` so the suspended guard prevents `begin()`'s mode from mattering —
  then `main` owns `WiFi.mode`. Verify `WiFi.setAutoReconnect(true)` (in `begin()`) doesn't
  auto-`WiFi.begin` with stale creds while suspended: it won't, because we never called
  `WiFi.begin` at all in SETUP, so there's no stored SSID for auto-reconnect to retry.
- ⚑ *String lifetime.* Storing as `String` (copy) not `const char*` is deliberate — the
  portal's POST buffer is transient. Do not pass the setter a pointer into a request buffer
  expecting it to persist; it's copied, so that's safe, but note it.

---

## 5. Config distribution protocol

Subscribe-first-then-request (config-design.md §4), `cfg_ver` on every payload, no retain.

### Topics

| Topic | Direction | Payload |
|---|---|---|
| `landyacht/config/request` | node → brain | `{}` (all areas) or `{"areas":["locale","roster"]}` |
| `landyacht/config/locale` | brain → nodes | `{"cfg_ver":3,"tz":"PST8PDT,M3.2.0,M11.1.0","tz_offset_s":-28800,"dst_s":3600,"units":"F"}` |
| `landyacht/config/roster` | brain → nodes | `{"cfg_ver":3,"nodes":[{"name":"bms","label":"Battery","expected":true},...]}` |

### Boot handshake (consumer side — the pattern nodes follow)
1. Node subscribes to `landyacht/config/locale` (+`/roster` if it needs it) **first**.
2. Node publishes `landyacht/config/request` `{}`.
3. Brain replies on each area topic. (Order matters — request-before-subscribe would race the
   reply, per §4.)

### Brain side (`config_dist.cpp`, on the PicoMQTT `Server`)
```cpp
broker.subscribe("landyacht/config/request", [](const char* topic, const char* payload){
    // parse optional "areas"; default = all
    publishLocale();      // broker.publish("landyacht/config/locale", <json with cfg::version()>)
    publishRoster();      // broker.publish("landyacht/config/roster", <json>)
});
```
- **Announce on change:** after any `cfg::save()` (interview submit, CYD timezone edit,
  roster change), the brain re-publishes the affected area topic(s) with the new `cfg_ver`.
  All current subscribers receive it; late/rebooting nodes get it via the boot handshake.
- **Replay guard (consumer):** a node keeps `last_cfg_ver` in RAM and ignores any payload
  whose `cfg_ver <= last_cfg_ver` (protects mixed-firmware fleets from stale replays).
- PicoMQTT feasibility confirmed in §4 review: server-side `subscribe` sees client publishes;
  server `publish` reaches subscribers. Plain `Server` API, no retain needed.

⚑ Initial areas for beta = **locale** and **roster** only. `wifi` creds are brain-local and
never distributed (nodes don't need upstream creds — doctrine: only the brain faces the WAN).

---

## 6. Roster auto-discovery

The brain's PicoMQTT broker already sees **every** node's traffic. Accumulate the seen-set by
watching two topics it can subscribe to server-side:

```cpp
broker.subscribe("landyacht/system/heartbeat", onHeartbeat);   // {"node":"bms",...}
broker.subscribe("landyacht/+/status",        onStatus);       // online/offline
```

- `onHeartbeat`: parse `node`; `seen[name].last_ms = millis()`; if `name` is new, add to the
  RAM **seen-set** (not persisted until a user confirms it in the interview). Also capture
  `rssi`/`ip` if present for the future diagnostics surface (DECISIONS §8 bench-test).
- **Sims vs real nodes:** dedup **by name**. The `gyro` sim and a real gyro publish the same
  `node:"gyro"`, so they collapse into one roster entry automatically — no special handling.
  This is correct: the roster is about *node identities*, not instances.
- **The brain itself (`wroom`):** publishes its own local heartbeat (`node:"wroom"`,
  `role:"hub-bench"`). Include it in the seen-set but mark it `role=brain` and auto-`expected`
  (it's not user-removable — it's the box the roster lives on). The interview lists it read-only.
- **Liveness vocabulary** (feeds the CYD, DECISIONS §5): an entry is
  - **present** if `expected && seen within its cadence window` (90 s normal; 600 s gyro;
    "asleep by design" for wake-on-demand — the roster carries the cadence class so the CYD
    doesn't have to hardcode 600 s),
  - **MISSING** if `expected && not seen`,
  - **new/unconfigured** if `seen && !expected` (offer to add in setup),
  - **stale** if in roster `expected` but never seen this session.
- `/roster` endpoint (§3) merges the persisted roster with the live seen-set so the interview
  shows both "here's what you configured" and "here's what I currently hear."

---

## 7. Verification plan (fleet live, brain load-bearing)

Test order mirrors risk: additive lib change first (can't break the fleet), then store, then
portal via the **non-destructive `{"cmd":"setup"}` path**, then the real cutover last.

### 7a. LandYachtNet additive change (zero-fleet-risk)
- Rebuild bms/cyd/fuel/gyro from `brain-config` with the new lib, **without** calling the
  setter. `mosquitto_sub -h 192.168.8.156 -t 'landyacht/system/heartbeat' -v` → all four
  heartbeats unchanged (same fields, same cadence). Confirms behavioral identity.

### 7b. Config store
- Flash fw 0.3.0 to the brain over **OTA** (`pio run -e wroom_ota -t upload`) while it stays
  STA on home WiFi (§0 keeps the broker up). Serial dump `/config.json` on boot.
- POST a config via `curl`, reboot, confirm persistence: values survive; `cfg_ver` incremented.

### 7c. Setup mode WITHOUT wiping real creds — the key test
- With the fleet live, publish `mosquitto_pub -h 192.168.8.156 -t landyacht/wroom/command
  -m '{"cmd":"setup"}'`. Brain raises the portal; **broker keeps running** (watch the fleet
  heartbeats never gap in a parallel `mosquitto_sub`).
- **From the Mac over the LAN side** (WebServer listens on all interfaces incl. STA):
  `curl http://192.168.8.156/` → interview HTML; `curl http://192.168.8.156/scan` → network
  JSON; `curl http://192.168.8.156/roster` → seen-set incl. bms/cyd/fuel/gyro/wroom. This
  verifies **page content, scan, and roster discovery without a phone**.
- `mosquitto_pub ... -m '{"cmd":"setup_exit"}'` → portal down, stored creds untouched, fleet
  never dropped. This proves the re-entry trigger is safe to ship on the load-bearing brain.

### 7d. Human-only step (phone on the AP)
- The **DNS-hijack auto-popup** cannot be tested from the Mac (the Mac reaches the brain via
  its LAN IP, not the AP). Join the "LandYacht" AP from a phone in SETUP → confirm the
  interview auto-pops (Android `/generate_204`, iOS `/hotspot-detect.html`). Submit real
  campground creds → confirm the "phone will drop" warning shows, the AP channel-hops, and
  the brain reaches RUNNING (STA associates, NTP sets). This is the one irreducibly manual
  step.

### 7e. Config distribution
- On the brain broker: `mosquitto_sub -t 'landyacht/config/#' -v`. Trigger a roster/locale
  change via `/save`; confirm the brain announces on `landyacht/config/roster|locale` with a
  bumped `cfg_ver`. Simulate a node: subscribe to `landyacht/config/locale`, then
  `mosquitto_pub -t landyacht/config/request -m '{}'` → reply lands.

### 7f. OTA rollback story (per `docs/ROLLBACK.md`, Procedure C)
- fw 0.3.0 lives on `brain-config`; the known-good brain (0.2.1) is on `wroom-bringup`.
  A bad 0.3.0 that still boots + keeps OTA alive → `git checkout wroom-bringup` → `pio run
  -e wroom_ota -t upload`, broker returns. A 0.3.0 that **crash-loops** (OTA dead) → USB
  reflash of 0.2.1 (native USB, `/dev/cu.usbmodem*`). The two OTA app slots mean the S3 keeps
  the prior image until the new one is committed; do the first 0.3.0 flash while the brain is
  bench-reachable on home WiFi so OTA rollback is always in hand.
- ⚑ Because the fleet is on mode 3 → the brain, **do the 0.3.0 upgrade at the bench, not
  mid-trip.** Update `ROLLBACK.md`'s "Current deviations" with the 0.3.0 flash + its mode.

---

## 8. File-by-file implementation plan

### New files — `modules/wroom-node/src/`
| File | Contents |
|---|---|
| `config_store.h/.cpp` | LittleFS mount, `/config.json` load/atomic-save, RAM struct, `cfg::` API (§1), roster upsert, `cfg_ver` bump. |
| `setup_portal.h/.cpp` | `DNSServer` + `WebServer`, PROGMEM interview HTML, `/`, `/scan`, `/roster`, `/save`, captive-detection redirects (§3). `portal.begin()/stop()/loop()`. |
| `config_dist.h/.cpp` | PicoMQTT `Server` subscriptions: `config/request`, `system/heartbeat`, `+/status`; `publishLocale()/publishRoster()`; roster seen-set (§6); announce-on-change hook. |

### Changed file — `modules/wroom-node/src/main.cpp`
- Bump version string `"0.2.1"` → `"0.3.0"`.
- `setup()`: `cfg::begin()`; `broker.begin()`; wire `config_dist` subscriptions; call
  `resolveUpstream()` → set initial state; if SETUP, `portal.begin()` + `net.setStaCredentials("","")`.
- Replace the latching `serviceVanAp()` with a channel-aware version (track `apChannel`,
  re-`softAP` on `WiFi.channel()` change → the RUNNING channel-hop).
- `loop()`: `net.loop()`, `broker.loop()`, `if (portalActive) { dns.processNextRequest();
  server.handleClient(); }`, state-machine tick (CONNECTING timeout → SETUP fallback; SETUP
  submit → CONNECTING; CONNECTING associated → RUNNING).
- Extend `onMqtt`/broker command handler with `setup` / `setup_exit` (keep `reboot`).

### `modules/wroom-node/platformio.ini`
- Update the header comment to fw 0.3.0 / config build.
- **`lib_deps`: no additions** — `WebServer`, `DNSServer`, `LittleFS` are bundled with
  arduino-esp32; `ArduinoJson` + `PicoMQTT` + `PubSubClient` already present.
- Keep `board_build.partitions = default_8MB.csv` (gives the 1.5 MB `spiffs` partition
  LittleFS mounts, plus the two OTA slots). Optionally add `board_build.filesystem = littlefs`
  for clarity (LittleFS mounts the `spiffs`-subtype partition either way).

### `shared/LandYachtNet` diff (additive only — §4)
- `LandYachtNet.h`: add `setStaCredentials()` decl + 4 private members.
- `LandYachtNet.cpp`: add `setStaCredentials()` body; edit `serviceWifi()`'s `WiFi.begin`
  args + add the `_staSuspended` guard. **No other node touched.**

### Build-order checklist
1. LandYachtNet additive change → rebuild one C3 (e.g. fuel) OTA → verify identical heartbeat (7a).
2. `config_store` + `resolveUpstream()` in the brain → OTA the brain → serial-dump config,
   confirm bench STA/broker unbroken (§0, 7b).
3. `config_dist` (roster discovery + request/reply) → verify over the brain broker (7e).
4. `setup_portal` + state machine + `{"cmd":"setup"}` → non-destructive portal test from the
   Mac (7c), then the phone auto-popup (7d).
5. Update `ROLLBACK.md` deviations; commit on `brain-config`; leave `wroom-bringup`/0.2.1 as
   the rollback baseline. **Do not** touch mode 0 / real cutover here — that's config-design
   §8 step 6, after this lands.
