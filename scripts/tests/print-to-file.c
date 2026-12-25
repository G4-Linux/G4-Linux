/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Print to File through a program's own g4print.h (print-to-file.sh builds it with each), and GTK's own dialog: opened,
 * Print to File chosen in it, and Print pressed. Is the PDF there, in the folder and by the name it should be? */
#include <glib/gstdio.h>
#include <gtk/gtk.h>
#include <gtk/gtkunixprint.h>
#include <string.h>

static GtkPrintOperationResult to_file(GtkPrintOperation *op, GtkWindow *parent, GError **e);
static int told(GtkDialog *d);
#define gtk_print_operation_run(op, action, parent, e) to_file(op, parent, e)
#define gtk_dialog_run(d) told(d)
#include "g4print.h"
#undef gtk_print_operation_run
#undef gtk_dialog_run

static const char *chosen;      /* the address "chosen in the dialog", for the next one */
static int bad;

/* (from a source of its own: GTK may ask something more before this returns, and press() answers that too) */
static gboolean print_it(gpointer dialog)
{
	gtk_dialog_response(dialog, GTK_RESPONSE_OK);
	return G_SOURCE_REMOVE;
}

/* The dialog, once it has found its printer: Print. And if GTK asks whether to write over a file: yes, which is wrong. */
static gboolean press(gpointer u)
{
	(void)u;
	g_autoptr(GList) all = gtk_window_list_toplevels();
	for (GList *l = all; l; l = l->next) {
		if (!gtk_widget_get_mapped(l->data))
			continue;
		if (GTK_IS_MESSAGE_DIALOG(l->data)) {
			g_autofree char *t = NULL;
			g_object_get(l->data, "text", &t, NULL);
			g_print("   FAILED: GTK asks: %s\n", t);
			bad++;
			gtk_dialog_response(l->data, GTK_RESPONSE_ACCEPT);
			return G_SOURCE_CONTINUE;
		}
		if (GTK_IS_PRINT_UNIX_DIALOG(l->data) && !g_object_get_data(l->data, "pressed") &&
		    gtk_print_unix_dialog_get_selected_printer(l->data)) {
			g_object_set_data(l->data, "pressed", l->data);
			g_idle_add(print_it, l->data);
			return G_SOURCE_CONTINUE;
		}
	}
	return G_SOURCE_CONTINUE;
}

static GtkPrintOperationResult to_file(GtkPrintOperation *op, GtkWindow *parent, GError **e)
{
	GtkPrintSettings *s = gtk_print_operation_get_print_settings(op);
	gtk_print_settings_set_printer(s, "Print to File");
	if (chosen)
		gtk_print_settings_set(s, GTK_PRINT_SETTINGS_OUTPUT_URI, chosen);
	guint id = g_timeout_add(100, press, NULL);
	GtkPrintOperationResult r = gtk_print_operation_run(op, GTK_PRINT_OPERATION_ACTION_PRINT_DIALOG, parent, e);
	g_source_remove(id);
	if (r != GTK_PRINT_OPERATION_RESULT_APPLY)
		g_print("   it ended with %d\n", r);
	return r;
}

/* The program's message that it couldn't be printed: nobody's here to answer it */
static int told(GtkDialog *d)
{
	g_autofree char *t = NULL, *why = NULL;
	g_object_get(d, "text", &t, "secondary-text", &why, NULL);
	g_print("   it says: %s %s\n", t, why);
	return GTK_RESPONSE_OK;
}

static void want(const char *what, const char *dir, const char *name)
{
	g_autofree char *f = g_build_filename(dir, name, NULL), *t = NULL;
	gsize n = 0;
	gboolean ok = g_file_get_contents(f, &t, &n, NULL) && n > 500 && !memcmp(t, "%PDF-", 5);
	g_print("   %s: %s: %s\n", ok ? "ok" : "FAILED", what, name);
	bad += !ok;
}

/* Nothing in a folder but these */
static void count(const char *dir, guint n)
{
	GDir *d = g_dir_open(dir, 0, NULL);
	guint found = 0;
	while (d && g_dir_read_name(d))
		found++;
	if (d)
		g_dir_close(d);
	if (found != n) {
		g_print("   FAILED: %u files in %s, not %u\n", found, dir, n);
		bad++;
	}
}

int main(int argc, char **argv)
{
	if (argc < 4 || !gtk_init_check(NULL, NULL))
		return 2;
	/* (no printers but the file: looking for others takes a print server, and as long as it likes) */
	g_object_set(gtk_settings_get_default(), "gtk-print-backends", "file", NULL);
	const char *docs = argv[1], *other = argv[2], *home = argv[3];
	g4_print_markup(NULL, "First letter.txt", "Kia ora");
	want("a first document, in Documents", docs, "First letter.pdf");
	g4_print_markup(NULL, "Costs 50% #1: naïve/draft.md", "Kia ora");
	want("the next, by its own name", docs, "Costs 50% #1: naïve-draft.pdf");
	count(docs, 2);
	/* (a letter's subject can be of any length, and a file's name can't: cut between two letters) */
	g_autoptr(GString) subject = g_string_new("x"), cut = g_string_new("x");
	for (int i = 0; i < 300; i++)
		g_string_append(subject, "ō");
	for (int i = 0; i < 99; i++)
		g_string_append(cut, "ō");
	g_string_append(cut, ".pdf");
	g4_print_markup(NULL, subject->str, "Kia ora");
	want("a very long name, cut", docs, cut->str);
	count(docs, 3);
	g_autofree char *f = g_build_filename(other, "By another name.pdf", NULL), *uri = g_filename_to_uri(f, NULL, NULL);
	chosen = uri;
	g4_print_markup(NULL, "Third.txt", "Kia ora");
	chosen = NULL;
	want("one given a folder and a name", other, "By another name.pdf");
	g4_print_markup(NULL, "Fourth.txt", "Kia ora");
	want("the one after it, in that folder too", other, "Fourth.pdf");
	count(docs, 3);
	count(other, 2);
	/* That folder gone (a disk taken out), then no Documents either */
	g_autofree char *away = g_strconcat(other, "-away", NULL), *gone = g_strconcat(docs, "-away", NULL);
	if (g_rename(other, away))
		return 2;
	g4_print_markup(NULL, "Fifth.txt", "Kia ora");
	want("that folder gone: Documents", docs, "Fifth.pdf");
	if (g_rename(docs, gone))
		return 2;
	g4_print_markup(NULL, "Sixth.txt", "Kia ora");
	want("no Documents: the home folder", home, "Sixth.pdf");
	return bad != 0;
}
