# LandYacht Brain (mock)

The brain is a **Docker stack**, not a specific board. It runs on your Mac for
development and the same `docker-compose.yml` later runs on a Pi Zero 2 W (or any
Linux box) in the van. Swapping brain hardware = running this stack somewhere new;
the nodes never change because they only know the broker's address.

## What's here now
- **broker** — Eclipse Mosquitto, the local MQTT broker that replaces HiveMQ Cloud.
  - `1883` — nodes connect here (plain MQTT, no TLS on the private network)
  - `9001` — MQTT over WebSockets, for the future phone/web dashboard

## Coming later (stubbed in docker-compose.yml)
- **logger** — subscribes to `landyacht/#`, stores history in SQLite (Phase 2)
- **web** — branded dashboard with charts + predictions (served over 9001)

## Run it

### Option A — Docker (the real thing)
```sh
brew install --cask docker     # one-time; then launch Docker Desktop once
cd brain
docker compose up -d
docker compose logs -f         # watch broker activity
```

### Option B — no Docker, just see data flow today
```sh
brew install mosquitto
/opt/homebrew/opt/mosquitto/sbin/mosquitto -c mosquitto/config/mosquitto.conf
```

## Point a node at this broker
In `shared/LandYachtNet/src/secrets.h`, set the dev broker to your Mac's LAN IP:
```c
#define MQTT_HOST  "192.168.x.x"   // your Mac's IP (run: ipconfig getifaddr en0)
#define MQTT_PORT  1883
#define LY_USE_TLS false
```
Then flash the node. Watch it arrive:
```sh
mosquitto_sub -h localhost -t 'landyacht/#' -v
```
