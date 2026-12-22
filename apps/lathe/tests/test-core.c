/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The text buffer, undo, finding and highlighting, tried hard without a screen:
 * random edits against a plain string, and states kept up incrementally against
 * states worked out afresh. */
#include "../syntax.h"
#include "../place.h"
#include "../json.h"
#include "../file.h"
#include "../gitkeys.h"
#include <sys/stat.h>
#include <unistd.h>
#include <glib/gstdio.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static gsize offset(const char *s, Pos p)
{
	const char *q = s;
	for (int i = 0; i < p.line; i++)
		q = strchr(q, '\n') + 1;
	return (gsize)(q - s) + (gsize)p.col;
}

static void check_states(Buf *b)
{
	buf_states(b, b->n - 1, G_MAXINT);
	guint16 st = 0;
	for (int i = 0; i < b->n; i++) {
		if (buf_line(b, i)->state != st) {
			fails++;
			printf("FAILED: line %d state %x, afresh %x (%s)\n", i, buf_line(b, i)->state, st, b->lang->id);
			return;
		}
		st = lang_line(b->lang, st, buf_line(b, i)->s, buf_line(b, i)->len, NULL);
	}
	checks++;
}

static void random_edits(const char *lang, int seed)
{
	static const char *const bits[] = {"x", "\n", "/*", "*/", "\"", "\"\"\"", "'", "`", "a b", "\n\n", "{\n\t}", "#define X \\\n", "<!--", "-->",
		"<script>", "</script>", "<<EOF\n", "EOF\n", "```\n", "\xc3\xa9", "", "", "int f(void)", "\\"};
	srand((unsigned)seed);
	Buf *b = buf_new();
	buf_set_lang(b, lang_by_id(lang));
	GString *m = g_string_new("");
	for (int k = 0; k < 1500; k++) {
		Pos a = buf_clamp(b, (Pos){rand() % b->n, rand() % 12}), z = a;
		if (rand() % 3 == 0)
			z = buf_clamp(b, (Pos){a.line + rand() % 3, rand() % 12});
		if (pos_cmp(a, z) > 0) { Pos t = a; a = z; z = t; }
		const char *t = bits[rand() % (int)G_N_ELEMENTS(bits)];
		gsize i = offset(m->str, a), j = offset(m->str, z);
		buf_replace(b, a, z, t, -1);
		g_string_erase(m, (gssize)i, (gssize)(j - i));
		g_string_insert(m, (gssize)i, t);
		if (k % 3 == 0) {
			buf_states(b, rand() % b->n, 1 + rand() % 40);
		}
		if (k % 50 == 0) {
			gsize n;
			g_autofree char *s = buf_text(b, &n);
			CHECK(n == m->len && !memcmp(s, m->str, n));
			check_states(b);
		}
	}
	/* all the way back, and all the way forward */
	Pos p;
	while (buf_undo(b, &p)) {}
	CHECK(b->n == 1 && buf_line(b, 0)->len == 0);
	CHECK(!buf_modified(b));
	check_states(b);
	while (buf_redo(b, &p)) {}
	gsize n;
	g_autofree char *s = buf_text(b, &n);
	CHECK(n == m->len && !memcmp(s, m->str, n));
	check_states(b);
	g_string_free(m, TRUE);
	buf_free(b);
}

/* The classes of a line, a letter each: "kkk.tttt" */
static char *classes(const char *lang, const char *text)
{
	static const char code[] = ".ktbsenc#fvTAhiS`l+-@";
	Buf *b = buf_new();
	buf_set_text(b, g_strdup(text), strlen(text));
	buf_set_lang(b, lang_by_id(lang));
	buf_states(b, b->n - 1, G_MAXINT);
	Line *l = buf_line(b, b->n - 1);
	guint8 *out = g_malloc((gsize)l->len + 1);
	lang_line(b->lang, l->state, l->s, l->len, out);
	char *r = g_malloc((gsize)l->len + 1);
	for (int i = 0; i < l->len; i++)
		r[i] = code[out[i]];
	r[l->len] = 0;
	g_free(out);
	buf_free(b);
	return r;
}

