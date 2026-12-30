/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mail's tests, with no window: this file stands in for window.c.
 *
 *   mail-test mime                      reading and writing messages (no server)
 *   mail-test mailboxes                 a list of mailboxes that leaves some out (no server; a data folder of its own)
 *   mail-test imap HOST PORT tls|starttls USER    log in, list, select, fetch
 *   mail-test smtp HOST PORT tls|starttls USER FROM TO   send a message
 *   mail-test sync HOST PORT USER       the worker brings the whole Inbox in (timed)
 *   mail-test faults HOST SMTPPORT IMAPPORT USER LOG   sending to a server that goes wrong, and on a full disk
 *                                       (scripts/tests/mail-faults.py; run by scripts/tests/mail-faults.sh)
 *   mail-test queue PORT add TO SUBJECT | run SECONDS     (mail-faults.sh kills these)
 *   mail-test ops HOST PORT SMTPPORT USER   changes, drafts and sending with the network away, then back
 *                                       (USER's own mailbox: what it adds, it takes away)
 *   mail-test breaks HOST SMTPPORT IMAPPORT USER LOG TIMES [SIZE]   a connection cut, over and over
 *   mail-test damaged                   a damaged store, when Mail starts
 *   mail-test accounts make|show|change three accounts, and one more (scripts/tests/kept-lists.sh damages their file)
 *   mail-test boxes HOST PORT USER      mailboxes made, renamed and deleted
 *   mail-test idle HOST PORT USER SECONDS   the worker waits; a delivery must arrive
 *   mail-test autoconfig EMAIL          find the settings
 *   mail-test apppw HOST                against scripts/tests/mail-fake-provider.py: Gmail's
 *                                       and Yahoo's refusals, and their app passwords
 *   mail-test oauth HOST                against it too: signing in with Google and Microsoft
 *                                       in the (stand-in) browser, XOAUTH2 and OAUTHBEARER,
 *                                       refreshing, revoked, denied, a stranger's request, Cancel
 *   mail-test oauth-off                 with G4_MAIL_OAUTH_CONF empty: what's said instead
 *
 * The password comes from G4_MAIL_TEST_PASSWORD, never the command line. */
#include "mail.h"
#include <stdio.h>
#include <stdlib.h>
#include <curl/curl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>

static int fails, passes;

#define CHECK(cond, ...) do { \
		if (cond) passes++; \
		else { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } \
	} while (0)
#define SAID(t) ((t) ? (t) : "nothing said")
#define SAME(got, want) CHECK(!g_strcmp0((got), (want)), "got [%s] want [%s]", (got) ? (got) : "(null)", (want))

/* ---- Stand-ins for the window ---- */

static GMainLoop *loop;
static GAsyncQueue *events;
sqlite3 *ui_db;
int setting_int(const char *key, int def) { (void)key; return def; }

void ui_event(Event *e)
{
	Event *c = g_new0(Event, 1);
	*c = *e;
	c->acct = g_strdup(e->acct);
	c->text = g_strdup(e->text);
	c->ids = e->ids ? g_array_ref(e->ids) : NULL;
	c->bytes = e->bytes ? g_bytes_ref(e->bytes) : NULL;
	c->cert = cert_info_copy(e->cert);
	if (e->kind == EV_ERROR || e->kind == EV_CERT)
		printf("  event: %s: %s\n", e->kind == EV_CERT ? "certificate" : "error", e->text ? e->text : "");
	g_async_queue_push(events, c);
}

/* ---- MIME ---- */

static Message *parse(const char *s)
{
	GBytes *b = g_bytes_new(s, strlen(s));
	Message *m = mime_parse(b);
	g_bytes_unref(b);
	return m;
}

static void t_headers(void)
{
	char *s;
	s = rfc2047_decode("=?utf-8?q?Hello_W=C3=B6rld?=");
	SAME(s, "Hello Wörld"); g_free(s);
	/* adjacent encoded words: the space between goes */
	s = rfc2047_decode("=?ISO-8859-1?Q?a?= =?ISO-8859-1?Q?b?=");
	SAME(s, "ab"); g_free(s);
	s = rfc2047_decode("=?ISO-8859-1?Q?a?= b");
	SAME(s, "a b"); g_free(s);
	/* a multibyte character split across two words */
	s = rfc2047_decode("=?UTF-8?B?8J+Y?= =?UTF-8?B?gA==?=");
	SAME(s, "😀"); g_free(s);
	s = rfc2047_decode("=?Shift_JIS?B?k/qWe4zq?=");
	SAME(s, "日本語"); g_free(s);
	s = rfc2047_decode("=?koi8-r?B?8NLJ18XU?=");
	SAME(s, "Привет"); g_free(s);
	s = rfc2047_decode("=?gb2312?B?xOO6ww==?=");
	SAME(s, "你好"); g_free(s);
	s = rfc2047_decode("=?windows-1252?Q?caf=E9_=93quoted=94?=");
	SAME(s, "café “quoted”"); g_free(s);
	s = rfc2047_decode("Re:=?utf-8?B?IE3EgW9yaQ==?=");
	SAME(s, "Re: Māori"); g_free(s);
	s = rfc2047_decode("=?utf-8*mi?Q?M=C4=81ori?=");
	SAME(s, "Māori"); g_free(s);
	s = rfc2047_decode("=?x-unknown?Q?plain?=");
	SAME(s, "plain"); g_free(s);
	/* raw Latin-1 in a header */
	s = rfc2047_decode("caf\xe9");
	SAME(s, "café"); g_free(s);
	/* broken words stay as they are */
	s = rfc2047_decode("=?utf-8?Q?no end");
	SAME(s, "=?utf-8?Q?no end"); g_free(s);
	s = rfc2047_decode("=?iso-2022-jp?B?GyRCJEskWyRzGyhC?=");
	SAME(s, "にほん"); g_free(s);
}

static void t_encodings(void)
{
	const char *qp = "caf=C3=A9 =\r\nmore=3d=XY";
	GBytes *b = qp_decode(qp, strlen(qp), FALSE);
	gsize n;
	const char *d = g_bytes_get_data(b, &n);
	char *s = g_strndup(d, n);
	SAME(s, "café more==XY");
	g_free(s);
	g_bytes_unref(b);
	const char *b64 = "SGVs\r\nbG8g\nV29y bGQ";
	b = b64_decode(b64, strlen(b64));
	d = g_bytes_get_data(b, &n);
	s = g_strndup(d, n);
	SAME(s, "Hello World");
	g_free(s);
	g_bytes_unref(b);
	const char *uu = "begin 644 hi.txt\n,2&5L;&\\@=V]R;&0*\n`\nend\n";
	b = uu_decode(uu, strlen(uu));
	d = g_bytes_get_data(b, &n);
	s = g_strndup(d, n);
	SAME(s, "Hello world\n");
	g_free(s);
	g_bytes_unref(b);
	/* charsets */
	s = charset_to_utf8("\x93hi\x94", 4, "iso-8859-1");
	SAME(s, "“hi”");
	g_free(s);
	s = charset_to_utf8("\xfe\xff\x00h\x00i", 6, "utf-16");
	SAME(s, "hi");
	g_free(s);
	/* a NUL isn't the end of a text */
	s = charset_to_utf8("k\xc4\x81\0k\xc4\x81\0\0p\xc5\x8d\0", 13, "utf-8");
	SAME(s, "kākāpō");
	g_free(s);
	s = charset_to_utf8("caf\xe9\0 au\0 lait", 14, "iso-8859-1");
	SAME(s, "café au lait");
	g_free(s);
	s = charset_to_utf8("\0h\0\0\0i", 6, "utf-16");
	SAME(s, "hi");
	g_free(s);
	s = charset_to_utf8("\xfe\xff\0h\0i", 6, "unicode");      /* (the C library's other names for it: the NULs belong there too) */
	SAME(s, "hi");
	g_free(s);
	s = charset_to_utf8("\0h\0i", 4, "unicodebig");
	SAME(s, "hi");
	g_free(s);
	s = charset_to_utf8("\x00h\x00i", 4, "utf-16");    /* no mark: big-endian, as RFC 2781 says */
	SAME(s, "hi");
	g_free(s);
	s = charset_to_utf8("bad \xff\xfe utf8", 12, "utf-8");
	CHECK(g_utf8_validate(s, -1, NULL), "valid utf-8 out of bad input");
	g_free(s);
	s = charset_to_utf8("plain", 5, "no-such-charset");
	SAME(s, "plain");
	g_free(s);
	s = mutf7_decode("Entw&APw-rfe");
	SAME(s, "Entwürfe");
	char *e = mutf7_encode(s);
	SAME(e, "Entw&APw-rfe");
	g_free(s);
	g_free(e);
	s = mutf7_decode("&ZeVnLIqe-");
	SAME(s, "日本語");
	g_free(s);
	s = mutf7_decode("A&-B");
	SAME(s, "A&B");
	g_free(s);
	gint64 t = parse_rfc5322_date("Tue, 15 Dec 2026 13:45:00 +1300");
	CHECK(t == 1797295500, "date %" G_GINT64_FORMAT, t);
	t = parse_rfc5322_date("15 Dec 26 00:45 GMT");
	CHECK(t == 1797295500, "two-digit year %" G_GINT64_FORMAT, t);
	t = parse_rfc5322_date("Tue Dec 15 00:45:00 2026");
	CHECK(t == 1797295500, "asctime-like %" G_GINT64_FORMAT, t);
	CHECK(parse_rfc5322_date("garbage") == 0, "garbage date");
}

static void t_mime(void)
{
	const char *msg =
		"From: =?utf-8?Q?K=C4=ABri?= <kiri@example.nz>\r\n"
		"To: \"Smith, Ann\" <ann@example.com>, bob@example.com (Bob B)\r\n"
		"Subject: =?UTF-8?B?VMSTIHJlbyA=?=\r\n"
		"  =?UTF-8?B?TcSBb3Jp?=\r\n"
		"Date: Tue, 15 Dec 2026 13:45:00 +1300\r\n"
		"Message-ID: <abc@example.nz>\r\n"
		"MIME-Version: 1.0\r\n"
		"Content-Type: multipart/mixed; boundary=\"outer\"\r\n"
		"\r\n"
		"preamble\r\n"
		"--outer\r\n"
		"Content-Type: multipart/alternative; boundary=inner\r\n"
		"\r\n"
		"--inner\r\n"
		"Content-Type: text/plain; charset=iso-8859-1\r\n"
		"Content-Transfer-Encoding: quoted-printable\r\n"
		"\r\n"
		"Caf=E9 au lait\r\n"
		"--inner\r\n"
		"Content-Type: text/html; charset=utf-8\r\n"
		"\r\n"
		"<p>Caf\xc3\xa9 <b>au</b> lait</p>\r\n"
		"--inner--\r\n"
		"--outer\r\n"
		"Content-Type: application/pdf; name*0*=UTF-8''%E2%82%AC%20; name*1=\"report.pdf\"\r\n"
		"Content-Disposition: attachment\r\n"
		"Content-Transfer-Encoding: base64\r\n"
		"\r\n"
		"JVBERi0xLjQK\r\n"
		"--outer\r\n"
		"Content-Type: application/octet-stream\r\n"
		"Content-Disposition: attachment; filename=\"=?utf-8?B?77yh77yi77yj?=.bin\"\r\n"
		"Content-Transfer-Encoding: x-uuencode\r\n"
		"\r\n"
		"begin 644 x\n#86)C\n`\nend\n"
		"--outer\r\n"
		"Content-Type: text/plain; name=../../etc/passwd\r\n"
		"\r\n"
		"sneaky\r\n"
		"--outer--\r\n"
		"epilogue\r\n";
	Message *m = parse(msg);
	SAME(m->subject, "Tē reo Māori");
	SAME(m->from, "Kīri <kiri@example.nz>");
	SAME(m->msgid, "<abc@example.nz>");
	CHECK(m->date == 1797295500, "date");
	gboolean html;
	const Part *p = mime_best_text(m, FALSE, &html);
	CHECK(p && !html, "plain chosen");
	char *t = p ? mime_part_text(p) : NULL;
	SAME(t, "Café au lait");
	g_free(t);
	p = mime_best_text(m, TRUE, &html);
	CHECK(p && html, "html chosen");
	GPtrArray *att = g_ptr_array_new();
	mime_attachments(m, att);
	CHECK(att->len == 3, "3 attachments, got %u", att->len);
	if (att->len == 3) {
		const Part *a = att->pdata[0];
		SAME(a->filename, "€ report.pdf");
		GBytes *b = mime_decode_body(a);
		CHECK(g_bytes_get_size(b) == 9 && !memcmp(g_bytes_get_data(b, NULL), "%PDF-1.4\n", 9), "pdf bytes");
		g_bytes_unref(b);
		a = att->pdata[1];
		SAME(a->filename, "ＡＢＣ.bin");
		b = mime_decode_body(a);
		CHECK(g_bytes_get_size(b) == 3 && !memcmp(g_bytes_get_data(b, NULL), "abc", 3), "uuencoded bytes");
		g_bytes_unref(b);
		a = att->pdata[2];
		SAME(a->filename, "passwd");      /* no path, ever */
	}
	g_ptr_array_free(att, TRUE);
	mime_free(m);

	/* no MIME at all, LF line ends, 8-bit body with no charset */
	m = parse("Subject: hi\nFrom: a@b.c\n\nKia ora \xe2\x80\x94 t\xe9na koe\n");
	p = mime_best_text(m, FALSE, &html);
	t = p ? mime_part_text(p) : NULL;
	CHECK(t && g_utf8_validate(t, -1, NULL) && g_str_has_prefix(t, "Kia ora"), "8-bit without a charset");
	g_free(t);
	mime_free(m);

	/* a multipart with no closing boundary, and a boundary-like line that isn't */
	m = parse("Content-Type: multipart/mixed; boundary=b\n\n--b\nContent-Type: text/plain\n\n--bx not a boundary\nend\n--b\n"
		  "Content-Type: text/plain\n\nsecond");
	CHECK(m->root->kids && m->root->kids->len == 2, "unclosed multipart: %u parts", m->root->kids ? m->root->kids->len : 0);
	p = mime_best_text(m, FALSE, &html);
	t = p ? mime_part_text(p) : NULL;
	SAME(t, "--bx not a boundary\nend");
	g_free(t);
	mime_free(m);

	/* nesting bombs stop */
	GString *bomb = g_string_new(NULL);
	for (int i = 0; i < 200; i++)
		g_string_append_printf(bomb, "Content-Type: multipart/mixed; boundary=b%d\n\n--b%d\n", i, i);
	m = parse(bomb->str);
	CHECK(m->root != NULL, "deep nesting parsed");
	mime_free(m);
	g_string_free(bomb, TRUE);

	/* A part with nothing in it, whatever its lines end in: nothing, not what stands behind it */
	for (int i = 0; i < 2; i++) {
		m = parse(i ? "Content-Type: multipart/mixed; boundary=b\r\n\r\n--b\r\n\r\n--b--\r\n" : "Content-Type: multipart/mixed; boundary=b\n\n--b\n\n--b--\n");
		CHECK(m->root->kids && m->root->kids->len == 1 && ((Part *)m->root->kids->pdata[0])->body_len == 0, "an empty part (%s)", i ? "CR LF" : "LF");
		mime_free(m);
	}

	/* format=flowed */
	m = parse("Content-Type: text/plain; format=flowed; delsp=no\n\nThis is \nflowed text.\n> quoted \n> more\n-- \nsig\n");
	p = mime_best_text(m, FALSE, &html);
	t = mime_part_text(p);
	SAME(t, "This is flowed text.\n> quoted more\n-- \nsig\n");
	g_free(t);
	mime_free(m);

	/* message/rfc822 inside */
	m = parse("Content-Type: multipart/mixed; boundary=z\n\n--z\nContent-Type: text/plain\n\nSee below\n--z\n"
		  "Content-Type: message/rfc822\n\nSubject: inner\nFrom: x@y.z\n\nInner body\n--z--\n");
	att = g_ptr_array_new();
	mime_attachments(m, att);
	CHECK(att->len == 1 && !strcmp(((Part *)att->pdata[0])->type, "message"), "forwarded message is an attachment");
	g_ptr_array_free(att, TRUE);
	mime_free(m);
}

