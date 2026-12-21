/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * Changing songs' details and artwork. A song is never edited in place: its file is copied beside itself,
 * the copy changed and written out to the disk, and only then put in the song's place. So a full disk, a crash or
 * a flat battery leaves the song as it was. It's done away from the window, a song at a time.
 *
 * Song Info: the window for it, for one song or many (a detail that differs says so, and only the details
 * changed are written).
 */
#include "music.h"
#include <errno.h>
#include <fcntl.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <taglib/tag_c.h>

static const char *const PROPS[TAG_N] = {"TITLE", "ARTIST", "ALBUM", "ALBUMARTIST", "COMPOSER", "GENRE", "DATE",
					 "TRACKNUMBER", "DISCNUMBER"};

TagEdit *tag_edit_new(const char *path)
{
	TagEdit *e = g_new0(TagEdit, 1);
	e->path = g_strdup(path);
	return e;
}

void tag_edit_set(TagEdit *e, TagField f, const char *value)
{
	g_free(e->to[f]);
	e->to[f] = g_strdup(value ? value : "");
}

void tag_edit_free(TagEdit *e)
{
	for (int i = 0; i < TAG_N; i++)
		g_free(e->to[i]);
	g_free(e->path);
	if (e->art)
		g_bytes_unref(e->art);
	g_free(e);
}

static gboolean fail(GError **err, const char *why)
{
	g_set_error_literal(err, G_IO_ERROR, G_IO_ERROR_FAILED, why);
	return FALSE;
}

static gboolean change(const char *copy, TagEdit *e, GError **err)
{
	TagLib_File *f = taglib_file_new(copy);
	if (!f || !taglib_file_is_valid(f)) {
		if (f)
			taglib_file_free(f);
		return fail(err, "This kind of file can't hold a song's details.");
	}
	for (int i = 0; i < TAG_N; i++) {
		if (!e->to[i])
			continue;
		g_autofree char *v = g_strdup(e->to[i]);
		if ((i == TAG_NUMBER || i == TAG_DISC) && *v) {
			/* "3/12": the 12 stays */
			char **was = taglib_property_get(f, PROPS[i]);
			const char *of = was && was[0] ? strchr(was[0], '/') : NULL;
			if (of) {
				char *both = g_strconcat(v, of, NULL);
				g_free(v);
				v = both;
			}
			if (was)
				taglib_property_free(was);
		}
		taglib_property_set(f, PROPS[i], *v ? v : NULL);
	}
	gboolean ok = TRUE;
	if (e->drop_art) {
		ok = taglib_complex_property_set(f, "PICTURE", NULL);
	} else if (e->art) {
		gsize n;
		const char *d = g_bytes_get_data(e->art, &n);
		const char *mime = n > 3 && !memcmp(d, "\x89PNG", 4) ? "image/png" : "image/jpeg";
		TAGLIB_COMPLEX_PROPERTY_PICTURE(pic, d, n, "", mime, "Front Cover");
		ok = taglib_complex_property_set(f, "PICTURE", pic);
	}
	if (!ok) {
		taglib_file_free(f);
		return fail(err, "This kind of file can't hold artwork.");
	}
	ok = taglib_file_save(f);
	taglib_file_free(f);
	return ok ? TRUE : fail(err, "The change couldn't be written.");
}

/* The copy as written reads back as a song of the same length with the details asked for. */
static gboolean reads_back(const char *copy, const char *was, TagEdit *e)
{
	TagLib_File *f = taglib_file_new(copy), *o = taglib_file_new(was);
	gboolean ok = f && o && taglib_file_is_valid(f) && taglib_file_is_valid(o);
	if (ok) {
		const TagLib_AudioProperties *a = taglib_file_audioproperties(f), *b = taglib_file_audioproperties(o);
		ok = !a == !b && (!a || taglib_audioproperties_length(a) == taglib_audioproperties_length(b));
	}
	for (int i = 0; ok && i <= TAG_ALBUM; i++) {
		if (!e->to[i])
			continue;
		char **v = taglib_property_get(f, PROPS[i]);
		ok = !strcmp(v && v[0] ? v[0] : "", e->to[i]);
		if (v)
			taglib_property_free(v);
	}
	if (f)
		taglib_file_free(f);
	if (o)
		taglib_file_free(o);
	return ok;
}

