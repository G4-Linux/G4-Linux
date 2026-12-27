/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * keep.h: programs kept in the Dock, and taken out of it (G4 Linux 27).
 *
 * A program that runs and isn't kept has its icon after the rule, until it quits. In its
 * menu "Keep in Dock" takes it to the kept ones, just across the rule, and "Remove from
 * Dock" takes a kept one back: gone, or gone once it quits. A launcher dragged from the
 * Applications folder, or a program from Launchpad, is kept where it's dropped (stacks.h
 * has the dropping). Files, Launchpad and the Trash always stay.
 *
 * dock_save (stacks.h) writes them to dock.conf: Icon=, Exec= (as Launchpad starts it),
 * Match= (what its windows are called) and Launcher=, the launcher all that came from. With
 * the launcher gone, the program was removed from this Mac: its icon isn't there at the
 * next login, or goes when it's clicked. Those without Launcher= are never looked for.
 *
 * Included by g4-shell.c before stacks.h.
 */

static void dock_save(void);
static gboolean own_window(Window w);

/* A launcher's command, as Launchpad starts it; or NULL. One that asks for a terminal (Launchpad has none of
 * those) gets one, whose role is the program's name: its window is told from Terminal's by it. */
static char *launcher_command(GKeyFile *k)
{
	const char *g = "Desktop Entry";
	g_autofree char *exec = g_key_file_get_string(k, g, "Exec", NULL), *cmd = exec ? strip_field_codes(exec) : NULL;
	g_autofree char *prog = program_of(cmd);
	if (!prog || !g_key_file_get_boolean(k, g, "Terminal", NULL))
		return prog ? g_steal_pointer(&cmd) : NULL;
	g_autofree char *name = g_key_file_get_string(k, g, "Name", NULL);
	g_autofree char *title = g_shell_quote(name ? name : prog), *role = g_shell_quote(prog);
	return g_strdup_printf("g4-terminal --title=%s --role=%s -x %s", title, role, cmd);
}

/* Its windows are called this too. */
static void match_add(Item *it, const char *s)
{
	if (!s || !*s || item_matches(it, s))
		return;
	guint n = it->match ? g_strv_length(it->match) : 0;
	it->match = g_renew(char *, it->match, n + 2);
	it->match[n] = g_strdup(s);
	it->match[n + 1] = NULL;
}

/* What its windows will be called, while none is open: what the launcher says of them, and the program's name. (Not
 * Terminal's for one that runs in it, only the role, if it has one; nor g4-shell's, which has windows of many kinds.) */
static void match_guess(Item *it, GKeyFile *k)
{
	g_autofree char *class = g_key_file_get_string(k, "Desktop Entry", "StartupWMClass", NULL), *prog = program_of(it->cmd);
	g_auto(GStrv) argv = NULL;
	match_add(it, class);
	if (g_str_has_prefix(it->cmd, "g4-terminal ") && g_shell_parse_argv(it->cmd, NULL, &argv, NULL)) {
		for (char **a = argv; *a; a++)
			if (g_str_has_prefix(*a, "--role="))
				match_add(it, *a + strlen("--role="));
	} else if (g_strcmp0(prog, "g4-shell"))
		match_add(it, prog);
}

/* A name for one to be kept in the Dock, as a section of dock.conf: like no other's, and without brackets.
 * (SELF: the item it's for, if it's in the Dock already.) */
static char *dock_name(const char *base, const Item *self)
{
	g_autofree char *plain = g_strdup(base && *base ? base : "Program");
	for (char *p = plain; *p; p++)
		*p = *p == '[' ? '(' : *p == ']' ? ')' : g_ascii_iscntrl(*p) ? ' ' : *p;
	char *name = g_strdup(plain);
	for (guint i = 0, n = 2; i < items->len; i++) {
		Item *o = items->pdata[i];
		if (o == self || (self && !o->pinned) || strcmp(o->name, name))
			continue;
		g_free(name);
		name = g_strdup_printf("%s %u", plain, n++);
		i = (guint)-1;                   /* (from the start again, with this one) */
	}
	return name;
}

/* Kept from now on. FALSE: its launcher can't be read. */
static gboolean item_keep(Item *it)
{
	if (!it->cmd) {
		g_autoptr(GKeyFile) k = g_key_file_new();
		if (!it->launcher || !g_key_file_load_from_file(k, it->launcher, G_KEY_FILE_NONE, NULL) || !(it->cmd = launcher_command(k)))
			return FALSE;
		if (it->wins->len)                /* (their class it has already) */
			match_add(it, facts_for(g_array_index(it->wins, Window, 0))->name);
		else
			match_guess(it, k);
	}
	char *name = dock_name(it->name, it);
	g_free(it->name);
	it->name = name;
	it->pinned = TRUE;
	return TRUE;
}