static void t_addresses(void)
{
	GPtrArray *a = addr_parse("\"Smith, Ann\" <ann@example.com>, bob@example.com (Bob B), =?utf-8?Q?K=C4=ABri?= <k@x.nz>,"
				  " Team: c@d.e, f@g.h;, <bare@angle.nz>");
	CHECK(a->len == 6, "6 addresses, got %u", a->len);
	if (a->len == 6) {
		SAME(((Addr *)a->pdata[0])->name, "Smith, Ann");
		SAME(((Addr *)a->pdata[0])->addr, "ann@example.com");
		SAME(((Addr *)a->pdata[1])->name, "Bob B");
		SAME(((Addr *)a->pdata[2])->name, "Kīri");
		SAME(((Addr *)a->pdata[3])->addr, "c@d.e");
		SAME(((Addr *)a->pdata[5])->addr, "bare@angle.nz");
		char *f = addr_format(a->pdata[0]);
		SAME(f, "\"Smith, Ann\" <ann@example.com>");
		g_free(f);
	}
	addr_list_free(a);
	CHECK(addr_valid("a@b.nz") && !addr_valid("a@b") && !addr_valid("a b@c.nz") && !addr_valid("@c.nz") &&
	      addr_valid("x@localhost"), "address validity");
}

static void t_html(void)
{
	const char *h = "<html><head><title>T</title><style>p{color:red}</style></head><body>"
			"<p>Kia&nbsp;ora &amp; welcome</p><script>alert(1)</script>"
			"<ul><li>one</li><li>two</li></ul><a href=\"https://g4linux.com/x\">the site</a>"
			"<blockquote>quoted<br>line</blockquote>&#x1F600;&#8212;</body></html>";
	char *t = html_to_text(h, strlen(h));
	SAME(t, "Kia ora & welcome\n\n• one\n• two\nthe site <https://g4linux.com/x>\n> quoted\n> line\n😀—");
	g_free(t);
	CHECK(html_has_remote("<img src=\"https://t.example/pixel.gif\">"), "remote img");
	CHECK(html_has_remote("<div style=\"background:url( //x.y/z)\">"), "remote css");
	CHECK(!html_has_remote("<img src=\"cid:abc\"><a href=\"https://x\">link</a>"), "cid and links aren't remote");
	/* what a sender can make long comes out not many times its size, and soon */
	GString *big = g_string_new(NULL);
	for (int i = 0; i < 20000; i++)
		g_string_append(big, "<br><p>");
	for (int i = 0; i < 4000; i++)
		g_string_append(big, "<blockquote><ul>");
	for (int i = 0; i < 4000; i++)
		g_string_append(big, "<li>x<br>y");
	t = html_to_text(big->str, big->len);
	CHECK(strlen(t) < 4 * big->len, "deep quotes: %zu bytes from %zu", strlen(t), big->len);
	g_free(t);
	g_string_truncate(big, 0);
	for (int i = 0; i < 20000; i++)
		g_string_append(big, "=?a?B? ");
	t = rfc2047_decode(big->str);
	SAME(t, big->str);
	g_free(t);
	g_string_assign(big, "<img src=");
	for (int i = 0; i < 100000; i++)
		g_string_append_c(big, ' ');
	g_string_append(big, "x><img src=//t.example/p>");
	CHECK(html_has_remote(big->str), "remote after many spaces");
	g_string_free(big, TRUE);
	t = make_preview("Hi Ann,\n\nThe photos are attached.\n\nOn Tue, Bob wrote:\n> old stuff\n", 200);
	SAME(t, "Hi Ann, The photos are attached.");
	g_free(t);
}

/* The message answered can have a lone CR in its Message-ID: some servers take one for a line's end, and "." after it for the message's. */
static void t_lone_ends(void)
{
	static const char raw[] = "From: b@example.org\r\nSubject: x\r\nMessage-ID: <a\r.\rMAIL FROM:b@example.org>\r\n"
				  "References: <c\r.\rd@example.org>\r\n\r\nHello\r.\rthere\r\n";
	GBytes *in = g_bytes_new_static(raw, sizeof raw - 1);
	Message *m = mime_parse(in);
	Outgoing o = {.from_addr = (char *)"a@example.org", .to = (char *)"b@example.org", .subject = m->subject, .body = (char *)"Hello\r.\rthere\n",
		      .in_reply_to = m->msgid, .references = m->refs};
	GBytes *b = build_message(&o, NULL);
	gsize n = 0, lone = 0;
	const char *d = b ? g_bytes_get_data(b, &n) : NULL;
	for (gsize i = 0; i < n; i++)
		lone += (d[i] == '\r' && (i + 1 == n || d[i + 1] != '\n')) || (d[i] == '\n' && (!i || d[i - 1] != '\r'));
	CHECK(n && g_strstr_len(d, (gssize)n, "In-Reply-To: <a") && !lone, "a reply has whole line ends only (%d lone)", (int)lone);
	g_bytes_unref(b);
	g_free(o.msgid);
	mime_free(m);
	g_bytes_unref(in);
}

static void t_build(void)
{
	Outgoing o = {0};
	o.from_name = "Kīri Te Kanawa";
	o.from_addr = "kiri@g4test.nz";
	o.to = "\"Smith, Ann\" <ann@example.com>, Bjørn <bjorn@example.no>";
	o.cc = "";
	o.bcc = "secret@example.com";
	o.subject = "Hui at the marae — Tēnā koutou, a long subject line that must be folded properly across lines";
	o.body = "Kia ora koutou,\n\nFrom now on, = signs and long lines like this one which goes on and on past seventy-six columns are fine.\n.\n-- \nKīri\n";
	o.attachments = g_ptr_array_new_with_free_func((GDestroyNotify)attach_free);
	Attach *a = g_new0(Attach, 1);
	a->data = g_bytes_new("\x00\x01\x02\xff", 4);
	a->name = g_strdup("Pānui €.bin");
	g_ptr_array_add(o.attachments, a);
	GError *e = NULL;
	GBytes *b = build_message(&o, &e);
	CHECK(b != NULL, "built: %s", e ? e->message : "");
	if (b) {
		gsize n;
		const char *d = g_bytes_get_data(b, &n);
		/* every line ends CRLF and is at most 78 characters */
		gboolean crlf = TRUE, short_lines = TRUE;
		const char *line = d;
		for (gsize i = 0; i < n; i++)
			if (d[i] == '\n') {
				if (i == 0 || d[i - 1] != '\r')
					crlf = FALSE;
				if (d + i - line > 79)
					short_lines = FALSE;
				line = d + i + 1;
			}
		CHECK(crlf, "CRLF line ends");
		CHECK(short_lines, "lines of 78 or fewer");
		CHECK(g_strstr_len(d, n, "secret@example.com"), "the copy that's kept has its Bcc");
		GBytes *out = without_bcc(b);
		CHECK(!g_strstr_len(g_bytes_get_data(out, NULL), g_bytes_get_size(out), "secret@example.com"), "no Bcc in the copy that's sent");
		CHECK(g_strstr_len(g_bytes_get_data(out, NULL), g_bytes_get_size(out), "\r\nSubject:"), "the rest is as it was");
		g_bytes_unref(out);
		static const char fold[] = "To: a@b.c\r\nBCC: x@y.z,\r\n w@y.z\r\nSubject: s\r\n\r\nBcc: in the text\r\n";
		GBytes *fb = g_bytes_new_static(fold, sizeof fold - 1);
		out = without_bcc(fb);
		char *ft = g_strndup(g_bytes_get_data(out, NULL), g_bytes_get_size(out));
		SAME(ft, "To: a@b.c\r\nSubject: s\r\n\r\nBcc: in the text\r\n");
		g_free(ft);
		g_bytes_unref(out);
		g_bytes_unref(fb);
		CHECK(!g_strstr_len(d, n, "User-Agent") && !g_strstr_len(d, n, "X-Mailer"), "no program name");
		Message *m = mime_parse(b);
		SAME(m->subject, o.subject);
		GPtrArray *to = addr_parse(m->to);
		CHECK(to->len == 2, "two To");
		if (to->len == 2) {
			SAME(((Addr *)to->pdata[0])->name, "Smith, Ann");
			SAME(((Addr *)to->pdata[1])->name, "Bjørn");
		}
		addr_list_free(to);
		gboolean html;
		const Part *p = mime_best_text(m, FALSE, &html);
		char *t = p ? mime_part_text(p) : NULL;
		SAME(t, o.body);
		g_free(t);
		GPtrArray *att = g_ptr_array_new();
		mime_attachments(m, att);
		CHECK(att->len == 1, "one attachment back");
		if (att->len == 1) {
			SAME(((Part *)att->pdata[0])->filename, "Pānui €.bin");
			GBytes *ab = mime_decode_body(att->pdata[0]);
			CHECK(g_bytes_get_size(ab) == 4 && !memcmp(g_bytes_get_data(ab, NULL), "\x00\x01\x02\xff", 4), "attachment bytes");
			g_bytes_unref(ab);
		}
		g_ptr_array_free(att, TRUE);
		mime_free(m);
		g_bytes_unref(b);
	}
	g_clear_pointer(&o.msgid, g_free);
	b = build_message(&o, NULL);
	CHECK(b && g_strstr_len(g_bytes_get_data(b, NULL), g_bytes_get_size(b), "Bcc: secret@example.com"), "Bcc kept in a draft");
	if (b)
		g_bytes_unref(b);
	o.to = "not an address";
	g_clear_pointer(&o.msgid, g_free);
	b = build_message(&o, &e);
	CHECK(!b && e, "a bad address is refused");
	g_clear_error(&e);
	g_ptr_array_free(o.attachments, TRUE);
	g_free(o.msgid);

	/* an answer to an invitation: the words, and the same for a calendar */
	const char *ics = "BEGIN:VCALENDAR\r\nMETHOD:REPLY\r\nBEGIN:VEVENT\r\nSUMMARY:Kai \xc4\x81\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
	Outgoing r = {.from_name = "Aroha", .from_addr = "aroha@example.com", .to = "mere@example.org", .subject = "Accepted: Kai",
		      .body = "Aroha has accepted.\n", .method = "REPLY", .calendar = g_bytes_new_static(ics, strlen(ics))};
	b = build_message(&r, NULL);
	CHECK(b != NULL, "an answer is built");
	if (b) {
		Message *m = mime_parse(b);
		const Part *root = m->root;
		CHECK(!strcmp(root->subtype, "alternative") && root->kids && root->kids->len == 2, "words and a calendar part");
		if (root->kids && root->kids->len == 2) {
			const Part *c = root->kids->pdata[1];
			char *t = mime_part_text(c);
			CHECK(!strcmp(c->type, "text") && !strcmp(c->subtype, "calendar") && t && strstr(t, "SUMMARY:Kai \xc4\x81"), "the calendar part: %s", t ? t : "");
			g_free(t);
			CHECK(g_strstr_len(g_bytes_get_data(b, NULL), g_bytes_get_size(b), "text/calendar; charset=utf-8; method=REPLY"), "its method");
		}
		mime_free(m);
		g_bytes_unref(b);
	}
	g_bytes_unref(r.calendar);
	g_free(r.msgid);
}

static void t_imap_parse(void)
{
	const char *l = "(UID 42 FLAGS (\\Seen $Forwarded) ENVELOPE (\"Tue, 15 Dec 2026 13:45:00 +1300\" "
			"\"=?utf-8?Q?Kia_ora?=\" ((\"Ann\" NIL \"ann\" \"example.com\")) NIL NIL NIL NIL NIL NIL \"<m@x>\") "
			"BODY[HEADER.FIELDS (REFERENCES)] \"\")";
	Node *n = imap_parse_string(l, strlen(l));
	CHECK(n && n->kids->len == 1, "one list");
	Node *f = n ? n->kids->pdata[0] : NULL;
	CHECK(f && f->t == N_LIST && f->kids->len == 8, "8 items, got %u", f ? f->kids->len : 0);
	if (f && f->kids->len == 8) {
		Node *k = f->kids->pdata[6];
		SAME(k->s, "BODY[HEADER.FIELDS (REFERENCES)]");
		CHECK(flags_from_node(f->kids->pdata[3]) == (F_SEEN | F_FORWARDED), "flags");
	}
	node_free(n);
	guint32 u[] = {1, 2, 3, 5, 7, 8, 9, 20};
	/* a bracket that closes nothing once took all the memory there is */
	n = imap_parse_string("X ) (a) )", 9);
	CHECK(n && n->kids->len == 2, "stray bracket");
	node_free(n);
	char *s = uidset_from_array(u, 8);
	SAME(s, "1:3,5,7:9,20");
	g_free(s);
}

/* ---- App passwords: what the providers say, and what Mail makes of it ---- */

static void t_app_password_units(void)
{
	CHECK(imap_refusal_is_auth("[ALERT] Application-specific password required: "
				   "https://support.google.com/accounts/answer/185833 (Failure)"), "Gmail's app-password alert");
	CHECK(imap_refusal_is_auth("[AUTHENTICATIONFAILED] Invalid credentials (Failure)"), "Gmail's invalid credentials");
	CHECK(imap_refusal_is_auth("[ALERT] Please log in via your web browser: "
				   "https://support.google.com/mail/accounts/answer/78754 (Failure)"), "Gmail's web-browser alert");
	CHECK(imap_refusal_is_auth("[ALERT] Please verify your account by going to https://login.yahoo.com"), "a verify alert");
	CHECK(!imap_refusal_is_auth("[ALERT] Your mailbox is almost full"), "an alert about something else");
	CHECK(!imap_refusal_is_auth("[TRYCREATE] No folder"), "another code");
	char *c = app_password_clean("abcd efgh ijkl mnop");
	SAME(c, "abcdefghijklmnop");
	g_free(c);
	c = app_password_clean(" abcd\u00a0efgh\u202fijkl\tmnop\n");
	SAME(c, "abcdefghijklmnop");
	g_free(c);
	c = app_password_clean("abcd-efgh-ijkl-mnop");   /* (hyphens are part of some) */
	SAME(c, "abcd-efgh-ijkl-mnop");
	g_free(c);
	Account *a = account_new();
	g_free(a->provider);
	a->provider = g_strdup("other");
	a->imap_host = g_strdup("IMAP.gmail.com");
	const Provider *p = provider_for_account(a);
	SAME(p ? p->id : NULL, "gmail");
	const AppPassword *apw = app_password_for(a);
	CHECK(apw && apw->length == 16 && strstr(apw->url, "myaccount.google.com/apppasswords"), "Google's app passwords page");
	SAME(apw ? apw->button : NULL, "Open Google’s App Passwords Page");
	g_free(a->imap_host);
	a->imap_host = g_strdup("imap.xtra.co.nz");
	CHECK(!app_password_for(a), "Xtra takes the normal password");
	g_free(a->provider);
	a->provider = g_strdup("yahoo");
	apw = app_password_for(a);
	CHECK(apw && !strcmp(apw->who, "Yahoo"), "Yahoo's");
	account_free(a);
	CHECK(provider_for_email("someone@googlemail.com") && provider_for_email("someone@googlemail.com")->app_password,
	      "googlemail.com is Google's, app password up front");
	/* An address at Fasthosts itself; one at a domain of one's own is mail-own-domain.sh's. */
	a = account_new();
	a->email = g_strdup("someone@livemail.co.uk");
	account_use_provider(a, provider_for_email(a->email));
	SAME(a->imap_host, "mail.livemail.co.uk");
	SAME(a->smtp_host, "smtp.livemail.co.uk");
	SAME(a->imap_user, "someone@livemail.co.uk");
	SAME(a->smtp_user, "someone@livemail.co.uk");
	CHECK(a->imap_port == 993 && a->imap_sec == SEC_TLS && a->smtp_port == 465 && a->smtp_sec == SEC_TLS, "Fasthosts: TLS on 993 and 465");
	CHECK(!app_password_for(a), "Fasthosts takes the address's own password");
	account_free(a);
}

