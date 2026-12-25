/* SPDX-License-Identifier: GPL-2.0-or-later
 * Mail's letters when the process that shows them ends: its module (g4-mail-web.so) loaded as
 * Mail loads it, a letter shown, that process ended, and the module must ask for the letter's
 * text; the next letter must be shown again. And each such process must be marked to go first
 * when the memory is all used. On a virtual screen in the build VM:
 *
 *   make -C apps/mail g4-mail-web.so
 *   cc -Iapps/mail -o /tmp/ended scripts/tests/mail-letter-ended.c $(pkg-config --cflags --libs gtk+-3.0 gmodule-2.0)
 *   xvfb-run -a dbus-run-session /tmp/ended apps/mail/g4-mail-web.so
 */
#include "web.h"
#include "g4pages.h"
#include <gmodule.h>
#include <signal.h>

static int asked;
static void *no_picture(gpointer v, const char *id, gsize *n, char **mime) { return NULL; }
static void no_link(GtkWidget *w, const char *uri) { }
static void as_text(gpointer v) { asked++; }

/* The page process below this one (its oom_score_adj in *mark), or 0. */
static int page(int *mark)
{
	GDir *d = g_dir_open("/proc", 0, NULL);
	const char *n;
	int found = 0;
	while ((n = g_dir_read_name(d))) {
		char comm[17], other[17];
		int pid = atoi(n), up = pid > 0 ? g4_pages_parent(pid, comm) : 0;
		if (!up || strcmp(comm, "WebKitWebProces"))
			continue;
		while (up > 1 && up != (int)getpid())
			up = g4_pages_parent(up, other);
		if (up != (int)getpid())
			continue;
		g_autofree char *p = g_strdup_printf("/proc/%d/oom_score_adj", pid), *s = NULL;
		*mark = g_file_get_contents(p, &s, NULL, NULL) ? atoi(s) : -1;
		found = pid;
	}
	g_dir_close(d);
	return found;
}

static gboolean tick(gpointer u) { return G_SOURCE_CONTINUE; }
static int bad;
static void check(gboolean ok, const char *what) { printf("%s: %s\n", ok ? "ok" : "BAD", what); bad += !ok; }

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	GModule *m = g_module_open(argv[1], G_MODULE_BIND_LOCAL);
	const MailWebApi *api = NULL;
	if (!m || !g_module_symbol(m, "mail_web_api", (gpointer *)&api)) {
		fprintf(stderr, "%s\n", g_module_error());
		return 2;
	}
	GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL), *s = gtk_stack_new();
	gtk_container_add(GTK_CONTAINER(w), s);
	gtk_window_set_default_size(GTK_WINDOW(w), 500, 400);
	gtk_widget_show_all(w);
	MailWebHooks hooks = {(gpointer)no_picture, (gpointer)no_link, as_text};
	MailWeb *web = api->create(GTK_STACK(s), &hooks, NULL);
	g_timeout_add(100, tick, NULL);
	for (int letter = 1; letter <= 2; letter++) {
		int mark = 0, pid = 0;
		api->load(web, "<p>A letter</p>", FALSE);
		for (gint64 end = g_get_monotonic_time() + 60 * G_USEC_PER_SEC; mark != G4_PAGES_FIRST && g_get_monotonic_time() < end;) {
			gtk_main_iteration();
			pid = page(&mark);
		}
		check(pid > 0, letter == 1 ? "a process shows the letter" : "a new one shows the next letter");
		check(mark == G4_PAGES_FIRST, "it's marked to go first");
		asked = 0;
		if (pid)
			kill(pid, SIGKILL);
		for (gint64 end = g_get_monotonic_time() + 30 * G_USEC_PER_SEC; !asked && g_get_monotonic_time() < end;)
			gtk_main_iteration();
		check(asked == 1, "it was ended, and Mail is asked for the letter's text");
	}
	printf("%d faults\n", bad);
	return bad > 0;
}
