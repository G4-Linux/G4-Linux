#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Browser's quick look at every page's HTML (does Reader suit it?), without a window:
#   bin/forge run scripts/tests/browser-reader-look.sh
# 1. it knows an article, in small letters and in capitals, and leaves a front page and a list alone;
# 2. it reads a page about as often whatever letters are in it. A page without one capital letter was
#    once read to its end at every small "a" and "o": 700 KB took a G4 seconds, while the page waited.
# Prints PASS or FAIL lines; exit status 1 on any FAIL.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
T=$(mktemp -d /tmp/browser-reader-look.XXXXXX)
trap 'rm -rf "$T"' EXIT
cat > "$T/look.c" <<'EOF'
#include "reader.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
static int fail;
static void check(const char *what, gboolean ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", what); fail |= !ok; }
static double ms(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
static double took(const char *some, gsize n) {   /* a page of N bytes of SOME */
	GString *s = g_string_new("<!doctype html><title>t</title>");
	while (s->len < n) g_string_append(s, some);
	double best = 1e9;
	for (int i = 0; i < 3; i++) { double t = ms(); reader_probably_article(s->str, s->len, "https://example.org/a/b"); best = MIN(best, ms() - t); }
	g_string_free(s, TRUE); return best;
}
int main(void) {
	const char *u = "https://example.org/news/story";
	GString *a = g_string_new("<html><head><meta property=\"og:type\" content=\"article\"></head><body>");
	for (int i = 0; i < 8; i++) g_string_append(a, "<p>the kauri are dying of a disease of the soil, and the rangers who look after the ranges say that boots carry the mud from tree to tree, so every track is closed until it has been built anew, which may take years.</p>");
	g_autofree char *up = g_ascii_strup(a->str, -1), *front = g_strdup("<html><body><div class=card><h2><a href=/1>one</a></h2><p>a short summary of it</p></div></body></html>");
	check("an article is one", reader_probably_article(a->str, a->len, u));
	check("the same in capital letters too", reader_probably_article(up, strlen(up), u));
	check("but not at a site's front address", !reader_probably_article(a->str, a->len, "https://example.org/"));
	check("a list of links isn't one", !reader_probably_article(front, strlen(front), u));
	check("an empty page isn't one", !reader_probably_article("", 0, u));
	double both = took("<li class=\"a\">a word or so, Another One Of them</li>\n", 1 << 20), small = took("<li class=\"a\">a word or so, another one of them</li>\n", 1 << 20);
	printf("1 MB: %.2f ms, and %.2f ms without a capital letter\n", both, small);
	check("a page without capital letters takes no longer", small < 5 * both + 20);
	return fail;
}
EOF
gcc -O2 -std=gnu11 -Wall -I"$ROOT/browser" -o "$T/look" "$T/look.c" "$ROOT/browser/reader.c" $(pkg-config --cflags --libs gio-2.0 libxml-2.0 libsoup-3.0) -lm || exit 1
"$T/look"
