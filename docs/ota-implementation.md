# OTA Implementation

**Applies to:** All 8 sensor nodes (XIAO ESP32-C3)
**Excludes:** TTGO T-Display (no OTA)

## Arduino IDE — One-Time Setup Per Node (via cable)
Tools → Partition Scheme → **"Minimal SPIFFS (1.9MB APP with OTA)"**

## Every Node Sketch — Required Changes

### 1. Includes
```cpp
#include <ArduinoOTA.h>
#include <HTTPUpdate.h>
```

### 2. In `setup()` after WiFi connects
```cpp
ArduinoOTA.setHostname("landyacht-NODENAME");
ArduinoOTA.setPassword("<LY_OTA_PASS from secrets.h>");
ArduinoOTA.onEnd([]() { ESP.restart(); });
ArduinoOTA.begin();
```

### 3. In `loop()` after `mqtt.loop()`
```cpp
ArduinoOTA.handle();
```

### 4. In MQTT callback
```cpp
if (String(topic) == "landyacht/ota/NODENAME") {
    String url = "";
    for (int i = 0; i < length; i++) url += (char)payload[i];
    performOTA(url);
}
```

### 5. Add above `setup()`
```cpp
void performOTA(String url) {
    mqtt.publish("landyacht/ota/status", "starting");
    WiFiClient client;
    t_httpUpdate_return ret = httpUpdate.update(client, url);
    if (ret == HTTP_UPDATE_FAILED)
        mqtt.publish("landyacht/ota/status", "failed");
}
```

## Node Reference

| Node | Hostname | OTA Topic |
|---|---|---|
| Temp A | `landyacht-tempa` | `landyacht/ota/tempa` |
| Temp B | `landyacht-tempb` | `landyacht/ota/tempb` |
| Temp C | `landyacht-tempc` | `landyacht/ota/tempc` |
| Temp D | `landyacht-tempd` | `landyacht/ota/tempd` |
| Tank Fresh | `landyacht-tankf` | `landyacht/ota/tankf` |
| Tank Grey | `landyacht-tankg` | `landyacht/ota/tankg` |
| Gyro | `landyacht-gyro` | `landyacht/ota/gyro` |
| Door Servo | `landyacht-door` | `landyacht/ota/door` |

## Pi — Flask Firmware Server (~30 lines)
Serves `.bin` files over HTTP on port 8080. Drop compiled binaries into firmware folder (Sketch → Export Compiled Binary in Arduino IDE).

Trigger an update:
```bash
mosquitto_pub -t "landyacht/ota/tempa" -m "http://192.168.1.100:8080/firmware/tempa.bin"
```

## Gyro Node — Additional Step (C3 rewrite)
```cpp
Wire.begin(6, 7);  // SDA=GPIO6, SCL=GPIO7 — add before mpu.begin()
```
