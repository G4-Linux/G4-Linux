
#include "g4tr.h"/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * globalmenu.h: the program in front's own menus in the menu bar (g4-shell).
 * Included by g4-shell.c after the menus' helpers.
 *
 * A GTK program (GtkApplication) says on each of its windows where its menus are on the
 * session bus: _GTK_UNIQUE_BUS_NAME, _GTK_MENUBAR_OBJECT_PATH (File, Edit, View...),
 * _GTK_APP_MENU_OBJECT_PATH (its own menu, under its name, if it has one), and the actions
 * behind them, _GTK_APPLICATION_OBJECT_PATH ("app.") and _GTK_WINDOW_OBJECT_PATH ("win.").
 * The menus here are GTK's own, made from those models (GDBusMenuModel) with those actions
 * (GDBusActionGroup): their words, shortcuts (as signs: ⌘N), ticks and dots,
 * what's dimmed and what opens further come from the program, and follow it as it
 * changes them.
 *
 * The shell's own items join the program's: in its menu (under its name)
 * Hide, Hide Others and Show All, before its last part (Quit); in its Window menu
 * Minimise, Zoom and Close, its windows (the one in front marked) and the desktops, after
 * its own; a program without a Window menu gets the shell's. They're a section of the
 * shell's ("shell." actions) in a copy of the program's menu bar made here.
 *
 * Each window's menus are made as the window appears (the first answers take a moment
 * over the bus) and kept until it goes: the program coming to the front only shows another
 * set, asking nothing of it, with no wait and nothing redrawn twice. g4-settingsd tells GTK
 * programs the shell shows their menus (the XSETTINGs Gtk/ShellShowsMenubar and
 * Gtk/ShellShowsAppMenu), so they don't draw their own as well. A program that offers none
 * (AbiWord, games) keeps the bar as before: its name in bold (About, Hide, Quit), then Go
 * and Window. A program without a Help menu gets the guide's, last (guidemenu.h).
 */

typedef struct {
	Window win;
	GtkWidget *bar;              /* its menus: a GtkMenuBar, in gm_row */
	GtkWidget *appmenu;          /* its own menu with the shell's items (a GtkMenu), if it has one */
	GMenuModel *model, *appmodel;  /* the program's (over the bus) */
	GMenu *mirror, *appmerged;     /* ...with the shell's items joined in: what's shown */
	GMenuModel *window;            /* its own Window menu, if it has one... */
	GMenu *joined;                 /* ...with the shell's items (gm_join) */
	GActionGroup *app, *wact;
	gulong changed, appchanged, windowchanged;
} GMenus;

static GHashTable *gm_windows;      /* Window -> GMenus */
static GtkWidget *gm_row;           /* where they go: after the program's name */
static GtkWidget *gm_go, *gm_window, *gm_help, *gm_programs, *gm_default_appmenu;
static GMenus *gm_shown;
static GSimpleActionGroup *gm_shell;  /* "shell.": the shell's own items in programs' menus */
static GMenu *gm_window_items;        /* Minimise, Zoom, Close; the windows; the desktops */
static GMenu *gm_window_parts[3];     /* (those three, each made again as a menu opens) */
static GMenu *gm_help_items;          /* NAME Help; the guide, its keyboard shortcuts */
static GMenu *gm_app_items;           /* Hide NAME, Hide Others, Show All */
static GMenu *gm_app_others;          /* Hide Others, Show All (for a program with its own Hide) */

/* ---- The shell's own items ---- */

static Item *gm_front_item(void) { return last_active ? item_for(last_active) : NULL; }

static void gm_act(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)u;
	const char *what = g_action_get_name(G_ACTION(a));
	Item *front = gm_front_item();
	if (!strcmp(what, "minimise"))
		minimise(last_active);
	else if (!strcmp(what, "zoom"))
		tell(last_active, "_NET_WM_STATE", 2, atom("_NET_WM_STATE_MAXIMIZED_VERT"), atom("_NET_WM_STATE_MAXIMIZED_HORZ"));
	else if (!strcmp(what, "close"))
		close_window(last_active);
	else if (!strcmp(what, "hide")) {
		for (guint i = 0; front && i < front->wins->len; i++)
			minimise(g_array_index(front->wins, Window, i));
	} else if (!strcmp(what, "hide-others")) {
		for (guint i = 0; front && i < items->len; i++) {
			Item *it = items->pdata[i];
			for (guint j = 0; it != front && j < it->wins->len; j++)
				minimise(g_array_index(it->wins, Window, j));
		}
	} else if (!strcmp(what, "show-all")) {
		for (guint i = 0; i < items->len; i++) {
			Item *it = items->pdata[i];
			for (guint j = 0; j < it->wins->len; j++)
				activate(g_array_index(it->wins, Window, j));
		}
	} else if (!strcmp(what, "window") && p)
		activate((Window)g_ascii_strtoull(g_variant_get_string(p, NULL), NULL, 16));
	else if (!strcmp(what, "desktop") && p)
		tell(root, "_NET_CURRENT_DESKTOP", g_variant_get_int32(p), 0, 0);
	else if (!strcmp(what, "help"))
		guide_help();
	else if (!strcmp(what, "guide"))
		guide_open("", NULL);
	else if (!strcmp(what, "guide-keys"))
		guide_open("keyboard-shortcuts", NULL);
}

