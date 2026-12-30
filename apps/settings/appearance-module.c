/* SPDX-License-Identifier: GPL-2.0-or-later */
/* appearance-module.c: libg4-appearance, the GTK 3 module that lets a program switch between Light and Dark,
 * or to another accent colour, without reading its theme again.
 *
 * GTK 3 reads its whole theme at each change of theme name: on a G4 that is a few hundred milliseconds in
 * every open program, one after another on its one processor. So g4-settingsd names this module in
 * Gtk/Modules (every GTK 3 program loads it, ours and others), keeps the theme's name as it is at a switch
 * (rewriting the theme's files for programs started later), and says the new colours in Gtk/ColorScheme, a
 * setting GTK 3 itself has ignored since 3.8: the colours alone (colors-dark.css, the accent and highlight,
 * about 2 kB). This lays them over the theme, a step above it, so the theme's rules take them; GTK restyles
 * each window and nothing else is read. A program in another theme is left alone.
 *
 * It costs a program nothing until a switch: no timers, nothing watched but GTK's own settings.
 *
 * And because every GTK 3 program loads it, a few things all of them need are here too, each under its own heading. */
#include <gtk/gtk.h>
#include <gtk/gtk-a11y.h>
#include <gdk/gdkx.h>
#include <string.h>

#define MARK "/* g4-appearance"

static GtkCssProvider *colours;
static char *at_start;   /* Gtk/ColorScheme as it was when this program started: its theme has those colours */

/* ---- Accessibility: every control from the keyboard ----
 * "g4-access: reach" in the scheme (System Settings, Accessibility): buttons and sliders that programs keep
 * out of Tab's way take their turn. A hook on GtkWidget's "map" is there only while it's on. */
#define REACH "/* g4-access: reach */"
static gulong map_hook;
static GQuark made;             /* (on a widget: it was us) */

static void reach_one(GtkWidget *w)
{
	if (gtk_widget_get_can_focus(w) || !(GTK_IS_BUTTON(w) || GTK_IS_SCALE(w) || GTK_IS_SWITCH(w)))
		return;
	GtkWidget *up = gtk_widget_get_parent(w);
	if ((up && (GTK_IS_TREE_VIEW(up) || GTK_IS_COMBO_BOX(up))) ||
	    gtk_style_context_has_class(gtk_widget_get_style_context(w), "titlebutton"))
		return;                 /* (a list's headings, a pop-up's own button, the window's three) */
	g_object_set_qdata(G_OBJECT(w), made, GINT_TO_POINTER(gtk_widget_get_focus_on_click(w) ? 2 : 1));
	gtk_widget_set_can_focus(w, TRUE);
	gtk_widget_set_focus_on_click(w, FALSE);     /* (a click still leaves the keyboard where it was) */
}

static void reach_all(GtkWidget *w, gpointer on)
{
	int was;
	if (on && gtk_widget_get_mapped(w)) {
		reach_one(w);
	} else if (!on && (was = GPOINTER_TO_INT(g_object_get_qdata(G_OBJECT(w), made)))) {
		gtk_widget_set_can_focus(w, FALSE);
		gtk_widget_set_focus_on_click(w, was == 2);
		g_object_set_qdata(G_OBJECT(w), made, NULL);
	}
	if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), reach_all, on);
}

static gboolean on_map(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)u;
	reach_one(g_value_get_object(&v[0]));
	return TRUE;
}

static void reach(gboolean on)
{
	if (on == (map_hook != 0))
		return;
	made = g_quark_from_static_string("g4-access-reach");
	guint map = g_signal_lookup("map", GTK_TYPE_WIDGET);
	if (on) {
		g_type_class_unref(g_type_class_ref(GTK_TYPE_WIDGET));
		map_hook = g_signal_add_emission_hook(map, 0, on_map, NULL, NULL);
	} else {
		g_signal_remove_emission_hook(map, map_hook);
		map_hook = 0;
	}
	GList *tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		reach_all(l->data, GINT_TO_POINTER(on));
	g_list_free(tops);
}

