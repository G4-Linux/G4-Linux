/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Notes' window: the folders on the left, the folder's notes in the middle (pinned
 * first), and the note on the right, with a toolbar over them; or,
 * in the gallery, the folder's notes as cards, a note opening across the window. A
 * note is saved a moment after each change, and when another is chosen or Notes
 * closes. */
#include "notes.h"
#define G4MENU_OWN_KEYS   /* (on_key reads them: Command or Control) */
#include "g4menu.h"
#include "g4glass.h"
#include "g4frame.h"
#include "g4print.h"
#include "g4rows.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
	GtkWindow *win;
	GtkWidget *side, *outer, *inner;
	GtkWidget *folders, *notes, *list_stack, *list_empty;
	GtkWidget *search, *date, *editor, *editor_stack, *unread;
	GtkWidget *b_sidebar, *b_delete, *b_new, *b_style, *b_check, *b_picture, *b_table, *b_share;
	GtkWidget *b_list, *b_gallery, *main_stack, *gallery;
	gint64 folder;          /* the folder shown, or FOLDER_DELETED */
	gint64 note;            /* the note shown, or 0 */
	gboolean dirty, filling, sidebar;
	gboolean as_gallery;    /* the notes as cards (View > as Gallery) */
	gboolean opened;        /* ...and one of them open across the window */
	char *listed;           /* the words that the list was made with */
	int day;                /* ...and on which day: "Yesterday" is another one tomorrow */
	gboolean clicked;       /* a note was chosen in the list since the last letter in the search field */
	guint save_id;
	Sort sort;
	G4Rows rows, cards;     /* (filled when they're seen) */
	G4Click clicks;         /* on a row while the list is made again */
} Win;

static Win w;

#define FRAME_ROW 38            /* the toolbar's row, which the window's lights share (g4frame.h) */
#define FRAME_LIGHTS 74         /* ...and the room they take at its left */
GtkApplication *notes_app;

static void show_note(gint64 id);
static void fill_notes(gint64 select);
static void list_notes(gint64 select, gboolean stays);
static void fill_gallery(void);
static void set_view(gboolean gallery, gboolean opened);
static void update_buttons(void);
static void fill_folders(void);
static void menus_note(void);
static void menus_undo(void);

/* ---- Small things ---- */

static void set_id(gpointer obj, gint64 id)
{
	gint64 *p = g_new(gint64, 1);
	*p = id;
	g_object_set_data_full(G_OBJECT(obj), "notes-id", p, g_free);
}

static gint64 get_id(gpointer obj)
{
	gint64 *p = obj ? g_object_get_data(G_OBJECT(obj), "notes-id") : NULL;
	return p ? *p : 0;
}

static void add_class(GtkWidget *wd, const char *c) { gtk_style_context_add_class(gtk_widget_get_style_context(wd), c); }

static void tell(const char *what, const char *why)
{
	GtkWidget *m = gtk_message_dialog_new(w.win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					      GTK_MESSAGE_WARNING, GTK_BUTTONS_OK, "%s", what);
	if (why)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", why);
	gtk_window_set_title(GTK_WINDOW(m), _("Notes"));
	gtk_dialog_run(GTK_DIALOG(m));
	gtk_widget_destroy(m);
}

static gboolean confirm(const char *what, const char *why, const char *yes, int normally)
{
	GtkWidget *m = gtk_message_dialog_new(w.win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					      GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", what);
	if (why)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", why);
	gtk_window_set_title(GTK_WINDOW(m), _("Notes"));
	gtk_dialog_add_button(GTK_DIALOG(m), _("_Cancel"), GTK_RESPONSE_CANCEL);
	GtkWidget *b = gtk_dialog_add_button(GTK_DIALOG(m), yes, GTK_RESPONSE_ACCEPT);
	add_class(b, "destructive-action");
	gtk_dialog_set_default_response(GTK_DIALOG(m), normally);
	int r = gtk_dialog_run(GTK_DIALOG(m));
	gtk_widget_destroy(m);
	return r == GTK_RESPONSE_ACCEPT;
}

/* A name asked for (a folder's), or NULL. */
static char *ask_name(const char *title, const char *label, const char *initial, const char *ok)
{
	GtkWidget *d = gtk_dialog_new_with_buttons(title, w.win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
						   _("_Cancel"), GTK_RESPONSE_CANCEL, ok, GTK_RESPONSE_ACCEPT, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_container_set_border_width(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(d))), 14);   /* (round the buttons too) */
	gtk_box_set_spacing(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), 12);
	GtkWidget *l = gtk_label_new(label);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	GtkWidget *e = gtk_entry_new();
	gtk_entry_set_text(GTK_ENTRY(e), initial);
	gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
	gtk_entry_set_width_chars(GTK_ENTRY(e), 28);
	gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), e, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(d))), box);
	gtk_widget_show_all(box);
	char *out = NULL;
	if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
		out = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(e))));
		if (!*out)
			g_clear_pointer(&out, g_free);
	}
	gtk_widget_destroy(d);
	return out;
}

/* When a note was last changed, as the list says it: the time today, "Yesterday",
 * the day this past week, else the date. */
static char *short_date(gint64 t)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(t);
	g_autoptr(GDateTime) n = g_date_time_new_now_local();
	if (!d || !n)
		return g_strdup("");
	int days = g_date_time_get_day_of_year(n) - g_date_time_get_day_of_year(d) +
		   (g_date_time_get_year(n) - g_date_time_get_year(d)) * 365;
	if (days <= 0)
		return g4_date(d, G4_TIME);
	if (days == 1)
		return g_strdup(_("Yesterday"));
	if (days < 7)
		return g_date_time_format(d, "%A");
	return g_date_time_format(d, "%x");
}

static int this_day(void)
{
	g_autoptr(GDateTime) n = g_date_time_new_now_local();
	return n ? g_date_time_get_year(n) * 366 + g_date_time_get_day_of_year(n) : 0;
}

static char *long_date(gint64 t)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(t);
	g_autofree char *day = g4_date(d, G4_DAY_YEAR), *at = g4_date(d, G4_TIME);
	/* TR: a day and a time: "22 December 2026 at 3:05 PM" */
	return d ? g_strdup_printf(_("%s at %s"), day, at) : g_strdup("");
}

static gboolean searching(void) { return *gtk_entry_get_text(GTK_ENTRY(w.search)) != 0; }

/* The search field tells of what was typed a moment after the last letter. Until then the list and the note shown are still the old ones: whatever is
 * done to the note shown calls search_now() first, so that it's done to what was searched for. A note that's being typed into, or that was clicked
 * meanwhile, is the one that's meant, and stays. */
static gboolean search_waits(void)
{
	return !w.filling && strcmp(w.listed ? w.listed : "", gtk_entry_get_text(GTK_ENTRY(w.search)));
}

static gboolean typing_in_note(void)
{
	GtkWidget *f = gtk_window_get_focus(w.win);
	return w.note && f && (f == w.editor || gtk_widget_is_ancestor(f, w.editor));   /* (or in a table's cell) */
}

static void search_run(void)
{
	gboolean typing = typing_in_note();
	if (w.opened && !typing)
		set_view(TRUE, FALSE);
	list_notes(w.clicked ? w.note : searching() ? -1 : 0, typing || (w.clicked && !w.as_gallery));
}

static void search_now(void)
{
	if (search_waits() && !w.clicked)
		search_run();
}

/* ---- Settings: ~/.config/g4linux/notes.ini ---- */

static int set_w = 900, set_h = 600, set_side = 170, set_list = 250;
static gint64 set_folder = FOLDER_NOTES, set_note;

static char *settings_path(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "notes.ini", NULL); }

static void get_int(GKeyFile *k, const char *key, int lo, int hi, int *out)
{
	GError *e = NULL;
	int v = g_key_file_get_integer(k, "Notes", key, &e);
	if (!e && v >= lo && v <= hi)
		*out = v;
	g_clear_error(&e);
}

static void settings_load(void)
{
	g_autofree char *path = settings_path();
	g_autoptr(GKeyFile) k = g_key_file_new();
	w.sidebar = TRUE;
	w.sort = SORT_EDITED;
	if (!g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL))
		return;
	int sort = w.sort, side = 1;
	get_int(k, "width", 400, 4000, &set_w);
	get_int(k, "height", 300, 4000, &set_h);
	get_int(k, "folders-width", 100, 600, &set_side);
	get_int(k, "list-width", 150, 800, &set_list);
	get_int(k, "sort", 0, 2, &sort);
	get_int(k, "show-folders", 0, 1, &side);
	int gallery = 0;
	get_int(k, "gallery", 0, 1, &gallery);
	w.as_gallery = gallery;
	w.sort = sort;
	w.sidebar = side;
	set_folder = g_key_file_get_int64(k, "Notes", "folder", NULL);
	set_note = g_key_file_get_int64(k, "Notes", "note", NULL);
	if (!set_folder)
		set_folder = FOLDER_NOTES;
}

static void settings_save(void)
{
	g_autofree char *path = settings_path();
	g_autofree char *dir = g_path_get_dirname(path);
	g_mkdir_with_parents(dir, 0700);
	g_autoptr(GKeyFile) k = g_key_file_new();
	int ww, hh;
	gtk_window_get_size(w.win, &ww, &hh);
	g_key_file_set_integer(k, "Notes", "width", ww);
	g_key_file_set_integer(k, "Notes", "height", hh);
	if (w.sidebar)
		g_key_file_set_integer(k, "Notes", "folders-width", gtk_paned_get_position(GTK_PANED(w.outer)));
	else
		g_key_file_set_integer(k, "Notes", "folders-width", set_side);
	g_key_file_set_integer(k, "Notes", "list-width", gtk_paned_get_position(GTK_PANED(w.inner)));
	g_key_file_set_integer(k, "Notes", "sort", w.sort);
	g_key_file_set_integer(k, "Notes", "show-folders", w.sidebar);
	g_key_file_set_integer(k, "Notes", "gallery", w.as_gallery);
	g_key_file_set_int64(k, "Notes", "folder", w.folder);
	g_key_file_set_int64(k, "Notes", "note", w.note);
	g_key_file_save_to_file(k, path, NULL);
}

/* ---- Pictures in the list and on the cards: made once they're seen ---- */

typedef struct {
	GtkWidget *wd;          /* what shows it, and is told when it's there */
	char *name;
	int size;
} Thumb;

static GQueue thumbs = G_QUEUE_INIT;
static guint thumbs_id;

static void thumb_free(Thumb *t)
{
	g_free(t->name);
	g_free(t);
}

static void thumb_gone(gpointer t, GObject *wd)
{
	(void)wd;
	g_queue_remove(&thumbs, t);
	thumb_free(t);
}

static gboolean thumbs_next(gpointer u)
{
	(void)u;
	Thumb *t = g_queue_pop_head(&thumbs);
	if (t) {
		GdkPixbuf *p = picture_thumbnail(t->name, t->size, TRUE);
		g_object_weak_unref(G_OBJECT(t->wd), thumb_gone, t);
		if (p) {
			g_object_set_data_full(G_OBJECT(t->wd), "thumb", p, g_object_unref);
			gtk_widget_queue_draw(t->wd);
		}
		thumb_free(t);
	}
	if (thumbs.head)
		return G_SOURCE_CONTINUE;
	thumbs_id = 0;
	return G_SOURCE_REMOVE;
}

/* The picture NAME, SIZE square, if it's there; else it comes, and the widget is drawn again. */
static GdkPixbuf *thumb_of(GtkWidget *wd, const char *name, int size)
{
	GdkPixbuf *p = g_object_get_data(G_OBJECT(wd), "thumb");
	if (p || g_object_get_data(G_OBJECT(wd), "thumb-asked"))
		return p;
	if ((p = picture_thumbnail(name, size, FALSE))) {
		g_object_set_data_full(G_OBJECT(wd), "thumb", p, g_object_unref);
		return p;
	}
	g_object_set_data(G_OBJECT(wd), "thumb-asked", GINT_TO_POINTER(1));
	Thumb *t = g_new0(Thumb, 1);
	t->wd = wd;
	t->name = g_strdup(name);
	t->size = size;
	g_object_weak_ref(G_OBJECT(wd), thumb_gone, t);
	g_queue_push_tail(&thumbs, t);
	if (!thumbs_id)
		thumbs_id = g_idle_add_full(GDK_PRIORITY_REDRAW + 10, thumbs_next, NULL, NULL);
	return NULL;
}

/* In a row: drawn over its place. Given to the image itself, each would have the whole list laid out again. */
static gboolean on_thumb_draw(GtkWidget *wd, cairo_t *cr, gpointer name)
{
	GdkPixbuf *p = thumb_of(wd, name, 40);
	if (!p)
		return FALSE;
	gdk_cairo_set_source_pixbuf(cr, p, (gtk_widget_get_allocated_width(wd) - gdk_pixbuf_get_width(p)) / 2,
	                            (gtk_widget_get_allocated_height(wd) - gdk_pixbuf_get_height(p)) / 2);
	cairo_paint(cr);
	return TRUE;
}

/* ---- Saving the note ---- */

static GtkListBoxRow *row_of_note(gint64 id)
{
	for (int i = 0;; i++) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), i);
		if (!r || get_id(r) == id)
			return r;
	}
}

static void row_fill(GtkListBoxRow *row, NoteInfo *n);
static gboolean save_later(gpointer u);

