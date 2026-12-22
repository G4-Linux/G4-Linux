/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The spell checker's tests: the list and its guesses, then a text view typed into (this needs a display).
 *   G4_WORDS=words ./spell-test            spell-test --words: words from stdin, "1 word" or "0 word" each
 *   spell-test --time: how long a word takes, right and wrong, and a menu's guesses */
#include "spell.h"
#include <glib/gstdio.h>
#include <time.h>

static int passes, fails;
#define CHECK(ok, ...) do { if (ok) passes++; else { fails++; g_print("FAIL %s:%d: ", __FILE__, __LINE__); \
	g_print(__VA_ARGS__); g_print("\n"); } } while (0)

static void language(const char *l)
{
	g_setenv("G4_SPELL_LANG", l, TRUE);
	spell_list.langs = spell_langs();
}

static void words(void)
{
	static const char *const right[] = {"the", "The", "THE", "a", "colour", "organise", "travelled", "don't", "don’t", "can't", "Auckland", "Kiwi", "Kiwi's",
		"kids'", "whānau", "whanau", "Whānau", "Aotearoa", "Māori", "marae", "jandals", "Taupō", "Taupo", "half-finished", "email", "WiFi", "iPhone",
		"unhappily", "2pm", "NZQA", "x", "ute", "pavlova", "wha\xcc\x84nau", "Привет", "naïve", "café", NULL};
	static const char *const wrong[] = {"teh", "thier", "recieve", "occured", "wich", "goverment", "freind", "publically", "grammer", "liason", "prefered",
		"refering", "truely", "alot", "color", "auckland", "dont", "half-finised", "Thier", "seperate", "definately", "untill", NULL};
	language("en_NZ.UTF-8");
	for (int i = 0; right[i]; i++)
		CHECK(spell_right(right[i]), "%s is right", right[i]);
	for (int i = 0; wrong[i]; i++)
		CHECK(!spell_right(wrong[i]), "%s is wrong", wrong[i]);
	language("en_US.UTF-8");
	CHECK(spell_right("color") && !spell_right("colour") && !spell_right("whanau"), "American");
	language("en_GB.UTF-8");
	CHECK(spell_right("colour") && !spell_right("color"), "British");
	CHECK(!(spell_langs() & SPELL_NZ), "only New Zealand has its list");
	g_setenv("G4_SPELL_LANG", "fr_FR.UTF-8", TRUE);
	CHECK(!spell_langs(), "no list for French: nothing's checked");

	language("en_NZ.UTF-8");
	static const char *const meant[][2] = {{"teh", "the"}, {"thier", "their"}, {"recieve", "receive"}, {"occured", "occurred"}, {"goverment", "government"},
		{"freind", "friend"}, {"seperate", "separate"}, {"definately", "definitely"}, {"alot", "a lot"}, {"untill", "until"}, {"auckland", "Auckland"},
		{"Thier", "Their"}, {"dont", "don't"}, {"grammer", "grammar"}, {"wich", "which"}, {"truely", "truly"}, {"tommorow", "tomorrow"},
		{"accomodate", "accommodate"}, {"becuase", "because"}, {"whanua", "whanau"}, {"jandels", "jandals"}, {"neccessary", "necessary"}};
	int first = 0;
	for (guint i = 0; i < G_N_ELEMENTS(meant); i++) {
		g_autoptr(GPtrArray) g = spell_guesses(meant[i][0]);
		gboolean in = FALSE;
		g_autoptr(GString) all = g_string_new("");
		for (guint j = 0; j < g->len; j++) {
			in |= !strcmp(g->pdata[j], meant[i][1]);
			g_string_append_printf(all, " %s", (char *)g->pdata[j]);
		}
		first += g->len && !strcmp(g->pdata[0], meant[i][1]);
		CHECK(in, "%s: %s is offered (%s)", meant[i][0], meant[i][1], all->str);
	}
	g_print("the first guess is right for %d of %d\n", first, (int)G_N_ELEMENTS(meant));
	CHECK(first >= 17, "the likeliest comes first");
}

/* ---- Typing ---- */

static GtkTextBuffer *buf;
static GtkTextView *view;

