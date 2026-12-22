/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Accessibility: larger text and pointer, more contrast, less motion, every control from the
 * keyboard, and keys for people who can't hold several at once (access.h). Each choice is kept
 * in ~/.config/g4linux/access; g4-settingsd, which watches it, applies it at once. */
#include "settings.h"
#include "access.h"
#include "g4tr.h"

static AccessPrefs prefs;
static GtkWidget *text_combo, *pointer_combo, *contrast_check, *motion_check, *reach_check, *zoom_check, *zoom_scroll_check;
static GtkWidget *sticky_check, *sound_check, *slow_check, *slow_scale, *bounce_check, *bounce_scale, *mouse_check, *mouse_scale;
static gboolean filling;
static guint save_timer;

static void sensitivity(void)
{
	gtk_widget_set_sensitive(zoom_scroll_check, prefs.zoom);
	gtk_widget_set_sensitive(sound_check, prefs.sticky);
	gtk_widget_set_sensitive(slow_scale, prefs.slow);
	gtk_widget_set_sensitive(bounce_scale, prefs.bounce);
	gtk_widget_set_sensitive(mouse_scale, prefs.mouse);
}

static gboolean save_now(gpointer u)
{
	(void)u;
	save_timer = 0;
	if (!access_save(&prefs))
		message(_("Your Accessibility settings couldn't be saved."), "~/.config/g4linux/access couldn't be written.");
	return G_SOURCE_REMOVE;
}

static void on_change(void)
{
	if (filling)
		return;
	int t = gtk_combo_box_get_active(GTK_COMBO_BOX(text_combo)), p = gtk_combo_box_get_active(GTK_COMBO_BOX(pointer_combo));
	if (t >= 0)
		prefs.text_size = access_text_sizes[t];
	if (p >= 0)
		prefs.pointer_size = access_pointer_sizes[p];
	prefs.contrast = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(contrast_check));
	prefs.reduce_motion = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(motion_check));
	prefs.reach_all = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(reach_check));
	prefs.zoom = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(zoom_check));
	prefs.zoom_scroll = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(zoom_scroll_check));
	prefs.sticky = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sticky_check));
	prefs.sticky_sound = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(sound_check));
	prefs.slow = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(slow_check));
	prefs.slow_delay = (int)gtk_range_get_value(GTK_RANGE(slow_scale));
	prefs.bounce = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(bounce_check));
	prefs.bounce_delay = (int)gtk_range_get_value(GTK_RANGE(bounce_scale));
	prefs.mouse = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(mouse_check));
	prefs.mouse_speed = (int)gtk_range_get_value(GTK_RANGE(mouse_scale));
	sensitivity();
	/* (a slider being dragged: once it rests) */
	if (save_timer)
		g_source_remove(save_timer);
	save_timer = g_timeout_add(200, save_now, NULL);
}
static void on_switch(GObject *o, GParamSpec *ps, gpointer u) { (void)o; (void)ps; (void)u; on_change(); }
static void on_scale(GtkRange *r, gpointer u) { (void)r; (void)u; on_change(); }
static void on_combo(GtkComboBox *c, gpointer u) { (void)c; (void)u; on_change(); }

static int index_of(const int *list, int n, int v)
{
	for (int i = 0; i < n; i++)
		if (list[i] == v)
			return i;
	return 0;
}

void access_shown(void)
{
	if (save_timer)
		return;                 /* (a change not yet written: what's shown is newer than the file) */
	filling = TRUE;
	access_load(&prefs);
	gtk_combo_box_set_active(GTK_COMBO_BOX(text_combo), index_of(access_text_sizes, n_access_text_sizes, prefs.text_size));
	gtk_combo_box_set_active(GTK_COMBO_BOX(pointer_combo), index_of(access_pointer_sizes, n_access_pointer_sizes, prefs.pointer_size));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(contrast_check), prefs.contrast);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(motion_check), prefs.reduce_motion);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(reach_check), prefs.reach_all);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(zoom_check), prefs.zoom);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(zoom_scroll_check), prefs.zoom_scroll);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sticky_check), prefs.sticky);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(sound_check), prefs.sticky_sound);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(slow_check), prefs.slow);
	gtk_range_set_value(GTK_RANGE(slow_scale), prefs.slow_delay);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(bounce_check), prefs.bounce);
	gtk_range_set_value(GTK_RANGE(bounce_scale), prefs.bounce_delay);
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(mouse_check), prefs.mouse);
	gtk_range_set_value(GTK_RANGE(mouse_scale), prefs.mouse_speed);
	sensitivity();
	filling = FALSE;
}

