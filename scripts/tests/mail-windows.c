/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mail itself with nobody at it: its own main(), a store made here and a server that can't be reached; its buttons are pressed and its
 * sheets answered as a person would. Run by scripts/tests/mail-windows.sh, a scenario at a time (they're at the end). */
#include "mail.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <glib-unix.h>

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

static const char INVITE[] =
	"From: Mere Ngata <mere@example.org>\r\nTo: ana@g4test.nz\r\nSubject: Dinner\r\nDate: Mon, 21 Dec 2026 10:00:00 +1300\r\n"
	"Message-ID: <invite1@example.org>\r\nMIME-Version: 1.0\r\nContent-Type: text/calendar; method=REQUEST; charset=utf-8\r\n\r\n"
	"BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//x//y//EN\r\nMETHOD:REQUEST\r\nBEGIN:VEVENT\r\nUID:dinner-1\r\nDTSTAMP:20261221T000000Z\r\n"
	"DTSTART:20270110T060000Z\r\nDTEND:20270110T080000Z\r\nSUMMARY:Dinner\r\nORGANIZER;CN=Mere Ngata:mailto:mere@example.org\r\n"
	"ATTENDEE;PARTSTAT=NEEDS-ACTION;RSVP=TRUE:mailto:ana@g4test.nz\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";

static const char ATTACHED[] =
	"From: Mere Ngata <mere@example.org>\r\nTo: ana@g4test.nz\r\nSubject: Minutes\r\nDate: Mon, 21 Dec 2026 11:00:00 +1300\r\n"
	"Message-ID: <minutes1@example.org>\r\nMIME-Version: 1.0\r\nContent-Type: multipart/mixed; boundary=b\r\n\r\n"
	"--b\r\nContent-Type: text/plain; charset=utf-8\r\n\r\nThe words of the message.\r\n"
	"--b\r\nContent-Type: text/x-minutes; name=minutes.txt\r\nContent-Disposition: attachment; filename=minutes.txt\r\n\r\nAgreed.\r\n--b--\r\n";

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
	a_message(db, 2, "Dinner", INVITE);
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

/* The line at the foot of the sidebar says WORDS, with the sign for a problem before it. */
static gboolean warns(const char *words)
{
	GPtrArray *all = all_in(main_window);
	gboolean yes = FALSE;
	for (guint i = 1; i < all->len; i++)    /* (the sign is packed just before the label) */
		yes |= GTK_IS_LABEL(all->pdata[i]) && strstr(gtk_label_get_text(all->pdata[i]), words) && !GTK_IS_LABEL(all->pdata[i - 1]) &&
		       !GTK_IS_CONTAINER(all->pdata[i - 1]) && gtk_widget_get_mapped(all->pdata[i - 1]);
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
static GtkWidget *letter(void) { return window_with("send", NULL); }

static gboolean act_now(gpointer w)
{
	g_action_group_activate_action(w, g_object_steal_data(w, "act"), NULL);
	g_object_unref(w);
	return G_SOURCE_REMOVE;
}

/* A window's action, as the menu bar asks for it: whatever is in front. */
static void menu(void *w, const char *action)
{
	g_object_set_data(w, "act", (gpointer)action);
	g_idle_add(act_now, g_object_ref(w));
}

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

/* What g4-calendar's stand-in has done. */
static gboolean said_to(const char *what)
{
	char *p = g_build_filename(g_get_home_dir(), "calendar.log", NULL), *t = NULL;
	g_file_get_contents(p, &t, NULL, NULL);
	gboolean yes = t && strstr(t, what);
	g_free(t);
	g_free(p);
	return yes;
}

/* Accept, and the window closed at once: the calendar is still being changed (g4-calendar's stand-in takes its time). */
static int s_answer(int n)
{
	switch (n) {
	case 0:
		window_select_message(2);
		return 1;
	case 1:
		if (!press(main_window, "Accept"))
			return 1;
		return 2;
	case 2:
		menu(main_window, "close");
	}
	return ENDS;
}

static void s_answer_after(void)
{
	for (int i = 0; i < 100 && !said_to("accepted"); i++)
		g_usleep(100000);
	check(said_to("accepted"), "the calendar has it accepted");
	check(count(TO_SEND) == 1, "and the answer to the organizer is in the Outbox");
}

/* The mail window closed while Calendar is asked what an invitation is; a letter is still open. */
static int s_look(int n)
{
	static int waited;
	switch (n) {
	case 0:
		compose_new(accounts->pdata[0], "mailto:someone@example.org", NULL);
		window_select_message(2);
		return 1;
	case 1:
		menu(main_window, "close");
		return 2;
	case 2:
		if (main_window || !said_to("looked") || ++waited < 20)
			return 2;
		check(letter() != NULL, "the window closed while an invitation is looked at: Mail goes on");
	}
	return DONE;
}

static gboolean body_shown(void)
{
	GPtrArray *all = all_in(main_window);
	gboolean yes = FALSE;
	for (guint i = 0; i < all->len; i++)
		if (GTK_IS_TEXT_VIEW(all->pdata[i])) {
			GtkTextBuffer *b = gtk_text_view_get_buffer(all->pdata[i]);
			GtkTextIter s, e;
			gtk_text_buffer_get_bounds(b, &s, &e);
			char *t = gtk_text_buffer_get_text(b, &s, &e, FALSE);
			yes |= strstr(t, "The words of the message.") != NULL;
			g_free(t);
		}
	g_ptr_array_free(all, TRUE);
	return yes;
}

/* The look changed, Light to Dark say, with a message in the window. */
static int s_restyle(int n)
{
	switch (n) {
	case 0:
		window_select_message(1);
		return 1;
	case 1:
		if (!body_shown())
			return 1;
		window_refresh_list();
		return 2;
	case 2:
		check(body_shown(), "the look changed: the message is still there");
	}
	return DONE;
}

/* A right-click on the attachment. */
static gboolean ask_for_menu(gpointer b)
{
	GdkEvent *e = gdk_event_new(GDK_BUTTON_PRESS);
	e->button.window = g_object_ref(gtk_widget_get_window(b));
	e->button.button = 3;
	gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gtk_widget_get_display(b))));
	gtk_widget_event(b, e);
	gdk_event_free(e);
	g_object_unref(b);
	return G_SOURCE_REMOVE;
}

