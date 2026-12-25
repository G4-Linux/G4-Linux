#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Servers with the certificates of a folder, for certificate-purpose.sh: servers.py FOLDER < list
The list: "NAME CERTIFICATE KIND" in each line. KIND is tls (whatever both can), tls1.2, imap or smtp (STARTTLS), imaps or smtps, big (100 MB).
Writes "NAME PORT" for each to FOLDER/ports once all of them listen, and ends when its standard input does."""
import os, socket, ssl, sys, threading, hashlib

folder = sys.argv[1]
block = hashlib.shake_128(b"a large download").digest(1 << 20)


def serve(s, ctx, kind, name):
    while True:
        c, _ = s.accept()
        threading.Thread(target=one, args=(c, ctx, kind, name), daemon=True).start()


def read_line(c):
    q = b""
    while not q.endswith(b"\n"):
        d = c.recv(1)
        if not d:
            raise OSError("closed")
        q += d
    return q.strip()


def imap(c, tls):
    """as far as the password, which is never right; True: go on with TLS"""
    c.sendall(b"* OK IMAP4rev1 ready\r\n" if tls != "after" else b"")
    while True:
        tag, what = (read_line(c).split(None, 1) + [b""])[:2]
        what = what.upper()
        if what.startswith(b"CAPABILITY"):
            c.sendall(b"* CAPABILITY IMAP4rev1 %s\r\n" % (b"AUTH=PLAIN" if tls else b"STARTTLS LOGINDISABLED"))
        elif what.startswith(b"STARTTLS") and not tls:
            c.sendall(tag + b" OK go ahead\r\n")
            return True
        elif what.startswith((b"LOGIN", b"AUTHENTICATE")):
            c.sendall(tag + b" NO [AUTHENTICATIONFAILED] this far and no further\r\n")
            continue
        c.sendall(tag + b" OK done\r\n")


def smtp(c, tls):
    c.sendall(b"220 server.example.com ESMTP\r\n" if tls != "after" else b"")
    while True:
        what = read_line(c).upper()
        if what.startswith(b"EHLO"):
            c.sendall(b"250-server.example.com\r\n250 %s\r\n" % (b"AUTH PLAIN LOGIN" if tls else b"STARTTLS"))
        elif what.startswith(b"STARTTLS") and not tls:
            c.sendall(b"220 go ahead\r\n")
            return True
        elif what.startswith(b"AUTH"):
            c.sendall(b"535 5.7.8 this far and no further\r\n")
        else:
            c.sendall(b"250 yes\r\n")


def one(c, ctx, kind, name):
    try:
        c.settimeout(120)
        talk = {"imap": imap, "smtp": smtp, "imaps": imap, "smtps": smtp}.get(kind)
        if kind in ("imap", "smtp"):
            talk(c, None)
        t = ctx.wrap_socket(c, server_side=True)
        if talk:
            return talk(t, "after" if kind in ("imap", "smtp") else "first")
        q = b""
        while b"\r\n\r\n" not in q:
            d = t.recv(4096)
            if not d:
                return t.close()
            q += d
        if kind == "big":
            t.sendall(b"HTTP/1.0 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %d\r\n\r\n" % (100 << 20))
            for _ in range(100):
                t.sendall(block)
        else:
            t.sendall(b"HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n<!DOCTYPE html><title>%s</title><h1>%s</h1>" % (name.encode(), name.encode()))
        t.unwrap()
    except (OSError, ValueError):
        pass
    finally:
        c.close()


ports = []
for line in iter(sys.stdin.readline, "\n"):
    if not line:
        break
    name, cert, kind = line.split()
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(f"{folder}/{cert}.pem", f"{folder}/{cert}.key")
    if kind == "tls1.2":
        ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    s = socket.create_server(("127.0.0.1", 0), backlog=64)
    ports.append(f"{name} {s.getsockname()[1]}\n")
    threading.Thread(target=serve, args=(s, ctx, kind, name), daemon=True).start()
with open(folder + "/ports.new", "w") as f:
    f.writelines(ports)
os.rename(folder + "/ports.new", folder + "/ports")
sys.stdin.read()