/* The Help menu's items, for the program in front. (Command-? is the first one's.) */
static void gm_help_now(void)
{
	Item *front = gm_front_item();
	g_autofree char *program = guide_front(), *help = program && front ? g_strdup_printf(_("%s Help"), item_says(front)) : NULL;
	g_menu_remove_all(gm_help_items);
	for (int i = help ? 0 : 1; i < 3; i++) {
		GMenuItem *it = g_menu_item_new(!i ? help : i == 1 ? _("G4 Linux Guide") : _("Keyboard Shortcuts"),
						!i ? "shell.help" : i == 1 ? "shell.guide" : "shell.guide-keys");
		if (i == (help ? 0 : 1))
			g_menu_item_set_attribute(it, "accel", "s", "<Primary>question");
		g_menu_append_item(gm_help_items, it);
		g_object_unref(it);
	}
}

/* The Window menu's and the program menu's items, as they are now (made again as either
 * opens): the front program's windows, the desktop shown, its name. */
static void gm_items_now(void)
{
	Item *front = gm_front_item();
	GMenu *acts = gm_window_parts[0], *wins = gm_window_parts[1], *desks = gm_window_parts[2];
	for (int i = 0; i < 3; i++)
		g_menu_remove_all(gm_window_parts[i]);
	GMenuItem *mi = g_menu_item_new(_("Minimise"), "shell.minimise");
	g_menu_item_set_attribute(mi, "accel", "s", "<Primary>m");
	g_menu_append_item(acts, mi);
	g_object_unref(mi);
	g_menu_append(acts, _("Zoom"), "shell.zoom");
	g_menu_append(acts, _("Close"), "shell.close");
	for (guint i = 0; front && i < front->wins->len; i++) {
		Window w = g_array_index(front->wins, Window, i);
		g_autofree char *t = window_title(w), *id = g_strdup_printf("%lx", w);
		GMenuItem *it = g_menu_item_new(t && *t ? t : item_says(front), NULL);
		g_menu_item_set_action_and_target(it, "shell.window", "s", id);
		g_menu_append_item(wins, it);
		g_object_unref(it);
	}
	unsigned long n, *c = prop(root, "_NET_CURRENT_DESKTOP", &n), *count = NULL;
	int now = c && n ? (int)c[0] : 0, desks_n = 4;
	if ((count = prop(root, "_NET_NUMBER_OF_DESKTOPS", &n)) && n)
		desks_n = CLAMP((int)count[0], 1, 16);
	for (int i = 0; i < desks_n; i++) {
		g_autofree char *t = g_strdup_printf(_("Desktop %d"), i + 1);
		GMenuItem *it = g_menu_item_new(t, NULL);
		g_menu_item_set_action_and_target(it, "shell.desktop", "i", i);
		g_menu_append_item(desks, it);
		g_object_unref(it);
	}
	if (c)
		XFree(c);
	if (count)
		XFree(count);
	/* The one in front and the desktop shown: the actions' states (a tick beside them:
	 * the menus' CSS in g4-shell.c). */
	g_autofree char *front_id = g_strdup_printf("%lx", last_active);
	g_action_change_state(g_action_map_lookup_action(G_ACTION_MAP(gm_shell), "window"), g_variant_new_string(front_id));
	g_action_change_state(g_action_map_lookup_action(G_ACTION_MAP(gm_shell), "desktop"), g_variant_new_int32(now));
	g_menu_remove_all(gm_app_items);
	g_menu_remove_all(gm_app_others);
	g_autofree char *hide = g_strdup_printf(_("Hide %s"), front ? item_says(front) : "");
	mi = g_menu_item_new(hide, "shell.hide");
	g_menu_item_set_attribute(mi, "accel", "s", "<Primary>h");
	g_menu_append_item(gm_app_items, mi);
	g_object_unref(mi);
	for (int k = 0; k < 2; k++) {
		GMenu *into = k ? gm_app_others : gm_app_items;
		mi = g_menu_item_new(_("Hide Others"), "shell.hide-others");
		g_menu_item_set_attribute(mi, "accel", "s", "<Primary><Alt>h");
		g_menu_append_item(into, mi);
		g_object_unref(mi);
		g_menu_append(into, _("Show All"), "shell.show-all");
	}
}

static void gm_state(GSimpleAction *a, GVariant *v, gpointer u) { (void)u; g_simple_action_set_state(a, v); }

