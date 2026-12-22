/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Git, through the git command: marks in the file list, the changes, comparisons, commits and
 * branches. Without git (it's in the App Store) the rest of Lathe works the same.
 *
 * A project's own .git/config and hooks can run programs, and a downloaded folder can come
 * with both. So reading the state never uses its file monitor, hooks, or outside diff programs;
 * and when it has any setting that isn't known to be harmless (gitkeys.c), nothing more is run
 * until the person has said yes (trust.c; remembered until those settings change). */
#include "lathe.h"
#include "gitkeys.h"

#include <glib/gstdio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "g4tr.h"

enum { G_ON, G_MARK, G_NAME, G_DIR, G_PATH, G_X, G_Y, G_N };

struct Git {
	Win *w;
	char *prog, *top, *branch;
	char *dir, *common;             /* its .git, and the one that has the settings and hooks (a worktree has both) */
	GHashTable *marks;              /* path -> its letter; folders with changes: 'M' */
	gint64 config_time;
	char *risky;                    /* what its settings would run */
	gboolean trusted, busy, again, net, unborn, known, upstream;
	gboolean committing;            /* git is at it: not a second one, nor another branch, meanwhile */
	int ahead, behind, staged;
	guint timer;
	GtkWidget *note, *trust, *list_sw, *list, *form, *message, *commit, *menu;
	GtkListStore *store;
};

typedef void (*Done)(Win *w, gboolean ok, const char *out, gsize len, const char *err, gpointer data);
typedef struct { Win *w; Done f; gpointer data; GDestroyNotify free; GCancellable *gone; } Call;

/* No terminal of its own: git and ssh can't stop to ask for a password where nobody sees it */
static void alone(gpointer u) { (void)u; setsid(); }

static void on_run(GObject *src, GAsyncResult *r, gpointer u)
{
	Call *c = u;
	GSubprocess *p = G_SUBPROCESS(src);
	g_autoptr(GBytes) out = NULL, err = NULL;
	gboolean ok = g_subprocess_communicate_finish(p, r, &out, &err, NULL) && g_subprocess_get_if_exited(p) && g_subprocess_get_exit_status(p) == 0;
	if (!g_cancellable_is_cancelled(c->gone)) {
		gsize n = 0, m = 0;
		const char *s = out ? g_bytes_get_data(out, &n) : NULL, *e = err ? g_bytes_get_data(err, &m) : NULL;
		g_autofree char *o = g_malloc0(n + 1);  /* (its lists have zero bytes between) */
		if (n)
			memcpy(o, s, n);
		g_autofree char *raw = g_strndup(e ? e : "", m), *x = g_utf8_make_valid(raw, -1);
		c->f(c->w, ok, o, n, g_strstrip(x), c->data);
	}
	if (c->free)
		c->free(c->data);
	g_object_unref(c->gone);
	g_free(c);
}

/* Run git in the project; writes: a command that changes something (its hooks run). */
static void run(Win *w, gboolean writes, const char *input, Done f, gpointer data, GDestroyNotify fr, const char *const *args)
{
	Git *g = w->git;
	g_autoptr(GPtrArray) a = g_ptr_array_new();
	const char *const first[] = {g->prog, "-C", g->top ? g->top : w->root, "-c", "core.fsmonitor=false", "-c", "core.quotePath=false", "-c", "color.ui=false",
		/* (a submodule has settings of its own, which nobody has been asked about) */
		"-c", "submodule.recurse=false", "-c", "fetch.recurseSubmodules=false", "-c", "push.recurseSubmodules=no"};
	for (guint i = 0; i < G_N_ELEMENTS(first); i++)
		g_ptr_array_add(a, (gpointer)first[i]);
	if (!writes) {
		g_ptr_array_add(a, "-c");
		g_ptr_array_add(a, "core.hooksPath=/dev/null");
	}
	/* (what comes after "--" is a file's name, which git would take for a pattern: n[1].txt is n1.txt as well) */
	g_autoptr(GPtrArray) names = NULL;
	for (; *args; args++) {
		if (names)
			g_ptr_array_add(names, g_strconcat(":(literal)", *args, NULL));
		g_ptr_array_add(a, names ? names->pdata[names->len - 1] : (gpointer)*args);
		if (!names && !strcmp(*args, "--"))
			names = g_ptr_array_new_with_free_func(g_free);
	}
	g_ptr_array_add(a, NULL);
	g_autoptr(GSubprocessLauncher) l = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE |
								     (input ? G_SUBPROCESS_FLAGS_STDIN_PIPE : 0));
	g_subprocess_launcher_setenv(l, "GIT_TERMINAL_PROMPT", "0", TRUE);
	/* (what it says is looked at here: in English) */
	g_subprocess_launcher_unsetenv(l, "LC_ALL");
	g_subprocess_launcher_setenv(l, "LC_MESSAGES", "C", TRUE);
	g_subprocess_launcher_setenv(l, "GIT_EDITOR", "true", TRUE);
	g_subprocess_launcher_setenv(l, "GIT_PAGER", "cat", TRUE);
	g_subprocess_launcher_set_child_setup(l, alone, NULL, NULL);
	if (!writes)
		g_subprocess_launcher_setenv(l, "GIT_OPTIONAL_LOCKS", "0", TRUE);
	g_autoptr(GError) e = NULL;
	g_autoptr(GSubprocess) p = g_subprocess_launcher_spawnv(l, (const char *const *)a->pdata, &e);
	if (!p) {
		f(w, FALSE, "", 0, e->message, data);
		if (fr)
			fr(data);
		return;
	}
	Call *c = g_new0(Call, 1);
	*c = (Call){w, f, data, fr, g_object_ref(w->gone)};
	g_autoptr(GBytes) in = input ? g_bytes_new(input, strlen(input)) : NULL;
	g_subprocess_communicate_async(p, in, NULL, on_run, c);
}
#define RUN(w, writes, input, f, data, fr, ...) run(w, writes, input, f, (gpointer)(data), fr, (const char *const[]){__VA_ARGS__, NULL})

/* ---- What its settings would run ---- */

