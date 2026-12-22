/* SPDX-License-Identifier: GPL-2.0-or-later */
/* look.c: looking through a backup: the folder's things in a list, the chosen one shown at the right, and
 * getting them back. What's shown is read straight from the backup disk, as the person asking, read-only
 * (engine: restore.c). Nothing on the Mac is ever replaced without asking, and what is goes in the Trash. */
#include "app.h"

#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include "g4tr.h"

enum { C_ICON, C_NAME, C_WHEN, C_SIZE, C_NOW, C_RAW, C_DIR, C_BYTES, C_TIME, C_KEY, N_COLS };

typedef struct {
	char *raw;              /* its name, as bytes */
	gboolean dir, link;
	gint64 size, mtime;
	int now;                /* on the Mac: 0 the same, 1 changed since, 2 not there */
} Item;

static Browse *browse;
static char *snap, *rel;                 /* the backup and the folder being shown ("" the home folder) */
static char *find;                       /* what to choose once the folder's been read */
static gboolean hidden;
static GCancellable *reading;
static GtkWidget *page, *stack, *list, *where, *b_up, *pre_pic, *pre_text, *pre_text_sw, *pre_name, *pre_info, *pre_box, *b_restore, *empty;
static GtkListStore *store;
static guint preview_wait;

GtkWidget *look_list(void) { return list; }

static char *path_of(const char *name)
{
	return *rel ? g_strconcat(rel, "/", name, NULL) : g_strdup(name);
}

static GPtrArray *chosen(void)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	GList *rows = gtk_tree_selection_get_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(list)), NULL);
	for (GList *l = rows; l; l = l->next) {
		GtkTreeIter it;
		g_autofree char *raw = NULL;
		gtk_tree_model_get_iter(GTK_TREE_MODEL(store), &it, l->data);
		gtk_tree_model_get(GTK_TREE_MODEL(store), &it, C_RAW, &raw, -1);
		g_ptr_array_add(a, path_of(raw));
	}
	g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
	return a;
}

gboolean look_chosen(void)
{
	return list && gtk_tree_selection_count_selected_rows(gtk_tree_view_get_selection(GTK_TREE_VIEW(list))) > 0;
}

/* ---- reading a folder, off the main loop: the disk may have to spin up ---- */

typedef struct { char *dir, *home; gboolean hidden; } Read;

static void read_free(gpointer p)
{
	Read *r = p;
	g_free(r->dir);
	g_free(r->home);
	g_free(r);
}

static void item_free(gpointer p)
{
	g_free(((Item *)p)->raw);
	g_free(p);
}

static void read_folder(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src;
	Read *r = data;
	GError *e = NULL;
	GDir *d = g_dir_open(r->dir, 0, &e);
	if (!d) {
		g_task_return_error(t, e);
		return;
	}
	GPtrArray *a = g_ptr_array_new_with_free_func(item_free);
	const char *n;
	while ((n = g_dir_read_name(d)) && !g_cancellable_is_cancelled(c)) {
		if (n[0] == '.' && !r->hidden)
			continue;
		g_autofree char *p = g_build_filename(r->dir, n, NULL), *h = g_build_filename(r->home, n, NULL);
		GStatBuf s, m;
		if (g_lstat(p, &s))
			continue;
		Item *i = g_new0(Item, 1);
		i->raw = g_strdup(n);
		i->dir = S_ISDIR(s.st_mode);
		i->link = S_ISLNK(s.st_mode);
		i->size = s.st_size;
		i->mtime = s.st_mtime;
		if (g_lstat(h, &m))
			i->now = 2;
		else if (!i->dir && ((m.st_mode & S_IFMT) != (s.st_mode & S_IFMT) || m.st_size != s.st_size || m.st_mtime != s.st_mtime))
			i->now = 1;
		g_ptr_array_add(a, i);
	}
	g_dir_close(d);
	g_task_return_pointer(t, a, (GDestroyNotify)g_ptr_array_unref);
}

static GIcon *icon_for(const Item *i)
{
	if (i->dir)
		return g_themed_icon_new("folder");
	g_autofree char *type = g_content_type_guess(i->raw, NULL, 0, NULL);
	return g_content_type_get_icon(type);
}

