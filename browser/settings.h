/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The Browser's settings, a small window (Settings… in its menu, Ctrl+comma): JavaScript's compiler (compiler.h) and the
 * space for scripts that are kept ready (kept.h). Made when it's opened, gone when it's closed.
 *
 * Both are read by a page's process when it starts, from its environment. So a choice is written to settings.ini and put
 * into the Browser's own environment at once, and new tabs have it. A tab keeps its process, whatever is opened in it, and
 * shares it with the tabs that its page opens (all but those of another site). What the window shows is what's in
 * settings.ini; opening it writes nothing. */

static const int SPACES[] = {0, 64, 128, 256, 512, 1024, 2048, 4096};   /* MB; the last is KEPT_MOST_MB */

static struct {
	GtkWidget *window, *mode[3], *mode_note[3], *state;     /* by CompilerMode */
	GtkWidget *automatic, *space, *amount, *use, *limit;
	gint64 used, free;             /* bytes, on the disk; -1: not counted yet */
	guint write_soon;
	gboolean showing;              /* the controls are being set, not used */
} prefs;

static char *scripts_dir;             /* in the Browser's cache folder */

static char *size_words(gint64 bytes)
{
	double mb = bytes / 1048576.0;
	if (mb < 1023.5)
		return g_strdup_printf("%.0f MB", mb);
	return g_strdup_printf(bytes % (1 << 30) ? "%.1f GB" : "%.0f GB", mb / 1024);
}

/* On a thread: some GB are thousands of files. (By kept.h's ways: pages can write in there.) */
static void count_scripts(GTask *t, gpointer window, gpointer dir, GCancellable *c)
{
	gint64 *n = g_new0(gint64, 2);
	int root = open(dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	DIR *all = root < 0 ? NULL : kept_open(root, ".");
	const char *name;
	while ((name = kept_next(all))) {
		DIR *d = kept_stays(root, name) ? kept_open(root, name) : NULL;
		struct stat st;
		while ((name = kept_next(d)))
			if (fstatat(dirfd(d), name, &st, AT_SYMLINK_NOFOLLOW) == 0)
				n[0] += st.st_size;
		if (d)
			closedir(d);
	}
	if (all)
		closedir(all);
	if (root >= 0)
		close(root);
	g_autoptr(GFile) f = g_file_new_for_path(dir);
	g_autoptr(GFileInfo) i = g_file_query_filesystem_info(f, G_FILE_ATTRIBUTE_FILESYSTEM_FREE, NULL, NULL);
	n[1] = i ? (gint64)g_file_info_get_attribute_uint64(i, G_FILE_ATTRIBUTE_FILESYSTEM_FREE) : -1;
	g_task_return_pointer(t, n, g_free);
}

/* ---- What the window shows ---- */

/* What the settings say: MB, or -1, automatic. */
static int space_chosen(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *path = settings_path(), *s = NULL;
	if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL))
		s = g_key_file_get_string(k, "engine", "scripts-mb", NULL);
	return s && g_ascii_isdigit(*s) ? (int)MIN(g_ascii_strtoull(s, NULL, 10), KEPT_MOST_MB) : -1;
}

static int step_of(int mb)
{
	int best = 0;
	for (int i = 1; i < (int)G_N_ELEMENTS(SPACES); i++)
		if (ABS(SPACES[i] - mb) < ABS(SPACES[best] - mb))
			best = i;
	return best;
}

static void show_words(GtkWidget *label, const char *words)
{
	gtk_label_set_text(GTK_LABEL(label), words ? words : "");
	gtk_widget_set_visible(label, words != NULL);
}

/* mb: the space that's chosen, or automatic. */
static void show_space(int mb)
{
	g_autofree char *amount = mb ? size_words((gint64)mb << 20) : g_strdup("None"), *use = NULL, *limit = NULL;
	gtk_label_set_text(GTK_LABEL(prefs.amount), amount);
	if (prefs.free >= 0) {
		g_autofree char *used = size_words(prefs.used), *left = size_words(prefs.free);
		use = g_strdup_printf("%s in use, %s free on the disk", used, left);
		gint64 quarter = (prefs.free + prefs.used) / 4;      /* (the engine's own limit) */
		if (((gint64)mb << 20) > quarter) {
			g_autofree char *most = size_words(quarter);
			limit = g_strdup_printf("More than a quarter of the free disk: at most %s is used.", most);
		}
	}
	gtk_label_set_text(GTK_LABEL(prefs.use), use ? use : "");      /* (its line is there from the start) */
	show_words(prefs.limit, limit);
}

