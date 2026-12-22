/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4keep.h: reading a key file that holds what somebody made (bookmarks, collections), so that neither a bad line nor a
 * read that fails costs the rest of it at the next save. One header, a copy in each program that uses it.
 *
 *   if (!g4_keep_load(k, path))         it's there but can't be read: it mustn't be written over either
 *
 * A damaged file is read line by line, and stays beside the one that's saved next, as NAME-damaged-DATE. */
#pragma once

#include <gio/gio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* What's still good in it: a line that isn't goes alone, but a group's name that's lost takes its own lines with it. */
static void g4_keep_lines(GKeyFile *k, char *data, gsize len)
{
	for (gsize i = 0; i < len; i++)
		if (!data[i])
			data[i] = '\n';
	g_auto(GStrv) lines = g_strsplit(data, "\n", -1);
	g_autofree char *in = NULL;
	for (char **l = lines; *l; l++) {
		g_autoptr(GKeyFile) one = g_key_file_new();
		g_autofree char *alone = g_strconcat("[-]\n", *l, "\n", NULL);
		gboolean good = g_key_file_load_from_data(one, alone, (gsize)-1, G_KEY_FILE_NONE, NULL);
		g_auto(GStrv) groups = good ? g_key_file_get_groups(one, NULL) : NULL, keys = good ? g_key_file_get_keys(one, "-", NULL, NULL) : NULL;
		if (**l == '[') {
			g_free(in);
			in = groups && groups[1] ? g_strdup(groups[1]) : NULL;
		} else if (in && keys && keys[0]) {
			if (g_key_file_has_key(k, in, keys[0], NULL)) {         /* (the next group's, and its name is lost) */
				g_clear_pointer(&in, g_free);
				continue;
			}
			g_autofree char *v = g_key_file_get_value(one, "-", keys[0], NULL);
			g_key_file_set_value(k, in, keys[0], v);
		}
	}
}

static gboolean g4_keep_load(GKeyFile *k, const char *path)
{
	g_autofree char *data = NULL;
	gsize len;
	g_autoptr(GError) e = NULL;
	if (!g_file_get_contents(path, &data, &len, &e)) {
		if (g_error_matches(e, G_FILE_ERROR, G_FILE_ERROR_NOENT))
			return TRUE;
		g_printerr("%s\n", e->message);
		return FALSE;
	}
	/* (zeros, which a disk leaves where it lost something, would pass for an empty line) */
	g_autoptr(GKeyFile) whole = g_key_file_new();
	if (!memchr(data, 0, len) && g_key_file_load_from_data(whole, data, len, G_KEY_FILE_NONE, NULL))
		return g_key_file_load_from_data(k, data, len, G_KEY_FILE_NONE, NULL);
	/* (a second name for the file: the next save puts a new one in the first one's place. Read again before that, it has
	 * its second name already) */
	struct stat st;
	if (stat(path, &st) != 0 || st.st_nlink < 2) {
		g_autoptr(GDateTime) t = g_date_time_new_now_local();
		g_autofree char *when = g_date_time_format(t, "-damaged-%Y-%m-%d-%H%M%S"), *aside = g_strconcat(path, when, NULL);
		if (link(path, aside) != 0) {
			g_printerr("%s: damaged, and it can't be kept beside it\n", path);
			return FALSE;
		}
		g_printerr("%s: damaged; kept as %s\n", path, aside);
	}
	g4_keep_lines(k, data, len);
	return TRUE;
}
