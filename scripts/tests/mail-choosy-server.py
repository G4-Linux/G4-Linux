#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
# A make-believe IMAP server that refuses what some real ones refuse ("BAD Command syntax error"), for mail-choosy.sh.
#   mail-choosy-server.py CERT KEY LOG: prints "NAME PORT" for each of its ways, then serves until its input ends
import re, socket, ssl, sys, threading

UIDS = [3 * i + 2 for i in range(90)]          # with gaps, so that a list of them is long


def message(u):
    kind = u % 4
    head = ["Return-Path: <x@example.org>", 'From: "Ann Example %d" <ann%d@example.org>' % (u, u),
            "To: Bob <bob@example.org>, carol@example.org", "Subject: =?utf-8?q?Caf=C3=A9_%d?=" % u,
            "Date: Tue, 15 Dec 2026 13:%02d:00 +1300" % (u % 60), "Message-ID: <m%d@example.org>" % u, "MIME-Version: 1.0"]
    if kind == 1:
        head += ["Cc: dave@example.org", "In-Reply-To: <m%d@example.org>" % (u - 3), "References: <m2@example.org>", " <m%d@example.org>" % (u - 3)]
    if kind == 0:
        head += ["Content-Type: text/plain; charset=utf-8", "Content-Transfer-Encoding: quoted-printable"]
        body, bs = "Gr=C3=BC=C3=9Fe %d\r\n" % u, '("TEXT" "PLAIN" ("CHARSET" "utf-8") NIL NIL "QUOTED-PRINTABLE" 20 1 NIL NIL NIL NIL)'
    elif kind == 1:
        head += ["Content-Type: text/html; charset=iso-8859-1", "Content-Transfer-Encoding: 7bit"]
        body, bs = "<p>Hello %d</p>\r\n" % u, '("TEXT" "HTML" ("CHARSET" "iso-8859-1") NIL NIL "7BIT" 20 1 NIL NIL NIL NIL)'
    elif kind == 2:
        head += ['Content-Type: multipart/mixed; boundary="b"']
        body = '--b\r\nContent-Type: text/plain; charset=utf-8\r\n\r\nSee %d\r\n--b\r\nContent-Type: application/pdf; name="a.pdf"\r\nContent-Disposition: attachment; filename="a.pdf"\r\n\r\n%%PDF\r\n--b--\r\n' % u
        bs = '(("TEXT" "PLAIN" ("CHARSET" "utf-8") NIL NIL "7BIT" 6 1 NIL NIL NIL NIL)("APPLICATION" "PDF" ("NAME" "a.pdf") NIL NIL "7BIT" 6 NIL ("ATTACHMENT" ("FILENAME" "a.pdf")) NIL NIL) "MIXED" ("BOUNDARY" "b") NIL NIL NIL)'
    else:                                      # as old as they come: no word about what it is
        body, bs = "Plain %d\r\n" % u, '("TEXT" "PLAIN" ("CHARSET" "us-ascii") NIL NIL "7BIT" 10 1 NIL NIL NIL NIL)'
    return "\r\n".join(head) + "\r\n\r\n", body, bs


def envelope(u):
    addr = lambda n, m: '(("%s" NIL "%s" "example.org"))' % (n, m) if n else '((NIL NIL "%s" "example.org"))' % m
    ann = addr("Ann Example %d" % u, "ann%d" % u)
    reply = u % 4 == 1
    return '("Tue, 15 Dec 2026 13:%02d:00 +1300" "=?utf-8?q?Caf=C3=A9_%d?=" %s %s %s (("Bob" NIL "bob" "example.org")(NIL NIL "carol" "example.org")) %s NIL %s "<m%d@example.org>")' % (
        u % 60, u, ann, ann, ann, addr("", "dave") if reply else "NIL", '"<m%d@example.org>"' % (u - 3) if reply else "NIL", u)


# what's refused: a function of the command's line, its messages and what's asked for
WAYS = {
    "all": lambda line, uids, want: False,
    "no-structure": lambda line, uids, want: "BODYSTRUCTURE" in want,
    "no-envelope": lambda line, uids, want: "ENVELOPE" in want or "BODYSTRUCTURE" in want,
    "short-lines": lambda line, uids, want: len(line) > 170,
    "one-broken": lambda line, uids, want: 140 in uids,
    "newest-broken": lambda line, uids, want: UIDS[-1] in uids and "BODYSTRUCTURE" in want,
    "nothing": lambda line, uids, want: True,
    "hangs-up": lambda line, uids, want: "BODYSTRUCTURE" in want,
}


