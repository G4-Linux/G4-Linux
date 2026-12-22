/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What Lathe remembers: each project's tabs, the projects open last time, and copies of
 * what hasn't been saved, for after a crash or a flat battery.
 *
 * ~/.config/g4linux/lathe-sessions.ini     the tabs, and [Lathe] open= and recent=
 * ~/.local/share/g4linux/lathe/unsaved/    N.txt the text, N.ini whose it is
 *
 * An unsaved file's copy is written a few seconds after a change and goes when it's saved or
 * closed. One left by a Lathe that's no longer running comes back at the next start. */
#include "g4keep.h"
#include "lathe.h"

#include <glib/gstdio.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define KEEP_AFTER 3            /* seconds from a change to its copy */
#define KEEP_AFTER_BIG 15       /* ...in a file past BIG lines */
#define BIG 30000

static char *ini(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "lathe-sessions.ini", NULL); }

static gboolean unread;                /* it's there but couldn't be read: it's left as it is */

static GKeyFile *read_ini(void)
{
	GKeyFile *k = g_key_file_new();
	g_autofree char *p = ini();
	unread = !g4_keep_load(k, p);
	return k;
}

static void write_ini(GKeyFile *k)
{
	if (unread)
		return;
	g_autofree char *p = ini(), *dir = g_path_get_dirname(p);
	g_mkdir_with_parents(dir, 0700);
	g_autoptr(GError) e = NULL;
	if (!g_key_file_save_to_file(k, p, &e))
		g_printerr("g4-lathe: can't remember the session: %s\n", e->message);
}

/* A group's name can't have brackets: the folder, with those escaped */
static char *group_of(const char *root) { return g_uri_escape_string(root ? root : "loose files", "/ ", FALSE); }

/* ---- A project's tabs ---- */

static View *nth_view(GtkWidget *nb, int i) { return g_object_get_data(G_OBJECT(gtk_notebook_get_nth_page(GTK_NOTEBOOK(nb), i)), "lathe-view"); }

void session_save(Win *w)
{
	if (w->session_timer)
		g_source_remove(w->session_timer);
	w->session_timer = 0;
	if (!w->root)
		return;
	g_autoptr(GKeyFile) k = read_ini();
	g_autofree char *g = group_of(w->root);
	g_key_file_remove_group(k, g, NULL);
	for (int side = 0; side < 2; side++) {
		GPtrArray *tabs = g_ptr_array_new_with_free_func(g_free);
		int n = gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->nb[side])), now = gtk_notebook_get_current_page(GTK_NOTEBOOK(w->nb[side])), active = 0;
		for (int i = 0; i < n; i++) {
			View *v = nth_view(w->nb[side], i);
			if (!v || !v->d->path || !v->d->exists)
				continue;
			if (i == now)
				active = (int)tabs->len;
			Pos at = edit_cursor(v->e).at;
			GString *s = g_string_new(NULL);        /* line:column:top:folds:path */
			g_string_append_printf(s, "%d:%d:%d:", at.line, at.col, edit_top(v->e));
			g_autoptr(GArray) f = edit_folds(v->e);
			for (guint j = 0; j < MIN(f->len, 200); j++)
				g_string_append_printf(s, "%s%d", j ? "," : "", g_array_index(f, int, j));
			g_string_append_printf(s, ":%s", v->d->path);
			g_ptr_array_add(tabs, g_string_free(s, FALSE));
		}
		if (tabs->len) {
			g_key_file_set_string_list(k, g, side ? "right" : "left", (const char *const *)tabs->pdata, tabs->len);
			g_key_file_set_integer(k, g, side ? "right-tab" : "left-tab", active);
		}
		g_ptr_array_unref(tabs);
	}
	g_key_file_set_boolean(k, g, "sidebar", gtk_widget_get_visible(w->side));
	g_key_file_set_boolean(k, g, "terminal", panel_shown(w));
	write_ini(k);
}

static gboolean on_soon(gpointer u)
{
	Win *w = u;
	w->session_timer = 0;
	session_save(w);
	return G_SOURCE_REMOVE;
}

