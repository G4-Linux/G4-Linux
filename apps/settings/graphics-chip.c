/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Displays, on a Mac with an ATI Rage 128 only: the graphics chip's own driver, which moves windows and scrolls by itself,
 * instead of the usual one, which leaves that to the processor. A choice, not the usual way, until more Macs have run it. It
 * begins with a restart, and g4-rage128 has the guard: a start whose desktop doesn't come up, or a first one after which
 * nobody says "Keep", is followed by one on the usual driver, by itself. What it notes on the disk is read here.
 *
 *   the switch                      in Displays (graphics_chip_build)
 *   g4-settings --graphics-chip     the question after the first start with it (g4-settingsd asks it) */
#include "settings.h"
#include "g4tr.h"

#include <string.h>

static GtkWidget *box, *chip_switch, *note, *ask_row;
static gboolean filling;

typedef struct { char choice[8], last[64]; int mark, misses; } Chip;

static gboolean chip_read(Chip *c)
{
	memset(c, 0, sizeof *c);
	g_strlcpy(c->choice, "off", sizeof c->choice);
	g_autofree char *fb = sys_path("/sys/class/graphics/fb0/name"), *name = NULL;
	g_autofree char *drv = sys_path("/usr/bin/g4-rage128"), *f = sys_path("/var/lib/g4linux/rage128"), *text = NULL;
	if (!g_file_get_contents(fb, &name, NULL, NULL) || !g_str_has_prefix(name, "ATY Rage128") || !g_file_test(drv, G_FILE_TEST_IS_EXECUTABLE))
		return FALSE;
	if (g_file_get_contents(f, &text, NULL, NULL)) {
		g_auto(GStrv) l = g_strsplit(text, "\n", -1);
		for (char **p = l; *p; p++) {
			if (g_str_has_prefix(*p, "choice="))
				g_strlcpy(c->choice, *p + 7, sizeof c->choice);
			else if (g_str_has_prefix(*p, "last="))
				g_strlcpy(c->last, *p + 5, sizeof c->last);
			else if (g_str_has_prefix(*p, "mark="))
				c->mark = atoi(*p + 5);
			else if (g_str_has_prefix(*p, "misses="))
				c->misses = atoi(*p + 7);
		}
	}
	return TRUE;
}

static gboolean sleeps(void)
{
	g_autofree char *f = sys_path("/proc/device-tree/model"), *model = NULL;
	return g_file_get_contents(f, &model, NULL, NULL) && g_str_has_prefix(model, "PowerBook");
}

/* How it stands, in words. */
static char *words(const Chip *c)
{
	GString *s = g_string_new(NULL);
	gboolean on = strcmp(c->choice, "off");
	if (!on && (g_str_has_prefix(c->last, "no-desktop") || g_str_has_prefix(c->last, "no-x") || g_str_has_prefix(c->last, "x-stopped")))
		g_string_append(s, g_str_has_prefix(c->last, "no-desktop")
			? _("It went back to the usual driver by itself: after the last start with it, nobody used the desktop for a minute.")
			: _("It went back to the usual driver by itself: the desktop stopped working with it."));
	else if (!on && g_str_has_prefix(c->last, "no-answer"))
		g_string_append(s, _("It went back to the usual driver by itself: nobody said that everything was drawn right."));
	else if (!strcmp(c->choice, "try") && !c->mark)
		g_string_append(s, _("It begins when this Mac starts again."));
	else if (on && c->misses)
		g_string_append(s, _("The last start with it didn't get as far as a desktop in use, so this one is on the usual driver. The next one tries it once more."));
	if (s->len)
		g_string_append_c(s, '\n');
	g_string_append(s, _("Windows move and pages scroll up to three times as fast. It's off at first, because few Macs have run it so far."));
	if (sleeps()) {
		g_string_append_c(s, ' ');
		g_string_append(s, _("Sleep hasn't been tried with it yet."));
	}
	return g_string_free(s, FALSE);
}

static void on_answered(gboolean ok, const char *error, gpointer u)
{
	(void)u;
	if (!ok && error)
		message(_("The graphics driver couldn't be changed."), error);
	graphics_chip_shown();
}

static void on_answer(GtkButton *b, gpointer keep)
{
	(void)b;
	const char *args[] = {"graphics-chip-answer", keep ? "keep" : "back", NULL};
	run_helper(args, NULL, on_answered, NULL);
}