gboolean tags_write_one(TagEdit *e, GError **err)
{
	/* (a link: the song it leads to is changed, not the link) */
	g_autofree char *real = realpath(e->path, NULL);
	struct stat st;
	if (!real || stat(real, &st))
		return fail(err, g_strerror(errno));
	if (access(real, W_OK))
		return fail(err, "You can't change this file: it's locked, or on a disc that can only be read.");
	g_autofree char *dir = g_path_get_dirname(real), *base = g_path_get_basename(real);
	struct statvfs v;
	guint64 need = (guint64)st.st_size + (e->art ? g_bytes_get_size(e->art) : 0) + (1 << 20);
	if (!statvfs(dir, &v) && (guint64)v.f_bavail * v.f_frsize < need)
		return fail(err, "The disk is full.");
	/* TagLib knows a file by its ending; a name starting with a full stop isn't taken for a song. */
	const char *dot = strrchr(base, '.');
	g_autofree char *name = g_strdup_printf(".g4-music-%d-%u%s", (int)getpid(), g_random_int(), dot ? dot : "");
	g_autofree char *copy = g_build_filename(dir, name, NULL);
	g_autoptr(GFile) from = g_file_new_for_path(real), to = g_file_new_for_path(copy);
	gboolean ok = g_file_copy(from, to, G_FILE_COPY_ALL_METADATA, NULL, NULL, NULL, err) && change(copy, e, err);
	if (ok) {
		int fd = open(copy, O_RDONLY | O_CLOEXEC);
		ok = fd >= 0 && fsync(fd) == 0;
		if (fd >= 0)
			ok = close(fd) == 0 && ok;
		ok = ok && reads_back(copy, real, e);     /* (TagLib doesn't say when a write fell short) */
		if (ok) {
			struct timespec t[2] = {{0, UTIME_NOW}, {0, UTIME_NOW}};
			utimensat(AT_FDCWD, copy, t, 0);          /* (so it's seen to have changed) */
			ok = rename(copy, real) == 0;
		}
		if (!ok)
			fail(err, "The change couldn't be written.");
	}
	if (!ok)
		unlink(copy);
	return ok;
}

/* ---- Many, away from the window ---- */

typedef struct {
	GPtrArray *edits;
	char *what;                /* "Updated “Album”" */
	GPtrArray *paths;          /* those changed */
	char *first_error, *first_file;
	int failed, done;
} Batch;

static gboolean said_progress(gpointer data)
{
	Batch *b = data;
	g_autofree char *m = g_strdup_printf("Changing songs… %d of %u", g_atomic_int_get(&b->done), b->edits->len);
	ui_status(m);
	return G_SOURCE_REMOVE;
}

static void batch_thread(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)c;
	Batch *b = data;
	gint64 said = g_get_monotonic_time();
	for (guint i = 0; i < b->edits->len; i++) {
		TagEdit *e = b->edits->pdata[i];
		g_autoptr(GError) err = NULL;
		if (tags_write_one(e, &err)) {
			g_ptr_array_add(b->paths, g_strdup(e->path));
		} else {
			if (!b->failed++) {
				b->first_error = g_strdup(err ? err->message : "");
				b->first_file = g_filename_display_basename(e->path);
			}
		}
		g_atomic_int_set(&b->done, i + 1);
		if (g_get_monotonic_time() - said > 400000 && i + 1 < b->edits->len) {
			said = g_get_monotonic_time();
			g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, said_progress, b, NULL);
		}
	}
	g_task_return_boolean(t, TRUE);
}

static void batch_free(Batch *b)
{
	while (g_idle_remove_by_data(b))
		;
	g_ptr_array_unref(b->edits);
	g_ptr_array_unref(b->paths);
	g_free(b->what); g_free(b->first_error); g_free(b->first_file);
	g_free(b);
}

static int writing;

gboolean tags_writing(void)
{
	return writing > 0;
}

