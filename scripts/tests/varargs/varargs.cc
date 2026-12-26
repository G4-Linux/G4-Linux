/* SPDX-License-Identifier: GPL-2.0-or-later
 * varargs.cc: a plugin for GCC that writes down what's really passed to functions with "...": the compiler never compares it with what the function will take.
 * On a 32-bit big-endian processor a plain number where a 64-bit one is due takes the next argument for its other half, and nothing of it shows on a 64-bit one.
 *   gcc -fplugin=./varargs.so -fplugin-arg-varargs-out=FILE ...      also with -fsyntax-only; C and C++
 * FILE gets one line of JSON for each call: file, line, function, whether it's checked as a format, and each argument: size, kind, type, value if it's a constant, the texts it can be, and for an address what's there.
 * compare.py reads them. The calls that say a property's type (g_param_spec_...) are written down too. */
#include "gcc-plugin.h"
#include "plugin-version.h"
#include "tree.h"
#include "tree-iterator.h"
#include "stringpool.h"
#include "attribs.h"
#include "real.h"
#include "diagnostic.h"
#include "tree-pretty-print.h"
int plugin_is_GPL_compatible;
/* only in the C++ compiler: it knows its own kinds of node */
extern tree cp_walk_subtrees(tree *, int *, walk_tree_fn, void *, hash_set<tree> *) __attribute__((weak));
static FILE *out; static const char *inside = "";

static void text(const char *s, long n)
{
	fputc('"', out);
	for (long i = 0; i < n && s[i]; i++) { unsigned char c = s[i]; if (c == '"' || c == '\\') { fputc('\\', out); fputc(c, out); } else if (c < 32 || c > 126) fprintf(out, "\\u%04x", c); else fputc(c, out); }
	fputc('"', out);
}
static void put(const char *s) { text(s, strlen(s)); }

static tree bare(tree t) { while (t && (CONVERT_EXPR_P(t) || TREE_CODE(t) == NON_LVALUE_EXPR || TREE_CODE(t) == SAVE_EXPR || TREE_CODE(t) == COMPOUND_EXPR || TREE_CODE(t) == VIEW_CONVERT_EXPR)) t = TREE_CODE(t) == COMPOUND_EXPR ? TREE_OPERAND(t, 1) : TREE_OPERAND(t, 0); return t; }

/* a constant's value; the C++ compiler hasn't worked out 10 << 2 or 2 * 1024 * 1024 at this point */
static bool value(tree t, HOST_WIDE_INT *v)
{
	HOST_WIDE_INT x, y; t = bare(t); if (!t) return false;
	if (TREE_CODE(t) == CONST_DECL) t = DECL_INITIAL(t);
	if (TREE_CODE(t) == INTEGER_CST) { if (tree_fits_shwi_p(t)) *v = tree_to_shwi(t); else if (tree_fits_uhwi_p(t)) *v = (HOST_WIDE_INT)tree_to_uhwi(t); else return false; return true; }
	if (TREE_CODE(t) == NEGATE_EXPR) { if (!value(TREE_OPERAND(t, 0), &x)) return false; *v = -x; return true; }
	if (!BINARY_CLASS_P(t) || !value(TREE_OPERAND(t, 0), &x) || !value(TREE_OPERAND(t, 1), &y)) return false;
	switch (TREE_CODE(t)) {
	case PLUS_EXPR: *v = x + y; return true; case MINUS_EXPR: *v = x - y; return true; case MULT_EXPR: *v = x * y; return true; case BIT_IOR_EXPR: *v = x | y; return true; case BIT_AND_EXPR: *v = x & y; return true;
	case LSHIFT_EXPR: if (y < 0 || y > 62) return false; *v = x << y; return true; default: return false; }
}

