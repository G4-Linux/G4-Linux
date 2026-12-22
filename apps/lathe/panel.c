/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The panel below the editors: shells, and the project's build, run and clean, each in a
 * terminal (VTE, as Terminal's). A build's errors are marked in the text, and a click on one
 * opens its line.
 *
 * What a project's tasks run comes from its Makefile and the like, or from the person's own
 * settings (~/.config/g4linux/lathe-tasks.ini), never from a settings file inside the
 * project; and nothing runs until it's asked for. */
#include "g4keep.h"
#include "lathe.h"
#include "place.h"
#include "profiles.h"
#include "g4tr.h"

#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vte/vte.h>

#define SCROLLBACK 5000

typedef struct {
	Win *w;
	GtkWidget *page, *label;
	VteTerminal *vt;
	GPid pid;
	char *task;             /* "build"...; NULL: a shell */
	gboolean ended;
	int stops;
} Term;

typedef struct { char *path, *text; int line, col, severity; } Found;

struct Panel {
	GtkWidget *nb, *stop;
	GArray *found;          /* the last build's problems, of Found */
	int at;
	gboolean sized;
};

static VteRegex *place_re;

static void found_clear(gpointer p) { g_free(((Found *)p)->path); g_free(((Found *)p)->text); }

static Term *term_of(GtkWidget *page) { return page ? g_object_get_data(G_OBJECT(page), "lathe-term") : NULL; }

static Term *nth(Win *w, int i) { return term_of(gtk_notebook_get_nth_page(GTK_NOTEBOOK(w->panel->nb), i)); }

static Term *current(Win *w)
{
	int i = gtk_notebook_get_current_page(GTK_NOTEBOOK(w->panel->nb));
	return i < 0 ? NULL : nth(w, i);
}

static int count(Win *w) { return gtk_notebook_get_n_pages(GTK_NOTEBOOK(w->panel->nb)); }

static void look(Term *t)
{
	const Profile *p = profile_default();
	vte_terminal_set_colors(t->vt, &p->fg, &p->bg, p->palette, 16);
	vte_terminal_set_color_bold(t->vt, p->bold.alpha > 0 ? &p->bold : NULL);
	vte_terminal_set_color_cursor(t->vt, &p->cursor);
	vte_terminal_set_color_cursor_foreground(t->vt, &p->cursor_text);
	vte_terminal_set_color_highlight(t->vt, &p->sel);
	vte_terminal_set_color_highlight_foreground(t->vt, NULL);
	PangoFontDescription *d = pango_font_description_from_string(edit_look.font);
	pango_font_description_set_size(d, edit_look.size * PANGO_SCALE);
	vte_terminal_set_font(t->vt, d);
	pango_font_description_free(d);
}

void panel_look(void)
{
	GList *l = app_wins();
	for (GList *p = l; p; p = p->next)
		for (int i = 0; i < count(p->data); i++)
			look(nth(p->data, i));
	g_list_free(l);
}

static gboolean busy(Term *t)
{
	if (t->ended || !t->pid)
		return FALSE;
	VtePty *pty = vte_terminal_get_pty(t->vt);
	return t->task || (pty && tcgetpgrp(vte_pty_get_fd(pty)) != t->pid);
}

gboolean panel_busy(Win *w)
{
	for (int i = 0; i < count(w); i++)
		if (busy(nth(w, i)))
			return TRUE;
	return FALSE;
}

static void state(Win *w)
{
	Term *t = current(w);
	gtk_widget_set_sensitive(w->panel->stop, t && t->task && !t->ended);
}

/* ---- A build's problems ---- */

/* The byte a tool's column means. GCC (which says "error:" and the like) counts a tab as going to
 * the next eighth column; others count it as one. */
static int column(Buf *b, int line, int col, gboolean gcc)
{
	Line *l = buf_line(b, CLAMP(line - 1, 0, b->n - 1));
	if (!gcc)
		return CLAMP(col - 1, 0, l->len);
	int i = 0;
	for (int c = 0; i < l->len && c < col - 1; i++)
		c = l->s[i] == '\t' ? (c / 8 + 1) * 8 : (l->s[i] & 0xc0) == 0x80 ? c : c + 1;
	while (i < l->len && (l->s[i] & 0xc0) == 0x80)
		i++;
	return i;
}

static void go(Win *w, const Found *f)
{
	View *v = win_open(w, f->path, f->line - 1, 0, -1);
	if (v && f->col > 0)
		edit_goto(v->e, f->line - 1, column(v->d->b, f->line, f->col, f->severity > 0), -1);
}

void panel_doc(Doc *d)
{
	Panel *p = d->w->panel;
	for (guint i = d->problems->len; i > 0; i--)
		if (g_array_index(d->problems, Problem, i - 1).from == 0)
			g_array_remove_index(d->problems, i - 1);
	for (guint i = 0; d->path && !d->diff && i < p->found->len; i++) {
		Found *f = &g_array_index(p->found, Found, i);
		if (!f->severity || f->severity > 2 || strcmp(f->path, d->path) || f->line > d->b->n)
			continue;
		Line *l = buf_line(d->b, f->line - 1);
		int a = f->col ? column(d->b, f->line, f->col, TRUE) : 0, z = a;
		while (!f->col && a < l->len && g_ascii_isspace(l->s[a]))
			z = ++a;
		while (z < l->len && (g_ascii_isalnum(l->s[z]) || l->s[z] == '_' || (l->s[z] & 0x80)))
			z++;
		Problem q = {{f->line - 1, a}, {f->line - 1, z}, f->severity, 0, g_strdup(f->text)};
		g_array_append_val(d->problems, q);
	}
	doc_look(d);
}

static void show_all(Win *w)
{
	for (guint i = 0; i < w->docs->len; i++)
		panel_doc(w->docs->pdata[i]);
}

gboolean panel_next(Win *w)
{
	Panel *p = w->panel;
	for (guint n = 0; n < p->found->len; n++) {
		p->at = (p->at + 1) % (int)p->found->len;
		Found *f = &g_array_index(p->found, Found, p->at);
		if (f->severity == 1 || f->severity == 2) {
			go(w, f);
			return TRUE;
		}
	}
	return FALSE;
}

static void scan(Term *t)
{
	Panel *p = t->w->panel;
	g_array_set_size(p->found, 0);
	p->at = -1;
	/* (it goes through every row it's asked for, there or not) */
	long row, from = (long)gtk_adjustment_get_lower(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(t->vt)));
	vte_terminal_get_cursor_position(t->vt, NULL, &row);
	g_autofree char *all = vte_terminal_get_text_range_format(t->vt, VTE_FORMAT_TEXT, from, 0, row + 1, 0, NULL);
	g_auto(GStrv) l = g_strsplit(all ? all : "", "\n", -1);
	g_autoptr(GPtrArray) dirs = g_ptr_array_new_with_free_func(g_free);
	for (char **s = l; *s && p->found->len < 1000; s++) {
		gboolean leaves;
		char *d = place_dir(*s, &leaves);
		if (d && !leaves) {
			g_ptr_array_add(dirs, d);
			continue;
		}
		if (d) {
			g_free(d);
			if (dirs->len)
				g_ptr_array_set_size(dirs, (int)dirs->len - 1);
			continue;
		}
		Found f = {0};
		if (place_find(*s, dirs->len ? dirs->pdata[dirs->len - 1] : t->w->root, t->w->root, &f.path, &f.line, &f.col, &f.severity, &f.text)) {
			if (!f.severity && s > l && g_str_has_prefix(s[-1], "error")) {         /* (Rust says what above where) */
				f.severity = 1;
				g_free(f.text);
				f.text = g_strdup(s[-1]);
			} else if (!f.severity && s > l && g_str_has_prefix(s[-1], "warning")) {
				f.severity = 2;
				g_free(f.text);
				f.text = g_strdup(s[-1]);
			}
			if (f.line > 0)
				g_array_append_val(p->found, f);
			else
				found_clear(&f);
		}
	}
	show_all(t->w);
}