def chosen(s):
    r = set()
    for part in s.split(","):
        a, _, b = part.partition(":")
        a, b = [UIDS[-1] if x == "*" else int(x) for x in (a, b or a)]
        r |= {u for u in UIDS if min(a, b) <= u <= max(a, b)}
    return sorted(r)


def serve(conn, way, log):
    f = conn.makefile("rwb")
    refused = 0

    def say(s):
        f.write(s.encode() + b"\r\n")

    say("* OK [CAPABILITY IMAP4rev1 AUTH=PLAIN] ready"); f.flush()
    while True:
        line = f.readline().decode("utf-8", "replace").rstrip("\r\n")
        if not line:
            return
        tag, _, rest = line.partition(" ")
        verb = rest.split(" ")[0].upper()
        if verb == "UID":
            verb = "UID " + rest.split(" ")[1].upper()
        if verb == "AUTHENTICATE" and rest.count(" ") < 2:
            say("+ "); f.flush(); f.readline()
        if verb == "SELECT":
            say("* %d EXISTS" % len(UIDS)); say("* OK [UIDVALIDITY 7] ok"); say("* OK [UIDNEXT %d] ok" % (UIDS[-1] + 1))
        elif verb == "CAPABILITY":
            say("* CAPABILITY IMAP4rev1 AUTH=PLAIN")
        elif verb == "LIST":
            say('* LIST (\\HasNoChildren) "/" "INBOX"')
        elif verb == "STATUS":
            say('* STATUS "INBOX" (MESSAGES %d UNSEEN 0 UIDNEXT %d UIDVALIDITY 7)' % (len(UIDS), UIDS[-1] + 1))
        elif verb == "UID SEARCH":
            m = re.search(r"SEARCH UID (\S+)", rest, re.I)
            say("* SEARCH " + " ".join(map(str, reversed(chosen(m.group(1)) if m else UIDS))))
        elif verb == "UID FETCH":
            _, _, which, want = rest.split(" ", 3)
            uids = chosen(which)
            want = want.upper()
            log.write("%s %s\n" % (way, rest)); log.flush()
            for u in uids:
                if WAYS[way](line, uids, want):
                    if u == uids[0] or way != "one-broken":
                        continue
                head, body, bs = message(u)
                o = ["UID %d" % u, "FLAGS (\\Seen)", 'INTERNALDATE "15-Dec-2026 13:%02d:30 +1300"' % (u % 60), "RFC822.SIZE %d" % len(head + body)]
                if "ENVELOPE" in want: o.append("ENVELOPE " + envelope(u))
                if "BODYSTRUCTURE" in want: o.append("BODYSTRUCTURE " + bs)
                m = re.search(r"BODY\.PEEK\[HEADER\.FIELDS \(([^)]*)\)\]", want)
                if m:
                    names = m.group(1).split(" ")
                    text = "".join(l for l in re.findall(r"[^\r\n]+\r\n(?:[ \t][^\r\n]*\r\n)*", head) if l.split(":")[0].upper() in names) + "\r\n"
                    o.append("BODY[HEADER.FIELDS (%s)] {%d}\r\n%s" % (m.group(1), len(text), text))
                if "BODY.PEEK[HEADER]" in want:
                    o.append("BODY[HEADER] {%d}\r\n%s" % (len(head), head))
                say("* %d FETCH (%s)" % (UIDS.index(u) + 1, " ".join(o)))
                if u == 140 and way == "one-broken":
                    break                      # it gave some of them, and then gives up
            if WAYS[way](line, uids, want):
                refused += 1
                say(tag + " BAD Command syntax error"); f.flush()
                if way == "hangs-up" and refused == 2:
                    conn.close()
                    return
                continue
        elif verb == "LOGOUT":
            say("* BYE"); say(tag + " OK"); f.flush()
            return
        say(tag + " OK done"); f.flush()


def main():
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(sys.argv[1], sys.argv[2])
    log = open(sys.argv[3], "w")

    def listen(way):
        s = socket.create_server(("127.0.0.1", 0))
        print(way, s.getsockname()[1], flush=True)

        def one(c):
            try:
                with ctx.wrap_socket(c, server_side=True) as t:
                    serve(t, way, log)
            except (OSError, ValueError) as e:
                log.write("%s: %s\n" % (way, e))

        def loop():
            while True:
                threading.Thread(target=one, args=(s.accept()[0],), daemon=True).start()
        threading.Thread(target=loop, daemon=True).start()

    for way in WAYS:
        listen(way)
    sys.stdin.read()


main()