static GtkWidget *in_a_menu(const char *label)
{
	GtkWidget *it = NULL;
	GList *l = gtk_window_list_toplevels();
	for (GList *k = l; k; k = k->next) {
		GPtrArray *all = gtk_widget_get_mapped(k->data) ? all_in(k->data) : g_ptr_array_new();
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_MENU_ITEM(all->pdata[i]) && !g_strcmp0(gtk_menu_item_get_label(all->pdata[i]), label))
				it = all->pdata[i];
		g_ptr_array_free(all, TRUE);
	}
	g_list_free(l);
	return it;
}

static gboolean attachment_menu(void)
{
	GPtrArray *all = all_in(main_window);
	GtkWidget *b = NULL;
	for (guint i = 0; i < all->len; i++)
		if (GTK_IS_BUTTON(all->pdata[i]) && says(all->pdata[i], "minutes.txt") && gtk_widget_get_mapped(all->pdata[i]))
			b = all->pdata[i];
	g_ptr_array_free(all, TRUE);
	if (b)
		g_idle_add(ask_for_menu, g_object_ref(b));
	return b != NULL;
}

/* An attachment's menu: what it's for, and then its message goes while it's open (deleted on another computer, say). */
static int s_attachment(int n)
{
	static int waited;
	GtkWidget *it = in_a_menu("Save to Downloads");
	char *saved = g_build_filename(g_get_home_dir(), "minutes.txt", NULL), *t = NULL;
	gboolean there = g_file_get_contents(saved, &t, NULL, NULL) && g_str_has_prefix(t, "Agreed.");
	switch (n) {
	case 0:
		a_message(ui_db, 3, "Minutes", ATTACHED);
		window_refresh_list();
		n = 1;
		break;
	case 1:
		window_select_message(3);
		n = 2;
		break;
	case 2:
		n = attachment_menu() ? 3 : 2;
		break;
	case 3:
		if (it) {
			gtk_menu_shell_activate_item(GTK_MENU_SHELL(gtk_widget_get_parent(it)), it, TRUE);
			n = 4;
		}
		break;
	case 4:
		if (!there)
			break;
		check(TRUE, "an attachment saved, from its menu");
		remove(saved);
		n = attachment_menu() ? 5 : 4;
		break;
	case 5:
		if (!it)
			break;
		sql(ui_db, "DELETE FROM msgs WHERE id=3");
		window_refresh_list();
		n = 6;
		break;
	case 6:
		if (++waited < 10)      /* (half a second to be gone from the window) */
			break;
		if (it)
			gtk_menu_shell_activate_item(GTK_MENU_SHELL(gtk_widget_get_parent(it)), it, TRUE);
		check(!it && !there, "its message goes while it's open: the menu goes too");
		n = DONE;
	}
	g_free(saved);
	g_free(t);
	return n;
}

/* An account removed, then Preferences closed: its signature was the one shown. */
static int s_signature(int n)
{
	GtkWidget *d = sheet();
	switch (n) {
	case 0:
		prefs_show(1);
		return 1;
	case 1:
		return press(prefs(), "−") ? 2 : 1;
	case 2:
		if (!d)
			return 2;
		answer(d, GTK_RESPONSE_OK);
		return 3;
	case 3: {
		if (accounts->len != 1)
			return 3;
		GPtrArray *all = all_in(prefs());
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_TEXT_VIEW(all->pdata[i])) {
				GtkTextIter s, e;
				GtkTextBuffer *b = gtk_text_view_get_buffer(all->pdata[i]);
				gtk_text_buffer_get_bounds(b, &s, &e);
				char *t = gtk_text_buffer_get_text(b, &s, &e, FALSE);
				check(!strcmp(t, "from Bo"), "an account removed: the signature shown is the other's");
				g_free(t);
			}
		g_ptr_array_free(all, TRUE);
		gtk_widget_destroy(prefs());
		return 4;
	}
	case 4:
		check(!g_strcmp0(((Account *)accounts->pdata[0])->signature, "from Bo"), "Preferences closed: it's as it was");
	}
	return DONE;
}