static void batch_done(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)r;
	Batch *b = u;
	writing--;
	if (!app_window) {
		/* (the window was closed meanwhile: the next start sees the songs changed) */
	} else if (b->failed) {
		g_autofree char *head = b->failed == 1 ? g_strdup_printf("“%s” couldn't be changed", b->first_file)
						       : g_strdup_printf("%d songs couldn't be changed", b->failed);
		g_autofree char *more = b->failed == 1 ? g_strdup_printf("%s The song is as it was.", b->first_error)
						       : g_strdup_printf("The first was “%s”. %s They are as they were.", b->first_file,
									 b->first_error);
		ui_status(NULL);
		ui_show_error(head, more);
	} else {
		ui_status(b->what);
	}
	if (b->paths->len && app_window)
		lib_read_again(b->paths);
	batch_free(b);
	g_application_release(g_application_get_default());
}

/* EDITS (TagEdit*, taken) are written, the library shows them, and WHAT is said when it's done. */
void tags_write(GPtrArray *edits, const char *what)
{
	Batch *b = g_new0(Batch, 1);
	b->edits = edits;
	b->what = g_strdup(what);
	b->paths = g_ptr_array_new_with_free_func(g_free);
	writing++;
	g_application_hold(g_application_get_default());   /* (closing the window doesn't leave it half done) */
	GTask *t = g_task_new(NULL, NULL, batch_done, b);
	g_task_set_task_data(t, b, NULL);
	g_task_run_in_thread(t, batch_thread);
	g_object_unref(t);
}

/* ---- Song Info ---- */

typedef struct {
	GtkWidget *win, *art, *drop, *entry[TAG_N];
	GPtrArray *tracks;         /* Track*, a ref each */
	char *was[TAG_N];          /* NULL: they differ */
	GBytes *new_art;
	gboolean no_art;
	cairo_surface_t *shown;
	int scale;
} Info;

static const char *const LABELS[TAG_N] = {"Name", "Artist", "Album", "Album Artist", "Composer", "Genre", "Year", "Track", "Disc"};

static char *value_of(const Track *t, TagField f)
{
	int n = 0;
	const char *s = NULL;
	switch (f) {
	case TAG_TITLE: s = t->title; break;
	case TAG_ARTIST: s = t->artist; break;
	case TAG_ALBUM: s = t->album; break;
	case TAG_ALBUM_ARTIST: s = t->album_artist; break;
	case TAG_COMPOSER: s = t->composer; break;
	case TAG_GENRE: s = t->genre; break;
	case TAG_YEAR: n = t->year; break;
	case TAG_NUMBER: n = t->number; break;
	case TAG_DISC: n = t->disc; break;
	default: break;
	}
	return n > 0 ? g_strdup_printf("%d", n) : g_strdup(s ? s : "");
}

static void info_free(Info *i)
{
	for (int k = 0; k < TAG_N; k++)
		g_free(i->was[k]);
	if (i->new_art)
		g_bytes_unref(i->new_art);
	if (i->shown)
		cairo_surface_destroy(i->shown);
	g_ptr_array_unref(i->tracks);
	g_free(i);
}

#define ART 128

static gboolean draw_art(GtkWidget *w, cairo_t *cr, Info *i)
{
	if (i->no_art || !i->shown) {
		art_placeholder(cr, w, 0, 0, ART);
		return TRUE;
	}
	cairo_scale(cr, (double)ART / i->scale, (double)ART / i->scale);
	cairo_set_source_surface(cr, i->shown, 0, 0);
	cairo_paint(cr);
	return TRUE;
}

static void show_pixbuf(Info *i, GdkPixbuf *p)
{
	int s = gtk_widget_get_scale_factor(i->art) * ART;
	g_autoptr(GdkPixbuf) sq = lib_square(p, s);
	if (i->shown)
		cairo_surface_destroy(i->shown);
	i->shown = sq ? gdk_cairo_surface_create_from_pixbuf(sq, 1, NULL) : NULL;
	i->scale = s;
	gtk_widget_queue_draw(i->art);
}

