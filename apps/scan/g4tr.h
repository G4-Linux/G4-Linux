/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4tr.h: a program's words in the person's language, and its numbers and dates as their region writes them.
 * The same file in each program that has it (languages/g4tr.h is the first; docs/languages.md tells the rest).
 *
 *   g4_tr_init();                          first in main, before gtk_init (g4menu.h does it for a program that hasn't)
 *   _("Open")                              the words, translated; in English, the same pointer, and no search
 *   N_("Open")                             in a table: marked for the translators, translated where it's shown, _(t->name)
 *   C_("verb", "Open")                     the same English for two meanings: what the translators are told
 *   P_("%d disk", "%d disks", n)           as many as n; languages have one form, two or more
 *   g_autofree char *s = g4_num(1.5, 1);   "1.5", or "1,5" in Germany
 *   g_autofree char *c = g4_count(1234);   "1,234", or "1.234" in Germany (printf's %'d has no separators here)
 *   g_autofree char *z = g4_size(11400000);   "11.4 MB", or "11,4 MB" in Germany (never g_format_size)
 *   g_autofree char *d = g4_date(t, G4_DAY_YEAR);   "22 December 2026", "22. Dezember 2026"
 *
 * Whole sentences only, never pieces put together: the order of the words is the translator's ("%2$s ... %1$s").
 *
 * The C library's gettext reads one file for the whole system, /usr/share/locale/LANGUAGE/LC_MESSAGES/g4linux.mo
 * (g4linux/languages). Text for programs (a settings file, CSS, a command) is never marked, and numbers in it always
 * have a full stop: LC_NUMERIC is C inside our programs, and g4_num is for the eye alone. The environment is left as
 * the person's: AbiWord and Gnumeric, started from ours, write 1,5 in Germany. */
#ifndef G4TR_H
#define G4TR_H
#include <libintl.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if __has_include(<glib.h>)   /* (a program without GLib has all but g4_date) */
#include <glib.h>
#define G4TR_GLIB 1
#endif

#define G4TR_MAY __attribute__((unused)) static
#define G4TR_FORMAT(n) __attribute__((format_arg(n)))

#define G4TR_DOMAIN "g4linux"

/* 0: g4_tr_init hasn't run; 1: English, nothing to look up; 2: another language. (Weak: one for the whole program.) */
__attribute__((weak)) int g4_tr_state;

G4TR_FORMAT(1) G4TR_MAY inline const char *g4_tr(const char *s)
{
	return g4_tr_state == 2 && s && *s ? dgettext(G4TR_DOMAIN, s) : s;
}

G4TR_FORMAT(2) G4TR_MAY inline const char *g4_tr_ctx(const char *both, const char *s)
{
	if (g4_tr_state != 2)
		return s;
	const char *t = dgettext(G4TR_DOMAIN, both);
	return t == both ? s : t;
}

G4TR_FORMAT(1) G4TR_FORMAT(2) G4TR_MAY inline const char *g4_tr_n(const char *one, const char *many, unsigned long n)
{
	return g4_tr_state == 2 ? dngettext(G4TR_DOMAIN, one, many, n) : n == 1 ? one : many;
}

#define _(s) g4_tr(s)
#define N_(s) s
#define C_(ctx, s) g4_tr_ctx(ctx "\004" s, s)
#define P_(one, many, n) g4_tr_n(one, many, n)

/* GTK's, if the program has it (gtk_disable_setlocale, gdk_display_get_default) */
extern void g4tr_gtk_keep(void) __asm__("gtk_disable_setlocale") __attribute__((weak));
extern void *g4tr_gdk_display(void) __asm__("gdk_display_get_default") __attribute__((weak));

/* A program that sets the locale itself keeps the full stop too. */
G4TR_MAY char *g4_setlocale(int what, const char *locale)
{
	char *now = setlocale(what, locale);
	if (!now || !locale || (what != LC_ALL && what != LC_NUMERIC))
		return now;
	setlocale(LC_NUMERIC, "C");
	return setlocale(what, NULL);
}

/* After the locale has been set: which language is it? */
G4TR_MAY void g4_tr_look(void)
{
	const char *l = setlocale(LC_MESSAGES, NULL), *first = getenv("LANGUAGE");
	int c = !l || !strcmp(l, "C") || !strcmp(l, "POSIX") || !strncmp(l, "C.", 2);
	if (!c && first && *first)
		l = first;
	g4_tr_state = c || (l[0] == 'e' && l[1] == 'n' && (!l[2] || strchr("_.:@", l[2]))) ? 1 : 2;
	if (g4_tr_state == 2) {
		extern char *secure_getenv(const char *);         /* (declared only with _GNU_SOURCE) */
		const char *dir = secure_getenv("G4_LOCALEDIR");   /* (the tests') */
		bindtextdomain(G4TR_DOMAIN, dir ? dir : "/usr/share/locale");
		bind_textdomain_codeset(G4TR_DOMAIN, "UTF-8");
	}
}

G4TR_MAY void g4_tr_init(void)
{
	if (g4_tr_state)
		return;
	/* (a locale that isn't compiled on this Mac: English, but still UTF-8) */
	if (!setlocale(LC_ALL, ""))
		setlocale(LC_CTYPE, "C.UTF-8");
	setlocale(LC_NUMERIC, "C");
	/* gtk_init would set the locale again: it's told not to, unless it has already. */
	if (g4tr_gtk_keep && !(g4tr_gdk_display && g4tr_gdk_display()))
		g4tr_gtk_keep();
	g4_tr_look();
}

/* Another language from now on, in this program and those it starts ("de_DE.UTF-8"): the installer's and the Setup
 * Assistant's first question. 0: it isn't compiled on this Mac, and nothing has changed. */
G4TR_MAY int g4_tr_set(const char *locale)
{
	const char *now = setlocale(LC_ALL, NULL);
	char *was = strdup(now ? now : "C"), base[40], chain[96];
	int ok = was && strlen(locale) < sizeof base && setlocale(LC_ALL, locale);
	if (!ok) {
		if (was)
			setlocale(LC_ALL, was);
		free(was);
		return 0;
	}
	free(was);
	setlocale(LC_NUMERIC, "C");
	setlocale(LC_COLLATE, "C.UTF-8");
	snprintf(base, sizeof base, "%.*s", (int)strcspn(locale, "."), locale);
	int lang = (int)strcspn(base, "_");
	if (lang == 2 && !strncmp(base, "en", 2))
		snprintf(chain, sizeof chain, "%s:en_GB:en", base);
	else
		snprintf(chain, sizeof chain, "%s:%.*s", base, lang, base);
	setenv("LANG", locale, 1);
	setenv("LANGUAGE", chain, 1);
	setenv("LC_COLLATE", "C.UTF-8", 1);
	static const char *const of_region[] = {"LC_ALL", "LC_MESSAGES", "LC_CTYPE", "LC_TIME", "LC_MONETARY", "LC_NUMERIC", "LC_PAPER", "LC_MEASUREMENT"};
	for (size_t i = 0; i < sizeof of_region / sizeof *of_region; i++)
		unsetenv(of_region[i]);
	/* (what the C library remembers of the language before goes, too) */
	extern int _nl_msg_cat_cntr;
	++_nl_msg_cat_cntr;
	g4_tr_look();
	return 1;
}

/* ---- Numbers ---- */

/* The region's decimal sign: that of the locale that writes the dates (LC_TIME), since LC_NUMERIC is always C. */
G4TR_MAY const char *g4_decimal(void)
{
	static char sign[8], of[64];
	const char *l = setlocale(LC_TIME, NULL);
	if (!l || (*sign && !strncmp(of, l, sizeof of - 1)))
		return *sign ? sign : ".";
	snprintf(of, sizeof of, "%s", l);
	strcpy(sign, ".");
	locale_t n = newlocale(LC_NUMERIC_MASK, l, (locale_t)0);
	if (n) {
		locale_t before = uselocale(n);
		const char *d = localeconv()->decimal_point;
		if (d && *d)
			snprintf(sign, sizeof sign, "%s", d);
		uselocale(before);
		freelocale(n);
	}
	return sign;
}

/* v with that many decimals, for the eye: free it (g_autofree will do) */
G4TR_MAY char *g4_num(double v, int decimals)
{
	char b[400], *out;
	snprintf(b, sizeof b, "%.*f", decimals < 0 ? 0 : decimals > 20 ? 20 : decimals, v);
	char *dot = strpbrk(b, ".,");
	const char *sign = g4_decimal();
	size_t n = strlen(b) + strlen(sign) + 1;
	if (!(out = malloc(n)))
		abort();
	if (dot)
		*dot = 0;
	snprintf(out, n, "%s%s%s", b, dot ? sign : "", dot ? dot + 1 : "");
	return out;
}

/* A whole number with the region's thousands separators, for the eye; free it */
G4TR_MAY char *g4_count(long long n)
{
	char b[80], *out;
	const char *l = setlocale(LC_TIME, NULL);
	locale_t region = l ? newlocale(LC_NUMERIC_MASK, l, (locale_t)0) : (locale_t)0, was = (locale_t)0;
	if (region)
		was = uselocale(region);
	snprintf(b, sizeof b, "%'lld", n);
	if (region) {
		uselocale(was);
		freelocale(region);
	}
	if (!(out = strdup(b)))
		abort();
	return out;
}

#ifdef G4TR_GLIB
/* A file's size, "11.4 MB", as GLib words it but with the region's decimal point, for the eye; free it */
G4TR_MAY char *g4_size(guint64 bytes)
{
	char *s = g_format_size(bytes);
	const char *sign = g4_decimal();
	/* (GLib writes "999 bytes", then "1.0 kB", and never groups thousands here: a sign between two figures is the
	 * decimal one. Any other belongs to the unit.) */
	for (char *c = s; *c && !sign[1]; c++)
		if ((*c == '.' || *c == ',') && c > s && g_ascii_isdigit(c[-1]) && g_ascii_isdigit(c[1])) {
			*c = *sign;
			break;
		}
	return s;
}
#endif

/* ---- Dates and times ---- */

typedef enum {
	G4_TIME,        /* 3:05 PM          15:05            */
	G4_DAY,         /* 22 December      22. Dezember     */
	G4_DAY_SHORT,   /* 22 Dec 2026      22. Dez 2026     */
	G4_DAY_YEAR,    /* 22 December 2026                  */
	G4_FULL,        /* Tuesday, 22 December 2026         */
	G4_CLOCK,       /* Tue 22 Dec  3:05 PM               */
} G4Date;

/* The pattern for the region (LC_TIME's), for g_date_time_format or strftime. The month's and the day's names come
 * from the same locale, so the two always agree, whatever language the words around them are in. */
G4TR_MAY const char *g4_date_pattern(G4Date d)
{
	static const struct { const char *of; const char *p[6]; } known[] = {
		/* (the first that fits; English with the day first, as New Zealand writes it, is the last) */
		{"en_US", {"%-l:%M %p", "%B %-d", "%b %-d, %Y", "%B %-d, %Y", "%A, %B %-d, %Y", "%a %b %-d  %-l:%M %p"}},
		{"en_GB", {"%H:%M", "%-d %B", "%-d %b %Y", "%-d %B %Y", "%A, %-d %B %Y", "%a %-d %b  %H:%M"}},
		{"en_IE", {"%H:%M", "%-d %B", "%-d %b %Y", "%-d %B %Y", "%A, %-d %B %Y", "%a %-d %b  %H:%M"}},
		{"de", {"%H:%M", "%-d. %B", "%-d. %b %Y", "%-d. %B %Y", "%A, %-d. %B %Y", "%a %-d. %b  %H:%M"}},
		{"fr", {"%H:%M", "%-d %B", "%-d %b %Y", "%-d %B %Y", "%A %-d %B %Y", "%a %-d %b  %H:%M"}},
		{"es", {"%H:%M", "%-d de %B", "%-d %b %Y", "%-d de %B de %Y", "%A, %-d de %B de %Y", "%a %-d %b  %H:%M"}},
		{"pt", {"%H:%M", "%-d de %B", "%-d %b %Y", "%-d de %B de %Y", "%A, %-d de %B de %Y", "%a %-d %b  %H:%M"}},
		{"it", {"%H:%M", "%-d %B", "%-d %b %Y", "%-d %B %Y", "%A %-d %B %Y", "%a %-d %b  %H:%M"}},
		{"nl", {"%H:%M", "%-d %B", "%-d %b %Y", "%-d %B %Y", "%A %-d %B %Y", "%a %-d %b  %H:%M"}},
		{"ja", {"%H:%M", "%-m月%-d日", "%Y年%-m月%-d日", "%Y年%-m月%-d日", "%Y年%-m月%-d日 %A", "%-m月%-d日(%a)  %H:%M"}},
		{"", {"%-l:%M %p", "%-d %B", "%-d %b %Y", "%-d %B %Y", "%A, %-d %B %Y", "%a %-d %b  %-l:%M %p"}},
	};
	const char *l = setlocale(LC_TIME, NULL);
	size_t i = 0;
	while (i < sizeof known / sizeof *known - 1 && strncmp(l ? l : "", known[i].of, strlen(known[i].of)))
		i++;
	return known[i].p[d];
}

#ifdef G4TR_GLIB
G4TR_MAY char *g4_date(GDateTime *t, G4Date d)
{
	return t ? g_date_time_format(t, g4_date_pattern(d)) : NULL;
}
#endif

/* Does the region write 15:05, not 3:05 PM? */
G4TR_MAY int g4_region_24h(void)
{
	return strstr(g4_date_pattern(G4_TIME), "%H") != NULL;
}

#define setlocale(what, locale) g4_setlocale((what), (locale))

#endif