/* ---- A program that's opened again ----
 * A link in a note while the Browser is open behind it, "Open" in the App Store: the program that's already open is
 * told of it, and asks for its window to come to the front. GTK asks with the time of the person's last click in that
 * same program, so to the window manager it was an old window pushing itself forward, and it stayed behind; the link
 * opened in a tab nobody saw. Somebody has just opened it, so now is the time that counts. (Nothing comes forward by
 * this alone: only a program that asks. One that has no window yet is just starting, and is left as it is.) */
static gboolean on_opened_again(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)u;
	GObject *app = g_value_get_object(&v[0]);
	GdkWindow *w = NULL;
	for (GList *l = GTK_IS_APPLICATION(app) ? gtk_application_get_windows(GTK_APPLICATION(app)) : NULL; l && !w; l = l->next)
		w = gtk_widget_get_window(l->data);
	if (w && GDK_IS_X11_WINDOW(w))
		gdk_x11_window_set_user_time(w, gdk_x11_get_server_time(w));
	return TRUE;
}

static void opened_again(void)
{
	static const char *const ways[] = {"activate", "open", "command-line"};
	g_type_class_ref(G_TYPE_APPLICATION);
	for (guint i = 0; i < G_N_ELEMENTS(ways); i++)
		g_signal_add_emission_hook(g_signal_lookup(ways[i], G_TYPE_APPLICATION), 0, on_opened_again, NULL, NULL);
}

/* ---- Names ----
 * A button that shows only a picture has no name for a screen reader; its tooltip says what it is
 * ("Reply All", or "Back (Cmd-[)": without the keys). GTK asks a control's class for its name, so this
 * answers there, only when asked: nothing is looked up, or kept, in a program nobody asks. */
static const char *(*widget_name)(AtkObject *), *(*button_name)(AtkObject *);

static const char *tooltip_name(AtkObject *o, const char *own)
{
	GtkWidget *w = GTK_IS_ACCESSIBLE(o) ? gtk_accessible_get_widget(GTK_ACCESSIBLE(o)) : NULL;
	if ((own && *own) || !w || !gtk_widget_get_has_tooltip(w))
		return own;
	char *tip = gtk_widget_get_tooltip_text(w);
	if (!tip || !*tip) {
		g_free(tip);
		return own;
	}
	char *keys = g_strrstr(tip, " (");
	if (keys && keys != tip && g_str_has_suffix(tip, ")"))
		*keys = 0;
	const char *had = g_object_get_data(G_OBJECT(o), "g4-tooltip-name");
	if (!g_strcmp0(had, tip)) {
		g_free(tip);
		return had;
	}
	g_object_set_data_full(G_OBJECT(o), "g4-tooltip-name", tip, g_free);
	return tip;
}
static const char *name_of_widget(AtkObject *o) { return tooltip_name(o, widget_name(o)); }
static const char *name_of_button(AtkObject *o) { return tooltip_name(o, button_name(o)); }

/* Before any control is made: each kind's class copies these from the one it is based on. (Kept: never unref'd.) */
static void names_from_tooltips(void)
{
	AtkObjectClass *k = g_type_class_ref(GTK_TYPE_WIDGET_ACCESSIBLE);
	widget_name = k->get_name;
	k->get_name = name_of_widget;
	k = g_type_class_ref(GTK_TYPE_BUTTON_ACCESSIBLE);
	button_name = k->get_name;
	k->get_name = name_of_button;
}

static gboolean g4_theme(GtkSettings *s)
{
	g_autofree char *name = NULL;
	g_object_get(s, "gtk-theme-name", &name, NULL);
	return name && !g_ascii_strncasecmp(name, "G4", 2);
}

