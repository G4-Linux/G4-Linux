#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mail's invitation bar with the real Calendar, in a scratch home; nothing is sent. Needs a screen (DISPLAY).
#   mail-invite.sh BAR-TEST DIR-WITH-G4-CALENDAR        (make -C apps/mail bar-test)
set -eu
T=$1; BIN=$2; HERE=$(cd "$(dirname "$0")" && pwd)
H=$(mktemp -d /var/tmp/mail-invite.XXXXXX)
mkdir -m 700 "$H/run" "$H/m"
python3 - "$HERE/calendar-invite.py" "$H/m" <<'P'
import sys
from email.message import EmailMessage
src = open(sys.argv[1]).read()
g = {"ME": "aroha@g4test.nz"}
exec(src[src.index('ZONE = """'):src.index("def files()")], g)
event, itip = g["event"], g["itip"]
def put(name, method=None, ics=None):
    m = EmailMessage(); m["From"] = "Mere Ngata <mere@example.org>"; m["To"] = "aroha@g4test.nz"; m["Subject"] = name
    m.set_content("Kia ora\n")
    if ics:
        m.add_alternative(ics.encode(), maintype="text", subtype="calendar", params={"method": method, "charset": "utf-8"})
    open(f"{sys.argv[2]}/{name}.eml", "wb").write(m.as_bytes())
put("dinner", "REQUEST", itip("REQUEST", event()))
put("stranger", "REQUEST", itip("REQUEST", event(org="s@example.com", seq=3)))
put("cancel", "CANCEL", itip("CANCEL", event(seq=1)))
put("fair", "PUBLISH", itip("PUBLISH", event(uid="fair", title="Fair", org=None, guests=())))
put("plain")
P
unset XDG_DATA_HOME XDG_CONFIG_HOME XDG_CACHE_HOME
HOME=$H XDG_RUNTIME_DIR=$H/run TZ=Pacific/Auckland PATH=$BIN:$PATH GDK_BACKEND=x11 ASAN_OPTIONS=detect_leaks=0 timeout 600 "$T" "$H/m"