/* The menu bar's Send and Close again, while the letter's own sheet asks. */
static int s_twice(int n)
{
	static int waited;
	int sheets;
	GtkWidget *d = sheet_n(&sheets);
	switch (n) {
	case 0:
		compose_new(accounts->pdata[0], "mailto:someone@example.org?body=Hello", NULL);
		return 1;
	case 1:
		if (!letter())
			return 1;
		menu(letter(), "send");
		return 2;
	case 2:
		if (!d)
			return 2;
		menu(letter(), "send");
		return 3;
	case 3:
		if (++waited < 10)
			return 3;
		check(sheets == 1, "Send again while it asks about the subject: one sheet");
		answer(d, GTK_RESPONSE_OK);
		return 4;
	case 4:
		if (d && ++waited < 30)
			return 4;
		if (d) {
			answer(d, GTK_RESPONSE_OK);
			return 5;
		}
		return 5;
	case 5:
		if (d || letter())
			return 5;
		check(count(TO_SEND) == 1, "it's sent once");
		compose_new(accounts->pdata[0], "mailto:someone@example.org?body=Hello", NULL);
		return 6;
	case 6: {
		if (!letter())
			return 6;
		GPtrArray *all = all_in(letter());
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_ENTRY(all->pdata[i]) && !*gtk_entry_get_text(all->pdata[i]))
				gtk_entry_set_text(all->pdata[i], "Hello");
		g_ptr_array_free(all, TRUE);
		menu(letter(), "close");
		waited = 0;
		return 7;
	}
	case 7:
		if (!d)
			return 7;
		menu(letter(), "close");
		return 8;
	case 8:
		if (++waited < 10)
			return 8;
		check(sheets == 1, "Close again while it asks about the draft: one sheet");
		answer(d, GTK_RESPONSE_REJECT);
		return 9;
	case 9:
		if (d && ++waited > 30) {
			answer(d, GTK_RESPONSE_REJECT);
			waited = 10;
		}
		if (d || letter())
			return 9;
		check(count("SELECT COUNT(*) FROM ops WHERE kind=3") == 0, "and it's closed, with nothing kept");
		message_dialog(main_window, GTK_MESSAGE_INFO, "Something", NULL);
		menu(main_window, "close");
		waited = 0;
		return 10;
	case 10:
		if (++waited < 10)
			return 10;
		check(main_window != NULL, "nor does Mail's own window go while a sheet is on it");
	}
	return DONE;
}

/* A POP3 account: its mail is files here. Its settings, a message deleted and put back, and the account removed. */
static void seed_pop(void)
{
	char *p = g_build_filename(dir_config(), "accounts.conf", NULL), *t = NULL;
	g_file_get_contents(p, &t, NULL, NULL);
	char *all = g_strconcat(t, "[Account a3]\nDescription=Tui\nName=Tui\nEmail=tui@g4test.nz\nIncomingType=pop3\nIncomingServer=127.0.0.1\n"
				"IncomingPort=1\nOutgoingServer=127.0.0.1\nOutgoingPort=1\nEnabled=true\n", NULL);
	g_file_set_contents(p, all, -1, NULL);
	g_free(all);
	g_free(t);
	g_free(p);
	char *dir = g_build_filename(dir_data(), "local", "a3", NULL);
	g_mkdir_with_parents(dir, 0700);
	for (int i = 1; i <= 2; i++) {          /* (the second is the first one again) */
		char *n = g_strdup_printf("%d.eml", i);
		p = g_build_filename(dir, n, NULL);
		g_file_set_contents(p, "Received: from x; Mon, 21 Dec 2026 09:00:00 +1300\r\nFrom: Mere Ngata <mere@example.org>\r\nSubject: By POP3\r\n\r\nThe words of the message.\r\n", -1, NULL);
		g_free(p);
		g_free(n);
	}
	g_free(dir);
}

static GtkWidget *check_with(void *in, const char *label)
{
	GPtrArray *all = all_in(in);
	GtkWidget *b = NULL;
	for (guint i = 0; i < all->len; i++)
		if (GTK_IS_CHECK_BUTTON(all->pdata[i]) && !g_strcmp0(gtk_button_get_label(all->pdata[i]), label))
			b = all->pdata[i];
	g_ptr_array_free(all, TRUE);
	return b;
}

#define POP_IN(role) count("SELECT COUNT(*) FROM msgs m, folders f WHERE f.id=m.folder AND f.account='a3' AND f.role=" #role " AND (m.flags & 1024)=0")

