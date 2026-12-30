/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Benchmark: how fast is this Mac? One button, and a page with what came out.
 *
 *   g4-benchmark [RESULT.json]     show it, or a result that was saved
 *   g4-benchmark --road            what the page about the road to the graphics chip measures with (road-run.c), not for people
 *
 * g4-bench does the measuring, as a program of its own (run --events --wait): it says what it's about to do and waits
 * for a line back. The window uses that to draw between two tests, and only every few seconds: a window that draws
 * while a test runs takes the processor away from it. Nothing else in it moves meanwhile.
 *
 * The newest result is kept (~/.local/share/g4linux/benchmark/last.json), until the next. Others are where they were saved. */
#include "app.h"
#include "g4menu.h"

#include <gdk/gdkx.h>
#include <gio/gunixoutputstream.h>
#include <glib/gstdio.h>
#include <math.h>
#include <signal.h>
#include <string.h>

#define EVERY (4 * G_USEC_PER_SEC)	/* how often the window draws while it measures */
#define SETTLE 60			/* ms after its picture is done, for the desktop to put it on the screen */

static GtkApplication *app;
static GtkWindow *win;
static GtkWidget *pages, *result_box, *compare_box, *foot, *b_last, *b_quick, *what, *left, *bar, *b_stop, *b_again, *b_compare, *b_save, *b_back;
static struct json *result, *other, *judged;	/* on show; the one it's compared with; what g4-bench says of the two */
static gboolean every;

static GSubprocess *bench;
static GDataInputStream *says;
static char *going_to;				/* the file it writes */
static char *result_file;			/* where the result on show is */
static gboolean full, stopping, owed;
static int done, all;
static gint64 began, drawn;
static const char *before_road = "start";	/* the page to go back to from the road */
static guint reply_id;
static gulong painted_id;

static const char CSS[] =
	"window.g4-benchmark { background-color: @g4_window; color: @g4_text; }"
	".bm-page { padding: 20px 28px 22px; }"
	".bm-start { padding: 36px 28px; }"
	".g4-benchmark label.bm-head { font-size: 16.5pt; font-weight: 600; }"
	".g4-benchmark label.bm-group { font-weight: 600; }"
	".g4-benchmark label.bm-dim { color: @g4_text_secondary; }"
	".g4-benchmark label.bm-small { color: @g4_text_secondary; font-size: 8.25pt; }"
	".g4-benchmark label.bm-faster, .g4-benchmark label.bm-slower { font-weight: 600; }"
	".bm-card { background-color: @g4_content; border: 1px solid @g4_separator; border-radius: 8px; padding: 12px 16px; }"
	".bm-note { background-color: @g4_warning_bg; border-radius: 6px; padding: 9px 12px; }"
	".g4-benchmark textview.bm-sent { font-family: 'JetBrains Mono', monospace; font-size: 8.25pt; }"
	".bm-foot { padding: 10px 14px; border-top: 1px solid @g4_separator; background-color: @g4_window; }";

static const char *engine(void) { const char *e = g_getenv("G4_BENCHMARK_ENGINE"); return e ? e : "g4-bench"; }

/* ---- small things ---- */

void tell(const char *head, const char *why)
{
	if (!win) return;
	GtkWidget *m = gtk_message_dialog_new(win, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_INFO, GTK_BUTTONS_OK, "%s", head);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(m), "%s", why);
	gtk_window_set_title(GTK_WINDOW(m), _("Benchmark"));
	/* its words can be copied: a number, an address */
	g_autoptr(GList) l = gtk_container_get_children(GTK_CONTAINER(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(m))));
	for (GList *i = l; i; i = i->next) if (GTK_IS_LABEL(i->data)) gtk_label_set_selectable(i->data, TRUE);
	gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(m), GTK_RESPONSE_OK));
	gtk_dialog_run(GTK_DIALOG(m));
	gtk_widget_destroy(m);
}

static const char *on_page(void) { return gtk_stack_get_visible_child_name(GTK_STACK(pages)); }

static void enable(const char *action, gboolean on)
{
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(app), action);
	if (a) g_simple_action_set_enabled(G_SIMPLE_ACTION(a), on);
}