/* every text that the argument can be: "a", x ? "a" : "b" */
static int texts(tree t, int n)
{
	t = bare(t); if (!t) return n;
	if (TREE_CODE(t) == COND_EXPR) { if (TREE_OPERAND(t, 1)) n = texts(TREE_OPERAND(t, 1), n); if (TREE_OPERAND(t, 2)) n = texts(TREE_OPERAND(t, 2), n); return n; }
	if (TREE_CODE(t) == ADDR_EXPR) t = bare(TREE_OPERAND(t, 0));
	if (t && TREE_CODE(t) == ARRAY_REF) t = bare(TREE_OPERAND(t, 0));
	if (t && VAR_P(t) && TREE_READONLY(t) && DECL_INITIAL(t) && DECL_INITIAL(t) != error_mark_node) t = bare(DECL_INITIAL(t));
	if (t && TREE_CODE(t) == ADDR_EXPR) t = bare(TREE_OPERAND(t, 0));
	if (t && TREE_CODE(t) == STRING_CST) { fputs(n ? "," : "", out); text(TREE_STRING_POINTER(t), TREE_STRING_LENGTH(t)); n++; }
	return n;
}

static const char *type_text(tree t) { static char b[4][400]; static int k; k = (k + 1) & 3; char *s = print_generic_expr_to_str(t); snprintf(b[k], sizeof b[k], "%s", s ? s : "?"); free(s); return b[k]; }
static const char *kind(tree t)
{
	switch (TREE_CODE(t)) {
	case POINTER_TYPE: case REFERENCE_TYPE: case NULLPTR_TYPE: return "pointer"; case REAL_TYPE: return "real"; case ENUMERAL_TYPE: return "enum"; case BOOLEAN_TYPE: return "bool";
	case FUNCTION_TYPE: case METHOD_TYPE: return "function"; case INTEGER_TYPE: return TYPE_UNSIGNED(t) ? "unsigned" : "signed"; default: return "other"; }
}
static long bytes(tree t) { return COMPLETE_TYPE_P(t) && !FUNC_OR_METHOD_TYPE_P(t) ? (long)int_size_in_bytes(t) : -1; }

static void argument(tree a)
{
	tree t = a ? TREE_TYPE(a) : NULL_TREE, b = bare(a); if (!t) { fputs("{\"size\":-1,\"kind\":\"?\",\"type\":\"?\"}", out); return; }
	fprintf(out, "{\"size\":%ld,\"kind\":\"%s\",\"type\":", bytes(t), kind(t)); put(type_text(t));
	HOST_WIDE_INT v; if (value(a, &v)) fprintf(out, ",\"value\":%lld", (long long)v);
	if (b && TREE_CODE(b) == REAL_CST) { char s[80]; real_to_decimal(s, TREE_REAL_CST_PTR(b), sizeof s, 0, 1); fputs(",\"real\":", out); put(s); }
	/* a type can come from a variable (GST_TYPE_FRACTION) or a function (GST_TYPE_CAPS) */
	if (b && (VAR_P(b) || TREE_CODE(b) == FIELD_DECL || TREE_CODE(b) == PARM_DECL) && DECL_NAME(b)) { fputs(",\"from\":", out); put(IDENTIFIER_POINTER(DECL_NAME(b))); }
	if (b && TREE_CODE(b) == CALL_EXPR && CALL_EXPR_FN(b)) { tree f = bare(CALL_EXPR_FN(b)); if (f && TREE_CODE(f) == ADDR_EXPR && TREE_CODE(TREE_OPERAND(f, 0)) == FUNCTION_DECL && DECL_NAME(TREE_OPERAND(f, 0))) { fputs(",\"from\":", out); put(IDENTIFIER_POINTER(DECL_NAME(TREE_OPERAND(f, 0)))); } }
	if (POINTER_TYPE_P(t)) {
		/* where it points, past casts: &x, an array, a pointer variable */
		tree to = b && TREE_TYPE(b) && POINTER_TYPE_P(TREE_TYPE(b)) ? TREE_TYPE(TREE_TYPE(b)) : TREE_TYPE(t);
		if (b && TREE_CODE(b) == ADDR_EXPR) { tree o = TREE_OPERAND(b, 0); if (TREE_TYPE(o)) to = TREE_TYPE(o);
			if (VAR_P(o)) { fputs(",\"of\":", out); put(DECL_NAME(o) ? IDENTIFIER_POINTER(DECL_NAME(o)) : "?"); fprintf(out, ",\"set\":%s", DECL_INITIAL(o) || TREE_STATIC(o) || DECL_EXTERNAL(o) ? "true" : "false"); } }
		if (to && !VOID_TYPE_P(to)) { fprintf(out, ",\"to\":{\"size\":%ld,\"kind\":\"%s\",\"type\":", bytes(to), kind(to)); put(type_text(to)); fputc('}', out); }
		fputs(",\"texts\":[", out); texts(a, 0); fputc(']', out);
	}
	fputc('}', out);
}

