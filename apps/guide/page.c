/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "page.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "g4tr.h"

#define MOST_BYTES (256 * 1024)
#define MOST_BLOCKS 3000
#define MOST_WORDS 8000         /* bytes in one paragraph */
#define MOST_CELLS 4
#define MOST_TOPICS 200

/* ---- Files ---- */

char *file_read(const char *path, gsize most, gsize *len, GError **error)
{
	/* (not waiting for a pipe's other end; what was opened is what's looked at) */
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
	struct stat st;
	int why = 0;
	if (fd < 0 || fstat(fd, &st) != 0)
		why = errno;
	else if (!S_ISREG(st.st_mode))
		why = EINVAL;
	else if (st.st_size > (off_t)most)
		why = EFBIG;
	char *s = why ? NULL : g_malloc(most + 1);
	gsize n = 0;
	while (s) {
		ssize_t got = read(fd, s + n, most + 1 - n);
		if (got < 0 && errno == EINTR)
			continue;
		if (got < 0)
			why = errno;
		else
			n += (gsize)got;
		if (n > most)
			why = EFBIG;
		if (got <= 0 || why)
			break;
	}
	if (fd >= 0)
		close(fd);
	if (why) {
		g_free(s);
		g_set_error_literal(error, G_IO_ERROR, g_io_error_from_errno(why), g_strerror(why));
		return NULL;
	}
	s = g_realloc(s, n + 1);
	s[n] = 0;
	*len = n;
	return s;
}

/* ---- Names and links ---- */

static gboolean id_ok_n(const char *s, gsize n)
{
	if (!n || n > 64)
		return FALSE;
	for (gsize i = 0; i < n; i++)
		if (!g_ascii_islower(s[i]) && !g_ascii_isdigit(s[i]) && s[i] != '-')
			return FALSE;
	return TRUE;
}

gboolean id_ok(const char *id) { return id && id_ok_n(id, strlen(id)); }

/* (a heading's name may have any language's letters in it) */
static gboolean heading_ok(const char *s)
{
	if (!*s || strlen(s) > 200)
		return FALSE;
	for (; *s; s = g_utf8_next_char(s)) {
		gunichar c = g_utf8_get_char(s);
		if (c != '-' && !g_unichar_isalnum(c) && !g_unichar_ismark(c))
			return FALSE;
	}
	return TRUE;
}

gboolean link_ok(const char *l)
{
	if (g_str_has_prefix(l, "https://")) {
		if (strlen(l) > 500 || !g_ascii_isalnum(l[8]))
			return FALSE;
		for (const char *p = l; *p; p++)
			if (!g_ascii_isgraph(*p) || strchr("\"'<>\\`{}|^", *p))
				return FALSE;
		return TRUE;
	}
	if (g_str_has_prefix(l, "settings:"))
		return l[9] != '-' && id_ok(l + 9);
	const char *hash = strchr(l, '#');
	gsize n = hash ? (gsize)(hash - l) : strlen(l);
	return (n ? id_ok_n(l, n) : hash != NULL) && (!hash || heading_ok(hash + 1));
}

/* "Wi-Fi & networks" is "wi-fi-networks". */
static char *heading_name(const char *s)
{
	GString *o = g_string_new(NULL);
	for (; *s && o->len < 190; s = g_utf8_next_char(s)) {
		gunichar c = g_unichar_tolower(g_utf8_get_char(s));
		if (g_unichar_isalnum(c) || g_unichar_ismark(c))
			g_string_append_unichar(o, c);
		else if (o->len && o->str[o->len - 1] != '-')
			g_string_append_c(o, '-');
	}
	if (o->len && o->str[o->len - 1] == '-')
		g_string_truncate(o, o->len - 1);
	return g_string_free(o, FALSE);
}

/* ---- Words ---- */

static void span_free(gpointer p)
{
	Span *s = p;
	g_free(s->text);
	g_free(s->link);
	g_free(s);
}

