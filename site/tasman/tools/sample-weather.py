#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A fine day in Nelson for the picture of the panel at the right: the forecast as the desktop keeps MET Norway's in
~/.cache/g4linux, so that nobody is asked for one.   sample-weather.py HOME NOW (seconds, by the pictures' clock)"""
import datetime as dt
import json
import os
import sys

home, now = sys.argv[1], int(sys.argv[2])
cache, conf = home + "/.cache/g4linux", home + "/.config/g4linux"
os.makedirs(cache, exist_ok=True)
os.makedirs(conf, exist_ok=True)
hour = dt.datetime.fromtimestamp(now, dt.timezone(dt.timedelta(hours=13))).replace(minute=0, second=0) - dt.timedelta(hours=1)
TEMPS = [18, 19, 20, 22, 23, 24, 24, 23, 22, 21, 19, 18, 16, 15, 14]
SKY = ["clearsky_day"] * 9 + ["fair_day", "fair_day", "partlycloudy_day"] + ["clearsky_night"] * 3
series = [{"time": (hour + dt.timedelta(hours=i)).astimezone(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
           "data": {"instant": {"details": {"air_temperature": float(TEMPS[i % 15])}},
                    "next_1_hours": {"summary": {"symbol_code": SKY[i % 15]}, "details": {}}}} for i in range(48)]
with open(cache + "/weather.json", "w") as f:
    json.dump({"type": "Feature", "properties": {"timeseries": series}}, f)
with open(cache + "/weather.ini", "w") as f:
    f.write("[Weather]\nplace=Nelson\nfetched=%d\nexpires=%d\nlast-modified=\n" % (now - 300, now + 10000))
with open(conf + "/today.ini", "w") as f:
    f.write("[Today]\nwidgets=weather;calendar;clock;reminders;\nhidden=\nweather-place=Nelson\nfahrenheit=false\n"
            "clocks=Sydney;London;New York;Tokyo;\n")
