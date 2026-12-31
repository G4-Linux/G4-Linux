/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The bookmarks bar: a row under the toolbar with a button for each bookmark, as many as there's room for, and "»" with the
 * others. Off until it's chosen in the menu ("Show bookmarks bar"; [bookmarks] bar=true in settings.ini), and while it's off
 * there is no widget of it. A bookmark opens in the tab in front, or in a new one with a middle click or with Ctrl or Command;
 * a right click has a menu to rename or remove it. */
#define BAR_MARKS 30         /* so many buttons at most: more than fit any screen here */

static gboolean bar_make_more(gpointer row);

static void on_bar_mark(GtkButton *button, Browser *b) { open_mark(b, g_object_get_data(G_OBJECT(button), "uri")); }

static gboolean on_bar_middle(GtkWidget *button, GdkEventButton *ev, Browser *b)
{
	if (ev->button != 2 || ev->x < 0 || ev->y < 0 || ev->x >= gtk_widget_get_allocated_width(button) || ev->y >= gtk_widget_get_allocated_height(button))
		return FALSE;
	open_mark(b, g_object_get_data(G_OBJECT(button), "uri"));
	return TRUE;
}

static gboolean on_bar_press(GtkWidget *button, GdkEventButton *ev, Browser *b)
{
	if (ev->button != 3)
		return FALSE;
	mark_menu(b, g_object_get_data(G_OBJECT(button), "uri"), (GdkEvent *)ev);
	return TRUE;
}

static gboolean on_bar_menu(GtkWidget *button, Browser *b) { mark_menu(b, g_object_get_data(G_OBJECT(button), "uri"), NULL); return TRUE; }

/* Those that aren't whole aren't shown: they're the first in "»". (Its place is kept when all fit, or it would push the last one out.) */
static void on_bar_width(GtkWidget *space, GdkRectangle *a, Browser *b)
{
	(void)space;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(b->bar_row));
	int x = 0;
	guint n = 0, fit = 0;
	for (GList *l = kids; l; l = l->next, n++) {
		int width;
		gtk_widget_get_preferred_width(l->data, NULL, &width);
		gboolean fits = fit == n && x + width <= a->width;
		x += width;
		fit += fits;
		if (g_object_get_data(G_OBJECT(l->data), "uri"))
			gtk_widget_set_child_visible(l->data, fits);
	}
	g_list_free(kids);
	b->bar_fit = marks->len ? fit : 0;
	gboolean more = b->bar_fit < marks->len;
	gtk_widget_set_opacity(b->bar_more, more ? 1 : 0);
	gtk_widget_set_sensitive(b->bar_more, more);
	/* (There's room for one that isn't made yet: not while the row is being laid out, but before it's drawn again.) */
	if (more && fit == n && n < BAR_MARKS)
		g_idle_add_full(G_PRIORITY_HIGH_IDLE, bar_make_more, g_object_ref(b->bar_row), g_object_unref);
}

static void on_bar_more(GtkButton *button, Browser *b)
{
	GtkWidget *menu = g_object_get_data(G_OBJECT(button), "menu");
	if (menu)
		gtk_widget_destroy(menu);
	menu = gtk_menu_new();
	gtk_menu_attach_to_widget(GTK_MENU(menu), GTK_WIDGET(button), NULL);      /* (and goes with it) */
	g_object_set_data(G_OBJECT(button), "menu", menu);
	add_marks(menu, 0, MIN(b->bar_fit, marks->len), MENU_MARKS, b);
	gtk_menu_popup_at_widget(GTK_MENU(menu), GTK_WIDGET(button), GDK_GRAVITY_SOUTH_EAST, GDK_GRAVITY_NORTH_EAST, NULL);
}