static void select_name(const char *name)
{
	GtkTreeIter it;
	for (gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &it); ok; ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(store), &it)) {
		g_autofree char *raw = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(store), &it, C_RAW, &raw, -1);
		if (!strcmp(raw, name)) {
			GtkTreePath *p = gtk_tree_model_get_path(GTK_TREE_MODEL(store), &it);
			gtk_tree_view_set_cursor(GTK_TREE_VIEW(list), p, NULL, FALSE);
			gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(list), p, NULL, TRUE, .4f, 0);
			gtk_tree_path_free(p);
			return;
		}
	}
}

static void on_read(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	g_autoptr(GError) e = NULL;
	g_autoptr(GPtrArray) a = g_task_propagate_pointer(G_TASK(r), &e);
	if (g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return;
	gtk_list_store_clear(store);
	for (guint n = 0; a && n < a->len; n++) {
		Item *i = a->pdata[n];
		g_autofree char *name = g_filename_display_name(i->raw), *when = when_words(i->mtime);
		g_autofree char *size = i->dir || i->link ? g_strdup("--") : g_format_size((guint64)i->size);
		g_autofree char *fold = g_utf8_collate_key_for_filename(name, -1), *k = g_strconcat(i->dir ? "0" : "1", fold, NULL);
		g_autoptr(GIcon) ic = icon_for(i);
		gtk_list_store_insert_with_values(store, NULL, -1, C_ICON, ic, C_NAME, name, C_WHEN, when, C_SIZE, size, C_NOW,
						  i->now == 2 ? _("Not on this Mac") : i->now ? _("Changed since") : "", C_RAW, i->raw, C_DIR, i->dir,
						  C_BYTES, i->dir ? (gint64)-1 : i->size, C_TIME, i->mtime, C_KEY, k, -1);
	}
	gboolean none = !a || !a->len;
	gtk_label_set_text(GTK_LABEL(empty), e ? _("This folder can’t be read.") : _("Nothing in this folder."));
	gtk_stack_set_visible_child_name(GTK_STACK(stack), none ? "empty" : "list");
	if (find) {
		select_name(find);
		g_clear_pointer(&find, g_free);
	}
}

static void refill(void)
{
	if (!browse || !snap)
		return;
	if (reading) {
		g_cancellable_cancel(reading);
		g_object_unref(reading);
	}
	reading = g_cancellable_new();
	Read *r = g_new0(Read, 1);
	r->dir = browse_path(browse, snap, rel);
	r->home = g_build_filename(g_get_home_dir(), rel, NULL);
	r->hidden = hidden;
	GTask *t = g_task_new(NULL, reading, on_read, NULL);
	g_task_set_task_data(t, r, read_free);
	g_task_run_in_thread(t, read_folder);
	g_object_unref(t);
	g_autofree char *shown = g_filename_display_name(rel), *w = NULL;
	g_auto(GStrv) parts = g_strsplit(shown, "/", -1);
	w = *rel ? g_strjoinv("  ›  ", parts) : NULL;
	g_autofree char *full = w ? g_strconcat(_("Home"), "  ›  ", w, NULL) : g_strdup(_("Home"));
	gtk_label_set_text(GTK_LABEL(where), full);
	gtk_widget_set_sensitive(b_up, *rel != 0);
}

/* ---- the preview ---- */

static void preview_clear(void)
{
	gtk_widget_hide(pre_text_sw);
	gtk_image_clear(GTK_IMAGE(pre_pic));
	gtk_label_set_text(GTK_LABEL(pre_name), "");
	gtk_label_set_text(GTK_LABEL(pre_info), "");
}

static gboolean preview_now(gpointer u)
{
	(void)u;
	preview_wait = 0;
	preview_clear();
	GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
	int n = gtk_tree_selection_count_selected_rows(sel);
	gtk_widget_set_sensitive(b_restore, n > 0);
	if (n != 1) {
		g_autofree char *t = n ? g_strdup_printf(P_("%d item", "%d items", n), n) : g_strdup("");
		gtk_label_set_text(GTK_LABEL(pre_name), t);
		return G_SOURCE_REMOVE;
	}
	GList *rows = gtk_tree_selection_get_selected_rows(sel, NULL);
	GtkTreeIter it;
	g_autofree char *raw = NULL, *name = NULL, *when = NULL, *size = NULL, *now = NULL;
	gboolean dir;
	gint64 bytes;
	g_autoptr(GIcon) ic = NULL;
	gtk_tree_model_get_iter(GTK_TREE_MODEL(store), &it, rows->data);
	g_list_free_full(rows, (GDestroyNotify)gtk_tree_path_free);
	gtk_tree_model_get(GTK_TREE_MODEL(store), &it, C_RAW, &raw, C_NAME, &name, C_WHEN, &when, C_SIZE, &size, C_NOW, &now, C_DIR, &dir,
			   C_BYTES, &bytes, C_ICON, &ic, -1);
	g_autofree char *r = path_of(raw), *p = browse_path(browse, snap, r), *type = g_content_type_guess(p, NULL, 0, NULL);
	g_autofree char *info = dir ? g_strdup(when) : g_strdup_printf("%s\n%s%s%s", size, when, *now ? "\n" : "", now);
	gtk_label_set_text(GTK_LABEL(pre_name), name);
	gtk_label_set_text(GTK_LABEL(pre_info), info);
	/* (only a file is opened: a named pipe would keep the window waiting until somebody writes in it) */
	GStatBuf st;
	gboolean file = !g_stat(p, &st) && S_ISREG(st.st_mode);
	GdkPixbuf *pic = NULL;
	if (file && g_content_type_is_a(type, "image/*") && bytes < 12 << 20)
		pic = gdk_pixbuf_new_from_file_at_size(p, 200, 170, NULL);
	if (pic) {
		gtk_image_set_from_pixbuf(GTK_IMAGE(pre_pic), pic);
		g_object_unref(pic);
		return G_SOURCE_REMOVE;
	}
	gtk_image_set_from_gicon(GTK_IMAGE(pre_pic), ic, GTK_ICON_SIZE_DIALOG);
	gtk_image_set_pixel_size(GTK_IMAGE(pre_pic), 64);
	if (file && (g_content_type_is_a(type, "text/plain") || !bytes)) {
		char b[4097];
		FILE *f = g_fopen(p, "re");
		size_t got = f ? fread(b, 1, sizeof b - 1, f) : 0;
		if (f)
			fclose(f);
		const char *end = b;
		if (got && !memchr(b, 0, got) && (g_utf8_validate(b, (gssize)got, &end) || b + got - end < 4)) {
			gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(pre_text)), b, (int)(end - b));
			gtk_widget_show(pre_text_sw);
		}
	}
	return G_SOURCE_REMOVE;
}

