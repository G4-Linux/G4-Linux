/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The languages Lathe colours, and their lexers (syntax.h). */
#include "syntax.h"

#include <string.h>
#include "g4tr.h"

enum { K_PLAIN, K_CODE, K_SHELL, K_MARKDOWN, K_MARKUP, K_CSS, K_MAKE, K_DIFF, K_CONF };

enum {
	F_PREPROC = 1 << 0,     /* # directives at the start of a line */
	F_CHAR = 1 << 1,        /* 'c' is a character */
	F_SQUOTE = 1 << 2,      /* 'words' is a string */
	F_BACKTICK = 1 << 3,    /* `...` runs over lines (JavaScript with ${}, Go without) */
	F_TRIPLE = 1 << 4,      /* """...""" */
	F_NEST = 1 << 5,        /* block comments nest */
	F_REGEX = 1 << 6,       /* /.../ is a regular expression where a value can be */
	F_AT = 1 << 7,          /* @decorator */
	F_ASM = 1 << 8,         /* instructions, registers, .directives, labels */
	F_LIFETIME = 1 << 9,    /* 'a is a lifetime, raw strings r#"..."# */
	F_KEYS = 1 << 10,       /* "name": a key (JSON) */
	F_HASH = 1 << 11,       /* # begins a comment too */
};

/* A line's state: what it starts inside, and a number that goes with it. */
enum { ST_NONE, ST_COMMENT, ST_TICK, ST_TRI2, ST_TRI1, ST_DQ, ST_SQ, ST_HEREDOC, ST_FENCE, ST_TAG, ST_SCRIPT, ST_STYLE, ST_RAW, ST_PRE, ST_PRECOMM };
#define ST(mode, aux) ((guint16)((mode) | ((aux) & 0xFFF) << 4))
#define ST_MODE(s) ((s) & 15)
#define ST_AUX(s) ((s) >> 4)

#define C_KEYWORDS "auto break case const continue default do else enum extern for goto if inline register restrict return " \
	"sizeof static struct switch typedef union volatile while _Alignas _Alignof _Atomic _Bool _Generic _Noreturn " \
	"_Static_assert _Thread_local alignas alignof bool constexpr nullptr static_assert thread_local typeof"
#define C_TYPES "void char short int long float double signed unsigned size_t ssize_t ptrdiff_t intptr_t uintptr_t off_t pid_t " \
	"time_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t FILE va_list wchar_t vector " \
	"gboolean gint guint gchar guchar gsize gssize gint64 guint64 guint8 guint16 guint32 gpointer gconstpointer gdouble gfloat"
#define JS_KEYWORDS "async await break case catch class const continue debugger default delete do else export extends finally for " \
	"from function get if import in instanceof let new of return set static super switch this throw try typeof var void while with yield"
#define SH_KEYWORDS "case do done elif else esac fi for function if in select then time until while return exit break continue " \
	"local export readonly declare typeset unset shift source eval exec trap set"
#define SH_BUILTINS "alias bg cd command dirs echo false fg getopts hash jobs kill let mapfile popd printf pushd pwd read shopt test " \
	"times true type ulimit umask wait"