/* ---- Terminals ---- */

static void on_ended(VteTerminal *vt, int status, Term *t)
{
	if (t->ended)
		return;
	t->ended = TRUE;
	if (!t->task) {                 /* a shell that's done: its tab goes */
		if (t->w->closing)
			return;
		Win *w = t->w;
		gtk_widget_destroy(t->page);
		if (!count(w) && panel_shown(w))
			win_run(w, "win.panel");
		return;
	}
	gboolean ok = WIFEXITED(status) && WEXITSTATUS(status) == 0;
	gboolean stopped = WIFSIGNALED(status) || t->stops;
	g_autofree char *how = ok ? g_strdup(_("Finished")) : stopped ? g_strdup(_("Stopped")) : g_strdup_printf(_("Ended with error %d"), WEXITSTATUS(status));
	g_autofree char *m = g_strdup_printf("\r\n\033[%dm[%s]\033[0m\033[?25l", ok ? 32 : stopped ? 33 : 31, how);
	vte_terminal_feed(vt, m, -1);
	state(t->w);
	files_stale(t->w);
	git_look(t->w);
	if (strcmp(t->task, "clean"))
		scan(t);
}

static void on_spawned(VteTerminal *vt, GPid pid, GError *err, gpointer u)
{
	(void)u;
	Term *t = vt ? g_object_get_data(G_OBJECT(vt), "lathe-term") : NULL;
	if (!t)
		return;
	if (err) {
		t->ended = TRUE;
		g_autofree char *m = g_strdup_printf("\033[31m%s\033[0m\r\n", err->message);
		vte_terminal_feed(vt, m, -1);
	} else {
		t->pid = pid;
	}
	state(t->w);
}

