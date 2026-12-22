/* SPDX-License-Identifier: GPL-2.0-or-later */
/* bring.h: the Setup Assistant's "Bring your files from a backup" (--system), between Wi-Fi and the account.
 *
 * One list: "Don't bring anything", chosen to begin with, and whatever g4-backup finds on the disks connected:
 * people in Backups' own backups, and copies of home folders made by hand (which is how they come across from
 * 2026.12.5). It looks again whenever a disk is plugged in. Continue checks that it fits before anything's made.
 * The files are brought by g4-backup import while the account is made, before its first login (assistant.c's
 * make_steps), into the new home folder only: g4-backup won't write in one that's been used.
 *
 * Tests: G4_SETUP_BACKUP is run in place of g4-backup, in a dry run too. */
#define G4_BACKUP "/usr/bin/g4-backup"

typedef struct {
	char **args;                    /* import's: backup UUID MAC latest LOGIN, or copy UUID PATH */
	char *login, *name, *key;
} Bring;

static GPtrArray *brings;               /* NULL first: nothing */
static Bring *bring;                    /* the one chosen, or NULL */
static GtkWidget *bring_list, *bring_hint, *bring_error, *bring_spin;
static GFileMonitor *bring_watch;
static GSubprocess *bring_asking;       /* a scan, or the measuring */
static guint bring_soon;
static gboolean bring_again, bring_filling;
static char *bring_fits, *bring_key;    /* the choice that's been measured; the choice kept while the list is made again */
static char *bring_lost;                /* what to say at the end, if some of it couldn't be brought */
static gboolean bring_tried;            /* an import was begun: if it's to be none after all, g4-backup is told */

static const char *bring_engine(void)
{
	const char *t = g_getenv("G4_SETUP_BACKUP");
	return t ? t : G4_BACKUP;
}

static gboolean bring_possible(void)
{
	return g_file_test(bring_engine(), G_FILE_TEST_IS_EXECUTABLE);
}

static void bring_free(gpointer p)
{
	Bring *b = p;
	if (!b)
		return;
	g_strfreev(b->args);
	g_free(b->login);
	g_free(b->name);
	g_free(b->key);
	g_free(b);
}

static char *bring_value(char **lines, const char *key)
{
	size_t n = strlen(key);
	for (int i = 0; lines[i]; i++)
		if (!strncmp(lines[i], key, n) && lines[i][n] == '=')
			return g_strcompress(lines[i] + n + 1);
	return g_strdup("");
}

static void bring_row(Bring *b, const char *title, const char *detail)
{
	GtkWidget *r = gtk_list_box_row_new(), *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
	gtk_container_set_border_width(GTK_CONTAINER(v), 6);
	GtkWidget *t = sui_label(title, NULL, 0, 0), *d = sui_label(detail, "gs-subtitle", 0, 0);
	gtk_label_set_ellipsize(GTK_LABEL(t), PANGO_ELLIPSIZE_END);
	gtk_label_set_ellipsize(GTK_LABEL(d), PANGO_ELLIPSIZE_MIDDLE);
	gtk_box_pack_start(GTK_BOX(v), t, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(v), d, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(r), v);
	g_object_set_data(G_OBJECT(r), "bring", b);
	gtk_container_add(GTK_CONTAINER(bring_list), r);
	gtk_widget_show_all(r);
	if (b ? !g_strcmp0(b->key, bring_key) : !bring_key)
		gtk_list_box_select_row(GTK_LIST_BOX(bring_list), GTK_LIST_BOX_ROW(r));
}

