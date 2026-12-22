/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Go to File, the commands, and go to a line: one field and a short list under the toolbar.
 * What's typed first says which: ">" commands, ":" a line, anything else a file. */
#include "lathe.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "g4tr.h"

#define FILES_MOST 60000
#define SHOWN 60

/* ---- The project's files, listed in a thread ---- */

typedef struct { char *root; GCancellable *gone; } Job;

static void job_free(gpointer p)
{
	Job *j = p;
	g_free(j->root);
	g_object_unref(j->gone);
	g_free(j);
}

static gboolean skipped(const char *n)
{
	static const char *const no[] = {".git", ".hg", ".svn", "node_modules", "__pycache__", ".cache", ".DS_Store", NULL};
	return g_strv_contains(no, n);
}

static void walk(GPtrArray *out, const char *root, const char *rel, int depth, GCancellable *gone)
{
	g_autofree char *full = g_build_filename(root, rel, NULL);
	GDir *d = depth < 40 ? g_dir_open(full, 0, NULL) : NULL;
	const char *n;
	while (d && out->len < FILES_MOST && !g_cancellable_is_cancelled(gone) && (n = g_dir_read_name(d))) {
		if (skipped(n))
			continue;
		g_autofree char *r = *rel ? g_build_filename(rel, n, NULL) : g_strdup(n), *f = g_build_filename(root, r, NULL);
		if (g_file_test(f, G_FILE_TEST_IS_DIR)) {
			if (!g_file_test(f, G_FILE_TEST_IS_SYMLINK))
				walk(out, root, r, depth + 1, gone);
		} else if (g_utf8_validate(r, -1, NULL)) {
			g_ptr_array_add(out, g_steal_pointer(&r));
		}
	}
	if (d)
		g_dir_close(d);
}

