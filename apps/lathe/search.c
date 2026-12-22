/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Find in Project: a thread reads the project's files one at a time; what it finds comes back
 * in lots. Text not yet saved is searched as it is on the screen. */
#include "lathe.h"

#include <glib/gstdio.h>
#include <string.h>
#include "g4tr.h"

#define MOST 2000               /* matches */
#define FILE_MOST (4 * 1024 * 1024)

enum { R_TEXT, R_PATH, R_LINE, R_COL, R_END, R_N };

typedef struct {
	char *path;             /* in the project */
	int line, col, end;
	char *text;             /* markup */
} Hit;

typedef struct {
	int refs;
	Win *w;
	char *root;
	GPtrArray *files;
	GHashTable *open;       /* path -> its unsaved text */
	Find *find;
	GCancellable *stop;
	GMutex lock;
	GArray *hits;           /* found, not yet shown */
	int n, n_files;
	gboolean more, done;
	guint idle;
} Run;

struct Search {
	Win *w;
	GtkWidget *text, *match, *word, *regex, *note, *view;
	GtkTreeStore *store;
	Run *run;
	guint timer;
	char *last_path;
	GtkTreeIter last;
	gboolean waiting;       /* for the list of files */
};

static void hit_clear(gpointer p) { g_free(((Hit *)p)->path); g_free(((Hit *)p)->text); }

static void run_unref(Run *r)
{
	if (!g_atomic_int_dec_and_test(&r->refs))
		return;
	g_free(r->root);
	g_ptr_array_unref(r->files);
	g_hash_table_destroy(r->open);
	find_free(r->find);
	g_object_unref(r->stop);
	g_mutex_clear(&r->lock);
	g_array_free(r->hits, TRUE);
	g_free(r);
}

static gboolean show_hits(gpointer u);

static void hand_over(Run *r, gboolean done)
{
	g_mutex_lock(&r->lock);
	r->done |= done;
	if (!r->idle) {
		g_atomic_int_inc(&r->refs);
		r->idle = g_timeout_add(done ? 0 : 80, show_hits, r);
	}
	g_mutex_unlock(&r->lock);
}

/* The line round the match, what matched in bold */
static char *shown_line(const char *s, int len, int a, int z)
{
	int from = 0;
	while (from < a && g_ascii_isspace(s[from]))
		from++;
	if (a - from > 40) {
		from = a - 30;
		while (from < a && (s[from] & 0xc0) == 0x80)
			from++;
	}
	int to = MIN(len, z + 120);
	while (to < len && (s[to] & 0xc0) == 0x80)
		to++;
	g_autofree char *x = g_strndup(s + from, (gsize)(a - from)), *y = g_strndup(s + a, (gsize)(z - a)), *c = g_strndup(s + z, (gsize)(to - z));
	return g_markup_printf_escaped("%s%s<b>%s</b>%s", from && s[from - 1] != ' ' && s[from - 1] != '\t' ? "…" : "", x, y, c);
}