static void on_chosen(GtkTreeSelection *s, gpointer u)
{
	(void)s; (void)u;
	if (preview_wait)
		g_source_remove(preview_wait);
	preview_wait = g_timeout_add(120, preview_now, NULL);
	toolbar_browse(TRUE);
}

/* ---- moving about ---- */

void look_go(const char *to)
{
	char *r = g_strdup(to);
	g_free(rel);
	rel = r;
	refill();
}

void look_up(void)
{
	if (!rel || !*rel)
		return;
	const char *slash = strrchr(rel, '/');
	g_free(find);
	find = g_strdup(slash ? slash + 1 : rel);
	g_autofree char *up = slash ? g_strndup(rel, (gsize)(slash - rel)) : g_strdup("");
	look_go(up);
}

void look_find(const char *path)
{
	const char *slash = strrchr(path, '/');
	g_free(find);
	find = g_strdup(slash ? slash + 1 : path);
	g_autofree char *up = slash ? g_strndup(path, (gsize)(slash - path)) : g_strdup("");
	look_go(up);
}

/* Another date: the same folder, and the same thing chosen, if they were there then */
void look_open(const char *name)
{
	if (!rel)
		rel = g_strdup("");
	if (!find) {
		g_autoptr(GPtrArray) c = chosen();
		if (c->len == 1)
			find = g_path_get_basename(c->pdata[0]);
	}
	g_free(snap);
	snap = g_strdup(name);
	while (browse && *rel) {
		g_autofree char *p = browse_path(browse, snap, rel);
		if (g_file_test(p, G_FILE_TEST_IS_DIR))
			break;
		char *slash = strrchr(rel, '/');
		*(slash ? slash : rel) = 0;
	}
	refill();
}

