/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Undo and redo for programs that keep each thing in a small file of its own (Reminders, Contacts, Calendar): what a
 * change did to the files is put back, or done again.
 *
 *   file_undo_start()             from here on, what's changed can be undone (a window's; a daemon doesn't)
 *   c = file_undo_begin(path); ...write, move or remove the file...; file_undo_end(c);
 *                                 all that's done before the main loop's next turn is one step
 *   file_undo_tag("time", 3)      the next change is one with the step before it, if that had the same tag, at
 *                                 most 3 seconds ago (0: however long)
 *   file_undo(redo, wrote, &path) wrote(p) is called for each file written or removed: read it again;
 *                                 path: the last one written, or NULL
 * A file changed since by something else (a sync, another program) is left alone: FILE_UNDO_CHANGED.
 * So is one deleted here that's back since under another name (moved to another calendar on another device, say),
 * if the program says where a thing is: file_undo_where = f. There would be two of it.
 * GLib only. The file that keeps the files says #define FILE_UNDO_CODE first; others get only the results'
 * names. Shared by the apps that need it (a copy in each, like g4menu.h). */
#ifndef FILEUNDO_H
#define FILEUNDO_H
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

typedef enum { FILE_UNDO_NONE, FILE_UNDO_DONE, FILE_UNDO_CHANGED, FILE_UNDO_FAILED } FileUndoResult;
#endif

#if defined FILE_UNDO_CODE && !defined FILE_UNDO_CODE_DONE
#define FILE_UNDO_CODE_DONE

typedef struct {
	char *path;
	GBytes *before, *after;         /* NULL: there was no file */
	char *twin;                     /* deleted, and there was another with its UID: that one */
} FileChange;

typedef struct {
	GPtrArray *changes;             /* FileChange*, a file at most once */
	const char *tag;
	int seconds;
	gint64 at;
} FileStep;

#define FILE_UNDO_STEPS 60
static GQueue fundo_undos = G_QUEUE_INIT, fundo_redos = G_QUEUE_INIT;
static gboolean fundo_on;
static FileStep *fundo_step;            /* the one being made */
static guint fundo_source;
static const char *fundo_tag;
static int fundo_seconds;
/* The file with this UID, other than NOT; NULL: none. The caller frees it. */
static char *(*file_undo_where)(const char *uid, const char *not);

static void fundo_change_free(gpointer p)
{
	FileChange *c = p;
	g_free(c->path);
	g_free(c->twin);
	g_clear_pointer(&c->before, g_bytes_unref);
	g_clear_pointer(&c->after, g_bytes_unref);
	g_free(c);
}

static void fundo_step_free(gpointer p)
{
	g_ptr_array_free(((FileStep *)p)->changes, TRUE);
	g_free(p);
}

static GBytes *fundo_contents(const char *path)
{
	char *s = NULL;
	gsize n = 0;
	return g_file_get_contents(path, &s, &n, NULL) ? g_bytes_new_take(s, n) : NULL;
}

/* Where the thing WHAT was (the file at PATH) is now, if not there. */
static char *fundo_where(GBytes *what, const char *path)
{
	if (!file_undo_where || !what)
		return NULL;
	g_autofree char *s = g_strndup(g_bytes_get_data(what, NULL), g_bytes_get_size(what)), *uid = NULL;
	for (char *p = s; p && !uid; p = strchr(p, '\n')) {
		p += *p == '\n';
		if (g_ascii_strncasecmp(p, "UID", 3) || (p[3] != ':' && p[3] != ';') || !(p = strchr(p, ':')))
			continue;
		GString *u = g_string_new(NULL);
		for (p++; *p && (*p != '\n' || p[1] == ' ' || p[1] == '\t'); p++)       /* (a long line is folded) */
			if (*p == '\n')
				p++;
			else if (*p != '\r')
				g_string_append_c(u, *p);
		uid = g_string_free(u, FALSE);
	}
	return uid && *uid ? file_undo_where(uid, path) : NULL;
}

static gboolean fundo_same(GBytes *a, GBytes *b)
{
	return a == b || (a && b && g_bytes_equal(a, b));
}

/* c joins a step: with what the step already did to that file, if it did. */
static void fundo_join(FileStep *s, FileChange *c)
{
	for (guint i = 0; i < s->changes->len; i++) {
		FileChange *o = s->changes->pdata[i];
		if (strcmp(o->path, c->path))
			continue;
		g_clear_pointer(&o->after, g_bytes_unref);
		o->after = g_steal_pointer(&c->after);
		g_free(o->twin);
		o->twin = g_steal_pointer(&c->twin);
		fundo_change_free(c);
		if (fundo_same(o->before, o->after))
			g_ptr_array_remove_index(s->changes, i);
		return;
	}
	g_ptr_array_add(s->changes, c);
}

