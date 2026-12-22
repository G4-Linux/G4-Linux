/* SPDX-License-Identifier: GPL-2.0-or-later */
/* goto.c: Go > Go to Folder (Shift-Command-G): a path typed, with the names that fit listed
 * below it as it's typed. Tab fills in what they have in common. "~" is the home folder, and
 * a path without a "/" in front begins in the folder shown. */
#include "files.h"
#include <dirent.h>
#include <glib/gstdio.h>
#include <string.h>
#include "g4tr.h"

#define SHOWN 200         /* names listed at most */

typedef struct {
	Win *w;
	GtkWidget *d, *entry, *list, *said, *go;
	char *base;       /* the folder shown, or the home folder */
	char *read;       /* the folder NAMES came from, or come from once READING is done */
	GCancellable *reading;
	gboolean tab;     /* Tab came while it was read */
	GPtrArray *names; /* sorted, a "/" after each folder's */
} Ask;

/* What was typed, as a full path: never NULL. */
char *goto_path(const char *typed, const char *base)
{
	if (!g_ascii_strncasecmp(typed, "file://", 7)) {
		char *p = g_filename_from_uri(typed, NULL, NULL);
		if (p)
			return p;
	}
	if (typed[0] == '~' && (!typed[1] || typed[1] == '/'))
		return g_build_filename(g_get_home_dir(), typed + 1, NULL);
	if (typed[0] == '/')
		return g_strdup(typed);
	return g_build_filename(base, typed, NULL);
}

/* The nearest folder above PATH that is there. */
static char *nearest(const char *path)
{
	char *p = g_strdup(path);
	while (strcmp(p, "/") && strcmp(p, ".") && !g_file_test(p, G_FILE_TEST_IS_DIR)) {
		char *up = g_path_get_dirname(p);
		g_free(p);
		p = up;
	}
	return p;
}

/* PATH if it's there; else without spaces around it, as pasted text can have. */
static char *there(const char *typed, const char *base)
{
	char *p = goto_path(typed, base);
	if (g_file_test(p, G_FILE_TEST_EXISTS))
		return p;
	g_autofree char *bare = g_strstrip(g_strdup(typed));
	char *q = goto_path(bare, base);
	if (*bare && g_file_test(q, G_FILE_TEST_EXISTS)) {
		g_free(p);
		return q;
	}
	g_free(q);
	g_free(p);
	return NULL;
}

typedef struct { char *key, *name; } Named;

static int by_key(gconstpointer a, gconstpointer b)
{
	const Named *x = a, *y = b;
	int c = strcmp(x->key, y->key);
	return c ? c : strcmp(x->name, y->name);
}