static gboolean on_click(GtkWidget *x, GdkEventButton *e, Term *t)
{
	if (e->button != 1 || e->type != GDK_BUTTON_PRESS || (e->state & GDK_SHIFT_MASK))
		return FALSE;
	int tag;
	g_autofree char *m = vte_terminal_match_check_event(t->vt, (GdkEvent *)e, &tag);
	if (!m)
		return FALSE;
	/* the match is the place; make's folders are only known to the scan, so ask that first */
	Found f = {0};
	Panel *p = t->w->panel;
	g_autofree char *line = g_strconcat(m, ":", NULL);
	const char *name = strrchr(m, '/') ? strrchr(m, '/') + 1 : m;
	for (guint i = 0; i < p->found->len; i++) {
		Found *k = &g_array_index(p->found, Found, i);
		g_autofree char *base = g_path_get_basename(k->path);
		g_autofree char *a = g_strdup_printf("%s:%d:%d", base, k->line, k->col), *b = g_strdup_printf("%s:%d", base, k->line);
		if (!strcmp(name, a) || !strcmp(name, b)) {
			p->at = (int)i;
			go(t->w, k);
			return TRUE;
		}
	}
	if (!place_find(line, t->w->root, t->w->root, &f.path, &f.line, &f.col, &f.severity, &f.text) &&
	    !place_find(m, t->w->root, t->w->root, &f.path, &f.line, &f.col, &f.severity, &f.text))
		return FALSE;
	go(t->w, &f);
	found_clear(&f);
	(void)x;
	return TRUE;
}

static void on_page_gone(GtkWidget *x, Term *t)
{
	(void)x;
	g_signal_handlers_disconnect_by_data(t->vt, t);
	if (t->task && !t->ended && t->pid)     /* (a shell's programs go with their terminal) */
		kill(-t->pid, SIGHUP);
	g_free(t->task);
	g_free(t);
}

static void on_vt_gone(GtkWidget *vt, gpointer u) { (void)u; g_object_set_data(G_OBJECT(vt), "lathe-term", NULL); }

static void close_term(Term *t)
{
	Win *w = t->w;
	if (busy(t) && ask(w, _("A program is still running in this terminal."), _("Closing it ends the program."), _("Cancel"), GTK_RESPONSE_CANCEL, _("Close"),
			   GTK_RESPONSE_OK, NULL) != GTK_RESPONSE_OK)
		return;
	gtk_widget_destroy(t->page);
	if (!count(w) && panel_shown(w))
		win_run(w, "win.panel");
	state(w);
}