static void spans_free(gpointer p) { g_ptr_array_unref(p); }

static void span_add(GPtrArray *to, const char *s, gsize n, int style, const char *link)
{
	if (!n)
		return;
	Span *sp = g_new0(Span, 1);
	sp->text = g_strndup(s, n);
	sp->style = style;
	sp->link = g_strdup(link);
	g_ptr_array_add(to, sp);
}

static void flush(GPtrArray *to, GString *run, int style, const char *link)
{
	span_add(to, run->str, run->len, style, link);
	g_string_truncate(run, 0);
}

/* The other end of a pair begun before S ("**", "`"...), or NULL: then it's only a sign. */
static const char *other_end(const char *s, const char *end, const char *mark)
{
	gsize m = strlen(mark);
	end = MIN(end, s + 800);        /* (not to the end of a long line again for each sign in it) */
	for (; s + m <= end; s++) {
		if (*s == '\\' && *mark != '`' && s + 1 < end) {
			s++;
			continue;
		}
		if (!strncmp(s, mark, m) && !(m == 1 && *mark == '*' && s + 1 < end && s[1] == '*' && s++))
			return s;
	}
	return NULL;
}

static void words(GPtrArray *to, const char *s, const char *end, int style, const char *link)
{
	GString *run = g_string_new(NULL);
	const char *from = s;
	while (s < end) {
		const char *z;
		if (*s == '\\' && s + 1 < end && g_ascii_ispunct(s[1])) {
			g_string_append_c(run, s[1]);
			s += 2;
		} else if (*s == '`' && (z = other_end(s + 1, end, "`")) && z > s + 1) {
			flush(to, run, style, link);
			span_add(to, s + 1, (gsize)(z - s - 1), style | CODE, link);
			s = z + 1;
		} else if (*s == '{' && (z = memchr(s, '}', (gsize)MIN(end - s, 80))) && z > s + 1 && z - s < 80 && !memchr(s + 1, '{', (gsize)(z - s - 1))) {
			flush(to, run, style, link);
			span_add(to, s + 1, (gsize)(z - s - 1), style | KEYS, link);
			s = z + 1;
		} else if (s + 1 < end && s[0] == '*' && s[1] == '*' && ((style & BOLD) || other_end(s + 2, end, "**"))) {
			flush(to, run, style, link);
			style ^= BOLD;
			s += 2;
		} else if (*s == '*' && !(s + 1 < end && s[1] == '*') &&
			   ((style & ITALIC) || (s + 1 < end && s[1] != ' ' && other_end(s + 1, end, "*")))) {
			flush(to, run, style, link);
			style ^= ITALIC;
			s++;
		} else if (*s == '[' && !link && (z = other_end(s + 1, end, "]")) && z > s + 1 && z + 1 < end && z[1] == '(') {
			const char *close = memchr(z, ')', (gsize)MIN(end - z, 600));
			g_autofree char *target = close ? g_strndup(z + 2, (gsize)(close - z - 2)) : NULL;
			if (!close) {
				g_string_append_c(run, *s++);
				continue;
			}
			flush(to, run, style, link);
			words(to, s + 1, z, style, link_ok(target) ? target : NULL);
			s = close + 1;
		} else if (*s == '\'' && s > from && (g_ascii_isalnum(s[-1]) || (s[-1] & 0x80))) {
			g_string_append(run, "\xe2\x80\x99");       /* (typed ', set as an apostrophe) */
			s++;
		} else
			g_string_append_c(run, *s++);
	}
	flush(to, run, style, link);
	g_string_free(run, TRUE);
}

static GPtrArray *cell(const char *s, gsize n)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(span_free);
	while (n && g_ascii_isspace(*s)) {
		s++;
		n--;
	}
	while (n && g_ascii_isspace(s[n - 1]))
		n--;
	if (n > MOST_WORDS) {
		n = MOST_WORDS;
		while (n && ((guchar)s[n] & 0xC0) == 0x80)      /* (not in the middle of a character) */
			n--;
	}
	words(a, s, s + n, 0, NULL);
	return a;
}

