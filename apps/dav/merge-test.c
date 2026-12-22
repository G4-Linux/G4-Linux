/* SPDX-License-Identifier: GPL-2.0-or-later */
/* merge.c's tests: make -C apps/contacts merge-test && apps/contacts/merge-test */
#include <string.h>
#include "dav.h"

static int passes, fails;
#define CHECK(ok, ...) do { if (ok) passes++; else { fails++; g_print("FAIL %d: ", __LINE__); g_print(__VA_ARGS__); g_print("\n"); } } while (0)

static char *card(const char *body)
{
	g_auto(GStrv) l = g_strsplit(body, "|", -1);
	g_autofree char *b = g_strjoinv("\r\n", l);
	return g_strconcat("BEGIN:VCARD\r\nVERSION:3.0\r\nUID:u1\r\n", b, "\r\nEND:VCARD\r\n", NULL);
}

static char *event(const char *body)
{
	g_auto(GStrv) l = g_strsplit(body, "|", -1);
	g_autofree char *b = g_strjoinv("\r\n", l);
	return g_strconcat("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:x\r\nBEGIN:VEVENT\r\nUID:u1\r\n", b,
			   "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n", NULL);
}

/* has: what must be there once each, "|" between; hasnt: what must not. has NULL: can't be merged. */
static void try(char *(*make)(const char *), const char *what, const char *base, const char *ours, const char *theirs,
		const char *has, const char *hasnt)
{
	for (int way = 0; way < 2; way++) {     /* whoever's is ours, the same comes of it */
		g_autofree char *b = base ? make(base) : NULL, *o = make(way ? theirs : ours), *t = make(way ? ours : theirs);
		g_autofree char *m = dav_merge(b, o, t);
		if (!has) {
			CHECK(!m, "%s: should be two\n%s", what, m);
			continue;
		}
		CHECK(m, "%s: not merged (%d)", what, way);
		if (!m)
			continue;
		g_auto(GStrv) h = g_strsplit(has, "|", -1), n = g_strsplit(hasnt ? hasnt : "", "|", -1);
		for (int i = 0; h[i]; i++) {
			char *p = strstr(m, h[i]);
			CHECK(p && !strstr(p + 1, h[i]), "%s: '%s' once\n%s", what, h[i], m);
		}
		for (int i = 0; n[i]; i++)
			CHECK(!*n[i] || !strstr(m, n[i]), "%s: no '%s'\n%s", what, n[i], m);
		g_autofree char *again = dav_merge(m, m, m);
		CHECK(!g_strcmp0(again, m), "%s: the same again", what);
		/* a sync cut short after writing it, and done again */
		g_autofree char *redo = dav_merge(b, m, t), *redo2 = dav_merge(t, m, t);
		CHECK(redo && redo2 && dav_same(redo, m) && dav_same(redo2, m), "%s: done again\n%s\n%s\n%s", what, m, redo, redo2);
	}
}

