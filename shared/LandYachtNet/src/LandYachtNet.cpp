#include "LandYachtNet.h"
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <string.h>

static const uint32_t WIFI_RETRY_MS = 5000;
static const uint32_t MQTT_RETRY_MS = 3000;

LandYachtNet::LandYachtNet(const char* nodeName, const char* fwVersion)
  : _node(nodeName), _fw(fwVersion), _mqtt(_net) {
  _clientId    = String("landyacht-") + nodeName;
  _statusTopic = String("landyacht/") + nodeName + "/status";
}

void LandYachtNet::begin() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
#if LY_USE_TLS
  _net.setInsecure();              // broker cert not pinned (dev/cloud)
#endif
  _mqtt.setServer(MQTT_HOST, MQTT_PORT);
  _mqtt.setKeepAlive(30);
  _mqtt.setBufferSize(512);          // default 256 is too small for BMS payloads
  _lastWifiTry = 0;                // attempt immediately on first loop()
  _lastMqttTry = 0;
  _wifiBegun   = false;
}

void LandYachtNet::loop() {
  uint32_t now = millis();
  serviceWifi(now);
  if (WiFi.status() == WL_CONNECTED) {
    if (_otaEnabled) serviceOta();
    serviceMqtt(now);
    _mqtt.loop();
    sendHeartbeat(now);
  } else {
    _otaBegun = false;   // re-init OTA after any WiFi reconnect
  }
}

bool LandYachtNet::wifiConnected() const {
  return WiFi.status() == WL_CONNECTED;
}

bool LandYachtNet::mqttConnected() {
  return _mqtt.connected();
}

void LandYachtNet::setCallback(MQTT_CALLBACK_SIGNATURE) {
  _mqtt.setCallback(callback);
}

void LandYachtNet::setStaCredentials(const char* ssid, const char* pass) {
  _staOverride  = true;
  _staSsid      = ssid ? ssid : "";
  _staPass      = pass ? pass : "";
  _staSuspended = _staSsid.isEmpty();
  _wifiBegun    = false;       // force serviceWifi() to re-attempt with the new creds
  _lastWifiTry  = 0;           //   on the very next loop()
}

void LandYachtNet::serviceWifi(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED) { _wifiBegun = false; return; }
  if (_staSuspended) return;                                   // SETUP holds STA off
  if (_wifiBegun && (now - _lastWifiTry) < WIFI_RETRY_MS) return;
  _lastWifiTry = now ? now : 1;
  _wifiBegun   = true;
  const char* ssid = _staOverride ? _staSsid.c_str() : WIFI_SSID;
  const char* pass = _staOverride ? _staPass.c_str() : WIFI_PASS;
  WiFi.begin(ssid, pass);   // returns immediately; connects in bg
}

void LandYachtNet::serviceMqtt(uint32_t now) {
  if (_mqtt.connected()) return;
  if (_lastMqttTry != 0 && (now - _lastMqttTry) < MQTT_RETRY_MS) return;
  _lastMqttTry = now ? now : 1;

  // LWT: broker publishes retained "offline" if we drop without DISCONNECT
  bool ok;
  if (strlen(MQTT_USER) > 0) {
    ok = _mqtt.connect(_clientId.c_str(), MQTT_USER, MQTT_PASS,
                       _statusTopic.c_str(), 0, true, "offline");
  } else {
    ok = _mqtt.connect(_clientId.c_str(),
                       _statusTopic.c_str(), 0, true, "offline");
  }
  if (ok) {
    _mqtt.publish(_statusTopic.c_str(), "online", true);
    if (_onConnect) _onConnect(_mqtt);
  }
}

void LandYachtNet::sendHeartbeat(uint32_t now) {
  if (_hbInterval == 0 || !_mqtt.connected()) return;
  if (_lastHb != 0 && (now - _lastHb) < _hbInterval) return;
  _lastHb = now ? now : 1;

  StaticJsonDocument<192> doc;
  doc["node"]     = _node;
  doc["fw"]       = _fw;
  doc["uptime_s"] = millis() / 1000;
  doc["rssi"]     = WiFi.RSSI();
  doc["ip"]       = WiFi.localIP().toString();   // node address registry
  char buf[192];
  serializeJson(doc, buf);
  _mqtt.publish("landyacht/system/heartbeat", buf);
}

// ArduinoOTA: wireless firmware updates over the local network. Started once
// after WiFi is up (mDNS host "landyacht-<node>"), re-armed after a reconnect
// (loop() clears _otaBegun when WiFi drops). handle() is cheap when idle.
void LandYachtNet::serviceOta() {
  if (!_otaBegun) {
    ArduinoOTA.setHostname(_clientId.c_str());   // -> landyacht-<node>.local
#ifdef LY_OTA_PASS
    if (strlen(LY_OTA_PASS) > 0) ArduinoOTA.setPassword(LY_OTA_PASS);
#endif
    ArduinoOTA.begin();
    _otaBegun = true;
  }
  ArduinoOTA.handle();
}