static void colour(const char *lang, const char *text, const char *want)
{
	g_autofree char *got = classes(lang, text);
	checks++;
	if (strcmp(got, want)) {
		fails++;
		printf("FAILED %s:\n  %s\n  %s\n  %s (wanted)\n", lang, strrchr(text, '\n') ? strrchr(text, '\n') + 1 : text, got, want);
	}
}

static void test_places(void)
{
	g_autofree char *dir = g_dir_make_tmp("lathe-XXXXXX", NULL), *sub = g_build_filename(dir, "src", NULL), *f = g_build_filename(sub, "a.c", NULL);
	g_mkdir(sub, 0700);
	g_file_set_contents(f, "x\n", 2, NULL);
	static const struct { const char *line; int l, c, sev; const char *text; } t[] = {
		{"src/a.c:12:5: error: no such thing", 12, 5, 1, "no such thing"}, {"src/a.c:3: warning: old [-W]", 3, 0, 2, "old [-W]"},
		{"./src/a.c:3:9: undefined: x", 3, 9, 0, "undefined: x"}, {"src/a.c:1:2: fatal error: x.h: No such file", 1, 2, 1, "x.h: No such file"},
		{"  File \"src/a.c\", line 7, in <module>", 7, 0, 0, ", in <module>"}, {"  --> src/a.c:4:9", 4, 9, 0, ""},
		{"src/a.c: line 6: foo: command not found", 6, 0, 0, "foo: command not found"}, {"src/a.c(5,2): error TS1005: ';' expected.", 5, 2, 1, "';' expected."},
		{"src/none.c:1:1: error: x", 0, 0, 0, NULL}, {"12:30:15 all is well", 0, 0, 0, NULL}, {"", 0, 0, 0, NULL},
	};
	for (guint i = 0; i < G_N_ELEMENTS(t); i++) {
		char *path = NULL, *text = NULL;
		int l = 0, c = 0, sev = 0;
		gboolean ok = place_find(t[i].line, dir, NULL, &path, &l, &c, &sev, &text);
		if (ok != !!t[i].l || (ok && (l != t[i].l || c != t[i].c || sev != t[i].sev || strcmp(path, f) || strcmp(text, t[i].text))))
			printf("place: %s -> %d %d:%d %d %s\n", t[i].line, ok, l, c, sev, text);
		CHECK(ok == !!t[i].l && (!ok || (l == t[i].l && c == t[i].c && sev == t[i].sev && !strcmp(path, f) && !strcmp(text, t[i].text))));
		g_free(path);
		g_free(text);
	}
	gboolean leaves;
	g_autofree char *d = place_dir("make[1]: Entering directory '/x/y'", &leaves);
	CHECK(d && !strcmp(d, "/x/y") && !leaves);
	CHECK(!place_dir("nothing: here", &leaves));
	g_unlink(f);
	g_rmdir(sub);
	g_rmdir(dir);
}

static void test_json(void)
{
	const char *s = "{\"a\":[1,-2.5e1,true,null,{}],\"b\":\"x\\n\\u00e9\\ud83d\\ude00\\\"\",\"c\":{\"d\":7}}";
	Json *j = json_parse(s, strlen(s));
	CHECK(j && json_len(json_get(j, "a")) == 5 && json_int(json_at(json_get(j, "a"), 1), NULL, 0) == -25);
	CHECK(j && !strcmp(json_str(j, "b"), "x\né😀\"") && json_int(json_get(j, "c"), "d", 0) == 7 && !json_str(j, "zz"));
	json_free(j);
	/* anything cut short, or changed, is refused or read, never worse */
	for (gsize n = 0; n < strlen(s); n++) {
		g_autofree char *cut = g_memdup2(s, n ? n : 1);
		j = json_parse(cut, n);
		CHECK(!j);
		json_free(j);
	}
	for (int i = 0; i < 20000; i++) {
		gsize n = strlen(s);
		g_autofree char *x = g_memdup2(s, n);
		x[g_random_int_range(0, (int)n)] = (char)g_random_int_range(0, 256);
		json_free(json_parse(x, n));
	}
	g_autofree char *deep = g_strnfill(100000, '[');
	CHECK(!json_parse(deep, 100000));
	GString *q = g_string_new(NULL);
	json_quote(q, "a\"\\\n\001é", -1);
	CHECK(!strcmp(q->str, "\"a\\\"\\\\\\n\\u0001é\""));
	j = json_parse(q->str, q->len);
	CHECK(j && !strcmp(j->str, "a\"\\\n\001é"));
	json_free(j);
	g_string_free(q, TRUE);
}