/* FALSE, and why: what was typed is only on the screen. */
static gboolean try_save(GError **error)
{
	if (w.save_id) {
		g_source_remove(w.save_id);
		w.save_id = 0;
	}
	if (!w.dirty || !w.note)
		return TRUE;
	g_autofree char *plain = NULL, *title = NULL, *snippet = NULL;
	g_autoptr(GPtrArray) pics = g_ptr_array_new_with_free_func(g_free);
	g_autofree char *body = editor_save(w.editor, &plain, &title, &snippet, pics);
	if (!store_note_save(w.note, body, plain, title, snippet, pics, error))
		return FALSE;
	w.dirty = FALSE;
	/* Its row says the new title, and (sorted by when edited) moves to the top. */
	NoteInfo *n = store_note_info(w.note);
	GtkListBoxRow *row = row_of_note(w.note);
	if (n && row) {
		row_fill(row, n);
		if (w.sort == SORT_EDITED && !n->pinned && !searching()) {
			int top = 0;
			for (GtkListBoxRow *r; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), top)) &&
					       g_object_get_data(G_OBJECT(r), "pinned");)
				top++;
			if (gtk_list_box_row_get_index(row) != top) {
				w.filling = TRUE;
				g_object_ref(row);
				gtk_container_remove(GTK_CONTAINER(w.notes), GTK_WIDGET(row));
				gtk_list_box_insert(GTK_LIST_BOX(w.notes), GTK_WIDGET(row), top);
				gtk_list_box_select_row(GTK_LIST_BOX(w.notes), row);
				g_object_unref(row);
				w.filling = FALSE;
			}
		}
		g_autofree char *when = long_date(n->modified);
		gtk_label_set_text(GTK_LABEL(w.date), when);
	}
	note_info_free(n);
	return TRUE;
}

/* Tried again each minute, and said once. */
static gboolean save_later(gpointer u)
{
	static gboolean told;
	(void)u;
	w.save_id = 0;
	g_autoptr(GError) e = NULL;
	if (try_save(&e)) {
		told = FALSE;
		return G_SOURCE_REMOVE;
	}
	w.save_id = g_timeout_add_seconds(60, save_later, NULL);
	if (!told) {
		told = TRUE;
		tell(_("This note can’t be saved. Notes tries again every minute."), e->message);
	}
	return G_SOURCE_REMOVE;
}

static void save_now(void)
{
	if (!try_save(NULL))
		w.save_id = g_timeout_add(200, save_later, NULL);
}

/* A note that can't be saved stays on the screen: nothing else is shown in its place. */
static void stay(void)
{
	w.filling = TRUE;
	gtk_list_box_select_row(GTK_LIST_BOX(w.notes), row_of_note(w.note));
	w.filling = FALSE;
	if (!w.save_id)
		w.save_id = g_timeout_add(200, save_later, NULL);
}

/* Before Notes closes. FALSE: the note can't be saved, and somebody wants to keep it on the screen. */
static gboolean may_close(void)
{
	static gboolean asking;
	g_autoptr(GError) e = NULL;
	if (asking || try_save(&e))
		return !asking;
	asking = TRUE;
	gboolean yes = confirm(_("This note can’t be saved. Close Notes anyway?"), e->message, _("_Close Anyway"), GTK_RESPONSE_CANCEL);
	asking = FALSE;
	if (yes)
		w.dirty = FALSE;
	else if (w.win)
		stay();
	return yes;
}

static void on_changed(GtkTextBuffer *b, gpointer u)
{
	(void)b; (void)u;
	menus_undo();
	if (!w.note || w.filling)
		return;
	w.dirty = TRUE;
	if (w.save_id)
		g_source_remove(w.save_id);
	w.save_id = g_timeout_add(700, save_later, NULL);
}

/* ---- The list of notes ---- */

static void row_fill(GtkListBoxRow *row, NoteInfo *n)
{
	GtkWidget *old = gtk_bin_get_child(GTK_BIN(row));
	if (old)
		gtk_widget_destroy(old);
	gtk_widget_set_size_request(GTK_WIDGET(row), -1, -1);   /* (an empty one's: g4rows.h) */
	g_object_set_data(G_OBJECT(row), "pinned", GINT_TO_POINTER(n->pinned && !n->deleted));
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	add_class(h, "g4-inset-line");      /* (the line under it starts at the words) */
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	GtkWidget *t = gtk_label_new(*n->title ? n->title : _("New Note"));
	gtk_label_set_xalign(GTK_LABEL(t), 0);
	gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
	add_class(t, "note-title");
	g_object_set_data(G_OBJECT(row), "g4-title", t);
	GtkWidget *meta = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	g_autofree char *when = short_date(w.sort == SORT_CREATED ? n->created : n->modified);
	GtkWidget *d = gtk_label_new(when);
	add_class(d, "note-date");
	const char *line = *n->snippet ? n->snippet : n->picture ? _("1 picture") : _("No additional text");
	GtkWidget *s = gtk_label_new(line);
	gtk_label_set_xalign(GTK_LABEL(s), 0);
	gtk_label_set_ellipsize(GTK_LABEL(s), PANGO_ELLIPSIZE_END);
	add_class(s, "note-snippet");
	gtk_box_pack_start(GTK_BOX(meta), d, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(meta), s, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(v), t, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), meta, FALSE, FALSE, 0);
	if (searching() || w.folder == FOLDER_DELETED) {
		/* Found anywhere: where it is. */
		g_autofree char *fname = n->deleted ? g_strdup(_("Recently Deleted")) : store_folder_name(n->folder);
		GtkWidget *f = gtk_label_new(fname);
		gtk_label_set_xalign(GTK_LABEL(f), 0);
		add_class(f, "note-folder");
		gtk_box_pack_start(GTK_BOX(v), f, FALSE, FALSE, 0);
	}
	gtk_box_pack_start(GTK_BOX(h), v, TRUE, TRUE, 0);
	if (n->picture) {
		static GdkPixbuf *none; /* (its place, until the row is seen) */
		if (!none) {
			none = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, 40, 40);
			gdk_pixbuf_fill(none, 0);
		}
		g_autoptr(GdkPixbuf) thumb = picture_thumbnail(n->picture, 40, FALSE);
		GtkWidget *img = gtk_image_new_from_pixbuf(thumb ? thumb : none);
		add_class(img, "note-thumb");
		gtk_widget_set_valign(img, GTK_ALIGN_CENTER);
		if (!thumb)
			g_signal_connect_data(img, "draw", G_CALLBACK(on_thumb_draw), g_strdup(n->picture), (GClosureNotify)(void (*)(void))g_free, 0);
		gtk_box_pack_end(GTK_BOX(h), img, FALSE, FALSE, 0);
	}
	gtk_container_add(GTK_CONTAINER(row), h);
	gtk_widget_show_all(h);
}

static void notes_header(GtkListBoxRow *row, GtkListBoxRow *before, gpointer u)
{
	(void)u;
	gboolean pinned = g_object_get_data(G_OBJECT(row), "pinned") != NULL;
	gboolean was = before && g_object_get_data(G_OBJECT(before), "pinned") != NULL;
	GtkWidget *cur = gtk_list_box_row_get_header(row);
	const char *want = NULL;
	if (pinned && !before)
		want = _("Pinned");
	else if (!pinned && was)
		want = _("Notes");
	if (!want) {
		if (cur)
			gtk_list_box_row_set_header(row, NULL);
		return;
	}
	if (cur && !g_strcmp0(gtk_label_get_text(GTK_LABEL(cur)), want))
		return;
	GtkWidget *l = gtk_label_new(want);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	add_class(l, "list-heading");
	add_class(l, "g4-sidebar-heading");
	gtk_list_box_row_set_header(row, l);
}

/* A row in the list, still empty; and what's in it, once it's seen (g4rows.h). */
static void row_whose(GtkWidget *row, gpointer item)
{
	NoteInfo *n = item;
	set_id(row, n->id);
	g_object_set_data(G_OBJECT(row), "pinned", GINT_TO_POINTER(n->pinned && !n->deleted));  /* (for the headings) */
}

static char *note_text(gpointer item)
{
	NoteInfo *n = item;
	return g_strconcat(*n->title ? n->title : _("New Note"), *n->snippet ? "\n" : "", n->snippet, NULL);
}

static void note_title(PangoLayout *layout, gpointer item)
{
	const char *title = ((NoteInfo *)item)->title;
	pango_layout_set_text(layout, *title ? title : _("New Note"), -1);
}

static void row_seen(GtkWidget *row, gpointer item) { row_fill(GTK_LIST_BOX_ROW(row), item); }
static guint has_picture(gpointer item) { return ((NoteInfo *)item)->picture != NULL; }

static void fill_notes(gint64 select) { list_notes(select, FALSE); }

/* STAYS: the note that's shown goes on being shown, whether it's in the list or not. */
static void list_notes(gint64 select, gboolean stays)
{
	stays = stays && w.note;
	save_now();
	w.filling = TRUE;
	g4_click_again(&w.clicks);
	g4_rows_stop(&w.rows);
	GList *kids = gtk_container_get_children(GTK_CONTAINER(w.notes));
	for (GList *l = kids; l; l = l->next)
		gtk_widget_destroy(l->data);
	g_list_free(kids);
	const char *q = gtk_entry_get_text(GTK_ENTRY(w.search));
	g_free(w.listed);
	w.listed = g_strdup(q);
	w.day = this_day();
	gboolean all;
	GPtrArray *notes = store_notes(w.folder, q, w.sort, &all);
	gtk_label_set_text(GTK_LABEL(w.list_empty), !all ? _("These notes can’t be read.") : searching() ? _("No Results") : _("No Notes"));
	gtk_stack_set_visible_child_name(GTK_STACK(w.list_stack), notes->len ? "list" : "empty");
	w.rows.hidden = w.as_gallery;
	g4_rows_start(&w.rows, w.notes, notes, row_whose, row_seen, note_text, note_title, has_picture);
	/* The note asked for, else the first. */
	GtkListBoxRow *pick = row_of_note(stays ? w.note : select);
	if (!pick && !stays)
		pick = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), 0);
	if (pick)
		gtk_list_box_select_row(GTK_LIST_BOX(w.notes), pick);
	w.filling = FALSE;
	if (stays)
		update_buttons();
	else
		show_note(pick ? get_id(pick) : 0);
	if (w.as_gallery && !w.opened)
		fill_gallery();
}

static void on_note_selected(GtkListBox *lb, GtkListBoxRow *row, gpointer u)
{
	(void)lb; (void)u;
	if (w.filling)
		return;
	if (row)
		w.clicked = TRUE;
	if (row && get_id(row) == w.note)
		return;
	g_autoptr(GError) e = NULL;
	if (!try_save(&e)) {
		stay();
		tell(_("This note can’t be saved. Notes tries again every minute."), e->message);
		return;
	}
	show_note(row ? get_id(row) : 0);
}

static void update_buttons(void)
{
	gboolean have = w.note != 0, deleted = w.folder == FOLDER_DELETED && !searching();
	gtk_widget_set_sensitive(w.b_delete, have);
	gtk_widget_set_sensitive(w.b_style, have && !deleted);
	gtk_widget_set_sensitive(w.b_check, have && !deleted);
	gtk_widget_set_sensitive(w.b_picture, have && !deleted);
	gtk_widget_set_sensitive(w.b_table, have && !deleted);
	gtk_widget_set_sensitive(w.b_share, have);
	gtk_widget_set_sensitive(w.b_new, TRUE);
	if (w.as_gallery && !w.opened) {
		/* (in the gallery the note's own buttons wait for a note to open) */
		gtk_widget_set_sensitive(w.b_style, FALSE);
		gtk_widget_set_sensitive(w.b_check, FALSE);
		gtk_widget_set_sensitive(w.b_table, FALSE);
		gtk_widget_set_sensitive(w.b_picture, FALSE);
	}
	menus_note();
}

static void show_note(gint64 id)
{
	if (!try_save(NULL)) {
		stay();
		update_buttons();
		return;
	}
	w.note = id;
	NoteInfo *n = id ? store_note_info(id) : NULL;
	g_autofree char *body = n ? store_note_body(id) : NULL;
	if (!body) {
		/* (one that can't be read isn't shown as an empty one: what's typed there would be saved over it) */
		gtk_label_set_text(GTK_LABEL(w.unread), id ? _("This note can’t be read.") : "");
		note_info_free(n);
		w.note = 0;
		gtk_stack_set_visible_child_name(GTK_STACK(w.editor_stack), "none");
		update_buttons();
		return;
	}
	w.filling = TRUE;
	editor_load(w.editor, body);
	w.filling = FALSE;
	w.dirty = FALSE;
	g_autofree char *when = long_date(n->modified);
	gtk_label_set_text(GTK_LABEL(w.date), when);
	/* A deleted note is for reading; put back, it can be changed again. */
	gtk_text_view_set_editable(GTK_TEXT_VIEW(w.editor), !n->deleted);
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(w.editor), !n->deleted);
	gtk_stack_set_visible_child_name(GTK_STACK(w.editor_stack), "note");
	note_info_free(n);
	update_buttons();
}

/* ---- Folders ---- */

static GtkWidget *folder_row(gint64 id, const char *name, int count, const char *icon)
{
	GtkWidget *row = gtk_list_box_row_new();
	set_id(row, id);
	(void)icon;     /* (the folders are listed without pictures) */
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
	GtkWidget *l = gtk_label_new(name);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
	char num[16];
	g_snprintf(num, sizeof num, "%d", count);
	GtkWidget *c = gtk_label_new(num);
	add_class(c, "folder-count");
	gtk_box_pack_start(GTK_BOX(h), l, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(h), c, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(row), h);
	gtk_widget_show_all(row);
	return row;
}