static int cpu_us(void)
{
	struct timespec t;
	clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
	return (int)(t.tv_sec * 1000000 + t.tv_nsec / 1000);
}

static void turn(void)
{
	while (g_main_context_iteration(NULL, FALSE))
		;
}

static void type(const char *t)
{
	for (; *t; t = g_utf8_next_char(t))
		gtk_text_buffer_insert_interactive_at_cursor(buf, t, (int)(g_utf8_next_char(t) - t), TRUE);
}

/* The words with a line under them, "one,two". */
static const char *lines(void)
{
	static char *out;
	GString *s = g_string_new("");
	GtkTextIter a, b;
	GtkTextTag *tag = spell_of(view)->tag;
	gtk_text_buffer_get_start_iter(buf, &a);
	while (gtk_text_iter_starts_tag(&a, tag) || (gtk_text_iter_forward_to_tag_toggle(&a, tag) && gtk_text_iter_starts_tag(&a, tag))) {
		b = a;
		gtk_text_iter_forward_to_tag_toggle(&b, tag);
		g_autofree char *w = gtk_text_iter_get_slice(&a, &b);
		g_string_append_printf(s, "%s%s", s->len ? "," : "", w);
		a = b;
	}
	g_free(out);
	return out = g_string_free(s, FALSE);
}
#define LINES(want, ...) do { const char *l_ = lines(); g_autofree char *m_ = g_strdup_printf(__VA_ARGS__); \
	CHECK(!strcmp(l_, want), "%s: [%s], not [%s]", m_, want, l_); } while (0)

static void go(int at)
{
	GtkTextIter i;
	gtk_text_buffer_get_iter_at_offset(buf, &i, at);
	gtk_text_buffer_place_cursor(buf, &i);
}

static void fresh(void)
{
	gtk_text_buffer_set_text(buf, "", -1);
	turn();
}

static GPtrArray *menu_items(GtkWidget *menu)
{
	GPtrArray *a = g_ptr_array_new();
	g_autoptr(GList) l = gtk_container_get_children(GTK_CONTAINER(menu));
	for (GList *i = l; i; i = i->next)
		g_ptr_array_add(a, i->data);
	return a;
}