/* ---- A program's menus ---- */

/* The program's own Window menu with the shell's items after its own, part by part: GTK draws a line between a
 * menu's parts, but none between the parts of a part. Again whenever the program's changes (it comes over the
 * bus after the menu bar itself). */
static void gm_join(GMenus *m)
{
	GMenuModel *from[2] = {m->window, G_MENU_MODEL(gm_window_items)};
	g_menu_remove_all(m->joined);
	for (int k = 0; k < 2; k++)
		for (int i = 0, n = from[k] ? g_menu_model_get_n_items(from[k]) : 0; i < n; i++) {
			GMenuItem *it = g_menu_item_new_from_model(from[k], i);
			g_menu_append_item(m->joined, it);
			g_object_unref(it);
		}
}

static void gm_unjoin(GMenus *m)
{
	if (m->window)
		g_signal_handler_disconnect(m->window, m->windowchanged);
	g_clear_object(&m->window);
	g_clear_object(&m->joined);
}

static void gm_free(gpointer p)
{
	GMenus *m = p;
	if (!m)
		return;                          /* (a window that offered none) */
	if (gm_shown == m)
		gm_shown = NULL;
	if (m->changed)
		g_signal_handler_disconnect(m->model, m->changed);
	if (m->appchanged)
		g_signal_handler_disconnect(m->appmodel, m->appchanged);
	if (m->bar)
		gtk_widget_destroy(m->bar);
	if (m->appmenu)
		gtk_widget_destroy(m->appmenu);
	g_clear_object(&m->model);
	g_clear_object(&m->appmodel);
	g_clear_object(&m->mirror);
	gm_unjoin(m);
	g_clear_object(&m->appmerged);
	g_clear_object(&m->app);
	g_clear_object(&m->wact);
	g_free(m);
}

/* Is item I of the program's menu bar its Window menu (its underlines left out)? */
static gboolean gm_is_window(GMenuModel *model, int i)
{
	g_autofree char *label = NULL;
	if (!g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_LABEL, "s", &label))
		return FALSE;
	g_autofree char *plain = g_strdup(label);
	char *o = plain;
	for (const char *c = label; *c; c++)
		if (*c != '_')
			*o++ = *c;
	*o = 0;
	return !g_ascii_strcasecmp(plain, "Window") || !strcmp(plain, _("Window"));
}

/* Before a menu of the bar opens: the shell's items in it made current. */
static void gm_menu_opening(GtkWidget *menu, gpointer u)
{
	(void)menu; (void)u;
	gm_items_now();
	gm_help_now();
}

/* The copy shown: the program's menus, its Window menu with the shell's items after its
 * own (or the shell's, if it has none). Made again when the program's top level changes
 * (as its menus first come over the bus). */
static void gm_mirror(GMenus *m)
{
	g_menu_remove_all(m->mirror);
	gm_unjoin(m);
	int n = g_menu_model_get_n_items(m->model);
	gboolean window = FALSE;
	int help = -1;
	for (int i = 0; i < n; i++) {
		g_autofree char *label = NULL;
		if (g_menu_model_get_item_attribute(m->model, i, G_MENU_ATTRIBUTE_LABEL, "s", &label) &&
		    (!g_ascii_strcasecmp(label, "_Help") || !g_ascii_strcasecmp(label, "Help") || !strcmp(label, _("Help"))))
			help = i;
	}
	for (int i = 0; i < n; i++) {
		GMenuItem *it = g_menu_item_new_from_model(m->model, i);
		if (!window && gm_is_window(m->model, i)) {
			window = TRUE;
			m->window = g_menu_model_get_item_link(m->model, i, G_MENU_LINK_SUBMENU);
			m->joined = g_menu_new();
			gm_join(m);
			if (m->window)
				m->windowchanged = g_signal_connect_swapped(m->window, "items-changed", G_CALLBACK(gm_join), m);
			g_menu_item_set_submenu(it, G_MENU_MODEL(m->joined));
		}
		g_menu_append_item(m->mirror, it);
		g_object_unref(it);
	}
	if (n && !window) {
		/* Its menus before Help, then Window; Help last. */
		GMenuItem *w = g_menu_item_new_submenu(_("Window"), G_MENU_MODEL(gm_window_items));
		g_menu_insert_item(m->mirror, help >= 0 ? help : n, w);
		g_object_unref(w);
	}
	if (n && help < 0 && guide_there())
		g_menu_append_submenu(m->mirror, _("Help"), G_MENU_MODEL(gm_help_items));
	/* (The menus GTK made for it: the shell's items made current as each opens.) */
	GList *kids = gtk_container_get_children(GTK_CONTAINER(m->bar));
	for (GList *k = kids; k; k = k->next) {
		GtkWidget *sub = gtk_menu_item_get_submenu(GTK_MENU_ITEM(k->data));
		if (sub && !g_object_get_data(G_OBJECT(sub), "g4-opening")) {
			g_object_set_data(G_OBJECT(sub), "g4-opening", GINT_TO_POINTER(1));
			g_signal_connect(sub, "show", G_CALLBACK(gm_menu_opening), NULL);
		}
	}
	g_list_free(kids);
}

