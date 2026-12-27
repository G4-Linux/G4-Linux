/* SPDX-License-Identifier: GPL-2.0-or-later */
/* opened-again.c: a small program for opened-again.sh.   opened-again NAME WAY [FILE or WORD]
 * WAY: activate, open, command (it's told each of these when it's opened again, and shows its window), quiet (it's
 * told, and doesn't ask for its window), pushy (nobody opens it again: it asks by itself, once the file $GO is there). */
#include <gtk/gtk.h>
static GtkWidget *win;
static const char *name, *way;

static gboolean again(gpointer u)
{
	(void)u;
	if (!g_file_test(g_getenv("GO"), G_FILE_TEST_EXISTS))
		return TRUE;
	gtk_window_present(GTK_WINDOW(win));
	g_print("%s asks\n", name);
	return FALSE;
}

static void show(GtkApplication *app)
{
	gboolean fresh = !win;
	if (fresh) {
		win = gtk_application_window_new(app);
		gtk_window_set_title(GTK_WINDOW(win), name);
		gtk_window_set_default_size(GTK_WINDOW(win), 300, 200);
		gtk_widget_show_all(win);
	}
	g_print("%s %s\n", name, fresh ? "starts" : "again");
	if (fresh || strcmp(way, "quiet"))
		gtk_window_present(GTK_WINDOW(win));
	if (fresh && !strcmp(way, "pushy"))
		g_timeout_add(300, again, NULL);
}

static void on_activate(GApplication *app) { show(GTK_APPLICATION(app)); }
static void on_open(GApplication *app, GFile **f, int n, const char *hint, gpointer u) { (void)f; (void)n; (void)hint; (void)u; show(GTK_APPLICATION(app)); }
static int on_command(GApplication *app, GApplicationCommandLine *cl, gpointer u) { (void)cl; (void)u; show(GTK_APPLICATION(app)); return 0; }

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc < 3)
		return 2;
	name = argv[1];
	way = argv[2];
	g_autofree char *id = g_strconcat("org.g4linux.test.", name, NULL);
	GtkApplication *app = gtk_application_new(id, !strcmp(way, "open") ? G_APPLICATION_HANDLES_OPEN :
						      !strcmp(way, "command") ? G_APPLICATION_HANDLES_COMMAND_LINE : (GApplicationFlags)0);
	g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
	g_signal_connect(app, "open", G_CALLBACK(on_open), NULL);
	g_signal_connect(app, "command-line", G_CALLBACK(on_command), NULL);
	argv[2] = argv[0];
	return g_application_run(G_APPLICATION(app), argc - 2, argv + 2);
}