static int s_pop3(int n)
{
	static int waited;
	GtkWidget *d = sheet();
	Account *a = account_by_id("a3");
	switch (n) {
	case 0:
		if (POP_IN(1) != 1 || !d)
			return 0;
		check(says(d, "Mail has put spare copies of your mail aside.") && says(d, "Mail deletes them after 30 days.") && says(d, "/local/a3/found-again"),
		      "a second copy of a message is put aside, and that's said");
		answer(d, GTK_RESPONSE_OK);
		return 20;
	case 20:
		if (d)
			return 20;
		check(count("SELECT told FROM popboxes WHERE account='a3'") >= 0, "and that it was read is kept");
		window_select_message(count("SELECT m.id FROM msgs m, folders f WHERE f.id=m.folder AND f.account='a3'"));
		return 1;
	case 1:
		if (!body_shown())
			return 1;
		check(TRUE, "a file that's here is a message, without the network");
		menu(main_window, "delete");
		return 2;
	case 2:
		if (POP_IN(5) != 1 || store_ops_waiting(ui_db, "a3", FALSE))
			return 2;
		menu(main_window, "undo");
		return 3;
	case 3:
		if (POP_IN(1) != 1 || store_ops_waiting(ui_db, "a3", FALSE))
			return 3;
		menu(main_window, "redo");
		return 4;
	case 4:
		if (POP_IN(5) != 1 || store_ops_waiting(ui_db, "a3", FALSE))
			return 4;
		check(TRUE, "deleted, put back and deleted again, though it has no Message-ID");
		prefs_show(1);
		return 5;
	case 5: {
		GPtrArray *all = all_in(prefs());
		GtkWidget *row = NULL;
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_LIST_BOX_ROW(all->pdata[i]) && says(all->pdata[i], "Tui") && says(all->pdata[i], "POP3"))
				row = all->pdata[i];
		g_ptr_array_free(all, TRUE);
		if (!row)
			return 5;
		gtk_list_box_select_row(GTK_LIST_BOX(gtk_widget_get_parent(row)), GTK_LIST_BOX_ROW(row));
		return 6;
	}
	case 6: {
		if (!says(prefs(), "Incoming Mail Server (POP3)"))
			return 6;
		check(says(prefs(), "Mail leaves your messages on the server."), "it's said that messages stay on the server");
		check(!check_with(prefs(), "Leave messages on the server"), "and there's no choice about it");
		press(prefs(), "Save");
		waited = 0;
		return 9;
	}
	case 9:
		if (++waited < 10)
			return 9;
		check(!d && a->pop, "saved, and nothing asked");
		return press(prefs(), "−") ? 10 : 9;
	case 10:
		if (!d)
			return 10;
		check(says(d, "Trash of this computer") && says(d, "One of them isn’t on the server any more"), "removing it says that its mail is here");
		answer(d, GTK_RESPONSE_OK);
		return 11;
	case 11:
		if (accounts->len != 2)
			return 11;
		char *f = g_build_filename(g_get_home_dir(), ".local/share/Trash/files/Mail of tui@g4test.nz/1.eml", NULL);
		check(g_file_test(f, G_FILE_TEST_EXISTS), "and its messages are in the Trash");
		g_free(f);
		check(count("SELECT (SELECT COUNT(*) FROM folders WHERE account='a3') + (SELECT COUNT(*) FROM popped)") == 0, "nothing else is left of it");
	}
	return DONE;
}

/* The same, but the window is closed while the note is there, and nobody has said that they've read it. */
static int s_note(int n)
{
	int sheets;
	GtkWidget *d = sheet_n(&sheets);
	if (!d)
		return n;
	check(sheets == 1 && says(d, "Mail has put spare copies"), "one note says it");
	gtk_widget_destroy(GTK_WIDGET(main_window));
	return ENDS;
}

static void s_note_after(void)
{
	check(count("SELECT told FROM popboxes WHERE account='a3'") == -1, "Mail ends with the note still there: it will be said again");
}

/* A server that takes the call and says nothing. */
static int silent_port(int *fd)
{
	struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr = {htonl(INADDR_LOOPBACK)}};
	socklen_t n = sizeof a;
	*fd = socket(AF_INET, SOCK_STREAM, 0);
	if (bind(*fd, (void *)&a, sizeof a) || listen(*fd, 4) || getsockname(*fd, (void *)&a, &n))
		g_error("no server of its own");
	return ntohs(a.sin_port);
}

/* (a grid's entries come last to first) */
static void fill(GtkWidget *w, const char *const *t)
{
	GPtrArray *all = all_in(w);
	for (guint i = 0; i < all->len && *t; i++)
		if (GTK_IS_ENTRY(all->pdata[i]))
			gtk_entry_set_text(all->pdata[i], *t++);
	g_ptr_array_free(all, TRUE);
}

/* (Mail comes back to ask for STARTTLS: the server hangs up then too) */
static void hang_up(int fd)
{
	int c;
	while ((c = accept(fd, NULL, NULL)) >= 0)
		close(c);
}