/* Has the program's menu its own Hide (app.hide)? Then the shell's adds only Hide Others
 * and Show All. */
static gboolean gm_has_hide(GMenuModel *model, int depth)
{
	for (int i = 0, n = g_menu_model_get_n_items(model); i < n; i++) {
		g_autofree char *action = NULL;
		if (g_menu_model_get_item_attribute(model, i, G_MENU_ATTRIBUTE_ACTION, "s", &action) && !strcmp(action, "app.hide"))
			return TRUE;
		g_autoptr(GMenuModel) s = depth ? NULL : g_menu_model_get_item_link(model, i, G_MENU_LINK_SECTION);
		if (s && gm_has_hide(s, depth + 1))
			return TRUE;
	}
	return FALSE;
}

/* A part of the program's menu that holds its own Hide: copied, with the shell's Hide Others
 * and Show All right after that Hide, the three together, and what followed it there
 * (Quit, say) after a line of its own. */
static void gm_append_split(GMenu *into, GMenuModel *part)
{
	GMenu *head = g_menu_new(), *tail = g_menu_new(), *cur = head;
	for (int j = 0, n = g_menu_model_get_n_items(part); j < n; j++) {
		g_autofree char *action = NULL;
		GMenuItem *it = g_menu_item_new_from_model(part, j);
		g_menu_append_item(cur, it);
		g_object_unref(it);
		if (cur == head && g_menu_model_get_item_attribute(part, j, G_MENU_ATTRIBUTE_ACTION, "s", &action) &&
		    !strcmp(action, "app.hide")) {
			for (int k = 0, nk = g_menu_model_get_n_items(G_MENU_MODEL(gm_app_others)); k < nk; k++) {
				GMenuItem *o = g_menu_item_new_from_model(G_MENU_MODEL(gm_app_others), k);
				g_menu_append_item(head, o);
				g_object_unref(o);
			}
			cur = tail;
		}
	}
	g_menu_append_section(into, NULL, G_MENU_MODEL(head));
	if (g_menu_model_get_n_items(G_MENU_MODEL(tail)))
		g_menu_append_section(into, NULL, G_MENU_MODEL(tail));
	g_object_unref(head);
	g_object_unref(tail);
}

/* The program's own menu with the shell's: Hide Others and Show All right after the
 * program's own Hide; or, if it has none, Hide, Hide Others and Show All after all but
 * its last part (Quit). */
static void gm_appmerge(GMenus *m)
{
	g_menu_remove_all(m->appmerged);
	int n = g_menu_model_get_n_items(m->appmodel), sections = 0;
	for (int i = 0; i < n; i++) {
		g_autoptr(GMenuModel) s = g_menu_model_get_item_link(m->appmodel, i, G_MENU_LINK_SECTION);
		sections += s != NULL;
	}
	if (gm_has_hide(m->appmodel, 0)) {
		if (sections < n) {        /* (its items not in parts: one part) */
			gm_append_split(m->appmerged, m->appmodel);
			return;
		}
		for (int i = 0; i < n; i++) {
			g_autoptr(GMenuModel) s = g_menu_model_get_item_link(m->appmodel, i, G_MENU_LINK_SECTION);
			if (gm_has_hide(s, 1)) {
				gm_append_split(m->appmerged, s);
			} else {
				GMenuItem *it = g_menu_item_new_from_model(m->appmodel, i);
				g_menu_append_item(m->appmerged, it);
				g_object_unref(it);
			}
		}
		return;
	}
	GMenuModel *ours = G_MENU_MODEL(gm_app_items);
	if (sections == n && n > 1) {
		for (int i = 0; i < n; i++) {
			if (i == n - 1)
				g_menu_append_section(m->appmerged, NULL, ours);
			GMenuItem *it = g_menu_item_new_from_model(m->appmodel, i);
			g_menu_append_item(m->appmerged, it);
			g_object_unref(it);
		}
	} else {
		g_menu_append_section(m->appmerged, NULL, m->appmodel);
		g_menu_append_section(m->appmerged, NULL, ours);
	}
}

/* The program's own menu opening: made again with what has come over the bus since. */
static void gm_app_opening(GtkWidget *menu, gpointer m)
{
	(void)menu;
	gm_items_now();
	gm_appmerge(m);
}

/* G4 Linux's own menus beside a program's: Go and Window when it has none of its own
 * (and Programs, if it's asked for). */