/* Every hook that could run, with its contents' sum: a changed one is asked about again */
static void add_hooks(Git *g, GString *s)
{
	g_autofree char *dir = g_build_filename(g->common, "hooks", NULL);
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		g_autofree char *f = g_build_filename(dir, n, NULL), *text = NULL, *shown = g_filename_display_name(n), *sum = NULL;
		gsize len;
		if (g_str_has_suffix(n, ".sample") || !g_file_test(f, G_FILE_TEST_IS_EXECUTABLE) || g_file_test(f, G_FILE_TEST_IS_DIR))
			continue;
		if (file_bytes(f, &text, &len, NULL))
			sum = g_compute_checksum_for_data(G_CHECKSUM_SHA256, (guchar *)text, len);
		g_string_append_printf(s, "hooks/%s (%.12s)\n", g_strdelimit(shown, "\n", ' '), sum ? sum : "?");
	}
	if (d)
		g_dir_close(d);
}

const char *git_risky(Win *w) { return w->git && !w->git->trusted ? w->git->risky : NULL; }

/* The person has said yes to these */
void git_allow(Win *w, const char *risky)
{
	Git *g = w->git;
	if (!g->top)
		return;
	trust_set("Git", g->top, risky);
	g->trusted = !g_strcmp0(g->risky, risky);
	git_look(w);
}

static gboolean may_run(Win *w)
{
	return w->git->trusted || (w->git->risky && project_ask(w, w->root) && w->git->trusted);
}

/* ---- The state ---- */

static void say(Win *w, const char *s, gboolean ask_trust, gboolean list)
{
	Git *g = w->git;
	gtk_label_set_text(GTK_LABEL(g->note), s ? s : "");
	gtk_widget_set_visible(g->note, s != NULL);
	gtk_widget_set_visible(g->trust, ask_trust);
	gtk_widget_set_visible(g->list_sw, list);
	gtk_widget_set_visible(g->form, list);
}

static void mark(Git *g, const char *rel, char k)
{
	char *full = g_build_filename(g->top, rel, NULL);
	gsize n = strlen(full);
	if (n && full[n - 1] == '/')            /* (a new folder is listed as "name/") */
		full[n - 1] = 0;
	for (char *up = g_path_get_dirname(full); strlen(up) > strlen(g->top); ) {
		if (g_hash_table_contains(g->marks, up)) {
			g_free(up);
			break;
		}
		char *next = g_path_get_dirname(up);
		g_hash_table_insert(g->marks, up, GINT_TO_POINTER('M'));
		up = next;
		if (strlen(up) <= strlen(g->top)) {
			g_free(up);
			break;
		}
	}
	g_hash_table_replace(g->marks, full, GINT_TO_POINTER(k));
}

static void add_row(Git *g, char x, char y, const char *rel)
{
	/* staged (x), and changed since (y): the tick is for "all of it is in the next commit" */
	char k = x == 'U' || y == 'U' ? 'C' : x == '?' ? 'U' : y != '.' ? y : x;
	if (x != '.' && x != '?' && k != 'C')
		g->staged++;
	g_autofree char *shown = g_strdup(rel);
	gsize n = strlen(shown);
	if (n && shown[n - 1] == '/')
		shown[n - 1] = 0;
	g_autofree char *base = g_path_get_basename(shown), *dir = g_path_get_dirname(shown);
	char m[2] = {k == 'U' ? '+' : k, 0};
	gtk_list_store_insert_with_values(g->store, NULL, -1, G_ON, x != '.' && x != '?' && k != 'C' && y == '.', G_MARK, m, G_NAME, base, G_DIR,
					  !strcmp(dir, ".") ? "" : dir, G_PATH, rel, G_X, (int)x, G_Y, (int)y, -1);
	mark(g, rel, k);
}

static void commit_state(Git *g)
{
	GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(g->message));
	g_autofree char *s = g->staged ? g_strdup_printf(P_("Commit %d File", "Commit %d Files", g->staged), g->staged) : g_strdup(_("Commit"));
	gtk_button_set_label(GTK_BUTTON(g->commit), s);
	gtk_widget_set_sensitive(g->commit, g->staged && !g->committing && gtk_text_buffer_get_char_count(b) > 0);
}

static void look_done(Win *w)
{
	Git *g = w->git;
	g->busy = FALSE;
	tree_marks(w);
	win_status(w);
	if (g->again) {
		g->again = FALSE;
		git_look(w);
	}
}

static void on_status(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	(void)data;
	Git *g = w->git;
	if (!ok) {
		g_autofree char *m = g_strdup_printf(_("Git can’t read this project: %s"), err);
		say(w, m, FALSE, FALSE);
		look_done(w);
		return;
	}
	g_hash_table_remove_all(g->marks);
	g_clear_pointer(&g->branch, g_free);
	g->ahead = g->behind = g->staged = 0;
	g->unborn = g->upstream = FALSE;
	/* the row that was chosen stays so */
	GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(g->list));
	GtkTreeIter it;
	g_autofree char *was = NULL;
	if (gtk_tree_selection_get_selected(sel, NULL, &it))
		gtk_tree_model_get(GTK_TREE_MODEL(g->store), &it, G_PATH, &was, -1);
	gtk_list_store_clear(g->store);
	int n = 0;
	for (const char *p = s, *end = s + len; p < end && n < 3000; p += strlen(p) + 1) {
		if (g_str_has_prefix(p, "# branch.head "))
			g->branch = g_strdup(p + 14);
		else if (!strcmp(p, "# branch.oid (initial)"))
			g->unborn = TRUE;
		else if (g_str_has_prefix(p, "# branch.upstream "))
			g->upstream = TRUE;
		else if (g_str_has_prefix(p, "# branch.ab "))
			sscanf(p + 12, "+%d -%d", &g->ahead, &g->behind);
		else if ((*p == '1' || *p == '2' || *p == 'u') && strlen(p) > 4) {
			int skip = *p == '1' ? 8 : *p == '2' ? 9 : 10;
			const char *q = p;
			while (skip-- && q)
				q = strchr(q, ' ') ? strchr(q, ' ') + 1 : NULL;
			if (q)
				add_row(g, *p == 'u' ? 'U' : p[2], *p == 'u' ? 'U' : p[3], q);
			if (*p == '2' && p + strlen(p) + 1 < end)       /* (the old name follows) */
				p += strlen(p) + 1;
			n++;
		} else if (*p == '?' && p[1]) {
			add_row(g, '?', '?', p + 2);
			n++;
		}
	}
	say(w, n >= 3000 ? _("The first 3000 changes") : n ? NULL : _("Nothing has changed since the last commit."), FALSE, n > 0);
	for (gboolean more = was && gtk_tree_model_get_iter_first(GTK_TREE_MODEL(g->store), &it); more;
	     more = gtk_tree_model_iter_next(GTK_TREE_MODEL(g->store), &it)) {
		g_autofree char *p = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(g->store), &it, G_PATH, &p, -1);
		if (!strcmp(p, was))
			gtk_tree_selection_select_iter(sel, &it);
	}
	commit_state(g);
	look_done(w);
	if (!g->known)                  /* (files opened before git had answered) */
		for (guint i = 0; i < w->docs->len; i++)
			git_doc(w->docs->pdata[i]);
	g->known = TRUE;
}