static char *last_path(void) { return g_build_filename(g_get_user_data_dir(), "g4linux", "benchmark", "last.json", NULL); }

static struct json *read_result(const char *path)
{
	char why[200];
	struct json *j = json_file(path, why, sizeof why);
	if (result_is(j)) return j;
	json_free(j);
	return NULL;
}

static void show_page(const char *name)
{
	gboolean measuring = !strcmp(name, "measure"), res = !strcmp(name, "result"), cmp = !strcmp(name, "compare");
	gtk_stack_set_visible_child_name(GTK_STACK(pages), name);
	gtk_widget_set_visible(foot, res || cmp);
	gtk_widget_set_visible(b_again, res);
	gtk_widget_set_visible(b_compare, res);
	gtk_widget_set_visible(b_save, res);
	gtk_widget_set_visible(b_back, cmp);
	road_shown(!strcmp(name, "road"));		/* (first: what it measured has ended then, and Stop is about this page) */
	enable("quick", !measuring); enable("full", !measuring); enable("open", !measuring);
	enable("stop", measuring);
	enable("save", res); enable("compare", res); enable("send", res);
	enable("every", res || cmp);
	enable("again", res); enable("back", cmp);
	enable("road", !measuring && strcmp(name, "road")); enable("road-back", !strcmp(name, "road"));
	if (!strcmp(name, "start")) {
		g_autofree char *p = last_path();
		gtk_widget_set_visible(b_last, g_file_test(p, G_FILE_TEST_EXISTS));
		gtk_widget_grab_focus(b_quick);
	}
}

static void fill(GtkWidget *box, GtkWidget *page)
{
	gtk_container_foreach(GTK_CONTAINER(box), (GtkCallback)(void (*)(void))gtk_widget_destroy, NULL);
	gtk_box_pack_start(GTK_BOX(box), page, TRUE, TRUE, 0);
	gtk_widget_show_all(page);
}

static void show_result(struct json *j)
{
	if (j != result) {
		json_free(result);
		result = j;
	}
	fill(result_box, result_page(result, every));
	show_page("result");
}

/* ---- "Send this result to G4 Linux?" (send.c) ---- */

/* While it's asked, nothing else begins and the page stays the result it's about. */
static void asking(void)
{
	static const char *const others[] = { "quick", "full", "open", "last", "save", "compare", "again", "back", "every", "send", "road" };
	if (!win) return;
	enable("last", TRUE);
	if (!send_busy()) { show_page(on_page()); return; }
	for (gsize i = 0; i < G_N_ELEMENTS(others); i++) enable(others[i], FALSE);
}

static void ask_to_send(void) { send_ask(win, engine(), result_file, asking); }

/* ---- measuring ---- */

static void on_line(GObject *o, GAsyncResult *r, gpointer u);

/* Go on: it has waited for this. */
static gboolean reply(gpointer u)
{
	(void)u;
	reply_id = 0;
	if (painted_id) g_signal_handler_disconnect(gtk_widget_get_frame_clock(GTK_WIDGET(win)), painted_id);
	painted_id = 0;
	if (bench && owed) {
		owed = FALSE;
		g_output_stream_write_all(g_subprocess_get_stdin_pipe(bench), "\n", 1, NULL, NULL, NULL);
	}
	return G_SOURCE_REMOVE;
}

static void on_painted(GdkFrameClock *c, gpointer u)
{
	(void)c; (void)u;
	if (reply_id) g_source_remove(reply_id);
	reply_id = g_timeout_add(SETTLE, reply, NULL);
}

static char *time_left(void)
{
	double gone = (double)(g_get_monotonic_time() - began) / G_USEC_PER_SEC, whole = full ? 780 : 60;
	/* what it's planned to take at first, and what it does take once that shows */
	if (done * 10 > all) whole = gone * all / done;
	int s = (int)(whole - gone);
	if (s >= 90) return g_strdup_printf(P_("About %d minute left", "About %d minutes left", (unsigned long)((s + 30) / 60)), (s + 30) / 60);
	return s > 15 ? g_strdup_printf(_("About %d seconds left"), (s + 5) / 10 * 10) : g_strdup(_("Almost done"));
}

