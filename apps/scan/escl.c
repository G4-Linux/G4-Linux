/* SPDX-License-Identifier: GPL-2.0-or-later */
/* eSCL. Four requests: what can you do (ScannerCapabilities), how are you (ScannerStatus),
 * scan this (a POST to ScanJobs, answered with the job's address), and the next page, please
 * (NextDocument, until there are none). Names are matched without their XML prefixes, which
 * makers choose for themselves. What particular makers need besides is from the notes of
 * the sane-airscan project. */
#include "scan.h"

#include <libsoup/soup.h>
#include <libxml/parser.h>
#include <stdlib.h>
#include <string.h>
#include "g4tr.h"

#define XML_MOST (2 << 20)              /* bytes of an answer in words, */
#define PAGE_MOST (128 << 20)           /* and of a page: a sheet at 1200 dots an inch may take 60 MB */
#define ANSWER_TIME 25                  /* seconds for an answer in words */

/* ---- XML ---- */

static gboolean is(xmlNode *n, const char *name) { return n->type == XML_ELEMENT_NODE && !strcmp((const char *)n->name, name); }

/* The first NAME under n, however deep. */
static xmlNode *deep(xmlNode *n, const char *name, int left)
{
	for (xmlNode *k = n ? n->children : NULL; k && left; k = k->next) {
		if (is(k, name))
			return k;
		xmlNode *r = k->type == XML_ELEMENT_NODE ? deep(k, name, left - 1) : NULL;
		if (r)
			return r;
	}
	return NULL;
}

static char *text(xmlNode *n)
{
	xmlChar *t = n ? xmlNodeGetContent(n) : NULL;
	char *r = t ? g_strstrip(g_strdup((const char *)t)) : NULL;
	xmlFree(t);
	return r;
}

#define LONGEST (200 * PER_INCH)        /* a feeder's longest page: nothing real is longer */

static int number(xmlNode *n, const char *name, int otherwise)
{
	g_autofree char *t = text(deep(n, name, 8));
	return t && g_ascii_isdigit(*t) ? (int)CLAMP(g_ascii_strtoll(t, NULL, 10), 0, LONGEST) : otherwise;
}

/* It came over the network, from anything: nothing else is fetched for it, and one that defines
 * words of its own (a DTD), which no scanner does, isn't read. */
static xmlDoc *parse(const char *xml, gsize len)
{
	xmlDoc *d = len && len <= XML_MOST ? xmlReadMemory(xml, (int)len, "scanner.xml", NULL,
							   XML_PARSE_NONET | XML_PARSE_NOERROR | XML_PARSE_NOWARNING) : NULL;
	if (d && (d->intSubset || d->extSubset)) {
		xmlFreeDoc(d);
		d = NULL;
	}
	return d;
}

/* A name from the network, to be shown on one line */
char *name_tidy(const char *from)
{
	g_autofree char *n = g_utf8_make_valid(from ? from : "", -1);
	GString *o = g_string_new(NULL);
	int left = 80;
	for (const char *p = n; *p && left; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);
		if (g_unichar_type(c) == G_UNICODE_FORMAT)      /* (one of these turns round the words after it) */
			continue;
		g_string_append_unichar(o, g_unichar_iscntrl(c) || g_unichar_isspace(c) || !g_unichar_isdefined(c) ? ' ' : c);
		left--;
	}
	return g_strstrip(g_string_free(o, FALSE));
}

static gint rising(gconstpointer a, gconstpointer b) { return *(const int *)a - *(const int *)b; }

static void add_res(GArray *a, int r)
{
	if (r < 50 || r > 9600)
		return;
	for (guint i = 0; i < a->len; i++)
		if (g_array_index(a, int, i) == r)
			return;
	g_array_append_val(a, r);
}

static void profile_walk(xmlNode *n, Input *in, int left)
{
	for (xmlNode *k = n->children; k && left; k = k->next) {
		if (k->type != XML_ELEMENT_NODE)
			continue;
		g_autofree char *t = text(k);
		if (!t)
			continue;
		if (is(k, "ColorMode")) {
			in->ink[INK_COLOUR] |= !strcmp(t, "RGB24");
			in->ink[INK_GREY] |= !strcmp(t, "Grayscale8");
			in->ink[INK_BW] |= !strcmp(t, "BlackAndWhite1");
		} else if (is(k, "DocumentFormat") || is(k, "DocumentFormatExt")) {
			in->jpeg |= !g_ascii_strcasecmp(t, "image/jpeg");
			in->ext |= is(k, "DocumentFormatExt");
		} else if (is(k, "DiscreteResolution")) {
			int x = number(k, "XResolution", 0);
			if (x == number(k, "YResolution", x))
				add_res(in->res, x);
		} else if (is(k, "XResolutionRange") || is(k, "ResolutionRange")) {
			int lo = number(k, "Min", 0), hi = number(k, "Max", 0);
			static const int usual[] = {75, 100, 150, 200, 300, 400, 600, 1200, 2400};
			for (gsize i = 0; i < G_N_ELEMENTS(usual); i++)
				if (usual[i] >= lo && usual[i] <= hi)
					add_res(in->res, usual[i]);
		} else {
			profile_walk(k, in, left - 1);
		}
	}
}

