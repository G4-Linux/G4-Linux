/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Mail's start: the application (one per session: a second g4-mail hands its command
 * line to the first), its settings, the look in light and dark, and helpers the
 * windows share.
 *
 *   g4-mail                         the mail window
 *   g4-mail mailto:ann@example.com?subject=Hi    a new message, filled in
 *   g4-mail --attach FILE...        a new message with these attached (Files' Share)
 *   g4-mail --compose               a new message
 *   g4-mail --preferences           Preferences
 *
 * Everything Mail writes (its cache, settings, attachments opened) is readable only
 * by you: the umask is 077 from the start. */
#include "mail.h"
#include <glib/gstdio.h>
#include <glib-unix.h>
#include <locale.h>
#include <sys/stat.h>
#include "g4tr.h"

GtkApplication *app;
GKeyFile *settings;
gboolean dark;
static GtkCssProvider *css;

/* ---- Settings: ~/.config/g4linux/mail/settings.conf, group [Mail] ---- */

static char *settings_path(void)
{
	return g_build_filename(dir_config(), "settings.conf", NULL);
}

static void settings_load(void)
{
	settings = g_key_file_new();
	char *p = settings_path();
	g_key_file_load_from_file(settings, p, G_KEY_FILE_NONE, NULL);
	g_free(p);
}

void settings_save(void)
{
	char *p = settings_path();
	gsize n;
	char *d = g_key_file_to_data(settings, &n, NULL);
	g_file_set_contents_full(p, d, n, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
	g_free(d);
	g_free(p);
}

int setting_int(const char *key, int def)
{
	static GMutex m;   /* (the idler reads one from its thread) */
	g_mutex_lock(&m);
	GError *e = NULL;
	int v = settings ? g_key_file_get_integer(settings, "Mail", key, &e) : def;
	if (e || !settings) {
		v = def;
		g_clear_error(&e);
	}
	g_mutex_unlock(&m);
	return v;
}

gboolean setting_bool(const char *key, gboolean def)
{
	GError *e = NULL;
	gboolean v = g_key_file_get_boolean(settings, "Mail", key, &e);
	if (e) {
		g_error_free(e);
		return def;
	}
	return v;
}

char *setting_str(const char *key, const char *def)
{
	char *v = g_key_file_get_string(settings, "Mail", key, NULL);
	return v ? v : g_strdup(def);
}

void set_setting_int(const char *key, int v)
{
	g_key_file_set_integer(settings, "Mail", key, v);
	settings_save();
}

void set_setting_bool(const char *key, gboolean v)
{
	g_key_file_set_boolean(settings, "Mail", key, v);
	settings_save();
}

void set_setting_str(const char *key, const char *v)
{
	g_key_file_set_string(settings, "Mail", key, v ? v : "");
	settings_save();
}

/* ---- The look: a light grey toolbar and favourites
 * bar, a frosted-grey sidebar, a white list and message; or the same in dark. The
 * toolbar's buttons, the search and the sidebar are the theme's (.g4-toolbar,
 * .g4-sidebar), as every G4 Linux program's; the rest is Mail's own. ---- */

#define CSS_COMMON \
	".g4mail label, .g4mail entry, .g4mail button, .g4mail treeview, .g4mail textview, .g4mail menuitem," \
	" .g4mail-aux label, .g4mail-aux entry, .g4mail-aux button, .g4mail-aux textview, .g4mail-aux treeview" \
	" { font-family: Inter; font-size: 9.75pt; }" \
	".g4mail .linked > button { border-radius: 0; border-right-width: 0; }" \
	".g4mail .linked > button:first-child { border-radius: 5px 0 0 5px; }" \
	".g4mail .linked > button:last-child { border-radius: 0 5px 5px 0; border-right-width: 1px; }" \
	".g4mail .favbar { padding: 3px 10px; }" \
	".g4mail .favbar button { border: none; background: none; box-shadow: none; padding: 1px 9px; min-height: 20px; border-radius: 5px; }" \
	".g4mail .favbar button label { font-size: 9.75pt; }" \
	".g4mail .sidebar-head { font-size: 8.25pt; font-weight: 700; padding: 10px 14px 2px; }" \
	".g4mail .sortbar { padding: 4px 8px 4px 20px; min-height: 22px; }" \
	".g4mail .sortbar button { border: none; background: none; box-shadow: none; padding: 0 4px; min-height: 18px; }" \
	".g4mail .sortbar button label { font-weight: 600; }" \
	".g4mail .status { font-size: 8.25pt; padding: 4px 12px 6px; }" \
	".g4mail .viewer-head { padding: 18px 22px 12px 28px; }" \
	".g4mail .sender { font-size: 13.5pt; font-weight: 600; }" \
	".g4mail .subject { font-size: 10.5pt; }" \
	".g4mail .meta, .g4mail .date { font-size: 9pt; }" \
	".g4mail .details { padding: 0; border: none; background: none; box-shadow: none; min-height: 0; }" \
	".g4mail .details label { font-size: 9.75pt; }" \
	".g4mail .banner { padding: 6px 28px; }" \
	".g4mail .banner button { min-height: 20px; padding: 0 10px; border-radius: 5px; }" \
	".g4mail .invite { padding: 10px 28px 12px; }" \
	".g4mail .invite-title { font-weight: 600; font-size: 10.5pt; }" \
	".g4mail .invite-note { padding-top: 4px; }" \
	".g4mail .chip { padding: 4px 8px; border-radius: 6px; border: 1px solid transparent; background: none; box-shadow: none; }" \
	".g4mail .chip label { font-size: 9pt; }" \
	".g4mail .thread { padding: 3px 28px; }" \
	".g4mail .thread button { border: none; background: none; box-shadow: none; padding: 2px 6px; border-radius: 5px; }" \
	".g4mail .empty { font-size: 16.5pt; }" \
	".g4mail paned > separator { min-width: 1px; min-height: 1px; }" \
	".g4mail textview.body text { font-family: Inter; font-size: 10.5pt; }" \
	".g4mail-aux .field-label { padding-left: 14px; }" \
	".g4mail-aux .field entry { border: none; background: none; box-shadow: none; padding: 0 4px; min-height: 30px; }" \
	".g4mail-aux .field { border-bottom: 1px solid; padding: 0 14px 0 0; }" \
	".g4mail-aux textview.compose text { font-family: Inter; font-size: 10.5pt; }" \
	".g4mail-aux .prefbar { padding: 4px 8px 0; }" \
	".g4mail-aux .prefbar button { border: none; background: none; box-shadow: none; padding: 4px 6px 3px; border-radius: 6px; min-width: 70px; }" \
	".g4mail-aux .prefbar button label { font-size: 9pt; }" \
	".g4mail-aux .form { padding: 18px 26px; }" \
	".g4mail-aux .caption { }" \
	".g4mail-aux .note { font-size: 9pt; }" \
	".g4mail-aux .big { font-size: 11.25pt; font-weight: 600; }" \
	".g4mail-aux .mono { font-family: \"JetBrains Mono\", monospace; font-size: 8.25pt; }" \
	".g4mail-aux list row { padding: 6px 10px; }" \
	".g4mail-aux .provider { padding: 5px 12px; }" \
	".g4mail-aux .provider label { font-size: 11.25pt; }" \
	".g4mail-aux .app-password { padding-bottom: 6px; }"

/* The colours are the theme's (g4_*), so Mail is Light or Dark, with the accent, as
 * System Settings' General pane says, and changes with it. */
static const char *CSS_COLOURS =
	/* (no grey of the window's own while the sidebar is glass: then g4glass.h paints it, everywhere but under that) */
	"window.g4mail:not(.g4-glass), window.g4mail-aux, .g4mail-aux dialog { background-color: @g4_window; }"
	"window.g4mail, window.g4mail-aux, .g4mail-aux dialog { color: @g4_text; }"
	".g4mail label, .g4mail-aux label { color: @g4_text; }"
	".g4mail menuitem:hover label, .g4mail-aux menuitem:hover label { color: #ffffff; }"
	/* (words on the accent: the rule above would make them dark) */
	".g4mail-aux row:selected:not(:backdrop) label, .g4mail-aux button.suggested-action:not(:disabled) label,"
	" .g4mail-aux button.default:not(:disabled) label { color: @g4_on_accent; }"
	".g4mail-aux button.suggested-action:disabled label, .g4mail-aux button.default:disabled label { color: @g4_text_disabled; }"
	".g4mail-aux label.problem { color: @g4_destructive; }"
	".g4mail treeview.view:drop(active) { border: 2px solid @g4_accent; border-radius: 5px; }"
	".g4mail.dragged { background-color: @g4_content; border: 1px solid mix(@g4_content, @g4_text, 0.3); }"
	".g4mail .favbar { background-color: mix(@g4_toolbar_bottom, @g4_sidebar, 0.5); border-bottom: 1px solid @g4_toolbar_line; }"
	".g4mail .favbar button label { color: @g4_text; }"
	".g4mail .g4-toolbar button { color: @g4_glyph; }"
	".g4mail .g4-toolbar button:disabled, .g4mail .g4-toolbar button:disabled label { color: @g4_toolbar_off; }"
	".g4mail .favbar button:hover { background-color: @g4_hover; }"
	".g4mail .favbar button:checked { background-color: alpha(@g4_text, .12); }"
	".g4mail .favbar button:checked label { color: @g4_text; }"
	".g4mail .sidebar-head, .g4mail .status { color: @g4_text_secondary; }"
	".g4mail .listcol, .g4mail .listcol treeview { background-color: @g4_content; }"
	".g4mail .listcol { border-right: 1px solid @g4_separator; }"
	".g4mail .sortbar { background-color: @g4_header; border-bottom: 1px solid @g4_separator; }"
	".g4mail .sortbar button label { color: @g4_text; }"
	".g4mail .sortbar button { color: @g4_text_secondary; }"
	".g4mail treeview.view:selected { background-color: transparent; }"
	".g4mail .viewer, .g4mail .viewer textview, .g4mail .viewer textview text, .g4mail .viewer viewport { background-color: @g4_content; color: @g4_text; }"
	".g4mail .viewer-head { border-bottom: 1px solid @g4_separator; }"
	".g4mail .date, .g4mail .meta, .g4mail .empty { color: @g4_text_secondary; }"
	".g4mail .details label { color: @g4_link; }"
	".g4mail .banner { background-color: mix(@g4_content, @g4_window, 0.5); border-bottom: 1px solid @g4_separator; }"
	".g4mail .banner label { color: @g4_text_secondary; }"
	".g4mail .invite label.invite-title, .g4mail .invite label.invite-when, .g4mail .invite label.invite-note,"
	" .g4mail .invite button:not(:disabled) label { color: @g4_text; }"
	".g4mail .chip:hover { background-color: @g4_hover; border-color: @g4_separator; }"
	".g4mail .thread { background-color: mix(@g4_content, @g4_window, 0.3); border-bottom: 1px solid @g4_separator; }"
	".g4mail .thread button:hover { background-color: @g4_hover; }"
	".g4mail .viewer button.details, .g4mail .viewer button.chip, .g4mail .viewer .thread button {"
	"  background-image: none; background-color: transparent; border-color: transparent; box-shadow: none; }"
	".g4mail .viewer button.chip:hover, .g4mail .viewer .thread button:hover { background-color: @g4_hover; }"
	".g4mail paned > separator { background-color: @g4_separator; }"
	".g4mail-aux .field { border-color: @g4_separator; }"
	".g4mail-aux .field-label { color: @g4_text_secondary; }"
	".g4mail-aux .field entry { color: @g4_text; }"
	".g4mail-aux .compose-body, .g4mail-aux textview.compose, .g4mail-aux textview.compose text { background-color: @g4_content; color: @g4_text; }"
	".g4mail-aux .fields { background-color: @g4_content; }"
	".g4mail-aux .prefbar { background-image: linear-gradient(@g4_toolbar_top, @g4_toolbar_bottom); border-bottom: 1px solid @g4_toolbar_line; }"
	".g4mail-aux .prefbar button:checked { background-color: alpha(@g4_text, .09); }"
	".g4mail-aux .note { color: @g4_text_secondary; }";

/* Is the theme dark now? (Its window colour, darker than half grey.) Mail's own
 * drawing (the list's rows, quoted text, icons) asks. */
static gboolean theme_is_dark(void)
{
	GtkWidgetPath *path = gtk_widget_path_new();
	gtk_widget_path_append_type(path, GTK_TYPE_WINDOW);
	GtkStyleContext *sc = gtk_style_context_new();
	gtk_style_context_set_path(sc, path);
	gtk_style_context_set_screen(sc, gdk_screen_get_default());
	GdkRGBA c;
	gboolean d = gtk_style_context_lookup_color(sc, "theme_bg_color", &c) && 0.299 * c.red + 0.587 * c.green + 0.114 * c.blue < 0.5;
	g_object_unref(sc);
	gtk_widget_path_unref(path);
	return d;
}

static gboolean restyle_later(gpointer u)
{
	(void)u;
	dark = theme_is_dark();
	if (main_window)
		window_refresh_list();
	return G_SOURCE_REMOVE;
}

static void on_theme_changed(GObject *o, GParamSpec *p, gpointer u)
{
	(void)o;
	(void)p;
	(void)u;
	/* (once GTK has read the new theme) */
	g_idle_add(restyle_later, NULL);
}

/* The G4 theme's colour names (g4_text, g4_accent...), for when another GTK theme is in use: the theme's own
 * colors-light.css at the lowest priority, so when G4 is the theme its colours (Light or Dark) always win. */
static void g4_colour_fallback(void)
{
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

void apply_appearance(void)
{
	if (!css) {
		css = gtk_css_provider_new();
		g4_colour_fallback();
		char *all = g_strconcat(CSS_COMMON, CSS_COLOURS, NULL);
		gtk_css_provider_load_from_data(css, all, -1, NULL);
		g_free(all);
		gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
							  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
		g_signal_connect(gtk_settings_get_default(), "notify::gtk-theme-name", G_CALLBACK(on_theme_changed), NULL);
		g_signal_connect(gtk_settings_get_default(), "notify::gtk-color-scheme", G_CALLBACK(on_theme_changed), NULL);   /* (a switch, by libg4-appearance) */
	}
	dark = theme_is_dark();
}

/* ---- Helpers ---- */

void open_uri(GtkWindow *parent, const char *uri)
{
	GError *e = NULL;
	if (g_str_has_prefix(uri, "mailto:")) {
		compose_new(window_current_account(), uri, NULL);
		return;
	}
	if (!g_app_info_launch_default_for_uri(uri, NULL, &e)) {
		message_dialog(parent, GTK_MESSAGE_WARNING, _("Mail couldn’t open the link."), e->message);
		g_error_free(e);
	}
}

gboolean has_sheet(GtkWindow *w)
{
	gboolean yes = FALSE;
	GList *all = gtk_window_list_toplevels();
	for (GList *l = all; l && w; l = l->next)
		yes |= gtk_window_get_transient_for(l->data) == w && gtk_window_get_modal(l->data) && gtk_widget_get_visible(l->data);
	g_list_free(all);
	if (yes)
		gtk_widget_error_bell(GTK_WIDGET(w));
	return yes;
}

GtkWidget *message_dialog(GtkWindow *parent, GtkMessageType type, const char *primary, const char *secondary)
{
	GtkWidget *d = gtk_message_dialog_new(parent, parent ? GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT : 0, type,
					      GTK_BUTTONS_OK, "%s", primary);
	if (secondary)
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
	gtk_window_set_title(GTK_WINDOW(d), _(APP_NAME));
	g_signal_connect(d, "response", G_CALLBACK(gtk_widget_destroy), NULL);
	gtk_widget_show(d);
	return d;
}

/* ---- Starting ---- */

static Account *default_account(void)
{
	char *id = setting_str("default-account", "");
	Account *a = account_by_id(id);
	g_free(id);
	for (guint i = 0; i < accounts->len && (!a || !a->enabled); i++)
		a = accounts->pdata[i];
	return a;
}

static int on_command_line(GApplication *ga, GApplicationCommandLine *cl, gpointer u)
{
	(void)ga;
	(void)u;
	int argc;
	gchar **argv = g_application_command_line_get_arguments(cl, &argc);
	gboolean compose = FALSE, prefs = FALSE;
	char *mailto = NULL;
	GPtrArray *attach = g_ptr_array_new_with_free_func(g_free);
	for (int i = 1; i < argc; i++) {
		const char *s = argv[i];
		if (!strcmp(s, "--attach")) {
			compose = TRUE;
			for (i++; i < argc && strncmp(argv[i], "--", 2); i++) {
				GFile *f = g_application_command_line_create_file_for_arg(cl, argv[i]);
				char *p = g_file_get_path(f);
				if (p)
					g_ptr_array_add(attach, p);
				g_object_unref(f);
			}
			i--;
		} else if (!strcmp(s, "--compose")) {
			compose = TRUE;
		} else if (!strcmp(s, "--preferences")) {
			prefs = TRUE;
		} else if (!strcmp(s, "--version")) {
			g_application_command_line_print(cl, _("Mail (G4 Linux) %s\n"), MAIL_VERSION);
			g_strfreev(argv);
			g_ptr_array_free(attach, TRUE);
			return 0;
		} else if (!strcmp(s, "--help") || !strcmp(s, "-h")) {
			g_application_command_line_print(cl, _("Usage: g4-mail [mailto:URI] [--attach FILE...] [--compose] [--preferences]\n"));
			g_strfreev(argv);
			g_ptr_array_free(attach, TRUE);
			return 0;
		} else if (str_ncase_has_prefix(s, "mailto:")) {
			g_free(mailto);
			mailto = g_strdup(s);
			compose = TRUE;
		} else {
			g_application_command_line_printerr(cl, "g4-mail: unknown option %s\n", s);
		}
	}
	if (!main_window)
		window_new();
	if (compose) {
		g_ptr_array_add(attach, NULL);
		compose_new(default_account(), mailto, attach->len > 1 ? (char **)attach->pdata : NULL);
	} else if (prefs) {
		prefs_show(0);
	} else {
		gtk_window_present(main_window);
	}
	g_free(mailto);
	g_ptr_array_free(attach, TRUE);
	g_strfreev(argv);
	return 0;
}

/* ---- Quitting ---- */

static gboolean quitting, no_question;   /* (the store's damaged: the next start asks about what's in the Outbox) */

static gboolean quit_when_done(gpointer u)
{
	static int waited;
	(void)u;
	/* a message on its way has a minute, and so has the answer to an invitation; drafts, copies and marks, a few
	 * seconds (they're kept, and done the next time, if the server is slow) */
	waited++;
	if (((sync_sending() || invite_answering()) && waited < 60 * 4) || (sync_busy() && waited < 5 * 4))
		return G_SOURCE_CONTINUE;
	g_application_quit(G_APPLICATION(app));
	return G_SOURCE_REMOVE;
}

void mail_quit(void)
{
	if (quitting)
		return;
	compose_save_all();
	int n = 0;
	for (guint i = 0; i < accounts->len && !sync_sending() && !no_question; i++) {
		Account *a = accounts->pdata[i];
		n += a->enabled ? store_ops_waiting(ui_db, a->id, TRUE) : 0;    /* (one that's off sends nothing the next time either) */
	}
	if (n && main_window) {
		char *t = n == 1 ? g_strdup(_("One message hasn’t been sent yet.")) : g_strdup_printf(_("%d messages haven’t been sent yet."), n);
		GtkWidget *d = gtk_message_dialog_new(main_window, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", t);
		g_free(t);
		gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", _("Mail will send what’s in the Outbox the next time it’s open."));
		gtk_dialog_add_buttons(GTK_DIALOG(d), _("Cancel"), GTK_RESPONSE_CANCEL, _("Quit"), GTK_RESPONSE_OK, NULL);
		gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
		int r = gtk_dialog_run(GTK_DIALOG(d));
		gtk_widget_destroy(d);
		if (r != GTK_RESPONSE_OK)
			return;
	}
	quitting = TRUE;
	for (GList *l = gtk_application_get_windows(app); l; l = l->next)
		gtk_widget_hide(l->data);
	if (quit_when_done(NULL))
		g_timeout_add(250, quit_when_done, NULL);
}

static void on_window_removed(GtkApplication *ga, GtkWindow *w, gpointer u)
{
	(void)w;
	(void)u;
	if (!gtk_application_get_windows(ga))
		mail_quit();
}

static gboolean quit_when_answered(gpointer u)
{
	static int waited;
	(void)u;
	if (invite_answering() && ++waited < 30)
		return G_SOURCE_CONTINUE;
	g_application_quit(G_APPLICATION(app));
	return G_SOURCE_REMOVE;
}

/* (logging out, or shutting down: what's being written is kept, and no questions; an invitation's answer that Calendar
 * has in hand has three seconds to get to the Outbox) */
static gboolean on_term(gpointer u)
{
	(void)u;
	compose_save_all();
	if (quit_when_answered(NULL))
		g_timeout_add(100, quit_when_answered, NULL);
	return G_SOURCE_REMOVE;
}

static void on_network(GNetworkMonitor *m, gboolean up, gpointer u)
{
	(void)u;
	(void)m;
	static gint64 last;
	gint64 now = g_get_monotonic_time();
	if (!up || now - last < 3 * G_USEC_PER_SEC)     /* (a new address comes in several changes) */
		return;
	last = now;
	for (guint i = 0; i < accounts->len; i++) {
		sync_network_changed(accounts->pdata[i]);
		sync_send_waiting(accounts->pdata[i]);
	}
}

/* (Mail stopped while a message was being handed over, the last time) */
static char *damage_said;              /* store_check's */

static void on_quit_answer(GtkDialog *d, int r, gpointer u)
{
	(void)u;
	gtk_widget_destroy(GTK_WIDGET(d));
	if (r != GTK_RESPONSE_OK)
		return;
	no_question = TRUE;
	mail_quit();
}

static gboolean any_pop(void)
{
	for (guint i = 0; accounts && i < accounts->len; i++)
		if (((Account *)accounts->pdata[i])->pop)
			return TRUE;
	return FALSE;
}

/* Found while Mail's running: a new one can only be made by the next start. */
static void on_damaged(void)
{
	GtkWidget *d = gtk_message_dialog_new(main_window, 0, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, _("Mail’s own copy of your mail may be damaged."));
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
		any_pop() ? _("Quit Mail, then open it again: it will check the copy, and make a new one if it needs to. Your messages aren’t lost.")
			  : _("Quit Mail, then open it again: it will check the copy, and make a new one if it needs to. Your messages are still on the mail server."));
	gtk_dialog_add_buttons(GTK_DIALOG(d), _("Not Now"), GTK_RESPONSE_CANCEL, _("Quit Mail"), GTK_RESPONSE_OK, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	gtk_window_set_title(GTK_WINDOW(d), APP_NAME);
	g_signal_connect(d, "response", G_CALLBACK(on_quit_answer), NULL);
	gtk_widget_show(d);
}

static gboolean ask_later(gpointer u);

static void ask_next(GtkWidget *d, gpointer u)
{
	(void)d;
	(void)u;
	g_timeout_add(100, ask_later, NULL);
}

static gboolean ask_later(gpointer u)
{
	(void)u;
	gint64 id;
	if (damage_said && main_window) {
		GtkWidget *d = message_dialog(main_window, GTK_MESSAGE_WARNING, _("Mail’s own copy of your mail was damaged, so Mail has made a new one."), damage_said);
		g_clear_pointer(&damage_said, g_free);
		g_signal_connect(d, "destroy", G_CALLBACK(ask_next), NULL);     /* (what's asked about needs this said first) */
		return G_SOURCE_REMOVE;
	}
	while (main_window && (id = store_ask_about(ui_db))) {
		window_ask_unknown(id);
		if (store_ask_about(ui_db) == id)
			break;                  /* (it can't be written that it was asked) */
	}
	return G_SOURCE_REMOVE;
}

/* The store is there: what was left to do is done, and the servers are looked at. */
static void begin(void)
{
	store_ops_idle(ui_db);
	g_timeout_add(1500, ask_later, NULL);
	for (guint i = 0; i < accounts->len; i++)
		sync_start(accounts->pdata[i]);
}

/* It wasn't (the window says so meanwhile). */
static gboolean open_again(gpointer u)
{
	(void)u;
	sqlite3 *db = store_open();
	if (!store_on_disk(db)) {
		store_close(db);
		window_store_away();
		g_timeout_add_seconds((guint)store_again(), open_again, NULL);
		return G_SOURCE_REMOVE;
	}
	store_close(ui_db);
	ui_db = db;
	begin();
	window_store_opened();
	return G_SOURCE_REMOVE;
}

static void on_startup(GApplication *ga, gpointer u)
{
	(void)ga;
	(void)u;
	g_set_application_name(_(APP_NAME));
	gdk_set_program_class(APP_NAME);
	settings_load();
	apply_appearance();
	window_menus_install();
	accounts_load();
	damage_said = store_check();
	store_damaged_hook = on_damaged;
	ui_db = store_open();
	notify_init();
	/* Mail goes when its last window does, but not before what's being sent is (mail_quit) */
	g_application_hold(ga);
	g_signal_connect_after(ga, "window-removed", G_CALLBACK(on_window_removed), NULL);
	g_unix_signal_add(SIGTERM, on_term, NULL);
	g_unix_signal_add(SIGHUP, on_term, NULL);
	g_signal_connect(g_network_monitor_get_default(), "network-changed", G_CALLBACK(on_network), NULL);
	if (store_on_disk(ui_db))
		begin();
	else
		g_timeout_add_seconds((guint)store_again(), open_again, NULL);
}

static void on_shutdown(GApplication *ga, gpointer u)
{
	(void)ga;
	(void)u;
	for (guint i = 0; i < accounts->len; i++)
		sync_stop(accounts->pdata[i]);
	popbox_leave();
	notify_badge(0);
	/* attachments opened this session go with it */
	char *cmd = g_strdup_printf("%s", dir_runtime());
	GDir *d = g_dir_open(cmd, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		char *sub = g_build_filename(cmd, n, NULL);
		GDir *dd = g_dir_open(sub, 0, NULL);
		const char *f;
		while (dd && (f = g_dir_read_name(dd))) {
			char *p = g_build_filename(sub, f, NULL);
			g_unlink(p);
			g_free(p);
		}
		if (dd)
			g_dir_close(dd);
		g_rmdir(sub);
		g_free(sub);
	}
	if (d)
		g_dir_close(d);
	g_free(cmd);
}

int main(int argc, char **argv)
{
	umask(077);
	setlocale(LC_ALL, "");
	g4_tr_init();
	mail_debug = g_getenv("G4_MAIL_DEBUG") != NULL;
	if (argc == 3 && !strcmp(argv[1], POPBOX_TRY))
		return popbox_try(argv[2]);
	/* Web engine r420 alone decodes a photo in a message again on every repaint: off, as in the
	 * Browser (g4-browser.c says why, and why a person's own 0 is taken away). Here, before
	 * there are threads. */
	const char *subsampling = g_getenv("WEBKIT_DISABLE_IMAGE_SUBSAMPLING");
	if (!subsampling && g_file_test("/var/db/pkg/net-libs/webkit-gtk-2.52.6-r420", G_FILE_TEST_IS_DIR))
		g_setenv("WEBKIT_DISABLE_IMAGE_SUBSAMPLING", "1", TRUE);
	else if (!g_strcmp0(subsampling, "0"))
		g_unsetenv("WEBKIT_DISABLE_IMAGE_SUBSAMPLING");
	/* No OpenGL set up for letters, which the processor draws (as in the Browser) */
	g_setenv("WEBKIT_DISABLE_DMABUF_RENDERER", "1", FALSE);
	/* Letters have no way to the message bus (also as in the Browser) */
	g_setenv("WEBKIT_PAGES_WITHOUT_SESSION_BUS", "1", FALSE);
	gdk_set_allowed_backends("x11");
	/* WM_CLASS ("g4-mail", "Mail"): the menu bar and the Dock know it by that */
	g_set_prgname("g4-mail");
	gdk_set_program_class(APP_NAME);
	GApplicationFlags flags = G_APPLICATION_HANDLES_COMMAND_LINE;
	if (g_getenv("G4_MAIL_NO_UNIQUE"))
		flags |= G_APPLICATION_NON_UNIQUE;
	app = gtk_application_new(APP_ID, flags);
	g_signal_connect(app, "startup", G_CALLBACK(on_startup), NULL);
	g_signal_connect(app, "command-line", G_CALLBACK(on_command_line), NULL);
	g_signal_connect(app, "shutdown", G_CALLBACK(on_shutdown), NULL);
	int r = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return r;
}
