#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Invitations: g4-calendar --invitation and --answer, on calendars in a scratch home.
   scripts/tests/calendar-invite.py PATH/TO/g4-calendar     (no screen, no network)"""
import os, subprocess, sys, tempfile, pathlib, re

CAL = sys.argv[1]
home = tempfile.mkdtemp(prefix="cal-invite.", dir="/var/tmp")
env = {k: v for k, v in os.environ.items() if not k.startswith("XDG_")}
env.update(HOME=home, TZ="Pacific/Auckland", LC_ALL="en_NZ.UTF-8", ASAN_OPTIONS="detect_leaks=0")
passed = failed = 0
ME = "aroha@g4test.nz"

def check(ok, what):
    global passed, failed
    passed, failed = passed + bool(ok), failed + (not ok)
    if not ok:
        print("FAIL", what)

def run(args, text):
    r = subprocess.run([CAL, *args], input=text.encode(), capture_output=True, env=env, timeout=60)
    if b"Sanitizer" in r.stderr or b"runtime error" in r.stderr:
        check(False, r.stderr.decode()[:2000])
    return r.returncode, r.stdout.decode(), r.stderr.decode()

def tell(text, sender=None):
    c, out, _ = run(["--invitation", "--me", ME] + (["--from", sender] if sender else []), text)
    return dict(l.split("\t", 1) for l in out.splitlines()) if c == 0 else None

def answer(how, text, sender=None):
    return run(["--answer", how, "--me", ME] + (["--from", sender] if sender else []), text)

ZONE = """BEGIN:VTIMEZONE
TZID:Pacific/Auckland
BEGIN:STANDARD
DTSTART:20070930T030000
RRULE:FREQ=YEARLY;BYMONTH=4;BYDAY=1SU
TZOFFSETFROM:+1300
TZOFFSETTO:+1200
END:STANDARD
BEGIN:DAYLIGHT
DTSTART:20070930T020000
RRULE:FREQ=YEARLY;BYMONTH=9;BYDAY=-1SU
TZOFFSETFROM:+1200
TZOFFSETTO:+1300
END:DAYLIGHT
END:VTIMEZONE
"""

def event(uid="dinner", start="20270114T180000", end="20270114T200000", title="Dinner", seq=0, org="mere@example.org",
          guests=((ME, "NEEDS-ACTION"), ("tom@example.net", "ACCEPTED")), extra=""):
    a = "".join(f"ATTENDEE;CN=Guest;RSVP=TRUE;PARTSTAT={s}:mailto:{g}\n" for g, s in guests)
    o = f"ORGANIZER;CN=Mere Ngata:mailto:{org}\n" if org else ""
    return (f"BEGIN:VEVENT\nUID:{uid}\nSEQUENCE:{seq}\nDTSTAMP:20261222T000000Z\nDTSTART;TZID=Pacific/Auckland:{start}\n"
            f"DTEND;TZID=Pacific/Auckland:{end}\nSUMMARY:{title}\n{o}{a}{extra}END:VEVENT\n")

def itip(method, *events):
    m = f"METHOD:{method}\n" if method else ""
    return (f"BEGIN:VCALENDAR\nVERSION:2.0\nPRODID:-//Test//EN\n{m}{ZONE}" + "".join(events) + "END:VCALENDAR\n").replace("\n", "\r\n")

def files():
    return {p: p.read_bytes().decode().replace("\r\n ", "") for p in pathlib.Path(home).rglob("*.ics")}

def having(uid):
    return [t for t in files().values() if f"UID:{uid}\r\n" in t]

def listing(day):
    return run(["--list", day], "")[1]

# ---- An invitation ----
inv = itip("REQUEST", event(extra="LOCATION:The Boat Shed\nBEGIN:VALARM\nACTION:AUDIO\nTRIGGER:-PT5M\nEND:VALARM\n"))
d = tell(inv)
check(d and d["method"] == "request" and d["state"] == "new" and d["title"] == "Dinner" and d["place"] == "The Boat Shed", f"what it is: {d}")
check(d["organizer"] == "mere@example.org" and d["organizer-name"] == "Mere Ngata" and d["me"] == ME and "mine" not in d, "who asks, and who's asked")
check("14 Jan" in d["when"] and "6" in d["when"], f"when: {d['when']}")
check(not having("dinner"), "looking puts nothing in a calendar")
c, reply, err = answer("accepted", inv)
r = reply.replace("\r\n ", "")
check(c == 0 and "METHOD:REPLY" in r and "UID:dinner" in r and "ORGANIZER" in r and "SEQUENCE:0" in r, f"accepted: the reply {err}")
check(re.findall(r"ATTENDEE[^\r]*", r) and len(re.findall("ATTENDEE", r)) == 1 and "PARTSTAT=ACCEPTED" in r and ME in r, "it answers for oneself only")
check("tom@" not in r and "VALARM" not in r and "SCHEDULE-AGENT" not in r and "BEGIN:VTIMEZONE" in r, "and has only what's needed")
t = having("dinner")
check(len(t) == 1 and "PARTSTAT=ACCEPTED:mailto:" + ME in t[0] and "METHOD" not in t[0], "it's in the calendar, accepted")
check(t and "ACTION:AUDIO" not in t[0] and "SCHEDULE-AGENT=CLIENT" in t[0], "without the sender's alarm; the server needn't answer too")
check("18:00" in listing("2027-01-14"), "at its time")
d = tell(inv)
check(d["state"] == "here" and d["answer"] == "accepted" and d.get("calendar"), "known the next time")
answer("tentative", inv)
check(len(having("dinner")) == 1 and tell(inv)["answer"] == "tentative", "another answer: one event still")

# ---- Changed ----
later = itip("REQUEST", event(start="20270114T190000", end="20270114T210000", seq=2))
answer("accepted", later)
check("19:00" in listing("2027-01-14") and len(having("dinner")) == 1, "a newer one moves it")
check(tell(inv)["state"] == "older" and answer("accepted", inv)[0] != 0 and "19:00" in listing("2027-01-14"), "an older one can't")
bad = itip("REQUEST", event(start="20270115T030000", end="20270115T040000", seq=9, org="stranger@example.com", title="Changed"))
before = files()
check(tell(bad)["state"] == "other" and answer("accepted", bad)[0] != 0 and answer("declined", bad)[0] != 0, "nor somebody else's")
check(answer("remove", itip("CANCEL", event(seq=9, org="stranger@example.com")))[0] != 0 and files() == before, "nor may they cancel it")
d = tell(itip("REQUEST", event(uid="swim", title="Swimming", start="20270114T200000", end="20270114T203000")))
check(d.get("clash") == "Dinner", "another at the same time says so")
check("clash" not in tell(itip("REQUEST", event(uid="swim", start="20270114T210000", end="20270114T213000"))), "one just after doesn't")

# ---- A private event isn't anybody's to change ----
run(["--import", "/dev/stdin"], itip(None, event(uid="private", org=None, guests=(), title="Doctor")))
check(len(having("private")) == 1, "one's own event")
check(answer("accepted", itip("REQUEST", event(uid="private", seq=5)))[0] != 0 and "SUMMARY:Doctor" in having("private")[0], "an invitation with its name can't replace it")

# ---- A series ----
rr = "RRULE:FREQ=WEEKLY;COUNT=5\n"
answer("accepted", itip("REQUEST", event(uid="choir", title="Choir", start="20270201T190000", end="20270201T200000", extra=rr)))
one = event(uid="choir", title="Choir", start="20270208T173000", end="20270208T183000", extra="RECURRENCE-ID;TZID=Pacific/Auckland:20270208T190000\n")
c, reply, _ = answer("accepted", itip("REQUEST", one))
check(c == 0 and "RECURRENCE-ID" in reply, "one occurrence moved: answered for that one")
check("17:30" in listing("2027-02-08") and "19:00" not in listing("2027-02-08") and "19:00" in listing("2027-02-15"), "the rest of the series stays")
c, _, _ = answer("remove", itip("CANCEL", one.replace("SEQUENCE:0", "SEQUENCE:1")))
check(c == 0 and "Choir" not in listing("2027-02-08") and "Choir" in listing("2027-02-15"), "that one cancelled")
third = event(uid="choir", title="Choir", start="20270215T190000", end="20270215T200000", extra="RECURRENCE-ID;TZID=Pacific/Auckland:20270215T190000\n")
c, reply, _ = answer("declined", itip("REQUEST", third))
check(c == 0 and "PARTSTAT=DECLINED" in reply.replace("\r\n ", "") and "Choir" not in listing("2027-02-15") and "Choir" in listing("2027-02-22"), "one declined")
run(["--import", "/dev/stdin"], itip(None, event(uid="choir", title="Choir", start="20270222T100000", end="20270222T110000", extra="RECURRENCE-ID;TZID=Pacific/Auckland:20270222T190000\n")))
check("10:00" in listing("2027-02-22") and "Choir" in listing("2027-02-01"), "importing one occurrence keeps the series")
c, _, _ = answer("remove", itip("CANCEL", event(uid="choir", seq=3, extra=rr)))
check(c == 0 and not having("choir"), "all of it cancelled")
c, reply, _ = answer("declined", later)
check(c == 0 and "DECLINED" in reply and not having("dinner"), "declined: it goes, and the reply says so")

# ---- A guest's answer to one's own ----
mine = event(uid="party", title="Party", org=ME, guests=(("tom@example.net", "NEEDS-ACTION"),))
run(["--import", "/dev/stdin"], itip(None, mine))
yes = itip("REPLY", event(uid="party", org=ME, guests=(("tom@example.net", "ACCEPTED"),)))
d = tell(yes, "tom@example.net")
check(d["method"] == "reply" and d["who"] == "tom@example.net" and d["answer"] == "accepted" and "forged" not in d and "uninvited" not in d, f"who answers: {d}")
check(tell(yes, "someone@example.com").get("forged") == "yes" and answer("update", yes, "someone@example.com")[0] != 0, "nobody answers for another")
check(answer("update", yes, "tom@example.net")[0] == 0 and "PARTSTAT=ACCEPTED:mailto:tom@" in having("party")[0], "noted")
check(tell(yes, "tom@example.net").get("done") == "yes", "once")
crash = itip("REPLY", event(uid="party", org=ME, guests=(("eve@example.com", "ACCEPTED"),)))
check(tell(crash, "eve@example.com").get("uninvited") == "yes" and answer("update", crash, "eve@example.com")[0] != 0, "nor an uninvited guest")

# ---- Not an invitation ----
for bad in ("", "hello", "BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n", "BEGIN:VCALENDAR\r\nMETHOD:REQUEST\r\nBEGIN:VEVENT\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n",
            itip("REQUEST", "BEGIN:VEVENT\nUID:x\nEND:VEVENT\n"), itip("REQUEST", event())[:300]):
    c, _, err = run(["--invitation", "--me", ME], bad)
    check(c in (0, 1), f"no crash on {bad[:30]!r}: {c} {err[:200]}")
answer("accepted", itip("REQUEST", "BEGIN:VEVENT\nUID:x\nEND:VEVENT\n"))
check(not having("x"), "one without a time isn't put in")
c, reply, _ = answer("add", itip("PUBLISH", event(uid="fair", title="Fair", org=None, guests=())))
check(c == 0 and not reply and len(having("fair")) == 1, "a plain event is added, and nobody's told")
fair = itip("PUBLISH", event(uid="fair", title="Fair", org=None, guests=()))
check(tell(fair)["state"] == "here", "and is known to be there")
check(tell(itip("CANCEL", event(uid="fair", org="eve@example.com", guests=())))["state"] == "other" and
      answer("remove", itip("CANCEL", event(uid="fair", org=None, guests=())))[0] != 0 and len(having("fair")) == 1, "nobody can cancel it by mail")

# ---- One's own alerts, on occurrences that are new here; calendars and events that can't be changed ----
al = lambda t: f"BEGIN:VALARM\nACTION:AUDIO\nTRIGGER:{t}\nEND:VALARM\n"
yoga = event(uid="yoga", title="Yoga", extra="RRULE:FREQ=WEEKLY;COUNT=6\n" + al("-PT5M"))
answer("accepted", itip("REQUEST", yoga))
f = [p for p, t in files().items() if "UID:yoga" in t][0]
t = re.sub(r"TRIGGER[^\r]*", "TRIGGER:-PT45M", f.read_bytes().decode()) if "VALARM" in f.read_bytes().decode() else \
    f.read_bytes().decode().replace("END:VEVENT", "BEGIN:VALARM\r\nACTION:DISPLAY\r\nDESCRIPTION:Yoga\r\nTRIGGER:-PT45M\r\nEND:VALARM\r\nEND:VEVENT")
f.write_bytes(t.encode())
moved = event(uid="yoga", title="Yoga", start="20270121T190000", end="20270121T200000", seq=1,
              extra="RECURRENCE-ID;TZID=Pacific/Auckland:20270121T180000\n" + al("-PT5M"))
c, _, err = answer("accepted", itip("REQUEST", moved))
y = having("yoga")[0]
check(c == 0 and y.count("BEGIN:VEVENT") == 2 and y.count("PT45M") == 2 and "PT5M" not in y, f"a new occurrence has the series' alerts, not the sender's: {err} {y}")
f.write_bytes(re.sub(r"(BEGIN:VEVENT(?:(?!RECURRENCE-ID|END:VEVENT).)*?)DTSTART[^\r]*\r\n", r"\1", y, count=1, flags=re.S).encode())
c, _, err = answer("remove", itip("CANCEL", event(uid="yoga", seq=2, extra="RECURRENCE-ID;TZID=Pacific/Auckland:20270128T180000\n")))
check(c in (0, 1) and "Sanitizer" not in err, f"a stored series without a start: {c} {err}")
answer("accepted", itip("REQUEST", event(uid="locked")))
f = [p for p, t in files().items() if "UID:locked" in t][0]
ini = f.parent / ".g4sync.ini"
old = ini.read_bytes() if ini.exists() else None
ini.write_text("[Collection]\nreadonly=true\n" + (old or b"").decode().replace("[Collection]\n", ""))
for how, m in (("remove", itip("CANCEL", event(uid="locked", seq=1))), ("declined", itip("REQUEST", event(uid="locked"))),
               ("accepted", itip("REQUEST", event(uid="locked", seq=1)))):
    c, out, err = answer(how, m)
    check(c != 0 and "can\u2019t be changed" in err and not out and having("locked"), f"{how} in a calendar that can't be changed: {c} {err}")
ini.write_bytes(old) if old is not None else ini.unlink()
print(f"calendar-invite: {passed} passed, {failed} failed   ({home})")
sys.exit(bool(failed))
