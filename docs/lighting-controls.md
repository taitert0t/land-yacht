# Lighting Controls

> **APPROACH SUPERSEDED:** the feature is still planned, but the Pi-centric approach
> below is superseded by the no-Pi doctrine — it will be a C3 node + MQTT when built.

**Status:** Pinned — zone names and final decisions TBD

## Current Setup (To Replace)
- Mi-Light RF router + proprietary power supplies
- FUT096 2.4GHz 4-zone RGBW touch remote — **keeper, non-negotiable**
- Single point of failure, discontinued hardware, proprietary protocol

## Target Architecture

```
FUT096 remote → (2.4GHz RF) → MiLight Hub node → PWM/RGBW output → 12V LED strips
                                      ↓
                               MQTT broker (Pi)
                                      ↓
                        CYD dashboard + web dashboard
```

## MiLight Hub Node
- Open source: **sidoh/esp8266_milight_hub** (ESP32/C3 compatible)
- Bridges Mi-Light proprietary RF to MQTT/HTTP
- Explicit FUT096 support built in
- Eliminates Mi-Light router entirely
- Remote works without Pi or WiFi for basic operation
- MQTT keeps dashboard in sync with actual light state

## LandYacht PWM Node (New Build)
- XIAO ESP32-C3 + logic-level MOSFET (IRLZ44N or similar) per channel
- Drives 12V LED strips directly
- 4–5 zones per node, second node if more needed
- Full 0–255 PWM dimming, smooth fade transitions
- OTA updates, same architecture as all nodes
- **Potential product** — "smart dimmer for van LED strips"

## Fallback Principle
Lighting must work without the Pi. PWM node holds last-known state in flash and responds to RF directly, publishing state changes to MQTT when WiFi available.

## MQTT Topic Structure
```
landyacht/light/[zone]/state          → "on" / "off"
landyacht/light/[zone]/brightness     → 0–255
landyacht/light/[zone]/color_temp     → 2700–6500K
landyacht/light/[zone]/color          → RGB values
```
Zones (TBD): `main`, `bed`, `cab`, `exterior`, `accent`

Mirrors Home Assistant and WLED topic structure — future HA integration effortless.

## Dashboard Integration
- **CYD:** LIGHTS subscreen — zone status, brightness
- **Web dashboard:** View-only Phase 1, control Phase 2
- Low risk control candidate — worst case a light turns on unexpectedly

## Still To Decide
- [ ] Final zone count and names for van layout
- [ ] MiLight Hub and PWM output — same node or separate?
- [ ] MOSFET selection — bare components or small PCB?
- [ ] Zigbee coordinator on Pi for IKEA STYRBAR support — worth it or overkill?
- [ ] RGB vs RGBW vs CCT strip per zone
