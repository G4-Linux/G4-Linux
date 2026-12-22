/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Backups: this Mac's files, kept on another disk, day by day.
 *
 *   g4-backups                    the window
 *   g4-backups --versions PATH    the earlier versions of a file or folder in the home folder (Files)
 *   g4-backups --offer            a disk has been plugged in and none is in use: ask, once (the menu bar)
 *
 * The left has the overview and each backup by its date; the right, how things are, or what was in the home
 * folder that day. g4-backup does everything that touches the backup disk. */
#include "app.h"
#include "g4menu.h"
#include "g4glass.h"
#include "g4frame.h"

#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAME_ROW 38
GtkApplication *app;
GtkWindow *win;
GHashTable *status;

static GtkWidget *side, *dates, *pages, *title_label, *b_restore_all, *b_run, *foot, *foot_bar;
static GtkWidget *art, *head, *under, *bar, *notes, *o_action, *o_other, *disk_box, *disk_name, *disk_info, *disk_bar, *every, *settings_too,
	*left_out, *options;
static Browse *browse;
static char *unlinked;            /* older backups that may be theirs: "LOGIN:NUMBER" (browse_unlinked) */
static gboolean filling, asking, shown_working, session_failed;
static gboolean ready;             /* the disk is open, and its backups are listed */
static char *versions;            /* the file whose earlier versions are shown (in the home folder), or NULL */
static guint tick_id, foot_id;
static GFileMonitor *watch_state, *watch_run;
static int first_page;            /* open on the newest backup once the dates are read */

static const char CSS[] =
	"window.g4-backups { background-color: @g4_window; color: @g4_text; }"
	".bk-title { font-weight: 600; font-size: 10.5pt; }"
	".bk-top { background-color: @g4_toolbar; border-bottom: 1px solid @g4_toolbar_line; padding: 0 10px 0 14px; }"
	".g4-backups label.bk-head { font-size: 16.5pt; font-weight: 600; }"
	".g4-backups label.bk-dim, .g4-backups label.bk-under { color: @g4_text_secondary; }"
	".g4-backups label.bk-small { color: @g4_text_secondary; font-size: 8.25pt; }"
	".bk-page { padding: 24px 32px 24px; }"
	".bk-card { background-color: @g4_content; border: 1px solid @g4_separator; border-radius: 8px; padding: 14px 16px; }"
	".g4-backups label.bk-strong { font-weight: 600; }"
	".bk-note { background-color: @g4_warning_bg; border-radius: 6px; padding: 9px 12px; }"
	".bk-note.bad { background-color: @g4_error_bg; }"
	".bk-path { padding: 5px 10px; border-bottom: 1px solid @g4_separator; background-color: @g4_header; }"
	".bk-path button { padding: 0 4px; min-height: 20px; }"
	".g4-backups label.bk-where { font-weight: 500; }"
	".bk-preview { padding: 16px 12px; border-left: 1px solid @g4_separator; background-color: @g4_window; }"
	".g4-backups label.bk-name { font-weight: 600; }"
	".bk-words, .bk-words text { font-size: 8.25pt; background-color: @g4_content; color: @g4_text; }"
	".bk-foot { padding: 6px 14px; border-top: 1px solid @g4_separator; background-color: @g4_window; }"
	".bk-dates row label.bk-sub { font-size: 8.25pt; color: @g4_text_secondary; }"
	".bk-dates row.bk-date { min-height: 26px; }"
	".bk-disks row:selected label { color: #ffffff; }"
	"dialog.g4-backups .dialog-action-area { margin: 0 14px 14px; }";

/* ---- small things ---- */

void add_class(GtkWidget *w, const char *cls) { gtk_style_context_add_class(gtk_widget_get_style_context(w), cls); }

GtkWidget *label(const char *text, const char *cls, gboolean wrap)
{
	GtkWidget *l = gtk_label_new(text);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	if (cls)
		add_class(l, cls);
	if (wrap) {
		gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
		gtk_label_set_max_width_chars(GTK_LABEL(l), 58);
	}
	return l;
}

static GtkWidget *message(const char *what, const char *why, GtkMessageType kind, GtkButtonsType b)
{
	GtkWidget *m = gtk_message_dialog_new(win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, kind, b, "%s", what);
	if (why && *why)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", why);
	gtk_window_set_title(GTK_WINDOW(m), _("Backups"));
	return m;
}

void tell(const char *what, const char *why)
{
	GtkWidget *m = message(what, why, GTK_MESSAGE_INFO, GTK_BUTTONS_OK);
	gtk_dialog_run(GTK_DIALOG(m));
	gtk_widget_destroy(m);
}

int ask(const char *what, const char *why, const char *const *answers, gboolean destructive)
{
	return ask_or(_("_Cancel"), what, why, answers, destructive);
}

static GtkWidget *asked;                /* the question that's being asked */
int ask_or(const char *no, const char *what, const char *why, const char *const *answers, gboolean destructive)
{
	GtkWidget *m = message(what, why, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE), *b = NULL;
	gtk_dialog_add_button(GTK_DIALOG(m), no, GTK_RESPONSE_CANCEL);
	int n = 0;
	for (; answers[n]; n++)
		b = gtk_dialog_add_button(GTK_DIALOG(m), _(answers[n]), n + 1);
	add_class(b, destructive ? "destructive-action" : "suggested-action");
	gtk_dialog_set_default_response(GTK_DIALOG(m), destructive ? GTK_RESPONSE_CANCEL : n);
	GtkWidget *outer = asked;
	asked = m;
	int r = gtk_dialog_run(GTK_DIALOG(m));
	asked = outer;
	gtk_widget_destroy(m);
	return r > 0 ? r : GTK_RESPONSE_CANCEL;
}

void ask_withdraw(void)
{
	if (!asked)
		return;
	gtk_dialog_response(GTK_DIALOG(asked), GTK_RESPONSE_CANCEL);
	gtk_widget_hide(asked);         /* (another one may be on its way, over this) */
}

static int days_ago(GDateTime *d)
{
	g_autoptr(GDateTime) n = g_date_time_new_now_local();
	GDate a, b;
	g_date_clear(&a, 1);
	g_date_clear(&b, 1);
	g_date_set_dmy(&a, (GDateDay)g_date_time_get_day_of_month(d), (GDateMonth)g_date_time_get_month(d), (GDateYear)g_date_time_get_year(d));
	g_date_set_dmy(&b, (GDateDay)g_date_time_get_day_of_month(n), (GDateMonth)g_date_time_get_month(n), (GDateYear)g_date_time_get_year(n));
	return g_date_days_between(&a, &b);
}

static char *day_words(gint64 t)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(t);
	if (!d || g_date_time_get_year(d) < 1 || g_date_time_get_year(d) > 9998)
		return g_strdup(_("Date not known"));
	int days = days_ago(d);
	g_autoptr(GDateTime) now = g_date_time_new_now_local();
	return days == 0 ? g_strdup(_("Today")) : days == 1 ? g_strdup(_("Yesterday"))
	       : days > 1 && days < 7 ? g_date_time_format(d, "%A") : g4_date(d, g_date_time_get_year(d) == g_date_time_get_year(now) ? G4_DAY : G4_DAY_YEAR);
}

char *when_words(gint64 t)
{
	g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(t);
	g_autofree char *day = day_words(t), *time = d ? g4_date(d, G4_TIME) : NULL;
	return time ? g_strdup_printf(_("%s at %s"), day, time) : g_strdup(day);
}

static gboolean foot_clear(gpointer u)
{
	(void)u;
	foot_id = 0;
	gtk_widget_hide(foot_bar);
	return G_SOURCE_REMOVE;
}

/* A line at the window's foot: what's being done, or was; gone after a while */
void say_status(const char *text)
{
	if (foot_id)
		g_source_remove(foot_id);
	foot_id = 0;
	gtk_label_set_text(GTK_LABEL(foot), text ? text : "");
	gtk_widget_set_visible(foot_bar, text != NULL);
	if (text && !g_str_has_suffix(text, "…") && !g_str_has_suffix(text, "%"))
		foot_id = g_timeout_add_seconds(12, foot_clear, NULL);
}

/* What g4-backup says when something's wrong, in English (its log and a terminal have it so too): put into the
 * language in use here, where it's shown (%s: a number, or a word of the system's). Anything else it says is shown as it came. */