/* Something to draw, or not worth it: it goes on only when the window's picture is on the screen. */
static void progress(const char *next)
{
	gint64 now = g_get_monotonic_time();
	owed = TRUE;
	if (now - drawn < EVERY && done) {
		reply(NULL);
		return;
	}
	drawn = now;
	int g = next ? group_of(next) : -1;
	const struct plain *p = next ? plain_of(next) : NULL;
	if (p) gtk_label_set_text(GTK_LABEL(what), _(p->title));
	else if (g >= 0) gtk_label_set_text(GTK_LABEL(what), _(group_names[g]));
	g_autofree char *l = time_left();
	gtk_label_set_text(GTK_LABEL(left), l);
	gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), all > 0 ? (double)done / all : 0);
	/* the screen saver and the lock screen would disturb it more than anything */
	if (GDK_IS_X11_DISPLAY(gdk_display_get_default())) XResetScreenSaver(GDK_DISPLAY_XDISPLAY(gdk_display_get_default()));
	GdkWindow *w = gtk_widget_get_window(GTK_WIDGET(win));
	GdkFrameClock *c = gtk_widget_get_frame_clock(GTK_WIDGET(win));
	reply_id = g_timeout_add(500, reply, NULL);		/* (nobody sees it: no picture comes) */
	if (c && w && gtk_widget_get_mapped(GTK_WIDGET(win)) && !(gdk_window_get_state(w) & GDK_WINDOW_STATE_ICONIFIED)) {
		painted_id = g_signal_connect(c, "after-paint", G_CALLBACK(on_painted), NULL);
		gdk_frame_clock_request_phase(c, GDK_FRAME_CLOCK_PHASE_PAINT);
	}
}

static void on_line(GObject *o, GAsyncResult *r, gpointer u)
{
	gsize n;
	g_autofree char *l = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(o), r, &n, NULL);
	(void)u;
	if (!l || !bench || G_DATA_INPUT_STREAM(o) != says) return;
	char why[100];
	struct json *j = json_read(l, n, why, sizeof why);
	if (j) {
		done = (int)json_num(j, "done", done);
		all = (int)json_num(j, "all", all);
		if (strcmp(json_str(j, "event", ""), "end")) progress(json_str(j, "next", NULL));
		json_free(j);
	}
	g_data_input_stream_read_line_async(says, G_PRIORITY_DEFAULT, NULL, on_line, NULL);
}

static void on_ended(GObject *o, GAsyncResult *r, gpointer u)
{
	GSubprocess *p = G_SUBPROCESS(o);
	(void)u;
	g_subprocess_wait_finish(p, r, NULL);
	int st = g_subprocess_get_if_exited(p) ? g_subprocess_get_exit_status(p) : -1;
	owed = FALSE;
	if (reply_id) g_source_remove(reply_id);
	reply_id = 0;
	reply(NULL);
	g_clear_object(&says);
	g_clear_object(&bench);
	g_application_release(G_APPLICATION(app));
	struct json *j = st == 0 || st == 1 ? read_result(going_to) : NULL;
	g_autofree char *last = last_path();
	if (j) {
		g_rename(going_to, last);
		g_free(result_file);
		result_file = g_strdup(last);
	} else {
		g_unlink(going_to);
	}
	if (!win) {					/* closed meanwhile */
		json_free(j);
		return;
	}
	if (j) {
		const struct json *whole = json_get(json_get(j, "run"), "finished");
		show_result(j);
		if (!stopping && whole && whole->type == JBOOL && whole->num > 0) ask_to_send();
		return;
	}
	show_page("start");
	if (!stopping) tell(_("It couldn’t be measured"), _("The program that measures ended before it was done. Try again. If it happens again, open Terminal and type g4-bench run to see why."));
}