static void on_counted(GObject *window, GAsyncResult *res, gpointer unused)
{
	g_autofree gint64 *n = g_task_propagate_pointer(G_TASK(res), NULL);
	if (!n || (GtkWidget *)window != prefs.window)
		return;
	prefs.used = n[0];
	prefs.free = n[1];
	int mb = space_chosen();
	g_autofree char *path = settings_path();
	if (!prefs.write_soon)       /* (somebody is moving the slider: what it shows is newer) */
		show_space(mb < 0 ? kept_mb(path, scripts_dir) : mb);
}

static void count_again(void)
{
	g_autoptr(GTask) t = g_task_new(prefs.window, NULL, on_counted, NULL);
	g_task_set_task_data(t, g_strdup(scripts_dir), g_free);
	g_task_run_in_thread(t, count_scripts);
}

/* Where the compiler isn't for now (the question that compiler.h asks). */
static gboolean both_processors(void)
{
	return g_get_num_processors() > 1;
}

/* Everything as the settings have it. Also called when something else changed it: a page that crashed, the menu. */
static void settings_show(void)
{
	if (!prefs.window)
		return;
	g_autofree char *path = settings_path(), *choice = NULL, *off = NULL, *state = NULL;
	g_autoptr(GKeyFile) k = g_key_file_new();
	if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) {
		choice = g_key_file_get_string(k, "engine", "compiler", NULL);
		off = g_key_file_get_string(k, "engine", "compiler-off", NULL);
	}
	gboolean two = both_processors(), jit = jit_wanted(), stays = !g_strcmp0(off, compiler_engine(NULL));
	CompilerMode m = two ? COMPILER_OFF : compiler_word(choice, COMPILER_DEFAULT);
	if (!jit)
		state = g_strdup_printf("%s: %s", JIT_WORDS, "Off");
	else if (two)
		state = g_strdup("Not yet available while this Mac uses both processors.");
	else if (m != COMPILER_OFF && (stays || compiler.rests))
		state = g_strdup_printf("%s. %s", CRASH_WORDS, compiler_told(stays));
	if (m == COMPILER_ALWAYS)     /* (written into the file by hand: compiler.h says why there's no choice for it) */
		m = COMPILER_AUTO;
	prefs.showing = TRUE;
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(prefs.mode[m]), TRUE);
	for (int i = 0; i < 3; i++) {
		if (!prefs.mode[i])
			continue;
		gboolean can = jit && (!two || i == COMPILER_OFF);
		gtk_widget_set_sensitive(prefs.mode[i], can);
		gtk_widget_set_sensitive(prefs.mode_note[i], can);
	}
	show_words(prefs.state, state);
	if (!prefs.write_soon) {     /* (or somebody is just moving the slider) */
		int chosen = space_chosen(), mb = chosen < 0 ? kept_mb(path, scripts_dir) : chosen;
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(prefs.automatic), chosen < 0);
		gtk_range_set_value(GTK_RANGE(prefs.space), step_of(mb));
		show_space(mb);
	}
	prefs.showing = FALSE;
}

/* ---- What's chosen in it ---- */

static void on_compiler(GtkToggleButton *b, gpointer mode)
{
	static const char *const WORDS[] = {"off", "auto", "always"};
	if (prefs.showing || !gtk_toggle_button_get_active(b) || both_processors())
		return;
	g_autofree char *path = settings_path();
	compiler_note(path, "compiler", WORDS[GPOINTER_TO_INT(mode)]);
	apply_jit(jit_wanted());
	settings_show();
}

/* mb: -1 for automatic. */
static void choose_space(int mb)
{
	g_autofree char *path = settings_path(), *s = mb < 0 ? NULL : g_strdup_printf("%d", mb);
	if (mb == space_chosen())
		return;
	compiler_note(path, "scripts-mb", s);
	kept_apply(path, scripts_dir);
	settings_show();
	count_again();
}

static gboolean write_space(gpointer unused)
{
	prefs.write_soon = 0;
	choose_space(SPACES[(int)(gtk_range_get_value(GTK_RANGE(prefs.space)) + .5)]);
	return G_SOURCE_REMOVE;
}