static Lang langs[] = {
	{"c", "C", "*.c;*.h;*.inc", NULL, "//", "/*", "*/", C_KEYWORDS, C_TYPES, "NULL TRUE FALSE true false stdin stdout stderr errno", /* no-tr */
	 "c", K_CODE, F_PREPROC | F_CHAR, NULL},
	{"cpp", "C++", "*.cc;*.cpp;*.cxx;*.c++;*.hh;*.hpp;*.hxx;*.mm;*.ino", NULL, "//", "/*", "*/",
	 C_KEYWORDS " and catch class co_await co_return co_yield concept const_cast consteval constinit decltype delete dynamic_cast "
	 "explicit export final friend mutable namespace new noexcept not operator or override private protected public "
	 "reinterpret_cast requires static_cast template this throw try typeid typename using virtual",
	 C_TYPES " string wstring map set unordered_map unordered_set pair tuple unique_ptr shared_ptr char8_t char16_t char32_t",
	 "NULL true false std cout cin cerr endl", "cpp", K_CODE, F_PREPROC | F_CHAR, NULL}, /* no-tr */
	{"python", "Python", "*.py;*.pyw;*.pyi;SConstruct;SConscript;wscript", "python;python2;python3", "#", NULL, NULL,
	 "and as assert async await break class continue def del elif else except finally for from global if import in is lambda "
	 "match nonlocal not or pass raise return try while with yield",
	 "bool bytearray bytes complex dict float frozenset int list object set str tuple type",
	 "None True False self cls abs all any ascii bin callable chr dir divmod enumerate eval exec filter format getattr globals " /* no-tr */
	 "hasattr hash hex id input isinstance issubclass iter len locals map max min next oct open ord pow print property range "
	 "repr reversed round setattr slice sorted staticmethod classmethod sum super vars zip Exception ValueError TypeError "
	 "KeyError IndexError OSError RuntimeError", "python", K_CODE, F_SQUOTE | F_TRIPLE | F_AT, NULL},
	{"sh", "Shell", "*.sh;*.bash;*.zsh;*.ksh;.bashrc;.bash_profile;.profile;.zshrc;PKGBUILD;APKBUILD;*.initd;*.confd",
	 "sh;bash;dash;ksh;zsh;ash;openrc-run", "#", NULL, NULL, SH_KEYWORDS, NULL, SH_BUILTINS, "shellscript", K_SHELL, 0, NULL},
	{"ebuild", "Ebuild", "*.ebuild;*.eclass", NULL, "#", NULL, NULL,
	 SH_KEYWORDS " inherit die assert pkg_nofetch pkg_pretend pkg_setup src_unpack src_prepare src_configure src_compile src_test src_install "
	 "pkg_preinst pkg_postinst pkg_prerm pkg_postrm pkg_config",
	 "EAPI DESCRIPTION HOMEPAGE SRC_URI LICENSE SLOT KEYWORDS IUSE REQUIRED_USE RESTRICT PROPERTIES DEPEND RDEPEND BDEPEND PDEPEND "
	 "IDEPEND S P PN PV PR PF PVR WORKDIR FILESDIR DISTDIR ED D EROOT ROOT T A CATEGORY PATCHES DOCS",
	 SH_BUILTINS " econf emake einstalldocs eapply eapply_user default use usev usex use_enable use_with has has_version "
	 "best_version dobin dosbin dodoc doins doexe doman dosym dodir newbin newins newexe newdoc insinto exeinto into insopts "
	 "exeopts keepdir fperms fowners einfo elog ewarn eerror ebegin eend nonfatal unpack tc-getCC tc-export append-flags "
	 "append-cflags append-ldflags filter-flags systemd_dounit doicon domenu newicon make_desktop_entry", "shellscript", K_SHELL, 0, NULL},
	{"javascript", "JavaScript", "*.js;*.mjs;*.cjs;*.jsx", "node;qjs;nodejs", "//", "/*", "*/", JS_KEYWORDS, NULL,
	 "true false null undefined NaN Infinity console document window globalThis process require module exports Array Boolean Date "
	 "Error JSON Map Math Number Object Promise Proxy RegExp Set String Symbol WeakMap parseInt parseFloat", "javascript",
	 K_CODE, F_SQUOTE | F_BACKTICK | F_REGEX | F_AT, NULL},
	{"typescript", "TypeScript", "*.ts;*.tsx;*.mts;*.cts", "deno;tsx;ts-node", "//", "/*", "*/",
	 JS_KEYWORDS " abstract as declare enum implements infer interface is keyof namespace override private protected public readonly satisfies type",
	 "any bigint boolean never number object string symbol unknown Array Record Partial Readonly Pick Omit",
	 "true false null undefined NaN console document window globalThis process Array Date Error JSON Map Math Number Object Promise Set String Symbol",
	 "typescript", K_CODE, F_SQUOTE | F_BACKTICK | F_REGEX | F_AT, NULL},
	{"html", "HTML", "*.html;*.htm;*.xhtml;*.vue;*.svelte", NULL, NULL, "<!--", "-->", NULL, NULL, NULL, "html", K_MARKUP, 1, NULL},
	{"xml", "XML", "*.xml;*.svg;*.xsl;*.xsd;*.plist;*.ui;*.glade;*.rss;*.policy;*.lang", NULL, NULL, "<!--", "-->", NULL, NULL, NULL,
	 "xml", K_MARKUP, 0, NULL},
	{"css", "CSS", "*.css;*.scss;*.less", NULL, NULL, "/*", "*/", NULL, NULL, NULL, "css", K_CSS, 0, NULL},
	{"json", "JSON", "*.json;*.jsonc;*.webmanifest;*.geojson;.babelrc", NULL, "//", "/*", "*/", NULL, NULL, "true false null", "json",
	 K_CODE, F_KEYS, NULL},
	{"markdown", "Markdown", "*.md;*.markdown;*.mkd", NULL, NULL, "<!--", "-->", NULL, NULL, NULL, "markdown", K_MARKDOWN, 0, NULL},
	{"make", "Makefile", "Makefile;makefile;GNUmakefile;Makefile.*;*.mk;*.mak;Kbuild", "make", "#", NULL, NULL,
	 "ifeq ifneq ifdef ifndef else endif include -include sinclude define endef export unexport override vpath private undefine",
	 NULL, "subst patsubst strip findstring filter filter-out sort word words wordlist firstword lastword dir notdir suffix basename "
	 "addsuffix addprefix join wildcard realpath abspath error warning shell origin flavor foreach if or and call eval file value info",
	 "makefile", K_MAKE, 0, NULL},
	{"rust", "Rust", "*.rs", "rust-script", "//", "/*", "*/",
	 "as async await break const continue crate dyn else enum extern fn for if impl in let loop match mod move mut pub ref return "
	 "self Self static struct super trait type unsafe use where while macro_rules",
	 "bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 usize String Vec Option Result Box Rc Arc Cell RefCell HashMap HashSet",
	 "true false None Some Ok Err", "rust", K_CODE, F_NEST | F_LIFETIME | F_AT, NULL},
	{"go", "Go", "*.go", NULL, "//", "/*", "*/",
	 "break case chan const continue default defer else fallthrough for func go goto if import interface map package range return "
	 "select struct switch type var",
	 "any bool byte comparable complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 "
	 "uint32 uint64 uintptr",
	 "true false nil iota append cap clear close complex copy delete imag len make max min new panic print println real recover",
	 "go", K_CODE, F_CHAR | F_BACKTICK, NULL},
	{"asm", N_("Assembly"), "*.s;*.S;*.asm;*.sx", NULL, "#", "/*", "*/", NULL, NULL, NULL, "asm", K_CODE, F_PREPROC | F_CHAR | F_ASM, NULL},
	{"java", "Java", "*.java", NULL, "//", "/*", "*/",
	 "abstract assert break case catch class const continue default do else enum extends final finally for goto if implements import "
	 "instanceof interface native new package private protected public record return static strictfp super switch synchronized this "
	 "throw throws transient try var volatile while yield",
	 "boolean byte char double float int long short void String Object Integer List Map Set", "true false null System", "java",
	 K_CODE, F_CHAR | F_AT, NULL},
	{"perl", "Perl", "*.pl;*.pm;*.t", "perl", "#", NULL, NULL,
	 "and cmp continue do else elsif eq for foreach ge gt if last le lt my ne next no not or our package redo require return sub "
	 "unless until use while xor local", NULL,
	 "bless chomp chop close defined delete die each eval exists exit grep join keys length map open pop print printf push ref "
	 "scalar shift sort splice split sprintf substr undef unshift values wantarray warn", "perl", K_SHELL, 1, NULL},
	{"diff", "Patch", "*.patch;*.diff;*.rej", NULL, NULL, NULL, NULL, NULL, NULL, NULL, "diff", K_DIFF, 0, NULL},
	{"conf", N_("Settings"), "*.ini;*.conf;*.cfg;*.toml;*.yaml;*.yml;*.desktop;*.service;*.theme;.gitconfig;.gitignore;.gitattributes;"
	 ".editorconfig;*.env;*.cmake;CMakeLists.txt;meson.build", NULL, "#", NULL, NULL, NULL, NULL,
	 "true false yes no on off null", "ini", K_CONF, 0, NULL},
	{"text", N_("Plain Text"), "*.txt", NULL, NULL, NULL, NULL, NULL, NULL, NULL, "plaintext", K_PLAIN, 0, NULL},
};

const Lang *lang_nth(int i) { return i >= 0 && i < (int)G_N_ELEMENTS(langs) ? &langs[i] : NULL; }

const Lang *lang_by_id(const char *id)
{
	for (guint i = 0; id && i < G_N_ELEMENTS(langs); i++)
		if (!strcmp(langs[i].id, id))
			return &langs[i];
	return NULL;
}

static gboolean in_list(const char *list, const char *name, int len)
{
	for (const char *p = list; p && *p;) {
		const char *q = strchr(p, ';') ? strchr(p, ';') : p + strlen(p);
		if (q - p == len && !strncmp(p, name, (gsize)len))
			return TRUE;
		p = *q ? q + 1 : q;
	}
	return FALSE;
}

