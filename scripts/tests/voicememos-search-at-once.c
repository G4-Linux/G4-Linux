// SPDX-License-Identifier: GPL-2.0-or-later
// Voice Memos, with something done at once after a search's last letter: before the search field has told of it, which is 150 ms later. Real key and
// mouse events go to the window one after another, with nothing in between, so it doesn't depend on how busy the computer is. What was done to which
// recording is read from the folder. The whole program runs but for its sound (audio.c), which is a stand-in here. One case for each run.
// By voicememos-search-at-once.sh.
#include "window.c"

static const char *which, *trimmed;
static int wrong;

/* ---- The sound: every recording is ten seconds long, and plays until it's stopped ---- */

struct Player { char *path; gboolean playing; };
struct Recorder { char *path; RecorderDone done; };

gboolean audio_init(GError **error) { (void)error; return TRUE; }
const char *audio_extension(void) { return "opus"; }
Player *player_new(void (*ended)(gpointer), gpointer data) { (void)ended; (void)data; return g_new0(Player, 1); }
void player_close(Player *p) { g_clear_pointer(&p->path, g_free); p->playing = FALSE; }
void player_open(Player *p, const char *path) { player_close(p); p->path = g_strdup(path); }
void player_play(Player *p) { p->playing = p->path != NULL; }
void player_pause(Player *p) { p->playing = FALSE; }
gboolean player_playing(Player *p) { return p->playing; }
double player_position(Player *p) { (void)p; return 1; }
void player_seek(Player *p, double secs) { (void)p; (void)secs; }

typedef struct { DecodeDone done; gpointer data; } Decode;
static gboolean decoded(gpointer u)
{
	Decode *d = u;
	GByteArray *peaks = g_byte_array_new();
	g_byte_array_set_size(peaks, 10 * PEAK_RATE);
	memset(peaks->data, 60, peaks->len);
	d->done(TRUE, peaks, 10 * RATE, d->data);
	g_byte_array_unref(peaks);
	g_free(d);
	return G_SOURCE_REMOVE;
}
void decode_file(const char *path, gint64 from, gint64 to, const char *out, DecodeDone done, gpointer data)
{
	(void)from; (void)to;
	if (out)
		trimmed = g_strdup(path);
	Decode *d = g_new0(Decode, 1);
	d->done = done;
	d->data = data;
	g_idle_add(decoded, d);
}

Recorder *recorder_start(const char *path, RecorderDone done, gpointer data, GError **error)
{
	(void)data; (void)error;
	Recorder *r = g_new0(Recorder, 1);
	r->path = g_strdup(path);
	r->done = done;
	return r;
}
void recorder_pause(Recorder *r, gboolean paused) { (void)r; (void)paused; }
gboolean recorder_paused(Recorder *r) { (void)r; return FALSE; }
gint64 recorder_samples(Recorder *r) { (void)r; return 10 * RATE; }
GByteArray *recorder_peaks(Recorder *r) { (void)r; return g_byte_array_new(); }
void recorder_finish(Recorder *r)
{
	g_autofree char *sound = g_strnfill(20000, 's');
	g_file_set_contents(r->path, sound, 20000, NULL);
	r->done(r, TRUE, NULL, NULL);
}
void recorder_cancel(Recorder *r) { recorder_free(r); }
void recorder_free(Recorder *r) { g_free(r->path); g_free(r); }

/* ---- Hands and eyes ---- */

static void check(gboolean good, const char *what, const char *got)
{
	if (!good) {
		wrong++;
		g_print("     %s: %s\n", what, got && *got ? got : "nothing");
	}
}

static void wait_ms(int ms)
{
	for (gint64 end = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < end; )
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
}

static void key(guint k, GdkModifierType m)
{
	GdkKeymapKey *codes = NULL;
	int n = 0;
	gdk_keymap_get_entries_for_keyval(gdk_keymap_get_for_display(gdk_display_get_default()), k, &codes, &n);
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_KEY_RELEASE : GDK_KEY_PRESS);
		e->key.window = g_object_ref(gtk_widget_get_window(GTK_WIDGET(w.win)));
		e->key.keyval = k;
		e->key.state = m;
		e->key.hardware_keycode = n ? codes[0].keycode : 0;
		gdk_event_set_device(e, gdk_seat_get_keyboard(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
	g_free(codes);
}

static void letters(const char *s) { for (; *s; s++) key(gdk_unicode_to_keyval(*s), 0); }
static void slowly(const char *s) { for (; *s; s++) { key(gdk_unicode_to_keyval(*s), 0); wait_ms(120); } }

static GtkWidget *row_of(const char *name)
{
	for (guint i = 0; i < w.memos->len; i++)
		if (g_str_has_prefix(((Memo *)w.memos->pdata[i])->name, name))
			return GTK_WIDGET(gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.list), (int)i));
	return NULL;
}