/* Where the kept programs end: the rule, then those only running, or the right-hand end. */
static guint kept_end(void)
{
	guint i = 0, end = right_start();
	while (i < end && ((Item *)items->pdata[i])->pinned)
		i++;
	return i;
}

/* Put at AT among the items as they are now, or (-1) at the rule: the last of the kept, or the first after them. */
static void item_place(Item *it, int at)
{
	guint was;
	if (g_ptr_array_find(items, it, &was)) {
		g_ptr_array_steal_index(items, was);
		at -= at > (int)was;
	}
	g_ptr_array_insert(items, at < 0 ? (int)kept_end() : at, it);
}

static void item_unkeep(Item *it)
{
	it->pinned = FALSE;
	item_place(it, -1);
	update_windows();                /* (gone, unless it's running) */
	dock_save();
}

/* Files, Launchpad and the Trash stay (a folder has a "Remove from Dock" of its own: stack_menu). */
static gboolean item_may_go(Item *it)
{
	return it->pinned && !it->stack && !it->trash && !item_matches(it, "g4-files") && !(it->cmd && strstr(it->cmd, "--open launchpad"));
}

static void on_item_keep(GtkMenuItem *m, gpointer u)
{
	(void)u;
	Item *it = chosen_item(m);
	if (!it || !item_keep(it))
		return;
	item_place(it, -1);
	update_windows();
	dock_save();
}
static void on_item_remove(GtkMenuItem *m, gpointer u)
{
	(void)u;
	Item *it = chosen_item(m);
	if (it)
		item_unkeep(it);
}

/* Has what a kept icon stands for been removed from this Mac? Its launcher isn't there, nor another with its command (an
 * update can call one something else). */
static const char *gone_cmd;             /* the command looked for; NULL once it's found */

static void gone_note(const char *path, GKeyFile *k)
{
	(void)path;
	g_autofree char *cmd = gone_cmd ? launcher_command(k) : NULL;
	if (cmd && !strcmp(cmd, gone_cmd))
		gone_cmd = NULL;
}

static gboolean launcher_gone(const char *launcher, const char *cmd)
{
	if (!launcher || !cmd || g_file_test(launcher, G_FILE_TEST_EXISTS))
		return FALSE;
	gone_cmd = cmd;
	each_launcher(gone_note);
	return gone_cmd != NULL;
}

/* A window no icon has: one kept from its launcher, if that's the window's too. (What starts the program can be called
 * something else, and the launcher not say so: Remmina, Battle for Wesnoth.) */
static Item *item_by_launcher(Window w)
{
	WinFacts *f = facts_for(w);
	Known *k = f->class && !own_window(w) ? known_for(f->name, f->class) : NULL;
	Item *it = k && k->path ? item_named(k->name) : NULL;
	if (!it || !it->pinned || !it->launcher)
		return NULL;
	if (strcmp(it->launcher, k->path)) {
		g_autoptr(GKeyFile) d = g_key_file_new();
		g_autofree char *cmd = g_key_file_load_from_file(d, k->path, G_KEY_FILE_NONE, NULL) ? launcher_command(d) : NULL;
		if (g_strcmp0(cmd, it->cmd))
			return NULL;
	}
	match_add(it, f->class);
	return it;
}

/* A launcher of the Applications folder's? (Only those are kept: one from anywhere else could run anything.) */
static gboolean in_applications(const char *path)
{
	g_autofree char *full = path ? g_canonicalize_filename(path, "/") : NULL, *dir = g_strconcat(applications_dir(), "/", NULL);
	return full && g_str_has_suffix(full, ".desktop") && g_str_has_prefix(full, dir);
}

/* That launcher dropped at AT among the items: kept there. If its icon is in the Dock already, that one goes there. The
 * place after it, for the next of several; -1: it isn't a program's. */
static int app_drop(const char *path, int at)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *cmd = g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL) ? launcher_command(k) : NULL;
	g_autofree char *name = g_key_file_get_locale_string(k, "Desktop Entry", "Name", NULL, NULL);
	if (!cmd || !name)
		return -1;
	Item *it = NULL;
	for (guint i = 0; i < items->len && !it; i++) {
		Item *o = items->pdata[i];
		if (!g_strcmp0(o->cmd, cmd) || !g_strcmp0(o->launcher, path) || (!o->pinned && o->launcher && !strcmp(o->name, name)))
			it = o;
	}
	if (!it) {
		g_autofree char *icon = g_key_file_get_string(k, "Desktop Entry", "Icon", NULL);
		cairo_surface_t *pic = icon ? icon_named(icon) : NULL;
		it = item_new(name, NULL, NULL, pic ? pic : icon_named("program"), FALSE);
		it->icon_name = g_steal_pointer(&icon);
		it->launcher = g_strdup(path);
	}
	if (!it->pinned && !item_keep(it))
		return -1;
	item_place(it, at);
	guint now = 0;
	g_ptr_array_find(items, it, &now);
	update_windows();
	dock_save();
	return (int)now + 1;
}