static void input_parse(xmlNode *n, Input *in)
{
	if (!n)
		return;
	in->max_w = number(n, "MaxWidth", 0);
	in->max_h = number(n, "MaxHeight", 0);
	in->min_w = CLAMP(number(n, "MinWidth", 16), 1, MAX(1, in->max_w));
	in->min_h = CLAMP(number(n, "MinHeight", 16), 1, MAX(1, in->max_h));
	in->res = g_array_new(FALSE, FALSE, sizeof(int));
	profile_walk(n, in, 12);
	g_array_sort(in->res, rising);
	in->there = in->max_w >= 100 && in->max_h >= 100 && in->res->len &&
		    (in->ink[INK_COLOUR] || in->ink[INK_GREY] || in->ink[INK_BW]);
}

gboolean caps_parse(const char *xml, gsize len, Caps *c)
{
	memset(c, 0, sizeof *c);
	xmlDoc *d = parse(xml, len);
	xmlNode *root = d ? xmlDocGetRootElement(d) : NULL;
	if (!root || !is(root, "ScannerCapabilities")) {
		if (d)
			xmlFreeDoc(d);
		return FALSE;
	}
	g_autofree char *name = text(deep(root, "MakeAndModel", 3));
	c->name = name_tidy(name);
	input_parse(deep(root, "PlatenInputCaps", 4), &c->in[IN_GLASS]);
	input_parse(deep(root, "AdfSimplexInputCaps", 4), &c->in[IN_FEEDER]);
	input_parse(deep(root, "AdfDuplexInputCaps", 4), &c->in[IN_FEEDER_BOTH]);
	xmlFreeDoc(d);
	for (int i = 0; i < IN_COUNT; i++)
		if (c->in[i].there)
			return TRUE;
	caps_clear(c);
	return FALSE;
}

void caps_clear(Caps *c)
{
	g_free(c->name);
	for (int i = 0; i < IN_COUNT; i++)
		if (c->in[i].res)
			g_array_unref(c->in[i].res);
	memset(c, 0, sizeof *c);
}

int caps_res(const Input *in, int want)
{
	for (guint i = 0; in->res && i < in->res->len; i++)
		if (g_array_index(in->res, int, i) >= want)
			return g_array_index(in->res, int, i);
	return in->res && in->res->len ? g_array_index(in->res, int, in->res->len - 1) : want;
}

char *ask_xml(const Input *in, const Ask *a)
{
	static const char *const inks[] = {"RGB24", "Grayscale8", "BlackAndWhite1"};
	g_autofree char *ext = in->ext ? g_strdup("<scan:DocumentFormatExt>image/jpeg</scan:DocumentFormatExt>") : g_strdup("");
	g_autofree char *duplex = a->in == IN_GLASS ? g_strdup("")
				: g_strdup_printf("<scan:Duplex>%s</scan:Duplex>", a->in == IN_FEEDER_BOTH ? "true" : "false");
	int x = CLAMP(a->x, 0, in->max_w - in->min_w), y = CLAMP(a->y, 0, in->max_h - in->min_h);
	return g_strdup_printf(
		"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
		"<scan:ScanSettings xmlns:scan=\"http://schemas.hp.com/imaging/escl/2011/05/03\" "
		"xmlns:pwg=\"http://www.pwg.org/schemas/2010/12/sm\">"
		"<pwg:Version>2.0</pwg:Version>"
		"<pwg:ScanRegions><pwg:ScanRegion>"
		"<pwg:ContentRegionUnits>escl:ThreeHundredthsOfInches</pwg:ContentRegionUnits>"
		"<pwg:XOffset>%d</pwg:XOffset><pwg:YOffset>%d</pwg:YOffset><pwg:Width>%d</pwg:Width><pwg:Height>%d</pwg:Height>"
		"</pwg:ScanRegion></pwg:ScanRegions>"
		"<pwg:InputSource>%s</pwg:InputSource>"
		"<scan:ColorMode>%s</scan:ColorMode>"
		"<pwg:DocumentFormat>image/jpeg</pwg:DocumentFormat>%s"
		"<scan:XResolution>%d</scan:XResolution><scan:YResolution>%d</scan:YResolution>%s"
		"</scan:ScanSettings>",
		x, y, CLAMP(a->w, in->min_w, in->max_w - x), CLAMP(a->h, in->min_h, in->max_h - y),
		a->in == IN_GLASS ? "Platen" : "Feeder", inks[a->ink], ext, a->res, a->res, duplex);
}

