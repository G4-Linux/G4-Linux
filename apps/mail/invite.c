/* SPDX-License-Identifier: GPL-2.0-or-later */
/* An invitation in a message: what it's for and when, with Accept, Maybe and Decline above the text.
 *
 * Calendar does the reading (g4-calendar --invitation, with the message's calendar part on its standard input) and
 * puts the event in the calendar (--answer), and prints the reply; Mail shows it and sends that, through the Outbox
 * like any other message. Nothing is answered, added or taken away until a button's pressed. Without Calendar
 * there's no bar, and the invitation is an attachment as before. */
#include "mail.h"
#include <string.h>
#include "g4tr.h"

#define MAX_INVITE (1 << 20)

struct Invite {
	GtkWidget *bar, *title, *when, *who, *note, *buttons;
	guint serial;                   /* the message shown: an answer about another is too late */
	GBytes *part;
	gint64 msg;
	gboolean answered;              /* the message is marked so */
	char *acct, *from;
	GHashTable *said;               /* what Calendar said of it */
};

typedef struct {
	Invite *v;
	guint serial;
	char *how;                      /* the answer given, or NULL: only looking */
	GHashTable *said;
	char *acct;
	gint64 msg;
	GBytes *part;
} Ask;

static const Part *find_part(const Part *p)
{
	if (!p)
		return NULL;
	if ((!strcmp(p->type, "text") && !strcmp(p->subtype, "calendar")) ||
	    (!strcmp(p->type, "application") && !strcmp(p->subtype, "ics")) ||
	    (p->filename && g_str_has_suffix(p->filename, ".ics") && !(p->kids && p->kids->len)))
		return p;
	/* (not in a message that's attached: that one is somebody else's) */
	for (guint i = 0; p->kids && strcmp(p->type, "message") && i < p->kids->len; i++) {
		const Part *f = find_part(p->kids->pdata[i]);
		if (f)
			return f;
	}
	return NULL;
}

static const char *said(GHashTable *t, const char *k)
{
	const char *v = t ? g_hash_table_lookup(t, k) : NULL;
	return v ? v : "";
}

static gboolean is(GHashTable *t, const char *k, const char *v) { return !strcmp(said(t, k), v); }

static GHashTable *read_said(const char *text)
{
	GHashTable *t = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	char **l = g_strsplit(text, "\n", -1);
	for (int i = 0; l[i]; i++) {
		char *tab = strchr(l[i], '\t');
		if (tab)
			g_hash_table_insert(t, g_strndup(l[i], tab - l[i]), g_strdup(tab + 1));
	}
	g_strfreev(l);
	return t;
}

static void ask(Invite *v, const char *how);

static void on_answer(GtkButton *b, Invite *v)
{
	gtk_widget_set_sensitive(v->buttons, FALSE);
	ask(v, g_object_get_data(G_OBJECT(b), "how"));
}

static void on_show(GtkButton *b, Invite *v)
{
	(void)b;
	const char *argv[] = {"g4-calendar", "--show", said(v->said, "uid"), "--at", *said(v->said, "start") ? said(v->said, "start") : "0", NULL};
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_NONE, NULL);
	if (p)
		g_object_unref(p);
}

static void button(Invite *v, const char *label, const char *how, gboolean chosen)
{
	GtkWidget *b = gtk_button_new_with_label(label);
	if (how) {
		g_object_set_data(G_OBJECT(b), "how", (gpointer)how);
		g_signal_connect(b, "clicked", G_CALLBACK(on_answer), v);
	} else {
		g_signal_connect(b, "clicked", G_CALLBACK(on_show), v);
	}
	gtk_widget_set_sensitive(b, !chosen);
	gtk_box_pack_start(GTK_BOX(v->buttons), b, FALSE, FALSE, 0);
}

static void set_line(GtkWidget *l, const char *text)
{
	gtk_label_set_text(GTK_LABEL(l), text ? text : "");
	gtk_widget_set_visible(l, text && *text);
}