static const char *const engine_says[] = {
	N_("A backup is already under way."),
	N_("A backup is under way. Stop it first."),
	N_("A backup is under way."),
	N_("Another disk is mounted in %s. Eject it first. Nothing was changed."),
	N_("Can't write to the backup disk: %s"),
	N_("Can't write to this disk: %s"),
	N_("Files are being restored from that backup. Delete it when that's done."),
	N_("No backup disk has been chosen yet."),
	N_("Its format can't keep backups. It would have to be erased first, which deletes everything on it."),
	N_("No backup is under way."),
	N_("Only an administrator can restore someone else's files."),
	N_("That isn't in this backup."),
	N_("The backup couldn't be finished: %s"),
	N_("The backup disk can't be opened (%s). Try First Aid in Disk Utility."),
	N_("The backup disk can't be read: %s"),
	N_("The backup disk can't hold so many files: it needs places for %s more than it can make room for."),
	N_("The backup disk is full, and files are being restored from the oldest backup, so it can't be deleted yet."),
	N_("The backup disk is locked: it can be read but not written to."),
	N_("The backup disk is too small: it needs %s MB more than it can make room for."),
	N_("The backup disk isn't connected any more."),
	N_("The backup disk isn't connected."),
	N_("The backup disk isn't keeping what's written to it correctly. Use another disk."),
	N_("The backup disk was unplugged, or stopped working, before the backup finished. The next one goes on from there."),
	N_("The backup is waiting for the power adapter."),
	N_("The backup was stopped. The next one goes on from there."),
	N_("The disk with %s on it isn't mounted, so nothing was restored."),
	N_("The new backup's folder was replaced while it was being made, so it doesn't count."),
	N_("There are no home folders to back up."),
	N_("There's a home folder on this disk. A backup has to be on another one."),
	N_("There isn't enough room on the backup disk."),
	N_("There isn't enough room on this Mac's disk."),
	N_("There's no backup with that name."),
	N_("This disk is locked: it can be read but not written to."),
	N_("This is the disk your Mac runs from. A backup has to be on another one."),
	N_("This isn't the disk that was chosen for backups, though it says it is. If it's yours, choose it again in Backups."),
	N_("This Mac's backups aren't on the backup disk any more. Choose the disk again to start new ones."),
	N_("This Mac's folder on the backup disk isn't as g4-backup made it, so it was left alone. Choose the disk again."),
	N_("Two disks here are copies of each other (the same UUID). Unplug one of them."),
};
const char *reason(const char *err)
{
	const char *w = strstr(err, "g4-backup: ");
	w = w ? w + 11 : err;
	size_t n = strcspn(w, "\n");
	for (guint i = 0; i < G_N_ELEMENTS(engine_says); i++) {
		const char *say = engine_says[i], *gap = strstr(say, "%s");
		size_t a = gap ? (size_t)(gap - say) : strlen(say), b = gap ? strlen(gap + 2) : 0;
		if ((gap ? n <= a + b : n != a) || strncmp(w, say, a) || strncmp(w + n - b, gap ? gap + 2 : "", b))
			continue;
		if (!gap)
			return _(say);
		static char *filled;
		g_autofree char *what = g_strndup(w + a, n - a - b);
		g_free(filled);
		char **parts = g_strsplit(_(say), "%s", 2);
		filled = g_strconcat(parts[0], what, parts[0] ? parts[1] : NULL, NULL);
		g_strfreev(parts);
		return filled;
	}
	return w;
}

/* Why something couldn't be put back; without room for it, how much it needs and how much there is (OUT) */
char *restore_reason(int st, const char *out, const char *err)
{
	const char *need = strstr(out, "need "), *room = strstr(out, "\nfree ");
	if (st != 8 || !need || !room)
		return g_strdup(reason(err));
	g_autofree char *a = g_format_size(g_ascii_strtoull(need + 5, NULL, 10)), *b = g_format_size(g_ascii_strtoull(room + 6, NULL, 10));
	return g_strdup_printf(_("There isn’t enough room on this Mac’s disk: it needs %s, and %s is free."), a, b);
}

/* pkexec's own: 126, the password wasn't given; 127, it couldn't ask */
static gboolean refused(int st) { return st == 126 || st == 127; }

/* ---- the picture: a disk, and how things are ---- */

static int art_mood;     /* 0 none yet, 1 good, 2 working, 3 needs something */

static gboolean on_art(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)w;
	double s = 88;
	int mood = u ? 0 : art_mood;                  /* (in the list of disks: small, and just the disk) */
	if (u)
		cairo_scale(cr, 32 / s, 32 / s);
	cairo_pattern_t *p = cairo_pattern_create_linear(0, 14, 0, 74);
	cairo_pattern_add_color_stop_rgb(p, 0, .86, .87, .89);
	cairo_pattern_add_color_stop_rgb(p, 1, .62, .64, .68);
	double x = 6, y = 16, wd = 72, h = 56, r = 9;
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + wd - r, y + r, r, -G_PI / 2, 0);
	cairo_arc(cr, x + wd - r, y + h - r, r, 0, G_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
	cairo_set_source(cr, p);
	cairo_fill_preserve(cr);
	cairo_pattern_destroy(p);
	cairo_set_source_rgba(cr, 0, 0, 0, .28);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	cairo_set_source_rgba(cr, 0, 0, 0, .16);     /* the seam, and a lamp */
	cairo_rectangle(cr, x + 1, y + h - 17, wd - 2, 1);
	cairo_fill(cr);
	cairo_set_source_rgb(cr, .25, .78, .36);
	cairo_arc(cr, x + 12, y + h - 8.5, 2.4, 0, 2 * G_PI);
	cairo_fill(cr);
	if (!mood)
		return TRUE;
	static const double colour[4][3] = {{0, 0, 0}, {.20, .70, .33}, {.0, .48, 1}, {.95, .60, .07}};
	const double *c = colour[mood];
	cairo_arc(cr, s - 20, s - 22, 17, 0, 2 * G_PI);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_fill(cr);
	cairo_arc(cr, s - 20, s - 22, 15, 0, 2 * G_PI);
	cairo_set_source_rgb(cr, c[0], c[1], c[2]);
	cairo_fill(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_set_line_width(cr, 3.2);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	double cx = s - 20, cy = s - 22;
	if (mood == 1) {
		cairo_move_to(cr, cx - 6.5, cy + .5);
		cairo_line_to(cr, cx - 2, cy + 5);
		cairo_line_to(cr, cx + 6.5, cy - 5);
	} else if (mood == 2) {                   /* an arrow down, onto the disk */
		cairo_move_to(cr, cx, cy - 7);
		cairo_line_to(cr, cx, cy + 6);
		cairo_move_to(cr, cx - 5, cy + 1);
		cairo_line_to(cr, cx, cy + 6);
		cairo_line_to(cr, cx + 5, cy + 1);
	} else {
		cairo_move_to(cr, cx, cy - 7);
		cairo_line_to(cr, cx, cy + 1);
		cairo_move_to(cr, cx, cy + 6.5);
		cairo_line_to(cr, cx, cy + 6.6);
	}
	cairo_stroke(cr);
	return TRUE;
}

/* ---- the overview ---- */

static void refresh(void);
static void choose_disk(void);

static void note_action(GtkButton *b, gpointer u);

static void note(const char *text, gboolean bad, const char *button, const char *action)
{
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *l = label(text, NULL, TRUE);
	add_class(b, "bk-note");
	if (bad)
		add_class(b, "bad");
	gtk_box_pack_start(GTK_BOX(b), l, TRUE, TRUE, 0);
	if (button) {
		GtkWidget *k = gtk_button_new_with_label(button);
		gtk_widget_set_valign(k, GTK_ALIGN_CENTER);
		g_signal_connect(k, "clicked", G_CALLBACK(note_action), (gpointer)action);
		gtk_box_pack_end(GTK_BOX(b), k, FALSE, FALSE, 0);
	}
	gtk_box_pack_start(GTK_BOX(notes), b, FALSE, FALSE, 0);
}

static gboolean is(const char *k, const char *v) { return !strcmp(key(status, k), v); }

static gboolean working(void) { return *key(status, "now-state") != 0; }

static void leave_out_show(void)
{
	g_autofree char *f = g_build_filename(g_get_user_config_dir(), "g4linux", "backup-leave-out", NULL), *t = NULL;
	g_file_get_contents(f, &t, NULL, NULL);
	g_auto(GStrv) l = g_strsplit(t ? t : "", "\n", -1);
	GString *s = g_string_new(NULL);
	for (int i = 0; l[i]; i++)
		if (*l[i]) {
			name_unescape(l[i]);
			g_autofree char *n = g_filename_display_name(l[i]);
			g_string_append_printf(s, "%s%s", s->len ? ", " : "", n);
		}
	gtk_label_set_text(GTK_LABEL(left_out), s->len ? s->str : _("Only caches and the Trash"));
	g_string_free(s, TRUE);
}

static void overview_show(void)
{
	gboolean have = key_num(status, "configured"), here = key_num(status, "connected"), busy = working();
	gint64 last = key_num(status, "last"), now = g_get_real_time() / G_USEC_PER_SEC;
	const char *st = key(status, "now-state");
	g_autofree char *h = NULL, *s = NULL;
	int days = last && now > last ? (int)((now - last) / 86400) : 0, late = is("every", "weekly") ? 14 : is("every", "manual") ? 1 << 30 : 4;
	gboolean stuck = is("result", "full") || is("result", "bad-disk") || is("result", "failed");
	gboolean part = last && !stuck && *key(status, "homes-missing");
	/* (a Mac with a flat clock battery starts in 1970: that isn't when it was) */
	gboolean when = last >= CLOCK_WRONG || days < late;
	art_mood = busy ? 2 : !have ? 0 : !last || days >= late || stuck || part ? 3 : 1;
	if (!have) {
		h = g_strdup(_("This Mac isn’t backed up"));
		s = g_strdup(_("Connect a USB or FireWire disk, choose it here once, and this Mac is backed up from then on. You can go back to "
			     "any day’s version of a file, or bring everything back if this Mac’s own disk fails."));
	} else if (busy) {
		gint64 n = key_num(status, "now-files");
		double f = g_ascii_strtod(key(status, "now-fraction"), NULL);
		g_autofree char *b = g_format_size((guint64)key_num(status, "now-bytes")), *c = g4_count(n);
		h = g_strdup(!strcmp(st, "paused") ? _("Waiting for the power adapter") : !strcmp(st, "verifying") ? _("Checking the backup…") : _("Backing up…"));
		s = !strcmp(st, "copying") ? g_strdup_printf(P_("%s file, %s copied so far.", "%s files, %s copied so far.", n), c, b)
		    : !strcmp(st, "checking") ? g_strdup(_("Reading back what was copied, to be sure of it."))
		    : !strcmp(st, "making-room") ? g_strdup(_("Making room by deleting the oldest backup."))
		    : !strcmp(st, "paused") ? g_strdup(_("The backup goes on when it’s plugged in."))
		    : !strcmp(st, "verifying") ? g_strdup(_("Reading every file in the backup.")) : g_strdup(_("Nearly finished."));
		gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), CLAMP(f, 0, 1));
	} else {
		g_autofree char *w = last ? when_words(last) : NULL;
		h = !last ? g_strdup(_("Ready for the first backup")) : !when ? g_strdup(_("Time for a new backup")) : days >= late ? g_strdup_printf(P_("No backup for %d day", "No backup for %d days", days), days)
			  : g_strdup(part ? _("Not all of this Mac is backed up") : _("Your Mac is backed up"));
		s = !last ? g_strdup(here ? _("The first one takes the longest. You can keep using this Mac meanwhile.") : _("Connect the backup disk to start."))
			  : !when ? g_strdup(here ? _("This Mac’s clock was wrong when the last one was made, so its date isn’t known.")
						  : _("This Mac’s clock was wrong when the last one was made, so its date isn’t known. Connect the backup disk."))
			  : g_strdup_printf(here ? _("Last backup: %s.") : _("Last backup: %s. The disk isn’t connected now; the next backup starts when it is."), w);
	}
	gtk_label_set_text(GTK_LABEL(head), h);
	gtk_label_set_text(GTK_LABEL(under), s);
	gtk_widget_set_visible(bar, busy);
	gtk_widget_queue_draw(art);

	gtk_button_set_label(GTK_BUTTON(o_action), !have ? _("Choose a Disk…") : busy ? _("Stop") : _("Back Up Now"));
	gtk_widget_set_sensitive(o_action, !have || busy || here);
	gtk_widget_set_visible(disk_box, have);
	gtk_widget_set_visible(options, have);

	/* What needs saying */
	GList *kids = gtk_container_get_children(GTK_CONTAINER(notes));
	g_list_free_full(kids, (GDestroyNotify)gtk_widget_destroy);
	if (is("mac-disk", "failing"))
		note(_("This Mac’s own disk says it’s failing. Back up now, and have the disk replaced soon."), TRUE, NULL, NULL);
	else if (is("mac-disk", "errors")) {
		g_autofree char *t = g_strdup_printf(_("This Mac’s own disk has had errors: %s. Keep your backups up to date."), key(status, "mac-disk-why"));
		note(t, TRUE, NULL, NULL);
	}
	if (!busy && *key(status, "message") && !is("result", "stopped"))
		note(reason(key(status, "message")), stuck, is("result", "full") || is("result", "bad-disk") ? _("Change Disk…") : NULL, "disk");
	if (key_num(status, "damaged"))
		note(_("Part of the newest backup is damaged. The next backup copies those files again."), TRUE, NULL, NULL);
	if (key_num(status, "disk-errors"))
		note(_("The backup disk has errors. Use First Aid in Disk Utility, or another disk."), TRUE, _("Disk Utility"), "diskutil");
	if (part) {
		g_autofree char *t = g_strdup_printf(_("The home folder of %s couldn’t be found, or was empty, so it isn’t in the last backup. If it’s on a disk of "
						     "its own, connect that. Earlier backups still have it."), key(status, "homes-missing"));
		note(t, TRUE, NULL, NULL);
	}
	if (unlinked && have) {
		g_autofree char *t = g_strdup_printf(_("There are older backups by an account named “%.*s” that this Mac doesn’t know."),
						     (int)strcspn(unlinked, ":"), unlinked);
		note(t, FALSE, _("Are They Yours?"), "link");
	}
	if (key_num(status, "problems") && last) {
		gint64 n = key_num(status, "problems");
		g_autofree char *c = g4_count(n);
		g_autofree char *t = g_strdup_printf(P_("%s thing couldn’t be backed up last time.", "%s things couldn’t be backed up last time.", n), c);
		note(t, FALSE, _("Show…"), "problems");
	}
	gtk_widget_show_all(notes);

	if (have) {
		guint64 size = (guint64)key_num(status, "size"), room = (guint64)key_num(status, "free");
		gint64 n = key_num(status, "backups"), oldest = key_num(status, "oldest");
		g_autofree char *fr = g_format_size(room), *sz = g_format_size(size), *o = n ? day_words(oldest) : NULL;
		g_autoptr(GDateTime) od = g_date_time_new_from_unix_local(oldest);
		int ago = od && n ? days_ago(od) : -1;
		g_autofree char *c = g4_count(n);
		g_autofree char *t = !n ? g_strdup_printf(_("%s free of %s."), fr, sz)
			: ago == 0 ? g_strdup_printf(P_("%s backup, from today. %s free of %s.", "%s backups, the oldest from today. %s free of %s.", n), c, fr, sz)
			: ago == 1 ? g_strdup_printf(P_("%s backup, from yesterday. %s free of %s.", "%s backups, the oldest from yesterday. %s free of %s.", n), c, fr, sz)
			/* TR: how many backups; the day of the oldest (22 December, or Monday); free space; the disk's size */
			: g_strdup_printf(P_("%s backup, from %s. %s free of %s.", "%s backups, the oldest from %s. %s free of %s.", n), c, o, fr, sz);
		gtk_label_set_text(GTK_LABEL(disk_name), *key(status, "label") ? key(status, "label") : _("Backup disk"));
		gtk_label_set_text(GTK_LABEL(disk_info), t);
		gtk_level_bar_set_value(GTK_LEVEL_BAR(disk_bar), size ? 1 - (double)room / (double)size : 0);
		filling = TRUE;
		gtk_combo_box_set_active_id(GTK_COMBO_BOX(every), key(status, "every"));
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(settings_too), is("system", "yes"));
		filling = FALSE;
		leave_out_show();
	}
	toolbar_browse(!strcmp(gtk_stack_get_visible_child_name(GTK_STACK(pages)), "look"));
}