void access_hidden(void)
{
	if (save_timer) {
		g_source_remove(save_timer);
		save_now(NULL);
	}
}

static GtkWidget *check_row(GtkWidget *g, const char *words)
{
	GtkWidget *c = switch_new(FALSE, G_CALLBACK(on_switch), NULL);
	group_row(g, words, c);
	return c;
}

static void scale_row(GtkWidget *g, const char *label, double min, double max, double step, const char *lo, const char *hi, GtkWidget **scale)
{
	group_row(g, label, slider_new(min, max, step, lo, hi, scale));
	g_signal_connect(*scale, "value-changed", G_CALLBACK(on_scale), NULL);
}

GtkWidget *access_build(void)
{
	static const char *const text_names[] = {N_("Standard"), N_("Slightly larger (115%)"), N_("Larger (130%)"), N_("Large (150%)"),
						 N_("Very large (175%)"), N_("Largest (200%)"), NULL};
	static const char *const pointer_names[] = {N_("Standard"), N_("Larger"), N_("Large"), N_("Very large"), N_("Largest"), NULL};
	GtkWidget *page = page_new();
	filling = TRUE;

	GtkWidget *g = group_new(page, _("Seeing"));
	text_combo = combo_new(text_names, 0, G_CALLBACK(on_combo), NULL);
	group_row(g, _("Text size"), text_combo);
	pointer_combo = combo_new(pointer_names, 0, G_CALLBACK(on_combo), NULL);
	group_row(g, _("Pointer size"), pointer_combo);
	contrast_check = check_row(g, _("Increase contrast"));
	motion_check = check_row(g, _("Reduce motion"));
	zoom_check = check_row(g, _("Zoom"));
	zoom_scroll_check = check_row(g, _("Zoom with Control and scrolling"));
	row_note(page, _("Zoom: Command-Option-= is larger, Command-Option-hyphen smaller, and Command-Option-8 turns it on and off."));
	row_note(page, _("Reduce motion leaves out the Genie, the cube, wobbly windows, and the Dock's and Launchpad's movement."));

	g = group_new(page, _("Keyboard"));
	reach_check = check_row(g, _("Reach every control with Tab"));
	sticky_check = check_row(g, _("Sticky keys: press Shift, Control, Option and Command one at a time"));
	sound_check = check_row(g, _("Play a sound as each is pressed"));
	slow_check = check_row(g, _("Slow keys: a key counts only when it's held"));
	scale_row(g, _("Hold for"), 50, 1000, 50, _("Short"), _("Long"), &slow_scale);
	bounce_check = check_row(g, _("Ignore the same key pressed again quickly"));
	scale_row(g, _("Ignore for"), 50, 1000, 50, _("Short"), _("Long"), &bounce_scale);
	row_note(page, _("Sticky keys: press one twice to keep it down, and once more to let it go."));

	g = group_new(page, _("Pointer"));
	mouse_check = check_row(g, _("Mouse keys: move the pointer with the keypad"));
	scale_row(g, _("Fastest speed"), 5, 100, 5, _("Slow"), _("Fast"), &mouse_scale);
	row_note(page, _("2, 4, 6, 8 and the corners move it, and 5 clicks. On a laptop, press Num Lock first to use the "
		       "keypad within the keyboard."));
	filling = FALSE;
	access_shown();
	return page;
}
