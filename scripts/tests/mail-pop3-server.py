#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# A make-believe POP3 server that can go wrong in every way a real one does, for mail-pop3.sh; and what else an account needs
# beside it: somebody to send to (SMTP), and the settings of a few made-up domains (HTTPS).
#   mail-pop3-server.py DIR      prints "NAME PORT" for each: pops (TLS at once), pop (STLS), bare (no TLS at all), badcert,
#                                imaps, smtp, web; then serves until its input ends
# In DIR: s.pem s.key b.pem b.key the certificates; box/ the mailbox, a file for each message, "00001,NAME" (NAME: its UIDL);
# conf, read anew for every connection, one line for each thing that's different from a good server:
#   no-capa no-stls no-uidl no-top no-user no-plain pipelining xoauth2 apop      what it offers
#   delay N          LOGIN-DELAY
#   cut N            hangs up after N bytes of its own (counted from the beginning, inside TLS)
#   bytewise         one byte at a time            slow MS      so long before each answer
#   locked TEXT      the mailbox can't be opened: -ERR TEXT      refuse TEXT   it's the name or password
#   names PREFIX     other UIDLs, all of them      names-are-numbers            a message's UIDL is its number (used again)
#   names-twice      all UIDLs are the same        garbage      lines without sense among UIDL's and LIST's
#   bare-lf          all lines end in LF           stuff-crlf   dots are only doubled after CR LF        no-stuff   never
#   raw-end          no CR LF is put before the last dot (a message that ends in LF: "text LF . CR LF")
#   broken N         message N can't be read: -ERR               empty N       ...or comes as nothing
#   short N          message 1 comes with only N % of it, and a proper end      stat N    STAT claims N messages
#   short-all N      ...and so does every message
#   quit-cut         QUIT isn't answered                         quit-err      QUIT: -ERR                 no-sizes      LIST: -ERR
#   lf-sizes         LIST counts a line end as one byte          extra-end     one more CR LF than there is after each message
#   more N           LIST says N bytes more than there are       exact NAME    ...but not of this message (its UIDL)
#   hide N           the last N messages aren't there            shift N       each has the UIDL of the one N further on
#   drop N           UIDL leaves every Nth out
#   imap WHAT        the IMAP server beside it: ok; "NO [INUSE] text" and the like as the answer to a sign-in; bye; hangs-up
#   many N           N messages that aren't files, "m00000001" and so on
# It removes what it's told to, as real ones do, and "deleted" gets a line for each: Mail never says that.
# log: what was said to it, without passwords. The password is "Ruru at midnight 7"; the token "made-up-token".
import base64, hashlib, os, re, socket, ssl, sys, threading, time

D = sys.argv[1]
PASS, TOKEN, STAMP = b"Ruru at midnight 7", b"made-up-token", b"<1234.5678@pop.example.invalid>"
busy, guard, logging = set(), threading.Lock(), threading.Lock()


def ctx(name):
    x = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    x.load_cert_chain(f"{D}/{name}.pem", f"{D}/{name}.key")
    x.num_tickets = 0
    return x


good, bad = ctx("s"), ctx("b")


def log(*what):
    with logging, open(f"{D}/log", "a") as f:
        print(*what, file=f)


def conf():
    try:
        lines = open(f"{D}/conf", encoding="utf-8").read().splitlines()
    except FileNotFoundError:
        lines = []
    return {l.split(" ", 1)[0]: (l.split(" ", 1) + [""])[1] for l in lines if l}


class Cut(Exception):
    pass


