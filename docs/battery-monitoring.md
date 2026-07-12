# Battery Monitoring

> **SUPERSEDED:** `modules/bms-node` shipped (JK BMS over BLE, live). The Pi-based
> paths in here are dead per the no-Pi pivot (`DECISIONS.md` §1). Shunt node scaffolded.

**Status:** Pinned — flesh out BMS compatibility chart, then build shunt node

## Scope
- "How much battery do I have left?" — universal van builder need
- Solar monitoring deliberately out of scope (Victron etc. already handle it)
- Inverter monitoring out of scope

## Path 1 — Smart BMS (batmon-ha)

For buyers with JK, Daly, JBD, Victron or similar BMS:

- **batmon-ha** runs on Pi, uses onboard Bluetooth — zero extra hardware
- Publishes SOC, voltage, current, cell voltages, temperature to MQTT
- Also writes directly to InfluxDB — logging is free
- Setup: install, enter BMS MAC address, select type, point at MQTT broker (~30 min)

**JK BMS specifically:**
- Bluetooth confirmed working via proprietary app
- batmon-ha replaces the app as data source
- Get MAC address from JK app device info screen

## Path 2 — LandYacht Shunt Node (no BMS)

For buyers with lead acid or budget lithium without a smart BMS:

- XIAO ESP32-C3 + INA226 current/voltage sensor (~$14 BOM)
- I2C wired, measures voltage and current simultaneously
- Calculates and publishes SOC
- Same node architecture — OTA, MQTT, same topic structure

## TODO
- [ ] Chart of BMSs that supply documented MQTT output
- [ ] Chart of commonly used van BMSs without data output
- [ ] Parts list for shunt node
- [ ] Assess lead acid SOC complexity vs lithium — hold if too complicated

## MQTT Topic Structure

```
landyacht/power/battery/soc        → 0–100 (%)
landyacht/power/battery/voltage    → volts
landyacht/power/battery/current    → amps
landyacht/power/battery/temp       → celsius
landyacht/power/battery/cell/[n]   → individual cell voltages
```

Same structure whether source is batmon-ha or LandYacht shunt node. Dashboard doesn't care which.

## Alerting (via Node-RED)
Tank alerting pattern applies here too:
```
landyacht/power/battery/soc < 20% → publish alert → phone notification
```
