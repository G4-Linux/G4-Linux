/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For kept-lists.sh: what Books keeps of three books (apps/books/state.c), Font Book's three collections
 * (apps/fontbook/fonts.c, with -DFONTS), three words taught to the spelling (apps/words/spell.h, with -DWORDS), or three
 * accounts for Calendar and Contacts (apps/dav/accounts.c, with -DACCOUNTS), made, shown, and changed as the program
 * does it.   make | show | change */
#include <stdio.h>
#include <string.h>
#ifdef WORDS
#include "spell.h"

static void make(void)
{
	spell_learn("zorgle");
	spell_learn("Blorp");
	spell_learn("quibnit");
}

static void show(void) { printf("%s %s %s\n", spell_right("zorgle") ? "yes" : "no", spell_right("Blorp") ? "yes" : "no", spell_right("quibnit") ? "yes" : "no"); }
static void change(void) { spell_learn("another"); }
#elif defined ACCOUNTS
#include "dav.h"

static void add(const char *name)
{
	g_autoptr(GPtrArray) list = accounts_load();
	g_autoptr(GError) e = NULL;
	Account *a = account_new(PROV_FASTMAIL);
	g_free(a->id);
	g_free(a->name);
	g_free(a->user);
	a->id = g_strconcat("fastmail-", name, NULL);
	a->name = g_strdup(name);
	a->user = g_strconcat(name, "@example.invalid", NULL);
	g_ptr_array_add(list, a);
	if (!accounts_save(list, &e))
		printf("%s\n", e->message);
}

static void make(void)
{
	add("one");
	add("two");
	add("three");
}

static void show(void)
{
	g_autoptr(GPtrArray) list = accounts_load();
	for (guint i = 0; i < list->len; i++) {
		Account *a = list->pdata[i];
		printf("%s %s, ", a->name, a->user);
	}
	puts("");
}

static void change(void) { add("four"); }
#elif defined FONTS
#include "fontbook.h"

gint64 started;

static void make(void)
{
	static const char *const names[] = {"Posters", "Letters", "Screens"};
	for (int i = 0; i < 3; i++) {
		int c = collection_new();
		collection_rename(c, names[i]);
		collection_add(c, "DejaVu Serif");
		collection_add(c, names[i]);
	}
}

static void show(void)
{
	for (int c = COL_N; c < COL_N + collections_count(); c++)
		printf("%s %d, ", collection_name(c), collection_has(c, "DejaVu Serif") + collection_has(c, collection_name(c)));
	puts("");
}

static void change(void) { collection_add(collection_new(), "Another"); }
#else
#include "books.h"

static const char *const books[] = {"id:one", "id:two", "id:three"};

static void make(void)
{
	GArray *marks = g_array_new(FALSE, FALSE, sizeof(Place));
	for (int i = 0; i < 3; i++) {
		Place p = {i + 1, 10 * i, 5};
		g_array_append_val(marks, p);
		state_set_place(books[i], p, .25 * i);
		state_set_bookmarks(books[i], marks);
	}
	g_array_free(marks, TRUE);
}

static void show(void)
{
	for (int i = 0; i < 3; i++) {
		Place p = {0};
		state_place(books[i], &p);
		GArray *marks = state_bookmarks(books[i]);
		printf("%s chapter %d, %u marks; ", books[i], p.chapter, marks->len);
		g_array_free(marks, TRUE);
	}
	puts("");
}

static void change(void) { state_set_place("id:four", (Place){9, 9, 9}, .5); state_save(); }
#endif

int main(int argc, char **argv)
{
	const char *w = argc > 1 ? argv[1] : "";
	if (!strcmp(w, "make")) make();
	else if (!strcmp(w, "show")) show();
	else if (!strcmp(w, "change")) change();
	else return 2;
	return 0;
}
