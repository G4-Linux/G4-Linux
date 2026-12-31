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
WRAP=$(printf -- '-Wl,--wrap=%s ' sqlite3_step sqlite3_exec sqlite3_prepare_v2 sqlite3_open_v2 lstat statvfs g_get_monotonic_time link read write open open64 close fsync rename unlink mkdir readdir readdir64 g_rename g_unlink g_get_real_time connect mime_parse)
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
cut	popbox.c	gboolean ok = pop_take_message(v->p, to_file, w, &e), save = FALSE;	gboolean ok = pop_take_message(v->p, to_file, w, &e) || w->got, save = FALSE;
trouble	popbox.c	if (ok && !w->got) {	if (0) {
names	popbox.c	(h->size == size || h->size < 0 || size < 0)) {	1) {
names	popbox.c	if (!w->same || v->m->doubt)	if (1)
names	popbox.c	if (uidl && !g_hash_table_add(twice, (gpointer)uidl))	if (0)
names	popbox.c	return pop_no_names(host, err);	return pop_no_names(host, NULL);
names	popbox.c	v->numbers = only_numbers(count, names);	v->numbers = FALSE;
names	popbox.c	if (was) {	if (0) {
names	popbox.c	gboolean check = !v->numbers && seen && pop_has_top(v->p);	gboolean check = FALSE;
names	popbox.c	if (another_letter(v, w->same, w->top->str, w->top->len, TRUE)) {	if (0) {
names	popbox.c	yes = (i || both) && g_strcmp0(	yes = both && g_strcmp0(
names	popbox.c	MAX(now, 1) + EARLIER_SERVER, 0, 0);	MAX(now, 1), 0, 0);
names	store.c	, "DELETE FROM popboxes WHERE account=?"	
reads	pop.c	if (!p->asked && !command(p, "QUIT", &e))	if (!p->asked && (command(p, "DELE 1", NULL), !command(p, "QUIT", &e)))
disk	popbox.c	return write_all(w->fd, d, n) || disk_error(err);	return write_all(w->fd, d, n) || 1;
away	popbox.c	if (!store_on_disk(b->db))	if (0)
away	sync.c	if (store_on_disk(db))	if (1)
damage	popbox.c	if (whole && files->len && inbox && sent) {	if (0) {
damage	popbox.c	if (kept_already(b, sizes, raw, uid)) {	if (1) {
mail	popbox.c	ok = delete_uid(b, f->id, uid, gone) || disk_error(err);	move_uid(b, f->id, uid, f->id);
many	popbox.c	if (m->settled && !v->look &&	if (0 &&
setup	account.c	const CfgServer *in = a->want == IN_POP ? &c.pop : &c.in;	const CfgServer *in = c.pop.ok ? &c.pop : &c.in;
setup	account.c	nobody_at(a->imap_host, 993) && nobody_at(a->imap_host, 143));	1);
setup	account.c	c->oauth_only |= c->which != 3;	c->oauth_only = TRUE;
setup	account.c	there = e && e->code == MAIL_ERR_POP3;	there = 0;
listing	popbox.c	whole = list_files(acct, NULL, ".eml", files);	list_files(acct, NULL, ".eml", files);
index	popbox.c	if (whole && files->len) {	if (0) {
stale	popbox.c	if (!in_it)	if (0)
hidden	popbox.c	good = store_show_hidden(b->db, acct) && good;	;
short	popbox.c	if (w->is) {            /* (one whose file was missing or bad, or that came short) */	if (0) {
short	popbox.c	return w->size > w->got + w->bare && !says_its_end(d, n);	return FALSE;
short	popbox.c	&& !says_its_end(d, n);	;
short	popbox.c	|| h->lost || more > 0 || (open && !more && !w->shorter && (h->part > 0 || differs));	|| h->lost || h->part > 0;
short	popbox.c	better ? MAX(h->part, !h->lost) :	better ? h->part :
found	popbox.c	open && (h->part > 0 || w->shorter) ? MIN(	h->part > 0 ? MIN(
short	popbox.c	begins = !complete && old && len <= n && !memcmp(old, d, len);	begins = FALSE;
short	popbox.c	if (!h->uid || h->part <= 0 || v->asked)	if (1)
short	popbox.c	(h->part < PART_MOST ? v->hourly : v->daily)	(h->part < PART_MOST && v->hourly)
short	popbox.c	v->estimates = !v->cuts && n > SHORT_MOST && n * 4 > v->had->len;	v->estimates = FALSE;
short	popbox.c	v->estimates = !v->cuts && n >	v->estimates = n >
short	popbox.c	v->daily && h == v->sample :	0 :
short	popbox.c	if (!h && w->again && !v->numbers && !another_letter(v, w->same, d, n, FALSE))	if (!d && !n)
short	popbox.c	ok = keeps >= 0 && (!over || same_file(acct, w->uid, w->to) || put_apart(b, w->to, TRUE));	ok = keeps >= 0;
short	popbox.c	((stays && link(from, to) == 0) || rename(from, to) == 0)	rename(from, to) == 0
short	popbox.c	if ((w->dropped = keeps == 2))	if (0)
found	popbox.c	&& (h->part > 0 || differs));	&& h->part > 0);
found	popbox.c	better ? MAX(h->part, !h->lost) :	better ? h->part :
found	popbox.c	open && (h->part > 0 || w->shorter) ? MIN(	h->part > 0 || (h->size < 0 && w->shorter) ? MIN(
found	popbox.c	const gboolean back = h && h->lost && w->shorter && here_again(acct, h, w);	const gboolean back = FALSE;
found	popbox.c	if (back)	if (0)
found	popbox.c	errno == ENOENT ? -1 : G_MAXINT64 / 2;	-1;
found	popbox.c	const gboolean other = h && h->uid && !h->part && h->size >= 0 && h->size != w->size && differs;	const gboolean other = FALSE;
found	popbox.c	const gboolean other = h && h->uid && !h->part	const gboolean other = h && !h->part
found	popbox.c	if (!h && w->tells && w->same && !g_strcmp0(w->same->head, w->head))	if (0)
names	popbox.c	if (w->same && !w->again && !w->check && w->same->uidl && !w->same->gone && load_ids(v, w->same)) {	if (0) {
short	popbox.c	v->cuts = cuts && !other && days - cuts < CUTS_FOR;	v->cuts = FALSE;
short	popbox.c	v->cuts = cuts && !other && days - cuts < CUTS_FOR;	v->cuts = cuts != 0;
short	popbox.c	const int cut_short = v.estimates ? v.much : v.shorter;	const int cut_short = v.estimates ? 0 : v.shorter;
short	popbox.c	return missing > MUCH && missing > w->size / 4;	return missing > w->size / 4;
short	popbox.c	return missing > MUCH && missing > w->size / 4;	return missing > MUCH;
disk	popbox.c	(guint64)s.f_bavail * s.f_frsize < DISK_FULL;	FALSE;
away	store.c	int store_again(void) { return away_lasts(NULL) ? 60 : 5; }	int store_again(void) { return 5; }
away	store.c	if (!away_lasts(&why))	if (away_lasts(&why) || 1)
away	store.c	note_away(!opened, 	if (!opened) note_away(TRUE, 
away	store.c	now - away_last > 2 * AWAY_LASTS)	FALSE)
away	store.c	now - away_last > 2 * AWAY_LASTS)	now - away_last > AWAY_LASTS / 2)
away	sync.c	if (g_strcmp0(say, said))	if (!said)
short	popbox.c	w->rest = h && open && more > 0 && more <= w->got;	w->rest = h && open && (more > 0 || h->part > 0);
short	popbox.c	w->rest = h && open && more > 0 && more <= w->got;	w->rest = h && open && more > 0;
again	popbox.c	gboolean ok = (over || is_there(to) == 0) && rename(from, to) == 0;	gboolean ok = rename(from, to) == 0;
again	popbox.c	taken = have_file(acct, (guint32)next + i);	;
unshown	popbox.c	return good || !go_on(u) || popbox_cant_read(err);	return TRUE;
unshown	popbox.c	dbg("%s: file %u isn't in the store, and can't be read", b->a->id, uid);	put_apart(b, uid, FALSE);
unshown	sync.c	else if (g_atomic_int_get(&w->cant_read) && !popbox_cant_read(&e))	else if (0)
emptied	popbox.c	if (h->uidl && !h->num && !h->gone && !g_hash_table_contains(asked, h)) {	if (0) {
bad	popbox.c	drop_known(missing, files);	drop_known(missing, files); do_sql(b->db, "UPDATE popped SET lost=0 WHERE account=?1", acct, 0, 0, 0);
bad	popbox.c	d[n] = 0;                       /* (whoever	/* (whoever
bad	popbox.c	const int keeps = store_row(s, &failed) ? sqlite3_column_int(s, 0) : 0;	const int keeps = 0;
bad	popbox.c	gboolean failed = FALSE, other = store_row(s, &failed);	gboolean failed = FALSE, other = FALSE;
bad	popbox.c	last > MAX(told, b->said_day);	0;
bad	sync.c	char *t = popbox_told(b, &day);	char *t = NULL;
ends	popbox.c	!after_a_fall(b, go_on, u) || !leave_aside(b, &others_now)	!leave_aside(b, &others_now)
ends	popbox.c	if (set_stuck(b, !after_a_fall(b, go_on, u) || !leave_aside(b, &others_now))) {	if (!after_a_fall(b, go_on, u) || !leave_aside(b, &others_now)) {
ends	popbox.c	int well = before < 2 ? reads_well(one, go_on, u) : 0;	int well = 0;
ends	popbox.c	int well = before < 2 ? reads_well(one, go_on, u) : 0;	int well = reads_well(one, go_on, u);
ends	popbox.c	sig != SIGSEGV && sig != SIGBUS && sig != SIGILL && sig != SIGFPE;	!sig;
ends	popbox.c	if (before >= most) {	{
ends	popbox.c	leaving = TRUE;	return (void)g_mutex_unlock(&holds_lock);
clock	popbox.c	days += now >= day_at + NEW_DAY;	days = (int)(now / DAY);
clock	popbox.c	if (today - day > KEEP_FOUND) {	if (0) {
alone	popbox.c	flock(h->fd, LOCK_EX | LOCK_NB) != 0 &&	0 &&
bad	popbox.c	is_lost(b, (guint32)uid);	;
unread	popbox.c	if (!d || got < n) {	if (!d) {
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
	quit) echo "QUIT's answer lost, or a no: it makes no difference" ;;
	names) echo "UIDLs used again, for a letter as long too; all new, all the same, or none" ;;
	trouble) echo "a message that can't be read doesn't keep the others" ;;
	reads) echo "nothing is removed from the server, whatever is done here, and whatever an account's file says from earlier" ;;
	disk) echo "a full disk: it's said, and later all is here, once" ;;
	away) echo "the store can't be opened for a while: nothing is fetched into an empty one" ;;
	damage) echo "a damaged store, none, or an old one: all the mail is there, once" ;;
	mail) echo "moves, marks, drafts, Sent, mailboxes and searching, without the network" ;;
	listing) echo "the list of what's here breaks off: nothing is taken for a stray, or for missing" ;;
	index) echo "a damaged index that nobody knows of: each message is here once, where it was" ;;
	stale) echo "what's to be deleted in one mailbox, and is in another by now, stays" ;;
	hidden) echo "messages on their way when the store was damaged can be seen again" ;;
	short) echo "a message that comes shorter than it is: kept, asked for again, and only a longer one takes its place" ;;
	found) echo "what's here of a message and what comes, the store lost or not: the better one stays, and neither a part nor a damaged one is taken for it" ;;
	again) echo "a number that a message has had is never another one's, and no file is written over" ;;
	unshown) echo "messages that are here but not in the list are in it again as soon as can be, and it's said" ;;
	emptied) echo "a mailbox emptied elsewhere: what's here is known to be the only one" ;;
	bad) echo "a file that's gone or isn't what it was is fetched again; what was here is kept, and that's said until it's read" ;;
	ends) echo "a letter that ends Mail is put aside at the next start, and nobody reads it before; one that didn't isn't" ;;
	clock) echo "what was put aside is kept for 30 days, however the clock jumps" ;;
	twice) echo "drafts saved while the account starts anew, on a slow disk: each once" ;;
	alone) echo "a second Mail leaves the messages to the first" ;;
	unread) echo "a file with a bad place: Mail goes on, and fetches it again" ;;
	faults) echo "every call to the store and the disk failing, one after another: nothing is missing afterwards" ;;
	many) echo "a long list: compared in a time that grows with its length" ;;
	setup) echo "setting up: IMAP first, POP3 only where nobody at all answers for IMAP" ;;
	esac; }
for c in ${CASES:-signing bytes cut quit names trouble reads disk away damage listing index stale hidden short found again unshown emptied bad ends clock mail twice alone unread many setup faults killed}; do
	[ "$c" = killed ] && continue
	fresh
	a=; case $c in cut|faults|hidden) a=${STEP:-1} ;; esac; [ "$c" = many ] && a=${MANY:-4000}
	one "$D/src" "$c" $a; r=$?
	grep -E '^FAIL|^     ' "$D/out"; [ $r -lt 2 ] || tail -3 "$D/err"
	ok $r "$(words "$c") ($(tail -1 "$D/out" | sed 's/^[a-z]*: //'))"
done
case " ${CASES:-killed} " in *" killed "*)
	rm -rf box; mkdir box; for i in $(seq 300); do printf 'Subject: %s\r\n\r\nletter %s %s\r\n' "$i" "$i" "$(head -c $((i * 17)) /dev/zero | tr '\0' x)" > "box/$(printf '%05d,K%s' "$i" "$i")"; done
	k=0 r=0
	# (all of them are here after a few times: then with a new home)
	for round in $(seq 12); do
		fresh; echo "slow 2" > conf
		for i in $(seq 40); do
			"$D/src/t" run "$D/dir" > "$D/out" 2>> "$D/errs" & p=$!
			( sleep "0.$(printf '%03d' $((RANDOM % 500 + 60)))"; kill -9 $p 2> /dev/null ) & q=$!
			wait $p 2> /dev/null; e=$?; kill $q 2> /dev/null; wait $q 2> /dev/null
			grep -q finished "$D/out" && [ $e = 0 ] && break; k=$((k + 1))
		done
		: > conf; one "$D/src" run; one "$D/src" ran || r=1; grep -E '^FAIL' "$D/out"
	done
	grep -E '^     ' "$D/out"
	ok $r "Mail killed $k times while it fetched" ;;
esac
ok "$(grep -cE 'ERROR: AddressSanitizer|runtime error|CRITICAL' "$D/errs")" "no memory error"
grep -m3 -A8 -E 'ERROR: AddressSanitizer|runtime error|CRITICAL' "$D/errs"
ok "$(grep -c 'IN THE CLEAR' log)" "nothing was said in the clear"
ok "$(cat deleted 2> /dev/null | wc -l)" "the server was never told to remove a message"
# shellcheck disable=SC2046
ok "$(for c in $CORE; do strings -a "$D/src/$c.o"; done | grep -cw DELE)" "and Mail doesn't know how"
[ -s server.err ] && tail -3 server.err
echo "== $((n - bad)) passed, $bad failed"; [ "$bad" = 0 ]
