#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mail and POP3: every message is fetched once, whole and as it is, and none is lost, whatever goes wrong. In the forge VM, with a
# make-believe server on 127.0.0.1 (mail-pop3-server.py) that cuts the line after every byte, renumbers, locks the mailbox, sends
# nonsense or lacks half of what's in the book; a full disk; a damaged store; and Mail killed in the middle, over and over.
#   bin/forge run scripts/tests/mail-pop3.sh [SOURCE]      SOURCE: another copy of apps/mail to try
# CASES="cut names": only those. STEP=7: the line is cut after every 7th byte only (1: every one, which is what the list runs).
# BROKEN=1: rules of the code are broken on purpose, one after another, and the case that's for it has to fail each time.
# MANY=20000: so many messages. KEEP=1: the folder stays.
set -u
here=$(cd "$(dirname "$0")/../.." && pwd); src=${1:-$here/apps/mail}; D=$(mktemp -d "${TMPDIR:-/var/tmp}/mail-pop3.XXXXXX"); n=0 bad=0
M=$(mktemp -d /dev/shm/mail-pop3.XXXXXX 2> /dev/null) || M=$D/m     # (the homes: thousands of them, and a disk is slow to say it has written)
ok() { n=$((n + 1)); if [ "$1" = 0 ]; then echo "PASS $2"; else echo "FAIL $2"; bad=$((bad + 1)); fi; }
end() { exec 9>&-; [ -z "${srv:-}" ] || kill "$srv" 2> /dev/null; [ -n "${KEEP:-}" ] && echo "kept: $D $M" || rm -rf --one-file-system "$D" "$M"; }
trap end EXIT
CORE="util mime build tls imap pop smtp store popbox account oauth sync"
SAN=${SAN--fsanitize=address,undefined}
WRAP=$(printf -- '-Wl,--wrap=%s ' sqlite3_step sqlite3_exec read write open open64 close fsync rename unlink mkdir readdir readdir64 g_rename g_unlink g_get_real_time connect mime_parse)
build() {       # build FOLDER [FILE.c]: the program from the source in it (of FILE only, if the rest is built)
	local f=$1 c=$CORE d='-DMAIL_OAUTH_CONF="/none"'; [ -n "${2:-}" ] && c=${2%.c}
	# shellcheck disable=SC2046,SC2086
	(cd "$f" && printf '%s.c\n' $c | xargs -P 2 -I{} ${CC:-gcc} -std=gnu11 -O1 -g -Wall -Wextra $SAN $d -I"$f" -c {} $(pkg-config --cflags gtk+-3.0 sqlite3 openssl libcurl)) &&
	${CC:-gcc} -std=gnu11 -O1 -g -Wall -Wextra $SAN $d $WRAP -I"$f" -o "$f/t" "$here/scripts/tests/mail-pop3.c" $(for c in $CORE; do echo "$f/$c.o"; done) $(pkg-config --cflags --libs gtk+-3.0 sqlite3 openssl libcurl) -lm
}
mkdir -p "$D/src" "$D/dir"; cp -a "$src/." "$D/src/"; rm -f "$D"/src/*.o
build "$D/src" > "$D/build.log" 2>&1 || { grep -m5 -E 'error|No such' "$D/build.log"; echo "FAIL Mail has no POP3, or doesn't build"; exit 1; }
[ -n "${BROKEN:-}" ] || ok "$(grep -c 'warning:' "$D/build.log")" "it builds without a warning"
grep -m5 'warning:' "$D/build.log"
cd "$D/dir" || exit 1
ec="-pkeyopt ec_paramgen_curve:P-256 -nodes"
# shellcheck disable=SC2086
{ openssl req -x509 -newkey ec $ec -keyout ca.key -out ca.pem -days 3 -subj "/CN=Mail's POP3" -addext "keyUsage=critical,keyCertSign"
openssl req -newkey ec $ec -keyout s.key -out s.csr -subj "/CN=localhost"
openssl x509 -req -in s.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out s.pem -days 3 -extfile <(printf 'subjectAltName=DNS:localhost\nextendedKeyUsage=serverAuth\nbasicConstraints=CA:FALSE\n')
openssl req -x509 -newkey ec $ec -keyout b.key -out b.pem -days 3 -subj "/CN=localhost" -addext "subjectAltName=DNS:localhost"; } 2> /dev/null
mkfifo in; python3 "$here/scripts/tests/mail-pop3-server.py" "$D/dir" < in > ports 2> server.err & srv=$!; exec 9> in
for i in $(seq 50); do [ "$(wc -l < ports)" = 7 ] && break; sleep .1; done
export SSL_CERT_FILE=$D/dir/ca.pem ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 LC_ALL=C.UTF-8 GIO_USE_VFS=local
fresh() { rm -rf --one-file-system "$M/home"; mkdir -p "$M/home/run"; chmod 700 "$M/home/run"; export HOME=$M/home XDG_CONFIG_HOME=$M/home/.config XDG_DATA_HOME=$M/home/.local/share XDG_CACHE_HOME=$M/home/.cache XDG_RUNTIME_DIR=$M/home/run; }
one() { timeout "${T:-600}" "$1/t" "$2" "$D/dir" ${3:-} < /dev/null > "$D/out" 2> "$D/err"; r=$?; [ -z "${SHOW:-}" ] || cat "$D/err"; cat "$D/err" >> "$D/errs"; return $r; }

if [ -n "${BROKEN:-}" ]; then
	T=${T:-200} tried=
	# (what fails here fails because of the rule: as it is, it passes, before and after)
	whole() { fresh; one "$D/src" "$1" "${STEP:-5}" || { grep -m2 FAIL "$D/out"; ok 1 "$1 passes with nothing broken, $2"; }; }
	# CASE, FILE, a rule as it is, and broken (tabs between them)
	while IFS=$'\t' read -r case file from to; do
		[ -n "$case" ] || continue; case " ${CASES:-$case} " in *" $case "*) ;; *) continue ;; esac
		case " $tried " in *" $case "*) ;; *) whole "$case" before; tried="$tried $case" ;; esac
		rm -rf "$D/b"; cp -a "$D/src" "$D/b"; rm -f "$D/b/t" "$D/b/${file%.c}.o"
		F=$from T2=$to python3 - "$D/b/$file" <<'PY' || { ok 1 "the rule isn't in the code any more: $from"; continue; }
import os, sys
p = sys.argv[1]; s = open(p).read(); f = os.environ["F"]
if s.count(f) != 1: sys.exit(1)
open(p, "w").write(s.replace(f, os.environ["T2"]))
PY
		build "$D/b" "$file" > "$D/build.log" 2>&1 || { grep -m3 error "$D/build.log"; ok 1 "broken, it doesn't build: $from"; continue; }
		fresh; one "$D/b" "$case" "${STEP:-5}"; r=$?
		ok "$([ $r = 0 ]; echo $((1 - $?)))" "$case fails with «$to» for «$from»: $(grep -m1 FAIL "$D/out" | cut -c1-140)"
	done <<'RULES'
bytes	pop.c	if (at == DOT && *d == '.')	if (0)
bytes	pop.c	if (proper && (!after_crlf || !cr) && !probe(p, &end, err))	if (0)
signing	pop.c	if (!conn_starttls(p->c, err) || !ask_capa(p, err))	if (!ask_capa(p, err))
cut	popbox.c	gboolean ok = pop_take_message(v->p, to_file, w, &e);	gboolean ok = pop_take_message(v->p, to_file, w, &e) || w->got;
short	popbox.c	if (w->is) {            /* (one whose file was missing or bad, or not all of it) */	if (0) {
quit	popbox.c	!h->gone && !h->told && !h->lost &&	!h->gone && !h->lost &&
names	popbox.c	(h->size == size || h->size < 0 || size < 0)) {	1) {
names	popbox.c	if (!w->same || v->m->doubt)	if (1)
names	popbox.c	if (uidl && !g_hash_table_add(twice, (gpointer)uidl))	if (0)
names	popbox.c	if (!names && b->a->pop_leave) {	if (0) {
trouble	popbox.c	if (ok && !some && (!w->got ||	if (0 && (!w->got ||
rules	popbox.c	clock && h->at > 0 && h->at <= now - days && (h->at <= v->newest - days || h->day <= v->days - a->pop_days);	clock;
rules	popbox.c	w->same->sure = load_ids(v, w->same) &&	w->same->sure = load_ids(v, w->same) ||
rules	popbox.c	gboolean good = raw && !strcmp(whole, h->whole);	gboolean good = TRUE;
disk	popbox.c	return write_all(w->fd, d, n) || disk_error(err);	return write_all(w->fd, d, n) || 1;
damage	popbox.c	if (whole && files->len && inbox && sent)	if (0)
damage	popbox.c	if (kept_already(b, sizes, raw, uid)) {	if (1) {
mail	popbox.c	ok = delete_uid(b, f->id, uid, gone) || disk_error(err);	move_uid(b, f->id, uid, f->id);
many	popbox.c	if (m->settled && !must &&	if (0 &&
setup	account.c	const CfgServer *in = a->want == IN_POP ? &c.pop : &c.in;	const CfgServer *in = c.pop.ok ? &c.pop : &c.in;
setup	account.c	nobody_at(a->imap_host, 993) && nobody_at(a->imap_host, 143));	1);
setup	account.c	c->oauth_only |= c->which != 3;	c->oauth_only = TRUE;
setup	account.c	there = e && e->code == MAIL_ERR_POP3;	there = 0;
quit	popbox.c	g_ptr_array_sort(go, last_first);	;
names	popbox.c	v->numbers = only_numbers(count, names);	v->numbers = FALSE;
names	popbox.c	if (was) {	if (0) {
listing	popbox.c	whole = list_files(acct, NULL, ".eml", files);	list_files(acct, NULL, ".eml", files);
index	popbox.c	if (whole && files->len) {	if (0) {
stale	popbox.c	if (!in_it)	if (0)
hidden	popbox.c	good = store_show_hidden(b->db, acct) && good;	;
short	popbox.c	|| h->told >= TELL_MOST || (h->part && h->uid))	|| h->told >= TELL_MOST)
short	popbox.c	return w->size < most ? PART_UNSURE : most * 10 < w->size * 9 ? 1 : PART_LITTLE + 1;	return most * 10 < w->size * 9;
short	popbox.c	if (!h && (h = find_part(v, w)))	if (0)
short	popbox.c	w->again = h && !v->m->doubt && !h->lost && h->size == size && ask_again(v, h);	w->again = FALSE;
again	popbox.c	gboolean ok = is_there(to) == 0 && rename(from, to) == 0;	gboolean ok = rename(from, to) == 0;
again	popbox.c	taken = have_file(acct, (guint32)next + i);	;
unshown	popbox.c	if (!listed) {	if (0) {
unshown	popbox.c	return good || !go_on(u) || cant_read(err);	return TRUE;
unshown	popbox.c	dbg("%s: file %u isn't in the store, and can't be read", b->a->id, uid);	put_apart(b, uid);
emptied	popbox.c	if ((names || empty) && h->uidl	if (names && h->uidl
bad	popbox.c	drop_known(missing, files);	drop_known(missing, files); do_sql(b->db, "UPDATE popped SET lost=0 WHERE account=?1", acct, 0, 0, 0);
bad	popbox.c	d[n] = 0;                       /* (whoever	/* (whoever
bad	popbox.c	int keeps = store_row(s, &failed) && sqlite3_column_int(s, 0);	int keeps = store_row(s, &failed) && 0;
bad	popbox.c	gboolean failed = FALSE, other = store_row(s, &failed);	gboolean failed = FALSE, other = FALSE;
bad	sync.c	for (char *t; (t = popbox_told(b));) {	for (char *t; (t = NULL);) {
unshown	sync.c	else if (g_atomic_int_get(&w->cant_read))	else if (0)
ends	popbox.c	gboolean good = after_a_fall(b, go_on, u);	gboolean good = TRUE;
ends	popbox.c	int well = before < 2 ? reads_well(one, go_on, u) : 0;	int well = 0;
ends	popbox.c	int well = before < 2 ? reads_well(one, go_on, u) : 0;	int well = reads_well(one, go_on, u);
names	popbox.c	gboolean check = !v->numbers && seen && pop_has_top(v->p);	gboolean check = FALSE;
names	popbox.c	gboolean yes = is && *is && was && *was && !strstr(is, was);	gboolean yes = TRUE;
names	popbox.c	MAX(now, 1) + EARLIER_SERVER, 0, 0);	MAX(now, 1), 0, 0);
names	store.c	, "DELETE FROM popseen WHERE account=?"	
clock	popbox.c	(h->at <= v->newest - days || h->day <= v->days - a->pop_days);	1;
alone	popbox.c	flock(h->fd, LOCK_EX | LOCK_NB) != 0 &&	0 &&
unread	popbox.c	gboolean good = raw && !strcmp(whole, h->whole);	gboolean good = TRUE;
faults	popbox.c	if (b->copy_uid) {              /* (still to be written down: keep_copy) */	if (0) {
faults	store.c	again = !again && *kept == before;	;
RULES
	for case in $tried; do whole "$case" after; done
	echo "== $((n - bad)) passed, $bad failed"; [ "$bad" = 0 ]; exit
fi

words() { case $1 in
	signing) echo "signing in: TLS or STLS and never without, by whatever the server offers; a mailbox in use isn't a wrong password" ;;
	bytes) echo "a message is as it was, byte for byte: dots, NULs, a line of 1.5 MB, wrong line ends" ;;
	cut) echo "the line cut after every byte: nothing half, nothing twice, nothing lost" ;;
	quit) echo "QUIT's answer lost, or a no: looked at again, and nothing else removed" ;;
	names) echo "UIDLs used again, all new, all the same, or none" ;;
	trouble) echo "a message that can't be read doesn't keep the others" ;;
	rules) echo "messages go from the server when that was chosen, and only what's safely here" ;;
	disk) echo "a full disk: the server isn't told anything" ;;
	damage) echo "a damaged store, none, or an old one: all the mail is there, once" ;;
	mail) echo "moves, marks, drafts, Sent, mailboxes and searching, without the network" ;;
	listing) echo "the list of what's here breaks off: nothing is taken for a stray, or for missing" ;;
	index) echo "a damaged index that nobody knows of: each message is here once, where it was" ;;
	stale) echo "what's to be deleted in one mailbox, and is in another by now, stays" ;;
	hidden) echo "messages on their way when the store was damaged can be seen again" ;;
	short) echo "a message that comes shorter than it is: kept, never removed there, and asked for again" ;;
	again) echo "a number that a message has had is never another one's, and no file is written over" ;;
	unshown) echo "messages that are here but not in the list stay on the server, and it's said" ;;
	emptied) echo "a mailbox emptied elsewhere: what's here is known to be the only one" ;;
	bad) echo "a file that isn't what it was is fetched again, after a new start too; what was here is kept, and that's said once" ;;
	ends) echo "a letter that ends Mail is put aside at the next start, one that didn't isn't" ;;
	clock) echo "\"after 14 days\" with a clock that's ahead, behind or not set" ;;
	twice) echo "drafts saved while the account starts anew, on a slow disk: each once" ;;
	alone) echo "a second Mail leaves the messages to the first" ;;
	unread) echo "a file with a bad place: Mail goes on, and fetches it again" ;;
	faults) echo "every call to the store and the disk failing, one after another: nothing is missing afterwards" ;;
	many) echo "a long list: compared in a time that grows with its length" ;;
	setup) echo "setting up: IMAP first, POP3 only where nobody at all answers for IMAP" ;;
	esac; }
