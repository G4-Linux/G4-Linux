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

static void sync_it(void)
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
		else
			cut_short(b);
		g_print("%s: %d passed, %d failed\n", argv[3], passes, fails);
		return fails ? 1 : 0;
	}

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