const Lang *lang_for(const char *path, const char *first, int len)
{
	if (path) {
		g_autofree char *name = g_path_get_basename(path);
		for (guint i = 0; i < G_N_ELEMENTS(langs); i++) {
			g_auto(GStrv) globs = g_strsplit(langs[i].globs, ";", -1);
			for (char **g = globs; *g; g++)
				if (g_pattern_match_simple(*g, name))
					return &langs[i];
		}
	}
	if (len > 2 && first[0] == '#' && first[1] == '!') {
		/* #!/usr/bin/env -S python3 -u: the last part of the first word that isn't env or an option */
		g_autofree char *l = g_strndup(first + 2, (gsize)MIN(len - 2, 200));
		g_auto(GStrv) w = g_strsplit_set(l, " \t", -1);
		for (char **p = w; *p; p++) {
			const char *base = strrchr(*p, '/') ? strrchr(*p, '/') + 1 : *p;
			if (!*base || *base == '-' || !strcmp(base, "env"))
				continue;
			int n = (int)strlen(base);
			while (n && (g_ascii_isdigit(base[n - 1]) || base[n - 1] == '.'))
				n--;
			for (guint i = 0; i < G_N_ELEMENTS(langs); i++)
				if (in_list(langs[i].interpreters, base, (int)strlen(base)) || in_list(langs[i].interpreters, base, n))
					return &langs[i];
			break;
		}
	}
	if (len > 5 && !strncmp(first, "<?xml", 5))
		return lang_by_id("xml");
	if (len > 8 && !g_ascii_strncasecmp(first, "<!doctype", 9))
		return lang_by_id("html");
	return lang_by_id("text");
}

/* ---- Words ---- */

static void add_words(GHashTable *h, const char *list, int class)
{
	g_auto(GStrv) w = g_strsplit(list ? list : "", " ", -1);
	for (char **p = w; *p; p++)
		if (**p)
			g_hash_table_insert(h, g_strdup(*p), GINT_TO_POINTER(class));
}

static int word_class(const Lang *l, const char *s, int len)
{
	if (!l->words) {
		Lang *m = (Lang *)l;
		m->words = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
		add_words(m->words, l->builtins, S_BUILTIN);
		add_words(m->words, l->types, S_TYPE);
		add_words(m->words, l->keywords, S_KEYWORD);
	}
	char w[32];
	if (len >= (int)sizeof w)
		return S_TEXT;
	memcpy(w, s, (gsize)len);
	w[len] = 0;
	return GPOINTER_TO_INT(g_hash_table_lookup(l->words, w));
}

static inline gboolean is_start(guchar c) { return g_ascii_isalpha(c) || c == '_' || c >= 0x80; }
static inline gboolean is_word(guchar c) { return g_ascii_isalnum(c) || c == '_' || c >= 0x80; }

static inline void paint(guint8 *out, int from, int to, int class)
{
	if (out && to > from)
		memset(out + from, class, (gsize)(to - from));
}

static gboolean at(const char *s, int len, int i, const char *what)
{
	int n = what ? (int)strlen(what) : 0;
	return n && i + n <= len && !memcmp(s + i, what, (gsize)n);
}

/* A string's end from i (past the quote): past the closing quote, or the line's end (*open). Escapes marked. */
static int string_end(const char *s, int len, int i, char q, guint8 *out, gboolean escapes, gboolean *open)
{
	int from = i;
	while (i < len) {
		if (escapes && s[i] == '\\') {
			paint(out, from, i, S_STRING);
			int e = MIN(len, i + 2);
			paint(out, i, e, S_ESCAPE);
			if (i + 1 >= len) {
				*open = TRUE;
				return len;
			}
			i = from = e;
		} else if (s[i] == q) {
			paint(out, from, i + 1, S_STRING);
			*open = FALSE;
			return i + 1;
		} else {
			i++;
		}
	}
	paint(out, from, len, S_STRING);
	*open = TRUE;
	return len;
}

static int number_end(const char *s, int len, int i)
{
	gboolean hex = i + 1 < len && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X');
	int j = i + 1;
	while (j < len && (is_word((guchar)s[j]) || s[j] == '.' ||
			   ((s[j] == '+' || s[j] == '-') && !hex && (s[j - 1] == 'e' || s[j - 1] == 'E'))))
		j++;
	while (j > i + 1 && s[j - 1] == '.' && j < len && s[j] == '.')
		j--;    /* (0..10) */
	return j;
}

/* r0-r31, f3, %cr7, v12, sp, eax, x0... */
static gboolean is_register(const char *s, int len)
{
	static const char *const fixed[] = {"sp", "lr", "ctr", "xer", "pc", "fp", "vrsave", "rtoc", "eax", "ebx", "ecx", "edx", "esi", "edi", "ebp",
		"esp", "rax", "rbx", "rcx", "rdx", "rsi", "rdi", "rbp", "rsp", "rip", "al", "ah", "bl", "cl", "dl", "xzr", "wzr"};
	for (guint i = 0; i < G_N_ELEMENTS(fixed); i++)
		if ((int)strlen(fixed[i]) == len && !strncmp(fixed[i], s, (gsize)len))
			return TRUE;
	int k = 0;
	while (k < len && g_ascii_isalpha(s[k]))
		k++;
	if (!k || k == len || k > 3 || len - k > 2)
		return FALSE;
	static const char *const banks[] = {"r", "f", "v", "cr", "vr", "fr", "x", "w", "d", "s", "q", "xmm", "ymm"};
	gboolean bank = FALSE;
	for (guint i = 0; i < G_N_ELEMENTS(banks); i++)
		bank |= (int)strlen(banks[i]) == k && !strncmp(banks[i], s, (gsize)k);
	for (int j = k; j < len; j++)
		if (!g_ascii_isdigit(s[j]))
			return FALSE;
	return bank;
}

/* ---- C and its family, Python, Rust, Go, JavaScript, assembly ---- */