char *block_plain(const Block *b)
{
	GString *o = g_string_new(NULL);
	for (guint i = 0; i < b->cells->len; i++) {
		GPtrArray *c = b->cells->pdata[i];
		if (i)
			g_string_append(o, " \xe2\x80\x93 ");
		for (guint j = 0; j < c->len; j++)
			g_string_append(o, ((Span *)c->pdata[j])->text);
	}
	return g_string_free(o, FALSE);
}

/* ---- Pages ---- */

static void block_free(gpointer p)
{
	Block *b = p;
	g_ptr_array_unref(b->cells);
	g_free(b->name);
	g_free(b);
}

static Block *block_new(BlockKind kind, int level)
{
	Block *b = g_new0(Block, 1);
	b->kind = kind;
	b->level = level;
	b->cells = g_ptr_array_new_with_free_func(spans_free);
	return b;
}

void page_free(Page *p)
{
	if (!p)
		return;
	g_free(p->title);
	g_ptr_array_unref(p->blocks);
	g_free(p);
}

typedef struct {
	Page *page;
	Block *open;            /* a paragraph, item or note being gathered */
	GString *text;
	int tables, rows;       /* (rows: of the table being read; 0: none) */
} Reader;

static void finish(Reader *r)
{
	if (r->open) {
		g_ptr_array_add(r->open->cells, cell(r->text->str, r->text->len));
		g_ptr_array_add(r->page->blocks, r->open);
	}
	r->open = NULL;
	g_string_truncate(r->text, 0);
}

static void begin(Reader *r, Block *b, const char *s)
{
	finish(r);
	r->open = b;
	g_string_assign(r->text, s);
}

/* |---|:--| */
static gboolean is_rule(const char *s)
{
	return strspn(s, "|-: \t") == strlen(s) && strchr(s, '-');
}

static void row(Reader *r, const char *s)
{
	finish(r);
	if (r->rows == 1 && is_rule(s)) {
		r->rows++;
		return;
	}
	Block *b = block_new(B_ROW, 0);
	b->first = !r->rows++;
	b->number = b->first ? r->tables++ : r->tables - 1;
	const char *from = ++s;
	for (; b->cells->len < MOST_CELLS; s++) {
		if (*s == '\\' && s[1]) {
			s++;
			continue;
		}
		if (*s && *s != '|')
			continue;
		if (*s || strspn(from, " \t") != strlen(from))
			g_ptr_array_add(b->cells, cell(from, (gsize)(s - from)));
		if (!*s)
			break;
		from = s + 1;
	}
	if (!b->cells->len)
		g_ptr_array_add(b->cells, cell("", 0));
	g_ptr_array_add(r->page->blocks, b);
}

static void heading(Reader *r, const char *s, int level)
{
	finish(r);
	Block *b = block_new(B_HEAD, level);
	g_autofree char *t = g_strstrip(g_strdup(s));
	char *at = strstr(t, " {#");
	gsize n = strlen(t);
	if (at && t[n - 1] == '}') {
		t[n - 1] = 0;
		if (id_ok(at + 3)) {
			b->name = g_strdup(at + 3);
			*at = 0;
		} else
			t[n - 1] = '}';
	}
	g_ptr_array_add(b->cells, cell(t, strlen(t)));
	g_autofree char *plain = block_plain(b);
	if (!b->name)
		b->name = heading_name(plain);
	g_ptr_array_add(r->page->blocks, b);
	if (level == 1 && !r->page->title)
		r->page->title = g_steal_pointer(&plain);
}

