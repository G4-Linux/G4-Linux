/* SPDX-License-Identifier: GPL-2.0-or-later */
/* "Send this result to G4 Linux?": after every run that came to its end, and from the File menu.
 *
 * g4-bench send makes the text (--text; no network) and sends it (--post). The window asks for the text first, shows that very text to whoever
 * wants to see it, and hands the same bytes back once Send is pressed: nothing else can go out, and nothing goes before.
 * Return and Esc mean Don't Send, whatever has the keyboard; Send takes a click, or the space bar on it. */
#include "app.h"
#include "g4tr.h"

#include <gdk/gdkkeysyms.h>
#include <string.h>

enum { SHOW = 1, SEND };

static GtkWidget *question, *b_show, *b_send, *b_not, *shown;
static GBytes *text;			/* what goes out */
static char *program;
static guint asked;			/* which question an answer of g4-bench belongs to */
static gboolean going;
static void (*told)(void);		/* a question has come, or gone */

gboolean send_busy(void) { return question || going; }

static void over(void)
{
	asked++;
	if (question) gtk_widget_destroy(question);
}

static void on_destroyed(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	question = b_show = b_send = b_not = shown = NULL;
	if (!going) g_clear_pointer(&text, g_bytes_unref);
	told();
}

static GSubprocess *sender(GSubprocessFlags more, const char *what, const char *file, GError **e)
{
	return g_subprocess_new(more | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, e, program, "send", what, file, NULL);
}

/* What it said, and how it ended: 0, or as g4-bench-send has it (-1: it broke off) */
static int answer_of(GObject *o, GAsyncResult *r, GBytes **out, char **why)
{
	GSubprocess *p = G_SUBPROCESS(o);
	g_autoptr(GBytes) err = NULL;
	g_autoptr(GError) e = NULL;
	int code = -1;
	*out = NULL;
	if (g_subprocess_communicate_finish(p, r, out, &err, &e) && g_subprocess_get_if_exited(p)) code = g_subprocess_get_exit_status(p);
	gsize n = 0;
	const char *t = err ? g_bytes_get_data(err, &n) : NULL;
	*why = e ? g_strdup(e->message) : g_strstrip(g_utf8_make_valid(t ? t : "", (gssize)n));
	return code;
}

static char *number_of(GBytes *b)
{
	gsize n = 0;
	const char *t = b ? g_bytes_get_data(b, &n) : NULL;
	return g_strstrip(g_strndup(t ? t : "", n));
}

static char *number_words(const char *number)
{
	/* a result's number: B-2026-12-25-1a2b3c4d; the page and the program are called so in Help Improve G4 Linux */
	return g_strdup_printf(_("The result’s number is %s. If you’d like it deleted one day, write to us with that number, on the Ideas page of Help Improve G4 Linux."), number);
}

/* ---- Sending ---- */

static void on_sent(GObject *o, GAsyncResult *r, gpointer u)
{
	g_autoptr(GBytes) out = NULL;
	g_autofree char *why = NULL;
	int code = answer_of(o, r, &out, &why);
	(void)u;
	going = FALSE;
	if (question) over();
	else { g_clear_pointer(&text, g_bytes_unref); told(); }
	if (code == 0) {
		g_autofree char *n = number_of(out), *words = number_words(n);
		tell(_("Thank you for sending the result"), words);
	} else {
		const char *what = code == 4 ? _("G4 Linux’s website can’t be reached. Is this Mac online?") : code == 5 ? _("That was a lot at once. Please try again in an hour.")
			: *why ? why : _("The program that sends it ended before it was done.");
		g_autofree char *s = g_strdup_printf("%s\n\n%s", what, _("The result isn’t lost. To send it later, choose Send to G4 Linux in the File menu."));
		tell(_("The result wasn’t sent"), s);
	}
	g_application_release(g_application_get_default());
}

