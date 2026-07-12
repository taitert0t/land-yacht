#pragma once
// ============================================================
//  LandYacht — shared credentials TEMPLATE
//  Copy this file to secrets.h (same folder) and fill in real
//  values. secrets.h is gitignored and must NEVER be committed.
// ============================================================

// The van AP the hub node broadcasts — independent of LY_TEST_MODE
// (the hub always creates this network; nodes join it in mode 0).
#define LY_AP_SSID "LandYacht"
#define LY_AP_PASS "CHANGE_ME_PER_UNIT"

// Password for ArduinoOTA wireless updates (all nodes). Must match the
// --auth flag in each node's *_ota upload env. Local-network only.
#define LY_OTA_PASS "CHANGE_ME_OTA"

// Network mode:
//   2 = development  (your home/bench WiFi + a LOCAL Mosquitto broker)
//   1 = development  (your home/bench WiFi + cloud broker over TLS)
//   0 = production   (the van AP above + hub-node broker, no TLS)
#define LY_TEST_MODE 1

#if LY_TEST_MODE == 2
  #define WIFI_SSID  "YOUR_HOME_WIFI"
  #define WIFI_PASS  "YOUR_HOME_WIFI_PASSWORD"
  #define MQTT_HOST  "192.168.1.100"   // machine running Mosquitto
  #define MQTT_PORT  1883
  #define MQTT_USER  ""
  #define MQTT_PASS  ""
  #define LY_USE_TLS false
#elif LY_TEST_MODE == 1
  #define WIFI_SSID  "YOUR_HOME_WIFI"
  #define WIFI_PASS  "YOUR_HOME_WIFI_PASSWORD"
  #define MQTT_HOST  "your-broker.example.com"
  #define MQTT_PORT  8883
  #define MQTT_USER  "mqtt_username"
  #define MQTT_PASS  "mqtt_password"
  #define LY_USE_TLS true
#else
  #define WIFI_SSID  LY_AP_SSID
  #define WIFI_PASS  LY_AP_PASS
  #define MQTT_HOST  "192.168.4.1"
  #define MQTT_PORT  1883
  #define MQTT_USER  ""
  #define MQTT_PASS  ""
  #define LY_USE_TLS false
#endif