/* What's in the file: read, and written again; TRUE if it's the same, to the byte */
static gboolean same_again(const char *f, const char *bytes, gsize n, Enc want, gboolean mixed)
{
	gsize len, m;
	Format fmt;
	g_autoptr(GByteArray) ends = NULL;
	g_autofree char *back = NULL;
	g_file_set_contents(f, bytes, (gssize)n, NULL);
	g_autofree char *t = file_load(f, ENC_AUTO, &len, &fmt, &ends, NULL);
	if (!t || fmt.enc != want || !!ends != mixed || memchr(t, '\r', len) || !file_save(f, t, len, &fmt, ends, NULL))
		return FALSE;
	return g_file_get_contents(f, &back, &m, NULL) && m == n && !memcmp(back, bytes, n);
}

static gboolean refused(const char *f, const char *with)
{
	gsize len;
	Format fmt;
	g_autoptr(GError) e = NULL;
	gint64 t0 = g_get_monotonic_time();
	g_autofree char *t = file_load(f, ENC_AUTO, &len, &fmt, NULL, &e);
	if (t || !e || !strstr(e->message, with) || g_get_monotonic_time() - t0 > 3 * G_USEC_PER_SEC) {
		printf("%s: %s\n", f, t ? "read" : e ? e->message : "?");
		return FALSE;
	}
	return TRUE;
}

static void test_files(void)
{
	g_autofree char *dir = g_dir_make_tmp("lathe-XXXXXX", NULL), *f = g_build_filename(dir, "f", NULL), *p = g_build_filename(dir, "pipe", NULL);
#define SAME(bytes, enc, mixed) CHECK(same_again(f, bytes, sizeof(bytes) - 1, enc, mixed))
	SAME("a\nb\n", ENC_UTF8, FALSE);
	SAME("a\r\nb\r\n", ENC_UTF8, FALSE);
	SAME("a\rb\r", ENC_UTF8, FALSE);
	SAME("a\r\nb\nc\r\nd\re", ENC_UTF8, TRUE);
	SAME("a\nb\nc\r\n", ENC_UTF8, TRUE);
	SAME("\r\n\n\r\r\n\n\n", ENC_UTF8, TRUE);
	SAME("\xef\xbb\xbf" "a\r\nb\n", ENC_UTF8, TRUE);
	SAME("caf\xe9\r\nb\nc", ENC_WIN_LATIN1, TRUE);
	SAME("\xef\xbb\xbf" "Kia ora\x93\n", ENC_WIN_LATIN1, FALSE);      /* (begins like UTF-8, and isn't: nothing of it is lost) */
	SAME("\xff\xfe" "a\0\r\0\n\0b\0\n\0\x3d\xd8\x00\xde", ENC_UTF16LE, TRUE);
	SAME("\xfe\xff" "\0a\0\r\0\n\0b\0\n", ENC_UTF16BE, TRUE);
	SAME("", ENC_UTF8, FALSE);
	/* UTF-16 that would open cut short, and lose the rest when saved */
	g_file_set_contents(f, "\xff\xfe" "a\0b\0c", 7, NULL);
	CHECK(refused(f, "isn't complete"));
	g_file_set_contents(f, "\xfe\xff" "\0a\0\0\0b", 8, NULL);
	CHECK(refused(f, "isn't a text file"));
	g_file_set_contents(f, "\xff\xfe" "a\0\x00\xd8", 6, NULL);     /* (half a pair at the end) */
	CHECK(refused(f, ""));
	g_file_set_contents(f, "a\0b", 3, NULL);
	CHECK(refused(f, "isn't a text file"));
	/* not ordinary files, and one too big: refused before any of it is read */
	CHECK(mkfifo(p, 0600) == 0 && refused(p, "ordinary file"));
	CHECK(refused("/dev/zero", "ordinary file") && refused(dir, ""));
	CHECK(truncate(f, (off_t)3 << 30) == 0 && refused(f, "3072 MB"));
	gsize len;
	Format fmt;
	g_autofree char *t = file_load("/proc/self/status", ENC_AUTO, &len, &fmt, NULL, NULL);  /* (it says it's empty) */
	CHECK(t && len > 100);
	g_unlink(f);
	g_unlink(p);
	g_rmdir(dir);
}