static int by_str(gconstpointer a, gconstpointer b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static void list_files(GTask *task, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Job *j = data;
	GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
	g_autofree char *dot = g_build_filename(j->root, ".git", NULL), *git = g_find_program_in_path("git");
	gboolean done = FALSE;
	if (git && g_file_test(dot, G_FILE_TEST_EXISTS)) {      /* git knows which files are built, not written */
		const char *argv[] = {git, "-C", j->root, "-c", "core.fsmonitor=false", "-c", "core.hooksPath=/dev/null", "ls-files", "-z", "-co",
				      "--exclude-standard", "--deduplicate", NULL};
		g_autoptr(GSubprocess) p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
		g_autoptr(GBytes) b = NULL;
		if (p && g_subprocess_communicate(p, NULL, j->gone, &b, NULL, NULL) && g_subprocess_get_successful(p)) {
			gsize n;
			const char *s = g_bytes_get_data(b, &n), *end = s + n;
			while (s < end && out->len < FILES_MOST) {
				gsize l = strnlen(s, (gsize)(end - s));
				if (l && g_utf8_validate(s, (gssize)l, NULL))
					g_ptr_array_add(out, g_strndup(s, l));
				s += l + 1;
			}
			done = TRUE;
		}
	}
	if (!done)
		walk(out, j->root, "", 0, j->gone);
	g_ptr_array_sort(out, by_str);
	g_task_return_pointer(task, out, (GDestroyNotify)g_ptr_array_unref);
}

static void palette_fill(Win *w);

static void on_files(GObject *src, GAsyncResult *r, gpointer u)
{
	(void)src;
	g_autoptr(GPtrArray) a = g_task_propagate_pointer(G_TASK(r), NULL);
	Job *j = g_task_get_task_data(G_TASK(r));
	if (g_cancellable_is_cancelled(j->gone))        /* (the window has gone, and u with it) */
		return;
	Win *w = u;
	w->files_busy = FALSE;
	if (w->files)
		g_ptr_array_unref(w->files);
	w->files = g_steal_pointer(&a);
	palette_fill(w);
}

void files_need(Win *w)
{
	if (!w->root || w->files_busy || (w->files && w->files_at))
		return;
	w->files_busy = TRUE;
	w->files_at = g_get_monotonic_time();
	Job *j = g_new0(Job, 1);
	j->root = g_strdup(w->root);
	j->gone = g_object_ref(w->gone);
	g_autoptr(GTask) t = g_task_new(NULL, NULL, on_files, w);
	g_task_set_task_data(t, j, job_free);
	g_task_run_in_thread(t, list_files);
}

void files_stale(Win *w) { w->files_at = 0; }

/* ---- Matching ---- */

/* Every letter of want in s, in order. More for letters that follow one another, start a word,
 * or are in the file's own name; less for long paths. */
int fuzzy(const char *want, const char *s)
{
	const char *base = strrchr(s, '/');
	int len = (int)strlen(s), at = len, score = 0, run = 0;
	base = base ? base + 1 : s;
	/* from the end: the name's letters are met before the folders' */
	for (int w = (int)strlen(want) - 1; w >= 0; w--) {
		if (want[w] == ' ')
			continue;
		char c = (char)g_ascii_tolower(want[w]);
		int i = at - 1;
		while (i >= 0 && g_ascii_tolower(s[i]) != c)
			i--;
		if (i < 0)
			return -1;
		run = i == at - 1 && at < len ? run + 1 : 0;
		score += 10 + run * 12;
		if (i == 0 || strchr("/_-. ", s[i - 1]) || (g_ascii_isupper(s[i]) && g_ascii_islower(s[i - 1])))
			score += 14;
		if (s + i >= base)
			score += 8;
		at = i;
	}
	if (!g_ascii_strncasecmp(base, want, strlen(want)))
		score += 60;
	return score * 8 - MIN(len, 200);
}

/* ---- The list ---- */

enum { P_LABEL, P_NOTE, P_WHAT, P_N };

typedef struct {
	Win *w;
	GtkWidget *pop, *entry, *list, *sw;
	GtkListStore *store;
} Palette;

static Palette *pal(Win *w) { return g_object_get_data(G_OBJECT(w->win), "lathe-palette"); }

/* A short list as high as its rows: each of them h high (a list measures its rows only later) */
void list_rows(GtkWidget *list, int h)
{
	GtkTreeViewColumn *c = gtk_tree_view_get_column(GTK_TREE_VIEW(list), 0);
	GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(c));
	for (GList *k = cells; k; k = k->next)
		gtk_cell_renderer_set_fixed_size(k->data, -1, h);
	g_list_free(cells);
	g_object_set_data(G_OBJECT(list), "lathe-row", GINT_TO_POINTER(h));
}

int list_row(GtkWidget *list)
{
	int sep;
	gtk_widget_style_get(list, "vertical-separator", &sep, NULL);
	return GPOINTER_TO_INT(g_object_get_data(G_OBJECT(list), "lathe-row")) + sep;
}

typedef struct { int score; const char *s; } Hit;

static int by_score(gconstpointer a, gconstpointer b)
{
	const Hit *x = a, *y = b;
	return x->score != y->score ? y->score - x->score : strcmp(x->s, y->s);
}

static void add(Palette *p, const char *label, const char *note, const char *what)
{
	gtk_list_store_insert_with_values(p->store, NULL, -1, P_LABEL, label, P_NOTE, note, P_WHAT, what, -1);
}

static char *key_label(const char *accel)
{
	guint k;
	GdkModifierType m;
	if (!accel)
		return NULL;
	gtk_accelerator_parse(accel, &k, &m);
	GString *s = g_string_new(NULL);
	if (m & GDK_MOD1_MASK) g_string_append(s, "⌥");
	if (m & GDK_SHIFT_MASK) g_string_append(s, "⇧");
	if (m & GDK_CONTROL_MASK) g_string_append(s, strstr(accel, "Control") ? "⌃" : "⌘");
	g_autofree char *n = k == GDK_KEY_backslash ? g_strdup("\\") : gtk_accelerator_get_label(k, 0);
	g_string_append(s, n);
	return g_string_free(s, FALSE);
}

