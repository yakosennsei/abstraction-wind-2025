#!/bin/bash

HOST="192.168.***.***"

while true; do
    for i in $(seq -w 1 16); do
        TOPIC="motor/esp${i}/cmd"
        echo "send → $TOPIC"
        /usr/local/bin/mosquitto_pub -h "$HOST" -t "$TOPIC" -m "trigger"
        sleep 1
    done

    # 次のサイクルまで待つ（必要なら調整）
    sleep 15
done