static GtkWidget *bar_button(Browser *b, const char *line)
{
	const char *tab = strchr(line, '\t');
	g_autofree char *uri = g_strndup(line, tab - line), *title = g_utf8_make_valid(tab + 1, -1), *tip = g_strdup_printf("%s\n%s", title, uri);
	GtkWidget *it = gtk_button_new_with_label(title), *label = gtk_bin_get_child(GTK_BIN(it));
	gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars(GTK_LABEL(label), 18);
	gtk_button_set_relief(GTK_BUTTON(it), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(it, FALSE);
	gtk_widget_set_tooltip_text(it, tip);
	g_object_set_data_full(G_OBJECT(it), "uri", g_steal_pointer(&uri), g_free);
	icon_beside(it, g_object_get_data(G_OBJECT(it), "uri"), FALSE);
	g_signal_connect(it, "clicked", G_CALLBACK(on_bar_mark), b);
	g_signal_connect(it, "button-press-event", G_CALLBACK(on_bar_press), b);
	g_signal_connect(it, "popup-menu", G_CALLBACK(on_bar_menu), b);
	g_signal_connect(it, "button-release-event", G_CALLBACK(on_bar_middle), b);
	return it;
}

/* Buttons for the bookmarks that have none yet, until the row is wider than there's room for: one costs a G4 some 2 ms,
 * and most of 30 wouldn't be seen. */
static void bar_make_enough(Browser *b)
{
	GtkWidget *space = gtk_widget_get_ancestor(b->bar_row, GTK_TYPE_SCROLLED_WINDOW);
	int room = gtk_widget_get_allocated_width(space), x = 0;
	if (room <= 1)          /* (not laid out yet: as wide as the window is, or is going to be) */
		gtk_window_get_size(GTK_WINDOW(b->window), &room, NULL);
	GList *kids = gtk_container_get_children(GTK_CONTAINER(b->bar_row));
	guint n = 0;
	for (GList *l = kids; l; l = l->next, n++) {
		int width;
		gtk_widget_get_preferred_width(l->data, NULL, &width);
		x += width;
	}
	g_list_free(kids);
	for (; n < MIN(marks->len, BAR_MARKS) && x <= room; n++) {
		GtkWidget *it = bar_button(b, marks->pdata[n]);
		gtk_box_pack_start(GTK_BOX(b->bar_row), it, FALSE, FALSE, 0);
		gtk_widget_show_all(it);
		int width;
		gtk_widget_get_preferred_width(it, NULL, &width);
		x += width;
	}
}

/* The window has become wider, or a button narrower. (The bar may have gone in the meantime, or been filled anew.) */
static gboolean bar_make_more(gpointer row)
{
	Browser *b = g_object_get_data(G_OBJECT(gtk_widget_get_toplevel(row)), "browser");
	if (b && b->bar_row == row && marks->len)
		bar_make_enough(b);
	return G_SOURCE_REMOVE;
}

static void bar_fill(Browser *b)
{
	GList *kids = gtk_container_get_children(GTK_CONTAINER(b->bar_row));
	g_list_free_full(kids, (GDestroyNotify)gtk_widget_destroy);
	if (!marks->len) {
		GtkWidget *none = gtk_label_new("The pages you bookmark are shown here.");
		gtk_widget_set_margin_start(none, 8);
		gtk_widget_set_opacity(none, .6);
		gtk_box_pack_start(GTK_BOX(b->bar_row), none, FALSE, FALSE, 0);
		gtk_widget_show(none);
		return;
	}
	bar_make_enough(b);
}

static gboolean on_bar_scroll(GtkWidget *w, GdkEvent *ev, gpointer unused) { (void)w; (void)ev; (void)unused; return TRUE; }

static void on_bar_gone(GtkWidget *w, Browser *b) { (void)w; b->bar = b->bar_row = b->bar_more = NULL; }

static void bar_make(Browser *b)
{
	if (b->bar)
		return;
	b->bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(b->bar), "marks-bar");
	b->bar_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	b->bar_more = gtk_button_new_with_label("»");
	gtk_button_set_relief(GTK_BUTTON(b->bar_more), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(b->bar_more, FALSE);
	gtk_widget_set_tooltip_text(b->bar_more, "More bookmarks");
	/* (The row is as wide as it is; the window is not to be, so it's in a view that never scrolls.) */
	GtkWidget *view = gtk_viewport_new(NULL, NULL), *space = gtk_scrolled_window_new(NULL, NULL);
	gtk_viewport_set_shadow_type(GTK_VIEWPORT(view), GTK_SHADOW_NONE);
	gtk_scrollable_set_hscroll_policy(GTK_SCROLLABLE(view), GTK_SCROLL_NATURAL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(space), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
	gtk_container_add(GTK_CONTAINER(view), b->bar_row);
	gtk_container_add(GTK_CONTAINER(space), view);
	gtk_box_pack_start(GTK_BOX(b->bar), space, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(b->bar), b->bar_more, FALSE, FALSE, 0);
	g_signal_connect(space, "size-allocate", G_CALLBACK(on_bar_width), b);
	g_signal_connect(space, "scroll-event", G_CALLBACK(on_bar_scroll), NULL);
	g_signal_connect(b->bar_more, "clicked", G_CALLBACK(on_bar_more), b);
	g_signal_connect(b->bar, "destroy", G_CALLBACK(on_bar_gone), b);
	GtkWidget *all = gtk_bin_get_child(GTK_BIN(b->window));
	gtk_box_pack_start(GTK_BOX(all), b->bar, FALSE, FALSE, 0);
	gtk_box_reorder_child(GTK_BOX(all), b->bar, 1);        /* (below the toolbar) */
	bar_fill(b);           /* (in its place in the window, whose style says how wide a button is) */
	gtk_widget_show_all(b->bar);
	if (b->bare)
		bar_goes(b->bar);
}

/* In every window: as it's chosen, and with the bookmarks as they are now. */
static void bars_again(void)
{
	GApplication *app = g_application_get_default();
	for (GList *l = app ? gtk_application_get_windows(GTK_APPLICATION(app)) : NULL; l; l = l->next) {
		Browser *b = g_object_get_data(G_OBJECT(l->data), "browser");
		if (!b)
			continue;
		if (b->bar && bar_on)
			bar_fill(b);
		else if (b->bar)
			gtk_widget_destroy(b->bar);
		else if (bar_on)
			bar_make(b);
	}
}

static void on_bar_wanted(GtkCheckMenuItem *item, Browser *b)
{
	(void)b;
	gboolean on = gtk_check_menu_item_get_active(item);
	if (on == bar_on)       /* (the menu shows what another window's chose) */
		return;
	bar_on = on;
	setting("bookmarks", "bar", on);
	bars_again();
}

static gboolean bar_wanted(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path();
	return g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL) && g_key_file_get_boolean(k, "bookmarks", "bar", NULL);
}
