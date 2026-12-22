
#include "g4tr.h"/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * backup.h: Backups in the menu bar: a disk with an arrow onto it while a backup is under
 * way, or with an exclamation mark when something needs looking at; otherwise not there.
 * Its menu says which, and opens Backups.
 *
 * g4-backup leaves word in /run/g4-backup/desktop: "active" (its PID) while it works,
 * "attention" with a sentence, and "offer" when a disk has been plugged in and none is in
 * use, for g4-backups --offer to ask about. The kernel tells of a change there (inotify):
 * nothing wakes up while nothing happens.
 *
 * Included by g4-shell.c after the menus' helpers; backup_bar_item() adds the item.
 */
#ifndef BACKUP_DESK
#define BACKUP_DESK "/run/g4-backup/desktop"
#endif

static GtkWidget *backup_item, *backup_area;
static pid_t backup_pid;               /* the backup under way, or 0 */
static char *backup_text;              /* what needs looking at, or NULL */
static guint backup_soon;

/* KEY's value in one of g4-backup's files, as a line of text (it writes \ooo for what
 * isn't printable). */
static char *backup_value(const char *file, const char *key)
{
	g_autofree char *t = NULL;
	if (!g_file_get_contents(file, &t, NULL, NULL))
		return NULL;
	g_auto(GStrv) lines = g_strsplit(t, "\n", -1);
	size_t n = strlen(key);
	for (char **l = lines; *l; l++)
		if (!strncmp(*l, key, n) && (*l)[n] == '=') {
			g_autofree char *v = g_strcompress(*l + n + 1);
			return g_strstrip(g_strdelimit(g_utf8_make_valid(v, -1), "\r\n\t", ' '));
		}
	return NULL;
}

static gboolean backup_running(void) { return backup_pid > 0 && (kill(backup_pid, 0) == 0 || errno == EPERM); }

static gboolean backup_show(gpointer u)
{
	(void)u;
	backup_soon = 0;
	g_autofree char *pid = backup_value(BACKUP_DESK "/active", "pid");
	backup_pid = pid ? atoi(pid) : 0;
	if (!backup_running())
		backup_pid = 0;
	g_free(backup_text);
	backup_text = backup_value(BACKUP_DESK "/attention", "text");
	if (backup_text && !*backup_text)
		g_clear_pointer(&backup_text, g_free);
	gtk_widget_set_visible(backup_item, backup_pid || backup_text);
	gtk_widget_queue_draw(backup_area);
	return G_SOURCE_REMOVE;
}

/* With the clock's tick, and only during a backup: one that was killed can't say it ended. */
static void backup_tick(void)
{
	if (backup_pid && !backup_running())
		backup_show(NULL);
}

static void on_backup_changed(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent e, gpointer u)
{
	(void)m; (void)o; (void)u;
	g_autofree char *n = g_file_get_basename(f);
	if (!strcmp(n, "offer") && e == G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
		run("g4-backups --offer");
	if (!backup_soon)                      /* (a few events for each file written: read once) */
		backup_soon = g_timeout_add(200, backup_show, NULL);
}

static gboolean draw_backup(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	double y = floor(gtk_widget_get_allocated_height(w) / 2.);
	ink(w, cr, 1);
	cairo_set_line_width(cr, 1.5);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_move_to(cr, 4.5, y + .75);              /* the disk: a tray */
	cairo_line_to(cr, 1.75, y + .75);
	cairo_line_to(cr, 1.75, y + 6.75);
	cairo_line_to(cr, 16.25, y + 6.75);
	cairo_line_to(cr, 16.25, y + .75);
	cairo_line_to(cr, 13.5, y + .75);
	if (backup_pid) {                             /* an arrow into it */
		cairo_move_to(cr, 9, y - 7);
		cairo_line_to(cr, 9, y + 3);
		cairo_move_to(cr, 6, y);
		cairo_line_to(cr, 9, y + 3);
		cairo_line_to(cr, 12, y);
		cairo_stroke(cr);
		return TRUE;
	}
	cairo_stroke(cr);                             /* or an exclamation mark */
	cairo_set_line_width(cr, 2);
	cairo_move_to(cr, 9, y - 7);
	cairo_line_to(cr, 9, y - 1);
	cairo_stroke(cr);
	cairo_arc(cr, 9, y + 2.75, 1.3, 0, 2 * G_PI);
	cairo_fill(cr);
	return TRUE;
}

static void on_backup_menu(GtkWidget *menu, gpointer u)
{
	(void)u;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	/* (What needs looking at is an item like the others, to be read: disabled ones are
	 * faint, more so in Dark. It opens Backups.) */
	GtkWidget *say = menu_add(menu, backup_pid ? _("Backing Up…") : backup_text ? backup_text : "", G_CALLBACK(on_run), "g4-backups");
	GtkWidget *words = gtk_bin_get_child(GTK_BIN(say));
	gtk_label_set_line_wrap(GTK_LABEL(words), TRUE);      /* (a sentence: not one line across the screen) */
	gtk_label_set_max_width_chars(GTK_LABEL(words), 42);
	gtk_widget_set_sensitive(say, !backup_pid);
	menu_line(menu);
	if (backup_pid)
		menu_add(menu, _("Stop This Backup"), G_CALLBACK(on_run), "pkexec /usr/bin/g4-backup stop");
	else
		menu_add(menu, _("Back Up Now"), G_CALLBACK(on_run), "pkexec /usr/bin/g4-backup run");
	menu_add(menu, _("Open Backups…"), G_CALLBACK(on_run), "g4-backups");
	gtk_widget_show_all(menu);
}

static void backup_bar_item(GtkWidget *right)
{
	GtkWidget *menu = gtk_menu_new();
	g_signal_connect(menu, "show", G_CALLBACK(on_backup_menu), NULL);
	menu_add(menu, _("Backups"), NULL, NULL);
	style_menu(menu);
	backup_area = drawing(18, G_CALLBACK(draw_backup));
	backup_item = bar_item(right, backup_area, menu);
	gtk_widget_show_all(backup_item);
	gtk_widget_set_no_show_all(backup_item, TRUE);
	gtk_widget_hide(backup_item);
	/* Made as the Mac starts, where Backups is installed. (Not there: not watched, as GLib
	 * looks for a missing folder every four seconds, for ever.) */
	if (!g_file_test(BACKUP_DESK, G_FILE_TEST_IS_DIR))
		return;
	g_autoptr(GFile) d = g_file_new_for_path(BACKUP_DESK);
	GFileMonitor *watch = g_file_monitor_directory(d, G_FILE_MONITOR_NONE, NULL, NULL);
	if (watch)                             /* (kept as long as the menu bar) */
		g_signal_connect(watch, "changed", G_CALLBACK(on_backup_changed), NULL);
	if (g_file_test(BACKUP_DESK "/offer", G_FILE_TEST_EXISTS))     /* (plugged in before logging in) */
		run("g4-backups --offer");
	backup_show(NULL);
}