static void fill(Invite *v)
{
	GHashTable *t = v->said;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(v->buttons));
	for (GList *l = kids; l; l = l->next)
		gtk_widget_destroy(l->data);
	g_list_free(kids);
	const char *answer = said(t, "answer"), *note = NULL;
	char *made = NULL;
	gboolean here = is(t, "state", "here");
	set_line(v->title, said(t, "title"));
	char *when = g_strjoin(" · ", *said(t, "when") ? said(t, "when") : _("No time given"), is(t, "repeats", "yes") ? _("repeats") : said(t, "place"),
			       is(t, "repeats", "yes") && *said(t, "place") ? said(t, "place") : NULL, NULL);
	if (g_str_has_suffix(when, " · "))
		when[strlen(when) - strlen(" · ")] = 0;
	set_line(v->when, when);
	g_free(when);
	/* who asks, always with the address: anybody can write any name */
	const char *on = *said(t, "organizer-name") ? said(t, "organizer-name") : said(t, "organizer");
	char *who = NULL;
	if (is(t, "method", "reply"))
		who = NULL;
	else if (is(t, "mine", "yes"))
		who = g_strdup(_("You’re the organizer."));
	else if (*on)
		who = strcmp(on, said(t, "organizer")) ? g_strdup_printf(_("From %s (%s)"), on, said(t, "organizer")) : g_strdup_printf(_("From %s"), on);
	set_line(v->who, who);
	g_free(who);

	if (is(t, "method", "reply")) {
		char *n = *said(t, "who-name") && *said(t, "who") ? g_strdup_printf("%s (%s)", said(t, "who-name"), said(t, "who"))
							       : g_strdup(*said(t, "who") ? said(t, "who") : _("Someone"));
		made = g_strdup_printf(!strcmp(answer, "accepted") ? _("%s is coming.") : !strcmp(answer, "declined") ? _("%s isn’t coming.")
				       : !strcmp(answer, "tentative") ? _("%s may come.") : _("%s hasn’t decided."), n);
		g_free(n);
		if (is(t, "forged", "yes"))
			note = _("This wasn’t sent from the address that was invited, so your calendar can’t be changed by it.");
		else if (!here)
			note = _("The event isn’t in your calendars.");
		else if (is(t, "uninvited", "yes"))
			note = _("They aren’t on the list of who’s invited.");
		else if (is(t, "done", "yes"))
			note = _("Your calendar shows this.");
		else
			button(v, _("Update Calendar"), "update", FALSE);
		char *all = note ? g_strdup_printf("%s %s", made, note) : g_strdup(made);
		g_free(made);
		made = all;
	} else if (is(t, "state", "other")) {
		note = _("There’s an event like this in your calendar from somebody else, so this message can’t change it.");
	} else if (is(t, "state", "older")) {
		note = _("The event has changed since this was sent.");
	} else if (is(t, "method", "cancel")) {
		note = here ? _("This has been cancelled.") : _("This has been cancelled. It isn’t in your calendars.");
		if (here)
			button(v, _("Remove from Calendar"), "remove", FALSE);
	} else if (is(t, "method", "request") && !is(t, "mine", "yes")) {
		if (!strcmp(answer, "accepted"))
			note = _("You’ve accepted.");
		else if (!strcmp(answer, "tentative"))
			note = _("You’ve said maybe.");
		else if (!strcmp(answer, "declined") || (!here && v->answered))
			note = !strcmp(answer, "declined") ? _("You’ve declined.") : _("You’ve answered this. It isn’t in your calendars.");
		else if (*said(t, "clash"))
			made = g_strdup_printf(_("You have “%s” at that time."), said(t, "clash"));
		button(v, _("Accept"), "accepted", !strcmp(answer, "accepted"));
		button(v, _("Maybe"), "tentative", !strcmp(answer, "tentative"));
		button(v, _("Decline"), "declined", !strcmp(answer, "declined"));
	} else if (!here) {
		if (*said(t, "clash"))
			made = g_strdup_printf(_("You have “%s” at that time."), said(t, "clash"));
		button(v, _("Add to Calendar"), "add", FALSE);
	}
	if (here && !is(t, "method", "cancel"))
		button(v, _("Show"), NULL, FALSE);
	set_line(v->note, made ? made : note);
	g_free(made);
	gtk_widget_show_all(v->buttons);
	gtk_widget_set_sensitive(v->buttons, TRUE);
	gtk_widget_show(v->bar);
}