void look_session(Browse *b)
{
	browse = b;
	if (!b) {
		if (reading)
			g_cancellable_cancel(reading);
		g_clear_object(&reading);
		if (preview_wait)
			g_source_remove(preview_wait);
		preview_wait = 0;
		g_clear_pointer(&snap, g_free);
		gtk_list_store_clear(store);
		preview_clear();
	}
}

void look_hidden(gboolean show)
{
	hidden = show;
	refill();
}

static void on_row(GtkTreeView *t, GtkTreePath *p, GtkTreeViewColumn *c, gpointer u)
{
	(void)t; (void)c; (void)u;
	GtkTreeIter it;
	g_autofree char *raw = NULL;
	gboolean dir;
	gtk_tree_model_get_iter(GTK_TREE_MODEL(store), &it, p);
	gtk_tree_model_get(GTK_TREE_MODEL(store), &it, C_RAW, &raw, C_DIR, &dir, -1);
	if (dir) {
		g_autofree char *to = path_of(raw);
		look_go(to);
	} else {
		look_restore(FALSE);
	}
}

/* ---- restoring, one at a time, asking where something's in the way ---- */

typedef struct {
	char *snap, *to;                /* to: another folder, or NULL: where it was */
	GPtrArray *what;
	guint at;
	int policy;                     /* 0 ask, 1 keep both, 2 replace */
	gboolean anyway;
	char *last;                     /* where the last one went */
	int done;
} Restore;

/* What's under way, so that closing the window, which ends this program, doesn't stop it unnoticed */
static int restoring;                   /* 1: something's being restored; 2: everything, over what's here */
static int engine_pid;                  /* once it has begun, and things change: it's this person's own by then, and can be told to stop */
static gboolean asking, closing;

static void restore_line(const char *line)
{
	if (g_str_has_prefix(line, "begun "))
		engine_pid = atoi(line + 6);
}

/* It has ended, one way or the other. TRUE: the window was only waiting for that */
static gboolean restore_ended(void)
{
	restoring = engine_pid = 0;
	if (asking)
		ask_withdraw();
	return closing;
}

gboolean look_closing(void)
{
	static const char *const stop[] = {N_("Stop"), NULL};
	if (!restoring || asking || closing)
		return restoring != 0;
	asking = TRUE;
	int a = ask_or(_("Keep Restoring"), _("Your files are still being restored."), restoring == 2 && engine_pid ?
		       _("If you stop now, some will be from the backup and some will be as they were. What was replaced is in your home folder, "
			 "in the folder whose name starts with “Before Restoring”.") :
		       _("If you stop now, what isn’t back yet won’t be. Nothing else has changed."), stop, TRUE);
	asking = FALSE;
	if (a != 1)
		return TRUE;
	if (!restoring || !engine_pid)          /* (it has ended; or it hasn't begun, and won't with nobody waiting for it) */
		return FALSE;
	closing = TRUE;
	kill(engine_pid, SIGTERM);
	say_status(_("Stopping…"));
	return TRUE;
}

static void restore_next(Restore *r);

static void restore_free(Restore *r)
{
	g_free(r->snap);
	g_free(r->to);
	g_free(r->last);
	g_ptr_array_unref(r->what);
	g_free(r);
}

static void on_restore_line(const char *line, gpointer u)
{
	(void)u;
	restore_line(line);
}