static gpointer searching(gpointer u)
{
	Run *r = u;
	for (guint i = 0; i < r->files->len && !g_cancellable_is_cancelled(r->stop) && !r->more; i++) {
		const char *rel = r->files->pdata[i];
		g_autofree char *full = g_build_filename(r->root, rel, NULL), *own = NULL;
		GStatBuf st;
		const char *text = g_hash_table_lookup(r->open, full);
		gsize len = text ? strlen(text) : 0;
		if (!text) {
			if (g_stat(full, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size > FILE_MOST || !g_file_get_contents(full, &own, &len, NULL))
				continue;
			if (memchr(own, 0, MIN(len, 4096)))     /* (not text) */
				continue;
			text = own;
		}
		gboolean any = FALSE;
		const char *p = text, *end = text + len;
		for (int line = 0; p < end && !r->more; line++) {
			const char *nl = memchr(p, '\n', (gsize)(end - p));
			int n = (int)((nl ? nl : end) - p), a, z;
			if (n && p[n - 1] == '\r')
				n--;
			if (n < LONG_LINE && find_in(r->find, p, n, 0, &a, &z) && g_utf8_validate(p, n, NULL)) {
				Hit h = {g_strdup(rel), line, a, z, shown_line(p, n, a, z)};
				g_mutex_lock(&r->lock);
				g_array_append_val(r->hits, h);
				r->n++;
				r->n_files += !any;
				r->more = r->n >= MOST;
				g_mutex_unlock(&r->lock);
				any = TRUE;
			}
			p = nl ? nl + 1 : end;
		}
		if (any)
			hand_over(r, FALSE);
	}
	hand_over(r, TRUE);
	run_unref(r);
	return NULL;
}

static gboolean show_hits(gpointer u)
{
	Run *r = u;
	g_mutex_lock(&r->lock);
	r->idle = 0;
	GArray *hits = r->hits;
	r->hits = g_array_new(FALSE, FALSE, sizeof(Hit));
	g_array_set_clear_func(r->hits, hit_clear);
	int n = r->n, files = r->n_files;
	gboolean done = r->done, more = r->more;
	g_mutex_unlock(&r->lock);
	if (!g_cancellable_is_cancelled(r->stop)) {
		Search *s = r->w->search;
		for (guint i = 0; i < hits->len; i++) {
			Hit *h = &g_array_index(hits, Hit, i);
			if (g_strcmp0(s->last_path, h->path)) {
				if (s->last_path && files <= 12) {
					GtkTreePath *p = gtk_tree_model_get_path(GTK_TREE_MODEL(s->store), &s->last);
					gtk_tree_view_expand_row(GTK_TREE_VIEW(s->view), p, FALSE);
					gtk_tree_path_free(p);
				}
				g_free(s->last_path);
				s->last_path = g_strdup(h->path);
				g_autofree char *base = g_path_get_basename(h->path), *dir = g_path_get_dirname(h->path);
				g_autofree char *m = g_markup_printf_escaped("<b>%s</b>  <small>%s</small>", base, !strcmp(dir, ".") ? "" : dir); /* no-tr */
				gtk_tree_store_insert_with_values(s->store, &s->last, NULL, -1, R_TEXT, m, R_PATH, h->path, R_LINE, -1, -1);
			}
			g_autofree char *m = g_strdup_printf("<small>%d</small>  %s", h->line + 1, h->text);
			gtk_tree_store_insert_with_values(s->store, NULL, &s->last, -1, R_TEXT, m, R_PATH, h->path, R_LINE, h->line, R_COL, h->col, R_END,
							  h->end, -1);
		}
		g_autofree char *note = !n ? g_strdup(done ? _("Not found") : _("Looking…")) :
				       more ? g_strdup_printf(_("The first %d lines, in %d files"), n, files) :
				       files == 1 ? g_strdup_printf(P_("%d line in 1 file", "%d lines in 1 file", n), n) :
				       /* TR: how many lines, then how many files, which are two or more */
				       g_strdup_printf(P_("%d line in %d files", "%d lines in %d files", n), n, files);
		if (n && !more && !done) {
			char *so_far = g_strconcat(note, "…", NULL);
			g_free(note);
			note = so_far;
		}
		gtk_label_set_text(GTK_LABEL(s->note), note);
		if (done && files <= 12)
			gtk_tree_view_expand_all(GTK_TREE_VIEW(s->view));
	}
	g_array_free(hits, TRUE);
	run_unref(r);
	return G_SOURCE_REMOVE;
}

static void stop(Search *s)
{
	if (!s->run)
		return;
	g_cancellable_cancel(s->run->stop);
	run_unref(s->run);
	s->run = NULL;
}

static gboolean begin(gpointer u)
{
	Search *s = u;
	Win *w = s->w;
	s->timer = 0;
	const char *t = gtk_entry_get_text(GTK_ENTRY(s->text));
	stop(s);
	gtk_tree_store_clear(s->store);
	g_clear_pointer(&s->last_path, g_free);
	if (!w->root || !*t) {
		gtk_label_set_text(GTK_LABEL(s->note), w->root ? "" : _("Open a folder to search in all its files."));
		return G_SOURCE_REMOVE;
	}
	files_need(w);
	if (!w->files || w->files_busy) {       /* soon */
		gtk_label_set_text(GTK_LABEL(s->note), _("Looking…"));
		s->timer = g_timeout_add(100, begin, s);
		return G_SOURCE_REMOVE;
	}
	Find *f = find_new(t, gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->regex)), gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->match)),
			   gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(s->word)));
	if (f->bad) {
		gtk_label_set_text(GTK_LABEL(s->note), f->why ? f->why : _("Not a pattern"));
		find_free(f);
		return G_SOURCE_REMOVE;
	}
	Run *r = s->run = g_new0(Run, 1);
	r->refs = 2;
	r->w = w;
	r->root = g_strdup(w->root);
	r->files = g_ptr_array_ref(w->files);
	r->open = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	for (guint i = 0; i < w->docs->len; i++) {
		Doc *d = w->docs->pdata[i];
		if (d->path && !d->diff && buf_modified(d->b))
			g_hash_table_insert(r->open, g_strdup(d->path), buf_text(d->b, NULL));
	}
	r->find = f;
	r->stop = g_cancellable_new();
	g_mutex_init(&r->lock);
	r->hits = g_array_new(FALSE, FALSE, sizeof(Hit));
	g_array_set_clear_func(r->hits, hit_clear);
	gtk_label_set_text(GTK_LABEL(s->note), _("Looking…"));
	g_thread_unref(g_thread_new("search", searching, r));
	return G_SOURCE_REMOVE;
}