static void press(const char *name)
{
	GtkWidget *r = row_of(name);
	check(r && gtk_widget_get_child_visible(r), "it's to be in the list, it isn't", name);
	if (!r)
		return;
	GtkAllocation at;                /* (a row is drawn in the list's own window) */
	gtk_widget_get_allocation(r, &at);
	for (int up = 0; up < 2; up++) {
		GdkEvent *e = gdk_event_new(up ? GDK_BUTTON_RELEASE : GDK_BUTTON_PRESS);
		e->button.window = g_object_ref(gtk_widget_get_window(r));
		e->button.x = at.x + 40;
		e->button.y = at.y + 12;
		e->button.button = 1;
		gdk_event_set_device(e, gdk_seat_get_pointer(gdk_display_get_default_seat(gdk_display_get_default())));
		gtk_main_do_event(e);
		gdk_event_free(e);
	}
}

static void is_shown(const char *want)
{
	gboolean one = !g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(w.pane_stack)), "memo");
	const char *is = one && w.cur ? w.cur->name : NULL;
	g_autofree char *what = g_strdup_printf("%s is to be shown, not", want ? want : "none");
	check(!g_strcmp0(is, want) && one == (w.cur != NULL), what, is);
	if (one && w.cur)
		check(!strcmp(gtk_entry_get_text(GTK_ENTRY(w.title)), w.cur->name), "its name is given as", gtk_entry_get_text(GTK_ENTRY(w.title)));
}

static void choose(const char *name)
{
	press(name);
	wait_ms(200);
	check(w.cur && g_str_has_prefix(w.cur->name, name), "to begin with it's to be shown, it isn't", name);
}

static void search_for(const char *s)
{
	gtk_widget_grab_focus(w.search);
	gtk_editable_set_position(GTK_EDITABLE(w.search), -1);
	letters(s);
}

/* The usual beginning. */
static void alpha_then_wharf(void)
{
	choose("Alpha");
	search_for("wharf");
}

/* As Tab does, from the search field */
static void into_list(void)
{
	gtk_widget_child_focus(w.list, GTK_DIR_TAB_FORWARD);
	check(gtk_window_get_focus(w.win) && GTK_IS_LIST_BOX_ROW(gtk_window_get_focus(w.win)), "the keyboard is to be in the list, it isn't", "");
}

static void menu_bar(const char *action) { g_action_group_activate_action(G_ACTION_GROUP(w.app), action, NULL); }

static void folder_has(const char *want)
{
	g_autoptr(GPtrArray) a = memos_scan();
	GString *s = g_string_new("");
	for (guint i = 0; i < a->len; i++)
		g_string_append_printf(s, "%s%s", i ? ", " : "", ((Memo *)a->pdata[i])->name);
	g_autofree char *is = g_string_free(s, FALSE), *what = g_strdup_printf("the recordings are to be “%s”, they are", want);
	check(!strcmp(is, want), what, is);
}
#define ALL "Alpha, Bravo wharf, Charlie, Delta wharfs"

static void are_listed(guint n)
{
	guint is = 0;
	for (guint i = 0; i < w.memos->len; i++) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(w.list), (int)i);
		is += r && gtk_widget_get_child_visible(GTK_WIDGET(r));
	}
	g_autofree char *got = g_strdup_printf("%u", is), *what = g_strdup_printf("%u are to be listed, not", n);
	check(is == n, what, got);
}

static void nothing_done(void)
{
	wait_ms(900);
	folder_has(ALL);
	is_shown(NULL);
	are_listed(2);
	check(!strcmp(gtk_entry_get_text(GTK_ENTRY(w.search)), "wharf"), "the search is to say wharf, says", gtk_entry_get_text(GTK_ENTRY(w.search)));
}