static void on_restored(int st, const char *out, const char *err, gpointer u)
{
	Restore *r = u;
	if (restore_ended()) {
		restore_free(r);
		gtk_widget_destroy(GTK_WIDGET(win));
		return;
	}
	const char *path = r->what->pdata[r->at];
	g_autofree char *base = g_path_get_basename(path), *name = g_filename_display_name(base);
	if (st == 6) {
		static const char *const three[] = {N_("Replace"), N_("Keep Both"), NULL};
		g_autofree char *q = g_strdup_printf(_("“%s” is already on this Mac."), name);
		int a = ask(q, _("Keep both, and the one from the backup has its date in its name; or replace the one that’s here now, which goes in the Trash."),
			    three, FALSE);
		if (a == GTK_RESPONSE_CANCEL) {
			say_status(NULL);
			restore_free(r);
			return;
		}
		r->policy = a == 1 ? 2 : 1;
		restore_next(r);
		return;
	}
	if (st == 7) {
		static const char *const one[] = {N_("Restore It Anyway"), NULL};
		g_autofree char *q = g_strdup_printf(_("“%s” is damaged in this backup."), name);
		if (ask(q, _("What’s on the backup disk isn’t what was copied to it. An earlier or later date may have a good one."), one, TRUE) == 1) {
			r->anyway = TRUE;
			restore_next(r);
			return;
		}
		say_status(NULL);
		restore_free(r);
		return;
	}
	const char *kept = strstr(out, "\nkept "), *part = strstr(out, "\nrestored ");
	if (st == 10 && kept && part) {     /* (some of it, so it's beside the one that's here) */
		g_autofree char *miss = missing_words(out), *file = g_strndup(part + 10, strcspn(part + 10, "\n"));
		name_unescape(file);
		g_autofree char *as = g_filename_display_basename(file), *q = g_strdup_printf(_("“%s” wasn’t replaced."), name);
		g_autofree char *why = g_strdup_printf(_("Not all of it could be read from the backup, so the one on this Mac was left as it is. What could be read is "
			"beside it, as “%s”.\n\nThese couldn’t be read by your account:\n\n%s"), as, miss ? miss : reason(err));
		static const char *const bin[] = {N_("Move the Partial Copy to the Trash"), NULL};
		if (ask_or(_("Keep Both"), q, why, bin, TRUE) == 1) {
			g_autoptr(GFile) f = g_file_new_for_path(file);
			g_autoptr(GError) e = NULL;
			if (!g_file_trash(f, NULL, &e))
				tell(_("The partial copy couldn’t be moved to the Trash."), e->message);
			say_status(NULL);
			r->at++;
			r->policy = 0;
			r->anyway = FALSE;
			if (r->at < r->what->len) {
				restore_next(r);
				return;
			}
			restore_free(r);
			refill();
			return;
		}
	} else if (st == 10) {          /* (it's there, but for some of it) */
		g_autofree char *miss = missing_words(out), *q = g_strdup_printf(_("“%s” is back, but not all of it."), name);
		g_autofree char *why = g_strdup_printf(_("These couldn’t be read from the backup by your account:\n\n%s"), miss ? miss : reason(err));
		tell(q, why);
	} else if (st == 11) {
		g_autofree char *who = g_strdup(browse && browse_unlinked(browse) ? browse_unlinked(browse) : NULL);
		say_status(NULL);
		restore_free(r);
		if (who)
			offer_link(who);
		return;
	} else if (st) {
		g_autofree char *q = g_strdup_printf(_("“%s” couldn’t be restored."), name), *why = restore_reason(st, out, err);
		say_status(NULL);
		tell(q, why);
		restore_free(r);
		return;
	}
	const char *where_ = strstr(out, "restored ");
	if (where_) {
		g_free(r->last);
		r->last = g_strndup(where_ + 9, strcspn(where_ + 9, "\n"));
		name_unescape(r->last);
	}
	r->done++;
	r->at++;
	r->policy = 0;
	r->anyway = FALSE;
	if (r->at < r->what->len) {
		restore_next(r);
		return;
	}
	g_autofree char *dir = r->last ? g_path_get_dirname(r->last) : g_strdup(""), *dn = g_filename_display_basename(dir);
	gboolean home = !strcmp(dir, g_get_home_dir());
	g_autofree char *as = r->last ? g_filename_display_basename(r->last) : g_strdup(name);     /* (kept beside another: its new name) */
	int k = r->done;
	g_autofree char *msg = k == 1 ? (home ? g_strdup_printf(_("“%s” is back, in your home folder."), as) : g_strdup_printf(_("“%s” is back, in %s."), as, dn))
		: home ? g_strdup_printf(P_("%d item is back, in your home folder.", "%d items are back, in your home folder.", k), k)
		       : g_strdup_printf(P_("%d item is back, in %s.", "%d items are back, in %s.", k), k, dn);
	say_status(msg);
	restore_free(r);
	refill();
}