class Talk:
    def __init__(self, s, how):
        self.how, self.c, self.sent, self.tls = how, conf(), 0, False
        self.s = s
        if how == "pops":
            self.encrypt(good)

    def encrypt(self, x):
        self.s, self.tls = x.wrap_socket(self.s, server_side=True), True
        self.f = None

    def out(self, b, wait=True):
        if wait and "slow" in self.c:
            time.sleep(int(self.c["slow"]) / 1000)
        if "bare-lf" in self.c:
            b = b.replace(b"\r\n", b"\n")
        cut = int(self.c.get("cut", -1))
        over = 0 <= cut < self.sent + len(b)
        if over:
            b = b[:cut - self.sent]
        self.sent += len(b)
        if "bytewise" in self.c:
            for i in range(len(b)):
                self.s.sendall(b[i:i + 1])
        elif b:
            self.s.sendall(b)
        if over:
            raise Cut

    def line(self):
        if self.f is None:
            self.f = self.s.makefile("rb")
        l = self.f.readline()
        if not l:
            raise Cut
        return l.rstrip(b"\r\n")


def stuffed(raw, c):
    if "raw-end" not in c and not raw.endswith(b"\r\n"):
        raw += b"\r\n"
    if "no-stuff" in c:
        return raw
    if "stuff-crlf" in c:
        return (b"." if raw[:1] == b"." else b"") + raw.replace(b"\r\n.", b"\r\n..")
    return re.sub(rb"(\A|\n)\.", rb"\1..", raw)


class Box:
    def __init__(self, c):
        self.c, self.gone = c, set()
        self.many = int(c.get("many", 0))
        self.files = sorted(os.listdir(f"{D}/box")) if not self.many else []
        self.files = self.files[:max(0, len(self.files) - int(c.get("hide", 0)))]
        self.n = self.many or len(self.files)

    def raw(self, i):
        if self.many:
            return (f"From: Tui {i} <tui{i}@example.invalid>\r\nSubject: number {i}\r\nMessage-ID: <many{i}@example.invalid>\r\n"
                    f"Date: Fri, 01 May 2026 10:{i // 60 % 60:02}:{i % 60:02} +0000\r\n\r\n" + "words of no weight " * 20 + "\r\n").encode()
        return open(f"{D}/box/{self.files[i - 1]}", "rb").read()

    def size(self, i):
        if self.many:
            return len(self.raw(i))
        raw = self.raw(i)
        if "lf-sizes" in self.c:
            return len(raw) - raw.count(b"\r\n")
        more = 0 if self.c.get("exact") == self.files[i - 1].split(",", 1)[1] else int(self.c.get("more", 0))
        return len(raw) + (0 if raw.endswith(b"\r\n") else 2) + more

    def name(self, i):
        if "names-twice" in self.c:
            return "the-same"
        if "names-are-numbers" in self.c:
            return str(i)
        if "shift" in self.c and not self.many:
            i = (i - 1 + int(self.c["shift"])) % len(self.files) + 1
        return self.c.get("names", "") + (f"m{i:08}" if self.many else self.files[i - 1].split(",", 1)[1])

    def left(self):
        return [i for i in range(1, self.n + 1) if i not in self.gone]

    def finish(self):
        for i in self.gone:
            if not self.many:
                os.unlink(f"{D}/box/{self.files[i - 1]}")


