/* SPDX-License-Identifier: GPL-2.0-or-later */
/* server.c: Go > Connect to Server (Command-K): an address, the servers used before, and
 * gvfs to make the connection (SFTP, FTP, WebDAV; Windows shares with the store's add-on).
 *
 * The servers used before are in ~/.config/g4linux/servers, an address a line, newest first.
 * An address never holds a password: one typed in it is refused, not kept. */
#include "files.h"

#include <string.h>
#include "g4tr.h"

#define KEEP 10
#define SMB_PACKAGE "g4linux/files-smb"

typedef struct {
	Win *w;
	GtkWidget *d, *entry, *list, *go, *forget, *busy, *said;
	GCancellable *cancel;        /* while connecting */
	char *uri;                   /* what is being connected to */
} Ask;

static char *servers_path(void)
{
	return g_build_filename(g_get_user_config_dir(), "g4linux", "servers", NULL);
}

static GPtrArray *servers_load(void)
{
	GPtrArray *a = g_ptr_array_new_with_free_func(g_free);
	g_autofree char *path = servers_path(), *text = NULL;
	if (g_file_get_contents(path, &text, NULL, NULL)) {
		g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
		for (char **l = lines; *l && a->len < KEEP; l++)
			if (*g_strstrip(*l) && **l != '#' && g_utf8_validate(*l, -1, NULL))
				g_ptr_array_add(a, g_strdup(*l));
	}
	return a;
}

static void servers_save(GPtrArray *a)
{
	g_autofree char *path = servers_path(), *dir = g_path_get_dirname(path);
	GString *s = g_string_new(NULL);
	for (guint i = 0; i < a->len && i < KEEP; i++)
		g_string_append_printf(s, "%s\n", (char *)a->pdata[i]);
	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents_full(path, s->str, (gssize)s->len, G_FILE_SET_CONTENTS_CONSISTENT, 0600, NULL);
	g_string_free(s, TRUE);
}

static void servers_note(const char *uri, gboolean keep)
{
	GPtrArray *a = servers_load();
	for (guint i = 0; i < a->len; i++)
		if (!strcmp(a->pdata[i], uri))
			g_ptr_array_remove_index(a, i--);
	if (keep)
		g_ptr_array_insert(a, 0, g_strdup(uri));
	servers_save(a);
	g_ptr_array_unref(a);
}

/* What was typed, as an address gvfs knows: a bare name is SFTP. NULL with WHY to say. */
char *server_address(const char *typed, const char **why)
{
	static const struct { const char *typed, *real; } schemes[] = {
		{"sftp", "sftp"}, {"ssh", "sftp"}, {"ftp", "ftp"}, {"ftps", "ftps"}, {"smb", "smb"}, {"cifs", "smb"},
		{"dav", "dav"}, {"davs", "davs"}, {"http", "dav"}, {"https", "davs"},
	};
	g_autofree char *t = g_strstrip(g_strdup(typed));
	const char *rest = t, *scheme = "sftp", *sep = strstr(t, "://");
	*why = NULL;
	if (g_str_has_prefix(t, "\\\\")) {          /* (as Windows writes a share) */
		scheme = "smb";
		g_strdelimit(t, "\\", '/');
		rest = t + 2;
	} else if (sep) {
		g_autofree char *s = g_ascii_strdown(t, sep - t);
		scheme = NULL;
		for (guint i = 0; i < G_N_ELEMENTS(schemes); i++)
			if (!strcmp(s, schemes[i].typed))
				scheme = schemes[i].real;
		rest = sep + 3;
	}
	if (!scheme) {
		*why = _("Files can’t connect to that kind of server. Use an address that begins with sftp://, ftp://, davs:// or smb://.");
		return NULL;
	}
	size_t hl = strcspn(rest, "/");
	g_autofree char *host = g_strndup(rest, hl);
	const char *at = strrchr(host, '@'), *name = at ? at + 1 : host;
	if (!*name || *name == ':' || strpbrk(host, " \t?#%<>\"") || !g_utf8_validate(t, -1, NULL)) {
		*why = _("Type the server’s name or number, such as sftp://server.local.");
		return NULL;
	}
	if (at && memchr(host, ':', (size_t)(at - host))) {
		*why = _("Leave the password out of the address. Files asks for it when it connects.");
		return NULL;
	}
	g_autofree char *path = g_uri_escape_string(rest + hl, "/%:@!$&'()*+,;=~", TRUE);
	return g_strdup_printf("%s://%s%s", scheme, host, *path ? path : "/");
}

