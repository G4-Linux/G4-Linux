#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A stand-in network scanner for Scan's tests: eSCL over HTTP on 127.0.0.1, and with --avahi an
Avahi of its own on the session bus (G4_SCAN_BUS=session) announcing it. It is stricter than
real ones about what it's sent, and says nothing about how any real scanner behaves.

  scanner.py PORT LOG [--avahi] [--quirk QUIRK]        (PORT 0: a free one; it's the first line it prints)
    whole      always sends the whole glass      busy   503 twice before a job, twice before a page
    localhost  calls itself localhost in the job's address
    empty/jam  the feeder                        gone   hangs up in the middle     deny  asks for a password
    crawl      a page that takes ten seconds, a little at a time
  and things that aren't scanners at all, or mean harm:
    silent     never answers                     drip   what it can do, a byte a second
    endless    what it can do, without end       dtd    with words that stand for more and more words
    away       sends you to another address      garbage  a page of noise
    giant      a page that says it's 65500 x 65500      huge   a page of 200 MB"""
import io, os, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import xml.etree.ElementTree as ET
from PIL import Image, ImageDraw, ImageFont

PORT, LOG = int(sys.argv[1]), open(sys.argv[2], "a", buffering=1)
QUIRK = sys.argv[sys.argv.index("--quirk") + 1] if "--quirk" in sys.argv else ""
S, P = "http://schemas.hp.com/imaging/escl/2011/05/03", "http://www.pwg.org/schemas/2010/12/sm"
W, H = 2550, 3508
state = {"job": None, "n": 0, "busy": 0}


def profile(res, modes=("BlackAndWhite1", "Grayscale8", "RGB24")):
    d = "".join(f"<scan:DiscreteResolution><scan:XResolution>{r}</scan:XResolution><scan:YResolution>{r}</scan:YResolution></scan:DiscreteResolution>" for r in res)
    m = "".join(f"<scan:ColorMode>{x}</scan:ColorMode>" for x in modes)
    return (f"<scan:SettingProfiles><scan:SettingProfile><scan:ColorModes>{m}</scan:ColorModes><scan:DocumentFormats>"
            "<pwg:DocumentFormat>application/pdf</pwg:DocumentFormat><pwg:DocumentFormat>image/jpeg</pwg:DocumentFormat>"
            "<scan:DocumentFormatExt>image/jpeg</scan:DocumentFormatExt></scan:DocumentFormats><scan:SupportedResolutions>"
            f"<scan:DiscreteResolutions>{d}</scan:DiscreteResolutions></scan:SupportedResolutions></scan:SettingProfile></scan:SettingProfiles>")


def caps(res, h=H):
    return f"<scan:MinWidth>16</scan:MinWidth><scan:MaxWidth>{W}</scan:MaxWidth><scan:MinHeight>16</scan:MinHeight><scan:MaxHeight>{h}</scan:MaxHeight>" + profile(res)


CAPS = (f'<?xml version="1.0" encoding="UTF-8"?><scan:ScannerCapabilities xmlns:scan="{S}" xmlns:pwg="{P}">'
        "<pwg:Version>2.63</pwg:Version><pwg:MakeAndModel>Example Office 100</pwg:MakeAndModel>"
        f"<scan:Platen><scan:PlatenInputCaps>{caps((75, 100, 200, 300, 600))}</scan:PlatenInputCaps></scan:Platen>"
        f"<scan:Adf><scan:AdfSimplexInputCaps>{caps((100, 200, 300), 4200)}</scan:AdfSimplexInputCaps>"
        f"<scan:AdfDuplexInputCaps>{caps((100, 200, 300), 4200)}</scan:AdfDuplexInputCaps></scan:Adf></scan:ScannerCapabilities>")


def sheet(n):
    """What lies on the glass: a letter with a photograph on it, at 100 dpi."""
    im = Image.new("RGB", (850, 1169), "white")
    d = ImageDraw.Draw(im)
    d.text((90, 90), "Garden notes" if n == 0 else f"Page {n}", fill="#223", font=ImageFont.load_default(34))
    for i in range(14):
        d.text((90, 170 + i * 24), "The beans went in on Sunday, and the first tomatoes are nearly ready." if i % 5 != 4 else "", fill="#333", font=ImageFont.load_default(16))
    for y in range(280):
        d.line((200, 560 + y, 640, 560 + y), fill=(90 + y // 4, 150 + y // 5, 220 - y // 3))
    d.ellipse((500, 590, 570, 660), fill="#ffd34d")
    d.polygon([(200, 840), (330, 690), (430, 780), (520, 700), (640, 840)], fill="#3c7a4a")
    return im


class Scanner(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, f, *a):
        LOG.write("%s %s\n" % (self.command, f % a))

    def give(self, code, body=b"", kind="text/xml", **head):
        self.send_response(code)
        for k, v in head.items():
            self.send_header(k, v)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def pour(self, kind, parts, length=None):
        """An answer in parts, until they end or nobody's reading."""
        self.close_connection = True
        self.send_response(200)
        self.send_header("Content-Type", kind)
        if length is not None:
            self.send_header("Content-Length", str(length))
        self.send_header("Connection", "close")
        self.end_headers()
        sent = 0
        try:
            for p in parts:
                self.wfile.write(p)
                sent += len(p)
        except OSError:
            LOG.write(f"HUNG UP after {sent >> 20} MB\n")

    def capabilities(self):
        def drip():
            for c in CAPS.encode():
                yield bytes((c,))
                time.sleep(1)
        def endless():
            yield CAPS.encode()[:200]
            while True:
                yield b" " * 65536
        if QUIRK == "silent":
            time.sleep(200)
        elif QUIRK == "drip":
            self.pour("text/xml", drip())
        elif QUIRK == "endless":
            self.pour("text/xml", endless())
        elif QUIRK == "away":
            self.give(302, Location=f"http://127.0.0.1:{PORT}/elsewhere")
        elif QUIRK == "dtd":
            words = "".join(f"<!ENTITY a{i} '{f'&a{i - 1};' * 10}'>" for i in range(1, 10))
            body = CAPS.replace("<scan:ScannerCapabilities", f"<!DOCTYPE x [<!ENTITY a0 'hahaha'>{words}]><scan:ScannerCapabilities").replace("Example Office 100", "&a9;")
            self.give(200, body.encode())
        else:
            self.give(200, CAPS.encode())

    def do_GET(self):
        if QUIRK == "deny":
            return self.give(401)
        if self.path == "/eSCL/ScannerCapabilities":
            return self.capabilities()
        if self.path == "/eSCL/ScannerStatus":
            adf = {"empty": "ScannerAdfEmpty", "jam": "ScannerAdfJam"}.get(QUIRK, "ScannerAdfLoaded" if not state["job"] or state["job"]["left"] else "ScannerAdfEmpty")
            return self.give(200, f'<scan:ScannerStatus xmlns:scan="{S}" xmlns:pwg="{P}"><pwg:Version>2.63</pwg:Version><pwg:State>Idle</pwg:State><scan:AdfState>{adf}</scan:AdfState></scan:ScannerStatus>'.encode())
        j = state["job"]
        if not j or self.path != f"/eSCL/ScanJobs/{j['id']}/NextDocument" or not j["left"]:
            return self.give(404)
        if QUIRK == "busy" and state["busy"] < 4:
            state["busy"] += 1
            return self.give(503)
        time.sleep(.4 if j["res"] < 150 else 1.2)
        j["left"] -= 1
        j["page"] += 1
        im = sheet(j["page"] if j["feeder"] else 0)
        x, y, w, h = (0, 0, W, H) if QUIRK == "whole" else j["area"]
        im = im.crop(tuple(v // 3 for v in (x, y, x + w, y + h))).resize((w * j["res"] // 300, h * j["res"] // 300), Image.BILINEAR)
        if j["mode"] != "RGB24":
            im = im.convert("L")
        if j["mode"] == "BlackAndWhite1":
            im = im.point(lambda v: 255 if v > 128 else 0)
        b = io.BytesIO()
        im.save(b, "JPEG", quality=85)
        b = b.getvalue()
        if QUIRK == "gone":
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Content-Length", str(len(b)))
            self.end_headers()
            self.wfile.write(b[:len(b) // 2])
            self.close_connection = True
            return
        LOG.write(f"PAGE {im.size} {im.mode}\n")
        if QUIRK == "garbage":
            b = b"\xff\xd8" + os.urandom(300000)
        elif QUIRK == "giant":
            at = b.index(b"\xff\xc0")
            b = b[:at + 5] + b"\xff\xdc\xff\xdc" + b[at + 9:]
        elif QUIRK == "huge":
            return self.pour("image/jpeg", (bytes(1 << 20) for _ in range(200)), 200 << 20)
        elif QUIRK == "crawl":
            return self.pour("image/jpeg", (time.sleep(.5) or b[i:i + len(b) // 20 + 1] for i in range(0, len(b), len(b) // 20 + 1)), len(b))
        self.give(200, b, "image/jpeg")

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        LOG.write(body.decode() + "\n")
        if QUIRK == "busy" and state["busy"] < 2:
            state["busy"] += 1
            return self.give(503)
        try:
            r = ET.fromstring(body)
            v = lambda n: r.find(".//{%s}%s" % n).text
            area = [int(v((P, k))) for k in ("XOffset", "YOffset", "Width", "Height")]
            assert self.path == "/eSCL/ScanJobs" and r.tag == "{%s}ScanSettings" % S
            assert area[0] >= 0 and area[1] >= 0 and area[2] >= 16 and area[3] >= 16 and area[0] + area[2] <= W and area[1] + area[3] <= 4200
            assert v((P, "ContentRegionUnits")) == "escl:ThreeHundredthsOfInches" and v((P, "DocumentFormat")) == "image/jpeg"
            res = int(v((S, "XResolution")))
            assert res == int(v((S, "YResolution"))) and res in (75, 100, 200, 300, 600)
            mode, src = v((S, "ColorMode")), v((P, "InputSource"))
            assert mode in ("RGB24", "Grayscale8", "BlackAndWhite1") and src in ("Platen", "Feeder")
        except Exception as e:
            LOG.write(f"REFUSED {e!r}\n")
            return self.give(409 if isinstance(e, AssertionError) else 400)
        feeder = src == "Feeder"
        both = feeder and r.find("{%s}Duplex" % S).text == "true"
        state["n"] += 1
        state["job"] = {"id": state["n"], "left": (4 if both else 3) if feeder else 1, "page": 0, "feeder": feeder, "area": area, "res": res, "mode": mode}
        host = "localhost" if QUIRK == "localhost" else f"127.0.0.1:{PORT}"
        self.give(201, Location=f"http://{host}/eSCL/ScanJobs/{state['n']}")

    def do_DELETE(self):
        state["job"] = None
        self.give(200)


def avahi():
    import dbus, dbus.lowlevel, dbus.service
    from dbus.mainloop.glib import DBusGMainLoop
    from gi.repository import GLib
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SessionBus()
    name = dbus.service.BusName("org.freedesktop.Avahi", bus)
    SB = "org.freedesktop.Avahi.ServiceBrowser"

    class Browser(dbus.service.Object):
        @dbus.service.signal(SB, "iisssu")
        def ItemNew(self, i, p, n, t, d, f): pass
        @dbus.service.method(SB)
        def Free(self): LOG.write("AVAHI browser freed\n")

    class Server(dbus.service.Object):
        n = 0
        @dbus.service.method("org.freedesktop.Avahi.Server", "iissu", "o")
        def ServiceBrowserNew(self, i, p, t, d, f):
            self.n += 1
            path = f"/Client1/ServiceBrowser{self.n}"
            b = Browser(name, path)
            if t == "_uscan._tcp":
                odd = dbus.lowlevel.SignalMessage(path, SB, "ItemNew")          # (one with a name too few first: it isn't looked at)
                odd.append(2, 0, "Odd", t, 0, signature="iissu")
                GLib.idle_add(lambda: (bus.send_message(odd), b.ItemNew(2, 0, "Example Office 100 [0A1B2C]", t, "local", 0)) and False)
            return dbus.ObjectPath(path)
        @dbus.service.method("org.freedesktop.Avahi.Server", "iisssiu", "iissssisqaayu")
        def ResolveService(self, i, p, n, t, d, ap, f):
            txt = [dbus.ByteArray(x) for x in (b"txtvers=1", b"rs=eSCL", b"ty=Example Office 100", b"is=platen,adf")]
            return (i, p, n, t, d, "example.local", 0, "127.0.0.1", dbus.UInt16(PORT), dbus.Array([dbus.Array([dbus.Byte(c) for c in x], "y") for x in txt], "ay"), dbus.UInt32(0))

    Server(name, "/")
    LOG.write("AVAHI here\n")
    GLib.MainLoop().run()


srv = ThreadingHTTPServer(("127.0.0.1", PORT), Scanner)
srv.daemon_threads = True
PORT = srv.server_port
print(PORT, flush=True)
if "--avahi" in sys.argv:
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    avahi()
else:
    srv.serve_forever()
