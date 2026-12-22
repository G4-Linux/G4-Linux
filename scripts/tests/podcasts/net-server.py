#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""For net-test: one port on this Mac that answers http and https alike (the first byte tells which).

  net-server.py PORTFILE CERTIFICATE KEY

/plain.xml: a feed. /sent-on.xml: over http, sent on to https at the same address. /to-plain.xml: sent on to the first.
/slow.xml, /endless.xml: whole the first time; then a few bytes at a time, or without end.
/two.xml: a feed with two episodes here, /small.mp3 (three seconds) and /large.mp3 (100 MB, half a minute)."""
import os, socket, ssl, sys, threading, time

portfile, cert, key = sys.argv[1:4]
tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
tls.load_cert_chain(cert, key)
asked = {}


def rss(name, n):
    items = "".join(f"<item><title>{name} {i}</title><guid>{name}{i}</guid><pubDate>Tue, {i + 1:02d} Dec 2026 10:00:00 +0000</pubDate>"
                    f"<enclosure url='http://localhost/{i}.mp3' type='audio/mpeg' length='1000'/></item>" for i in range(n))
    return f"<?xml version='1.0'?><rss version='2.0'><channel><title>{name}</title>{items}</channel></rss>".encode()


def serve(c):
    try:
        secure = c.recv(1, socket.MSG_PEEK) == b"\x16"
        if secure:
            c = tls.wrap_socket(c, server_side=True)
        req = b""
        while b"\r\n\r\n" not in req:
            d = c.recv(4096)
            if not d:
                return
            req += d
        path = req.split()[1].decode().split("?")[0]
        n = asked[path] = asked.get(path, 0) + 1

        def send(status, head, body=b""):
            c.sendall(f"HTTP/1.1 {status}\r\n{head}Content-Length: {len(body)}\r\nConnection: close\r\n\r\n".encode() + body)
        if path == "/sent-on.xml" and not secure:
            send("301 Moved Permanently", f"Location: https://localhost:{port}/sent-on.xml\r\n")
        elif path == "/to-plain.xml":
            send("302 Found", f"Location: http://localhost:{port}/plain.xml\r\n")
        elif path == "/slow.xml" and n > 1:
            b = rss("slow", 6)
            c.sendall(f"HTTP/1.1 200 OK\r\nContent-Type: application/rss+xml\r\nContent-Length: {len(b)}\r\nConnection: close\r\n\r\n".encode())
            for i in range(0, len(b), 12):
                c.sendall(b[i:i + 12])
                time.sleep(0.1)
        elif path == "/endless.xml" and n > 1:
            c.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/rss+xml\r\nConnection: close\r\n\r\n<rss version='2.0'><channel><title>endless</title>")
            while True:
                c.sendall(b" ")
                time.sleep(0.2)
        elif path == "/two.xml":
            b = rss("two", 2).replace(b"localhost/0.mp3", b"localhost:%d/small.mp3" % port).replace(b"localhost/1.mp3", b"localhost:%d/large.mp3" % port)
            send("200 OK", "Content-Type: application/rss+xml\r\n", b)
        elif path in ("/small.mp3", "/large.mp3"):
            piece, times = (10000, 30) if path == "/small.mp3" else (500000, 200)
            c.sendall(f"HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Length: {piece * times}\r\nConnection: close\r\n\r\n".encode())
            for _ in range(times):
                c.sendall(bytes(piece))
                time.sleep(0.1)
        else:
            send("200 OK", "Content-Type: application/rss+xml\r\n", rss(path.strip("/").split(".")[0], 5))
    except OSError:
        pass
    finally:
        c.close()


s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", 0))
s.listen(20)
port = s.getsockname()[1]
open(portfile + ".new", "w").write(str(port))
os.rename(portfile + ".new", portfile)
while True:
    c, _ = s.accept()
    threading.Thread(target=serve, args=(c,), daemon=True).start()