/* A picture chosen or dropped: kept as it is when it's a JPEG or PNG of a sensible size, else made one. */
static void take_picture(Info *i, const char *file)
{
	g_autoptr(GError) e = NULL;
	g_autoptr(GdkPixbuf) p = gdk_pixbuf_new_from_file(file, &e);
	char *d = NULL;
	gsize n = 0;
	if (!p) {
		ui_show_error("That isn't a picture Music can use", "Choose a JPEG or PNG picture.");
		return;
	}
	if (!g_file_get_contents(file, &d, &n, NULL))
		return;
	gboolean plain = n > 4 && (!memcmp(d, "\xff\xd8", 2) || !memcmp(d, "\x89PNG", 4));
	if (!plain || n > 1500000) {
		g_clear_pointer(&d, g_free);
		int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p);
		double k = MIN(1, 1000.0 / MAX(w, h));
		g_autoptr(GdkPixbuf) small = gdk_pixbuf_scale_simple(p, MAX(1, w * k), MAX(1, h * k), GDK_INTERP_BILINEAR);
		if (!small || !gdk_pixbuf_save_to_buffer(small, &d, &n, "jpeg", NULL, "quality", "90", NULL))
			return;
	}
	if (i->new_art)
		g_bytes_unref(i->new_art);
	i->new_art = g_bytes_new_take(d, n);
	i->no_art = FALSE;
	gtk_widget_set_sensitive(i->drop, TRUE);
	show_pixbuf(i, p);
}

static void on_choose_art(GtkButton *b, Info *i)
{
	(void)b;
	GtkWidget *d = gtk_file_chooser_dialog_new("Choose Artwork", GTK_WINDOW(i->win), GTK_FILE_CHOOSER_ACTION_OPEN,
						   "Cancel", GTK_RESPONSE_CANCEL, "Choose", GTK_RESPONSE_ACCEPT, NULL);
	GtkFileFilter *f = gtk_file_filter_new();
	gtk_file_filter_set_name(f, "Pictures");
	gtk_file_filter_add_pixbuf_formats(f);
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
	g_autofree char *file = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	if (file)
		take_picture(i, file);
}

static void on_remove_art(GtkButton *b, Info *i)
{
	i->no_art = TRUE;
	g_clear_pointer(&i->new_art, g_bytes_unref);
	gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
	gtk_widget_queue_draw(i->art);
}

static void on_art_drop(GtkWidget *w, GdkDragContext *c, int x, int y, GtkSelectionData *d, guint info, guint time, Info *i)
{
	(void)w; (void)x; (void)y; (void)info;
	g_auto(GStrv) uris = gtk_selection_data_get_uris(d);
	g_autofree char *f = uris && uris[0] ? g_filename_from_uri(uris[0], NULL, NULL) : NULL;
	gtk_drag_finish(c, f != NULL, FALSE, time);
	if (f)
		take_picture(i, f);
}

static void only_digits(GtkEditable *e, char *text, int len, int *at, gpointer u)
{
	(void)at; (void)u;
	for (int k = 0; k < (len < 0 ? (int)strlen(text) : len); k++)
		if (!g_ascii_isdigit(text[k])) {
			g_signal_stop_emission_by_name(e, "insert-text");
			gtk_widget_error_bell(GTK_WIDGET(e));
			return;
		}
}

static GtkWidget *dim(const char *s)
{
	GtkWidget *l = gtk_label_new(s);
	gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
	return l;
}

static char *facts(const Track *t)
{
	const char *dot = strrchr(t->path, '.');
	g_autofree char *kind = g_utf8_strup(dot ? dot + 1 : "", -1), *size = g_format_size(t->size), *len = nice_length(t->length);
	g_autofree char *plays = t->plays ? g_strdup_printf(" · played %d time%s", t->plays, t->plays == 1 ? "" : "s") : g_strdup("");
	return g_strdup_printf("%s · %s · %s%s", kind, len, size, plays);
}