static void status(Win *w)
{
	RUN(w, FALSE, NULL, on_status, NULL, NULL, "status", "--porcelain=v2", "-z", "--branch", "--ignore-submodules=dirty", "--untracked-files=normal");
}

static void on_config(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	(void)data;
	Git *g = w->git;
	if (!ok) {              /* (settings that can't be read can't be judged) */
		g_autofree char *m = g_strdup_printf(_("Git can’t read this project: %s"), err);
		g->trusted = FALSE;
		g_clear_pointer(&g->risky, g_free);
		say(w, m, FALSE, FALSE);
		look_done(w);
		return;
	}
	GString *r = g_string_new(NULL);
	add_hooks(g, r);
	/* scope NUL key\nvalue NUL */
	for (const char *p = s, *end = s + len; p < end;) {
		const char *scope = p, *kv = p + strlen(p) + 1;
		if (kv >= end)
			break;
		p = kv + strlen(kv) + 1;
		if (!strcmp(scope, "system") || !strcmp(scope, "global") || !strcmp(scope, "command"))
			continue;       /* (the person's own, and ours) */
		g_autofree char *k = g_strndup(kv, strcspn(kv, "\n"));
		const char *v = strchr(kv, '\n');
		if (git_key_harmless(k, v ? v + 1 : "", g->top, g->dir))
			continue;
		g_autofree char *one = g_strdelimit(g_strdup(v ? v + 1 : ""), "\n\r", ' ');
		g_string_append_printf(r, "%s = %s\n", k, one);
	}
	g_free(g->risky);
	g->risky = r->len ? g_utf8_make_valid(r->str, (gssize)r->len) : NULL;
	g_string_free(r, TRUE);
	g->trusted = !g->risky || trust_has("Git", g->top, g->risky);
	if (!g->trusted) {
		g_hash_table_remove_all(g->marks);
		say(w, _("This project came with git settings that could run programs on this computer."), TRUE, FALSE);
		look_done(w);
		return;
	}
	status(w);
}

static void config(Win *w)
{
	RUN(w, FALSE, NULL, on_config, NULL, NULL, "config", "--list", "--includes", "--show-scope", "-z");
}

/* When its settings last changed */
static gint64 settings_time(Git *g)
{
	g_autofree char *a = g_build_filename(g->common, "config", NULL), *b = g_build_filename(g->dir, "config.worktree", NULL),
			*c = g_build_filename(g->common, "hooks", NULL);
	const char *const all[] = {a, b, c};
	guint64 t = 7;
	for (guint i = 0; i < G_N_ELEMENTS(all); i++) {
		GStatBuf st;
		if (g_stat(all[i], &st) == 0)
			t = t * 31 + (guint64)st.st_mtim.tv_sec * 1000003 + (guint64)st.st_mtim.tv_nsec + (guint64)st.st_size;
		t = t * 31 + i;
	}
	return (gint64)t;
}

static void on_top(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	(void)len; (void)data;
	Git *g = w->git;
	if (!ok) {
		if (strstr(err, "dubious ownership"))
			say(w, _("This project belongs to someone else on this computer, so git leaves it alone."), FALSE, FALSE);
		else
			say(w, _("This project isn’t in git. “git init” in the terminal starts keeping its history."), FALSE, FALSE);
		look_done(w);
		return;
	}
	g_auto(GStrv) l = g_strsplit(s, "\n", 4);
	if (g_strv_length(l) < 3) {
		say(w, _("This project isn’t in git. “git init” in the terminal starts keeping its history."), FALSE, FALSE);
		look_done(w);
		return;
	}
	g_free(g->dir);
	g_free(g->common);
	g->top = g_strdup(l[0]);
	g->dir = g_strdup(l[1]);
	g->common = g_strdup(l[2]);
	/* (a project opened through a link: git gives the real folder, the marks go by ours) */
	g_autofree char *dot = g_build_filename(w->root, ".git", NULL);
	if (g_file_test(dot, G_FILE_TEST_EXISTS)) {
		g_free(g->top);
		g->top = g_strdup(w->root);
	}
	g->config_time = settings_time(g);
	config(w);
}

static gboolean look(gpointer u)
{
	Win *w = u;
	Git *g = w->git;
	g->timer = 0;
	if (g->busy) {
		g->again = TRUE;
		return G_SOURCE_REMOVE;
	}
	g_free(g->prog);
	g->prog = g_find_program_in_path("git");
	if (!g->prog) {
		say(w, _("Git keeps a project’s history. Get it from the App Store, and the changes in this project show here."), FALSE, FALSE);
		return G_SOURCE_REMOVE;
	}
	g->busy = TRUE;
	if (g->top && !g_file_test(g->dir, G_FILE_TEST_EXISTS)) {
		g_clear_pointer(&g->top, g_free);
		g->trusted = FALSE;
	}
	if (!g->top)
		RUN(w, FALSE, NULL, on_top, NULL, NULL, "rev-parse", "--path-format=absolute", "--show-toplevel", "--git-dir", "--git-common-dir");
	else {
		gint64 t = settings_time(g);
		if (t != g->config_time || !g->trusted || g->risky) {   /* (a file it includes, or a hook, may have changed in place) */
			g->config_time = t;
			config(w);
		} else {
			status(w);
		}
	}
	return G_SOURCE_REMOVE;
}

