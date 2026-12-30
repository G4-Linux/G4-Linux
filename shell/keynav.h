/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * keynav.h: the menu bar and the Dock from the keyboard (g4-shell). Included by g4-shell.c after
 * bluetooth.h, once everything on the menu bar is declared.
 *
 *   Control-Option-M   (or Control-F2) the menu bar: Left and Right go along it (all of it, its extras too), Down or
 *                      Return opens, Escape goes back to the program. In an open menu Left and Right
 *                      open the next one, across the bar's several GtkMenuBars. (The pointer sliding along
 *                      the bar with a menu open does too: kn_slid, at the end of the menu bar's part.)
 *   Control-Option-D   (or Control-F3) the Dock: Left and Right (Home, End, or a name's first letter) choose, Return
 *                      opens, Up or Down opens the icon's menu, Escape leaves. In a Dock at the side of the
 *                      screen Up and Down choose, and Left or Right opens the menu.
 *
 * Both are in ~/.config/g4linux/shortcuts (menu-bar=, dock=). Neither window takes the keyboard by
 * itself, so while one is in use the shell holds it, and the pointer (grab_hold, capture.h): it lets go
 * at a click anywhere, when another window comes to the front, when the screen is being locked, and after
 * half a minute without a key. Nothing runs otherwise.
 */

static struct {
	int mode;                       /* 0: not in use; 1: the menu bar; 2: the Dock */
	GtkWidget *item;                /* the menu bar item chosen */
	int dock;                       /* the Dock's */
	guint open_idle, idle;          /* idle: nothing pressed for KN_IDLE seconds */
	Window front;                   /* the window in front as it began */
	gulong clicks;                  /* the hook for a click on any window of ours */
} kn;
#define KN_IDLE 30
enum { KN_OFF, KN_BAR, KN_DOCK };

static void kn_forget(void)
{
	if (kn.item)
		g_object_remove_weak_pointer(G_OBJECT(kn.item), (gpointer *)&kn.item);
	kn.item = NULL;
}

static void kn_end(void)
{
	if (!kn.mode)
		return;
	if (kn.mode == KN_BAR && kn.item)
		gtk_widget_unset_state_flags(kn.item, GTK_STATE_FLAG_PRELIGHT);
	if (kn.idle)
		g_source_remove(kn.idle);
	kn.idle = 0;
	if (kn.clicks)
		g_signal_remove_emission_hook(g_signal_lookup("button-press-event", GTK_TYPE_WIDGET), kn.clicks);
	kn.clicks = 0;
	if (kn.mode == KN_DOCK)
		show_tag(-1);
	kn.mode = KN_OFF;
	kn_forget();
	kn_dock_item = -1;
	grab_release();
	redraw_dock();
	dockhide_let_go();
}

static gboolean kn_idle(gpointer u)
{
	(void)u;
	kn.idle = 0;
	kn_end();
	return G_SOURCE_REMOVE;
}

static void kn_awake(void)
{
	const char *t = g_getenv("G4_SHELL_KEYS_IDLE");         /* (the tests: fewer seconds) */
	if (kn.idle)
		g_source_remove(kn.idle);
	kn.idle = g_timeout_add_seconds(t ? atoi(t) : KN_IDLE, kn_idle, NULL);
}

/* A click, on a window of ours or (the grab's) on any other: the keys' turn is over. The hook stays
 * until kn_end takes it away, which can't be done from within it. */
static gboolean kn_clicked(gpointer u)
{
	(void)u;
	kn_end();
	return G_SOURCE_REMOVE;
}
static gboolean kn_click_seen(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)v; (void)u;
	g_idle_add_full(G_PRIORITY_HIGH, kn_clicked, NULL, NULL);
	return TRUE;
}

static void kn_begin(int mode, GtkWidget *w)
{
	kn.mode = mode;
	kn.front = active_window();
	kn.clicks = g_signal_add_emission_hook(g_signal_lookup("button-press-event", GTK_TYPE_WIDGET), 0, kn_click_seen, NULL, NULL);
	kn_awake();
	grab_hold(w, NULL, TRUE);
}

/* ---- The menu bar ---- */

static void kn_collect(GtkWidget *w, gpointer list)
{
	if (!gtk_widget_get_visible(w))
		return;
	if (GTK_IS_MENU_ITEM(w)) {
		if (gtk_widget_get_sensitive(w) && !GTK_IS_SEPARATOR_MENU_ITEM(w))
			g_ptr_array_add(list, w);
	} else if (GTK_IS_CONTAINER(w)) {
		gtk_container_foreach(GTK_CONTAINER(w), kn_collect, list);
	}
}