static Account *account_for(const char *email, const char *id)
{
	for (guint i = 0; i < accounts->len; i++) {
		Account *a = accounts->pdata[i];
		if (a->enabled && !g_ascii_strcasecmp(a->email, email))
			return a;
	}
	return account_by_id(id);
}

/* The reply, for the organizer: words for a person, and Calendar's for their calendar. */
static gboolean send_reply(Ask *q, const char *ics, GError **err)
{
	const char *to = said(q->said, "organizer"), *title = said(q->said, "title");
	Account *a = account_for(said(q->said, "me"), q->acct);
	if (!a || !addr_valid(to)) {
		g_set_error(err, MAIL_ERROR, MAIL_ERR_PROTO, _("The invitation doesn’t say where to send the answer."));
		return FALSE;
	}
	gboolean yes = !strcmp(q->how, "accepted"), maybe = !strcmp(q->how, "tentative");
	const char *me = a->name && *a->name ? a->name : a->email;
	Outgoing o = {.from_name = a->name, .from_addr = a->email, .to = (char *)to, .method = "REPLY"};
	o.subject = g_strdup_printf(yes ? _("Accepted: %s") : maybe ? _("Maybe: %s") : _("Declined: %s"), title);
	/* (the event's title, with when it is if that's known) */
	char *what = *said(q->said, "when") ? g_strdup_printf("“%s”, %s", title, said(q->said, "when")) : g_strdup_printf("“%s”", title);
	o.body = g_strdup_printf(yes ? _("%s has accepted the invitation to %s.\n") : maybe ? _("%s may come, and has kept the invitation to %s.\n")
				     : _("%s has declined the invitation to %s.\n"), me, what);
	g_free(what);
	o.calendar = g_bytes_new(ics, strlen(ics));
	GBytes *msg = build_message(&o, err);
	gboolean ok = FALSE;
	if (msg) {
		GPtrArray *r = g_ptr_array_new();
		g_ptr_array_add(r, (gpointer)to);
		ok = sync_send(a, r, msg, q->msg, F_ANSWERED);
		if (!ok)
			g_set_error(err, MAIL_ERROR, MAIL_ERR_DISK, _("It couldn’t be put in the Outbox: the disk may be full."));
		g_ptr_array_free(r, TRUE);
		g_bytes_unref(msg);
	}
	g_bytes_unref(o.calendar);
	g_free(o.subject);
	g_free(o.body);
	g_free(o.msgid);
	return ok;
}

static int answering;

gboolean invite_answering(void) { return answering > 0; }

static void ask_free(Ask *q)
{
	if (q->how)
		answering--;
	if (q->said)
		g_hash_table_unref(q->said);
	g_bytes_unref(q->part);
	g_free(q->how);
	g_free(q->acct);
	g_free(q);
}

/* (never NULL: a program that says nothing gives bytes without data) */
static char *words(GBytes *b)
{
	gsize n = 0;
	const char *d = b ? g_bytes_get_data(b, &n) : NULL;
	return d ? g_strndup(d, n) : g_strdup("");
}

static void on_said(GObject *o, GAsyncResult *r, gpointer data)
{
	Ask *q = data;
	Invite *v = q->v;
	GBytes *out = NULL, *errs = NULL;
	gboolean ok = g_subprocess_communicate_finish(G_SUBPROCESS(o), r, &out, &errs, NULL) && g_subprocess_get_successful(G_SUBPROCESS(o));
	char *text = words(out);
	gboolean mine = q->serial == v->serial;
	if (q->how && !ok) {
		char *why = words(errs);
		g_strstrip(why);
		message_dialog(main_window, GTK_MESSAGE_WARNING, _("Your calendar couldn’t be changed."), *why ? why : _("Calendar didn’t say why."));
		g_free(why);
	} else if (q->how && *text) {
		GError *e = NULL;
		if (!send_reply(q, text, &e))
			message_dialog(main_window, GTK_MESSAGE_WARNING, _("Your answer is in your calendar, but it couldn’t be sent."), e ? e->message : "");
		else if (mine)
			v->answered = TRUE;
		g_clear_error(&e);
	}
	if (mine && q->how) {
		ask(v, NULL);           /* (where it stands now) */
	} else if (mine && ok) {
		GHashTable *t = read_said(text);
		if (v->said)
			g_hash_table_unref(v->said);
		v->said = t;
		if (*said(t, "uid"))
			fill(v);
	}
	g_free(text);
	if (out)
		g_bytes_unref(out);
	if (errs)
		g_bytes_unref(errs);
	ask_free(q);
}

