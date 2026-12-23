#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A mailbox for Mail's screenshot, in the forge VM: a Dovecot instance of its own
# (/var/tmp/site27-mailsrv, IMAPS on 127.0.0.1:22993, its own test authority), apart from
# scripts/tests/mail-server.sh's so no one's tests are disturbed, holding a made-up
# person's mail: aroha.tane@example.com, from the sample people in sample-home.py.
#   bin/forge run site/tasman/tools/mail-sample.sh setup | start | home | stop | remove
set -u
# (On the VM's disk but outside the home folder: Dovecot's own users must reach its files, and a home is
# closed to them. The screen's own mailsrv points here, for the shots' SSL_CERT_FILE and new mail.)
S=${G4SITE_MAILSRV:-/var/tmp/site27-mailsrv}
P=${G4SITE_MAILPORT:-22993}
T=${G4SITE_TMP:-$HOME/work/site27/s1}
L=$T/mailsrv
H=${G4SITE_HOME:-$T/home/aroha}
TOOLS=$(cd "$(dirname "$0")" && pwd)
PW='kōwhai-mail-2026'
U=$(id -u) G=$(id -g)
case "${1:-}" in
setup)
	[ ! -e "$S" ] || { echo "$S is there already"; exit 1; }
	mkdir -p $S/run $S/state $S/mail && cd $S || exit 1
	# (the certificates start a month ago, before the screen's own day: aroha.c's clock)
	gcc -O1 -w -shared -fPIC -o $S/clock.so "$TOOLS/aroha.c" -ldl && export LD_PRELOAD=$S/clock.so G4SITE_CLOCK=-2592000
	openssl req -x509 -newkey rsa:2048 -nodes -days 90 -subj "/CN=G4 Linux Sample Authority" -keyout ca.key -out ca.pem 2>/dev/null
	openssl req -newkey rsa:2048 -nodes -subj "/CN=localhost" -keyout server.key -out server.csr 2>/dev/null
	printf 'subjectAltName=DNS:localhost,IP:127.0.0.1\nextendedKeyUsage=serverAuth\n' > ext.cnf
	openssl x509 -req -in server.csr -CA ca.pem -CAkey ca.key -CAcreateserial -days 90 -extfile ext.cnf -out server.pem 2>/dev/null
	unset LD_PRELOAD G4SITE_CLOCK
	chmod 644 server.key
	printf 'aroha.tane@example.com:{PLAIN}%s:%s:%s::%s/mail/aroha::\n' "$PW" $U $G $S > users; chmod 644 users
	cat > dovecot.conf <<EOF
dovecot_config_version = 2.4.1
dovecot_storage_version = 2.4.1
instance_name = site27mail
base_dir = $S/run
state_dir = $S/state
listen = 127.0.0.1
protocols = imap
log_path = $S/dovecot.log
default_login_user = dovenull
default_internal_user = dovecot
default_internal_group = dovecot
mail_driver = maildir
mail_path = ~/Maildir
mail_home = $S/mail/%{user | username}
passdb passwd-file {
  passwd_file_path = $S/users
}
userdb passwd-file {
  passwd_file_path = $S/users
}
ssl = required
ssl_server_cert_file = $S/server.pem
ssl_server_key_file = $S/server.key
service imap-login {
  inet_listener imap {
    port = 0
  }
  inet_listener imaps {
    port = $P
    ssl = yes
  }
}
namespace inbox {
  inbox = yes
  separator = /
  mailbox Drafts {
    special_use = \\Drafts
    auto = subscribe
  }
  mailbox Sent {
    special_use = \\Sent
    auto = subscribe
  }
  mailbox Junk {
    special_use = \\Junk
    auto = subscribe
  }
  mailbox Trash {
    special_use = \\Trash
    auto = subscribe
  }
  mailbox Archive {
    special_use = \\Archive
    auto = subscribe
  }
}
EOF
	python3 - "$S/mail/aroha/Maildir" <<'PY'