static int kn_by_place(gconstpointer a, gconstpointer b)
{
	int x = 0, y = 0, no;           /* (each GtkMenuBar's items count from its own edge) */
	gtk_widget_translate_coordinates(*(GtkWidget **)a, bar, 0, 0, &x, &no);
	gtk_widget_translate_coordinates(*(GtkWidget **)b, bar, 0, 0, &y, &no);
	return x - y;
}

/* Everything on the bar that opens, left to right. */
static GPtrArray *kn_items(void)
{
	GPtrArray *l = g_ptr_array_new();
	gtk_container_foreach(GTK_CONTAINER(bar), kn_collect, l);
	g_ptr_array_sort(l, kn_by_place);
	return l;
}

static GtkWidget *kn_beside(GtkWidget *from, int by)
{
	g_autoptr(GPtrArray) l = kn_items();
	guint at = 0;
	if (!l->len)
		return NULL;
	if (!from || !g_ptr_array_find(l, from, &at))
		return l->pdata[0];
	return l->pdata[(at + l->len + by) % l->len];
}

static void kn_choose(GtkWidget *item)
{
	if (kn.item)
		gtk_widget_unset_state_flags(kn.item, GTK_STATE_FLAG_PRELIGHT);
	kn_forget();
	if (item) {
		/* (a program's menus go with it) */
		kn.item = item;
		g_object_add_weak_pointer(G_OBJECT(item), (gpointer *)&kn.item);
		gtk_widget_set_state_flags(item, GTK_STATE_FLAG_PRELIGHT, FALSE);
	}
}

static void kn_open(void)
{
	GtkWidget *item = kn.item;
	guint32 when = gtk_get_current_event_time();
	kn_end();
	if (!item)
		return;
	if (gtk_menu_item_get_submenu(GTK_MENU_ITEM(item))) {
		gtk_widget_mnemonic_activate(item, FALSE);      /* (as Alt and a letter open one: its first choice chosen) */
		return;
	}
	/* The clock, the sound, Search...: as a click opens them. */
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	e->button.window = g_object_ref(gtk_widget_get_window(item));
	e->button.button = 1;
	e->button.time = when;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
	gboolean done = FALSE;
	g_signal_emit_by_name(item, "button-press-event", e, &done);
	gdk_event_free(e);
}

static void kn_bar_from(GtkWidget *item)
{
	kn_end();
	kn_begin(KN_BAR, bar);
	kn_choose(item);
}

static gboolean kn_open_later(gpointer item)
{
	kn.open_idle = 0;
	if (gtk_widget_get_toplevel(item) != bar)       /* (its program went meanwhile) */
		return G_SOURCE_REMOVE;
	kn_bar_from(item);
	if (gtk_menu_item_get_submenu(GTK_MENU_ITEM(item)))
		kn_open();
	return G_SOURCE_REMOVE;
}

/* Left or Right past an open menu: the next item of the whole bar, not of this GtkMenuBar alone. */
static gboolean kn_moved(GtkMenuShell *shell, int by, gpointer u)
{
	(void)u;
	GtkWidget *now = gtk_menu_shell_get_selected_item(shell);
	if (!now || (by != 1 && by != -1))
		return FALSE;
	GtkWidget *next = kn_beside(now, by);
	if (!next || next == now)
		return TRUE;
	gtk_menu_shell_cancel(shell);
	if (!kn.open_idle)
		kn.open_idle = g_idle_add_full(G_PRIORITY_DEFAULT, kn_open_later, g_object_ref(next), g_object_unref);
	return TRUE;
}

/* Each GtkMenuBar on the bar, the program's own too as it changes: told once. */
static void kn_watch_bars(GtkWidget *w, gpointer u)
{
	if (GTK_IS_MENU_BAR(w)) {
		if (!g_object_get_data(G_OBJECT(w), "kn")) {
			g_object_set_data(G_OBJECT(w), "kn", w);
			g_signal_connect(w, "move-selected", G_CALLBACK(kn_moved), NULL);
		}
	} else if (GTK_IS_CONTAINER(w)) {
		gtk_container_foreach(GTK_CONTAINER(w), kn_watch_bars, u);
	}
}

/* The pointer sliding along the bar with a menu open, onto an item of another GtkMenuBar (from File to the program's
 * name, or to Go): GTK opens the next one only within one GtkMenuBar, so here the open one closes and that one opens, as
 * if it had been pressed. (Not the ones without a menu: the clock, Search.) */