static char *ends_text(Buf *b)
{
	GString *s = g_string_new(NULL);
	g_autoptr(GByteArray) e = buf_ends(b);
	for (guint i = 0; e && i < e->len; i++)
		g_string_append_c(s, (char)('0' + e->data[i]));
	return g_string_free(s, FALSE);
}

#define ENDS(want) do { g_autofree char *e_ = ends_text(b); checks++; if (strcmp(e_, want)) { fails++; printf("FAILED line %d: ends %s, wanted %s\n", __LINE__, e_, want); } } while (0)

static void test_ends(void)
{
	Buf *b = buf_new();
	Pos p;
	buf_set_text(b, g_strdup("a\nb\nc\nd"), 7);
	ENDS("");
	buf_set_ends(b, (const guint8 *)"\0\2\3", 3);
	buf_replace(b, (Pos){1, 0}, (Pos){1, 1}, "x", 1);
	ENDS("023");
	buf_replace(b, (Pos){1, 1}, (Pos){1, 1}, "\n", 1);      /* Return: both as the line was */
	ENDS("0223");
	buf_replace(b, (Pos){1, 0}, (Pos){2, 0}, "", 0);        /* a line taken out */
	ENDS("023");
	buf_replace(b, (Pos){0, 0}, (Pos){3, 1}, "1\n2\n3\n4\n5", -1);   /* all of it replaced */
	ENDS("0233");
	buf_undo(b, &p);
	ENDS("023");
	buf_replace(b, (Pos){0, 1}, (Pos){2, 1}, "", 0);
	ENDS("3");
	while (buf_undo(b, &p)) {}
	ENDS("023");
	/* any edits at all: undone, every end is as it was; done again, as it had become */
	srand(7);
	for (int i = 0; i < 60; i++) {
		int n = 1 + rand() % 12;
		guint8 e[12];
		GString *t = g_string_new("");
		for (int k = 0; k < n; k++) {
			g_string_append(t, k % 3 ? "ab\n" : "\n");
			e[k] = (guint8)(rand() % 4);
		}
		buf_set_text(b, g_strdup(t->str), t->len);
		buf_set_ends(b, e, n);
		g_autofree char *was = ends_text(b);
		for (int k = 0; k < 40; k++) {
			static const char *const bits[] = {"x", "\n", "", "a\nb\n", "\n\n\n"};
			Pos a = {rand() % b->n, rand() % 3}, z = {a.line + rand() % 3, rand() % 3};
			buf_replace(b, a, z, bits[rand() % 5], -1);
		}
		g_autofree char *now = ends_text(b);
		while (buf_undo(b, &p)) {}
		ENDS(was);
		while (buf_redo(b, &p)) {}
		ENDS(now);
		g_string_free(t, TRUE);
	}
	buf_free(b);
}

