/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4-help: Help Improve G4 Linux. How a Mac's owner can take part in making G4 Linux,
 * and make it right on their model (three pages: Take Part, This Mac and Ideas):
 *
 *   Send a Report   a few checks (sound, keys, Wi-Fi, trackpad, sleep), then
 *                   g4-report's account of the hardware and its errors, sent to
 *                   G4 Linux's website for the G4 Linux team.
 *   Help Session    the G4 Linux team works on this Mac over the internet
 *                   (g4-help-agent). Its owner sees here whether the team is
 *                   connected, what they found and fixed, and every command they
 *                   ran; Stop ends it at once.
 *   Ideas           what they'd like, in a few lines, for the team; and what the team
 *                   is looking at, building and has done (g4-idea). Nothing is asked of
 *                   the website before this page is opened.
 *
 * It comes from the App Store while G4 Linux is being tuned, model by model.
 *
 *   g4-help                (the menu bar's help-session sign opens it too)
 *
 *   G4_HELP_STATE=DIR      read the session from DIR, not /var/lib/g4-help (for tests)
 *   G4_HELP_NO_UNIQUE=1    a window of its own, beside the one open (for tests)
 *   G4_HELP_TAB=log        Everything Run in front from the start (for tests)
 *   G4_HELP_PAGE=ideas     that page in front from the start: start, mac or ideas (for tests)
 *   G4_HELP_IDEA=FILE      the program that sends ideas and fetches the list (for tests)
 */
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include "g4menu.h"

#define DATA "/usr/share/g4linux"
#define STATE_DIR "/var/lib/g4-help"
#define AGENT "/usr/bin/g4-help-agent"
#define STOPPER "/usr/libexec/g4linux/g4-help-stop"
#define REPORT "/usr/bin/g4-report"
#define IDEA "/usr/libexec/g4linux/g4-idea"

static GtkWidget *win, *dot, *status_title, *status_detail, *running_line, *views, *switcher, *notes_page,
	*notes_box, *log_page, *log_view, *start_button, *stop_button, *report_button, *report_result,
	*pages, *idea_text, *idea_send, *idea_spin, *idea_result, *ideas_box, *reply_box, *reply_says, *reply_text, *reply_send;
static char *machine_name, *machine_detail, *machine_icon;
static gboolean busy;           /* starting or stopping */
static double dot_r = .6, dot_g = .6, dot_b = .6;
static int notes_shown = -1, commands_shown = -1, lines_shown = -1;     /* (lines: the notes, and what its owner wrote) */
static gboolean asked;          /* the last word is the team's */
static const char *state_dir = STATE_DIR;

/* A file the agent writes, in the state directory. */
static char *state_file(const char *name)
{
	return g_build_filename(state_dir, name, NULL);
}

/* ---- This Mac, from Open Firmware and models.txt ---- */

static void find_machine(void)
{
	g_autofree char *id = NULL, *table = NULL;
	if (g_file_get_contents("/proc/device-tree/model", &id, NULL, NULL))
		g_strstrip(id);
	if (g_getenv("G4_HELP_MODEL"))          /* the preview, on the iMac */
		g_free(id), id = g_strdup(g_getenv("G4_HELP_MODEL"));
	if (id && g_file_get_contents(DATA "/models.txt", &table, NULL, NULL)) {
		g_auto(GStrv) lines = g_strsplit(table, "\n", -1);
		for (char **l = lines; *l && !machine_name; l++) {
			g_auto(GStrv) f = g_strsplit(*l, "|", 4);
			if (g_strv_length(f) == 4 && !strcmp(f[0], id)) {
				machine_icon = g_strdup(f[1]);
				machine_name = g_strdup(f[2]);
				machine_detail = g_strdup(f[3]);
			}
		}
	}
	if (!machine_name) {
		machine_icon = g_strdup("computer");
		machine_name = g_strdup("This Mac");
		machine_detail = g_strdup(id ? id : "");
	}
}

static GtkWidget *machine_picture(int size)
{
	g_autofree char *file = g_strdup_printf(DATA "/icons/models/%s.png", machine_icon);
	GdkPixbuf *p = gdk_pixbuf_new_from_file_at_scale(file, size, size, TRUE, NULL);
	/* No picture of this model: a PowerBook for a laptop, the icon theme's computer for a
	 * desktop (models.txt's icons: powerbook-..., ibook-... for the laptops). */
	gboolean laptop = g_str_has_prefix(machine_icon, "powerbook") || g_str_has_prefix(machine_icon, "ibook");
	if (!p && laptop)
		p = gdk_pixbuf_new_from_file_at_scale(DATA "/icons/powerbook.png", size, size, TRUE, NULL);
	if (!p && laptop)
		p = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "computer-laptop", size, 0, NULL);
	GtkWidget *img = p ? gtk_image_new_from_pixbuf(p) : gtk_image_new_from_icon_name("computer", GTK_ICON_SIZE_DIALOG);
	if (p)
		g_object_unref(p);
	return img;
}

/* ---- The session, as g4-help-agent writes it down ---- */

static GHashTable *read_state(void)
{
	GHashTable *s = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	g_autofree char *text = NULL, *f = state_file("state");
	if (g_file_get_contents(f, &text, NULL, NULL)) {
		g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
		for (char **l = lines; *l; l++) {
			char *eq = strchr(*l, '=');
			if (eq)
				g_hash_table_insert(s, g_strndup(*l, eq - *l), g_strdup(eq + 1));
		}
	}
	return s;
}

static const char *get(GHashTable *s, const char *k)
{
	const char *v = g_hash_table_lookup(s, k);
	return v ? v : "";
}

/* Is the agent there? (It is root's: kill says "not yours", not "no such process".) */
static gboolean agent_running(void)
{
	g_autofree char *pid = NULL, *f = state_file("agent.pid");
	if (!g_file_get_contents(f, &pid, NULL, NULL))
		return FALSE;
	long n = strtol(pid, NULL, 10);
	return n > 0 && (kill(n, 0) == 0 || errno == EPERM);
}

static char *span(long seconds)
{
	if (seconds < 90)
		return g_strdup_printf("%ld seconds", MAX(seconds, 1));
	if (seconds < 5400)
		return g_strdup_printf("%ld minutes", (seconds + 30) / 60);
	long h = seconds / 3600, m = seconds % 3600 / 60;
	return m ? g_strdup_printf("%ld h %ld min", h, m) : g_strdup_printf("%ld hours", h);
}

static void set_dot(double r, double g, double b)
{
	if (dot_r == r && dot_g == g && dot_b == b)
		return;
	dot_r = r, dot_g = g, dot_b = b;
	gtk_widget_queue_draw(dot);
}

/* What the agent has written, in brief: the files' times and sizes, and whether it
 * runs. The window is only redrawn when this changes (or every half minute, for the
 * time left), so it costs a G4 nothing while it waits. */
static char *signature(void)
{
	GString *g = g_string_new(NULL);
	const char *files[] = {"state", "notes", "log", "agent.pid", "reply"};
	for (guint i = 0; i < G_N_ELEMENTS(files); i++) {
		g_autofree char *f = state_file(files[i]);
		GStatBuf st;
		if (g_stat(f, &st) == 0)
			g_string_append_printf(g, "%ld.%ld:%ld;", (long)st.st_mtime, (long)st.st_size, (long)st.st_ino);
		else
			g_string_append(g, "-;");
	}
	return g_string_free(g, FALSE);
}

static gboolean on_dot_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	double s = gtk_widget_get_allocated_height(w);
	cairo_arc(cr, s / 2, s / 2, s / 2 - 1.5, 0, 2 * G_PI);
	cairo_set_source_rgb(cr, dot_r, dot_g, dot_b);
	cairo_fill_preserve(cr);
	cairo_set_source_rgba(cr, 0, 0, 0, .25);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	return TRUE;
}

G_GNUC_PRINTF(2, 3) static void markup(GtkWidget *label, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	g_autofree char *m = g_markup_vprintf_escaped(fmt, ap);
	va_end(ap);
	/* (Only when it changes: setting a label lays the window out again.) */
	if (g_strcmp0(gtk_label_get_label(GTK_LABEL(label)), m) || !gtk_label_get_use_markup(GTK_LABEL(label)))
		gtk_label_set_markup(GTK_LABEL(label), m);
}

/* What runs now, a line of its own. It's drawn, and isn't a label: a label whose words change has the whole window
 * measured and laid out again, and these change twice for every command. */
static char *running_now;

static PangoLayout *running_layout(GtkWidget *w, const char *what)
{
	PangoLayout *l = gtk_widget_create_pango_layout(w, NULL);
	g_autofree char *m = g_markup_printf_escaped("<small>Running now:  <tt>%s</tt></small>", what);
	pango_layout_set_markup(l, m, -1);
	pango_layout_set_ellipsize(l, PANGO_ELLIPSIZE_END);
	return l;
}

static gboolean on_running_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	if (running_now) {
		g_autoptr(PangoLayout) l = running_layout(w, running_now);
		pango_layout_set_width(l, gtk_widget_get_allocated_width(w) * PANGO_SCALE);
		gtk_render_layout(gtk_widget_get_style_context(w), cr, 0, 0, l);
	}
	return FALSE;
}

/* As high as a line of it, in the letters it has. */
static void on_running_style(GtkWidget *w, gpointer u)
{
	(void)u;
	int h, was;
	g_autoptr(PangoLayout) l = running_layout(w, "x");
	pango_layout_get_pixel_size(l, NULL, &h);
	gtk_widget_get_size_request(w, NULL, &was);
	if (h != was)
		gtk_widget_set_size_request(w, -1, h);
}

static void running(const char *what)
{
	if (!g_strcmp0(running_now, *what ? what : NULL))
		return;
	g_free(running_now);
	running_now = *what ? g_strdup(what) : NULL;
	gtk_widget_queue_draw(running_line);
}