static gboolean picture(Reader *r, const char *s)
{
	const char *close = strstr(s, "]("), *end = s + strlen(s);
	if (!close || end[-1] != ')')
		return FALSE;
	g_autofree char *file = g_strndup(close + 2, (gsize)(end - close - 3));
	if (!g_str_has_suffix(file, ".png") || !id_ok_n(file, strlen(file) - 4))
		return FALSE;
	finish(r);
	Block *b = block_new(B_PICTURE, 0);
	b->name = g_steal_pointer(&file);
	g_ptr_array_add(b->cells, cell(s + 2, (gsize)(close - s - 2)));
	g_ptr_array_add(r->page->blocks, b);
	return TRUE;
}

static void line(Reader *r, char *s)
{
	g_strchomp(s);
	int in = (int)strspn(s, " ");
	char *t = s + in;
	if (*t != '|')
		r->rows = 0;
	if (!*t) {
		finish(r);
		return;
	}
	if (g_str_has_prefix(t, "<!--")) {      /* (a note to the page's writers: a translation's "from", as in page.h) */
		finish(r);
		return;
	}
	int digits = (int)strspn(t, "0123456789");
	if (*t == '|')
		row(r, t);
	else if (*t == '#' && strspn(t, "#") <= 3 && t[strspn(t, "#")] == ' ')
		heading(r, t + strspn(t, "#"), (int)strspn(t, "#"));
	else if ((*t == '-' || *t == '*') && t[1] == ' ')
		begin(r, block_new(B_ITEM, MIN(in / 2, 2)), t + 2);
	else if (digits && digits < 4 && t[digits] == '.' && t[digits + 1] == ' ') {
		Block *b = block_new(B_NUMBER, MIN(in / 2, 2));
		b->number = atoi(t);
		begin(r, b, t + digits + 2);
	} else if (*t == '>') {
		const char *w = t + 1 + strspn(t + 1, " ");
		if (r->open && r->open->kind == B_NOTE)
			g_string_append_printf(r->text, " %s", w);
		else
			begin(r, block_new(B_NOTE, 0), w);
	} else if (g_str_has_prefix(t, "![") && picture(r, t))
		;
	else if (r->open && r->text->len < MOST_WORDS)
		g_string_append_printf(r->text, " %s", t);
	else
		begin(r, block_new(B_WORDS, 0), t);
}

/* Signs that aren't seen, and those that turn the words around (a link could read as another). */
static gboolean unwanted(gunichar c)
{
	return (c < 0x20 && c != '\n' && c != '\t') || (c >= 0x7F && c < 0xA0) || c == 0x061C || c == 0x200E || c == 0x200F ||
	       (c >= 0x202A && c <= 0x202E) || (c >= 0x2066 && c <= 0x2069) || c == 0xFEFF || c == 0xFFFC || c == 0x2028 || c == 0x2029;
}

/* TEXT (UTF-8) without them; LINES keeps the ends of lines, else they're spaces. */
static GString *cleaned(const char *text, gsize n, gboolean lines)
{
	GString *clean = g_string_sized_new(n + 1);
	for (const char *p = text; p < text + n; p = g_utf8_next_char(p)) {
		gunichar c = g_utf8_get_char(p);
		if (c == '\t' || (c == '\n' && !lines))
			g_string_append_c(clean, ' ');
		else if (!unwanted(c))
			g_string_append_unichar(clean, c);
	}
	return clean;
}

/* A topic's KEY in the reader's language, cleaned as a page is; NULL without one */
static char *topic_text(GKeyFile *k, const char *id, const char *key)
{
	g_autofree char *v = g_key_file_get_locale_string(k, id, key, NULL, NULL);
	return v ? g_string_free(cleaned(v, strlen(v), FALSE), FALSE) : NULL;
}

