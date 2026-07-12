#pragma once
// ============================================================
//  LandYacht — shared network manager
//  Non-blocking WiFi + MQTT (re)connection, plus automatic
//  heartbeat publishing. Replaces the per-node blocking connect
//  loops that froze nodes for up to ~16s.
//
//  Usage:
//    LandYachtNet net("gyro");
//    void onConnect(PubSubClient& m) { m.subscribe("..."); }
//    setup() { net.setCallback(cb); net.onConnect(onConnect); net.begin(); }
//    loop()  { net.loop(); if (net.mqttConnected()) net.mqtt().publish(...); }
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include "secrets.h"

class LandYachtNet {
public:
  typedef void (*OnConnectCb)(PubSubClient& mqtt);

  explicit LandYachtNet(const char* nodeName, const char* fwVersion = "0.0.0");

  void begin();
  void loop();                       // call every loop(); never blocks

  bool wifiConnected() const;
  bool mqttConnected();
  PubSubClient& mqtt() { return _mqtt; }

  void setCallback(MQTT_CALLBACK_SIGNATURE);   // raw PubSubClient message cb
  void onConnect(OnConnectCb cb) { _onConnect = cb; }  // (re)subscribe here
  void setHeartbeatInterval(uint32_t ms) { _hbInterval = ms; }  // 0 disables
  void enableOTA(bool en) { _otaEnabled = en; }   // ArduinoOTA, default ON

  // Override the compile-time WIFI_SSID/WIFI_PASS at runtime. Copies the strings.
  //  - Call BEFORE the creds are needed (before or right after begin()); may be called
  //    again anytime to switch upstream networks — forces an immediate reconnect.
  //  - ssid == nullptr or "" => SUSPEND the STA: serviceWifi() stops calling WiFi.begin
  //    until a non-empty ssid is set again (used by the brain's SETUP state).
  //  - NEVER CALLED => zero behavioral change: falls back to compile-time defines exactly
  //    as today (this is what every other node does).
  void setStaCredentials(const char* ssid, const char* pass);

private:
  void serviceWifi(uint32_t now);
  void serviceMqtt(uint32_t now);
  void sendHeartbeat(uint32_t now);
  void serviceOta();

  const char* _node;
  const char* _fw;
  String      _clientId;
  String      _statusTopic;          // landyacht/<node>/status, retained + LWT

#if LY_USE_TLS
  WiFiClientSecure _net;
#else
  WiFiClient _net;
#endif
  PubSubClient _mqtt;
  OnConnectCb  _onConnect = nullptr;

  uint32_t _lastWifiTry = 0;
  uint32_t _lastMqttTry = 0;
  uint32_t _lastHb      = 0;
  uint32_t _hbInterval  = 30000UL;
  bool     _wifiBegun   = false;
  bool     _otaEnabled  = true;
  bool     _otaBegun    = false;

  String _staSsid;             // empty => not overridden
  String _staPass;
  bool   _staOverride = false; // true once setStaCredentials() has been called
  bool   _staSuspended = false;// true when override ssid is empty
};