static void text(GtkWidget *label, const char *t)
{
	if (g_strcmp0(gtk_label_get_label(GTK_LABEL(label)), t) || gtk_label_get_use_markup(GTK_LABEL(label)))
		gtk_label_set_text(GTK_LABEL(label), t);
}

static void copy_note(GtkButton *b, gpointer what)
{
	(void)b;
	gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD), what, -1);
}

/* What the team found and fixed, and what its owner wrote back, newest last: who says it, and below it the words, with their
 * lines as they were written (the agent puts U+2028 between them). They can be selected and copied: an address or a command is
 * easily mistyped. */
static void show_notes(gboolean *arrived)
{
	g_autofree char *text = NULL, *f = state_file("notes");
	g_file_get_contents(f, &text, NULL, NULL);
	g_auto(GStrv) lines = g_strsplit(text ? text : "", "\n", -1);
	int n = 0, all = 0;
	asked = FALSE;
	for (char **l = lines; *l; l++)
		if (**l) {
			asked = !g_str_has_prefix(*l, "you\t");
			n += asked, all++;
		}
	if (all == lines_shown)
		return;
	*arrived = notes_shown >= 0 && n > notes_shown;
	int old = lines_shown > 0 && all > lines_shown ? lines_shown : 0;     /* (these stay: something may be selected) */
	notes_shown = n, lines_shown = all;
	if (!old) {
		GList *kids = gtk_container_get_children(GTK_CONTAINER(notes_box));
		for (GList *k = kids; k; k = k->next)
			gtk_widget_destroy(k->data);
		g_list_free(kids);
	}
	for (char **l = lines; *l; l++) {
		if (!**l || old-- > 0)
			continue;
		char *tab = strchr(*l, '\t');
		const char *kind = tab ? (*tab = 0, *l) : "info", *said = tab ? tab + 1 : *l;
		const char *word = "G4 Linux team", *colour = "#3b6fb6";
		if (!strcmp(kind, "found"))
			word = "G4 Linux team \u00b7 Found", colour = "#b8730a";
		else if (!strcmp(kind, "fixed"))
			word = "G4 Linux team \u00b7 Fixed", colour = "#2e8b3e";
		else if (!strcmp(kind, "you"))
			word = "You", colour = "#8a56ac";
		g_auto(GStrv) parts = g_strsplit(said, "\u2028", -1);
		g_autofree char *what = g_strjoinv("\n", parts);
		GtkWidget *row = gtk_label_new(NULL);
		markup(row, "<span foreground='%s' weight='bold'>%s</span>\n%s", colour, word, what);
		gtk_label_set_xalign(GTK_LABEL(row), 0);
		gtk_label_set_line_wrap(GTK_LABEL(row), TRUE);
		gtk_label_set_line_wrap_mode(GTK_LABEL(row), PANGO_WRAP_WORD_CHAR);     /* (a long address would widen the window) */
		gtk_label_set_max_width_chars(GTK_LABEL(row), 58);
		gtk_label_set_selectable(GTK_LABEL(row), TRUE);
		GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
		GtkWidget *copy = gtk_button_new_from_icon_name("edit-copy-symbolic", GTK_ICON_SIZE_MENU);
		gtk_button_set_relief(GTK_BUTTON(copy), GTK_RELIEF_NONE);
		gtk_widget_set_valign(copy, GTK_ALIGN_START);
		gtk_widget_set_tooltip_text(copy, "Copy");
		atk_object_set_name(gtk_widget_get_accessible(copy), "Copy");
		g_signal_connect_data(copy, "clicked", G_CALLBACK(copy_note), g_strdup(what), (GClosureNotify)(void (*)(void))g_free, 0);
		gtk_box_pack_start(GTK_BOX(line), row, TRUE, TRUE, 0);
		gtk_box_pack_end(GTK_BOX(line), copy, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(notes_box), line, FALSE, FALSE, 0);
	}
	gtk_widget_show_all(notes_box);
	g_autofree char *title = g_strdup_printf("Found and Fixed (%d)", n);
	gtk_container_child_set(GTK_CONTAINER(views), notes_page, "title", title, NULL);
	if (*arrived)
		gtk_stack_set_visible_child(GTK_STACK(views), notes_page);
}

/* The newest one in sight, whenever there is more than there was; from its start, if it has more lines than fit. */
static void notes_to_end(GtkAdjustment *v, gpointer u)
{
	static double was;
	(void)u;
	double upper = gtk_adjustment_get_upper(v);
	if (upper > was) {
		g_autoptr(GList) kids = gtk_container_get_children(GTK_CONTAINER(notes_box));
		GtkWidget *last = kids ? g_list_last(kids)->data : NULL;
		int high = 0;
		if (last)
			gtk_widget_get_preferred_height_for_width(last, gtk_widget_get_allocated_width(notes_box), NULL, &high);
		gtk_adjustment_set_value(v, upper - MAX(gtk_adjustment_get_page_size(v), high + 8));
	}
	was = upper;
}

/* ---- Writing back to the team ----
 * The agent has a socket in the state folder while the team can read what's written, and only the one who started
 * the session may write to it. It puts the words among the notes, where the window finds them, and sends them on. */
#define REPLY_MOST 580          /* characters: as many as in a note from the team */

static gboolean can_reply(void)
{
	g_autofree char *f = state_file("reply");
	return access(f, W_OK) == 0;
}

static gboolean has_words(const char *t)
{
	for (; *t; t = g_utf8_next_char(t))
		if (g_unichar_isgraph(g_utf8_get_char(t)))
			return TRUE;
	return FALSE;
}

static void reply_say(void)
{
	text(reply_says, gtk_entry_get_text_length(GTK_ENTRY(reply_text)) >= REPLY_MOST
			 ? "That's as much as fits in one message. Send it, then carry on in the next."
			 : asked ? "The G4 Linux team has written to you. You can answer here:" : "You can write to the G4 Linux team here:");
}

/* A text field of GTK's hides the pointer at a key, and it's shown again only once the program has seen it move. Until
 * then it's missing, over the whole window if the program is busy just then. Here it stays in sight: the field's own
 * window has its pointer for text again as soon as something was typed. */
static void keep_pointer(void)
{
	GdkWindow *in = gtk_widget_get_window(reply_text);
	if (!in)
		return;
	g_autoptr(GList) own = gdk_window_get_children_with_user_data(in, reply_text);
	g_autoptr(GdkCursor) c = gdk_cursor_new_from_name(gtk_widget_get_display(reply_text), "text");
	for (GList *l = own; l; l = l->next)
		gdk_window_set_cursor(l->data, c);
}

static void on_reply_typed(GtkEditable *e, gpointer u)
{
	(void)e; (void)u;
	keep_pointer();
	gtk_widget_set_sensitive(reply_send, has_words(gtk_entry_get_text(GTK_ENTRY(reply_text))));
	reply_say();
}

static void on_reply(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	const char *t = gtk_entry_get_text(GTK_ENTRY(reply_text));
	g_autofree char *f = state_file("reply");
	struct sockaddr_un to = {.sun_family = AF_UNIX};
	if (!has_words(t))
		return;
	int s = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	gboolean sent = s >= 0 && g_strlcpy(to.sun_path, f, sizeof to.sun_path) < sizeof to.sun_path &&
			sendto(s, t, strlen(t), 0, (struct sockaddr *)&to, sizeof to) >= 0;
	if (s >= 0)
		close(s);
	if (sent) {
		gtk_entry_set_text(GTK_ENTRY(reply_text), "");
		gtk_stack_set_visible_child(GTK_STACK(views), notes_page);
	} else
		text(reply_says, "That wasn't sent. Please try again in a moment.");
	gtk_widget_grab_focus(reply_text);
}

/* Every command the team ran, as it ran. The log only grows while a session lasts, so
 * only what is new is read, and it's added at the end once Everything Run is in front:
 * reading it all and laying it all out again for each command cost a G4 most of a second
 * each time, 20-30% of its processor while the team worked. The view keeps the last LOG_KEEP lines or a quarter more (the
 * count in its title is of them all), and follows the end only if it was showing the end. */
#define LOG_KEEP 400
static struct {
	guint64 ino;            /* which log (a new session writes a new one) */
	gint64 read;            /* how much of it has been read */
	GString *partial;       /* the start of a line not yet ended */
	int count;
	gboolean refused, any;
	gboolean follow;        /* following the end, unless its owner has scrolled away from it */
	GString *waiting;       /* read, and not in the view yet: put there once Everything Run is in front */
	int lines;              /* ...how many lines that is */
	gboolean instead;       /* ...so many that nothing of what the view has is kept */
} lg = {.follow = TRUE};

/* To the end of Everything Run, once what was added is laid out: the scroll bar moved
 * to its end, when nothing more pressing is left to do. (The text view's own scrolling
 * to a mark works out where every line is again, and costs a G4 several times more.) */
static guint to_end_id;

static gboolean to_end_now(gpointer u)
{
	(void)u;
	to_end_id = 0;
	GtkAdjustment *v = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(log_view));
	double end = gtk_adjustment_get_upper(v) - gtk_adjustment_get_page_size(v);
	if (gtk_adjustment_get_value(v) < end)
		gtk_adjustment_set_value(v, end);
	return G_SOURCE_REMOVE;
}

static void log_to_end(void)
{
	if (!to_end_id)
		to_end_id = g_idle_add_full(G_PRIORITY_LOW, to_end_now, NULL, NULL);
}

/* Its owner scrolled Everything Run (wheel, scroll bar or keys): it follows the end again
 * only if they went back to it. (Only their scrolling counts: the view moves by itself
 * while it lays out what was added, which says nothing of what they want.) */