static void restore_next(Restore *r)
{
	const char *a[10];
	int n = 0;
	a[n++] = "restore";
	if (r->to) {
		a[n++] = "--to";
		a[n++] = r->to;
	}
	if (r->policy)
		a[n++] = r->policy == 1 ? "--keep-both" : "--replace";
	if (r->anyway)
		a[n++] = "--anyway";
	a[n++] = r->snap;
	a[n++] = "--";
	a[n++] = r->what->pdata[r->at];
	a[n] = NULL;
	g_autofree char *base = g_path_get_basename(r->what->pdata[r->at]), *name = g_filename_display_name(base);
	g_autofree char *m = g_strdup_printf(_("Restoring “%s”…"), name);
	say_status(m);
	restoring = 1;
	engine_ask(TRUE, a, on_restore_line, on_restored, r);
}

static char *choose_folder(const char *title, const char *yes)
{
	GtkWidget *d = gtk_file_chooser_dialog_new(title, win, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, _("_Cancel"), GTK_RESPONSE_CANCEL, yes,
						   GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), g_get_home_dir());
	char *f = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	return f;
}

void look_restore(gboolean elsewhere)
{
	if (!snap)
		return;
	GPtrArray *what = chosen();
	char *to = NULL;
	if (!what->len || (elsewhere && !(to = choose_folder(_("Restore To"), _("Restore Here"))))) {
		g_ptr_array_unref(what);
		return;
	}
	Restore *r = g_new0(Restore, 1);
	r->snap = g_strdup(snap);
	r->to = to;
	r->what = what;
	restore_next(r);
}

static void on_all_line(const char *line, gpointer u)
{
	(void)u;
	restore_line(line);
	if (g_str_has_prefix(line, "progress ") && !closing) {
		g_autofree char *m = g_strdup_printf(_("Restoring your home folder: %d%%"), (int)(g_ascii_strtod(line + 9, NULL) * 100));
		say_status(m);
	}
}

static void on_all_done(int st, const char *out, const char *err, gpointer u)     /* u: it went into another folder */
{
	gboolean last = restore_ended();
	say_status(NULL);
	const char *a = strstr(out, "aside ");
	g_autofree char *aside = a ? g_strndup(a + 6, strcspn(a + 6, "\n")) : NULL, *an = aside ? g_filename_display_basename(aside) : NULL;
	if (st && st != 10) {
		g_autofree char *why = st == 3 ? g_strdup(_("It was stopped.")) : restore_reason(st, out, err);
		g_autofree char *so = an ? g_strdup_printf(_("%s\n\nWhat was replaced before it stopped is in the folder “%s” in your home folder. Choose Restore "
							     "Everything again to finish."), why, an) : NULL;
		tell(st == 7 ? _("Some files in this backup are damaged.") : strstr(out, "need ") ? _("Your home folder wasn’t restored.") :
		     _("Your home folder wasn’t all restored."),
		     st == 7 ? _("Nothing was restored. Choose another date, or restore the folders you need one by one.") : so ? so : why);
		if (last)
			gtk_widget_destroy(GTK_WIDGET(win));
		else
			refill();
		return;
	}
	g_autofree char *more = an ? g_strdup_printf(_("What was replaced is in the folder “%s” in your home folder. Log out and in again to use the "
						     "settings that came back."), an)
				   : g_strdup(_("Log out and in again to use any settings that came back."));
	/* Into another folder: nothing in the home folder has changed, so it's where it is that matters. */
	const char *r = u && !an ? strstr(out, "restored ") : NULL;
	if (r) {
		g_autofree char *at = g_strndup(r + 9, strcspn(r + 9, "\n"));
		name_unescape(at);
		g_autofree char *name = g_filename_display_basename(at), *dir = g_path_get_dirname(at), *in = g_filename_display_basename(dir);
		g_free(more);
		more = g_strdup_printf(_("It’s in the folder “%s”, in “%s”. Nothing else has changed."), name, in);
	}
	g_autofree char *miss = st == 10 ? missing_words(out) : NULL;
	g_autofree char *all = miss ? g_strdup_printf(_("These couldn’t be read from the backup by your account, or couldn’t be put back:\n\n%s\n\n%s"), miss, more) : NULL;
	tell(st == 10 ? _("Your home folder is restored, but not all of it.") : r ? _("A copy of your home folder is ready.") : _("Your home folder is restored."),
	     all ? all : more);
	if (last)
		gtk_widget_destroy(GTK_WIDGET(win));
	else
		refill();
}