static void fill_folders(void)
{
	w.filling = TRUE;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(w.folders));
	for (GList *l = kids; l; l = l->next)
		gtk_widget_destroy(l->data);
	g_list_free(kids);
	g_autoptr(GPtrArray) fs = store_folders();
	GtkWidget *pick = NULL;
	for (guint i = 0; i < fs->len; i++) {
		Folder *f = fs->pdata[i];
		GtkWidget *row = folder_row(f->id, f->name, f->count, "folder-symbolic");
		gtk_list_box_insert(GTK_LIST_BOX(w.folders), row, -1);
		if (f->id == w.folder)
			pick = row;
	}
	int deleted = store_deleted_count();
	if (deleted || w.folder == FOLDER_DELETED) {
		GtkWidget *row = folder_row(FOLDER_DELETED, _("Recently Deleted"), deleted, "user-trash-symbolic");
		gtk_list_box_insert(GTK_LIST_BOX(w.folders), row, -1);
		if (w.folder == FOLDER_DELETED)
			pick = row;
	}
	if (!pick) {
		w.folder = FOLDER_NOTES;
		pick = GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.folders), 0));
	}
	if (pick)
		gtk_list_box_select_row(GTK_LIST_BOX(w.folders), GTK_LIST_BOX_ROW(pick));
	w.filling = FALSE;
}

static void folder_heading(GtkListBoxRow *row, GtkListBoxRow *before, gpointer u)
{
	(void)u;
	if (before || gtk_list_box_row_get_header(row))
		return;
	GtkWidget *l = gtk_label_new(_("On My Mac"));
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	add_class(l, "g4-sidebar-heading");
	gtk_list_box_row_set_header(row, l);
}

static void on_folder_selected(GtkListBox *lb, GtkListBoxRow *row, gpointer u)
{
	(void)lb; (void)u;
	if (w.filling || !row)
		return;
	gint64 id = get_id(row);
	if (id == w.folder && !searching())
		return;
	w.folder = id;
	if (searching()) {
		w.filling = TRUE;
		gtk_entry_set_text(GTK_ENTRY(w.search), "");
		w.filling = FALSE;
	}
	fill_notes(0);
}

/* ---- Commands ---- */

static void cmd_new_note(void)
{
	save_now();
	gint64 folder = w.folder == FOLDER_DELETED ? FOLDER_NOTES : w.folder;
	gint64 id = store_note_new(folder);
	if (!id)
		return;
	w.folder = folder;
	w.filling = TRUE;
	gtk_entry_set_text(GTK_ENTRY(w.search), "");
	w.filling = FALSE;
	fill_folders();
	if (w.as_gallery)
		w.opened = TRUE;
	fill_notes(id);
	if (w.as_gallery)
		set_view(TRUE, TRUE);
	gtk_widget_grab_focus(w.editor);
}

void notes_new_note(void) { cmd_new_note(); }

/* Choose the note after (or before) the one going, once it's gone. */
static gint64 neighbour(gint64 id)
{
	GtkListBoxRow *r = row_of_note(id);
	if (!r)
		return 0;
	int i = gtk_list_box_row_get_index(r);
	GtkListBoxRow *n = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), i + 1);
	if (!n && i > 0)
		n = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), i - 1);
	return n ? get_id(n) : -1;
}

static void cmd_delete_note(void)
{
	search_now();
	if (!w.note)
		return;
	save_now();
	NoteInfo *n = store_note_info(w.note);
	if (!n)
		return;
	gint64 next = neighbour(w.note);
	if (n->deleted) {
		g_autofree char *what = g_strdup_printf(_("Delete “%s” for good?"), *n->title ? n->title : _("New Note"));
		if (!confirm(what, _("It can’t be put back."), _("_Delete"), GTK_RESPONSE_ACCEPT)) {
			note_info_free(n);
			return;
		}
		store_note_destroy(n->id);
	} else {
		store_note_trash(n->id);
	}
	note_info_free(n);
	w.note = 0;
	fill_folders();
	fill_notes(next);
}

static void cmd_pin(void)
{
	search_now();
	if (!w.note)
		return;
	save_now();
	NoteInfo *n = store_note_info(w.note);
	if (!n || n->deleted) {
		note_info_free(n);
		return;
	}
	store_note_pin(n->id, !n->pinned);
	gint64 id = n->id;
	note_info_free(n);
	fill_notes(id);
}

static void cmd_new_folder(void)
{
	g_autofree char *name = ask_name(_("New Folder"), _("Name of the new folder:"), _("New Folder"), _("_Make"));
	if (!name)
		return;
	gint64 id = store_folder_new(name);
	if (!id)
		return;
	w.folder = id;
	fill_folders();
	fill_notes(0);
}

static void cmd_rename_folder(gint64 id)
{
	if (id <= 0 || id == FOLDER_NOTES)
		return;
	g_autofree char *old = store_folder_name(id);
	g_autofree char *name = ask_name(_("Rename Folder"), _("New name for the folder:"), old, _("_Rename"));
	if (!name)
		return;
	store_folder_rename(id, name);
	fill_folders();
}

static void cmd_delete_folder(gint64 id)
{
	if (id <= 0 || id == FOLDER_NOTES)
		return;
	g_autofree char *name = store_folder_name(id);
	g_autofree char *what = g_strdup_printf(_("Delete the folder “%s”?"), name);
	if (!confirm(what, _("Its notes go to Recently Deleted, where they wait 30 days."), _("_Delete"), GTK_RESPONSE_ACCEPT))
		return;
	save_now();
	store_folder_delete(id);
	if (w.folder == id)
		w.folder = FOLDER_NOTES;
	fill_folders();
	fill_notes(0);
}

static void cmd_recover(gint64 id)
{
	store_note_restore(id);
	fill_folders();
	fill_notes(-1);
}

static void cmd_move(gint64 note, gint64 folder)
{
	save_now();
	store_note_move(note, folder);
	fill_folders();
	fill_notes(-1);
}

/* The note on show, as it's kept; or NULL, and it has said that it can't be read: an empty page would look like the note */
static char *body_to_give(void)
{
	char *body = store_note_body(w.note);
	if (!body)
		tell(_("This note can’t be read."), NULL);
	return body;
}

static void export_note(gboolean html)
{
	search_now();
	if (!w.note)
		return;
	save_now();
	g_autofree char *body = body_to_give();
	NoteInfo *n = body ? store_note_info(w.note) : NULL;
	if (!n)
		return;
	g_autofree char *safe = g_strdup(*n->title ? n->title : _("Note"));
	g_strdelimit(safe, "/\\:", '-');
	g_autofree char *name = g_strconcat(safe, html ? ".html" : ".txt", NULL);
	GtkWidget *d = gtk_file_chooser_dialog_new(html ? _("Export as Web Page") : _("Export as Text"), w.win,
						   GTK_FILE_CHOOSER_ACTION_SAVE, _("_Cancel"), GTK_RESPONSE_CANCEL,
						   _("_Export"), GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), name);
	const char *docs = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), docs ? docs : g_get_home_dir());
	if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
		g_autofree char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d));
		g_autofree char *out = html ? export_html(body, n->title) : export_text(body);
		GError *e = NULL;
		if (path && !g_file_set_contents(path, out, -1, &e)) {
			tell(_("The note couldn’t be exported."), e->message);
			g_clear_error(&e);
		}
	}
	gtk_widget_destroy(d);
	note_info_free(n);
}

/* Print: the note as it reads, through GTK's print dialog (g4print.h): Print to File makes a PDF. */
static void cmd_print(void)
{
	search_now();
	if (!w.note)
		return;
	save_now();
	g_autofree char *body = body_to_give();
	NoteInfo *n = body ? store_note_info(w.note) : NULL;
	if (!n)
		return;
	g_autofree char *markup = export_markup(body);
	g4_print_markup(w.win, *n->title ? n->title : _("Note"), markup);
	note_info_free(n);
}

static void cmd_export_text(void) { export_note(FALSE); }
static void cmd_export_html(void) { export_note(TRUE); }

static void cmd_picture(void)
{
	search_now();
	if (!w.note || !gtk_text_view_get_editable(GTK_TEXT_VIEW(w.editor)))
		return;
	GtkWidget *d = gtk_file_chooser_dialog_new(_("Add a Picture"), w.win, GTK_FILE_CHOOSER_ACTION_OPEN,
						   _("_Cancel"), GTK_RESPONSE_CANCEL, _("_Add"), GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(d), TRUE);
	GtkFileFilter *f = gtk_file_filter_new();
	gtk_file_filter_set_name(f, _("Pictures"));
	gtk_file_filter_add_pixbuf_formats(f);
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
	const char *pics = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), pics ? pics : g_get_home_dir());
	if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
		GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(d));
		gtk_widget_destroy(d);
		d = NULL;
		for (GSList *l = files; l; l = l->next) {
			GError *e = NULL;
			if (!editor_insert_picture(w.editor, l->data, &e)) {
				tell(_("The picture couldn’t be added."), e ? e->message : NULL);
				g_clear_error(&e);
			}
		}
		g_slist_free_full(files, g_free);
	}
	if (d)
		gtk_widget_destroy(d);
	gtk_widget_grab_focus(w.editor);
}

static gboolean editing(void)
{
	return w.note && gtk_text_view_get_editable(GTK_TEXT_VIEW(w.editor));
}

static gboolean may_edit(void)
{
	search_now();
	return editing();
}

static void para(Para p)
{
	if (!may_edit())
		return;
	editor_set_para(w.editor, p);
	gtk_widget_grab_focus(w.editor);
}

static void cmd_title(void) { para(P_TITLE); }
static void cmd_heading(void) { para(P_HEADING); }
static void cmd_subheading(void) { para(P_SUBHEADING); }
static void cmd_body(void) { para(P_BODY); }
static void cmd_mono(void) { para(P_MONO); }
static void cmd_bullets(void) { para(P_BULLET); }
static void cmd_dashes(void) { para(P_DASH); }
static void cmd_numbers(void) { para(P_NUMBER); }
static void cmd_checklist(void) { para(P_CHECK); }

static void cmd_checked(void)
{
	if (may_edit())
		editor_toggle_checked(w.editor);
}

static void inl(int f)
{
	if (may_edit())
		editor_toggle_inline(w.editor, f);
}

static void cmd_bold(void) { inl(F_BOLD); }
static void cmd_italic(void) { inl(F_ITALIC); }
static void cmd_underline(void) { inl(F_UNDERLINE); }
static void cmd_strike(void) { inl(F_STRIKE); }

static void cmd_indent(void)
{
	if (may_edit())
		editor_indent(w.editor, 1);
}

static void cmd_outdent(void)
{
	if (may_edit())
		editor_indent(w.editor, -1);
}

static void cmd_undo(void)
{
	if (may_edit())
		editor_undo(w.editor);
}

static void cmd_redo(void)
{
	if (may_edit())
		editor_redo(w.editor);
}

static GtkWidget *focus_widget(void) { return gtk_window_get_focus(w.win); }

static void cmd_cut(void) { if (GTK_IS_WIDGET(focus_widget())) g_signal_emit_by_name(focus_widget(), "cut-clipboard"); }
static void cmd_copy(void) { if (GTK_IS_WIDGET(focus_widget())) g_signal_emit_by_name(focus_widget(), "copy-clipboard"); }

static void cmd_paste(void)
{
	GtkWidget *f = focus_widget();
	if (f == w.editor && editing()) {
		/* A picture copied elsewhere goes in as a picture. */
		GtkClipboard *cb = gtk_widget_get_clipboard(w.editor, GDK_SELECTION_CLIPBOARD);
		if (!gtk_clipboard_wait_is_text_available(cb) && gtk_clipboard_wait_is_image_available(cb)) {
			g_autoptr(GdkPixbuf) p = gtk_clipboard_wait_for_image(cb);
			if (p)
				editor_insert_pixbuf(w.editor, p);
			return;
		}
	}
	if (f && (GTK_IS_TEXT_VIEW(f) || GTK_IS_ENTRY(f)))
		g_signal_emit_by_name(f, "paste-clipboard");
}

static void cmd_select_all(void)
{
	GtkWidget *f = focus_widget();
	if (f == w.editor)
		g_signal_emit_by_name(f, "select-all", TRUE);
	else if (GTK_IS_ENTRY(f))
		gtk_editable_select_region(GTK_EDITABLE(f), 0, -1);
}

static void cmd_find(void)
{
	gtk_widget_grab_focus(w.search);
}

static void cmd_sidebar(void)
{
	w.sidebar = !w.sidebar;
	if (!w.sidebar)
		set_side = gtk_paned_get_position(GTK_PANED(w.outer));
	gtk_widget_set_visible(w.side, w.sidebar);
	if (w.sidebar)
		gtk_paned_set_position(GTK_PANED(w.outer), set_side);
}

static void set_sort(Sort s)
{
	if (w.sort == s)
		return;
	w.sort = s;
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(notes_app), "sort");
	if (a)
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_int32(s));
	fill_notes(w.note);
}

static void cmd_close(void)
{
	gtk_window_close(w.win);
}

static void cmd_quit(void)
{
	notes_quit();
}

/* Quit: save, then end (not just close the window, after which Notes would stay
 * running a while: linger.h). */
void notes_quit(void)
{
	if (w.win) {
		if (!may_close())
			return;
		settings_save();
	}
	g_application_quit(G_APPLICATION(notes_app));
}

static void cmd_table(void)
{
	if (may_edit())
		editor_insert_table(w.editor);
}

/* Share: the note in a new message (Mail), or as a file. */
static void cmd_mail(void)
{
	search_now();
	if (!w.note)
		return;
	save_now();
	g_autofree char *body = body_to_give();
	if (!body)
		return;
	NoteInfo *n = store_note_info(w.note);
	g_autofree char *text = export_text(body);
	g_autofree char *subj = g_uri_escape_string(n && *n->title ? n->title : _("Note"), NULL, FALSE);
	g_autofree char *words = g_uri_escape_string(text, NULL, FALSE);
	g_autofree char *uri = g_strdup_printf("mailto:?subject=%s&body=%s", subj, words);
	note_info_free(n);
	g_autoptr(GError) e = NULL;
	if (!g_app_info_launch_default_for_uri(uri, NULL, &e))
		tell(_("The note couldn't be put in a message."), e ? e->message : "");
}