static void gm_rest(void)
{
	if (!gm_row)
		return;
	gboolean own = gm_shown && g_menu_model_get_n_items(gm_shown->model) > 0;
	gtk_widget_set_visible(gm_programs, gm_programs_wanted && !own);
	gtk_widget_set_visible(gm_go, !own);
	gtk_widget_set_visible(gm_window, !own);
	gtk_widget_set_visible(gm_help, !own && guide_there());
	if (gm_shown && gm_shown->bar)
		gtk_widget_set_visible(gm_shown->bar, own);
}

static void gm_items_changed(GMenuModel *model, int at, int removed, int added, gpointer u)
{
	(void)model; (void)at; (void)removed; (void)added;
	gm_mirror(u);
	if (gm_shown == u)
		gm_rest();
}

/* The menu under the program's name: its own (with the shell's items) if it has one, else
 * G4 Linux's (Hide, Quit). */
static void gm_app_choose(void)
{
	GMenus *m = gm_shown;
	GtkWidget *want = m && m->appmenu && g_menu_model_get_n_items(m->appmodel) ? m->appmenu : gm_default_appmenu;
	GtkWidget *was = gtk_menu_item_get_submenu(GTK_MENU_ITEM(app_item));
	if (was == want)
		return;
	if (was)
		g_object_ref(was);
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(app_item), want);
	if (was)
		g_object_unref(was);
}

/* The same, but never under the pointer: while the one in place is open, it stays (even if
 * another window comes to the front), and the choice waits until it has closed. */
static void gm_app_again(void)
{
	GtkWidget *was = gtk_menu_item_get_submenu(GTK_MENU_ITEM(app_item));
	if (!was || !gtk_widget_get_visible(was))
		gm_app_choose();
}

/* The program's own menu comes over the bus, often after its window is in front already:
 * put in place then. */
static void gm_app_changed(GMenuModel *model, int at, int removed, int added, gpointer u)
{
	(void)model; (void)at; (void)removed; (void)added;
	gm_appmerge(u);
	if (gm_shown == u)
		gm_app_again();
}

static gboolean gm_app_idle(gpointer u)
{
	(void)u;
	gm_app_again();
	return G_SOURCE_REMOVE;
}

/* A menu under the program's name has closed: another may be due since. Seen to in a moment,
 * as GTK is still closing this one here, and an item of it may be about to run. */
static void gm_app_closed(GtkWidget *menu, gpointer u)
{
	(void)menu; (void)u;
	g_idle_add(gm_app_idle, NULL);
}

static void gm_add_groups(GtkWidget *w, GMenus *m)
{
	if (m->app)
		gtk_widget_insert_action_group(w, "app", m->app);
	if (m->wact)
		gtk_widget_insert_action_group(w, "win", m->wact);
	gtk_widget_insert_action_group(w, "shell", G_ACTION_GROUP(gm_shell));
}

/* A window's menus, made the first time it's seen (NULL: it offers none). */
static GMenus *gm_for(Window w)
{
	if (!gm_windows)
		gm_windows = g_hash_table_new_full(NULL, NULL, NULL, gm_free);
	GMenus *m = g_hash_table_lookup(gm_windows, GSIZE_TO_POINTER(w));
	if (m || g_hash_table_contains(gm_windows, GSIZE_TO_POINTER(w)))
		return m;
	g_autofree char *bus = utf8_prop(w, "_GTK_UNIQUE_BUS_NAME"), *bar = utf8_prop(w, "_GTK_MENUBAR_OBJECT_PATH"),
			*appmenu = utf8_prop(w, "_GTK_APP_MENU_OBJECT_PATH"), *app = utf8_prop(w, "_GTK_APPLICATION_OBJECT_PATH"),
			*win = utf8_prop(w, "_GTK_WINDOW_OBJECT_PATH");
	GDBusConnection *c = session_bus();
	if (!bus || !c || (!bar && !appmenu)) {
		g_hash_table_insert(gm_windows, GSIZE_TO_POINTER(w), NULL);   /* (none: not asked again) */
		return NULL;
	}
	m = g_new0(GMenus, 1);
	m->win = w;
	if (app)
		m->app = G_ACTION_GROUP(g_dbus_action_group_get(c, bus, app));
	if (win)
		m->wact = G_ACTION_GROUP(g_dbus_action_group_get(c, bus, win));
	m->model = bar ? G_MENU_MODEL(g_dbus_menu_model_get(c, bus, bar)) : G_MENU_MODEL(g_menu_new());
	m->mirror = g_menu_new();
	m->bar = gtk_menu_bar_new_from_model(G_MENU_MODEL(m->mirror));
	gm_add_groups(m->bar, m);
	gtk_widget_set_no_show_all(m->bar, TRUE);
	gtk_box_pack_start(GTK_BOX(gm_row), m->bar, FALSE, FALSE, 0);
	m->changed = g_signal_connect_after(m->model, "items-changed", G_CALLBACK(gm_items_changed), m);
	gm_mirror(m);
	if (appmenu) {
		m->appmodel = G_MENU_MODEL(g_dbus_menu_model_get(c, bus, appmenu));
		m->appmerged = g_menu_new();
		m->appmenu = gtk_menu_new_from_model(G_MENU_MODEL(m->appmerged));
		g_object_ref_sink(m->appmenu);
		gm_add_groups(m->appmenu, m);
		g_signal_connect(m->appmenu, "show", G_CALLBACK(gm_app_opening), m);
		g_signal_connect(m->appmenu, "hide", G_CALLBACK(gm_app_closed), NULL);
		m->appchanged = g_signal_connect_after(m->appmodel, "items-changed", G_CALLBACK(gm_app_changed), m);
		gm_appmerge(m);
	}
	g_hash_table_insert(gm_windows, GSIZE_TO_POINTER(w), m);
	return m;
}