static void measure(gboolean f)
{
	if (bench) return;
	g_autofree char *last = last_path(), *dir = g_path_get_dirname(last);
	g_autoptr(GError) e = NULL;
	g_mkdir_with_parents(dir, 0700);
	g_free(going_to);
	going_to = g_strconcat(last, ".new", NULL);
	bench = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE, &e, engine(), "run", f ? "--full" : "--quick", "--events", "--wait", "--output", going_to, NULL);
	if (!bench) {
		tell(_("It couldn’t be measured"), e->message);
		return;
	}
	full = f;
	stopping = FALSE;
	done = all = 0;
	began = g_get_monotonic_time();
	drawn = 0;
	g_application_hold(G_APPLICATION(app));		/* until it has ended, whatever becomes of the window */
	gtk_label_set_text(GTK_LABEL(what), _("Getting ready"));
	gtk_label_set_text(GTK_LABEL(left), f ? _("About 13 minutes") : _("About a minute"));
	gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), 0);
	gtk_widget_set_sensitive(b_stop, TRUE);
	show_page("measure");
	says = g_data_input_stream_new(g_subprocess_get_stdout_pipe(bench));
	g_data_input_stream_read_line_async(says, G_PRIORITY_DEFAULT, NULL, on_line, NULL);
	g_subprocess_wait_async(bench, NULL, on_ended, NULL);
}

static gboolean too_long(gpointer u)
{
	if (bench == u) g_subprocess_force_exit(bench);		/* its tests end with it */
	g_object_unref(u);
	return G_SOURCE_REMOVE;
}

static void stop_it(void)
{
	if (!bench || stopping) return;
	stopping = TRUE;
	g_subprocess_send_signal(bench, SIGINT);
	reply(NULL);
	g_timeout_add_seconds(8, too_long, g_object_ref(bench));
	if (win) {
		gtk_label_set_text(GTK_LABEL(left), _("Stopping"));
		gtk_widget_set_sensitive(b_stop, FALSE);
	}
}

/* ---- files ---- */

static GtkWidget *chooser(const char *title, GtkFileChooserAction act, const char *yes)
{
	GtkWidget *d = gtk_file_chooser_dialog_new(title, win, act, _("_Cancel"), GTK_RESPONSE_CANCEL, yes, GTK_RESPONSE_ACCEPT, NULL);
	const char *docs = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(d), docs ? docs : g_get_home_dir());
	return d;
}

static char *choose(const char *title, const char *yes)
{
	GtkWidget *d = chooser(title, GTK_FILE_CHOOSER_ACTION_OPEN, yes);
	GtkFileFilter *f = gtk_file_filter_new();
	gtk_file_filter_set_name(f, _("Results of Benchmark"));
	gtk_file_filter_add_pattern(f, "*.json");
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(d), f);
	char *p = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	return p;
}

static void not_one(const char *path)
{
	g_autofree char *n = g_filename_display_basename(path), *s = g_strdup_printf(_("“%s” isn’t a result of Benchmark"), n);
	tell(s, _("Choose a file that was saved with Save in Benchmark, or written by g4-bench."));
}

static void open_file(const char *path)
{
	char *whole = g_canonicalize_filename(path, NULL);
	struct json *j = read_result(whole);
	if (!j) {
		not_one(whole);
		g_free(whole);
		return;
	}
	g_free(result_file);
	result_file = whole;
	show_result(j);
}

static void save_to(const char *path)
{
	g_autofree char *text = NULL;		/* as g4-bench wrote it */
	gsize n;
	g_autoptr(GError) e = NULL;
	if (!g_file_get_contents(result_file, &text, &n, &e) || !g_file_set_contents(path, text, (gssize)n, &e)) tell(_("It couldn’t be saved"), e->message);
}

static void save(void)
{
	GtkWidget *d = chooser(_("Save the Result"), GTK_FILE_CHOOSER_ACTION_SAVE, _("_Save"));
	g_autoptr(GDateTime) t = g_date_time_new_from_unix_local(result_time(result));
	g_autofree char *day = g_date_time_format(t, "%Y-%m-%d %H.%M"), *name = g_strdup_printf(_("Benchmark %s.json"), day);
	gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(d), TRUE);
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(d), name);
	g_autofree char *p = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(d)) : NULL;
	gtk_widget_destroy(d);
	if (p) save_to(p);
}

/* ---- comparing ---- */

static void show_compared(void)
{
	/* the older one is what it was before */
	gboolean older = result_time(other) <= result_time(result);
	fill(compare_box, compare_page(judged, older ? other : result, older ? result : other, every));
	show_page("compare");
}