static gboolean check_follow(gpointer u)
{
	(void)u;
	GtkAdjustment *v = gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(log_view));
	lg.follow = gtk_adjustment_get_value(v) + gtk_adjustment_get_page_size(v) >= gtk_adjustment_get_upper(v) - 4;
	return G_SOURCE_REMOVE;
}

static gboolean on_log_scrolled(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)e; (void)u;
	g_timeout_add(150, check_follow, NULL);
	return FALSE;
}

/* What was read is put into Everything Run while it's in front, and otherwise as it comes there: what nobody looks at
 * needn't be laid out. */
static void log_fill(void)
{
	if (!lg.waiting || !lg.waiting->len || !gtk_widget_get_mapped(log_view))
		return;
	GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(log_view));
	if (lg.instead)
		gtk_text_buffer_set_text(b, "", 0);
	GtkTextIter end;
	gtk_text_buffer_get_end_iter(b, &end);
	gtk_text_buffer_insert(b, &end, lg.waiting->str, lg.waiting->len);
	g_string_truncate(lg.waiting, 0);
	lg.lines = 0, lg.instead = FALSE;
	int lines = gtk_text_buffer_get_line_count(b);
	if (lines > LOG_KEEP + LOG_KEEP / 4) {      /* (now and then, not every line) */
		GtkTextIter a, z;
		gtk_text_buffer_get_start_iter(b, &a);
		gtk_text_buffer_get_iter_at_line(b, &z, lines - LOG_KEEP);
		gtk_text_buffer_delete(b, &a, &z);
	}
	if (lg.follow)
		log_to_end();
}

/* The lines of OUT wait for that, the last LOG_KEEP of them or a quarter more. */
static void log_wait(const GString *out)
{
	if (!lg.waiting)
		lg.waiting = g_string_new(NULL);
	g_string_append_len(lg.waiting, out->str, out->len);
	for (gsize i = 0; i < out->len; i++)
		lg.lines += out->str[i] == '\n';
	if (lg.lines > LOG_KEEP + LOG_KEEP / 4) {
		const char *at = lg.waiting->str;
		for (; lg.lines >= LOG_KEEP; lg.lines--)
			at = strchr(at, '\n') + 1;
		g_string_erase(lg.waiting, 0, at - lg.waiting->str);
		lg.instead = TRUE;
	}
}

/* Everything Run comes to the front, and what waited is put in. It may be a lot: the view goes to the end by itself then,
 * and works out where the lines before are afterwards. */
static void on_log_mapped(GtkWidget *w, gpointer u)
{
	(void)u;
	log_fill();
	if (lg.follow) {
		GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(w));
		GtkTextIter end;
		gtk_text_buffer_get_end_iter(b, &end);
		GtkTextMark *m = gtk_text_buffer_get_mark(b, "end");
		if (!m)         /* (it stays behind whatever is added) */
			m = gtk_text_buffer_create_mark(b, "end", &end, FALSE);
		gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(w), m, 0, FALSE, 0, 0);
	}
}

static void on_view_shown(GObject *o, GParamSpec *p, gpointer u)
{
	(void)o; (void)p; (void)u;
	if (gtk_stack_get_visible_child(GTK_STACK(views)) == log_page && lg.follow)
		log_to_end();
}

/* The count in Everything Run's tab: at once the first time, then at most every ten
 * seconds (a new title makes a new button inside the tabs, and the window is laid out
 * again: too much to do for every command). */
static guint title_id;
static gint64 title_at;

static gboolean log_title_now(gpointer u)
{
	(void)u;
	title_id = 0;
	title_at = g_get_monotonic_time();
	g_autofree char *title = g_strdup_printf("Everything Run (%d)", lg.count);
	gtk_container_child_set(GTK_CONTAINER(views), log_page, "title", title, NULL);
	return G_SOURCE_REMOVE;
}

static void log_title(gboolean now)
{
	gint64 wait = title_at + 10 * G_USEC_PER_SEC - g_get_monotonic_time();
	if (now || wait <= 0) {
		if (title_id)
			g_source_remove(title_id);
		log_title_now(NULL);
	} else if (!title_id)
		title_id = g_timeout_add_seconds(wait / G_USEC_PER_SEC + 1, log_title_now, NULL);
}

static void log_add(GString *out, const char *line)
{
	g_auto(GStrv) f = g_strsplit(line, "\t", 3);
	if (!f[0] || !f[1])
		return;
	const char *nl = lg.any || out->len ? "\n" : "";
	if (!strcmp(f[0], "ran")) {
		g_string_append_printf(out, "%s› %s", nl, f[1]);
		lg.count++;
	} else if (!strcmp(f[0], "done") && f[2]) {
		double sec = g_ascii_strtod(f[2], NULL) / 1000;
		if (strcmp(f[1], "0"))
			g_string_append_printf(out, "   (exit %s, %.1f s)", f[1], sec);
		else
			g_string_append_printf(out, "   (%.1f s)", sec);
	} else if (!strcmp(f[0], "put")) {
		g_string_append_printf(out, "%s› copied a file to %s", nl, f[1]);
		lg.count++;
	} else if (!strcmp(f[0], "sent")) {
		g_string_append_printf(out, "%s› sent %s to the team", nl, f[1]);
		lg.count++;
	} else if (!strcmp(f[0], "refused")) {
		g_string_append_printf(out, "%s✕ refused %s", nl, f[1]);
		lg.refused = TRUE;
	}
}

static void show_log(void)
{
	GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(log_view));
	g_autofree char *path = state_file("log");
	GStatBuf st;
	gboolean have = g_stat(path, &st) == 0;
	if (!lg.partial)
		lg.partial = g_string_new(NULL);
	if (!have || (guint64)st.st_ino != lg.ino || st.st_size < lg.read) {
		/* No log, or a new one: start again. */
		if (lg.read || lg.any)
			gtk_text_buffer_set_text(b, "", 0);
		if (lg.waiting)
			g_string_truncate(lg.waiting, 0);
		lg.lines = 0, lg.instead = FALSE;
		lg.ino = have ? (guint64)st.st_ino : 0;
		lg.read = 0, lg.count = 0, lg.refused = lg.any = FALSE, lg.follow = TRUE;
		g_string_truncate(lg.partial, 0);
	}
	int before = lg.count;
	if (have && st.st_size > lg.read) {
		FILE *fp = g_fopen(path, "rb");
		if (fp && fseek(fp, lg.read, SEEK_SET) == 0) {
			char chunk[8192];
			size_t n;
			while ((n = fread(chunk, 1, sizeof chunk, fp)) > 0) {
				g_string_append_len(lg.partial, chunk, n);
				lg.read += n;
			}
		}
		if (fp)
			fclose(fp);
		/* The whole lines, rendered; a line not yet ended waits for the rest. */
		GString *out = g_string_new(NULL);
		char *start = lg.partial->str, *nl;
		while ((nl = strchr(start, '\n'))) {
			*nl = 0;
			log_add(out, start);
			start = nl + 1;
		}
		g_string_erase(lg.partial, 0, start - lg.partial->str);
		if (out->len) {
			lg.any = TRUE;
			log_wait(out);
			log_fill();
		}
		g_string_free(out, TRUE);
	}
	if (lg.count != before || commands_shown < 0)
		log_title(commands_shown < 0 || before == 0);
	commands_shown = lg.count + lg.refused;
}

/* When to look again. When a file of the session changes: the state folder is watched
 * (inotify, through a GFileMonitor), and a quarter of a second later, once the agent has
 * finished writing, the window catches up. And every 30 s while a session is on, for the
 * time left and to see that the agent is still there. With no session nothing wakes the
 * window at all until something happens. */
static gboolean refresh(gpointer u);
static guint soon_id, tick_id;

static gboolean refresh_soon(gpointer u)
{
	(void)u;
	soon_id = 0;
	refresh(GINT_TO_POINTER(1));
	return G_SOURCE_REMOVE;
}

static void on_state_changed(GFileMonitor *m, GFile *f, GFile *other, GFileMonitorEvent e, gpointer u)
{
	(void)m; (void)f; (void)other; (void)e; (void)u;
	if (!soon_id)
		soon_id = g_timeout_add(250, refresh_soon, NULL);
}

static gboolean refresh_tick(gpointer u)
{
	(void)u;
	refresh(GINT_TO_POINTER(1));
	return G_SOURCE_CONTINUE;
}

static void watch_state(void)
{
	g_autoptr(GFile) dir = g_file_new_for_path(state_dir);
	GFileMonitor *m = g_file_monitor_directory(dir, G_FILE_MONITOR_NONE, NULL, NULL);
	if (m)
		g_signal_connect(m, "changed", G_CALLBACK(on_state_changed), NULL);
	else                    /* (can't be watched: looked at every few seconds instead) */
		g_timeout_add_seconds(3, refresh_tick, NULL);
}

