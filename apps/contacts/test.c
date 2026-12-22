/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Undo and the sync together, against a CardDAV server that's a test's own: scripts/tests/contacts-undo-sync.sh
 * runs it. The server is also changed directly, as another device would, through curl. */
#include "contacts.h"
#include "../dav/dav.h"
#include <fcntl.h>
#include <glib/gstdio.h>
#include <sys/wait.h>
#include <unistd.h>

GtkApplication *app;
GtkWidget *main_window;
static Contact *editing;                /* the card being changed in the window, for these tests */

/* The window's part, for a test without one. */
gboolean card_editing(void) { return editing != NULL; }
Contact *card_contact(void) { return editing; }
void card_forget(Contact *c) { if (c == editing) editing = NULL; }
void card_merge(Contact *c, Contact *now) { (void)c; (void)now; }
void window_forget(Contact *c, Book *b) { (void)c; (void)b; }

static int passes, fails;
#define CHECK(ok, ...) do { if (ok) passes++; else { fails++; g_print("FAIL %s:%d: ", __FILE__, __LINE__); \
	g_print(__VA_ARGS__); g_print("\n"); } } while (0)

static const char *url, *auth;

static void turn(void)
{
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static char *curl(const char *what, const char *file, const char *data)
{
	g_autofree char *u = g_strdup_printf("%s%s", url, file);
	const char *argv[16] = {"curl", "-s", "-u", auth, "-X", what, u, NULL};
	if (data) {
		argv[7] = "--data-binary", argv[8] = data, argv[9] = "-H", argv[10] = "Content-Type: text/vcard", argv[11] = NULL;
	}
	char *out = NULL;
	g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &out, NULL, NULL, NULL);
	return out ? out : g_strdup("");
}

/* How many cards the server has with these words, and in how many of its files. */
static int there(const char *words)
{
	g_autofree char *all = curl("GET", "", NULL);
	int n = 0;
	for (char *p = all; (p = strstr(p, words)); p++)
		n++;
	return n;
}

static int here(const char *words)
{
	g_autoptr(GPtrArray) l = store_people(NULL, NULL, words);
	return (int)l->len;
}

static int notes;                       /* what the last sync had to say */

/* A sync, and the window hasn't heard of what it wrote yet. */
static void fetch(void)
{
	SyncTarget t = {.kind = DAV_CARDDAV, .root = vdir_root(DAV_CARDDAV)};
	SyncResult *r = sync_now(&t, NULL, FALSE);
	GHashTableIter it;
	gpointer k, v;
	g_hash_table_iter_init(&it, r->errors);
	while (g_hash_table_iter_next(&it, &k, &v))
		CHECK(FALSE, "sync: %s", (char *)v);
	notes = (int)r->notes->len;
	sync_result_free(r);
	g_free(t.root);
}

static void sync_it(void)
{
	fetch();
	store_rescan();
	turn();
}

static FileUndoResult undo(gboolean redo)
{
	g_autofree char *uid = NULL;
	return store_undo(redo, &uid);
}

static Contact *one(const char *words)
{
	g_autoptr(GPtrArray) l = store_people(NULL, NULL, words);
	return l->len == 1 ? l->pdata[0] : NULL;
}

static void rename_to(Contact *c, const char *first)
{
	g_free(c->first);
	c->first = g_strdup(first);
	contact_save(c, NULL);
	turn();
}

static Contact *make(Book *b, const char *first, const char *last)
{
	Contact *c = contact_new(b, FALSE);
	turn();
	g_free(c->last);
	c->last = g_strdup(last);
	rename_to(c, first);
	return c;
}

/* The one card of this family name, here and there, with this first name; nothing else of it anywhere. */
static void only(const char *first, const char *last, const char *when)
{
	g_autofree char *full = g_strdup_printf("FN:%s %s", first, last), *any = g_strdup_printf(" %s\r\n", last);
	CHECK(here(last) == 1 && one(last) && !g_strcmp0(one(last)->first, first), "%s: here, once, as %s (%d)", when, first, here(last));
	CHECK(there(full) == 1 && there(any) == 1, "%s: there, once, as %s (%d, %d)", when, first, there(full), there(any));
}

static void none(const char *last, const char *when)
{
	g_autofree char *any = g_strdup_printf(" %s\r\n", last);
	CHECK(!here(last) && !there(any), "%s: gone here (%d) and there (%d)", when, here(last), there(any));
}

/* Another device changes the card's first name. */
static void other_device(const char *last, const char *from, const char *to, const char *file)
{
	(void)last;
	g_autofree char *was = curl("GET", file, NULL);
	g_auto(GStrv) parts = g_strsplit(was, from, -1);
	g_autofree char *now = g_strjoinv(to, parts), *r = curl("PUT", file, now);
}

/* ---- A sync cut short ---- */

static char *self;