void look_restore_all(void)
{
	if (!snap)
		return;
	static const char *const two[] = {N_("Put Everything Back"), N_("Into Another Folder…"), NULL};
	int a = ask(_("Restore all of your home folder from this date?"),
		    _("Everything can go back where it was: what’s changed since is replaced, and kept in a folder of its own; what’s new since stays. "
		    "Or it can go into another folder, for you to look through."), two, FALSE);
	if (a == GTK_RESPONSE_CANCEL)
		return;
	g_autofree char *to = a == 2 ? choose_folder(_("Restore Everything To"), _("Restore Here")) : NULL;
	if (a == 2 && !to)
		return;
	const char *back[] = {"restore", snap, ".", "--merge", NULL}, *into[] = {"restore", snap, ".", "--to", to, NULL};
	say_status(_("Checking the backup…"));
	restoring = a == 2 ? 1 : 2;
	engine_ask(TRUE, a == 2 ? into : back, on_all_line, on_all_done, GINT_TO_POINTER(a == 2));
}

/* (for the tests: the names, in the order they're shown) */
void look_say(void)
{
	GtkTreeIter it;
	g_autoptr(GString) s = g_string_new("list:");
	for (gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(store), &it); ok; ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(store), &it)) {
		g_autofree char *raw = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(store), &it, C_RAW, &raw, -1);
		g_string_append_printf(s, " %s", raw);
	}
	g_printerr("%s\n", s->str);
}

/* ---- the page ---- */

/* (GTK would compare the keys as if they were words, and they're made to be compared byte for byte) */
static gint by_key(GtkTreeModel *m, GtkTreeIter *a, GtkTreeIter *b, gpointer u)
{
	(void)u;
	g_autofree char *x = NULL, *y = NULL;
	gtk_tree_model_get(m, a, C_KEY, &x, -1);
	gtk_tree_model_get(m, b, C_KEY, &y, -1);
	return g_strcmp0(x, y);
}

static void column(const char *title, int text, int width, gboolean expand, int sort)
{
	GtkTreeViewColumn *c = gtk_tree_view_column_new();
	gtk_tree_view_column_set_title(c, title);
	if (text == C_NAME) {
		GtkCellRenderer *i = gtk_cell_renderer_pixbuf_new();
		gtk_tree_view_column_pack_start(c, i, FALSE);
		gtk_tree_view_column_add_attribute(c, i, "gicon", C_ICON);
	}
	GtkCellRenderer *r = gtk_cell_renderer_text_new();
	g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, "xalign", text == C_SIZE ? 1.0 : 0.0, NULL);
	gtk_tree_view_column_pack_start(c, r, TRUE);
	gtk_tree_view_column_add_attribute(c, r, "text", text);
	gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
	gtk_tree_view_column_set_fixed_width(c, width);
	gtk_tree_view_column_set_expand(c, expand);
	gtk_tree_view_column_set_resizable(c, TRUE);
	if (sort >= 0)
		gtk_tree_view_column_set_sort_column_id(c, sort);
	gtk_tree_view_append_column(GTK_TREE_VIEW(list), c);
}