static void apply(Info *i)
{
	g_autoptr(GPtrArray) edits = g_ptr_array_new_with_free_func((GDestroyNotify)tag_edit_free);
	gboolean any = i->new_art || i->no_art;
	g_autofree char *now[TAG_N] = {NULL};
	for (int f = 0; f < TAG_N; f++) {
		if (!i->entry[f])
			continue;
		g_autofree char *v = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(i->entry[f]))));
		/* They differ and nothing was written over that: left as they are */
		if (i->was[f] ? strcmp(v, i->was[f]) != 0 : *v != 0) {
			now[f] = g_steal_pointer(&v);
			any = TRUE;
		}
	}
	for (guint k = 0; any && k < i->tracks->len; k++) {
		Track *t = i->tracks->pdata[k];
		TagEdit *e = tag_edit_new(t->path);
		for (int f = 0; f < TAG_N; f++)
			if (now[f])
				tag_edit_set(e, f, now[f]);
		e->art = i->new_art ? g_bytes_ref(i->new_art) : NULL;
		e->drop_art = i->no_art;
		g_ptr_array_add(edits, e);
	}
	if (!edits->len)
		return;
	g_autofree char *what = edits->len == 1 ? g_strdup_printf("Updated “%s”", now[TAG_TITLE] && *now[TAG_TITLE] ? now[TAG_TITLE]
										   : ((Track *)i->tracks->pdata[0])->title)
						: g_strdup_printf("Updated %u songs", edits->len);
	tags_write(g_steal_pointer(&edits), what);
}