static void bring_fill(const char *out)
{
	bring_filling = TRUE;
	bring = NULL;
	gtk_container_foreach(GTK_CONTAINER(bring_list), destroy_child, NULL);
	if (brings)
		g_ptr_array_unref(brings);
	brings = g_ptr_array_new_with_free_func(bring_free);
	bring_row(NULL, _("Don’t bring anything"), _("Start with an empty home folder."));
	g_auto(GStrv) blocks = g_strsplit(out ? out : "", "\n\n", -1);
	for (int i = 0; blocks[i]; i++) {
		g_auto(GStrv) l = g_strsplit(blocks[i], "\n", -1);
		g_autofree char *kind = bring_value(l, "kind"), *disk = bring_value(l, "disk"), *label = bring_value(l, "label");
		g_autofree char *login = bring_value(l, "login"), *name = bring_value(l, "name"), *mac = bring_value(l, "mac");
		g_autofree char *mac_name = bring_value(l, "mac-name"), *path = bring_value(l, "path"), *time = bring_value(l, "time");
		gboolean copy = !strcmp(kind, "copy");
		if (!*disk || (!copy && strcmp(kind, "backup")))
			continue;
		Bring *b = g_new0(Bring, 1);
		const char *as_backup[] = {"backup", disk, mac, "latest", login, NULL}, *as_copy[] = {"copy", disk, path, NULL};
		b->args = g_strdupv((char **)(copy ? as_copy : as_backup));
		b->login = g_strdup(login);
		b->name = g_strdup(name);
		b->key = g_strjoinv("\n", b->args);
		g_ptr_array_add(brings, b);
		g_autofree char *shown = g_filename_display_name(!strcmp(path, ".") ? label : path);
		g_autofree char *on = g_utf8_make_valid(*label ? label : _("a disk with no name"), -1);
		g_autofree char *who = g_utf8_make_valid(*name ? name : login, -1), *of = g_utf8_make_valid(mac_name, -1);
		g_autofree char *title = copy ? g_strdup_printf(_("The files in “%s”"), shown) : g_strdup_printf(_("%s’s files"), who);
		g_autoptr(GDateTime) d = g_date_time_new_from_unix_local(g_ascii_strtoll(time, NULL, 10));
		g_autofree char *when = d ? g4_date(d, G4_DAY_SHORT) : g_strdup("");
		g_autofree char *detail = copy ? g_strdup_printf(_("A copy of a home folder, on %s"), on)
					       : g_strdup_printf(/* TR: a backup: the Mac it is of, its day, the disk it is on */
					       _("%s, %s, on %s"), of, when, on);
		bring_row(b, title, detail);
	}
	bring_filling = FALSE;
	if (!gtk_list_box_get_selected_row(GTK_LIST_BOX(bring_list))) {    /* (its disk has gone) */
		g_clear_pointer(&bring_key, g_free);
		gtk_list_box_select_row(GTK_LIST_BOX(bring_list), gtk_list_box_get_row_at_index(GTK_LIST_BOX(bring_list), 0));
	}
	GtkListBoxRow *r = gtk_list_box_get_selected_row(GTK_LIST_BOX(bring_list));
	bring = r ? g_object_get_data(G_OBJECT(r), "bring") : NULL;
	gtk_label_set_text(GTK_LABEL(bring_hint), brings->len ? _("Files are copied, and stay on the disk too.")
		: _("Connect the disk with your backup, or with a copy of your home folder. It’s listed here when it’s found."));
}

static void bring_busy(gboolean on)
{
	gtk_widget_set_visible(bring_spin, on);
	if (on)
		gtk_spinner_start(GTK_SPINNER(bring_spin));
	else
		gtk_spinner_stop(GTK_SPINNER(bring_spin));
}

/* What's being asked isn't wanted any more: the page has been left, or something else is wanted now. */
static void bring_cancel(void)
{
	if (bring_asking)
		g_subprocess_force_exit(bring_asking);
	g_clear_object(&bring_asking);
	bring_again = FALSE;
	bring_busy(FALSE);
	gtk_widget_set_sensitive(go_btn, TRUE);
}

static void bring_scan(void);
static void on_bring_scanned(GObject *src, GAsyncResult *res, gpointer u)
{
	(void)u;
	g_autofree char *out = NULL;
	g_subprocess_communicate_utf8_finish(G_SUBPROCESS(src), res, &out, NULL, NULL);
	if ((GSubprocess *)src != bring_asking)
		return;                        /* (given up: bring_cancel) */
	g_clear_object(&bring_asking);
	bring_busy(FALSE);
	bring_fill(out);
	if (bring_again)
		bring_scan();
}

static void bring_scan(void)
{
	if (bring_asking) {
		bring_again = TRUE;
		return;
	}
	bring_again = FALSE;
	bring_asking = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL, bring_engine(), "scan", NULL);
	if (!bring_asking) {
		bring_fill(NULL);
		return;
	}
	bring_busy(TRUE);
	g_subprocess_communicate_utf8_async(bring_asking, NULL, NULL, on_bring_scanned, NULL);
}

static gboolean bring_scan_soon(gpointer u)
{
	(void)u;
	bring_soon = 0;
	if (cur >= 0 && !strcmp(pages[cur].id, "bring"))
		bring_scan();
	return G_SOURCE_REMOVE;
}

static void on_bring_disks(GFileMonitor *m, GFile *f, GFile *o, GFileMonitorEvent e, gpointer u)
{
	(void)m; (void)f; (void)o; (void)e; (void)u;
	if (bring_soon)
		g_source_remove(bring_soon);
	bring_soon = g_timeout_add(1500, bring_scan_soon, NULL);      /* (a disk brings several names at once) */
}