/* The names in DIR; called in a thread. (Names that aren't UTF-8 can't be typed, so they're left out.) */
GPtrArray *goto_names(const char *dir)
{
	GArray *all = g_array_new(FALSE, FALSE, sizeof(Named));
	DIR *d = opendir(dir);
	struct dirent *e;
	while (d && (e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..") || !g_utf8_validate(e->d_name, -1, NULL))
			continue;
		gboolean folder = e->d_type == DT_DIR;
		if (e->d_type == DT_LNK || e->d_type == DT_UNKNOWN) {   /* (only these are looked at one by one) */
			g_autofree char *full = g_build_filename(dir, e->d_name, NULL);
			folder = g_file_test(full, G_FILE_TEST_IS_DIR);
		}
		g_autofree char *folded = g_utf8_casefold(e->d_name, -1);
		Named n = {g_utf8_collate_key_for_filename(folded, -1), folder ? g_strconcat(e->d_name, "/", NULL) : g_strdup(e->d_name)};
		g_array_append_val(all, n);
	}
	if (d)
		closedir(d);
	g_array_sort(all, by_key);
	GPtrArray *names = g_ptr_array_new_full(all->len, g_free);
	for (guint i = 0; i < all->len; i++) {
		g_free(g_array_index(all, Named, i).key);
		g_ptr_array_add(names, g_array_index(all, Named, i).name);
	}
	g_array_unref(all);
	return names;
}

/* Does NAME begin with TYPED, capitals or not? Hidden ones only once their dot is typed. */
gboolean goto_fits(const char *name, const char *typed)
{
	if (name[0] == '.' && typed[0] != '.')
		return FALSE;
	g_autofree char *a = g_utf8_casefold(name, -1), *b = g_utf8_casefold(typed, -1);
	return g_str_has_prefix(a, b);
}

/* What the names that fit TYPED all begin with, in their own capitals; NULL for nothing more. */
char *goto_common(GPtrArray *names, const char *typed)
{
	char *common = NULL;
	for (guint i = 0; i < names->len; i++) {
		const char *n = names->pdata[i];
		if (!goto_fits(n, typed))
			continue;
		if (!common) {
			common = g_strdup(n);
			continue;
		}
		const char *a = common, *b = n;
		while (*a && *b && g_unichar_tolower(g_utf8_get_char(a)) == g_unichar_tolower(g_utf8_get_char(b))) {
			a = g_utf8_next_char(a);
			b = g_utf8_next_char(b);
		}
		common[a - common] = 0;
	}
	if (common && (g_utf8_strlen(common, -1) < g_utf8_strlen(typed, -1) || !strcmp(common, typed)))
		g_clear_pointer(&common, g_free);
	return common;
}

/* What was typed after the last "/". */
static const char *last_part(const char *typed)
{
	const char *s = strrchr(typed, '/');
	return s ? s + 1 : !strcmp(typed, "~") ? typed + 1 : typed;
}

static void list_fitting(Ask *a, const char *typed, const char *part);

static void read_names(GTask *t, gpointer src, gpointer dir, GCancellable *c)
{
	(void)src;
	(void)c;
	g_task_return_pointer(t, goto_names(dir), (GDestroyNotify)g_ptr_array_unref);
}

static void put(Ask *a, const char *name);

static void on_names(GObject *src, GAsyncResult *r, gpointer data)
{
	(void)src;
	GPtrArray *names = g_task_propagate_pointer(G_TASK(r), NULL);
	if (!names)          /* (given up: another folder is typed, or the window closed and DATA is gone) */
		return;
	Ask *a = data;
	g_ptr_array_unref(a->names);
	a->names = names;
	g_clear_object(&a->reading);
	const char *typed = gtk_entry_get_text(GTK_ENTRY(a->entry)), *part = last_part(typed);
	list_fitting(a, typed, part);
	if (a->tab) {
		a->tab = FALSE;
		g_autofree char *more = goto_common(a->names, part);
		if (more)
			put(a, more);
		else
			gtk_widget_error_bell(a->entry);
	}
}

static void stop_reading(Ask *a)
{
	if (a->reading)
		g_cancellable_cancel(a->reading);
	g_clear_object(&a->reading);
	a->tab = FALSE;
}

static void fill(Ask *a)
{
	const char *typed = gtk_entry_get_text(GTK_ENTRY(a->entry)), *part = last_part(typed);
	g_autofree char *head = g_strndup(typed, part - typed);
	g_autofree char *dir = goto_path(head, a->base);
	if (g_strcmp0(dir, a->read)) {
		g_free(a->read);
		a->read = g_strdup(dir);
		g_ptr_array_set_size(a->names, 0);
		stop_reading(a);
		a->reading = g_cancellable_new();
		/* In a thread: a big folder, or one on a server that doesn't answer, mustn't hold the typing. */
		GTask *t = g_task_new(NULL, a->reading, on_names, a);
		g_task_set_task_data(t, g_strdup(dir), g_free);
		g_task_set_return_on_cancel(t, TRUE);
		g_task_run_in_thread(t, read_names);
		g_object_unref(t);
	}
	list_fitting(a, typed, part);
}

static void list_fitting(Ask *a, const char *typed, const char *part)
{
	GList *old = gtk_container_get_children(GTK_CONTAINER(a->list));
	for (GList *l = old; l; l = l->next)
		gtk_widget_destroy(l->data);
	g_list_free(old);
	int shown = 0;
	for (guint i = 0; *typed && i < a->names->len && shown < SHOWN; i++) {
		if (!goto_fits(a->names->pdata[i], part))
			continue;
		GtkWidget *l = gtk_label_new(a->names->pdata[i]);
		gtk_label_set_xalign(GTK_LABEL(l), 0);
		gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_MIDDLE);
		gtk_widget_set_margin_start(l, 6);
		gtk_widget_show(l);
		gtk_list_box_insert(GTK_LIST_BOX(a->list), l, -1);
		shown++;
	}
}