static void typing(void)
{
	GtkWidget *w = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	view = GTK_TEXT_VIEW(gtk_text_view_new());
	buf = gtk_text_view_get_buffer(view);
	gtk_container_add(GTK_CONTAINER(w), GTK_WIDGET(view));
	gtk_text_buffer_set_text(buf, "olld wrods", -1);
	spell_attach(view);
	gtk_widget_show_all(w);
	turn();
	LINES("", "what's there already is left alone");
	spell_check_all(view);
	turn();
	LINES("olld,wrods", "until it's asked for");

	fresh();
	type("I saw teh");
	LINES("", "not while it's being typed");
	type(" ");
	LINES("teh", "once it's finished");
	type("cat. Thier");
	go(0);
	LINES("teh,Thier", "somewhere else: finished");
	go(9);
	type("m");
	LINES("Thier", "changed: not until it's finished");
	type(" ");
	LINES("tehm,Thier", "finished again");

	fresh();
	type("helllo there");
	GtkTextIter a, b;
	gtk_text_buffer_get_iter_at_offset(buf, &a, 2);
	gtk_text_buffer_get_iter_at_offset(buf, &b, 3);
	go(2);
	LINES("helllo", "wrong");
	gtk_text_buffer_delete(buf, &a, &b);
	go(12 - 1);
	LINES("", "put right by taking a letter out");
	go(3);
	type(" ");
	LINES("hel", "a word cut in two: both looked at");

	fresh();
	type("mail me at jsoe@exmaple.com or see g4linux.com/downlods and ~/Documnts/ntoes.txt then #hashtagg ");
	LINES("", "addresses, files and tags aren't words");
	fresh();
	gtk_text_buffer_insert_at_cursor(buf, "Pasted txet with won mistaek, and \"quotted\" ones", -1);
	LINES("", "pasted: when there's time");
	turn();
	LINES("txet,mistaek,quotted", "and then it's checked");

	/* a long one, a little at a time (the time is the processor's; and what GTK takes for it anyway) */
	GString *l = g_string_new("");
	for (int i = 0; i < 20000; i++)
		g_string_append(l, i % 100 == 99 ? "wrod " : i % 20 == 19 ? "word\n" : "word ");
	int took[2];
	for (int with = 0; with < 2; with++) {
		fresh();
		spell_choice = with;
		int worst = 0, all = 0;
		gtk_text_buffer_insert_at_cursor(buf, l->str, -1);
		do {
			int t = cpu_us();
			g_main_context_iteration(NULL, FALSE);
			t = cpu_us() - t;
			worst = MAX(worst, t);
			all += t;
		} while (g_main_context_pending(NULL));
		took[with] = all / 1000;
		g_print("20,000 words pasted, %s: %d ms, %d ms at a time at most\n", with ? "checked" : "not checked", took[with], worst / 1000);
	}
	g_auto(GStrv) v = g_strsplit(lines(), ",", -1);
	CHECK(g_strv_length(v) == 200, "20,000 words pasted: %u found", g_strv_length(v));
	g_string_free(l, TRUE);

	/* the menu */
	fresh();
	type("a freind came ");
	go(4);
	GtkWidget *menu = gtk_menu_new();
	g_object_ref_sink(menu);
	g_signal_emit_by_name(view, "populate-popup", menu);
	g_autoptr(GPtrArray) items = menu_items(menu);
	CHECK(items->len > 6 && GTK_IS_CHECK_MENU_ITEM(items->pdata[items->len - 1]), "a choice to turn it off, last");
	CHECK(items->len > 4 && !strcmp(gtk_menu_item_get_label(items->pdata[0]), "friend"), "friend, first in the menu");
	if (items->len)
		gtk_menu_item_activate(items->pdata[0]);
	gtk_text_buffer_get_bounds(buf, &a, &b);
	g_autofree char *now = gtk_text_buffer_get_text(buf, &a, &b, FALSE);
	CHECK(!strcmp(now, "a friend came "), "chosen: %s", now);
	LINES("", "and the line's gone");
	g_object_unref(menu);

	fresh();
	type("the zorgle and the zorgle ");
	LINES("zorgle,zorgle", "not a word");
	go(6);
	menu = g_object_ref_sink(gtk_menu_new());
	g_signal_emit_by_name(view, "populate-popup", menu);
	g_autoptr(GPtrArray) more = menu_items(menu);
	for (guint i = 0; i < more->len; i++)
		if (g_object_get_data(more->pdata[i], "learn"))
			gtk_menu_item_activate(more->pdata[i]);
	turn();
	LINES("", "learnt: both lines go");
	g_autofree char *own = spell_own_path(), *t = NULL;
	CHECK(g_file_get_contents(own, &t, NULL, NULL) && !strcmp(t, "zorgle\n"), "and it's kept");
	g_object_unref(menu);

	fresh();
	type("one wrnog two wrnog three ");
	go(0);
	CHECK(spell_next(view), "the next one");
	gtk_text_buffer_get_selection_bounds(buf, &a, &b);
	int first = gtk_text_iter_get_offset(&a);
	CHECK(spell_next(view), "and the next");
	gtk_text_buffer_get_selection_bounds(buf, &a, &b);
	CHECK(first == 4 && gtk_text_iter_get_offset(&a) == 14, "at %d, then %d", first, gtk_text_iter_get_offset(&a));
	CHECK(spell_next(view), "round to the first");
	gtk_text_buffer_get_selection_bounds(buf, &a, &b);
	CHECK(gtk_text_iter_get_offset(&a) == 4, "round again");

	GtkTextBuffer *old = buf;
	buf = gtk_text_buffer_new(NULL);
	gtk_text_buffer_set_text(buf, "anothr one", -1);
	gtk_text_view_set_buffer(view, buf);
	g_object_unref(buf);
	turn();
	LINES("", "another buffer: left alone");
	go(10);
	type(" wrnog ");
	LINES("wrnog", "and typed in");
	(void)old;
	spell_quiet(view, TRUE);
	gtk_text_buffer_set_text(buf, "opnned", -1);
	spell_quiet(view, FALSE);
	turn();
	LINES("", "opened, not typed: left alone");
	go(6);
	type(" wrnog ");

	spell_set_on(FALSE);
	LINES("", "turned off: no lines");
	type(" wrnog ");
	LINES("", "and none come");
	spell_set_on(TRUE);
	turn();
	CHECK(*lines(), "on again");
	gtk_widget_destroy(w);
	turn();
}

