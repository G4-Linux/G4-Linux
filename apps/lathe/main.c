/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-lathe: G4 Linux's code editor.
 *
 *   g4-lathe [FOLDER | FILE[:LINE[:COLUMN]]...]
 *
 * With nothing, the projects that were open last time. The first g4-lathe stays running
 * and draws every window; each later one hands its files to it over D-Bus and exits. */
#include "lathe.h"
#include "linger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "g4tr.h"

GtkApplication *app;
gint64 app_started;

static void test_start(void);

static void recover(void)
{
	static gboolean done;
	if (done)
		return;
	done = TRUE;
	int n = recovery_restore();
	if (n) {
		g_autofree char *s = g_strdup_printf(P_("Lathe ended before %d file was saved.", "Lathe ended before %d files were saved.", n), n);
		if (!g_getenv("G4_LATHE_TEST"))
			tell(win_front(), s, _("Your changes are open again, and still not saved."));
		else
			g_printerr("g4-lathe: recovered %d\n", n);
	}
}

static void on_startup(GApplication *a, gpointer u) { (void)a; (void)u; app_startup(); test_start(); }

static gboolean recover_later(gpointer u) { (void)u; recover(); return G_SOURCE_REMOVE; }

static void on_activate(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	Win *w = win_front();
	if (w)
		gtk_window_present(w->win);
	else if (!session_start())
		win_new(NULL);
	g_idle_add(recover_later, NULL);
}

static void on_open(GApplication *a, GFile **files, int n, const char *hint, gpointer u)
{
	(void)a; (void)hint; (void)u;
	for (int i = 0; i < n; i++) {
		/* main.c:120:4, as compilers write places */
		g_autofree char *p = g_file_get_path(files[i]);
		int line = 0, col = 0;
		if (p && !g_file_test(p, G_FILE_TEST_EXISTS)) {
			g_autoptr(GRegex) re = g_regex_new("^(.+?):(\\d+)(?::(\\d+))?:?$", 0, 0, NULL);
			g_autoptr(GMatchInfo) m = NULL;
			if (g_regex_match(re, p, 0, &m)) {
				g_autofree char *f = g_match_info_fetch(m, 1), *l = g_match_info_fetch(m, 2), *c = g_match_info_fetch(m, 3);
				if (g_file_test(f, G_FILE_TEST_IS_REGULAR)) {
					line = atoi(l);
					col = c ? atoi(c) : 0;
					g_free(p);
					p = g_strdup(f);
				}
			}
		}
		g_autoptr(GFile) f = p ? g_file_new_for_path(p) : g_object_ref(files[i]);
		app_open(f);
		if (line && win_front())
			win_open(win_front(), p, line - 1, MAX(0, col - 1), -1);
	}
	g_idle_add(recover_later, NULL);
}

static int on_local_options(GApplication *a, GVariantDict *opts, gpointer u)
{
	(void)a; (void)u;
	if (g_variant_dict_contains(opts, "version")) {
		printf("%s %s (g4-lathe), for G4 Linux\n", APP_NAME, APP_VERSION);
		return 0;
	}
	return -1;
}

static gboolean have_session_bus(void)
{
	if (g_getenv("DBUS_SESSION_BUS_ADDRESS"))
		return TRUE;
	g_autofree char *bus = g_build_filename(g_get_user_runtime_dir(), "bus", NULL);
	return g_file_test(bus, G_FILE_TEST_EXISTS);
}

int main(int argc, char **argv)
{
	g4_tr_init();
	app_started = g_get_monotonic_time();
	g_set_prgname("g4-lathe");
	g_set_application_name(APP_NAME);
	gdk_set_program_class(APP_NAME);
	gboolean unique = have_session_bus() && !g_getenv("G4_LATHE_NO_UNIQUE");
	app = gtk_application_new(APP_ID, G_APPLICATION_HANDLES_OPEN | (unique ? G_APPLICATION_DEFAULT_FLAGS : G_APPLICATION_NON_UNIQUE));
	static const GOptionEntry options[] = {
		{"version", 'v', 0, G_OPTION_ARG_NONE, NULL, N_("Show Lathe's version"), NULL}, {NULL, 0, 0, 0, NULL, NULL, NULL},
	};
	g_application_add_main_option_entries(G_APPLICATION(app), options);
	g_application_set_option_context_parameter_string(G_APPLICATION(app), "[FOLDER | FILE[:LINE[:COLUMN]]…]");
	g_application_set_option_context_summary(G_APPLICATION(app), _("Lathe: G4 Linux's code editor. Opens a folder as a project, or files."));
	g_signal_connect(app, "handle-local-options", G_CALLBACK(on_local_options), NULL);
	linger_install(app, app_quit);
	g_signal_connect(app, "startup", G_CALLBACK(on_startup), NULL);
	g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
	g_signal_connect(app, "open", G_CALLBACK(on_open), NULL);
	int status = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return status;
}