/* The Add Account sheet as somebody comes to its form: another provider, and an address. */
static void to_form(GtkWidget *d)
{
	GPtrArray *all = all_in(d);
	GtkWidget *other = NULL;
	for (guint i = 0; i < all->len; i++)
		if (GTK_IS_LIST_BOX_ROW(all->pdata[i]))
			other = all->pdata[i];
	gtk_list_box_select_row(GTK_LIST_BOX(gtk_widget_get_parent(other)), GTK_LIST_BOX_ROW(other));
	g_ptr_array_free(all, TRUE);
	gtk_dialog_response(GTK_DIALOG(d), 2);
	fill(d, (const char *const[]){"not a real one", "ana@localhost", "Ana", NULL});
	gtk_dialog_response(GTK_DIALOG(d), 1);
}

/* A letter with Command pressed in a window. */
static gboolean command(GtkWidget *d, guint k)
{
	GdkEvent *e = gdk_event_new(GDK_KEY_PRESS);
	e->key.window = g_object_ref(gtk_widget_get_window(d));
	e->key.send_event = TRUE;
	e->key.state = GDK_CONTROL_MASK;
	e->key.keyval = k;
	gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(gtk_widget_get_display(d))));
	gboolean taken = gtk_widget_event(d, e);
	gdk_event_free(e);
	return taken;
}

/* The Add Account sheet closed while Mail is signing in: by Command-W, or by Command-Q, which ends Mail. */
static gboolean asked_to_end, to_quit;

static int s_setup(int n)
{
	static int fd, waited;
	static char port[8];
	static GtkWidget *d;
	switch (n) {
	case 0:
		g_snprintf(port, sizeof port, "%d", silent_port(&fd));
		setup_account_sheet(main_window);
		return 1;
	case 1:
		if (!(d = sheet()))
			return 1;
		to_form(d);
		return 2;
	case 2:
		/* (nobody knows localhost's servers: it asks for them) */
		if (!says(d, "Incoming (IMAP or POP3)") || !gtk_widget_get_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), 1)))
			return 2;
		fill(d, (const char *const[]){"not a real one", "ana@localhost", "Ana", "ana", "1", "127.0.0.1", "ana", port, "127.0.0.1", NULL});
		gtk_dialog_response(GTK_DIALOG(d), 1);
		return 3;
	case 3:
		if (++waited < 10)
			return 3;
		if (g_getenv("SHOW")) {
			GPtrArray *all = all_in(d);
			for (guint i = 0; i < all->len; i++) {
				if (GTK_IS_LABEL(all->pdata[i]) && gtk_widget_is_visible(all->pdata[i]))
					printf("    [%s]\n", gtk_label_get_text(all->pdata[i]));
				if (GTK_IS_ENTRY(all->pdata[i]))
					printf("    <%s>%s\n", gtk_entry_get_text(all->pdata[i]), gtk_widget_is_visible(all->pdata[i]) ? "" : " hidden");
			}
		}
		check(!gtk_widget_get_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), 1)), "signing in to a server that says nothing");
		if (to_quit) {
			asked_to_end = TRUE;
			check(command(d, GDK_KEY_q) && !sheet(), "Command-Q doesn't wait for the server");
			return ENDS;
		}
		check(command(d, GDK_KEY_w) && !sheet(), "Command-W doesn't wait for the server");
		return 4;
	case 4:
		g_unix_set_fd_nonblocking(fd, TRUE, NULL);
		check(close(accept(fd, NULL, NULL)) == 0, "the server hangs up");
		return 5;
	case 5:
		hang_up(fd);
		if (++waited < 60)
			return 5;
		check(!sheet() && accounts->len == 2, "and what it said is of no interest any more");
	}
	return DONE;
}

/* A server that has only POP3 (how that's found out is mail-pop3.sh's): it's asked first. */
static int pop_only;    /* 1: and it refuses the password; 3: it was at POP3's own port that it was asked */
gboolean __real_account_try_in(Account *a, const char *secret, gboolean bearer, GError **err);
gboolean __real_account_try_smtp(Account *a, const char *secret, gboolean bearer, GError **err);
gboolean __wrap_account_try_in(Account *a, const char *secret, gboolean bearer, GError **err);
gboolean __wrap_account_try_smtp(Account *a, const char *secret, gboolean bearer, GError **err);
gboolean __wrap_account_try_in(Account *a, const char *secret, gboolean bearer, GError **err)
{
	if (!pop_only)
		return __real_account_try_in(a, secret, bearer, err);
	a->pop = TRUE;
	a->pop_alone = pop_only < 3;
	a->imap_port = 995;
	if (pop_only == 1)
		g_set_error(err, MAIL_ERROR, MAIL_ERR_AUTH, "no");
	return pop_only > 1;
}
gboolean __wrap_account_try_smtp(Account *a, const char *secret, gboolean bearer, GError **err)
{
	return pop_only || __real_account_try_smtp(a, secret, bearer, err);
}

static const char *kind_of(GtkWidget *d)
{
	GPtrArray *all = all_in(d);
	const char *id = NULL;
	for (guint i = 0; i < all->len; i++)
		if (GTK_IS_COMBO_BOX(all->pdata[i]) && strstr("any imap pop3", gtk_combo_box_get_active_id(all->pdata[i])))
			id = gtk_combo_box_get_active_id(all->pdata[i]);
	g_ptr_array_free(all, TRUE);
	return id;
}