/* GVfs can make this kind of connection? GIO only knows what it could do when Files was opened. Windows
 * Sharing, from the App Store, may have come since: gvfsd is told when it's installed (its ebuild does
 * that), and its file is there. Nothing has to be closed, and nobody has to log out. */
#ifndef SMB_MOUNT
#define SMB_MOUNT "/usr/share/gvfs/mounts/smb.mount"
#endif
static gboolean can_reach(const char *scheme)
{
	const char *const *s = g_vfs_get_supported_uri_schemes(g_vfs_get_default());
	return (s && g_strv_contains(s, scheme)) ||
	       (g_str_equal(scheme, "smb") && g_file_test(SMB_MOUNT, G_FILE_TEST_EXISTS));
}

/* The store has the add-on? (Its list as downloaded last, else as installed.) */
static gboolean smb_in_store(void)
{
	g_autofree char *mine = g_build_filename(g_get_user_cache_dir(), "g4linux", "store.conf", NULL);
	const char *paths[] = {mine, "/usr/share/g4linux/shell/store.conf"};
	for (guint i = 0; i < G_N_ELEMENTS(paths); i++) {
		g_autofree char *text = NULL;
		if (g_file_get_contents(paths[i], &text, NULL, NULL) && strstr(text, SMB_PACKAGE))
			return TRUE;
	}
	return FALSE;
}

static void say(Ask *a, const char *text)
{
	gtk_label_set_text(GTK_LABEL(a->said), text ? text : "");
	gtk_widget_set_visible(a->said, text && *text);
}

static void set_busy(Ask *a, gboolean busy)
{
	gtk_widget_set_visible(a->busy, busy);
	g_object_set(a->busy, "active", busy, NULL);
	gtk_widget_set_sensitive(a->entry, !busy);
	gtk_widget_set_sensitive(a->list, !busy);
	gtk_widget_set_sensitive(a->go, !busy && *gtk_entry_get_text(GTK_ENTRY(a->entry)));
}

static void ask_free(Ask *a)
{
	g_clear_object(&a->cancel);
	g_free(a->uri);
	g_free(a);
}

/* Why it failed, in words that say what to try; gvfs's own where it isn't one of these. */
static char *failure(const char *uri, const GError *err)
{
	static const struct { int code; const char *text; } known[] = {
		{G_IO_ERROR_HOST_NOT_FOUND, N_("There’s no server with that name on the network. Check the address.")},
		{G_IO_ERROR_CONNECTION_REFUSED, N_("The server is there, but it isn’t offering this kind of connection.")},
		{G_IO_ERROR_HOST_UNREACHABLE, N_("The server can’t be reached. Check that it’s on, and that this computer is on the network.")},
		{G_IO_ERROR_NETWORK_UNREACHABLE, N_("This computer isn’t on a network that reaches the server.")},
		{G_IO_ERROR_TIMED_OUT, N_("The server didn’t answer. Check the address, and that it’s on.")},
		{G_IO_ERROR_PERMISSION_DENIED, N_("The server didn’t accept the name or the password.")},
	};
	g_autofree char *scheme = g_uri_parse_scheme(uri);
	if (scheme && g_vfs_get_supported_uri_schemes(g_vfs_get_default()) && !can_reach(scheme))
		return g_strdup_printf(_("Files can’t connect to %s:// servers on this computer."), scheme);
	for (guint i = 0; err->domain == G_IO_ERROR && i < G_N_ELEMENTS(known); i++)
		if (err->code == known[i].code)
			return g_strdup(_(known[i].text));
	return g_strdup_printf(_("Files couldn’t connect. %s"), err->message);
}

static void on_connected(GObject *src, GAsyncResult *res, gpointer p)
{
	Ask *a = p;
	GFile *f = G_FILE(src);
	GError *err = NULL;
	gboolean ok = g_file_mount_enclosing_volume_finish(f, res, &err);
	if (!ok && g_error_matches(err, G_IO_ERROR, G_IO_ERROR_ALREADY_MOUNTED))
		ok = TRUE;
	if (!a->d) {                       /* (cancelled, and the window gone) */
		g_clear_error(&err);
		ask_free(a);
		return;
	}
	set_busy(a, FALSE);
	g_clear_object(&a->cancel);
	if (!ok) {
		gboolean quiet = g_error_matches(err, G_IO_ERROR, G_IO_ERROR_FAILED_HANDLED) ||
				 g_error_matches(err, G_IO_ERROR, G_IO_ERROR_CANCELLED);
		g_autofree char *t = quiet ? NULL : failure(a->uri, err);
		say(a, t);
		g_clear_error(&err);
		gtk_widget_grab_focus(a->entry);
		return;
	}
	servers_note(a->uri, TRUE);
	/* No folder in the address: the one the server gives (over SFTP, the person's home). */
	GFile *to = g_object_ref(f);
	const char *rest = strstr(a->uri, "://") + 3, *slash = strchr(rest, '/');
	GMount *m = !slash || !slash[1] ? g_file_find_enclosing_mount(f, NULL, NULL) : NULL;
	if (m) {
		g_object_unref(to);
		to = g_mount_get_default_location(m);
		g_object_unref(m);
	}
	if (a->w->desk)          /* (asked from the desktop) */
		win_new(to, a->w->mode);
	else if (g_list_find(windows, a->w))
		win_go(a->w, to, TRUE, NULL);
	g_object_unref(to);
	gtk_widget_destroy(a->d);
}