static guint16 lex_code(const Lang *l, guint16 state, const char *s, int len, guint8 *out)
{
	int i = 0;
	gboolean open;
	gboolean pre = FALSE;           /* a preprocessor line: its words aren't keywords */
	gboolean value = TRUE;          /* a value can come next (so / begins a regular expression) */
	gboolean first = TRUE;          /* nothing but space so far; for assembly, no instruction yet */
	int depth = ST_AUX(state);
	const char *triple = NULL;

	switch (ST_MODE(state)) {
	case ST_PRECOMM:
		pre = TRUE;
		/* fall through */
	case ST_COMMENT:
		first = FALSE;
		goto comment;
	case ST_PRE:
		pre = TRUE;
		first = FALSE;
		break;
	case ST_TICK:
		i = string_end(s, len, 0, '`', out, l->flags & F_SQUOTE, &open);
		if (open)
			return state;
		value = first = FALSE;
		break;
	case ST_TRI2:
	case ST_TRI1:
		triple = ST_MODE(state) == ST_TRI2 ? "\"\"\"" : "'''";
		goto tri;
	case ST_DQ:
	case ST_SQ:     /* (a string carried on with a backslash) */
		i = string_end(s, len, 0, ST_MODE(state) == ST_DQ ? '"' : '\'', out, TRUE, &open);
		if (open)
			return len && s[len - 1] == '\\' ? state : l->flags & F_LIFETIME ? state : ST_NONE;
		value = first = FALSE;
		break;
	case ST_RAW:
		goto raw;
	default:
		break;
	}

	while (i < len) {
		guchar c = (guchar)s[i];
		if (c == ' ' || c == '\t') {
			i++;
			continue;
		}
		if (first && c == '#' && (l->flags & F_PREPROC)) {
			int j = i + 1;
			while (j < len && (s[j] == ' ' || s[j] == '\t'))
				j++;
			int w = j;
			while (w < len && g_ascii_isalpha(s[w]))
				w++;
			static const char dirs[] = " if ifdef ifndef elif else endif define undef include include_next error warning pragma line import ";
			g_autofree char *word = g_strdup_printf(" %.*s ", MIN(w - j, 20), s + j);
			if (w > j && strstr(dirs, word)) {
				pre = TRUE;
				paint(out, i, w, S_PREPROC);
				i = w;
				if (!strncmp(word, " incl", 5) || !strcmp(word, " import ")) {
					while (i < len && s[i] == ' ')
						i++;
					if (i < len && s[i] == '<') {
						char *e = memchr(s + i, '>', (gsize)(len - i));
						int z = e ? (int)(e - s) + 1 : len;
						paint(out, i, z, S_STRING);
						i = z;
					}
				}
				first = FALSE;
				continue;
			}
		}
		if (l->line_comment && (at(s, len, i, l->line_comment) || ((l->flags & F_ASM) && at(s, len, i, "//")))) {
			paint(out, i, len, S_COMMENT);
			return ST_NONE;
		}
		if ((l->flags & F_ASM) && (c == ';' || c == '@') && first) {
			paint(out, i, len, S_COMMENT);
			return ST_NONE;
		}
		if (at(s, len, i, l->block_open)) {
			depth = 0;
			paint(out, i, i + 2, S_COMMENT);
			i += 2;
comment:
			while (i < len) {
				if (at(s, len, i, l->block_close)) {
					paint(out, i, i + 2, S_COMMENT);
					i += 2;
					if (!(l->flags & F_NEST) || depth-- <= 0)
						goto next;
				} else if ((l->flags & F_NEST) && at(s, len, i, l->block_open)) {
					depth++;
					paint(out, i, i + 2, S_COMMENT);
					i += 2;
				} else {
					paint(out, i, i + 1, S_COMMENT);
					i++;
				}
			}
			return ST(pre ? ST_PRECOMM : ST_COMMENT, MAX(depth, 0));
		}
		if ((c == '"' || (c == '\'' && (l->flags & F_SQUOTE)))) {
			if ((l->flags & F_TRIPLE) && i + 2 < len && s[i + 1] == (char)c && s[i + 2] == (char)c) {
				triple = c == '"' ? "\"\"\"" : "'''";
				paint(out, i, i + 3, S_STRING);
				i += 3;
tri:
				while (i < len) {
					if (at(s, len, i, triple)) {
						paint(out, i, i + 3, S_STRING);
						i += 3;
						value = FALSE;
						goto next;
					}
					int k = s[i] == '\\' && i + 1 < len ? 2 : 1;
					paint(out, i, i + k, k == 2 ? S_ESCAPE : S_STRING);
					i += k;
				}
				return ST(triple[0] == '"' ? ST_TRI2 : ST_TRI1, 0);
			}
			int from = i;
			paint(out, i, i + 1, S_STRING);
			i = string_end(s, len, i + 1, (char)c, out, TRUE, &open);
			if (open && ((len && s[len - 1] == '\\') || (l->flags & F_LIFETIME)))
				return ST(c == '"' ? ST_DQ : ST_SQ, 0);
			if (l->flags & F_KEYS) {
				int j = i;
				while (j < len && s[j] == ' ')
					j++;
				if (j < len && s[j] == ':')
					paint(out, from, i, S_VARIABLE);
			}
			value = first = FALSE;
			continue;
		}
		if (c == '\'' && (l->flags & F_CHAR)) {
			paint(out, i, i + 1, S_STRING);
			i = string_end(s, len, i + 1, '\'', out, TRUE, &open);
			value = first = FALSE;
			continue;
		}
		if (c == '\'' && (l->flags & F_LIFETIME)) {
			/* 'a' or '\n' is a character; 'a alone a lifetime */
			int j = i + 1;
			if (j < len && s[j] == '\\') {
				paint(out, i, i + 1, S_STRING);
				i = string_end(s, len, i + 1, '\'', out, TRUE, &open);
			} else {
				int e = j < len ? j + (int)(g_utf8_next_char(s + j) - (s + j)) : j;
				if (e < len && s[e] == '\'') {
					paint(out, i, e + 1, S_STRING);
					i = e + 1;
				} else {
					while (j < len && is_word((guchar)s[j]))
						j++;
					paint(out, i, j, S_ATTR);
					i = j;
				}
			}
			value = first = FALSE;
			continue;
		}
		if (c == '`' && (l->flags & F_BACKTICK)) {
			paint(out, i, i + 1, S_STRING);
			i = string_end(s, len, i + 1, '`', out, l->flags & F_SQUOTE, &open);
			if (open)
				return ST(ST_TICK, 0);
			value = first = FALSE;
			continue;
		}
		if (c == '/' && value && (l->flags & F_REGEX) && i + 1 < len) {
			int j = i + 1;
			gboolean set = FALSE;
			while (j < len && (s[j] != '/' || set)) {
				if (s[j] == '\\')
					j++;
				else if (s[j] == '[')
					set = TRUE;
				else if (s[j] == ']')
					set = FALSE;
				j++;
			}
			if (j < len) {
				j++;
				while (j < len && g_ascii_isalpha(s[j]))
					j++;
				paint(out, i, j, S_ESCAPE);
				i = j;
				value = FALSE;
				continue;
			}
		}
		if (g_ascii_isdigit(c) || (c == '.' && i + 1 < len && g_ascii_isdigit(s[i + 1]))) {
			int j = number_end(s, len, i);
			paint(out, i, j, S_NUMBER);
			i = j;
			value = first = FALSE;
			continue;
		}
		if ((l->flags & F_LIFETIME) && c == '#' && i + 1 < len && (s[i + 1] == '[' || s[i + 1] == '!')) {
			char *e = memchr(s + i, ']', (gsize)(len - i));
			int j = e ? (int)(e - s) + 1 : len;
			paint(out, i, j, S_PREPROC);
			i = j;
			continue;
		}
		if (c == '@' && (l->flags & F_AT) && i + 1 < len && is_start((guchar)s[i + 1])) {
			int j = i + 1;
			while (j < len && (is_word((guchar)s[j]) || s[j] == '.'))
				j++;
			paint(out, i, j, S_PREPROC);
			i = j;
			first = FALSE;
			continue;
		}
		if ((l->flags & F_ASM) && (c == '.' || c == '%' || c == '$') && i + 1 < len && is_start((guchar)s[i + 1])) {
			int j = i + 1;
			while (j < len && is_word((guchar)s[j]))
				j++;
			gboolean label = j < len && s[j] == ':';
			paint(out, i, j, label ? S_FUNCTION : c == '.' && first ? S_PREPROC : c == '%' && is_register(s + i + 1, j - i - 1) ? S_VARIABLE : S_TEXT);
			first = label;
			i = j + label;
			continue;
		}
		if (is_start(c)) {
			int j = i + 1;
			while (j < len && (is_word((guchar)s[j]) || ((l->flags & F_ASM) && first && s[j] == '.')))
				j++;
			if (l->flags & F_ASM) {
				if (j < len && s[j] == ':') {
					paint(out, i, j, S_FUNCTION);
					i = j + 1;
					continue;       /* (an instruction may follow its label) */
				}
				if (first && !pre && (j == len || s[j] == ' ' || s[j] == '\t' || s[j] == '+' || s[j] == '-' || s[j] == ';'))
					paint(out, i, j, S_KEYWORD);
				else if (is_register(s + i, j - i))
					paint(out, i, j, S_VARIABLE);
				first = FALSE;
				i = j;
				continue;
			}
			/* Rust's r"..." and r#"..."#; Python's, C++'s and Go's prefixes need nothing */
			if ((l->flags & F_LIFETIME) && c == 'r' && j == i + 1 && j < len && (s[j] == '"' || s[j] == '#')) {
				int h = 0;
				while (j < len && s[j] == '#') {
					h++;
					j++;
				}
				if (j < len && s[j] == '"') {
					paint(out, i, j + 1, S_STRING);
					i = j + 1;
					depth = h;
raw:
					for (; i < len; i++) {
						paint(out, i, i + 1, S_STRING);
						if (s[i] != '"')
							continue;
						int k = 0;
						while (k < depth && i + 1 + k < len && s[i + 1 + k] == '#')
							k++;
						if (k == depth) {
							paint(out, i, i + 1 + k, S_STRING);
							i += 1 + k;
							goto next;
						}
					}
					return ST(ST_RAW, depth);
				}
				j = i + 1;
			}
			int class = word_class(l, s + i, j - i);
			int k = j;
			while (k < len && s[k] == ' ')
				k++;
			if (!class && k < len && s[k] == '(')
				class = S_FUNCTION;
			else if (!class && (l->flags & F_LIFETIME) && j < len && s[j] == '!')
				class = S_BUILTIN;
			if (class && out)
				paint(out, i, j, class);
			value = class == S_KEYWORD;
			first = FALSE;
			i = j;
			continue;
		}
		value = !(c == ')' || c == ']' || c == '}');
		first = FALSE;
		i++;
next:           ;
	}
	/* a #define carried on to the next line */
	return pre && len && s[len - 1] == '\\' ? ST(ST_PRE, 0) : ST_NONE;
}

