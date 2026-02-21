#!/bin/bash

BROKER="192.168.***.***"
TOPIC="motor/esp3/cmd"

/usr/bin/mosquitto_pub -h "$BROKER" -t "$TOPIC" -m "sweep"

echo "Sent: sweep"
