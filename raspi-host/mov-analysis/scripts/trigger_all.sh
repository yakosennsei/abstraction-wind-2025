#!/bin/bash

HOST="192.168.***.***"

while true; do
    for i in $(seq -w 1 36); do
        TOPIC="motor/esp${i}/cmd"
        echo "send ? $TOPIC"
        mosquitto_pub -h "$HOST" -t "$TOPIC" -m "trigger"

        sleep 1
    done

    # ??????????????????
    sleep 1
done