static void on_close(GtkButton *b, Term *t) { (void)b; close_term(t); }

static Term *term_new(Win *w, const char *title, const char *task)
{
	Term *t = g_new0(Term, 1);
	t->w = w;
	t->task = g_strdup(task);
	t->vt = VTE_TERMINAL(vte_terminal_new());
	VteTerminal *vt = t->vt;
	vte_terminal_set_scrollback_lines(vt, SCROLLBACK);
	vte_terminal_set_scroll_on_output(vt, FALSE);
	vte_terminal_set_scroll_on_keystroke(vt, TRUE);
	vte_terminal_set_audible_bell(vt, FALSE);
	vte_terminal_set_cursor_blink_mode(vt, VTE_CURSOR_BLINK_OFF);
	vte_terminal_set_bold_is_bright(vt, TRUE);
	vte_terminal_set_mouse_autohide(vt, TRUE);
	if (!place_re)
		place_re = vte_regex_new_for_match("(?:/|\\./|\\b)[\\w./+-]+(?::\\d+(?::\\d+)?|\", line \\d+)\\b", -1, PCRE2_MULTILINE | PCRE2_UTF, NULL); /* no-tr */
	if (place_re)
		vte_terminal_match_set_cursor_name(vt, vte_terminal_match_add_regex(vt, place_re, 0), "pointer");
	g_object_set_data(G_OBJECT(vt), "lathe-term", t);
	t->page = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_pack_start(GTK_BOX(t->page), GTK_WIDGET(vt), TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(t->page), gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(vt))), FALSE, FALSE, 0);
	g_object_set_data(G_OBJECT(t->page), "lathe-term", t);
	look(t);
	g_signal_connect(vt, "destroy", G_CALLBACK(on_vt_gone), NULL);
	g_signal_connect(t->page, "destroy", G_CALLBACK(on_page_gone), t);
	g_signal_connect(vt, "child-exited", G_CALLBACK(on_ended), t);
	g_signal_connect(vt, "button-press-event", G_CALLBACK(on_click), t);

	GtkWidget *tab = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4), *x = gtk_button_new_from_icon_name("window-close-symbolic", GTK_ICON_SIZE_MENU);
	gtk_button_set_relief(GTK_BUTTON(x), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(x, FALSE);
	gtk_widget_set_valign(x, GTK_ALIGN_CENTER);
	add_class(x, "tab-close");
	g_signal_connect(x, "clicked", G_CALLBACK(on_close), t);
	t->label = gtk_label_new(title);
	gtk_box_pack_start(GTK_BOX(tab), x, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(tab), t->label, TRUE, TRUE, 0);
	gtk_widget_show_all(tab);
	gtk_widget_show_all(t->page);
	GtkNotebook *nb = GTK_NOTEBOOK(w->panel->nb);
	gtk_notebook_set_current_page(nb, gtk_notebook_append_page(nb, t->page, tab));
	return t;
}

static char *home_dir(Win *w)
{
	View *v = win_view(w);
	return w->root ? g_strdup(w->root) : v && v->d->path ? g_path_get_dirname(v->d->path) : g_strdup(g_get_home_dir());
}

static void spawn(Term *t, char **argv, gboolean zero, gboolean build)
{
	g_autofree char *dir = home_dir(t->w);
	g_auto(GStrv) env = g_get_environ();
	env = g_environ_setenv(env, "TERM", "xterm-256color", TRUE);
	if (build) {            /* (the words a compiler marks its errors with are looked for: in English) */
		env = g_environ_unsetenv(env, "LC_ALL");
		env = g_environ_setenv(env, "LC_MESSAGES", "C", TRUE);
	}
	env = g_environ_setenv(env, "COLORTERM", "truecolor", TRUE);
	GSpawnFlags f = G_SPAWN_SEARCH_PATH | VTE_SPAWN_NO_PARENT_ENVV | VTE_SPAWN_NO_SYSTEMD_SCOPE | (zero ? G_SPAWN_FILE_AND_ARGV_ZERO : 0);
	vte_terminal_spawn_async(t->vt, VTE_PTY_DEFAULT, dir, argv, env, f, NULL, NULL, NULL, -1, NULL, on_spawned, NULL);
}