static void compare_with(const char *path)
{
	struct json *j = read_result(path);
	if (!j) {
		not_one(path);
		return;
	}
	if (result_full(j) != result_full(result)) {
		json_free(j);
		tell(_("One is a quick test, the other a full one"), _("They measure for different lengths of time, so their numbers can’t be compared. Choose a result of the same kind."));
		return;
	}
	if (strcmp(json_str(json_get(j, "program"), "version", ""), json_str(json_get(result, "program"), "version", ""))) {
		json_free(j);
		tell(_("They were measured by two versions of Benchmark"), _("The newer one measures differently, so their numbers can’t be compared. Measure again with this one."));
		return;
	}
	gboolean older = result_time(j) <= result_time(result);
	g_autoptr(GError) e = NULL;
	g_autoptr(GSubprocess) p = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE, &e, engine(), "compare", "--json", older ? path : result_file, older ? result_file : path, NULL);
	g_autofree char *out = NULL;
	char why[100];
	if (p) g_subprocess_communicate_utf8(p, NULL, NULL, &out, NULL, &e);
	struct json *c = out ? json_read(out, strlen(out), why, sizeof why) : NULL;
	if (!c || !json_get(c, "tests")) {
		json_free(c);
		json_free(j);
		tell(_("They couldn’t be compared"), e ? e->message : _("One of the two files may be damaged."));
		return;
	}
	json_free(judged); json_free(other);
	judged = c; other = j;
	show_compared();
}

/* ---- actions ---- */

#define ACT(name, body) static void name(GSimpleAction *a, GVariant *p, gpointer u) { (void)a; (void)p; (void)u; body; }
ACT(a_quick, measure(FALSE))
ACT(a_full, measure(TRUE))
ACT(a_stop, if (road_busy()) road_stop(); else stop_it())
ACT(a_save, save())
ACT(a_send, ask_to_send())
ACT(a_again, show_page("start"))
ACT(a_back, show_page("result"))
ACT(a_close, gtk_window_close(win))
ACT(a_road_back, show_page(before_road))
ACT(a_road_start, road_start())

static void a_road(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)a; (void)p; (void)u;
	before_road = !strcmp(on_page(), "result") ? "result" : !strcmp(on_page(), "compare") ? "compare" : "start";
	show_page("road");
}

/* The road's page has begun to measure, or stopped */
static void on_road(void)
{
	enable("stop", road_busy());
	enable("road-start", road_can() && !road_busy());
}

static void on_front(GObject *o, GParamSpec *p, gpointer u) { (void)o; (void)p; (void)u; road_front(); }

static void a_open(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)a; (void)p; (void)u;
	g_autofree char *f = choose(_("Open a Result"), _("_Open"));
	if (f) open_file(f);
}

static void a_last(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)a; (void)p; (void)u;
	g_autofree char *l = last_path();
	open_file(l);
}

static void a_compare(GSimpleAction *a, GVariant *p, gpointer u)
{
	(void)a; (void)p; (void)u;
	g_autofree char *f = choose(_("Compare With a Saved Result"), _("_Compare"));
	if (f) compare_with(f);
}

static void a_every(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)u;
	g_simple_action_set_state(a, v);
	every = g_variant_get_boolean(v);
	if (!strcmp(on_page(), "compare")) show_compared();
	else show_result(result);
}

static const G4Menu MENUS[] = {
	{"Benchmark", NULL, NULL}, {"Hide Benchmark", "app.hide", "<Primary>h"}, {"-", NULL, NULL}, {"Quit Benchmark", "app.quit", "<Primary>q"},
	{"File", NULL, NULL}, {"Quick Test", "app.quick", "<Primary>1"}, {"Full Test", "app.full", "<Primary>2"}, {"Road to the Graphics Chip", "app.road", "<Primary>3"}, {"Stop", "app.stop", "<Primary>period"}, {"-", NULL, NULL},
	{"Open…", "app.open", "<Primary>o"}, {"Save…", "app.save", "<Primary>s"}, {"Compare With…", "app.compare", "<Primary>d"},
	{"Send to G4 Linux…", "app.send", NULL}, {"-", NULL, NULL}, {"Close", "app.close", "<Primary>w"},
	{"View", NULL, NULL}, {"Show Every Test", "app.every", "<Primary>e"},
};