static void on_bring_row(GtkListBox *l, GtkListBoxRow *r, gpointer u)
{
	(void)l; (void)u;
	if (bring_filling || !r)
		return;
	bring = g_object_get_data(G_OBJECT(r), "bring");
	g_free(bring_key);
	bring_key = bring ? g_strdup(bring->key) : NULL;
	show_error(bring_error, NULL);
}

static GtkWidget *build_bring(void)
{
	GtkWidget *p = page_new("drive-harddisk", NULL, _("Bring Your Files From a Backup"),
				_("Were your files on this Mac before, or on another one? They can be put in your new account now."));
	/* (our own drawing of a disk, not the icon theme's) */
	GList *k = gtk_container_get_children(GTK_CONTAINER(p)), *h = gtk_container_get_children(GTK_CONTAINER(k->data));
	gtk_widget_destroy(h->data);
	GtkWidget *pic = sui_drive(64, TRUE);
	gtk_widget_set_halign(pic, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(k->data), pic, FALSE, FALSE, 0);
	gtk_box_reorder_child(GTK_BOX(k->data), pic, 0);
	g_list_free(h);
	g_list_free(k);
	gtk_box_pack_start(GTK_BOX(p), list_box(&bring_list, 214), FALSE, FALSE, 0);
	g_signal_connect(bring_list, "row-selected", G_CALLBACK(on_bring_row), NULL);
	g_signal_connect(bring_list, "row-activated", G_CALLBACK(next_page), NULL);
	bring_hint = sui_label("", "gs-subtitle", .5, 60);
	gtk_box_pack_start(GTK_BOX(p), bring_hint, FALSE, FALSE, 2);
	bring_spin = gtk_spinner_new();
	gtk_widget_set_no_show_all(bring_spin, TRUE);
	gtk_box_pack_start(GTK_BOX(p), bring_spin, FALSE, FALSE, 0);
	bring_error = error_label();
	gtk_box_pack_start(GTK_BOX(p), bring_error, FALSE, FALSE, 0);
	return p;
}

static void bring_shown(void)
{
	if (!gtk_list_box_get_row_at_index(GTK_LIST_BOX(bring_list), 0))      /* (the page can be built again, in another language) */
		bring_fill(NULL);
	if (!bring_watch) {
		g_autoptr(GFile) f = g_file_new_for_path("/dev/disk/by-uuid");
		bring_watch = g_file_monitor_directory(f, G_FILE_MONITOR_NONE, NULL, NULL);
		if (bring_watch)
			g_signal_connect(bring_watch, "changed", G_CALLBACK(on_bring_disks), NULL);
	}
	focus_selected(bring_list);
	bring_scan();
}

static void on_bring_measured(GObject *src, GAsyncResult *res, gpointer u)
{
	g_autofree char *out = NULL, *err = NULL, *key = u;
	GSubprocess *p = G_SUBPROCESS(src);
	g_subprocess_communicate_utf8_finish(p, res, &out, &err, NULL);
	if (p != bring_asking)
		return;
	int st = g_subprocess_get_if_exited(p) ? g_subprocess_get_exit_status(p) : 1;
	bring_cancel();
	if (strcmp(pages[cur].id, "bring") || g_strcmp0(key, bring_key))
		return;                        /* (something else has been chosen since) */
	if (!st) {
		g_free(bring_fits);
		bring_fits = g_steal_pointer(&key);
		next_page();
		return;
	}
	const char *need = out ? strstr(out, "need ") : NULL, *room = out ? strstr(out, "free ") : NULL;
	g_autofree char *why = NULL;
	if (st == 8 && need && room) {
		g_autofree char *a = sui_size(g_ascii_strtoull(need + 5, NULL, 10)), *b = sui_size(g_ascii_strtoull(room + 5, NULL, 10));
		why = g_strdup_printf(_("They need %s, and this Mac’s disk has room for %s. Choose “Don’t bring anything”, and copy what "
				      "you want from the disk later, in Files."), a, b);
	} else {
		why = g_strdup(st == 5 ? _("That disk isn’t connected any more.") : _("Those files can’t be read."));
		g_printerr("g4-setup-assistant: %s\n", err ? err : "");
	}
	show_error(bring_error, why);
	bring_scan();
}

/* Continue: there's nothing to bring, or it's known to fit; else that's found out first */
static gboolean bring_leave(void)
{
	bring_cancel();
	if (!bring || !g_strcmp0(bring_fits, bring->key))
		return TRUE;
	g_autoptr(GPtrArray) a = g_ptr_array_new();
	g_ptr_array_add(a, (gpointer)bring_engine());
	g_ptr_array_add(a, (gpointer)"import");
	g_ptr_array_add(a, (gpointer)"--measure");
	for (int i = 0; bring->args[i]; i++)
		g_ptr_array_add(a, bring->args[i]);
	g_ptr_array_add(a, (gpointer)"-");
	g_ptr_array_add(a, NULL);
	bring_asking = g_subprocess_newv((const char *const *)a->pdata, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE, NULL);
	if (!bring_asking) {
		show_error(bring_error, _("Those files can’t be read."));
		return FALSE;
	}
	gtk_label_set_text(GTK_LABEL(bring_hint), _("Seeing how much there is…"));
	gtk_widget_set_sensitive(go_btn, FALSE);
	bring_busy(TRUE);
	g_subprocess_communicate_utf8_async(bring_asking, NULL, NULL, on_bring_measured, g_strdup(bring->key));
	return FALSE;
}