/* ---- Shell, ebuilds, Perl ---- */

/* $NAME, ${...}, $(, $1, $@ at i: past it */
static int variable_end(const char *s, int len, int i)
{
	int j = i + 1;
	if (j >= len)
		return j;
	if (s[j] == '{') {
		int d = 0;
		for (; j < len; j++) {
			if (s[j] == '{')
				d++;
			else if (s[j] == '}' && !--d)
				return j + 1;
		}
		return len;
	}
	if (is_start((guchar)s[j])) {
		while (j < len && is_word((guchar)s[j]))
			j++;
		return j;
	}
	return s[j] == '(' ? j : strchr("@*#?$!-0123456789", s[j]) && s[j] ? j + 1 : j;
}

/* Inside "..." from i: past the closing quote, or the end (*open) */
static int shell_string(const char *s, int len, int i, guint8 *out, gboolean *open)
{
	while (i < len) {
		if (s[i] == '\\' && i + 1 < len) {
			paint(out, i, i + 2, S_ESCAPE);
			i += 2;
		} else if (s[i] == '"') {
			paint(out, i, i + 1, S_STRING);
			*open = FALSE;
			return i + 1;
		} else if (s[i] == '$') {
			int j = variable_end(s, len, i);
			paint(out, i, j, j > i + 1 ? S_VARIABLE : S_STRING);
			i = j;
		} else {
			paint(out, i, i + 1, S_STRING);
			i++;
		}
	}
	*open = TRUE;
	return len;
}

static guint hash12(const char *s, int len)
{
	guint h = 5381;
	for (int i = 0; i < len; i++)
		h = h * 33 + (guchar)s[i];
	return (h ^ h >> 12) & 0xFFF;
}