static gboolean refresh(gpointer u)
{
	static char *last;
	static gint64 drawn;
	gint64 now_us = g_get_monotonic_time();
	g_autofree char *sig = signature();
	if (u && !busy && last && !strcmp(sig, last) && now_us - drawn < 30 * G_USEC_PER_SEC)
		return G_SOURCE_CONTINUE;
	g_free(last);
	last = g_strdup(sig);
	drawn = now_us;
	g_autoptr(GHashTable) s = read_state();
	const char *status = get(s, "status"), *id = get(s, "id"), *error = get(s, "error");
	gboolean alive = agent_running();
	if (!*status || (!alive && strcmp(status, "error") && strcmp(status, "paused")))
		status = *status ? "ended" : "off";
	long now = time(NULL), left = atol(get(s, "expires")) - now;
	long checked = atol(get(s, "checked")), ago = atol(get(s, "team_ago"));
	if (*get(s, "team_ago") && ago >= 0 && checked)
		ago += now - checked;
	g_autofree char *left_text = span(left), *ago_text = span(ago);
	gboolean active = !strcmp(status, "connecting") || !strcmp(status, "waiting") || !strcmp(status, "working") ||
			  !strcmp(status, "reconnecting") || !strcmp(status, "paused");

	if (!strcmp(status, "connecting")) {
		set_dot(.92, .66, .13);
		markup(status_title, "<b>Connecting to G4 Linux…</b>");
		text(status_detail, "");
	} else if (!strcmp(status, "waiting") || (!strcmp(status, "working") && (ago < 0 || ago > 120))) {
		set_dot(.20, .72, .29);
		markup(status_title, "<b>Connected</b>: %s", !strcmp(status, "waiting") ? "waiting for the G4 Linux team"
		       : "the G4 Linux team has stepped away");
		markup(status_detail, "This session's code is <b>%s</b>. It ends by itself in %s.", id, left_text);
	} else if (!strcmp(status, "working")) {
		set_dot(.20, .72, .29);
		markup(status_title, "<b>Connected</b>: the G4 Linux team is working on this Mac");
		markup(status_detail, "Session <b>%s</b>, %s left.", id, left_text);
	} else if (!strcmp(status, "reconnecting")) {
		set_dot(.92, .66, .13);
		markup(status_title, "<b>Reconnecting…</b>");
		markup(status_detail, "This Mac can't reach G4 Linux's website just now (%s). It keeps trying.", error);
	} else if (!strcmp(status, "paused")) {
		set_dot(.92, .66, .13);
		markup(status_title, "<b>Paused</b> while the Mac restarts");
		markup(status_detail, "Session %s carries on once the Mac is back up.", id);
	} else if (!strcmp(status, "error")) {
		set_dot(.85, .22, .2);
		markup(status_title, "<b>Couldn't connect</b>");
		markup(status_detail, "%s", *error ? error : "G4 Linux's website didn't answer. Is this Mac online?");
	} else if (!strcmp(status, "ended")) {
		set_dot(.6, .6, .6);
		markup(status_title, "<b>Not connected</b>: the session has ended");
		text(status_detail, notes_shown > 0 ? "What the team found and fixed is below." : "");
	} else {
		set_dot(.6, .6, .6);
		markup(status_title, "<b>Not connected</b>");
		text(status_detail,
				   "Start a session and the G4 Linux team can look into and fix problems on this Mac while you watch. "
				   "Every command they run shows here, and Stop ends it at once. You choose how long it may "
				   "last, from four hours to two days, and it carries on if the Mac restarts.");
	}
	/* What runs now: its line kept while the session lasts, empty between commands. (No more of it than the line has room
	 * for: the rest would be cut off anyway, after being laid out.) */
	const char *command = get(s, "running");
	g_autofree char *start = g_utf8_strlen(command, -1) > 110 ? g_utf8_substring(command, 0, 110) : NULL;
	g_autofree char *cut = start ? g_strconcat(start, "…", NULL) : NULL;
	running(cut ? cut : command);
	gtk_widget_set_visible(running_line, active);
	gtk_widget_set_visible(start_button, !active);
	gtk_widget_set_visible(stop_button, active);
	gtk_widget_set_sensitive(start_button, !busy);
	gtk_widget_set_sensitive(stop_button, !busy);
	GApplication *app = g_application_get_default();   /* (Session's items: as the buttons) */
	GAction *a;
	if (app && (a = g_action_map_lookup_action(G_ACTION_MAP(app), "start-session")))
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), !active && !busy);
	if (app && (a = g_action_map_lookup_action(G_ACTION_MAP(app), "stop-session")))
		g_simple_action_set_enabled(G_SIMPLE_ACTION(a), active && !busy);

	gboolean arrived = FALSE;
	show_notes(&arrived);
	show_log();
	gboolean any = lines_shown > 0 || commands_shown > 0;
	gtk_widget_set_visible(switcher, any);
	gtk_widget_set_visible(views, any);
	reply_say();
	gtk_widget_set_visible(reply_box, active && alive && can_reply());
	if (!active && gtk_entry_get_text_length(GTK_ENTRY(reply_text)))
		gtk_entry_set_text(GTK_ENTRY(reply_text), "");
	if (arrived)              /* something found or fixed: show its owner */
		gtk_window_present(GTK_WINDOW(win));
	if (active && !tick_id)
		tick_id = g_timeout_add_seconds(30, refresh_tick, NULL);
	else if (!active && tick_id) {
		g_source_remove(tick_id);
		tick_id = 0;
	}
	return G_SOURCE_CONTINUE;
}

/* ---- Starting and stopping, as root (pkexec asks for the owner's password) ---- */

static void on_started(GObject *o, GAsyncResult *res, gpointer u)
{
	(void)u;
	g_autofree char *out = NULL, *err = NULL;
	GSubprocess *p = G_SUBPROCESS(o);
	busy = FALSE;
	if (g_subprocess_communicate_utf8_finish(p, res, &out, &err, NULL) && g_subprocess_get_exit_status(p) != 0) {
		int code = g_subprocess_get_exit_status(p);
		/* 126 and 127: pkexec, when the password was not given. */
		const char *why = code == 126 || code == 127 ? "The session needs your password to start." : (err && *err ? err : "");
		GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_OK,
						      "The help session didn't start");
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", why);
		gtk_dialog_run(GTK_DIALOG(d));
		gtk_widget_destroy(d);
	}
	refresh(NULL);
}

static void as_root(const char *const *argv)
{
	g_autoptr(GError) e = NULL;
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &e);
	if (!p) {
		g_warning("%s", e->message);
		return;
	}
	busy = TRUE;
	g_subprocess_communicate_utf8_async(p, NULL, NULL, on_started, NULL);
	refresh(NULL);
}

/* How long a session may last, in hours: its owner chooses each time (g4-help-agent and the website take 1 to 48). */
static const int HOURS[] = {4, 8, 12, 24, 48};

/* The choice shown first: four hours, or help.conf's hours=N where it's one of these. */
static int usual_hours(void)
{
	g_autofree char *conf = NULL;
	const char *f = g_getenv("G4_HELP_CONF");
	if (g_file_get_contents(f ? f : "/etc/g4linux/help.conf", &conf, NULL, NULL)) {
		g_auto(GStrv) lines = g_strsplit(conf, "\n", -1);
		for (char **l = lines; *l; l++) {
			int h;
			if (sscanf(*l, " hours = %d", &h) == 1)
				for (guint i = 0; i < G_N_ELEMENTS(HOURS); i++)
					if (HOURS[i] == h)
						return i;
		}
	}
	return 0;
}

static void on_start(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
					      "Let the G4 Linux team work on this Mac?");
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
		"While the session runs, the team can run any command on this Mac, as its administrator, to find and "
		"fix problems: you will see every one here. They can't see your screen, and they look only at what "
		"they need. Stop ends the session at once.");
	/* Longer than four hours: overnight, say, or while its owner is away. */
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *box = gtk_combo_box_text_new();
	GtkWidget *l = gtk_label_new_with_mnemonic("It ends by _itself after");
	for (guint i = 0; i < G_N_ELEMENTS(HOURS); i++) {
		g_autofree char *t = g_strdup_printf("%d hours", HOURS[i]);
		gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(box), t);
	}
	gtk_combo_box_set_active(GTK_COMBO_BOX(box), usual_hours());
	gtk_label_set_mnemonic_widget(GTK_LABEL(l), box);
	gtk_box_pack_start(GTK_BOX(row), l, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(row), box, FALSE, FALSE, 0);
	gtk_widget_show_all(row);
	gtk_container_add(GTK_CONTAINER(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d))), row);
	gtk_dialog_add_buttons(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL, "Start Session", GTK_RESPONSE_ACCEPT, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	/* (The hours come first, and would have the keyboard: Return would open them, not start.) */
	gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT));
	int r = gtk_dialog_run(GTK_DIALOG(d)), at = gtk_combo_box_get_active(GTK_COMBO_BOX(box));
	gtk_widget_destroy(d);
	if (r != GTK_RESPONSE_ACCEPT)
		return;
	notes_shown = -1, commands_shown = -1, lines_shown = -1;
	g_autofree char *hours = g_strdup_printf("%d", HOURS[CLAMP(at, 0, (int)G_N_ELEMENTS(HOURS) - 1)]);
	const char *argv[] = {"pkexec", AGENT, "start", hours, NULL};
	as_root(argv);
}

static void on_stop(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	const char *argv[] = {"pkexec", STOPPER, NULL};
	as_root(argv);
}

/* ---- Send a Report: the checks, then g4-report ---- */

typedef struct {
	const char *key, *title, *text, *action;
	const char *answers[3];           /* the buttons; the answers recorded are their labels, lowercased */
} Check;

static const Check CHECKS[] = {
	{"sound", "Sound", "Press Play: G4 Linux's chime should come from the speakers (or headphones).", "Play",
	 {"Heard It", "Silence", NULL}},
	{"volume_keys", "Volume keys", "Press the keys with the speaker symbols. A picture of the volume should "
	 "appear, and the sound get louder, quieter and mute.", NULL, {"They Work", "They Don't", NULL}},
	{"brightness_keys", "Brightness keys", "Press the keys with the sun symbols. The screen should get "
	 "brighter and dimmer.", NULL, {"They Work", "They Don't", NULL}},
	{"wifi", "Wi-Fi", NULL, NULL, {"It Works", "It Doesn't", "Didn't Try"}},
	{"trackpad", "Trackpad", "Move the pointer, tap to click, and drag a window by its title. Does it all "
	 "feel right?", NULL, {"Yes", "No", NULL}},
	{"sleep", "Sleep", "Close the lid for ten seconds and open it again (or choose Sleep from the G4 menu, "
	 "then press a key). Did the Mac wake up properly, with its screen, sound and Wi-Fi?", NULL,
	 {"Yes", "No", "Didn't Try"}},
};
#define N_CHECKS ((int)G_N_ELEMENTS(CHECKS))