static void shell(Win *w)
{
	const struct passwd *pw = getpwuid(getuid());
	const char *sh = g_getenv("SHELL");
	if (!sh || access(sh, X_OK) != 0)
		sh = pw && pw->pw_shell && *pw->pw_shell && access(pw->pw_shell, X_OK) == 0 ? pw->pw_shell : "/bin/sh";
	g_autofree char *base = g_path_get_basename(sh), *login = g_strconcat("-", base, NULL);
	char *argv[] = {(char *)sh, login, NULL};
	spawn(term_new(w, _("Terminal"), NULL), argv, TRUE, FALSE);
}

static void shown(Win *w)
{
	if (!panel_shown(w))
		win_run(w, "win.panel");
}

void panel_terminal(Win *w)
{
	int had = count(w);
	shown(w);                       /* (the panel starts one itself when it has none) */
	if (count(w) == had)
		shell(w);
	gtk_widget_grab_focus(GTK_WIDGET(current(w)->vt));
}

gboolean panel_shown(Win *w) { return gtk_widget_get_visible(gtk_widget_get_parent(w->panel->nb)); }

void panel_show(Win *w, gboolean on)
{
	Panel *p = w->panel;
	gtk_widget_set_visible(gtk_widget_get_parent(p->nb), on);
	if (on) {
		if (!p->sized) {
			int h = gtk_widget_get_allocated_height(w->down);
			gtk_paned_set_position(GTK_PANED(w->down), h > 100 ? h * 2 / 3 : 330);
		}
		p->sized = TRUE;
		if (!count(w))
			shell(w);
		gtk_widget_grab_focus(GTK_WIDGET(current(w)->vt));
	} else if (win_view(w)) {
		gtk_widget_grab_focus(GTK_WIDGET(win_view(w)->e));
	}
}

gboolean panel_has_focus(Win *w)
{
	GtkWidget *f = gtk_window_get_focus(w->win);
	return f && VTE_IS_TERMINAL(f);
}

/* ---- Tasks ---- */

static char *tasks_ini(void) { return g_build_filename(g_get_user_config_dir(), "g4linux", "lathe-tasks.ini", NULL); }

static char *group_of(Win *w) { return g_uri_escape_string(w->root, "/ ", FALSE); }

static char *own_task(Win *w, const char *id)
{
	if (!w->root)
		return NULL;
	g_autofree char *f = tasks_ini(), *g = group_of(w);
	g_autoptr(GKeyFile) k = g_key_file_new();
	g4_keep_load(k, f);
	char *s = g_key_file_get_string(k, g, id, NULL);
	if (s && !*g_strstrip(s))
		g_clear_pointer(&s, g_free);
	return s;
}

static gboolean there(Win *w, const char *name)
{
	g_autofree char *p = w->root ? g_build_filename(w->root, name, NULL) : NULL;
	return p && g_file_test(p, G_FILE_TEST_EXISTS);
}