/* ---- G4_LATHE_TEST: steps, a third of a second apart, on the front window (tests/test-app.sh).
 * do=ACTION  type=TEXT  key=NAME  goto=LINE[:COL]  open=PATH  answer=N  entry=TEXT (the field with the focus)  tree:rename=PATH
 * press=BUTTON  git:tick=, git:row=, git:commit=, git:discard=, git:branch= (git_step)  text=PATH, state=PATH, dump=PATH (write the text; "line col
 * cursors modified tabs name"; the rest) to a file  until=TEXT (in the dump)  wait  crash ---- */

static char **steps;
static int at;

static void put_file(const char *path, const char *s, gssize n) { g_file_set_contents(path, s, n, NULL); }

static gboolean run_later(gpointer u)
{
	g_autofree char *a = u;
	if (win_front())
		win_run(win_front(), a);
	return G_SOURCE_REMOVE;
}

static gboolean git_later(gpointer u)
{
	const char *s = u;
	g_autofree char *what = g_strndup(s, strcspn(s, "="));
	git_step(win_front(), what, strchr(s, '=') + 1);
	return G_SOURCE_REMOVE;
}

static gboolean open_later(gpointer u)
{
	g_autofree char *path = u;
	g_autoptr(GFile) f = g_file_new_for_path(path);
	app_open(f);
	return G_SOURCE_REMOVE;
}

static gboolean tree_later(gpointer u)
{
	g_autofree char *what = u;
	tree_command(win_front(), what);
	return G_SOURCE_REMOVE;
}

/* Every button by that name that can be seen */
static void press(GtkWidget *x, gpointer name)
{
	if (GTK_IS_BUTTON(x) && gtk_widget_get_mapped(x) && !g_strcmp0(gtk_button_get_label(GTK_BUTTON(x)), name))
		gtk_button_clicked(GTK_BUTTON(x));
	else if (GTK_IS_CONTAINER(x))
		gtk_container_forall(GTK_CONTAINER(x), press, name);
}

static gboolean press_later(gpointer name)
{
	press(GTK_WIDGET(win_front()->win), name);
	return G_SOURCE_REMOVE;
}

static char *dump(Win *w, View *v)
{
	GString *o = g_string_new(NULL);
	int asking = 0;
	GList *l = gtk_window_list_toplevels();
	for (GList *p = l; p; p = p->next)
		asking += GTK_IS_DIALOG(p->data) && gtk_widget_get_visible(p->data);
	g_list_free(l);
	g_string_append_printf(o, "title %s\nasking %d\ncompletions %d\nbusy %d\nsearch-note %s\n", v ? v->d->name : "-", asking, lsp_shown(w), panel_busy(w),
			       search_note(w));
	git_dump(w, o);
	palette_dump(w, o);
	for (guint i = 0; v && i < v->d->problems->len; i++) {
		Problem *p = &g_array_index(v->d->problems, Problem, i);
		g_string_append_printf(o, "problem %d:%d-%d:%d %d %d %s\n", p->a.line + 1, p->a.col + 1, p->z.line + 1, p->z.col + 1, p->severity, p->from, p->text);
	}
	for (guint i = 0; v && i < v->d->changes->len; i++) {
		DiffLine *l = &g_array_index(v->d->changes, DiffLine, i);
		g_string_append_printf(o, "line %c %d\n", l->kind, l->now + 1);
	}
	for (guint i = 0; v && v->d->diff && i < v->d->diff->len; i++) {
		DiffLine *l = &g_array_index(v->d->diff, DiffLine, i);
		if (l->kind != ' ')
			g_string_append_printf(o, "diff %c %d %d\n", l->kind, l->was, l->now);
	}
	return g_string_free(o, FALSE);
}