static void put(Ask *a, const char *name)
{
	const char *typed = gtk_entry_get_text(GTK_ENTRY(a->entry));
	g_autofree char *head = g_strndup(typed, last_part(typed) - typed);
	g_autofree char *all = g_strconcat(head, !strcmp(typed, "~") ? "/" : "", name, NULL);
	gtk_entry_set_text(GTK_ENTRY(a->entry), all);
	gtk_entry_grab_focus_without_selecting(GTK_ENTRY(a->entry));
	gtk_editable_set_position(GTK_EDITABLE(a->entry), -1);
}

static void say(Ask *a, const char *what)
{
	gtk_label_set_text(GTK_LABEL(a->said), what ? what : "");
	gtk_widget_set_visible(a->said, what != NULL);
}

static void on_typed(GtkEditable *e, Ask *a)
{
	(void)e;
	gtk_widget_set_sensitive(a->go, *gtk_entry_get_text(GTK_ENTRY(a->entry)) != 0);
	say(a, NULL);
	fill(a);
}

static gboolean on_key(GtkWidget *e, GdkEventKey *k, Ask *a)
{
	(void)e;
	if (k->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_SHIFT_MASK))
		return FALSE;
	if (k->keyval == GDK_KEY_Tab) {
		const char *typed = gtk_entry_get_text(GTK_ENTRY(a->entry));
		if (*typed && a->reading) {
			a->tab = TRUE;            /* (once the names are here) */
			return TRUE;
		}
		g_autofree char *more = *typed ? goto_common(a->names, last_part(typed)) : NULL;
		if (!*typed)
			return FALSE;             /* (on to the list; with something typed, Down does that) */
		if (!more) {
			gtk_widget_error_bell(a->entry);
			return TRUE;
		}
		put(a, more);
		return TRUE;
	}
	if (k->keyval == GDK_KEY_Down) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(a->list), 0);
		if (r) {
			gtk_list_box_select_row(GTK_LIST_BOX(a->list), r);
			gtk_widget_grab_focus(GTK_WIDGET(r));
		}
		return TRUE;
	}
	return FALSE;
}

static void go_now(Ask *a)
{
	const char *typed = gtk_entry_get_text(GTK_ENTRY(a->entry));
	if (!*typed)
		return;
	g_autofree char *p = there(typed, a->base);
	if (!p) {
		g_autofree char *want = goto_path(typed, a->base), *near = nearest(want);
		const char *rest = want + strlen(near);
		while (*rest == '/')
			rest++;
		const char *home = g_get_home_dir();
		size_t n = strlen(home);
		gboolean ours = n > 1 && !strncmp(near, home, n) && (!near[n] || near[n] == '/');
		g_autofree char *shown = ours ? g_strconcat("~", near + n, NULL) : g_strdup(near);
		g_autofree char *missing = g_strndup(rest, strcspn(rest, "/"));
		g_autofree char *msg = g_strdup_printf(_("“%s” isn’t in “%s”."), missing, shown);
		say(a, msg);
		gtk_entry_grab_focus_without_selecting(GTK_ENTRY(a->entry));
		return;
	}
	gboolean dir = g_file_test(p, G_FILE_TEST_IS_DIR);
	if (dir && g_access(p, R_OK | X_OK)) {
		say(a, _("You don’t have permission to open that folder."));
		return;
	}
	/* A file: its folder, with it chosen. */
	GFile *f = g_file_new_for_path(p), *in = dir ? g_object_ref(f) : g_file_get_parent(f);
	if (a->w->desk)
		win_go(win_new(in, a->w->mode), in, FALSE, dir ? NULL : f);
	else if (g_list_find(windows, a->w))
		win_go(a->w, in, TRUE, dir ? NULL : f);
	g_object_unref(in);
	g_object_unref(f);
	gtk_widget_destroy(a->d);
}

