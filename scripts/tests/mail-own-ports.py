#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# Make-believe mail servers for mail-own-ports.sh, each on a port of its own: TLS from the start, STARTTLS, or no secure
# connection at all; and one with STARTTLS whose certificate nobody signed. The password is "test".
#   mail-own-ports.py CERT KEY BADCERT BADKEY: prints "NAME PORT" for each, then serves until its input ends
import base64, socket, ssl, sys, threading


def ctx(c, k):
    x = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    x.load_cert_chain(c, k)
    return x


good, bad = ctx(sys.argv[1], sys.argv[2]), ctx(sys.argv[3], sys.argv[4])
heard = []                                     # a password said in the clear, if ever one is


def right(b64):
    return base64.b64decode(b64).split(b"\0")[-1] == b"test"


def imap(s, how, x):
    f, tls = s.makefile("rwb", 0), how == "tls"
    caps = lambda: "IMAP4rev1 SASL-IR AUTH=PLAIN AUTH=LOGIN" if tls else "IMAP4rev1 LOGINDISABLED" + (" STARTTLS" if how == "starttls" else "")
    f.write(("* OK [CAPABILITY %s] ready\r\n" % caps()).encode())
    while line := f.readline():
        w = line.split()
        tag, verb = w[0].decode(), w[1].upper().decode()
        if verb == "CAPABILITY":
            f.write(("* CAPABILITY %s\r\n%s OK done\r\n" % (caps(), tag)).encode())
        elif verb == "STARTTLS" and how == "starttls" and not tls:
            f.write(("%s OK go\r\n" % tag).encode())
            s = x.wrap_socket(s, server_side=True)
            f, tls = s.makefile("rwb", 0), True
        elif verb in ("AUTHENTICATE", "LOGIN"):
            if not tls:
                heard.append(line)
            ok = right(w[3]) if verb == "AUTHENTICATE" and len(w) > 3 else b"test" in line
            f.write(("%s %s\r\n" % (tag, "OK in" if ok else "NO [AUTHENTICATIONFAILED] wrong password")).encode())
        elif verb == "LOGOUT":
            f.write(("* BYE\r\n%s OK bye\r\n" % tag).encode())
            return
        else:
            f.write(("%s OK\r\n" % tag).encode())


def smtp(s, how, x):
    f, tls = s.makefile("rwb", 0), how == "tls"
    f.write(b"220 test ESMTP\r\n")
    while line := f.readline():
        w = line.split()
        verb = w[0].upper().decode() if w else ""
        if verb == "EHLO":
            f.write(b"250-test\r\n" + (b"250-AUTH PLAIN LOGIN\r\n" if tls else b"250-STARTTLS\r\n" if how == "starttls" else b"") + b"250 SIZE 1000\r\n")
        elif verb == "STARTTLS" and how == "starttls" and not tls:
            f.write(b"220 go\r\n")
            s = x.wrap_socket(s, server_side=True)
            f, tls = s.makefile("rwb", 0), True
        elif verb == "AUTH":
            if not tls:
                heard.append(line)
            f.write(b"235 in\r\n" if len(w) > 2 and right(w[2]) else b"535 5.7.8 wrong password\r\n")
        elif verb == "QUIT":
            f.write(b"221 bye\r\n")
            return
        else:
            f.write(b"250 ok\r\n")


def one(c, talk, how, x):
    try:
        talk(x.wrap_socket(c, server_side=True) if how == "tls" else c, how, x)
    except (OSError, IndexError, ValueError):
        pass
    finally:
        c.close()


def serve(l, talk, how, x):
    while True:
        c, _ = l.accept()
        threading.Thread(target=one, args=(c, talk, how, x), daemon=True).start()


for name, talk in ("imap", imap), ("smtp", smtp):
    for how, x in ("tls", good), ("starttls", good), ("plain", good), ("badcert", bad):
        l = socket.create_server(("127.0.0.1", 0))
        threading.Thread(target=serve, args=(l, talk, "starttls" if how == "badcert" else how, x), daemon=True).start()
        print(name + "-" + how, l.getsockname()[1], flush=True)
sys.stdin.read()
print("in the clear:", len(heard), flush=True)