/* HOW: an answer to give; NULL: what is it? */
static void ask(Invite *v, const char *how)
{
	GString *me = g_string_new(NULL);
	Account *own = account_by_id(v->acct);
	if (own)
		g_string_append(me, own->email);
	for (guint i = 0; i < accounts->len; i++) {
		Account *a = accounts->pdata[i];
		if (a != own && a->enabled)
			g_string_append_printf(me, "%s%s", me->len ? "," : "", a->email);
	}
	char *m = g_strdup_printf("--me=%s", me->str), *f = g_strdup_printf("--from=%s", v->from ? v->from : "");
	char *h = how ? g_strdup_printf("--answer=%s", how) : g_strdup("--invitation");
	const char *argv[] = {"g4-calendar", h, m, f, NULL};
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, NULL);
	if (p) {
		Ask *q = g_new0(Ask, 1);
		q->v = v;
		q->serial = v->serial;
		q->how = g_strdup(how);
		if (how)
			answering++;
		q->said = v->said ? g_hash_table_ref(v->said) : NULL;
		q->acct = g_strdup(v->acct);
		q->msg = v->msg;
		q->part = g_bytes_ref(v->part);
		g_subprocess_communicate_async(p, q->part, NULL, on_said, q);
		g_object_unref(p);
	}
	g_free(h);
	g_free(m);
	g_free(f);
	g_string_free(me, TRUE);
}

void invite_show(Invite *v, Message *parsed, const Msg *m, const char *acct)
{
	v->serial++;
	gtk_widget_hide(v->bar);
	g_clear_pointer(&v->part, g_bytes_unref);
	g_clear_pointer(&v->said, g_hash_table_unref);
	const Part *p = parsed && m ? find_part(parsed->root) : NULL;
	char *text = p && p->body_len < MAX_INVITE * 2 ? mime_part_text(p) : NULL;
	if (!text || !strstr(text, "BEGIN:VEVENT")) {
		g_free(text);
		return;
	}
	v->part = g_bytes_new_take(text, strlen(text));
	v->msg = m->id;
	v->answered = (m->flags & F_ANSWERED) != 0;
	g_free(v->acct);
	v->acct = g_strdup(acct);
	g_free(v->from);
	v->from = g_strdup(m->from_addr);
	ask(v, NULL);
}

static GtkWidget *a_label(GtkWidget *box, const char *cls)
{
	GtkWidget *l = gtk_label_new("");
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
	gtk_label_set_width_chars(GTK_LABEL(l), 24);
	gtk_label_set_max_width_chars(GTK_LABEL(l), 24);
	gtk_label_set_selectable(GTK_LABEL(l), FALSE);
	gtk_style_context_add_class(gtk_widget_get_style_context(l), cls);
	gtk_widget_set_no_show_all(l, TRUE);
	gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 0);
	return l;
}

/* (the window's gone: Calendar may still be busy, and what it says has nowhere to be shown) */
static void on_bar_destroy(GtkWidget *w, gpointer v)
{
	(void)w;
	((Invite *)v)->serial++;
}

Invite *invite_new(void)
{
	Invite *v = g_new0(Invite, 1);
	v->bar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_style_context_add_class(gtk_widget_get_style_context(v->bar), "banner");
	gtk_style_context_add_class(gtk_widget_get_style_context(v->bar), "invite");
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_box_pack_start(GTK_BOX(v->bar), box, FALSE, FALSE, 0);
	v->title = a_label(box, "invite-title");
	v->when = a_label(box, "invite-when");
	v->who = a_label(box, "meta");
	v->note = a_label(box, "invite-note");
	v->buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_box_pack_start(GTK_BOX(v->bar), v->buttons, FALSE, FALSE, 0);
	gtk_widget_show_all(v->bar);
	gtk_widget_set_no_show_all(v->bar, TRUE);
	gtk_widget_hide(v->bar);
	g_signal_connect(v->bar, "destroy", G_CALLBACK(on_bar_destroy), v);
	return v;
}

GtkWidget *invite_widget(Invite *v) { return v->bar; }
