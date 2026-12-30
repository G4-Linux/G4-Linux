/* SPDX-License-Identifier: GPL-2.0-or-later */
/* mail-own-domain.sh's: how Mail finds the servers of an address at one's own domain (cut out of apps/mail/account.c), with make-believe
 * names and servers: whose mail goes where (mx), who answers with a certificate that fits, and who does something else (answers: "HOST:PORT",
 * "=slow" after it for one that says nothing, "=odd" for one that hangs up or is busy; the rest have nobody), and what a settings file says
 * (published). */
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>
#define _(s) s
enum { SEC_TLS = 1, SEC_STARTTLS };
enum { MAIL_ERR_PROTO = 1, MAIL_ERR_CANCELLED };
enum { IN_ANY, IN_IMAP, IN_POP };
#define MAIL_ERROR g_quark_from_static_string("mail")
typedef struct { const char *id, *imap_host; } Provider;
typedef struct { char *email, *provider, *imap_host, *smtp_host, *imap_user, *smtp_user; int imap_port, smtp_port, imap_sec, smtp_sec, want; gboolean pop, pop_alone; const int *stop; } Account;
static Provider kept[] = {{"gmail", "imap.gmail.com"}, {"outlook", "x"}, {"fastmail", "x"}, {"icloud", "x"}, {"yahoo", "x"}, {"livemail", "mail.livemail.co.uk"}, {NULL, NULL}};
static const Provider *provider_by_id(const char *id) { for (Provider *p = kept; p->id; p++) if (!strcmp(p->id, id)) return p; return NULL; }
static const Provider *provider_for_email(const char *e) { (void)e; return NULL; }
static void use_provider(Account *a, const Provider *p) { a->provider = g_strdup(p->id); a->imap_host = g_strdup(p->imap_host); a->smtp_host = g_strdup("smtp"); }
static char *domain_of(const char *e) { return g_strdup(strchr(e, '@') + 1); }
static const char *mx, *answers;
static char *mx_of(const char *d) { (void)d; return g_strdup(mx); }
static GString *asked;
static int count;        /* the ports that were asked, */
static double slowest;   /* and how long it took, if one that says nothing takes a second */
static GMutex lock;
typedef enum { PORT_GOOD, PORT_OTHER, PORT_SLOW, PORT_NOBODY, PORT_NO_NAME } PortIs;
static PortIs ask_port(const char *h, int port)
{
	char *w = g_strdup_printf(" %s:%d", h, port);
	const char *at = strstr(answers, w), *more = at ? at + strlen(w) : "";
	PortIs is = !at ? PORT_NOBODY : g_str_has_prefix(more, "=slow") ? PORT_SLOW : g_str_has_prefix(more, "=odd") ? PORT_OTHER : PORT_GOOD;
	g_mutex_lock(&lock);
	g_string_append(asked, w);
	count++;
	g_mutex_unlock(&lock);
	if (is == PORT_SLOW)
		g_usleep(100000);
	g_free(w);
	return is;
}
G_GNUC_UNUSED static gboolean answers_tls(const char *h, int port) { return ask_port(h, port) == PORT_GOOD; }    /* (an older account.c's) */
G_GNUC_UNUSED static gboolean given_up(const Account *a) { return a->stop && g_atomic_int_get(a->stop); }
G_GNUC_UNUSED static Account *account_new(void) { return g_new0(Account, 1); }
G_GNUC_UNUSED static void account_free(Account *a) { g_free(a); }
/* What a settings file has: "pop" (POP3 and SMTP), "smtp" (only that is of use), "oauth", or nothing. */
static const char *published = "";
static gboolean look_up(Account *a, const char *d, GString *l, gboolean *o, Account *aside, ...)
{
	(void)a; (void)d; (void)l;
	*o = !strcmp(published, "oauth");
	if (!strcmp(published, "pop") || !strcmp(published, "smtp")) {
		Account *f = aside ? aside : a;         /* (it was taken at once) */
		if (!strcmp(published, "pop")) {
			f->imap_host = g_strdup("pop.listed.net"), f->imap_port = 995, f->imap_sec = SEC_TLS, f->pop = TRUE;
			f->imap_user = g_strdup("me");
		}
		f->smtp_host = g_strdup("smtp.listed.net"), f->smtp_port = 465, f->smtp_sec = SEC_TLS, f->smtp_user = g_strdup("me");
		return !aside && !strcmp(published, "pop");
	}
	return FALSE;
}
#define lookup_domain(...) look_up(__VA_ARGS__, NULL, NULL)
#include "find.inc"