static gboolean fundo_close(gpointer u)
{
	(void)u;
	FileStep *s = fundo_step, *last = g_queue_peek_head(&fundo_undos);
	fundo_step = NULL;
	fundo_source = 0;
	if (last && s->tag && last->tag && !strcmp(last->tag, s->tag) &&
	    (!s->seconds || s->at - last->at < s->seconds * G_USEC_PER_SEC)) {
		while (s->changes->len)
			fundo_join(last, g_ptr_array_steal_index(s->changes, 0));
		last->at = s->at;
		fundo_step_free(s);
		s = g_queue_pop_head(&fundo_undos);
	}
	if (s->changes->len)
		g_queue_push_head(&fundo_undos, s);
	else
		fundo_step_free(s);
	while (g_queue_get_length(&fundo_undos) > FILE_UNDO_STEPS)
		fundo_step_free(g_queue_pop_tail(&fundo_undos));
	return G_SOURCE_REMOVE;
}

static inline void file_undo_start(void) { fundo_on = TRUE; }

static inline void file_undo_tag(const char *tag, int seconds)
{
	fundo_tag = tag;
	fundo_seconds = seconds;
}

static FileChange *file_undo_begin(const char *path)
{
	if (!fundo_on)
		return NULL;
	FileChange *c = g_new0(FileChange, 1);
	c->path = g_strdup(path);
	c->before = fundo_contents(path);
	return c;
}

static void file_undo_end(FileChange *c)
{
	if (!c)
		return;
	c->after = fundo_contents(c->path);
	if (fundo_same(c->before, c->after)) {
		fundo_change_free(c);
		return;
	}
	if (!c->after)
		c->twin = fundo_where(c->before, c->path);
	g_queue_clear_full(&fundo_redos, fundo_step_free);
	if (!fundo_step) {
		fundo_step = g_new0(FileStep, 1);
		fundo_step->changes = g_ptr_array_new_with_free_func(fundo_change_free);
		fundo_step->tag = fundo_tag;
		fundo_step->seconds = fundo_seconds;
		fundo_step->at = g_get_monotonic_time();
		fundo_source = g_idle_add_full(G_PRIORITY_HIGH, fundo_close, NULL, NULL);
	}
	fundo_tag = NULL;
	fundo_join(fundo_step, c);
}

static gboolean fundo_put(const char *path, GBytes *what)
{
	if (!what)
		return g_unlink(path) == 0 || !g_file_test(path, G_FILE_TEST_EXISTS);
	g_autofree char *dir = g_path_get_dirname(path);
	gsize n;
	const char *d = g_bytes_get_data(what, &n);
	g_mkdir_with_parents(dir, 0700);
	return g_file_set_contents_full(path, d, n, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
}

static FileUndoResult file_undo(gboolean redo, void (*wrote)(const char *path), char **path)
{
	*path = NULL;
	if (fundo_step) {
		g_source_remove(fundo_source);
		fundo_close(NULL);
	}
	FileStep *s = g_queue_pop_head(redo ? &fundo_redos : &fundo_undos);
	if (!s)
		return FILE_UNDO_NONE;
	guint n = s->changes->len;
	for (guint i = 0; i < n; i++) {
		FileChange *c = s->changes->pdata[i];
		g_autoptr(GBytes) now = fundo_contents(c->path);
		gboolean ok = fundo_same(now, redo ? c->before : c->after);
		if (ok && !redo && !c->after) {
			g_autofree char *at = fundo_where(c->before, c->path);
			ok = !at || !g_strcmp0(at, c->twin);
			for (guint k = 0; k < n && !ok; k++)    /* (moved by this step itself) */
				ok = !strcmp(((FileChange *)s->changes->pdata[k])->path, at);
		}
		if (!ok) {
			fundo_step_free(s);
			return FILE_UNDO_CHANGED;
		}
	}
	/* undone from the last to the first */
	for (guint k = 0; k < n; k++) {
		FileChange *c = s->changes->pdata[redo ? k : n - 1 - k];
		if (!fundo_put(c->path, redo ? c->after : c->before)) {
			for (guint j = k; j-- > 0;) {
				c = s->changes->pdata[redo ? j : n - 1 - j];
				fundo_put(c->path, redo ? c->before : c->after);
			}
			g_queue_push_head(redo ? &fundo_redos : &fundo_undos, s);
			g_clear_pointer(path, g_free);
			return FILE_UNDO_FAILED;
		}
		wrote(c->path);
		if (redo ? c->after : c->before) {
			g_free(*path);
			*path = g_strdup(c->path);
		}
	}
	s->tag = NULL;
	g_queue_push_head(redo ? &fundo_undos : &fundo_redos, s);
	return FILE_UNDO_DONE;
}
#endif