static void send_it(void)
{
	g_autoptr(GError) e = NULL;
	g_autoptr(GSubprocess) p = sender(G_SUBPROCESS_FLAGS_STDIN_PIPE, "--post", NULL, &e);
	if (!p) {
		over();
		tell(_("The result wasn’t sent"), e->message);
		return;
	}
	going = TRUE;
	g_application_hold(g_application_get_default());	/* it's what the person asked for: closing the window doesn't cut it off half way */
	gtk_widget_set_sensitive(b_show, FALSE);
	gtk_widget_set_sensitive(b_send, FALSE);
	gtk_widget_set_sensitive(b_not, FALSE);
	g_object_set(question, "text", _("Sending the result…"), "secondary-text", _("This can take a minute if the network is slow."), NULL);
	g_subprocess_communicate_async(p, text, NULL, on_sent, NULL);
}

/* ---- What's sent, whole ---- */

static void show_it(void)
{
	GtkWidget *d = gtk_dialog_new_with_buttons(_("What’s Sent"), GTK_WINDOW(question), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, _("Close"), GTK_RESPONSE_CLOSE, NULL);
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(d)), *sw = gtk_scrolled_window_new(NULL, NULL), *v = gtk_text_view_new();
	add_class(d, "g4-benchmark");
	add_class(d, "g4-sheet");
	add_class(v, "bm-sent");
	gtk_window_set_default_size(GTK_WINDOW(d), 720, 520);
	gtk_box_set_spacing(GTK_BOX(box), 10);
	gtk_box_pack_start(GTK_BOX(box), label(_("This is all that goes out, exactly as it’s sent. Each test has a line of its own: how fast it was in each round, and what disturbed it."), NULL, TRUE), FALSE, FALSE, 0);
	gtk_text_view_set_editable(GTK_TEXT_VIEW(v), FALSE);
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(v), FALSE);
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(v), GTK_WRAP_WORD);	/* (anywhere else Pango would put a hyphen that isn't in the text) */
	gtk_text_view_set_left_margin(GTK_TEXT_VIEW(v), 10);
	gtk_text_view_set_right_margin(GTK_TEXT_VIEW(v), 10);
	gtk_text_view_set_top_margin(GTK_TEXT_VIEW(v), 8);
	gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(v), 8);
	gtk_text_view_set_indent(GTK_TEXT_VIEW(v), -28);
	gtk_text_view_set_pixels_below_lines(GTK_TEXT_VIEW(v), 3);
	gsize n;
	const char *t = g_bytes_get_data(text, &n);
	gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(v)), t, (gint)n);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_container_add(GTK_CONTAINER(sw), v);
	gtk_box_pack_start(GTK_BOX(box), sw, TRUE, TRUE, 0);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CLOSE);
	gtk_widget_show_all(box);
	gtk_widget_grab_focus(gtk_dialog_get_widget_for_response(GTK_DIALOG(d), GTK_RESPONSE_CLOSE));
	shown = v;
	g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	g_signal_connect_swapped(d, "destroy", G_CALLBACK(g_nullify_pointer), &shown);
	gtk_window_present(GTK_WINDOW(d));
}

/* ---- The question ---- */

static void on_response(GtkDialog *d, int r, gpointer u)
{
	(void)d; (void)u;
	if (going) return;
	if (r == SHOW) show_it();
	else if (r == SEND) send_it();
	else over();
}

static gboolean on_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)w; (void)u;
	if (e->keyval != GDK_KEY_Return && e->keyval != GDK_KEY_KP_Enter && e->keyval != GDK_KEY_ISO_Enter && e->keyval != GDK_KEY_Escape) return FALSE;
	if (!going) over();
	return TRUE;
}

static gboolean on_close(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)w; (void)e; (void)u;
	if (!going) over();
	return TRUE;
}

