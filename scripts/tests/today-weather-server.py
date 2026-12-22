#!/usr/bin/env python3
"""A stand-in for MET Norway's forecast, for Today's tests: serves a saved forecast
(FIXTURE; "-" makes one up, two days from this hour) on 127.0.0.1:PORT, as MET does (Last-Modified, Expires, 304 to a matching
If-Modified-Since), and logs each request, with its User-Agent, to LOG.

    today-weather-server.py FIXTURE PORT LOG
"""
import email.utils
import http.server
import json
import math
import sys
import time

fixture, port, log = sys.argv[1], int(sys.argv[2]), sys.argv[3]


def made_up():
    hour = int(time.time()) // 3600 * 3600
    series = []
    for i in range(48):
        t = hour + i * 3600
        h = time.localtime(t).tm_hour
        sym = "partlycloudy_day" if 6 <= h < 20 else "fair_night"
        series.append({"time": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(t)),
                       "data": {"instant": {"details": {"air_temperature": round(17 + 6 * math.sin((h - 9) / 24 * 2 * math.pi), 1)}},
                                "next_1_hours": {"summary": {"symbol_code": sym}},
                                "next_6_hours": {"summary": {"symbol_code": sym}}}})
    return json.dumps({"type": "Feature", "properties": {"meta": {"units": {"air_temperature": "celsius"}},
                                                         "timeseries": series}}).encode()


body = made_up() if fixture == "-" else open(fixture, "rb").read()
modified = email.utils.formatdate(time.time() - 600, usegmt=True)


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        ims = self.headers.get("If-Modified-Since")
        with open(log, "a") as f:
            f.write("%d GET %s ua=%s ims=%s\n" % (time.time(), self.path, self.headers.get("User-Agent"), ims))
        if ims == modified:
            self.send_response(304)
            self.send_header("Expires", email.utils.formatdate(time.time() - 1, usegmt=True))
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Last-Modified", modified)
        # (already out of date: so only Today's own 30 minutes hold it back)
        self.send_header("Expires", email.utils.formatdate(time.time() - 1, usegmt=True))
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *a):
        pass


http.server.HTTPServer(("127.0.0.1", port), Handler).serve_forever()