static gboolean accounts_busy(void)
{
	return ((Account *)accounts->pdata[0])->worker != NULL;
}

static int s_only_pop(int n)
{
	static int waited;
	static GtkWidget *d;
	int sheets;
	GtkWidget *top = sheet_n(&sheets);
	switch (n) {
	case 0:
		setup_account_sheet(main_window);
		return 1;
	case 1:
		if (!(d = top))
			return 1;
		to_form(d);
		return 2;
	case 2:
		if (!says(d, "Incoming (IMAP or POP3)") || !gtk_widget_get_sensitive(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), 1)))
			return 2;
		pop_only = 1;
		fill(d, (const char *const[]){"not a real one", "ana@localhost", "Ana", "ana", "465", "127.0.0.1", "ana", "993", "127.0.0.1", NULL});
		gtk_dialog_response(GTK_DIALOG(d), 1);
		return 3;
	case 3:
		if (!says(d, "password was refused"))
			return 3;
		check(sheets == 1 && !g_strcmp0(kind_of(d), "any"), "a wrong password doesn't make it a POP3 account");
		pop_only = 2;
		gtk_dialog_response(GTK_DIALOG(d), 1);
		return 4;
	case 4:
	case 6: {
		GtkWidget *q = NULL;
		GList *l = gtk_window_list_toplevels();
		for (GList *k = l; k; k = k->next)
			if (GTK_IS_MESSAGE_DIALOG(k->data) && gtk_widget_get_visible(k->data))
				q = k->data;
		g_list_free(l);
		if (!q)
			return n;
		check(says(q, n == 4 ? "only answered for POP3" : "This is a POP3 server") && says(q, "Mail leaves them on the server") && accounts->len == 2,
		      n == 4 ? "only POP3 answers: Mail asks first" : "POP3's own port, and nobody has said POP3: it asks too");
		answer(q, n == 4 ? GTK_RESPONSE_CANCEL : GTK_RESPONSE_OK);
		return n + 1;
	}
	case 5:
		if (sheets != 1 || !says(d, "wasn’t added"))
			return 5;
		check(accounts->len == 2 && !g_strcmp0(kind_of(d), "any"), "Cancel: there's no account, and the form is as it was");
		pop_only = 3;
		gtk_dialog_response(GTK_DIALOG(d), 1);
		return 6;
	case 7:
		if (sheet() && ++waited < 20)
			return 7;
		check(!sheet() && accounts->len == 3 && ((Account *)accounts->pdata[2])->pop, "and else it's a POP3 account");
	}
	return DONE;
}

/* Mail's store can't be opened when it starts, for a while: the window says so, and doesn't show an empty Mail. */
static gboolean away, forbidden;        /* (FORBIDDEN: it's another user's) */
static int opened;
static gint64 later;
gint64 __real_g_get_monotonic_time(void);
gint64 __wrap_g_get_monotonic_time(void);
gint64 __wrap_g_get_monotonic_time(void) { return __real_g_get_monotonic_time() + later; }
int __real_sqlite3_open_v2(const char *f, sqlite3 **db, int how, const char *vfs);
int __wrap_sqlite3_open_v2(const char *f, sqlite3 **db, int how, const char *vfs);
int __wrap_sqlite3_open_v2(const char *f, sqlite3 **db, int how, const char *vfs)
{
	if (!away || !g_str_has_suffix(f, "/cache.db"))
		return __real_sqlite3_open_v2(f, db, how, vfs);
	opened++;
	if (forbidden)
		return __real_sqlite3_open_v2("/root/cache.db", db, how, vfs);
	*db = NULL;
	return SQLITE_CANTOPEN;
}

static int s_away(int n)
{
	static int waited;
	switch (n) {
	case 0:
		if (++waited < 20)
			return 0;
		check(!store_on_disk(ui_db) && warns("Mail can’t open your mail just now. It will try again."), "a store that can't be opened: the window says so");
		check(!says(main_window, "No Message Selected") && !accounts_busy(), "and it doesn't look like a Mail without mail");
		compose_new(accounts->pdata[0], "mailto:someone@example.org", NULL);
		waited = 0;
		return 1;
	case 1:
		if (++waited < 120)             /* (it has tried again once) */
			return 1;
		check(!store_on_disk(ui_db) && letter(), "it tries again, and Mail can be used as far as that goes");
		away = FALSE;
		return 2;
	case 2:
		if (!says(main_window, "No Message Selected"))
			return 2;
		check(store_on_disk(ui_db) && !says(main_window, "Mail can’t open your mail"), "then it can be opened");
		check(accounts_busy(), "and the servers are asked");
		{
			char *v = setting_str("view", "");
			check(!strcmp(v, "role:3") && strstr(gtk_window_get_title(main_window), "Sent"), "the mailbox that was open last is open");
			g_free(v);
		}
		window_select_message(1);
		return 3;
	case 3:
		if (!body_shown())
			return 3;
		check(TRUE, "and the mail is there");
	}
	return DONE;
}

