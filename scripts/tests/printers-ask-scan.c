// SPDX-License-Identifier: GPL-2.0-or-later
// System Settings' printers: "Delete this printer?" is on the screen while the printers are looked at again, as they are every few seconds.
// What's deleted then is the one asked about, or none. CUPS's answers are made up here (the pane asks for them as it always does, in its
// thread), and what would be run as root is only noted. One case for each run. By printers-ask-scan.sh.
#define run_helper noted_helper
#include "pane-printers.c"
#undef run_helper

GtkWidget *settings_window;
void settings_fit(void) {}
void settings_lock_refresh(void) {}

/* ---- CUPS, as far as the pane asks it ---- */

typedef struct { const char *name, *info; } Queue_;
static const Queue_ first[] = {{"attic", "Attic"}, {"den", "Den"}, {"office", "Office"}, {"porch", "Porch"}, {NULL, NULL}};
static const Queue_ *volatile now = first;
static volatile int looks;

ipp_t *cupsDoRequest(http_t *h, ipp_t *req, const char *res)
{
	(void)h; (void)res;
	ipp_t *r = ippNewResponse(req);
	ippDelete(req);
	for (const Queue_ *q = now; q->name; q++) {
		if (q != now)
			ippAddSeparator(r);
		ippAddString(r, IPP_TAG_PRINTER, IPP_TAG_NAME, "printer-name", NULL, q->name);
		ippAddString(r, IPP_TAG_PRINTER, IPP_TAG_TEXT, "printer-info", NULL, q->info);
		ippAddString(r, IPP_TAG_PRINTER, IPP_TAG_TEXT, "printer-make-and-model", NULL, "Made up");
		ippAddInteger(r, IPP_TAG_PRINTER, IPP_TAG_ENUM, "printer-state", IPP_PSTATE_IDLE);
		ippAddInteger(r, IPP_TAG_PRINTER, IPP_TAG_INTEGER, "queued-job-count", 2);
	}
	looks++;
	return r;
}
cups_dest_t *cupsGetNamedDest(http_t *h, const char *name, const char *inst) { (void)h; (void)name; (void)inst; return NULL; }
int cupsEnumDests(unsigned f, int ms, int *stop, cups_ptype_t t, cups_ptype_t m, cups_dest_cb_t cb, void *u)
{
	(void)f; (void)ms; (void)stop; (void)t; (void)m; (void)cb; (void)u;
	return 1;
}

/* ---- What's done as root: noted ---- */

static GString *did;

void noted_helper(const char *const *args, GBytes *input, HelperDone done, gpointer data)
{
	(void)input; (void)done;
	for (const char *const *a = args; *a; a++)
		g_string_append_printf(did, "%s%s", did->len ? " " : "", *a);
	g_free(data);
}

/* ---- The test ---- */

static const Queue_ *then_;
static int answer, asked, said;

static void wait_ms(int ms)
{
	for (gint64 end = g_get_monotonic_time() + ms * 1000; g_get_monotonic_time() < end; )
		if (!g_main_context_iteration(NULL, FALSE))
			g_usleep(1000);
}

/* The question is answered once the printers have been looked at three times more, and those looks are in the list. */
static gboolean on_question(gpointer u)
{
	(void)u;
	static int after;
	g_autoptr(GList) tops = gtk_window_list_toplevels();
	for (GList *l = tops; l; l = l->next) {
		if (!GTK_IS_MESSAGE_DIALOG(l->data) || !gtk_widget_get_visible(l->data))
			continue;
		if (gtk_dialog_get_widget_for_response(GTK_DIALOG(l->data), GTK_RESPONSE_CANCEL) == NULL) {
			said++;                  /* (a message, not a question) */
			gtk_dialog_response(GTK_DIALOG(l->data), GTK_RESPONSE_OK);
		} else if (!asked) {
			g_autofree char *text = NULL;
			g_object_get(l->data, "text", &text, NULL);
			g_print("     asked: %s\n", text);
			asked = 1;
			if (then_)
				now = then_;
		} else if (then_ && !scanning && after < 3) {
			after++;
			on_tick(NULL);           /* (its timer's, without the six seconds) */
		} else if (!scanning) {
			gtk_dialog_response(GTK_DIALOG(l->data), answer);
		}
	}
	return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	const char *which = argv[1], *want = NULL;
	gtk_init(&argc, &argv);
	did = g_string_new(NULL);
	settings_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_container_add(GTK_CONTAINER(settings_window), printers_module_build());
	gtk_widget_show_all(settings_window);
	for (int i = 0; i < 200 && (!last || scanning); i++)
		wait_ms(20);
	if (!last || last->printers->len != 4) {
		g_print("     the four printers aren't there to begin with\n");
		return 1;
	}
	gtk_list_box_select_row(GTK_LIST_BOX(list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(list), 2));
	answer = GTK_RESPONSE_OK;
	/* (they're listed by what they're called: other names, another order) */
	static const Queue_ other[] = {{"den", "Workshop"}, {"office", "Office"}, {"porch", "Back Porch"}, {NULL, NULL}};
	static const Queue_ gone[] = {{"attic", "Attic"}, {"den", "Den"}, {"porch", "Porch"}, {NULL, NULL}};
#define CASE(name) if (!strcmp(which, name))
	CASE("Another order and one printer fewer") {
		then_ = other;
		want = "printer-remove office";
	}
	CASE("The one asked about has gone") {
		then_ = gone;
		want = "";
	}
	CASE("The same printers as before") {
		then_ = first;
		want = "printer-remove office";
	}
	CASE("Nothing is looked at meanwhile")
		want = "printer-remove office";
	CASE("Cancel") {
		then_ = other;
		answer = GTK_RESPONSE_CANCEL;
		want = "";
	}
	if (!want)
		return 2;
	g_timeout_add(20, on_question, NULL);
	gtk_button_clicked(GTK_BUTTON(minus_btn));
	wait_ms(300);
	gboolean good = asked && !said && !strcmp(did->str, want);
	if (!good)
		g_print("     asked %d, messages %d, done: \"%s\", not \"%s\"\n", asked, said, did->str, want);
	fflush(stdout);
	_exit(good ? 0 : 1);
}