Page *page_parse(const char *text, gsize n, GError **error)
{
	if (n > MOST_BYTES || !g_utf8_validate(text, (gssize)n, NULL)) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "not a page: too long, or not UTF-8");   /* no-tr */
		return NULL;
	}
	GString *clean = cleaned(text, n, TRUE);
	Reader r = {g_new0(Page, 1), NULL, g_string_new(NULL), 0, 0};
	r.page->blocks = g_ptr_array_new_with_free_func(block_free);
	for (char *s = clean->str; s && r.page->blocks->len < MOST_BLOCKS;) {
		char *nl = strchr(s, '\n');
		if (nl)
			*nl = 0;
		line(&r, s);
		s = nl ? nl + 1 : NULL;
	}
	finish(&r);
	g_string_free(r.text, TRUE);
	g_string_free(clean, TRUE);
	if (!r.page->title)
		r.page->title = g_strdup("");
	return r.page;
}

int page_heading(const Page *p, const char *name)
{
	for (guint i = 0; i < p->blocks->len; i++) {
		const Block *b = p->blocks->pdata[i];
		if (b->kind == B_HEAD && !strcmp(b->name, name))
			return (int)i;
	}
	return -1;
}

/* ---- The book: "topics" lists the pages, in the order they're shown ---- */

static void topic_free(gpointer p)
{
	Topic *t = p;
	g_free(t->id);
	g_free(t->title);
	g_free(t->section);
	g_free(t->words);
	g_strfreev(t->apps);
	page_free(t->page);
	if (t->plain)
		g_ptr_array_unref(t->plain);
	if (t->folded)
		g_ptr_array_unref(t->folded);
	g_free(t->f_title);
	g_free(t->f_words);
	g_free(t);
}

void book_free(Book *b)
{
	if (!b)
		return;
	g_free(b->dir);
	g_ptr_array_unref(b->topics);
	g_free(b);
}

Book *book_open(const char *dir, GError **error)
{
	g_autofree char *file = g_build_filename(dir, "topics", NULL);
	gsize n;
	g_autofree char *s = file_read(file, MOST_BYTES, &n, error);
	g_autoptr(GKeyFile) k = g_key_file_new();
	if (!s || !g_key_file_load_from_data(k, s, n, G_KEY_FILE_KEEP_TRANSLATIONS, error))
		return NULL;
	Book *b = g_new0(Book, 1);
	b->dir = g_strdup(dir);
	b->topics = g_ptr_array_new_with_free_func(topic_free);
	g_auto(GStrv) ids = g_key_file_get_groups(k, NULL);
	for (char **id = ids; *id && b->topics->len < MOST_TOPICS; id++) {
		g_autofree char *title = topic_text(k, *id, "Title");
		if (!id_ok(*id) || !title || !*title)
			continue;
		Topic *t = g_new0(Topic, 1);
		t->id = g_strdup(*id);
		t->title = g_steal_pointer(&title);
		t->section = topic_text(k, *id, "Section");
		t->words = topic_text(k, *id, "Words");
		t->apps = g_key_file_get_string_list(k, *id, "Apps", NULL, NULL);
		g_ptr_array_add(b->topics, t);
	}
	if (b->topics->len)
		return b;
	book_free(b);
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "no topics");   /* no-tr */
	return NULL;
}

int book_find(const Book *b, const char *id)
{
	for (guint i = 0; id && i < b->topics->len; i++)
		if (!strcmp(((Topic *)b->topics->pdata[i])->id, id))
			return (int)i;
	return -1;
}

char *book_for_app(const Book *b, const char *app)
{
	gsize n = strlen(app);
	for (guint i = 0; n && i < b->topics->len; i++) {
		Topic *t = b->topics->pdata[i];
		for (char **a = t->apps; a && *a; a++)
			if (!strncmp(*a, app, n) && (!(*a)[n] || (*a)[n] == '#'))
				return g_strconcat(t->id, *a + n, NULL);
	}
	return NULL;
}