/* ---- the window ---- */

static GtkWidget *button(const char *text, const char *action, const char *cls)
{
	GtkWidget *b = gtk_button_new_with_label(text);
	gtk_actionable_set_action_name(GTK_ACTIONABLE(b), action);
	if (cls) add_class(b, cls);
	return b;
}

/* What it is, how long it takes, and its button */
static GtkWidget *choice(const char *name, const char *about, const char *verb, const char *action, GtkWidget **keep, const char *cls)
{
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
	add_class(h, "bm-card");
	GtkWidget *b = button(verb, action, cls);
	if (keep) *keep = b;
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(v), label(name, "bm-group", FALSE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), label(about, "bm-dim", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(h), v, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(h), b, FALSE, FALSE, 0);
	return h;
}

static GtkWidget *start_new(void)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14), *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18), *w = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	GtkWidget *i = gtk_image_new_from_icon_name("g4-benchmark", GTK_ICON_SIZE_DIALOG);
	add_class(v, "bm-start");
	gtk_image_set_pixel_size(GTK_IMAGE(i), 96);
	gtk_box_pack_start(GTK_BOX(w), label(_("How fast is this Mac?"), "bm-head", TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(w), label(_("Benchmark times what the processor, the memory, the system and the disk can do, and shows it beside another Mac. When it’s done, it asks whether you’d like to send the result to G4 Linux. Nothing is sent unless you say so."), "bm-dim", TRUE), FALSE, FALSE, 0);
	gtk_widget_set_valign(w, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(h), i, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(h), w, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(v), h, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), choice(_("Quick test"), _("The most important tests. About a minute."), _("Start"), "app.quick", &b_quick, "suggested-action"), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), choice(_("Full test"), _("Every test, and more often, so that small differences show. About 13 minutes."), _("Start"), "app.full", NULL, NULL), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), choice(_("The road to the graphics chip"), _("How fast pictures get there, as you watch, and the clocks on the way."), _("Show"), "app.road", NULL, NULL), FALSE, FALSE, 0);
	GtkWidget *note = label(_("Plug this Mac in and quit your other apps first. Then leave it alone until it’s done: whatever else it does makes the numbers lower."), "bm-dim", TRUE);
	gtk_box_pack_start(GTK_BOX(v), note, FALSE, FALSE, 0);
	b_last = button(_("Show the Last Result"), "app.last", NULL);
	gtk_widget_set_halign(b_last, GTK_ALIGN_START);
	gtk_widget_set_no_show_all(b_last, TRUE);
	gtk_box_pack_start(GTK_BOX(v), b_last, FALSE, FALSE, 0);
	return v;
}

static GtkWidget *measure_new(void)
{
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	add_class(v, "bm-start");
	gtk_widget_set_valign(v, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(v), label(_("Measuring"), "bm-head", FALSE), FALSE, FALSE, 0);
	what = label("", NULL, FALSE);
	gtk_label_set_ellipsize(GTK_LABEL(what), PANGO_ELLIPSIZE_END);
	bar = gtk_progress_bar_new();
	left = label("", "bm-dim", FALSE);
	b_stop = button(_("Stop"), "app.stop", NULL);
	gtk_widget_set_halign(b_stop, GTK_ALIGN_START);
	gtk_box_pack_start(GTK_BOX(v), what, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), bar, FALSE, FALSE, 4);
	gtk_box_pack_start(GTK_BOX(v), left, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), label(_("Please don’t use this Mac until it’s done. This window changes only every few seconds, because drawing takes time from the tests."), "bm-small", TRUE), FALSE, FALSE, 6);
	gtk_box_pack_start(GTK_BOX(v), b_stop, FALSE, FALSE, 6);
	return v;
}

static void on_closed(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	win = NULL;
	if (reply_id) g_source_remove(reply_id);
	reply_id = 0;
	painted_id = 0;
	stop_it();
}

