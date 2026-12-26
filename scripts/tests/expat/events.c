/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For expat-less-work.sh: reads documents made by chance in pieces of any size and prints for each what came out: every event with its line, column and
 * place, and how it ended. They come as UTF-8, UTF-16 of both kinds, Latin 1, US-ASCII and an encoding of the program's own with letters of one to four
 * bytes; with all kinds of line ends, comments, name spaces, entities in entities that grow a thousandfold and any limit for that; some with damaged
 * bytes; and the reading is stopped and resumed, or given up, in the middle. The same program is run with expat as it is and with the patch. */
#include <expat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned long long h; static unsigned long events; static XML_Parser p; static unsigned rs;
static unsigned rnd(unsigned n) { rs = rs * 1103515245u + 12345u; return (rs >> 8) % n; }
static void mix(const void *d, size_t l) { const unsigned char *s = d; while (l--) h = (h ^ *s++) * 1099511628211ull; }
static void where(int kind)
{
	unsigned long long v[4] = { kind, XML_GetCurrentLineNumber(p), XML_GetCurrentColumnNumber(p), XML_GetCurrentByteIndex(p) };
	for (int i = 0; i < 32; i++) { unsigned char c = v[i / 8] >> i % 8 * 8; mix(&c, 1); }      /* (the same sum on every machine) */
	events++;
}
static void own(int kind) { where(kind); if (rnd(40) == 0) XML_StopParser(p, XML_TRUE); else if (rnd(20000) == 0) XML_StopParser(p, XML_FALSE); }
static void XMLCALL start(void *u, const char *n, const char **a) { (void)u; own(1); mix(n, strlen(n)); for (; *a; a++) mix(*a, strlen(*a)); }
static void XMLCALL end(void *u, const char *n) { (void)u; own(2); mix(n, strlen(n)); }
static void XMLCALL text(void *u, const char *s, int l) { (void)u; if (rnd(4) == 0) own(3); mix(s, l); }
static void XMLCALL comment(void *u, const char *s) { (void)u; own(4); mix(s, strlen(s)); }
static int XMLCALL letter_of(void *u, const char *s) { (void)u; unsigned c = (unsigned char)s[0], n = c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4, v = 0; for (unsigned i = 0; i < n; i++) v = v * 67 + (unsigned char)s[i]; return 0x4e00 + v % 0x2000; }
static int XMLCALL encoding(void *u, const XML_Char *name, XML_Encoding *e)
{
	(void)u; if (strcmp(name, "x-own")) return XML_STATUS_ERROR;
	for (int i = 0; i < 256; i++) e->map[i] = i < 0x80 ? i : i < 0xc0 ? 0x400 + i : i < 0xe0 ? -2 : i < 0xf0 ? -3 : i < 0xf8 ? -4 : -1;
	e->data = NULL; e->convert = letter_of; e->release = NULL; return XML_STATUS_OK;
}
static char doc[1 << 16], enc[1 << 18]; static size_t dl;
static void add(const char *s) { size_t l = strlen(s); if (dl + l < sizeof doc - 200) { memcpy(doc + dl, s, l + 1); dl += l; } }
static const char *const piece[] = { "\n", "\r", "\r\n", "\n\n", " ", "\t", "a", "word", "ß", "é", "€", "漢字", "𝄞", "&lt;", "&amp;", "&#x20AC;", "]", "]]", "<!-- a\ncomment é -->", "<![CDATA[ <raw>\r\n ]]>", "<?pi x\n?>", "=", "'", "\"", ";", "-" };

static void body(int depth, int entities)
{
	for (int i = rnd(12); i >= 0; i--) {
		char b[80];
		if (depth < 6 && rnd(5) == 0) {
			unsigned letter = rnd(2), line = rnd(2), number = rnd(99);      /* (drawn one after the other, so that every compiler makes the same document) */
			unsigned space = rnd(2000); const char *pre = space == 0 ? "q:" : space < 300 ? "p:" : "";
			sprintf(b, "<%se%u a='%u'%s b=\"\n%s\">", pre, depth, number, line ? "\r\n" : "", letter ? "é" : "x"); add(b);
			body(depth + 1, entities); sprintf(b, "</%se%u>", pre, depth); add(b);
		} else if (entities && rnd(6) == 0) { sprintf(b, "&n%u;", rnd(entities)); add(b); }
		else if (rnd(2500) == 0) add(rnd(2) ? "<bad" : "&nothing;");
		else add(piece[rnd(sizeof piece / sizeof *piece)]);
	}
}