void session_soon(Win *w)
{
	if (!w->session_timer && !w->closing)
		w->session_timer = g_timeout_add_seconds(3, on_soon, w);
}

gboolean session_restore(Win *w)
{
	if (!w->root)
		return FALSE;
	g_autoptr(GKeyFile) k = read_ini();
	g_autofree char *g = group_of(w->root);
	if (!g_key_file_has_group(k, g))
		return FALSE;
	for (int side = 1; side >= 0; side--) {         /* (the left last: it has the focus) */
		g_auto(GStrv) tabs = g_key_file_get_string_list(k, g, side ? "right" : "left", NULL, NULL);
		int active = g_key_file_get_integer(k, g, side ? "right-tab" : "left-tab", NULL), n = 0;
		View *front = NULL;
		for (char **t = tabs; t && *t; t++, n++) {
			g_auto(GStrv) f = g_strsplit(*t, ":", 5);
			if (g_strv_length(f) != 5 || !g_file_test(f[4], G_FILE_TEST_IS_REGULAR))
				continue;
			View *v = NULL;
			w->side_on = side;
			Doc *d = win_find_doc(w, f[4]);
			if (d && side == 0) {   /* (open at the right already: here too) */
				win_show_doc(w, d);
				win_run(w, "win.split");
				v = win_view(w);
			} else {
				v = win_open(w, f[4], -1, 0, -1);
			}
			if (!v)
				continue;
			g_auto(GStrv) folds = g_strsplit(f[3], ",", -1);
			for (char **q = folds; *q; q++)
				if (**q)
					edit_fold_line(v->e, atoi(*q));
			edit_goto(v->e, atoi(f[0]), atoi(f[1]), -1);
			edit_set_top(v->e, atoi(f[2]));
			if (n == active || !front)
				front = v;
		}
		if (front) {
			w->side_on = side;
			win_show_doc(w, front->d);
		}
	}
	if (!g_key_file_get_boolean(k, g, "sidebar", NULL))
		win_run(w, "win.sidebar");
	if (g_key_file_get_boolean(k, g, "terminal", NULL) && !panel_shown(w))
		win_run(w, "win.panel");
	return TRUE;
}

/* ---- Which projects ---- */

void session_open_list(void)
{
	if (g_object_get_data(G_OBJECT(app), "lathe-quitting"))
		return;
	GPtrArray *a = g_ptr_array_new();
	GList *l = app_wins();
	for (GList *p = l; p; p = p->next)
		if (((Win *)p->data)->root)
			g_ptr_array_add(a, ((Win *)p->data)->root);
	/* the last window closed: it's what the next start opens */
	if (l && a->len) {
		g_autoptr(GKeyFile) k = read_ini();
		g_key_file_set_string_list(k, "Lathe", "open", (const char *const *)a->pdata, a->len);
		write_ini(k);
	}
	g_list_free(l);
	g_ptr_array_free(a, TRUE);
}

gboolean session_start(void)
{
	g_autoptr(GKeyFile) k = read_ini();
	g_auto(GStrv) open = g_key_file_get_string_list(k, "Lathe", "open", NULL, NULL);
	gboolean any = FALSE;
	for (char **p = open; p && *p; p++)
		if (g_file_test(*p, G_FILE_TEST_IS_DIR)) {
			Win *w = win_new(*p);
			session_restore(w);
			any = TRUE;
		}
	return any;
}

char **session_recent(void)
{
	g_autoptr(GKeyFile) k = read_ini();
	char **r = g_key_file_get_string_list(k, "Lathe", "recent", NULL, NULL);
	return r ? r : g_new0(char *, 1);
}

void session_note_recent(const char *root)
{
	g_autoptr(GKeyFile) k = read_ini();
	g_auto(GStrv) old = session_recent();
	GPtrArray *a = g_ptr_array_new();
	g_ptr_array_add(a, (gpointer)root);
	for (char **p = old; *p && a->len < 10; p++)
		if (strcmp(*p, root))
			g_ptr_array_add(a, *p);
	g_key_file_set_string_list(k, "Lathe", "recent", (const char *const *)a->pdata, a->len);
	g_ptr_array_free(a, TRUE);
	write_ini(k);
}