static void on_scheme(GtkSettings *s, GParamSpec *ps, gpointer u)
{
	(void)ps;
	(void)u;
	g_autofree char *scheme = NULL;
	g_object_get(s, "gtk-color-scheme", &scheme, NULL);
	reach(scheme && strstr(scheme, REACH));
	gboolean ours = scheme && g_str_has_prefix(scheme, MARK) && g4_theme(s);
	if (g_getenv("G4_APPEARANCE_DEBUG"))
		g_printerr("libg4-appearance: scheme %s, ours %d, at start %s, laid over %d\n", scheme ? "set" : "none", ours,
			   !g_strcmp0(scheme, at_start) ? "same" : "different", colours != NULL);
	if (!ours || (!colours && !g_strcmp0(scheme, at_start))) {
		/* (another theme: what was laid over it goes; or the colours the theme already has) */
		if (colours && !ours)
			gtk_css_provider_load_from_data(colours, "", -1, NULL);
		return;
	}
	if (!colours) {
		colours = gtk_css_provider_new();
		/* (GTK 3 puts the theme at the settings' priority, not GTK_STYLE_PROVIDER_PRIORITY_THEME: just above it,
		 * and below every program's own CSS) */
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(colours),
							  GTK_STYLE_PROVIDER_PRIORITY_SETTINGS + 1);
	}
	gtk_css_provider_load_from_data(colours, scheme, -1, NULL);
}

/* (a theme change, someone choosing another theme: the colours laid over G4's then go) */
static void on_theme(GtkSettings *s, GParamSpec *ps, gpointer u)
{
	if (colours)
		on_scheme(s, ps, u);
}

/* ---- Command in every text field ----
 * GTK's own fields know Control-X, C, V and A only, and take Command with a letter for typing: Command-C put a
 * "c" in the text. Command does what Control does there, as GTK's own key bindings, and never types: a key held
 * with it goes to the bindings alone. That is one comparison as a key reaches a field, and nothing otherwise. A
 * program that uses the key itself (a menu's shortcut, a handler of its own) has had it by then. A password's
 * field refuses to copy or cut what it hides, as it does with Control..
 *
 * And with the arrow keys Command goes to an end of the line, or of the whole text, and Option goes word by word;
 * with Shift too, what's passed is selected. Command-Delete takes away what's before the cursor in its line,
 * Option-Delete the word. A web page being written in goes by a text view's bindings, so the same is true there. */
static gboolean (*entry_key)(GtkWidget *, GdkEventKey *), (*view_key)(GtkWidget *, GdkEventKey *);

static gboolean with_command(const GdkEventKey *e)
{
	return (e->state & (GDK_SUPER_MASK | GDK_MOD4_MASK)) && !(e->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK));
}
static gboolean on_entry_key(GtkWidget *w, GdkEventKey *e)
{
	return with_command(e) ? gtk_bindings_activate_event(G_OBJECT(w), e) : entry_key(w, e);
}
/* Command-Delete in a text view. GTK has a name for it that does nothing there ("delete-from-cursor", to the start of
 * the line as it's shown), and the one that does something, to the start of the paragraph, takes the line before with
 * it where the cursor's own is empty. */
static gboolean delete_to_line_start(GtkTextView *v)
{
	GtkTextBuffer *b = gtk_text_view_get_buffer(v);
	GtkTextIter at, start;
	gtk_text_buffer_get_iter_at_mark(b, &at, gtk_text_buffer_get_insert(b));
	start = at;
	if (gtk_text_buffer_get_has_selection(b) || gtk_text_view_starts_display_line(v, &at) ||
	    !gtk_text_view_backward_display_line_start(v, &start)) {
		g_signal_emit_by_name(v, "backspace");
		return TRUE;
	}
	gtk_text_view_reset_im_context(v);
	gtk_text_buffer_begin_user_action(b);
	if (!gtk_text_buffer_delete_interactive(b, &start, &at, gtk_text_view_get_editable(v)))
		gtk_widget_error_bell(GTK_WIDGET(v));
	gtk_text_buffer_end_user_action(b);
	gtk_text_view_scroll_mark_onscreen(v, gtk_text_buffer_get_insert(b));
	return TRUE;
}
static gboolean on_view_key(GtkWidget *w, GdkEventKey *e)
{
	if (!with_command(e))
		return view_key(w, e);
	if (e->keyval == GDK_KEY_BackSpace && !(e->state & GDK_SHIFT_MASK))
		return delete_to_line_start(GTK_TEXT_VIEW(w));
	return gtk_bindings_activate_event(G_OBJECT(w), e);
}