def pop(s, how):
    t = Talk(s, how)
    c, box, user, mine = t.c, None, "", False
    log("CONNECT", how)
    try:
        t.f = None
        t.out(b"+OK ready " + (STAMP if "apop" in c else b"") + b"\r\n")
        while True:
            l = t.line()
            w = l.split(b" ")
            verb, arg = w[0].upper().decode("latin-1"), b" ".join(w[1:])
            if not t.tls and (verb in ("USER", "PASS", "AUTH", "APOP")):
                log("IN THE CLEAR", verb)
            log("%s%s" % (verb, "" if verb in ("PASS", "APOP", "USER") else " " + arg.decode("latin-1")))
            offers = [o for o, no in (("USER", "no-user"), ("TOP", "no-top"), ("UIDL", "no-uidl")) if no not in c]
            sasl = [m for m, yes in (("PLAIN", "no-plain" not in c), ("XOAUTH2", "xoauth2" in c)) if yes]

            def enter(right):
                nonlocal box, mine
                if not right or "refuse" in c:
                    return t.out(("-ERR %s\r\n" % (c.get("refuse") or "[AUTH] wrong name or password")).encode())
                if "locked" in c:
                    return t.out(("-ERR %s\r\n" % c["locked"]).encode())
                # (the last visit's thread may not have gone yet)
                for _ in range(40):
                    with guard:
                        if D not in busy:
                            busy.add(D)
                            mine = True
                    if mine:
                        break
                    time.sleep(.05)
                else:
                    return t.out(b"-ERR [IN-USE] another visit is going on\r\n")
                box = Box(c)
                t.out(b"+OK in\r\n")

            if verb == "QUIT":
                if box and "quit-err" in c:
                    log("QUIT refused")
                    return t.out(b"-ERR some messages weren't removed\r\n")
                if box:
                    box.finish()
                if "quit-cut" in c:
                    return
                return t.out(b"+OK bye\r\n")
            elif verb == "CAPA" and "no-capa" not in c:
                t.out(b"+OK\r\n" + "".join(x + "\r\n" for x in offers).encode() + b"RESP-CODES\r\n" +
                      (b"PIPELINING\r\n" if "pipelining" in c else b"") + (b"SASL " + " ".join(sasl).encode() + b"\r\n" if sasl and t.tls else b"") +
                      (b"LOGIN-DELAY %d\r\n" % int(c["delay"]) if "delay" in c else b"") +
                      (b"STLS\r\n" if how in ("pop", "badcert") and not t.tls and "no-stls" not in c else b"") + b".\r\n")
            elif verb == "STLS" and how in ("pop", "badcert") and not t.tls:
                t.out(b"+OK go\r\n")
                t.encrypt(bad if how == "badcert" else good)
            elif verb == "USER" and "no-user" not in c and not box:
                user = arg
                t.out(b"+OK\r\n")
            elif verb == "PASS" and user and not box:
                enter(arg == PASS)
            elif verb == "APOP" and "apop" in c and not box:
                enter(w[-1].decode() == hashlib.md5(STAMP + PASS).hexdigest())
            elif verb == "AUTH" and arg.decode() in sasl and not box:
                t.out(b"+ \r\n")
                said = base64.b64decode(t.line())
                if arg == b"PLAIN":
                    enter(said.split(b"\0")[-1] == PASS)
                elif b"auth=Bearer " + TOKEN + b"\1" in said:
                    enter(True)
                else:
                    t.out(b"+ " + base64.b64encode(b'{"status":"400"}') + b"\r\n")
                    t.line()
                    t.out(b"-ERR [AUTH] no\r\n")
            elif not box:
                t.out(b"-ERR not known\r\n")
            elif verb == "STAT":
                t.out(b"+OK %d %d\r\n" % (int(c.get("stat", len(box.left()))), sum(box.size(i) for i in box.left()) if not box.many else 700 * box.n))
            elif verb in ("UIDL", "LIST") and not arg and ("no-uidl" not in c or verb == "LIST") and ("no-sizes" not in c or verb == "UIDL"):
                what = [f"{i} {box.name(i) if verb == 'UIDL' else box.size(i)}\r\n" for i in box.left() if verb == "LIST" or "drop" not in c or i % int(c["drop"])]
                if "garbage" in c:
                    what = ["what is this\r\n", "0 zero\r\n", "-4 less\r\n", "99999999999999 far\r\n", "7\r\n", "\r\n"] + what + ["1 again\r\n"]
                t.out(b"+OK\r\n" + "".join(what).encode() + b".\r\n")
            elif verb in ("RETR", "TOP") and w[1].isdigit() and int(w[1]) in box.left() and (verb == "RETR" or "no-top" not in c):
                i = int(w[1])
                if c.get("broken") == str(i):
                    t.out(b"-ERR can't read it\r\n")
                    continue
                raw = b"" if c.get("empty") == str(i) else box.raw(i)
                if verb == "RETR" and ("short-all" in c or ("short" in c and i == 1)):
                    raw = raw[:len(raw) * int(c.get("short-all", c.get("short"))) // 100]
                if verb == "TOP":
                    raw = raw.split(b"\r\n\r\n", 1)[0] + b"\r\n\r\n"
                t.out(b"+OK\r\n")
                t.out((stuffed(raw, c) if raw else b"") + (b"\r\n" if "extra-end" in c else b"") + b".\r\n", False)
            elif verb == "DELE" and w[1].isdigit() and int(w[1]) in box.left():
                with open(f"{D}/deleted", "a") as f:
                    print(l.decode("latin-1"), file=f)
                box.gone.add(int(w[1]))
                t.out(b"+OK\r\n")
            elif verb == "NOOP":
                t.out(b"+OK\r\n")
            elif verb == "RSET":
                box.gone.clear()
                t.out(b"+OK\r\n")
            else:
                t.out(b"-ERR no\r\n")
    except Cut:
        log("CUT", t.sent)
    finally:
        log("SENT", t.sent)
        if mine:
            with guard:
                busy.discard(D)
        s = t.s
        try:
            s.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        s.close()


def imap(s, how):
    """Just enough to sign in, or not."""
    what = conf().get("imap", "ok")
    s = good.wrap_socket(s, server_side=True)
    f = s.makefile("rwb", 0)
    if what == "hangs-up":
        return
    f.write(b"* BYE too many at once\r\n" if what == "bye" else b"* OK [CAPABILITY IMAP4rev1] ready\r\n")
    while what != "bye" and (line := f.readline()):
        w = line.split()
        log("IMAP", w[1].decode())
        if w[1] in (b"LOGIN", b"AUTHENTICATE") and what != "ok":
            f.write(w[0] + b" " + what.encode() + b"\r\n")
        else:
            f.write((b"* CAPABILITY IMAP4rev1\r\n" if w[1] == b"CAPABILITY" else b"") + w[0] + b" OK done\r\n")


def smtp(s, how):
    s = good.wrap_socket(s, server_side=True)
    f = s.makefile("rwb", 0)
    f.write(b"220 test ESMTP\r\n")
    while line := f.readline():
        w = line.split()
        verb = w[0].upper().decode() if w else ""
        if verb == "EHLO":
            f.write(b"250-test\r\n250-AUTH PLAIN\r\n250 SIZE 10000000\r\n")
        elif verb == "AUTH":
            f.write(b"235 in\r\n" if base64.b64decode(w[2]).split(b"\0")[-1] == PASS else b"535 5.7.8 no\r\n")
        elif verb == "DATA":
            f.write(b"354 go on\r\n")
            m = b""
            while (l := f.readline()) != b".\r\n":
                m += l
            open(f"{D}/sent", "ab").write(m)
            f.write(b"250 ok\r\n")
        elif verb == "QUIT":
            f.write(b"221 bye\r\n")
            return
        else:
            f.write(b"250 ok\r\n")


def web(s, how):
    """The settings of a domain: GET /DOMAIN, from the file web/DOMAIN."""
    s = good.wrap_socket(s, server_side=True)
    f = s.makefile("rwb", 0)
    path = f.readline().split()[1].decode().lstrip("/")
    while f.readline().strip():
        pass
    try:
        b = open(f"{D}/web/{os.path.basename(path)}", "rb").read()
        f.write(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n" % len(b) + b)
    except OSError:
        f.write(b"HTTP/1.1 404 No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n")


def one(c, talk, how):
    try:
        talk(c, how)
    except (OSError, IndexError, ValueError, Cut):
        pass
    finally:
        c.close()


def serve(l, talk, how):
    while True:
        c, _ = l.accept()
        c.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        threading.Thread(target=one, args=(c, talk, how), daemon=True).start()


if __name__ == "__main__":
    os.makedirs(f"{D}/box", exist_ok=True)
    os.makedirs(f"{D}/web", exist_ok=True)
    for name, talk in ("pops", pop), ("pop", pop), ("bare", pop), ("badcert", pop), ("imaps", imap), ("smtp", smtp), ("web", web):
        l = socket.create_server(("127.0.0.1", 0), backlog=64)
        threading.Thread(target=serve, args=(l, talk, name), daemon=True).start()
        print(name, l.getsockname()[1], flush=True)
    sys.stdin.read()
