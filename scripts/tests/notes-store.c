/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For notes-pictures.sh: Notes' own store.c, opened as Notes opens it, then told what to do:
 *   notes-store [STEP...]
 *   new=PICTURE,...      a new note with these pictures in it (its number is said)
 *   set=NOTE:PICTURE,... the note saved with these pictures in it, and no others
 *   trash=NOTE:DAYS      the note was deleted so many days ago
 *   gone=NOTE            the note deleted for good
 *   later=DAYS           whatever was taken out of a note was taken out so many days earlier
 *   read=NOTE            whether the note can be read
 *   list                 how many notes there are, and whether they could all be read
 * Ends with 3 if the notes can't be opened (and says why). */
#include "store.c"
#include <stdio.h>

static void save(gint64 id, const char *pictures)
{
	g_auto(GStrv) p = g_strsplit(pictures, ",", -1);
	g_autoptr(GPtrArray) names = g_ptr_array_new();
	GString *body = g_string_new("<note>\n<p s=\"title\">A note</p>\n");
	for (char **n = p; *n; n++)
		if (**n) {
			g_ptr_array_add(names, *n);
			g_string_append_printf(body, "<p><img src=\"%s\"/></p>\n", *n);
		}
	g_string_append(body, "</note>\n");
	store_note_save(id, body->str, "A note", "A note", "", names, NULL);
	g_string_free(body, TRUE);
}

int main(int argc, char **argv)
{
	g_autoptr(GError) e = NULL;
	if (!store_open(&e)) {
		printf("%s\n", e ? e->message : "no reason given");
		return 3;
	}
	store_tidy();
	for (int i = 1; i < argc; i++) {
		char *v = strchr(argv[i], '=');
		gint64 n = v ? g_ascii_strtoll(v + 1, NULL, 10) : 0;
		const char *more = v && strchr(v, ':') ? strchr(v, ':') + 1 : "";
		if (g_str_has_prefix(argv[i], "new=")) {
			gint64 id = store_note_new(FOLDER_NOTES);
			save(id, v + 1);
			printf("%d\n", (int)id);
		} else if (g_str_has_prefix(argv[i], "set=")) {
			save(n, more);
		} else if (g_str_has_prefix(argv[i], "trash=")) {
			set_int("UPDATE notes SET deleted = ? WHERE id = ?", now() - 24 * 3600 * g_ascii_strtoll(more, NULL, 10), n);
		} else if (g_str_has_prefix(argv[i], "gone=")) {
			store_note_destroy(n);
		} else if (g_str_has_prefix(argv[i], "later=")) {
			by_id("UPDATE taken_out SET at = at - 24 * 3600 * ?", n);
		} else if (g_str_has_prefix(argv[i], "read=")) {
			g_autofree char *b = store_note_body(n);
			printf("%s\n", b && *b ? "read" : b ? "shown as empty" : "can't be read");
		} else if (!strcmp(argv[i], "list")) {
			gboolean all;
			g_autoptr(GPtrArray) l = store_notes(FOLDER_NOTES, NULL, SORT_EDITED, &all);
			printf("%u%s\n", l->len, all ? "" : ", not all of them");
		}
	}
	store_close();
	return 0;
}