static void palette_fill(Win *w)
{
	Palette *p = pal(w);
	if (!p || !gtk_widget_get_visible(p->pop))
		return;
	const char *t = gtk_entry_get_text(GTK_ENTRY(p->entry));
	gtk_list_store_clear(p->store);
	if (*t == ':') {
		View *v = win_view(w);
		g_autofree char *s = v ? g_strdup_printf(_("Go to line %s of %d"), atoi(t + 1) > 0 ? t + 1 : "…", edit_buf(v->e)->n) : g_strdup(_("No file is open"));
		add(p, s, NULL, NULL);
	} else if (*t == '>') {
		const char *q = t + 1;
		while (*q == ' ')
			q++;
		g_autoptr(GArray) hits = g_array_new(FALSE, FALSE, sizeof(Hit));
		g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
		const char *g, *l, *a, *k;
		for (int i = 0; i < menu_count(); i++) {
			if (!menu_nth(i, &g, &l, &a, &k))
				continue;
			char *full = g_strdup_printf("%s: %s", g, l);
			int n = *q ? fuzzy(q, full) : 1000000 - i;
			g_ptr_array_add(names, full);
			if (n >= 0) {
				Hit h = {n, GINT_TO_POINTER(i)};
				g_array_append_val(hits, h);
			}
		}
		/* (by_score's tie: the menu's own order, as pointers would do; scores are nearly always apart) */
		for (guint i = 0; i < hits->len; i++)
			for (guint j = i; j > 0 && g_array_index(hits, Hit, j).score > g_array_index(hits, Hit, j - 1).score; j--) {
				Hit x = g_array_index(hits, Hit, j);
				g_array_index(hits, Hit, j) = g_array_index(hits, Hit, j - 1);
				g_array_index(hits, Hit, j - 1) = x;
			}
		for (guint i = 0; i < hits->len && i < 100; i++) {
			menu_nth(GPOINTER_TO_INT(g_array_index(hits, Hit, i).s), &g, &l, &a, &k);
			g_autofree char *full = g_strdup_printf("%s: %s", g, l), *key = key_label(k);
			add(p, full, key, a);
		}
	} else if (!w->root) {
		for (guint i = 0; i < w->docs->len; i++) {
			Doc *d = w->docs->pdata[i];
			if (d->path && fuzzy(t, d->path) >= 0) {
				g_autofree char *in = path_in(NULL, d->path);
				add(p, d->name, in, d->path);
			}
		}
	} else {
		g_autofree char *want = g_strdup(t);
		char *colon = strchr(want, ':');        /* name:120 */
		if (colon)
			*colon = 0;
		g_autoptr(GArray) hits = g_array_new(FALSE, FALSE, sizeof(Hit));
		if (!*want)                             /* nothing typed: what's open */
			for (guint i = w->docs->len; i > 0; i--) {
				Doc *d = w->docs->pdata[i - 1];
				g_autofree char *in = d->path ? path_in(w->root, d->path) : NULL;
				if (in && *in != '~' && *in != '/' && win_view(w) && win_view(w)->d != d)
					add(p, d->name, in, in);
			}
		for (guint i = 0; w->files && i < w->files->len; i++) {
			Hit h = {*want ? fuzzy(want, w->files->pdata[i]) : 0, w->files->pdata[i]};
			if (h.score >= 0 || (*want && h.score != -1))
				g_array_append_val(hits, h);
			if (!*want && hits->len >= SHOWN)
				break;
		}
		g_array_sort(hits, by_score);
		for (guint i = 0; i < hits->len && i < SHOWN; i++) {
			const char *s = g_array_index(hits, Hit, i).s, *b = strrchr(s, '/');
			g_autofree char *dir = b ? g_strndup(s, (gsize)(b - s)) : NULL;
			add(p, b ? b + 1 : s, dir, s);
		}
		if (!w->files)
			add(p, _("Reading the project’s files…"), NULL, NULL);
		else if (!hits->len)
			add(p, _("No file matches"), NULL, NULL);
	}
	GtkTreePath *first = gtk_tree_path_new_first();
	gtk_tree_view_set_cursor(GTK_TREE_VIEW(p->list), first, NULL, FALSE);
	gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(p->list), first, NULL, TRUE, 0, 0);    /* (all of it: right to the top) */
	gtk_tree_path_free(first);
	int n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(p->store), NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p->sw), GTK_POLICY_NEVER, n > 12 ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER);
	gtk_widget_set_size_request(p->sw, 520, CLAMP(n, 1, 12) * list_row(p->list));
}