for c in ${CASES:-signing bytes cut quit names trouble rules disk damage listing index stale hidden short again unshown emptied bad ends clock mail twice alone unread many setup faults killed}; do
	[ "$c" = killed ] && continue
	fresh
	a=; case $c in cut|faults|hidden) a=${STEP:-1} ;; esac; [ "$c" = many ] && a=${MANY:-4000}
	one "$D/src" "$c" $a; r=$?
	grep -E '^FAIL|^     ' "$D/out"; [ $r -lt 2 ] || tail -3 "$D/err"
	ok $r "$(words "$c") ($(tail -1 "$D/out" | sed 's/^[a-z]*: //'))"
done
case " ${CASES:-killed} " in *" killed "*)
	fresh; rm -rf box first; mkdir box; for i in $(seq 300); do printf 'Subject: %s\r\n\r\nletter %s %s\r\n' "$i" "$i" "$(head -c $((i * 17)) /dev/zero | tr '\0' x)" > "box/$(printf '%05d,K%s' "$i" "$i")"; done; cp -a box first
	echo "slow 2" > conf; k=0
	for i in $(seq 150); do
		"$D/src/t" run "$D/dir" > "$D/out" 2>> "$D/errs" & p=$!
		( sleep "0.$(printf '%03d' $((RANDOM % 700 + 60)))"; kill -9 $p 2> /dev/null ) & q=$!
		wait $p 2> /dev/null; r=$?; kill $q 2> /dev/null; wait $q 2> /dev/null
		grep -q finished "$D/out" && [ $r = 0 ] && break; k=$((k + 1))
	done
	: > conf; one "$D/src" run; one "$D/src" ran; r=$?; grep -E '^FAIL|^     ' "$D/out"
	ok $r "Mail killed $k times while it fetched" ;;
esac
ok "$(grep -cE 'ERROR: AddressSanitizer|runtime error|CRITICAL' "$D/errs")" "no memory error"
grep -m3 -A8 -E 'ERROR: AddressSanitizer|runtime error|CRITICAL' "$D/errs"
ok "$(grep -c 'IN THE CLEAR' log)" "nothing was said in the clear"
[ -s server.err ] && tail -3 server.err
echo "== $((n - bad)) passed, $bad failed"; [ "$bad" = 0 ]