/* A sync in a program of its own, stopped at a step (G4_SYNC_DIE) or with no room from a write on (G4_SYNC_FULL). */
static int sync_child(const char *what, int n)
{
	g_auto(GStrv) env = g_get_environ();
	g_autofree char *v = g_strdup_printf("%d", n);
	if (what)
		env = g_environ_setenv(env, what, v, TRUE);
	char *argv[] = {self, (char *)url, (char *)auth, "--sync", NULL};
	int st = 0;
	CHECK(g_spawn_sync(NULL, argv, env, 0, NULL, NULL, NULL, NULL, &st, NULL), "started");
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static void add_there(const char *file, const char *line)
{
	g_autofree char *card = curl("GET", file, NULL);
	char *end = strstr(card, "END:VCARD");
	CHECK(end, "the server's card %s", file);
	if (!end)
		return;
	g_autofree char *head = g_strndup(card, end - card), *more = g_strconcat(head, line, "\r\nEND:VCARD\r\n", NULL);
	g_free(curl("PUT", file, more));
}

enum { BOTH, SAME, THEIRS, AGAIN, CASES };
static const char *const case_name[] = {"different things", "the same thing", "only there", "different things, and there again after the cut"};

/* One card changed as the case says; file: its file's name, path: where it is. */
static void prepare(Book *b, int how, const char *last, char **file, char **path)
{
	make(b, "Ana", last);
	CHECK(sync_child(NULL, 0) == 0, "sent");
	Contact *c = one(last);
	*file = g_strdup(c ? c->file : "");
	*path = g_build_filename(b->dir, *file, NULL);
	if (how == SAME)
		other_device(last, "Ana", "Anahera", *file);
	else
		add_there(*file, "TITLE:Baker");
	if (how != THEIRS)
		rename_to(one(last), "Anika");
	turn();
}

/* Our file is ours or finished, whatever happened. */
static void whole(int how, const char *path, const char *when, int n)
{
	g_autofree char *now = NULL;
	g_file_get_contents(path, &now, NULL, NULL);
	gboolean ours = now && strstr(now, "FN:Anika"), theirs = now && strstr(now, "FN:Anahera");
	CHECK(now && g_str_has_suffix(g_strchomp(now), "END:VCARD"), "%s %d: a whole card", when, n);
	if (how == THEIRS)
		return;
	if (how == SAME && theirs) {    /* then ours is beside it already */
		g_autofree char *dir = g_path_get_dirname(path), *all = NULL;
		const char *argv[] = {"grep", "-rlE", "--include=*.vcf", "--exclude-dir=.g4base", "FN:Anika .*other version", dir, NULL};
		g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &all, NULL, NULL, NULL);
		ours = all && *all;
	}
	CHECK(ours, "%s %d (%s): our change is there\n%s", when, n, case_name[how], now);
}

static void settled(int how, const char *last, const char *when, int n)
{
	for (int i = 0; i < 2; i++)
		CHECK(sync_child(NULL, 0) == 0, "synced");
	store_rescan();
	turn();
	g_autoptr(GPtrArray) all = store_people(NULL, NULL, last);
	int second = 0;
	for (guint i = 0; i < all->len; i++)
		second += strstr(((Contact *)all->pdata[i])->last, "(other version)") != NULL;
	g_autofree char *mine = g_strdup_printf("FN:Anika %s", last), *hers = g_strdup_printf("FN:Anahera %s", last), *any = g_strdup_printf(" %s", last);
	(void)any;
	if (how == SAME)
		CHECK(all->len == 2 && second == 1 && there(mine) == 1 && there(hers) == 1, "%s %d: both, once each (%u, %d; %d, %d)", when, n,
		      all->len, second, there(mine), there(hers));
	else if (how == AGAIN)
		CHECK(all->len - second == 1 && second <= 1 && there(mine) >= 1, "%s %d: ours kept, no more than one beside it (%u, %d)", when, n, all->len, second);
	else
		CHECK(all->len == 1 && !second && there(how == THEIRS ? "FN:Ana " : mine) >= 1, "%s %d (%s): one card (%u)", when, n, case_name[how], all->len);
	if (how != SAME) {
		int jobs = 0;
		for (guint i = 0; i < all->len; i++) {
			g_autofree char *p = g_build_filename(((Contact *)all->pdata[i])->book->dir, ((Contact *)all->pdata[i])->file, NULL), *t = NULL;
			g_file_get_contents(p, &t, NULL, NULL);
			jobs += t && strstr(t, "TITLE:Baker") && (how != AGAIN || strstr(t, "NOTE:Later"));
		}
		CHECK(jobs == 1, "%s %d (%s): theirs too (%d)", when, n, case_name[how], jobs);
	}
	/* out of the way of the next */
	for (guint i = 0; i < all->len; i++)
		contact_delete(all->pdata[i], NULL);
	turn();
	CHECK(sync_child(NULL, 0) == 0, "cleared");
	store_rescan();
	turn();
}

static void cut_short(Book *b)
{
	for (int how = 0; how < CASES; how++) {
		int n = 1, st = 99;
		for (; st == 99 && n < 40; n++) {
			g_autofree char *last = g_strdup_printf("Cut%c%c", 'a' + how, 'a' + n), *file = NULL, *path = NULL;
			prepare(b, how, last, &file, &path);
			st = sync_child("G4_SYNC_DIE", n);
			CHECK(st == 99 || st == 0, "cut at %d: %d", n, st);
			whole(how, path, "cut at", n);
			if (how == AGAIN)
				add_there(file, "NOTE:Later");
			settled(how, last, "cut at", n);
		}
		g_print("  %s: cut at each of %d steps\n", case_name[how], n - 2);
		CHECK(n > 4 && n < 40, "steps: %d", n);
		for (n = 1; how != AGAIN && n <= 4; n++) {
			g_autofree char *last = g_strdup_printf("Full%c%c", 'a' + how, 'a' + n), *file = NULL, *path = NULL;
			prepare(b, how, last, &file, &path);
			CHECK(sync_child("G4_SYNC_FULL", n) == 0, "no room, and no crash");
			whole(how, path, "no room from write", n);
			settled(how, last, "no room from write", n);
		}
	}
}