/* ---- Unsaved text ---- */

static char *unsaved_dir(void) { return g_build_filename(g_get_user_data_dir(), "g4linux", "lathe", "unsaved", NULL); }

static gboolean keep(gpointer u)
{
	Doc *d = u;
	d->recovery_timer = 0;
	if (d->diff || !buf_modified(d->b))
		return G_SOURCE_REMOVE;
	if (!d->recovery) {
		g_autofree char *dir = unsaved_dir();
		g_mkdir_with_parents(dir, 0700);
		static int n;
		d->recovery = g_strdup_printf("%s/%ld-%lld-%d", dir, (long)getpid(), (long long)g_get_real_time(), n++);
	}
	/* (each time: how it's written can be changed too) */
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_key_file_set_integer(k, "Unsaved", "pid", (int)getpid());
	g_key_file_set_string(k, "Unsaved", "name", d->name);
	if (d->path) {
		g_key_file_set_string(k, "Unsaved", "path", d->path);
		if (d->exists)
			g_key_file_set_int64(k, "Unsaved", "file-time", d->mtime);
	}
	if (d->w->root)
		g_key_file_set_string(k, "Unsaved", "project", d->w->root);
	g_key_file_set_integer(k, "Unsaved", "encoding", d->fmt.enc);
	g_key_file_set_integer(k, "Unsaved", "line-ends", d->fmt.eol);
	g_key_file_set_boolean(k, "Unsaved", "bom", d->fmt.bom);
	g_key_file_set_boolean(k, "Unsaved", "mixed-ends", d->b->mixed);
	g_autofree char *ini = g_strconcat(d->recovery, ".ini", NULL), *how = g_strconcat(d->recovery, ".ends", NULL);
	g_key_file_save_to_file(k, ini, NULL);
	g_autoptr(GByteArray) ends = buf_ends(d->b);
	if (!ends || !g_file_set_contents_full(how, (char *)ends->data, (gssize)ends->len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL))
		g_unlink(how);
	gsize len;
	g_autofree char *text = buf_text(d->b, &len), *f = g_strconcat(d->recovery, ".txt", NULL);
	g_autoptr(GError) e = NULL;
	if (!g_file_set_contents_full(f, text, (gssize)len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, &e))
		g_printerr("g4-lathe: can't keep a copy of the unsaved text: %s\n", e->message);
	return G_SOURCE_REMOVE;
}

void recovery_changed(Doc *d)
{
	if (!d->recovery_timer && !d->diff)
		d->recovery_timer = g_timeout_add_seconds(d->b->n > BIG ? KEEP_AFTER_BIG : KEEP_AFTER, keep, d);
}

void recovery_drop(Doc *d)
{
	if (d->recovery_timer)
		g_source_remove(d->recovery_timer);
	d->recovery_timer = 0;
	if (!d->recovery)
		return;
	g_autofree char *a = g_strconcat(d->recovery, ".txt", NULL), *b = g_strconcat(d->recovery, ".ini", NULL), *c = g_strconcat(d->recovery, ".ends", NULL);
	g_unlink(a);
	g_unlink(c);
	g_unlink(b);
	g_clear_pointer(&d->recovery, g_free);
}

/* Is process pid a Lathe still running (this one doesn't count)? */
static gboolean alive(int pid)
{
	if (pid <= 0 || pid == getpid() || kill(pid, 0) != 0)
		return FALSE;
	g_autofree char *p = g_strdup_printf("/proc/%d/comm", pid), *s = NULL;
	return g_file_get_contents(p, &s, NULL, NULL) && g_str_has_prefix(s, "g4-lathe");
}