import email.utils, os, sys, time, random
from email.message import EmailMessage
root = sys.argv[1]
for sub in ("cur", "new", "tmp"):
    os.makedirs(os.path.join(root, sub), exist_ok=True)
NOW = time.mktime((2026, 12, 18, 10, 5, 0, 0, 0, -1))
ME = "Aroha Tane <aroha.tane@example.com>"
mail = [
    # (from, subject, hours ago, unread, body)
    ("Hana Morrison <hana@example.org>", "Photos from Tōtaranui", 1.2, True,
     "Kia ora Aroha,\n\nHere are the best of the photos from Tōtaranui. The one of the bellbirds' tree is my favourite.\n\nThe light on the last evening was something else. Let's go back in autumn?\n\nArohanui,\nHana"),
    ("Coast Track Kayaks <bookings@kayaks.example.com>", "Your booking: two kayaks, Saturday 9 January", 3.5, True,
     "Kia ora Aroha,\n\nThanks for booking with us. Two single kayaks, Mārahau, 8:30 am on Saturday 9 January.\n\nBring sunscreen, a hat and a warm layer. We'll have the tide table ready.\n\nSee you on the water,\nSione"),
    ("Nalini Thistlewood <nalini@example.com>", "Book club: Southern Light", 2.4, True,
     "Hi all,\n\nWe're on for the 14th at my place, 7 pm. Southern Light, by Jonah Whitterby.\n\nBring a plate if you like. I'll do the tea.\n\nNalini",
     ("bookclub", "Book club: Southern Light", (2027, 1, 14, 19, 0), (2027, 1, 14, 21, 0), "Nalini's place", "Nalini Thistlewood", "nalini@example.com")),
    ("Mere Kingi <mere.kingi@example.org>", "Saturday's paddle", 22, False,
     "Aroha,\n\nThe forecast for Saturday is good: light northerly, swell under a metre. Meet at the boat ramp at 8?\n\nMere"),
    ("Tramping Club <news@tramping.example.org>", "December newsletter: huts, tracks and a new kea count", 27, False,
     "This month: the Heaphy reopens, a new kea count on Arthur's Pass, and our summer trip list.\n\nSee you on the tracks."),
    ("Jonah Whitterby <jonah.w@example.net>", "Re: A reading in Nelson?", 30, False,
     "Aroha,\n\nI'd love to. The library has offered the 21st of January. Would you introduce me?\n\nJonah"),
    ("Tobin Larkmere <tobin.larkmere@example.com>", "The film's ready", 49, False,
     "Your film from the old camera is developed and scanned. Pop in to Tākaka when you're passing.\n\nTobin"),
    ("Callan Merrowby <callan.merrowby@example.com>", "West Coast road trip", 54, False,
     "Haast to Hokitika in three days, stopping at Okuru for the sunset. I've attached the plan. Thoughts?\n\nCallan"),
    ("Public Library <library@example.org>", "Two books due on Tuesday", 70, False,
     "Kia ora Aroha, two of your books are due back on Tuesday 22 December. You can renew them online."),
    ("Sione Fifita <sione.f@example.net>", "Christmas at the bach?", 96, False,
     "Hey Aroha, we're thinking Christmas at the bach this year. Room for two more? Bring the pavlova!\n\nSione"),
]

def utc(*when):
    return time.strftime("%Y%m%dT%H%M%SZ", time.gmtime(time.mktime(when + (0, 0, 0, -1))))