/* It never can: another user's, say. */
static int s_locked(int n)
{
	static int waited;
	int k;
	GtkWidget *d = sheet_n(&k);
	switch (n) {
	case 0:
		if (!warns("Mail can’t open your mail just now."))
			return 0;
		later = 61 * G_USEC_PER_SEC;
		return 1;
	case 1:
		if (!warns("/mail/cache.db (Permission denied)"))
			return 1;
		check(!says(main_window, "just now") && !says(main_window, "No Message Selected"), "after a minute the window says which file it is, and why");
		opened = 0;
		return 2;
	case 2:
		if (++waited < 160)
			return 2;
		check(!opened, "and it isn't tried every five seconds any more");
		GPtrArray *all = all_in(main_window);
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_BUTTON(all->pdata[i]) && says(all->pdata[i], "/mail/cache.db"))
				gtk_button_clicked(all->pdata[i]);
		g_ptr_array_free(all, TRUE);
		return 3;
	case 3:
		check(d && says(d, "Mail can’t show your mail.") && says(d, "/mail/cache.db (Permission denied). It tries again every minute."), "a click there shows all of it");
		if (d)
			answer(d, GTK_RESPONSE_OK);
		return 4;
	case 4:
		if (d)
			return 4;
		compose_new(accounts->pdata[0], "mailto:someone@example.org", NULL);
		return 5;
	case 5:
		check(letter() != NULL, "and Mail goes on");
	}
	return DONE;
}

/* Command-W and Command-Q in the Add Account sheet: the one closes it, the other ends Mail. */
static int s_setup_quit(int n)
{
	to_quit = TRUE;
	return s_setup(n);
}

static int s_setup_keys(int n)
{
	static GtkWidget *d;
	switch (n) {
	case 0: case 2:
		setup_account_sheet(main_window);
		return n + 1;
	case 1:
		if (!(d = sheet()))
			return 1;
		check(!command(d, GDK_KEY_e) && sheet() == d, "another letter with Command stays the sheet's own");
		check(command(d, GDK_KEY_w) && !sheet() && main_window, "Command-W closes the sheet, and Mail stays");
		return 2;
	case 3:
		if (!(d = sheet()))
			return 3;
		asked_to_end = TRUE;
		check(command(d, GDK_KEY_q) && !sheet(), "Command-Q closes it too");
	}
	return ENDS;
}

static void s_setup_keys_after(void)
{
	check(asked_to_end, "and Mail has ended");
}

/* A message that takes its time: after two seconds the window says that it's being sent, and how large it is. */
static gboolean seen(const char *words)
{
	GPtrArray *all = all_in(main_window);
	gboolean yes = FALSE;
	for (guint i = 0; i < all->len; i++)
		yes |= GTK_IS_LABEL(all->pdata[i]) && strstr(gtk_label_get_text(all->pdata[i]), words) && gtk_widget_get_mapped(all->pdata[i]);
	g_ptr_array_free(all, TRUE);
	return yes;
}

static int s_sending(int n)
{
	static int fd;
	static gint64 begun;
	switch (n) {
	case 0:
		((Account *)accounts->pdata[0])->smtp_port = silent_port(&fd);
		send_something();
		begun = g_get_monotonic_time();
		return 1;
	case 1:
		for (guint i = 0; i < accounts->len; i++)       /* (nobody's IMAP server is there, and a problem comes first) */
			g_clear_pointer(&((Account *)accounts->pdata[i])->status, g_free);
		window_show_status(NULL);
		if (!seen("Sending a message") && g_get_monotonic_time() - begun < 8 * G_USEC_PER_SEC)
			return 1;
		check(!warns("Sending a message") && seen("Sending a message, 191 bytes…") && g_get_monotonic_time() - begun >= 2 * G_USEC_PER_SEC, "after two seconds the window says that a message is being sent");
		g_unix_set_fd_nonblocking(fd, TRUE, NULL);
		begun = g_get_monotonic_time();
		return 2;
	case 2:
		hang_up(fd);
		if (seen("Sending a message") && g_get_monotonic_time() - begun < 8 * G_USEC_PER_SEC)
			return 2;
		check(!seen("Sending a message") && count(TO_SEND) == 1, "the server hangs up: it says so no more, and the message is kept");
	}
	return DONE;
}

/* A message in the Outbox opened to change it, and closed as it was. */
static int s_outbox(int n)
{
	static int waited;
	GtkWidget *d = sheet();
	switch (n) {
	case 0: {
		send_something();
		gint64 id = count("SELECT id FROM msgs WHERE subject='The offer'");
		GBytes *raw = store_body(ui_db, id);
		Message *m = mime_parse(raw);
		compose_from(C_DRAFT, id, m);
		mime_free(m);
		g_bytes_unref(raw);
		return 1;
	}
	case 1:
		if (!letter())
			return 1;
		check(count(TO_SEND) == 0, "a message opened from the Outbox isn't sent while it's changed");
		menu(letter(), "close");
		return 2;
	case 2:
		if (!d && ++waited < 20)
			return 2;
		check(d && says(d, "as a draft"), "closed as it was: it says that it's a draft now");
		if (!d)
			return DONE;
		answer(d, GTK_RESPONSE_ACCEPT);
		return 3;
	case 3:
		if (letter())
			return 3;
		check(count("SELECT COUNT(*) FROM ops WHERE kind=3") == 1 && count("SELECT COUNT(*) FROM msgs WHERE subject='The offer'") == 1, "and it's kept, once");
	}
	return DONE;
}