/* ---- Signing in with Google and Microsoft: the parts that need no server ---- */

static void t_oauth_units(void)
{
	/* RFC 7636, appendix B */
	char *c = oauth_pkce_challenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
	SAME(c, "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
	g_free(c);
	const char *j = "{ \"access_token\" : \"ya29.a\\\"b\\\\c\\/d\", \"expires_in\": 3599,"
			" \"nested\": {\"refresh_token\": \"no\", \"a\": [1, {\"b\": \"}\"}]},"
			" \"refresh_token\":\"1//0e\", \"u\": \"\\u00e9\\ud83d\\ude00\", \"t\": true }";
	char *v = oauth_json_get(j, "access_token");
	SAME(v, "ya29.a\"b\\c/d");
	g_free(v);
	v = oauth_json_get(j, "expires_in");
	SAME(v, "3599");
	g_free(v);
	v = oauth_json_get(j, "refresh_token");
	SAME(v, "1//0e");   /* the top level's, not the nested one */
	g_free(v);
	v = oauth_json_get(j, "u");
	SAME(v, "é😀");
	g_free(v);
	v = oauth_json_get(j, "t");
	SAME(v, "true");
	g_free(v);
	CHECK(!oauth_json_get(j, "b") && !oauth_json_get(j, "missing") && !oauth_json_get("[1]", "a") && !oauth_json_get("", "a"),
	      "absent keys");
	v = oauth_json_get("{\"error\":\"invalid_grant\",\"error_codes\":[70000],\"error_description\":\"AADSTS70000: no\"}",
			   "error_description");
	SAME(v, "AADSTS70000: no");
	g_free(v);
	v = oauth_json_get("{\"a\":\"unterminated", "a");   /* (whatever it is, no crash) */
	g_free(v);
	/* Brackets that don't match, or go far down, end the search; they once kept it going for ever. */
	CHECK(!oauth_json_get("{\"x\":[}],\"y\":1}", "z"), "a wrong bracket");
	char *deep = g_strnfill(4000, '['), *dj = g_strconcat("{\"x\":", deep, "}", NULL);
	CHECK(!oauth_json_get(dj, "z"), "deep brackets");
	g_free(deep);
	g_free(dj);
	const Provider *g = provider_by_id("gmail"), *o = provider_by_id("outlook"), *y = provider_by_id("yahoo");
	SAME(oauth_service_for_provider(g), "google");
	SAME(oauth_service_for_provider(o), "microsoft");
	CHECK(!oauth_service_for_provider(y), "Yahoo: no sign-in of Mail's");
	SAME(oauth_name("microsoft"), "Microsoft");
}

/* ---- Against a server ---- */

static Account *test_account(int argc, char **argv, int first)
{
	Account *a = account_new();
	a->id = g_strdup("t1");
	a->imap_host = g_strdup(argv[first]);
	a->imap_port = atoi(argv[first + 1]);
	a->imap_sec = SEC_TLS;
	a->email = g_strdup(argc > first + 2 ? argv[first + 2] : "test@example.com");
	a->imap_user = g_strdup(a->email);
	a->smtp_host = g_strdup(argv[first]);
	a->smtp_port = 465;
	a->desc = g_strdup("Test");
	const char *pw = g_getenv("G4_MAIL_TEST_PASSWORD");
	if (pw)
		secret_store(a->id, pw, NULL);
	if (!accounts)
		accounts = g_ptr_array_new();
	g_ptr_array_add(accounts, a);
	return a;
}

static int t_imap(int argc, char **argv)
{
	if (argc < 6)
		return 2;
	GError *e = NULL;
	gint64 t0 = g_get_monotonic_time();
	Imap *im = imap_connect(argv[2], atoi(argv[3]), !strcmp(argv[4], "tls"), argv[5], g_getenv("G4_MAIL_TEST_PASSWORD"), FALSE, &e);
	if (!im) {
		printf("connect: %s (code %d)\n", e->message, e->code);
		CertInfo *c = conn_take_cert_problem();
		if (c)
			printf("certificate: %s | %s | %s\n", c->subject, c->sha256, c->problem);
		cert_info_free(c);
		return 1;
	}
	printf("connected in %d ms: %s\n", (int)((g_get_monotonic_time() - t0) / 1000), imap_tls_summary(im));
	printf("IDLE %d CONDSTORE %d ESEARCH %d MOVE %d UIDPLUS %d PREVIEW %d LIST-STATUS %d SPECIAL-USE %d\n",
	       imap_has(im, "IDLE"), imap_has(im, "CONDSTORE"), imap_has(im, "ESEARCH"), imap_has(im, "MOVE"),
	       imap_has(im, "UIDPLUS"), imap_has(im, "PREVIEW"), imap_has(im, "LIST-STATUS"), imap_has(im, "SPECIAL-USE"));
	GPtrArray *fs = g_ptr_array_new();
	if (!imap_list(im, fs, &e)) {
		printf("list: %s\n", e->message);
		return 1;
	}
	for (guint i = 0; i < fs->len; i++) {
		ImapFolder *f = fs->pdata[i];
		printf("  folder %-20s role %d total %d unseen %d\n", f->name, f->role, f->total, f->unseen);
	}
	ImapSelected sel;
	if (!imap_select(im, "INBOX", FALSE, &sel, &e)) {
		printf("select: %s\n", e->message);
		return 1;
	}
	printf("INBOX: %u messages, uidvalidity %u, uidnext %u, modseq %" G_GUINT64_FORMAT "\n", sel.exists, sel.uidvalidity,
	       sel.uidnext, sel.modseq);
	GArray *uids = g_array_new(FALSE, FALSE, sizeof(guint32));
	t0 = g_get_monotonic_time();
	imap_uid_search(im, "ALL", uids, &e);
	printf("UID SEARCH ALL: %u in %d ms\n", uids->len, (int)((g_get_monotonic_time() - t0) / 1000));
	if (uids->len) {
		guint take = MIN(uids->len, 400);
		char *set = uidset_from_array(&g_array_index(uids, guint32, uids->len - take), take);
		GPtrArray *hs = g_ptr_array_new_with_free_func((GDestroyNotify)imap_header_free);
		t0 = g_get_monotonic_time();
		gboolean ok = imap_fetch_headers(im, set, TRUE, hs, &e);
		printf("headers of the newest %u: %s, %u in %d ms\n", take, ok ? "ok" : e->message, hs->len,
		       (int)((g_get_monotonic_time() - t0) / 1000));
		if (hs->len) {
			ImapHeader *h = hs->pdata[hs->len - 1];
			printf("  newest: uid %u from [%s] subject [%s] attach %d preview [%.60s] text %s/%s/%s\n", h->uid,
			       h->from_name ? h->from_name : h->from_addr, h->subject, h->attach, h->preview ? h->preview : "",
			       h->text_section ? h->text_section : "-", h->text_encoding ? h->text_encoding : "-",
			       h->text_charset ? h->text_charset : "-");
			GBytes *b = imap_fetch_message(im, h->uid, &e);
			printf("  whole message: %" G_GSIZE_FORMAT " bytes\n", b ? g_bytes_get_size(b) : 0);
			if (b)
				g_bytes_unref(b);
		}
		g_ptr_array_free(hs, TRUE);
		g_free(set);
	}
	imap_close(im);
	return 0;
}

/* heads HOST PORT USER [SET]: all that a list shows of these messages, one line each (see scripts/tests/mail-choosy.sh) */
static int t_heads(int argc, char **argv)
{
	if (argc < 5)
		return 2;
	int left = 3;   /* a server may hang up; Mail comes back */
	GPtrArray *hs = g_ptr_array_new_with_free_func((GDestroyNotify)imap_header_free);
	while (left--) {
		GError *e = NULL;
		ImapSelected sel;
		Imap *im = imap_connect(argv[2], atoi(argv[3]), TRUE, argv[4], g_getenv("G4_MAIL_TEST_PASSWORD"), FALSE, &e);
		gboolean ok = im && imap_select(im, "INBOX", FALSE, &sel, &e) &&
			      imap_fetch_headers(im, argc > 5 ? argv[5] : "1:*", TRUE, hs, &e);
		if (im)
			imap_close(im);
		if (ok)
			break;
		printf("no: %s (%s)\n", e->message, e->code == MAIL_ERR_PROTO ? "refused" : "connection");
		if (e->code == MAIL_ERR_PROTO)
			left = 0;
		g_error_free(e);
	}
#define S(x) ((x) ? (x) : "-")
	for (guint i = 0; i < hs->len; i++) {
		ImapHeader *h = hs->pdata[i];
		printf("%u|%d|%" G_GINT64_FORMAT "|%" G_GINT64_FORMAT "|%s|%s|%s|%s|%s|%s|%s|%s|%s||%d|%s|%s|%s|%d\n", h->uid, h->flags, h->size,
		       h->date, S(h->subject), S(h->from_name), S(h->from_addr), S(h->reply_to), S(h->to_list), S(h->cc_list),
		       S(h->in_reply_to), S(h->msgid), S(h->refs), h->attach, S(h->text_section), S(h->text_encoding),
		       S(h->text_charset), h->text_html);
	}
	g_ptr_array_free(hs, TRUE);
	return 0;
}

static int t_smtp(int argc, char **argv)
{
	if (argc < 8)
		return 2;
	Outgoing o = {0};
	o.from_name = "G4 Mail test";
	o.from_addr = argv[6];
	o.to = argv[7];
	o.subject = "Test from mail-test ✉";
	o.body = "Sent by Mail's tests.\n";
	GError *e = NULL;
	GBytes *b = build_message(&o, &e);
	GPtrArray *r = g_ptr_array_new();
	g_ptr_array_add(r, argv[7]);
	gint64 t0 = g_get_monotonic_time();
	gboolean ok = smtp_send(argv[2], atoi(argv[3]), !strcmp(argv[4], "tls"), argv[5], g_getenv("G4_MAIL_TEST_PASSWORD"), FALSE,
				argv[6], r, b, NULL, NULL, &e);
	printf("smtp: %s in %d ms\n", ok ? "sent" : e->message, (int)((g_get_monotonic_time() - t0) / 1000));
	return ok ? 0 : 1;
}

/* Wait for events until `until` says so (or the time's up). */
static Event *wait_event(int seconds, EventKind kind)
{
	gint64 end = g_get_monotonic_time() + (gint64)seconds * G_USEC_PER_SEC;
	while (g_get_monotonic_time() < end) {
		g_main_context_iteration(NULL, FALSE);
		Event *e = g_async_queue_timeout_pop(events, 20000);
		if (!e)
			continue;
		if (e->kind == kind)
			return e;
		event_free(e);
	}
	return NULL;
}

static int t_sync(int argc, char **argv)
{
	Account *a = test_account(argc, argv, 2);
	sqlite3 *db = store_open();
	gint64 t0 = g_get_monotonic_time();
	sync_start(a);
	gint64 inbox = 0;
	int first_ms = -1, total = 0, want = -1;
	while ((g_get_monotonic_time() - t0) < 600 * G_USEC_PER_SEC) {
		Event *e = wait_event(5, EV_FOLDER_CHANGED);
		if (!inbox)
			inbox = store_folder_role(db, a->id, ROLE_INBOX);
		if (!inbox)
			continue;
		Folder *f = store_folder(db, inbox);
		GArray *u = store_uids(db, inbox);
		total = u->len;
		g_array_unref(u);
		if (f && want < 0) {
			ImapSelected s;
			GError *er = NULL;
			char *pw = secret_lookup(a->id);
			Imap *im = imap_connect(a->imap_host, a->imap_port, TRUE, a->imap_user, pw, FALSE, &er);
			wipe_free(pw);
			if (im && imap_select(im, "INBOX", TRUE, &s, &er))
				want = s.exists;
			imap_close(im);
		}
		if (total > 0 && first_ms < 0) {
			first_ms = (int)((g_get_monotonic_time() - t0) / 1000);
			printf("first %d headers in the cache after %d ms\n", total, first_ms);
		}
		folder_free(f);
		if (e)
			event_free(e);
		if (want >= 0 && total >= want)
			break;
	}
	printf("all %d of %d headers in the cache after %d ms\n", total, want, (int)((g_get_monotonic_time() - t0) / 1000));
	/* a page of the list, as the window reads it */
	t0 = g_get_monotonic_time();
	sqlite3_stmt *s;
	sqlite3_prepare_v2(db, "SELECT id, thread, flags FROM msgs WHERE folder=? ORDER BY date DESC", -1, &s, NULL);
	sqlite3_bind_int64(s, 1, inbox);
	GHashTable *threads = g_hash_table_new(g_int64_hash, g_int64_equal);
	int rows = 0;
	static gint64 keys[100000];
	while (sqlite3_step(s) == SQLITE_ROW) {
		keys[rows % 100000] = sqlite3_column_int64(s, 1);
		g_hash_table_add(threads, &keys[rows % 100000]);
		rows++;
	}
	sqlite3_finalize(s);
	printf("ordering %d messages into %u conversations: %d ms\n", rows, g_hash_table_size(threads),
	       (int)((g_get_monotonic_time() - t0) / 1000));
	g_hash_table_unref(threads);
	sync_stop(a);
	store_close(db);
	g_usleep(500000);
	return want >= 0 && total >= want ? 0 : 1;
}


/* ---- Working without the network ---- */

static Imap *look(Account *a, int port)
{
	GError *e = NULL;
	char *pw = secret_lookup(a->id);
	Imap *im = imap_connect(a->imap_host, port, TRUE, a->imap_user, pw, FALSE, &e);
	wipe_free(pw);
	CHECK(im, "looking at the server: %s", e ? e->message : "?");
	g_clear_error(&e);
	return im;
}

/* The messages on the server in PATH with SUBJECT (what the server says, not the cache). */
static GArray *there(Imap *im, const char *path, const char *subject)
{
	GArray *u = g_array_new(FALSE, FALSE, sizeof(guint32));
	ImapSelected s;
	GError *e = NULL;
	char *c = g_strdup_printf("SUBJECT \"%s\"", subject);
	CHECK(imap_select(im, path, FALSE, &s, &e) && imap_uid_search(im, c, u, &e), "%s: %s", path, e ? e->message : "?");
	g_clear_error(&e);
	g_free(c);
	return u;
}

static int count_there(Imap *im, const char *path, const char *subject)
{
	GArray *u = there(im, path, subject);
	int n = (int)u->len;
	g_array_unref(u);
	return n;
}

static gboolean flagged_there(Imap *im, const char *path, const char *subject, const char *crit)
{
	char *s = g_strdup_printf("%s\" %s SUBJECT \"%s", subject, crit, subject);
	int n = count_there(im, path, s);
	g_free(s);
	return n > 0;
}

static Msg *here(gint64 folder, const char *subject, gboolean gone)
{
	sqlite3_stmt *s;
	sqlite3_prepare_v2(ui_db, "SELECT id FROM msgs WHERE folder=? AND subject=? AND (flags & 1024)=? ORDER BY uid DESC LIMIT 1", -1, &s, NULL);
	sqlite3_bind_int64(s, 1, folder);
	sqlite3_bind_text(s, 2, subject, -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(s, 3, gone ? 1024 : 0);
	gint64 id = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int64(s, 0) : 0;
	sqlite3_finalize(s);
	return id ? store_msg(ui_db, id) : NULL;
}

static gboolean wait_done(Account *a, int secs)
{
	gint64 end = g_get_monotonic_time() + (gint64)secs * G_USEC_PER_SEC;
	while (g_get_monotonic_time() < end) {
		Event *e = wait_event(0, EV_ONLINE);
		if (e)
			event_free(e);
		g_main_context_iteration(NULL, FALSE);
		g_usleep(20000);
		if (!store_ops_waiting(ui_db, a->id, FALSE) && !store_ops_waiting(ui_db, a->id, TRUE) && !sync_sending())
			return TRUE;
	}
	return FALSE;
}

static GBytes *test_message(Account *a, const char *subject, const char *to, const char *bcc, const char *body, gboolean draft,
			    char **msgid, GPtrArray *att)
{
	Outgoing o = {0};
	o.from_name = "Test";
	o.from_addr = a->email;
	o.to = (char *)to;
	o.bcc = (char *)bcc;
	o.subject = (char *)subject;
	o.body = (char *)body;
	o.draft = draft;
	o.attachments = att;
	o.msgid = msgid && *msgid ? g_strdup(*msgid) : NULL;
	GError *e = NULL;
	GBytes *b = build_message(&o, &e);
	CHECK(b, "building “%s”: %s", subject, e ? e->message : "?");
	if (msgid && !*msgid)
		*msgid = g_strdup(o.msgid);
	g_clear_error(&e);
	g_free(o.msgid);
	return b;
}

static GArray *uids_of(Msg *m)
{
	GArray *u = g_array_new(FALSE, FALSE, sizeof(guint32));
	if (m)
		g_array_append_val(u, m->uid);
	return u;
}

static gboolean drafts_known(Account *a)
{
	Folder *f = store_folder(ui_db, store_folder_role(ui_db, a->id, ROLE_DRAFTS));
	gboolean yes = f && f->uidvalidity;
	folder_free(f);
	return yes;
}

static int t_ops(int argc, char **argv)
{
	if (argc < 6)
		return 2;
	char *av[] = {argv[2], argv[3], argv[5]};
	Account *a = test_account(3, av, 0);
	int port = atoi(argv[3]), smtp_port = atoi(argv[4]);
	a->smtp_user = g_strdup(a->email);
	a->smtp_sec = SEC_TLS;
	a->smtp_port = smtp_port;
	ui_db = store_open();
	char *tag = g_strdup_printf("ops%x", g_random_int());
	char *subj[5];
	for (int i = 0; i < 5; i++)
		subj[i] = g_strdup_printf("%s-%d", tag, i);
	Imap *im = look(a, port);
	if (!im)
		return 1;
	GError *e = NULL;
	guint32 uid;
	for (int i = 0; i < 4; i++) {
		GBytes *b = test_message(a, subj[i], "mere@example.org", NULL, "Kia ora.\n", FALSE, NULL, NULL);
		CHECK(imap_append(im, "INBOX", 0, b, &uid, &e), "append: %s", e ? e->message : "?");
		g_clear_error(&e);
		g_bytes_unref(b);
	}
	sync_start(a);
	gint64 inbox = 0;
	Msg *m[4] = {0};
	/* (and Drafts has been read, to count it) */
	for (int i = 0; i < 1500 && !((m[3] || (m[3] = here(inbox, subj[3], FALSE))) && drafts_known(a)); i++) {
		Event *x = wait_event(0, EV_ONLINE);
		if (x)
			event_free(x);
		g_main_context_iteration(NULL, FALSE);
		g_usleep(20000);
		inbox = store_folder_role(ui_db, a->id, ROLE_INBOX);
	}
	for (int i = 0; i < 3; i++)
		m[i] = here(inbox, subj[i], FALSE);
	CHECK(m[0] && m[1] && m[2] && m[3], "the messages came in");
	if (!m[0] || !m[1] || !m[2] || !m[3])
		return 1;
	sync_stop(a);
	g_usleep(300000);

	/* the network goes away */
	printf("offline\n");
	a->imap_port = a->smtp_port = 1;
	sync_start(a);
	gint64 trash = store_folder_role(ui_db, a->id, ROLE_TRASH), junk = store_folder_role(ui_db, a->id, ROLE_JUNK);
	gint64 drafts = store_folder_role(ui_db, a->id, ROLE_DRAFTS);
	GArray *u[4];
	for (int i = 0; i < 4; i++)
		u[i] = uids_of(m[i]);
	sync_set_flags(a, inbox, u[0], TRUE, F_SEEN);
	sync_set_flags(a, inbox, u[0], FALSE, F_SEEN);
	sync_set_flags(a, inbox, u[0], TRUE, F_FLAGGED);
	sync_move(a, inbox, u[1], junk, 0);
	store_set_gone(ui_db, inbox, (guint32 *)u[1]->data, 1, TRUE);
	gint64 op = sync_move(a, inbox, u[2], 0, ROLE_TRASH);
	store_set_gone(ui_db, inbox, (guint32 *)u[2]->data, 1, TRUE);
	/* moved, and undone before the server knew */
	gint64 op3 = sync_move(a, inbox, u[3], junk, 0);
	store_set_gone(ui_db, inbox, (guint32 *)u[3]->data, 1, TRUE);
	CHECK(op && op3 && store_op_busy(ui_db, op3, TRUE) && store_op_done(ui_db, op3), "a move is taken back");
	store_set_gone(ui_db, inbox, (guint32 *)u[3]->data, 1, FALSE);
	Msg *x = here(inbox, subj[1], FALSE);
	CHECK(!x, "a moved message is out of sight at once");
	msg_free(x);
	x = here(inbox, subj[3], FALSE);
	CHECK(x, "an undone move is back at once");
	msg_free(x);

	/* a draft, saved twice, with an attachment and an address half typed */
	Attach at = {.name = "notes.txt", .type = "text/plain", .data = g_bytes_new_static("attached", 8)};
	GPtrArray *atts = g_ptr_array_new();
	g_ptr_array_add(atts, &at);
	char *key = NULL;
	GBytes *d1 = test_message(a, subj[4], "mere@exam, tom@example.net, half", NULL, "First.\n", TRUE, &key, atts);
	CHECK(sync_save_draft(a, key, d1), "a draft is kept");
	GBytes *d2 = test_message(a, subj[4], "mere@exam, tom@example.net, half", NULL, "Second.\n", TRUE, &key, atts);
	CHECK(sync_save_draft(a, key, d2), "a draft is kept again");
	g_bytes_unref(d1);
	g_bytes_unref(d2);
	x = here(drafts, subj[4], FALSE);
	CHECK(x && x->uid >= LOCAL_UID && x->attach, "the draft is in Drafts, with its attachment");
	msg_free(x);
	Folder *f = store_folder(ui_db, drafts);
	int before = f ? f->total : -1;
	folder_free(f);

	/* a message sent, blind-copied */
	char *sent_subject = g_strdup_printf("%s-sent", tag);
	GBytes *b = test_message(a, sent_subject, a->email, "secret@example.com", "Sent offline.\n", FALSE, NULL, NULL);
	GPtrArray *r = g_ptr_array_new();
	g_ptr_array_add(r, a->email);
	g_ptr_array_add(r, "secret@example.com");
	CHECK(sync_send(a, r, b, m[0]->id, F_ANSWERED), "a message goes in the Outbox");
	g_bytes_unref(b);
	Event *ev = wait_event(20, EV_SENT);
	CHECK(ev && ev->code == MAIL_ERR_NET, "it says it couldn't be sent yet (%d)", ev ? ev->code : 99);
	if (ev)
		event_free(ev);
	gint64 outbox = store_outbox(ui_db, a->id, FALSE);
	x = here(outbox, sent_subject, FALSE);
	CHECK(x, "it's in the Outbox");
	msg_free(x);
	int waiting = store_ops_waiting(ui_db, a->id, FALSE);
	CHECK(waiting == 6, "all that's to do is written down (%d)", waiting);
	sync_stop(a);
	for (int i = 0; i < 50 && sync_sending(); i++) {
		g_main_context_iteration(NULL, FALSE);
		g_usleep(20000);
	}
	store_close(ui_db);

	/* Mail starts again, and the network is there */
	printf("online\n");
	ui_db = store_open();
	store_ops_idle(ui_db);
	a->imap_port = port;
	a->smtp_port = smtp_port;
	sync_start(a);
	sync_send_waiting(a);
	CHECK(wait_done(a, 60), "everything waiting is done");
	CHECK(count_there(im, "INBOX", subj[0]) == 1, "the first is in the Inbox");
	CHECK(flagged_there(im, "INBOX", subj[0], "UNSEEN FLAGGED ANSWERED"), "read, then unread, then flagged, then answered: in that order");
	Folder *jf = store_folder(ui_db, junk), *tf = store_folder(ui_db, trash), *df = store_folder(ui_db, drafts);
	gint64 sent = store_folder_role(ui_db, a->id, ROLE_SENT);
	Folder *sf = store_folder(ui_db, sent);
	CHECK(count_there(im, "INBOX", subj[1]) == 0 && count_there(im, jf->path, subj[1]) == 1, "the second was moved");
	CHECK(count_there(im, "INBOX", subj[2]) == 0 && count_there(im, tf->path, subj[2]) == 1, "the third is in the Trash");
	CHECK(count_there(im, "INBOX", subj[3]) == 1 && count_there(im, jf->path, subj[3]) == 0, "the fourth never moved");
	GArray *du = there(im, df->path, subj[4]);
	CHECK(du->len == 1, "one draft on the server (%u)", du->len);
	if (du->len == 1) {
		b = imap_fetch_message(im, g_array_index(du, guint32, 0), &e);
		CHECK(b, "the draft: %s", e ? e->message : "?");
		if (b) {
			Message *p = mime_parse(b);
			gboolean html;
			char *t = mime_part_text(mime_best_text(p, FALSE, &html));
			CHECK(t && strstr(t, "Second."), "the draft is the last one saved");
			CHECK(p->to && strstr(p->to, "half") && strstr(p->to, "tom@example.net"), "its addresses are kept as typed [%s]", p->to);
			GPtrArray *pa = g_ptr_array_new();
			mime_attachments(p, pa);
			CHECK(pa->len == 1, "its attachment is kept");
			g_ptr_array_free(pa, TRUE);
			g_free(t);
			mime_free(p);
			g_bytes_unref(b);
		}
	}
	g_array_unref(du);
	f = store_folder(ui_db, drafts);
	CHECK(f && f->total == before, "Drafts still counts one (%d, was %d)", f ? f->total : -1, before);
	folder_free(f);
	GArray *su = there(im, sf->path, sent_subject);
	CHECK(su->len == 1, "one copy in Sent (%u)", su->len);
	if (su->len) {
		b = imap_fetch_message(im, g_array_index(su, guint32, 0), NULL);
		CHECK(b && g_strstr_len(g_bytes_get_data(b, NULL), g_bytes_get_size(b), "secret@example.com"), "the Sent copy keeps who was blind-copied");
		g_clear_pointer(&b, g_bytes_unref);
	}
	g_array_unref(su);
	su = there(im, "INBOX", sent_subject);
	for (int i = 0; i < 50 && !su->len; i++) {
		g_array_unref(su);
		g_usleep(100000);
		su = there(im, "INBOX", sent_subject);
	}
	CHECK(su->len == 1, "it arrived once (%u)", su->len);
	if (su->len) {
		b = imap_fetch_message(im, g_array_index(su, guint32, 0), NULL);
		CHECK(b && !g_strstr_len(g_bytes_get_data(b, NULL), g_bytes_get_size(b), "secret@example.com"), "and doesn't tell who was blind-copied");
		g_clear_pointer(&b, g_bytes_unref);
	}
	g_array_unref(su);
	x = here(outbox, sent_subject, FALSE);
	CHECK(!x, "the Outbox is empty");
	msg_free(x);

	/* undo, once the server has moved it */
	sync_move_back(a, trash, inbox, m[2]->msgid);
	CHECK(wait_done(a, 30), "the undo is done");
	CHECK(count_there(im, "INBOX", subj[2]) == 1 && count_there(im, tf->path, subj[2]) == 0, "the third is back in the Inbox");
	/* the draft saved again, then thrown away */
	d1 = test_message(a, subj[4], "tom@example.net", NULL, "Third.\n", TRUE, &key, NULL);
	sync_save_draft(a, key, d1);
	g_bytes_unref(d1);
	CHECK(wait_done(a, 30) && count_there(im, df->path, subj[4]) == 1, "saved again: still one draft");
	sync_discard_draft(a, key, 0, 0);
	CHECK(wait_done(a, 30) && count_there(im, df->path, subj[4]) == 0, "thrown away: none");

	/* tidy */
	const char *paths[] = {"INBOX", jf->path, tf->path, sf->path, df->path};
	for (guint i = 0; i < G_N_ELEMENTS(paths); i++) {
		GArray *all = there(im, paths[i], tag);
		if (all->len) {
			char *set = uidset_from_array((guint32 *)all->data, all->len);
			imap_expunge_uids(im, set, NULL);
			g_free(set);
		}
		g_array_unref(all);
	}
	imap_close(im);
	sync_stop(a);
	g_usleep(300000);
	for (int i = 0; i < 4; i++) {
		msg_free(m[i]);
		g_array_unref(u[i]);
	}
	for (int i = 0; i < 5; i++)
		g_free(subj[i]);
	folder_free(jf);
	folder_free(tf);
	folder_free(df);
	folder_free(sf);
	g_bytes_unref(at.data);
	g_ptr_array_free(atts, TRUE);
	g_ptr_array_free(r, TRUE);
	g_free(key);
	g_free(sent_subject);
	g_free(tag);
	store_close(ui_db);
	printf("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}


/* ---- Sending to servers that go wrong (scripts/tests/mail-faults.py) ---- */

static const char *fault_log;

static int logged(const char *event, const char *who)
{
	char *t = NULL, *want = g_strdup_printf("%s %s ", event, who);
	int n = 0;
	g_file_get_contents(fault_log, &t, NULL, NULL);
	for (char *p = t; p && (p = strstr(p, want)); p++)
		n += p == t || p[-1] == '\n';
	g_free(want);
	g_free(t);
	return n;
}

static void spin_until_sent(int ms)
{
	gint64 end = g_get_monotonic_time() + ms * 1000;
	do {
		g_main_context_iteration(NULL, FALSE);
		g_usleep(5000);
	} while (sync_sending() && g_get_monotonic_time() < end);
}

static int last_code(void)
{
	int code = -99;
	Event *e;
	while ((e = g_async_queue_try_pop(events))) {
		if (e->kind == EV_SENT)
			code = e->code;
		event_free(e);
	}
	return code;
}

static gint64 queue_one(Account *a, const char *to, const char *subject, gsize pad)
{
	char *addr = g_strdup_printf("%s@example.com", to), *body = g_strnfill(pad, 'x');
	for (gsize i = 70; i < pad; i += 71)
		body[i] = '\n';
	GBytes *b = test_message(a, subject, addr, NULL, body, FALSE, NULL, NULL);
	Op o = {.kind = OP_SEND, .rcpts = addr, .raw = b, .account = a->id};
	gint64 id = store_op_add(ui_db, &o, store_outbox(ui_db, a->id, TRUE), F_SEEN);
	g_bytes_unref(b);
	g_free(addr);
	g_free(body);
	return id;
}

static int state_of(gint64 id, char **note, int *tries, gint64 *next)
{
	Op *o = store_op(ui_db, id);
	int r = !o ? -1 : o->kind != OP_SEND ? 10 + (int)o->kind : o->error ? 9 : o->state;
	if (note)
		*note = o ? g_strdup(o->note) : NULL;
	if (tries)
		*tries = o ? o->tries : 0;
	if (next)
		*next = o ? o->next_at : 0;
	op_free(o);
	return r;
}

static void sql(const char *q)
{
	char *e = NULL;
	if (sqlite3_exec(ui_db, q, NULL, NULL, &e))
		printf("  sql: %s\n", e);
	sqlite3_free(e);
}

/* The disk full: the write-ahead log emptied, so that the next thing written needs room, then no room. */
static void fill_disk(gboolean full)
{
	char *p = g_build_filename(g_get_home_dir(), "filler", NULL);
	if (full) {
		sql("PRAGMA wal_checkpoint(TRUNCATE)");
		FILE *f = fopen(p, "w");
		static char z[4096];
		setvbuf(f, NULL, _IONBF, 0);
		while (fwrite(z, 1, sizeof z, f) == sizeof z)
			;
		while (fwrite(z, 1, 1, f) == 1)
			;
		fclose(f);
	} else {
		remove(p);
	}
	g_free(p);
}

/* Everything that could send it again by itself: Get Mail, the timer, and Mail starting. */
static void try_hard(Account *a)
{
	for (int i = 0; i < 3; i++) {
		sync_retry(a);
		spin_until_sent(6000);
	}
	store_ops_idle(ui_db);
	sync_send_waiting(a);
	spin_until_sent(6000);
}

static int t_faults(int argc, char **argv)
{
	if (argc < 7)
		return 2;
	char *av[] = {argv[2], argv[4], argv[5]};
	Account *a = test_account(3, av, 0);
	a->smtp_user = g_strdup(a->email);
	a->smtp_sec = SEC_TLS;
	a->smtp_port = atoi(argv[3]);
	fault_log = argv[6];
	smtp_final_wait_ms = 2000;
	setvbuf(stdout, NULL, _IOLBF, 0);
	ui_db = store_open();
	store_ops_idle(ui_db);
	gboolean small = g_getenv("G4_MAIL_TEST_SMALL_DISK") != NULL;
	char *note = NULL;
	int tries;
	gint64 next, id, t = 0;

	printf("taken, and no answer\n");
	const char *lost[] = {"close", "stall"};
	for (int i = 0; i < 2; i++) {
		id = queue_one(a, lost[i], "Lost", 100);
		sync_send_waiting(a);
		spin_until_sent(8000);
		CHECK(last_code() == MAIL_ERR_UNKNOWN, "%s: it says it can't tell", lost[i]);
		CHECK(state_of(id, NULL, NULL, NULL) == OP_UNKNOWN, "%s: kept as one that may have been sent", lost[i]);
		try_hard(a);
		CHECK(logged("TAKEN", lost[i]) == 1, "%s: the server has it once (%d)", lost[i], logged("TAKEN", lost[i]));
		sync_resend(a, id);
		spin_until_sent(8000);
		CHECK(logged("TAKEN", lost[i]) == 2, "%s: and again only when someone says so", lost[i]);
		CHECK(state_of(id, NULL, NULL, NULL) == OP_UNKNOWN, "%s: which may have been sent as well", lost[i]);
		/* the same Message-ID both times */
		char *all = NULL, *w = g_strdup_printf("TAKEN %s ", lost[i]);
		g_file_get_contents(fault_log, &all, NULL, NULL);
		char *one = strstr(all, w), *two = strstr(one + 1, w);
		CHECK(!strncmp(one, two, strcspn(one, "\n") + 1), "%s: the same Message-ID", lost[i]);
		g_free(all);
		g_free(w);
	}

	printf("not now, or no: the others go on\n");
	const char *later[] = {"full", "busy", "break"};
	for (int i = 0; i < 3; i++) {
		char *after = g_strdup_printf("ok-after-%s", later[i]);
		/* (break: far more than the connection holds, so it breaks before the end is reached) */
		id = queue_one(a, later[i], "Later", i == 2 ? 6000000 : 100);
		queue_one(a, after, "After", 100);
		sync_send_waiting(a);
		spin_until_sent(8000);
		CHECK(logged("TAKEN", after) == 1, "%s: the message after it is sent", later[i]);
		CHECK(state_of(id, &note, &tries, &next) == OP_WAITING && tries == 1, "%s: it waits", later[i]);
		gint64 first = next - g_get_real_time() / G_USEC_PER_SEC;
		CHECK(first > 30 && first <= 60, "%s: for a minute (%d)", later[i], (int)first);
		CHECK(note && *note, "%s: with the reason", later[i]);
		printf("  %s\n", note);
		g_free(note);
		int n = (int)logged(i == 1 ? "REFUSED" : i == 2 ? "BROKE" : "RCPT", later[i]);
		sync_send_waiting(a);
		spin_until_sent(3000);
		CHECK((int)logged(i == 1 ? "REFUSED" : i == 2 ? "BROKE" : "RCPT", later[i]) == n && n == 1, "%s: not tried before its time", later[i]);
		sql("UPDATE ops SET next_at=1 WHERE next_at>0");
		sync_send_waiting(a);
		spin_until_sent(8000);
		state_of(id, NULL, &tries, &next);
		CHECK(tries == 2 && next - g_get_real_time() / G_USEC_PER_SEC > 200, "%s: then longer (%d)", later[i], tries);
		CHECK(logged("TAKEN", later[i]) == 0, "%s: never taken", later[i]);
		store_op_done(ui_db, id);
		g_free(after);
	}
	id = queue_one(a, "no", "No", 100);
	queue_one(a, "ok-after-no", "After", 100);
	sync_send_waiting(a);
	spin_until_sent(8000);
	CHECK(state_of(id, NULL, NULL, NULL) == 9 && logged("TAKEN", "ok-after-no") == 1, "no: refused, and the next goes");
	store_op_done(ui_db, id);

	if (small) {
		printf("a full disk\n");
		id = queue_one(a, "ok-full1", "Full", 100);
		fill_disk(TRUE);
		gint64 none = queue_one(a, "ok-full2", "Not kept", 300000);
		CHECK(!none, "a message that can't be kept says so");
		CHECK(!sync_save_draft(a, "<draft@test>", g_bytes_new_static("Subject: x\r\n\r\nx", 16)), "so does a draft");
		struct timespec c0, c1;
		clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c0);
		t = g_get_monotonic_time();
		sync_send_waiting(a);
		spin_until_sent(5000);
		clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
		CHECK(!sync_sending() && g_get_monotonic_time() - t < 4 * G_USEC_PER_SEC && c1.tv_sec - c0.tv_sec < 2, "the sender doesn't go round and round");
		CHECK(logged("TAKEN", "ok-full1") == 0, "what can't be written down isn't sent");
		fill_disk(FALSE);
		sqlite3_stmt *s;
		sqlite3_prepare_v2(ui_db, "SELECT (SELECT COUNT(*) FROM msgs WHERE subject='Not kept'), (SELECT COUNT(*) FROM ops WHERE rcpts LIKE 'ok-full2%')", -1, &s, NULL);
		sqlite3_step(s);
		CHECK(!sqlite3_column_int(s, 0) && !sqlite3_column_int(s, 1), "nothing is left of it");
		sqlite3_finalize(s);
		sync_retry(a);
		spin_until_sent(8000);
		CHECK(logged("TAKEN", "ok-full1") == 1, "and goes once there's room (%d)", logged("TAKEN", "ok-full1"));

		/* full while the server is thinking: sent, and it can't be written that it was */
		for (int with_room = 0; with_room < 2; with_room++) {
			char *who = g_strdup_printf("slow-%d", with_room);
			id = queue_one(a, who, "Slow", 100);
			smtp_final_wait_ms = 10000;
			sync_send_waiting(a);
			for (int i = 0; i < 1000 && !logged("TAKEN", who); i++)
				g_usleep(5000);
			fill_disk(TRUE);
			clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c0);
			spin_until_sent(9000);
			clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &c1);
			CHECK(!sync_sending() && c1.tv_sec - c0.tv_sec < 3, "%s: the sender stops", who);
			CHECK(last_code() == MAIL_ERR_UNKNOWN, "%s: it says it couldn't be written", who);
			if (with_room)
				fill_disk(FALSE);
			try_hard(a);
			CHECK(logged("TAKEN", who) == 1, "%s: sent once (%d)", who, logged("TAKEN", who));
			fill_disk(FALSE);
			try_hard(a);
			CHECK(logged("TAKEN", who) == 1, "%s: still once, with room (%d)", who, logged("TAKEN", who));
			CHECK(state_of(id, NULL, NULL, NULL) == OP_UNKNOWN, "%s: and it's for a person to say", who);
			g_free(who);
		}
	}

	printf("a copy for Sent, its answer lost\n");
	char *tag = g_strdup_printf("lost%x", g_random_int());
	id = queue_one(a, "ok-sent", tag, 100);
	char *flag = g_build_filename(g_getenv("G4_MAIL_TEST_FLAGS"), "lose-append", NULL);
	g_file_set_contents(flag, "", 0, NULL);
	sync_start(a);
	sync_send_waiting(a);
	int lost_before = logged("LOST", "append");
	gboolean done = FALSE;
	for (int i = 0; i < 2000 && !done; i++) {
		spin_until_sent(20);
		g_usleep(10000);
		done = !store_ops_waiting(ui_db, a->id, FALSE) && state_of(id, NULL, NULL, NULL) == -1;
	}
	CHECK(done, "the copy is in Sent");
	CHECK(logged("LOST", "append") == lost_before + 1 || lost_before == 1, "(the answer was lost)");
	Imap *im = look(a, atoi(argv[4]));
	Folder *sf = store_folder(ui_db, store_folder_role(ui_db, a->id, ROLE_SENT));
	if (im && sf) {
		GArray *u = there(im, sf->path, tag);
		CHECK(u->len == 1, "once (%u)", u->len);
		if (u->len) {
			char *set = uidset_from_array((guint32 *)u->data, u->len);
			imap_expunge_uids(im, set, NULL);
			g_free(set);
		}
		g_array_unref(u);
	}
	imap_close(im);
	folder_free(sf);
	sync_stop(a);
	g_usleep(300000);
	store_close(ui_db);
	printf("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

/* A big message whose connection breaks before its end, and one after it, TIMES over. */
static int t_breaks(int argc, char **argv)
{
	if (argc < 8)
		return 2;
	char *av[] = {argv[2], argv[4], argv[5]};
	Account *a = test_account(3, av, 0);
	a->smtp_user = g_strdup(a->email);
	a->smtp_sec = SEC_TLS;
	a->smtp_port = atoi(argv[3]);
	fault_log = argv[6];
	smtp_final_wait_ms = 20000;
	setvbuf(stdout, NULL, _IOLBF, 0);
	ui_db = store_open();
	int times = atoi(argv[7]);
	for (int i = 0; i < times && !fails; i++) {
		char *who = g_strdup_printf("break-%d-%d", (int)getpid(), i), *after = g_strdup_printf("ok-after-%d-%d", (int)getpid(), i);
		int tries;
		gint64 id = queue_one(a, who, "Later", argc > 8 ? atoi(argv[8]) : 6000000), next;
		queue_one(a, after, "After", 100);
		sync_send_waiting(a);
		spin_until_sent(120000);
		CHECK(logged("TAKEN", after) == 1, "%d: the message after it is sent (%d)", i, logged("TAKEN", after));
		CHECK(state_of(id, NULL, &tries, &next) == OP_WAITING && tries == 1, "%d: it waits (%d)", i, tries);
		sql("UPDATE ops SET next_at=1 WHERE next_at>0");
		sync_send_waiting(a);
		spin_until_sent(120000);
		CHECK(state_of(id, NULL, &tries, &next) == OP_WAITING && tries == 2, "%d: and again (%d)", i, tries);
		CHECK(logged("TAKEN", who) == 0, "%d: never taken", i);
		sqlite3_stmt *st;
		sqlite3_prepare_v2(ui_db, "PRAGMA quick_check", -1, &st, NULL);
		CHECK(st && sqlite3_step(st) == SQLITE_ROW && !g_strcmp0((char *)sqlite3_column_text(st, 0), "ok"), "%d: the store is whole", i);
		sqlite3_finalize(st);
		store_op_done(ui_db, id);
		g_free(who);
		g_free(after);
	}
	store_close(ui_db);
	printf("breaks: %d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

/* ---- A damaged store ---- */

static int seen_damage;
static void on_seen(void) { seen_damage++; }

static int count_of(sqlite3 *db, const char *q)
{
	sqlite3_stmt *s = NULL;
	sqlite3_prepare_v2(db, q, -1, &s, NULL);
	int n = s && sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int(s, 0) : -1;
	sqlite3_finalize(s);
	return n;
}

static void scribble(const char *path, long from, long n)
{
	FILE *f = fopen(path, "r+b");
	fseek(f, from, SEEK_SET);
	for (long i = 0; i < n; i++)
		fputc((int)(i * 37 + 23) & 0xff, f);
	fclose(f);
}

/* The pages that a long message (queue_one's) goes on in, made unreadable. */
static void spoil_text(const char *path)
{
	char *d = NULL;
	gsize n = 0, bad = 0;
	g_file_get_contents(path, &d, &n, NULL);
	FILE *f = fopen(path, "r+b");
	for (gsize at = 0; at + 4096 <= n; at += 4096) {
		gsize k = 4;
		while (k < 4096 && strchr("x\r\n", d[at + k]) && d[at + k])
			k++;
		if (k == 4096 && ++bad) {
			fseek(f, (long)at, SEEK_SET);
			fwrite("\xff\xff\xff\xf0", 1, 4, f);         /* (where the next one is) */
		}
	}
	fclose(f);
	g_free(d);
	CHECK(bad > 2, "pages of a long message to spoil (%d)", (int)bad);
}

/* A big message is written twice (to do, and to show), not more: a draft is kept again and again while it's written. */
static void t_written_once(Account *a)
{
	char *path = g_build_filename(dir_data(), "cache.db-wal", NULL);
	struct stat was = {0}, now = {0};
	sql("PRAGMA wal_checkpoint(TRUNCATE)");
	sql("PRAGMA wal_autocheckpoint=0");
	stat(path, &was);
	gint64 id = queue_one(a, "big", "Big", 1000 * 1000);
	stat(path, &now);
	int n = count_of(ui_db, "SELECT length(raw) FROM ops ORDER BY id DESC LIMIT 1");
	CHECK(id && n > 1000 * 1000, "a big message is kept (%d)", n);
	CHECK(now.st_size - was.st_size < (gint64)n * 5 / 2, "%d bytes to keep, %d written", n, (int)(now.st_size - was.st_size));
	g_free(path);
}

static int t_damaged(void)
{
	char *av[] = {"localhost", "1", "aroha@g4test.nz"};
	Account *a = test_account(3, av, 0);
	char *path = g_build_filename(dir_data(), "cache.db", NULL), *mark = g_strconcat(path, ".check", NULL);
	store_damaged_hook = on_seen;
	/* 0: only marked; 1: the first page; 2: pages here and there, found by the thorough look; 3: found while running;
	 * 4: the second message itself; 5: the only one; 6: the new store has no room for the only one */
	for (int how = 0; how < 7; how++) {
		remove(path);
		CHECK(!store_check(), "%d: no store yet: nothing said", how);
		ui_db = store_open();
		sql("PRAGMA wal_autocheckpoint=0");
		sql("BEGIN; CREATE TABLE pad(x); WITH RECURSIVE n(i) AS (SELECT 1 UNION ALL SELECT i+1 FROM n WHERE i<3000) INSERT INTO pad SELECT randomblob(900) FROM n; COMMIT");
		if (how < 5)
			queue_one(a, "first", "One", 2000);
		queue_one(a, "second", "Two", how == 6 ? 400000 : 20000);
		GBytes *d = g_bytes_new_static("Subject: a draft\r\n\r\nKia ora", 28);
		Op o = {.kind = OP_APPEND, .role = ROLE_DRAFTS, .flags = F_DRAFT, .key = "<draft@test>", .raw = d, .account = a->id};
		CHECK(store_op_add(ui_db, &o, 0, 0), "%d: a draft waits too", how);
		g_bytes_unref(d);
		sql("PRAGMA wal_checkpoint(TRUNCATE)");
		int page = count_of(ui_db, "SELECT rootpage FROM sqlite_master WHERE name='pad'");
		store_close(ui_db);
		if (how == 1)
			scribble(path, 0, 3000);
		if (how == 4 || how == 5)
			spoil_text(path);
		else if (how >= 2)
			scribble(path, (long)(page - 1) * 4096, 4096);
		if (how == 3) {
			int before = seen_damage;
			ui_db = store_open();
			count_of(ui_db, "SELECT SUM(length(x)) FROM pad");
			count_of(ui_db, "SELECT SUM(length(x)) FROM pad");
			for (int i = 0; i < 20; i++)
				g_main_context_iteration(NULL, FALSE);
			CHECK(seen_damage == before + 1 && g_file_test(mark, G_FILE_TEST_EXISTS), "noticed while it's used: told once, and marked");
			store_close(ui_db);
		} else if (how != 1) {
			g_file_set_contents(mark, "", 0, NULL);
		}
		struct rlimit room, little;
		getrlimit(RLIMIT_FSIZE, &room);
		little = room;
		little.rlim_cur = 300 * 1024;
		signal(SIGXFSZ, SIG_IGN);
		if (how == 6)
			setrlimit(RLIMIT_FSIZE, &little);
		char *said = store_check();
		setrlimit(RLIMIT_FSIZE, &room);
		CHECK(!g_file_test(mark, G_FILE_TEST_EXISTS), "%d: the mark is gone", how);
		CHECK((said != NULL) == (how > 0), "%d: said: %s", how, SAID(said));
		ui_db = store_open();
		int n = count_of(ui_db, "SELECT COUNT(*) FROM ops WHERE kind=5"), un = count_of(ui_db, "SELECT COUNT(*) FROM ops WHERE kind=5 AND state=2 AND told=0");
		if (how == 0)
			CHECK(n == 2 && un == 0 && count_of(ui_db, "SELECT COUNT(*) FROM pad") == 3000, "a store that's whole is left as it is (%d)", n);
		if (how == 1)
			CHECK(n == 0 && strstr(SAID(said), "couldn’t be read"), "the first page gone: it says the Outbox couldn't be read (%d)", n);
		if (how == 2 || how == 3)
			CHECK(n == 2 && un == 2 && strstr(SAID(said), "2 messages") && !strstr(SAID(said), "couldn’t"), "%d: both kept, to be asked about (%d, %d)", how, n, un);
		if (how == 4)
			CHECK(n == 1 && un == 1 && strstr(SAID(said), "One message was kept") && strstr(SAID(said), "couldn’t be kept"),
			      "one kept, and it says that the other couldn't be (%d, %d): %s", n, un, SAID(said));
		if (how > 4)
			CHECK(n == 0 && strstr(SAID(said), "couldn’t be kept") && !strstr(SAID(said), "was empty"),
			      "%d: it never says the Outbox was empty when it wasn't (%d): %s", how, n, SAID(said));
		if (how >= 2) {
			CHECK(count_of(ui_db, "SELECT COUNT(*) FROM ops WHERE kind=3 AND length(raw)=28") == 1, "%d: and the draft", how);
			CHECK(count_of(ui_db, "SELECT COUNT(*) FROM msgs JOIN folders ON folders.id=folder WHERE role=11 OR path='*outbox*'") == n, "%d: shown in the Outbox", how);
			CHECK(!store_send_due(ui_db, a->id), "%d: neither goes by itself", how);
		}
		if (said) {
			char *kept = strstr(said, "/cache-damaged-");
			CHECK(kept && g_str_has_suffix(kept, ".db"), "%d: it says where the old one is", how);
			g_usleep(1100000);      /* (its name has the second) */
		}
		CHECK(count_of(ui_db, "PRAGMA quick_check") != -1 && !store_check(), "%d: the new one is whole", how);
		store_close(ui_db);
		g_free(said);
	}
	/* stopped in the middle of it: 0, only the log had been moved; 1, the new store was being filled */
	for (int how = 0; how < 2; how++) {
		char *name = g_strdup_printf("cache-damaged-stopped-%d.db", how), *aside = g_build_filename(dir_data(), name, NULL);
		char *wal = g_strconcat(path, "-wal", NULL), *shm = g_strconcat(path, "-shm", NULL), *wal2 = g_strconcat(aside, "-wal", NULL);
		remove(path);
		ui_db = store_open();
		sql("PRAGMA wal_checkpoint(TRUNCATE)");
		sql("PRAGMA wal_autocheckpoint=0");
		queue_one(a, "first", "One", 2000);
		queue_one(a, "second", "Two", 2000);
		/* (as a kill leaves them: copied while the store's open, with both messages in the log alone) */
		char *d1, *d2;
		gsize n1, n2;
		CHECK(g_file_get_contents(path, &d1, &n1, NULL) && g_file_get_contents(wal, &d2, &n2, NULL) && n2 > 4000, "stopped %d: a log with them", how);
		store_close(ui_db);
		remove(path);
		remove(wal);
		remove(shm);
		g_file_set_contents(how ? aside : path, d1, (gssize)n1, NULL);
		g_file_set_contents(wal2, d2, (gssize)n2, NULL);
		g_free(d1);
		g_free(d2);
		g_file_set_contents(mark, name, -1, NULL);
		if (how) {
			ui_db = store_open();
			queue_one(a, "first", "One", 2000);
			store_close(ui_db);
		}
		char *said = store_check();
		ui_db = store_open();
		int n = count_of(ui_db, "SELECT COUNT(*) FROM ops WHERE kind=5"), un = count_of(ui_db, "SELECT COUNT(*) FROM ops WHERE kind=5 AND state=2");
		CHECK(n == 2 && un == 2 && strstr(SAID(said), "2 messages"), "stopped %d: both kept, once each (%d, %d)", how, n, un);
		CHECK(!g_file_test(mark, G_FILE_TEST_EXISTS) && !store_check(), "stopped %d: finished", how);
		store_close(ui_db);
		g_free(said);
		g_free(name);
		g_free(aside);
		g_free(wal);
		g_free(wal2);
		g_free(shm);
	}
	ui_db = store_open();
	t_written_once(a);
	store_close(ui_db);
	printf("damaged: %d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

/* Mail's Outbox, in a process that can be killed: add a message; or start, as Mail does, and send. */
static int t_queue(int argc, char **argv)
{
	char *av[] = {"localhost", "1", "kill@example.com"};
	Account *a = test_account(3, av, 0);
	a->smtp_sec = SEC_TLS;
	a->smtp_port = atoi(argv[2]);
	smtp_final_wait_ms = 1500;
	ui_db = store_open();
	if (!strcmp(argv[3], "add") && argc > 5)
		return queue_one(a, argv[4], argv[5], 60000) ? 0 : 1;
	store_ops_idle(ui_db);
	sync_retry(a);
	spin_until_sent(argc > 4 ? atoi(argv[4]) * 1000 : 5000);
	sqlite3_stmt *s;
	sqlite3_prepare_v2(ui_db, "SELECT COALESCE(SUM(state=0),0), COALESCE(SUM(state=2),0) FROM ops WHERE kind=5", -1, &s, NULL);
	sqlite3_step(s);
	printf("waiting %d unknown %d\n", sqlite3_column_int(s, 0), sqlite3_column_int(s, 1));
	sqlite3_finalize(s);
	store_close(ui_db);
	return 0;
}

static int t_idle(int argc, char **argv)
{
	Account *a = test_account(argc, argv, 2);
	int secs = argc > 5 ? atoi(argv[5]) : 60;
	sync_start(a);
	/* the first sync isn't "new mail" */
	Event *e;
	while ((e = wait_event(30, EV_FOLDER_CHANGED))) {
		sqlite3 *db = store_open();
		gint64 inbox = store_folder_role(db, a->id, ROLE_INBOX);
		store_close(db);
		gboolean is_inbox = e->folder == inbox;
		event_free(e);
		if (is_inbox)
			break;
	}
	printf("ready: deliver a message now (waiting %d s)\n", secs);
	fflush(stdout);
	gint64 t0 = g_get_monotonic_time();
	e = wait_event(secs, EV_NEW_MAIL);
	if (e) {
		printf("new mail: %u message(s) after %d ms\n", e->ids->len, (int)((g_get_monotonic_time() - t0) / 1000));
		event_free(e);
	} else {
		printf("no new mail seen\n");
	}
	sync_stop(a);
	g_usleep(300000);
	return e ? 0 : 1;
}

/* Against the fake Gmail and Yahoo (scripts/tests/mail-fake-provider.py): log in with the
 * normal password, a wrong one, and the app password as Google shows it (with spaces),
 * by IMAP and SMTP, and through the worker as the window sees it. */
static Account *fake_account(const char *id, const char *provider, const char *email, const char *host, int imap_port,
			     int smtp_port)
{
	Account *a = account_new();
	a->id = g_strdup(id);
	g_free(a->provider);
	a->provider = g_strdup(provider);
	a->email = g_strdup(email);
	a->imap_user = g_strdup(email);
	a->smtp_user = g_strdup(email);
	a->imap_host = g_strdup(host);
	a->smtp_host = g_strdup(host);
	a->imap_port = imap_port;
	a->smtp_port = smtp_port;
	a->imap_sec = a->smtp_sec = SEC_TLS;
	a->desc = g_strdup(email);
	if (!accounts)
		accounts = g_ptr_array_new();
	g_ptr_array_add(accounts, a);
	return a;
}

static void try_imap(Account *a, const char *pass, int want_code, const char *want_text)
{
	GError *e = NULL;
	Imap *im = imap_connect(a->imap_host, a->imap_port, TRUE, a->imap_user, pass, FALSE, &e);
	if (want_code < 0) {
		CHECK(im != NULL, "%s: IMAP signs in (%s)", a->email, e ? e->message : "");
		if (im) {
			GPtrArray *fs = g_ptr_array_new();
			CHECK(imap_list(im, fs, &e) && fs->len >= 2, "%s: folders listed", a->email);
			g_ptr_array_free(fs, TRUE);
		}
	} else {
		CHECK(!im && e && e->code == want_code, "%s: IMAP refused with code %d, got %d (%s)", a->email, want_code,
		      e ? e->code : -1, e ? e->message : "signed in");
		CHECK(e && strstr(e->message, want_text), "%s: says [%s], got [%s]", a->email, want_text, e ? e->message : "");
		printf("  IMAP %s: %s\n", a->email, e ? e->message : "");
	}
	imap_close(im);
	g_clear_error(&e);
}

static void try_smtp(Account *a, const char *pass, int want_code, const char *want_text)
{
	GError *e = NULL;
	gboolean ok = smtp_check(a->smtp_host, a->smtp_port, TRUE, a->smtp_user, pass, FALSE, &e);
	if (want_code < 0) {
		CHECK(ok, "%s: SMTP signs in (%s)", a->email, e ? e->message : "");
	} else {
		CHECK(!ok && e && e->code == want_code, "%s: SMTP refused with code %d, got %d (%s)", a->email, want_code,
		      e ? e->code : -1, e ? e->message : "signed in");
		CHECK(e && strstr(e->message, want_text), "%s: says [%s], got [%s]", a->email, want_text, e ? e->message : "");
		printf("  SMTP %s: %s\n", a->email, e ? e->message : "");
	}
	g_clear_error(&e);
}

static int t_apppw(const char *host)
{
	Account *g = fake_account("g1", "gmail", "aroha.test@gmail.com", host, 12993, 12465);
	/* the normal password, with 2-Step Verification on: Google wants an app password */
	try_imap(g, "kauri-normal-pass", MAIL_ERR_AUTH, "Application-specific password required");
	try_smtp(g, "kauri-normal-pass", MAIL_ERR_AUTH, "5.7.9 Application-specific password required");
	/* a wrong one */
	try_imap(g, "not-my-password", MAIL_ERR_AUTH, "Invalid credentials");
	try_smtp(g, "not-my-password", MAIL_ERR_AUTH, "5.7.8 Username and Password not accepted");
	/* each of those gets the app-password sheet: the account is Google's */
	const AppPassword *apw = app_password_for(g);
	CHECK(apw && !strcmp(apw->who, "Google"), "Gmail's refusals lead to Google's app-password sheet");
	/* the app password as Google shows it, pasted: spaces and all */
	char *clean = app_password_clean("wxyz abcd efgh jkmn");
	try_imap(g, clean, -1, NULL);
	try_smtp(g, clean, -1, NULL);
	/* no 2-Step Verification: the normal password is just refused */
	Account *t = fake_account("g2", "gmail", "tane.test@gmail.com", host, 12993, 12465);
	try_imap(t, "rimu-normal-pass", MAIL_ERR_AUTH, "Invalid credentials");
	/* Google wanting the sign-in confirmed in a browser: an [ALERT] about logging in */
	Account *w = fake_account("g3", "other", "web.test@gmail.com", host, 12993, 12465);
	try_imap(w, "totara-normal-pass", MAIL_ERR_AUTH, "Please log in via your web browser");
	/* Yahoo's */
	Account *y = fake_account("y1", "yahoo", "mere.test@yahoo.com", host, 12994, 12466);
	try_imap(y, "pohutukawa-normal", MAIL_ERR_AUTH, "Invalid credentials");
	try_smtp(y, "pohutukawa-normal", MAIL_ERR_AUTH, "5.7.0");
	apw = app_password_for(y);
	CHECK(apw && !strcmp(apw->who, "Yahoo"), "Yahoo's refusals lead to Yahoo's app-password sheet");
	try_imap(y, "qrstuvwxyzabcdef", -1, NULL);
	/* through the worker, as the window sees it: the normal password kept, then the error
	 * event the window answers with password_sheet(), which shows Google's app-password
	 * sheet for this account */
	secret_store(g->id, "kauri-normal-pass", NULL);
	sync_start(g);
	Event *ev = wait_event(30, EV_ERROR);
	CHECK(ev && ev->code == MAIL_ERR_AUTH && ev->text && strstr(ev->text, "Application-specific password required"),
	      "the worker reports Gmail's refusal as a sign-in problem (code %d: %s)", ev ? ev->code : -1, ev ? ev->text : "none");
	if (ev)
		event_free(ev);
	sync_stop(g);
	/* the app password, kept as the sheet keeps it: the worker gets on */
	secret_store(g->id, clean, NULL);
	sync_start(g);
	ev = wait_event(30, EV_ONLINE);
	CHECK(ev != NULL, "with the app password the worker connects (%s)", ev && ev->text ? ev->text : "");
	if (ev)
		event_free(ev);
	sync_stop(g);
	secret_forget(g->id);
	wipe_free(clean);
	/* a server that can't be reached: that's told too, with its code, which is 0 */
	Account *n = fake_account("n1", "other", "ngaio.test@example.org", host, 1, 1);
	secret_store(n->id, "matai-normal-pass", NULL);
	sync_start(n);
	ev = wait_event(30, EV_ERROR);
	CHECK(ev && ev->code == MAIL_ERR_NET && ev->text && *ev->text, "a server that can't be reached is told (%s)", ev ? SAID(ev->text) : "nothing said");
	if (ev)
		event_free(ev);
	sync_stop(n);
	secret_forget(n->id);
	g_usleep(300000);
	printf("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

/* The fake provider's /admin: a GET, its JSON */
static size_t on_admin_data(char *p, size_t size, size_t n, void *u)
{
	g_string_append_len(u, p, size * n);
	return size * n;
}

static char *admin(const char *host, const char *what)
{
	char *url = g_strdup_printf("https://%s:12443/admin/%s", host, what);
	GString *b = g_string_new(NULL);
	CURL *c = curl_easy_init();
	curl_easy_setopt(c, CURLOPT_URL, url);
	curl_easy_setopt(c, CURLOPT_CAINFO, g_getenv("SSL_CERT_FILE"));
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_admin_data);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, b);
	curl_easy_perform(c);
	curl_easy_cleanup(c);
	g_free(url);
	return g_string_free(b, FALSE);
}

static int stat_of(const char *host, const char *key)
{
	char *j = admin(host, "stats"), *v = oauth_json_get(j, key);
	int n = v ? atoi(v) : -1;
	g_free(v);
	g_free(j);
	return n;
}

typedef struct {
	gboolean done;
	char *refresh, *access, *msg;
	int expires, code;
} Signed;

static void on_signed(const char *refresh, const char *access, int expires_in, const GError *err, gpointer u)
{
	Signed *r = u;
	r->done = TRUE;
	r->refresh = g_strdup(refresh);
	r->access = g_strdup(access);
	r->expires = expires_in;
	r->code = err ? err->code : -1;
	r->msg = err ? g_strdup(err->message) : NULL;
}

static void signed_clear(Signed *r)
{
	g_free(r->refresh);
	g_free(r->access);
	g_free(r->msg);
	memset(r, 0, sizeof *r);
}

static void spin(int ms, gboolean *until)
{
	gint64 end = g_get_monotonic_time() + (gint64)ms * 1000;
	while ((!until || !*until) && g_get_monotonic_time() < end) {
		while (g_main_context_iteration(NULL, FALSE))
			;
		g_usleep(10000);
	}
}

/* Sign in in the stand-in browser; the flow's answer in r */
static OAuthFlow *sign_in(const char *svc, const char *email, Signed *r, int wait_ms)
{
	signed_clear(r);
	GError *e = NULL;
	OAuthFlow *f = oauth_signin(svc, email, FALSE, on_signed, r, &e);
	CHECK(f != NULL, "%s: the sign-in starts (%s)", svc, e ? e->message : "");
	g_clear_error(&e);
	if (f && wait_ms)
		spin(wait_ms, &r->done);
	return f;
}

static void keep(Account *a, Signed *r)
{
	if (!r->refresh || !r->access)
		return;   /* (the sign-in failed: said already) */
	char *label = g_strdup_printf("Mail sign-in (%s)", oauth_name(oauth_service_for(a)));
	secret_store_labelled(a->id, r->refresh, label, NULL);
	oauth_remember(a->id, r->access, r->expires);
	g_free(label);
}

static gboolean imap_ok(Account *a, int *code, char **msg)
{
	GError *e = NULL;
	Imap *im = account_imap_connect(a, &e);
	if (code)
		*code = e ? e->code : -1;
	if (msg)
		*msg = e ? g_strdup(e->message) : NULL;
	gboolean ok = im != NULL;
	if (im) {
		GPtrArray *fs = g_ptr_array_new();
		ok = imap_list(im, fs, NULL) && fs->len >= 2;
		g_ptr_array_free(fs, TRUE);
	} else {
		printf("  IMAP %s: %s\n", a->email, e ? e->message : "?");
	}
	imap_close(im);
	g_clear_error(&e);
	return ok;
}

static gboolean send_ok(Account *a, const char *subject)
{
	Outgoing o = {0};
	o.from_name = "Test";
	o.from_addr = a->email;
	o.to = "mere@example.org";
	o.subject = (char *)subject;
	o.body = "Sent by mail-test oauth.\n";
	GBytes *b = build_message(&o, NULL);
	GPtrArray *r = g_ptr_array_new();
	g_ptr_array_add(r, "mere@example.org");
	GError *e = NULL;
	gboolean ok = b && account_smtp(a, r, b, NULL, NULL, &e);
	if (!ok)
		printf("  SMTP %s: %s\n", a->email, e ? e->message : "?");
	g_clear_error(&e);
	g_ptr_array_free(r, TRUE);
	if (b)
		g_bytes_unref(b);
	g_free(o.msgid);
	return ok;
}

/* the port a flow waits on, from its page's redirect_uri */
static int flow_port(OAuthFlow *f)
{
	const char *u = strstr(oauth_flow_url(f), "redirect_uri=");
	const char *p = u ? strstr(u, "%3A") : NULL;
	p = p ? strstr(p + 3, "%3A") : NULL;
	return p ? atoi(p + 3) : 0;
}

/* a GET to the port, as anything else on this computer could send: the status, or 0 */
static int knock(int port, const char *path)
{
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in a = {0};
	a.sin_family = AF_INET;
	a.sin_port = htons(port);
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	int status = 0;
	if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) {
		char *rq = g_strdup_printf("GET %s HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n", path);
		if (write(fd, rq, strlen(rq)) > 0) {
			char buf[512] = "";
			ssize_t n = read(fd, buf, sizeof buf - 1);
			if (n > 12)
				status = atoi(buf + 9);
		}
		g_free(rq);
	}
	close(fd);
	return status;
}

static int t_oauth(const char *host)
{
	CHECK(oauth_configured("google") && oauth_configured("microsoft"), "the test oauth.conf is read");
	g_free(admin(host, "mode?m=consent"));
	Signed r = {0};

	/* Google: the whole sign-in */
	printf("-- Google: sign in in the browser\n");
	sign_in("google", "kiri.test@gmail.com", &r, 20000);
	CHECK(r.done && r.code < 0, "signed in with Google (%s)", r.msg ? r.msg : "");
	CHECK(r.refresh && g_str_has_prefix(r.refresh, "1//0fake-") && r.access && r.expires == 3599, "tokens back");
	CHECK(stat_of(host, "code") == 1 && stat_of(host, "bad_state_or_pkce") == 0, "the code exchanged once, PKCE checked");
	Account *g = fake_account("o1", "gmail", "kiri.test@gmail.com", host, 12993, 12465);
	g->oauth = TRUE;
	keep(g, &r);
	int x0 = stat_of(host, "xoauth2");
	CHECK(imap_ok(g, NULL, NULL), "Gmail IMAP with the token");
	CHECK(send_ok(g, "Kia ora from XOAUTH2"), "Gmail SMTP with the token");
	CHECK(stat_of(host, "xoauth2") == x0 + 2, "XOAUTH2, where both are offered");
	CHECK(stat_of(host, "sent") >= 1, "the message arrived");

	/* the server refuses the kept token (it ran out early): a fresh one, once */
	printf("-- the token refused: refreshed\n");
	int rf = stat_of(host, "refresh"), bad = stat_of(host, "bearer_refused");
	g_free(admin(host, "expire?user=kiri.test@gmail.com"));
	CHECK(imap_ok(g, NULL, NULL), "IMAP again after a refresh");
	CHECK(stat_of(host, "refresh") == rf + 1 && stat_of(host, "bearer_refused") == bad + 1, "one refusal, one refresh");
	g_free(admin(host, "expire?user=kiri.test@gmail.com"));
	CHECK(send_ok(g, "After the refresh"), "SMTP again after a refresh");
	CHECK(stat_of(host, "refresh") == rf + 2, "SMTP refreshed too");

	/* the kept token about to run out: refreshed before it's used */
	gboolean fresh = TRUE;
	char *tok = oauth_access_token(g, FALSE, &fresh, NULL);
	CHECK(tok && !fresh, "the kept token, from memory");
	oauth_remember(g->id, tok, 60);
	wipe_free(tok);
	rf = stat_of(host, "refresh");
	bad = stat_of(host, "bearer_refused");
	CHECK(imap_ok(g, NULL, NULL), "IMAP with a token refreshed ahead of time");
	CHECK(stat_of(host, "refresh") == rf + 1 && stat_of(host, "bearer_refused") == bad, "refreshed before, never refused");

	/* OAUTHBEARER where only that is offered */
	printf("-- OAUTHBEARER\n");
	Account *b = fake_account("o3", "gmail", "kiri.test@gmail.com", host, 12996, 12467);
	b->oauth = TRUE;
	char *rt = secret_lookup(g->id);
	secret_store(b->id, rt, NULL);
	wipe_free(rt);
	int ob = stat_of(host, "oauthbearer");
	CHECK(imap_ok(b, NULL, NULL) && send_ok(b, "Kia ora from OAUTHBEARER"), "IMAP and SMTP by OAUTHBEARER");
	g_free(admin(host, "expire?user=kiri.test@gmail.com"));
	CHECK(imap_ok(b, NULL, NULL), "OAUTHBEARER refused (invalid_token), refreshed, in");
	CHECK(stat_of(host, "oauthbearer") >= ob + 4, "OAUTHBEARER used (%d)", stat_of(host, "oauthbearer") - ob);

	/* revoked: sign in again */
	printf("-- revoked\n");
	g_free(admin(host, "revoke?user=kiri.test@gmail.com"));
	int code = 0;
	char *msg = NULL;
	CHECK(!imap_ok(g, &code, &msg) && code == MAIL_ERR_SIGNIN && msg && strstr(msg, "Token has been expired or revoked"),
	      "revoked: sign in again (code %d: %s)", code, msg ? msg : "");
	g_free(msg);
	sync_start(g);
	Event *ev = wait_event(30, EV_ERROR);
	CHECK(ev && ev->code == MAIL_ERR_SIGNIN, "the worker says so too, for the window's sign-in sheet (%d: %s)", ev ? ev->code : -1,
	      ev ? ev->text : "none");
	if (ev)
		event_free(ev);
	sync_stop(g);
	sign_in("google", g->email, &r, 20000);
	CHECK(r.done && r.code < 0, "signed in again");
	keep(g, &r);
	CHECK(imap_ok(g, NULL, NULL), "and in");
	sync_start(g);
	ev = wait_event(30, EV_ONLINE);
	CHECK(ev != NULL, "the worker connects again");
	if (ev)
		event_free(ev);
	sync_stop(g);

	/* Microsoft: Outlook's IMAP, SMTP with STARTTLS, refresh tokens that rotate */
	printf("-- Microsoft\n");
	sign_in("microsoft", "rangi.test@outlook.com", &r, 20000);
	CHECK(r.done && r.code < 0 && r.refresh && g_str_has_prefix(r.refresh, "M.C5fake-"), "signed in with Microsoft (%s)",
	      r.msg ? r.msg : "");
	Account *m = fake_account("o2", "outlook", "rangi.test@outlook.com", host, 12995, 12587);
	m->smtp_sec = SEC_STARTTLS;
	m->oauth = TRUE;
	keep(m, &r);
	CHECK(imap_ok(m, NULL, NULL), "Outlook IMAP with the token");
	CHECK(send_ok(m, "Kia ora from Outlook"), "Outlook SMTP (STARTTLS) with the token");
	char *old = secret_lookup(m->id);
	oauth_forget(m->id);
	CHECK(imap_ok(m, NULL, NULL), "refreshed");
	char *now = secret_lookup(m->id);
	CHECK(old && now && strcmp(old, now), "the new refresh token kept");
	oauth_forget(m->id);
	CHECK(imap_ok(m, NULL, NULL), "and it works (the old one is used up)");
	wipe_free(old);
	wipe_free(now);
	g_free(admin(host, "revoke?user=rangi.test@outlook.com"));
	CHECK(!imap_ok(m, &code, &msg) && code == MAIL_ERR_SIGNIN && msg && strstr(msg, "AADSTS70000") && !strstr(msg, "Trace ID"),
	      "Microsoft's revoked: sign in again, its first words only (%s)", msg ? msg : "");
	g_free(msg);
	/* a password to Outlook: refused, as Microsoft does */
	GError *e = NULL;
	Imap *im = imap_connect(host, 12995, TRUE, m->email, "a-password", FALSE, &e);
	CHECK(!im && e && e->code == MAIL_ERR_AUTH, "Outlook refuses a password (%s)", e ? e->message : "");
	imap_close(im);
	g_clear_error(&e);

	/* the person says no */
	printf("-- denied\n");
	g_free(admin(host, "mode?m=deny"));
	sign_in("google", "kiri.test@gmail.com", &r, 20000);
	CHECK(r.done && r.code == MAIL_ERR_SIGNIN && r.msg && strstr(r.msg, "didn’t allow"), "denied (%s)", r.msg ? r.msg : "");

	/* someone else knocks on the port; then Cancel */
	printf("-- a stranger's request, then Cancel\n");
	g_free(admin(host, "mode?m=hang"));
	int a0 = stat_of(host, "authorize");
	OAuthFlow *f = sign_in("google", "kiri.test@gmail.com", &r, 0);
	gint64 end = g_get_monotonic_time() + 10 * G_USEC_PER_SEC;
	while (stat_of(host, "authorize") == a0 && g_get_monotonic_time() < end)
		spin(100, NULL);
	int port = f ? flow_port(f) : 0;
	CHECK(port > 1024, "it waits on a port of its own (%d)", port);
	CHECK(knock(port, "/?code=4%2F0stolen&state=not-ours") == 400, "a request without Mail's state is refused");
	CHECK(knock(port, "/favicon.ico") == 404, "anything else: not found");
	spin(300, NULL);
	CHECK(!r.done, "and Mail keeps waiting for its own");
	oauth_flow_cancel(f);
	spin(1500, NULL);
	CHECK(!r.done, "Cancel: no answer comes");
	CHECK(knock(port, "/") == 0, "Cancel: the port is closed");
	g_free(admin(host, "mode?m=consent"));
	signed_clear(&r);
	g_usleep(300000);
	printf("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

/* G4_MAIL_OAUTH_CONF empty, as G4 Linux ships until it's registered */
static int t_oauth_off(void)
{
	CHECK(!oauth_configured("google") && !oauth_configured("microsoft"), "no client IDs");
	GError *e = NULL;
	OAuthFlow *f = oauth_signin("microsoft", "rangi.test@outlook.com", FALSE, on_signed, NULL, &e);
	CHECK(!f && e && strstr(e->message, "can’t sign in to Microsoft yet"), "no sign-in without one (%s)", e ? e->message : "");
	g_clear_error(&e);
	Account *g = fake_account("o9", "gmail", "kiri.test@gmail.com", "localhost", 12993, 12465);
	g->oauth = TRUE;
	char *t = oauth_access_token(g, FALSE, NULL, &e);
	CHECK(!t && e && e->code == MAIL_ERR_SIGNIN, "an account signed in before: sign in again (%s)", e ? e->message : "");
	g_clear_error(&e);
	CHECK(app_password_for(g) != NULL, "and Google's falls back to its app password");
	printf("%d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

static int t_autoconfig(const char *email)
{
	Account *a = account_new();
	a->email = g_strdup(email);
	GString *log = g_string_new(NULL);
	GError *e = NULL;
	gboolean ok = autoconfig_find(a, log, &e);
	printf("%s", log->str);
	if (ok)
		printf("IMAP %s:%d %s user %s\nSMTP %s:%d %s user %s\n", a->imap_host, a->imap_port,
		       a->imap_sec == SEC_TLS ? "TLS" : "STARTTLS", a->imap_user, a->smtp_host, a->smtp_port,
		       a->smtp_sec == SEC_TLS ? "TLS" : "STARTTLS", a->smtp_user);
	else
		printf("not found: %s\n", e->message);
	return ok ? 0 : 1;
}

/* ---- Mailboxes that aren't in the server's list ---- */

static void listed(sqlite3 *db, const char *const *paths)
{
	GPtrArray *l = g_ptr_array_new_with_free_func(g_free);
	for (int i = 0; paths[i]; i++) {
		ImapFolder *f = g_new0(ImapFolder, 1);
		f->path = (char *)paths[i], f->name = (char *)paths[i], f->delim = '/', f->unseen = f->total = -1;
		g_ptr_array_add(l, f);
	}
	store_sync_folders(db, "t", l);
	g_ptr_array_free(l, TRUE);
}

static int number(sqlite3 *db, const char *sql)
{
	sqlite3_stmt *s = NULL;
	sqlite3_prepare_v2(db, sql, -1, &s, NULL);
	int n = sqlite3_step(s) == SQLITE_ROW ? sqlite3_column_int(s, 0) : -1;
	sqlite3_finalize(s);
	return n;
}

static int t_mailboxes(void)
{
	static const char *const all[] = {"INBOX", "Bills", "Drafts", "Moved", NULL}, *const one[] = {"INBOX", NULL};
	const char *const later = "UPDATE missing SET since=since-400";
	sqlite3 *db = store_open();
	if (number(db, "SELECT COUNT(*) FROM folders") != 0) {
		printf("this needs an empty data folder of its own (HOME)\n");
		return 2;
	}
	listed(db, all);
	sqlite3_exec(db, "INSERT INTO msgs(folder, uid, subject) SELECT id, 7, 'there too' FROM folders;"
			 "INSERT INTO msgs(folder, uid, subject) SELECT id, 4026531841, 'only here' FROM folders WHERE path='Drafts';"
			 "INSERT INTO ops(account, kind, dest) SELECT 't', 1, id FROM folders WHERE path='Moved'", NULL, NULL, NULL);
	listed(db, one);
	listed(db, one);
	CHECK(number(db, "SELECT COUNT(*) FROM folders") == 4 && number(db, "SELECT COUNT(*) FROM msgs") == 5, "missing from a list or two: still here");
	sqlite3_exec(db, later, NULL, NULL, NULL);
	listed(db, all);
	CHECK(number(db, "SELECT COUNT(*) FROM missing") == 0, "back in the list: forgotten that it was missing");
	listed(db, one);
	CHECK(number(db, "SELECT COUNT(*) FROM folders") == 4, "missing again: counted from now");
	sqlite3_exec(db, later, NULL, NULL, NULL);
	listed(db, one);
	CHECK(number(db, "SELECT COUNT(*) FROM folders WHERE path='Bills'") == 0 &&
	      number(db, "SELECT COUNT(*) FROM msgs") == 4, "still missing after a while: gone, with its messages");
	CHECK(number(db, "SELECT COUNT(*) FROM msgs WHERE subject='only here'") == 1, "a draft that's only here stays, and its mailbox");
	CHECK(number(db, "SELECT COUNT(*) FROM folders WHERE path='Moved'") == 1, "so does one that a message is on its way to");
	sqlite3_exec(db, "DELETE FROM ops; DELETE FROM msgs WHERE uid>=4026531840", NULL, NULL, NULL);
	listed(db, one);
	CHECK(number(db, "SELECT COUNT(*) FROM folders") == 1 && number(db, "SELECT COUNT(*) FROM msgs") == 1 &&
	      number(db, "SELECT COUNT(*) FROM missing") == 0, "then they go too");
	/* the server numbers a mailbox again, with things still to do in it and in another */
	sqlite3_exec(db, "INSERT INTO ops(account, kind, folder, uids, flags) SELECT 't', k, id, '7', 9 FROM folders,"
			 " (SELECT 0 AS k UNION SELECT 1 UNION SELECT 2 UNION SELECT 4) WHERE path='INBOX';"
			 "INSERT INTO ops(account, kind, folder, uids) VALUES('t', 2, 999, '7');"
			 "INSERT INTO ops(account, kind, raw) VALUES('t', 5, 'x')", NULL, NULL, NULL);
	store_folder_clear(db, number(db, "SELECT id FROM folders WHERE path='INBOX'"));
	CHECK(number(db, "SELECT COUNT(*) FROM ops WHERE kind IN (0, 1, 2) AND folder!=999") == 0, "renumbered: nothing's done to messages by their old numbers");
	CHECK(number(db, "SELECT COUNT(*) FROM ops WHERE kind=4 AND uids='' AND flags=0") == 1, "a draft's older copies are found by its name");
	CHECK(number(db, "SELECT COUNT(*) FROM ops") == 3, "the rest is still to do");
	sqlite3_close(db);
	printf("mailboxes: %d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

/* A server without MOVE and UIDPLUS: what another program marked deleted stays, and stays marked. */
static void t_marked(Account *a, Imap *im)
{
	ImapSelected sel;
	GError *e = NULL;
	guint32 uid[4];
	char *box = g_strdup_printf("Marked %x", g_random_int());
	g_setenv("G4_MAIL_TEST_PLAIN_IMAP", "1", TRUE);
	CHECK(imap_create(im, box, &e), "a mailbox: %s", SAID(e ? e->message : NULL));
	for (int i = 0; i < 4; i++) {
		GBytes *b = test_message(a, "a marked bill", "mere@example.org", NULL, "Kia ora.\n", FALSE, NULL, NULL);
		CHECK(imap_append(im, box, 0, b, &uid[i], NULL), "a message put there");
		g_bytes_unref(b);
	}
	GArray *u = g_array_new(FALSE, FALSE, sizeof(guint32));
	CHECK(imap_select(im, box, FALSE, &sel, NULL) && imap_uid_search(im, "ALL", u, NULL) && u->len == 4, "four of them");
	for (guint i = 0; i < u->len && i < 4; i++)
		uid[i] = g_array_index(u, guint32, i);
	char *second = g_strdup_printf("%u", uid[1]), *rest = g_strdup_printf("%u,%u", uid[0], uid[2]);
	CHECK(imap_store(im, second, TRUE, F_DELETED, NULL), "another program marks the second");
	CHECK(imap_move(im, rest, "Trash", &e), "the first and third moved: %s", SAID(e ? e->message : NULL));
	g_array_set_size(u, 0);
	CHECK(imap_uid_search(im, "ALL", u, NULL) && u->len == 2 && g_array_index(u, guint32, 0) == uid[1], "the marked one is still there (%u left)", u->len);
	g_array_set_size(u, 0);
	CHECK(imap_uid_search(im, "DELETED", u, NULL) && u->len == 1 && g_array_index(u, guint32, 0) == uid[1], "and still marked");
	CHECK(imap_expunge_uids(im, second, NULL), "asked for by number, it goes");
	g_array_set_size(u, 0);
	CHECK(imap_uid_search(im, "ALL", u, NULL) && u->len == 1, "it alone");
	g_unsetenv("G4_MAIL_TEST_PLAIN_IMAP");
	CHECK(imap_select(im, "INBOX", TRUE, &sel, NULL) && imap_delete_folder(im, box, NULL), "the mailbox goes");
	g_array_set_size(u, 0);
	if (imap_select(im, "Trash", FALSE, &sel, NULL) && imap_uid_search(im, "SUBJECT \"a marked bill\"", u, NULL) && u->len) {
		char *set = uidset_from_array((guint32 *)u->data, u->len);
		imap_expunge_uids(im, set, NULL);
		g_free(set);
	}
	g_array_unref(u);
	g_free(second);
	g_free(rest);
	g_free(box);
	g_clear_error(&e);
}

/* ---- Mailboxes made, renamed and deleted ---- */

/* Done, and what was said: NULL, it went well. */
static char *box(Account *a, MailboxDo what, gint64 folder, const char *name, gint64 *id)
{
	sync_mailbox(a, what, folder, name);
	Event *x = wait_event(40, EV_MAILBOX);
	if (x) {
		char *t = g_strdup(x->text);
		if (id)
			*id = x->folder;
		event_free(x);
		return t;
	}
	return g_strdup("(nothing was heard)");
}

static guint on_server(Imap *im, const char *path)
{
	ImapSelected sel;
	return imap_select(im, path, TRUE, &sel, NULL) ? sel.exists : G_MAXUINT;
}

static int t_boxes(int argc, char **argv)
{
	if (argc < 5)
		return 2;
	Account *a = test_account(3, argv + 2, 0);
	ui_db = store_open();
	Imap *im = look(a, atoi(argv[3]));
	if (!im)
		return 1;
	t_marked(a, im);
	guint trash0 = on_server(im, "Trash");
	if (trash0 == G_MAXUINT)
		trash0 = 0;
	sync_start(a);
	char *top = g_strdup_printf("Whānau %x", g_random_int()), *renamed = g_strdup_printf("%s & co", top), *t;
	gint64 id = 0, in = 0, same = 0;
	t = box(a, MB_NEW, 0, top, &id);
	Folder *f = store_folder(ui_db, id);
	CHECK(!t && f && !strcmp(f->name, top), "made, with a macron: %s", SAID(t));
	if (!f)
		return 1;
	char *path = mutf7_encode(top), *p2 = mutf7_encode(renamed), *was = g_strdup_printf("%s%cBills", path, f->delim), *now = g_strdup_printf("%s%cBills", p2, f->delim);
	CHECK(on_server(im, path) == 0, "it's on the server");
	t = box(a, MB_NEW, 0, top, NULL);
	CHECK(t && *t, "a second one of that name: refused, and why: %s", SAID(t));
	t = box(a, MB_NEW, id, "Bills", &in);
	CHECK(!t && on_server(im, was) == 0, "one inside it: %s", SAID(t));
	guint32 uid;
	for (int i = 0; i < 3; i++) {
		GBytes *b = test_message(a, "a bill", "mere@example.org", NULL, "Kia ora.\n", FALSE, NULL, NULL);
		CHECK(imap_append(im, was, 0, b, &uid, NULL), "a message put there");
		g_bytes_unref(b);
	}
	sync_open_folder(a, in);
	Msg *m = NULL;
	for (int i = 0; i < 500 && !(m = here(in, "a bill", FALSE)); i++) {
		g_main_context_iteration(NULL, FALSE);
		g_usleep(20000);
	}
	CHECK(m, "the messages came");
	t = box(a, MB_RENAME, id, renamed, &same);
	f = store_folder(ui_db, in);
	CHECK(!t && same == id && f && !strcmp(f->path, now), "renamed, with the one inside: %s", SAID(t));
	CHECK(m && store_msg(ui_db, m->id) && on_server(im, now) == 3 && on_server(im, was) == G_MAXUINT, "its messages needn't come again");
	t = box(a, MB_RENAME, store_folder_role(ui_db, a->id, ROLE_INBOX), "Post", NULL);
	CHECK(t && on_server(im, "INBOX") != G_MAXUINT, "never the Inbox: %s", SAID(t));
	t = box(a, MB_DELETE, id, NULL, NULL);
	CHECK(t && on_server(im, now) == 3, "not with one inside it: %s", SAID(t));
	t = box(a, MB_DELETE, in, NULL, NULL);
	CHECK(!t && on_server(im, now) == G_MAXUINT && !store_folder(ui_db, in), "deleted: %s", SAID(t));
	CHECK(on_server(im, "Trash") == trash0 + 3, "its messages are in the Trash (%u, then %u)", trash0, on_server(im, "Trash"));
	t = box(a, MB_DELETE, in, NULL, NULL);
	CHECK(t && *t, "one that isn't there: %s", SAID(t));
	t = box(a, MB_DELETE, id, NULL, NULL);
	CHECK(!t && on_server(im, p2) == G_MAXUINT, "and an empty one: %s", SAID(t));
	/* what this put in the Trash goes */
	GArray *mine = g_array_new(FALSE, FALSE, sizeof(guint32));
	ImapSelected sel;
	if (imap_select(im, "Trash", FALSE, &sel, NULL) && imap_uid_search(im, "SUBJECT \"a bill\"", mine, NULL) && mine->len) {
		char *set = uidset_from_array((guint32 *)mine->data, mine->len);
		imap_expunge_uids(im, set, NULL);
		g_free(set);
	}
	sync_stop(a);
	/* no network */
	Account *b = test_account(3, argv + 2, 0);
	b->id = g_strdup("away");
	b->imap_port = 1;
	sync_start(b);
	t = box(b, MB_NEW, 0, "Nowhere", NULL);
	CHECK(t && strstr(t, "reach the server"), "no network: said (%s)", SAID(t));
	sync_stop(b);
	imap_close(im);
	printf("boxes: %d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}

/* ---- The accounts' own file, between one start and the next ---- */

static int t_accounts(const char *how)
{
	static const char *const who[] = {"one", "two", "three", "four"};
	gboolean make = !strcmp(how, "make"), show = !strcmp(how, "show");
	ui_db = store_open();
	accounts_load();
	for (guint i = 0; show && i < accounts->len; i++) {
		Account *a = accounts->pdata[i];
		printf("%s %s \"%s\", ", a->id, a->email, a->signature ? a->signature : "");
	}
	for (int i = make ? 0 : 3; !show && i < (make ? 3 : 4); i++) {
		Account *a = account_new();
		a->desc = g_strdup(who[i]);
		a->email = g_strconcat(who[i], "@g4test.nz", NULL);
		a->imap_host = g_strconcat("imap.", who[i], NULL);
		a->smtp_host = g_strconcat("smtp.", who[i], NULL);
		a->signature = g_strconcat("Kia ora, ", who[i], NULL);
		g_ptr_array_add(accounts, a);
		accounts_save();
		char *in = g_strdup_printf("INSERT INTO folders(account, path, name, delim) VALUES('%s', 'INBOX', 'INBOX', '/')", a->id);
		CHECK(sqlite3_exec(ui_db, in, NULL, NULL, NULL) == SQLITE_OK, "%s: another account's place: %s", a->email, a->id);
		g_free(in);
	}
	printf("\n");
	store_close(ui_db);
	return fails ? 1 : 0;
}

int main(int argc, char **argv)
{
	mail_debug = g_getenv("G4_MAIL_DEBUG") != NULL;
	events = g_async_queue_new();
	loop = g_main_loop_new(NULL, FALSE);
	const char *what = argc > 1 ? argv[1] : "mime";
	int r = 0;
	if (!strcmp(what, "mime")) {
		t_headers();
		t_encodings();
		t_mime();
		t_addresses();
		t_html();
		t_build();
		t_lone_ends();
		t_imap_parse();
		t_app_password_units();
		t_oauth_units();
		printf("%d passed, %d failed\n", passes, fails);
		r = fails ? 1 : 0;
	} else if (!strcmp(what, "mailboxes")) {
		r = t_mailboxes();
	} else if (!strcmp(what, "heads")) {
		return t_heads(argc, argv);
	} else if (!strcmp(what, "imap")) {
		r = t_imap(argc, argv);
	} else if (!strcmp(what, "smtp")) {
		r = t_smtp(argc, argv);
	} else if (!strcmp(what, "sync") && argc >= 4) {
		r = t_sync(argc, argv);
	} else if (!strcmp(what, "faults")) {
		r = t_faults(argc, argv);
	} else if (!strcmp(what, "queue") && argc >= 4) {
		r = t_queue(argc, argv);
	} else if (!strcmp(what, "damaged")) {
		r = t_damaged();
	} else if (!strcmp(what, "accounts") && argc >= 3) {
		r = t_accounts(argv[2]);
	} else if (!strcmp(what, "breaks")) {
		r = t_breaks(argc, argv);
	} else if (!strcmp(what, "boxes")) {
		r = t_boxes(argc, argv);
	} else if (!strcmp(what, "ops")) {
		r = t_ops(argc, argv);
	} else if (!strcmp(what, "idle") && argc >= 4) {
		r = t_idle(argc, argv);
	} else if (!strcmp(what, "oauth")) {
		r = t_oauth(argc > 2 ? argv[2] : "localhost");
	} else if (!strcmp(what, "oauth-off")) {
		r = t_oauth_off();
	} else if (!strcmp(what, "apppw")) {
		r = t_apppw(argc > 2 ? argv[2] : "localhost");
	} else if (!strcmp(what, "own-ports") && argc >= 5) {
		/* own-ports HOST IMAP-PORT SMTP-PORT: an account set up with TLS chosen, on ports of one's own */
		Account *a = fake_account("own", "other", "ann@example.org", argv[2], atoi(argv[3]), atoi(argv[4]));
		const char *pw = g_getenv("G4_MAIL_TEST_PASSWORD");
		GError *e = NULL;
		Imap *im = account_try_imap(a, pw, FALSE, &e);
		printf("imap %s %s %d %s\n", im ? "ok" : "no", a->imap_sec == SEC_TLS ? "tls" : "starttls", e ? e->code : -1, e ? e->message : "");
		imap_close(im);
		g_clear_error(&e);
		gboolean ok = account_try_smtp(a, pw, FALSE, &e);
		printf("smtp %s %s %d %s\n", ok ? "ok" : "no", a->smtp_sec == SEC_TLS ? "tls" : "starttls", e ? e->code : -1, e ? e->message : "");
		g_clear_error(&e);
	} else if (!strcmp(what, "autoconfig") && argc >= 3) {
		r = t_autoconfig(argv[2]);
	} else {
		printf("see the top of test.c\n");
		r = 2;
	}
	return r;
}