static void run_chosen(Palette *p)
{
	Win *w = p->w;
	g_autofree char *t = g_strdup(gtk_entry_get_text(GTK_ENTRY(p->entry))), *what = NULL;
	GtkTreeIter it;
	if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(p->list)), NULL, &it))
		gtk_tree_model_get(GTK_TREE_MODEL(p->store), &it, P_WHAT, &what, -1);
	gtk_widget_hide(p->pop);
	View *v = win_view(w);
	if (v)
		view_focus(v);
	if (*t == ':') {
		const char *c = strchr(t + 1, ':');
		if (v && atoi(t + 1) > 0)
			edit_goto(v->e, atoi(t + 1) - 1, c ? MAX(0, atoi(c + 1) - 1) : 0, -1);
	} else if (!what) {
		return;
	} else if (*t == '>') {
		win_run(w, what);
	} else {
		const char *c = strchr(t, ':');
		g_autofree char *full = *what == '/' ? g_strdup(what) : g_build_filename(w->root, what, NULL);
		win_open(w, full, c && atoi(c + 1) > 0 ? atoi(c + 1) - 1 : -1, 0, -1);
	}
}

static void on_typed(GtkEditable *e, Palette *p) { (void)e; palette_fill(p->w); }
static void on_row(GtkTreeView *v, GtkTreePath *path, GtkTreeViewColumn *c, Palette *p) { (void)v; (void)path; (void)c; run_chosen(p); }

static gboolean on_key(GtkWidget *x, GdkEventKey *k, Palette *p)
{
	(void)x;
	int d = k->keyval == GDK_KEY_Down || k->keyval == GDK_KEY_Tab ? 1 : k->keyval == GDK_KEY_Up ? -1 : k->keyval == GDK_KEY_Page_Down ? 10 :
		k->keyval == GDK_KEY_Page_Up ? -10 : 0;
	if (d) {
		GtkTreePath *path;
		gtk_tree_view_get_cursor(GTK_TREE_VIEW(p->list), &path, NULL);
		int n = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(p->store), NULL), i = path ? gtk_tree_path_get_indices(path)[0] : 0;
		gtk_tree_path_free(path);
		path = gtk_tree_path_new_from_indices(CLAMP(i + d, 0, MAX(0, n - 1)), -1);
		gtk_tree_view_set_cursor(GTK_TREE_VIEW(p->list), path, NULL, FALSE);
		gtk_tree_path_free(path);
		return TRUE;
	}
	if (k->keyval == GDK_KEY_Return || k->keyval == GDK_KEY_KP_Enter) {
		run_chosen(p);
		return TRUE;
	}
	if (k->keyval == GDK_KEY_Escape) {
		gtk_widget_hide(p->pop);
		return TRUE;
	}
	return FALSE;
}

static void on_closed(GtkWidget *x, Palette *p)
{
	(void)x;
	View *v = p->w->closing ? NULL : win_view(p->w);
	if (v)
		view_focus(v);
}