static gboolean step(gpointer u)
{
	(void)u;
	const char *s = steps[at];
	if (!s) {
		g_printerr("g4-lathe: test: finished\n");
		return G_SOURCE_REMOVE;
	}
	Win *w = win_front();
	View *v = w ? win_view(w) : NULL;
	const char *arg = strchr(s, '=') ? strchr(s, '=') + 1 : "";
	if (g_str_has_prefix(s, "until=") && w) {       /* wait for it, for so long */
		static int waited;
		g_autofree char *o = dump(w, v);
		if (!strstr(o, arg) && waited++ < 120)
			return G_SOURCE_CONTINUE;
		waited = 0;
	}
	at++;
	g_printerr("g4-lathe: test: %s\n", s);
	if (g_str_has_prefix(s, "quit"))
		app_quit();
	else if (g_str_has_prefix(s, "do="))
		g_idle_add(run_later, g_strdup(arg));   /* (a question asks in a loop of its own) */
	else if (g_str_has_prefix(s, "answer=")) {
		GList *l = gtk_window_list_toplevels();
		for (GList *p = l; p; p = p->next)
			if (GTK_IS_DIALOG(p->data) && gtk_widget_get_visible(p->data))
				gtk_dialog_response(p->data, atoi(arg));
		g_list_free(l);
	} else if (g_str_has_prefix(s, "open=")) {
		g_idle_add(open_later, g_strdup(arg));  /* (it may have something to say) */
	} else if (g_str_has_prefix(s, "entry=") && w) {
		GtkWidget *f = gtk_window_get_focus(w->win);
		GList *l = gtk_window_list_toplevels();
		for (GList *p = l; p; p = p->next)
			if (GTK_IS_DIALOG(p->data) && gtk_widget_get_visible(p->data))
				f = gtk_window_get_focus(p->data);
		g_list_free(l);
		if (GTK_IS_ENTRY(f))
			gtk_entry_set_text(GTK_ENTRY(f), arg);
	} else if (g_str_has_prefix(s, "key=") && w) {
		guint key;
		GdkModifierType mods;
		gtk_accelerator_parse(arg, &key, &mods);
		GdkEvent *e = gdk_event_new(GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(GTK_WIDGET(w->win)));
		e->key.time = GDK_CURRENT_TIME;
		e->key.keyval = key;
		e->key.state = mods;
		GdkKeymapKey *keys;
		int n;
		if (gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), key, &keys, &n)) {
			e->key.hardware_keycode = (guint16)keys[0].keycode;
			g_free(keys);
		}
		gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	} else if (!strcmp(s, "crash"))
		_exit(9);
	else if (v && g_str_has_prefix(s, "type=")) {
		g_autofree char *t = g_strcompress(arg);
		for (const char *p = t; *p; p = g_utf8_next_char(p)) {
			char c[8] = {0};
			g_unichar_to_utf8(g_utf8_get_char(p), c);
			if (*c == '\n')
				edit_command(v->e, "newline");
			else
				edit_type(v->e, c);
		}
	} else if (v && g_str_has_prefix(s, "goto="))
		edit_goto(v->e, atoi(arg) - 1, strchr(arg, ':') ? atoi(strchr(arg, ':') + 1) - 1 : 0, -1);
	else if (v && g_str_has_prefix(s, "text=")) {
		gsize n;
		g_autofree char *t = buf_text(v->d->b, &n);
		put_file(arg, t, (gssize)n);
	} else if (g_str_has_prefix(s, "press=") && w) {
		g_idle_add(press_later, (gpointer)arg);
	} else if (g_str_has_prefix(s, "git:")) {
		g_idle_add(git_later, (gpointer)(s + 4));
	} else if (g_str_has_prefix(s, "dump=") && w) {
		g_autofree char *o = dump(w, v);
		put_file(arg, o, -1);
	} else if (g_str_has_prefix(s, "disk=") && v && v->d->path) {  /* as another program would */
		put_file(v->d->path, arg, -1);
	} else if (g_str_has_prefix(s, "wraptest=") && v) {
		g_autofree char *bad = edit_wrap_test(v->e, atoi(arg));
		put_file(strchr(arg, ',') + 1, bad ? bad : "fine", -1);
	} else if (g_str_has_prefix(s, "tree:") && w && strchr(s, '=')) {   /* tree:rename=PATH */
		tree_select(w, arg);
		g_idle_add(tree_later, g_strndup(s + 5, strcspn(s + 5, "=")));
	} else if (g_str_has_prefix(s, "tabs=") && w) {        /* each side's tabs, in order */
		GString *t = g_string_new(NULL);
		for (int k = 0; k < 2; k++) {
			for (int i = 0; i < gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->nb[k])); i++)
				g_string_append_printf(t, "%s ", ((View *)g_object_get_data(G_OBJECT(gtk_notebook_get_nth_page(GTK_NOTEBOOK(w->nb[k]), i)),
											     "lathe-view"))->d->name);
			g_string_append(t, k ? "" : "| ");
		}
		put_file(arg, t->str, -1);
		g_string_free(t, TRUE);
	} else if (g_str_has_prefix(s, "state=")) {
		int tabs = w ? gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->nb[0])) + gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->nb[1])) : 0;
		Caret c = v ? edit_cursor(v->e) : (Caret){{-1, -1}, {-1, -1}, 0};
		g_autofree char *t = g_strdup_printf("%d %d %d %d %d %s\n", c.at.line + 1, c.at.col + 1, v ? edit_cursors(v->e) : 0,
						     v ? buf_modified(v->d->b) : 0, tabs, v ? v->d->name : "-");
		put_file(arg, t, -1);
	}
	return G_SOURCE_CONTINUE;
}

static void test_start(void)
{
	const char *t = g_getenv("G4_LATHE_TEST");
	if (!t || !*t)
		return;
	const char *ms = g_getenv("G4_LATHE_TEST_MS");
	steps = g_strsplit(t, "|", -1);
	g_timeout_add_full(G_PRIORITY_LOW, ms ? (guint)atoi(ms) : 330, step, NULL, NULL);      /* (each when all before it is done) */
}