/* ---- the dates ---- */

static void dates_fill(void);

static void on_session(Browse *b, const char *error, gpointer u)
{
	(void)u;
	if (error) {
		browse_close(b);
		browse = NULL;
		ready = FALSE;
		look_session(NULL);
		session_failed = TRUE;
		if (versions)
			tell(_("Earlier versions can’t be shown."), error);
		g_clear_pointer(&versions, g_free);
	} else {
		ready = TRUE;
		look_session(b);
		g_free(unlinked);
		unlinked = g_strdup(browse_unlinked(b));
		overview_show();
	}
	dates_fill();
}

/* The disk is held only while someone's looking: else it could never be ejected. */
static void session_end(void)
{
	Browse *b = browse;
	browse = NULL;
	ready = FALSE;
	look_session(NULL);
	browse_close(b);
}

static void session_start(void)
{
	if (!browse && !session_failed && key_num(status, "configured") && key_num(status, "connected") && key_num(status, "backups"))
		browse = browse_open(on_session, NULL);
}

static GtkWidget *date_row(const char *text, const char *sub, const char *icon)
{
	GtkWidget *r = gtk_list_box_row_new(), *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7), *l = label(text, NULL, FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_END);
	if (icon)
		gtk_box_pack_start(GTK_BOX(b), gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_MENU), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), l, TRUE, TRUE, 0);
	if (sub) {
		GtkWidget *s = label(sub, "bk-sub", FALSE);
		gtk_box_pack_end(GTK_BOX(b), s, FALSE, FALSE, 0);
	}
	gtk_container_add(GTK_CONTAINER(r), b);
	add_class(r, "bk-date");
	return r;
}

/* The backups, newest first; or only those where the file whose versions are wanted was a different one */
static void dates_fill(void)
{
	filling = TRUE;
	GtkListBoxRow *sel = gtk_list_box_get_selected_row(GTK_LIST_BOX(dates));
	g_autofree char *was = sel ? g_strdup(g_object_get_data(G_OBJECT(sel), "snap")) : NULL;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(dates));
	g_list_free_full(kids, (GDestroyNotify)gtk_widget_destroy);
	GtkWidget *o = date_row(_("Overview"), NULL, "drive-harddisk-symbolic"), *pick = o, *newest = NULL;
	gtk_container_add(GTK_CONTAINER(dates), o);
	GPtrArray *s = ready ? browse_snaps(browse) : NULL;
	if (s && s->len) {
		GtkWidget *hr = gtk_list_box_row_new(), *hl = label(versions ? _("Earlier Versions") : _("Backups"), "g4-sidebar-heading", FALSE);
		gtk_container_add(GTK_CONTAINER(hr), hl);
		gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(hr), FALSE);
		gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(hr), FALSE);
		gtk_container_add(GTK_CONTAINER(dates), hr);
	}
	guint64 ino = 0;
	GStatBuf now;
	g_autofree char *mine = versions ? g_build_filename(g_get_home_dir(), versions, NULL) : NULL;
	gboolean on_mac = mine && !g_lstat(mine, &now);
	int n = 0;
	for (guint i = 0; s && i < s->len; i++) {
		Snapshot *k = s->pdata[i];
		if (versions) {
			g_autofree char *p = browse_path(browse, k->name, versions);
			GStatBuf st;
			if (g_lstat(p, &st) || st.st_ino == ino ||
			    (on_mac && S_ISREG(st.st_mode) && st.st_size == now.st_size && st.st_mtime == now.st_mtime))
				continue;
			ino = st.st_ino;
		}
		g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(k->time);
		g_autofree char *day = day_words(k->time), *t = d ? g4_date(d, G4_TIME) : NULL;
		GtkWidget *r = date_row(day, t, k->damaged ? "dialog-warning-symbolic" : NULL);
		g_object_set_data_full(G_OBJECT(r), "snap", g_strdup(k->name), g_free);
		if (k->damaged)
			gtk_widget_set_tooltip_text(r, _("Part of this backup is damaged"));
		else if (k->problems)
			gtk_widget_set_tooltip_text(r, _("Some things couldn’t be copied that day"));
		gtk_container_add(GTK_CONTAINER(dates), r);
		if (!n++)
			newest = r;
		if (was && !strcmp(was, k->name))
			pick = r;
	}
	if (versions && !n && ready) {
		g_autofree char *b = g_path_get_basename(versions), *name = g_filename_display_name(b);
		g_autofree char *q = g_strdup_printf(_("There are no earlier versions of “%s”."), name);
		filling = FALSE;
		g_clear_pointer(&versions, g_free);
		tell(q, _("Every backup has it as it is now, or doesn’t have it."));
		dates_fill();
		return;
	}
	gtk_widget_show_all(dates);
	filling = FALSE;
	if (first_page && newest) {
		pick = newest;
		first_page = 0;
	}
	gtk_list_box_select_row(GTK_LIST_BOX(dates), GTK_LIST_BOX_ROW(pick));
}