void git_look(Win *w)
{
	if (w->git && w->root && !w->git->timer && !w->closing)
		w->git->timer = g_timeout_add(250, look, w);
}

char git_mark(Win *w, const char *path) { return w->git ? (char)GPOINTER_TO_INT(g_hash_table_lookup(w->git->marks, path)) : 0; }
const char *git_branch(Win *w) { return !w->git || !w->git->branch ? NULL : strcmp(w->git->branch, "(detached)") ? w->git->branch : _("no branch"); }

/* ---- The lines changed since the last commit ---- */

static Doc *doc_for(Win *w, const char *path) { return win_find_doc(w, path); }

static void on_doc(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	(void)len; (void)err;
	Doc *d = doc_for(w, data);
	if (!d)
		return;
	g_array_set_size(d->changes, 0);
	for (const char *p = ok ? s : NULL; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
		int a = 0, an = 1, b = 0, bn = 1;
		if (strncmp(p, "@@ -", 4))
			continue;
		const char *q = p + 4;
		a = (int)strtol(q, (char **)&q, 10);
		if (*q == ',')
			an = (int)strtol(q + 1, (char **)&q, 10);
		if (*q++ != ' ' || *q++ != '+')
			continue;
		b = (int)strtol(q, (char **)&q, 10);
		if (*q == ',')
			bn = (int)strtol(q + 1, (char **)&q, 10);
		if (!bn) {
			DiffLine l = {'-', a, MAX(0, b - 1)};
			g_array_append_val(d->changes, l);
		}
		for (int i = 0; i < bn && d->changes->len < 100000; i++) {
			DiffLine l = {an ? '~' : '+', a, b - 1 + i};
			g_array_append_val(d->changes, l);
		}
	}
	doc_look(d);
}

void git_doc(Doc *d)
{
	Win *w = d->w;
	if (!d->path || d->diff || !w->git || !w->git->top || !w->git->trusted || !g_str_has_prefix(d->path, w->git->top))
		return;
	RUN(w, FALSE, NULL, on_doc, g_strdup(d->path), g_free, "diff", "--no-ext-diff", "--no-textconv", "-U0", "HEAD", "--", d->path);
}

/* ---- Comparisons ---- */

typedef struct { char *path; gboolean staged; } Which;
static void which_free(gpointer p) { g_free(((Which *)p)->path); g_free(p); }

static void show_diff(Win *w, const char *path, gboolean staged, GString *text, GArray *lines)
{
	g_autofree char *base = g_path_get_basename(path), *name = g_strdup_printf("%s %s", base, staged ? "✓" : "±");
	Doc *d = NULL;
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *k = w->docs->pdata[i];
		if (k->diff && !strcmp(k->diff_of, path) && k->diff_staged == staged)
			d = k;
	}
	gboolean fresh = !d;
	if (fresh) {
		d = doc_new(w, name);
		d->diff_of = g_strdup(path);
		d->diff_staged = staged;
	}
	if (d->diff)
		for (guint i = 0; i < d->views->len; i++) {
			edit_set_diff(((View *)d->views->pdata[i])->e, NULL);
			edit_goto(((View *)d->views->pdata[i])->e, 0, 0, -1);
		}
	GArray *old = d->diff;
	d->diff = lines;
	gsize len = text->len;
	d->b->readonly = FALSE;
	buf_set_text(d->b, g_string_free(text, FALSE), len);
	Line *l = buf_line(d->b, 0);
	buf_set_lang(d->b, lang_for(path, l->s, l->len));
	d->b->readonly = TRUE;
	for (guint i = 0; i < d->views->len; i++)
		edit_set_diff(((View *)d->views->pdata[i])->e, lines);
	if (old)
		g_array_free(old, TRUE);
	View *v = win_show_doc(w, d);
	for (guint i = 0; i < lines->len; i++)
		if (g_array_index(lines, DiffLine, i).kind != ' ') {
			edit_goto(v->e, (int)i, 0, -1);
			break;
		}
}

static void on_diff(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	Which *k = data;
	if (!ok) {
		tell(w, _("The comparison can’t be made."), err);
		return;
	}
	if (!len || !g_utf8_validate(s, (gssize)len, NULL)) {
		tell(w, len ? _("This file isn’t in a form that can be compared.") : _("There’s nothing to compare."), NULL);
		return;
	}
	GString *t = g_string_sized_new(len);
	GArray *lines = g_array_new(FALSE, FALSE, sizeof(DiffLine));
	int was = 0, now = 0;
	gboolean in = FALSE;
	for (const char *p = s, *end = s + len; p < end;) {
		const char *nl = memchr(p, '\n', (gsize)(end - p));
		int n = (int)((nl ? nl : end) - p);
		if (n > 3 && !strncmp(p, "@@ -", 4)) {
			sscanf(p, "@@ -%d", &was);
			const char *plus = strchr(p, '+');
			now = plus ? atoi(plus + 1) : 1;
			if (in) {       /* (the first needs no line: it's plain that something came before) */
				DiffLine l = {'@', 0, 0};
				g_array_append_val(lines, l);
				g_string_append_len(t, p, n);
				g_string_append_c(t, '\n');
			}
			in = TRUE;
		} else if (in && (*p == ' ' || *p == '+' || *p == '-')) {
			DiffLine l = {*p, *p == '+' ? 0 : was, *p == '-' ? 0 : now};
			was += *p != '+';
			now += *p != '-';
			g_array_append_val(lines, l);
			if (n > 1 && p[n - 1] == '\r')
				n--;
			g_string_append_len(t, p + 1, n - 1);
			g_string_append_c(t, '\n');
		} else if (g_str_has_prefix(p, "Binary files ")) {
			g_string_free(t, TRUE);
			g_array_free(lines, TRUE);
			tell(w, _("This file has changed, but it isn’t text."), NULL);
			return;
		}
		p = nl ? nl + 1 : end;
	}
	if (!lines->len) {
		g_string_free(t, TRUE);
		g_array_free(lines, TRUE);
		tell(w, _("Only the file’s name or permissions have changed."), NULL);
		return;
	}
	g_string_truncate(t, t->len - 1);
	show_diff(w, k->path, k->staged, t, lines);
}

