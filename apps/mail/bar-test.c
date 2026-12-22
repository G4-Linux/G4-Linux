/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mail's invitation bar, on a screen, with the real g4-calendar (from PATH) and nothing sent: what it says, and what each
 * button does. scripts/tests/mail-invite.sh runs it in a scratch home. */
#include "mail.h"
#include <string.h>

GPtrArray *accounts;
GtkWindow *main_window;
static int passed, failed, sent, dialogs;
static GBytes *last;
static char *last_to;
static gboolean refuse;

GQuark mail_error_quark(void) { return g_quark_from_static_string("mail"); }

Account *account_by_id(const char *id)
{
	for (guint i = 0; id && i < accounts->len; i++)
		if (!strcmp(((Account *)accounts->pdata[i])->id, id))
			return accounts->pdata[i];
	return NULL;
}

gboolean sync_send(Account *a, GPtrArray *rcpts, GBytes *msg, gint64 orig, int flag)
{
	(void)a; (void)orig; (void)flag;
	if (refuse)
		return FALSE;
	sent++;
	g_clear_pointer(&last, g_bytes_unref);
	last = g_bytes_ref(msg);
	g_free(last_to);
	last_to = rcpts->len == 1 ? g_strdup(rcpts->pdata[0]) : NULL;
	return TRUE;
}

GtkWidget *message_dialog(GtkWindow *w, GtkMessageType t, const char *a, const char *b)
{
	(void)w; (void)t;
	dialogs++;
	printf("  said: %s %s\n", a, b ? b : "");
	return NULL;
}

static void check(gboolean ok, const char *what)
{
	ok ? passed++ : failed++;
	if (!ok)
		printf("FAIL %s\n", what);
}

static void words_in(GtkWidget *w, GString *s)
{
	if (!gtk_widget_get_visible(w))
		return;
	if (GTK_IS_LABEL(w))
		g_string_append_printf(s, "%s|", gtk_label_get_text(GTK_LABEL(w)));
	else if (GTK_IS_BUTTON(w))
		g_string_append_printf(s, "[%s%s]|", gtk_button_get_label(GTK_BUTTON(w)), gtk_widget_is_sensitive(w) ? "" : " off");
	else if (GTK_IS_CONTAINER(w)) {
		GList *l = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *k = l; k; k = k->next)
			words_in(k->data, s);
		g_list_free(l);
	}
}

static Invite *bar;
static char *seen;

/* Waits until the bar has PART in it (NULL: until it's still); FALSE after 20 s. */
static gboolean shows(const char *part)
{
	for (int i = 0; i < (part ? 1000 : 50); i++) {
		while (g_main_context_iteration(NULL, FALSE))
			;
		GString *s = g_string_new(NULL);
		words_in(invite_widget(bar), s);
		g_free(seen);
		seen = g_string_free(s, FALSE);
		if (part && strstr(seen, part))
			return TRUE;
		g_usleep(20000);
	}
	if (part)
		printf("  no “%s” in: %s\n", part, seen);
	return !part;
}

static GtkWidget *find(GtkWidget *w, const char *label)
{
	if (GTK_IS_BUTTON(w))
		return !strcmp(gtk_button_get_label(GTK_BUTTON(w)), label) ? w : NULL;
	GtkWidget *f = NULL;
	if (GTK_IS_CONTAINER(w)) {
		GList *l = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *k = l; k && !f; k = k->next)
			f = find(k->data, label);
		g_list_free(l);
	}
	return f;
}

static void press(const char *label)
{
	GtkWidget *b = find(invite_widget(bar), label);
	check(b != NULL, label);
	if (b)
		gtk_button_clicked(GTK_BUTTON(b));
}

static Message *open_file(const char *dir, const char *name, const char *from)
{
	static gint64 id;
	char *p = g_build_filename(dir, name, NULL), *d = NULL;
	gsize n = 0;
	if (!g_file_get_contents(p, &d, &n, NULL))
		g_error("no %s", p);
	GBytes *b = g_bytes_new_take(d, n);
	Message *m = mime_parse(b);
	Msg row = {.id = ++id, .from_addr = (char *)from};
	invite_show(bar, m, &row, "one");
	g_bytes_unref(b);
	g_free(p);
	return m;
}

static gboolean sent_has(const char *what)
{
	if (!last)
		return FALSE;
	Message *m = mime_parse(last);
	const Part *c = m->root->kids && m->root->kids->len == 2 ? m->root->kids->pdata[1] : NULL;
	char *t = c ? mime_part_text(c) : NULL;
	gboolean ok = t && strstr(t, what);
	g_free(t);
	mime_free(m);
	return ok;
}

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	const char *d = argv[1];
	accounts = g_ptr_array_new();
	Account a = {.id = (char *)"one", .name = (char *)"Aroha Rāwiri", .email = (char *)"aroha@g4test.nz", .enabled = TRUE};
	g_ptr_array_add(accounts, &a);
	GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	bar = invite_new();
	gtk_container_add(GTK_CONTAINER(w), invite_widget(bar));
	gtk_widget_show(w);
	main_window = GTK_WINDOW(w);
	const char *mere = "mere@example.org";

	open_file(d, "dinner.eml", mere);
	check(shows("[Accept]|[Maybe]|[Decline]") && strstr(seen, "Dinner|") && strstr(seen, "(mere@example.org)"), "an invitation");
	shows(NULL);
	check(!sent, "nothing's sent by looking");
	press("Accept");
	check(shows("You’ve accepted.") && strstr(seen, "[Accept off]") && strstr(seen, "[Show]"), "accepted");
	check(sent == 1 && !g_strcmp0(last_to, mere) && sent_has("PARTSTAT=ACCEPTED"), "one answer, to the organizer");
	press("Maybe");
	check(shows("You’ve said maybe.") && sent == 2 && sent_has("PARTSTAT=TENTATIVE"), "changed to maybe");
	press("Decline");
	check(shows("It isn’t in your calendars.") && sent == 3 && sent_has("PARTSTAT=DECLINED"), "declined");
	refuse = TRUE;
	press("Accept");
	check(shows("You’ve accepted.") && dialogs == 1, "said when it can't be sent");
	refuse = FALSE;

	open_file(d, "stranger.eml", "s@example.com");
	check(shows("from somebody else") && !strchr(seen, '[') && strstr(seen, "(s@example.com)"), "a stranger can't change it");
	open_file(d, "cancel.eml", mere);
	check(shows("[Remove from Calendar]"), "cancelled");
	press("Remove from Calendar");
	check(shows("It isn’t in your calendars.") && sent == 3, "removed, and nobody's told");
	open_file(d, "fair.eml", mere);
	check(shows("[Add to Calendar]"), "a plain event");
	press("Add to Calendar");
	check(shows("[Show]") && !strstr(seen, "[Add") && sent == 3, "added");

	/* another message while the first is being answered; a message without one; the bar goes */
	open_file(d, "dinner.eml", mere);
	shows("[Accept]");
	press("Accept");
	open_file(d, "plain.eml", mere);
	shows(NULL);
	check(!*seen && sent == 4, "sent, though another message is shown, and no bar on that");
	for (int i = 0; i < 20; i++)
		open_file(d, i % 2 ? "plain.eml" : "dinner.eml", mere);
	shows(NULL);
	check(!*seen, "quickly through many");
	g_setenv("PATH", "/nowhere", TRUE);
	open_file(d, "dinner.eml", mere);
	shows(NULL);
	check(!*seen, "no Calendar, no bar");
	printf("mail-invite: %d passed, %d failed\n", passed, failed);
	return failed != 0;
}