void ui_song_info(GPtrArray *tracks)
{
	Info *i = g_new0(Info, 1);
	i->tracks = g_ptr_array_new_with_free_func((GDestroyNotify)track_unref);
	for (guint k = 0; k < tracks->len; k++)
		if (((Track *)tracks->pdata[k])->path[0] == '/')
			g_ptr_array_add(i->tracks, track_ref(tracks->pdata[k]));
	if (!i->tracks->len) {
		info_free(i);
		return;
	}
	guint n = i->tracks->len;
	Track *first = i->tracks->pdata[0];
	i->win = gtk_dialog_new_with_buttons("Song Info", GTK_WINDOW(app_window),
					     GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, "Cancel", GTK_RESPONSE_CANCEL,
					     "Save", GTK_RESPONSE_OK, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(i->win), GTK_RESPONSE_OK);
	gtk_window_set_resizable(GTK_WINDOW(i->win), FALSE);
	gtk_style_context_add_class(gtk_widget_get_style_context(i->win), "g4-music");
	gtk_style_context_add_class(gtk_widget_get_style_context(i->win), "g4-sheet");
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(i->win));
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
	gtk_container_set_border_width(GTK_CONTAINER(h), 8);
	gtk_box_pack_start(GTK_BOX(box), h, TRUE, TRUE, 0);

	GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	i->art = gtk_drawing_area_new();
	gtk_widget_set_size_request(i->art, ART, ART);
	gtk_widget_set_tooltip_text(i->art, "Drop a picture here");
	g_signal_connect(i->art, "draw", G_CALLBACK(draw_art), i);
	static const GtkTargetEntry in[] = {{(char *)"text/uri-list", 0, 0}};
	gtk_drag_dest_set(i->art, GTK_DEST_DEFAULT_ALL, in, 1, GDK_ACTION_COPY);
	g_signal_connect(i->art, "drag-data-received", G_CALLBACK(on_art_drop), i);
	gtk_box_pack_start(GTK_BOX(left), i->art, FALSE, FALSE, 0);
	GtkWidget *add = gtk_button_new_with_label("Choose Artwork…");
	i->drop = gtk_button_new_with_label("Remove Artwork");
	g_signal_connect(add, "clicked", G_CALLBACK(on_choose_art), i);
	g_signal_connect(i->drop, "clicked", G_CALLBACK(on_remove_art), i);
	gtk_box_pack_start(GTK_BOX(left), add, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(left), i->drop, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(h), left, FALSE, FALSE, 0);
	/* The artwork now, when they're all of one album */
	gboolean one_album = TRUE;
	for (guint k = 1; k < n; k++)
		one_album = one_album && ((Track *)i->tracks->pdata[k])->alb == first->alb;
	g_autoptr(GdkPixbuf) cover = one_album && first->alb && first->alb->cover ? gdk_pixbuf_new_from_file(first->alb->cover, NULL) : NULL;
	if (cover)
		show_pixbuf(i, cover);
	gtk_widget_set_sensitive(i->drop, cover != NULL);

	GtkWidget *g = gtk_grid_new();
	gtk_grid_set_row_spacing(GTK_GRID(g), 7);
	gtk_grid_set_column_spacing(GTK_GRID(g), 8);
	if (n > 1) {
		g_autofree char *head = g_strdup_printf("%u songs. A detail you change is changed in all of them.", n);
		GtkWidget *l = dim(head);
		gtk_label_set_xalign(GTK_LABEL(l), 0);
		gtk_grid_attach(GTK_GRID(g), l, 0, 0, 6, 1);
	}
	int row = 1;
	for (int f = 0; f < TAG_N; f++) {
		if (n > 1 && f == TAG_TITLE)
			continue;                 /* (the same name for every song is never wanted) */
		i->was[f] = value_of(first, f);
		for (guint k = 1; k < n && i->was[f]; k++) {
			g_autofree char *v = value_of(i->tracks->pdata[k], f);
			if (strcmp(v, i->was[f]))
				g_clear_pointer(&i->was[f], g_free);
		}
		GtkWidget *e = i->entry[f] = gtk_entry_new();
		gtk_entry_set_text(GTK_ENTRY(e), i->was[f] ? i->was[f] : "");
		if (!i->was[f])
			gtk_entry_set_placeholder_text(GTK_ENTRY(e), f >= TAG_YEAR ? "Mixed" : "They differ");
		gtk_entry_set_activates_default(GTK_ENTRY(e), TRUE);
		GtkWidget *l = gtk_label_new_with_mnemonic(LABELS[f]);
		gtk_label_set_xalign(GTK_LABEL(l), 1);
		gtk_label_set_mnemonic_widget(GTK_LABEL(l), e);
		if (f < TAG_YEAR) {
			gtk_entry_set_width_chars(GTK_ENTRY(e), 36);
			gtk_grid_attach(GTK_GRID(g), l, 0, row, 1, 1);
			gtk_grid_attach(GTK_GRID(g), e, 1, row, 5, 1);
			row++;
		} else {
			/* Year, Track and Disc side by side */
			gtk_entry_set_width_chars(GTK_ENTRY(e), 5);
			gtk_entry_set_max_length(GTK_ENTRY(e), 4);
			g_signal_connect(e, "insert-text", G_CALLBACK(only_digits), NULL);
			gtk_grid_attach(GTK_GRID(g), l, (f - TAG_YEAR) * 2, row, 1, 1);
			gtk_grid_attach(GTK_GRID(g), e, (f - TAG_YEAR) * 2 + 1, row, 1, 1);
		}
	}
	if (n == 1) {
		g_autofree char *about = facts(first), *where = g_filename_display_name(first->path);
		GtkWidget *a = dim(about), *w = dim(where);
		gtk_label_set_xalign(GTK_LABEL(a), 0);
		gtk_label_set_xalign(GTK_LABEL(w), 0);
		gtk_label_set_ellipsize(GTK_LABEL(w), PANGO_ELLIPSIZE_MIDDLE);
		gtk_label_set_max_width_chars(GTK_LABEL(w), 40);
		gtk_widget_set_tooltip_text(w, where);
		gtk_widget_set_margin_top(a, 6);
		gtk_grid_attach(GTK_GRID(g), a, 1, row + 1, 5, 1);
		gtk_grid_attach(GTK_GRID(g), w, 1, row + 2, 5, 1);
	}
	gtk_box_pack_start(GTK_BOX(h), g, TRUE, TRUE, 0);
	gtk_widget_show_all(i->win);
	gtk_widget_grab_focus(i->entry[n == 1 ? TAG_TITLE : TAG_ARTIST]);
	if (gtk_dialog_run(GTK_DIALOG(i->win)) == GTK_RESPONSE_OK)
		apply(i);
	gtk_widget_destroy(i->win);
	info_free(i);
}