/* ---- The gallery: the folder's notes as cards ---- */

typedef struct {
	char *title, *snippet, *picture;
} Card;

static void card_free(gpointer data)
{
	Card *c = data;
	g_free(c->title);
	g_free(c->snippet);
	g_free(c->picture);
	g_free(c);
}

/* A card's paper: the note's first lines in small type, and its first picture under them. */
static gboolean draw_card(GtkWidget *wd, cairo_t *cr, Card *c)
{
	int W = gtk_widget_get_allocated_width(wd), H = gtk_widget_get_allocated_height(wd);
	GtkStyleContext *sc = gtk_widget_get_style_context(wd);
	gtk_render_background(sc, cr, 0, 0, W, H);
	gtk_render_frame(sc, cr, 0, 0, W, H);
	GdkRGBA ink, soft;
	if (!gtk_style_context_lookup_color(sc, "g4_text", &ink))
		gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &ink);
	if (!gtk_style_context_lookup_color(sc, "g4_text_secondary", &soft))
		soft = ink;
	PangoLayout *pl = gtk_widget_create_pango_layout(wd, NULL);
	PangoFontDescription *fd = pango_font_description_from_string("Sans Bold");
	pango_font_description_set_absolute_size(fd, 8 * PANGO_SCALE);
	pango_layout_set_font_description(pl, fd);
	pango_layout_set_width(pl, (W - 16) * PANGO_SCALE);
	pango_layout_set_ellipsize(pl, PANGO_ELLIPSIZE_END);
	pango_layout_set_text(pl, *c->title ? c->title : _("New Note"), -1);
	gdk_cairo_set_source_rgba(cr, &ink);
	cairo_move_to(cr, 8, 8);
	pango_cairo_show_layout(cr, pl);
	int y = 8 + 12;
	if (*c->snippet) {
		pango_font_description_set_weight(fd, PANGO_WEIGHT_NORMAL);
		pango_font_description_set_absolute_size(fd, 7 * PANGO_SCALE);
		pango_layout_set_font_description(pl, fd);
		pango_layout_set_wrap(pl, PANGO_WRAP_WORD_CHAR);
		pango_layout_set_height(pl, -2);
		pango_layout_set_text(pl, c->snippet, -1);
		gdk_cairo_set_source_rgba(cr, &soft);
		cairo_move_to(cr, 8, y);
		pango_cairo_show_layout(cr, pl);
		int lh;
		pango_layout_get_pixel_size(pl, NULL, &lh);
		y += lh + 4;
	}
	pango_font_description_free(fd);
	g_object_unref(pl);
	GdkPixbuf *thumb = c->picture ? thumb_of(wd, c->picture, 64) : NULL;
	if (thumb && y + 20 < H) {
		int side = MIN(H - y - 6, W - 16);
		cairo_save(cr);
		cairo_translate(cr, (W - side) / 2.0, y);
		double k = (double)side / gdk_pixbuf_get_width(thumb);
		cairo_scale(cr, k, k);
		gdk_cairo_set_source_pixbuf(cr, thumb, 0, 0);
		cairo_paint(cr);
		cairo_restore(cr);
	}
	return TRUE;
}

static void card_whose(GtkWidget *child, gpointer item) { set_id(child, ((NoteInfo *)item)->id); }

static void card_seen(GtkWidget *child, gpointer item)
{
	NoteInfo *n = item;
	Card *c = g_new0(Card, 1);
	c->title = g_strdup(n->title);
	c->snippet = g_strdup(n->snippet);
	c->picture = g_strdup(n->picture);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
	add_class(box, "card");
	GtkWidget *paper = gtk_drawing_area_new();
	add_class(paper, "card-paper");
	gtk_widget_set_size_request(paper, 140, 104);
	g_object_set_data_full(G_OBJECT(paper), "card", c, card_free);
	g_signal_connect(paper, "draw", G_CALLBACK(draw_card), c);
	GtkWidget *t = gtk_label_new(*n->title ? n->title : _("New Note"));
	gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars(GTK_LABEL(t), 18);
	add_class(t, "card-title");
	g_autofree char *when = short_date(w.sort == SORT_CREATED ? n->created : n->modified);
	GtkWidget *d = gtk_label_new(when);
	add_class(d, "card-date");
	gtk_box_pack_start(GTK_BOX(box), paper, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), t, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), d, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(child), box);
	gtk_widget_show_all(box);
}

static void fill_gallery(void)
{
	g4_rows_stop(&w.cards);
	GList *kids = gtk_container_get_children(GTK_CONTAINER(w.gallery));
	for (GList *l = kids; l; l = l->next)
		gtk_widget_destroy(l->data);
	g_list_free(kids);
	const char *q = gtk_entry_get_text(GTK_ENTRY(w.search));
	gboolean all;
	g4_rows_start(&w.cards, w.gallery, store_notes(w.folder, q, w.sort, &all), card_whose, card_seen, note_text, NULL, NULL);
	GtkFlowBoxChild *c;
	for (int i = 0; (c = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(w.gallery), i)); i++)
		if (get_id(c) == w.note) {
			gtk_flow_box_select_child(GTK_FLOW_BOX(w.gallery), c);
			break;
		}
}

static void on_card_selected(GtkFlowBox *fb, gpointer u)
{
	(void)u;
	GList *sel = gtk_flow_box_get_selected_children(fb);
	if (sel && get_id(sel->data) != w.note) {
		GtkListBoxRow *row = row_of_note(get_id(sel->data));
		if (row)
			gtk_list_box_select_row(GTK_LIST_BOX(w.notes), row);
	}
	g_list_free(sel);
}

static void on_card_open(GtkFlowBox *fb, GtkFlowBoxChild *child, gpointer u)
{
	(void)fb; (void)u;
	GtkListBoxRow *row = row_of_note(get_id(child));
	if (row)
		gtk_list_box_select_row(GTK_LIST_BOX(w.notes), row);
	set_view(TRUE, TRUE);
	gtk_widget_grab_focus(w.editor);
}

/* The list (the notes beside the note) or the gallery (cards; a note opened from it
 * across the window, the gallery's button taking it back to the cards). */
static void set_view(gboolean gallery, gboolean opened)
{
	save_now();
	w.as_gallery = gallery;
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(notes_app), "view");
	if (a)
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_int32(gallery));
	w.opened = gallery && opened;
	w.filling = TRUE;
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.b_list), !gallery);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.b_gallery), gallery);
	w.filling = FALSE;
	gtk_widget_set_visible(w.list_stack, !gallery);
	if (gallery && !opened) {
		fill_gallery();
		gtk_stack_set_visible_child_name(GTK_STACK(w.main_stack), "gallery");
	} else
		gtk_stack_set_visible_child_name(GTK_STACK(w.main_stack), "panes");
	update_buttons();
}

static void on_view_button(GtkButton *b, gpointer u)
{
	(void)u;
	if (w.filling)
		return;
	/* (a click on either is that view, whichever way the button went) */
	set_view(GTK_WIDGET(b) == w.b_gallery, FALSE);
}

static void cmd_as_list(void) { set_view(FALSE, FALSE); }
static void cmd_as_gallery(void) { set_view(TRUE, FALSE); }

/* ---- Menus: the menu bar's (g4menu.h), each item an action of Notes' ---- */

typedef void (*Cmd)(void);

/* (the right-click menus') */
static GtkWidget *item(GtkWidget *menu, const char *label, guint key, GdkModifierType mods, Cmd cmd)
{
	GtkWidget *i = gtk_menu_item_new_with_mnemonic(label);
	if (key)
		gtk_accel_label_set_accel(GTK_ACCEL_LABEL(gtk_bin_get_child(GTK_BIN(i))), key, mods);
	if (cmd)
		g_signal_connect_swapped(i, "activate", G_CALLBACK(cmd), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);
	return i;
}

static void line(GtkWidget *menu) { gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new()); }

static GtkWidget *submenu(GtkWidget *menu, const char *label)
{
	GtkWidget *i = gtk_menu_item_new_with_mnemonic(label);
	GtkWidget *sub = gtk_menu_new();
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(i), sub);
	gtk_menu_shell_append(GTK_MENU_SHELL(menu), i);
	return sub;
}

#define ACTION(name, cmd) \
	static void act_##name(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; cmd(); }
ACTION(new_note, cmd_new_note)
ACTION(new_folder, cmd_new_folder)
ACTION(pin, cmd_pin)
ACTION(export_text, cmd_export_text)
ACTION(export_html, cmd_export_html)
ACTION(print, cmd_print)
ACTION(close, cmd_close)
ACTION(quit, cmd_quit)
ACTION(undo, cmd_undo)
ACTION(redo, cmd_redo)
ACTION(cut, cmd_cut)
ACTION(copy, cmd_copy)
ACTION(paste, cmd_paste)
ACTION(select_all, cmd_select_all)
ACTION(picture, cmd_picture)
ACTION(delete_note, cmd_delete_note)
ACTION(find, cmd_find)
ACTION(title, cmd_title)
ACTION(heading, cmd_heading)
ACTION(subheading, cmd_subheading)
ACTION(body, cmd_body)
ACTION(mono, cmd_mono)
ACTION(bullets, cmd_bullets)
ACTION(dashes, cmd_dashes)
ACTION(numbers, cmd_numbers)
ACTION(checklist, cmd_checklist)
ACTION(checked, cmd_checked)
ACTION(bold, cmd_bold)
ACTION(italic, cmd_italic)
ACTION(underline, cmd_underline)
ACTION(strike, cmd_strike)
ACTION(indent, cmd_indent)
ACTION(outdent, cmd_outdent)
ACTION(sidebar, cmd_sidebar)
ACTION(table, cmd_table)
ACTION(mail, cmd_mail)

static void act_sort(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)a;
	(void)u;
	int s = g_variant_get_int32(v);
	if (s >= 0 && s < 3)
		set_sort((Sort)s);
}

static void act_view(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)u; set_view(g_variant_get_int32(v) == 1, FALSE); }

static const GActionEntry actions[] = {
	{"new-note", act_new_note, NULL, NULL, NULL, {0}}, {"new-folder", act_new_folder, NULL, NULL, NULL, {0}},
	{"pin", act_pin, NULL, NULL, NULL, {0}}, {"export-text", act_export_text, NULL, NULL, NULL, {0}},
	{"export-html", act_export_html, NULL, NULL, NULL, {0}}, {"close", act_close, NULL, NULL, NULL, {0}},
	{"print", act_print, NULL, NULL, NULL, {0}},
	{"quit", act_quit, NULL, NULL, NULL, {0}},
	{"undo", act_undo, NULL, NULL, NULL, {0}}, {"redo", act_redo, NULL, NULL, NULL, {0}},
	{"cut", act_cut, NULL, NULL, NULL, {0}}, {"copy", act_copy, NULL, NULL, NULL, {0}},
	{"paste", act_paste, NULL, NULL, NULL, {0}}, {"select-all", act_select_all, NULL, NULL, NULL, {0}},
	{"add-picture", act_picture, NULL, NULL, NULL, {0}}, {"delete-note", act_delete_note, NULL, NULL, NULL, {0}},
	{"find", act_find, NULL, NULL, NULL, {0}},
	{"title", act_title, NULL, NULL, NULL, {0}}, {"heading", act_heading, NULL, NULL, NULL, {0}},
	{"subheading", act_subheading, NULL, NULL, NULL, {0}}, {"body", act_body, NULL, NULL, NULL, {0}},
	{"monostyled", act_mono, NULL, NULL, NULL, {0}},
	{"bulleted-list", act_bullets, NULL, NULL, NULL, {0}}, {"dashed-list", act_dashes, NULL, NULL, NULL, {0}},
	{"numbered-list", act_numbers, NULL, NULL, NULL, {0}},
	{"checklist", act_checklist, NULL, NULL, NULL, {0}}, {"mark-checked", act_checked, NULL, NULL, NULL, {0}},
	{"bold", act_bold, NULL, NULL, NULL, {0}}, {"italic", act_italic, NULL, NULL, NULL, {0}},
	{"underline", act_underline, NULL, NULL, NULL, {0}}, {"strikethrough", act_strike, NULL, NULL, NULL, {0}},
	{"indent", act_indent, NULL, NULL, NULL, {0}}, {"outdent", act_outdent, NULL, NULL, NULL, {0}},
	{"sort", NULL, "i", "0", act_sort, {0}}, {"folders", act_sidebar, NULL, NULL, NULL, {0}},
	{"table", act_table, NULL, NULL, NULL, {0}}, {"view", NULL, "i", "0", act_view, {0}},
	{"mail-note", act_mail, NULL, NULL, NULL, {0}},
};