static void build(void)
{
	win = GTK_WINDOW(gtk_application_window_new(app));
	gtk_window_set_title(win, _("Benchmark"));
	gtk_window_set_default_size(win, 760, 580);
	add_class(GTK_WIDGET(win), "g4-benchmark");
	g_signal_connect(win, "destroy", G_CALLBACK(on_closed), NULL);
	g_signal_connect(win, "notify::is-active", G_CALLBACK(on_front), NULL);
	pages = gtk_stack_new();
	result_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	compare_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);		/* (three choices in large text can be higher than the screen) */
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_container_add(GTK_CONTAINER(sw), start_new());
	gtk_stack_add_named(GTK_STACK(pages), sw, "start");
	gtk_stack_add_named(GTK_STACK(pages), measure_new(), "measure");
	gtk_stack_add_named(GTK_STACK(pages), result_box, "result");
	gtk_stack_add_named(GTK_STACK(pages), compare_box, "compare");
	gtk_stack_add_named(GTK_STACK(pages), road_new(button(_("Back"), "app.road-back", NULL), on_road), "road");
	foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	add_class(foot, "bm-foot");
	GtkWidget *e = gtk_check_button_new_with_label(_("Show every test"));
	gtk_actionable_set_action_name(GTK_ACTIONABLE(e), "app.every");
	b_back = button(_("Back to the Result"), "app.back", NULL);
	b_again = button(_("Measure Again"), "app.again", NULL);
	b_compare = button(_("Compare…"), "app.compare", NULL);
	b_save = button(_("Save…"), "app.save", "suggested-action");
	gtk_box_pack_start(GTK_BOX(foot), e, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), b_save, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), b_compare, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), b_again, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), b_back, FALSE, FALSE, 0);
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(v), pages, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(v), foot, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(win), v);
	gtk_widget_show_all(v);
	show_page("start");
}

/* ---- tests: G4_BENCHMARK_TEST="step,step,...", one each 0.6 s; a step waits for what it needs ---- */

static char **steps;

static void words_of(GtkWidget *w, gpointer u)
{
	(void)u;
	if (GTK_IS_LABEL(w)) g_printerr("words: %s\n", gtk_label_get_text(GTK_LABEL(w)));
	else if (GTK_IS_DRAWING_AREA(w)) g_printerr("heard: %s: %s\n", atk_object_get_name(gtk_widget_get_accessible(w)), atk_object_get_description(gtk_widget_get_accessible(w)));
	else if (GTK_IS_CONTAINER(w)) gtk_container_foreach(GTK_CONTAINER(w), words_of, NULL);
}

static gboolean test_step(gpointer u)
{
	static int at, waited;
	const char *s = win ? steps[at] : NULL;
	(void)u;
	if (!s) {
		g_printerr("test: done\n");
		return G_SOURCE_REMOVE;
	}
	const char *v = strchr(s, '=') ? strchr(s, '=') + 1 : "";
	gboolean there = g_str_has_prefix(s, "page=") ? !strcmp(on_page(), v) : g_str_has_prefix(s, "do=") ? g_action_group_get_action_enabled(G_ACTION_GROUP(app), v)
		: g_str_has_prefix(s, "done=") ? done >= atoi(v) : g_str_has_prefix(s, "answer=") ? send_ready() : !strcmp(s, "sent") ? !send_busy()
		: g_str_has_prefix(s, "road=") ? road_samples() >= atoi(v) : !strcmp(s, "road-ended") ? !road_busy() : TRUE;
	if (!there && waited++ < 1200) return G_SOURCE_CONTINUE;
	g_printerr("test: %s%s\n", s, there ? "" : ": WARNING: it isn't there");
	waited = 0;
	at++;
	if (g_str_has_prefix(s, "do=")) g_action_group_activate_action(G_ACTION_GROUP(app), v, NULL);
	else if (g_str_has_prefix(s, "open=")) open_file(v);
	else if (g_str_has_prefix(s, "save=")) save_to(v);
	else if (g_str_has_prefix(s, "compare=")) compare_with(v);
	else if (g_str_has_prefix(s, "answer=") && send_busy()) send_test(v);
	else if (!strcmp(s, "words")) words_of(gtk_stack_get_visible_child(GTK_STACK(pages)), NULL);
	else if (!strcmp(s, "said")) {		/* the words of what's over the window */
		g_autoptr(GList) l = gtk_window_list_toplevels();
		for (GList *i = l; i; i = i->next) if (GTK_IS_DIALOG(i->data) && gtk_widget_get_visible(i->data)) words_of(i->data, NULL);
	}
	else if (g_str_has_prefix(s, "scroll=")) {
		GtkWidget *b = strcmp(on_page(), "compare") ? result_box : compare_box;
		GList *l = gtk_container_get_children(GTK_CONTAINER(b));
		if (l) gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(l->data), atof(v));
		g_list_free(l);
	}
	return G_SOURCE_CONTINUE;
}