/* The same on a disk that is really full (a small file system of the test's own: contacts-undo-sync.sh). */
static void full_disk(Book *b)
{
	for (int how = 0; how < AGAIN; how++)
		for (int room = 0; room < 3; room++) {
			g_autofree char *last = g_strdup_printf("Real%c%c", 'a' + how, 'a' + room), *file = NULL, *path = NULL;
			prepare(b, how, last, &file, &path);
			g_autofree char *fill = g_build_filename(b->dir, ".filler", NULL);
			int fd = open(fill, O_WRONLY | O_CREAT | O_TRUNC, 0600), sz = 0;
			char block[4096] = {1};
			while (write(fd, block, sizeof block) == sizeof block)
				sz++;
			CHECK(sz > 0 && ftruncate(fd, (off_t)(sz - room) * 4096) == 0, "filled");
			close(fd);
			sync_child(NULL, 0);
			whole(how, path, "pages free", room);
			g_unlink(fill);
			settled(how, last, "pages free", room);
		}
}

/* ---- A server in trouble ---- */

static int errors;

/* A sync while the server answers as these lines say (scripts/tests/dav-refuse.py; NULL: as usual). */
static void sync_said(const char *say, gboolean force)
{
	const char *control = g_getenv("REFUSE");
	g_file_set_contents(control, say ? say : "", -1, NULL);
	SyncTarget t = {.kind = DAV_CARDDAV, .root = vdir_root(DAV_CARDDAV)};
	SyncResult *r = sync_now(&t, NULL, force);
	errors = (int)g_hash_table_size(r->errors);
	notes = (int)r->notes->len;
	sync_result_free(r);
	g_free(t.root);
	g_file_set_contents(control, "", -1, NULL);
	store_rescan();
	turn();
}

/* The wait a busy server asked for is over. */
static void waited(void)
{
	g_autofree char *root = vdir_root(DAV_CARDDAV), *lock = g_build_filename(root, ".sync-bob-1.lock", NULL);
	g_file_set_contents(lock, "", -1, NULL);
}

static void sync_told(const char *method, int status)
{
	waited();
	g_autofree char *say = method ? g_strdup_printf("%s %d", method, status) : NULL;
	sync_said(say, FALSE);
}

/* How often the server's been asked anything. */
static int asked(void)
{
	g_autofree char *f = g_strconcat(g_getenv("REFUSE"), ".count", NULL), *t = NULL;
	int n = 0;
	g_file_get_contents(f, &t, NULL, NULL);
	for (char *p = t; p && (p = strchr(p, '\n')); p++)
		n++;
	return n;
}

