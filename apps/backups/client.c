/* SPDX-License-Identifier: GPL-2.0-or-later */
/* client.c: asking g4-backup for things, and reading what it says. */
#include "app.h"

#include <gio/gio.h>
#include <string.h>
#include "g4tr.h"

/* (the tests give another engine, and another way of being root than pkexec) */
static void engine_argv(GPtrArray *a, gboolean root)
{
	const char *engine = g_getenv("G4_BACKUP_ENGINE"), *as_root = g_getenv("G4_BACKUP_AS_ROOT");
	if (root)
		g_ptr_array_add(a, (gpointer)(as_root ? as_root : "pkexec"));
	g_ptr_array_add(a, (gpointer)(engine ? engine : "/usr/bin/g4-backup"));
}

typedef struct {
	GSubprocess *p;
	GDataInputStream *out;
	GString *said, *err;
	EngineLine line;
	EngineDone done;
	gpointer u;
	int waiting;            /* its words, its complaints and its end: all three, then done */
} Ask;

static void ask_part(Ask *a)
{
	if (--a->waiting)
		return;
	int st = g_subprocess_get_if_exited(a->p) ? g_subprocess_get_exit_status(a->p) : 1;
	if (a->done)
		a->done(st, a->said->str, a->err->str, a->u);
	g_string_free(a->said, TRUE);
	g_string_free(a->err, TRUE);
	g_object_unref(a->out);
	g_object_unref(a->p);
	g_free(a);
}

static void on_line(GObject *o, GAsyncResult *r, gpointer u)
{
	Ask *a = u;
	g_autofree char *l = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(o), r, NULL, NULL);
	if (!l) {
		ask_part(a);
		return;
	}
	g_string_append(a->said, l);
	g_string_append_c(a->said, '\n');
	if (a->line)
		a->line(l, a->u);
	g_data_input_stream_read_line_async(a->out, G_PRIORITY_DEFAULT, NULL, on_line, a);
}

static void on_err(GObject *o, GAsyncResult *r, gpointer u)
{
	Ask *a = u;
	g_autoptr(GBytes) b = g_input_stream_read_bytes_finish(G_INPUT_STREAM(o), r, NULL);
	if (!b || !g_bytes_get_size(b)) {
		ask_part(a);
		return;
	}
	g_string_append_len(a->err, g_bytes_get_data(b, NULL), (gssize)g_bytes_get_size(b));
	g_input_stream_read_bytes_async(G_INPUT_STREAM(o), 4096, G_PRIORITY_DEFAULT, NULL, on_err, a);
}

static void on_end(GObject *o, GAsyncResult *r, gpointer u)
{
	g_subprocess_wait_finish(G_SUBPROCESS(o), r, NULL);
	ask_part(u);
}

void engine_ask(gboolean root, const char *const *args, EngineLine line, EngineDone done, gpointer u)
{
	g_autoptr(GPtrArray) v = g_ptr_array_new();
	engine_argv(v, root);
	for (; *args; args++)
		g_ptr_array_add(v, (gpointer)*args);
	g_ptr_array_add(v, NULL);
	g_autoptr(GError) e = NULL;
	GSubprocess *p = g_subprocess_newv((const char *const *)v->pdata, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &e);
	if (!p) {
		if (done)
			done(1, "", e->message, u);
		return;
	}
	Ask *a = g_new0(Ask, 1);
	a->p = p;
	a->said = g_string_new(NULL);
	a->err = g_string_new(NULL);
	a->line = line;
	a->done = done;
	a->u = u;
	a->waiting = 3;
	a->out = g_data_input_stream_new(g_subprocess_get_stdout_pipe(p));
	g_data_input_stream_read_line_async(a->out, G_PRIORITY_DEFAULT, NULL, on_line, a);
	g_input_stream_read_bytes_async(g_subprocess_get_stderr_pipe(p), 4096, G_PRIORITY_DEFAULT, NULL, on_err, a);
	g_subprocess_wait_async(p, NULL, on_end, a);
}

/* ---- key=value ---- */

char *name_escape(const char *raw)
{
	GString *s = g_string_new(NULL);
	for (const guchar *p = (const guchar *)raw; *p; p++)
		if (*p < 32 || *p == 127 || *p == '\\')
			g_string_append_printf(s, "\\%03o", *p);
		else
			g_string_append_c(s, (char)*p);
	return g_string_free(s, FALSE);
}

void name_unescape(char *s)
{
	char *o = s;
	while (*s)
		if (s[0] == '\\' && s[1] >= '0' && s[1] <= '3' && s[2] >= '0' && s[2] <= '7' && s[3] >= '0' && s[3] <= '7') {
			*o++ = (char)((s[1] - '0') << 6 | (s[2] - '0') << 3 | (s[3] - '0'));
			s += 4;
		} else {
			*o++ = *s++;
		}
	*o = 0;
}

GHashTable *keys_parse(const char *text)
{
	GHashTable *k = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_auto(GStrv) l = g_strsplit(text ? text : "", "\n", -1);
	for (int i = 0; l[i]; i++) {
		char *eq = strchr(l[i], '=');
		if (!eq)
			continue;
		*eq = 0;
		name_unescape(eq + 1);
		g_hash_table_insert(k, g_strdup(l[i]), g_strdup(eq + 1));
	}
	return k;
}

const char *key(GHashTable *k, const char *name)
{
	const char *v = k ? g_hash_table_lookup(k, name) : NULL;
	return v ? v : "";
}

gint64 key_num(GHashTable *k, const char *name)
{
	return g_ascii_strtoll(key(k, name), NULL, 10);
}

/* ---- the backups, open ---- */