/* The menu of somebody with that language: how many lines are ours. (A program of its own: the language is asked once.) */
static int menu_lines(void)
{
	GtkWidget *v = g_object_ref_sink(gtk_text_view_new()), *menu = g_object_ref_sink(gtk_menu_new());
	spell_attach(GTK_TEXT_VIEW(v));
	g_signal_emit_by_name(v, "populate-popup", menu);
	g_autoptr(GPtrArray) items = menu_items(menu);
	return (int)items->len;
}

static void languages(const char *self)
{
	static const struct { const char *language, *lang; gboolean checked; } who[] = {
		{"fr_FR.UTF-8:fr", "fr_FR.UTF-8", FALSE}, {"de", "en_NZ.UTF-8", FALSE}, {"", "mi_NZ.UTF-8", FALSE},
		{"", "xx_XX.UTF-8", FALSE}, {"", "en_NZ.UTF-8", TRUE}, {"en_US.UTF-8:en", "en_NZ.UTF-8", TRUE}, {"", "C.UTF-8", TRUE},
	};
	for (guint i = 0; i < G_N_ELEMENTS(who); i++) {
		g_auto(GStrv) env = g_get_environ();
		env = g_environ_unsetenv(g_environ_unsetenv(env, "G4_SPELL_LANG"), "LC_ALL");
		env = g_environ_setenv(g_environ_setenv(env, "LANG", who[i].lang, TRUE), "LANGUAGE", who[i].language, TRUE);
		env = g_environ_unsetenv(env, "LC_MESSAGES");
		char *argv[] = {(char *)self, "--menu", NULL};
		g_autofree char *out = NULL;
		g_spawn_sync(NULL, argv, env, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out, NULL, NULL, NULL);
		CHECK(out && (atoi(out) > 0) == who[i].checked, "%s, %s: %s lines in the menu", who[i].language, who[i].lang, out ? out : "no");
	}
}

int main(int argc, char **argv)
{
	setlocale(LC_ALL, "");
	if (argc > 1 && !strcmp(argv[1], "--words")) {
		char l[512];
		if (!spell_available())
			return 1;
		while (fgets(l, sizeof l, stdin)) {
			l[strcspn(l, "\n")] = 0;
			printf("%d %s\n", spell_right(l), l);
		}
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "--time")) {
		int t = cpu_us();
		if (!spell_available())
			return 1;
		printf("opened in %d us\n", (int)(cpu_us() - t));
		static const char *const some[] = {"travelled", "teh", "Auckland", "organisation", "grammer"};
		t = cpu_us();
		for (int i = 0; i < 50000; i++)
			spell_right(some[i % 5]);
		printf("a word: %.1f us\n", (double)(cpu_us() - t) / 50000);
		t = cpu_us();
		for (int i = 0; i < 20; i++)
			g_ptr_array_unref(spell_guesses(some[i % 5]));
		printf("a menu's guesses: %.1f ms\n", (double)(cpu_us() - t) / 20000);
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "--menu")) {
		if (gtk_init_check(&argc, &argv))
			printf("%d\n", menu_lines());
		return 0;
	}
	g_autofree char *home = g_dir_make_tmp("spell-XXXXXX", NULL);
	g_setenv("XDG_CONFIG_HOME", home, TRUE);
	if (!spell_available()) {
		g_print("no word list: G4_WORDS=words\n");
		return 1;
	}
	words();
	if (gtk_init_check(&argc, &argv)) {
		languages(argv[0]);
		typing();
	} else
		g_print("NOT TESTED: typing (no display)\n");
	g_print("spell: %d passed, %d failed\n", passes, fails);
	return fails ? 1 : 0;
}