static void on_date(GtkListBox *l, GtkListBoxRow *r, gpointer u)
{
	(void)l; (void)u;
	if (filling || !r)
		return;
	const char *snap = g_object_get_data(G_OBJECT(r), "snap");
	if (snap && browse) {
		if (versions)
			look_find(versions);
		look_open(snap);
		gtk_stack_set_visible_child_name(GTK_STACK(pages), "look");
		gint64 t = 0;
		GPtrArray *s = browse_snaps(browse);
		for (guint i = 0; i < s->len; i++)
			if (!strcmp(((Snapshot *)s->pdata[i])->name, snap))
				t = ((Snapshot *)s->pdata[i])->time;
		g_autofree char *w = when_words(t);
		gtk_label_set_text(GTK_LABEL(title_label), w);
	} else {
		gtk_stack_set_visible_child_name(GTK_STACK(pages), "overview");
		gtk_label_set_text(GTK_LABEL(title_label), _("Backups"));
	}
	toolbar_browse(snap != NULL);
}

/* ---- what the buttons do ---- */

static void enable(const char *action, gboolean on)
{
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(app), action);
	if (a)
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}

void toolbar_browse(gboolean browsing)
{
	gboolean have = key_num(status, "configured"), here = key_num(status, "connected");
	gtk_widget_set_visible(b_restore_all, browsing);
	gtk_widget_set_visible(b_run, browsing && !working());
	enable("run", have && here && !working());
	enable("stop", working());
	enable("verify", have && here && !working());
	enable("forget", have);
	enable("restore", browsing && look_chosen());
	enable("restore-to", browsing && look_chosen());
	enable("restore-all", browsing);
	enable("up", browsing);
}

static gboolean on_tick(gpointer u)
{
	(void)u;
	tick_id = 0;
	refresh();
	return G_SOURCE_REMOVE;
}

static void on_status(int st, const char *out, const char *err, gpointer u)
{
	(void)st; (void)u; (void)err;
	asking = FALSE;
	gint64 was = key_num(status, "backups"), wasl = key_num(status, "last"), wash = key_num(status, "connected");
	if (status)
		g_hash_table_unref(status);
	status = keys_parse(out);
	if (!win)
		return;
	overview_show();
	gboolean busy = working();
	if (browse && !key_num(status, "connected"))
		session_end();
	if (was != key_num(status, "backups") || wasl != key_num(status, "last") || wash != key_num(status, "connected") || (shown_working && !busy)) {
		session_failed = FALSE;
		if (browse && !busy && !look_chosen())
			session_end();        /* (its list is an old one) */
	}
	shown_working = busy;
	if (!browse) {
		session_start();
		dates_fill();
	}
	if (busy && !tick_id && gtk_widget_get_visible(GTK_WIDGET(win)))
		tick_id = g_timeout_add(1000, on_tick, NULL);
}

static void refresh(void)
{
	static const char *const a[] = {"status", NULL};
	if (asking)
		return;
	asking = TRUE;
	engine_ask(FALSE, a, NULL, on_status, NULL);
}

static gboolean refresh_later(gpointer u)
{
	(void)u;
	refresh();
	return G_SOURCE_REMOVE;
}

static void on_changed(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent e, gpointer u)
{
	(void)m; (void)f; (void)o; (void)u;
	if (!tick_id && e != G_FILE_MONITOR_EVENT_ATTRIBUTE_CHANGED)
		tick_id = g_timeout_add(300, on_tick, NULL);
}

static void on_asked(int st, const char *out, const char *err, gpointer what)
{
	(void)out;
	if (st && !refused(st) && what)
		tell(what, reason(err));
	g_timeout_add(300, refresh_later, NULL);
}

static void cmd_run(void)
{
	static const char *const a[] = {"run", "--background", NULL};
	engine_ask(TRUE, a, NULL, on_asked, (gpointer)_("The backup couldn’t be started."));
}

static void cmd_stop(void)
{
	static const char *const a[] = {"stop", NULL};
	engine_ask(TRUE, a, NULL, on_asked, NULL);
}

static void on_verified(int st, const char *out, const char *err, gpointer u)
{
	(void)u;
	if (st == 0 || st == 7) {
		int n = 0;
		for (const char *p = out; (p = strstr(p, "damaged 0")); p++)
			n++;
		const char *more = strstr(out, "others ");          /* (other people's: only how many) */
		n += more ? atoi(more + 7) : 0;
		g_autofree char *t = st ? g_strdup_printf(P_("%d file is damaged on the backup disk. The next backup copies what’s still on this Mac again. If this happens more "
							    "than once, use another disk.",
							    "%d files are damaged on the backup disk. The next backup copies what’s still on this Mac again. If this happens "
							    "more than once, use another disk.", n), n) : NULL;
		tell(st ? _("The backup is damaged.") : _("The backup is good."), st ? t : _("Every file in the newest backup was read, and is as it was copied."));
	} else if (st != 3 && !refused(st)) {
		tell(_("The backup couldn’t be checked."), reason(err));
	}
	refresh();
}

static void cmd_verify(void)
{
	static const char *const a[] = {"verify", NULL};
	engine_ask(TRUE, a, NULL, on_verified, NULL);
	g_timeout_add(600, refresh_later, NULL);
}

static void on_problems(int st, const char *out, const char *err, gpointer u)
{
	(void)st; (void)err; (void)u;
	GtkWidget *d = gtk_dialog_new_with_buttons(_("Backups"), win, GTK_DIALOG_MODAL, "_Done", GTK_RESPONSE_CLOSE, NULL);
	gtk_window_set_default_size(GTK_WINDOW(d), 560, 300);
	GtkWidget *t = gtk_text_view_new(), *sw = gtk_scrolled_window_new(NULL, NULL), *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	g_autofree char *valid = g_utf8_make_valid(*out ? out : _("They belong to someone else who uses this Mac."), -1);
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(t)), valid, -1);
	gtk_text_view_set_editable(GTK_TEXT_VIEW(t), FALSE);
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(t), GTK_WRAP_WORD_CHAR);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(t), 8);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(t), 6);
	add_class(t, "bk-words");
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_container_add(GTK_CONTAINER(sw), t);
	gtk_container_set_border_width(GTK_CONTAINER(b), 14);
	gtk_box_pack_start(GTK_BOX(b), label(_("What the last backup couldn’t copy:"), "bk-strong", FALSE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), sw, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), b, TRUE, TRUE, 0);
	add_class(d, "g4-backups");
	gtk_widget_show_all(d);
	gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
}

/* ident: which disk DEVICE was when it was listed (ident.h, Disk Utility's own): it opens its sheet for that one or none */
static void open_diskutil(const char *device, const char *ident)
{
	const char *with[] = {"g4-diskutil", "--erase-for-backups", device, ident, NULL}, *plain[] = {"g4-diskutil", NULL};
	g_autoptr(GError) e = NULL;
	if (!g_spawn_async(NULL, (char **)(device ? with : plain), NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &e))
		tell(_("Disk Utility couldn’t be opened."), e->message);
}

static void on_linked(int st, const char *out, const char *err, gpointer u)
{
	(void)u; (void)out;
	if (refused(st))
		return;
	if (st) {
		tell(_("The older backups couldn’t be opened to you."), reason(err));
		return;
	}
	g_clear_pointer(&unlinked, g_free);
	session_end();
	overview_show();
	refresh();
}

void offer_link(const char *login_number)
{
	static const char *const one[] = {N_("They’re Mine"), NULL};
	if (!login_number)
		return;
	g_autofree char *who = g_strndup(login_number, strcspn(login_number, ":")), *old = g_strdup(login_number);
	g_autofree char *q = g_strdup_printf(_("Are the older backups of “%s” yours?"), who);
	if (ask(q, _("They were made before this Mac was set up again, or by an account that has since been removed. If that was you, an administrator can "
		   "open them to your account. If it was somebody else, leave them."), one, FALSE) != 1)
		return;
	const char *a[] = {"link", old, who, NULL};
	engine_ask(TRUE, a, NULL, on_linked, NULL);
}

static void note_action(GtkButton *b, gpointer u)
{
	(void)b;
	static const char *const a[] = {"problems", NULL};
	if (!strcmp(u, "problems"))
		engine_ask(TRUE, a, NULL, on_problems, NULL);
	else if (!strcmp(u, "disk"))
		choose_disk();
	else if (!strcmp(u, "link"))
		offer_link(unlinked);
	else
		open_diskutil(NULL, NULL);
}

/* ---- choosing the disk ---- */

/* Most USB drives are sold as FAT32 or exFAT, which can't keep a backup. Erasing is Disk Utility's work, and only after
 * this has said, in so many words, that it all goes. */