static void on_space(GtkRange *r, gpointer unused)
{
	if (prefs.showing)
		return;
	prefs.showing = TRUE;
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(prefs.automatic), FALSE);
	prefs.showing = FALSE;
	show_space(SPACES[(int)(gtk_range_get_value(r) + .5)]);
	/* Once it stays somewhere: on its way it passes other steps, None perhaps, which empties the store. */
	if (prefs.write_soon)
		g_source_remove(prefs.write_soon);
	prefs.write_soon = g_timeout_add(600, write_space, NULL);
}

static void on_automatic(GtkToggleButton *b, gpointer unused)
{
	if (prefs.showing)
		return;
	if (prefs.write_soon)
		g_source_remove(prefs.write_soon);
	prefs.write_soon = 0;
	if (gtk_toggle_button_get_active(b))
		choose_space(-1);
	else
		write_space(NULL);       /* the step nearest to it, where the slider is */
}

/* ---- The window ---- */

static gboolean on_settings_key(GtkWidget *w, GdkEventKey *ev, gpointer unused)
{
	guint mods = ev->state & gtk_accelerator_get_default_mod_mask();
	if ((ev->keyval == GDK_KEY_Escape && !mods) || (gdk_keyval_to_lower(ev->keyval) == GDK_KEY_w &&
	    (mods == GDK_CONTROL_MASK || mods == GDK_SUPER_MASK || mods == GDK_MOD4_MASK))) {
		gtk_widget_destroy(w);
		return TRUE;
	}
	return FALSE;
}

static void on_settings_gone(GtkWidget *w, gpointer unused)
{
	prefs.window = NULL;
}

static gboolean on_settings_close(GtkWidget *w, gpointer unused)
{
	if (prefs.write_soon) {
		g_source_remove(prefs.write_soon);
		write_space(NULL);
	}
	return FALSE;
}

static GtkWidget *words(const char *text, const char *class)
{
	GtkWidget *l = gtk_label_new(text);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
	gtk_label_set_max_width_chars(GTK_LABEL(l), 50);
	if (class)
		gtk_style_context_add_class(gtk_widget_get_style_context(l), class);
	return l;
}