GtkWidget *look_new(void)
{
	store = gtk_list_store_new(N_COLS, G_TYPE_ICON, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN,
				   G_TYPE_INT64, G_TYPE_INT64, G_TYPE_STRING);
	gtk_tree_sortable_set_sort_func(GTK_TREE_SORTABLE(store), C_KEY, by_key, NULL, NULL);
	gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(store), C_KEY, GTK_SORT_ASCENDING);
	list = gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));
	gtk_tree_view_set_enable_search(GTK_TREE_VIEW(list), TRUE);
	gtk_tree_view_set_search_column(GTK_TREE_VIEW(list), C_NAME);
	column(_("Name"), C_NAME, 180, TRUE, C_KEY);
	column(_("Date Modified"), C_WHEN, 150, FALSE, C_TIME);
	column(_("Size"), C_SIZE, 72, FALSE, C_BYTES);
	column(_("Now"), C_NOW, 124, FALSE, -1);
	GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(list));
	gtk_tree_selection_set_mode(sel, GTK_SELECTION_MULTIPLE);
	g_signal_connect(sel, "changed", G_CALLBACK(on_chosen), NULL);
	g_signal_connect(list, "row-activated", G_CALLBACK(on_row), NULL);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(sw), list);

	GtkWidget *path = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	add_class(path, "bk-path");
	b_up = gtk_button_new_from_icon_name("go-up-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_widget_set_tooltip_text(b_up, _("The folder this one is in"));
	gtk_button_set_relief(GTK_BUTTON(b_up), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(b_up, FALSE);
	g_signal_connect(b_up, "clicked", G_CALLBACK(look_up), NULL);
	where = label("", "bk-where", FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(where), PANGO_ELLIPSIZE_START);
	gtk_box_pack_start(GTK_BOX(path), b_up, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(path), where, TRUE, TRUE, 0);

	stack = gtk_stack_new();
	add_class(stack, "g4-content");
	gtk_stack_add_named(GTK_STACK(stack), sw, "list");
	empty = label("", "bk-dim", TRUE);
	gtk_widget_set_halign(empty, GTK_ALIGN_CENTER);
	gtk_stack_add_named(GTK_STACK(stack), empty, "empty");
	GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(left), path, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(left), stack, TRUE, TRUE, 0);

	pre_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	add_class(pre_box, "bk-preview");
	gtk_widget_set_size_request(pre_box, 224, -1);
	pre_pic = gtk_image_new();
	gtk_widget_set_size_request(pre_pic, 200, 90);
	pre_name = label("", "bk-name", TRUE);
	gtk_label_set_line_wrap_mode(GTK_LABEL(pre_name), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_lines(GTK_LABEL(pre_name), 3);
	gtk_label_set_ellipsize(GTK_LABEL(pre_name), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars(GTK_LABEL(pre_name), 22);
	pre_info = label("", "bk-dim", TRUE);
	pre_text = gtk_text_view_new();
	gtk_text_view_set_editable(GTK_TEXT_VIEW(pre_text), FALSE);
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(pre_text), FALSE);
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(pre_text), GTK_WRAP_WORD_CHAR);
	add_class(pre_text, "bk-words");
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(pre_text), 8);
	gtk_text_view_set_right_margin(GTK_TEXT_VIEW(pre_text), 8);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(pre_text), 6);
	pre_text_sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(pre_text_sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(pre_text_sw), GTK_SHADOW_IN);
	gtk_container_add(GTK_CONTAINER(pre_text_sw), pre_text);
	gtk_widget_show(pre_text);
	gtk_widget_set_no_show_all(pre_text_sw, TRUE);
	b_restore = gtk_button_new_with_label(_("Restore"));
	add_class(b_restore, "suggested-action");
	gtk_widget_set_sensitive(b_restore, FALSE);
	g_signal_connect_swapped(b_restore, "clicked", G_CALLBACK(look_restore), GINT_TO_POINTER(FALSE));
	gtk_box_pack_start(GTK_BOX(pre_box), pre_pic, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(pre_box), pre_name, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(pre_box), pre_info, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(pre_box), pre_text_sw, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(pre_box), b_restore, FALSE, FALSE, 0);

	page = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_pack_start(GTK_BOX(page), left, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(page), pre_box, FALSE, FALSE, 0);
	return page;
}