static void erase_first(const char *name, const char *size, const char *device, const char *ident)
{
	static const char *const one[] = {N_("Open Disk Utility"), NULL};
	g_autofree char *q = g_strdup_printf(_("Everything on “%s” will be deleted."), name);
	g_autofree char *why = g_strdup_printf(_("To keep backups on this %s disk, Disk Utility has to erase it. Every file and folder on it goes, and can’t be "
					       "brought back. If there’s anything on it you want, copy it somewhere else first.\n\nIn Disk Utility, leave the format as "
					       "Linux (ext4) and choose Erase. Then come back here and choose the disk."), size);
	if (ask(q, why, one, TRUE) == 1)
		open_diskutil(device, ident);
}

static void on_setup(int st, const char *out, const char *err, gpointer u)
{
	(void)u; (void)out;
	if (refused(st))
		return;
	if (st) {
		tell(_("That disk can’t be used."), reason(err));
		return;
	}
	cmd_run();
}

static void use_disk(const char *uuid, gboolean system)
{
	const char *a[] = {"setup", uuid, "--every", *key(status, "every") ? key(status, "every") : "daily", "--system", system ? "yes" : "no", NULL};
	session_end();
	engine_ask(TRUE, a, NULL, on_setup, NULL);
}

typedef struct { GtkWidget *d, *list, *use, *erase, *why, *system; } Choose;

static void on_disk_row(GtkListBox *l, GtkListBoxRow *r, gpointer u)
{
	(void)l;
	Choose *c = u;
	GHashTable *k = r ? g_object_get_data(G_OBJECT(r), "disk") : NULL;
	gboolean ok = k && key_num(k, "usable");
	gtk_widget_set_sensitive(c->use, ok);
	gtk_widget_set_visible(c->erase, k && !ok && !key_num(k, "system"));
	gtk_label_set_text(GTK_LABEL(c->why), !k ? "" : ok ? _("Backups go in a folder of their own; what’s on the disk already stays.")
			       : key_num(k, "system") ? key(k, "why")
						       : _("Backups can’t be kept on this disk as it is. It has to be erased first, and that deletes everything on it."));
}

/* A disk as the list has it: its name, and under that its size and make */
static void disk_words(GHashTable *k, const char **name, char **under)
{
	g_autofree char *size = g_format_size((guint64)key_num(k, "size"));
	*name = *key(k, "label") ? key(k, "label") : *key(k, "name") ? key(k, "name") : key(k, "device");
	*under = g_strdup_printf("%s%s%s", size, *key(k, "name") ? ", " : "", key(k, "name"));
}

/* Is there another in the list that looks just the same? (two sticks out of one packet) */
static gboolean has_twin(char **blocks, int i)
{
	g_autoptr(GHashTable) k = keys_parse(blocks[i]);
	const char *nm, *nm2;
	g_autofree char *sub = NULL;
	gboolean twin = FALSE;
	disk_words(k, &nm, &sub);
	for (int j = 0; blocks[j] && !twin; j++) {
		g_autoptr(GHashTable) o = keys_parse(blocks[j]);
		g_autofree char *sub2 = NULL;
		if (j == i || !*key(o, "disk"))
			continue;
		disk_words(o, &nm2, &sub2);
		twin = !strcmp(nm, nm2) && !strcmp(sub, sub2);
	}
	return twin;
}

static void on_disks(int st, const char *out, const char *err, gpointer u)
{
	(void)st; (void)err;
	Choose *c = u;
	g_auto(GStrv) blocks = g_strsplit(out, "\n\n", -1);
	GtkWidget *first = NULL;
	for (int pass = 0; pass < 2; pass++)
		for (int i = 0; blocks[i]; i++) {
			GHashTable *k = keys_parse(blocks[i]);
			gboolean usable = key_num(k, "usable");
			if (!*key(k, "disk") || key_num(k, "system") || usable != !pass || !strcmp(key(k, "type"), "iso9660")) {
				g_hash_table_unref(k);
				continue;
			}
			const char *nm;
			g_autofree char *sub = NULL;
			disk_words(k, &nm, &sub);
			if (has_twin(blocks, i)) {      /* (which is which: unplug one, and see which name goes) */
				g_autofree char *dev = g_path_get_basename(key(k, "device")), *more = g_strdup_printf("%s, %s", sub, dev);
				g_free(sub);
				sub = g_steal_pointer(&more);
			}
			GtkWidget *r = gtk_list_box_row_new(), *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
			GtkWidget *im = gtk_drawing_area_new();
			gtk_widget_set_size_request(im, 32, 32);
			gtk_widget_set_valign(im, GTK_ALIGN_CENTER);
			g_signal_connect(im, "draw", G_CALLBACK(on_art), (gpointer)"small");
			gtk_container_set_border_width(GTK_CONTAINER(b), 7);
			gtk_box_pack_start(GTK_BOX(v), label(nm, "bk-strong", FALSE), FALSE, FALSE, 0);
			gtk_box_pack_start(GTK_BOX(v), label(sub, "bk-small", FALSE), FALSE, FALSE, 0);
			gtk_box_pack_start(GTK_BOX(b), im, FALSE, FALSE, 0);
			gtk_box_pack_start(GTK_BOX(b), v, TRUE, TRUE, 0);
			if (!usable)
				gtk_box_pack_end(GTK_BOX(b), label(_("Needs erasing"), "bk-small", FALSE), FALSE, FALSE, 0);
			gtk_container_add(GTK_CONTAINER(r), b);
			g_object_set_data_full(G_OBJECT(r), "disk", k, (GDestroyNotify)g_hash_table_unref);
			gtk_container_add(GTK_CONTAINER(c->list), r);
			if (!first)
				first = r;
		}
	gtk_widget_show_all(c->list);
	if (first)
		gtk_list_box_select_row(GTK_LIST_BOX(c->list), GTK_LIST_BOX_ROW(first));
	else
		gtk_label_set_text(GTK_LABEL(c->why), _("No other disk is connected. Connect one, then choose again."));
}

static void choose_disk(void)
{
	static const char *const a[] = {"disks", NULL};
	Choose c = {0};
	c.d = gtk_dialog_new_with_buttons(_("Backups"), win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, NULL, NULL);
	add_class(c.d, "g4-backups");
	c.erase = gtk_dialog_add_button(GTK_DIALOG(c.d), _("Erase This Disk…"), 2);
	gtk_dialog_add_button(GTK_DIALOG(c.d), _("_Cancel"), GTK_RESPONSE_CANCEL);
	c.use = gtk_dialog_add_button(GTK_DIALOG(c.d), _("Use This Disk"), 1);
	add_class(c.use, "suggested-action");
	gtk_dialog_set_default_response(GTK_DIALOG(c.d), 1);
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10), *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_container_set_border_width(GTK_CONTAINER(b), 16);
	gtk_box_pack_start(GTK_BOX(b), label(_("Choose a disk to keep this Mac’s backups on"), "bk-strong", FALSE), FALSE, FALSE, 0);
	c.list = gtk_list_box_new();
	add_class(c.list, "bk-disks");
	gtk_container_add(GTK_CONTAINER(sw), c.list);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_widget_set_size_request(sw, 440, 170);
	gtk_box_pack_start(GTK_BOX(b), sw, TRUE, TRUE, 0);
	c.why = label("", "bk-dim", TRUE);
	gtk_label_set_lines(GTK_LABEL(c.why), 2);
	gtk_widget_set_size_request(c.why, -1, 36);
	gtk_label_set_yalign(GTK_LABEL(c.why), 0);
	gtk_box_pack_start(GTK_BOX(b), c.why, FALSE, FALSE, 0);
	c.system = gtk_check_button_new_with_label(_("Also keep a copy of this Mac’s own settings"));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c.system), is("system", "yes"));
	gtk_box_pack_start(GTK_BOX(b), c.system, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), label(_("Anyone who has the disk can read what’s on it, so keep it somewhere safe."), "bk-small", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(c.d))), b, TRUE, TRUE, 0);
	g_signal_connect(c.list, "row-selected", G_CALLBACK(on_disk_row), &c);
	gtk_widget_show_all(c.d);
	gtk_widget_set_sensitive(c.use, FALSE);
	gtk_widget_hide(c.erase);
	/* (asked and answered before the dialog runs: g4-backup disks only reads what the system knows) */
	const char *engine = g_getenv("G4_BACKUP_ENGINE");
	const char *v[] = {engine ? engine : "/usr/bin/g4-backup", a[0], NULL};
	g_autofree char *out = NULL;
	g_spawn_sync(NULL, (char **)v, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL, NULL);
	on_disks(0, out ? out : "", "", &c);
	int r = gtk_dialog_run(GTK_DIALOG(c.d));
	GtkListBoxRow *row = gtk_list_box_get_selected_row(GTK_LIST_BOX(c.list));
	GHashTable *k = row ? g_object_get_data(G_OBJECT(row), "disk") : NULL;
	g_autofree char *uuid = g_strdup(key(k, "disk")), *dev = g_strdup(key(k, "device")), *ident = g_strdup(key(k, "ident"));
	g_autofree char *name = g_strdup(*key(k, "label") ? key(k, "label") : *key(k, "name") ? key(k, "name") : _("this disk"));
	g_autofree char *size = g_format_size((guint64)key_num(k, "size"));
	gboolean system = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(c.system));
	gtk_widget_destroy(c.d);
	if (r == 1 && *uuid)
		use_disk(uuid, system);
	else if (r == 2 && *dev)
		erase_first(name, size, dev, ident);
}