void git_diff(Win *w, const char *path, gboolean staged)
{
	Which *k = g_new0(Which, 1);
	k->path = g_strdup(path);
	k->staged = staged;
	GStatBuf st;
	gboolean whole = g_stat(path, &st) != 0 || st.st_size < 400000;
	RUN(w, FALSE, NULL, on_diff, k, which_free, "diff", "--no-ext-diff", "--no-textconv", whole ? "-U100000" : "-U12", staged ? "--cached" : "--no-color", "--", path);
}

/* A new file: every line is an added one */
static void diff_new(Win *w, const char *path)
{
	Format f;
	gsize len;
	g_autofree char *s = file_load(path, ENC_AUTO, &len, &f, NULL, NULL);
	if (!s || !len) {
		win_open(w, path, -1, 0, -1);
		return;
	}
	GArray *lines = g_array_new(FALSE, FALSE, sizeof(DiffLine));
	if (s[len - 1] == '\n')
		len--;
	int n = 1;
	for (gsize i = 0; i <= len; i++)
		if (i == len || s[i] == '\n') {
			DiffLine l = {'+', 0, n++};
			g_array_append_val(lines, l);
		}
	show_diff(w, path, FALSE, g_string_new_len(s, (gssize)len), lines);
}

/* ---- The list ---- */

static void after(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	(void)s; (void)len;
	if (!ok)
		tell(w, data ? (const char *)data : _("Git couldn’t do that."), err);
	git_look(w);
	win_check(w);
	for (guint i = 0; i < w->docs->len; i++)
		git_doc(w->docs->pdata[i]);
}

static gboolean row_at(Git *g, GtkTreePath *p, char **full, char **rel, int *x, int *y)
{
	GtkTreeIter it;
	if (!p ? !gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(g->list)), NULL, &it) :
		 !gtk_tree_model_get_iter(GTK_TREE_MODEL(g->store), &it, p))
		return FALSE;
	gtk_tree_model_get(GTK_TREE_MODEL(g->store), &it, G_PATH, rel, G_X, x, G_Y, y, -1);
	*full = g_build_filename(g->top, *rel, NULL);
	return TRUE;
}

static void on_tick(GtkCellRendererToggle *r, char *at, Win *w)
{
	Git *g = w->git;
	g_autoptr(GtkTreePath) p = gtk_tree_path_new_from_string(at);
	g_autofree char *full = NULL, *rel = NULL;
	int x, y;
	if (!row_at(g, p, &full, &rel, &x, &y) || !may_run(w))
		return;
	if (!gtk_cell_renderer_toggle_get_active(r))
		RUN(w, TRUE, NULL, after, NULL, NULL, "add", "-A", "--", rel);
	else if (g->unborn)
		RUN(w, TRUE, NULL, after, NULL, NULL, "rm", "-q", "-r", "--cached", "--", rel);
	else
		RUN(w, TRUE, NULL, after, NULL, NULL, "reset", "-q", "HEAD", "--", rel);
}

static void on_row(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, Win *w)
{
	(void)v; (void)c;
	g_autofree char *full = NULL, *rel = NULL;
	int x, y;
	if (!row_at(w->git, p, &full, &rel, &x, &y))
		return;
	if (x == '?') {
		if (!g_file_test(full, G_FILE_TEST_IS_DIR))
			diff_new(w, full);
		else
			tree_select(w, full);
	} else {
		git_diff(w, full, y == '.');
	}
}

static void on_open(GtkMenuItem *m, Win *w)
{
	(void)m;
	g_autofree char *full = NULL, *rel = NULL;
	int x, y;
	if (row_at(w->git, NULL, &full, &rel, &x, &y) && g_file_test(full, G_FILE_TEST_IS_REGULAR))
		win_open(w, full, -1, 0, -1);
}

static void on_discard(GtkMenuItem *m, Win *w)
{
	(void)m;
	g_autofree char *full = NULL, *rel = NULL;
	int x, y;
	if (!row_at(w->git, NULL, &full, &rel, &x, &y))
		return;
	g_autofree char *base = g_path_get_basename(full), *q = g_strdup_printf(_("Discard the changes to “%s”?"), base);
	if (x == '?') {                 /* nothing keeps a copy of a new file: to the Trash */
		g_autoptr(GFile) f = g_file_new_for_path(full);
		g_autoptr(GError) e = NULL;
		if (ask(w, q, _("It isn’t in git yet: it goes to the Trash."), _("Cancel"), GTK_RESPONSE_CANCEL, _("Move to Trash"), GTK_RESPONSE_OK, NULL) == GTK_RESPONSE_OK &&
		    !g_file_trash(f, NULL, &e))
			tell(w, _("It can’t be moved to the Trash."), e->message);
		git_look(w);
		return;
	}
	if (y == '.') {
		tell(w, _("All of its changes are ticked for the next commit."), _("Take the tick away first."));
		return;
	}
	if (ask(w, q, _("The file goes back to what it was, and this can’t be undone."), _("Cancel"), GTK_RESPONSE_CANCEL, _("Discard"), GTK_RESPONSE_OK, NULL) !=
	    GTK_RESPONSE_OK || !may_run(w))
		return;
	RUN(w, TRUE, NULL, after, NULL, NULL, "checkout", "-q", "--", rel);
}

static gboolean on_press(GtkWidget *x, GdkEventButton *e, Win *w)
{
	GtkTreePath *p = NULL;
	if (e->button != 3 || !gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(x), (int)e->x, (int)e->y, &p, NULL, NULL, NULL))
		return FALSE;
	gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(x)), p);
	gtk_tree_path_free(p);
	gtk_menu_popup_at_pointer(GTK_MENU(w->git->menu), (GdkEvent *)e);
	return TRUE;
}

/* ---- Commits and branches ---- */

static void commit(Win *w);

static void on_named(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	(void)s; (void)len; (void)data;
	if (ok)
		commit(w);
	else
		tell(w, _("Git couldn’t keep your name."), err);
}

