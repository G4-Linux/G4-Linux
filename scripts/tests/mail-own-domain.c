/* SPDX-License-Identifier: GPL-2.0-or-later */
/* mail-own-domain.sh's: how Mail finds the servers of an address at one's own domain (cut out of apps/mail/account.c), with make-believe
 * names and servers: whose mail goes where (mx), and who answers with a certificate that fits (answers). */
#include <gio/gio.h>
#include <stdio.h>
#include <string.h>
#define _(s) s
enum { SEC_TLS = 1, SEC_STARTTLS };
enum { MAIL_ERR_PROTO = 1 };
enum { IN_ANY, IN_IMAP, IN_POP };
#define MAIL_ERROR g_quark_from_static_string("mail")
typedef struct { const char *id, *imap_host; } Provider;
typedef struct { char *email, *provider, *imap_host, *smtp_host, *imap_user, *smtp_user; int imap_port, smtp_port, imap_sec, smtp_sec, want; gboolean pop; } Account;
static Provider kept[] = {{"gmail", "imap.gmail.com"}, {"outlook", "x"}, {"fastmail", "x"}, {"icloud", "x"}, {"yahoo", "x"}, {"livemail", "mail.livemail.co.uk"}, {NULL, NULL}};
static const Provider *provider_by_id(const char *id) { for (Provider *p = kept; p->id; p++) if (!strcmp(p->id, id)) return p; return NULL; }
static const Provider *provider_for_email(const char *e) { (void)e; return NULL; }
static void use_provider(Account *a, const Provider *p) { a->provider = g_strdup(p->id); a->imap_host = g_strdup(p->imap_host); a->smtp_host = g_strdup("smtp"); }
static char *domain_of(const char *e) { return g_strdup(strchr(e, '@') + 1); }
static const char *mx, *answers;
static char *mx_of(const char *d) { (void)d; return g_strdup(mx); }
static GString *asked;
static gboolean answers_tls(const char *h, int port) { char *w = g_strdup_printf(" %s:%d ", h, port); gboolean y = strstr(answers, w) != NULL; g_string_append(asked, w); g_free(w); return y; }
static gboolean lookup_domain(Account *a, const char *d, GString *l, gboolean *o) { (void)a; (void)d; (void)l; (void)o; return FALSE; }
#include "find.inc"

static int bad, kind;      /* kind: IMAP or POP3 asked for */
static void look(const char *what, const char *m, const char *who, const char *want)
{
	Account a = {.email = g_strdup("me@example.org"), .want = kind};
	GError *e = NULL;
	mx = m; answers = who; asked = g_string_new(NULL);
	gboolean ok = autoconfig_find(&a, NULL, &e);
	char *got = ok ? g_strdup_printf("%s:%d%s %s:%d as %s", a.imap_host, a.imap_port, a.pop ? a.imap_sec == SEC_TLS ? " (POP3)" : " (POP3, STLS)" : "", a.smtp_host, a.smtp_port, a.imap_user ? a.imap_user : "-") : g_strdup("nothing");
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
	kind = IN_POP;
	look("both, POP3 asked for", "mail.example.org", all, "pop.example.org:995 (POP3) smtp.example.org:465 as me@example.org");
	kind = IN_IMAP;
	look("only POP3, IMAP asked for", "mail.example.org", " pop.example.org:995  smtp.example.org:465 ", "nothing");
	return bad != 0;
}