static void on_action(void)
{
	if (!key_num(status, "configured"))
		choose_disk();
	else if (working())
		cmd_stop();
	else
		cmd_run();
}

static void on_set(int st, const char *out, const char *err, gpointer u)
{
	on_asked(st, out, err, u);
	if (st)
		overview_show();         /* (back to how it is) */
}

static void on_every(GtkComboBox *c, gpointer u)
{
	(void)u;
	if (filling)
		return;
	g_autofree char *v = g_strconcat("every=", gtk_combo_box_get_active_id(c), NULL);
	const char *a[] = {"set", v, NULL};
	engine_ask(TRUE, a, NULL, on_set, (gpointer)_("That couldn’t be changed."));
}

static void on_settings_too(GtkToggleButton *b, gpointer u)
{
	(void)u;
	if (filling)
		return;
	const char *a[] = {"set", gtk_toggle_button_get_active(b) ? "system=yes" : "system=no", NULL};
	engine_ask(TRUE, a, NULL, on_set, (gpointer)_("That couldn’t be changed."));
}

static void cmd_forget(void)
{
	static const char *const one[] = {N_("Stop Backing Up"), NULL}, *const a[] = {"forget", NULL};
	if (ask(_("Stop backing up this Mac?"), _("The backups there are stay on the disk. Choose the disk again to go on with them."), one, TRUE) == 1) {
		session_end();
		engine_ask(TRUE, a, NULL, on_asked, (gpointer)_("That couldn’t be changed."));
	}
}

/* ---- the folders left out: ~/.config/g4linux/backup-leave-out ---- */

static void leave_out_add(GtkListStore *s, const char *rel)
{
	GtkTreeIter it;
	for (gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(s), &it); ok; ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(s), &it)) {
		g_autofree char *r = NULL;
		gtk_tree_model_get(GTK_TREE_MODEL(s), &it, 0, &r, -1);
		if (!strcmp(r, rel))
			return;
	}
	g_autofree char *n = g_filename_display_name(rel);
	gtk_list_store_insert_with_values(s, NULL, -1, 0, rel, 1, n, -1);
}

static void on_leave_add(GtkButton *b, gpointer s)
{
	GtkWindow *over = GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(b)));
	GtkWidget *d = gtk_file_chooser_dialog_new(_("Leave Out"), over, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, _("_Cancel"), GTK_RESPONSE_CANCEL, _("Leave Out"),
						   GTK_RESPONSE_ACCEPT, NULL);
	gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(d), TRUE);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), g_get_home_dir());
	GSList *f = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	size_t h = strlen(g_get_home_dir());
	for (GSList *l = f; l; l = l->next) {
		const char *p = l->data;
		if (g_str_has_prefix(p, g_get_home_dir()) && p[h] == '/' && p[h + 1])
			leave_out_add(s, p + h + 1);
	}
	g_slist_free_full(f, g_free);
}

static void on_leave_remove(GtkButton *b, gpointer t)
{
	(void)b;
	GtkTreeModel *m;
	GtkTreeIter it;
	if (gtk_tree_selection_get_selected(gtk_tree_view_get_selection(t), &m, &it))
		gtk_list_store_remove(GTK_LIST_STORE(m), &it);
}

static void cmd_leave_out(void)
{
	g_autofree char *f = g_build_filename(g_get_user_config_dir(), "g4linux", "backup-leave-out", NULL), *t = NULL;
	GtkListStore *s = gtk_list_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
	g_file_get_contents(f, &t, NULL, NULL);
	g_auto(GStrv) l = g_strsplit(t ? t : "", "\n", -1);
	for (int i = 0; l[i]; i++)
		if (*l[i]) {
			name_unescape(l[i]);
			leave_out_add(s, l[i]);
		}
	GtkWidget *d = gtk_dialog_new_with_buttons(_("Backups"), win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, "_Cancel", GTK_RESPONSE_CANCEL,
						   _("Done"), GTK_RESPONSE_ACCEPT, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	add_class(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT), "suggested-action");
	add_class(d, "g4-backups");
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10), *sw = gtk_scrolled_window_new(NULL, NULL), *tv = gtk_tree_view_new_with_model(GTK_TREE_MODEL(s));
	gtk_container_set_border_width(GTK_CONTAINER(b), 16);
	gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(tv), FALSE);
	gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(tv), -1, NULL, gtk_cell_renderer_text_new(), "text", 1, NULL);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_widget_set_size_request(sw, 400, 170);
	gtk_container_add(GTK_CONTAINER(sw), tv);
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6), *add = gtk_button_new_with_label(_("Add…")), *rm = gtk_button_new_with_label(_("Remove"));
	g_signal_connect(add, "clicked", G_CALLBACK(on_leave_add), s);
	g_signal_connect(rm, "clicked", G_CALLBACK(on_leave_remove), tv);
	gtk_box_pack_start(GTK_BOX(row), add, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), rm, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), label(_("Folders to leave out of your backups"), "bk-strong", FALSE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), sw, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(b), row, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), label(_("Good for big things you can get again. Backups made already keep them."), "bk-small", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), b, TRUE, TRUE, 0);
	gtk_widget_show_all(d);
	if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
		GString *out = g_string_new(NULL);
		GtkTreeIter it;
		for (gboolean ok = gtk_tree_model_get_iter_first(GTK_TREE_MODEL(s), &it); ok; ok = gtk_tree_model_iter_next(GTK_TREE_MODEL(s), &it)) {
			g_autofree char *r = NULL, *e = NULL;
			gtk_tree_model_get(GTK_TREE_MODEL(s), &it, 0, &r, -1);
			e = name_escape(r);
			g_string_append_printf(out, "%s\n", e);
		}
		g_autofree char *dir = g_path_get_dirname(f);
		g_autoptr(GError) er = NULL;
		g_mkdir_with_parents(dir, 0755);
		if (!g_file_set_contents(f, out->str, (gssize)out->len, &er))
			tell(_("That couldn’t be saved."), er->message);
		g_string_free(out, TRUE);
	}
	gtk_widget_destroy(d);
	g_object_unref(s);
	leave_out_show();
}

/* ---- menus ---- */

static void a_run(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; cmd_run(); }
static void a_stop(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; cmd_stop(); }
static void a_verify(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; cmd_verify(); }
static void a_disk(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; choose_disk(); }
static void a_forget(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; cmd_forget(); }
static void a_leave(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; cmd_leave_out(); }
static void a_restore(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; look_restore(FALSE); }
static void a_restore_to(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; look_restore(TRUE); }
static void a_restore_all(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; look_restore_all(); }
static void a_up(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; look_up(); }
static void a_close(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; gtk_window_close(win); }

static void step_date(int by)
{
	GtkListBoxRow *r = gtk_list_box_get_selected_row(GTK_LIST_BOX(dates));
	for (int i = r ? gtk_list_box_row_get_index(r) + by : 0; (r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(dates), i)); i += by)
		if (gtk_list_box_row_get_selectable(r)) {
			gtk_list_box_select_row(GTK_LIST_BOX(dates), r);
			return;
		}
}
static void a_older(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; step_date(1); }
static void a_newer(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; step_date(-1); }

static void a_hidden(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)u;
	g_simple_action_set_state(a, v);
	look_hidden(g_variant_get_boolean(v));
}

static const G4Menu MENUS[] = {
	{"Backups", NULL, NULL}, {"Stop Backing Up This Mac…", "app.forget", NULL}, {"-", NULL, NULL}, {"Hide Backups", "app.hide", "<Primary>h"},
	{"-", NULL, NULL}, {"Quit Backups", "app.quit", "<Primary>q"},
	{"File", NULL, NULL}, {"Back Up Now", "app.run", "<Primary>b"}, {"Stop", "app.stop", "<Primary>period"}, {"-", NULL, NULL},
	{"Restore", "app.restore", "<Primary>r"}, {"Restore To…", "app.restore-to", "<Primary><Shift>r"}, {"Restore Everything…", "app.restore-all", NULL},
	{"-", NULL, NULL}, {"Choose a Disk…", "app.disk", NULL}, {"Leave Out Folders…", "app.leave-out", NULL}, {"Check the Newest Backup", "app.verify", NULL},
	{"-", NULL, NULL}, {"Close", "app.close", "<Primary>w"},
	{"Edit", NULL, NULL}, {"Select All", "app.select-all", "<Primary>a"},
	{"View", NULL, NULL}, {"Earlier", "app.older", "<Primary>bracketleft"}, {"Later", "app.newer", "<Primary>bracketright"},
	{"Enclosing Folder", "app.up", "<Primary>Up"}, {"-", NULL, NULL}, {"Show Hidden Files", "app.hidden", "<Primary><Shift>period"},
};

/* ---- the window ---- */

static GtkWidget *card(void)
{
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	add_class(b, "bk-card");
	return b;
}

static GtkWidget *option_row(const char *caption, GtkWidget *w)
{
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *l = label(caption, NULL, FALSE);
	gtk_label_set_xalign(GTK_LABEL(l), 1);
	gtk_widget_set_size_request(l, 84, -1);
	gtk_box_pack_start(GTK_BOX(b), l, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(b), w, TRUE, TRUE, 0);
	return b;
}