int main(void)
{
#define C(...) try(card, __VA_ARGS__)
#define E(...) try(event, __VA_ARGS__)
	const char *c = "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Old";
	C("a phone here, a job there", c, "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|TEL;TYPE=HOME:09 2|EMAIL:a@x.nz|NOTE:Old",
	  "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Old|TITLE:Baker", "021 1|09 2|TITLE:Baker|a@x.nz|NOTE:Old|UID:u1", NULL);
	C("a phone each", c, "N:Rata;Aroha;;;|FN:Aroha Rata|TEL:1|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Old",
	  "N:Rata;Aroha;;;|FN:Aroha Rata|TEL:2|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Old", "TEL:1|TEL:2|021 1", NULL);
	C("the same phone, both added", c, "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|TEL;TYPE=WORK,VOICE:5|EMAIL:a@x.nz|NOTE:Old",
	  "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;type=CELL:021 1|TEL;TYPE=work:5|EMAIL:a@x.nz|NOTE:Old", ":5|021 1", NULL);
	C("one taken away, a note changed", c, "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|NOTE:Old",
	  "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:New", "NOTE:New|021 1", "a@x.nz|Old");
	C("the note, both", c, "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Mine",
	  "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Theirs", NULL, NULL);
	C("first name here, last name there", c, "N:Rata;Ari;;;|FN:Ari Rata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Old",
	  "N:Ngata;Aroha;;;|FN:Aroha Ngata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Old", "N:Ngata;Ari;;;|FN:Ari Ngata", "Aroha|Rata");
	C("the first name, both", c, "N:Rata;Ari;;;|FN:Ari Rata|NOTE:Old", "N:Rata;Aria;;;|FN:Aria Rata|NOTE:Old", NULL, NULL);
	C("labels stay with their lines", "N:R;A;;;|FN:A R|item1.TEL:1|item1.X-ABLabel:Boat",
	  "N:R;A;;;|FN:A R|item1.TEL:1|item1.X-ABLabel:Boat|item2.TEL:2|item2.X-ABLabel:Bach",
	  "N:R;A;;;|FN:A R|item1.TEL:1|item1.X-ABLabel:Boat|item2.TEL:3|item2.X-ABLabel:Shed",
	  "item1.TEL:1\r\nitem1.X-ABLabel:Boat|TEL:2\r\nitem|TEL:3\r\nitem|X-ABLabel:Bach|X-ABLabel:Shed|item3.TEL", NULL);
	C("not known of before, different things", NULL, "N:R;A;;;|FN:A R|TEL:1", "N:R;A;;;|FN:A R|EMAIL:a@x", "TEL:1|EMAIL:a@x", NULL);
	C("not known of before, the same thing", NULL, "N:R;A;;;|FN:A R|NOTE:1", "N:R;A;;;|FN:A R|NOTE:2", NULL, NULL);
	C("only the order and the stamps", c, "FN:Aroha Rata|N:Rata;Aroha|REV:1|NOTE:Old|EMAIL:a@x.nz|TEL;TYPE=CELL:021 1",
	  "N:Rata;Aroha;;;|FN:Aroha Rata|TEL;TYPE=CELL:021 1|EMAIL:a@x.nz|NOTE:Old|REV:2", "NOTE:Old|021 1|REV:", NULL);

	const char *e = "DTSTART:20270301T090000|DTEND:20270301T100000|SUMMARY:Dentist|SEQUENCE:1";
	E("moved here, a place there", e, "DTSTART:20270302T090000|DTEND:20270302T100000|SUMMARY:Dentist|SEQUENCE:2",
	  "DTSTART:20270301T090000|DTEND:20270301T100000|SUMMARY:Dentist|LOCATION:Queen St|SEQUENCE:4", "20270302T090000|20270302T100000|Queen St|SEQUENCE:4", "20270301");
	E("moved, both", e, "DTSTART:20270302T090000|DTEND:20270302T100000|SUMMARY:Dentist", "DTSTART:20270303T090000|DTEND:20270303T100000|SUMMARY:Dentist", NULL, NULL);
	E("start here, end there", e, "DTSTART:20270301T093000|DTEND:20270301T100000|SUMMARY:Dentist", "DTSTART:20270301T090000|DTEND:20270301T091500|SUMMARY:Dentist", NULL, NULL);
	E("an alarm each", e, "DTSTART:20270301T090000|DTEND:20270301T100000|SUMMARY:Dentist|BEGIN:VALARM|ACTION:DISPLAY|TRIGGER:-PT5M|END:VALARM",
	  "DTSTART:20270301T090000|DTEND:20270301T100000|SUMMARY:Dentist|BEGIN:VALARM|ACTION:DISPLAY|TRIGGER:-PT1H|END:VALARM", "-PT5M|-PT1H", NULL);
	const char *w = "DTSTART:20270301T090000|RRULE:FREQ=WEEKLY|SUMMARY:Choir";
	E("a day out each", w, "DTSTART:20270301T090000|RRULE:FREQ=WEEKLY|EXDATE:20270308T090000|SUMMARY:Choir",
	  "DTSTART:20270301T090000|RRULE:FREQ=WEEKLY|EXDATE:20270315T090000|SUMMARY:Choir", "20270308|20270315", NULL);
	E("moved here, a day out there", w, "DTSTART:20270302T090000|RRULE:FREQ=WEEKLY|SUMMARY:Choir",
	  "DTSTART:20270301T090000|RRULE:FREQ=WEEKLY|EXDATE:20270315T090000|SUMMARY:Choir", NULL, NULL);
	E("moved and a day out there, renamed here", w, "DTSTART:20270301T090000|RRULE:FREQ=WEEKLY|SUMMARY:Singing",
	  "DTSTART:20270302T090000|RRULE:FREQ=WEEKLY|EXDATE:20270316T090000|SUMMARY:Choir", "Singing|20270302|20270316", "Choir");
	E("one day renamed here, all of them there", w,
	  "DTSTART:20270301T090000|RRULE:FREQ=WEEKLY|SUMMARY:Choir|END:VEVENT|BEGIN:VEVENT|UID:u1|RECURRENCE-ID:20270308T090000|DTSTART:20270308T090000|SUMMARY:Concert",
	  "DTSTART:20270301T090000|RRULE:FREQ=WEEKLY|SUMMARY:Singing", "Concert|Singing|RECURRENCE-ID", "Choir");

	g_autofree char *big = g_strnfill(4000, 'x'), *l1 = g_strconcat("N:R;A;;;|FN:A R|NOTE:\xc4\x81", big, "\xc4\x81|TEL:1", NULL);
	C("long lines, folded", "N:R;A;;;|FN:A R", l1, "N:R;A;;;|FN:A R|TITLE:T", "TITLE:T|TEL:1", NULL);

	g_autofree char *cc = card("N:Rata;Aroha;;;|FN:Aroha Rata|NOTE:Mine"), *c2 = dav_second_copy(cc, "NEW");
	CHECK(c2 && strstr(c2, "UID:NEW\r\n") && strstr(c2, "N:Rata (other version);Aroha;;;\r\n") && strstr(c2, "FN:Aroha Rata (other version)\r\n") &&
	      strstr(c2, "NOTE:Mine") && !strstr(c2, "u1"), "a second card: %s", c2);
	g_autofree char *ee = event("DTSTART:20270301T090000|SUMMARY:Tea\\, cake|ORGANIZER:mailto:a@x|ATTENDEE:mailto:b@x"), *e2 = dav_second_copy(ee, "NEW");
	CHECK(e2 && strstr(e2, "UID:NEW\r\n") && strstr(e2, "SUMMARY:Tea\\, cake (other version)\r\n") && !strstr(e2, "mailto"), "a second event: %s", e2);
	g_autofree char *ti = dav_item_title(ee), *t0 = dav_item_title("rubbish");
	CHECK(!strcmp(ti, "Tea, cake") && !strcmp(t0, "Untitled"), "titles: %s, %s", ti, t0);
	{
		g_autofree char *x = card("N:R;A;;;|FN:A R|TEL;TYPE=CELL:1|NOTE:n"), *y = card("NOTE:n|TEL;type=cell:1|REV:3|FN:A R|N:R;A"),
			   *z = card("N:R;A;;;|FN:A R|TEL;TYPE=CELL:1|NOTE:m");
		CHECK(dav_same(x, y) && !dav_same(x, z) && !dav_same(x, "") && dav_same("", ""), "the same, in other words");
	}
	/* what isn't a card or an event isn't merged, and nothing falls over */
	const char *bad[] = {"", "BEGIN:VCARD", "END:VCARD\r\n", "BEGIN:VCARD\r\nN\r\nEND:VCARD\r\n", ":\r\n", "BEGIN:VCARD\r\nEND:VEVENT\r\n", ";:\"\r\n"};
	for (guint i = 0; i < G_N_ELEMENTS(bad); i++) {
		g_autofree char *m = dav_merge(cc, bad[i], cc), *m2 = dav_merge(cc, cc, bad[i]), *s = dav_second_copy(bad[i], "x");
		CHECK(!m && !m2 && !s, "bad %u", i);
	}
	/* any cut-off or damaged text: no crash (run with the sanitizers) */
	for (gsize n = 0; n < strlen(ee); n++) {
		g_autofree char *cut = g_strndup(ee, n), *dam = g_strdup(ee);
		dam[n] = ";:\n\"\\."[n % 6];
		g_free(dav_merge(ee, cut, ee));
		g_free(dav_merge(ee, dam, ee));
		g_free(dav_merge(dam, ee, dam));
		g_free(dav_second_copy(dam, "x"));
	}
	/* what no program should write, but a server can send */
	C("a mark in quotes", "TEL:0", "TEL:0|TEL;TYPE=\"A;X=B\":1", "TEL:0|TEL;TYPE=\"A;X=B\":2", "\"A;X=B\":1|\"A;X=B\":2", NULL);
	g_autofree char *odd = card("\"a.b\":1"), *plain = card("FN:x");
	CHECK(!dav_merge(plain, odd, odd), "a name in quotes isn't merged");
	GString *deep = g_string_new("");
	for (int i = 0; i < 20000; i++)
		g_string_append(deep, "BEGIN:A\n");
	for (int i = 0; i < 20000; i++)
		g_string_append(deep, "END:A\n");
	CHECK(!dav_merge(deep->str, deep->str, deep->str), "parts within parts without end aren't merged");
	g_string_free(deep, TRUE);
	g_print("merge: %d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}