static void on_store(GtkButton *b, Ask *a)
{
	(void)b;
	const char *argv[] = {"g4-store", "--search", "Windows Sharing", NULL};   /* no-tr */
	g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
	gtk_widget_destroy(a->d);
}

static void offer_smb(Ask *a)
{
	gboolean there = smb_in_store();
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(a->d), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_INFO,
					      GTK_BUTTONS_NONE, _("Windows shares need an add-on."));
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", there
		? _("Install Windows Sharing from the App Store, then connect again.")
		: _("It isn’t in the App Store on this computer yet. If the server also offers SFTP, connect with sftp:// instead."));
	gtk_dialog_add_button(GTK_DIALOG(d), there ? _("Cancel") : _("OK"), GTK_RESPONSE_CANCEL);
	if (there)
		gtk_dialog_add_button(GTK_DIALOG(d), _("Open App Store"), GTK_RESPONSE_OK);
	gtk_dialog_set_default_response(GTK_DIALOG(d), there ? GTK_RESPONSE_OK : GTK_RESPONSE_CANCEL);
	int r = gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
	if (r == GTK_RESPONSE_OK)
		on_store(NULL, a);
}

static void connect_now(Ask *a)
{
	const char *why;
	char *uri = server_address(gtk_entry_get_text(GTK_ENTRY(a->entry)), &why);
	if (!uri) {
		say(a, why);
		return;
	}
	say(a, NULL);
	if (g_str_has_prefix(uri, "smb:") && !can_reach("smb")) {
		g_free(uri);
		offer_smb(a);
		return;
	}
	g_free(a->uri);
	a->uri = uri;
	a->cancel = g_cancellable_new();
	set_busy(a, TRUE);
	GFile *f = g_file_new_for_uri(uri);
	GMountOperation *op = gtk_mount_operation_new(GTK_WINDOW(a->d));      /* (asks the name, the password, a new host's key) */
	g_file_mount_enclosing_volume(f, G_MOUNT_MOUNT_NONE, op, a->cancel, on_connected, a);
	g_object_unref(op);
	g_object_unref(f);
}

static const char *row_uri(GtkListBoxRow *r)
{
	return r ? g_object_get_data(G_OBJECT(r), "uri") : NULL;
}

static void fill(Ask *a)
{
	GList *kids = gtk_container_get_children(GTK_CONTAINER(a->list));
	g_list_free_full(kids, (GDestroyNotify)gtk_widget_destroy);
	GPtrArray *s = servers_load();
	for (guint i = 0; i < s->len; i++) {
		GtkWidget *l = gtk_label_new(s->pdata[i]);
		gtk_label_set_xalign(GTK_LABEL(l), 0);
		gtk_label_set_ellipsize(GTK_LABEL(l), PANGO_ELLIPSIZE_MIDDLE);
		g_object_set(l, "margin-start", 8, "margin-end", 8, "margin-top", 4, "margin-bottom", 4, NULL);
		GtkWidget *r = gtk_list_box_row_new();
		gtk_container_add(GTK_CONTAINER(r), l);
		g_object_set_data_full(G_OBJECT(r), "uri", g_strdup(s->pdata[i]), g_free);
		gtk_container_add(GTK_CONTAINER(a->list), r);
	}
	gtk_widget_show_all(a->list);
	gtk_widget_set_sensitive(a->forget, FALSE);
	g_ptr_array_unref(s);
}

static void on_picked(GtkListBox *lb, GtkListBoxRow *r, Ask *a)
{
	(void)lb;
	gtk_widget_set_sensitive(a->forget, r != NULL);
	if (r)
		gtk_entry_set_text(GTK_ENTRY(a->entry), row_uri(r));
}

static void on_row(GtkListBox *lb, GtkListBoxRow *r, Ask *a)
{
	(void)lb;
	gtk_entry_set_text(GTK_ENTRY(a->entry), row_uri(r));
	connect_now(a);
}