static GtkWidget *overview_new(void)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14), *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
	add_class(v, "bk-page");
	art = gtk_drawing_area_new();
	gtk_widget_set_size_request(art, 88, 88);
	gtk_widget_set_valign(art, GTK_ALIGN_START);
	g_signal_connect(art, "draw", G_CALLBACK(on_art), NULL);
	GtkWidget *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	head = label("", "bk-head", TRUE);
	under = label("", "bk-under", TRUE);
	bar = gtk_progress_bar_new();
	gtk_widget_set_no_show_all(bar, TRUE);
	o_action = gtk_button_new_with_label(_("Back Up Now"));
	add_class(o_action, "suggested-action");
	gtk_widget_set_halign(o_action, GTK_ALIGN_START);
	gtk_widget_set_margin_top(o_action, 4);
	g_signal_connect(o_action, "clicked", G_CALLBACK(on_action), NULL);
	gtk_box_pack_start(GTK_BOX(words), head, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(words), under, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(words), bar, FALSE, FALSE, 4);
	gtk_box_pack_start(GTK_BOX(words), o_action, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), art, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), words, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(v), top, FALSE, FALSE, 0);
	notes = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_box_pack_start(GTK_BOX(v), notes, FALSE, FALSE, 0);

	disk_box = card();
	GtkWidget *dr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	disk_name = label("", "bk-strong", FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(disk_name), PANGO_ELLIPSIZE_END);
	o_other = gtk_button_new_with_label(_("Change Disk…"));
	g_signal_connect(o_other, "clicked", G_CALLBACK(choose_disk), NULL);
	gtk_box_pack_start(GTK_BOX(dr), disk_name, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(dr), o_other, FALSE, FALSE, 0);
	disk_bar = gtk_level_bar_new();
	gtk_level_bar_remove_offset_value(GTK_LEVEL_BAR(disk_bar), GTK_LEVEL_BAR_OFFSET_LOW);
	gtk_level_bar_remove_offset_value(GTK_LEVEL_BAR(disk_bar), GTK_LEVEL_BAR_OFFSET_HIGH);
	gtk_level_bar_remove_offset_value(GTK_LEVEL_BAR(disk_bar), GTK_LEVEL_BAR_OFFSET_FULL);
	disk_info = label("", "bk-dim", TRUE);
	gtk_box_pack_start(GTK_BOX(disk_box), dr, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(disk_box), disk_bar, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(disk_box), disk_info, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(disk_box), label(_("When it’s full, the oldest backups make way for new ones."), "bk-small", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), disk_box, FALSE, FALSE, 0);

	options = card();
	every = gtk_combo_box_text_new();
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(every), "daily", _("Every day"));
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(every), "weekly", _("Every week"));
	gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(every), "manual", _("Only when I ask"));
	gtk_widget_set_halign(every, GTK_ALIGN_START);
	g_signal_connect(every, "changed", G_CALLBACK(on_every), NULL);
	settings_too = gtk_check_button_new_with_label(_("This Mac’s own settings, too"));
	g_signal_connect(settings_too, "toggled", G_CALLBACK(on_settings_too), NULL);
	GtkWidget *lo = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *le = gtk_button_new_with_label(_("Edit…"));
	left_out = label("", "bk-dim", FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(left_out), PANGO_ELLIPSIZE_END);
	g_signal_connect(le, "clicked", G_CALLBACK(cmd_leave_out), NULL);
	gtk_box_pack_start(GTK_BOX(lo), left_out, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(lo), le, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(options), option_row(_("Back up:"), every), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(options), option_row(_("Include:"), settings_too), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(options), option_row(_("Leave out:"), lo), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), options, FALSE, FALSE, 0);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(sw), v);
	return sw;
}

/* (its button, Command-W or Quit) */
static gboolean on_closing(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)e; (void)u;
	return look_closing();
}

static void on_closed(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	session_end();
	if (tick_id)
		g_source_remove(tick_id);
	if (foot_id)
		g_source_remove(foot_id);
	tick_id = foot_id = 0;
	g_clear_object(&watch_state);
	g_clear_object(&watch_run);
	win = NULL;
}

static GFileMonitor *watch(const char *path)
{
	g_autoptr(GFile) f = g_file_new_for_path(path);
	GFileMonitor *m = g_file_monitor_directory(f, G_FILE_MONITOR_WATCH_MOVES, NULL, NULL);
	if (m)
		g_signal_connect(m, "changed", G_CALLBACK(on_changed), NULL);
	return m;
}

static void build(void)
{
	win = GTK_WINDOW(gtk_application_window_new(app));
	gtk_window_set_title(win, _("Backups"));
	gtk_window_set_default_size(win, 860, 580);
	add_class(GTK_WIDGET(win), "g4-backups");
	g_signal_connect(win, "delete-event", G_CALLBACK(on_closing), NULL);
	g_signal_connect(win, "destroy", G_CALLBACK(on_closed), NULL);

	side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	add_class(side, "g4-sidebar");
	gtk_widget_set_size_request(side, 196, -1);
	gtk_box_pack_start(GTK_BOX(side), g4_frame_lights_space(FRAME_ROW), FALSE, FALSE, 0);
	dates = gtk_list_box_new();
	add_class(dates, "bk-dates");
	g_signal_connect(dates, "row-selected", G_CALLBACK(on_date), NULL);
	GtkWidget *dsw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(dsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(dsw), dates);
	gtk_box_pack_start(GTK_BOX(side), dsw, TRUE, TRUE, 0);

	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	add_class(top, "g4-toolbar");
	add_class(top, "bk-top");
	gtk_widget_set_size_request(top, -1, FRAME_ROW);
	title_label = label(_("Backups"), "bk-title", FALSE);
	b_restore_all = gtk_button_new_with_label(_("Restore Everything…"));
	b_run = gtk_button_new_with_label(_("Back Up Now"));
	gtk_widget_set_valign(b_restore_all, GTK_ALIGN_CENTER);
	gtk_widget_set_valign(b_run, GTK_ALIGN_CENTER);
	gtk_widget_set_no_show_all(b_restore_all, TRUE);
	gtk_widget_set_no_show_all(b_run, TRUE);
	g_signal_connect(b_restore_all, "clicked", G_CALLBACK(look_restore_all), NULL);
	g_signal_connect(b_run, "clicked", G_CALLBACK(cmd_run), NULL);
	gtk_box_pack_start(GTK_BOX(top), title_label, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(top), b_run, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(top), b_restore_all, FALSE, FALSE, 0);

	pages = gtk_stack_new();
	gtk_stack_add_named(GTK_STACK(pages), overview_new(), "overview");
	gtk_stack_add_named(GTK_STACK(pages), look_new(), "look");
	foot_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	add_class(foot_bar, "bk-foot");
	foot = label("", NULL, FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(foot), PANGO_ELLIPSIZE_END);
	gtk_widget_show(foot);
	gtk_box_pack_start(GTK_BOX(foot_bar), foot, TRUE, TRUE, 0);
	gtk_widget_set_no_show_all(foot_bar, TRUE);
	GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *all = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_pack_start(GTK_BOX(right), top, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(right), pages, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(right), foot_bar, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(all), side, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(all), right, TRUE, TRUE, 0);
	gtk_container_add(GTK_CONTAINER(win), all);
	g4_glass_attach(win, side);
	g4_frame_integrate(win, side, FRAME_ROW);
	gtk_widget_show_all(all);
	gtk_widget_hide(disk_box);
	gtk_widget_hide(options);
	const char *sd = g_getenv("G4_BACKUP_STATE_DIR"), *rd = g_getenv("G4_BACKUP_RUN_DIR");
	g_autofree char *desk = g_build_filename(rd ? rd : RUN_DIR_REAL, "desktop", NULL);
	watch_state = watch(sd ? sd : STATE_DIR_REAL);
	watch_run = watch(desk);
	session_failed = FALSE;
	dates_fill();
}

/* ---- a disk has been plugged in, and none is in use ---- */

static void offer(void)
{
	const char *rd = g_getenv("G4_BACKUP_RUN_DIR");
	g_autofree char *f = g_build_filename(rd ? rd : RUN_DIR_REAL, "desktop", "offer", NULL), *t = NULL;
	g_autofree char *mine = g_build_filename(g_get_user_config_dir(), "g4linux", "backup-asked", NULL), *asked = NULL;
	if (!g_file_get_contents(f, &t, NULL, NULL))
		return;
	g_autoptr(GHashTable) k = keys_parse(t);
	g_file_get_contents(mine, &asked, NULL, NULL);
	/* (once for a disk, whatever the answer was; never again once told not to) */
	if (asked && (strstr(asked, "never\n") || (*key(k, "uuid") && strstr(asked, key(k, "uuid")))))
		return;
	g_autofree char *size = g_format_size((guint64)key_num(k, "size"));
	g_autofree char *q = g_strdup_printf(_("Use “%s” to back up this Mac?"), *key(k, "label") ? key(k, "label") : _("this disk"));
	g_autofree char *why = g_strdup_printf("%s", key_num(k, "usable")
		? _("Your files are copied to it each day it’s connected, and you can go back to any day’s version. What’s on the disk already stays.")
		: _("Only if you don’t need what’s on it: this disk has to be erased first, and that deletes everything on it. Nothing is erased until "
		  "you say so again, in Disk Utility."));
	GtkWidget *m = message(q, why, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE);
	GtkWidget *never = gtk_check_button_new_with_label(_("Don’t ask about other disks"));
	gtk_box_pack_start(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(m))), never, FALSE, FALSE, 4);
	gtk_widget_show(never);
	gtk_dialog_add_button(GTK_DIALOG(m), _("Not This Disk"), GTK_RESPONSE_CANCEL);
	GtkWidget *yes = gtk_dialog_add_button(GTK_DIALOG(m), key_num(k, "usable") ? _("Use This Disk") : _("Choose…"), 1);
	add_class(yes, "suggested-action");
	gtk_window_set_default(GTK_WINDOW(m), NULL);     /* (it comes up by itself: a Return meant for something else answers nothing) */
	gtk_widget_grab_focus(never);
	gtk_window_set_position(GTK_WINDOW(m), GTK_WIN_POS_CENTER);
	int r = gtk_dialog_run(GTK_DIALOG(m));
	gboolean no_more = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(never));
	gtk_widget_destroy(m);
	g_autofree char *now = g_strdup_printf("%s%s\n%s", asked ? asked : "", key(k, "uuid"), no_more ? "never\n" : ""), *dir = g_path_get_dirname(mine);
	g_mkdir_with_parents(dir, 0755);
	g_file_set_contents(mine, now, -1, NULL);
	if (r != 1)
		return;
	build();
	gtk_window_present(win);
	refresh();
	if (key_num(k, "usable"))
		use_disk(key(k, "uuid"), FALSE);
	else
		choose_disk();
}