static struct {
	GtkWidget *win, *title, *text, *action, *answers, *other, *other_scroll, *send, *spin, *step;
	int at;
	char *answer[N_CHECKS];
} rep;

static char *wifi_text(void)
{
	g_autoptr(GDir) d = g_dir_open("/sys/class/net", 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		g_autofree char *phy = g_strdup_printf("/sys/class/net/%s/phy80211", n);
		if (g_file_test(phy, G_FILE_TEST_EXISTS))
			return g_strdup("This Mac's Wi-Fi card is working. Can you join your network from the Wi-Fi "
					"menu, and open web pages?");
	}
	return g_strdup("G4 Linux found no working Wi-Fi card. If this Mac has an AirPort card, choose "
			"\"It Doesn't\".");
}

static void play_chime(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	const char *argv[] = {"aplay", "-q", DATA "/sounds/welcome.wav", NULL};
	g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
		      NULL, NULL, NULL, NULL);
}

static void on_answer(GtkButton *b, gpointer u);

static void show_check(void)
{
	GList *kids = gtk_container_get_children(GTK_CONTAINER(rep.answers));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	g_autofree char *step = g_strdup_printf("%d of %d", MIN(rep.at + 1, N_CHECKS + 1), N_CHECKS + 1);
	gtk_label_set_text(GTK_LABEL(rep.step), step);
	if (rep.at < N_CHECKS) {
		const Check *c = &CHECKS[rep.at];
		markup(rep.title, "<span size='15000' weight='600'>%s</span>", c->title);
		g_autofree char *wifi = !strcmp(c->key, "wifi") ? wifi_text() : NULL;
		gtk_label_set_text(GTK_LABEL(rep.text), wifi ? wifi : c->text);
		gtk_widget_set_visible(rep.action, c->action != NULL);
		gtk_widget_hide(rep.other_scroll);
		gtk_widget_hide(rep.send);
		for (int i = 2; i >= 0; i--)
			if (c->answers[i]) {
				GtkWidget *a = gtk_button_new_with_label(c->answers[i]);
				g_signal_connect(a, "clicked", G_CALLBACK(on_answer), (gpointer)c->answers[i]);
				gtk_box_pack_end(GTK_BOX(rep.answers), a, FALSE, FALSE, 0);
			}
		gtk_widget_show_all(rep.answers);
		return;
	}
	markup(rep.title, "<span size='15000' weight='600'>Anything else?</span>");
	gtk_label_set_text(GTK_LABEL(rep.text), "Anything else that doesn't work as it should, in your own words "
			   "(you can leave this empty). Then Send: the report holds this Mac's hardware, disks, drivers and "
			   "error messages, and where in the Browser's engine a page stopped by itself, without which page that was, your name, files, "
			   "passwords, network names, addresses or serial numbers.");
	gtk_widget_hide(rep.action);
	gtk_widget_show(rep.other_scroll);
	gtk_widget_show(rep.send);
	gtk_widget_grab_focus(rep.other);
}

static void on_answer(GtkButton *b, gpointer u)
{
	(void)b;
	g_free(rep.answer[rep.at]);
	rep.answer[rep.at] = g_ascii_strdown(u, -1);
	rep.at++;
	show_check();
}

static void on_sent(GObject *o, GAsyncResult *res, gpointer file)
{
	g_autofree char *out = NULL, *err = NULL;
	GSubprocess *p = G_SUBPROCESS(o);
	gboolean ran = g_subprocess_communicate_utf8_finish(p, res, &out, &err, NULL);
	g_unlink(file);
	g_free(file);
	const char *sent = out ? strstr(out, "Sent to G4 Linux: ") : NULL;
	if (ran && g_subprocess_get_exit_status(p) == 0 && sent) {
		g_autofree char *id = g_strstrip(g_strdup(sent + strlen("Sent to G4 Linux: ")));
		markup(report_result, "<span foreground='#2e8b3e' weight='bold'>Sent. Thank you!</span>  Your report is %s.", id);
		gtk_widget_destroy(rep.win);
		rep.win = NULL;
	} else {
		int code = ran ? g_subprocess_get_exit_status(p) : -1;
		g_autofree char *why = code == 126 || code == 127 ? g_strdup("The report needs your password, to read the system's logs.")
			: g_strdup(err && *err ? g_strstrip(err) : "G4 Linux's website didn't answer. Is this Mac online?");
		markup(report_result, "<span foreground='#b8730a' weight='bold'>Not sent.</span>  %s", why);
		if (rep.win) {
			gtk_widget_set_sensitive(rep.send, TRUE);
			gtk_spinner_stop(GTK_SPINNER(rep.spin));
		}
	}
	gtk_widget_show(report_result);
	gtk_widget_set_sensitive(report_button, TRUE);
}

static void on_send(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	GString *a = g_string_new(NULL);
	for (int i = 0; i < N_CHECKS; i++)
		g_string_append_printf(a, "%s=%s\n", CHECKS[i].key, rep.answer[i] ? rep.answer[i] : "skipped");
	GtkTextBuffer *tb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(rep.other));
	GtkTextIter s, e;
	gtk_text_buffer_get_bounds(tb, &s, &e);
	g_autofree char *other = gtk_text_buffer_get_text(tb, &s, &e, FALSE);
	g_strdelimit(other, "\n\r", ' ');
	g_string_append_printf(a, "other=%s\n", g_strstrip(other));
	char *file = NULL;
	int fd = g_file_open_tmp("g4-help-answers-XXXXXX", &file, NULL);
	if (fd < 0) {
		g_string_free(a, TRUE);
		return;
	}
	if (write(fd, a->str, a->len) != (ssize_t)a->len)
		g_warning("could not write the answers");
	close(fd);
	g_string_free(a, TRUE);
	g_autoptr(GError) err = NULL;
	const char *argv[] = {"pkexec", REPORT, "--web", file, NULL};
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, &err);
	if (!p) {
		g_unlink(file);
		g_free(file);
		return;
	}
	gtk_widget_set_sensitive(rep.send, FALSE);
	gtk_spinner_start(GTK_SPINNER(rep.spin));
	g_subprocess_communicate_utf8_async(p, NULL, NULL, on_sent, file);
}

static void on_report(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	if (rep.win) {
		gtk_window_present(GTK_WINDOW(rep.win));
		return;
	}
	rep.at = 0;
	rep.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(rep.win), "Send a Report");
	gtk_window_set_transient_for(GTK_WINDOW(rep.win), GTK_WINDOW(win));
	gtk_window_set_position(GTK_WINDOW(rep.win), GTK_WIN_POS_CENTER_ON_PARENT);
	gtk_window_set_type_hint(GTK_WINDOW(rep.win), GDK_WINDOW_TYPE_HINT_DIALOG);
	gtk_window_set_default_size(GTK_WINDOW(rep.win), 460, -1);
	gtk_window_set_resizable(GTK_WINDOW(rep.win), FALSE);
	g_signal_connect(rep.win, "destroy", G_CALLBACK(gtk_widget_destroyed), &rep.win);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	gtk_container_set_border_width(GTK_CONTAINER(box), 20);
	gtk_container_add(GTK_CONTAINER(rep.win), box);
	GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	rep.title = gtk_label_new(NULL);
	rep.step = gtk_label_new(NULL);
	gtk_style_context_add_class(gtk_widget_get_style_context(rep.step), "dim-label");
	gtk_box_pack_start(GTK_BOX(head), rep.title, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(head), rep.step, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), head, FALSE, FALSE, 0);
	rep.text = gtk_label_new(NULL);
	gtk_label_set_line_wrap(GTK_LABEL(rep.text), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(rep.text), 52);
	gtk_label_set_xalign(GTK_LABEL(rep.text), 0);
	gtk_box_pack_start(GTK_BOX(box), rep.text, FALSE, FALSE, 0);
	rep.action = gtk_button_new_with_label("Play");
	gtk_widget_set_halign(rep.action, GTK_ALIGN_START);
	g_signal_connect(rep.action, "clicked", G_CALLBACK(play_chime), NULL);
	gtk_box_pack_start(GTK_BOX(box), rep.action, FALSE, FALSE, 0);
	rep.other = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(rep.other), GTK_WRAP_WORD_CHAR);
	rep.other_scroll = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(rep.other_scroll), GTK_SHADOW_IN);
	gtk_widget_set_size_request(rep.other_scroll, -1, 90);
	gtk_container_add(GTK_CONTAINER(rep.other_scroll), rep.other);
	gtk_box_pack_start(GTK_BOX(box), rep.other_scroll, FALSE, FALSE, 0);
	GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	rep.spin = gtk_spinner_new();
	rep.answers = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	rep.send = gtk_button_new_with_label("Send Report");
	gtk_style_context_add_class(gtk_widget_get_style_context(rep.send), "suggested-action");
	g_signal_connect(rep.send, "clicked", G_CALLBACK(on_send), NULL);
	gtk_box_pack_start(GTK_BOX(foot), rep.spin, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), rep.send, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), rep.answers, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), foot, FALSE, FALSE, 6);
	gtk_widget_show_all(box);
	show_check();                   /* (first: the window is placed for what's in it, all of it on the screen with larger text) */
	gtk_widget_show(rep.win);
	gtk_widget_set_sensitive(report_button, TRUE);
}

/* ---- Ideas: a few lines for the team, and what became of others' (g4-idea) ---- */

static GSubprocess *idea_run(const char *what, const char *id, GSubprocessFlags more)
{
	const char *tool = g_getenv("G4_HELP_IDEA");
	const char *argv[] = {tool ? tool : IDEA, what, id, NULL};
	return g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE | more, NULL);
}

