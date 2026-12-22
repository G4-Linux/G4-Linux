#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A small internet for Podcasts' tests: made-up shows with made-up artwork and tones for episodes, a directory to
search, and feeds that misbehave. Listens on this Mac only.

  podcast-server.py DIR [PORT]     DIR: what make-podcasts.sh made (NAME.png, tone.mp3); what's asked goes to DIR/asked.log
"""
import email.utils, hashlib, json, os, sys, time, urllib.parse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from xml.sax.saxutils import escape, quoteattr

DIR = sys.argv[1]
PORT = int(sys.argv[2]) if len(sys.argv) > 2 else 8765
HERE = f"http://127.0.0.1:{PORT}"
DAY = 86400
NOW = int(time.time())
SHOWS = {
    "harbour": ("Harbour Lights", "Moana Reid", "Stories from small ports: the ferries, the fog and the people who keep the lamps lit.",
                ["The Last Night Ferry", "Fog Signals", "A Lamp for Every Rock", "What the Tide Table Leaves Out", "Rope, Tar and Patience",
                 "The Pilot's Breakfast", "Low Water", "Names of the Winds"]),
    "kitchen": ("The Slow Kitchen", "Priya and Tom", "One dish an episode, with nothing hurried.",
                ["Bread on a Cold Morning", "Onions, Properly", "The Soup That Waits", "Salt", "Beans Without Fear"]),
    "orbit": ("Low Orbit", "Kit Lindqvist", "Satellites, and what they see.", ["Two Hundred Kilometres Up", "The Quiet Ones", "Falling, Slowly", "Ground Track"]),
    "margins": ("Notes in the Margin", "The Reading Room", "What readers have written in library books.", ["In Pencil", "A Reply, Forty Years Later", "Coffee Rings"]),
    "garden": ("Dirt Under the Nails", "Sefa Tui", "A garden through its year.", ["Compost Is a Verb", "Seeds You Forgot", "The War on Snails"]),
    "maths": ("Carry the One", "Ines Okafor", "Numbers, for people who left them behind at school.", ["Why Seven Is Awkward", "Nearly Pi", "The Birthday Problem"]),
    "night": ("Night Shift", "Radio Collective", "People who work while you sleep.", ["The Baker's Clock", "Runway Sweepers", "Lighthouse FM"]),
    "trains": ("Branch Line", "Hal Green", "Railways that nearly weren't.", ["A Station With No Town", "The Tuesday Train", "Points Failure"]),
}
NOTES = """<h3>In this episode</h3><p>We cross the strait on the <b>last night ferry</b> with the crew who have run it since 1987, and hear
why the timetable has a gap at 2:40.</p><ul><li>0:00 Casting off</li><li>0:20 The engine room</li><li>0:45 Breakfast at the wheel</li></ul>
<p>Read more on <a href="%s/show/harbour">the show's page</a>, or write to us.</p><script>alert('no')</script>
<img src="%s/pixel.gif?who=you" width="1" height="1"><p><img src="%s/art/harbour.png" alt="The ferry at its berth"></p>""" % (HERE, HERE, HERE)

state = {"extra": 0, "flaky": 0}
LOG = open(os.path.join(DIR, "asked.log"), "a", buffering=1)


def item(show, title, n, extra=""):
    when = email.utils.formatdate(NOW - (2 * n + sorted(SHOWS).index(show) % 3) * DAY - 3600 * n)
    mins = 60 if n % 2 else 90
    return (f"<item><title>{escape(title)}</title><guid isPermaLink=\"false\">{show}-{title}</guid><pubDate>{when}</pubDate>"
            f"<itunes:duration>{mins}</itunes:duration><description>{escape(NOTES if show == 'harbour' else '<p>' + title + ', and what came of it.</p>')}</description>"
            f"<link>{HERE}/show/{show}</link><enclosure url={quoteattr(f'{HERE}/audio/{show}-{n}.mp3?a=1&b=2')} type=\"audio/mpeg\" length=\"1\"/>{extra}</item>")


def feed(show):
    title, author, about, names = SHOWS[show]
    names = [f"Extra {i}" for i in range(state["extra"], 0, -1)] + names if show == "harbour" else names
    chapters = f"<podcast:chapters url=\"{HERE}/chapters.json\" type=\"application/json+chapters\"/>"
    items = "".join(item(show, t, i, chapters if t == "The Last Night Ferry" else "") for i, t in enumerate(names))
    return ("<?xml version=\"1.0\" encoding=\"UTF-8\"?><rss version=\"2.0\" xmlns:itunes=\"http://www.itunes.com/dtds/podcast-1.0.dtd\""
            " xmlns:podcast=\"https://podcastindex.org/namespace/1.0\"><channel>"
            f"<title>{escape(title)}</title><link>{HERE}/show/{show}</link><itunes:author>{escape(author)}</itunes:author>"
            f"<description>{escape(about)}</description><itunes:image href=\"{HERE}/art/{show}.png\"/>{items}</channel></rss>").encode()


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def send(self, code, body=b"", kind="text/plain", **head):
        self.send_response(code)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        for k, v in head.items():
            self.send_header(k.replace("_", "-"), v)
        self.end_headers()
        if self.command != "HEAD" and code != 304:
            self.wfile.write(body)
        LOG.write(f"{time.time():.1f} {code} {self.path} range={self.headers.get('Range', '-')} inm={self.headers.get('If-None-Match', '-')} "
                  f"agent={self.headers.get('User-Agent', '-')}\n")

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        parts = u.path.strip("/").split("/")
        if parts[0] == "feed" and parts[-1] in SHOWS:
            body = feed(parts[-1])
            tag = '"' + hashlib.md5(body).hexdigest() + '"'
            if self.headers.get("If-None-Match") == tag:
                return self.send(304, ETag=tag)
            return self.send(200, body, "application/rss+xml", ETag=tag)
        if parts[0] == "show" and parts[-1] in SHOWS:
            return self.send(200, f"<html><head><link rel=alternate type='application/rss+xml' href='/feed/{parts[-1]}'></head></html>".encode(), "text/html")
        if u.path == "/pixel.gif":
            return self.send(200, b"GIF89a", "image/gif")
        if parts[0] == "art":
            f = os.path.join(DIR, os.path.basename(u.path))
            return self.send(200, open(f, "rb").read(), "image/png") if os.path.exists(f) else self.send(404)
        if parts[0] == "absurd":                      # the rest of it is all but 2^63 bytes long
            a = int((self.headers.get("Range") or "bytes=0-").split("=")[1].split("-")[0])
            end = 2**63 - 2
            self.send_response(206)
            for k, v in (("Content-Type", "audio/mpeg"), ("ETag", '"tone"'), ("Content-Range", f"bytes {a}-{end}/{end + 1}"),
                         ("Content-Length", str(2**63 - 101)), ("Connection", "close")):
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(b"x" * 5000)
            self.close_connection = True
            LOG.write(f"{time.time():.1f} 206 {self.path} range={self.headers.get('Range', '-')}\n")
            return
        if parts[0] in ("audio", "slow"):
            data = open(os.path.join(DIR, "tone.mp3"), "rb").read()
            code, head, a = 200, {"Accept_Ranges": "bytes", "ETag": '"tone"'}, 0
            r = self.headers.get("Range")
            if r and r.startswith("bytes="):
                a, _, b = r[6:].partition("-")
                a, b = int(a), int(b) if b else len(data) - 1
                if a >= len(data):
                    return self.send(416)
                code, head["Content_Range"], data = 206, f"bytes {a}-{b}/{len(data)}", data[a:b + 1]
            if parts[0] == "slow" and not a:          # half of it, and the line goes dead
                self.send_response(200)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Accept-Ranges", "bytes")
                self.send_header("ETag", '"tone"')
                self.end_headers()
                self.wfile.write(data[:len(data) // 2])
                self.close_connection = True
                LOG.write(f"{time.time():.1f} CUT {self.path}\n")
                return
            return self.send(code, data, "audio/mpeg", **head)
        if u.path == "/chapters.json":
            return self.send(200, json.dumps({"version": "1.2.0", "chapters": [{"startTime": 0, "title": "Casting Off"},
                             {"startTime": 20, "title": "The Engine Room"}, {"startTime": 45, "title": "Breakfast at the Wheel"}]}).encode(), "application/json")
        if u.path == "/search.json":
            words = q.get("q", [""])[0].lower()
            return self.send(200, json.dumps([{"title": t, "author": a, "description": d, "url": f"{HERE}/feed/{k}", "scaled_logo_url": f"{HERE}/art/{k}.png"}
                             for k, (t, a, d, _) in SHOWS.items() if words in (t + a + d).lower()] + ([{"title": 5}, "x", {"url": "file:///etc/passwd", "title": "Bad"}]
                             if words == "the" else [])).encode(), "application/json")
        # Feeds that misbehave
        if u.path == "/moved":
            return self.send(301, Location="/feed/orbit")
        if u.path == "/round":
            return self.send(302, Location="/round")
        if u.path == "/tofile":
            return self.send(302, Location="file:///etc/passwd")
        if u.path == "/gone":
            return self.send(410)
        if u.path == "/busy":
            return self.send(503, Retry_After="7200")
        if u.path == "/page":
            return self.send(200, b"<html><body>Hello</body></html>", "text/html")
        if u.path == "/endless":
            self.send_response(200)
            self.send_header("Content-Type", "application/rss+xml")
            self.send_header("Connection", "close")
            self.end_headers()
            self.close_connection = True
            sent = 0
            try:
                self.wfile.write(b"<rss><channel><title>Endless</title><description>")
                while sent < 200 << 20:
                    self.wfile.write(b"x" * 65536)
                    sent += 65536
            except OSError:
                pass
            LOG.write(f"{time.time():.1f} ENDLESS sent={sent}\n")
            return
        if u.path == "/newguids":                     # the same episodes under new names each time
            body = feed("trains").replace(b'">trains-', f'">{time.time()}-'.encode())
            return self.send(200, body, "application/rss+xml")
        if u.path == "/more":
            state["extra"] += 1
            return self.send(200)
        self.send(404)

    do_HEAD = do_GET


ThreadingHTTPServer(("127.0.0.1", PORT), Handler).serve_forever()