static guint16 lex_shell(const Lang *l, guint16 state, const char *s, int len, guint8 *out)
{
	int i = 0;
	gboolean open;
	guint16 after = ST_NONE;        /* a here-document begins on the next line */
	gboolean command = TRUE;

	if (ST_MODE(state) == ST_HEREDOC) {
		int a = 0;
		while (a < len && s[a] == '\t')
			a++;
		if (hash12(s + a, len - a) == ST_AUX(state) && len > a) {
			paint(out, a, len, S_PREPROC);
			return ST_NONE;
		}
		paint(out, 0, len, S_STRING);
		for (i = 0; out && i < len; i++)
			if (s[i] == '$') {
				int j = variable_end(s, len, i);
				if (j > i + 1)
					paint(out, i, j, S_VARIABLE);
				i = MAX(i, j - 1);
			}
		return state;
	}
	if (ST_MODE(state) == ST_DQ) {
		i = shell_string(s, len, 0, out, &open);
		if (open)
			return state;
	} else if (ST_MODE(state) == ST_SQ) {
		i = string_end(s, len, 0, '\'', out, FALSE, &open);
		if (open)
			return state;
	}
	while (i < len) {
		guchar c = (guchar)s[i];
		if (c == '#' && (!i || strchr(" \t;(&|", s[i - 1]))) {
			paint(out, i, len, i == 0 && len > 1 && s[1] == '!' ? S_PREPROC : S_COMMENT);
			break;
		}
		if (c == '"') {
			paint(out, i, i + 1, S_STRING);
			i = shell_string(s, len, i + 1, out, &open);
			if (open)
				return ST(ST_DQ, 0);
			command = FALSE;
		} else if (c == '\'') {
			paint(out, i, i + 1, S_STRING);
			i = string_end(s, len, i + 1, '\'', out, l->flags & 1, &open);
			if (open)
				return ST(ST_SQ, 0);
			command = FALSE;
		} else if (c == '\\') {
			paint(out, i, MIN(len, i + 2), S_ESCAPE);
			i += 2;
		} else if (c == '$' || ((c == '@' || c == '%') && (l->flags & 1) && i + 1 < len && is_start((guchar)s[i + 1]))) {
			int j = variable_end(s, len, i);
			paint(out, i, j, S_VARIABLE);
			i = j;
			command = FALSE;
		} else if (c == '<' && at(s, len, i, "<<") && !at(s, len, i, "<<<") && (i == 0 || s[i - 1] != '<')) {
			int j = i + 2;
			if (j < len && (s[j] == '-' || s[j] == '~'))
				j++;
			while (j < len && s[j] == ' ')
				j++;
			char q = j < len && (s[j] == '\'' || s[j] == '"') ? s[j] : 0;
			int a = j + (q ? 1 : 0) + (j < len && s[j] == '\\'), z = a;
			while (z < len && (q ? s[z] != q : is_word((guchar)s[z])))
				z++;
			if (z > a && !g_ascii_isdigit(s[a])) {
				after = ST(ST_HEREDOC, hash12(s + a, z - a));
				z += q ? 1 : 0;
				paint(out, i, MIN(z, len), S_PREPROC);
				i = MIN(z, len);
			} else {
				i += 2;
			}
		} else if (is_start(c)) {
			int j = i + 1;
			while (j < len && (is_word((guchar)s[j]) || s[j] == '-'))
				j++;
			while (s[j - 1] == '-')
				j--;
			int class = word_class(l, s + i, j - i);
			if (j < len && (s[j] == '=' || at(s, len, j, "+=")) && class != S_TYPE)
				class = S_VARIABLE;
			else if (at(s, len, j, "()"))
				class = S_FUNCTION;
			else if (class != S_TYPE && (i > 0 && (strchr("-./", s[i - 1]) || (class == S_BUILTIN && !command))))
				class = S_TEXT;
			if (class)
				paint(out, i, j, class);
			command = class == S_KEYWORD;
			i = j;
		} else if (g_ascii_isdigit(c) && (!i || strchr(" \t=([", s[i - 1]))) {
			int j = number_end(s, len, i);
			paint(out, i, j, S_NUMBER);
			i = j;
		} else {
			if (strchr(";|&({`!", c))
				command = TRUE;
			else if (c != ' ' && c != '\t')
				command = FALSE;
			i++;
		}
	}
	return after;
}

/* ---- HTML and XML (with JavaScript and CSS inside HTML) ---- */

static guint16 lex_css(guint16 state, const char *s, int len, guint8 *out);

static gboolean starts_nocase(const char *s, int len, int i, const char *w)
{
	int n = (int)strlen(w);
	return i + n <= len && !g_ascii_strncasecmp(s + i, w, (gsize)n);
}

static int find_nocase(const char *s, int len, int i, const char *w)
{
	for (; i < len; i++)
		if (s[i] == '<' && starts_nocase(s, len, i, w))
			return i;
	return -1;
}

static guint16 lex_markup(const Lang *l, guint16 state, const char *s, int len, guint8 *out)
{
	int i = 0, mode = ST_MODE(state), aux = ST_AUX(state);
	/* aux: inside a tag, 1 its a script, 2 a style, +4 in "...", +8 in '...'; in a script, that language's own mode */
	while (i < len || (!len && i == 0)) {
		if (mode == ST_SCRIPT || mode == ST_STYLE) {
			gboolean js = mode == ST_SCRIPT;
			int e = find_nocase(s, len, i, js ? "</script" : "</style");
			int z = e < 0 ? len : e;
			guint16 in = (guint16)(aux & 15);
			in = js ? lex_code(lang_by_id("javascript"), in, s + i, z - i, out ? out + i : NULL) : lex_css(in, s + i, z - i, out ? out + i : NULL);
			if (e < 0)
				return ST(mode, in);
			i = e;
			mode = ST_NONE;
			aux = 0;
			continue;
		}
		if (!len)
			break;
		if (mode == ST_COMMENT) {
			char *e = g_strstr_len(s + i, len - i, "-->");
			int z = e ? (int)(e - s) + 3 : len;
			paint(out, i, z, S_COMMENT);
			i = z;
			if (!e)
				return state;
			mode = ST_NONE;
			state = 0;
			continue;
		}
		if (mode == ST_TAG) {
			if (aux & 12) {
				char q = aux & 4 ? '"' : '\'';
				char *e = memchr(s + i, q, (gsize)(len - i));
				int z = e ? (int)(e - s) + 1 : len;
				paint(out, i, z, S_STRING);
				i = z;
				if (e)
					aux &= 3;
				continue;
			}
			if (s[i] == '>') {
				paint(out, i, i + 1, S_TAG);
				mode = i && s[i - 1] == '/' ? ST_NONE : aux == 1 ? ST_SCRIPT : aux == 2 ? ST_STYLE : ST_NONE;
				aux = 0;
				i++;
			} else if (s[i] == '"' || s[i] == '\'') {
				paint(out, i, i + 1, S_STRING);
				aux |= s[i] == '"' ? 4 : 8;
				i++;
			} else if (is_start((guchar)s[i])) {
				int j = i;
				while (j < len && !strchr(" \t=>/\"'", s[j]))
					j++;
				paint(out, i, MAX(j, i + 1), S_ATTR);
				i = MAX(j, i + 1);
			} else {
				if (s[i] == '/' || s[i] == '?')
					paint(out, i, i + 1, S_TAG);
				i++;
			}
			continue;
		}
		if (at(s, len, i, "<!--")) {
			mode = ST_COMMENT;
			state = ST(ST_COMMENT, 0);
			paint(out, i, i + 4, S_COMMENT);
			i += 4;
			if (i >= len)
				return state;
			continue;
		}
		if (s[i] == '<' && i + 1 < len && (is_start((guchar)s[i + 1]) || strchr("/!?", s[i + 1]))) {
			int j = i + 1;
			while (j < len && strchr("/!?", s[j]))
				j++;
			while (j < len && !strchr(" \t>/", s[j]))
				j++;
			paint(out, i, j, S_TAG);
			aux = !(l->flags & 1) ? 0 : starts_nocase(s, len, i, "<script") ? 1 : starts_nocase(s, len, i, "<style") ? 2 : 0;
			mode = ST_TAG;
			i = j;
			continue;
		}
		if (s[i] == '&') {
			int j = i + 1;
			while (j < len && j < i + 12 && (g_ascii_isalnum(s[j]) || s[j] == '#'))
				j++;
			if (j < len && s[j] == ';') {
				paint(out, i, j + 1, S_ESCAPE);
				i = j;
			}
		}
		i++;
	}
	return mode == ST_NONE ? 0 : ST(mode, aux);
}