/* What the project's own files say */
static char *found_task(Win *w, const char *id)
{
	gboolean build = !strcmp(id, "build"), run = !strcmp(id, "run");
	long cpus = sysconf(_SC_NPROCESSORS_ONLN);
	g_autofree char *j = cpus > 1 ? g_strdup_printf(" -j%ld", cpus) : g_strdup("");
	static const char *const makes[] = {"GNUmakefile", "makefile", "Makefile"};
	for (guint i = 0; i < G_N_ELEMENTS(makes); i++)
		if (there(w, makes[i])) {
			if (!run)
				return build ? g_strdup_printf("make%s", j) : g_strdup("make clean");
			g_autofree char *p = g_build_filename(w->root, makes[i], NULL), *s = NULL;
			if (g_file_get_contents(p, &s, NULL, NULL) && g_regex_match_simple("^run\\s*:", s, G_REGEX_MULTILINE, 0))
				return g_strdup("make run");
		}
	if (there(w, "meson.build"))
		return build ? g_strdup("[ -d build ] || meson setup build; meson compile -C build") : run ? NULL : g_strdup("meson compile -C build --clean");
	if (there(w, "CMakeLists.txt"))
		return build ? g_strdup_printf("cmake -B build && cmake --build build%s", j) : run ? NULL : g_strdup("cmake --build build --target clean");
	if (there(w, "Cargo.toml"))
		return g_strdup_printf("cargo %s", id);
	if (there(w, "go.mod"))
		return build ? g_strdup("go build ./...") : run ? g_strdup("go run .") : g_strdup("go clean");
	if (there(w, "configure") && build)
		return g_strdup_printf("./configure && make%s", j);
	/* else the file in front */
	View *v = win_view(w);
	if (!v || !v->d->path || v->d->diff)
		return NULL;
	g_autofree char *q = g_shell_quote(v->d->path), *base = g_strdup(v->d->path);
	const char *lang = v->d->b->lang->id;
	char *dot = strrchr(base, '.');
	if (dot && dot > strrchr(base, '/'))
		*dot = 0;
	g_autofree char *o = g_shell_quote(base);
	if (!strcmp(lang, "python"))
		return build ? g_strdup_printf("python3 -m py_compile %s", q) : run ? g_strdup_printf("python3 %s", q) : NULL;
	if (!strcmp(lang, "sh"))
		return build ? g_strdup_printf("bash -n %s", q) : run ? g_strdup_printf("bash %s", q) : NULL;
	if (dot && (!strcmp(lang, "c") || !strcmp(lang, "cpp"))) {
		const char *cc = !strcmp(lang, "c") ? "gcc" : "g++";
		return build ? g_strdup_printf("%s -Wall -g -o %s %s", cc, o, q) : /* no-tr */
		       run ? g_strdup_printf("%s -Wall -g -o %s %s && %s", cc, o, q, o) : g_strdup_printf("rm -f %s", o); /* no-tr */
	}
	return NULL;
}

static char *task(Win *w, const char *id)
{
	char *s = own_task(w, id);
	return s ? s : found_task(w, id);
}

static void edit_tasks(Win *w)
{
	static const char *const ids[] = {"build", "run", "clean"}, *const names[] = {N_("Build:"), N_("Run:"), N_("Clean:")};
	if (!w->root) {
		tell(w, _("Tasks belong to a project."), _("Open a folder first. A single file is built and run by its language."));
		return;
	}
	GtkWidget *d = gtk_dialog_new_with_buttons(_("Tasks"), w->win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, _("Cancel"), GTK_RESPONSE_CANCEL, _("Save"),
						   GTK_RESPONSE_OK, NULL);
	add_class(d, "g4-sheet");
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	GtkWidget *g = gtk_grid_new(), *e[3];
	gtk_grid_set_row_spacing(GTK_GRID(g), 8);
	gtk_grid_set_column_spacing(GTK_GRID(g), 8);
	gtk_container_set_border_width(GTK_CONTAINER(g), 16);
	for (int i = 0; i < 3; i++) {
		GtkWidget *l = gtk_label_new(_(names[i]));
		g_autofree char *own = own_task(w, ids[i]), *found = found_task(w, ids[i]);
		gtk_label_set_xalign(GTK_LABEL(l), 1);
		e[i] = gtk_entry_new();
		gtk_entry_set_width_chars(GTK_ENTRY(e[i]), 44);
		gtk_entry_set_text(GTK_ENTRY(e[i]), own ? own : "");
		gtk_entry_set_placeholder_text(GTK_ENTRY(e[i]), found ? found : _("a command"));
		gtk_entry_set_activates_default(GTK_ENTRY(e[i]), TRUE);
		gtk_label_set_mnemonic_widget(GTK_LABEL(l), e[i]);
		gtk_grid_attach(GTK_GRID(g), l, 0, i, 1, 1);
		gtk_grid_attach(GTK_GRID(g), e[i], 1, i, 1, 1);
	}
	GtkWidget *n = gtk_label_new(_("Shell commands, run in the project’s folder. Left empty, the project’s own files decide."));
	add_class(n, "g4-subtitle");
	gtk_label_set_xalign(GTK_LABEL(n), 0);
	gtk_grid_attach(GTK_GRID(g), n, 0, 3, 2, 1);
	gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(d))), g);
	gtk_widget_show_all(g);
	if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
		g_autofree char *f = tasks_ini(), *grp = group_of(w), *dir = g_path_get_dirname(f);
		g_autoptr(GKeyFile) k = g_key_file_new();
		gboolean read = g4_keep_load(k, f);
		for (int i = 0; i < 3; i++)
			g_key_file_set_string(k, grp, ids[i], gtk_entry_get_text(GTK_ENTRY(e[i])));
		g_mkdir_with_parents(dir, 0700);
		g_autoptr(GError) err = NULL;
		if (!read)              /* (every project's are in there: they aren't written over) */
			tell(w, _("The tasks can’t be kept."), f);
		else if (!g_key_file_save_to_file(k, f, &err))
			tell(w, _("The tasks can’t be kept."), err->message);
	}
	gtk_widget_destroy(d);
}