static gboolean quit_now(gpointer u)
{
	(void)u;
	mail_quit();
	return G_SOURCE_REMOVE;
}

/* An account turned off with a message still to send. */
static int s_off(int n)
{
	static int waited;
	GtkWidget *d = sheet();
	switch (n) {
	case 0:
		send_something();
		prefs_show(1);
		return 1;
	case 1: {
		GPtrArray *all = all_in(prefs());
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_CHECK_BUTTON(all->pdata[i]) && !g_strcmp0(gtk_button_get_label(all->pdata[i]), "Enable this account"))
				gtk_toggle_button_set_active(all->pdata[i], FALSE);
		g_ptr_array_free(all, TRUE);
		press(prefs(), "Save");
		return 2;
	}
	case 2:
		if (!d && ++waited < 20)
			return 2;
		check(d && says(d, "One message in its Outbox"), "turning an account off says what it still had to send");
		if (d)
			answer(d, GTK_RESPONSE_OK);
		return 3;
	case 3:
		if (sheet())
			return 3;
		check(count(TO_SEND) == 1, "which is kept");
		gtk_widget_destroy(prefs());
		g_idle_add(quit_now, NULL);
	}
	return ENDS;
}

static void s_off_after(void)
{
	check(count(TO_SEND) == 1, "and quitting doesn't ask about it each time");
}

/* The list of accounts is there but can't be read (a folder has its name here): that's said, and nobody's asked to sign in again. */
static int s_unread(int n)
{
	int sheets;
	GtkWidget *d = sheet_n(&sheets);
	if (!d)
		return n;
	check(says(d, "can’t read the list of your accounts") && sheets == 1, "accounts that can't be read: it's said, and nothing's asked");
	return DONE;
}

/* Mail's own window closed, with Preferences and a letter still open. */
static int s_closed(int n)
{
	static int waited;
	switch (n) {
	case 0:
		compose_new(accounts->pdata[0], "mailto:someone@example.org", NULL);
		prefs_show(1);
		return 1;
	case 1:
		if (!letter() || !prefs())
			return 1;
		menu(main_window, "close");
		return 2;
	case 2:
		if (main_window || !press(prefs(), "Save"))
			return 2;
		return 3;
	case 3: {
		if (++waited < 10)
			return 3;
		GPtrArray *all = all_in(prefs());
		for (guint i = 0; i < all->len; i++)
			if (GTK_IS_CHECK_BUTTON(all->pdata[i]) && !g_strcmp0(gtk_button_get_label(all->pdata[i]), "Organise by conversation"))
				gtk_button_clicked(all->pdata[i]);
		g_ptr_array_free(all, TRUE);
		window_show_status(accounts->pdata[0]);
		return 4;
	}
	case 4:
		if (++waited < 20)
			return 4;
		check(letter() && prefs(), "an account and a setting changed with Mail's own window closed");
		window_select_message(1);
		return 5;
	case 5:
		if (!main_window || !body_shown())
			return 5;
		check(TRUE, "and new mail's banner opens the window again, at the message");
	}
	return DONE;
}

static const struct {
	const char *name;
	int (*go)(int step);
	void (*after)(void);
} SCENARIOS[] = {
	{"remove", s_remove, NULL},
	{"answer", s_answer, s_answer_after},
	{"look", s_look, NULL},
	{"restyle", s_restyle, NULL},
	{"attachment", s_attachment, NULL},
	{"signature", s_signature, NULL},
	{"twice", s_twice, NULL},
	{"setup", s_setup, NULL},
	{"pop3", s_pop3, NULL},
	{"note", s_note, s_note_after},
	{"only-pop", s_only_pop, NULL},
	{"away", s_away, NULL},
	{"locked", s_locked, NULL},
	{"setup-keys", s_setup_keys, s_setup_keys_after},
	{"setup-quit", s_setup_quit, s_setup_keys_after},
	{"sending", s_sending, NULL},
	{"outbox", s_outbox, NULL},
	{"off", s_off, s_off_after},
	{"closed", s_closed, NULL},
	{"unread", s_unread, NULL},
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
	if (SCENARIOS[now].go == s_pop3 || SCENARIOS[now].go == s_note)
		seed_pop();
	if (SCENARIOS[now].go == s_unread) {
		char *p = g_build_filename(dir_config(), "accounts.conf", NULL);
		remove(p);
		g_mkdir_with_parents(p, 0700);
		g_free(p);
	}
	forbidden = SCENARIOS[now].go == s_locked;
	away = forbidden || SCENARIOS[now].go == s_away;
	if (away) {
		char *p = g_build_filename(dir_config(), "settings.conf", NULL);
		g_file_set_contents(p, "[Mail]\nview=role:3\n", -1, NULL);
		g_free(p);
	}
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