static void soon(GtkWidget *x, Search *s)
{
	(void)x;
	if (s->timer)
		g_source_remove(s->timer);
	s->timer = g_timeout_add(350, begin, s);
}

static void on_row(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, Search *s)
{
	(void)c;
	GtkTreeIter it;
	g_autofree char *path = NULL;
	int line, col, end;
	if (!gtk_tree_model_get_iter(GTK_TREE_MODEL(s->store), &it, p))
		return;
	gtk_tree_model_get(GTK_TREE_MODEL(s->store), &it, R_PATH, &path, R_LINE, &line, R_COL, &col, R_END, &end, -1);
	if (line < 0) {
		if (gtk_tree_view_row_expanded(v, p))
			gtk_tree_view_collapse_row(v, p);
		else
			gtk_tree_view_expand_row(v, p, FALSE);
		return;
	}
	g_autofree char *full = g_build_filename(s->w->root, path, NULL);
	win_open(s->w, full, line, col, end);
}

void search_show(Win *w, const char *text)
{
	Search *s = w->search;
	if (text)
		gtk_entry_set_text(GTK_ENTRY(s->text), text);
	gtk_widget_grab_focus(s->text);
	if (!w->root)
		gtk_label_set_text(GTK_LABEL(s->note), _("Open a folder to search in all its files."));
}

GtkWidget *search_new(Win *w)
{
	Search *s = w->search = g_new0(Search, 1);
	s->w = w;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *form = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	add_class(form, "side-form");
	s->text = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(s->text), _("Find in Project"));
	gtk_entry_set_width_chars(GTK_ENTRY(s->text), 8);
	g_signal_connect(s->text, "changed", G_CALLBACK(soon), s);
	g_signal_connect(s->text, "activate", G_CALLBACK(soon), s);
	gtk_box_pack_start(GTK_BOX(form), s->text, FALSE, FALSE, 0);
	GtkWidget *how = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(how, "linked");
	add_class(how, "g4-segmented");
	static const char *const l[] = {"Aa", N_("Word"), ".*"}, *const tip[] = {N_("Match capitals and small letters"), N_("Whole words only"), N_("A pattern (regular expression)")};
	GtkWidget **b[] = {&s->match, &s->word, &s->regex};
	for (int i = 0; i < 3; i++) {
		*b[i] = gtk_toggle_button_new_with_label(_(l[i]));
		gtk_widget_set_tooltip_text(*b[i], _(tip[i]));
		gtk_widget_set_focus_on_click(*b[i], FALSE);
		g_signal_connect(*b[i], "toggled", G_CALLBACK(soon), s);
		gtk_box_pack_start(GTK_BOX(how), *b[i], TRUE, TRUE, 0);
	}
	gtk_box_pack_start(GTK_BOX(form), how, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), form, FALSE, FALSE, 0);
	s->note = gtk_label_new("");
	add_class(s->note, "side-note");
	gtk_label_set_xalign(GTK_LABEL(s->note), 0);
	gtk_label_set_line_wrap(GTK_LABEL(s->note), TRUE);
	gtk_box_pack_start(GTK_BOX(box), s->note, FALSE, FALSE, 0);
	s->store = gtk_tree_store_new(R_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_INT, G_TYPE_INT, G_TYPE_INT);
	s->view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s->store));
	GtkTreeView *v = GTK_TREE_VIEW(s->view);
	gtk_tree_view_set_headers_visible(v, FALSE);
	gtk_tree_view_set_enable_search(v, FALSE);
	gtk_tree_view_set_activate_on_single_click(v, TRUE);
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "size-points", 9.5, "ypad", 2, NULL);
	GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes("", r, "markup", R_TEXT, NULL);
	gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
	gtk_tree_view_append_column(v, c);
	gtk_tree_view_set_fixed_height_mode(v, TRUE);
	g_signal_connect(v, "row-activated", G_CALLBACK(on_row), s);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(sw), FALSE);
	gtk_container_add(GTK_CONTAINER(sw), s->view);
	gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
	return box;
}

void search_free(Win *w)
{
	Search *s = w->search;
	stop(s);
	if (s->timer)
		g_source_remove(s->timer);
	g_free(s->last_path);
	g_object_unref(s->store);
	g_free(s);
	w->search = NULL;
}

const char *search_note(Win *w) { return gtk_label_get_text(GTK_LABEL(w->search->note)); }