static void say_no(Book *b)
{
	static const int codes[] = {403, 400, 413, 401, 429, 503, 507, 500};
	for (guint i = 0; i < G_N_ELEMENTS(codes); i++) {
		int st = codes[i];
		gboolean no = st == 403 || st == 400 || st == 413;
		g_autofree char *last = g_strdup_printf("Nope%c", 'a' + (int)i);
		make(b, "Ana", last);
		sync_told(NULL, 0);
		rename_to(one(last), "Anika");
		for (int k = 0; k < 3; k++) {
			sync_told("PUT", st);
			CHECK(here(last) == 1 && one(last) && !strcmp(one(last)->first, "Anika"), "%d: what was typed stays", st);
			/* no: said once. A 500: the second time. No room, or signed out: an error. Busy: not a word. */
			CHECK(errors == (st == 401 || st == 507) && notes == (no ? !k : st == 500 ? k == 1 : 0),
			      "%d, time %d: said as it should be (%d, %d)", st, k, errors, notes);
		}
		g_autofree char *old = g_strdup_printf("FN:Ana %s", last);
		CHECK(there(old) == 1, "%d: the server's is as it was", st);
		sync_told(NULL, 0);
		only("Anika", last, "sent, once it's allowed");

		/* refused, and changed there too */
		rename_to(one(last), "Anya");
		add_there(one(last)->file, "TITLE:Baker");
		sync_told("PUT", st);
		CHECK(here(last) == 1 && !strcmp(one(last)->first, "Anya"), "%d: ours stays, with theirs", st);
		sync_told(NULL, 0);
		only("Anya", last, "both");
		CHECK(there("TITLE:Baker") == 1, "%d: theirs too", st);

		/* a new one refused */
		g_autofree char *fresh = g_strdup_printf("Fresh%c", 'a' + (int)i);
		make(b, "Ngaio", fresh);
		sync_told("PUT", st);
		sync_told("PUT", st);
		CHECK(here(fresh) == 1, "%d: a new card stays", st);
		sync_told(NULL, 0);
		only("Ngaio", fresh, "a new card, sent later");

		/* a delete refused */
		contact_delete(one(last), NULL);
		turn();
		sync_told("DELETE", st);
		if (no)
			CHECK(here(last) == 1 && notes == 1, "a delete that isn't allowed: it's back, and that's said (%d, %d)", here(last), notes);
		else
			CHECK(there("TITLE:Baker") == 1 && !here(last), "%d: not deleted there yet, and still deleted here", st);
		if (here(last))
			contact_delete(one(last), NULL);
		turn();
		sync_told(NULL, 0);
		none(last, "deleted, once it's allowed");
	}

	g_print("one card the server fails at, and the others\n");
	make(b, "Bad", "Orange");
	for (int k = 0; k < 4; k++) {
		g_autofree char *last = g_strdup_printf("Good%c", 'a' + k);
		make(b, "Kiri", last);
		sync_said("PUT 500 Orange", FALSE);
		only("Kiri", last, "sent, though another can't be");
		CHECK(here("Orange") == 1 && !there("Orange") && !errors && notes == (k == 1), "one bad card, time %d (%d, %d)", k, errors, notes);
	}
	contact_delete(one("Orange"), NULL);
	turn();
	sync_told(NULL, 0);
	none("Orange", "never sent");

	g_print("a server that fails at all of them\n");
	Contact *known = make(b, "Wiremu", "Known");
	sync_told(NULL, 0);
	for (int k = 0; k < 10; k++) {
		g_autofree char *last = g_strdup_printf("Lot%c", 'a' + k);
		make(b, "Moana", last);
	}
	known = one("Known");
	add_there(known->file, "TITLE:Potter");
	int before = asked();
	sync_said("PUT 500", FALSE);
	CHECK(errors == 1 && asked() - before < 14, "it stops trying (%d asked, %d errors)", asked() - before, errors);
	CHECK(here("Lot") == 10 && !there("Moana"), "all still here");
	g_autofree char *kp = g_build_filename(b->dir, one("Known")->file, NULL), *kt = NULL;
	g_file_get_contents(kp, &kt, NULL, NULL);
	CHECK(kt && strstr(kt, "TITLE:Potter"), "and what's new there still comes");
	sync_told(NULL, 0);
	CHECK(there("FN:Moana") == 10 && here("Lot") == 10, "sent, once it's well");

	g_print("one card it can't give\n");
	add_there(one("Lota")->file, "TITLE:Weaver");
	add_there(one("Lotb")->file, "TITLE:Weaver");
	{
		g_autofree char *say = g_strdup_printf("REPORT 500\nGET 500 %s", one("Lota")->file);
		for (int k = 0; k < 2; k++) {
			sync_said(say, FALSE);
			CHECK(!errors && notes == !k && here("Lot") == 10, "said once (%d, %d), and none lost", errors, notes);
		}
		g_autofree char *pa = g_build_filename(b->dir, one("Lota")->file, NULL), *pb = g_build_filename(b->dir, one("Lotb")->file, NULL);
		g_autofree char *ta = NULL, *tb = NULL, *tc = NULL;
		g_file_get_contents(pa, &ta, NULL, NULL);
		g_file_get_contents(pb, &tb, NULL, NULL);
		CHECK(!strstr(ta, "Weaver") && strstr(tb, "Weaver"), "the other came");
		sync_told(NULL, 0);
		g_file_get_contents(pa, &tc, NULL, NULL);
		CHECK(strstr(tc, "Weaver"), "and this one, once it can");
	}

	g_print("a busy server\n");
	make(b, "Tane", "Busy");
	sync_said("PROPFIND 503 - 3600", FALSE);
	CHECK(!errors && !notes, "not a word (%d, %d)", errors, notes);
	before = asked();
	sync_said(NULL, FALSE);
	CHECK(asked() == before && !errors && !notes, "left alone for as long as it asked (%d)", asked() - before);
	sync_said(NULL, TRUE);
	CHECK(asked() == before && !errors && notes == 1, "somebody asks for a sync: they're told why not (%d)", notes);
	waited();
	g_autoptr(GDateTime) soon = g_date_time_new_from_unix_utc(g_get_real_time() / G_USEC_PER_SEC + 3);
	g_autofree char *date = g_date_time_format(soon, "PUT 429 - %a,_%d_%b_%Y_%H:%M:%S_GMT");
	sync_said(date, FALSE);
	before = asked();
	sync_said(NULL, FALSE);
	CHECK(asked() == before && !there("Busy"), "a date, not yet come");
	g_usleep(4 * G_USEC_PER_SEC);
	sync_said(NULL, FALSE);
	only("Tane", "Busy", "sent by itself after the wait");

}

/* As if what was missing had been so for a while. */
static void a_while(const char *dir)
{
	g_autofree char *f = g_build_filename(dir, ".g4sync.ini", NULL);
	g_autoptr(GKeyFile) k = g_key_file_new();
	if (!g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL))
		return;
	for (int i = 0; i < 2; i++) {
		const char *key = i ? "missing" : "emptied";
		gint64 at = g_key_file_get_int64(k, "Collection", key, NULL);
		if (at)
			g_key_file_set_int64(k, "Collection", key, at - 400);
	}
	g_key_file_save_to_file(k, f, NULL);
}

static int cards_in(const char *dir)
{
	int n = 0;
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *f;
	while (d && (f = g_dir_read_name(d)))
		n += g_str_has_suffix(f, ".vcf");
	if (d)
		g_dir_close(d);
	return n;
}

static Book *book_named(const char *name)
{
	for (guint i = 0; i < books->len; i++)
		if (!strcmp(((Book *)books->pdata[i])->name, name))
			return books->pdata[i];
	return NULL;
}