static void on_commit(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	w->git->committing = FALSE;
	commit_state(w->git);
	if (!ok && (strstr(err, "tell me who you are") || strstr(err, "user.name") || strstr(err, "empty ident"))) {
		g_autofree char *name = ask_text(w, _("Commits carry your name. What should it say?"), _("Next"), g_get_real_name());
		g_autofree char *mail = name ? ask_text(w, _("And your email address, which goes with it?"), _("Commit"), NULL) : NULL;
		if (!mail)
			return;
		/* both at once: a one-line include would need a file, so one git after the other */
		g_autofree char *cmd = g_find_program_in_path("git");
		const char *argv[] = {cmd, "config", "--global", "user.name", name, NULL};
		g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL, NULL, NULL);
		RUN(w, TRUE, NULL, on_named, NULL, NULL, "config", "--global", "user.email", mail);
		return;
	}
	if (ok)
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w->git->message)), "", 0);
	else if (!*err)
		err = s;                /* (some of commit's reasons go to its output) */
	after(w, ok, s, len, err, data);
}

static void commit(Win *w)
{
	GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w->git->message));
	GtkTextIter a, z;
	gtk_text_buffer_get_bounds(b, &a, &z);
	g_autofree char *m = gtk_text_buffer_get_text(b, &a, &z, FALSE);
	if (!*g_strstrip(m) || !may_run(w) || w->git->committing)
		return;
	w->git->committing = TRUE;
	commit_state(w->git);
	RUN(w, TRUE, m, on_commit, _("The commit wasn’t made."), NULL, "commit", "-q", "-F", "-");
}

static void on_commit_button(GtkButton *b, Win *w) { (void)b; commit(w); }
static void on_message(GtkTextBuffer *b, Win *w) { (void)b; commit_state(w->git); }

static void on_trust(GtkButton *b, Win *w)
{
	(void)b;
	if (may_run(w))
		git_look(w);
}

static void switch_to(Win *w, const char *name, gboolean fresh)
{
	if (!may_run(w))
		return;
	if (w->git->committing) {
		tell(w, _("Git is still making the commit."), _("Try again when it’s done."));
		return;
	}
	if (fresh)
		RUN(w, TRUE, NULL, after, _("The branch can’t be made."), NULL, "checkout", "-q", "-b", name);
	else
		RUN(w, TRUE, NULL, after, _("The branch can’t be switched."), NULL, "checkout", "-q", name, "--");
}

void git_counts(Win *w, int *ahead, int *behind)
{
	*ahead = w->git ? w->git->ahead : 0;
	*behind = w->git ? w->git->behind : 0;
}

/* ---- Pull and push: never more than bringing up what's behind, or sending what's ahead ---- */

static void on_net(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	Git *g = w->git;
	gboolean push = GPOINTER_TO_INT(data);
	g->net = FALSE;
	win_status(w);
	if (ok) {
		win_say(w, push ? _("Pushed.") : strstr(s, "Already up to date") ? _("Already up to date.") : _("Pulled."));
		after(w, TRUE, s, len, err, NULL);
		return;
	}
	const char *what = push ? _("The push didn’t go through.") : _("The pull didn’t go through."), *why = err;
	static const char *const sign_in[] = {"could not read Username", "could not read Password", "Authentication failed", "Permission denied (", /* no-tr */
		"Host key verification failed", "terminal prompts disabled"}; /* no-tr */
	for (guint i = 0; i < G_N_ELEMENTS(sign_in); i++)
		if (strstr(err, sign_in[i])) {
			what = _("Git needs you to sign in.");
			why = push ? _("Lathe doesn’t ask for passwords. Choose Run > New Terminal and type “git push” there, or set up an SSH key.")
				   : _("Lathe doesn’t ask for passwords. Choose Run > New Terminal and type “git pull” there, or set up an SSH key.");
		}
	if (strstr(err, "Not possible to fast-forward") || strstr(err, "divergent branches"))
		why = _("You and someone else have both made commits. Bring them together in the terminal, with “git pull --rebase” or “git merge”.");
	else if (strstr(err, "[rejected]") || strstr(err, "fetch first"))
		why = _("There are commits there that you don’t have yet. Pull first.");
	tell(w, what, why);
	git_look(w);
}

static void on_remotes(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer data)
{
	(void)len; (void)err; (void)data;
	g_auto(GStrv) l = g_strsplit(s, "\n", -1);
	if (!ok || !*l || !**l) {
		w->git->net = FALSE;
		win_status(w);
		tell(w, _("This project has nowhere to push to."), _("Add its address in the terminal first: git remote add origin ADDRESS"));
		return;
	}
	const char *to = g_strv_contains((const char *const *)l, "origin") ? "origin" : *l;
	if (*to == '-')
		return;
	RUN(w, TRUE, NULL, on_net, GINT_TO_POINTER(TRUE), NULL, "push", "-q", "--no-recurse-submodules", "-u", to, "HEAD");
}

void git_net(Win *w, const char *what)
{
	Git *g = w->git;
	gboolean push = !strcmp(what, "push");
	if (!g->top || g->net || !may_run(w) || !g->branch)     /* (trusted this moment: git hasn't answered yet) */
		return;
	if (g->unborn || !strcmp(g->branch, "(detached)")) {
		tell(w, push ? _("There’s nothing to push yet.") : _("There’s no branch to pull into."), _("Make a commit on a branch first."));
		return;
	}
	if (!push && !g->upstream) {
		tell(w, _("This branch isn’t on a server yet."), _("Push it first, and then it can be pulled."));
		return;
	}
	g->net = TRUE;
	win_say(w, push ? _("Pushing…") : _("Pulling…"));
	if (!push)
		RUN(w, TRUE, NULL, on_net, NULL, NULL, "pull", "--ff-only", "--no-rebase", "--no-recurse-submodules");
	else if (g->upstream)
		RUN(w, TRUE, NULL, on_net, GINT_TO_POINTER(TRUE), NULL, "push", "-q", "--no-recurse-submodules");
	else
		RUN(w, FALSE, NULL, on_remotes, NULL, NULL, "remote");
}

static void on_net_item(GtkMenuItem *m, Win *w) { git_net(w, g_object_get_data(G_OBJECT(m), "name")); }

