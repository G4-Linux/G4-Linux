// SPDX-License-Identifier: GPL-2.0-or-later
// What the card's fields make of a date and an address, in each region: every day of a leap year as Contacts itself writes it, dates as
// they're typed there, and the country that a new address starts with. The card's own code is included. By contacts-card.sh.
#include "../../apps/contacts/card.c"

static int passed, failed;
static void check(gboolean good, const char *what)
{
	good ? passed++ : failed++;
	if (!good)
		g_print("FAIL %s: %s\n", setlocale(LC_TIME, NULL), what);
}

static void typed(const char *text, const char *date)
{
	g_autofree char *b = parse_bday(text), *what = g_strdup_printf("“%s” is %s, not %s", text, date ? date : "no date", b ? b : "no date");
	check(!g_strcmp0(b, date), what);
}

int main(void)
{
	gboolean screen = gtk_init_check(NULL, NULL);
	frows = g_ptr_array_new();
	/* (those that Setup Assistant offers) */
	static const struct { const char *locale, *country; } regions[] = {
		{"en_NZ", "New Zealand"}, {"en_AU", "Australia"}, {"en_GB", "United Kingdom"}, {"en_IE", "Ireland"}, {"en_US", "United States"},
		{"en_CA", "Canada"}, {"en_ZA", "South Africa"}, {"en_SG", "Singapore"}, {"de_DE", "Deutschland"}, {"de_AT", "Österreich"},
		{"de_CH", "Schweiz"}, {"fr_FR", "France"}, {"fr_BE", "Belgique"}, {"fr_CH", "Suisse"}, {"es_ES", "España"}, {"it_IT", "Italia"},
		{"it_CH", "Svizzera"}, {"nl_NL", "Nederland"}, {"nl_BE", "België"}, {"pt_PT", "Portugal"}, {"ja_JP", "日本"}};
	for (guint i = 0; i < G_N_ELEMENTS(regions); i++) {
		g_autofree char *locale = g_strconcat(regions[i].locale, ".UTF-8", NULL);
		if (!setlocale(LC_ALL, locale)) {
			g_print("NOT TESTED: %s isn't here\n", locale);
			continue;
		}
		int wrong = 0;
		g_autofree char *first = NULL;
		for (GDate d = {0}, *p = (g_date_set_dmy(&d, 1, 1, 2000), &d); g_date_get_year(p) == 2000; g_date_add_days(p, 1))
			for (int year = 0; year < 2; year++) {
				g_autofree char *b = year ? g_strdup_printf("2000-%02d-%02d", g_date_get_month(p), g_date_get_day(p))
							  : g_strdup_printf("--%02d-%02d", g_date_get_month(p), g_date_get_day(p));
				g_autofree char *words = bday_words(b), *again = parse_bday(words);
				if (g_strcmp0(b, again) && !wrong++)
					first = g_strdup_printf("%s, written “%s”, is read as %s", b, words, again ? again : "no date");
			}
		g_autofree char *what = g_strdup_printf("%d of 732 dates aren't read as they were written; %s", wrong, first);
		check(!wrong, what);
		gboolean month = g_str_has_prefix(locale, "en_US") || g_str_has_prefix(locale, "ja");
		typed("3/4/1980", month ? "1980-03-04" : "1980-04-03");
		typed(month ? "5/17" : "17/5", "--05-17");
		typed(month ? "5.17.1990" : "17.5.1990", "1990-05-17");
		typed("1990-05-17", "1990-05-17");
		typed("29/2", month ? NULL : "--02-29");
		typed(month ? "2/30/1990" : "30/2/1990", NULL);
		typed(month ? "5/257/1990" : "257/5/1990", NULL);
		typed("257 May 1990", NULL);
		const char *country = screen ? gtk_entry_get_text(GTK_ENTRY(add_frow(F_ADDRESS, NULL)->country)) : NULL;
		if (screen)
			check(!strcmp(country, regions[i].country), "a new address's country");
	}
	g_print("%sfields of a card: %d passed, %d failed\n", screen ? "" : "NOT TESTED: addresses (no screen)\n", passed, failed);
	return failed != 0;
}