static Palette *palette_make(Win *w)
{
	Palette *p = g_new0(Palette, 1);
	p->w = w;
	p->pop = gtk_popover_new(gtk_widget_get_parent(w->stack));
	gtk_popover_set_position(GTK_POPOVER(p->pop), GTK_POS_BOTTOM);
	gtk_popover_set_constrain_to(GTK_POPOVER(p->pop), GTK_POPOVER_CONSTRAINT_WINDOW);
	add_class(p->pop, "palette");
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	p->entry = gtk_entry_new();
	gtk_entry_set_width_chars(GTK_ENTRY(p->entry), 40);
	gtk_box_pack_start(GTK_BOX(box), p->entry, FALSE, FALSE, 0);
	p->store = gtk_list_store_new(P_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
	p->list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(p->store));
	g_object_unref(p->store);
	GtkTreeView *v = GTK_TREE_VIEW(p->list);
	gtk_tree_view_set_headers_visible(v, FALSE);
	gtk_tree_view_set_enable_search(v, FALSE);
	gtk_tree_view_set_activate_on_single_click(v, TRUE);
	gtk_widget_set_can_focus(p->list, FALSE);
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	g_object_set(r, "ypad", 3, "xpad", 6, NULL);
	gtk_tree_view_column_pack_start(c, r, FALSE);
	gtk_tree_view_column_add_attribute(c, r, "text", P_LABEL);
	r = gtk_cell_renderer_text_new();
	g_object_set(r, "ypad", 3, "xpad", 6, "size-points", 9.0, "ellipsize", PANGO_ELLIPSIZE_START, "xalign", 1.0, "sensitive", FALSE, NULL);
	gtk_tree_view_column_pack_end(c, r, TRUE);
	gtk_tree_view_column_add_attribute(c, r, "text", P_NOTE);
	gtk_tree_view_append_column(v, c);
	list_rows(p->list, text_px(23));
	p->sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(p->sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(p->sw), FALSE);
	gtk_container_add(GTK_CONTAINER(p->sw), p->list);
	gtk_box_pack_start(GTK_BOX(box), p->sw, TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(p->pop), box);
	gtk_widget_show_all(box);
	g_signal_connect(p->entry, "changed", G_CALLBACK(on_typed), p);
	g_signal_connect(p->entry, "key-press-event", G_CALLBACK(on_key), p);
	g_signal_connect(p->list, "row-activated", G_CALLBACK(on_row), p);
	g_signal_connect(p->pop, "closed", G_CALLBACK(on_closed), p);
	g_object_set_data_full(G_OBJECT(w->win), "lathe-palette", p, g_free);
	return p;
}

/* For the tests: the first row, when the list is up */
void palette_dump(Win *w, GString *s)
{
	GtkTreeIter it;
	g_autofree char *t = NULL;
	if (!pal(w) || !gtk_widget_get_visible(pal(w)->pop) || !gtk_tree_model_get_iter_first(GTK_TREE_MODEL(pal(w)->store), &it))
		return;
	gtk_tree_model_get(GTK_TREE_MODEL(pal(w)->store), &it, P_LABEL, &t, -1);
	g_string_append_printf(s, "%s %s\n", gtk_widget_has_focus(pal(w)->entry) ? "typing" : "first", t);
}

gboolean palette_shown(Win *w) { return pal(w) && gtk_widget_get_visible(pal(w)->pop); }

void palette_show(Win *w, const char *start)
{
	Palette *p = pal(w) ? pal(w) : palette_make(w);
	GtkWidget *on = gtk_popover_get_relative_to(GTK_POPOVER(p->pop));
	GdkRectangle r = {gtk_widget_get_allocated_width(on) / 2, 0, 1, 1};
	gtk_popover_set_pointing_to(GTK_POPOVER(p->pop), &r);
	files_need(w);
	gtk_entry_set_text(GTK_ENTRY(p->entry), start);
	gtk_entry_set_placeholder_text(GTK_ENTRY(p->entry), w->root ? _("A file’s name (> for commands, : for a line)") : _("> for commands, : for a line"));
	gtk_widget_show(p->pop);
	palette_fill(w);
	gtk_widget_grab_focus(p->entry);
	gtk_editable_set_position(GTK_EDITABLE(p->entry), -1);
	tips_rest(w);
}