static void command_keys(void)
{
	static const struct { guint key; const char *signal; } same[] = {
		{GDK_KEY_x, "cut-clipboard"}, {GDK_KEY_c, "copy-clipboard"}, {GDK_KEY_v, "paste-clipboard"}};
	static const struct { guint key; GdkModifierType with; GtkMovementStep step; int count; } moves[] = {
		{GDK_KEY_Left, GDK_SUPER_MASK, GTK_MOVEMENT_DISPLAY_LINE_ENDS, -1}, {GDK_KEY_Right, GDK_SUPER_MASK, GTK_MOVEMENT_DISPLAY_LINE_ENDS, 1},
		{GDK_KEY_Up, GDK_SUPER_MASK, GTK_MOVEMENT_BUFFER_ENDS, -1}, {GDK_KEY_Down, GDK_SUPER_MASK, GTK_MOVEMENT_BUFFER_ENDS, 1},
		{GDK_KEY_Left, GDK_MOD1_MASK, GTK_MOVEMENT_WORDS, -1}, {GDK_KEY_Right, GDK_MOD1_MASK, GTK_MOVEMENT_WORDS, 1}};
	static const struct { guint key; GdkModifierType with; GtkDeleteType what; int count; } deletes[] = {
		{GDK_KEY_BackSpace, GDK_SUPER_MASK, GTK_DELETE_DISPLAY_LINE_ENDS, -1},
		{GDK_KEY_BackSpace, GDK_MOD1_MASK, GTK_DELETE_WORD_ENDS, -1}, {GDK_KEY_Delete, GDK_MOD1_MASK, GTK_DELETE_WORD_ENDS, 1}};
	GtkWidgetClass *entry = g_type_class_ref(GTK_TYPE_ENTRY), *view = g_type_class_ref(GTK_TYPE_TEXT_VIEW);
	entry_key = entry->key_press_event;
	entry->key_press_event = on_entry_key;
	view_key = view->key_press_event;
	view->key_press_event = on_view_key;
	GType types[] = {GTK_TYPE_ENTRY, GTK_TYPE_TEXT_VIEW, GTK_TYPE_LABEL};
	for (guint t = 0; t < G_N_ELEMENTS(types); t++) {
		GtkBindingSet *b = gtk_binding_set_by_class(g_type_class_ref(types[t]));
		gboolean label = types[t] == GTK_TYPE_LABEL;
		for (guint i = 0; i < G_N_ELEMENTS(same); i++)
			if (!label || same[i].key == GDK_KEY_c)
				gtk_binding_entry_add_signal(b, same[i].key, GDK_SUPER_MASK, same[i].signal, 0);
		for (guint i = 0; i < G_N_ELEMENTS(moves); i++)
			for (int select = 0; select < 2; select++)
				gtk_binding_entry_add_signal(b, moves[i].key, moves[i].with | (select ? GDK_SHIFT_MASK : 0), "move-cursor", 3,
							     GTK_TYPE_MOVEMENT_STEP, moves[i].step, G_TYPE_INT, moves[i].count, G_TYPE_BOOLEAN, select);
		for (guint i = 0; !label && i < G_N_ELEMENTS(deletes); i++)
			gtk_binding_entry_add_signal(b, deletes[i].key, deletes[i].with, "delete-from-cursor", 2,
						     GTK_TYPE_DELETE_TYPE, deletes[i].what, G_TYPE_INT, deletes[i].count);
		if (types[t] == GTK_TYPE_TEXT_VIEW) {
			gtk_binding_entry_add_signal(b, GDK_KEY_a, GDK_SUPER_MASK, "select-all", 1, G_TYPE_BOOLEAN, TRUE);
			continue;
		}
		/* (as GTK does Control-A there: to the start, then to the end, selecting) */
		GtkMovementStep all = label ? GTK_MOVEMENT_PARAGRAPH_ENDS : GTK_MOVEMENT_BUFFER_ENDS;
		gtk_binding_entry_add_signal(b, GDK_KEY_a, GDK_SUPER_MASK, "move-cursor", 3, GTK_TYPE_MOVEMENT_STEP, all,
					     G_TYPE_INT, -1, G_TYPE_BOOLEAN, FALSE);
		gtk_binding_entry_add_signal(b, GDK_KEY_a, GDK_SUPER_MASK, "move-cursor", 3, GTK_TYPE_MOVEMENT_STEP, all,
					     G_TYPE_INT, 1, G_TYPE_BOOLEAN, TRUE);
	}
}