static const G4Menu menu[] = {
	{"Notes", NULL, NULL},
	{"Hide Notes", "app.hide", "<Primary>h"}, {"-", NULL, NULL}, {"Quit Notes", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"New Note", "app.new-note", "<Primary>n"}, {"New Folder", "app.new-folder", "<Primary><Shift>n"},
	{"-", NULL, NULL}, {"Close", "app.close", "<Primary>w"}, {"-", NULL, NULL},
	{"Export as Text…", "app.export-text", NULL}, {"Export as Web Page…", "app.export-html", NULL},
	{"Send in a Message", "app.mail-note", NULL},
	{"-", NULL, NULL}, {"Print…", "app.print", "<Primary>p"},
	{"-", NULL, NULL}, {"=", "pin", NULL},
	{"Edit", NULL, NULL},
	{"Undo", "app.undo", "<Primary>z"}, {"Redo", "app.redo", "<Primary><Shift>z"}, {"-", NULL, NULL},
	{"Cut", "app.cut", "<Primary>x"}, {"Copy", "app.copy", "<Primary>c"}, {"Paste", "app.paste", "<Primary>v"},
	{"Select All", "app.select-all", "<Primary>a"}, {"-", NULL, NULL},
	{"Add Picture…", "app.add-picture", NULL}, {"Delete Note", "app.delete-note", "<Primary>BackSpace"},
	{"-", NULL, NULL}, {"Find…", "app.find", "<Primary>f"},
	{"Format", NULL, NULL},
	{"Title", "app.title", "<Primary><Shift>t"}, {"Heading", "app.heading", "<Primary><Shift>h"},
	{"Subheading", "app.subheading", "<Primary><Shift>j"}, {"Body", "app.body", "<Primary><Shift>b"},
	{"Monostyled", "app.monostyled", "<Primary><Shift>m"}, {"-", NULL, NULL},
	{"Bulleted List", "app.bulleted-list", "<Primary><Shift>7"}, {"Dashed List", "app.dashed-list", "<Primary><Shift>8"},
	{"Numbered List", "app.numbered-list", "<Primary><Shift>9"}, {"-", NULL, NULL},
	{"Checklist", "app.checklist", "<Primary><Shift>l"}, {"Mark as Checked", "app.mark-checked", "<Primary><Shift>u"},
	{"-", NULL, NULL}, {"Table", "app.table", "<Primary><Alt>t"}, {"-", NULL, NULL},
	{"{Font", NULL, NULL},
	{"Bold", "app.bold", "<Primary>b"}, {"Italic", "app.italic", "<Primary>i"},
	{"Underline", "app.underline", "<Primary>u"}, {"Strikethrough", "app.strikethrough", NULL},
	{"}", NULL, NULL},
	{"{Indentation", NULL, NULL},
	{"Increase", "app.indent", "<Primary>bracketright"}, {"Decrease", "app.outdent", "<Primary>bracketleft"},
	{"}", NULL, NULL},
	{"View", NULL, NULL},
	{"as List", "app.view(0)", "<Primary>1"}, {"as Gallery", "app.view(1)", "<Primary>2"}, {"-", NULL, NULL},
	{"{Sort Notes By", NULL, NULL},
	{"Date Edited", "app.sort(0)", NULL}, {"Date Created", "app.sort(1)", NULL}, {"Title", "app.sort(2)", NULL},
	{"}", NULL, NULL},
	{"Show or Hide Folders", "app.folders", NULL},
};

static void set_enabled(const char *name, gboolean on)
{
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(notes_app), name);
	if (a)
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}

static void menus_undo(void)
{
	set_enabled("undo", w.editor && editing() && editor_can_undo(w.editor));
	set_enabled("redo", w.editor && editing() && editor_can_redo(w.editor));
}

/* What the menus can do with the note shown: Pin or Unpin it, export it, undo in it. */
static void menus_note(void)
{
	NoteInfo *n = w.note ? store_note_info(w.note) : NULL;
	GMenu *pin = g4_menu_part(notes_app, "pin");
	const char *want = n && n->pinned ? _("Unpin Note") : _("Pin Note");
	g_autofree char *was = NULL;
	if (pin && g_menu_model_get_n_items(G_MENU_MODEL(pin)))
		g_menu_model_get_item_attribute(G_MENU_MODEL(pin), 0, G_MENU_ATTRIBUTE_LABEL, "s", &was);
	if (pin && g_strcmp0(was, want)) {   /* (the label is the item's: a new item when it changes) */
		g_menu_remove_all(pin);
		g_menu_append(pin, want, "app.pin");
	}
	set_enabled("pin", n && !n->deleted);
	set_enabled("export-text", w.note != 0);
	set_enabled("export-html", w.note != 0);
	set_enabled("mail-note", w.note != 0);
	set_enabled("table", n && !n->deleted);
	note_info_free(n);
	menus_undo();
}

static void menus_install(void)
{
	g_action_map_add_action_entries(G_ACTION_MAP(notes_app), actions, G_N_ELEMENTS(actions), NULL);
	g4_menus_set(notes_app, menu, G_N_ELEMENTS(menu));
	g_simple_action_set_state(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(notes_app), "sort")),
				  g_variant_new_int32(w.sort));
	g_simple_action_set_state(G_SIMPLE_ACTION(g_action_map_lookup_action(G_ACTION_MAP(notes_app), "view")),
				  g_variant_new_int32(w.as_gallery));
	menus_note();
}