static void stop(Term *t)
{
	if (!t || !t->task || t->ended || !t->pid)
		return;
	/* as Control-C would; asked again, more firmly */
	pid_t front = -1;
	VtePty *pty = vte_terminal_get_pty(t->vt);
	if (pty)
		front = tcgetpgrp(vte_pty_get_fd(pty));
	kill(-(front > 0 ? front : t->pid), t->stops == 0 ? SIGINT : t->stops == 1 ? SIGTERM : SIGKILL);
	t->stops++;
}

void panel_task(Win *w, const char *id)
{
	if (!strcmp(id, "edit")) {
		edit_tasks(w);
		return;
	}
	if (!strcmp(id, "stop")) {
		for (int i = 0; i < count(w); i++)
			stop(nth(w, i));
		return;
	}
	g_autofree char *cmd = task(w, id);
	if (!cmd) {
		if (ask(w, _("Lathe doesn’t know how to do that for this project."), _("You can say which command it should run."), _("Cancel"), GTK_RESPONSE_CANCEL,
			_("Set the Command…"), GTK_RESPONSE_OK, NULL) == GTK_RESPONSE_OK)
			edit_tasks(w);
		return;
	}
	for (guint i = 0; i < w->docs->len; i++) {      /* what's built is what's on the screen */
		Doc *d = w->docs->pdata[i];
		if (d->path && !d->diff && buf_modified(d->b) && !doc_save(d))
			return;
	}
	for (int i = 0; i < count(w); i++) {            /* one of each; an old one's tab is used again */
		Term *t = nth(w, i);
		if (t->task && !strcmp(t->task, id)) {
			if (!t->ended) {
				shown(w);
				gtk_notebook_set_current_page(GTK_NOTEBOOK(w->panel->nb), i);
				if (ask(w, _("That’s still running."), NULL, _("Leave It"), GTK_RESPONSE_CANCEL, _("Stop and Start Again"), GTK_RESPONSE_OK, NULL) !=
				    GTK_RESPONSE_OK)
					return;
			}
			gtk_widget_destroy(t->page);
			break;
		}
	}
	const char *title = !strcmp(id, "build") ? _("Build") : !strcmp(id, "run") ? _("Run") : _("Clean");
	Term *t = term_new(w, title, id);
	shown(w);
	g_autofree char *m = g_strdup_printf("\033[1m$ %s\033[0m\r\n", cmd);
	vte_terminal_feed(t->vt, m, -1);
	char *argv[] = {"/bin/sh", "-c", cmd, NULL};
	spawn(t, argv, FALSE, !strcmp(id, "build"));
	state(w);
	gtk_widget_grab_focus(GTK_WIDGET(t->vt));
}

static void on_menu(GtkMenuItem *m, Win *w) { panel_task(w, g_object_get_data(G_OBJECT(m), "id")); }