/* The windows open now (_NET_CLIENT_LIST): menus made for the new ones, ahead of their
 * coming to the front; the closed ones' let go. */
static void gm_windows_now(const Window *v, unsigned long n)
{
	if (!gm_row)
		return;
	if (gm_windows) {
		GHashTableIter it;
		gpointer key;
		g_hash_table_iter_init(&it, gm_windows);
		while (g_hash_table_iter_next(&it, &key, NULL)) {
			gboolean open = FALSE;
			for (unsigned long i = 0; i < n && !open; i++)
				open = v[i] == (Window)GPOINTER_TO_SIZE(key);
			if (!open)
				g_hash_table_iter_remove(&it);
		}
	}
	for (unsigned long i = 0; i < n; i++)
		gm_for(v[i]);
}

/* Say how long each change took (on stderr: the session's log)? G4_SHELL_TIMING, the
 * tests, or $XDG_RUNTIME_DIR/g4linux-timing there (to measure a running session). */
static gboolean gm_timing(void)
{
	if (g_getenv("G4_SHELL_TIMING") || hardware_test)
		return TRUE;
	g_autofree char *f = g_build_filename(g_get_user_runtime_dir(), "g4linux-timing", NULL);
	return g_file_test(f, G_FILE_TEST_EXISTS);
}

/* The window in front changed: its menus shown (made now if they weren't), the ones
 * before hidden, in the same moment. */
static void gm_front(Window w)
{
	if (!gm_row)
		return;
	gint64 t0 = g_get_monotonic_time();
	GMenus *m = w ? gm_for(w) : NULL;
	if (m != gm_shown && gm_shown && gm_shown->bar)
		gtk_widget_hide(gm_shown->bar);
	gm_shown = m;
	gm_rest();
	gm_app_again();
	if (gm_timing()) {
		g_autoptr(GString) titles = g_string_new(NULL);
		for (int i = 0, n = m ? g_menu_model_get_n_items(G_MENU_MODEL(m->mirror)) : 0; i < n; i++) {
			g_autofree char *label = NULL;
			if (g_menu_model_get_item_attribute(G_MENU_MODEL(m->mirror), i, G_MENU_ATTRIBUTE_LABEL, "s", &label))
				g_string_append_printf(titles, " %s", label);
		}
		g_printerr("menus: 0x%lx:%s (%.1f ms)\n", w, m ? titles->str : " (its own: none)", (g_get_monotonic_time() - t0) / 1000.0);
	}
}

/* Shortcuts' keys in order: Control, Option, Shift, Command (⌥⌘H, ⌥⇧⌘V). GTK writes them as Shift,
 * Control, Alt (⇧⌘⌥ here, as Control is Command). Where Option goes
 * with another key, or Control is itself, the label is fetched again with the names, for just that moment, given
 * to GTK's places in our order. The shortcut itself is left as it is, so if GTK ever
 * fetches the label again by itself, only the order goes back. */
static GtkAccelLabel *gm_accel_label(GtkWidget *item)
{
	GtkWidget *c = GTK_IS_BIN(item) ? gtk_bin_get_child(GTK_BIN(item)) : NULL;
	if (!c || GTK_IS_ACCEL_LABEL(c))
		return c ? GTK_ACCEL_LABEL(c) : NULL;
	GtkAccelLabel *al = NULL;
	if (GTK_IS_CONTAINER(c)) {   /* (an item with a picture: the picture and the label in a box) */
		GList *l = gtk_container_get_children(GTK_CONTAINER(c));
		for (GList *i = l; i && !al; i = i->next)
			if (GTK_IS_ACCEL_LABEL(i->data))
				al = i->data;
		g_list_free(l);
	}
	return al;
}

/* The keys written as signs rather than names: ⌘⌫ where GTK writes ⌘Backspace.
 * GTK writes a key that is a character as that character, so the label is given the
 * sign's own (Unicode) key to show; the shortcut itself stays the program's. */