static void on_branch(GtkMenuItem *m, Win *w)
{
	if (gtk_check_menu_item_get_active(GTK_CHECK_MENU_ITEM(m)) && g_strcmp0(g_object_get_data(G_OBJECT(m), "name"), w->git->branch))
		switch_to(w, g_object_get_data(G_OBJECT(m), "name"), FALSE);
}

static void on_new_branch(GtkMenuItem *m, Win *w)
{
	(void)m;
	g_autofree char *n = ask_text(w, _("New branch’s name"), _("Create"), NULL);
	if (n && *n == '-')
		tell(w, _("A branch’s name can’t start with “-”."), NULL);
	else if (n)
		switch_to(w, g_strdelimit(n, " ", '-'), TRUE);
}

static void on_branches(Win *w, gboolean ok, const char *s, gsize len, const char *err, gpointer from)
{
	(void)len;
	if (!ok) {
		tell(w, _("The branches can’t be listed."), err);
		return;
	}
	GtkWidget *menu = gtk_menu_new();
	g_auto(GStrv) l = g_strsplit(s, "\n", 201);
	GSList *group = NULL;
	for (char **p = l; *p; p++) {
		if (!**p)
			continue;
		GtkWidget *it = gtk_radio_menu_item_new_with_label(group, *p);
		group = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(it));
		g_object_set_data_full(G_OBJECT(it), "name", g_strdup(*p), g_free);
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
		if (!g_strcmp0(*p, w->git->branch))
			gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), TRUE);
	}
	for (GSList *q = group; q; q = q->next)
		g_signal_connect(q->data, "activate", G_CALLBACK(on_branch), w);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
	GtkWidget *it = gtk_menu_item_new_with_label(_("New Branch…"));
	g_signal_connect(it, "activate", G_CALLBACK(on_new_branch), w);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
	Git *g = w->git;
	g_autofree char *pull = g->behind ? g_strdup_printf(_("Pull (%d new)"), g->behind) : g_strdup(_("Pull"));
	g_autofree char *push = g->ahead ? g_strdup_printf(_("Push (%d to send)"), g->ahead) : g_strdup(_("Push"));
	for (int k = 0; k < 2; k++) {
		it = gtk_menu_item_new_with_label(k ? push : pull);
		g_object_set_data(G_OBJECT(it), "name", k ? "push" : "pull");
		gtk_widget_set_sensitive(it, !g->net);
		g_signal_connect(it, "activate", G_CALLBACK(on_net_item), w);
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	}
	gtk_widget_show_all(menu);
	gtk_menu_attach_to_widget(GTK_MENU(menu), from, NULL);
	g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_menu_popup_at_widget(GTK_MENU(menu), from, GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

void git_branches(Win *w, GtkWidget *from)
{
	if (w->git->top)
		RUN(w, FALSE, NULL, on_branches, from, NULL, "for-each-ref", "--count=200", "--sort=-committerdate", "--format=%(refname:short)", "refs/heads");
}

/* ---- The Changes side ---- */

static void mark_data(GtkTreeViewColumn *c, GtkCellRenderer *r, GtkTreeModel *m, GtkTreeIter *it, gpointer u)
{
	(void)c; (void)u;
	g_autofree char *s = NULL;
	gtk_tree_model_get(m, it, G_MARK, &s, -1);
	g_object_set(r, "text", s, "foreground", mark_colour(s && *s == '+' ? 'U' : s ? *s : 0), NULL);
}

GtkWidget *git_new(Win *w)
{
	Git *g = w->git = g_new0(Git, 1);
	g->w = w;
	g->marks = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	g->note = gtk_label_new(w->root ? "" : _("Open a folder to see what has changed in it."));
	add_class(g->note, "side-note");
	gtk_label_set_xalign(GTK_LABEL(g->note), 0);
	gtk_label_set_line_wrap(GTK_LABEL(g->note), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(g->note), 24);
	gtk_box_pack_start(GTK_BOX(box), g->note, FALSE, FALSE, 0);
	g->trust = gtk_button_new_with_label(_("See What They Run…"));
	gtk_widget_set_halign(g->trust, GTK_ALIGN_START);
	gtk_widget_set_margin_start(g->trust, 12);
	g_signal_connect(g->trust, "clicked", G_CALLBACK(on_trust), w);
	gtk_box_pack_start(GTK_BOX(box), g->trust, FALSE, FALSE, 0);

	g->store = gtk_list_store_new(G_N, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_INT);
	g->list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(g->store));
	GtkTreeView *v = GTK_TREE_VIEW(g->list);
	gtk_tree_view_set_headers_visible(v, FALSE);
	gtk_tree_view_set_enable_search(v, FALSE);
	gtk_tree_view_set_activate_on_single_click(v, TRUE);
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	GtkCellRenderer *r = gtk_cell_renderer_toggle_new();
	g_object_set(r, "xpad", 6, NULL);
	g_signal_connect(r, "toggled", G_CALLBACK(on_tick), w);
	gtk_tree_view_column_pack_start(c, r, FALSE);
	gtk_tree_view_column_add_attribute(c, r, "active", G_ON);
	r = gtk_cell_renderer_text_new();
	g_object_set(r, "size-points", 9.5, "ypad", 3, NULL);
	gtk_tree_view_column_pack_start(c, r, FALSE);
	gtk_tree_view_column_add_attribute(c, r, "text", G_NAME);
	r = gtk_cell_renderer_text_new();
	g_object_set(r, "size-points", 8.5, "sensitive", FALSE, "ellipsize", PANGO_ELLIPSIZE_START, "xpad", 4, NULL);
	gtk_tree_view_column_pack_start(c, r, TRUE);
	gtk_tree_view_column_add_attribute(c, r, "text", G_DIR);
	r = gtk_cell_renderer_text_new();
	g_object_set(r, "size-points", 9.0, "xpad", 4, "width-chars", 2, "xalign", 1.0, NULL);
	gtk_tree_view_column_pack_end(c, r, FALSE);
	gtk_tree_view_column_set_cell_data_func(c, r, mark_data, NULL, NULL);
	gtk_tree_view_append_column(v, c);
	g_signal_connect(v, "row-activated", G_CALLBACK(on_row), w);
	g_signal_connect(v, "button-press-event", G_CALLBACK(on_press), w);
	atk_object_set_name(gtk_widget_get_accessible(g->list), _("Changed files"));
	GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(c));
	for (GList *k = cells; k; k = k->next)
		gtk_cell_renderer_set_fixed_size(k->data, -1, text_px(25));
	g_list_free(cells);
	g->list_sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(g->list_sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(g->list_sw), FALSE);
	gtk_container_add(GTK_CONTAINER(g->list_sw), g->list);
	gtk_box_pack_start(GTK_BOX(box), g->list_sw, TRUE, TRUE, 0);

	g->form = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	add_class(g->form, "side-form");
	GtkWidget *l = gtk_label_new(_("Message"));
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_widget_set_margin_top(l, 6);
	gtk_box_pack_start(GTK_BOX(g->form), l, FALSE, FALSE, 0);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_widget_set_size_request(sw, -1, 64);
	add_class(sw, "commit");
	g->message = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(g->message), GTK_WRAP_WORD_CHAR);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(g->message), 5);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(g->message), 3);
	gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(g->message), FALSE);
	gtk_label_set_mnemonic_widget(GTK_LABEL(l), g->message);
	g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(g->message)), "changed", G_CALLBACK(on_message), w);
	gtk_container_add(GTK_CONTAINER(sw), g->message);
	gtk_box_pack_start(GTK_BOX(g->form), sw, FALSE, FALSE, 0);
	g->commit = gtk_button_new_with_label(_("Commit"));
	gtk_widget_set_tooltip_text(g->commit, _("Keeps the ticked files as they are now, with your message"));
	g_signal_connect(g->commit, "clicked", G_CALLBACK(on_commit_button), w);
	gtk_box_pack_start(GTK_BOX(g->form), g->commit, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), g->form, FALSE, FALSE, 0);

	g->menu = gtk_menu_new();
	GtkWidget *it = gtk_menu_item_new_with_label(_("Open File"));
	g_signal_connect(it, "activate", G_CALLBACK(on_open), w);
	gtk_menu_shell_append(GTK_MENU_SHELL(g->menu), it);
	it = gtk_menu_item_new_with_label(_("Discard Changes…"));
	g_signal_connect(it, "activate", G_CALLBACK(on_discard), w);
	gtk_menu_shell_append(GTK_MENU_SHELL(g->menu), it);
	gtk_widget_show_all(g->menu);
	gtk_menu_attach_to_widget(GTK_MENU(g->menu), g->list, NULL);

	gtk_widget_show_all(box);
	GtkWidget *hide[] = {g->trust, g->list_sw, g->form, g->note};
	for (guint i = 0; i < G_N_ELEMENTS(hide); i++)
		gtk_widget_set_no_show_all(hide[i], TRUE);
	commit_state(g);
	say(w, w->root ? NULL : _("Open a folder to see what has changed in it."), FALSE, FALSE);
	return box;
}