/* What g4-idea said: its answer, or NULL and why not. */
static char *idea_answer(GObject *o, GAsyncResult *res, char **why)
{
	char *out = NULL;
	g_autofree char *err = NULL;
	gboolean ran = g_subprocess_communicate_utf8_finish(G_SUBPROCESS(o), res, &out, &err, NULL);
	if (ran && g_subprocess_get_if_exited(G_SUBPROCESS(o)) && g_subprocess_get_exit_status(G_SUBPROCESS(o)) == 0)
		return out;
	g_free(out);
	*why = g_strdup(err && *g_strstrip(err) ? err : "G4 Linux's website didn't answer.");
	return NULL;
}

/* The ideas this person has said they'd like too: a line each. */
static char *liked_file(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "ideas-liked", NULL);
}

static gboolean liked(const char *id)
{
	g_autofree char *f = liked_file(), *text = NULL;
	if (!g_file_get_contents(f, &text, NULL, NULL))
		return FALSE;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	return g_strv_contains((const char *const *)lines, id);
}

static void like_button(GtkWidget *b, long n, gboolean mine)
{
	g_autofree char *t = mine ? g_strdup_printf(n > 1 ? "\342\234\223 You and %ld more" : "\342\234\223 You'd like this", n - 1)
		: n > 0 ? g_strdup_printf("I'd Like This Too (%ld)", n) : g_strdup("I'd Like This Too");
	gtk_button_set_label(GTK_BUTTON(b), t);
	gtk_widget_set_sensitive(b, !mine);
}

static void on_liked(GObject *o, GAsyncResult *res, gpointer button)
{
	g_autofree char *why = NULL, *n = idea_answer(o, res, &why);
	GtkWidget *b = button;
	const char *id = g_object_get_data(G_OBJECT(b), "idea");
	if (n) {
		g_autofree char *f = liked_file(), *dir = g_path_get_dirname(f), *old = NULL;
		g_mkdir_with_parents(dir, 0755);
		(void)g_file_get_contents(f, &old, NULL, NULL);
		g_autofree char *all = g_strdup_printf("%s%s\n", old ? old : "", id);
		g_file_set_contents(f, all, -1, NULL);
		like_button(b, strtol(n, NULL, 10), TRUE);
	} else {
		gtk_widget_set_sensitive(b, TRUE);
		gtk_widget_set_tooltip_text(b, why);
	}
	g_object_unref(b);
}

static void on_like(GtkButton *b, gpointer u)
{
	(void)u;
	GSubprocess *p = idea_run("like", g_object_get_data(G_OBJECT(b), "idea"), 0);
	if (!p)
		return;
	gtk_widget_set_sensitive(GTK_WIDGET(b), FALSE);
	g_subprocess_communicate_utf8_async(p, NULL, NULL, on_liked, g_object_ref(b));
	g_object_unref(p);
}

static GtkWidget *wrapped(const char *text);

static void ideas_say(const char *text)
{
	GList *kids = gtk_container_get_children(GTK_CONTAINER(ideas_box));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	if (!text)
		return;
	GtkWidget *l = wrapped(text);
	gtk_style_context_add_class(gtk_widget_get_style_context(l), "dim-label");
	gtk_box_pack_start(GTK_BOX(ideas_box), l, FALSE, FALSE, 0);
	gtk_widget_show_all(ideas_box);
}

static gboolean ideas_there, ideas_asked;

static void on_ideas(GObject *o, GAsyncResult *res, gpointer u)
{
	(void)u;
	static const char *const STATES[][2] = {{"building", "Being built"}, {"looking", "Being looked at"}, {"done", "Done"}};
	g_autofree char *why = NULL, *out = idea_answer(o, res, &why);
	ideas_asked = FALSE;
	if (!win)
		return;
	if (!out) {
		ideas_say(why);
		return;
	}
	ideas_there = TRUE;
	ideas_say(NULL);
	g_auto(GStrv) lines = g_strsplit(out, "\n", -1);
	for (guint i = 0; i < G_N_ELEMENTS(STATES); i++) {
		gboolean headed = FALSE;
		for (char **l = lines; *l; l++) {
			g_auto(GStrv) f = g_strsplit(*l, "\t", 5);     /* id, state, likes, title, detail */
			if (g_strv_length(f) != 5 || strcmp(f[1], STATES[i][0]))
				continue;
			if (!headed) {
				GtkWidget *h = gtk_label_new(NULL);
				markup(h, "<b>%s</b>", STATES[i][1]);
				gtk_label_set_xalign(GTK_LABEL(h), 0);
				gtk_box_pack_start(GTK_BOX(ideas_box), h, FALSE, FALSE, 2);
				headed = TRUE;
			}
			GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
			GtkWidget *title = wrapped(f[3]), *detail = wrapped(f[4]);
			gtk_label_set_max_width_chars(GTK_LABEL(title), 44);
			gtk_label_set_max_width_chars(GTK_LABEL(detail), 44);
			gtk_style_context_add_class(gtk_widget_get_style_context(detail), "dim-label");
			gtk_box_pack_start(GTK_BOX(words), title, FALSE, FALSE, 0);
			gtk_box_pack_start(GTK_BOX(words), detail, FALSE, FALSE, 0);
			gtk_box_pack_start(GTK_BOX(row), words, TRUE, TRUE, 0);
			if (strcmp(f[1], "done")) {
				GtkWidget *b = gtk_button_new();
				g_object_set_data_full(G_OBJECT(b), "idea", g_strdup(f[0]), g_free);
				like_button(b, strtol(f[2], NULL, 10), liked(f[0]));
				gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
				g_signal_connect(b, "clicked", G_CALLBACK(on_like), NULL);
				gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
			}
			gtk_widget_set_margin_bottom(row, 6);
			gtk_box_pack_start(GTK_BOX(ideas_box), row, FALSE, FALSE, 0);
		}
	}
	gtk_widget_show_all(ideas_box);
}

/* The list is fetched when the page is first looked at, and again if that failed. */
static void ideas_fetch(void)
{
	if (ideas_there || ideas_asked)
		return;
	GSubprocess *p = idea_run("list", NULL, 0);
	if (!p) {
		ideas_say("The list can't be fetched: a part of Help is missing.");
		return;
	}
	ideas_asked = TRUE;
	ideas_say("Asking G4 Linux's website\342\200\246");
	g_subprocess_communicate_utf8_async(p, NULL, NULL, on_ideas, NULL);
	g_object_unref(p);
}

static void on_idea_sent(GObject *o, GAsyncResult *res, gpointer u)
{
	(void)u;
	g_autofree char *why = NULL, *id = idea_answer(o, res, &why);
	if (!win)
		return;
	gtk_spinner_stop(GTK_SPINNER(idea_spin));
	gtk_widget_set_sensitive(idea_text, TRUE);
	if (id) {
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(idea_text)), "", 0);
		markup(idea_result, "<span foreground='#2e8b3e' weight='bold'>Sent. Thank you!</span>  Every idea is read.");
	} else {
		markup(idea_result, "<span foreground='#b8730a' weight='bold'>Not sent.</span>  %s", why);
		gtk_widget_set_sensitive(idea_send, TRUE);
	}
}

static char *idea_words(void)
{
	GtkTextIter s, e;
	GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(idea_text));
	gtk_text_buffer_get_bounds(b, &s, &e);
	return g_strstrip(gtk_text_buffer_get_text(b, &s, &e, FALSE));
}

static void on_idea_typed(GtkTextBuffer *b, gpointer u)
{
	(void)b; (void)u;
	g_autofree char *t = idea_words();
	gtk_widget_set_sensitive(idea_send, g_utf8_strlen(t, -1) >= 5);
	if (*t)
		text(idea_result, "");
}

static void on_idea_send(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	g_autofree char *t = idea_words();
	GSubprocess *p = idea_run("send", NULL, G_SUBPROCESS_FLAGS_STDIN_PIPE);
	if (!p) {
		markup(idea_result, "<span foreground='#b8730a' weight='bold'>Not sent.</span>  A part of Help is missing.");
		return;
	}
	gtk_widget_set_sensitive(idea_send, FALSE);
	gtk_widget_set_sensitive(idea_text, FALSE);
	text(idea_result, "");
	gtk_spinner_start(GTK_SPINNER(idea_spin));
	g_subprocess_communicate_utf8_async(p, t, NULL, on_idea_sent, NULL);
	g_object_unref(p);
}

/* ---- The window ---- */

static GtkWidget *section(GtkWidget *box, const char *title)
{
	GtkWidget *frame = gtk_frame_new(NULL), *label = gtk_label_new(NULL);
	markup(label, "<b>%s</b>", title);
	gtk_frame_set_label_widget(GTK_FRAME(frame), label);
	GtkWidget *inner = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
	gtk_container_set_border_width(GTK_CONTAINER(inner), 12);
	gtk_container_add(GTK_CONTAINER(frame), inner);
	gtk_box_pack_start(GTK_BOX(box), frame, FALSE, FALSE, 0);
	return inner;
}

static GtkWidget *wrapped(const char *text)
{
	GtkWidget *l = gtk_label_new(text);
	gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(l), 64);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	return l;
}

static void to_page(const char *name)
{
	gtk_stack_set_visible_child_name(GTK_STACK(pages), name);
}

static void on_way(GtkButton *b, gpointer page)
{
	(void)b;
	gboolean write_one = !strcmp(page, "write");
	to_page(write_one ? "ideas" : page);
	if (write_one)
		gtk_widget_grab_focus(idea_text);
}

/* One way to take part: what it is, and the button that leads there. */
static void way(GtkWidget *box, const char *title, const char *what, const char *button, const char *page)
{
	GtkWidget *s = section(box, title), *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
	GtkWidget *l = wrapped(what), *b = gtk_button_new_with_label(button);
	gtk_label_set_max_width_chars(GTK_LABEL(l), 46);
	gtk_widget_set_size_request(b, 150, -1);
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	g_signal_connect(b, "clicked", G_CALLBACK(on_way), (gpointer)page);
	gtk_box_pack_start(GTK_BOX(row), l, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(row), b, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(s), row, FALSE, FALSE, 0);
}