char *status_parse(const char *xml, gsize len, char **state)
{
	xmlDoc *d = parse(xml, len);
	xmlNode *root = d ? xmlDocGetRootElement(d) : NULL;
	char *adf = NULL;
	*state = NULL;
	if (root && is(root, "ScannerStatus")) {
		*state = text(deep(root, "State", 2));
		adf = text(deep(root, "AdfState", 2));
	}
	if (d)
		xmlFreeDoc(d);
	return adf;
}

char *job_uri(const char *base, const char *location)
{
	if (!location || !*location)
		return NULL;
	g_autoptr(GUri) b = g_uri_parse(base, SOUP_HTTP_URI_FLAGS, NULL);
	g_autoptr(GUri) l = b ? g_uri_parse_relative(b, location, SOUP_HTTP_URI_FLAGS, NULL) : NULL;
	if (!l || !*g_uri_get_path(l))
		return NULL;
	g_autoptr(GUri) r = g_uri_build(SOUP_HTTP_URI_FLAGS, g_uri_get_scheme(b), NULL, g_uri_get_host(b), g_uri_get_port(b),
					g_uri_get_path(l), g_uri_get_query(l), NULL);
	char *s = g_uri_to_string(r);
	gsize n = strlen(s);
	if (n && s[n - 1] == '/')
		s[n - 1] = 0;
	return s;
}

/* ---- Requests ---- */

static gboolean on_certificate(SoupMessage *m, GTlsCertificate *c, GTlsCertificateFlags f, gpointer u)
{
	(void)m; (void)c; (void)f; (void)u;
	return TRUE;            /* (a scanner on the home network signs its own) */
}

static SoupSession *net(void)
{
	static SoupSession *s;
	if (!s)                 /* (a lamp warms up, and a page at 600 takes a while) */
		s = soup_session_new_with_options("timeout", 120, "user-agent", "G4-Linux-Scan", NULL);
	return s;
}

static SoupMessage *request(const char *method, const char *base, const char *path)
{
	g_autofree char *u = path ? g_strdup_printf("%s/%s", base, path) : g_strdup(base);
	SoupMessage *m = soup_message_new(method, u);
	if (m) {
		soup_message_add_flags(m, SOUP_MESSAGE_NO_REDIRECT);
		g_signal_connect(m, "accept-certificate", G_CALLBACK(on_certificate), NULL);
	}
	return m;
}

/* An answer, read to its end, unless that's too far (most bytes) or too long in coming (seconds; 0: no
 * limit, as long as it doesn't go quiet). A scanner's address may be anything's. */
typedef struct {
	SoupMessage *m;
	GInputStream *in;
	GByteArray *got;
	gsize most;
	GCancellable *own, *stop;
	gulong link;
	guint late;
	gboolean slow;
	guint8 some[32768];
} Fetch;

static void fetch_free(Fetch *f)
{
	if (f->late)
		g_source_remove(f->late);
	if (f->stop)
		g_cancellable_disconnect(f->stop, f->link);
	g_clear_object(&f->stop);
	g_clear_object(&f->in);
	g_clear_object(&f->own);
	g_clear_object(&f->m);
	if (f->got)
		g_byte_array_unref(f->got);
	g_free(f);
}

static void fetch_fail(GTask *t, GError *e)
{
	Fetch *f = g_task_get_task_data(t);
	if (f->slow) {
		g_clear_error(&e);
		e = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_TIMED_OUT, "too slow");
	}
	if (f->in)
		g_input_stream_close_async(f->in, G_PRIORITY_DEFAULT, NULL, NULL, NULL);
	g_task_return_error(t, e);
	g_object_unref(t);
}