void git_free(Win *w)
{
	Git *g = w->git;
	if (g->timer)
		g_source_remove(g->timer);
	g_hash_table_destroy(g->marks);
	g_object_unref(g->store);
	g_free(g->prog);
	g_free(g->top);
	g_free(g->dir);
	g_free(g->common);
	g_free(g->branch);
	g_free(g->risky);
	g_free(g);
	w->git = NULL;
}

/* For the tests: tick a file, commit with a message; what's shown */
void git_step(Win *w, const char *what, const char *arg)
{
	Git *g = w->git;
	if (!strcmp(what, "commit") || !strcmp(what, "commit-twice")) {
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(g->message)), arg, -1);
		for (int i = strcmp(what, "commit") ? 2 : 1; i > 0; i--)        /* (a double-click) */
			gtk_button_clicked(GTK_BUTTON(g->commit));
		return;
	}
	if (!strcmp(what, "branch") || !strcmp(what, "new-branch")) {
		switch_to(w, arg, *what == 'n');
		return;
	}
	GtkTreeModel *m = GTK_TREE_MODEL(g->store);
	GtkTreeIter it;
	for (gboolean more = gtk_tree_model_get_iter_first(m, &it); more; more = gtk_tree_model_iter_next(m, &it)) {
		g_autofree char *p = NULL, *at = gtk_tree_model_get_string_from_iter(m, &it);
		gboolean on;
		gtk_tree_model_get(m, &it, G_PATH, &p, G_ON, &on, -1);
		if (strcmp(p, arg))
			continue;
		g_autoptr(GtkTreePath) path = gtk_tree_path_new_from_string(at);
		if (!strcmp(what, "tick")) {
			GtkCellRenderer *r = g_object_ref_sink(gtk_cell_renderer_toggle_new());
			gtk_cell_renderer_toggle_set_active(GTK_CELL_RENDERER_TOGGLE(r), on);
			on_tick(GTK_CELL_RENDERER_TOGGLE(r), at, w);
			g_object_unref(r);
		} else if (!strcmp(what, "discard")) {
			gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(g->list)), path);
			on_discard(NULL, w);
		} else {
			on_row(GTK_TREE_VIEW(g->list), path, NULL, w);
		}
		return;
	}
}

void git_dump(Win *w, GString *s)
{
	Git *g = w->git;
	GtkTreeModel *m = GTK_TREE_MODEL(g->store);
	GtkTreeIter it;
	g_string_append_printf(s, "branch %s\nahead %d behind %d%s\ngit-note %s\n", g->branch ? g->branch : "-", g->ahead, g->behind,
			       g->net ? " busy" : "", gtk_label_get_text(GTK_LABEL(g->note)));
	g_string_append_printf(s, "commit %s\n", g->committing ? "busy" : "idle");
	for (gboolean more = gtk_tree_model_get_iter_first(m, &it); more; more = gtk_tree_model_iter_next(m, &it)) {
		g_autofree char *p = NULL, *k = NULL;
		gboolean on;
		gtk_tree_model_get(m, &it, G_PATH, &p, G_MARK, &k, G_ON, &on, -1);
		g_string_append_printf(s, "change %s %s %s\n", k, on ? "on" : "off", p);
	}
}
