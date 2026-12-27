#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# log.sh [MINUTES]: reads the two temperatures and the fan's speed every 2 seconds (20 minutes) and changes nothing. Its lines are what model.py and replay.py take as LOG: seconds, sensor 1, sensor 2, the speed set, revolutions
cd /sys/devices/platform/temperatures || exit 1; echo "# $(tr -d '\0' < /proc/device-tree/model) $(uname -r); limits $(cat sensor1_limit) $(cat sensor2_limit); $(cat sensor1_location), $(cat sensor2_location); seconds, sensor 1, sensor 2, speed, revolutions"
n=$((${1:-20} * 30)); while [ $n -gt 0 ]; do read -r u _ < /proc/uptime; read -r a < sensor1_temperature; read -r b < sensor2_temperature; read -r f < sensor1_fan_speed; echo "$u $a $b $(echo "$f" | tr -d '()rpm')"; n=$((n - 1)); sleep 2; done