/* In the worker: nothing's to be brought, though an import may have been cut short (now, or before the Mac was started again) */
static void bring_none(const char *login)
{
	const char *a[] = {bring_engine(), "import", "--none", login, NULL};
	if (dry)
		say_run(a);
	g_autoptr(GSubprocess) p = g_subprocess_newv(a, G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
	if (p)
		g_subprocess_wait(p, NULL, NULL);
}

/* In the worker, once the account's made and nothing more is written in its home folder as root. FALSE: ERR says why */
static gboolean bring_now(const char *login, char **err)
{
	g_autoptr(GPtrArray) a = g_ptr_array_new();
	g_ptr_array_add(a, (gpointer)bring_engine());
	g_ptr_array_add(a, (gpointer)"import");
	for (int i = 0; bring->args[i]; i++)
		g_ptr_array_add(a, bring->args[i]);
	g_ptr_array_add(a, (gpointer)login);
	g_ptr_array_add(a, NULL);
	if (dry)
		say_run((const char *const *)a->pdata);
	bring_tried = TRUE;
	g_autoptr(GSubprocess) p = g_subprocess_newv((const char *const *)a->pdata, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
	if (!p) {
		*err = g_strdup(_("Your files couldn’t be brought: g4-backup didn’t start."));
		return FALSE;
	}
	g_autoptr(GDataInputStream) in = g_data_input_stream_new(g_subprocess_get_stdout_pipe(p));
	char *line;
	g_autofree char *aside = NULL;
	int shown = -1, lost = 0;
	gboolean unseen = FALSE;
	while ((line = g_data_input_stream_read_line(in, NULL, NULL, NULL))) {
		if (g_str_has_prefix(line, "progress ")) {
			int pc = (int)(g_ascii_strtod(line + 9, NULL) * 100);
			g_autofree char *s = g_strdup_printf(_("Bringing your files: %d%%. This can take a while."), pc);
			if (pc != shown)
				g_idle_add(say_idle, g_steal_pointer(&s));
			shown = pc;
		} else if (!strcmp(line, "checking")) {
			g_idle_add(say_idle, g_strdup(_("Checking that they’re all here…")));
		} else if (g_str_has_prefix(line, "lost ")) {
			lost = atoi(line + 5);
		} else if (!strcmp(line, "unseen")) {
			unseen = TRUE;
		} else if (g_str_has_prefix(line, "aside ")) {
			g_free(aside);
			aside = g_strdup(line + 6);
		}
		g_free(line);
	}
	g_subprocess_wait(p, NULL, NULL);
	int st = g_subprocess_get_if_exited(p) ? g_subprocess_get_exit_status(p) : 1;
	g_clear_pointer(&bring_lost, g_free);
	if (st == 7)
		bring_lost = g_strdup_printf(P_("%d thing couldn’t be brought from the backup. A file in your home folder says which.",
						"%d things couldn’t be brought from the backup. A file in your home folder lists them.", lost), lost);
	if (aside && (st == 0 || st == 7)) {
		g_autofree char *a1 = g_strdup_printf(_("What had been brought first is in the folder “%s” in your home folder."), aside), *l = bring_lost;
		bring_lost = l ? g_strdup_printf("%s\n%s", l, a1) : g_strdup(a1);
	}
	if (unseen && (st == 0 || st == 7)) {
		const char *u = _("Old Mac programs and fonts can have a hidden part (a resource fork). G4 Linux can’t see those on this disk, so keep it "
				  "until you’ve checked them.");
		g_autofree char *l = bring_lost;
		bring_lost = l ? g_strdup_printf("%s\n%s", l, u) : g_strdup(u);
	}
	if (st == 0 || st == 7)
		return TRUE;
	*err = g_strdup(st == 5 ? _("The disk was disconnected before all your files were here. Connect it again, then choose Try Again.")
			: st == 8 ? _("There isn’t enough room on this Mac for your files.")
			: st == 6 ? _("There are files in this account already, so nothing was brought into it. Yours are still on the disk.")
			: _("Not all of your files could be brought. They’re still on the disk."));
	return FALSE;
}