static gboolean start(gpointer u)
{
	(void)u;
	if (!w.win || !w.memos || w.memos->len < 4)
		return G_SOURCE_CONTINUE;
	wait_ms(500);
#define CASE(name) if (!strcmp(which, name))
	CASE("Delete in the menu") {
		alpha_then_wharf();
		menu_bar("delete");
		nothing_done();
	}
	CASE("Into the list, and Delete") {
		alpha_then_wharf();
		into_list();
		key(GDK_KEY_Delete, 0);
		nothing_done();
	}
	CASE("The button that moves to the Trash") {
		alpha_then_wharf();
		gtk_button_clicked(GTK_BUTTON(w.b_delete));
		nothing_done();
	}
	CASE("Rename by its keys, and a new name") {
		alpha_then_wharf();
		key(GDK_KEY_r, GDK_CONTROL_MASK);
		if (gtk_window_get_focus(w.win) != w.search)
			letters("New");
		key(GDK_KEY_Return, 0);
		nothing_done();
	}
	CASE("Into its name, and letters") {
		alpha_then_wharf();
		gtk_widget_grab_focus(w.title);
		letters("New");
		key(GDK_KEY_Return, 0);
		nothing_done();
	}
	CASE("Trim by its keys") {
		alpha_then_wharf();
		key(GDK_KEY_t, GDK_CONTROL_MASK);
		check(w.mode != M_TRIM, "the one of before is being trimmed", "Alpha");
		nothing_done();
	}
	CASE("Into the list, and Space") {
		alpha_then_wharf();
		into_list();
		key(GDK_KEY_space, 0);
		check(!w.player->playing, "the one of before plays", w.player->path);
		nothing_done();
	}
	CASE("One that's found stays shown, and is deleted") {
		choose("Bravo");
		search_for("wharf");
		menu_bar("delete");
		wait_ms(900);
		folder_has("Alpha, Charlie, Delta wharfs");
		is_shown("Delta wharfs");
	}
	CASE("Deleted one after another: only those that were found") {
		search_for("wharf");
		wait_ms(900);
		choose("Bravo");
		for (int i = 0; i < 4; i++) {
			menu_bar("delete");
			wait_ms(200);
		}
		folder_has("Alpha, Charlie");
		is_shown(NULL);
	}
	CASE("One more letter, and what was shown goes") {
		search_for("wharf");
		wait_ms(900);
		choose("Bravo");
		search_for("s");
		menu_bar("delete");
		wait_ms(900);
		folder_has(ALL);
		is_shown(NULL);
		are_listed(1);
	}
	CASE("Clicked after the last letter") {
		choose("Charlie");
		search_for("wharf");
		press("Alpha");
		menu_bar("delete");
		wait_ms(1200);
		folder_has("Bravo wharf, Charlie, Delta wharfs");
		are_listed(2);
	}
	CASE("Clicked, and a new name typed slowly") {
		choose("Charlie");
		search_for("wharf");
		press("Alpha");
		key(GDK_KEY_r, GDK_CONTROL_MASK);
		slowly("Antarctica");
		key(GDK_KEY_Return, 0);
		wait_ms(900);
		folder_has("Antarctica, Bravo wharf, Charlie, Delta wharfs");
		check(gtk_window_get_focus(w.win) != w.title, "the keyboard stays in its name", "Antarctica");
		are_listed(2);
	}
	CASE("The one that's playing plays on, but isn't deleted, renamed or trimmed") {
		choose("Alpha");
		key(GDK_KEY_space, 0);
		search_for("wharf");
		menu_bar("delete");
		menu_bar("rename");
		menu_bar("trim");
		wait_ms(900);
		folder_has(ALL);
		is_shown("Alpha");
		check(w.player->playing && w.mode == M_IDLE, "it isn't playing on", "");
		check(gtk_window_get_focus(w.win) == w.search, "its name is being typed", "");
		gtk_widget_grab_focus(w.search);
		key(GDK_KEY_a, GDK_CONTROL_MASK);
		key(GDK_KEY_BackSpace, 0);
		wait_ms(400);
		are_listed(4);
		is_shown("Alpha");
		check(gtk_widget_get_sensitive(w.b_delete) && gtk_widget_get_sensitive(w.title), "found again, it can't be deleted or renamed", "");
		menu_bar("delete");
		wait_ms(400);
		folder_has("Bravo wharf, Charlie, Delta wharfs");
	}
	CASE("A new recording with a search on: it's shown, and can be deleted") {
		search_for("wharf");
		wait_ms(900);
		menu_bar("new-recording");
		wait_ms(300);
		menu_bar("new-recording");
		wait_ms(900);
		is_shown("New Recording");
		check(gtk_widget_get_sensitive(w.title), "its name can't be typed", "");
		menu_bar("delete");
		wait_ms(400);
		folder_has(ALL);
	}
	CASE("A pause: nothing's done to what isn't in the list") {
		alpha_then_wharf();
		wait_ms(900);
		menu_bar("delete");
		nothing_done();
	}
	CASE("Trimmed as before") {
		choose("Bravo");
		key(GDK_KEY_t, GDK_CONTROL_MASK);
		w.trim_a = 2;
		key(GDK_KEY_Return, 0);
		wait_ms(400);
		check(trimmed && strstr(trimmed, "Bravo wharf"), "Bravo wharf is to be trimmed, not", trimmed);
		folder_has(ALL);
	}
	fflush(stdout);
	_exit(wrong ? 1 : 0);
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	which = argv[1];
	g_timeout_add(50, start, NULL);
	char *args[] = {"g4-voicememos", NULL};
	return vm_run(1, args);
}
