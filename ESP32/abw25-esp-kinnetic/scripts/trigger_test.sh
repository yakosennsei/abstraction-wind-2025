#!/bin/bash

/usr/local/bin/mosquitto_pub -h 192.168.***.*** -t motor/esp03/cmd -m trigger