struct _Browse {
	GSubprocess *p;
	GDataInputStream *out;
	GCancellable *stop;
	char *root, *home, *unlinked;
	GPtrArray *snaps;
	BrowseReady ready;
	gpointer u;
	gboolean told;
};

static void snapshot_free(gpointer p)
{
	Snapshot *s = p;
	g_free(s->name);
	g_free(s);
}

static void browse_free(Browse *b)
{
	g_clear_object(&b->out);
	g_clear_object(&b->p);
	g_object_unref(b->stop);
	g_ptr_array_unref(b->snaps);
	g_free(b->root);
	g_free(b->home);
	g_free(b->unlinked);
	g_free(b);
}

static void on_browse_failed(GObject *o, GAsyncResult *r, gpointer u)
{
	Browse *b = u;
	g_autofree char *err = NULL, *out = NULL;
	g_autoptr(GBytes) e = g_input_stream_read_bytes_finish(G_INPUT_STREAM(o), r, NULL);
	if (g_cancellable_is_cancelled(b->stop)) {
		browse_free(b);
		return;
	}
	if (e)
		err = g_strndup(g_bytes_get_data(e, NULL), g_bytes_get_size(e));
	const char *w = err && g_str_has_prefix(err, "g4-backup: ") ? err + 11 : err;
	b->told = TRUE;
	b->ready(b, w && *w ? g_strstrip((char *)w) : _("The backups couldn’t be opened."), b->u);
}

static void on_browse_line(GObject *o, GAsyncResult *r, gpointer u)
{
	Browse *b = u;
	g_autofree char *l = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(o), r, NULL, NULL);
	if (g_cancellable_is_cancelled(b->stop)) {
		browse_free(b);
		return;
	}
	if (!l) {
		g_input_stream_read_bytes_async(g_subprocess_get_stderr_pipe(b->p), 1024, G_PRIORITY_DEFAULT, b->stop, on_browse_failed, b);
		return;
	}
	if (g_str_has_prefix(l, "ready ")) {
		b->root = g_strdup(l + 6);
	} else if (g_str_has_prefix(l, "home ")) {
		b->home = g_strdup(l + 5);
	} else if (g_str_has_prefix(l, "snap ")) {
		g_auto(GStrv) f = g_strsplit(l, " ", -1);
		if (g_strv_length(f) == 5) {
			Snapshot *s = g_new0(Snapshot, 1);
			s->name = g_strdup(f[1]);
			s->time = g_ascii_strtoll(f[2], NULL, 10);
			s->problems = atoi(f[3]);
			s->damaged = atoi(f[4]);
			g_ptr_array_insert(b->snaps, 0, s);
		}
	} else if (g_str_has_prefix(l, "unlinked ")) {
		g_auto(GStrv) f = g_strsplit(l, " ", -1);
		if (g_strv_length(f) == 3 && !b->unlinked)
			b->unlinked = g_strdup_printf("%s:%s", f[1], f[2]);
	} else if (!strcmp(l, "end") && b->root && b->home) {
		b->told = TRUE;
		b->ready(b, NULL, b->u);
		return;
	}
	g_data_input_stream_read_line_async(b->out, G_PRIORITY_DEFAULT, b->stop, on_browse_line, b);
}

Browse *browse_open(BrowseReady ready, gpointer u)
{
	Browse *b = g_new0(Browse, 1);
	b->ready = ready;
	b->u = u;
	b->stop = g_cancellable_new();
	b->snaps = g_ptr_array_new_with_free_func(snapshot_free);
	g_autoptr(GPtrArray) v = g_ptr_array_new();
	engine_argv(v, TRUE);
	g_ptr_array_add(v, (gpointer)"browse");
	g_ptr_array_add(v, NULL);
	b->p = g_subprocess_newv((const char *const *)v->pdata, G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE |
							       G_SUBPROCESS_FLAGS_STDERR_PIPE, NULL);
	if (!b->p) {
		browse_free(b);
		return NULL;
	}
	b->out = g_data_input_stream_new(g_subprocess_get_stdout_pipe(b->p));
	g_data_input_stream_read_line_async(b->out, G_PRIORITY_DEFAULT, b->stop, on_browse_line, b);
	return b;
}

/* Its standard input closed: g4-backup lets go of the disk and ends. */
void browse_close(Browse *b)
{
	if (!b)
		return;
	g_cancellable_cancel(b->stop);
	g_output_stream_close(g_subprocess_get_stdin_pipe(b->p), NULL, NULL);
	if (b->told)            /* (else the read that's waiting frees it, cancelled) */
		browse_free(b);
}

GPtrArray *browse_snaps(Browse *b) { return b->snaps; }
const char *browse_unlinked(Browse *b) { return b->unlinked; }

char *missing_words(const char *out)
{
	g_auto(GStrv) l = g_strsplit(out, "\n", -1);
	GString *s = g_string_new(NULL);
	int n = 0;
	for (int i = 0; l[i]; i++)
		if (g_str_has_prefix(l[i], "missing ")) {
			name_unescape(l[i] + 8);
			g_autofree char *name = g_filename_display_name(l[i] + 8);
			if (n++ < 6)
				g_string_append_printf(s, "%s%s", s->len ? "\n" : "", name);
		}
	if (n > 6)
		{
		g_autofree char *more = g_strdup_printf(P_("and %d more", "and %d more", n - 6), n - 6);
		g_string_append_printf(s, "\n%s", more);
	}
	return g_string_free(s, !n);
}

char *browse_path(Browse *b, const char *snap, const char *rel)
{
	return *rel ? g_build_filename(b->root, snap, b->home, rel, NULL) : g_build_filename(b->root, snap, b->home, NULL);
}