/* The styles, from the toolbar's Aa button. */
static void on_style_button(GtkButton *b, gpointer u)
{
	(void)u;
	if (!may_edit())
		return;
	Para cur = editor_get_para(w.editor);
	GtkWidget *m = gtk_menu_new();
	static const struct { const char *label; Para p; } styles[] = {
		{N_("Title"), P_TITLE}, {N_("Heading"), P_HEADING}, {N_("Subheading"), P_SUBHEADING}, {N_("Body"), P_BODY},
		{N_("Monostyled"), P_MONO}, {NULL, 0}, {N_("• Bulleted List"), P_BULLET}, {N_("– Dashed List"), P_DASH},
		{N_("1. Numbered List"), P_NUMBER},
	};
	static const Cmd cmds[] = {cmd_title, cmd_heading, cmd_subheading, cmd_body, cmd_mono, NULL,
				   cmd_bullets, cmd_dashes, cmd_numbers};
	for (guint i = 0; i < G_N_ELEMENTS(styles); i++) {
		if (!styles[i].label) {
			line(m);
			continue;
		}
		GtkWidget *it = gtk_check_menu_item_new_with_label(_(styles[i].label));
		gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(it), styles[i].p == cur);
		g_signal_connect_swapped(it, "activate", G_CALLBACK(cmds[i]), NULL);
		gtk_menu_shell_append(GTK_MENU_SHELL(m), it);
	}
	gtk_widget_show_all(m);
	gtk_menu_attach_to_widget(GTK_MENU(m), GTK_WIDGET(b), NULL);
	/* (gone once what was chosen has run: at "deactivate", which comes before that, it'd take the choice with it) */
	g_signal_connect(m, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_menu_popup_at_widget(GTK_MENU(m), GTK_WIDGET(b), GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

/* ---- Right-clicks ---- */

static void popup(GtkWidget *m, GdkEvent *e)
{
	gtk_widget_show_all(m);
	/* (gone once what was chosen has run: at "deactivate", which comes before that, it'd take the choice with it) */
	g_signal_connect(m, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_menu_popup_at_pointer(GTK_MENU(m), e);
}

static void on_move_item(GtkMenuItem *i, gpointer u)
{
	(void)u;
	/* (the note by its number, which this menu has: its row may have been made again meanwhile) */
	cmd_move(get_id(gtk_widget_get_parent(GTK_WIDGET(i))), get_id(i));
}

static void on_recover_item(GtkMenuItem *i, gpointer u)
{
	(void)u;
	cmd_recover(get_id(i));
}

static gboolean note_menu(gint64 id, GdkEvent *e)
{
	NoteInfo *n = store_note_info(id);
	if (!n)
		return TRUE;
	GtkWidget *m = gtk_menu_new();
	if (n->deleted) {
		GtkWidget *r = item(m, _("Put Back"), 0, 0, NULL);
		set_id(r, n->id);
		g_signal_connect(r, "activate", G_CALLBACK(on_recover_item), NULL);
		item(m, _("Delete for Good…"), 0, 0, cmd_delete_note);
	} else {
		item(m, n->pinned ? _("Unpin Note") : _("Pin Note"), 0, 0, cmd_pin);
		GtkWidget *sub = submenu(m, _("Move To"));
		set_id(sub, n->id);
		g_autoptr(GPtrArray) fs = store_folders();
		for (guint i = 0; i < fs->len; i++) {
			Folder *f = fs->pdata[i];
			GtkWidget *it = item(sub, f->name, 0, 0, NULL);
			gtk_widget_set_sensitive(it, f->id != n->folder);
			set_id(it, f->id);
			g_signal_connect(it, "activate", G_CALLBACK(on_move_item), NULL);
		}
		line(m);
		item(m, _("Export as Text…"), 0, 0, cmd_export_text);
		item(m, _("Export as Web Page…"), 0, 0, cmd_export_html);
		item(m, _("Print…"), 0, 0, cmd_print);
		line(m);
		item(m, _("Delete"), 0, 0, cmd_delete_note);
	}
	note_info_free(n);
	popup(m, e);
	return TRUE;
}

static gboolean on_notes_press(GtkWidget *lb, GdkEventButton *e, gpointer u)
{
	(void)u;
	GtkListBoxRow *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(lb), (int)e->y);
	if (row)
		w.clicked = TRUE;
	if (!row || e->type != GDK_BUTTON_PRESS || e->button != 3)
		return FALSE;
	gtk_list_box_select_row(GTK_LIST_BOX(lb), row);
	return note_menu(get_id(row), (GdkEvent *)e);
}

/* One was clicked on while the list was made again (g4rows.h). */
static char *row_note(GtkWidget *row) { return g_strdup_printf("%" G_GINT64_FORMAT, get_id(row)); }

static void on_note_clicked(const char *name, GdkEvent *menu)
{
	gint64 id = g_ascii_strtoll(name, NULL, 10);
	GtkListBoxRow *row = row_of_note(id);
	NoteInfo *n = row ? NULL : store_note_info(id);
	if (row) {
		w.clicked = TRUE;
		gtk_list_box_select_row(GTK_LIST_BOX(w.notes), row);
		gtk_widget_grab_focus(GTK_WIDGET(row));
	} else if (n && searching()) {          /* (not among what's been found: shown all the same, as if it had been clicked just before) */
		w.clicked = TRUE;
		w.filling = TRUE;
		gtk_list_box_unselect_all(GTK_LIST_BOX(w.notes));
		w.filling = FALSE;
		show_note(id);
	} else {
		menu = NULL;
	}
	note_info_free(n);
	if (menu)
		note_menu(id, menu);
}

static void on_rename_folder_item(GtkMenuItem *i, gpointer u) { (void)u; cmd_rename_folder(get_id(i)); }
static void on_delete_folder_item(GtkMenuItem *i, gpointer u) { (void)u; cmd_delete_folder(get_id(i)); }

static gboolean on_folders_press(GtkWidget *lb, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (e->type != GDK_BUTTON_PRESS || e->button != 3)
		return FALSE;
	GtkListBoxRow *row = gtk_list_box_get_row_at_y(GTK_LIST_BOX(lb), (int)e->y);
	GtkWidget *m = gtk_menu_new();
	item(m, _("New Folder"), 0, 0, cmd_new_folder);
	gint64 id = row ? get_id(row) : 0;
	if (id > 0 && id != FOLDER_NOTES) {
		line(m);
		GtkWidget *r = item(m, _("Rename Folder…"), 0, 0, NULL);
		set_id(r, id);
		g_signal_connect(r, "activate", G_CALLBACK(on_rename_folder_item), NULL);
		GtkWidget *d = item(m, _("Delete Folder…"), 0, 0, NULL);
		set_id(d, id);
		g_signal_connect(d, "activate", G_CALLBACK(on_delete_folder_item), NULL);
	}
	popup(m, (GdkEvent *)e);
	return TRUE;
}

/* ---- Keys: Control, or Command (the Mac's key, Super here) ---- */

static guint plain_key(GdkEventKey *e)
{
	guint kv = 0;
	GdkKeymap *km = gdk_keymap_get_for_display(gdk_window_get_display(e->window));
	if (!gdk_keymap_translate_keyboard_state(km, e->hardware_keycode, 0, e->group, &kv, NULL, NULL, NULL))
		kv = e->keyval;
	return gdk_keyval_to_lower(kv);
}

static gboolean on_key(GtkWidget *wd, GdkEventKey *e, gpointer u)
{
	(void)wd; (void)u;
	GdkModifierType m = e->state;
	gboolean cmd = (m & (GDK_SUPER_MASK | GDK_MOD4_MASK)) != 0;
	gboolean ctrl = (m & GDK_CONTROL_MASK) != 0, shift = (m & GDK_SHIFT_MASK) != 0;
	/* (every key but those that write in the search field) */
	if (focus_widget() != w.search || cmd || ctrl || e->keyval == GDK_KEY_Down || e->keyval == GDK_KEY_KP_Down || e->keyval == GDK_KEY_Up ||
	    e->keyval == GDK_KEY_KP_Up || e->keyval == GDK_KEY_Tab || e->keyval == GDK_KEY_KP_Tab || e->keyval == GDK_KEY_ISO_Left_Tab)
		search_now();
	GtkWidget *focus = focus_widget();
	gboolean in_field = focus && GTK_IS_ENTRY(focus);
	gboolean in_note = focus == w.editor;

	if (!(cmd || ctrl) || (m & GDK_MOD1_MASK)) {
		/* Delete, in the list, deletes the note; Escape leaves a search. */
		if ((e->keyval == GDK_KEY_Delete || e->keyval == GDK_KEY_BackSpace) && focus &&
		    gtk_widget_is_ancestor(focus, w.notes)) {
			cmd_delete_note();
			return TRUE;
		}
		if (e->keyval == GDK_KEY_Escape && in_field && searching()) {
			gtk_entry_set_text(GTK_ENTRY(w.search), "");
			return TRUE;
		}
		return FALSE;
	}
	switch (plain_key(e)) {
	case GDK_KEY_n: shift ? cmd_new_folder() : cmd_new_note(); break;
	case GDK_KEY_p: if (shift) return FALSE; cmd_print(); break;
	case GDK_KEY_f: cmd_find(); break;
	case GDK_KEY_w: cmd_close(); break;
	case GDK_KEY_q: cmd_quit(); break;
	case GDK_KEY_z:
		if (in_field)
			return FALSE;
		shift ? cmd_redo() : cmd_undo();
		break;
	case GDK_KEY_y:
		if (in_field)
			return FALSE;
		cmd_redo();
		break;
	case GDK_KEY_b: shift ? cmd_body() : cmd_bold(); break;
	case GDK_KEY_i: if (shift) return FALSE; cmd_italic(); break;
	case GDK_KEY_u: shift ? cmd_checked() : cmd_underline(); break;
	case GDK_KEY_t: if (!shift) return FALSE; cmd_title(); break;
	case GDK_KEY_h: if (!shift) return FALSE; cmd_heading(); break;
	case GDK_KEY_j: if (!shift) return FALSE; cmd_subheading(); break;
	case GDK_KEY_m: if (!shift) return FALSE; cmd_mono(); break;
	case GDK_KEY_l: if (!shift) return FALSE; cmd_checklist(); break;
	case GDK_KEY_1: if (shift) return FALSE; cmd_as_list(); break;
	case GDK_KEY_2: if (shift) return FALSE; cmd_as_gallery(); break;
	case GDK_KEY_7: if (!shift) return FALSE; cmd_bullets(); break;
	case GDK_KEY_8: if (!shift) return FALSE; cmd_dashes(); break;
	case GDK_KEY_9: if (!shift) return FALSE; cmd_numbers(); break;
	case GDK_KEY_bracketright: cmd_indent(); break;
	case GDK_KEY_bracketleft: cmd_outdent(); break;
	case GDK_KEY_BackSpace:
		if (in_note || in_field)
			return FALSE;
		cmd_delete_note();
		break;
	case GDK_KEY_v:
		if (shift)
			return FALSE;
		if (!in_note && !(cmd && in_field))
			return FALSE;
		cmd_paste();
		break;
	case GDK_KEY_x:
	case GDK_KEY_c:
	case GDK_KEY_a:
		/* Control's are GTK's own; Command's do the same. */
		if (!cmd || ctrl || shift)
			return FALSE;
		if (plain_key(e) == GDK_KEY_x)
			cmd_cut();
		else if (plain_key(e) == GDK_KEY_c)
			cmd_copy();
		else
			cmd_select_all();
		break;
	default:
		return FALSE;
	}
	return TRUE;
}

/* ---- The window ---- */

static GtkWidget *tool(const char *icon, const char *tip, Cmd cmd)
{
	GtkWidget *b = icon ? gtk_button_new_from_icon_name(icon, GTK_ICON_SIZE_BUTTON) : gtk_button_new();
	gtk_widget_set_tooltip_text(b, tip);
	gtk_widget_set_focus_on_click(b, FALSE);
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	if (cmd)
		g_signal_connect_swapped(b, "clicked", G_CALLBACK(cmd), NULL);
	return b;
}

/* The table button's glyph: a grid of cells, in the button's ink (no icon
 * theme has one that says "table"). */
static gboolean draw_table_glyph(GtkWidget *wd, cairo_t *cr, gpointer u)
{
	(void)u;
	GtkStyleContext *sc = gtk_widget_get_style_context(wd);
	GdkRGBA c;
	gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &c);
	gdk_cairo_set_source_rgba(cr, &c);
	cairo_set_line_width(cr, 1.2);
	double x = 1.5, y = 2.5, W = 13, H = 11;
	cairo_rectangle(cr, x, y, W, H);
	cairo_move_to(cr, x, y + H / 3);
	cairo_line_to(cr, x + W, y + H / 3);
	cairo_move_to(cr, x, y + 2 * H / 3);
	cairo_line_to(cr, x + W, y + 2 * H / 3);
	cairo_move_to(cr, x + W / 2, y);
	cairo_line_to(cr, x + W / 2, y + H);
	cairo_stroke(cr);
	return TRUE;
}

static GtkWidget *table_glyph(void)
{
	GtkWidget *d = gtk_drawing_area_new();
	gtk_widget_set_size_request(d, 16, 16);
	g_signal_connect(d, "draw", G_CALLBACK(draw_table_glyph), NULL);
	return d;
}

static void on_search(GtkSearchEntry *e, gpointer u)
{
	(void)e; (void)u;
	if (search_waits())
		search_run();
}

static void on_search_typed(GtkEditable *e, gpointer u)
{
	(void)e; (void)u;
	w.clicked = FALSE;
}



/* (for the tests: how many rows were empty when the window was drawn first) */
static gboolean on_test_draw(GtkWidget *wd, cairo_t *cr, gpointer u)
{
	(void)cr; (void)u;
	g_signal_handlers_disconnect_by_func(wd, on_test_draw, NULL);
	g_printerr("test: drawn, %u rows empty\n", g4_rows_empty(&w.rows));
	return FALSE;
}

/* The window has gone, and Notes may stay running a while (linger.h): save what is
 * left to save (its parts are still there while "destroy" runs), then forget it all, so
 * that the next window starts as the first did. */
static void on_win_destroy(GtkWidget *wd, gpointer u)
{
	(void)wd;
	(void)u;
	save_now();
	g4_rows_stop(&w.rows);
	g4_rows_stop(&w.cards);
	g_free(w.listed);
	memset(&w, 0, sizeof w);
}

/* A panel that's still open goes before its window does. (It gives the keyboard back to what had it: with the window
 * half taken apart, GTK would go on with something that's gone.) */
static void panel_away(GtkWidget *wd, gpointer u)
{
	(void)u;
	if (GTK_IS_POPOVER(wd))
		gtk_widget_hide(wd);
}

static gboolean on_delete_event(GtkWidget *wd, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	if (!may_close())
		return TRUE;
	settings_save();
	gtk_container_forall(GTK_CONTAINER(wd), panel_away, NULL);
	return FALSE;
}

/* Notes' own looks (the shared ones, toolbar, sidebar and lists, are the theme's .g4-*) */
static const char css[] =
	".notes-window .folder-count { color: @g4_text_secondary; }\n"
	".notes-window .notes-list row { padding: 0 0 0 20px; }\n"
	".notes-window .notes-list row > box { padding: 8px 12px 8px 0; }\n"
	".notes-window .notes-list .list-heading { padding: 10px 20px 3px; }\n"
	".notes-window .notes-list row:selected .g4-inset-line, .notes-window .notes-list row:selected:backdrop .g4-inset-line { border-bottom-color: transparent; }\n"
	".notes-window .note-title { font-weight: bold; }\n"
	".notes-window .note-date { font-weight: 500; }\n"
	".notes-window .note-snippet, .notes-window .note-folder { color: @g4_text_secondary; }\n"
	".notes-window row:selected .note-snippet, .notes-window row:selected .note-folder { color: inherit; }\n"
	".notes-window .note-folder { font-size: 90%; }\n"
	".notes-window .list-empty { color: @g4_text_tertiary; font-size: 120%; }\n"
	".notes-window .note-pane textview text { background-color: @g4_content; color: @g4_text; }\n"
	".notes-window .note-when { color: @g4_text_secondary; font-size: 90%; padding: 8px 0 2px; }\n"
	".notes-window .style-button > label { font-weight: 600; }\n"
	/* tables: hairlines between the cells */
	".notes-window .notes-table { border: 1px solid @g4_separator; margin: 4px 0; }\n"
	".notes-window .notes-table entry.cell { min-height: 24px; padding: 2px 6px; border: none; border-radius: 0;\n"
	"  border-right: 1px solid @g4_separator; border-bottom: 1px solid @g4_separator; background-color: @g4_content; box-shadow: none; }\n"
	".notes-window .notes-table entry.cell:focus { box-shadow: inset 0 0 0 2px @g4_focus_ring; }\n"
	/* the gallery: paper cards, the chosen one ringed in the accent */
	".notes-window .gallery { background-color: @g4_content; padding: 16px; }\n"
	".notes-window .gallery flowboxchild { padding: 6px; border-radius: 8px; background: none; }\n"
	".notes-window .gallery flowboxchild:selected { background: none; }\n"
	".notes-window .card-paper { background-color: @g4_content; border: 1px solid @g4_separator; border-radius: 6px; }\n"
	".notes-window .gallery flowboxchild:selected .card-paper { border: 2px solid @g4_accent; }\n"
	".notes-window .card-title { font-size: 8.25pt; color: @g4_text; }\n"
	".notes-window .card-date { font-size: 7.5pt; color: @g4_text_secondary; }\n";

static void build(void)
{
	GtkWidget *win = gtk_application_window_new(notes_app);
	w.win = GTK_WINDOW(win);
	gtk_window_set_title(w.win, _("Notes"));
	gtk_window_set_default_size(w.win, set_w, set_h);
	add_class(win, "notes-window");

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	/* The toolbar: list or gallery, the folders, delete and new; the
	 * note's table, checklist and styles; a picture and sharing; the search. */
	GtkWidget *tb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	add_class(tb, "g4-toolbar");
	/* no title bar: g4-wm's lights sit at the toolbar's left, in this room */
	GtkWidget *lights = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_size_request(lights, FRAME_LIGHTS - 8, -1);
	gtk_box_pack_start(GTK_BOX(tb), lights, FALSE, FALSE, 0);
	GtkWidget *views = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(views, "linked");
	add_class(views, "g4-segmented");
	w.b_list = gtk_toggle_button_new();
	gtk_container_add(GTK_CONTAINER(w.b_list), gtk_image_new_from_icon_name("view-list-symbolic", GTK_ICON_SIZE_MENU));
	gtk_widget_set_tooltip_text(w.b_list, _("Show the notes in a list"));
	w.b_gallery = gtk_toggle_button_new();
	gtk_container_add(GTK_CONTAINER(w.b_gallery), gtk_image_new_from_icon_name("view-app-grid-symbolic", GTK_ICON_SIZE_MENU));
	gtk_widget_set_tooltip_text(w.b_gallery, _("Show the notes as a gallery"));
	for (int i = 0; i < 2; i++) {
		GtkWidget *b = i ? w.b_gallery : w.b_list;
		gtk_widget_set_focus_on_click(b, FALSE);
		g_signal_connect(b, "clicked", G_CALLBACK(on_view_button), NULL);
		gtk_box_pack_start(GTK_BOX(views), b, FALSE, FALSE, 0);
	}
	gtk_widget_set_valign(views, GTK_ALIGN_CENTER);
	w.b_sidebar = tool("sidebar-show-symbolic", _("Show or hide the folders"), cmd_sidebar);
	w.b_delete = tool("user-trash-symbolic", _("Delete the note"), cmd_delete_note);
	w.b_new = tool("document-edit-symbolic", _("New note"), cmd_new_note);
	w.b_table = tool(NULL, _("Add a table"), cmd_table);
	gtk_container_add(GTK_CONTAINER(w.b_table), table_glyph());
	w.b_check = tool("checkbox-checked-symbolic", _("Make a checklist"), cmd_checklist);
	w.b_style = gtk_button_new_with_label(_("Aa"));
	gtk_widget_set_tooltip_text(w.b_style, _("Title, headings and lists"));
	gtk_widget_set_focus_on_click(w.b_style, FALSE);
	gtk_widget_set_valign(w.b_style, GTK_ALIGN_CENTER);
	add_class(w.b_style, "style-button");
	g_signal_connect(w.b_style, "clicked", G_CALLBACK(on_style_button), NULL);
	w.b_picture = tool("image-x-generic-symbolic", _("Add a picture"), cmd_picture);
	w.b_share = gtk_menu_button_new();
	gtk_container_add(GTK_CONTAINER(w.b_share), gtk_image_new_from_icon_name("document-send-symbolic", GTK_ICON_SIZE_MENU));
	gtk_widget_set_tooltip_text(w.b_share, _("Share the note"));
	gtk_widget_set_focus_on_click(w.b_share, FALSE);
	gtk_widget_set_valign(w.b_share, GTK_ALIGN_CENTER);
	GMenu *share = g_menu_new();
	g_menu_append(share, _("Mail"), "app.mail-note");
	g_menu_append(share, _("Export as Text…"), "app.export-text");
	g_menu_append(share, _("Export as Web Page…"), "app.export-html");
	gtk_menu_button_set_menu_model(GTK_MENU_BUTTON(w.b_share), G_MENU_MODEL(share));
	g_object_unref(share);
	w.search = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(w.search), _("Search"));
	gtk_entry_set_width_chars(GTK_ENTRY(w.search), 18);
	gtk_widget_set_valign(w.search, GTK_ALIGN_CENTER);
	g_signal_connect(w.search, "search-changed", G_CALLBACK(on_search), NULL);
	g_signal_connect(w.search, "changed", G_CALLBACK(on_search_typed), NULL);
	GtkWidget *order[] = {views, w.b_sidebar, NULL, w.b_delete, w.b_new, NULL, w.b_table, w.b_check, w.b_style,
			      NULL, w.b_picture, w.b_share};
	for (guint i = 0; i < G_N_ELEMENTS(order); i++)
		gtk_box_pack_start(GTK_BOX(tb), order[i] ? order[i] : gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), FALSE,
				   FALSE, order[i] ? 0 : 6);
	gtk_box_pack_end(GTK_BOX(tb), w.search, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), tb, FALSE, FALSE, 0);

	/* The folders: the sidebar (the one widget that paints it: glass may frost it). */
	w.side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(w.side, "g4-sidebar");
	w.folders = gtk_list_box_new();
	gtk_list_box_set_header_func(GTK_LIST_BOX(w.folders), folder_heading, NULL, NULL);
	g_signal_connect(w.folders, "row-selected", G_CALLBACK(on_folder_selected), NULL);
	g_signal_connect(w.folders, "button-press-event", G_CALLBACK(on_folders_press), NULL);
	GtkWidget *fsw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(fsw), w.folders);
	gtk_box_pack_start(GTK_BOX(w.side), fsw, TRUE, TRUE, 0);
	GtkWidget *nf = gtk_button_new_with_label(_("New Folder"));
	gtk_button_set_image(GTK_BUTTON(nf), gtk_image_new_from_icon_name("list-add-symbolic", GTK_ICON_SIZE_MENU));
	gtk_button_set_always_show_image(GTK_BUTTON(nf), TRUE);
	gtk_button_set_relief(GTK_BUTTON(nf), GTK_RELIEF_NONE);
	gtk_widget_set_halign(nf, GTK_ALIGN_START);
	g_signal_connect_swapped(nf, "clicked", G_CALLBACK(cmd_new_folder), NULL);
	GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(foot, "g4-sidebar-footer");
	gtk_box_pack_start(GTK_BOX(foot), nf, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(w.side), foot, FALSE, FALSE, 0);

	/* The notes. */
	w.notes = gtk_list_box_new();
	add_class(w.notes, "notes-list");
	gtk_list_box_set_header_func(GTK_LIST_BOX(w.notes), notes_header, NULL, NULL);
	g_signal_connect(w.notes, "row-selected", G_CALLBACK(on_note_selected), NULL);
	g_signal_connect(w.notes, "button-press-event", G_CALLBACK(on_notes_press), NULL);
	g4_click_watch(&w.clicks, w.notes, row_note, on_note_clicked);
	GtkWidget *nsw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(nsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(nsw), w.notes);
	w.list_empty = gtk_label_new(_("No Notes"));
	add_class(w.list_empty, "list-empty");
	w.list_stack = gtk_stack_new();
	add_class(w.list_stack, "notes-list-pane");
	add_class(w.list_stack, "g4-content");
	add_class(w.notes, "g4-inset-list");
	gtk_stack_add_named(GTK_STACK(w.list_stack), nsw, "list");
	GtkWidget *empty_bg = gtk_event_box_new();
	add_class(empty_bg, "view");
	gtk_container_add(GTK_CONTAINER(empty_bg), w.list_empty);
	gtk_stack_add_named(GTK_STACK(w.list_stack), empty_bg, "empty");

	/* The note. */
	GtkWidget *pane = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(pane, "note-pane");
	add_class(pane, "g4-content");
	w.date = gtk_label_new("");
	add_class(w.date, "note-when");
	w.editor = editor_new();
	g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(w.editor)), "changed", G_CALLBACK(on_changed), NULL);
	GtkWidget *esw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(esw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(esw), w.editor);
	gtk_box_pack_start(GTK_BOX(pane), w.date, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(pane), esw, TRUE, TRUE, 0);
	w.editor_stack = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(w.editor_stack), pane, "note");
	GtkWidget *none = gtk_event_box_new();
	add_class(none, "note-pane");
	add_class(none, "g4-content");
	w.unread = gtk_label_new("");
	add_class(w.unread, "list-empty");
	gtk_container_add(GTK_CONTAINER(none), w.unread);
	gtk_stack_add_named(GTK_STACK(w.editor_stack), none, "none");

	w.inner = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_paned_pack1(GTK_PANED(w.inner), w.list_stack, FALSE, FALSE);
	gtk_paned_pack2(GTK_PANED(w.inner), w.editor_stack, TRUE, FALSE);
	gtk_paned_set_position(GTK_PANED(w.inner), set_list);
	/* the gallery: the cards, in place of the list and the note */
	w.gallery = gtk_flow_box_new();
	add_class(w.gallery, "gallery");
	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(w.gallery), GTK_SELECTION_SINGLE);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(w.gallery), TRUE);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(w.gallery), 12);
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(w.gallery), 18);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(w.gallery), 14);
	gtk_widget_set_valign(w.gallery, GTK_ALIGN_START);
	g_signal_connect(w.gallery, "selected-children-changed", G_CALLBACK(on_card_selected), NULL);
	g_signal_connect(w.gallery, "child-activated", G_CALLBACK(on_card_open), NULL);
	GtkWidget *gsw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(gsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	add_class(gsw, "g4-content");
	gtk_container_add(GTK_CONTAINER(gsw), w.gallery);
	w.main_stack = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(w.main_stack), w.inner, "panes");
	gtk_stack_add_named(GTK_STACK(w.main_stack), gsw, "gallery");

	w.outer = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_paned_pack1(GTK_PANED(w.outer), w.side, FALSE, FALSE);
	gtk_paned_pack2(GTK_PANED(w.outer), w.main_stack, TRUE, FALSE);
	gtk_paned_set_position(GTK_PANED(w.outer), set_side);
	gtk_box_pack_start(GTK_BOX(box), w.outer, TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(win), box);

	g_signal_connect(win, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(win, "delete-event", G_CALLBACK(on_delete_event), NULL);
	g_signal_connect(win, "destroy", G_CALLBACK(on_win_destroy), NULL);
	if (g_getenv("G4_NOTES_TEST"))
		g_signal_connect_after(win, "draw", G_CALLBACK(on_test_draw), NULL);
	g4_glass_attach(w.win, w.side);
	g4_frame_integrate(w.win, tb, FRAME_ROW);
	gtk_widget_show_all(box);
	gtk_widget_set_visible(w.side, w.sidebar);
	w.filling = TRUE;   /* (not a click: the view it was left in is still to come) */
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w.b_list), TRUE);
	w.filling = FALSE;
}

