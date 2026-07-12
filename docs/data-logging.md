# Data Logging — InfluxDB + Telegraf + Grafana

> **SUPERSEDED by `docs/logging-design.md`** (brain-native tiered logging, shipped in
> wroom fw 0.4.x). The Pi/InfluxDB/Grafana stack below is dead per the no-Pi pivot.

**Status:** Pinned — implement after core nodes are stable

## Stack (all free, all runs on Pi)

```
Sensor nodes → MQTT (Mosquitto) → Telegraf → InfluxDB → Grafana
                     ↓
               CYD dashboard
               Web dashboard
```

- **Mosquitto** — MQTT broker, unchanged
- **Telegraf** — listens to MQTT, writes to InfluxDB (bridge process)
- **InfluxDB v1** — time-series database (v1 chosen: lighter on Pi, better Grafana support, more van/RV docs)
- **Grafana** — browser-based dashboards, accessible via Tailscale on phone

## Decision: InfluxDB v1
Use v1 — lighter on Pi resources, Grafana integration more mature, every van/RV tutorial uses it. Migrate to v2 later if needed.

## Telegraf Config (~20 lines total)

```toml
[[inputs.mqtt_consumer]]
  servers = ["tcp://localhost:1883"]
  topics = [
    "landyacht/temp/#",
    "landyacht/tank/#",
    "landyacht/gyro/#",
    "landyacht/door/#",
  ]
  data_format = "value"
  data_type = "float"

[[outputs.influxdb_v2]]
  urls = ["http://localhost:8086"]
  token = "your-influxdb-token"
  organization = "landyacht"
  bucket = "van-data"
```

## What You Get
- Temperature trends over time
- Tank consumption rate (days of water per travel day)
- Battery behaviour (overnight low, solar recovery rate)
- Anomaly detection (erratic sensor shows up on graph immediately)
- Trip comparison

## Setup Time Estimate
| Task | Effort |
|---|---|
| Install InfluxDB + Telegraf on Pi | ~30 min |
| Write Telegraf config | ~30 min |
| Install Grafana | ~20 min |
| Build first Grafana dashboard | ~1–2 hrs |
| Accessible via Tailscale | 0 extra — just a URL |