static GtkMenuShell *kn_open_bar(GtkWidget *w)
{
	GtkMenuShell *found = NULL;
	if (GTK_IS_MENU_BAR(w)) {
		GtkWidget *now = gtk_menu_shell_get_selected_item(GTK_MENU_SHELL(w));
		GtkWidget *menu = now ? gtk_menu_item_get_submenu(GTK_MENU_ITEM(now)) : NULL;
		return menu && gtk_widget_get_visible(menu) ? GTK_MENU_SHELL(w) : NULL;
	}
	g_autoptr(GList) l = GTK_IS_CONTAINER(w) ? gtk_container_get_children(GTK_CONTAINER(w)) : NULL;
	for (GList *k = l; k && !found; k = k->next)
		found = kn_open_bar(k->data);
	return found;
}

typedef struct { GtkWidget *item; GdkWindow *window; gboolean held; } Slid;

static void kn_slid_free(gpointer p)
{
	Slid *s = p;
	g_object_unref(s->item);
	g_object_unref(s->window);
	g_free(s);
}

static gboolean kn_slid_open(gpointer p)
{
	Slid *s = p;
	kn.open_idle = 0;
	if (gtk_widget_get_toplevel(s->item) != bar || gdk_window_is_destroyed(s->window) || kn_open_bar(bar))
		return G_SOURCE_REMOVE;
	for (int up = 0; up <= !s->held; up++) {        /* (the button still held down: its own release comes) */
		GdkEvent *e = gdk_event_new(up ? GDK_BUTTON_RELEASE : GDK_BUTTON_PRESS);
		e->button.window = g_object_ref(s->window);
		e->button.button = 1;
		e->button.time = gdk_x11_get_server_time(gtk_widget_get_window(bar));
		gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
	return G_SOURCE_REMOVE;
}

static gulong kn_slide_hook;
static gboolean kn_slid(GSignalInvocationHint *h, guint n, const GValue *v, gpointer u)
{
	(void)h; (void)n; (void)u;
	GtkMenuShell *open = kn_open_bar(bar);
	if (!open && !kn.open_idle) {
		kn_slide_hook = 0;
		return FALSE;                           /* (all closed: nothing listens until the next one opens) */
	}
	GdkEvent *e = g_value_get_boxed(&v[1]);
	if (!open || kn.open_idle || !e || e->type != GDK_ENTER_NOTIFY || e->crossing.mode != GDK_CROSSING_NORMAL)
		return TRUE;
	GtkWidget *item = gtk_get_event_widget(e);
	while (item && !GTK_IS_MENU_ITEM(item))
		item = gtk_widget_get_parent(item);
	GtkWidget *shell = item ? gtk_widget_get_parent(item) : NULL;
	if (!GTK_IS_MENU_BAR(shell) || GTK_MENU_SHELL(shell) == open || gtk_widget_get_toplevel(item) != bar ||
	    !gtk_widget_get_sensitive(item) || !gtk_menu_item_get_submenu(GTK_MENU_ITEM(item)))
		return TRUE;
	Slid *s = g_new0(Slid, 1);
	*s = (Slid){g_object_ref(item), g_object_ref(e->crossing.window), (e->crossing.state & GDK_BUTTON1_MASK) != 0};
	kn.open_idle = g_idle_add_full(G_PRIORITY_DEFAULT, kn_slid_open, s, kn_slid_free);
	gtk_menu_shell_cancel(open);
	return TRUE;
}

/* (globalmenu.h, as a menu is shown) one of the bar's: from now on the pointer is followed. */
static void kn_menu_shown(GtkWidget *menu)
{
	GtkWidget *item = gtk_menu_get_attach_widget(GTK_MENU(menu));
	if (!kn_slide_hook && GTK_IS_MENU_ITEM(item) && gtk_widget_get_toplevel(item) == bar && GTK_IS_MENU_BAR(gtk_widget_get_parent(item)))
		kn_slide_hook = g_signal_add_emission_hook(g_signal_lookup("enter-notify-event", GTK_TYPE_WIDGET), 0, kn_slid, NULL, NULL);
}

static void menu_bar_keys(void)
{
	if (kn.mode == KN_BAR) {
		kn_end();
		return;
	}
	kn_watch_bars(bar, NULL);
	kn_bar_from(kn_beside(NULL, 0));
}

/* ---- The Dock ---- */

static void kn_dock_choose(int i)
{
	int n = (int)items->len;
	if (!n)
		return;
	kn_dock_item = kn.dock = (i % n + n) % n;
	show_tag(kn.dock);
	redraw_dock();
}

static void dock_keys(void)
{
	gboolean was = kn.mode == KN_DOCK;
	kn_end();
	if (was || !items->len)
		return;
	dockhide_show();
	kn_begin(KN_DOCK, dock);
	kn_dock_choose(MIN(kn.dock, (int)items->len - 1));
}

static void kn_dock_letter(guint32 c)
{
	c = g_unichar_tolower(c);
	for (guint k = 1; c && k <= items->len; k++) {
		int i = (kn.dock + k) % items->len;
		const char *name = ((Item *)items->pdata[i])->name;
		if (name && g_unichar_tolower(g_utf8_get_char(name)) == c) {
			kn_dock_choose(i);
			return;
		}
	}
}

/* ---- Keys, while one of them is in use ---- */

static gboolean kn_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)w; (void)u;
	gboolean in_bar = kn.mode == KN_BAR;
	if (!kn.mode)
		return FALSE;
	kn_awake();
	guint key = e->keyval;
	if (!in_bar && dock_side != SIDE_BOTTOM)        /* (a column: up and down go along it) */
		key = key == GDK_KEY_Up ? GDK_KEY_Left : key == GDK_KEY_Down ? GDK_KEY_Right :
		      key == GDK_KEY_Left ? GDK_KEY_Up : key == GDK_KEY_Right ? GDK_KEY_Down : key;
	switch (key) {
	case GDK_KEY_Escape:
		kn_end();
		break;
	case GDK_KEY_Left: case GDK_KEY_ISO_Left_Tab:
		in_bar ? kn_choose(kn_beside(kn.item, -1)) : kn_dock_choose(kn.dock - 1);
		break;
	case GDK_KEY_Right: case GDK_KEY_Tab:
		in_bar ? kn_choose(kn_beside(kn.item, 1)) : kn_dock_choose(kn.dock + 1);
		break;
	case GDK_KEY_Home:
		in_bar ? kn_choose(kn_beside(NULL, 0)) : kn_dock_choose(0);
		break;
	case GDK_KEY_End:
		in_bar ? kn_choose(kn_beside(kn_beside(NULL, 0), -1)) : kn_dock_choose(-1);
		break;
	case GDK_KEY_Return: case GDK_KEY_KP_Enter: case GDK_KEY_space:
		if (in_bar) {
			kn_open();
		} else {
			Item *it = kn.dock < (int)items->len ? items->pdata[kn.dock] : NULL;
			kn_end();
			if (it)
				click_item(it);
		}
		break;
	case GDK_KEY_Up: case GDK_KEY_Down: case GDK_KEY_Menu:
		if (in_bar) {
			kn_open();
		} else {
			Item *it = kn.dock < (int)items->len ? items->pdata[kn.dock] : NULL;
			GdkEventButton b = {.type = GDK_BUTTON_PRESS, .button = 0, .time = e->time};
			kn_end();
			if (it)
				item_menu(it, &b);
		}
		break;
	default:
		if (!in_bar && !(e->state & (GDK_CONTROL_MASK | GDK_MOD1_MASK | GDK_MOD4_MASK)))
			kn_dock_letter(gdk_keyval_to_unicode(e->keyval));
	}
	return TRUE;
}

/* A click on the bar or the Dock does what it does; one elsewhere, which only the grab sent here, nothing. */
static gboolean kn_click(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (!kn.mode)
		return FALSE;
	int x = 0, y = 0;
	gdk_window_get_origin(gtk_widget_get_window(w), &x, &y);
	kn_end();
	return e->x_root < x || e->y_root < y || e->x_root >= x + gtk_widget_get_allocated_width(w) ||
	       e->y_root >= y + gtk_widget_get_allocated_height(w);
}

/* The root window's word (on_root, g4-shell.c): another window in front, or the screen being locked. */
static void kn_root_says(Atom what)
{
	if (kn.mode && (what == atom("_G4_LOCK_STATE") || (what == atom("_NET_ACTIVE_WINDOW") && active_window() != kn.front)))
		kn_end();
}

static void keynav_start(void)
{
	GtkWidget *both[] = {bar, dock};
	for (int i = 0; i < 2; i++) {
		gtk_widget_add_events(both[i], GDK_KEY_PRESS_MASK);
		g_signal_connect(both[i], "key-press-event", G_CALLBACK(kn_key), NULL);
		g_signal_connect(both[i], "button-press-event", G_CALLBACK(kn_click), NULL);
	}
}