static GtkWidget *start_page(void)
{
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_box_pack_start(GTK_BOX(box), wrapped("G4 Linux is open source, and anyone can look inside. For now it's moving very "
		"fast, so what helps most isn't code but you: your Mac, and your ideas."), FALSE, FALSE, 4);
	way(box, "Lend Us Your Mac", "Every G4 model is a little different, and we can only tune the ones we get to see. Start a help "
		"session, or send a report of how yours runs.", "This Mac", "mac");
	way(box, "Share an Idea", "What do you miss? What would make you use your G4 more often? A few lines are enough.", "Write\342\200\246", "write");
	way(box, "See What's Happening", "What's being looked at, what's being built and what's done. Say which you'd like too.",
		"Look", "ideas");
	GtkWidget *l = wrapped("");
	gtk_label_set_markup(GTK_LABEL(l), "Curious how it works? All of the code is at "
		"<a href=\"https://github.com/G4-Linux/G4-Linux\">github.com/G4-Linux/G4-Linux</a>.");
	gtk_box_pack_start(GTK_BOX(box), l, FALSE, FALSE, 4);
	return box;
}

static GtkWidget *ideas_page(void)
{
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12), *s = section(box, "Share an Idea");
	gtk_box_pack_start(GTK_BOX(s), wrapped("What do you miss, or what should work better? Your words go to the G4 Linux team with this Mac's "
		"model and version. Not every idea can be built, but every one is read."), FALSE, FALSE, 0);
	idea_text = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(idea_text), GTK_WRAP_WORD_CHAR);
	gtk_text_view_set_accepts_tab(GTK_TEXT_VIEW(idea_text), FALSE);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(idea_text), 6);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(idea_text), 4);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_widget_set_size_request(sw, -1, 58);
	gtk_container_add(GTK_CONTAINER(sw), idea_text);
	gtk_box_pack_start(GTK_BOX(s), sw, FALSE, FALSE, 0);
	GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	idea_result = wrapped("");
	gtk_label_set_max_width_chars(GTK_LABEL(idea_result), 48);
	idea_spin = gtk_spinner_new();
	idea_send = gtk_button_new_with_label("Send");
	gtk_widget_set_sensitive(idea_send, FALSE);
	gtk_widget_set_valign(idea_send, GTK_ALIGN_START);
	g_signal_connect(idea_send, "clicked", G_CALLBACK(on_idea_send), NULL);
	g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(idea_text)), "changed", G_CALLBACK(on_idea_typed), NULL);
	gtk_box_pack_start(GTK_BOX(foot), idea_result, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(foot), idea_send, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(foot), idea_spin, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(s), foot, FALSE, FALSE, 0);

	GtkWidget *frame = gtk_frame_new(NULL), *label = gtk_label_new(NULL), *list = gtk_scrolled_window_new(NULL, NULL);
	markup(label, "<b>%s</b>", "What's Happening");
	gtk_frame_set_label_widget(GTK_FRAME(frame), label);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(list), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	ideas_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_container_set_border_width(GTK_CONTAINER(ideas_box), 12);
	gtk_widget_set_size_request(list, -1, 214);     /* (three ideas and a bit of the next) */
	gtk_container_add(GTK_CONTAINER(list), ideas_box);
	gtk_container_add(GTK_CONTAINER(frame), list);
	gtk_box_pack_start(GTK_BOX(box), frame, TRUE, TRUE, 0);
	return box;
}

static void on_page(GObject *o, GParamSpec *p, gpointer u)
{
	(void)p;
	const char *now = gtk_stack_get_visible_child_name(GTK_STACK(o));
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(u), "page");  /* (View's tick) */
	if (a && now)
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_string(now));
	if (now && !strcmp(now, "ideas"))
		ideas_fetch();
}

/* With larger text the window can need more height than the screen has between the menu bar and the Dock, and its
 * lowest button (Stop Session) was behind the Dock: what's in it scrolls then. */
#define VIEWS_H 150             /* the notes, and Everything Run */
static void fit_screen(GtkWidget *box)
{
	GdkDisplay *d = gdk_display_get_default();
	GdkMonitor *m = gdk_display_get_primary_monitor(d);
	GdkRectangle room = {0, 0, 1024, 768};
	GtkRequisition all;
	if (m || (m = gdk_display_get_monitor(d, 0)))
		gdk_monitor_get_workarea(m, &room);
	int most = MAX(300, room.height - 32);          /* (its title bar) */
	gtk_widget_show_all(box);                       /* (at its tallest, as in a session) */
	gtk_widget_get_preferred_size(box, NULL, &all);
	if (all.height > most) {                        /* (the notes give up a line or two first: on a 12-inch that's enough) */
		gtk_widget_set_size_request(views, -1, MAX(100, VIEWS_H - (all.height - most)));
		gtk_widget_get_preferred_size(box, NULL, &all);
	}
	if (all.height <= most)
		return;
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(sw), TRUE);
	gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sw), TRUE);
	gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sw), most);
	g_object_ref(box);
	gtk_container_remove(GTK_CONTAINER(win), box);
	gtk_container_add(GTK_CONTAINER(sw), box);
	g_object_unref(box);
	gtk_container_add(GTK_CONTAINER(win), sw);
}

static gboolean on_close(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)e; (void)u;
	if (!agent_running())
		return FALSE;
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
					      "The help session is still running");
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
		"It carries on while this window is closed: the help sign in the menu bar shows it, and opens this "
		"window again.");
	gtk_dialog_add_buttons(GTK_DIALOG(d), "End Session", GTK_RESPONSE_REJECT, "Keep It Running", GTK_RESPONSE_ACCEPT, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	int r = gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
	if (r == GTK_RESPONSE_REJECT) {
		const char *argv[] = {"pkexec", STOPPER, NULL};
		g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, NULL, NULL);
		return FALSE;
	}
	return r != GTK_RESPONSE_ACCEPT;      /* Escape: stay open */
}

/* The G4 theme's colour names (g4_text, g4_accent...), for when another GTK theme is in use: the theme's own
 * colors-light.css at the lowest priority, so when G4 is the theme its colours (Light or Dark) always win,
 * and under any other theme no window of ours goes black for want of a name. */
static void g4_colour_fallback(void)
{
	static gboolean done;
	if (done)
		return;
	done = TRUE;
	for (const char *const *d = g_get_system_data_dirs(); *d; d++) {
		char *f = g_build_filename(*d, "themes", "G4", "gtk-3.0", "colors-light.css", NULL);
		gboolean have = g_file_test(f, G_FILE_TEST_EXISTS);
		if (have) {
			GtkCssProvider *p = gtk_css_provider_new();
			if (gtk_css_provider_load_from_path(p, f, NULL))
				gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(p),
									  GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
			g_object_unref(p);
		}
		g_free(f);
		if (have)
			return;
	}
}

/* ---- The menu bar's menus (g4menu.h): each item an action of Help's, as its buttons ---- */

static void a_report(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; if (gtk_widget_get_sensitive(report_button)) on_report(NULL, NULL); }
static void a_start(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; on_start(NULL, NULL); }
static void a_stop(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; on_stop(NULL, NULL); }
static void a_close(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; if (win) gtk_window_close(GTK_WINDOW(win)); }
static void a_tab(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)u; to_page("mac"); gtk_stack_set_visible_child_name(GTK_STACK(views), g_variant_get_string(v, NULL)); }
static void a_page(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)u; to_page(g_variant_get_string(v, NULL)); }
static void a_idea(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; on_way(NULL, (gpointer)"write"); }

static void on_tab(GObject *o, GParamSpec *p, gpointer u)
{
	(void)p;
	GAction *a = g_action_map_lookup_action(G_ACTION_MAP(u), "tab");   /* (View's tick) */
	const char *now = gtk_stack_get_visible_child_name(GTK_STACK(o));
	if (a && now)
		g_simple_action_set_state(G_SIMPLE_ACTION(a), g_variant_new_string(now));
}

static const GActionEntry actions[] = {
	{"send-report", a_report, NULL, NULL, NULL, {0}}, {"start-session", a_start, NULL, NULL, NULL, {0}},
	{"stop-session", a_stop, NULL, NULL, NULL, {0}}, {"close", a_close, NULL, NULL, NULL, {0}},
	{"tab", NULL, "s", "'found'", a_tab, {0}}, {"page", NULL, "s", "'start'", a_page, {0}}, {"share-idea", a_idea, NULL, NULL, NULL, {0}},
};

static const G4Menu menu[] = {
	{"Help Improve G4 Linux", NULL, NULL},
	{"Hide Help Improve G4 Linux", "app.hide", "<Primary>h"}, {"-", NULL, NULL},
	{"Quit Help Improve G4 Linux", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"Check and Send a Report…", "app.send-report", NULL}, {"Share an Idea…", "app.share-idea", NULL}, {"-", NULL, NULL}, {"Close", "app.close", "<Primary>w"},
	{"Edit", NULL, NULL},
	{"Copy", "app.copy", "<Primary>c"}, {"Select All", "app.select-all", "<Primary>a"},
	{"View", NULL, NULL},
	{"Take Part", "app.page::start", NULL}, {"This Mac", "app.page::mac", NULL}, {"Ideas", "app.page::ideas", NULL}, {"-", NULL, NULL},
	{"Found and Fixed", "app.tab::found", NULL}, {"Everything Run", "app.tab::log", NULL},
	{"Session", NULL, NULL},
	{"Start a Help Session…", "app.start-session", NULL}, {"Stop Session", "app.stop-session", NULL},
};