/* A page or picture in the person's language, as the C library names it (de_NZ, de), else in English. */
char *book_file(const Book *b, const char *name)
{
	const char *const *langs = g_get_language_names();
	for (int i = 0; langs[i]; i++) {
		if (!g_ascii_isalpha(langs[i][0]) || strpbrk(langs[i], "/.") || !strcmp(langs[i], "C"))
			continue;
		g_autofree char *p = g_build_filename(b->dir, langs[i], name, NULL);
		if (g_file_test(p, G_FILE_TEST_IS_REGULAR))
			return g_steal_pointer(&p);
		if (g_str_has_prefix(langs[i], "en"))      /* (English comes first: not German after it) */
			break;
	}
	return g_build_filename(b->dir, name, NULL);
}

Page *book_page(Book *b, int i, GError **error)
{
	if (i < 0 || i >= (int)b->topics->len)
		return NULL;
	Topic *t = b->topics->pdata[i];
	if (t->page)
		return t->page;
	g_autofree char *name = g_strconcat(t->id, ".md", NULL), *file = book_file(b, name);
	gsize n;
	g_autofree char *s = file_read(file, MOST_BYTES, &n, error);
	return t->page = s ? page_parse(s, n, error) : NULL;
}

/* ---- Finding ---- */

gunichar fold_char(gunichar c)
{
	gunichar a, z;
	if (c < 0x80)
		return (gunichar)g_ascii_tolower((char)c);
	if (c == 0x2019 || c == 0x2018)
		return '\'';
	if (c == 0x2013 || c == 0x2011 || c == 0x2010)
		return '-';
	if (c == 0xA0 || c == 0x202F || c == 0x2009 || c == 0x200A)
		return ' ';
	while (g_unichar_decompose(c, &a, &z) && z)
		c = a;
	return g_unichar_tolower(c);
}

char *fold(const char *s)
{
	GString *o = g_string_new(NULL);
	for (; *s; s = g_utf8_next_char(s))
		g_string_append_unichar(o, fold_char(g_utf8_get_char(s)));
	return g_string_free(o, FALSE);
}

char **fold_words(const char *s)
{
	g_autofree char *f = g_utf8_validate(s, -1, NULL) ? fold(s) : g_strdup("");
	g_auto(GStrv) all = g_strsplit_set(f, " \t\n,;\"", 60);
	GPtrArray *a = g_ptr_array_new();
	for (char **w = all; *w && a->len < 8; w++)
		if (**w)
			g_ptr_array_add(a, g_strdup(*w));
	g_ptr_array_add(a, NULL);
	return (char **)g_ptr_array_free(a, FALSE);
}

/* Where WORD is in S: 2 a word begins with it, 1 it's inside one (three letters or more), 0 it isn't. */
static int where(const char *s, const char *word, const char **at)
{
	const char *in = NULL;
	for (const char *p = s; p && (p = strstr(p, word)); p = g_utf8_next_char(p)) {
		if (p == s || !g_unichar_isalnum(g_utf8_get_char(g_utf8_prev_char(p)))) {
			if (at)
				*at = p;
			return 2;
		}
		if (!in)
			in = p;
	}
	if (!in || g_utf8_strlen(word, -1) < 3)
		return 0;
	if (at)
		*at = in;
	return 1;
}

/* The words round what was found, whole words, with dots where it was cut. */
static char *extract(const char *plain, const char *folded, const char *at)
{
	const long before = 24, most = 110;
	long pos = g_utf8_pointer_to_offset(folded, at), len = g_utf8_strlen(plain, -1);
	const char *a = plain, *z = plain + strlen(plain);
	if (pos > before) {
		a = g_utf8_offset_to_pointer(plain, pos - before);
		const char *stop = g_utf8_offset_to_pointer(plain, pos), *sp = memchr(a, ' ', (gsize)(stop - a));
		a = sp ? sp + 1 : a;
	}
	if (len - g_utf8_pointer_to_offset(plain, a) > most) {
		z = g_utf8_offset_to_pointer(a, most);
		while (z > a && *z != ' ')
			z = g_utf8_prev_char(z);
		if (z == a)
			z = g_utf8_offset_to_pointer(a, most);
	}
	return g_strdup_printf("%s%.*s%s", a > plain ? "\xe2\x80\xa6" : "", (int)(z - a), a, *z ? "\xe2\x80\xa6" : "");
}