static void on_row(GtkListBox *b, GtkListBoxRow *r, Ask *a)
{
	(void)b;
	g_autofree char *name = g_strdup(gtk_label_get_text(GTK_LABEL(gtk_bin_get_child(GTK_BIN(r)))));
	put(a, name);
}

static void on_response(GtkDialog *d, int r, Ask *a)
{
	if (r == GTK_RESPONSE_OK)
		go_now(a);
	else
		gtk_widget_destroy(GTK_WIDGET(d));
}

static void on_gone(GtkWidget *d, Ask *a)
{
	(void)d;
	stop_reading(a);
	g_ptr_array_unref(a->names);
	g_free(a->read);
	g_free(a->base);
	g_free(a);
}

void goto_folder(Win *w)
{
	Ask *a = g_new0(Ask, 1);
	a->w = w;
	a->names = g_ptr_array_new_with_free_func(g_free);
	a->base = w->location && g_file_is_native(w->location) && !file_is_virtual(w->location) ? g_file_get_path(w->location) : NULL;
	if (!a->base)
		a->base = g_strdup(g_get_home_dir());
	a->d = gtk_dialog_new_with_buttons(_("Go to Folder"), GTK_WINDOW(w->window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					   _("Cancel"), GTK_RESPONSE_CANCEL, _("Go"), GTK_RESPONSE_OK, NULL);
	gtk_window_set_resizable(GTK_WINDOW(a->d), FALSE);
	gtk_dialog_set_default_response(GTK_DIALOG(a->d), GTK_RESPONSE_OK);
	a->go = gtk_dialog_get_widget_for_response(GTK_DIALOG(a->d), GTK_RESPONSE_OK);
	gtk_widget_set_sensitive(a->go, FALSE);
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(a->d));
	gtk_container_set_border_width(GTK_CONTAINER(box), 14);
	gtk_box_set_spacing(GTK_BOX(box), 8);
	GtkWidget *l = gtk_label_new_with_mnemonic(_("Go to the _folder:"));
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	a->entry = gtk_entry_new();
	gtk_label_set_mnemonic_widget(GTK_LABEL(l), a->entry);
	gtk_entry_set_placeholder_text(GTK_ENTRY(a->entry), _("~/Documents"));
	gtk_entry_set_activates_default(GTK_ENTRY(a->entry), TRUE);
	gtk_entry_set_width_chars(GTK_ENTRY(a->entry), 44);
	a->said = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(a->said), 0);
	gtk_label_set_line_wrap(GTK_LABEL(a->said), TRUE);
	gtk_label_set_line_wrap_mode(GTK_LABEL(a->said), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_max_width_chars(GTK_LABEL(a->said), 44);
	a->list = gtk_list_box_new();
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(a->list), TRUE);   /* (a click fills it in) */
	atk_object_set_name(gtk_widget_get_accessible(a->list), _("Names That Fit"));
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_widget_set_size_request(sw, -1, 150);
	gtk_container_add(GTK_CONTAINER(sw), a->list);
	GtkWidget *all[] = {l, a->entry, a->said, sw};
	for (guint i = 0; i < G_N_ELEMENTS(all); i++)
		gtk_box_pack_start(GTK_BOX(box), all[i], all[i] == sw, TRUE, 0);
	g_signal_connect(a->entry, "changed", G_CALLBACK(on_typed), a);
	g_signal_connect(a->entry, "key-press-event", G_CALLBACK(on_key), a);
	g_signal_connect(a->list, "row-activated", G_CALLBACK(on_row), a);
	g_signal_connect(a->d, "response", G_CALLBACK(on_response), a);
	g_signal_connect(a->d, "destroy", G_CALLBACK(on_gone), a);
	gtk_widget_show_all(a->d);
	say(a, NULL);
	gtk_widget_grab_focus(a->entry);
}