/* ---- Command-click in every list ----
 * GTK's lists add a row to those chosen with Control and a click, and don't know Command's; and Control and a click
 * is a right click here (the input driver's: Settings, Keyboard & Trackpad). So a click with Command has Control too,
 * seen as the event comes to a widget. Not a web page or a terminal, which know the two apart. */
static gboolean on_any_press(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)u;
	GtkWidget *w = g_value_get_object(&v[0]);
	GdkEventButton *e = g_value_get_boxed(&v[1]);
	if (e && e->button == 1 && (e->state & (GDK_SUPER_MASK | GDK_MOD4_MASK)) && !(e->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK)) &&
	    !g_str_has_prefix(G_OBJECT_TYPE_NAME(w), "WebKit") && !g_str_has_prefix(G_OBJECT_TYPE_NAME(w), "Vte"))
		e->state |= GDK_CONTROL_MASK;
	return TRUE;
}

static void command_clicks(void)
{
	g_type_class_ref(GTK_TYPE_WIDGET);
	g_signal_add_emission_hook(g_signal_lookup("button-press-event", GTK_TYPE_WIDGET), 0, on_any_press, NULL, NULL);
}

/* Text of another size (Settings > Accessibility): a menu or pop-up that has been open once keeps the height it
 * had then, and hides its first and last items behind arrows. Measured again, all of them, the next time they open. */
static void measure_again(GtkWidget *w, gpointer u)
{
	g_signal_emit_by_name(w, "style-updated");      /* (GTK leaves a hidden one's until it's shown: too late to measure) */
	gtk_widget_queue_resize(w);
	if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), measure_again, u);
}

static void on_text_size(GtkSettings *s, GParamSpec *ps, gpointer u)
{
	(void)s;
	(void)ps;
	GList *tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next)
		if (GTK_IS_BIN(l->data) && GTK_IS_MENU(gtk_bin_get_child(GTK_BIN(l->data))))
			measure_again(l->data, u);
	g_list_free(tops);
}

/* ---- A menu that changes while it's open ----
 * As soon as a menu has its place, GTK holds it to the size it has then (gtk_window_fixate_size). With more in it the last
 * entries are behind an arrow or cut off: a program's menu whose parts are still coming over the bus, a list of what has
 * been found so far. Here it's given the size it asks for by now, and the place it would have been opened at with that. It's
 * seen to only when what it asks for has changed, so one that's as long as the screen keeps its arrows. While it's open its
 * width only grows: one with a figure in it that changes every second would twitch. */
static void (*menu_allocate)(GtkWidget *menu, GtkAllocation *a);
static GQuark menu_size;

typedef struct {
	int wide, high;                 /* what it asked for last */
	guint id;
} MenuSize;

static void menu_size_free(gpointer data)
{
	MenuSize *m = data;
	if (m->id)
		g_source_remove(m->id);
	g_free(m);
}

static gboolean fit_menu(gpointer menu)
{
	GtkWidget *top = gtk_widget_get_toplevel(menu);
	MenuSize *m = g_object_get_qdata(menu, menu_size);
	m->id = 0;
	if (!GTK_IS_WINDOW(top) || !gtk_widget_get_mapped(top))
		return G_SOURCE_REMOVE;
	GdkWindow *w = gtk_widget_get_window(top);
	GdkRectangle screen;
	gdk_monitor_get_workarea(gdk_display_get_monitor_at_window(gdk_window_get_display(w), w), &screen);
	/* (one that a program places itself, as over the Dock, asks for no more than there's room for below where it is: with
	 * each step up it may ask for more) */
	for (int step = 0, wide = -1, high = -1; step < 20 && (wide != m->wide || high != m->high); step++) {
		wide = m->wide;                 /* (what's asked for can change again as it's laid out: on_menu_allocate) */
		high = m->high;
		GtkAllocation a = {0, 0, MAX(wide, gdk_window_get_width(w)), MIN(high, screen.height)};
		gdk_window_resize(w, a.width, a.height);
		gtk_widget_size_allocate(top, &a);
		gtk_menu_reposition(menu);
		gtk_widget_queue_resize_no_redraw(menu);        /* (or GTK goes by what it has measured already) */
		GtkRequisition wants;
		gtk_widget_get_preferred_size(top, NULL, &wants);
		m->wide = MAX(wants.width, m->wide);
		m->high = wants.height;
	}
	/* (That it was laid out here may have asked for one more turn: all is done, and a menu whose size went back and forth
	 * would never rest.) */
	if (m->id) {
		g_source_remove(m->id);
		m->id = 0;
	}
	return G_SOURCE_REMOVE;
}