static int bad, kind;      /* kind: IMAP or POP3 asked for */
static int stop, alone;
static void check(gboolean yes, const char *what, double figure)
{
	printf("   %s: %s (%.1f)\n", yes ? "ok" : "FAILED", what, figure);
	bad += !yes;
}
static void look(const char *what, const char *m, const char *who, const char *want)
{
	Account a = {.email = g_strdup("me@example.org"), .want = kind};
	GError *e = NULL;
	mx = m; answers = who; asked = g_string_new(NULL); count = 0;
	a.stop = &stop;
	gint64 t = g_get_monotonic_time();
	gboolean ok = autoconfig_find(&a, NULL, &e);
	slowest = (double)(g_get_monotonic_time() - t) / 100000;
	alone = a.pop_alone;
	char *got = ok ? g_strdup_printf("%s:%d%s %s:%d as %s", a.imap_host, a.imap_port, a.pop ? a.imap_sec == SEC_TLS ? " (POP3)" : " (POP3, STLS)" : "", a.smtp_host, a.smtp_port, a.imap_user ? a.imap_user : "-")
		     : a.imap_host && *a.imap_host && !(a.smtp_host && *a.smtp_host) ? g_strdup_printf("only %s:%d%s", a.imap_host, a.imap_port, a.pop ? " (POP3)" : "") : g_strdup("nothing");
	gboolean same = !strcmp(got, want) && ok == !e;
	printf("   %s: %s: %s%s%s\n", same ? "ok" : "FAILED", what, got, same ? "" : ", wanted ", same ? "" : want);
	bad += !same;
	g_clear_error(&e);
}
int main(void)
{
	look("its own names", "mail.example.org", " imap.example.org:993  smtp.example.org:465 ", "imap.example.org:993 smtp.example.org:465 as me@example.org");
	look("kept by a hosting company", "mx0.keeper.co.uk", " imap.keeper.co.uk:993  smtp.keeper.co.uk:465 ", "imap.keeper.co.uk:993 smtp.keeper.co.uk:465 as me@example.org");
	look("one that says mail, and 587", "mx1.mx.keeper.com.", " mail.keeper.com:993  mail.keeper.com:587 ", "mail.keeper.com:993 mail.keeper.com:587 as me@example.org");
	look("its own names before the company's", "mx0.keeper.co.uk", " mail.example.org:993  mail.example.org:465  imap.keeper.co.uk:993  smtp.keeper.co.uk:465 ", "mail.example.org:993 mail.example.org:465 as me@example.org");
	look("half of each: never mixed", "mx0.keeper.co.uk", " imap.example.org:993  imap.keeper.co.uk:993  smtp.keeper.co.uk:465 ", "imap.keeper.co.uk:993 smtp.keeper.co.uk:465 as me@example.org");
	look("a filter in front that has no mailboxes", "in.filter.com", "", "nothing");
	look("no mail at all", NULL, "", "nothing");
	look("kept by Google", "aspmx.l.google.com", "", "imap.gmail.com:0 smtp:0 as -");
	look("kept by Fasthosts", "mailserver.livemail.co.uk", "", "mail.livemail.co.uk:0 smtp:0 as -");
	/* POP3: where only that answers, or when it's asked for */
	const char *all = " imap.example.org:993  pop.example.org:995  smtp.example.org:465 ";
	look("only POP3 answers", "mail.example.org", " pop.example.org:995  smtp.example.org:465 ", "pop.example.org:995 (POP3) smtp.example.org:465 as me@example.org");
	look("...on its old port", "mail.example.org", " mail.example.org:110  mail.example.org:587 ", "mail.example.org:110 (POP3, STLS) mail.example.org:587 as me@example.org");
	look("both", "mail.example.org", all, "imap.example.org:993 smtp.example.org:465 as me@example.org");
	look("IMAP at the company's before its own POP3", "mx0.keeper.co.uk", " pop.example.org:995  smtp.example.org:465  imap.keeper.co.uk:993  smtp.keeper.co.uk:465 ", "imap.keeper.co.uk:993 smtp.keeper.co.uk:465 as me@example.org");
	/* ...and only then: whoever is there for IMAP may be busy or slow today, and an account stays what it's made */
	const char *pop = " pop.example.org:995  smtp.example.org:465 ", *POP = "pop.example.org:995 (POP3) smtp.example.org:465 as me@example.org";
	look("only POP3, and nobody for IMAP", NULL, pop, POP);
	check(alone, "...and it's known that nobody was", alone);
	look("IMAP is slow", NULL, " imap.example.org:993=slow  pop.example.org:995  smtp.example.org:465 ", "nothing");
	look("IMAP hangs up", NULL, " imap.example.org:993=odd  pop.example.org:995  smtp.example.org:465 ", "nothing");
	look("...on its old port", NULL, " mail.example.org:143=odd  pop.example.org:995  smtp.example.org:465 ", "nothing");
	look("the company's IMAP is slow", "mx0.keeper.co.uk", " mail.keeper.co.uk:993=slow  pop.example.org:995  smtp.example.org:465 ", "nothing");
	/* what's found is kept, though there's no outgoing server */
	look("IMAP, but nowhere to send to", NULL, " imap.example.org:993  pop.example.org:995 ", "only imap.example.org:993");
	look("...and both at the company's", "mx0.keeper.co.uk", " imap.example.org:993  mail.keeper.co.uk:143  mail.keeper.co.uk:587 ",
	     "mail.keeper.co.uk:143 mail.keeper.co.uk:587 as me@example.org");
	/* a settings file without IMAP: many are old */
	published = "pop";
	look("only POP3 is published, and IMAP is there", NULL, all, "imap.example.org:993 smtp.example.org:465 as me@example.org");
	look("...and it isn't", NULL, pop, "pop.listed.net:995 (POP3) smtp.listed.net:465 as me");
	look("...and it is, without an outgoing server", NULL, " imap.example.org:993 ", "imap.example.org:993 smtp.listed.net:465 as me@example.org");
	published = "smtp";
	look("only the outgoing server is published", NULL, " imap.example.org:993 ", "imap.example.org:993 smtp.listed.net:465 as me@example.org");
	published = "oauth";
	look("only a sign-in in the browser is published", NULL, all, "nothing");
	published = "";
	/* how many are asked, and for how long */
	look("a domain where all say nothing", "mx0.keeper.co.uk", " imap.example.org:993=slow  mail.example.org:993=slow  imap.keeper.co.uk:993=slow  mail.keeper.co.uk:993=slow "
	     " imap.example.org:143=slow  mail.example.org:143=slow  imap.keeper.co.uk:143=slow  mail.keeper.co.uk:143=slow "
	     " pop.example.org:995=slow  pop3.example.org:995=slow  mail.example.org:995=slow  pop.keeper.co.uk:995=slow  pop3.keeper.co.uk:995=slow  mail.keeper.co.uk:995=slow ", "nothing");
	check(count <= 4, "...is asked once at each name", count);
	check(slowest < 3, "...and all at once: as long as two that say nothing", slowest);
	stop = 1;
	look("given up", NULL, all, "nothing");
	check(count == 0, "...and nobody is asked any more", count);
	stop = 0;
	kind = IN_POP;
	look("both, POP3 asked for", "mail.example.org", all, "pop.example.org:995 (POP3) smtp.example.org:465 as me@example.org");
	kind = IN_IMAP;
	look("only POP3, IMAP asked for", "mail.example.org", " pop.example.org:995  smtp.example.org:465 ", "nothing");
	return bad != 0;
}