static void on_chosen(gboolean ok, const char *error, gpointer on)
{
	on_answered(ok, error, NULL);
	if (!ok)
		return;
	if (confirm(_("Restart now?"),
		    on ? _("The graphics chip's own driver begins with the next start. After a minute the desktop asks whether everything is drawn right.\n\n"
			   "If the screen stays black, hold the power button until the Mac is off, and start it again: it's on the usual driver then.\n\n"
			   "Unsaved work in open apps may be lost: save it first.")
		       : _("The usual driver is back with the next start. Unsaved work in open apps may be lost: save it first."),
		    _("Restart"))) {
		const char *argv[] = {"loginctl", "reboot", NULL};
		spawn(argv);
	}
}

static void on_switch(GObject *o, GParamSpec *ps, gpointer u)
{
	(void)ps; (void)u;
	if (filling)
		return;
	gboolean on = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(o));
	const char *args[] = {"graphics-chip", on ? "on" : "off", NULL};
	run_helper(args, NULL, on_chosen, GINT_TO_POINTER(on));
}

void graphics_chip_shown(void)
{
	Chip c;
	if (!box)
		return;
	gboolean there = chip_read(&c);
	gtk_widget_set_visible(box, there);
	if (!there)
		return;
	filling = TRUE;
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(chip_switch), strcmp(c.choice, "off") != 0);
	g_autofree char *t = words(&c);
	gtk_label_set_text(GTK_LABEL(note), t);
	row_set_visible(ask_row, !strcmp(c.choice, "try") && c.mark == 2);
	filling = FALSE;
}

void graphics_chip_build(GtkWidget *page)
{
	box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(page), box, FALSE, FALSE, 0);
	GtkWidget *g = group_new(box, _("Graphics Chip"));
	chip_switch = switch_new(FALSE, G_CALLBACK(on_switch), NULL);
	group_row(g, _("Let the graphics chip move windows"), chip_switch);
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *back = gtk_button_new_with_label(_("Go Back")), *keep = gtk_button_new_with_label(_("Keep"));
	g_signal_connect(back, "clicked", G_CALLBACK(on_answer), NULL);
	g_signal_connect(keep, "clicked", G_CALLBACK(on_answer), GINT_TO_POINTER(1));
	gtk_box_pack_start(GTK_BOX(b), gtk_label_new(_("Is everything drawn right?")), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), back, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), keep, FALSE, FALSE, 0);
	ask_row = group_row(g, NULL, b);
	note = row_note(box, "");
	/* (shown or hidden by graphics_chip_shown alone: no other Mac has this tab) */
	gtk_widget_show_all(box);
	gtk_widget_set_no_show_all(box, TRUE);
}

/* ---- The question by itself, once the desktop has been used for a minute ---- */

static gboolean ask_ok;
static void on_asked(gboolean ok, const char *error, gpointer u)
{
	(void)u;
	ask_ok = ok;
	if (!ok && error)
		message(_("The graphics driver couldn't be changed."), error);
	gtk_main_quit();
}

int graphics_chip_ask(void)
{
	Chip c;
	if (!chip_read(&c) || strcmp(c.choice, "try") || c.mark != 2)
		return 0;
	GtkWidget *d = gtk_message_dialog_new(NULL, 0, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", _("Is everything drawn right?"));
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s",
		_("This Mac's graphics chip moves the windows now. Move one, scroll in a long page, and look at some text and pictures.\n\n"
		  "Keep: it stays this way. Go Back, or no answer: the usual driver is back with the next start."));
	gtk_window_set_title(GTK_WINDOW(d), _("Graphics Chip"));
	gtk_window_set_position(GTK_WINDOW(d), GTK_WIN_POS_CENTER);
	GtkWidget *b[] = {gtk_dialog_add_button(GTK_DIALOG(d), _("Go Back"), GTK_RESPONSE_CANCEL),
			  gtk_dialog_add_button(GTK_DIALOG(d), _("Keep"), GTK_RESPONSE_OK)};
	/* (it doesn't take the keyboard, and has no button that Return presses, though GTK would make the first one that:
	 * what somebody is just typing mustn't answer it) */
	for (int i = 0; i < 2; i++) {
		gtk_widget_set_can_default(b[i], FALSE);
		gtk_widget_set_receives_default(b[i], FALSE);
		gtk_widget_set_focus_on_click(b[i], FALSE);
	}
	gtk_window_set_focus_on_map(GTK_WINDOW(d), FALSE);
	gtk_window_set_keep_above(GTK_WINDOW(d), TRUE);       /* (without the keyboard it would open behind the window in use) */
	int r = gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
	if (r != GTK_RESPONSE_OK && r != GTK_RESPONSE_CANCEL)
		return 0;      /* closed: Displays still has the question */
	const char *args[] = {"graphics-chip-answer", r == GTK_RESPONSE_OK ? "keep" : "back", NULL};
	run_helper(args, NULL, on_asked, NULL);
	gtk_main();
	return ask_ok ? 0 : 1;
}
