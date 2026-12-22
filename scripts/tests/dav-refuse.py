#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""In front of a test's CalDAV or CardDAV server: passes everything on, but while the file CONTROL has a line
"METHOD STATUS [WORD [WAIT]]" (as "PUT 403"), it answers that to that method itself: only where WORD is in the address or
in what's sent ("-": always), and with WAIT ("_" for a space) as Retry-After. Instead of a status, how a listing (207) goes
wrong: "empty" has nothing in it, "self" only the folder itself, "short" is that and a 507 (cut short), "cut" is the real
answer with its second half missing. Or "no-etag": the real answer, without its ETag. Or "meanwhile": the real answer, but
before it's given something else happens: the commands in the file CONTROL.meanwhile are run, once. What it was asked is counted
in CONTROL.count, a line each: the method, and which condition it had (If-Match, If-None-Match, or -).

    dav-refuse.py PORT SERVER-PORT CONTROL
"""
import http.client
import http.server
import os
import subprocess
import sys

port, server, control = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3]

SELF = ("<d:response><d:href>%s</d:href><d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype></d:prop>"
        "<d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>")
SHORT = "<d:response><d:href>%s</d:href><d:status>HTTP/1.1 507 Insufficient Storage</d:status></d:response>"


class Front(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def answer(self, status, body=b"", wait=""):
        self.send_response(status)
        if wait:
            self.send_header("Retry-After", wait.replace("_", " "))
        if body:
            self.send_header("Content-Type", "application/xml; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def handle_any(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        with open(control + ".count", "a") as f:
            f.write("%s %s\n" % (self.command, next((h for h in ("If-Match", "If-None-Match") if self.headers.get(h)), "-")))
        try:
            rules = [line.split() for line in open(control)]
        except OSError:
            rules = []
        cut = bare = meanwhile = False
        for method, status, word, wait in [(r + ["-", ""][len(r) - 2:])[:4] for r in rules if len(r) >= 2]:
            if method != self.command or not (word == "-" or word in self.path or word.encode() in body):
                continue
            if status == "cut":
                cut = True
            elif status == "no-etag":
                bare = True
            elif status == "meanwhile":
                meanwhile = os.path.exists(control + ".meanwhile")
            elif status.isdigit():
                return self.answer(int(status), wait=wait)
            else:
                inside = {"empty": "", "self": SELF % self.path, "short": (SELF + SHORT) % (self.path, self.path)}[status]
                return self.answer(207, ('<?xml version="1.0"?><d:multistatus xmlns:d="DAV:">%s</d:multistatus>' % inside).encode())
        c = http.client.HTTPConnection("127.0.0.1", server)
        c.request(self.command, self.path, body, {k: v for k, v in self.headers.items() if k.lower() != "accept-encoding"})
        r = c.getresponse()
        data = r.read()
        if meanwhile:
            os.rename(control + ".meanwhile", control + ".done")
            subprocess.run(["bash", control + ".done"])
        self.send_response(r.status)
        for k, v in r.getheaders():
            if k.lower() not in ("content-length", "transfer-encoding", "connection", "date", "server") + (("etag",) if bare else ()):
                self.send_header(k, v)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data[:len(data) // 2] if cut else data)
        self.close_connection |= cut

    do_GET = do_PUT = do_DELETE = do_OPTIONS = do_PROPFIND = do_REPORT = do_MKCOL = do_PROPPATCH = handle_any

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", port), Front).serve_forever()