def invitation(uid, title, start, end, place, who, address):
    """What a calendar sends with an invitation (iTIP: METHOD:REQUEST)."""
    return "\r\n".join(["BEGIN:VCALENDAR", "VERSION:2.0", "PRODID:-//Sample//EN", "METHOD:REQUEST", "BEGIN:VEVENT", "UID:%s@example.com" % uid,
                        "DTSTAMP:%s" % utc(2026, 12, 18, 7, 0), "DTSTART:%s" % utc(*start), "DTEND:%s" % utc(*end), "SUMMARY:%s" % title,
                        "LOCATION:%s" % place, "ORGANIZER;CN=%s:mailto:%s" % (who, address),
                        "ATTENDEE;CN=%s;PARTSTAT=ACCEPTED:mailto:%s" % (who, address),
                        "ATTENDEE;CN=Aroha Tane;PARTSTAT=NEEDS-ACTION;RSVP=TRUE:mailto:aroha.tane@example.com",
                        "ATTENDEE;CN=Tobin Larkmere;PARTSTAT=NEEDS-ACTION;RSVP=TRUE:mailto:tobin.larkmere@example.com",
                        "SEQUENCE:0", "STATUS:CONFIRMED", "END:VEVENT", "END:VCALENDAR", ""])


for i, (frm, subj, ago, unread, body, *invited) in enumerate(mail):
    m = EmailMessage()
    m["From"] = frm
    m["To"] = ME
    m["Subject"] = subj
    t = NOW - ago * 3600
    m["Date"] = email.utils.formatdate(t, localtime=True)
    m["Message-ID"] = "<sample-%d@example.com>" % i
    m.set_content(body + "\n")
    if invited:
        m.add_alternative(invitation(*invited[0]).encode(), maintype="text", subtype="calendar", params={"method": "REQUEST", "charset": "utf-8"})
    name = "%d.sample%d.g4site" % (int(t), i)
    path = os.path.join(root, "new", name) if unread else os.path.join(root, "cur", name + ":2,S")
    with open(path, "wb") as f:
        f.write(bytes(m))
    os.utime(path, (t, t))
print("mailbox: %d messages" % len(mail))
PY
	cp -a $S/mail $S/mail.new; echo "set up in $S" ;;
start)
	# (each time with the mailbox as it was made: nothing read, moved or added by the picture before)
	sudo -n doveadm -c $S/dovecot.conf stop 2>/dev/null
	[ -d $S/mail.new ] && rm -rf "${S:?}/mail" && cp -a $S/mail.new $S/mail
	touch $S/dovecot.log; sudo -n chmod 644 $S/dovecot.log
	sudo -n dovecot -c $S/dovecot.conf || { tail $S/dovecot.log; exit 1; }
	sleep 1; ss -ltn | grep -q ":$P " && echo "imaps on $P" ;;
home)
	# Mail in the sample home, pointed at this server (its old account and copies gone).
	[ -L $L ] || ln -s $S $L
	rm -rf "${H:?}/.local/share/g4linux/mail" "${H:?}/.cache/g4linux/mail"; mkdir -p $H/.config/g4linux/mail $H/.local/share/g4linux/mail
	printf '[Account home]\nDescription=Home\nName=Aroha Tane\nEmail=aroha.tane@example.com\nIncomingServer=localhost\nIncomingPort=%s\nIncomingSecurity=tls\nIncomingUser=aroha.tane@example.com\nOutgoingServer=localhost\nOutgoingPort=22465\nOutgoingSecurity=tls\nOutgoingUser=aroha.tane@example.com\nSignature=Aroha\nProvider=other\nServerSavesSent=false\nEnabled=true\n' "$P" \
		> $H/.config/g4linux/mail/accounts.conf
	printf 'home\t%s\n' "$(printf '%s' "$PW" | base64)" > $H/.local/share/g4linux/mail/passwords
	chmod 600 $H/.local/share/g4linux/mail/passwords; echo "Mail: account home" ;;
stop)
	sudo -n doveadm -c $S/dovecot.conf stop; echo stopped ;;
remove)
	# (some of what Dovecot leaves in run/ is root's: given back to whoever runs this first)
	case $S in /var/tmp/site27*) ;; *) echo "$S isn't one of these"; exit 1 ;; esac
	[ -d "$S" ] || exit 0
	sudo -n doveadm -c $S/dovecot.conf stop 2>/dev/null; sleep 1
	sudo -n chown -R "$U:$G" "$S/run" && rm -rf "${S:?}" && echo "removed $S" ;;
esac