/* A second address book on the server, with two cards, and here. Its folder. */
static char *second(const char *name)
{
	g_autofree char *at = g_strdup_printf("%s../%s/", url, name);
	g_autofree char *say = g_strdup_printf("<?xml version=\"1.0\"?><d:mkcol xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:carddav\"><d:set><d:prop>"
		"<d:resourcetype><d:collection/><c:addressbook/></d:resourcetype><d:displayname>%s</d:displayname></d:prop></d:set></d:mkcol>", name);
	const char *argv[] = {"curl", "-s", "-u", auth, "-X", "MKCOL", at, "-H", "Content-Type: application/xml", "--data", say, NULL};
	g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, NULL, NULL);
	sync_said(NULL, FALSE);
	Book *b = book_named(name);
	CHECK(b, "%s is here", name);
	if (!b)
		return NULL;
	make(b, "One", name);
	make(b, "Two", name);
	sync_said(NULL, FALSE);
	return g_strdup(b->dir);
}

static void delete_there(const char *name)
{
	g_autofree char *at = g_strdup_printf("../%s/", name);
	g_free(curl("DELETE", at, NULL));
}

static void trouble(Book *b)
{
	g_print("a server in trouble while we look\n");
	/* each step of looking: who somebody is, where their address books are, which there are, and what's in each */
	static const char *const steps[] = {"current-user-principal", "addressbook-home-set", "getctag", "getetag", "-"};
	static const char *const how[] = {"500", "502", "503", "403", "404", "507", "empty", "self", "short", "cut"};
	for (int i = 0; i < 3; i++) {
		g_autofree char *last = g_strdup_printf("Sound%c", 'a' + i);
		make(b, "Aroha", last);
	}
	sync_said(NULL, FALSE);
	g_autofree char *dir = g_strdup(b->dir);
	int had = cards_in(dir);
	rename_to(one("Sounda"), "Hemi");
	for (guint s = 0; s < G_N_ELEMENTS(steps); s++)
		for (guint i = 0; i < G_N_ELEMENTS(how); i++) {
			g_autofree char *say = g_strdup_printf("PROPFIND %s %s", how[i], steps[s]);
			gboolean one_look = !strcmp(how[i], "self");       /* (a real answer, if it stays so: it's believed after a while) */
			for (int k = 0; k < 3; k++) {
				sync_said(say, TRUE);
				CHECK(cards_in(dir) == had && store_book_for_dir(dir), "%s, time %d: nothing's lost (%d of %d)", say, k, cards_in(dir), had);
				if (cards_in(dir) != had || !store_book_for_dir(dir))
					return;
				if (!one_look)
					a_while(dir);
				waited();
			}
			sync_said(NULL, TRUE);
			CHECK(!errors && cards_in(dir) == had, "%s, and well again", say);
		}
	only("Hemi", "Sounda", "what was changed is sent");

	g_print("an address book really deleted there\n");
	g_autofree char *gone = second("Second");
	delete_there("Second");
	for (int k = 0; k < 2; k++) {
		sync_said(NULL, FALSE);
		CHECK(gone && cards_in(gone) == 2 && !errors && !notes, "still here at look %d", k + 1);
	}
	a_while(gone);
	sync_said(NULL, FALSE);
	g_autofree char *trash = g_build_filename(g_get_user_data_dir(), "Trash", "files", "Second", NULL);
	CHECK(!g_file_test(gone, G_FILE_TEST_EXISTS) && !book_named("Second"), "gone after a while");
	CHECK(cards_in(trash) == 2, "into the Trash, under its own name (%d)", cards_in(trash));
	CHECK(cards_in(dir) == had, "and only that one");

	g_print("deleted there, with a change here that wasn't sent\n");
	g_autofree char *kept = second("Third");
	delete_there("Third");
	Contact *c = one("One Third");
	CHECK(c, "a card");
	if (c)
		rename_to(c, "Mine");
	sync_said(NULL, FALSE);
	a_while(kept);
	sync_said(NULL, FALSE);
	CHECK(cards_in(kept) == 2 && here("Mine Third") == 1 && notes == 1, "kept, and that's said (%d, %d)", cards_in(kept), notes);
	Book *t = book_named("Third");
	CHECK(t && !t->account && !t->readonly, "as this computer's own");
	sync_said(NULL, FALSE);
	CHECK(cards_in(kept) == 2 && !notes, "and it stays");

	g_print("every card deleted there\n");
	g_autofree char *bare = second("Fourth");
	{
		GDir *d = g_dir_open(bare, 0, NULL);
		const char *f;
		while (d && (f = g_dir_read_name(d)))
			if (g_str_has_suffix(f, ".vcf")) {
				g_autofree char *at = g_strdup_printf("../Fourth/%s", f);
				g_free(curl("DELETE", at, NULL));
			}
		if (d)
			g_dir_close(d);
	}
	sync_said(NULL, FALSE);
	g_free(curl("PUT", "../Fourth/new-1.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:new-1\r\nN:Later;Nia;;;\r\nFN:Nia Later\r\nEND:VCARD\r\n"));
	sync_said(NULL, FALSE);
	CHECK(cards_in(bare) == 3 && here("Nia Later") == 1, "still here at first, and what's new there comes (%d)", cards_in(bare));
	a_while(bare);
	sync_said(NULL, FALSE);
	CHECK(cards_in(bare) == 1 && book_named("Fourth"), "gone after a while, and the book stays");

	g_print("an account removed, with a change that wasn't sent\n");
	make(b, "Unsent", "Soundz");
	g_autofree char *root = vdir_root(DAV_CARDDAV), *tp = g_build_filename(g_get_user_data_dir(), "Trash", "files", "People", NULL);
	g_autofree char *names = vdir_unsent(root, "bob-1"), *none = vdir_unsent(root, "nobody");
	CHECK(names && strstr(names, "“People”") && !none, "which have something unsent (%s)", names);
	/* nowhere to put it: it stays, as this computer's own */
	g_autofree char *st = g_build_filename(dir, ".g4sync.ini", NULL), *old = NULL;
	g_file_get_contents(st, &old, NULL, NULL);
	g_chmod(root, 0500);
	vdir_forget_account(root, "bob-1");
	g_chmod(root, 0700);
	CHECK(cards_in(dir) == had + 1 && !g_file_test(st, G_FILE_TEST_EXISTS), "no room to move it: it stays here (%d)", cards_in(dir));
	g_file_set_contents(st, old, -1, NULL);
	vdir_forget_account(root, "bob-1");
	CHECK(!g_file_test(dir, G_FILE_TEST_EXISTS) && cards_in(tp) == had + 1, "in the Trash, not destroyed (%d)", cards_in(tp));
	g_autofree char *info = g_build_filename(g_get_user_data_dir(), "Trash", "info", "People.trashinfo", NULL), *said = NULL;
	g_autofree char *back = g_build_filename(root, "People", NULL), *want = g_strdup_printf("Path=%s\n", back);
	g_file_get_contents(info, &said, NULL, NULL);
	CHECK(said && strstr(said, want), "Put Back has somewhere to go");
	CHECK(g_rename(tp, back) == 0 && !vdir_unsent(root, "bob-1") && cards_in(back) == had + 1, "and it's this computer's own then");
}

