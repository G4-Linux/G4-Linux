/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4tr.h's own test (languages/tests/run.sh makes the locales and the small catalogue it needs). */
#include "../g4tr.h"
#include <math.h>
#include <stdio.h>

static int bad;
#define SAME(got, want) do { g_autofree char *g_ = g_strdup(got); if (strcmp(g_, want)) { bad++; \
	printf("FAIL line %d: \"%s\", not \"%s\"\n", __LINE__, g_, want); } } while (0)
#define SAMEF(got, want) do { char *f_ = got; SAME(f_, want); g_free(f_); } while (0)

int main(void)
{
	static const char *const table[] = {N_("Open")};
	g_autoptr(GTimeZone) z = g_time_zone_new_utc();
	g_autoptr(GDateTime) t = g_date_time_new(z, 2026, 12, 22, 15, 5, 0);
	const char *en = "Open";

	/* English: the same pointer, no catalogue */
	g_setenv("LANG", "en_NZ.UTF-8", TRUE);
	g_setenv("LANGUAGE", "en_NZ:en_GB:en", TRUE);
	g4_tr_init();
	if (_(en) != en || g4_tr_state != 1) bad++, puts("FAIL: English looked something up");
	SAMEF(g_strdup_printf(P_("%d disk", "%d disks", 1), 1), "1 disk");
	SAMEF(g_strdup_printf(P_("%d disk", "%d disks", 0), 0), "0 disks");
	SAME(C_("verb", "Open"), "Open");
	/* New Zealand's dates, to the letter as they were */
	static const struct { G4Date d; const char *was; } nz[] = {{G4_TIME, "%-l:%M %p"}, {G4_DAY, "%-d %B"}, {G4_DAY_SHORT, "%-d %b %Y"},
		{G4_DAY_YEAR, "%-d %B %Y"}, {G4_FULL, "%A, %-d %B %Y"}, {G4_CLOCK, "%a %-d %b  %-l:%M %p"}};
	for (guint i = 0; i < G_N_ELEMENTS(nz); i++)
		SAME(g4_date_pattern(nz[i].d), nz[i].was);
	SAMEF(g4_date(t, G4_DAY_YEAR), "22 December 2026");
	SAMEF(g4_num(1234.56, 1), "1234.6");
	SAMEF(g4_count(999), "999");
	SAMEF(g4_count(1234567), "1,234,567");
	{ char *was = g_format_size(11400000); SAMEF(g4_size(11400000), was); g_free(was); }   /* English: GLib's, to the letter */
	SAMEF(g4_count(-1234), "-1,234");
	if (g4_region_24h()) bad++, puts("FAIL: New Zealand with 24 hours");

	/* German */
	if (!g4_tr_set("de_DE.UTF-8")) { puts("FAIL: no de_DE"); return 1; }
	SAME(_(table[0]), "Öffnen");
	SAME(_("Not in the catalogue"), "Not in the catalogue");
	SAME(_(""), "");
	SAME(C_("adjective", "Open"), "Offen");
	SAME(C_("missing", "Open"), "Open");
	SAMEF(g_strdup_printf(P_("%d disk", "%d disks", 1), 1), "1 Festplatte");
	SAMEF(g_strdup_printf(P_("%d disk", "%d disks", 5), 5), "5 Festplatten");
	SAMEF(g4_date(t, G4_DAY_YEAR), "22. Dezember 2026");
	SAMEF(g4_date(t, G4_TIME), "15:05");
	SAMEF(g4_num(1.5, 1), "1,5");
	SAMEF(g4_num(-0.25, 2), "-0,25");
	SAMEF(g4_num(3, 0), "3");
	SAMEF(g4_count(1234), "1.234");
	{ char *s = g4_size(11400000); if (!g_str_has_prefix(s, "11,4")) { bad++; printf("FAIL: a size in Germany: %s\n", s); } g_free(s); }
	SAMEF(g_strdup_printf("%d", 1234), "1234");
	/* and what's for programs still has points */
	SAMEF(g_strdup_printf("%.2f", 1.5), "1.50");
	if (fabs(strtod("1.5", NULL) - 1.5) > 1e-9) bad++, puts("FAIL: strtod");
	/* (gtk_init does this, after g4_tr_init) */
	setlocale(LC_ALL, "");
	SAMEF(g_strdup_printf("%.2f", 1.5), "1.50");
	SAME(_("Open"), "Öffnen");
	/* English again, and a language that isn't there leaves all as it was */
	if (g4_tr_set("xx_XX.UTF-8")) bad++, puts("FAIL: xx_XX");
	SAME(_("Open"), "Öffnen");
	/* German dates with English words: Germany chosen, English kept */
	g4_tr_set("en_NZ.UTF-8");
	SAME(_("Open"), "Open");
	setlocale(LC_TIME, "de_DE.UTF-8");
	SAMEF(g4_date(t, G4_FULL), "Dienstag, 22. Dezember 2026");
	SAMEF(g4_num(1.5, 1), "1,5");
	printf(bad ? "g4tr.h: %d failed\n" : "g4tr.h: all passed\n", bad);
	return bad != 0;
}