static void test_git_keys(void)
{
	static const struct { const char *k, *v; gboolean fine; } t[] = {
		{"core.bare", "false", 1}, {"core.filemode", "true", 1}, {"core.ignorecase", "true", 1}, {"core.autocrlf", "input", 1}, {"user.email", "a@b", 1},
		{"remote.origin.url", "https://example.org/x.git", 1}, {"remote.origin.url", "git@example.org:a/b.git", 1}, {"remote.origin.url", "ssh://git@example.org/x", 1},
		{"remote.origin.fetch", "+refs/heads/*:refs/remotes/origin/*", 1}, {"branch.main.remote", "origin", 1}, {"branch.a.b.merge", "refs/heads/a.b", 1},
		{"branch.main.remote", ".", 1}, {"submodule.x.url", "https://example.org/x", 1}, {"submodule.x.active", "true", 1}, {"core.fsmonitor", "false", 1},
		{"core.worktree", "../../../sub", 1},
		/* the ones that run something, or lead elsewhere */
		{"gpg.ssh.defaultkeycommand", "x", 0}, {"gc.recentobjectshook", "x", 0}, {"hook.me.command", "x", 0}, {"hook.me.event", "pre-commit", 0},
		{"trailer.sign.command", "x", 0}, {"trailer.sign.cmd", "x", 0}, {"core.worktree", "/tmp", 0}, {"core.worktree", "../../..", 0}, {"core.fsmonitor", "true", 0},
		{"core.fsmonitor", "x", 0}, {"core.sshcommand", "x", 0}, {"core.hookspath", "x", 0}, {"core.gitproxy", "x", 0}, {"core.askpass", "x", 0},
		{"core.alternaterefscommand", "x", 0}, {"core.editor", "x", 0}, {"core.pager", "x", 0}, {"core.attributesfile", "x", 0}, {"diff.external", "x", 0},
		{"diff.x.command", "x", 0}, {"diff.x.textconv", "x", 0}, {"merge.x.driver", "x", 0}, {"filter.x.clean", "x", 0}, {"filter.x.process", "x", 0},
		{"gpg.program", "x", 0}, {"gpg.x509.program", "x", 0}, {"credential.helper", "x", 0}, {"credential.https://a.b.helper", "x", 0}, {"include.path", "x", 0},
		{"includeif.gitdir:/.path", "x", 0}, {"alias.status", "!x", 0}, {"sequence.editor", "x", 0}, {"remote.origin.uploadpack", "x", 0},
		{"remote.origin.receivepack", "x", 0}, {"remote.origin.vcs", "x", 0}, {"remote.origin.proxy", "x", 0}, {"url.ext::x.insteadof", "https://", 0},
		{"http.proxy", "x", 0}, {"http.sslverify", "false", 0}, {"protocol.ext.allow", "always", 0}, {"submodule.x.update", "!x", 0},
		{"branch.main.mergeoptions", "-s x", 0}, {"branch.main.remote", "ext::x", 0}, {"branch.main.remote", "../x", 0}, {"remote.pushdefault", "ext::x", 0},
		{"remote.ext::x.fetch", "a", 0}, {"remote.origin.url", "ext::sh -c x", 0}, {"remote.origin.url", "./inside.git", 0}, {"remote.origin.url", "/a/b", 0},
		{"remote.origin.url", "file:///a", 0}, {"remote.origin.url", "-ux:y", 0}, {"remote.origin.url", "ssh://-ox/y", 0}, {"remote.origin.url", "ssh://a@-ox/y", 0},
		{"remote.origin.url", "odd://x", 0}, {"remote.origin.url", "", 0}, {"extensions.partialclone", "origin", 0}, {"extensions.refstorage", "x://y", 0},
		{"lfs.customtransfer.x.path", "x", 0}, {"something.new", "x", 0}, {"core", "", 0}, {"", "", 0},
	};
	for (guint i = 0; i < G_N_ELEMENTS(t); i++) {
		gboolean got = git_key_harmless(t[i].k, t[i].v, "/p/sub", "/p/.git/modules/sub");
		if (got != t[i].fine)
			printf("git key: %s = %s: %d\n", t[i].k, t[i].v, got);
		CHECK(got == t[i].fine);
	}
}

