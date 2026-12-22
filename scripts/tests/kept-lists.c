/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For kept-lists.sh: what Books keeps of three books (apps/books/state.c), Font Book's three collections
 * (apps/fontbook/fonts.c, with -DFONTS), or three words taught to the spelling (apps/words/spell.h, with -DWORDS), made,
 * shown, and changed as the program does it.   make | show | change */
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
