/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mail itself with nobody at it: its own main(), a store made here and a server that can't be reached; its buttons are pressed and its
 * sheets answered as a person would. Run by scripts/tests/mail-windows.sh, a scenario at a time (they're at the end). */
#include "mail.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int mail_main(int argc, char **argv);       /* (main.c, built with -Dmain=mail_main) */

#define DONE (-1)
#define ENDS (-2)       /* (Mail is ending by itself: the rest is looked at then) */

static int fails;

static void check(gboolean ok, const char *what)
{
	printf("  %s %s\n", ok ? "PASS" : "FAIL", what);
	fflush(stdout);
	fails += !ok;
}

/* ---- What's there when Mail starts ---- */

static const char PLAIN[] =
	"From: Mere Ngata <mere@example.org>\r\nTo: ana@g4test.nz\r\nSubject: Kia ora\r\nDate: Mon, 21 Dec 2026 09:00:00 +1300\r\n"
	"Message-ID: <plain1@example.org>\r\nContent-Type: text/plain; charset=utf-8\r\n\r\nThe words of the message.\r\n";

static void sql(sqlite3 *db, const char *q)
{
	char *e = NULL;
	if (sqlite3_exec(db, q, NULL, NULL, &e) != SQLITE_OK)
		g_error("%s: %s", q, e);
}

static int count(const char *q)
{
	sqlite3_stmt *s = NULL;
	sqlite3 *db = ui_db ? ui_db : store_open();
	int n = sqlite3_prepare_v2(db, q, -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int(s, 0) : -1;
	sqlite3_finalize(s);
	return n;
}

static void a_message(sqlite3 *db, int id, const char *subject, const char *raw)
{
	sqlite3_stmt *s = NULL;
	char *q = g_strdup_printf("INSERT INTO msgs(id, folder, uid, flags, date, size, from_name, from_addr, subject, msgid, thread) VALUES(%d, 1, %d, 1,"
				  " 1797800000, 100, 'Mere Ngata', 'mere@example.org', '%s', '<%d@example.org>', %d)", id, id, subject, id, id);
	sql(db, q);
	g_free(q);
	sqlite3_prepare_v2(db, "INSERT INTO bodies(msg, raw, at) VALUES(?, ?, 1797800000)", -1, &s, NULL);
	sqlite3_bind_int(s, 1, id);
	sqlite3_bind_blob(s, 2, raw, (int)strlen(raw), SQLITE_STATIC);
	if (sqlite3_step(s) != SQLITE_DONE)
		g_error("a message: %s", sqlite3_errmsg(db));
	sqlite3_finalize(s);
}

static void seed(void)
{
	char *p = g_build_filename(dir_config(), "accounts.conf", NULL);
	GString *t = g_string_new(NULL);
	static const char *const who[] = {"Ana", "Bo"};
	for (int i = 0; i < 2; i++)
		g_string_append_printf(t, "[Account a%d]\nDescription=%s\nName=%s\nEmail=%s@g4test.nz\nIncomingServer=127.0.0.1\nIncomingPort=1\n"
				       "IncomingUser=x\nOutgoingServer=127.0.0.1\nOutgoingPort=1\nOutgoingUser=x\nEnabled=true\nSignature=from %s\n",
				       i + 1, who[i], who[i], i ? "bo" : "ana", who[i]);
	g_file_set_contents(p, t->str, -1, NULL);
	g_string_free(t, TRUE);
	g_free(p);
	sqlite3 *db = store_open();
	sql(db, "INSERT INTO folders(id, account, path, name, delim, role, uidvalidity, uidnext, total) VALUES"
		"(1,'a1','INBOX','Inbox','/',1,7,10,2),(2,'a1','Drafts','Drafts','/',2,7,10,0),(3,'a1','Sent','Sent','/',3,7,10,0),"
		"(4,'a1','Trash','Trash','/',5,7,10,0),(5,'a2','INBOX','Inbox','/',1,7,10,0),(6,'a2','Drafts','Drafts','/',2,7,10,0)");
	a_message(db, 1, "Kia ora", PLAIN);
	store_close(db);
}

/* ---- What's on the screen, and pressing it ---- */

static void collect(GtkWidget *w, gpointer all)
{
	g_ptr_array_add(all, w);
	if (GTK_IS_CONTAINER(w))
		gtk_container_forall(GTK_CONTAINER(w), collect, all);
}

static GPtrArray *all_in(void *w)
{
	GPtrArray *all = g_ptr_array_new();
	if (w)
		collect(w, all);
	return all;
}

/* The newest sheet (N: how many there are). */
static GtkWidget *sheet_n(int *n)
{
	GtkWidget *d = NULL;
	GList *l = gtk_window_list_toplevels();
	*n = 0;
	for (GList *k = l; k; k = k->next)
		if (GTK_IS_DIALOG(k->data) && gtk_widget_get_visible(k->data)) {
			d = k->data;
			(*n)++;
		}
	g_list_free(l);
	return d;
}

static GtkWidget *sheet(void)
{
	int n;
	return sheet_n(&n);
}

static gboolean says(void *w, const char *words)
{
	GPtrArray *all = all_in(w);
	gboolean yes = FALSE;
	for (guint i = 0; i < all->len; i++)
		if (GTK_IS_LABEL(all->pdata[i]) && strstr(gtk_label_get_text(all->pdata[i]), words))
			yes = TRUE;
	g_ptr_array_free(all, TRUE);
	return yes;
}

static gboolean answer_now(gpointer d)
{
	gtk_dialog_response(d, GPOINTER_TO_INT(g_object_steal_data(d, "answer")));
	g_object_unref(d);
	return G_SOURCE_REMOVE;
}

/* (these come back at once: what's pressed may run a sheet of its own) */
static void answer(GtkWidget *d, int r)
{
	g_object_set_data(G_OBJECT(d), "answer", GINT_TO_POINTER(r));
	g_idle_add(answer_now, g_object_ref(d));
}

static gboolean press_now(gpointer b)
{
	gtk_button_clicked(b);
	g_object_unref(b);
	return G_SOURCE_REMOVE;
}

static gboolean press(void *in, const char *label)
{
	GPtrArray *all = all_in(in);
	GtkWidget *b = NULL;
	for (guint i = 0; i < all->len && !b; i++)
		if (GTK_IS_BUTTON(all->pdata[i]) && !g_strcmp0(gtk_button_get_label(all->pdata[i]), label) && gtk_widget_get_sensitive(all->pdata[i]))
			b = all->pdata[i];
	g_ptr_array_free(all, TRUE);
	if (b)
		g_idle_add(press_now, g_object_ref(b));
	return b != NULL;
}

/* The first window that's this kind of thing. */
static GtkWidget *window_with(const char *action, const char *label)
{
	GtkWidget *w = NULL;
	GList *l = gtk_window_list_toplevels();
	for (GList *k = l; k; k = k->next)
		if (!GTK_IS_DIALOG(k->data) && gtk_widget_get_visible(k->data) &&
		    (action ? G_IS_ACTION_MAP(k->data) && g_action_map_lookup_action(k->data, action) : says(k->data, label)))
			w = k->data;
	g_list_free(l);
	return w;
}

static GtkWidget *prefs(void) { return window_with(NULL, "Signatures"); }

static void send_something(void)
{
	static const char m[] = "From: ana@g4test.nz\r\nTo: someone@example.org\r\nSubject: The offer\r\nMessage-ID: <offer@g4test.nz>\r\n"
				"Date: Tue, 22 Dec 2026 10:00:00 +1300\r\nContent-Type: text/plain; charset=utf-8\r\n\r\nWe accept.\r\n";
	GPtrArray *r = g_ptr_array_new();
	g_ptr_array_add(r, (gpointer)"someone@example.org");
	GBytes *b = g_bytes_new_static(m, strlen(m));
	check(sync_send(accounts->pdata[0], r, b, 0, 0), "a message to send, and no network");
	g_bytes_unref(b);
	g_ptr_array_free(r, TRUE);
}

#define TO_SEND "SELECT COUNT(*) FROM ops WHERE kind=5"

/* ---- The scenarios: each is given its step every little while, and says which is next ---- */

static int s_remove(int n)
{
	GtkWidget *d = sheet();
	switch (n) {
	case 0:
		send_something();
		prefs_show(1);
		return 1;
	case 1:
		return press(prefs(), "−") ? 2 : 1;
	case 2:
		if (!d)
			return 2;
		check(says(d, "One message is only on this computer"), "removing an account says what's nowhere else");
		answer(d, GTK_RESPONSE_CANCEL);
		return 3;
	case 3:
		if (d)
			return 3;
		check(accounts->len == 2 && count(TO_SEND) == 1, "Cancel keeps both");
		sql(ui_db, "DELETE FROM ops; DELETE FROM msgs WHERE uid >= 4026531840");
		return press(prefs(), "−") ? 4 : 3;
	case 4:
		if (!d)
			return 4;
		check(!says(d, "only on this computer"), "nothing waiting: nothing said of it");
		answer(d, GTK_RESPONSE_OK);
		return 5;
	case 5:
		if (accounts->len != 1)
			return 5;
		check(count("SELECT COUNT(*) FROM folders WHERE account='a1'") == 0, "then it's removed");
	}
	return DONE;
}

static const struct {
	const char *name;
	int (*go)(int step);
	void (*after)(void);
} SCENARIOS[] = {
	{"remove", s_remove, NULL},
};
static guint now;

static gboolean tick(gpointer u)
{
	static int step, same;
	(void)u;
	if (!ui_db || (!main_window && !step))
		return G_SOURCE_CONTINUE;
	if (++same > 400) {
		printf("  FAIL step %d: nothing came of it in 20 seconds\n", step);
		fflush(stdout);
		_exit(1);
	}
	if (step == ENDS)
		return G_SOURCE_CONTINUE;
	int next = SCENARIOS[now].go(step);
	if (next == DONE) {
		fflush(stdout);
		_exit(fails != 0);
	}
	if (next != step)
		same = 0;
	step = next;
	return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
	for (now = 0; argc > 1 && now < G_N_ELEMENTS(SCENARIOS) && strcmp(SCENARIOS[now].name, argv[1]); now++)
		;
	if (argc < 2 || now == G_N_ELEMENTS(SCENARIOS)) {
		for (guint i = 0; i < G_N_ELEMENTS(SCENARIOS); i++)
			puts(SCENARIOS[i].name);
		return 2;
	}
	printf("%s\n", argv[1]);
	seed();
	g_timeout_add(50, tick, NULL);
	argv[1] = NULL;
	mail_main(1, argv);
	ui_db = NULL;
	if (SCENARIOS[now].after)
		SCENARIOS[now].after();
	else
		check(FALSE, "Mail ended too soon");
	return fails != 0;
}