static void on_some(GObject *in, GAsyncResult *r, gpointer u)
{
	GTask *t = u;
	Fetch *f = g_task_get_task_data(t);
	GError *e = NULL;
	gssize n = g_input_stream_read_finish(G_INPUT_STREAM(in), r, &e);
	if (n < 0) {
		fetch_fail(t, e);
	} else if (!n) {
		g_input_stream_close_async(f->in, G_PRIORITY_DEFAULT, NULL, NULL, NULL);
		g_task_return_pointer(t, g_byte_array_free_to_bytes(g_steal_pointer(&f->got)), (GDestroyNotify)g_bytes_unref);
		g_object_unref(t);
	} else if (f->got->len + (gsize)n > f->most) {
		fetch_fail(t, g_error_new_literal(G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE, "too long"));
	} else {
		g_byte_array_append(f->got, f->some, (guint)n);
		g_input_stream_read_async(f->in, f->some, sizeof f->some, G_PRIORITY_DEFAULT, f->own, on_some, t);
	}
}

static void on_answer(GObject *o, GAsyncResult *r, gpointer u)
{
	GTask *t = u;
	Fetch *f = g_task_get_task_data(t);
	GError *e = NULL;
	f->in = soup_session_send_finish(SOUP_SESSION(o), r, &e);
	if (!f->in) {
		fetch_fail(t, e);
		return;
	}
	/* (room for all of it at once, if it says how much that is) */
	goffset says = soup_message_headers_get_content_length(soup_message_get_response_headers(f->m));
	f->got = g_byte_array_sized_new((guint)CLAMP(says, 0, (goffset)f->most));
	g_input_stream_read_async(f->in, f->some, sizeof f->some, G_PRIORITY_DEFAULT, f->own, on_some, t);
}

static gboolean on_late(gpointer u)
{
	Fetch *f = u;
	f->late = 0;
	f->slow = TRUE;
	g_cancellable_cancel(f->own);
	return G_SOURCE_REMOVE;
}

static void on_stop(GCancellable *c, gpointer own) { (void)c; g_cancellable_cancel(own); }

static void fetch(SoupMessage *m, gsize most, guint seconds, GCancellable *stop, GAsyncReadyCallback done, gpointer data)
{
	Fetch *f = g_new0(Fetch, 1);
	GTask *t = g_task_new(NULL, NULL, done, data);
	g_task_set_task_data(t, f, (GDestroyNotify)fetch_free);
	f->m = g_object_ref(m);
	f->most = most;
	f->own = g_cancellable_new();
	if (stop) {
		f->stop = g_object_ref(stop);
		f->link = g_cancellable_connect(stop, G_CALLBACK(on_stop), g_object_ref(f->own), g_object_unref);
	}
	if (seconds)
		f->late = g_timeout_add_seconds(seconds, on_late, f);
	soup_session_send_async(net(), m, G_PRIORITY_DEFAULT, f->own, on_answer, t);
}

static GBytes *fetch_finish(GAsyncResult *r, SoupMessage **m, GError **error)
{
	*m = ((Fetch *)g_task_get_task_data(G_TASK(r)))->m;     /* (it's there as long as r is) */
	return g_task_propagate_pointer(G_TASK(r), error);
}

typedef struct {
	CapsDone done;
	gpointer data;
	GCancellable *stop;
} CapsJob;

static void on_caps(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o;
	CapsJob *j = u;
	GError *e = NULL;
	SoupMessage *m;
	g_autoptr(GBytes) b = fetch_finish(r, &m, &e);
	Caps c = {0};
	if (g_cancellable_is_cancelled(j->stop)) {
		;                       /* (another was chosen, or the window closed) */
	} else if (e || soup_message_get_status(m) != 200) {
		j->done(NULL, !e && (soup_message_get_status(m) == 401 || soup_message_get_status(m) == 403)
			? _("The scanner asks for a password, which Scan can’t give yet.")
			: _("The scanner doesn’t answer. Is it on, and on the same network as this Mac?"), j->data);
	} else if (!caps_parse(g_bytes_get_data(b, NULL), g_bytes_get_size(b), &c)) {
		j->done(NULL, _("Scan doesn’t understand what this scanner says it can do."), j->data);
	} else {
		j->done(&c, NULL, j->data);
	}
	g_clear_error(&e);
	g_object_unref(j->stop);
	g_free(j);
}

void escl_caps(const char *base, GCancellable *stop, CapsDone done, gpointer data)
{
	g_autoptr(SoupMessage) m = request("GET", base, "ScannerCapabilities");
	if (!m) {
		done(NULL, _("That isn’t a scanner’s address."), data);
		return;
	}
	CapsJob *j = g_new(CapsJob, 1);
	*j = (CapsJob){done, data, g_object_ref(stop)};
	fetch(m, XML_MOST, ANSWER_TIME, stop, on_caps, j);
}