void panel_menu(Win *w, GtkWidget *from)
{
	static const char *const ids[] = {"build", "run", "clean", "stop", "edit"}, *const names[] = {N_("Build"), N_("Run"), N_("Clean"), N_("Stop"), N_("Edit This Project’s Tasks…")};
	GtkWidget *menu = gtk_menu_new();
	gboolean running = FALSE;
	for (int i = 0; i < count(w); i++)
		running |= nth(w, i)->task && !nth(w, i)->ended;
	for (int i = 0; i < 5; i++) {
		g_autofree char *cmd = i < 3 ? task(w, ids[i]) : NULL;
		g_autofree char *label = cmd ? g_strdup_printf("%s:  %.60s%s", _(names[i]), cmd, strlen(cmd) > 60 ? "…" : "") : g_strdup(_(names[i]));
		GtkWidget *it = gtk_menu_item_new_with_label(label);
		g_object_set_data(G_OBJECT(it), "id", (gpointer)ids[i]);
		g_signal_connect(it, "activate", G_CALLBACK(on_menu), w);
		gtk_widget_set_sensitive(it, i < 3 ? cmd != NULL : i == 3 ? running : TRUE);
		if (i == 3)
			gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
		gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
	}
	gtk_widget_show_all(menu);
	gtk_menu_attach_to_widget(GTK_MENU(menu), from, NULL);
	g_signal_connect(menu, "selection-done", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_menu_popup_at_widget(GTK_MENU(menu), from, GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST, NULL);
}

/* ---- */

static void on_page(GtkNotebook *nb, GtkWidget *page, guint n, Win *w)
{
	(void)nb; (void)n;
	if (w->closing)
		return;
	Term *t = term_of(page);
	gtk_widget_set_sensitive(w->panel->stop, t && t->task && !t->ended);
}

static void on_hide(GtkButton *b, Win *w) { (void)b; win_run(w, "win.panel"); }
static void on_stop(GtkButton *b, Win *w) { (void)b; stop(current(w)); }

GtkWidget *panel_new(Win *w)
{
	Panel *p = w->panel = g_new0(Panel, 1);
	static gboolean once;
	if (!once) {
		profiles_init();
		settings_load();
	}
	once = TRUE;
	p->found = g_array_new(FALSE, FALSE, sizeof(Found));
	g_array_set_clear_func(p->found, found_clear);
	p->at = -1;
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
	p->nb = gtk_notebook_new();
	gtk_notebook_set_scrollable(GTK_NOTEBOOK(p->nb), TRUE);
	gtk_notebook_set_show_border(GTK_NOTEBOOK(p->nb), FALSE);
	p->stop = glyph_button("media-playback-stop-symbolic", _("Stop (Command-.)"), NULL);
	g_signal_connect(p->stop, "clicked", G_CALLBACK(on_stop), w);
	GtkWidget *add = glyph_button("list-add-symbolic", _("New terminal"), "win.terminal"), *hide = glyph_button("pan-down-symbolic", _("Hide (Command-J)"), NULL);
	g_signal_connect(hide, "clicked", G_CALLBACK(on_hide), w);
	GtkWidget *const all[] = {p->stop, add, hide};
	for (guint i = 0; i < 3; i++) {
		add_class(all[i], "flat");
		gtk_box_pack_start(GTK_BOX(b), all[i], FALSE, FALSE, 0);
	}
	add_class(b, "panel-buttons");
	gtk_widget_show_all(b);
	gtk_notebook_set_action_widget(GTK_NOTEBOOK(p->nb), b, GTK_PACK_END);
	g_signal_connect(p->nb, "switch-page", G_CALLBACK(on_page), w);
	gtk_box_pack_start(GTK_BOX(box), p->nb, TRUE, TRUE, 0);
	gtk_widget_show_all(box);
	gtk_widget_set_no_show_all(box, TRUE);
	return box;
}

void panel_free(Win *w)
{
	g_array_free(w->panel->found, TRUE);
	g_free(w->panel);
	w->panel = NULL;
}