static void call(tree e, tree fn, tree fntype, int n, location_t where)
{
	tree d = NULL_TREE, f = bare(fn); if (f && TREE_CODE(f) == ADDR_EXPR && TREE_CODE(TREE_OPERAND(f, 0)) == FUNCTION_DECL) d = TREE_OPERAND(f, 0);
	const char *name = d && DECL_NAME(d) ? IDENTIFIER_POINTER(DECL_NAME(d)) : NULL; bool spec = name && !strncmp(name, "g_param_spec_", 13) && n >= 4;
	if (!spec && (!stdarg_p(fntype) || (name && (!strncmp(name, "__builtin_va_", 13) || !strncmp(name, "__builtin_expect", 16))))) return;
	int named = 0; for (tree p = TYPE_ARG_TYPES(fntype); p && p != void_list_node; p = TREE_CHAIN(p)) named++;
	expanded_location l = expand_location(where); tree fmt = lookup_attribute("format", TYPE_ATTRIBUTES(fntype));
	static char *whole; free(whole); const char *file = l.file ? l.file : "?"; whole = file[0] == '/' ? xstrdup(file) : concat(getpwd(), "/", file, NULL);
	fputs("{\"file\":", out); put(whole); fprintf(out, ",\"line\":%d,\"in\":", l.line); put(inside); fputs(",\"call\":", out); put(name ? name : "(a pointer)");
	fprintf(out, ",\"format\":%s,\"named\":%d,\"args\":[", fmt ? "true" : "false", named);
	for (int i = 0; i < n; i++) { if (i) fputc(',', out); argument(CALL_EXPR_ARG(e, i)); }
	fputs("]}\n", out);
}

static tree see(tree *tp, int *walk, void *)
{
	tree t = *tp;
	if (TYPE_P(t)) { *walk = 0; return NULL_TREE; }
	if (TREE_CODE(t) == CALL_EXPR && CALL_EXPR_FN(t)) {
		tree fn = CALL_EXPR_FN(t), ft = TREE_TYPE(fn); if (ft && POINTER_TYPE_P(ft)) ft = TREE_TYPE(ft);
		if (ft && FUNC_OR_METHOD_TYPE_P(ft)) call(t, fn, ft, call_expr_nargs(t), EXPR_HAS_LOCATION(t) ? EXPR_LOCATION(t) : input_location);
	}
	return NULL_TREE;
}

static void function(void *data, void *)
{
	tree f = (tree)data; if (!f || f == error_mark_node || TREE_CODE(f) != FUNCTION_DECL || !DECL_SAVED_TREE(f)) return;
	inside = DECL_NAME(f) ? IDENTIFIER_POINTER(DECL_NAME(f)) : "?"; hash_set<tree> seen;
	walk_tree_1(&DECL_SAVED_TREE(f), see, &seen, &seen, cp_walk_subtrees);
	fflush(out);
}

int plugin_init(struct plugin_name_args *p, struct plugin_gcc_version *v)
{
	if (!plugin_default_version_check(v, &gcc_version)) { error("varargs: made for another compiler"); return 1; }
	const char *file = NULL; for (int i = 0; i < p->argc; i++) if (!strcmp(p->argv[i].key, "out")) file = p->argv[i].value;
	out = file ? fopen(file, "a") : stderr; if (!out) { error("varargs: %s cannot be opened", file); return 1; }
	/* (a buffer of its own: without one the C library takes 4 KB, and several compilers at once would write into the middle of each other's lines) */
	static char buffer[1 << 20]; setvbuf(out, buffer, _IOFBF, sizeof buffer);
	register_callback(p->base_name, PLUGIN_PRE_GENERICIZE, function, NULL); return 0;
}