/* ---- CSS ---- */

/* The state's mode: ST_NONE outside a block, ST_STYLE inside one, ST_COMMENT and ST_PRECOMM a comment in each. */
static guint16 lex_css(guint16 state, const char *s, int len, guint8 *out)
{
	int mode = ST_MODE(state), i = 0;
	gboolean inside = mode == ST_STYLE || mode == ST_PRECOMM, comment = mode == ST_COMMENT || mode == ST_PRECOMM, value = FALSE;
	while (i < len) {
		if (comment) {
			char *e = g_strstr_len(s + i, len - i, "*/");
			int z = e ? (int)(e - s) + 2 : len;
			paint(out, i, z, S_COMMENT);
			i = z;
			comment = !e;
			continue;
		}
		guchar c = (guchar)s[i];
		if (at(s, len, i, "/*")) {
			comment = TRUE;
			paint(out, i, i + 2, S_COMMENT);
			i += 2;
		} else if (c == '"' || c == '\'') {
			gboolean open;
			paint(out, i, i + 1, S_STRING);
			i = string_end(s, len, i + 1, (char)c, out, TRUE, &open);
		} else if (c == '{' || c == '}' || c == ';') {
			inside = c == '{' || (c == ';' && inside);
			value = FALSE;
			i++;
		} else if (c == ':' && inside) {
			value = TRUE;
			i++;
		} else if (c == '@' && i + 1 < len && is_start((guchar)s[i + 1])) {
			int j = i + 1;
			while (j < len && (is_word((guchar)s[j]) || s[j] == '-'))
				j++;
			paint(out, i, j, S_KEYWORD);
			i = j;
		} else if ((g_ascii_isdigit(c) || (c == '.' && i + 1 < len && g_ascii_isdigit(s[i + 1]))) && inside) {
			int j = number_end(s, len, i);
			if (j < len && s[j] == '%')
				j++;
			paint(out, i, j, S_NUMBER);
			i = j;
		} else if (c == '#' || (c == '.' && !inside)) {
			int j = i + 1;
			while (j < len && (is_word((guchar)s[j]) || s[j] == '-'))
				j++;
			paint(out, i, j, value ? S_NUMBER : c == '#' ? S_FUNCTION : S_TYPE);
			i = j;
		} else if (is_start(c) || c == '-') {
			int j = i + 1;
			while (j < len && (is_word((guchar)s[j]) || s[j] == '-'))
				j++;
			paint(out, i, j, value ? (j < len && s[j] == '(' ? S_BUILTIN : S_TEXT) : inside ? S_ATTR : S_TAG);
			i = j;
		} else {
			i++;
		}
	}
	return ST(comment ? (inside ? ST_PRECOMM : ST_COMMENT) : inside ? ST_STYLE : ST_NONE, 0);
}

/* ---- Markdown ---- */

static guint16 lex_markdown(guint16 state, const char *s, int len, guint8 *out)
{
	int a = 0;
	while (a < len && a < 12 && s[a] == ' ')
		a++;
	gboolean fence = at(s, len, a, "```") || at(s, len, a, "~~~");
	if (ST_MODE(state) == ST_FENCE) {
		paint(out, 0, len, fence ? S_COMMENT : S_CODE);
		return fence && s[a] == (char)ST_AUX(state) ? ST_NONE : state;
	}
	if (ST_MODE(state) == ST_COMMENT) {
		paint(out, 0, len, S_COMMENT);
		return g_strstr_len(s, len, "-->") ? ST_NONE : state;
	}
	if (fence) {
		paint(out, 0, len, S_COMMENT);
		return ST(ST_FENCE, (guint)s[a]);
	}
	if (a < len && s[a] == '#') {
		paint(out, a, len, S_HEADING);
		return ST_NONE;
	}
	int i = a;
	if (at(s, len, a, "<!--")) {
		paint(out, a, len, S_COMMENT);
		return g_strstr_len(s, len, "-->") ? ST_NONE : ST(ST_COMMENT, 0);
	}
	if (i < len && s[i] == '>') {
		paint(out, i, i + 1, S_COMMENT);
		i++;
	} else if (i + 1 < len && strchr("-*+", s[i]) && s[i + 1] == ' ') {
		paint(out, i, i + 1, S_KEYWORD);
		i += 2;
	} else if (i < len && g_ascii_isdigit(s[i])) {
		int j = i;
		while (j < len && g_ascii_isdigit(s[j]))
			j++;
		if (j < len && (s[j] == '.' || s[j] == ')')) {
			paint(out, i, j + 1, S_KEYWORD);
			i = j + 1;
		}
	}
	while (out && i < len) {
		if (s[i] == '\\') {
			i += 2;
			continue;
		}
		if (s[i] == '`') {
			char *e = memchr(s + i + 1, '`', (gsize)(len - i - 1));
			if (e) {
				paint(out, i, (int)(e - s) + 1, S_CODE);
				i = (int)(e - s) + 1;
				continue;
			}
		}
		if ((s[i] == '*' || (s[i] == '_' && (!i || !is_word((guchar)s[i - 1])))) && i + 1 < len) {
			int k = s[i + 1] == s[i] ? 2 : 1;
			if (i + k < len && s[i + k] != ' ') {
				int j = i + k;
				while (j + k <= len && !(s[j] == s[i] && (k == 1 || s[j + 1] == s[i])))
					j++;
				if (j + k <= len) {
					paint(out, i, j + k, k == 2 ? S_STRONG : S_EMPH);
					i = j + k;
					continue;
				}
			}
		}
		if (s[i] == '[') {
			char *m = g_strstr_len(s + i, len - i, "](");
			char *e = m ? memchr(m, ')', (gsize)(s + len - m)) : NULL;
			if (e) {
				paint(out, i, (int)(m - s) + 1, S_LINK);
				paint(out, (int)(m - s) + 1, (int)(e - s) + 1, S_COMMENT);
				i = (int)(e - s) + 1;
				continue;
			}
		}
		if (at(s, len, i, "http://") || at(s, len, i, "https://")) {
			int j = i;
			while (j < len && !strchr(" \t)>\"", s[j]))
				j++;
			paint(out, i, j, S_LINK);
			i = j;
			continue;
		}
		i++;
	}
	return ST_NONE;
}

/* ---- Makefiles ---- */

