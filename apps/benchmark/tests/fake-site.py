#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A stand-in for G4 Linux's website, for tests of sending: fake-site.py FOLDER. Its port is in FOLDER/port. Each request is a line in FOLDER/asked, and
what came with it is in FOLDER/1, 2, ... as it came. FOLDER/answer says how it answers: ok (or no file), an HTTP status, nonsense, slow or nothing."""
import http.server, os, sys, time
d = sys.argv[1]; n = 0


class Site(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        global n
        n += 1
        got = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        with open("%s/%d" % (d, n), "wb") as f: f.write(got)
        with open(d + "/asked", "a") as f: print(self.command, self.path, dict(self.headers), file=f)
        how = open(d + "/answer").read().strip() if os.path.exists(d + "/answer") else "ok"
        if how == "nothing": return self.connection.close()
        if how == "slow": time.sleep(3)
        code, body = (int(how), b'{"error":"its day isn\'t right"}') if how.isdigit() else (200, b"<html>" if how == "nonsense" else b'{"id":"B-2026-12-25-0a1b2c3d"}')
        self.send_response(code)
        if 300 <= code < 400: self.send_header("Location", "http://127.0.0.1:%d/elsewhere" % self.server.server_address[1])
        self.send_header("Content-Length", str(len(body))); self.end_headers(); self.wfile.write(body)
    do_GET = do_POST
    def log_message(self, *a): pass


s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
with open(d + "/port", "w") as f: f.write(str(s.server_address[1]))
s.serve_forever()