static int by_score(gconstpointer a, gconstpointer b)
{
	const Found *x = *(Found *const *)a, *y = *(Found *const *)b;
	return x->score != y->score ? y->score - x->score : x->topic - y->topic;
}

static void found_free(gpointer p)
{
	Found *f = p;
	g_free(f->heading);
	g_free(f->words);
	g_free(f);
}

static void ready(Book *b, int i)
{
	Topic *t = b->topics->pdata[i];
	if (t->plain)
		return;
	Page *p = book_page(b, i, NULL);
	t->plain = g_ptr_array_new_with_free_func(g_free);
	t->folded = g_ptr_array_new_with_free_func(g_free);
	t->f_title = fold(t->title);
	t->f_words = fold(t->words ? t->words : "");
	for (guint j = 0; p && j < p->blocks->len; j++) {
		char *s = block_plain(p->blocks->pdata[j]);
		g_ptr_array_add(t->plain, s);
		g_ptr_array_add(t->folded, fold(s));
	}
}

GPtrArray *book_search(Book *b, const char *text)
{
	GPtrArray *all = g_ptr_array_new_with_free_func(found_free);
	g_auto(GStrv) w = fold_words(text);
	int n = (int)g_strv_length(w);
	for (guint i = 0; n && i < b->topics->len; i++) {
		ready(b, (int)i);
		Topic *t = b->topics->pdata[i];
		int score = 0, best = -1, best_score = 0;
		gboolean have[8] = {0};
		for (int k = 0; k < n; k++) {
			int s = where(t->f_title, w[k], NULL) * 40 + where(t->f_words, w[k], NULL) * 15;
			have[k] = s > 0;
			score += s;
		}
		for (guint j = 0; j < t->folded->len; j++) {
			const Block *bl = t->page->blocks->pdata[j];
			int s = 0, of = 0;
			for (int k = 0; k < n; k++) {
				int at = where(t->folded->pdata[j], w[k], NULL);
				have[k] |= at > 0;
				of += at > 0;
				s += at * (bl->kind == B_HEAD ? 6 : 2);
			}
			s += of > 1 ? of * 10 : 0;         /* (the words together: what's looked for) */
			if (s > best_score && !(bl->kind == B_HEAD && bl->level == 1)) {
				best_score = s;
				best = (int)j;
			}
		}
		for (int k = 0; k < n; k++)
			if (!have[k])
				score = -1000;
		if (score + best_score <= 0)
			continue;
		Found *f = g_new0(Found, 1);
		f->topic = (int)i;
		f->score = score + best_score;
		f->block = best;
		for (int j = best; j >= 0 && !f->heading; j--) {
			const Block *bl = t->page->blocks->pdata[j];
			if (bl->kind == B_HEAD && bl->level > 1)
				f->heading = g_strdup(t->plain->pdata[j]);
		}
		/* (under a heading: the words after it; none found in the page: its first words) */
		int show = best;
		while (show >= 0 && show + 1 < (int)t->plain->len && ((Block *)t->page->blocks->pdata[show])->kind == B_HEAD)
			show++;
		if (show < 0)
			show = t->plain->len > 1 ? 1 : -1;
		if (show >= 0) {
			const char *fo = t->folded->pdata[show], *at = fo;
			for (int k = 0; k < n; k++)
				if (where(fo, w[k], &at))
					break;
			f->words = extract(t->plain->pdata[show], fo, at);
		}
		g_ptr_array_add(all, f);
	}
	g_ptr_array_sort(all, by_score);
	return all;
}