static guint16 lex_make(const Lang *l, guint16 state, const char *s, int len, guint8 *out)
{
	gboolean recipe = len && s[0] == '\t' && state != ST(ST_PRE, 1);
	int i = 0;
	gboolean seen = FALSE;          /* past the target or the name */
	if (!recipe && ST_MODE(state) != ST_PRE) {
		/* NAME = ..., target: ... */
		int j = 0, d = 0;
		for (; j < len; j++) {
			if (s[j] == '(' || s[j] == '{')
				d++;
			else if (s[j] == ')' || s[j] == '}')
				d--;
			else if (!d && (s[j] == '=' || s[j] == ':' || s[j] == '#'))
				break;
		}
		if (j < len && s[j] != '#') {
			gboolean assign = s[j] == '=' || at(s, len, j, ":=") || at(s, len, j, "::=");
			int z = j;
			while (assign && z > 0 && strchr("?+! \t", s[z - 1]))
				z--;
			paint(out, 0, z, assign ? S_VARIABLE : S_FUNCTION);
			seen = TRUE;
			i = 0;
		}
	}
	int start = 0;
	while (i < len) {
		guchar c = (guchar)s[i];
		if (c == '#') {
			paint(out, i, len, S_COMMENT);
			break;
		}
		if (c == '$' && i + 1 < len) {
			int j = i + 2;
			if (s[i + 1] == '(' || s[i + 1] == '{') {
				/* $(name) whole; $(call x,...) its function, then what's in it */
				int w = j;
				while (w < len && (is_word((guchar)s[w]) || s[w] == '-'))
					w++;
				if (w < len && s[w] == ' ' && word_class(l, s + j, w - j) == S_BUILTIN) {
					paint(out, i, j, S_VARIABLE);
					paint(out, j, w, S_BUILTIN);
					i = w;
					continue;
				}
				while (j < len && s[j] != ')' && s[j] != '}' && s[j] != '$')
					j++;
				if (j < len && s[j] != '$')
					j++;
			} else if (s[i + 1] == '$') {
				while (j < len && is_word((guchar)s[j]))
					j++;
			}
			paint(out, i, j, S_VARIABLE);
			i = j;
			continue;
		}
		if ((c == '"' || c == '\'') && recipe) {
			char *e = memchr(s + i + 1, c, (gsize)(len - i - 1));
			int j = e ? (int)(e - s) + 1 : i + 1;
			if (e && !memchr(s + i, '$', (gsize)(j - i))) {
				paint(out, i, j, S_STRING);
				i = j;
				continue;
			}
		}
		if ((is_start(c) || (c == '-' && !start)) && !recipe) {
			int j = i + 1;
			while (j < len && (is_word((guchar)s[j]) || s[j] == '-'))
				j++;
			if (!start && !seen && word_class(l, s + i, j - i) == S_KEYWORD)
				paint(out, i, j, S_KEYWORD);
			start = 1;
			i = j;
			continue;
		}
		if (c != ' ')
			start = 1;
		i++;
	}
	return len && s[len - 1] == '\\' ? ST(ST_PRE, recipe ? 2 : 1) : ST_NONE;
}

/* ---- Patches; settings files ---- */

static void lex_diff(const char *s, int len, guint8 *out)
{
	int class = !len ? S_TEXT : at(s, len, 0, "+++") || at(s, len, 0, "---") || at(s, len, 0, "diff ") || at(s, len, 0, "index ") ? S_HEADING
		  : at(s, len, 0, "@@") ? S_HUNK : s[0] == '+' ? S_ADDED : s[0] == '-' ? S_REMOVED : S_TEXT;
	paint(out, 0, len, class);
}

static void lex_conf(const Lang *l, const char *s, int len, guint8 *out)
{
	int i = 0;
	while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '-'))
		i++;
	if (i < len && (s[i] == '#' || s[i] == ';')) {
		paint(out, i, len, S_COMMENT);
		return;
	}
	if (i < len && s[i] == '[') {
		paint(out, i, len, S_HEADING);
		return;
	}
	int k = i;
	while (k < len && s[k] != '=' && s[k] != ':' && s[k] != '(' && s[k] != '"')
		k++;
	if (k < len && (s[k] == '=' || s[k] == ':')) {
		paint(out, i, k, S_VARIABLE);
		i = k + 1;
	} else if (k < len && s[k] == '(') {
		paint(out, i, k, S_FUNCTION);
		i = k + 1;
	}
	while (i < len) {
		guchar c = (guchar)s[i];
		gboolean open;
		if (c == '#' && i && (s[i - 1] == ' ' || s[i - 1] == '\t')) {
			paint(out, i, len, S_COMMENT);
			return;
		}
		if (c == '"' || (c == '\'' && !is_word((guchar)(i ? s[i - 1] : 0)))) {
			paint(out, i, i + 1, S_STRING);
			i = string_end(s, len, i + 1, (char)c, out, TRUE, &open);
		} else if (g_ascii_isdigit(c)) {
			int j = number_end(s, len, i);
			paint(out, i, j, S_NUMBER);
			i = j;
		} else if (is_start(c)) {
			int j = i;
			while (j < len && is_word((guchar)s[j]))
				j++;
			if (word_class(l, s + i, j - i))
				paint(out, i, j, S_BUILTIN);
			i = j;
		} else {
			i++;
		}
	}
}

guint16 lang_line(const Lang *l, guint16 state, const char *s, int len, guint8 *out)
{
	if (out)
		memset(out, S_TEXT, (gsize)len);
	if (!l || len > LONG_LINE)
		return state;
	switch (l->kind) {
	case K_CODE: return lex_code(l, state, s, len, out);
	case K_SHELL: return lex_shell(l, state, s, len, out);
	case K_MARKUP: return lex_markup(l, state, s, len, out);
	case K_CSS: return lex_css(state, s, len, out);
	case K_MARKDOWN: return lex_markdown(state, s, len, out);
	case K_MAKE: return lex_make(l, state, s, len, out);
	case K_DIFF:
		if (out)
			lex_diff(s, len, out);
		return 0;
	case K_CONF:
		if (out)
			lex_conf(l, s, len, out);
		return 0;
	default: return 0;
	}
}

/* ---- Every line's state ---- */

void buf_set_lang(Buf *b, const Lang *l)
{
	b->lang = l;
	b->hl_ok = b->hl_old = b->hl_need = 0;
	buf_line(b, 0)->state = 0;
}

gboolean buf_states(Buf *b, int to, int most)
{
	to = MIN(to, b->n - 1);
	if (!b->lang || b->lang->kind == K_PLAIN || b->lang->kind == K_DIFF || b->lang->kind == K_CONF)
		return TRUE;
	while (b->hl_ok < to) {
		if (most-- <= 0)
			return FALSE;
		Line *l = buf_line(b, b->hl_ok);
		guint16 st = lang_line(b->lang, l->state, l->s, l->len, NULL);
		Line *next = buf_line(b, ++b->hl_ok);
		if (b->hl_ok > b->hl_need && b->hl_ok <= b->hl_old && next->state == st)
			b->hl_ok = b->hl_old;   /* as before from here on */
		else
			next->state = st;
		if (b->hl_ok >= b->hl_old)
			b->hl_old = b->hl_need = 0;
	}
	return TRUE;
}