static void on_forget(GtkButton *b, Ask *a)
{
	(void)b;
	const char *u = row_uri(gtk_list_box_get_selected_row(GTK_LIST_BOX(a->list)));
	if (u)
		servers_note(u, FALSE);
	fill(a);
}

static void on_typed(GtkEditable *e, Ask *a)
{
	(void)e;
	gtk_widget_set_sensitive(a->go, *gtk_entry_get_text(GTK_ENTRY(a->entry)) != 0);
	say(a, NULL);
}

static void on_response(GtkDialog *d, int r, Ask *a)
{
	if (r == GTK_RESPONSE_OK) {
		if (!a->cancel)
			connect_now(a);
	} else if (a->cancel) {
		g_cancellable_cancel(a->cancel);          /* Cancel: first the connecting, then the window */
	} else {
		gtk_widget_destroy(GTK_WIDGET(d));
	}
}

static void on_gone(GtkWidget *d, Ask *a)
{
	(void)d;
	a->d = NULL;
	if (a->cancel)
		g_cancellable_cancel(a->cancel);          /* (on_connected frees it) */
	else
		ask_free(a);
}

void server_connect(Win *w)
{
	Ask *a = g_new0(Ask, 1);
	a->w = w;
	a->d = gtk_dialog_new_with_buttons(_("Connect to Server"), GTK_WINDOW(w->window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					   _("Cancel"), GTK_RESPONSE_CANCEL, _("Connect"), GTK_RESPONSE_OK, NULL);
	gtk_window_set_resizable(GTK_WINDOW(a->d), FALSE);
	gtk_dialog_set_default_response(GTK_DIALOG(a->d), GTK_RESPONSE_OK);
	a->go = gtk_dialog_get_widget_for_response(GTK_DIALOG(a->d), GTK_RESPONSE_OK);
	GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(a->d));
	gtk_container_set_border_width(GTK_CONTAINER(box), 14);
	gtk_box_set_spacing(GTK_BOX(box), 8);
	GtkWidget *l = gtk_label_new_with_mnemonic(_("Server _Address:"));
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	a->entry = gtk_entry_new();
	gtk_label_set_mnemonic_widget(GTK_LABEL(l), a->entry);
	gtk_entry_set_placeholder_text(GTK_ENTRY(a->entry), _("sftp://name@server.local"));
	gtk_entry_set_activates_default(GTK_ENTRY(a->entry), TRUE);
	gtk_entry_set_width_chars(GTK_ENTRY(a->entry), 44);
	GtkWidget *l2 = gtk_label_new(_("Recent Servers:"));
	gtk_label_set_xalign(GTK_LABEL(l2), 0);
	a->list = gtk_list_box_new();
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(a->list), FALSE);
	GtkWidget *none = gtk_label_new(_("Servers you connect to are listed here."));
	gtk_style_context_add_class(gtk_widget_get_style_context(none), "dim-label");
	gtk_widget_set_valign(none, GTK_ALIGN_CENTER);
	gtk_widget_show(none);
	gtk_list_box_set_placeholder(GTK_LIST_BOX(a->list), none);
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_widget_set_size_request(sw, -1, 130);
	gtk_container_add(GTK_CONTAINER(sw), a->list);
	atk_object_set_name(gtk_widget_get_accessible(a->list), _("Recent Servers"));
	a->forget = gtk_button_new_with_label(_("Remove from List"));
	a->busy = gtk_spinner_new();
	a->said = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(a->said), 0);
	gtk_label_set_line_wrap(GTK_LABEL(a->said), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(a->said), 52);
	GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_box_pack_start(GTK_BOX(row), a->forget, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(row), a->busy, FALSE, FALSE, 0);
	GtkWidget *all[] = {l, a->entry, a->said, l2, sw, row};
	for (guint i = 0; i < G_N_ELEMENTS(all); i++)
		gtk_box_pack_start(GTK_BOX(box), all[i], all[i] == sw, TRUE, 0);
	g_signal_connect(a->entry, "changed", G_CALLBACK(on_typed), a);
	g_signal_connect(a->list, "row-selected", G_CALLBACK(on_picked), a);
	g_signal_connect(a->list, "row-activated", G_CALLBACK(on_row), a);
	g_signal_connect(a->forget, "clicked", G_CALLBACK(on_forget), a);
	g_signal_connect(a->d, "response", G_CALLBACK(on_response), a);
	g_signal_connect(a->d, "destroy", G_CALLBACK(on_gone), a);
	fill(a);
	gtk_widget_show_all(a->d);
	say(a, NULL);
	set_busy(a, FALSE);
	gtk_widget_grab_focus(a->entry);
}