static void activate(GtkApplication *app, gpointer u)
{
	/* (The notes can be selected. A click into the window mustn't select a whole one.) */
	g_object_set(gtk_settings_get_default(), "gtk-label-select-on-focus", FALSE, NULL);
	(void)u;
	if (win) {
		gtk_window_present(GTK_WINDOW(win));
		return;
	}
	g4_colour_fallback();
	find_machine();
	g_action_map_add_action_entries(G_ACTION_MAP(app), actions, G_N_ELEMENTS(actions), NULL);
	g4_menus_set(app, menu, G_N_ELEMENTS(menu));
	win = gtk_application_window_new(app);
	/* (A test copy, reading a made-up session, says so.) */
	gtk_window_set_title(GTK_WINDOW(win), strcmp(state_dir, STATE_DIR) ? "Help Improve G4 Linux: a test copy, not your session"
									  : "Help Improve G4 Linux");
	gtk_window_set_role(GTK_WINDOW(win), "g4-help");
	gtk_window_set_icon_name(GTK_WINDOW(win), "help-browser");
	gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);
	gtk_window_set_resizable(GTK_WINDOW(win), FALSE);
	g_signal_connect(win, "delete-event", G_CALLBACK(on_close), NULL);

	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_container_set_border_width(GTK_CONTAINER(box), 18);
	gtk_container_add(GTK_CONTAINER(win), box);

	GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16), *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_box_pack_start(GTK_BOX(head), machine_picture(88), FALSE, FALSE, 0);
	GtkWidget *title = gtk_label_new(NULL), *which = gtk_label_new(NULL);
	markup(title, "<span size='17000' weight='600'>Help Improve G4 Linux</span>");
	markup(which, "%s, %s", machine_name, machine_detail);
	gtk_label_set_xalign(GTK_LABEL(title), 0);
	gtk_label_set_xalign(GTK_LABEL(which), 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(which), "dim-label");
	gtk_box_pack_start(GTK_BOX(words), title, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(words), which, FALSE, FALSE, 0);
	gtk_widget_set_valign(words, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(head), words, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(box), head, FALSE, FALSE, 0);

	/* Three pages, all as large as the largest, so that the window stays as it is. */
	pages = gtk_stack_new();
	gtk_stack_set_transition_type(GTK_STACK(pages), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
	GtkWidget *which_page = gtk_stack_switcher_new(), *mac = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(which_page), GTK_STACK(pages));
	gtk_widget_set_halign(which_page, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(box), which_page, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), pages, TRUE, TRUE, 0);
	gtk_stack_add_titled(GTK_STACK(pages), start_page(), "start", "Take Part");
	gtk_stack_add_titled(GTK_STACK(pages), mac, "mac", "This Mac");
	gtk_stack_add_titled(GTK_STACK(pages), ideas_page(), "ideas", "Ideas");

	GtkWidget *r = section(mac, "Send a Report");
	gtk_box_pack_start(GTK_BOX(r), wrapped("A few quick checks, then a report of this Mac's hardware, disks, drivers and "
		"error messages, and of where in the Browser's engine a page stopped by itself. It leaves out which page that was, your name, "
		"files, passwords, network names, addresses and serial numbers."), FALSE, FALSE, 0);
	GtkWidget *rrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	report_result = gtk_label_new(NULL);
	gtk_label_set_line_wrap(GTK_LABEL(report_result), TRUE);
	gtk_label_set_xalign(GTK_LABEL(report_result), 0);
	report_button = gtk_button_new_with_label("Check and Send…");
	g_signal_connect(report_button, "clicked", G_CALLBACK(on_report), NULL);
	gtk_box_pack_start(GTK_BOX(rrow), report_result, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(rrow), report_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(r), rrow, FALSE, FALSE, 0);

	GtkWidget *s = section(mac, "Work With the G4 Linux Team");
	GtkWidget *srow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	dot = gtk_drawing_area_new();
	gtk_widget_set_size_request(dot, 14, 14);
	gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);
	g_signal_connect(dot, "draw", G_CALLBACK(on_dot_draw), NULL);
	status_title = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(status_title), 0);
	gtk_box_pack_start(GTK_BOX(srow), dot, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(srow), status_title, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(s), srow, FALSE, FALSE, 0);
	status_detail = wrapped("");
	gtk_box_pack_start(GTK_BOX(s), status_detail, FALSE, FALSE, 0);
	running_line = gtk_drawing_area_new();
	g_signal_connect(running_line, "draw", G_CALLBACK(on_running_draw), NULL);
	g_signal_connect(running_line, "style-updated", G_CALLBACK(on_running_style), NULL);
	on_running_style(running_line, NULL);
	gtk_box_pack_start(GTK_BOX(s), running_line, FALSE, FALSE, 0);

	/* What the team found and fixed, and everything they ran: two tabs, in a fixed
	 * space that fits the 12-inch's 768 lines. */
	views = gtk_stack_new();
	gtk_stack_set_transition_type(GTK_STACK(views), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
	switcher = gtk_stack_switcher_new();
	gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(views));
	gtk_widget_set_halign(switcher, GTK_ALIGN_CENTER);
	notes_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
	gtk_container_set_border_width(GTK_CONTAINER(notes_box), 8);
	notes_page = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(notes_page), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(notes_page), GTK_SHADOW_IN);
	gtk_container_add(GTK_CONTAINER(notes_page), notes_box);
	g_signal_connect(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(notes_page)), "changed", G_CALLBACK(notes_to_end), NULL);
	gtk_stack_add_titled(GTK_STACK(views), notes_page, "found", "Found and Fixed");
	log_view = gtk_text_view_new();
	gtk_text_view_set_editable(GTK_TEXT_VIEW(log_view), FALSE);
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(log_view), FALSE);
	gtk_text_view_set_monospace(GTK_TEXT_VIEW(log_view), TRUE);
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(log_view), GTK_WRAP_CHAR);
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(log_view), 6);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(log_view), 4);
	log_page = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(log_page), GTK_SHADOW_IN);
	gtk_container_add(GTK_CONTAINER(log_page), log_view);
	gtk_stack_add_titled(GTK_STACK(views), log_page, "log", "Everything Run");
	g_signal_connect(views, "notify::visible-child-name", G_CALLBACK(on_tab), app);
	g_signal_connect(views, "notify::visible-child", G_CALLBACK(on_view_shown), NULL);
	g_signal_connect(log_view, "map", G_CALLBACK(on_log_mapped), NULL);
	g_signal_connect(log_page, "scroll-event", G_CALLBACK(on_log_scrolled), NULL);
	g_signal_connect(gtk_scrolled_window_get_vscrollbar(GTK_SCROLLED_WINDOW(log_page)), "button-release-event",
			 G_CALLBACK(on_log_scrolled), NULL);
	g_signal_connect(log_view, "key-release-event", G_CALLBACK(on_log_scrolled), NULL);
	gtk_widget_set_size_request(views, -1, VIEWS_H);
	gtk_box_pack_start(GTK_BOX(s), switcher, FALSE, FALSE, 4);
	gtk_box_pack_start(GTK_BOX(s), views, FALSE, FALSE, 0);

	/* A line to the team, while they can read it. */
	reply_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	reply_says = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(reply_says), 0);
	GtkWidget *reply_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	reply_text = gtk_entry_new();
	gtk_entry_set_max_length(GTK_ENTRY(reply_text), REPLY_MOST);
	gtk_label_set_mnemonic_widget(GTK_LABEL(reply_says), reply_text);       /* (what it's for, for a screen reader) */
	reply_send = gtk_button_new_with_label("Send");
	gtk_widget_set_sensitive(reply_send, FALSE);
	g_signal_connect(reply_text, "changed", G_CALLBACK(on_reply_typed), NULL);
	g_signal_connect(reply_text, "activate", G_CALLBACK(on_reply), NULL);
	g_signal_connect(reply_send, "clicked", G_CALLBACK(on_reply), NULL);
	gtk_box_pack_start(GTK_BOX(reply_row), reply_text, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(reply_row), reply_send, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(reply_box), reply_says, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(reply_box), reply_row, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(s), reply_box, FALSE, FALSE, 0);

	GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	start_button = gtk_button_new_with_mnemonic("_Start a Help Session…");
	stop_button = gtk_button_new_with_label("Stop Session");
	gtk_style_context_add_class(gtk_widget_get_style_context(stop_button), "destructive-action");
	g_signal_connect(start_button, "clicked", G_CALLBACK(on_start), NULL);
	g_signal_connect(stop_button, "clicked", G_CALLBACK(on_stop), NULL);
	gtk_box_pack_end(GTK_BOX(brow), start_button, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(brow), stop_button, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(s), brow, FALSE, FALSE, 0);

	gtk_widget_set_size_request(box, 560, -1);
	fit_screen(box);
	gtk_widget_show_all(win);
	gtk_widget_hide(report_result);
	refresh(NULL);
	/* Take Part first; This Mac while a session runs, as the menu bar's sign for it opens this window. */
	g_signal_connect(pages, "notify::visible-child-name", G_CALLBACK(on_page), app);
	const char *page = g_getenv("G4_HELP_PAGE");
	to_page(page ? page : agent_running() || g_getenv("G4_HELP_TAB") ? "mac" : "start");
	if (g_getenv("G4_HELP_TAB"))            /* "log": Everything Run in front (for tests) */
		gtk_stack_set_visible_child_name(GTK_STACK(views), g_getenv("G4_HELP_TAB"));
	watch_state();
}

int main(int argc, char **argv)
{
	if (g_getenv("G4_HELP_STATE"))
		state_dir = g_getenv("G4_HELP_STATE");
	GtkApplication *app = gtk_application_new("org.g4linux.Help", g_getenv("G4_HELP_NO_UNIQUE") ? G_APPLICATION_NON_UNIQUE
												     : G_APPLICATION_DEFAULT_FLAGS);
	g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
	g_signal_connect(app, "shutdown", G_CALLBACK(g_application_quit), NULL);        /* (what still waits is for a window that's gone) */
	int r = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return r;
}