static void open_settings(Browser *b)
{
	if (prefs.window) {
		gtk_window_present(GTK_WINDOW(prefs.window));
		return;
	}
	memset(&prefs, 0, sizeof prefs);
	prefs.used = prefs.free = -1;
	GtkWidget *w = prefs.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(w), "Settings");
	gtk_window_set_resizable(GTK_WINDOW(w), FALSE);
	gtk_window_set_transient_for(GTK_WINDOW(w), GTK_WINDOW(b->window));
	gtk_window_set_destroy_with_parent(GTK_WINDOW(w), TRUE);
	gtk_window_set_position(GTK_WINDOW(w), GTK_WIN_POS_CENTER_ON_PARENT);
	gtk_window_set_type_hint(GTK_WINDOW(w), GDK_WINDOW_TYPE_HINT_DIALOG);
	g_signal_connect(w, "key-press-event", G_CALLBACK(on_settings_key), NULL);
	g_signal_connect(w, "unmap", G_CALLBACK(on_settings_close), NULL);
	g_signal_connect(w, "destroy", G_CALLBACK(on_settings_gone), NULL);

	GtkWidget *g = gtk_grid_new();
	gtk_style_context_add_class(gtk_widget_get_style_context(w), "g4-settings");
	gtk_grid_set_column_spacing(GTK_GRID(g), 10);
	gtk_container_set_border_width(GTK_CONTAINER(g), 20);
	gtk_container_add(GTK_CONTAINER(w), g);

	struct { CompilerMode mode; const char *name, *note; } modes[] = {
		{COMPILER_AUTO, "Automatic", "What a page uses a lot is turned into fast code. Some pages get faster, others a little slower."},
		{COMPILER_OFF, "Off", "Nothing is turned into fast code."},
	};
	GtkWidget *l = gtk_label_new("JavaScript compiler:");
	gtk_label_set_xalign(GTK_LABEL(l), 1);
	gtk_grid_attach(GTK_GRID(g), l, 0, 0, 1, 1);
	int row = 0;
	for (size_t i = 0; i < G_N_ELEMENTS(modes); i++) {
		int m = modes[i].mode;
		prefs.mode[m] = gtk_radio_button_new_with_label_from_widget(i ? GTK_RADIO_BUTTON(prefs.mode[modes[0].mode]) : NULL, modes[i].name);
		prefs.mode_note[m] = words(modes[i].note, "note");
		gtk_widget_set_margin_start(prefs.mode_note[m], 24);
		gtk_widget_set_margin_top(prefs.mode_note[m], 2);
		gtk_widget_set_margin_bottom(prefs.mode_note[m], 6);
		gtk_widget_set_halign(prefs.mode[m], GTK_ALIGN_START);
		gtk_grid_attach(GTK_GRID(g), prefs.mode[m], 1, row++, 2, 1);
		gtk_grid_attach(GTK_GRID(g), prefs.mode_note[m], 1, row++, 2, 1);
	}
	prefs.state = words(NULL, "note");
	gtk_widget_set_margin_start(prefs.state, 24);
	gtk_grid_attach(GTK_GRID(g), prefs.state, 1, row++, 2, 1);
	/* (Row left free for one line about the page in front: what's being turned into fast code.) */
	row++;
	GtkWidget *line = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_widget_set_margin_top(line, 10);
	gtk_widget_set_margin_bottom(line, 14);
	gtk_grid_attach(GTK_GRID(g), line, 0, row++, 3, 1);

	l = gtk_label_new("Space for scripts kept ready:");
	gtk_label_set_xalign(GTK_LABEL(l), 1);
	gtk_grid_attach(GTK_GRID(g), l, 0, row, 1, 1);
	prefs.automatic = gtk_check_button_new_with_label("Automatic");
	gtk_widget_set_halign(prefs.automatic, GTK_ALIGN_START);
	gtk_grid_attach(GTK_GRID(g), prefs.automatic, 1, row++, 2, 1);
	prefs.space = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, G_N_ELEMENTS(SPACES) - 1, 1);
	gtk_scale_set_draw_value(GTK_SCALE(prefs.space), FALSE);
	gtk_range_set_round_digits(GTK_RANGE(prefs.space), 0);
	gtk_range_set_increments(GTK_RANGE(prefs.space), 1, 2);
	for (size_t i = 0; i < G_N_ELEMENTS(SPACES); i++)
		gtk_scale_add_mark(GTK_SCALE(prefs.space), i, GTK_POS_BOTTOM, NULL);
	gtk_widget_set_size_request(prefs.space, 280, -1);
	gtk_widget_set_margin_start(prefs.space, 4);
	gtk_grid_attach(GTK_GRID(g), prefs.space, 1, row, 1, 1);
	prefs.amount = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(prefs.amount), 0);
	gtk_label_set_width_chars(GTK_LABEL(prefs.amount), 7);
	gtk_grid_attach(GTK_GRID(g), prefs.amount, 2, row++, 1, 1);
	prefs.use = words(NULL, "note");
	gtk_widget_set_margin_start(prefs.use, 6);
	gtk_widget_set_margin_top(prefs.use, 9);          /* (below the marks) */
	gtk_grid_attach(GTK_GRID(g), prefs.use, 1, row++, 2, 1);
	prefs.limit = words(NULL, "note");
	gtk_widget_set_margin_start(prefs.limit, 6);
	gtk_widget_set_margin_top(prefs.limit, 4);
	gtk_grid_attach(GTK_GRID(g), prefs.limit, 1, row++, 2, 1);
	line = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
	gtk_widget_set_margin_top(line, 14);
	gtk_widget_set_margin_bottom(line, 10);
	gtk_grid_attach(GTK_GRID(g), line, 0, row++, 3, 1);
	l = words("New tabs use what's chosen here. Open tabs keep what they had, and so may tabs opened by their pages.", "note");
	gtk_label_set_max_width_chars(GTK_LABEL(l), 80);
	gtk_grid_attach(GTK_GRID(g), l, 0, row++, 3, 1);

	for (int i = 0; i < 3; i++)
		if (prefs.mode[i])
			g_signal_connect(prefs.mode[i], "clicked", G_CALLBACK(on_compiler), GINT_TO_POINTER(i));
	g_signal_connect(prefs.automatic, "toggled", G_CALLBACK(on_automatic), NULL);
	g_signal_connect(prefs.space, "value-changed", G_CALLBACK(on_space), NULL);
	gtk_widget_show_all(g);
	settings_show();
	count_again();
	gtk_widget_show(w);
}
