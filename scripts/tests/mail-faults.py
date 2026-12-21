#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Mail servers that go wrong on purpose, for Mail's tests (apps/mail/test.c: faults, queue).

  mail-faults.py DIR IMAP_PORT      DIR has server.pem and server.key; IMAP_PORT is a good IMAPS server

SMTPS on 20466 (any name and password). The first recipient's name says what happens:
  ok            taken                        close    taken, and the connection closed without a word
  stall         taken, and never answered    slow     taken, answered after 3 s
  full          452 to the recipient         busy     451 after the message's end
  no            554 after the message's end  break    the connection closed in the middle of the message
IMAPS on 20994: passed on to IMAP_PORT, but while DIR/lose-append is there, the answer to an APPEND is
lost (and the file taken away): the server has done it, and the connection closes.
What happened goes in DIR/faults.log, a line each: "EVENT recipient message-id"; "TAKEN" is a message the
server has accepted: that's what the tests count."""
import os, re, socket, ssl, sys, threading, time

D, IMAP = sys.argv[1], int(sys.argv[2])
LOG = open(os.path.join(D, "faults.log"), "a", buffering=1)
ctx = ssl.create_default_context(ssl.Purpose.CLIENT_AUTH)
ctx.load_cert_chain(os.path.join(D, "server.pem"), os.path.join(D, "server.key"))
out = ssl.create_default_context()
out.check_hostname = False
out.verify_mode = ssl.CERT_NONE


def smtp(c):
    f = c.makefile("rwb", buffering=0)
    say = lambda s: f.write(s.encode() + b"\r\n")
    say("220 faults")
    to = None
    while True:
        l = f.readline()
        if not l:
            return
        u = l.strip().decode("utf-8", "replace")
        v = u.upper()
        if v.startswith("EHLO"):
            say("250-faults\r\n250 AUTH PLAIN")
        elif v.startswith("AUTH"):
            say("235 yes")
        elif v.startswith("MAIL"):
            to = None
            say("250 yes")
        elif v.startswith("RCPT"):
            who = re.search(r"<([^@>]*)", u).group(1)
            print("RCPT", who, "-", file=LOG)
            if who.startswith("full"):
                say("452 4.2.2 The mailbox is full")
            else:
                to = to or who
                say("250 yes")
        elif v == "DATA":
            if not to:
                say("503 no recipient")
                continue
            print("DATA", to, "-", file=LOG)
            say("354 go on")
            m = b""
            while True:
                l = f.readline()
                if not l:
                    print("GONE", to, "-", file=LOG)
                    return
                if l == b".\r\n":
                    break
                m += l
                if to.startswith("break"):
                    print("BROKE", to, "-", file=LOG)
                    return
            i = re.search(rb"(?im)^message-id: *(\S+)", m)
            i = i.group(1).decode() if i else "?"
            if to.startswith("busy") or to.startswith("no"):
                print("REFUSED", to, i, file=LOG)
                say("451 4.3.0 Try again later" if to.startswith("busy") else "554 5.7.1 Not wanted")
                continue
            print("TAKEN", to, i, file=LOG)
            if to.startswith("close"):
                return
            if to.startswith("stall"):
                time.sleep(3600)
            if to.startswith("slow"):
                time.sleep(3)
            say("250 taken")
            print("ANSWERED", to, i, file=LOG)
        elif v == "QUIT":
            say("221 bye")
            return
        else:
            say("250 yes")


def imap(c):
    s = out.wrap_socket(socket.create_connection(("127.0.0.1", IMAP)))
    tag = [None]
    flag = os.path.join(D, "lose-append")

    def up():
        try:
            while True:
                b = c.recv(65536)
                if not b:
                    break
                m = re.search(rb"(?m)^(\S+) APPEND ", b)
                if m:
                    tag[0] = m.group(1)
                s.sendall(b)
        except OSError:
            pass
        for x in (s, c):
            try:
                x.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    threading.Thread(target=up, daemon=True).start()
    while True:
        b = s.recv(65536)
        if not b:
            return
        if tag[0] and tag[0] + b" OK" in b and os.path.exists(flag):
            os.unlink(flag)
            print("LOST append -", file=LOG)
            return
        c.sendall(b)


def one(fn, c):
    try:
        t = ctx.wrap_socket(c, server_side=True)
        fn(t)
        t.shutdown(socket.SHUT_RDWR)
    except OSError:
        pass
    finally:
        c.close()


def serve(port, fn):
    l = socket.create_server(("127.0.0.1", port))
    while True:
        c, _ = l.accept()
        threading.Thread(target=one, args=(fn, c), daemon=True).start()


threading.Thread(target=serve, args=(20994, imap), daemon=True).start()
serve(20466, smtp)
