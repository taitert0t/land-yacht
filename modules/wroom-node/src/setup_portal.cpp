// ============================================================
//  LandYacht — brain captive-portal implementation (§3)
//  DNS catch-all -> 192.168.4.1; OS captive probes 302 to /.
//  Interview page is fully self-contained (inline CSS/JS, no
//  CDN, no external assets) and lives in PROGMEM.
// ============================================================
#include "setup_portal.h"
#include "config_store.h"
#include "config_dist.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ArduinoJson.h>

namespace portal {

static WebServer  server(80);
static DNSServer  dns;
static bool       s_active = false;
static bool       s_saved  = false;

// /scan cache: blocking ~2s scan, lazily on first hit, cached ~15s.
static uint32_t s_lastScanMs = 0;
static String   s_scanJson   = "[]";

// ------------------------------------------------------------------
// Interview page (PROGMEM, self-contained). Sections per §3:
// 1 upstream WiFi, 2 timezone+units, 3 roster confirm, 4 save
// (response warns the phone will briefly drop on the channel hop).
// ------------------------------------------------------------------
static const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>LandYacht Setup</title>
<style>
body{font-family:system-ui,sans-serif;margin:0;background:#10151c;color:#e8edf2}
.wrap{max-width:26rem;margin:0 auto;padding:1rem}
h1{font-size:1.3rem;margin:.5rem 0 1rem}
h2{font-size:1rem;margin:1.2rem 0 .4rem;color:#8fb4d8}
.card{background:#1a2230;border-radius:.6rem;padding:.8rem;margin-bottom:.8rem}
input,select{width:100%;box-sizing:border-box;padding:.55rem;margin:.25rem 0;
 border:1px solid #33445c;border-radius:.4rem;background:#0e131b;color:#e8edf2}
button{width:100%;padding:.7rem;margin-top:1rem;border:0;border-radius:.5rem;
 background:#2f7bd0;color:#fff;font-size:1rem}
.net{padding:.5rem;border-bottom:1px solid #26344a;cursor:pointer}
.net:last-child{border-bottom:0}
.rssi{float:right;color:#7d90a8;font-size:.85rem}
.node{display:flex;align-items:center;gap:.5rem;padding:.3rem 0}
.node input[type=text]{flex:1;margin:0}
.nm{min-width:3.2rem;font-weight:600}
.pwrow{display:flex;gap:.5rem;align-items:center}
.pwrow input{flex:1}
.pwbtn{width:auto;margin:0;padding:.55rem .8rem;background:#26344a;font-size:.9rem}
.tag{font-size:.75rem;color:#7d90a8}
.units{display:flex;gap:.5rem}
.units label{flex:1;text-align:center;padding:.5rem;border:1px solid #33445c;
 border-radius:.4rem;cursor:pointer}
.units input{display:none}
.units input:checked+span{color:#5fc8ff;font-weight:700}
small{color:#7d90a8}
</style></head><body><div class="wrap">
<h1>LandYacht Setup</h1>

<h2>1 &middot; Campground / home WiFi</h2>
<div class="card">
<small>The brain uses this to fetch time and updates; your nodes never touch it.</small>
<div id="nets">Scanning&hellip;</div>
<input id="ssid" placeholder="Network name (SSID)">
<div class="pwrow">
<input id="pass" type="password" placeholder="Password">
<button type="button" class="pwbtn" onclick="tpw(this)">show</button>
</div>
</div>

<h2>2 &middot; Timezone &amp; units</h2>
<div class="card">
<select id="tz">
<option value="PST8PDT,M3.2.0,M11.1.0|-28800|3600">Pacific (Los Angeles)</option>
<option value="MST7MDT,M3.2.0,M11.1.0|-25200|3600">Mountain (Denver)</option>
<option value="MST7|-25200|0">Arizona (no DST)</option>
<option value="CST6CDT,M3.2.0,M11.1.0|-21600|3600">Central (Chicago)</option>
<option value="EST5EDT,M3.2.0,M11.1.0|-18000|3600">Eastern (New York)</option>
<option value="AKST9AKDT,M3.2.0,M11.1.0|-32400|3600">Alaska</option>
<option value="HST10|-36000|0">Hawaii (no DST)</option>
</select>
<div class="units">
<label><input type="radio" name="u" value="F" checked><span>&deg;F</span></label>
<label><input type="radio" name="u" value="C"><span>&deg;C</span></label>
</div>
</div>

<h2>3 &middot; Your nodes</h2>
<div class="card">
<div id="roster">Loading&hellip;</div>
<small>New nodes can be added later: power them on and re-open setup.</small>
</div>

<button onclick="save()">Save &amp; connect</button>
<small id="msg"></small>
</div>
<script>
function esc(s){return String(s).replace(/[&<>"]/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;'}[c]));}
fetch('/scan').then(r=>r.json()).then(l=>{
 var h='';l.forEach(n=>{h+='<div class="net" onclick="pick(\''+esc(n.ssid).replace(/'/g,"\\'")+'\')">'
 +esc(n.ssid)+(n.lock?' &#128274;':'')+'<span class="rssi">'+n.rssi+' dBm</span></div>';});
 document.getElementById('nets').innerHTML=h||'No networks found.';});
function pick(s){document.getElementById('ssid').value=s;}
function tpw(b){var p=document.getElementById('pass');var s=p.type=='password';
 p.type=s?'text':'password';b.textContent=s?'hide':'show';}
fetch('/roster').then(r=>r.json()).then(l=>{
 var d=document.getElementById('roster');d.innerHTML='';
 l.forEach(n=>{
  var ro=n.name=='wroom';
  var row=document.createElement('div');row.className='node';
  var c=document.createElement('input');c.type='checkbox';
  c.checked=!!n.expected;c.disabled=ro;c.dataset.n=n.name;
  var nm=document.createElement('span');nm.className='nm';nm.textContent=n.name;
  var t=document.createElement('input');t.type='text';
  t.value=n.label||n.name;t.readOnly=ro;t.dataset.l=n.name;
  var tag=document.createElement('span');tag.className='tag';
  tag.textContent=n.seen_ms_ago>=0?'seen '+Math.round(n.seen_ms_ago/1000)+'s ago':'not seen';
  row.append(c,nm,t,tag);d.appendChild(row);});
 if(!l.length)d.textContent='No nodes heard yet.';});
function save(){
 var t=document.getElementById('tz').value.split('|');
 var ros=[];document.querySelectorAll('[data-n]').forEach(c=>{
  ros.push({name:c.dataset.n,
   label:document.querySelector('[data-l="'+c.dataset.n+'"]').value,
   expected:c.checked});});
 var b=new URLSearchParams();
 b.set('ssid',document.getElementById('ssid').value);
 b.set('pass',document.getElementById('pass').value);
 b.set('tz',t[0]);b.set('tzoff',t[1]);b.set('dst',t[2]);
 b.set('units',document.querySelector('[name=u]:checked').value);
 b.set('roster',JSON.stringify(ros));
 document.getElementById('msg').textContent='Saving…';
 fetch('/save',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
  body:b.toString()}).then(r=>r.text()).then(h=>{document.open();document.write(h);document.close();});
}
</script></body></html>)HTML";

static const char SAVED_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>LandYacht Setup</title>
<style>body{font-family:system-ui,sans-serif;background:#10151c;color:#e8edf2;
text-align:center;padding:3rem 1rem}h1{color:#5fc8ff}</style></head><body>
<h1>Saved!</h1>
<p>The brain is connecting to your WiFi now.</p>
<p><b>Your phone will briefly disconnect</b> while the LandYacht network
moves to a new channel. If it doesn't rejoin automatically, reconnect to
<b>LandYacht</b> in your WiFi settings.</p>
</body></html>)HTML";

// ------------------------------------------------------------------
static void handleRoot() {
  server.send_P(200, "text/html", PAGE);
}

static void handleRedirect() {
  server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
  server.send(302, "text/plain", "");
}

static void handleScan() {
  uint32_t now = millis();
  if (s_scanJson == "[]" || now - s_lastScanMs > 15000UL) {
    s_lastScanMs = now;
    int n = WiFi.scanNetworks(false, true);   // blocking ~2s; AP client survives on the S3
    StaticJsonDocument<1536> doc;
    JsonArray arr = doc.to<JsonArray>();
    for (int i = 0; i < n && i < 15; i++) {
      if (WiFi.SSID(i).length() == 0) continue;
      JsonObject e = arr.createNestedObject();
      e["ssid"] = WiFi.SSID(i);
      e["rssi"] = WiFi.RSSI(i);
      e["lock"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    }
    s_scanJson = "";
    serializeJson(doc, s_scanJson);
    WiFi.scanDelete();
  }
  server.send(200, "application/json", s_scanJson);
}

static void handleRoster() {
  // Merge persisted roster with the live seen-set (§6): configured
  // entries first (with seen age), then seen-but-unconfirmed nodes.
  StaticJsonDocument<1536> doc;
  JsonArray arr = doc.to<JsonArray>();
  uint32_t now = millis();
  for (size_t i = 0; i < cfg::rosterCount(); i++) {
    const cfg::RosterEntry& r = cfg::rosterAt(i);
    JsonObject e = arr.createNestedObject();
    e["name"]     = r.name;
    e["label"]    = r.label;
    e["expected"] = r.expected;
    const dist::Seen* s = dist::findSeen(r.name);
    e["seen_ms_ago"] = s ? (long)(now - s->last_ms) : -1L;
  }
  for (size_t i = 0; i < dist::seenCount(); i++) {
    const dist::Seen& s = dist::seenAt(i);
    if (cfg::findRoster(s.name)) continue;
    JsonObject e = arr.createNestedObject();
    e["name"]        = s.name;
    e["label"]       = s.name;
    e["expected"]    = true;   // auto-discovered nodes pre-checked "expected"
    e["seen_ms_ago"] = (long)(now - s.last_ms);
  }
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handleSave() {
  cfg::setWifi(server.arg("ssid").c_str(), server.arg("pass").c_str());
  cfg::setLocale(server.arg("tz").c_str(),
                 server.arg("tzoff").toInt(),
                 server.arg("dst").toInt(),
                 server.arg("units").c_str());
  StaticJsonDocument<1024> doc;
  if (deserializeJson(doc, server.arg("roster")) == DeserializationError::Ok) {
    for (JsonObject e : doc.as<JsonArray>()) {
      const char* name = e["name"] | "";
      if (!name[0]) continue;
      bool expected = (strcmp(name, "wroom") == 0) ? true : (e["expected"] | false);
      cfg::upsertRoster(name, e["label"] | name, expected);
    }
  }
  bool ok = cfg::save();
  server.send_P(ok ? 200 : 500, "text/html", SAVED_PAGE);
  if (ok) {
    dist::announceChange();   // re-publish locale+roster with the new cfg_ver
    s_saved = true;           // main polls this to go SETUP -> CONNECTING
  }
}

void begin() {
  if (s_active) return;
  dns.start(53, "*", WiFi.softAPIP());        // every lookup -> the brain

  server.on("/",       HTTP_GET,  handleRoot);
  server.on("/scan",   HTTP_GET,  handleScan);
  server.on("/roster", HTTP_GET,  handleRoster);
  server.on("/save",   HTTP_POST, handleSave);
  // OS captive-portal probes -> 302 to the interview
  server.on("/generate_204", handleRedirect);              // Android
  server.on("/gen_204", handleRedirect);                   // Android
  server.on("/hotspot-detect.html", handleRedirect);       // iOS/macOS
  server.on("/library/test/success.html", handleRedirect); // iOS/macOS
  server.on("/ncsi.txt", handleRedirect);                  // Windows
  server.on("/connecttest.txt", handleRedirect);           // Windows
  server.on("/redirect", handleRedirect);                  // Windows
  server.onNotFound(handleRedirect);
  server.begin();
  s_active = true;
  Serial.println("[portal] up — DNS :53 catch-all, HTTP :80");
}

void stop() {
  if (!s_active) return;
  server.stop();
  dns.stop();
  s_active = false;
  Serial.println("[portal] down");
}

void loop() {
  if (!s_active) return;
  dns.processNextRequest();
  server.handleClient();
}

bool active()     { return s_active; }
bool saved()      { return s_saved; }
void clearSaved() { s_saved = false; }

}  // namespace portal