static size_t encode(int how)      /* 0: UTF-8, 1: UTF-16 big, 2: UTF-16 little, 3: Latin 1, 4: US-ASCII, 5: the program's own */
{
	size_t o = 0;
	if (how == 0) { memcpy(enc, doc, dl); return dl; }
	if (how == 1 || how == 2) { enc[o++] = how == 1 ? 0xfe : 0xff; enc[o++] = how == 1 ? 0xff : 0xfe; }
	for (size_t i = 0; i < dl;) {
		unsigned char c = doc[i]; unsigned u; int k = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
		u = k == 1 ? c : c & (0x7f >> k); for (int j = 1; j < k; j++) u = u << 6 | (doc[i + j] & 0x3f);
		i += k;
		if (how == 3) { enc[o++] = u < 256 ? u : '?'; continue; }
		if (how == 4) { enc[o++] = u < 128 ? u : '?'; continue; }
		if (how == 5) {
			if (u < 128) { enc[o++] = u; continue; }
			int m = u % 4; enc[o++] = m == 0 ? 0x80 | u / 4 % 64 : m == 1 ? 0xc0 | u / 4 % 32 : m == 2 ? 0xe0 | u / 4 % 16 : 0xf0 | u / 4 % 8;
			while (m--) enc[o++] = 0x80 | (u + m) % 64;
			continue;
		}
		unsigned w[2] = { u }; int m = 1;
		if (u > 0xffff) { u -= 0x10000; w[0] = 0xd800 | u >> 10; w[1] = 0xdc00 | (u & 0x3ff); m = 2; }
		for (int j = 0; j < m; j++) { enc[o + (how == 1 ? 0 : 1)] = w[j] >> 8; enc[o + (how == 1 ? 1 : 0)] = w[j]; o += 2; }
	}
	return o;
}

int main(int argc, char **argv)
{
	unsigned long docs = argc > 1 ? strtoul(argv[1], NULL, 10) : 1000, limits = 0, errors = 0, kinds[6] = { 0 }, spaces = 0, damaged = 0, stops = 0, given = 0;
	for (unsigned long d = 0; d < docs; d++) {
		static const float grow[] = { 1.0f, 1.0001f, 1.5f, 3.0f, 100.0f };
		static const unsigned long long from[] = { 0, 1, 100, 1000, 5000, 100000, 8388608, ~0ull };
		int entities = 0, how; char b[400];
		rs = d * 7919 + 1; dl = 0; h = 1469598103934665603ull; events = 0; how = rnd(6); int ns = rnd(3) == 0;
		if (how >= 3) { sprintf(b, "<?xml version='1.0' encoding='%s'?>\n", how == 3 ? "ISO-8859-1" : how == 4 ? "US-ASCII" : "x-own"); add(b); }
		if (rnd(3)) {
			entities = 1 + rnd(7); add("<!DOCTYPE r [\r\n<!ENTITY n0 'some words\n'>\n");
			for (int i = 1; i < entities; i++) { int k = sprintf(b, "<!ENTITY n%d \"", i); for (int j = 1 + rnd(9); j; j--) k += sprintf(b + k, "&n%d;", rnd(4) ? i - 1 : (int)rnd(i)); sprintf(b + k, "\">\n"); add(b); }
			add("]>\n");
		}
		add("<r xmlns='urn:a' xmlns:p='urn:b'>"); for (int i = 1 + rnd(30); i; i--) body(0, entities); add(rnd(50) ? "</r>\n" : "</s>"); if (rnd(9) == 0) add("<!-- after -->\r\n\n");
		size_t l = encode(how); enum XML_Status s = XML_STATUS_OK; kinds[how]++; spaces += ns;
		if (rnd(4) == 0) { damaged++; for (int i = 1 + rnd(4); i; i--) { size_t at = rnd(l); enc[at] = rnd(256); } }
		p = ns ? XML_ParserCreateNS(NULL, '|') : XML_ParserCreate(NULL); XML_SetUnknownEncodingHandler(p, encoding, NULL); XML_SetElementHandler(p, start, end); XML_SetCharacterDataHandler(p, text); XML_SetCommentHandler(p, comment); XML_SetHashSalt(p, 77);
		XML_SetBillionLaughsAttackProtectionMaximumAmplification(p, grow[rnd(5)]); XML_SetBillionLaughsAttackProtectionActivationThreshold(p, from[rnd(8)]);
		int most = rnd(3) ? 1 + rnd(4000) : 1 + rnd(20);
		for (size_t i = 0; i < l && s == XML_STATUS_OK;) { int k = 1 + rnd(most); if (i + k > l) k = l - i; s = XML_Parse(p, enc + i, k, i + k == l); i += k; where(5); while (s == XML_STATUS_SUSPENDED) { stops++; s = XML_ResumeParser(p); where(6); } }
		enum XML_Error e = XML_GetErrorCode(p); limits += e == XML_ERROR_AMPLIFICATION_LIMIT_BREACH; errors += e != 0; given += e == XML_ERROR_ABORTED;
		printf("%lu %d %lu %d %lu:%lu %ld %016llx\n", d, how, events, e, (unsigned long)XML_GetCurrentLineNumber(p), (unsigned long)XML_GetCurrentColumnNumber(p), (long)XML_GetCurrentByteIndex(p), h);
		XML_ParserFree(p);
	}
	fprintf(stderr, "%s: %lu documents (UTF-8 %lu, UTF-16 %lu, Latin 1 %lu, US-ASCII %lu, an own encoding %lu; %lu with name spaces, %lu damaged), stopped and resumed %lu times, given up %lu; %lu end with an error, %lu of them because they grow too much\n",
		XML_ExpatVersion(), docs, kinds[0], kinds[1] + kinds[2], kinds[3], kinds[4], kinds[5], spaces, damaged, stops, given, errors, limits);
	for (int i = 0; i < 6; i++) if (docs >= 1000 && !kinds[i]) return 1;
	if (docs >= 1000 && (!spaces || !damaged || !stops || !given || !limits || errors == docs)) return 1;
	return 0;
}