/* ---- A scan, a step at a time ---- */

typedef struct {
	char *base, *body, *job;
	gboolean feeder, ricoh, brother, hp_host;
	int pages, tries, posts;
	GCancellable *stop;
	ScanCalls calls;
	guint wait;
} Scan;

static void ask_status(Scan *s, GAsyncReadyCallback next);
static void post(Scan *s);
static void next_page(Scan *s);

static void drop_job(Scan *s)
{
	if (!s->job)
		return;
	g_autoptr(SoupMessage) m = request("DELETE", s->job, NULL);
	if (m)                  /* (it matters only to the scanner, which may be waiting) */
		fetch(m, XML_MOST, ANSWER_TIME, NULL, NULL, NULL);
}

static void scan_end(Scan *s, const char *error)
{
	if (s->wait)
		g_source_remove(s->wait);
	gboolean stopped = g_cancellable_is_cancelled(s->stop);
	if (error || stopped || !s->feeder)
		drop_job(s);
	if (!stopped)
		s->calls.done(error, s->calls.data);
	g_object_unref(s->stop);
	g_free(s->base);
	g_free(s->body);
	g_free(s->job);
	g_free(s);
}

static const char *feeder_says(const char *adf)
{
	if (!adf)
		return NULL;
	if (strstr(adf, "Empty"))
		return _("There’s no paper in the feeder. Put the pages in, and scan again.");
	if (strstr(adf, "Jam") || strstr(adf, "Mispick") || strstr(adf, "Multipick"))
		return _("Paper is stuck in the scanner’s feeder. Clear it, and scan again.");
	if (strstr(adf, "Open") || strstr(adf, "Hatch"))
		return _("The scanner’s feeder is open. Close it, and scan again.");
	return NULL;
}

static gboolean finish(GAsyncResult *r, Scan *s, GBytes **b, SoupMessage **m)
{
	GError *e = NULL;
	*b = fetch_finish(r, m, &e);
	if (!e)
		return TRUE;
	/* (one maker hangs up after the headers of the answer to a job: they are all that's needed) */
	gboolean fine = !g_cancellable_is_cancelled(s->stop) && soup_message_get_status(*m) == 201,
		 large = g_error_matches(e, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE);
	g_error_free(e);
	if (!fine)
		scan_end(s, large ? _("The page is too large for this Mac. Try a lower resolution.")
				  : _("The scanner stopped answering."));
	return fine;
}

static void send(Scan *s, SoupMessage *m, gsize most, guint seconds, GCancellable *stop, GAsyncReadyCallback next)
{
	if (!m) {
		scan_end(s, _("The scanner didn’t say where the scan is."));
		return;
	}
	if (s->hp_host)
		soup_message_headers_replace(soup_message_get_request_headers(m), "Host", "localhost");
	fetch(m, most, seconds, stop, next, s);
}

static gboolean again_page(gpointer u)
{
	Scan *s = u;
	s->wait = 0;
	next_page(s);
	return G_SOURCE_REMOVE;
}

static gboolean again_post(gpointer u)
{
	Scan *s = u;
	s->wait = 0;
	post(s);
	return G_SOURCE_REMOVE;
}

/* The scan gave no page, or stopped: why, if the scanner knows. */
static void on_why(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o;
	Scan *s = u;
	g_autoptr(GBytes) b = NULL;
	SoupMessage *m;
	if (!finish(r, s, &b, &m))
		return;
	g_autofree char *state = NULL, *adf = b ? status_parse(g_bytes_get_data(b, NULL), g_bytes_get_size(b), &state) : NULL;
	const char *why = s->feeder ? feeder_says(adf) : NULL;
	if (s->pages && adf && strstr(adf, "Empty"))
		why = NULL;             /* (all fed: that's how it should end) */
	else if (!s->pages && !why)
		why = _("The scanner didn’t send a page. Try again.");
	scan_end(s, why);
}