/* A card as another program wrote it, with more in it than Contacts shows: a change made here leaves the rest as it was. */
static void theirs(Book *b)
{
	static const char *const lines[] = {"FN:Plumber Bob", "ORG:Acme;Research;Lab 3", "TITLE;LANGUAGE=en:Fitter", "NICKNAME:Bob,Bobby",
		"NOTE:One", "NOTE:Two", "BDAY;VALUE=text:circa 1950", "TEL;TYPE=CAR:+64 21 555 0100",
		"item1.ADR;TYPE=HOME:;;1 Queen St;Auckland;;1010;New Zealand", "item1.X-ABADR:nz", "EMAIL;TYPE=INTERNET;TYPE=X-OLD:bob@example.com"};
	const char *what[] = {"a web address", "a phone number", "the company", "the note", "the name"};
	g_print("a card from another program, changed here\n");
	g_autofree char *path = g_build_filename(b->dir, "theirs-1.vcf", NULL);
	for (guint k = 0; k < G_N_ELEMENTS(what); k++) {
		GString *t = g_string_new("BEGIN:VCARD\r\nVERSION:3.0\r\nUID:theirs-1\r\nN:;;;;\r\n");
		for (guint i = 0; i < G_N_ELEMENTS(lines); i++)
			g_string_append_printf(t, "%s\r\n", lines[i]);
		g_string_append(t, "END:VCARD\r\n");
		g_file_set_contents(path, t->str, -1, NULL);
		g_string_free(t, TRUE);
		store_rescan();
		Contact *c = contact_find("theirs-1");
		CHECK(c, "it's read");
		if (!c)
			return;
		Field *f = c->fields[F_PHONE]->pdata[0];
		switch (k) {
		case 0: g_ptr_array_add(c->fields[F_URL], field_new("home page", "https://example.com/bob")); break;
		case 1: g_free(f->value), f->value = g_strdup("+64 21 555 0199"); break;
		case 2: g_free(c->org), c->org = g_strdup("Pipes"); break;
		case 3: g_free(c->note), c->note = g_strdup("Three"); break;
		default: g_free(c->first), c->first = g_strdup("Robert"); break;
		}
		g_autofree char *now = NULL;
		CHECK(contact_save(c, NULL), "saved");
		g_file_get_contents(path, &now, NULL, NULL);
		for (guint i = 0; now && i < G_N_ELEMENTS(lines); i++) {
			const char *own[] = {"", "TEL", "ORG", "NOTE", "FN"};
			g_autofree char *line = g_strdup_printf("\r\n%s\r\n", lines[i]);
			if (!*own[k] || !g_str_has_prefix(lines[i], own[k]))
				CHECK(strstr(now, line), "with %s changed, \"%s\" stays", what[k], lines[i]);
		}
		const char *new[] = {"https://example.com/bob", "+64 21 555 0199", "ORG:Pipes", "NOTE:Three", "FN:Robert"};
		CHECK(now && strstr(now, new[k]), "%s is changed", what[k]);
	}
	g_unlink(path);
	store_rescan();
}

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	url = argv[1];                  /* the address book's, with its last slash */
	auth = argv[2];
	self = argv[0];
	if (argc > 3 && !strcmp(argv[3], "--sync")) {
		SyncTarget t = {.kind = DAV_CARDDAV, .root = vdir_root(DAV_CARDDAV)};
		SyncResult *r = sync_now(&t, NULL, FALSE);
		int st = g_hash_table_size(r->errors) ? 1 : 0;
		sync_result_free(r);
		return st;
	}
	store_init();
	store_load();
	store_undo_start();
	sync_it();
	Book *b = NULL;
	for (guint i = 0; i < books->len; i++)
		if (((Book *)books->pdata[i])->account)
			b = books->pdata[i];
	if (!b) {
		g_print("FAIL no address book came down\n");
		return 1;
	}

	if (argc > 3) {
		if (!strcmp(argv[3], "--full"))
			full_disk(b);
		else if (!strcmp(argv[3], "--refuse"))
			say_no(b);
		else if (!strcmp(argv[3], "--trouble"))
			trouble(b);
		else
			cut_short(b);
		g_print("%s: %d passed, %d failed\n", argv[3], passes, fails);
		return fails ? 1 : 0;
	}

	theirs(b);
	g_print("changed, synced, undone, synced\n");
	make(b, "Aroha", "Edited");
	sync_it();
	only("Aroha", "Edited", "made");
	rename_to(one("Edited"), "Arohanui");
	sync_it();
	only("Arohanui", "Edited", "changed");
	CHECK(undo(FALSE) == FILE_UNDO_DONE, "undo a synced change");
	sync_it();
	only("Aroha", "Edited", "undone");
	CHECK(undo(TRUE) == FILE_UNDO_DONE, "redo it");
	sync_it();
	only("Arohanui", "Edited", "redone");
	undo(FALSE);
	sync_it();
	CHECK(undo(FALSE) == FILE_UNDO_DONE, "undo making it");
	sync_it();
	none("Edited", "undone altogether");
	CHECK(undo(TRUE) == FILE_UNDO_DONE, "redo making it");
	sync_it();
	only("Aroha", "Edited", "made again");

	g_print("deleted, synced, undone, synced\n");
	make(b, "Mere", "Deleted");
	Contact *g = group_new(b, "Friends");
	group_add(g, one("Deleted"));
	turn();
	sync_it();
	contact_delete(one("Deleted"), NULL);
	turn();
	sync_it();
	none("Deleted", "deleted");
	CHECK(undo(FALSE) == FILE_UNDO_DONE, "undo a synced delete");
	sync_it();
	only("Mere", "Deleted", "back");
	g_autoptr(GPtrArray) gs = store_groups(b);
	CHECK(gs->len == 1 && group_has(gs->pdata[0], one("Deleted")), "in its group");
	CHECK(there("X-ADDRESSBOOKSERVER-MEMBER") == 1, "there too");
	CHECK(undo(TRUE) == FILE_UNDO_DONE, "redo the delete");
	sync_it();
	none("Deleted", "deleted again");
	undo(FALSE);
	contact_delete(one("Deleted"), NULL);
	turn();
	undo(FALSE);
	sync_it();
	only("Mere", "Deleted", "deleted and back with no sync between");

	g_print("changed here just after a sync brought another device's change\n");
	make(b, "Hana", "Moment");
	Contact *f = group_new(b, "Football");
	sync_it();
	g_autofree char *team = g_strdup(f->file), *member = g_strdup_printf("X-ADDRESSBOOKSERVER-MEMBER:urn:uuid:%s\r\nEND:VCARD", one("Deleted")->uid);
	other_device("Football", "END:VCARD", member, team);
	fetch();
	group_add(f, one("Moment"));
	CHECK(group_has(f, one("Moment")) && group_has(f, one("Deleted")), "both are in the group");
	sync_it();
	CHECK(there("X-ADDRESSBOOKSERVER-MEMBER") == 3, "there too (%d)", there("X-ADDRESSBOOKSERVER-MEMBER"));
	other_device("Football", "FN:Football", "FN:Soccer", team);
	fetch();
	group_remove(f, one("Deleted"));
	CHECK(!group_has(f, one("Deleted")) && group_has(f, one("Moment")), "one out of it again");
	sync_it();
	CHECK(there("FN:Soccer") == 1 && there("X-ADDRESSBOOKSERVER-MEMBER") == 2, "and its new name stays (%d)", there("FN:Soccer"));
	contact_delete(f, NULL);
	contact_delete(one("Moment"), NULL);
	turn();
	sync_it();
	none("Moment", "tidied up");

	g_print("changed on another device between\n");
	make(b, "Tama", "Between");
	sync_it();
	g_autofree char *file = g_strdup(one("Between")->file);
	rename_to(one("Between"), "Tamati");
	sync_it();
	other_device("Between", "Tamati", "Thomas", file);
	sync_it();
	only("Thomas", "Between", "their change came");
	CHECK(undo(FALSE) == FILE_UNDO_CHANGED, "undo leaves their change alone");
	sync_it();
	only("Thomas", "Between", "and it stays");
	/* theirs not fetched yet when it's undone: both changed it */
	rename_to(one("Between"), "Tom");
	sync_it();
	other_device("Between", "Tom", "Thom", file);
	CHECK(undo(FALSE) == FILE_UNDO_DONE, "undo, not knowing of theirs");
	sync_it();
	CHECK(notes == 1, "said so");
	CHECK(here("Between") == 2 && here("Thomas") == 1 && here("(other version)") == 1, "both kept: %d", here("Between"));
	CHECK(there("FN:Thom Between") == 1 && there("(other version)\r\n") >= 1, "there too");
	sync_it();
	CHECK(notes == 0 && here("Between") == 2, "and no more of them");
	{
		g_autoptr(GPtrArray) l = store_people(NULL, NULL, "(other version)");
		if (l->len)
			contact_delete(l->pdata[0], NULL);
	}
	turn();
	sync_it();
	only("Thom", "Between", "the other one deleted");
	/* deleted here and undone, changed there between */
	contact_delete(one("Between"), NULL);
	turn();
	other_device("Between", "Thom", "Thommo", file);
	undo(FALSE);
	sync_it();
	only("Thommo", "Between", "deleted and back, changed there");
	contact_delete(one("Between"), NULL);
	turn();
	sync_it();
	/* put back on another device meanwhile (the same card, so the same address), and undone here */
	{
		g_autofree char *card = g_strdup_printf("BEGIN:VCARD\r\nVERSION:3.0\r\nUID:%.*s\r\nN:Between;Theo;;;\r\nFN:Theo Between\r\nEND:VCARD\r\n",
							(int)strcspn(file, "."), file);
		g_free(curl("PUT", file, card));
	}
	undo(FALSE);
	sync_it();
	sync_it();
	CHECK(here("Theo Between") == 1 && here("(other version)") == 1 && here("Between") == 2, "put back in both places, not the same: both kept");

	/* deleted here, and back since in another address book (moved there on another device) */
	{
		g_autofree char *root = vdir_root(DAV_CARDDAV), *dir = vdir_create(root, NULL, "Elsewhere", "#ff9500", NULL);
		Contact *x = make(b, "Hana", "Elsewhere");
		g_autofree char *from = g_build_filename(b->dir, x->file, NULL), *to = g_build_filename(dir, "from-a-server.vcf", NULL), *card = NULL;
		g_file_get_contents(from, &card, NULL, NULL);
		contact_delete(x, NULL);
		turn();
		g_file_set_contents(to, card, -1, NULL);
		CHECK(undo(FALSE) == FILE_UNDO_CHANGED && here("Elsewhere") == 1, "not made a second one of (%d)", here("Elsewhere"));
		vdir_delete(dir, NULL);
		store_rescan();
		turn();
	}

	g_print("changed here and on another device, different things\n");
	{
		Contact *n = make(b, "Wiremu", "Both");
		sync_it();
		g_autofree char *f = g_strdup(n ? one("Both")->file : "");
		rename_to(one("Both"), "Wirihana");
		g_autofree char *card = curl("GET", f, NULL);
		char *end = strstr(card, "END:VCARD");
		CHECK(end, "the server's card");
		if (end) {
			g_autofree char *head = g_strndup(card, end - card), *more = g_strconcat(head, "TEL;TYPE=CELL:021 777\r\nEND:VCARD\r\n", NULL);
			g_free(curl("PUT", f, more));
		}
		sync_it();
		CHECK(notes == 0, "nothing to say");
		only("Wirihana", "Both", "our name");
		CHECK(here("021 777") == 1 && there("021 777") == 1, "and their phone, here and there");
		g_autofree char *now = curl("GET", f, NULL);
		CHECK(strstr(now, "Wirihana") && strstr(now, "021 777"), "both in the server's one card");
		sync_it();
		only("Wirihana", "Both", "settled");
	}

	g_print("changed on both, and ours can't be read\n");
	{
		make(b, "Hoani", "Odd");
		sync_it();
		g_autofree char *f = g_strdup(one("Odd")->file), *p = g_build_filename(b->dir, f, NULL), *t = NULL;
		g_file_get_contents(p, &t, NULL, NULL);
		char *end = strstr(t, "END:VCARD");
		CHECK(end, "a card");
		g_autofree char *head = g_strndup(t, end - t), *odd = g_strconcat(head, "NOTE:Mine\r\nEND:SOMETHING\r\nEND:VCARD\r\n", NULL);
		g_file_set_contents(p, odd, -1, NULL);
		add_there(f, "NOTE:Theirs");
		sync_child(NULL, 0);
		g_autofree char *now = NULL, *uids = NULL;
		g_file_get_contents(p, &now, NULL, NULL);
		CHECK(strstr(now, "NOTE:Theirs"), "theirs in its place");
		const char *argv[] = {"sh", "-c", "grep -l 'NOTE:Mine' \"$0\"/*.vcf | xargs grep -h '^UID'; grep -h '^UID' \"$0\"/*.vcf | sort | uniq -d", b->dir, NULL};
		g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &uids, NULL, NULL, NULL);
		g_strstrip(uids);
		/* the server won't have it (400), and the rest is sent all the same */
		make(b, "Pania", "Rest");
		sync_child(NULL, 0);
		only("Pania", "Rest", "one that can't be sent doesn't stop the others");
		g_autofree char *mine = NULL;
		const char *rm[] = {"sh", "-c", "grep -l 'NOTE:Mine' \"$0\"/*.vcf | tee /dev/stderr | xargs rm", b->dir, NULL};
		g_spawn_sync(NULL, (char **)rm, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &mine, NULL, NULL);
		CHECK(mine && strstr(mine, ".vcf"), "ours is still here");
		CHECK(g_str_has_prefix(uids, "UID") && !strchr(uids, '\n'), "ours beside it, with a UID of its own: %s", uids);
		store_rescan();
		turn();
	}

	g_print("deleted on another device, changed here\n");
	make(b, "Hana", "Kept");
	sync_it();
	g_autofree char *kept = g_strdup(one("Kept")->file);
	g_free(curl("DELETE", kept, NULL));
	rename_to(one("Kept"), "Hannah");
	sync_it();
	only("Hannah", "Kept", "a change isn't lost to a delete");
	sync_it();
	only("Hannah", "Kept", "nor doubled");
	g_free(curl("DELETE", kept, NULL));
	sync_it();
	none("Kept", "deleted there, not changed here");
	CHECK(undo(FALSE) != FILE_UNDO_DONE, "undo doesn't bring back an old version of it");

	g_print("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}
