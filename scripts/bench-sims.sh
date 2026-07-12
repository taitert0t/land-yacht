#!/bin/bash
# Land Yacht bench: fake temp/water publishers for topics with no real node yet.
# Run on the Mac: ./scripts/bench-sims.sh [broker-ip]   (Ctrl-C to stop)
# If the CYD's temp/water tiles go blank on the bench, this probably isn't running.
# Broker default = the brain (wroom). Old Mac-broker era used 127.0.0.1.
BROKER="${1:-192.168.8.156}"
PUB=$(command -v mosquitto_pub || echo /opt/homebrew/bin/mosquitto_pub)
echo "bench sims -> $BROKER (Ctrl-C to stop)"
while true; do
  $PUB -h "$BROKER" -t landyacht/temp/inside  -m '{"avg_c":20.5}'
  $PUB -h "$BROKER" -t landyacht/temp/outside -m '{"c":11.0}'
  $PUB -h "$BROKER" -t landyacht/temp/battery -m '{"c":25.0}'
  $PUB -h "$BROKER" -t landyacht/water/fresh  -m '{"pct":10}'
  $PUB -h "$BROKER" -t landyacht/water/gray   -m '{"pct":90}'
  $PUB -h "$BROKER" -t landyacht/system/heartbeat -m '{"node":"temp","fw":"sim","uptime_s":0,"rssi":-55,"ip":"0.0.0.0"}'
  $PUB -h "$BROKER" -t landyacht/system/heartbeat -m '{"node":"water","fw":"sim","uptime_s":0,"rssi":-50,"ip":"0.0.0.0"}'
  sleep 25
done
