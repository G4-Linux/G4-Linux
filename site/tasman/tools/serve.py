#!/usr/bin/env python3
"""Serves a built site as its vercel.json says: headers, clean addresses, redirects, the 404 page. For looking and checking
on this computer only (127.0.0.1).   python3 serve.py FOLDER/public FOLDER/vercel.json PORT"""
import http.server
import json
import os
import re
import sys

root, conf, port = os.path.abspath(sys.argv[1]), json.load(open(sys.argv[2])), int(sys.argv[3])


def rx(src):
    return re.compile("^" + src.replace("(.*)", "\0").replace(".", r"\.").replace("\0", "(.*)") + "$")


DOT = bytes.fromhex("47494638396101000100800000000000ffffff21f90401000000002c00000000010001000002014400" "3b")


class H(http.server.SimpleHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    status = 200

    def __init__(self, *a, **k):
        super().__init__(*a, directory=root, **k)

    def end_headers(self):
        path = self.path.split("?")[0]
        seen = {}
        for h in [h for h in conf.get("headers", []) if "has" not in h]:
            if rx(h["source"]).match(path):
                for x in h["headers"]:
                    seen[x["key"]] = x["value"].replace("; upgrade-insecure-requests", "")      # (plain http here)
        for k, v in seen.items():
            self.send_header(k, v)
        super().end_headers()

    def redirect(self, to, code):
        self.send_response(code)
        self.send_header("Location", to)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def do_GET(self):
        path = self.path.split("?")[0].split("#")[0]
        for r in conf.get("redirects", []):
            if rx(r["source"]).match(path):
                return self.redirect(r["destination"], 308 if r.get("permanent", True) else 307)
        if conf.get("cleanUrls") and path.endswith(".html"):
            return self.redirect(re.sub(r"(/index)?\.html$", "", path) or "/", 308)
        if path == "/api/page":               # (the dot that counts a page on the real site; here it only comes)
            self.send_response(200)
            self.send_header("Content-Type", "image/gif")
            self.send_header("Content-Length", str(len(DOT)))
            self.end_headers()
            return self.wfile.write(DOT)
        f = os.path.join(root, path.lstrip("/"))
        if path != "/" and not os.path.isfile(f):
            if conf.get("cleanUrls") and os.path.isfile(f.rstrip("/") + ".html"):
                self.path = path.rstrip("/") + ".html"
            else:
                body = open(os.path.join(root, "404.html"), "rb").read()
                self.send_response(404)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                if self.command != "HEAD":
                    self.wfile.write(body)
                return
        if self.command == "HEAD":
            return super().do_HEAD()
        return super().do_GET()

    do_HEAD = do_GET

    def send_header(self, k, v):
        # (a header vercel.json sets for this path wins over the one guessed from the file's name)
        if k == "Content-type":
            for h in [h for h in conf.get("headers", []) if "has" not in h]:
                if rx(h["source"]).match(self.path.split("?")[0]) and any(x["key"] == "Content-Type" for x in h["headers"]):
                    return
        super().send_header(k, v)

    def log_message(self, *a):
        pass


http.server.ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