/* ---- starting ---- */

static void colour_fallback(void)	/* (the theme's names for colours, for when another GTK theme is in use) */
{
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		g_autofree char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		if (!g_file_test(f, G_FILE_TEST_EXISTS)) continue;
		GtkCssProvider *p = gtk_css_provider_new();
		if (gtk_css_provider_load_from_path(p, f, NULL))
			gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
		g_object_unref(p);
		return;
	}
}

static void on_startup(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	static const GActionEntry acts[] = {
		{"quick", a_quick, NULL, NULL, NULL, {0}}, {"full", a_full, NULL, NULL, NULL, {0}}, {"stop", a_stop, NULL, NULL, NULL, {0}},
		{"open", a_open, NULL, NULL, NULL, {0}}, {"last", a_last, NULL, NULL, NULL, {0}}, {"save", a_save, NULL, NULL, NULL, {0}},
		{"compare", a_compare, NULL, NULL, NULL, {0}}, {"send", a_send, NULL, NULL, NULL, {0}}, {"again", a_again, NULL, NULL, NULL, {0}}, {"back", a_back, NULL, NULL, NULL, {0}},
		{"road", a_road, NULL, NULL, NULL, {0}}, {"road-start", a_road_start, NULL, NULL, NULL, {0}}, {"road-back", a_road_back, NULL, NULL, NULL, {0}},
		{"close", a_close, NULL, NULL, NULL, {0}}, {"every", NULL, NULL, "false", a_every, {0}},
	};
	gtk_window_set_default_icon_name("g4-benchmark");
	colour_fallback();
	GtkCssProvider *p = gtk_css_provider_new();
	gtk_css_provider_load_from_data(p, CSS, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	g_object_unref(p);
	g_action_map_add_action_entries(G_ACTION_MAP(app), acts, G_N_ELEMENTS(acts), NULL);
	g4_menus_set(app, MENUS, G_N_ELEMENTS(MENUS));
	const char *t = g_getenv("G4_BENCHMARK_TEST");
	if (t) {
		steps = g_strsplit(t, ",", -1);
		g_timeout_add(600, test_step, NULL);
	}
}

static void on_activate(GApplication *a, gpointer u)
{
	(void)a; (void)u;
	if (!win) build();
	gtk_window_present(win);
}

static void on_open(GApplication *a, GFile **f, int n, const char *hint, gpointer u)
{
	(void)hint;
	on_activate(a, u);
	g_autofree char *p = n ? g_file_get_path(f[0]) : NULL;
	if (p && !bench && !send_busy()) open_file(p);
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--road")) return road_run();
	signal(SIGPIPE, SIG_IGN);		/* g4-bench may end while it's being answered */
	g4_tr_init();
	g_set_prgname("g4-benchmark");
	g_set_application_name(_("Benchmark"));
	gdk_set_program_class("Benchmark");
	gboolean alone = g_getenv("G4_BENCHMARK_NO_UNIQUE") != NULL || !(g_getenv("DBUS_SESSION_BUS_ADDRESS") || g_getenv("XDG_RUNTIME_DIR"));
	app = gtk_application_new("org.g4linux.Benchmark", G_APPLICATION_HANDLES_OPEN | (alone ? G_APPLICATION_NON_UNIQUE : 0));
	g_signal_connect(app, "startup", G_CALLBACK(on_startup), NULL);
	g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);
	g_signal_connect(app, "open", G_CALLBACK(on_open), NULL);
	int r = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return r;
}