static gunichar gm_key_sign(guint key)
{
	switch (key) {
	case GDK_KEY_BackSpace: return 0x232B;                       /* ⌫ */
	case GDK_KEY_Delete: case GDK_KEY_KP_Delete: return 0x2326;  /* ⌦ */
	case GDK_KEY_Return: case GDK_KEY_KP_Enter: return 0x21A9;   /* ↩ */
	case GDK_KEY_Escape: return 0x238B;                          /* ⎋ */
	case GDK_KEY_Tab: case GDK_KEY_ISO_Left_Tab: return 0x21E5;  /* ⇥ */
	case GDK_KEY_Left: return 0x2190;                            /* ← */
	case GDK_KEY_Up: return 0x2191;                              /* ↑ */
	case GDK_KEY_Right: return 0x2192;                           /* → */
	case GDK_KEY_Down: return 0x2193;                            /* ↓ */
	case GDK_KEY_Page_Up: return 0x21DE;                         /* ⇞ */
	case GDK_KEY_Page_Down: return 0x21DF;                       /* ⇟ */
	case GDK_KEY_Home: return 0x2196;                            /* ↖ */
	case GDK_KEY_End: return 0x2198;                             /* ↘ */
	case GDK_KEY_backslash: return 0x2216;                       /* ∖ (GTK writes the word for \ itself) */
	}
	return 0;
}

static void gm_keys_mac(GtkWidget *item)
{
	GtkAccelLabel *al = gm_accel_label(item);
	guint key = 0;
	GdkModifierType mods = 0;
	if (al)
		gtk_accel_label_get_accel(al, &key, &mods);
	const GdkModifierType ours = GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_MOD1_MASK;
	gunichar sign = key ? gm_key_sign(key) : 0;
	/* (Command with Space is Search's and with Tab the switcher's, and never comes to a program: with those two its
	 * Control is the Control key itself: ⌃Space, ⌃⇧⇥) */
	gboolean ours_only = !(mods & GDK_MODIFIER_MASK & ~ours);
	gboolean control = ours_only && (mods & GDK_CONTROL_MASK) &&
			   (key == GDK_KEY_space || key == GDK_KEY_Tab || key == GDK_KEY_ISO_Left_Tab);
	gboolean reorder = control || (key && ours_only && (mods & GDK_MOD1_MASK) && (mods & (GDK_SHIFT_MASK | GDK_CONTROL_MASK)));
	if (!sign && !reorder)
		return;
	if (sign && !reorder) {
		gtk_accel_label_set_accel(al, gdk_unicode_to_keyval(sign), mods);
		return;
	}
	const GdkModifierType gtk_order[3] = {GDK_SHIFT_MASK, GDK_CONTROL_MASK, GDK_MOD1_MASK};
	const GdkModifierType mac_order[2][3] = {{GDK_MOD1_MASK, GDK_SHIFT_MASK, GDK_CONTROL_MASK},
						 {GDK_CONTROL_MASK, GDK_MOD1_MASK, GDK_SHIFT_MASK}};
	const char *mac_names[2][3] = {{"⌥", "⇧", "⌘"}, {"⌃", "⌥", "⇧"}};
	GtkAccelLabelClass *k = GTK_ACCEL_LABEL_GET_CLASS(al);
	char **place[3] = {&k->mod_name_shift, &k->mod_name_control, &k->mod_name_alt};
	char *keep[3] = {*place[0], *place[1], *place[2]};
	for (int i = 0, j = 0; i < 3; i++) {
		if (!(mods & gtk_order[i]))
			continue;
		while (!(mods & mac_order[control][j]))
			j++;
		*place[i] = (char *)mac_names[control][j++];
	}
	if (sign)   /* (setting the key only clears the label, to be made later: made now, below) */
		gtk_accel_label_set_accel(al, gdk_unicode_to_keyval(sign), mods);
	gtk_accel_label_refetch(al);
	for (int i = 0; i < 3; i++)
		*place[i] = keep[i];
}

static void gm_keys_changed(GObject *o, GParamSpec *p, gpointer u)
{
	(void)p; (void)u;
	gm_keys_mac(GTK_WIDGET(o));
}

/* An item of a menu: its shortcut now, and again whenever the program gives it another. */
static void gm_keys_watch(GtkWidget *item, gpointer u)
{
	(void)u;
	if (!GTK_IS_MENU_ITEM(item) || g_object_get_data(G_OBJECT(item), "g4-keys"))
		return;
	g_object_set_data(G_OBJECT(item), "g4-keys", GINT_TO_POINTER(1));
	if (g_object_class_find_property(G_OBJECT_GET_CLASS(item), "accel"))   /* (GTK's items for a menu model) */
		g_signal_connect(item, "notify::accel", G_CALLBACK(gm_keys_changed), NULL);
	gm_keys_mac(item);
}