/* ---- tests: G4_BACKUPS_TEST="step,step,..." one every 0.8 s ---- */

static char **steps;
static int step_at;

static gboolean test_looking;    /* only see if it's there */

/* (GTK's own OK and Cancel are "_OK" and "_Cancel") */
static gboolean test_says(GtkWidget *w, const char *want)
{
	const char *l = gtk_button_get_label(GTK_BUTTON(w));
	return l && !strcmp(l + (*l == '_' && gtk_button_get_use_underline(GTK_BUTTON(w))), want);
}

static void test_press(GtkWidget *w, gpointer what)
{
	const char **want = what;        /* the button's words; NULL once it's been pressed */
	if (!*want || !gtk_widget_get_mapped(w))
		return;
	gboolean folder = GTK_IS_FILE_CHOOSER(w) && g_str_has_prefix(*want, "/");
	if (folder || (GTK_IS_BUTTON(w) && test_says(w, *want) && gtk_widget_is_sensitive(w))) {
		const char *path = *want;
		*want = NULL;
		if (!test_looking && folder)
			gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(w), path);
		else if (!test_looking)
			gtk_button_clicked(GTK_BUTTON(w));
	} else if (GTK_IS_CONTAINER(w)) {
		gtk_container_forall(GTK_CONTAINER(w), test_press, what);
	}
}

static void test_pick(GtkWidget *w, gpointer what)
{
	const char **want = what;
	GHashTable *k = GTK_IS_LIST_BOX_ROW(w) ? g_object_get_data(G_OBJECT(w), "disk") : NULL;
	if (*want && k && !strcmp(key(k, "disk"), *want)) {
		*want = NULL;
		if (!test_looking) {
			gtk_list_box_select_row(GTK_LIST_BOX(gtk_widget_get_parent(w)), GTK_LIST_BOX_ROW(w));
			gtk_widget_grab_focus(w);       /* (which scrolls to it) */
		}
	} else if (*want && GTK_IS_CONTAINER(w)) {
		gtk_container_forall(GTK_CONTAINER(w), test_pick, what);
	}
}

/* One step; or, when LOOKING, whether what it needs is there yet */
static gboolean test_do(const char *s, gboolean looking)
{
	test_looking = looking;
	const char *want = strchr(s, '=') ? strchr(s, '=') + 1 : "";
	gboolean press = g_str_has_prefix(s, "press=");       /* a button by its words, or a folder in a file chooser */
	if (press || g_str_has_prefix(s, "find-disk=")) {
		GList *tops = gtk_window_list_toplevels();
		for (int dialogs = 1; dialogs >= 0; dialogs--)
			for (GList *l = tops; l && want; l = l->next)
				if (GTK_IS_DIALOG(l->data) == dialogs)
					(press ? test_press : test_pick)(l->data, &want);
		g_list_free(tops);
		return !want;
	}
	if (g_str_has_prefix(s, "date=")) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(dates), atoi(want));
		if (r && !looking)
			gtk_list_box_select_row(GTK_LIST_BOX(dates), r);
		return r != NULL;
	}
	if (looking)                             /* (a command that's still grey can't be chosen) */
		return !g_str_has_prefix(s, "do=") || g_action_group_get_action_enabled(G_ACTION_GROUP(app), want);
	if (g_str_has_prefix(s, "find="))
		look_find(want);
	else if (g_str_has_prefix(s, "go="))
		look_go(want);
	else if (!strcmp(s, "list"))
		look_say();
	else if (g_str_has_prefix(s, "do="))
		g_action_group_activate_action(G_ACTION_GROUP(app), want, NULL);
	return TRUE;
}

static gboolean test_step(gpointer u)
{
	(void)u;
	static int waited;
	const char *s = win ? steps[step_at] : NULL;
	if (!s) {
		g_printerr("test: done\n");
		return G_SOURCE_REMOVE;
	}
	if (!test_do(s, TRUE) && waited++ < 240)        /* (a busy machine: two minutes at most) */
		return g_timeout_add(500, test_step, NULL), G_SOURCE_REMOVE;
	g_printerr("test: %s%s\n", s, waited > 240 ? ": WARNING: it isn't there" : "");
	waited = 0;
	step_at++;
	/* (the next one first: this one may open a dialog, and not come back until it's closed) */
	int slow = g_getenv("G4_BACKUPS_SLOW") ? atoi(g_getenv("G4_BACKUPS_SLOW")) : 1;
	g_timeout_add((g_str_has_prefix(s, "wait=") ? (guint)atoi(s + 5) * 1000 : 800) * (guint)MAX(slow, 1), test_step, NULL);
	test_do(s, FALSE);
	return G_SOURCE_REMOVE;
}

/* ---- starting ---- */

static void colour_fallback(void)     /* (the theme's names for colours, for when another GTK theme is in use) */
{
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		g_autofree char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		if (!g_file_test(f, G_FILE_TEST_EXISTS))
			continue;
		GtkCssProvider *p = gtk_css_provider_new();
		if (gtk_css_provider_load_from_path(p, f, NULL))
			gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
		g_object_unref(p);
		return;
	}
}

static void on_startup(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	static const GActionEntry acts[] = {
		{"run", a_run, NULL, NULL, NULL, {0}}, {"stop", a_stop, NULL, NULL, NULL, {0}}, {"verify", a_verify, NULL, NULL, NULL, {0}},
		{"disk", a_disk, NULL, NULL, NULL, {0}}, {"forget", a_forget, NULL, NULL, NULL, {0}}, {"leave-out", a_leave, NULL, NULL, NULL, {0}},
		{"restore", a_restore, NULL, NULL, NULL, {0}}, {"restore-to", a_restore_to, NULL, NULL, NULL, {0}},
		{"restore-all", a_restore_all, NULL, NULL, NULL, {0}}, {"up", a_up, NULL, NULL, NULL, {0}}, {"close", a_close, NULL, NULL, NULL, {0}},
		{"older", a_older, NULL, NULL, NULL, {0}}, {"newer", a_newer, NULL, NULL, NULL, {0}},
		{"hidden", NULL, NULL, "false", a_hidden, {0}},
	};
	gtk_window_set_default_icon_name("g4-backups");
	colour_fallback();
	GtkCssProvider *p = gtk_css_provider_new();
	gtk_css_provider_load_from_data(p, CSS, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(p);
	g_action_map_add_action_entries(G_ACTION_MAP(app), acts, G_N_ELEMENTS(acts), NULL);
	g4_menus_set(app, MENUS, G_N_ELEMENTS(MENUS));
	status = keys_parse("");
	const char *t = g_getenv("G4_BACKUPS_TEST");
	if (t) {
		steps = g_strsplit(t, ",", -1);
		g_timeout_add(800, test_step, NULL);
	}
}

static int on_command(GApplication *a, GApplicationCommandLine *cl, gpointer u)
{
	(void)u;
	GVariantDict *o = g_application_command_line_get_options_dict(cl);
	const char *path = NULL;
	if (g_variant_dict_contains(o, "offer")) {
		g_application_hold(a);
		if (!win)
			offer();
		g_application_release(a);
		return 0;
	}
	g_variant_dict_lookup(o, "versions", "^&ay", &path);
	if (path) {
		g_autoptr(GFile) f = g_application_command_line_create_file_for_arg(cl, path);
		g_autoptr(GFile) h = g_file_new_for_path(g_get_home_dir());
		g_free(versions);
		versions = g_file_get_relative_path(h, f);
		if (!versions) {
			g_application_command_line_printerr(cl, "g4-backups: only what's in the home folder is backed up\n");
			if (!win)
				return 1;
		}
		first_page = versions != NULL;
	}
	if (!win) {
		build();
		refresh();
	} else if (path) {
		dates_fill();
	}
	gtk_window_present(win);
	return 0;
}

int main(int argc, char **argv)
{
	g4_tr_init();
	g_set_prgname("g4-backups");
	g_set_application_name(_("Backups"));
	gdk_set_program_class("Backups");
	gboolean alone = g_getenv("G4_BACKUPS_NO_UNIQUE") != NULL || !(g_getenv("DBUS_SESSION_BUS_ADDRESS") || g_getenv("XDG_RUNTIME_DIR"));
	app = gtk_application_new("org.g4linux.Backups", G_APPLICATION_HANDLES_COMMAND_LINE | (alone ? G_APPLICATION_NON_UNIQUE : 0));
	static const GOptionEntry opts[] = {
		{"versions", 0, 0, G_OPTION_ARG_FILENAME, NULL, N_("Show the earlier versions of PATH"), "PATH"},
		{"offer", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Ask whether to use a disk that was just connected"), NULL},
		{NULL, 0, 0, 0, NULL, NULL, NULL},
	};
	g_application_add_main_option_entries(G_APPLICATION(app), opts);
	g_signal_connect(app, "startup", G_CALLBACK(on_startup), NULL);
	g_signal_connect(app, "command-line", G_CALLBACK(on_command), NULL);
	int r = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return r;
}