int recovery_restore(void)
{
	g_autofree char *dir = unsaved_dir();
	GDir *g = g_dir_open(dir, 0, NULL);
	const char *name;
	int n = 0;
	g_autoptr(GPtrArray) all = g_ptr_array_new_with_free_func(g_free);      /* (first: keep() writes there too) */
	while (g && (name = g_dir_read_name(g)))
		if (g_str_has_suffix(name, ".ini"))
			g_ptr_array_add(all, g_strdup(name));
	if (g)
		g_dir_close(g);
	for (guint j = 0; j < all->len; j++) {
		g_autofree char *f = g_build_filename(dir, all->pdata[j], NULL), *base = g_strndup(f, strlen(f) - 4), *txt = g_strconcat(base, ".txt", NULL),
				*how = g_strconcat(base, ".ends", NULL), *ends = NULL;
		g_autoptr(GKeyFile) k = g_key_file_new();
		char *text = NULL;
		gsize len;
		if (!g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL) || alive(g_key_file_get_integer(k, "Unsaved", "pid", NULL)))
			continue;
		g_autoptr(GError) e = NULL;
		if (!g_file_get_contents(txt, &text, &len, &e) || !g_utf8_validate_len(text, len, NULL)) {
			g_free(text);
			if (g_error_matches(e, G_FILE_ERROR, G_FILE_ERROR_NOENT))
				g_unlink(f);    /* (nothing had been written yet) */
			continue;
		}
		g_autofree char *path = g_key_file_get_string(k, "Unsaved", "path", NULL), *root = g_key_file_get_string(k, "Unsaved", "project", NULL),
				*title = g_key_file_get_string(k, "Unsaved", "name", NULL);
		Win *w = NULL;
		GList *l = app_wins();
		for (GList *p = l; p; p = p->next)
			if (!g_strcmp0(((Win *)p->data)->root, root) && !w)
				w = p->data;
		g_list_free(l);
		if (!w)
			w = win_new(root && g_file_test(root, G_FILE_TEST_IS_DIR) ? root : NULL);
		Doc *d = NULL;
		if (path) {
			View *v = win_open(w, path, -1, 0, -1);
			d = v ? v->d : NULL;
		}
		if (!d || buf_modified(d->b)) {
			d = doc_new(w, title ? title : NULL);
			win_show_doc(w, d);
		}
		/* one change on top of the file as it is: Undo gives that back */
		gsize had;
		g_autofree char *was = buf_text(d->b, &had);
		if (had != len || memcmp(was, text, len))
			buf_replace(d->b, (Pos){0, 0}, buf_end_pos(d->b), text, (int)len);
		g_free(text);
		buf_unsaved(d->b);
		/* This text was written on the file as it was then: if that has changed since, saving asks first. */
		gint64 then = g_key_file_get_int64(k, "Unsaved", "file-time", NULL);
		if (then && d->path && !g_strcmp0(d->path, path))
			d->mtime = then;
		d->fmt.enc = (Enc)CLAMP(g_key_file_get_integer(k, "Unsaved", "encoding", NULL), 0, ENC_COUNT - 1);
		d->fmt.eol = (Eol)CLAMP(g_key_file_get_integer(k, "Unsaved", "line-ends", NULL), 0, EOL_COUNT - 1);
		d->fmt.bom = g_key_file_get_boolean(k, "Unsaved", "bom", NULL);
		gsize n_ends = 0;
		if (!g_key_file_get_boolean(k, "Unsaved", "mixed-ends", NULL))
			buf_set_ends(d->b, NULL, 0);
		else if (g_file_get_contents(how, &ends, &n_ends, NULL) && n_ends == (gsize)d->b->n - 1)
			buf_set_ends(d->b, (guint8 *)ends, (int)n_ends);      /* (else as worked out from the file) */
		for (guint i = 0; i < d->views->len; i++)
			edit_goto(((View *)d->views->pdata[i])->e, 0, 0, -1);
		/* the copy is this process's now, and is only written over by a whole new one */
		if (d->recovery_timer)
			g_source_remove(d->recovery_timer);
		g_free(d->recovery);
		d->recovery = g_steal_pointer(&base);
		keep(d);
		doc_changed_name(d);
		n++;
	}
	return n;
}