static void on_menu_closed(GtkWidget *menu, gpointer u)
{
	g_signal_handlers_disconnect_by_func(menu, on_menu_closed, u);
	g_object_set_qdata(G_OBJECT(menu), menu_size, NULL);
}

static void on_menu_allocate(GtkWidget *menu, GtkAllocation *a)
{
	menu_allocate(menu, a);
	GtkWidget *top = gtk_widget_get_toplevel(menu);
	if (!GTK_IS_WINDOW(top) || gtk_window_get_window_type(GTK_WINDOW(top)) != GTK_WINDOW_POPUP)
		return;
	GtkRequisition wants;
	gtk_widget_get_preferred_size(top, NULL, &wants);
	MenuSize *m = g_object_get_qdata(G_OBJECT(menu), menu_size);
	if (!m) {
		m = g_new0(MenuSize, 1);
		g_object_set_qdata_full(G_OBJECT(menu), menu_size, m, menu_size_free);
		g_signal_connect(menu, "hide", G_CALLBACK(on_menu_closed), NULL);
	}
	if (!gtk_widget_get_mapped(top)) {      /* (it's just opening: GTK sees to it) */
		m->wide = wants.width;
		m->high = wants.height;
	} else if (wants.height != m->high || wants.width > m->wide) {
		m->wide = MAX(wants.width, m->wide);
		m->high = wants.height;
		if (!m->id)     /* (not in the midst of being laid out) */
			m->id = gdk_threads_add_idle_full(GDK_PRIORITY_EVENTS, fit_menu, menu, NULL);
	}
}

static void menus_grow(void)
{
	GtkWidgetClass *k = g_type_class_ref(GTK_TYPE_MENU);
	menu_size = g_quark_from_static_string("g4-menu-size");
	menu_allocate = k->size_allocate;
	k->size_allocate = on_menu_allocate;
}

G_MODULE_EXPORT void gtk_module_init(gint *argc, gchar ***argv);
G_MODULE_EXPORT const gchar *g_module_check_init(GModule *module);

G_MODULE_EXPORT void gtk_module_init(gint *argc, gchar ***argv)
{
	(void)argc;
	(void)argv;
	/* (once, even if GTK starts it again: a class's function put in place of itself would call itself for ever) */
	static gboolean started;
	if (started)
		return;
	started = TRUE;
	names_from_tooltips();
	command_keys();
	command_clicks();
	opened_again();
	menus_grow();
	GtkSettings *s = gtk_settings_get_default();
	if (!s)
		return;
	/* Words that can be copied (Software Update's release, Get Info) aren't all selected, in blue, as soon as a window
	 * opens or Tab comes by. */
	g_object_set(s, "gtk-label-select-on-focus", FALSE, NULL);
	g_object_get(s, "gtk-color-scheme", &at_start, NULL);
	if (g_getenv("G4_APPEARANCE_DEBUG"))
		g_printerr("libg4-appearance: loaded, scheme at start %s\n", at_start && *at_start ? "set" : "none");
	reach(at_start && strstr(at_start, REACH));
	g_signal_connect(s, "notify::gtk-color-scheme", G_CALLBACK(on_scheme), NULL);
	g_signal_connect(s, "notify::gtk-theme-name", G_CALLBACK(on_theme), NULL);
	g_signal_connect(s, "notify::gtk-xft-dpi", G_CALLBACK(on_text_size), NULL);
}

/* (kept loaded: GTK may unload modules a settings change no longer names, and its handlers are connected) */
G_MODULE_EXPORT const gchar *g_module_check_init(GModule *module)
{
	g_module_make_resident(module);
	return NULL;
}
