/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Undo and the sync together, against a CardDAV server that's a test's own: scripts/tests/contacts-undo-sync.sh
 * runs it. The server is also changed directly, as another device would, through curl. */
#include "contacts.h"
#include "../dav/dav.h"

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

static void sync_it(void)
{
	SyncTarget t = {.kind = DAV_CARDDAV, .root = vdir_root(DAV_CARDDAV)};
	SyncResult *r = sync_now(&t, NULL, FALSE);
	GHashTableIter it;
	gpointer k, v;
	g_hash_table_iter_init(&it, r->errors);
	while (g_hash_table_iter_next(&it, &k, &v))
		CHECK(FALSE, "sync: %s", (char *)v);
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

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	url = argv[1];                  /* the address book's, with its last slash */
	auth = argv[2];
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
	only("Thom", "Between", "theirs is kept, once");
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
	only("Theo", "Between", "put back in both places: once");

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
