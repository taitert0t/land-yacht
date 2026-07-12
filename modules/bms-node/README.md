# BMS Node

XIAO ESP32-C3 node that reads a JK BMS (JK_B2A8S20P, hw V11A / sw V11.55, 8S
LiFePO4) over BLE and republishes battery data to MQTT for the dashboard.
Networking goes through the shared `LandYachtNet` library (non-blocking
WiFi/MQTT, LWT, heartbeat) — same pattern as every other node.

BLE runs on its own FreeRTOS task so a slow/blocking NimBLE `connect()`
never stalls WiFi/MQTT servicing, and vice versa.

The decode path is **hardcoded to JK02_32S** (correct for hw 11.x per the
JK compatibility table). On every connect the node sends a 0x97 device-info
request first. If the reported hardware version doesn't start with `"11"`,
the decode table is wrong for whatever is actually connected, so the node
sets `proto_ok:false` in the summary and **suppresses all numeric fields**
(no plausible-but-shifted garbage) — only the skeleton (`proto_ok`, `ble`,
`stale`, `bad_frames`) keeps publishing so the dashboard can show a
protocol-error state. A loud `WARNING` also goes to Serial.

## MQTT topics

Publishes:
- `landyacht/battery/bms` — every 5s. Summary JSON: `proto_ok, soc, volts,
  amps, watts, temp_t1, temp_t2, temp_mos, remain_ah, full_ah, cycles, soh,
  chg_en, dis_en, balancing, alarms[], ble ("up"/"down"), stale, bad_frames`.
  `proto_ok` is always present; when `false` the numeric fields and `alarms`
  are omitted entirely (see above). `bad_frames` counts CRC-valid frames
  rejected by the range sanity gates (volts 0-120, |amps| <= 600, soc 0-100,
  temps -60..200 C) — a growing value means the decode can't be trusted.
  Alarms array is capped at 8 entries so the payload always fits the
  484-byte payload budget (512B buffer minus MQTT header + topic; worst
  case measured at 450 bytes).
- `landyacht/battery/bms/cells` — every 30s, or immediately if delta cell
  voltage changes by more than 5mV. `{"mv":[...8 ints...],"delta_mv":N,
  "min":i,"max":i}`. **Contract:** `min`/`max` are 0-based indices into the
  published `mv` array (positions in the enabled-cell list), NOT absolute
  BMS cell-slot numbers — consume them as `mv[min]` / `mv[max]`.
  Suppressed while `proto_ok` is false.
- `landyacht/battery/bms/info` — retained, published once per BLE connect:
  `{"vendor","hw","sw"}`.
- `landyacht/<node>/status` — LandYachtNet's standard LWT online/offline.

Subscribes:
- `landyacht/battery/command` — plain-text (not JSON) payload:
  - `ble_pause` — disconnects BLE and stops rescanning for 5 minutes, so the
    owner's phone app can grab the BMS's single BLE client slot. Summary
    keeps publishing with `ble:"down"`.
  - `ble_resume` — reconnects immediately, cancelling any pause window.

## Config

Copy `src/secrets.example.h` to `src/secrets.h` (gitignored) and set:
- `LY_BMS_BLE_ADDR` — exact BLE MAC of the BMS, or `""` to scan by
  advertised-name prefix instead.
- `LY_BMS_NAME_PREFIX` — defaults to `"JK"`, matches all JK BMS naming.

WiFi/MQTT credentials come from the shared `shared/LandYachtNet/src/secrets.h`,
same as every other node — nothing BLE-specific lives there.

## First hardware bring-up checklist

1. Flash, open serial monitor at 115200 baud.
2. Confirm WiFi/MQTT come up (`landyacht/bms/status` → `online`).
3. Confirm a BLE device matching `LY_BMS_NAME_PREFIX` (or the configured MAC)
   is found within ~10s and the log shows `connected + subscribed`.
4. Watch for the device-info log line: `vendor=... hw=... sw=...`. Confirm
   `hw` starts with `11` — if you see the loud `WARNING` instead, the BMS
   isn't the expected hw V11A unit; the node will publish `proto_ok:false`
   and suppress all numeric fields. Stop and re-check `research §6`.
5. **Confirm `proto_ok:true` in the first summary** on
   `landyacht/battery/bms` — then confirm `soc`, `volts`, `amps` are
   plausible (e.g. ~24-29V pack voltage for 8S LiFePO4, SOC 0-100) and
   `bad_frames` stays at 0.
6. Watch `landyacht/battery/bms/cells` — confirm exactly 8 cell voltages,
   each ~2.5-3.65V, and no serial `WARNING: enabled-cell bitmask reports N
   cells, expected 8` (that would mean the pack's enabled-cell bitmask
   isn't what we assumed).
7. Publish `ble_pause` to `landyacht/battery/command`, confirm BLE
   disconnects (serial log + `ble:"down"` in the next summary) and that the
   JK phone app can now connect. Publish `ble_resume` (or wait 5 min),
   confirm the node reconnects.
8. Pull BMS BLE range/power off briefly — confirm `stale:true` appears in
   the summary after ~30s with no fresh data, and that the node recovers
   on its own once BLE comes back (10s scan/retry cadence).