static void on_page(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o;
	Scan *s = u;
	g_autoptr(GBytes) b = NULL;
	SoupMessage *m;
	if (!finish(r, s, &b, &m))
		return;
	guint st = soup_message_get_status(m);
	if (g_cancellable_is_cancelled(s->stop)) {      /* (stopped as it came in: nobody waits for it) */
		scan_end(s, NULL);
	} else if (st == 200 && b && g_bytes_get_size(b)) {
		s->pages++;
		s->tries = 0;
		s->calls.page(b, s->calls.data);
		if (g_cancellable_is_cancelled(s->stop) || !s->feeder || s->pages >= 500)
			scan_end(s, NULL);
		else if (s->brother)
			s->wait = g_timeout_add(1000, again_page, s);
		else
			next_page(s);
	} else if (st == 503 && ++s->tries < 120) {
		s->wait = g_timeout_add(1000, again_page, s);
	} else if (st == 404 && !s->pages && ++s->tries < 3) {
		s->wait = g_timeout_add(1000, again_page, s);
	} else if (st == 404 || st == 410 || st == 200) {
		ask_status(s, on_why);
	} else {
		scan_end(s, st == 503 ? _("The scanner took too long.") : _("The scanner stopped in the middle of the scan."));
	}
}

static void next_page(Scan *s)
{
	if (g_cancellable_is_cancelled(s->stop)) {
		scan_end(s, NULL);
		return;
	}
	g_autoptr(SoupMessage) m = request("GET", s->job, "NextDocument");
	send(s, m, PAGE_MOST, 0, s->stop, on_page);
}

static void on_ready(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o;
	Scan *s = u;
	g_autoptr(GBytes) b = NULL;
	SoupMessage *m;
	if (finish(r, s, &b, &m))
		next_page(s);
}

static void on_post(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o;
	Scan *s = u;
	g_autoptr(GBytes) b = NULL;
	SoupMessage *m;
	if (!finish(r, s, &b, &m))
		return;
	guint st = soup_message_get_status(m);
	if ((st == 503 || st == 409) && ++s->posts < 10) {
		s->wait = g_timeout_add(2000, again_post, s);
		return;
	}
	if (st != 201) {
		scan_end(s, st == 503 || st == 409 ? _("The scanner is busy. Try again when it’s finished.")
			    : st == 401 || st == 403 ? _("The scanner asks for a password, which Scan can’t give yet.")
			    : _("The scanner won’t scan with these settings. Try another resolution or size."));
		return;
	}
	s->job = job_uri(s->base, soup_message_headers_get_one(soup_message_get_response_headers(m), "Location"));
	if (!s->job)
		scan_end(s, _("The scanner didn’t say where the scan is."));
	else if (s->ricoh)
		ask_status(s, on_ready);        /* (else it never begins) */
	else
		next_page(s);
}

static void post(Scan *s)
{
	if (g_cancellable_is_cancelled(s->stop)) {
		scan_end(s, NULL);
		return;
	}
	g_autoptr(SoupMessage) m = request("POST", s->base, "ScanJobs");
	g_autoptr(GBytes) b = g_bytes_new(s->body, strlen(s->body));
	if (m)
		soup_message_set_request_body_from_bytes(m, "text/xml", b);
	/* (never cut short: stopped meanwhile, the scanner has a job by then, and it has to be told) */
	send(s, m, XML_MOST, 0, NULL, on_post);
}

static void on_paper(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o;
	Scan *s = u;
	g_autoptr(GBytes) b = NULL;
	SoupMessage *m;
	if (!finish(r, s, &b, &m))
		return;
	g_autofree char *state = NULL, *adf = b ? status_parse(g_bytes_get_data(b, NULL), g_bytes_get_size(b), &state) : NULL;
	const char *why = feeder_says(adf);
	if (why)
		scan_end(s, why);
	else
		post(s);
}

static void ask_status(Scan *s, GAsyncReadyCallback next)
{
	g_autoptr(SoupMessage) m = request("GET", s->base, "ScannerStatus");
	send(s, m, XML_MOST, ANSWER_TIME, s->stop, next);
}

void escl_scan(const char *base, const Caps *c, const Ask *a, GCancellable *stop, const ScanCalls *calls)
{
	Scan *s = g_new0(Scan, 1);
	s->base = g_strdup(base);
	s->body = ask_xml(&c->in[a->in], a);
	s->feeder = a->in != IN_GLASS;
	s->stop = g_object_ref(stop);
	s->calls = *calls;
	const char *n = c->name ? c->name : "";
	s->ricoh = g_str_has_prefix(n, "RICOH");
	s->brother = g_str_has_prefix(n, "Brother ");
	s->hp_host = !strcmp(n, "HP LaserJet MFP M630") || !strcmp(n, "HP Color LaserJet FlowMFP M578");
	if (s->feeder)
		ask_status(s, on_paper);
	else
		post(s);
}