static void on_text(GObject *o, GAsyncResult *r, gpointer u)
{
	g_autoptr(GBytes) out = NULL;
	g_autofree char *why = NULL;
	int code = answer_of(o, r, &out, &why);
	if (!question || GPOINTER_TO_UINT(u) != asked) return;
	if (code == 0 && out && g_bytes_get_size(out) && g_utf8_validate(g_bytes_get_data(out, NULL), (gssize)g_bytes_get_size(out), NULL)) {
		text = g_steal_pointer(&out);
		gtk_widget_set_sensitive(b_show, TRUE);
		gtk_widget_set_sensitive(b_send, TRUE);
		return;
	}
	over();
	if (code == 7) {
		g_autofree char *n = number_of(out), *words = number_words(n);
		tell(_("This result was sent before"), words);
	} else tell(_("This result can’t be sent"), *why ? why : _("The program that sends it ended before it was done."));
}

void send_ask(GtkWindow *over_this, const char *bench, const char *file, void (*changed)(void))
{
	if (send_busy()) return;
	told = changed;
	g_free(program);
	program = g_strdup(bench);
	g_autoptr(GError) e = NULL;
	g_autoptr(GSubprocess) p = sender(0, "--text", file, &e);
	if (!p) {
		tell(_("This result can’t be sent"), e->message);
		return;
	}
	question = gtk_message_dialog_new(over_this, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", _("Send this result to G4 Linux?"));
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(question), "%s\n\n%s\n\n%s",
		_("It shows how fast each kind of G4 is, and whether updates help."),
		_("What’s sent: this Mac’s model, processor, memory and graphics, its version of G4 Linux, the figures, and what the conditions were, such as heat or battery power. No name, no serial number."),
		_("We keep it, and may show the figures on our website, by model."));
	gtk_window_set_title(GTK_WINDOW(question), _("Benchmark"));
	gtk_window_set_application(GTK_WINDOW(question), gtk_window_get_application(over_this));	/* so that Quit closes it as well */
	b_show = gtk_dialog_add_button(GTK_DIALOG(question), _("Show What’s Sent"), SHOW);
	b_not = gtk_dialog_add_button(GTK_DIALOG(question), _("Don’t Send"), GTK_RESPONSE_CANCEL);
	b_send = gtk_dialog_add_button(GTK_DIALOG(question), _("Send"), SEND);
	/* (GTK makes a button that has the keyboard the one for Return: never these two) */
	gtk_widget_set_can_default(b_show, FALSE);
	gtk_widget_set_can_default(b_send, FALSE);
	gtk_dialog_set_default_response(GTK_DIALOG(question), GTK_RESPONSE_CANCEL);
	gtk_widget_grab_focus(b_not);
	gtk_widget_set_sensitive(b_show, FALSE);		/* until the text is there */
	gtk_widget_set_sensitive(b_send, FALSE);
	g_signal_connect(question, "response", G_CALLBACK(on_response), NULL);
	g_signal_connect(question, "key-press-event", G_CALLBACK(on_key), NULL);
	g_signal_connect(question, "delete-event", G_CALLBACK(on_close), NULL);
	g_signal_connect(question, "destroy", G_CALLBACK(on_destroyed), NULL);
	told();
	gtk_widget_show(question);
	g_subprocess_communicate_async(p, NULL, NULL, on_text, GUINT_TO_POINTER(++asked));
}

/* ---- For the window's tests ---- */

gboolean send_ready(void) { return question && !going && gtk_widget_get_sensitive(b_send); }

void send_test(const char *what)
{
	if (!strcmp(what, "show")) gtk_button_clicked(GTK_BUTTON(b_show));
	else if (!strcmp(what, "send")) gtk_button_clicked(GTK_BUTTON(b_send));
	else if (!strcmp(what, "not")) gtk_button_clicked(GTK_BUTTON(b_not));
	else if (!strcmp(what, "focus")) gtk_widget_grab_focus(b_send);
	else if (shown) {			/* a file: what the sheet shows */
		GtkTextIter a, z;
		GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(shown));
		gtk_text_buffer_get_bounds(b, &a, &z);
		g_autofree char *t = gtk_text_buffer_get_text(b, &a, &z, TRUE);
		g_file_set_contents(what, t, -1, NULL);
	}
}