int main(int argc, char **argv)
{
	static const char *const ids[] = {"c", "cpp", "python", "sh", "ebuild", "javascript", "typescript", "html", "xml", "css", "json", "markdown",
		"make", "rust", "go", "asm", "perl", "diff", "conf", "java"};
	for (guint i = 0; i < G_N_ELEMENTS(ids); i++)
		for (int k = 0; k < 6; k++)
			random_edits(ids[i], (int)(i * 100) + k);

	colour("c", "int x = 0x1F; // hi", "ttt.....nnnn..ccccc");
	colour("c", "/* a\nb */ return \"q\\n\";", "cccc.kkkkkk.ssees.");
	colour("c", "#include <stdio.h>", "########.sssssssss");
	colour("c", "\tprintf('a');", ".ffffff.sss..");
	colour("python", "def f(self): # x", "kkk.f.bbbb...ccc");
	colour("python", "x = '''a\nb''' + 1", "ssss...n");
	colour("sh", "if [ \"$A\" = b ]; then", "kk...svvs........kkkk");
	colour("sh", "cat <<EOF\nhi $X\nEOF\necho ok", "bbbb...");
	colour("sh", "cat <<EOF\nhi $X", "sssvv");
	colour("javascript", "const r = /a[/]b/g;", "kkkkk.....eeeeeeee.");
	colour("javascript", "a = b / c / d;", "..............");
	colour("javascript", "`a\nb` + 1", "ss...n");
	colour("json", "{\"a\": \"b\", \"c\": true}", ".vvv..sss..vvv..bbbb.");
	colour("html", "<a href=\"x\">&amp;</a>", "TT.AAAA.sssTeeeeeTTTT");
	colour("html", "<script>\nlet x", "kkk..");
	colour("css", "a { color: #fff; }", "T...AAAAA..nnnn...");
	colour("markdown", "# Hello", "hhhhhhh");
	colour("markdown", "a **b** `c`", "..SSSSS.```");
	colour("make", "CC ?= gcc $(X)", "vv........vvvv");
	colour("make", "all: x", "fff...");
	colour("rust", "fn f<'a>() { 'x' }", "kk...AA......sss..");
	colour("go", "x := `a`", ".....sss");
	colour("asm", "foo:\tlwz r3,8(r1) # x", "fff..kkk.vv.n.vv..ccc");
	colour("asm", "\t.globl main", ".######.....");
	colour("asm", "\tvperm v1, v2, v3, v4", ".kkkkk.vv..vv..vv..vv");
	colour("diff", "+new", "++++");

	/* finding */
	Buf *b = buf_new();
	const char *t = "Foo foo\nfood\nbar foo";
	buf_set_text(b, g_strdup(t), strlen(t));
	Pos a, z;
	Find *f = find_new("foo", FALSE, FALSE, TRUE);
	CHECK(buf_find(b, f, (Pos){0, 0}, FALSE, &a, &z) && a.line == 0 && a.col == 0);
	CHECK(buf_find(b, f, (Pos){0, 5}, FALSE, &a, &z) && a.line == 2 && a.col == 4);
	CHECK(buf_find(b, f, (Pos){0, 0}, TRUE, &a, &z) && a.line == 2);
	find_free(f);
	f = find_new("(o+)(d?)", TRUE, FALSE, FALSE);
	CHECK(buf_replace_all(b, f, "<\\2\\1>", (Pos){0, 0}, buf_end_pos(b)) == 4);
	g_autofree char *s = buf_text(b, NULL);
	CHECK(!strcmp(s, "F<oo> f<oo>\nf<doo>\nbar f<oo>"));
	buf_undo(b, &a);
	g_autofree char *s2 = buf_text(b, NULL);
	CHECK(!strcmp(s2, t));
	find_free(f);
	f = find_new("x*", TRUE, TRUE, FALSE);          /* matches nothing at all: must end */
	CHECK(buf_replace_all(b, f, "-", (Pos){0, 0}, buf_end_pos(b)) > 0);
	find_free(f);
	f = find_new("(", TRUE, TRUE, FALSE);
	CHECK(f->bad && !buf_find(b, f, (Pos){0, 0}, FALSE, &a, &z));
	find_free(f);
	buf_free(b);

	CHECK(lang_for("/x/Makefile", "", 0) == lang_by_id("make"));
	CHECK(lang_for("/x/run", "#!/usr/bin/env python3", 22) == lang_by_id("python"));
	CHECK(lang_for("/x/y.ebuild", "", 0) == lang_by_id("ebuild"));

	test_places();
	test_json();
	test_files();
	test_ends();
	test_git_keys();

	if (argc > 1) {         /* how long a big file takes */
		char *text;
		gsize len;
		g_file_get_contents(argv[1], &text, &len, NULL);
		b = buf_new();
		gint64 t0 = g_get_monotonic_time();
		buf_set_text(b, text, len);
		gint64 t1 = g_get_monotonic_time();
		buf_set_lang(b, lang_by_id("c"));
		buf_states(b, b->n - 1, G_MAXINT);
		gint64 t2 = g_get_monotonic_time();
		for (int i = 0; i < 1000; i++)
			buf_replace(b, (Pos){i * 40, 0}, (Pos){i * 40, 0}, "a\n", 2);
		gint64 t3 = g_get_monotonic_time();
		printf("%d lines: read %.1f ms, all states %.1f ms, 1000 new lines %.1f ms\n", b->n, (double)(t1 - t0) / 1e3,
		       (double)(t2 - t1) / 1e3, (double)(t3 - t2) / 1e3);
		buf_free(b);
	}
	printf("%d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