/* ---- Tests: G4_NOTES_TEST="step,step,..." a step every 0.7 s ---- */

static char **test_steps;
static int test_at;

static int test_still, test_slowly;
/* (somebody scrolls to the list's end on a computer that's just fast enough: with each picture a window's height, and no time left between them) */
static gboolean on_test_scroll(GtkWidget *wd, GdkFrameClock *c, gpointer u)
{
	(void)wd; (void)c; (void)u;
	if (test_slowly && (w.rows.look || w.rows.later))
		return G_SOURCE_CONTINUE;       /* (as somebody who reads: on once the rows in sight are filled) */
	GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes));
	double at = gtk_adjustment_get_value(a), end = gtk_adjustment_get_upper(a) - gtk_adjustment_get_page_size(a);
	test_still = at < end - 1 ? 0 : test_still + 1;
	gtk_adjustment_set_value(a, MIN(at + gtk_adjustment_get_page_size(a), end));
	gtk_widget_queue_draw(GTK_WIDGET(w.win));
	g_usleep(20000);
	return test_still < 5 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

/* (and somebody who reads the list from its end to its top: does what they look at stay where it is?) */
static double test_moved;
static gboolean on_test_back(GtkWidget *wd, GdkFrameClock *c, gpointer u)
{
	(void)wd; (void)c; (void)u;
	static GtkWidget *row;
	static double was;
	GtkAllocation p;
	if (w.rows.look || w.rows.id || w.rows.later)      /* (whoever reads takes longer than that) */
		return G_SOURCE_CONTINUE;
	GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes));
	double at = gtk_adjustment_get_value(a), page = gtk_adjustment_get_page_size(a);
	if (row) {
		gtk_widget_get_allocation(row, &p);
		test_moved = MAX(test_moved, ABS(p.y - at - was));
	}
	if (at <= 0) {
		row = NULL;
		test_still = 5;
		return G_SOURCE_REMOVE;
	}
	at = MAX(at - page * .9, 0);
	gtk_adjustment_set_value(a, at);
	row = GTK_WIDGET(gtk_list_box_get_row_at_y(GTK_LIST_BOX(w.notes), (int)(at + page / 2)));
	gtk_widget_get_allocation(row, &p);
	was = p.y - at;
	return G_SOURCE_CONTINUE;
}

/* (what a screen reader is told of a row: its name, else what its labels say) */
static void test_said(AtkObject *o, GString *to)
{
	const char *name = atk_object_get_name(o);
	if (name && *name)
		g_string_append_printf(to, "%s ", name);
	for (int i = 0; !(name && *name) && i < atk_object_get_n_accessible_children(o); i++) {
		AtkObject *child = atk_object_ref_accessible_child(o, i);
		test_said(child, to);
		g_object_unref(child);
	}
}

/* The list flicked on, a page with each picture: what's to be seen of it then, and of the same place once it stands still. */
static cairo_surface_t *test_flicked;
static int test_pages, test_blank;

static cairo_surface_t *test_page(void)
{
	GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes));
	cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, gtk_widget_get_allocated_width(w.notes), (int)gtk_adjustment_get_page_size(a));
	cairo_t *cr = cairo_create(s);
	cairo_translate(cr, 0, -gtk_adjustment_get_value(a));
	gtk_widget_draw(w.notes, cr);
	cairo_destroy(cr);
	cairo_surface_flush(s);
	return s;
}

static void test_in_sight(GtkWidget *row, gpointer empty)
{
	GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes));
	GtkAllocation p;
	gtk_widget_get_allocation(row, &p);
	if (p.y + p.height > gtk_adjustment_get_value(a) && p.y < gtk_adjustment_get_value(a) + gtk_adjustment_get_page_size(a))
		*(int *)empty += g4_rows_is_empty(row);
}

static gboolean on_test_flick(GtkWidget *wd, GdkFrameClock *c, gpointer u)
{
	(void)wd; (void)c; (void)u;
	GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes));
	if (test_pages++ < 20) {
		gtk_adjustment_set_value(a, gtk_adjustment_get_value(a) + gtk_adjustment_get_page_size(a));
		return G_SOURCE_CONTINUE;
	}
	w.rows.moved = g_get_monotonic_time() + G_USEC_PER_SEC;         /* (however slow this computer is) */
	if (test_pages < 24)
		return G_SOURCE_CONTINUE;
	gtk_container_foreach(GTK_CONTAINER(w.notes), test_in_sight, &test_blank);
	test_flicked = test_page();
	w.rows.moved = 0;
	g4_rows_look(&w.rows);
	return G_SOURCE_REMOVE;
}

/* What a screen reader is told by itself about the rows: that one has the focus, and that one has another name. */
static GString *test_heard;

static gboolean on_test_state(GSignalInvocationHint *hint, guint n, const GValue *v, gpointer u)
{
	(void)hint; (void)n; (void)u;
	AtkObject *o = g_value_get_object(v);
	GtkWidget *row = GTK_IS_ACCESSIBLE(o) ? gtk_accessible_get_widget(GTK_ACCESSIBLE(o)) : NULL;
	if (row && GTK_IS_LIST_BOX_ROW(row) && !g_strcmp0(g_value_get_string(v + 1), "focused") && g_value_get_boolean(v + 2)) {
		g_string_append(test_heard, g4_rows_is_empty(row) ? "focus, empty: " : "focus, filled: ");
		test_said(o, test_heard);
		g_string_append_c(test_heard, '\n');
	}
	return TRUE;
}

static gboolean on_test_renamed(GSignalInvocationHint *hint, guint n, const GValue *v, gpointer u)
{
	(void)hint; (void)n; (void)u;
	AtkObject *o = g_value_get_object(v);
	AtkPropertyValues *p = g_value_get_pointer(v + 1);
	GtkWidget *row = GTK_IS_ACCESSIBLE(o) ? gtk_accessible_get_widget(GTK_ACCESSIBLE(o)) : NULL;
	if (row && GTK_IS_LIST_BOX_ROW(row) && !strcmp(p->property_name, "accessible-name"))
		g_string_append(test_heard, "another name\n");
	return TRUE;
}