static void gm_item_added(GtkMenuShell *m, GtkWidget *item, gint pos, gpointer u)
{
	(void)m; (void)pos;
	gm_keys_watch(item, u);
}

/* Every GTK menu the shell shows, the programs' included: a window with transparency for
 * its round corners where there's a compositor, and the corners cut where there isn't (as
 * style_menu does for the shell's own). Done as it's first shown, before it's made. Its
 * shortcuts in our order (gm_keys_mac), the items there now and those that come. */
static void kn_menu_shown(GtkWidget *menu);     /* (keynav.h) */
static gboolean gm_menu_shown(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)u;
	GtkWidget *w = g_value_get_object(&v[0]);
	if (GTK_IS_MENU(w))
		kn_menu_shown(w);
	if (!GTK_IS_MENU(w) || g_object_get_data(G_OBJECT(w), "g4-styled"))
		return TRUE;
	g_object_set_data(G_OBJECT(w), "g4-styled", GINT_TO_POINTER(1));
	gtk_container_foreach(GTK_CONTAINER(w), gm_keys_watch, NULL);
	g_signal_connect_after(w, "insert", G_CALLBACK(gm_item_added), NULL);
	GdkVisual *rgba = gdk_screen_get_rgba_visual(gtk_widget_get_screen(w));
	GtkWidget *top = gtk_widget_get_toplevel(w);
	if (rgba && GTK_IS_WINDOW(top) && !gtk_widget_get_realized(top))
		gtk_widget_set_visual(top, rgba);
	g_signal_connect(w, "size-allocate", G_CALLBACK(on_menu_size), NULL);
	return TRUE;
}

static void globalmenu_start(GtkWidget *row, GtkWidget *programs, GtkWidget *go, GtkWidget *window, GtkWidget *help)
{
	gm_row = row;
	gm_programs = programs;
	gm_go = go;
	gm_window = window;
	gm_help = help;
	gm_default_appmenu = gtk_menu_item_get_submenu(GTK_MENU_ITEM(app_item));
	g_object_ref(gm_default_appmenu);
	g_signal_connect(gm_default_appmenu, "hide", G_CALLBACK(gm_app_closed), NULL);
	g_signal_add_emission_hook(g_signal_lookup("show", GTK_TYPE_WIDGET), 0, gm_menu_shown, NULL, NULL);
	/* Shortcuts as signs: ⌘N, ⇧⌘S, ⌥⌘H (the programs' Primary is Command;
	 * the order where Option goes with another, gm_keys_mac). */
	GtkAccelLabelClass *k = g_type_class_ref(GTK_TYPE_ACCEL_LABEL);
	g_free(k->mod_name_shift), k->mod_name_shift = g_strdup("⇧");
	g_free(k->mod_name_control), k->mod_name_control = g_strdup("⌘");
	g_free(k->mod_name_alt), k->mod_name_alt = g_strdup("⌥");
	g_free(k->mod_separator), k->mod_separator = g_strdup("");
	/* The shell's own items. */
	gm_shell = g_simple_action_group_new();
	const GActionEntry acts[] = {
		{"minimise", gm_act, NULL, NULL, NULL, {0}}, {"zoom", gm_act, NULL, NULL, NULL, {0}},
		{"close", gm_act, NULL, NULL, NULL, {0}}, {"hide", gm_act, NULL, NULL, NULL, {0}},
		{"hide-others", gm_act, NULL, NULL, NULL, {0}}, {"show-all", gm_act, NULL, NULL, NULL, {0}},
		{"window", gm_act, "s", "''", gm_state, {0}}, {"desktop", gm_act, "i", "0", gm_state, {0}},
		{"help", gm_act, NULL, NULL, NULL, {0}}, {"guide", gm_act, NULL, NULL, NULL, {0}},
		{"guide-keys", gm_act, NULL, NULL, NULL, {0}},
	};
	g_action_map_add_action_entries(G_ACTION_MAP(gm_shell), acts, G_N_ELEMENTS(acts), NULL);
	gm_window_items = g_menu_new();
	for (int i = 0; i < 3; i++) {
		gm_window_parts[i] = g_menu_new();
		g_menu_append_section(gm_window_items, NULL, G_MENU_MODEL(gm_window_parts[i]));
	}
	gm_app_items = g_menu_new();
	gm_app_others = g_menu_new();
	gm_help_items = g_menu_new();
	/* (the Help menu beside Go and Window: the same items, made as it opens) */
	GtkWidget *hm = gtk_menu_new_from_model(G_MENU_MODEL(gm_help_items));
	gtk_widget_insert_action_group(hm, "shell", G_ACTION_GROUP(gm_shell));
	g_signal_connect(hm, "show", G_CALLBACK(gm_menu_opening), NULL);
	gtk_menu_item_set_submenu(GTK_MENU_ITEM(gm_help), hm);
	gm_help_now();
	gm_items_now();
	gm_rest();
}