static gboolean test_step(gpointer u)
{
	(void)u;
	const char *s = test_steps[test_at];
	if (s && !strcmp(s, "flicked") && !test_flicked)
		return G_SOURCE_CONTINUE;
	if (s && !strcmp(s, "settled") && (w.rows.look || w.rows.id || w.rows.later || w.cards.look || w.cards.id || thumbs.head))
		return G_SOURCE_CONTINUE;       /* (until all that are seen are filled) */
	if (s && !strcmp(s, "hurried") && test_still < 5)
		return G_SOURCE_CONTINUE;
	if (!s) {
		g_strfreev(test_steps);
		test_steps = NULL;
		return G_SOURCE_REMOVE;
	}
	test_at++;
	g_printerr("test: %s\n", s);
	GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w.editor));
	if (g_str_has_prefix(s, "folder=")) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.folders), atoi(s + 7));
		if (r)
			gtk_list_box_select_row(GTK_LIST_BOX(w.folders), r);
	} else if (g_str_has_prefix(s, "note=")) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), atoi(s + 5));
		if (r)
			gtk_list_box_select_row(GTK_LIST_BOX(w.notes), r);
	} else if (g_str_has_prefix(s, "type=")) {
		g_autofree char *t = g_strcompress(s + 5);
		gtk_widget_grab_focus(w.editor);
		gtk_text_buffer_begin_user_action(b);
		gtk_text_buffer_insert_interactive_at_cursor(b, t, -1, TRUE);
		gtk_text_buffer_end_user_action(b);
	} else if (!strcmp(s, "return")) {
		GdkEvent *ev = gdk_event_new(GDK_KEY_PRESS);
		ev->key.window = g_object_ref(gtk_widget_get_window(w.editor));
		ev->key.keyval = GDK_KEY_Return;
		gtk_widget_event(w.editor, ev);
		gdk_event_free(ev);
	} else if (!strcmp(s, "end")) {
		GtkTextIter e;
		gtk_text_buffer_get_end_iter(b, &e);
		gtk_text_buffer_place_cursor(b, &e);
	} else if (g_str_has_prefix(s, "line=")) {
		GtkTextIter e;
		gtk_text_buffer_get_iter_at_line(b, &e, atoi(s + 5));
		gtk_text_buffer_place_cursor(b, &e);
	} else if (!strcmp(s, "selectline")) {
		GtkTextIter a, e;
		gtk_text_buffer_get_iter_at_mark(b, &a, gtk_text_buffer_get_insert(b));
		gtk_text_iter_set_line_offset(&a, 0);
		e = a;
		gtk_text_iter_forward_to_line_end(&e);
		gtk_text_buffer_select_range(b, &a, &e);
	} else if (!strcmp(s, "title")) cmd_title();
	else if (!strcmp(s, "heading")) cmd_heading();
	else if (!strcmp(s, "body")) cmd_body();
	else if (!strcmp(s, "bullets")) cmd_bullets();
	else if (!strcmp(s, "numbers")) cmd_numbers();
	else if (!strcmp(s, "check")) cmd_checklist();
	else if (!strcmp(s, "checked")) cmd_checked();
	else if (!strcmp(s, "bold")) cmd_bold();
	else if (!strcmp(s, "italic")) cmd_italic();
	else if (!strcmp(s, "indent")) cmd_indent();
	else if (!strcmp(s, "undo")) cmd_undo();
	else if (!strcmp(s, "redo")) cmd_redo();
	else if (!strcmp(s, "new")) cmd_new_note();
	else if (!strcmp(s, "pin")) cmd_pin();
	else if (!strcmp(s, "delete")) cmd_delete_note();
	else if (!strcmp(s, "save")) save_now();
	else if (!strcmp(s, "quit")) cmd_quit();
	else if (!strcmp(s, "stylemenu")) gtk_button_clicked(GTK_BUTTON(w.b_style));
	else if (!strcmp(s, "sidebar")) cmd_sidebar();
	else if (!strcmp(s, "table")) cmd_table();
	else if (!strcmp(s, "gallery")) set_view(TRUE, FALSE);
	else if (!strcmp(s, "list")) set_view(FALSE, FALSE);
	else if (g_str_has_prefix(s, "lastcell=")) {
		GtkWidget *f = gtk_window_get_focus(w.win);
		if (GTK_IS_ENTRY(f))
			gtk_entry_set_text(GTK_ENTRY(f), s + 9);
	} else if (g_str_has_prefix(s, "cell=")) {
		/* cell=WORDS: into the cell with the focus, then to the next (Tab) */
		GtkWidget *f = gtk_window_get_focus(w.win);
		if (GTK_IS_ENTRY(f)) {
			gtk_entry_set_text(GTK_ENTRY(f), s + 5);
			GdkEvent *ev = gdk_event_new(GDK_KEY_PRESS);
			ev->key.window = g_object_ref(gtk_widget_get_window(f));
			ev->key.keyval = GDK_KEY_Tab;
			gtk_widget_event(f, ev);
			gdk_event_free(ev);
		}
	} else if (g_str_has_prefix(s, "open=")) {
		GtkFlowBoxChild *c = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(w.gallery), atoi(s + 5));
		if (c)
			on_card_open(GTK_FLOW_BOX(w.gallery), c, NULL);
	}
	else if (g_str_has_prefix(s, "search=")) gtk_entry_set_text(GTK_ENTRY(w.search), s + 7);
	else if (g_str_has_prefix(s, "newfolder=")) {
		w.folder = store_folder_new(s + 10);
		fill_folders();
		fill_notes(0);
	} else if (!strcmp(s, "scroll")) {
		GtkTextIter e;
		gtk_text_buffer_get_end_iter(b, &e);
		gtk_text_buffer_place_cursor(b, &e);
		gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(w.editor), gtk_text_buffer_get_insert(b), 0, TRUE, 0, 1);
	} else if (!strcmp(s, "focuslist")) {
		GtkListBoxRow *r = gtk_list_box_get_selected_row(GTK_LIST_BOX(w.notes));
		if (r)
			gtk_widget_grab_focus(GTK_WIDGET(r));
	}
	else if (g_str_has_prefix(s, "sort=")) set_sort(atoi(s + 5));
	else if (g_str_has_prefix(s, "picture=")) editor_insert_picture(w.editor, s + 8, NULL);
	else if (g_str_has_prefix(s, "export-text=") || g_str_has_prefix(s, "export-html=")) {
		save_now();
		NoteInfo *n = store_note_info(w.note);
		g_autofree char *body = store_note_body(w.note);
		g_autofree char *out = s[7] == 'h' ? export_html(body, n ? n->title : "") : export_text(body);
		g_file_set_contents(s + 12, out, -1, NULL);
		note_info_free(n);
	} else if (g_str_has_prefix(s, "menu=")) {
		GtkWidget *bar = g4_menu_bar_in(w.win);
		GList *tops = bar ? gtk_container_get_children(GTK_CONTAINER(bar)) : NULL;
		GtkWidget *top = g_list_nth_data(tops, (guint)atoi(s + 5));
		if (top)
			gtk_menu_shell_select_item(GTK_MENU_SHELL(bar), top);
		g_list_free(tops);
	} else if (!strcmp(s, "nomenu")) {
		if (g4_menu_bar_in(w.win))
			gtk_menu_shell_deactivate(GTK_MENU_SHELL(g4_menu_bar_in(w.win)));
	}
	else if (!strcmp(s, "jump")) {
		GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes));
		gtk_adjustment_set_value(a, gtk_adjustment_get_upper(a));
	}
	else if (!strcmp(s, "hurry") || !strcmp(s, "read")) {
		test_slowly = !strcmp(s, "read");
		test_still = 0;
		if (test_slowly)
			gtk_adjustment_set_value(gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes)), 0);
		gtk_widget_add_tick_callback(w.notes, on_test_scroll, NULL, NULL);
	}
	else if (!strcmp(s, "back")) {
		test_still = 0;
		test_moved = 0;
		gtk_widget_add_tick_callback(w.notes, on_test_back, NULL, NULL);
	}
	else if (!strcmp(s, "flicked")) ;
	else if (!strcmp(s, "flick"))
		gtk_widget_add_tick_callback(w.notes, on_test_flick, NULL, NULL);
	else if (g_str_has_prefix(s, "titles=")) {
		cairo_surface_t *now = test_page();
		int wide = cairo_image_surface_get_stride(now) / 4, ink = 0, other = 0, empty = 0;
		const guint32 *p = (const guint32 *)(void *)cairo_image_surface_get_data(test_flicked), *q = (const guint32 *)(void *)cairo_image_surface_get_data(now);
		for (int i = 0; i < wide * cairo_image_surface_get_height(now); i++)
			if (p[i] != p[wide + 1]) {
				ink++;
				other += p[i] != q[i];
			}
		gtk_container_foreach(GTK_CONTAINER(w.notes), test_in_sight, &empty);
		g_autofree char *o = g_strdup_printf("flicked %d empty, %s; still %d empty, %d other\n", test_blank, ink > 500 ? "titles" : "nothing drawn", empty, other);
		g_file_set_contents(s + 7, o, -1, NULL);
		cairo_surface_destroy(now);
		cairo_surface_destroy(test_flicked);
	}
	else if (!strcmp(s, "listen")) {
		test_heard = g_string_new(NULL);
		g_signal_add_emission_hook(g_signal_lookup("state-change", ATK_TYPE_OBJECT), 0, on_test_state, NULL, NULL);
		g_signal_add_emission_hook(g_signal_lookup("property-change", ATK_TYPE_OBJECT), 0, on_test_renamed, NULL, NULL);
	}
	else if (g_str_has_prefix(s, "heard=")) {
		GtkWidget *row = gtk_window_get_focus(GTK_WINDOW(w.win));
		g_string_append(test_heard, row && GTK_IS_LIST_BOX_ROW(row) && !g4_rows_is_empty(row) ? "now, filled: " : "now: ");
		if (row)
			test_said(gtk_widget_get_accessible(row), test_heard);
		g_string_append_c(test_heard, '\n');
		g_file_set_contents(s + 6, test_heard->str, -1, NULL);
	}
	else if (g_str_has_prefix(s, "say=")) {
		GString *o = g_string_new(NULL);
		AtkObject *list = gtk_widget_get_accessible(w.notes);
		for (int i = 0; i < atk_object_get_n_accessible_children(list); i++) {
			AtkObject *row = atk_object_ref_accessible_child(list, i);
			GString *said = g_string_new(NULL);
			test_said(row, said);
			g_strdelimit(said->str, "\n", ' ');
			g_string_append_printf(o, "%s\n", said->str);
			g_string_free(said, TRUE);
			g_object_unref(row);
		}
		g_file_set_contents(s + 4, o->str, -1, NULL);
		g_string_free(o, TRUE);
	}
	else if (g_str_has_prefix(s, "rows=")) {
		/* the list as it is now, a line for each row; then the cards; then the note shown */
		GString *o = g_string_new(NULL);
		GtkListBoxRow *r;
		for (int i = 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), i)); i++) {
			GtkWidget *h = gtk_list_box_row_get_header(r);
			g_string_append_printf(o, "%s%s%" G_GINT64_FORMAT "%s\n", h ? gtk_label_get_text(GTK_LABEL(h)) : "", h ? ": " : "",
					       get_id(r), gtk_list_box_row_is_selected(r) ? " chosen" : "");
		}
		GtkFlowBoxChild *c;
		for (int i = 0; (c = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(w.gallery), i)); i++)
			g_string_append_printf(o, "card %" G_GINT64_FORMAT "%s\n", get_id(c), gtk_flow_box_child_is_selected(c) ? " chosen" : "");
		GtkAdjustment *a = gtk_list_box_get_adjustment(GTK_LIST_BOX(w.notes));
		guint seen = 0;
		for (int i = 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.notes), i)); i++) {
			GtkAllocation p;
			gtk_widget_get_allocation(GTK_WIDGET(r), &p);
			seen += p.y + p.height > gtk_adjustment_get_value(a) && p.y < gtk_adjustment_get_value(a) + gtk_adjustment_get_page_size(a) &&
				g4_rows_is_empty(GTK_WIDGET(r));
		}
		g_string_append_printf(o, "note %" G_GINT64_FORMAT "\nat %.0f\nhigh %.0f\nempty %u\nsight %u\nmoved %.0f\n", w.note,
				       gtk_adjustment_get_value(a), gtk_adjustment_get_upper(a), g4_rows_empty(&w.rows), seen, test_moved);
		g_file_set_contents(s + 5, o->str, -1, NULL);
		g_string_free(o, TRUE);
	}
	else if (g_str_has_prefix(s, "dump=")) {
		g_autofree char *body = editor_save(w.editor, NULL, NULL, NULL, NULL);
		g_file_set_contents(s + 5, body, -1, NULL);
	}
	return G_SOURCE_CONTINUE;
}

/* ---- Starting and stopping ---- */

/* The G4 theme's colour names (g4_text, g4_accent...), for when another GTK theme is in use: the theme's own
 * colors-light.css at the lowest priority, so when G4 is the theme its colours (Light or Dark) always win,
 * and under any other theme no window of ours goes black for want of a name. */
static void g4_colour_fallback(void)
{
	static gboolean done;
	if (done)
		return;
	done = TRUE;
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		gboolean have = g_file_test(f, G_FILE_TEST_EXISTS);
		if (have) {
			GtkCssProvider *p = gtk_css_provider_new();
			if (gtk_css_provider_load_from_path(p, f, NULL))
				gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
									  GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
			g_object_unref(p);
		}
		g_free(f);
		if (have)
			return;
	}
}

void notes_startup(void)
{
	gdk_set_program_class("Notes");
	gtk_window_set_default_icon_name("g4-notes");
	GError *e = NULL;
	if (!store_open(&e)) {
		if (notes_waiting())
			exit(1);        /* (nobody is there to be told: said when Notes is opened) */
		GtkWidget *m = gtk_message_dialog_new(NULL, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK,
						      _("Notes can’t open its notes."));
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", e ? e->message : "");
		gtk_dialog_run(GTK_DIALOG(m));
		gtk_widget_destroy(m);
		g_clear_error(&e);
		exit(1);
	}
	store_tidy();
	settings_load();
	g4_colour_fallback();
	GtkCssProvider *p = gtk_css_provider_new();
	gtk_css_provider_load_from_data(p, css, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
						  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(p);
	menus_install();
	build();
	w.folder = set_folder;
	fill_folders();
	fill_notes(set_note ? set_note : 0);
	if (w.as_gallery)
		set_view(TRUE, FALSE);
	store_changed();                /* (from here on) */
	const char *test = g_getenv("G4_NOTES_TEST");
	if (test && *test) {
		test_steps = g_strsplit(test, ",", -1);
		g_timeout_add(700, test_step, NULL);
	}
}

void notes_activate(void)
{
	/* Its window closed and Notes stayed running (linger.h): a new one, at the folder
	 * and note it was showing. */
	if (!w.win) {
		settings_load();
		build();
		w.folder = set_folder;
		fill_folders();
		fill_notes(set_note ? set_note : 0);
		if (w.as_gallery)
			set_view(TRUE, FALSE);
	}
	gtk_window_present(w.win);
}

/* Started ahead of time, its window was drawn hours ago perhaps: the list again if the day is another one by now, or
 * the notes are. */
void notes_fresh(void)
{
	gboolean changed = store_changed();
	if (!w.win || (!changed && w.day == this_day()))
		return;
	if (changed)
		fill_folders();
	fill_notes(w.note);
}

void notes_shutdown(void)
{
	save_now();
	store_close();
}
