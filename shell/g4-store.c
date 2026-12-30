/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * g4-store: the App Store. Finds, installs and removes software from G4
 * Linux's repository, with the `g4` command underneath (as root through pkexec, which
 * asks for the owner's password): nothing here installs anything itself.
 *
 *   Search, Discover (a featured app's big card, two more beside each other, then rows of
 *   apps), Create, Work, Play, Develop, Categories, Updates: down the side.
 *   Each app: its icon, name and one line, and GET, OPEN or UPDATE; while it installs,
 *   a ring that fills. A click on an app: its page, with its screenshots, size,
 *   version, who built it and its licence.
 *
 * Its shelves come from store.conf: G4 Linux's website serves the latest, kept in
 * ~/.cache/g4linux; a copy comes with the system for when the Mac is offline. Each app's
 * group (Create, Work, Play, Develop) is its store.conf "group=", else follows from its
 * package (games and players: Play; pictures and recordings: Create; programming:
 * Develop; the rest: Work); its screenshots are "screenshots=" (names in
 * /usr/share/g4linux/store/screens, or https addresses, fetched once), else
 * NAME-1.jpg, NAME-2.jpg... there (NAME: its package's). Sizes, versions and licences
 * come from the repository's own list of packages, which `g4` keeps (read in the
 * background: the window shows first). Updates arrive with Software Update, all at once:
 * UPDATE opens it (System Settings › Software Update).
 *
 *   g4-store [--search WORDS] [--page PAGE]
 *
 * (For tests: G4_STORE_DATA instead of /usr/share/g4linux, G4_STORE_PKGDB instead of
 * /var/db/pkg, G4_STORE_INDEX for the package list, G4_STORE_REPOS instead of
 * /var/db/repos, G4_STORE_OFFLINE: the website not asked, G4_STORE_ROOM: the disk's free bytes.)
 */
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>
#include "g4menu.h"
#include "store-open.h"

#define DATA "/usr/share/g4linux"
/* G4 Linux 27's own list. (2026.12's App Store reads store.conf there: its packages are older,
 * and most of what's new in 27 can't be installed on it.) */
#define STORE_URL "https://g4linux.com/store-27.conf"

typedef struct {
	char *name, *package, *blurb, *icon, *own, *kind, *open, *category, *banner, *group, *keywords;
	char **screens;
	gboolean featured, curated;
	gboolean program;        /* (off the shelves: it brings something to start, says the index) */
	char **looked;           /* its words in small letters, from the first search on (look()) */
} App;

/* What the repository's list says of a package. */
typedef struct {
	char *version, *license, *needs;     /* (needs: its RDEPEND and PDEPEND) */
	char *about, *programs;              /* its description, and what it brings to start (forge/release-index.py): NULL if it's no program */
	gint64 size;
} Info;

static GtkWidget *win, *sidebar, *content, *search, *scroller;
static GtkWidget *updates_badge;
static GPtrArray *apps;          /* the shelves (store.conf) */
static GPtrArray *apps_shown;    /* the shelves the page was made from, if they've been replaced since */
static GPtrArray *everything;    /* the whole repository (its index; g4 catalogue, if that says too little), for searching */
static GPtrArray *everything_shown;    /* ... as the page has it, if a newer list has come since */
static gboolean everything_asked;
static char **categories;
static char *page;               /* discover, create, work, play, develop, own, categories, updates,
				  * search, cat:NAME, app:PACKAGE#NAME (two apps may share a package) */
static char *before_app;         /* the page an app's page goes back to */
static GHashTable *index_info;   /* category/name -> Info, once read */
static GHashTable *have;         /* category/name -> its version: what is installed */
static GHashTable *places;       /* page -> how far down it was, for Back */
static gboolean everything_done; /* (its list came, or never will) */
static gboolean index_read, index_says;    /* the index has been looked at; and it says which packages are programs */
static GHashTable *withheld;     /* packages the shelves leave out on purpose: search doesn't offer them either */
static char *first_found;        /* the search's first result: Return opens it */
static GPtrArray *rings;         /* the progress rings showing (weak: gone with their pages) */
static guint ring_tick;
static double ring_spin;
static gint64 started;           /* (when it started: G4_STORE_TIMING says how soon it showed) */
static double put_at;            /* how far down to put the page, once it's that long */
static guint page_gen;           /* counts the pages shown: a page's late work checks it's still up */
static gulong rest_hook;         /* the rest of a page (Discover's rows, a search's other packages), waiting for the first of it to be drawn */
static gboolean rest_due;        /* ... and not there yet */
static GPtrArray *rest_shelf, *rest_found;    /* a search's: those of the shelves', and the other packages */
static GtkWidget *rest_grid;     /* where the next of them goes */

/* The one install or removal at a time. The job and the queue keep their own copies
 * of the apps: the shelves are reloaded when the website's arrive. */
static struct {
	App *app;
	gboolean removing;
	GSubprocess *proc;
	GDataInputStream *out;
	char *line;
	double fraction;         /* how far, 0 to 1; below 0 while not yet known */
	gboolean stopping;       /* asked to stop: it does before its next package goes in */
	gboolean exited, ok;     /* it has ended (well); its last lines may still be coming */
	int code;
	guint wait;
	GString *said;           /* the last of what it said, for when it goes wrong */
} job;
static GQueue waiting = G_QUEUE_INIT;

/* What is installing, along the bottom of the window, whichever page shows. */
static struct {
	GtkWidget *revealer, *icon_box, *name, *status, *bar, *next, *stop;
	guint pulse;
} act;
static GtkWidget *page_status;   /* an app's page says it too */

static void show_page(void);
static void put_back(void);
static void refresh_actions(GtkWidget *w, gpointer u);
static void show_activity(void);
static void go(const char *where);
static App *find_app(const char *where);

/* ---- Where things are ---- */

static const char *data_dir(void)
{
	const char *d = g_getenv("G4_STORE_DATA");
	return d && *d ? d : DATA;
}

static const char *pkgdb(void)
{
	const char *d = g_getenv("G4_STORE_PKGDB");
	return d && *d ? d : "/var/db/pkg";
}

/* This system's release, as os-release's VERSION_ID gives it: 2026 for 2026.12.x, 2027 for
 * G4 Linux 27 (0 if unknown). An app with before=N shows only where this is below N. */
static int release_year(void)
{
	static int year = -1;
	if (year < 0) {
		g_autofree char *text = NULL;
		year = 0;
		if (g_file_get_contents("/etc/os-release", &text, NULL, NULL)) {
			const char *v = strstr(text, "\nVERSION_ID=");
			if (v) {
				v += strlen("\nVERSION_ID=");
				if (*v == '"')
					v++;
				year = atoi(v);
			}
		}
	}
	return year;
}

static char *cache_path(const char *name)
{
	return g_build_filename(g_get_user_cache_dir(), "g4linux", name, NULL);
}

/* ---- The shelves ---- */

static void app_free(App *a)
{
	g_free(a->name); g_free(a->package); g_free(a->blurb); g_free(a->icon); g_free(a->own); g_free(a->kind);
	g_free(a->open); g_free(a->category); g_free(a->banner); g_free(a->group); g_free(a->keywords);
	g_strfreev(a->screens);
	g_strfreev(a->looked);
	g_free(a);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(App, app_free)

static App *app_dup(const App *a)
{
	App *c = g_new0(App, 1);
	c->name = g_strdup(a->name); c->package = g_strdup(a->package); c->blurb = g_strdup(a->blurb);
	c->icon = g_strdup(a->icon); c->own = g_strdup(a->own); c->kind = g_strdup(a->kind); c->open = g_strdup(a->open); c->category = g_strdup(a->category);
	c->banner = g_strdup(a->banner); c->group = g_strdup(a->group); c->keywords = g_strdup(a->keywords);
	c->screens = g_strdupv(a->screens);
	c->featured = a->featured; c->curated = a->curated; c->program = a->program;
	return c;
}

/* An app's group in the sidebar: store.conf's group=, else from its package. */
static const char *group_of(App *a)
{
	if (a->group && *a->group)
		return a->group;
	const char *p = a->package ? a->package : "";
	static const struct { const char *prefix, *group; } rules[] = {
		{"games-", "play"}, {"media-video/", "play"}, {"media-sound/", "play"}, {"g4linux/music", "play"},
		{"g4linux/radio", "play"}, {"g4linux/podcasts", "play"}, {"net-misc/yt-dlp", "play"},
		{"media-gfx/", "create"}, {"g4linux/pictures", "create"}, {"g4linux/voicememos", "create"},
		{"g4linux/text", "create"}, {"g4linux/camera", "create"}, {"g4linux/scan", "create"},
		{"dev-", "develop"}, {"g4linux/terminal", "develop"},
	};
	for (guint i = 0; i < G_N_ELEMENTS(rules); i++)
		if (g_str_has_prefix(p, rules[i].prefix))
			return rules[i].group;
	return "work";
}

static GKeyFile *own_list;    /* the list that came with the system */

/* What a list leaves out on purpose: the search beyond the shelves doesn't offer it either. (The website's copy has only their
 * packages' names, under [Store]: site/build.py.) */
static void hold_back(GKeyFile *k)
{
	g_auto(GStrv) names = g_key_file_get_string_list(k, "Store", "withheld", NULL, NULL), groups = g_key_file_get_groups(k, NULL);
	gboolean shown = g_getenv("G4_STORE_UNTESTED") != NULL;
	for (char **n = names; n && *n && !shown; n++)
		g_hash_table_add(withheld, g_strdup(*n));
	for (char **g = groups; g && *g; g++) {
		char *package = g_key_file_get_string(k, *g, "package", NULL);
		int before = g_key_file_get_integer(k, *g, "before", NULL);
		if (package && ((before > 0 && release_year() >= before) || (!shown && g_key_file_get_boolean(k, *g, "untested", NULL))))
			g_hash_table_add(withheld, package);
		else
			g_free(package);
	}
}

static void load_store(void)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *cached = cache_path("store.conf");
	g_autofree char *shipped = g_build_filename(data_dir(), "shell", "store.conf", NULL);
	if ((g_getenv("G4_STORE_OFFLINE") || !g_key_file_load_from_file(k, cached, G_KEY_FILE_NONE, NULL)) &&
	    !g_key_file_load_from_file(k, shipped, G_KEY_FILE_NONE, NULL))
		g_warning("no store.conf");
	/* What Open runs is trusted as the system's own list has it (store-open.h). */
	if (!own_list) {
		own_list = g_key_file_new();
		g_key_file_load_from_file(own_list, shipped, G_KEY_FILE_NONE, NULL);
	}
	/* The page's buttons and tiles point at the apps it was made from: those are kept
	 * until it goes (the website's store.conf can come while an app's page is up). */
	if (apps && !apps_shown)
		apps_shown = apps;
	else if (apps)
		g_ptr_array_unref(apps);
	apps = g_ptr_array_new_with_free_func((GDestroyNotify)app_free);
	g_strfreev(categories);
	categories = g_key_file_get_string_list(k, "Store", "categories", NULL, NULL);
	g_auto(GStrv) groups = g_key_file_get_groups(k, NULL);
	for (char **g = groups; g && *g; g++) {
		if (!strcmp(*g, "Store"))
			continue;
		App *a = g_new0(App, 1);
		a->name = g_strdup(*g);
		a->package = g_key_file_get_string(k, *g, "package", NULL);
		a->blurb = g_key_file_get_string(k, *g, "blurb", NULL);
		a->icon = g_key_file_get_string(k, *g, "icon", NULL);
		a->own = g_key_file_get_string(k, *g, "own", NULL);
		a->kind = g_key_file_get_string(k, *g, "kind", NULL);
		a->open = g_key_file_get_string(k, *g, "open", NULL);
		a->category = g_key_file_get_string(k, *g, "category", NULL);
		a->banner = g_key_file_get_string(k, *g, "banner", NULL);
		a->group = g_key_file_get_string(k, *g, "group", NULL);
		a->keywords = g_key_file_get_string(k, *g, "keywords", NULL);
		a->screens = g_key_file_get_string_list(k, *g, "screenshots", NULL, NULL);
		a->featured = g_key_file_get_boolean(k, *g, "featured", NULL);
		a->curated = TRUE;
		int before = g_key_file_get_integer(k, *g, "before", NULL);
		if (before > 0 && release_year() >= before) {   /* for earlier releases only */
			app_free(a);
			continue;
		}
		/* Not yet tried on a real G4 (and perhaps not built yet): the website's copy leaves
		 * these out, and so does the copy that comes with the system. G4_STORE_UNTESTED=1
		 * shows them, for testing. */
		if (g_key_file_get_boolean(k, *g, "untested", NULL) && !g_getenv("G4_STORE_UNTESTED")) {
			app_free(a);
			continue;
		}
		if (a->package)
			g_ptr_array_add(apps, a);
		else
			app_free(a);
	}
	g_clear_pointer(&withheld, g_hash_table_unref);
	withheld = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	hold_back(k);
	hold_back(own_list);
	for (guint i = 0; i < apps->len; i++)
		g_hash_table_remove(withheld, ((App *)apps->pdata[i])->package);
}

static void screens_tidy(GPtrArray *all);

/* The newest shelves from the website, for next time and now. */
static void on_store_fetched(GObject *o, GAsyncResult *r, gpointer file)
{
	g_autofree char *part = file;
	if (g_subprocess_wait_check_finish(G_SUBPROCESS(o), r, NULL)) {
		g_autoptr(GKeyFile) k = g_key_file_new();
		g_autofree char *dest = cache_path("store.conf");
		/* (an empty file is a key file too, and would be an empty shop) */
		if (g_key_file_load_from_file(k, part, G_KEY_FILE_NONE, NULL) && g_key_file_has_key(k, "Store", "categories", NULL) &&
		    g_rename(part, dest) == 0) {
			load_store();
			screens_tidy(apps);
			if (strcmp(page, "search") && !g_str_has_prefix(page, "app:"))
				show_page();
			return;
		}
	}
	g_unlink(part);
}

static void fetch_store(void)
{
	g_autofree char *dest = cache_path("store.conf"), *dir = g_path_get_dirname(dest);
	g_mkdir_with_parents(dir, 0755);
	char *part = g_strconcat(dest, ".part", NULL);
	const char *argv[] = {"curl", "-fsSL", "--max-time", "20", "-o", part, STORE_URL, NULL};
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
	if (p)
		g_subprocess_wait_check_async(p, NULL, on_store_fetched, part);
	else
		g_free(part);
}

/* ---- The repository's own list (sizes, versions, licences) ---- */

static void info_free(Info *i)
{
	g_free(i->version);
	g_free(i->license);
	g_free(i->needs);
	g_free(i->about);
	g_free(i->programs);
	g_free(i);
}

/* The list `g4` keeps: Portage's Packages index of G4 Linux's packages, checked against
 * the release's signature. Portage's settings name the system's copy (sync-uri =
 * file:///...); before Software Update has run there is only one's own. */
static char *index_path(void)
{
	const char *t = g_getenv("G4_STORE_INDEX");
	if (t && *t)
		return g_strdup(t);
	g_autofree char *mine = cache_path("Packages");
	g_autofree char *conf = NULL;
	if (g_file_get_contents("/etc/portage/binrepos.conf/g4linux.conf", &conf, NULL, NULL)) {
		char *at = strstr(conf, "\nsync-uri = file://");
		if (at) {
			at += strlen("\nsync-uri = file://");
			at[strcspn(at, "\r\n")] = 0;
			char *path = g_build_filename(at, "Packages", NULL);
			if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
				return path;
			g_free(path);
		}
	}
	return g_file_test(mine, G_FILE_TEST_IS_REGULAR) ? g_steal_pointer(&mine) : NULL;
}

/* "media-video/vlc-3.0.24-r1": where its version starts (0: it has none). */
static gsize version_at(const char *cpv)
{
	gsize at = 0;
	for (const char *d = cpv; (d = strchr(d, '-')); d++)
		if (d > cpv && g_ascii_isdigit(d[1]))
			at = d + 1 - cpv;
	return at;
}

/* Versions, newest last: dotted numbers as numbers, then the revision. */
static int vercmp(const char *a, const char *b)
{
	g_autofree char *ka = g_utf8_collate_key_for_filename(a, -1), *kb = g_utf8_collate_key_for_filename(b, -1);
	return strcmp(ka, kb);
}

static void read_index(GTask *t, gpointer src, gpointer data, GCancellable *c)
{
	(void)src; (void)data; (void)c;
	GHashTable *h = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, (GDestroyNotify)info_free);
	g_autofree char *path = index_path(), *raw = NULL;
	if (path && g_file_get_contents(path, &raw, NULL, NULL)) {
		g_autofree char *text = g_strconcat(raw, "\n\n", NULL);    /* (the last block ends too) */
		char *cpv = NULL, *license = NULL, *needs = NULL, *about = NULL, *programs = NULL;
		gint64 size = -1;
		for (char *line = text, *next; line; line = next) {
			next = strchr(line, '\n');
			if (next)
				*next++ = 0;
			if (!*line) {
				/* A package's block ends: kept if it's the newest of its name. */
				if (cpv) {
					gsize at = version_at(cpv);
					if (at) {
						g_autofree char *cp = g_strndup(cpv, at - 1);
						Info *had = g_hash_table_lookup(h, cp);
						if (!had || vercmp(cpv + at, had->version) > 0) {
							Info *i = g_new0(Info, 1);
							i->version = g_strdup(cpv + at);
							i->license = g_steal_pointer(&license);
							i->needs = g_steal_pointer(&needs);
							i->about = g_steal_pointer(&about);
							i->programs = g_steal_pointer(&programs);
							i->size = size;
							g_hash_table_replace(h, g_steal_pointer(&cp), i);
						}
					}
				}
				g_clear_pointer(&cpv, g_free);
				g_clear_pointer(&license, g_free);
				g_clear_pointer(&needs, g_free);
				g_clear_pointer(&about, g_free);
				g_clear_pointer(&programs, g_free);
				size = -1;
				continue;
			}
			if (g_str_has_prefix(line, "CPV: "))
				cpv = g_strdup(line + 5);
			else if (g_str_has_prefix(line, "LICENSE: "))
				license = g_strdup(line + 9);
			else if (g_str_has_prefix(line, "RDEPEND: ") || g_str_has_prefix(line, "PDEPEND: ")) {
				char *more = g_strjoin(" ", needs ? needs : "", line + 9, NULL);
				g_free(needs);
				needs = more;
			} else if (g_str_has_prefix(line, "SIZE: "))
				size = g_ascii_strtoll(line + 6, NULL, 10);
			else if (g_str_has_prefix(line, "DESC: ") && !about)
				about = g_utf8_make_valid(line + 6, -1);
			else if (g_str_has_prefix(line, "PROGRAMS: ") && !programs)
				programs = g_utf8_make_valid(line + 10, -1);
		}
		g_free(cpv);
		g_free(license);
		g_free(needs);
		g_free(about);
		g_free(programs);
	}
	g_task_return_pointer(t, h, (GDestroyNotify)g_hash_table_unref);
}

static void fetch_everything(void);

static void on_index(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)o; (void)u;
	GHashTable *h = g_task_propagate_pointer(G_TASK(r), NULL);
	index_read = TRUE;
	if (h) {
		if (index_info)
			g_hash_table_unref(index_info);
		index_info = h;
		index_says = FALSE;
		GHashTableIter at;
		gpointer i;
		g_hash_table_iter_init(&at, h);
		while (!index_says && g_hash_table_iter_next(&at, NULL, &i))
			index_says = ((Info *)i)->programs != NULL;
	}
	if (page && !strcmp(page, "search")) {      /* (a search was quicker) */
		fetch_everything();
		show_page();
		return;
	}
	if (!h)
		return;
	/* Now it can say versions, sizes and UPDATE: an app's page and Updates are made again;
	 * elsewhere just the buttons (a G4 needn't make the whole page twice). */
	if (page && (g_str_has_prefix(page, "app:") || !strcmp(page, "updates")))
		show_page();
	else if (content)
		refresh_actions(content, NULL);
}

static gboolean start_index(gpointer u)
{
	(void)u;
	GTask *t = g_task_new(NULL, NULL, on_index, NULL);
	g_task_run_in_thread(t, read_index);
	g_object_unref(t);
	return G_SOURCE_REMOVE;
}

static Info *info_of(const char *package)
{
	return index_info ? g_hash_table_lookup(index_info, package) : NULL;
}

/* ---- What is installed ---- */

/* Portage keeps a folder for each installed package: all read at once (a look for each app on a
 * page was most of the time a G4 took to show it), and again when a page is made. */
static void read_installed(void)
{
	if (have)
		g_hash_table_unref(have);
	have = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	GDir *top = g_dir_open(pkgdb(), 0, NULL);
	for (const char *c; top && (c = g_dir_read_name(top));) {
		g_autofree char *path = g_build_filename(pkgdb(), c, NULL);
		GDir *d = g_dir_open(path, 0, NULL);
		for (const char *n; d && (n = g_dir_read_name(d));) {
			gsize at = version_at(n);
			if (!at || *n == '-')           /* ("-MERGING-...": not there yet) */
				continue;
			g_autofree char *name = g_strndup(n, at - 1), *cp = g_strconcat(c, "/", name, NULL);
			const char *had = g_hash_table_lookup(have, cp);
			if (!had || vercmp(n + at, had) > 0)
				g_hash_table_replace(have, g_steal_pointer(&cp), g_strdup(n + at));
		}
		if (d)
			g_dir_close(d);
	}
	if (top)
		g_dir_close(top);
}

/* Its installed version, or NULL. */
static char *installed_version(const char *package)
{
	if (!have)
		read_installed();
	return g_strdup(g_hash_table_lookup(have, package));
}

static gboolean installed(const char *package)
{
	if (!have)
		read_installed();
	return g_hash_table_contains(have, package);
}

/* A newer version than this Mac's in the repository: it comes with Software Update. */
static gboolean has_update(App *a)
{
	g_autofree char *v = installed_version(a->package);
	Info *i = info_of(a->package);
	return v && i && i->version && vercmp(i->version, v) > 0;
}

/* ---- What an app needs (from the repository's list) ---- */

typedef struct {
	GHashTable *seen;
	gint64 size;
	int count;
} Needs;

/* ">=media-libs/x264-0.1:0/9=[flag]" -> "media-libs/x264"; NULL for what blocks it. */
static char *atom_name(const char *t)
{
	if (*t == '!' || !strchr(t, '/'))
		return NULL;
	const char *s = t + strspn(t, "<>=~");
	g_autofree char *n = g_strndup(s, strcspn(s, ":["));
	gsize at = s != t ? version_at(n) : 0;
	return at ? g_strndup(n, at - 1) : g_steal_pointer(&n);
}

/* The names in T up to its closing bracket (one thing only, if ONE), into OUT: where it got to.
 * Of "|| ( a b )", what is installed already, else the first the repository has. */
static char **read_needs(char **t, GPtrArray *out, gboolean one, int deep)
{
	while (*t && strcmp(*t, ")") && deep < 64) {
		if (!strcmp(*t, "||") && t[1] && !strcmp(t[1], "(")) {
			g_autoptr(GPtrArray) best = NULL;
			int best_is = 0;
			for (t += 2; *t && strcmp(*t, ")");) {
				g_autoptr(GPtrArray) this = g_ptr_array_new_with_free_func(g_free);
				char **was = t;
				t = read_needs(t, this, TRUE, deep + 1);
				if (t == was)
					t++;
				int is = 3;
				for (guint i = 0; i < this->len; i++)
					is = MIN(is, installed(this->pdata[i]) ? 3 : g_hash_table_contains(index_info, this->pdata[i]) ? 2 : 1);
				if (is > best_is) {
					g_clear_pointer(&best, g_ptr_array_unref);
					best = g_steal_pointer(&this);
					best_is = is;
				}
			}
			for (guint i = 0; best && i < best->len; i++)
				g_ptr_array_add(out, g_strdup(best->pdata[i]));
			if (*t)
				t++;
		} else if (!strcmp(*t, "(")) {
			t = read_needs(t + 1, out, FALSE, deep + 1);
			if (*t)
				t++;
		} else {
			char *n = atom_name(*t++);
			if (n)
				g_ptr_array_add(out, n);
			else if (t[-1][0] && t[-1][strlen(t[-1]) - 1] == '?')
				continue;               /* (a condition: what follows is what counts) */
		}
		if (one)
			break;
	}
	return t;
}

static void need(Needs *n, const char *package)
{
	Info *i = g_hash_table_lookup(index_info, package);
	if (!i || g_hash_table_contains(n->seen, package))
		return;
	g_hash_table_add(n->seen, g_strdup(package));
	n->size += MAX(i->size, 0);
	n->count++;
	if (!i->needs)
		return;
	g_auto(GStrv) t = g_strsplit_set(i->needs, " \t", -1);
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
	for (char **at = t; *at; at = *at ? at + 1 : at)        /* (past a stray bracket) */
		at = read_needs(at, names, FALSE, 0);
	for (guint k = 0; k < names->len; k++)
		if (!installed(names->pdata[k]))
			need(n, names->pdata[k]);
}

/* What getting it downloads, in bytes, and how many packages with it that aren't here
 * yet. -1: not known. */
static gint64 download_of(const char *package, int *others)
{
	*others = 0;
	if (!index_info || !g_hash_table_contains(index_info, package))
		return -1;
	Needs n = {g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL), 0, 0};
	need(&n, package);
	g_hash_table_unref(n.seen);
	*others = n.count - 1;
	return n.size;
}

/* G4 Linux's own core: the store doesn't offer to remove it. */
static gboolean core(const char *package)
{
	static const char *keep[] = {"g4linux/system", "g4linux/desktop", "g4linux/apps", "g4linux/media", "g4linux/web",
				     "g4linux/branding", "g4linux/shell", "g4linux/installer", "g4linux/splash",
				     "g4linux/browser", "g4linux/wifi-firmware", "g4linux/personal"};
	for (guint i = 0; i < G_N_ELEMENTS(keep); i++)
		if (!strcmp(package, keep[i]))
			return TRUE;
	return FALSE;
}

/* What a package's programs are called, for searching: "org.gnome.Gnote.desktop gnote" is "gnote gnote". */
static char *called(const char *programs)
{
	g_auto(GStrv) each = g_strsplit(programs, " ", -1);
	GString *all = g_string_new(NULL);
	for (char **p = each; *p; p++) {
		char *name = *p;
		if (g_str_has_suffix(name, ".desktop")) {
			name[strlen(name) - strlen(".desktop")] = 0;
			char *dot = strrchr(name, '.');
			name = dot ? dot + 1 : name;
		}
		g_string_append_printf(all, "%s%s", all->len ? " " : "", name);
	}
	return g_string_free(all, FALSE);
}

/* Everything in the repository, for searching, from its index, which is here already. */
static void take_index(void)
{
	everything = g_ptr_array_new_full(g_hash_table_size(index_info), (GDestroyNotify)app_free);
	GHashTableIter at;
	gpointer package, info;
	g_hash_table_iter_init(&at, index_info);
	while (g_hash_table_iter_next(&at, &package, &info)) {
		Info *i = info;
		App *a = g_new0(App, 1);
		const char *slash = strchr(package, '/');
		a->name = g_strdup(slash ? slash + 1 : package);
		a->package = g_strdup(package);
		a->blurb = g_strdup(i->about ? i->about : "");
		a->program = i->programs != NULL;
		a->keywords = i->programs ? called(i->programs) : NULL;
		g_ptr_array_add(everything, a);
	}
}

/* The same from `g4 catalogue`, where the index doesn't say what its packages are: its lines, kept in
 * ~/.cache/g4linux/catalogue (the next search needn't wait for it). */
static void take_catalogue(const char *out)
{
	/* (kept until the page goes, as the shelves are: its buttons point at the apps in it) */
	if (everything && !everything_shown)
		everything_shown = everything;
	else if (everything)
		g_ptr_array_unref(everything);
	everything = g_ptr_array_new_with_free_func((GDestroyNotify)app_free);
	g_auto(GStrv) lines = g_strsplit(out, "\n", -1);
	for (char **l = lines; *l; l++) {
		g_auto(GStrv) f = g_strsplit(*l, "\t", 4);
		if (g_strv_length(f) != 4)
			continue;
		App *a = g_new0(App, 1);
		const char *slash = strchr(f[0], '/');
		a->name = g_strdup(slash ? slash + 1 : f[0]);
		a->package = g_strdup(f[0]);
		a->blurb = g_strdup(f[3]);
		g_ptr_array_add(everything, a);
	}
}

static void on_catalogue(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)u;
	g_autofree char *out = NULL;
	everything_done = TRUE;
	if (!g_subprocess_communicate_utf8_finish(G_SUBPROCESS(o), r, &out, NULL, NULL) || !out || !*out ||
	    !g_subprocess_get_successful(G_SUBPROCESS(o))) {
		if (page && !strcmp(page, "search"))
			show_page();             /* (it isn't still looking) */
		return;
	}
	take_catalogue(out);
	g_autofree char *f = cache_path("catalogue");
	g_file_set_contents(f, out, -1, NULL);
	if (page && !strcmp(page, "search"))
		show_page();
}

static void fetch_everything(void)
{
	if (everything_asked || !index_read)        /* (on_index asks again) */
		return;
	everything_asked = TRUE;
	g_autofree char *f = cache_path("catalogue"), *text = NULL;
	if (index_says) {
		take_index();
		everything_done = TRUE;
		g_unlink(f);
		return;
	}
	GStatBuf st;
	if (g_file_get_contents(f, &text, NULL, NULL) && !g_stat(f, &st)) {
		take_catalogue(text);
		if (time(NULL) - st.st_mtime < 6 * 3600) {
			everything_done = TRUE;
			return;          /* (fresh enough) */
		}
	}
	const char *argv[] = {"g4", "catalogue", NULL};
	GSubprocess *p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
	if (p)
		g_subprocess_communicate_utf8_async(p, NULL, NULL, on_catalogue, NULL);
	else
		everything_done = TRUE;
}

/* ---- Installing and removing, one at a time ---- */

static void start_next(void);

/* emerge's lines, as a person would say them, and how far along each says it is
 * (*frac, when it says: each package is downloaded, unpacked, installed in turn). */
static char *plain(const char *line, double *frac)
{
	g_autofree char *l = g_strstrip(g_strdup(line));
	int n, of;
	char what[256];
	gboolean emerging = sscanf(l, ">>> Emerging binary (%d of %d) %255s", &n, &of, what) == 3;
	if (emerging || sscanf(l, ">>> Installing (%d of %d) %255s", &n, &of, what) == 3) {
		if (of > 0)
			*frac = (n - 1 + (emerging ? .3 : .6)) / of;
		char *colon = strstr(what, "::");
		if (colon)
			*colon = 0;
		char *name = strchr(what, '/') ? strchr(what, '/') + 1 : what;
		for (char *d = name; (d = strchr(d, '-')); d++)     /* without its version */
			if (g_ascii_isdigit(d[1])) {
				*d = 0;
				break;
			}
		return g_strdup_printf("Installing %d of %d: %s", n, of, name);
	}
	if (sscanf(l, ">>> Completed (%d of %d)", &n, &of) == 2) {
		if (of > 0)
			*frac = (double)n / of;
		return NULL;
	}
	if (sscanf(l, ">>> Fetching (%d of %d)", &n, &of) == 2) {
		if (of > 0)
			*frac = (n - 1) / (double)of;
		return g_strdup_printf("Downloading %d of %d…", n, of);
	}
	if (g_str_has_prefix(l, "Calculating dependencies"))
		return g_strdup("Working out what it needs…");
	if (g_str_has_prefix(l, "* ") && strlen(l) > 2)
		return g_strdup(l + 2);
	if (g_str_has_prefix(l, "Installing ") && strchr(l, '/'))
		return g_strdup("Getting ready…");      /* (the `g4` command's first word, with packages' names: "g4linux/radio") */
	if (g_str_has_prefix(l, "Installing ") || g_str_has_prefix(l, "Removing ") || g_str_has_prefix(l, "Downloading "))
		return g_strdup(l);
	return NULL;
}

static void redraw_rings(void)
{
	for (guint i = 0; rings && i < rings->len; i++)
		gtk_widget_queue_draw(rings->pdata[i]);
}

static gboolean on_ring_tick(gpointer u)
{
	(void)u;
	if (!job.app || job.fraction >= 0) {
		ring_tick = 0;
		redraw_rings();
		return G_SOURCE_REMOVE;
	}
	ring_spin += .16;
	redraw_rings();
	return G_SOURCE_CONTINUE;
}

static void finish_job(void);

/* The page as it is, its buttons (and an app's page) made again. */
static void renew(void)
{
	read_installed();
	if (g_str_has_prefix(page, "app:") || !strcmp(page, "updates"))
		show_page();
	else
		refresh_actions(content, NULL);
}

static void on_line(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)u;
	g_autofree char *line = g_data_input_stream_read_line_finish_utf8(G_DATA_INPUT_STREAM(o), r, NULL, NULL);
	if (G_DATA_INPUT_STREAM(o) != job.out)
		return;                  /* (a job that's done) */
	if (!line) {
		g_clear_object(&job.out);
		if (job.exited)
			finish_job();
		return;
	}
	if (*line) {
		g_string_append_printf(job.said, "%s\n", line);
		if (job.said->len > 12000) {
			const char *nl = strchr(job.said->str + 4000, '\n');
			g_string_erase(job.said, 0, nl ? nl + 1 - job.said->str : 4000);
		}
	}
	double f = -1;
	char *said = plain(line, &f);
	if (f > job.fraction)
		job.fraction = f;
	if (said && job.stopping)
		g_clear_pointer(&said, g_free);
	if (said) {
		g_free(job.line);
		job.line = said;
	}
	if (said || f >= 0) {
		show_activity();
		redraw_rings();
	}
	g_data_input_stream_read_line_async(job.out, G_PRIORITY_DEFAULT, NULL, on_line, NULL);
}

/* Why it didn't work, in words. *AGAIN: trying again may do. */
static char *reason(gboolean removing, const char *said, gboolean *again)
{
	*again = !removing;
	const char *by = strstr(said, " is still needed by ");
	if (by) {
		/* By their names here, where they have one. */
		by += strlen(" is still needed by ");
		g_autofree char *list = g_strndup(by, strcspn(by, "\n"));
		g_auto(GStrv) names = g_strsplit(list, ", ", -1);
		for (char **n = names; *n; n++) {
			App *a = strchr(*n, '/') ? find_app(*n) : NULL;
			char *better = g_strdup(a ? a->name : strchr(*n, '/') ? strchr(*n, '/') + 1 : *n);
			g_free(*n);
			*n = better;
		}
		g_autofree char *all = g_strjoinv(", ", names);
		return g_strdup_printf("It's still needed by %s.", all);
	}
	static const struct { const char *sign, *words; } signs[] = {
		{"No space left", "Your disk is full. Make some room (emptying the Trash may do it), then try again."},
		{"Disk quota", "Your disk is full. Make some room (emptying the Trash may do it), then try again."},
		{"Read-only file system", "Your disk can't be written to just now. Restart your Mac, then try again."},
		{"ignature", "What was downloaded didn't carry G4 Linux's signature, so it wasn't installed. Try again in a while."},
		{"o digest", "What was downloaded wasn't right, so it wasn't installed. Try again in a while."},
		{"Is this Mac online", "G4 Linux's website couldn't be reached. Check that this Mac is online, then try again."},
		{"resolve host", "G4 Linux's website couldn't be reached. Check that this Mac is online, then try again."},
		{"Name or service not known", "G4 Linux's website couldn't be reached. Check that this Mac is online, then try again."},
		{"etwork is unreachable", "This Mac isn't online. Join a network, then try again."},
		{"onnection timed out", "G4 Linux's website took too long to answer. Try again in a while."},
		{"onnection refused", "G4 Linux's website couldn't be reached. Try again in a while."},
		{"has no package", "It isn't in G4 Linux's repository just now. Try again in a while."},
		{"unlock", "Something else is being installed. Try again when it's done."},
	};
	for (guint i = 0; i < G_N_ELEMENTS(signs); i++)
		if (strstr(said, signs[i].sign))
			return g_strdup(signs[i].words);
	return g_strdup(removing ? "It's still here, and nothing else was changed." : "Something went wrong while it was being installed.");
}

static void queue(App *a, gboolean remove);

static void went_wrong(App *a, gboolean removing, const char *said)
{
	gboolean again;
	g_autofree char *why = reason(removing, said, &again);
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
					      removing ? "%s wasn't removed" : "%s wasn't installed", a->name);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", why);
	if (*said) {
		GtkWidget *e = gtk_expander_new("Details"), *sw = gtk_scrolled_window_new(NULL, NULL), *t = gtk_text_view_new();
		gtk_text_view_set_editable(GTK_TEXT_VIEW(t), FALSE);
		gtk_text_view_set_monospace(GTK_TEXT_VIEW(t), TRUE);
		gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(t), GTK_WRAP_WORD_CHAR);
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(t)), said, -1);
		gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), 170);
		gtk_scrolled_window_set_min_content_width(GTK_SCROLLED_WINDOW(sw), 460);
		gtk_container_add(GTK_CONTAINER(sw), t);
		gtk_container_add(GTK_CONTAINER(e), sw);
		gtk_box_pack_end(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d))), e, FALSE, FALSE, 0);
		gtk_widget_show_all(e);
	}
	if (again) {
		gtk_dialog_add_buttons(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL, "Try Again", GTK_RESPONSE_ACCEPT, NULL);
		gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
	} else {
		gtk_dialog_add_button(GTK_DIALOG(d), "OK", GTK_RESPONSE_OK);
		gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
	}
	int r = gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
	if (r == GTK_RESPONSE_ACCEPT)
		queue(a, removing);
}

static gboolean on_waited(gpointer u)
{
	(void)u;
	job.wait = 0;
	finish_job();
	return G_SOURCE_REMOVE;
}

/* It has ended, and all it said has been read. */
static void finish_job(void)
{
	App *a = job.app;
	gboolean removing = job.removing, ok = job.ok, stopped = job.stopping && job.code == 130;
	int code = job.code;
	g_autofree char *said = g_string_free(job.said, FALSE);
	job.said = NULL;
	if (job.wait)
		g_source_remove(job.wait);
	job.wait = 0;
	g_clear_object(&job.out);
	g_clear_object(&job.proc);
	g_clear_pointer(&job.line, g_free);
	job.app = NULL;
	job.stopping = job.exited = FALSE;
	read_installed();
	show_activity();
	renew();
	if (removing && ok && installed(a->package))
		ok = FALSE;              /* (it said it was done, but it's here) */
	/* pkexec: 126 when the password wasn't given, 127 when it was refused. */
	if (!ok && !stopped && code != 126 && code != 127) {
		if (!gtk_widget_get_visible(win))
			gtk_window_present(GTK_WINDOW(win));    /* (closed while it worked: this is why it's back) */
		went_wrong(a, removing, said);
	}
	app_free(a);
	start_next();
	/* Closed while it worked: done now. */
	if (!job.app && !gtk_widget_get_visible(win))
		g_application_quit(g_application_get_default());
}

static void on_job_done(GObject *o, GAsyncResult *r, gpointer u)
{
	(void)u;
	job.ok = g_subprocess_wait_check_finish(G_SUBPROCESS(o), r, NULL);
	job.code = g_subprocess_get_if_exited(G_SUBPROCESS(o)) ? g_subprocess_get_exit_status(G_SUBPROCESS(o)) : -1;
	job.exited = TRUE;
	if (!job.out)
		finish_job();
	else                             /* its last lines (a service it started may keep the pipe open) */
		job.wait = g_timeout_add(700, on_waited, NULL);
}

/* An older g4 can't be asked to stop. */
static gboolean g4_can_stop(void)
{
	g_autofree char *path = g_find_program_in_path("g4"), *text = NULL;
	return path && g_file_get_contents(path, &text, NULL, NULL) && strstr(text, "--watched");
}

static void start_next(void)
{
	if (job.app || g_queue_is_empty(&waiting))
		return;
	job.app = g_queue_pop_head(&waiting);
	job.removing = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(win), job.app->package)) == 2;
	g_object_set_data(G_OBJECT(win), job.app->package, NULL);
	const char *argv[6] = {"pkexec", "/usr/bin/g4", job.removing ? "remove" : "install"};
	int n = 3;
	if (g4_can_stop())
		argv[n++] = "--watched";
	argv[n] = job.app->package;
	g_autoptr(GError) e = NULL;
	job.said = g_string_new(NULL);
	job.stopping = job.exited = FALSE;
	job.proc = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE |
					   G_SUBPROCESS_FLAGS_STDERR_MERGE, &e);
	if (!job.proc) {
		g_string_append(job.said, e->message);
		job.ok = FALSE;
		job.code = -1;
		finish_job();            /* (says so, and goes on to the next) */
		return;
	}
	job.line = g_strdup(job.removing ? "Removing…" : "Starting…");
	job.fraction = -1;
	job.out = g_data_input_stream_new(g_subprocess_get_stdout_pipe(job.proc));
	g_data_input_stream_read_line_async(job.out, G_PRIORITY_DEFAULT, NULL, on_line, NULL);
	g_subprocess_wait_check_async(job.proc, NULL, on_job_done, NULL);
	if (!ring_tick)
		ring_tick = g_timeout_add(40, on_ring_tick, NULL);
	show_activity();
}

static void queue(App *a, gboolean remove)
{
	if (g_object_get_data(G_OBJECT(win), a->package) || (job.app && !strcmp(job.app->package, a->package)))
		return;
	g_object_set_data(G_OBJECT(win), a->package, GINT_TO_POINTER(remove ? 2 : 1));
	g_queue_push_tail(&waiting, app_dup(a));
	start_next();
	show_activity();
	renew();
}

/* The ring clicked, or Stop: what waits its turn is let go; what is installing stops
 * before its next package goes in (g4 sees to it). */
static void stop(const char *package)
{
	if (job.app && !strcmp(job.app->package, package)) {
		if (job.removing || job.stopping || job.exited || !g4_can_stop())
			return;
		GOutputStream *in = g_subprocess_get_stdin_pipe(job.proc);
		if (!g_output_stream_write_all(in, "stop\n", 5, NULL, NULL, NULL))
			return;
		g_output_stream_flush(in, NULL, NULL);
		job.stopping = TRUE;
		g_free(job.line);
		job.line = g_strdup("Stopping…");
		show_activity();
		return;
	}
	for (GList *l = waiting.head; l; l = l->next)
		if (!strcmp(((App *)l->data)->package, package)) {
			g_object_set_data(G_OBJECT(win), package, NULL);
			app_free(l->data);
			g_queue_delete_link(&waiting, l);
			show_activity();
			renew();
			return;
		}
}

/* Something that may stop it, said before the password's asked for: go on anyway? */
static gboolean go_on(const char *title, const char *text)
{
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s", title);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", text);
	gtk_dialog_add_buttons(GTK_DIALOG(d), "Try Anyway", GTK_RESPONSE_ACCEPT, "Cancel", GTK_RESPONSE_CANCEL, NULL);
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
	int r = gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
	return r == GTK_RESPONSE_ACCEPT;
}

/* Online, and room for it? Its packages are about a quarter of what they unpack to, and
 * for a while both are there. */
static gboolean ready_for(App *a)
{
	if (!g_getenv("G4_STORE_OFFLINE") && !g_network_monitor_get_network_available(g_network_monitor_get_default()) &&
	    !go_on("This Mac isn't online", "Apps come from G4 Linux's website. Join a network, then try again."))
		return FALSE;
	int others;
	gint64 down = download_of(a->package, &others);
	struct statvfs v;
	const char *test = g_getenv("G4_STORE_ROOM");
	guint64 room = test ? g_ascii_strtoull(test, NULL, 10) :
		       !statvfs(pkgdb(), &v) ? (guint64)v.f_bavail * v.f_frsize : G_MAXUINT64;
	guint64 wants = down > 0 ? (guint64)down * 5 + (30 << 20) : 0;
	if (wants > room) {
		g_autofree char *w = g_format_size(wants), *f = g_format_size(room), *title = NULL, *text = NULL;
		title = g_strdup_printf("There may not be room for %s", a->name);
		text = g_strdup_printf("It needs about %s while it's installed, and your disk has %s free. Make some room, then try again.", w, f);
		return go_on(title, text);
	}
	return TRUE;
}

/* (An app of one's own while something's asked about it: the page may be made again meanwhile, and its apps go.) */
static void on_get(GtkButton *b, App *shown)
{
	(void)b;
	g_autoptr(App) a = app_dup(shown);
	if (ready_for(a))
		queue(a, FALSE);
}

static void on_open(GtkButton *b, App *a)
{
	(void)b;
	g_autoptr(GError) e = NULL;
	if (!g_spawn_command_line_async(a->open, &e))
		g_warning("%s", e->message);
}

/* Updates come with Software Update, everything at once: System Settings' pane. */
static void open_software_update(void)
{
	g_autoptr(GError) e = NULL;
	if (!g_spawn_command_line_async("g4-settings update", &e))
		g_warning("%s", e->message);
}

static void on_update(GtkButton *b, App *a)
{
	(void)b; (void)a;
	open_software_update();
}

static void on_remove(GtkButton *b, App *shown)
{
	(void)b;
	g_autoptr(App) a = app_dup(shown);
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(win), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
					      "Remove %s?", a->name);
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "You can get it again from the App Store at any time.");
	gtk_dialog_add_buttons(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL, "Remove", GTK_RESPONSE_ACCEPT, NULL);
	int r = gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);
	if (r == GTK_RESPONSE_ACCEPT)
		queue(a, TRUE);
}

/* ---- Pieces of a page ---- */

static gboolean busy_with(App *a, const char **said)
{
	if (job.app && !strcmp(job.app->package, a->package)) {
		*said = job.line;
		return TRUE;
	}
	if (g_object_get_data(G_OBJECT(win), a->package)) {
		*said = "Waiting…";
		return TRUE;
	}
	return FALSE;
}

/* The ring that fills as it installs (spins while it can't yet say how far; empty while
 * it waits its turn). */
static gboolean on_ring_draw(GtkWidget *w, cairo_t *cr, App *a)
{
	double s = MIN(gtk_widget_get_allocated_width(w), gtk_widget_get_allocated_height(w)), c = s / 2, r = c - 2.5;
	GtkStyleContext *sc = gtk_widget_get_style_context(w);
	GdkRGBA fg, accent;
	gtk_style_context_get_color(sc, gtk_style_context_get_state(sc), &fg);
	if (!gtk_style_context_lookup_color(sc, "theme_selected_bg_color", &accent))
		gdk_rgba_parse(&accent, "#0a74e0");
	cairo_set_line_width(cr, 2.6);
	cairo_arc(cr, c, c, r, 0, 2 * G_PI);
	cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, .16);
	cairo_stroke(cr);
	gdk_cairo_set_source_rgba(cr, &accent);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	gboolean mine = job.app && !strcmp(job.app->package, a->package);
	if (mine && job.fraction >= 0) {
		cairo_arc(cr, c, c, r, -G_PI / 2, -G_PI / 2 + 2 * G_PI * MAX(job.fraction, .02));
		cairo_stroke(cr);
	} else if (mine) {
		cairo_arc(cr, c, c, r, ring_spin, ring_spin + G_PI * .6);
		cairo_stroke(cr);
	}
	/* A small square in the middle: a click stops it. */
	if (!(mine && (job.removing || job.stopping))) {
		cairo_rectangle(cr, c - 3, c - 3, 6, 6);
		cairo_fill(cr);
	}
	return TRUE;
}

static void on_ring_gone(gpointer data, GObject *gone)
{
	(void)data;
	if (rings)
		g_ptr_array_remove(rings, gone);
}

static void on_ring_click(GtkButton *b, gpointer u)
{
	(void)u;
	stop(g_object_get_data(G_OBJECT(b), "package"));
}

static GtkWidget *ring(App *a)
{
	GtkWidget *d = gtk_drawing_area_new();
	gtk_widget_set_size_request(d, 26, 26);
	gtk_widget_set_valign(d, GTK_ALIGN_CENTER);
	g_signal_connect(d, "draw", G_CALLBACK(on_ring_draw), a);
	if (!rings)
		rings = g_ptr_array_new();
	g_ptr_array_add(rings, d);
	g_object_weak_ref(G_OBJECT(d), on_ring_gone, NULL);
	GtkWidget *b = gtk_button_new();
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "store-ring");
	gtk_container_add(GTK_CONTAINER(b), d);
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	gboolean mine = job.app && !strcmp(job.app->package, a->package);
	g_autofree char *name = g_strdup_printf(mine && job.removing ? "Removing %s" : "Stop installing %s", a->name);
	atk_object_set_name(gtk_widget_get_accessible(b), name);
	gtk_widget_set_tooltip_text(b, name);
	g_object_set_data_full(G_OBJECT(b), "package", g_strdup(a->package), g_free);
	g_signal_connect(b, "clicked", G_CALLBACK(on_ring_click), NULL);
	return b;
}

static GtkWidget *pill(const char *text, GCallback cb, App *a, gboolean white)
{
	GtkWidget *b = gtk_button_new_with_label(text);
	gtk_style_context_add_class(gtk_widget_get_style_context(b), white ? "store-pill-white" : "store-pill");
	gtk_widget_set_valign(b, GTK_ALIGN_CENTER);
	if (cb)
		g_signal_connect(b, "clicked", cb, a);
	return b;
}

/* GET, OPEN, UPDATE (or INSTALLED, if it has nothing to open), or its ring while busy. */
static GtkWidget *action_now(App *a, gboolean white)
{
	const char *said = NULL;
	if (busy_with(a, &said))
		return ring(a);
	if (!installed(a->package))
		return pill("GET", G_CALLBACK(on_get), a, white);
	if (has_update(a))
		return pill("UPDATE", G_CALLBACK(on_update), a, white);
	if (open_vouched(own_list, a->package, a->open, pkgdb()))
		return pill("OPEN", G_CALLBACK(on_open), a, white);
	GtkWidget *b = pill("INSTALLED", NULL, a, white);
	gtk_widget_set_sensitive(b, FALSE);
	return b;
}

/* ...in a holder that knows its app, so it can be made again where it is. */
static GtkWidget *action(App *a, gboolean white)
{
	GtkWidget *slot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_valign(slot, GTK_ALIGN_CENTER);
	g_object_set_data(G_OBJECT(slot), "slot-app", a);
	g_object_set_data(G_OBJECT(slot), "slot-white", GINT_TO_POINTER(white));
	gtk_container_add(GTK_CONTAINER(slot), action_now(a, white));
	return slot;
}

/* Every GET, OPEN and UPDATE on the page made again (the versions known now), the rest
 * of the page as it is. */
static void refresh_actions(GtkWidget *w, gpointer u)
{
	App *a = g_object_get_data(G_OBJECT(w), "slot-app");
	if (a) {
		GList *kids = gtk_container_get_children(GTK_CONTAINER(w));
		for (GList *k = kids; k; k = k->next)
			gtk_widget_destroy(k->data);
		g_list_free(kids);
		GtkWidget *b = action_now(a, GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "slot-white")));
		gtk_container_add(GTK_CONTAINER(w), b);
		gtk_widget_show_all(b);
		return;
	}
	if (GTK_IS_CONTAINER(w))
		gtk_container_foreach(GTK_CONTAINER(w), refresh_actions, u);
}

/* The app's icon from the theme, or its first letter on a coloured tile. */
static gboolean on_tile_draw(GtkWidget *w, cairo_t *cr, App *a)
{
	double s = gtk_widget_get_allocated_width(w);
	guint h = g_str_hash(a->name);
	double hue[][3] = {{.27, .45, .85}, {.85, .36, .32}, {.25, .65, .45}, {.6, .4, .8}, {.9, .6, .2}, {.2, .6, .7}};
	double *c = hue[h % G_N_ELEMENTS(hue)];
	double r = s * .22;
	cairo_new_sub_path(cr);
	cairo_arc(cr, s - r, r, r, -G_PI / 2, 0);
	cairo_arc(cr, s - r, s - r, r, 0, G_PI / 2);
	cairo_arc(cr, r, s - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, r, r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
	cairo_pattern_t *p = cairo_pattern_create_linear(0, 0, 0, s);
	cairo_pattern_add_color_stop_rgb(p, 0, MIN(1, c[0] + .15), MIN(1, c[1] + .15), MIN(1, c[2] + .15));
	cairo_pattern_add_color_stop_rgb(p, 1, c[0], c[1], c[2]);
	cairo_set_source(cr, p);
	cairo_fill(cr);
	cairo_pattern_destroy(p);
	/* What kind of thing it is, in white; else its first letter. */
	g_autofree char *glyph = a->icon ? g_strconcat(a->icon, "-symbolic", NULL) : NULL;
	GtkIconInfo *info = glyph ? gtk_icon_theme_lookup_icon(gtk_icon_theme_get_default(), glyph, (int)(s * .56), GTK_ICON_LOOKUP_FORCE_SIZE) : NULL;
	GdkRGBA white = {1, 1, 1, 1};
	GdkPixbuf *g = info && gtk_icon_info_is_symbolic(info) ? gtk_icon_info_load_symbolic(info, &white, NULL, NULL, NULL, NULL, NULL) : NULL;
	g_clear_object(&info);
	if (g) {
		gdk_cairo_set_source_pixbuf(cr, g, floor((s - gdk_pixbuf_get_width(g)) / 2), floor((s - gdk_pixbuf_get_height(g)) / 2));
		cairo_paint(cr);
		g_object_unref(g);
		return TRUE;
	}
	PangoLayout *l = gtk_widget_create_pango_layout(w, NULL);
	g_autofree char *m = g_markup_printf_escaped("<span size='%d' weight='600'>%.1s</span>", (int)(s * .5 * PANGO_SCALE),
						     a->name);
	pango_layout_set_markup(l, m, -1);
	int tw, th;
	pango_layout_get_pixel_size(l, &tw, &th);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_move_to(cr, (s - tw) / 2, (s - th) / 2);
	pango_cairo_show_layout(cr, l);
	g_object_unref(l);
	return TRUE;
}

static GtkWidget *icon(App *a, int size)
{
	GtkIconTheme *t = gtk_icon_theme_get_default();
	/* Its own, once it's installed (own=, else its package's name); else our picture of its kind
	 * (kind=puzzle: g4-genre-puzzle); else icon=; else a coloured tile. */
	const char *slash = strchr(a->package, '/');
	gboolean plain = !a->icon || g_str_has_prefix(a->icon, "applications-");
	g_autofree char *kind = a->kind ? g_strconcat("g4-genre-", a->kind, NULL) : NULL;
	const char *names[] = {a->own, slash && (plain || a->kind) ? slash + 1 : NULL, kind, plain ? NULL : a->icon}, *own = NULL;
	for (guint n = 0; n < G_N_ELEMENTS(names) && !own; n++)
		if (names[n] && gtk_icon_theme_has_icon(t, names[n]))
			own = names[n];
	if (own) {
		GtkWidget *i = gtk_image_new_from_icon_name(own, GTK_ICON_SIZE_DIALOG);
		gtk_image_set_pixel_size(GTK_IMAGE(i), size);
		gtk_widget_set_valign(i, GTK_ALIGN_CENTER);
		return i;
	}
	GtkWidget *d = gtk_drawing_area_new();
	gtk_widget_set_size_request(d, size, size);
	gtk_widget_set_valign(d, GTK_ALIGN_CENTER);
	g_signal_connect(d, "draw", G_CALLBACK(on_tile_draw), a);
	return d;
}

static GtkWidget *label(const char *markup_fmt, const char *text, const char *css)
{
	GtkWidget *l = gtk_label_new(NULL);
	g_autofree char *m = g_markup_printf_escaped(markup_fmt, text ? text : "");
	gtk_label_set_markup(GTK_LABEL(l), m);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
	if (css)
		gtk_style_context_add_class(gtk_widget_get_style_context(l), css);
	return l;
}

/* A click anywhere on an app (but its button): its page. */
static gboolean on_app_click(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (e->type != GDK_BUTTON_PRESS || e->button != 1)
		return FALSE;
	go(g_object_get_data(G_OBJECT(w), "where"));
	return TRUE;
}

static void on_row_activated(GtkFlowBox *f, GtkFlowBoxChild *c, gpointer u)
{
	(void)f; (void)u;
	go(g_object_get_data(G_OBJECT(gtk_bin_get_child(GTK_BIN(c))), "where"));
}

static gboolean on_card_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)u;
	if (!gtk_widget_has_focus(w) || (e->keyval != GDK_KEY_Return && e->keyval != GDK_KEY_KP_Enter && e->keyval != GDK_KEY_space))
		return FALSE;
	go(g_object_get_data(G_OBJECT(w), "where"));
	return TRUE;
}

/* A card can be reached with Tab: a line round it says it's the one. */
static gboolean on_card_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	if (gtk_widget_has_visible_focus(w)) {
		GdkRGBA c;
		if (!gtk_style_context_lookup_color(gtk_widget_get_style_context(w), "theme_selected_bg_color", &c))
			gdk_rgba_parse(&c, "#0a74e0");
		gdk_cairo_set_source_rgba(cr, &c);
		cairo_set_line_width(cr, 3);
		cairo_rectangle(cr, 1.5, 1.5, gtk_widget_get_allocated_width(w) - 3, gtk_widget_get_allocated_height(w) - 3);
		cairo_stroke(cr);
	}
	return FALSE;
}

static GtkWidget *clickable(GtkWidget *child, App *a)
{
	GtkWidget *e = gtk_event_box_new();
	gtk_container_add(GTK_CONTAINER(e), child);
	g_object_set_data_full(G_OBJECT(e), "where", g_strconcat("app:", a->package, "#", a->name, NULL), g_free);
	g_signal_connect(e, "button-press-event", G_CALLBACK(on_app_click), NULL);
	return e;
}

static GtkWidget *card_of(GtkWidget *child, App *a)
{
	GtkWidget *e = clickable(child, a);
	gtk_widget_set_can_focus(e, TRUE);
	atk_object_set_name(gtk_widget_get_accessible(e), a->name);
	g_signal_connect(e, "key-press-event", G_CALLBACK(on_card_key), NULL);
	g_signal_connect_after(e, "draw", G_CALLBACK(on_card_draw), NULL);
	return e;
}

/* An app in a list: icon, name, its line, and its button. */
static GtkWidget *row(App *a)
{
	GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_style_context_add_class(gtk_widget_get_style_context(r), "store-row");
	gtk_box_pack_start(GTK_BOX(r), icon(a, 52), FALSE, FALSE, 0);
	GtkWidget *name = label("%s", a->name, "store-row-name");
	gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_END);
	gtk_label_set_line_wrap(GTK_LABEL(name), FALSE);
	gtk_box_pack_start(GTK_BOX(words), name, FALSE, FALSE, 0);
	/* (thirty rows that all begin "G4 Linux's own:" say nothing: the two lines are for what it does) */
	const char *line = a->blurb && g_str_has_prefix(a->blurb, "G4 Linux's own: ") ? a->blurb + strlen("G4 Linux's own: ") : a->blurb;
	g_autofree char *first = line && *line ? g_utf8_strup(line, g_utf8_next_char(line) - line) : g_strdup("");
	g_autofree char *said = g_strconcat(first, line && *line ? g_utf8_next_char(line) : "", NULL);
	GtkWidget *blurb = label("%s", said, "store-dim");
	gtk_label_set_max_width_chars(GTK_LABEL(blurb), 34);
	gtk_label_set_lines(GTK_LABEL(blurb), 2);
	gtk_label_set_ellipsize(GTK_LABEL(blurb), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(words), blurb, FALSE, FALSE, 0);
	int others;
	gint64 down = a->curated || installed(a->package) ? -1 : download_of(a->package, &others);
	if (down > 0) {
		g_autofree char *size = g_format_size(down), *whole = g_strdup_printf("%s to download", size);
		gtk_box_pack_start(GTK_BOX(words), label("%s", whole, "store-dim"), FALSE, FALSE, 0);
	}
	gtk_widget_set_valign(words, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(r), words, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(r), action(a, FALSE), FALSE, FALSE, 0);
	return clickable(r, a);
}

/* A shelf: apps in two columns. */
static GtkWidget *grid(GPtrArray *list, guint most)
{
	GtkWidget *f = gtk_flow_box_new();
	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(f), GTK_SELECTION_NONE);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(f), TRUE);
	gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(f), 2);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(f), 2);
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(f), 22);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(f), 0);
	g_signal_connect(f, "child-activated", G_CALLBACK(on_row_activated), NULL);
	for (guint i = 0; i < list->len && (!most || i < most); i++)
		gtk_flow_box_insert(GTK_FLOW_BOX(f), row(list->pdata[i]), -1);
	return f;
}

static void free_closure_data(gpointer data, GClosure *c)
{
	(void)c;
	g_free(data);
}

static void on_see_all(GtkButton *b, gpointer where)
{
	(void)b;
	go(where);
}

/* A shelf's heading, with See All when there is more. */
static GtkWidget *heading(const char *text, const char *see_all)
{
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(h), "store-shelf");
	gtk_box_pack_start(GTK_BOX(h), label("%s", text, "store-h2"), TRUE, TRUE, 0);
	if (see_all) {
		GtkWidget *b = gtk_button_new_with_label("See All");
		gtk_style_context_add_class(gtk_widget_get_style_context(b), "store-link");
		g_signal_connect_data(b, "clicked", G_CALLBACK(on_see_all), g_strdup(see_all), free_closure_data, 0);
		gtk_box_pack_end(GTK_BOX(h), b, FALSE, FALSE, 0);
	}
	return h;
}

static GtkWidget *page_title(const char *title, const char *sub)
{
	GtkWidget *b = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_box_pack_start(GTK_BOX(b), label("%s", title, "store-h1"), FALSE, FALSE, 0);
	if (sub)
		gtk_box_pack_start(GTK_BOX(b), label("%s", sub, "store-dim"), FALSE, FALSE, 0);
	return b;
}

/* ---- Screenshots ---- */

/* An app's screenshots: store.conf's names (in the data folder) or addresses (fetched
 * once into ~/.cache/g4linux/store-screens), else NAME-1.jpg... in the data folder. */
static GPtrArray *screens_of(App *a)
{
	GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
	g_autofree char *dir = g_build_filename(data_dir(), "store", "screens", NULL);
	for (char **s = a->screens; s && *s; s++) {
		if (g_str_has_prefix(*s, "https://") && !strchr(*s, '|')) {
			g_autofree char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA1, *s, -1);
			g_autofree char *name = g_strconcat("store-screens/", hash, NULL), *f = cache_path(name);
			g_ptr_array_add(out, g_strconcat("url:", *s, "|", f, NULL));
		} else if (!strchr(*s, '/')) {
			g_ptr_array_add(out, g_build_filename(dir, *s, NULL));
		}
	}
	if (!out->len && a->package) {
		const char *slash = strrchr(a->package, '/');
		const char *name = slash ? slash + 1 : a->package;
		for (int i = 1; i <= 4; i++) {
			g_autofree char *f = g_strdup_printf("%s/%s-%d.jpg", dir, name, i);
			if (!g_file_test(f, G_FILE_TEST_IS_REGULAR))
				break;
			g_ptr_array_add(out, g_strdup(f));
		}
	}
	return out;
}

static gboolean on_shot_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	GdkPixbuf *p = g_object_get_data(G_OBJECT(w), "pixbuf");
	double wd = gtk_widget_get_allocated_width(w), ht = gtk_widget_get_allocated_height(w), r = 8;
	cairo_new_sub_path(cr);
	cairo_arc(cr, wd - r - .5, r + .5, r, -G_PI / 2, 0);
	cairo_arc(cr, wd - r - .5, ht - r - .5, r, 0, G_PI / 2);
	cairo_arc(cr, r + .5, ht - r - .5, r, G_PI / 2, G_PI);
	cairo_arc(cr, r + .5, r + .5, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
	cairo_save(cr);
	cairo_clip_preserve(cr);
	if (p) {
		gdk_cairo_set_source_pixbuf(cr, p, 0, 0);
		cairo_paint(cr);
	} else {
		cairo_set_source_rgba(cr, .5, .5, .5, .15);
		cairo_paint(cr);
	}
	cairo_restore(cr);
	GdkRGBA c;
	if (gtk_widget_has_visible_focus(w) && gtk_style_context_lookup_color(gtk_widget_get_style_context(w), "theme_selected_bg_color", &c)) {
		gdk_cairo_set_source_rgba(cr, &c);
		cairo_set_line_width(cr, 5);
	} else {
		cairo_set_source_rgba(cr, 0, 0, 0, .14);
		cairo_set_line_width(cr, 1);
	}
	cairo_stroke(cr);
	return TRUE;
}

/* A picture in screens_of's words, for W: READY gets its file (at once if it's here, else
 * when it has been fetched), or NULL if there's none to be had. */
typedef struct {
	GWeakRef w;
	char *file, *part;
	void (*ready)(GtkWidget *w, const char *file);
} Fetch;

static void on_fetched(GObject *o, GAsyncResult *r, gpointer u)
{
	Fetch *f = u;
	/* (Kept only if it's a picture: a page saying "sign in to this Wi-Fi" would stay for good.) */
	gboolean ok = g_subprocess_wait_check_finish(G_SUBPROCESS(o), r, NULL) && gdk_pixbuf_get_file_info(f->part, NULL, NULL) &&
		      g_rename(f->part, f->file) == 0;
	if (!ok)
		g_unlink(f->part);
	GtkWidget *w = g_weak_ref_get(&f->w);
	if (w) {
		f->ready(w, ok ? f->file : NULL);
		g_object_unref(w);
	}
	g_weak_ref_clear(&f->w);
	g_free(f->file);
	g_free(f->part);
	g_free(f);
}

static void picture_for(GtkWidget *w, const char *what, void (*ready)(GtkWidget *w, const char *file))
{
	if (!g_str_has_prefix(what, "url:")) {
		ready(w, what);
		return;
	}
	g_auto(GStrv) a = g_strsplit(what + 4, "|", 2);
	if (g_file_test(a[1], G_FILE_TEST_IS_REGULAR)) {
		ready(w, a[1]);
		return;
	}
	static guint n;
	GSubprocess *p = NULL;
	g_autofree char *dir = g_path_get_dirname(a[1]), *part = g_strdup_printf("%s.%d-%u.part", a[1], (int)getpid(), n++);
	if (!g_getenv("G4_STORE_OFFLINE")) {
		g_mkdir_with_parents(dir, 0755);
		const char *argv[] = {"curl", "-fsSL", "--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "10",
				      "--max-time", "30", "--max-filesize", "4000000", "-o", part, a[0], NULL};
		p = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
	}
	if (!p) {
		ready(w, NULL);
		return;
	}
	Fetch *f = g_new0(Fetch, 1);
	g_weak_ref_init(&f->w, w);
	f->file = g_strdup(a[1]);
	f->part = g_steal_pointer(&part);
	f->ready = ready;
	g_subprocess_wait_check_async(p, NULL, on_fetched, f);
	g_object_unref(p);
}

/* The fetched ones no app shows any more (a new picture has a new name), and those cut short long ago. */
static void screens_tidy(GPtrArray *all)
{
	g_autofree char *dir = cache_path("store-screens");
	g_autoptr(GHashTable) used = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	for (guint i = 0; i < all->len; i++)
		for (char **s = ((App *)all->pdata[i])->screens; s && *s; s++)
			g_hash_table_add(used, g_compute_checksum_for_string(G_CHECKSUM_SHA1, *s, -1));
	GDir *d = g_dir_open(dir, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		g_autofree char *f = g_build_filename(dir, n, NULL);
		struct stat st;
		if (!g_hash_table_contains(used, n) && lstat(f, &st) == 0 && S_ISREG(st.st_mode) && time(NULL) - st.st_mtime > 86400)
			g_unlink(f);
	}
	if (d)
		g_dir_close(d);
}

/* -- One of them as large as the screen lets it: the arrow keys for the others, Escape back -- */

static struct {
	GtkWidget *win;
	GPtrArray *files;
	guint at;
	GdkPixbuf *pix;
} view;

static void view_show(int step)
{
	guint n = view.files->len;
	view.at = (view.at + n + step) % n;
	g_clear_object(&view.pix);
	view.pix = gdk_pixbuf_new_from_file(view.files->pdata[view.at], NULL);
	gtk_widget_queue_draw(view.win);
}

/* The arrows at the sides (when there's more than one), and the cross. */
#define VIEW_EDGE 64

static void view_disc(cairo_t *cr, double x, double y)
{
	cairo_arc(cr, x, y, 17, 0, 2 * G_PI);
	cairo_set_source_rgba(cr, 0, 0, 0, .55);
	cairo_fill_preserve(cr);
	cairo_set_source_rgba(cr, 1, 1, 1, .35);
	cairo_set_line_width(cr, 1);
	cairo_stroke(cr);
	cairo_set_source_rgb(cr, 1, 1, 1);
	cairo_set_line_width(cr, 2.4);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
}

static gboolean on_view_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	double wd = gtk_widget_get_allocated_width(w), ht = gtk_widget_get_allocated_height(w);
	cairo_set_source_rgb(cr, .07, .07, .08);
	cairo_paint(cr);
	if (view.pix) {
		double pw = gdk_pixbuf_get_width(view.pix), ph = gdk_pixbuf_get_height(view.pix), k = MIN(1, MIN(wd / pw, ht / ph));
		cairo_save(cr);
		cairo_translate(cr, floor((wd - pw * k) / 2), floor((ht - ph * k) / 2));
		cairo_scale(cr, k, k);
		gdk_cairo_set_source_pixbuf(cr, view.pix, 0, 0);
		cairo_paint(cr);
		cairo_restore(cr);
	}
	double m = floor(ht / 2);
	if (view.files->len > 1) {
		view_disc(cr, 32, m);
		cairo_move_to(cr, 35, m - 7); cairo_line_to(cr, 28, m); cairo_line_to(cr, 35, m + 7);
		cairo_stroke(cr);
		view_disc(cr, wd - 32, m);
		cairo_move_to(cr, wd - 35, m - 7); cairo_line_to(cr, wd - 28, m); cairo_line_to(cr, wd - 35, m + 7);
		cairo_stroke(cr);
		double x = wd / 2 - (view.files->len - 1) * 8;
		for (guint i = 0; i < view.files->len; i++) {
			cairo_arc(cr, x + i * 16, ht - 18, 4, 0, 2 * G_PI);
			cairo_set_source_rgba(cr, 0, 0, 0, .5);
			cairo_fill_preserve(cr);
			cairo_set_source_rgba(cr, 1, 1, 1, i == view.at ? 1 : .4);
			cairo_fill(cr);
		}
	}
	view_disc(cr, 32, 32);
	cairo_move_to(cr, 26, 26); cairo_line_to(cr, 38, 38); cairo_move_to(cr, 38, 26); cairo_line_to(cr, 26, 38);
	cairo_stroke(cr);
	return TRUE;
}

static gboolean on_view_click(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (e->type != GDK_BUTTON_PRESS || e->button != 1)
		return TRUE;
	gboolean more = view.files->len > 1;
	if (more && e->x < VIEW_EDGE && e->y > VIEW_EDGE)
		view_show(-1);
	else if (more && e->x > gtk_widget_get_allocated_width(w) - VIEW_EDGE)
		view_show(1);
	else
		gtk_widget_destroy(w);
	return TRUE;
}

static gboolean on_view_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)u;
	switch (e->keyval) {
	case GDK_KEY_Left: case GDK_KEY_Up: view_show(-1); return TRUE;
	case GDK_KEY_Right: case GDK_KEY_Down: view_show(1); return TRUE;
	case GDK_KEY_Escape: case GDK_KEY_space: case GDK_KEY_Return: case GDK_KEY_w: gtk_widget_destroy(w); return TRUE;
	}
	return FALSE;
}

static void on_view_gone(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	g_clear_object(&view.pix);
	g_clear_pointer(&view.files, g_ptr_array_unref);
	view.win = NULL;
}

static void view_open(GtkWidget *shot)
{
	if (view.win)
		return;
	view.files = g_ptr_array_new_with_free_func(g_free);
	view.at = 0;
	GList *all = gtk_container_get_children(GTK_CONTAINER(gtk_widget_get_parent(shot)));
	for (GList *l = all; l; l = l->next) {
		const char *f = g_object_get_data(l->data, "file");
		if (!f)
			continue;
		if (l->data == shot)
			view.at = view.files->len;
		g_ptr_array_add(view.files, g_strdup(f));
	}
	g_list_free(all);
	view.win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_window_set_title(GTK_WINDOW(view.win), "Screenshot");
	gtk_window_set_transient_for(GTK_WINDOW(view.win), GTK_WINDOW(win));
	gtk_window_set_modal(GTK_WINDOW(view.win), TRUE);
	gtk_window_set_decorated(GTK_WINDOW(view.win), FALSE);
	gtk_widget_set_app_paintable(view.win, TRUE);
	gtk_window_fullscreen(GTK_WINDOW(view.win));
	gtk_widget_add_events(view.win, GDK_BUTTON_PRESS_MASK | GDK_KEY_PRESS_MASK);
	g_signal_connect(view.win, "draw", G_CALLBACK(on_view_draw), NULL);
	g_signal_connect(view.win, "button-press-event", G_CALLBACK(on_view_click), NULL);
	g_signal_connect(view.win, "key-press-event", G_CALLBACK(on_view_key), NULL);
	g_signal_connect(view.win, "destroy", G_CALLBACK(on_view_gone), NULL);
	view_show(0);
	gtk_widget_show(view.win);
}

static gboolean on_shot_click(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (e->type != GDK_BUTTON_PRESS || e->button != 1 || !g_object_get_data(G_OBJECT(w), "file"))
		return FALSE;
	view_open(w);
	return TRUE;
}

static gboolean on_shot_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)u;
	if ((e->keyval != GDK_KEY_Return && e->keyval != GDK_KEY_space) || !g_object_get_data(G_OBJECT(w), "file"))
		return FALSE;
	view_open(w);
	return TRUE;
}

/* An app's page: its pictures' row, and the line instead of it when none can be had. */
#define SHOT_HEIGHT 290

static void on_shot(GtkWidget *d, const char *file)
{
	GdkPixbuf *p = file ? gdk_pixbuf_new_from_file_at_scale(file, -1, SHOT_HEIGHT, TRUE, NULL) : NULL;
	if (p) {
		g_object_set_data_full(G_OBJECT(d), "pixbuf", p, g_object_unref);
		g_object_set_data_full(G_OBJECT(d), "file", g_strdup(file), g_free);
		gtk_widget_set_size_request(d, gdk_pixbuf_get_width(p), gdk_pixbuf_get_height(p));
		gtk_widget_set_can_focus(d, TRUE);
		gtk_widget_queue_draw(d);
		return;
	}
	/* No empty box for it; and with none left, no empty row. */
	GtkWidget *row_box = gtk_widget_get_parent(d);
	gtk_widget_set_no_show_all(d, TRUE);
	gtk_widget_hide(d);
	int left = 0;
	GList *all = gtk_container_get_children(GTK_CONTAINER(row_box));
	for (GList *l = all; l; l = l->next)
		left += !gtk_widget_get_no_show_all(l->data);
	g_list_free(all);
	if (left)
		return;
	GtkWidget *sw = g_object_get_data(G_OBJECT(row_box), "row"), *note = g_object_get_data(G_OBJECT(row_box), "note");
	gtk_widget_set_no_show_all(sw, TRUE);
	gtk_widget_hide(sw);
	gtk_widget_set_no_show_all(note, FALSE);
	gtk_widget_show_all(note);
}

static void add(GtkWidget *w);

static void add_shots(App *a)
{
	g_autoptr(GPtrArray) shots = screens_of(a);
	if (!shots->len)
		return;
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL), *note = label("%s", "Its pictures can't be fetched just now.", "store-dim");
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
	gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(sw), SHOT_HEIGHT + 10);
	GtkWidget *row_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
	gtk_container_add(GTK_CONTAINER(sw), row_box);
	gtk_widget_set_no_show_all(note, TRUE);
	g_object_set_data(G_OBJECT(row_box), "row", sw);
	g_object_set_data(G_OBJECT(row_box), "note", note);
	add(sw);
	add(note);
	g_autoptr(GPtrArray) made = g_ptr_array_new();
	for (guint i = 0; i < shots->len; i++) {
		GtkWidget *d = gtk_drawing_area_new();
		gtk_widget_set_size_request(d, SHOT_HEIGHT * 4 / 3, SHOT_HEIGHT);
		gtk_widget_set_valign(d, GTK_ALIGN_START);
		gtk_widget_add_events(d, GDK_BUTTON_PRESS_MASK | GDK_KEY_PRESS_MASK);
		g_autofree char *name = g_strdup_printf("Screenshot %u of %u", i + 1, shots->len);
		atk_object_set_name(gtk_widget_get_accessible(d), name);
		g_signal_connect(d, "draw", G_CALLBACK(on_shot_draw), NULL);
		g_signal_connect(d, "button-press-event", G_CALLBACK(on_shot_click), NULL);
		g_signal_connect(d, "key-press-event", G_CALLBACK(on_shot_key), NULL);
		gtk_box_pack_start(GTK_BOX(row_box), d, FALSE, FALSE, 0);
		g_ptr_array_add(made, d);
	}
	for (guint i = 0; i < made->len; i++)
		picture_for(made->pdata[i], shots->pdata[i], on_shot);
}

/* ---- The big cards ---- */

static void banner_source(cairo_t *cr, App *a, double wd, double ht)
{
	g_auto(GStrv) c = g_strsplit(a->banner ? a->banner : "#24407a;#4f7fd0", ";", -1);
	cairo_pattern_t *p = cairo_pattern_create_linear(0, 0, wd, ht);
	guint n = g_strv_length(c);
	for (guint i = 0; i < n; i++) {
		GdkRGBA rgba;
		if (gdk_rgba_parse(&rgba, c[i]))
			cairo_pattern_add_color_stop_rgb(p, n > 1 ? (double)i / (n - 1) : 0, rgba.red, rgba.green, rgba.blue);
	}
	cairo_set_source(cr, p);
	cairo_pattern_destroy(p);
}

static void rounded(cairo_t *cr, double x, double y, double w, double h, double r)
{
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -G_PI / 2, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, G_PI / 2);
	cairo_arc(cr, x + r, y + h - r, r, G_PI / 2, G_PI);
	cairo_arc(cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path(cr);
}

/* The featured app's card: its colours, and its first screenshot leaning in at the right. */
static gboolean on_hero_draw(GtkWidget *w, cairo_t *cr, App *a)
{
	double wd = gtk_widget_get_allocated_width(w), ht = gtk_widget_get_allocated_height(w);
	rounded(cr, 0, 0, wd, ht, 12);
	cairo_save(cr);
	cairo_clip_preserve(cr);
	banner_source(cr, a, wd, ht);
	cairo_fill(cr);
	GdkPixbuf *p = g_object_get_data(G_OBJECT(w), "pixbuf");
	if (p) {
		double pw = gdk_pixbuf_get_width(p), ph = gdk_pixbuf_get_height(p), x = wd - pw * .82, y = ht - ph * .78;
		cairo_set_source_rgba(cr, 0, 0, 0, .25);
		rounded(cr, x - 2, y - 1, pw + 4, ph + 6, 9);
		cairo_fill(cr);
		rounded(cr, x, y, pw, ph, 8);
		cairo_clip(cr);
		gdk_cairo_set_source_pixbuf(cr, p, x, y);
		cairo_paint(cr);
	}
	cairo_restore(cr);
	return FALSE;
}

static void on_hero_picture(GtkWidget *bg, const char *file)
{
	GdkPixbuf *p = file ? gdk_pixbuf_new_from_file_at_scale(file, -1, 210, TRUE, NULL) : NULL;
	if (p) {
		g_object_set_data_full(G_OBJECT(bg), "pixbuf", p, g_object_unref);
		gtk_widget_queue_draw(bg);
	}
}

static GtkWidget *hero(App *a, const char *kicker)
{
	GtkWidget *o = gtk_overlay_new(), *bg = gtk_drawing_area_new();
	gtk_widget_set_size_request(bg, -1, 236);
	g_signal_connect(bg, "draw", G_CALLBACK(on_hero_draw), a);
	g_autoptr(GPtrArray) shots = screens_of(a);
	if (shots->len)
		picture_for(bg, shots->pdata[0], on_hero_picture);
	gtk_container_add(GTK_CONTAINER(o), bg);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_container_set_border_width(GTK_CONTAINER(box), 26);
	gtk_style_context_add_class(gtk_widget_get_style_context(box), "store-hero");
	gtk_widget_set_halign(box, GTK_ALIGN_START);
	gtk_box_pack_start(GTK_BOX(box), label("%s", kicker, "store-kicker"), FALSE, FALSE, 0);
	GtkWidget *title = label("%s", a->name, "store-hero-title");
	gtk_label_set_max_width_chars(GTK_LABEL(title), 22);
	gtk_box_pack_start(GTK_BOX(box), title, FALSE, FALSE, 0);
	GtkWidget *b = label("%s", a->blurb, NULL);
	gtk_label_set_max_width_chars(GTK_LABEL(b), 38);
	gtk_label_set_lines(GTK_LABEL(b), 4);
	gtk_label_set_ellipsize(GTK_LABEL(b), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
	GtkWidget *act_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_margin_top(act_row, 8);
	gtk_box_pack_start(GTK_BOX(act_row), action(a, TRUE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), act_row, FALSE, FALSE, 0);
	gtk_overlay_add_overlay(GTK_OVERLAY(o), box);
	return card_of(o, a);
}

/* A smaller card: a label, its name and line, and its icon large at the right. */
static GtkWidget *card(App *a, const char *kicker)
{
	GtkWidget *c = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
	gtk_style_context_add_class(gtk_widget_get_style_context(c), "store-card");
	GtkWidget *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_box_pack_start(GTK_BOX(words), label("%s", kicker, "store-kicker-dim"), FALSE, FALSE, 0);
	GtkWidget *name = label("%s", a->name, "store-card-title");
	gtk_box_pack_start(GTK_BOX(words), name, FALSE, FALSE, 0);
	GtkWidget *b = label("%s", a->blurb, "store-dim");
	gtk_label_set_max_width_chars(GTK_LABEL(b), 24);
	gtk_label_set_lines(GTK_LABEL(b), 3);
	gtk_label_set_ellipsize(GTK_LABEL(b), PANGO_ELLIPSIZE_END);
	gtk_box_pack_start(GTK_BOX(words), b, FALSE, FALSE, 0);
	GtkWidget *act_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_margin_top(act_row, 6);
	gtk_box_pack_start(GTK_BOX(act_row), action(a, FALSE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(words), act_row, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(c), words, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(c), icon(a, 96), FALSE, FALSE, 0);
	return card_of(c, a);
}

/* ---- The pages ---- */

/* PACKAGE, or PACKAGE#NAME (Neverball and Neverputt are one package). */
static App *find_app(const char *where)
{
	const char *hash = strchr(where, '#');
	g_autofree char *package = hash ? g_strndup(where, hash - where) : g_strdup(where);
	for (guint i = 0; hash && apps && i < apps->len; i++)
		if (!strcmp(((App *)apps->pdata[i])->package, package) && !strcmp(((App *)apps->pdata[i])->name, hash + 1))
			return apps->pdata[i];
	for (guint i = 0; apps && i < apps->len; i++)
		if (!strcmp(((App *)apps->pdata[i])->package, package))
			return apps->pdata[i];
	for (guint i = 0; everything && i < everything->len; i++)
		if (!strcmp(((App *)everything->pdata[i])->package, package))
			return everything->pdata[i];
	return NULL;
}

static int by_name(gconstpointer a, gconstpointer b)
{
	return g_utf8_collate((*(App *const *)a)->name, (*(App *const *)b)->name);
}

static void add(GtkWidget *w)
{
	gtk_box_pack_start(GTK_BOX(content), w, FALSE, FALSE, 0);
}

/* Discover's apps: the featured, G4 Linux's own and the games. */
static void discover_lists(GPtrArray *featured, GPtrArray *own, GPtrArray *games)
{
	for (guint i = 0; i < apps->len; i++) {
		App *a = apps->pdata[i];
		if (a->featured)
			g_ptr_array_add(featured, a);
		else if (g_str_has_prefix(a->package, "g4linux/"))
			g_ptr_array_add(own, a);
		if (!a->featured && g_str_has_prefix(a->package, "games-"))
			g_ptr_array_add(games, a);
	}
}

/* Made for the G4: the light and quick ones G4 Linux's team chose. */
static void made_for_g4(GPtrArray *made)
{
	static const char *chosen[] = {"Browser", "Music", "Videos", "Pictures", "Photos", "Text", "Calendar", "Notes",
				       "Voice Memos"};
	for (guint c = 0; c < G_N_ELEMENTS(chosen); c++)
		for (guint i = 0; i < apps->len; i++)
			if (!strcmp(((App *)apps->pdata[i])->name, chosen[c]))
				g_ptr_array_add(made, apps->pdata[i]);
}

/* Discover's rows under the cards: built once the cards are on the screen, so a G4
 * shows the page sooner (they're most of its widgets). */
static gboolean discover_rest(gpointer gen)
{
	if (GPOINTER_TO_UINT(gen) != page_gen || !page || strcmp(page, "discover"))
		return G_SOURCE_REMOVE;         /* (another page since) */
	rest_due = FALSE;
	g_autoptr(GPtrArray) featured = g_ptr_array_new(), made = g_ptr_array_new(), own = g_ptr_array_new(),
			     games = g_ptr_array_new();
	discover_lists(featured, own, games);
	made_for_g4(made);
	GtkWidget *rows[6];
	rows[0] = heading("Made for the G4", "made");
	rows[1] = grid(made, 6);
	g_ptr_array_sort(own, by_name);
	rows[2] = heading("G4 Linux's Own Apps", "own");
	rows[3] = grid(own, 6);
	rows[4] = heading("Games We Love", "cat:Games");
	rows[5] = grid(games, 6);
	for (int i = 0; i < 6; i++) {
		add(rows[i]);
		gtk_widget_show_all(rows[i]);
	}
	put_back();
	if (g_getenv("G4_STORE_TIMING") && started)
		g_printerr("g4-store: Discover's rows %.0f ms after starting\n", (g_get_monotonic_time() - started) / 1000.0);
	return G_SOURCE_REMOVE;
}

static gboolean search_rest(gpointer gen);

static gboolean on_drawn_rest(GtkWidget *w, cairo_t *cr, gpointer gen)
{
	(void)cr;
	g_signal_handler_disconnect(w, rest_hook);
	rest_hook = 0;
	g_idle_add(page && !strcmp(page, "search") ? search_rest : discover_rest, gen);
	return FALSE;
}

/* The rest of this page comes once what's there of it has been drawn. */
static void rest_later(void)
{
	if (rest_hook)
		g_signal_handler_disconnect(win, rest_hook);
	rest_hook = g_signal_connect_after(win, "draw", G_CALLBACK(on_drawn_rest), GUINT_TO_POINTER(page_gen));
	rest_due = TRUE;
}

static void discover_page(void)
{
	g_autoptr(GPtrArray) featured = g_ptr_array_new(), own = g_ptr_array_new(), games = g_ptr_array_new();
	discover_lists(featured, own, games);
	if (featured->len)
		add(hero(featured->pdata[0], "FEATURED"));
	/* Two more beside each other: the next featured, else G4 Linux's own. */
	GtkWidget *pair = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
	gtk_box_set_homogeneous(GTK_BOX(pair), TRUE);
	guint n = 0;
	for (guint i = 1; i < featured->len && n < 2; i++, n++)
		gtk_box_pack_start(GTK_BOX(pair), card(featured->pdata[i], "FEATURED APP"), TRUE, TRUE, 0);
	static const char *ours[] = {"Calendar", "Notes", "Pictures", "Music"};
	for (guint o = 0; o < G_N_ELEMENTS(ours) && n < 2; o++)
		for (guint i = 0; i < own->len && n < 2; i++)
			if (!strcmp(((App *)own->pdata[i])->name, ours[o])) {
				gtk_box_pack_start(GTK_BOX(pair), card(own->pdata[i], "G4 LINUX'S OWN"), TRUE, TRUE, 0);
				n++;
			}
	if (n)
		add(pair);
	rest_later();
}

static const char *group_title(const char *g)
{
	return !strcmp(g, "create") ? "Create" : !strcmp(g, "work") ? "Work" : !strcmp(g, "play") ? "Play" :
	       !strcmp(g, "develop") ? "Develop" : !strcmp(g, "made") ? "Made for the G4" : "G4 Linux's Own Apps";
}

static const char *group_words(const char *g)
{
	return !strcmp(g, "create") ? "Pictures, writing and recordings." :
	       !strcmp(g, "work") ? "Get things done: mail and the web, documents, calendars and files." :
	       !strcmp(g, "play") ? "Games, music, films and radio." :
	       !strcmp(g, "develop") ? "Write programs on your Mac." :
	       !strcmp(g, "made") ? "Light and quick on any G4." : "Made by G4 Linux, for the G4.";
}

/* What kind of game it is, from its package: 61 of them in one list is no way to choose. */
static const char *genre_of(App *a)
{
	static const struct { const char *prefix, *genre; } genres[] = {
		{"games-puzzle/", "Puzzles"}, {"games-board/", "Board and Card Games"}, {"games-arcade/", "Arcade"},
		{"games-action/", "Action"}, {"games-fps/", "Action"}, {"games-sports/", "Action"},
		{"games-rpg/", "Adventures and Role-Playing"}, {"games-roguelike/", "Adventures and Role-Playing"},
		{"games-engines/", "Adventures and Role-Playing"},
		{"games-strategy/", "Strategy and Building"}, {"games-simulation/", "Strategy and Building"},
		{"games-emulation/", "Consoles and Classic Computers"}, {"app-emulation/", "Consoles and Classic Computers"},
		{"g4linux/play", "Consoles and Classic Computers"},
	};
	for (guint i = 0; i < G_N_ELEMENTS(genres); i++)
		if (g_str_has_prefix(a->package, genres[i].prefix))
			return genres[i].genre;
	return NULL;
}

/* LIST by name: the games by their kind, under headings, what isn't a game first. */
static void add_list(GPtrArray *list)
{
	static const char *order[] = {NULL, "Arcade", "Action", "Puzzles", "Board and Card Games", "Adventures and Role-Playing",
				      "Strategy and Building", "Consoles and Classic Computers"};
	g_ptr_array_sort(list, by_name);
	for (guint g = 0; g < G_N_ELEMENTS(order); g++) {
		g_autoptr(GPtrArray) some = g_ptr_array_new();
		for (guint i = 0; i < list->len; i++)
			if (genre_of(list->pdata[i]) == order[g] || !g_strcmp0(genre_of(list->pdata[i]), order[g]))
				g_ptr_array_add(some, list->pdata[i]);
		if (!some->len)
			continue;
		if (order[g])
			add(heading(order[g], NULL));
		add(grid(some, 0));
	}
}

static void on_back(GtkButton *b, gpointer u);

static void add_back(void)
{
	GtkWidget *back = gtk_button_new_with_label("‹ Back");
	gtk_style_context_add_class(gtk_widget_get_style_context(back), "store-link");
	gtk_widget_set_halign(back, GTK_ALIGN_START);
	g_signal_connect(back, "clicked", G_CALLBACK(on_back), NULL);
	add(back);
}

static void group_page(const char *g)
{
	gboolean made = !strcmp(g, "made"), own = !strcmp(g, "own");
	if (made || own)
		add_back();
	add(page_title(group_title(g), group_words(g)));
	g_autoptr(GPtrArray) list = g_ptr_array_new();
	if (made)
		made_for_g4(list);
	for (guint i = 0; i < apps->len && !made; i++) {
		App *a = apps->pdata[i];
		if (own ? g_str_has_prefix(a->package, "g4linux/") && !a->featured : !strcmp(group_of(a), g))
			g_ptr_array_add(list, a);
	}
	add_list(list);
}

static void on_category(GtkButton *b, gpointer name)
{
	(void)b;
	g_autofree char *where = g_strconcat("cat:", (const char *)name, NULL);
	go(where);
}

static void categories_page(void)
{
	add(page_title("Categories", NULL));
	GtkWidget *f = gtk_flow_box_new();
	gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(f), GTK_SELECTION_NONE);
	gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(f), TRUE);
	gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(f), 3);
	gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(f), 3);
	gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(f), 14);
	gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(f), 14);
	static const struct { const char *name, *icon; } icons[] = {
		{"Music and Video", "applications-multimedia"}, {"Internet", "applications-internet"},
		{"Writing and Pictures", "applications-office"}, {"Games", "applications-games"},
		{"System", "applications-system"},
	};
	for (char **c = categories; c && *c; c++) {
		GtkWidget *b = gtk_button_new(), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
		gtk_style_context_add_class(gtk_widget_get_style_context(b), "store-tile");
		const char *icon_name = "applications-other";
		for (guint i = 0; i < G_N_ELEMENTS(icons); i++)
			if (!strcmp(icons[i].name, *c))
				icon_name = icons[i].icon;
		GtkWidget *im = gtk_image_new_from_icon_name(icon_name, GTK_ICON_SIZE_DIALOG);
		gtk_image_set_pixel_size(GTK_IMAGE(im), 48);
		gtk_box_pack_start(GTK_BOX(box), im, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(box), gtk_label_new(*c), FALSE, FALSE, 0);
		gtk_container_add(GTK_CONTAINER(b), box);
		g_signal_connect_data(b, "clicked", G_CALLBACK(on_category), g_strdup(*c), free_closure_data, 0);
		gtk_flow_box_insert(GTK_FLOW_BOX(f), b, -1);
	}
	add(f);
}

static void category_page(const char *c)
{
	add_back();
	add(page_title(c, NULL));
	g_autoptr(GPtrArray) list = g_ptr_array_new();
	for (guint i = 0; i < apps->len; i++) {
		App *a = apps->pdata[i];
		if (a->category && !strcmp(a->category, c))
			g_ptr_array_add(list, a);
	}
	add_list(list);
}

/* What Software Update last found (System Settings keeps it): "available", "current"... */
static char *update_found(char **says, gint64 *checked)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *f = cache_path("software-update");
	if (!g_key_file_load_from_file(k, f, G_KEY_FILE_NONE, NULL))
		return NULL;
	if (says)
		*says = g_key_file_get_string(k, "Check", "says", NULL);
	if (checked)
		*checked = g_key_file_get_int64(k, "Check", "checked", NULL);
	return g_key_file_get_string(k, "Check", "state", NULL);
}

static void on_check_updates(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	open_software_update();
}

static void updates_page(void)
{
	add(page_title("Updates", NULL));
	/* Software Update, first: what it last found. */
	g_autofree char *says = NULL;
	gint64 checked = 0;
	g_autofree char *state = update_found(&says, &checked);
	gboolean available = state && !strcmp(state, "available");
	GtkWidget *su = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
	gtk_style_context_add_class(gtk_widget_get_style_context(su), "store-card");
	/* (g4-update's own gear comes with the Mac Look; else the theme's.) */
	GtkWidget *im = gtk_image_new_from_icon_name(
		gtk_icon_theme_has_icon(gtk_icon_theme_get_default(), "g4-update") ? "g4-update" : "system-software-update",
		GTK_ICON_SIZE_DIALOG);
	gtk_image_set_pixel_size(GTK_IMAGE(im), 64);
	gtk_box_pack_start(GTK_BOX(su), im, FALSE, FALSE, 0);
	GtkWidget *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
	gtk_widget_set_valign(words, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(words), label("%s", available ? "An update is available for your Mac" :
					       state && !strcmp(state, "current") ? "Your Mac is up to date" :
					       "Software Update", "store-card-title"), FALSE, FALSE, 0);
	g_autofree char *line = NULL;
	if (available && says && *says)
		line = g_strdup_printf("%s Updates for G4 Linux and every app come together.", says);
	else if (state && !strcmp(state, "current"))
		line = g_strdup("Updates for G4 Linux and every app come together, with Software Update.");
	else
		line = g_strdup("Updates for G4 Linux and every app come together: Software Update looks for them.");
	gtk_box_pack_start(GTK_BOX(words), label("%s", line, "store-dim"), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(su), words, TRUE, TRUE, 0);
	GtkWidget *b = pill(available ? "UPDATE" : "CHECK", G_CALLBACK(on_check_updates), NULL, FALSE);
	gtk_box_pack_end(GTK_BOX(su), b, FALSE, FALSE, 0);
	add(su);
	/* Apps that have newer versions (they come with it), then the rest installed. */
	g_autoptr(GPtrArray) newer = g_ptr_array_new(), rest = g_ptr_array_new();
	for (guint i = 0; i < apps->len; i++) {
		App *a = apps->pdata[i];
		if (installed(a->package))
			g_ptr_array_add(has_update(a) ? newer : rest, a);
	}
	if (newer->len) {
		add(heading("Updates for Your Apps", NULL));
		add(grid(newer, 0));
	}
	g_ptr_array_sort(rest, by_name);
	add(heading("Installed", NULL));
	if (rest->len)
		add(grid(rest, 0));
	else if (!newer->len)
		add(label("%s", "Apps you get from the App Store are listed here.", "store-dim"));
}

/* How well TEXT holds WORD: a whole word, the start of one, in the middle of one (words of
 * four letters or more), or not at all (0). */
static int holds(const char *text, const char *word, int whole, int start, int middle)
{
	int best = 0;
	gsize n = strlen(word);
	for (const char *p = text; p && (p = strstr(p, word)); p++) {
		gboolean begins = p == text || !(g_ascii_isalnum(p[-1]) || (guchar)p[-1] >= 0x80);
		gboolean ends = !p[n] || !(g_ascii_isalnum(p[n]) || (guchar)p[n] >= 0x80) || (p[n] == 's' && !g_ascii_isalnum(p[n + 1]));
		best = MAX(best, begins ? (ends ? whole : start) : n >= 4 ? middle : 0);
	}
	return best;
}

typedef struct {
	App *a;
	int score, words;           /* (words: how many of those looked for it has) */
	int last;                   /* (off the shelves: 0 for a program, 1 for one that's here already, 2 for the rest) */
} Found;

/* Its name counts most, then what people call such a thing (store.conf's keywords), its shelf,
 * and its line. */
static Found look(App *a, char **words)
{
	Found f = {a, 0, 0, 0};
	if (!a->looked) {           /* (kept: each letter typed looks at a thousand packages) */
		g_autofree char *shelf = a->curated ? g_strdup_printf("%s %s %s", a->category ? a->category : "", group_title(group_of(a)),
								      genre_of(a) ? genre_of(a) : "") : g_strdup("");
		a->looked = g_new0(char *, 6);
		a->looked[0] = g_utf8_strdown(a->name, -1);
		a->looked[1] = g_utf8_strdown(a->keywords ? a->keywords : "", -1);
		a->looked[2] = g_utf8_strdown(shelf, -1);
		a->looked[3] = g_utf8_strdown(a->blurb ? a->blurb : "", -1);
		a->looked[4] = g_utf8_strdown(a->package, -1);
	}
	const char *name = a->looked[0], *key = a->looked[1], *where = a->looked[2], *line = a->looked[3], *pkg = a->looked[4];
	for (char **w = words; *w; w++) {
		int s = MAX(holds(name, *w, 100, 70, 30), holds(key, *w, 60, 40, 0));
		s = MAX(s, MAX(holds(where, *w, 25, 20, 0), holds(line, *w, 25, 12, 4)));
		s = MAX(s, holds(pkg, *w, 20, 10, 5));
		if (!s)
			continue;
		if (g_str_has_prefix(name, *w))
			s += 25;
		f.score += s;
		f.words++;
	}
	return f;
}

static int best_first(gconstpointer pa, gconstpointer pb)
{
	const Found *a = pa, *b = pb;
	return a->last != b->last ? a->last - b->last : a->words != b->words ? b->words - a->words : a->score != b->score ? b->score - a->score : g_utf8_collate(a->a->name, b->a->name);
}

/* What was typed as words to look for: small ones left out, "games" as "game". */
static char **words_of(const char *typed)
{
	static const char *small[] = {"a", "an", "and", "app", "apps", "for", "in", "of", "on", "or", "program", "software", "the", "to", "with"};
	g_autofree char *q = g_utf8_strdown(typed, -1);
	g_auto(GStrv) all = g_strsplit_set(q, " \t,", -1);
	GPtrArray *keep = g_ptr_array_new(), *any = g_ptr_array_new_with_free_func(g_free);
	for (char **w = all; *w; w++) {
		if (!**w)
			continue;
		g_ptr_array_add(any, g_strdup(*w));
		gboolean skip = FALSE;
		for (guint i = 0; i < G_N_ELEMENTS(small) && !skip; i++)
			skip = !strcmp(*w, small[i]);
		if (skip)
			continue;
		gsize n = strlen(*w);
		g_ptr_array_add(keep, n > 3 && (*w)[n - 1] == 's' && (*w)[n - 2] != 's' ? g_strndup(*w, n - 1) : g_strdup(*w));
	}
	if (!keep->len)             /* (only small words: those, then) */
		for (guint i = 0; i < any->len; i++)
			g_ptr_array_add(keep, g_strdup(any->pdata[i]));
	g_ptr_array_unref(any);
	g_ptr_array_add(keep, NULL);
	return (char **)g_ptr_array_free(keep, FALSE);
}

/* The first rows of a search are there at once, and only a few: a row's words are laid out several times. The rest of the shelves', then the other packages under
 * them, come a few at a time, with whatever is typed in between: a row takes a G4 several milliseconds. */
#define FIRST_ROWS 6
#define NEXT_ROWS 2

static gboolean search_rest(gpointer gen)
{
	if (GPOINTER_TO_UINT(gen) != page_gen || !rest_found)
		return G_SOURCE_REMOVE;         /* (another page since) */
	GPtrArray *from = rest_shelf->len ? rest_shelf : rest_found;
	if (from == rest_found && from->len && (!rest_grid || !g_object_get_data(G_OBJECT(rest_grid), "more"))) {
		GtkWidget *h = heading("More Packages", NULL);
		GtkWidget *l = label("%s", "Also ready-made for this Mac in G4 Linux's repository. We haven't chosen or tried these. "
					   "Many are for the Terminal, or for other apps to use.", "store-dim");
		rest_grid = grid(rest_shelf, 0);
		g_object_set_data(G_OBJECT(rest_grid), "more", rest_grid);
		add(h);
		add(l);
		add(rest_grid);
		gtk_widget_show_all(h);
		gtk_widget_show(l);
		gtk_widget_show(rest_grid);
	}
	guint n = MIN(from->len, NEXT_ROWS);
	for (guint i = 0; i < n; i++) {
		GtkWidget *r = row(from->pdata[i]);
		gtk_flow_box_insert(GTK_FLOW_BOX(rest_grid), r, -1);
		gtk_widget_show_all(gtk_widget_get_parent(r));
	}
	if (n)
		g_ptr_array_remove_range(from, 0, n);
	rest_due = rest_shelf->len || rest_found->len;
	put_back();
	return rest_due ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static void search_page(void)
{
	const char *typed = gtk_entry_get_text(GTK_ENTRY(search));
	g_auto(GStrv) words = words_of(typed);
	int n = g_strv_length(words);
	g_clear_pointer(&first_found, g_free);
	g_autofree char *title = g_strdup_printf("Results for “%s”", typed);
	add(page_title(title, NULL));
	if (!n)
		return;
	g_autoptr(GArray) found = g_array_new(FALSE, FALSE, sizeof(Found)), others = g_array_new(FALSE, FALSE, sizeof(Found));
	for (guint i = 0; i < apps->len; i++) {
		Found f = look(apps->pdata[i], words);
		if (f.words)
			g_array_append_val(found, f);
	}
	g_array_sort(found, best_first);
	/* Those with every word; if there are none, those that come closest. */
	GPtrArray *list = rest_shelf = g_ptr_array_new(), *more = rest_found = g_ptr_array_new();
	int most = found->len ? g_array_index(found, Found, 0).words : 0;
	for (guint i = 0; i < found->len && g_array_index(found, Found, i).words == most; i++)
		g_ptr_array_add(list, g_array_index(found, Found, i).a);
	/* Then everything else in the repository: programs first; libraries and parts of the system
	 * last, and only by their names (what they're for would bring in dozens). */
	g_autoptr(GHashTable) shelved = g_hash_table_new(g_str_hash, g_str_equal);
	for (guint i = 0; i < apps->len; i++)
		g_hash_table_add(shelved, ((App *)apps->pdata[i])->package);
	for (guint i = 0; everything && i < everything->len; i++) {
		App *a = everything->pdata[i];
		if (g_hash_table_contains(shelved, a->package) || g_hash_table_contains(withheld, a->package))
			continue;
		Found f = look(a, words);
		if (f.words != n)
			continue;
		if (index_says) {
			f.last = !a->program ? 2 : installed(a->package) ? 1 : 0;
			gboolean named = TRUE;
			for (char **w = words; f.last == 2 && *w; w++)
				named &= strstr(a->looked[0], *w) != NULL;
			if (!named)
				continue;
		}
		g_array_append_val(others, f);
	}
	g_array_sort(others, best_first);
	for (guint i = 0; i < others->len && i < 40; i++)
		g_ptr_array_add(more, g_array_index(others, Found, i).a);
	if (list->len) {
		App *a = list->pdata[0];
		first_found = g_strconcat("app:", a->package, "#", a->name, NULL);
		if (most < n)
			add(label("%s", "Nothing has all of those words. These come closest:", "store-dim"));
		rest_grid = grid(list, FIRST_ROWS);
		add(rest_grid);
	}
	if (more->len) {
		if (!first_found)
			first_found = g_strconcat("app:", ((App *)more->pdata[0])->package, NULL);
	}
	if (!list->len && !more->len)
		add(label("%s", everything_done ? "Nothing found. Try another word for it, or look through Categories."
						: "Looking through G4 Linux's repository…", "store-dim"));
	if (list->len)
		g_ptr_array_remove_range(list, 0, MIN(list->len, FIRST_ROWS));
	if (list->len > 40 - FIRST_ROWS)
		g_ptr_array_set_size(list, 40 - FIRST_ROWS);
	if (list->len || more->len)
		rest_later();
}

/* Where it comes from: G4 Linux's own, or the project that makes it (its homepage, from
 * the repository's metadata). */
static char *made_by(App *a, char **license)
{
	if (g_str_has_prefix(a->package, "g4linux/"))
		return g_strdup("Built by G4 Linux");
	Info *i = info_of(a->package);
	const char *repos = g_getenv("G4_STORE_REPOS");
	char *home = NULL;
	if (i && i->version) {
		const char *names[] = {"gentoo", "g4linux"};
		for (guint r = 0; r < 2 && !home; r++) {
			g_autofree char *f = g_strdup_printf("%s/%s/metadata/md5-cache/%s-%s", repos && *repos ? repos : "/var/db/repos",
							     names[r], a->package, i->version);
			g_autofree char *text = NULL;
			if (!g_file_get_contents(f, &text, NULL, NULL))
				continue;
			g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
			for (char **l = lines; *l; l++) {
				if (g_str_has_prefix(*l, "HOMEPAGE=")) {
					g_auto(GStrv) urls = g_strsplit(*l + 9, " ", 2);
					home = g_strdup(urls[0]);
				} else if (g_str_has_prefix(*l, "LICENSE=") && license && !*license) {
					*license = g_strdup(*l + 8);
				}
			}
		}
	}
	if (home) {
		/* Just the site: "https://www.videolan.org/vlc/" is videolan.org. */
		g_autofree char *h = home;
		const char *s = strstr(h, "://");
		s = s ? s + 3 : h;
		if (g_str_has_prefix(s, "www."))
			s += 4;
		g_autofree char *site = g_strndup(s, strcspn(s, "/"));
		return g_strdup_printf("From %s, built for the G4 by G4 Linux", site);
	}
	return g_strdup("From the Gentoo project, built for the G4 by G4 Linux");
}

static void info_row(GtkWidget *grid_w, int row_i, const char *what, const char *value)
{
	GtkWidget *k = label("%s", what, "store-dim"), *v = label("%s", value, NULL);
	gtk_label_set_selectable(GTK_LABEL(v), TRUE);
	gtk_grid_attach(GTK_GRID(grid_w), k, 0, row_i, 1, 1);
	gtk_grid_attach(GTK_GRID(grid_w), v, 1, row_i, 1, 1);
}

static void go_to(const char *where);

static void on_back(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	const char *to = g_str_has_prefix(page, "app:") ? before_app : g_str_has_prefix(page, "cat:") ? "categories" : "discover";
	g_autofree char *where = g_strdup(to ? to : "discover");
	double *at = places ? g_hash_table_lookup(places, where) : NULL;
	put_at = at ? *at : 0;
	go_to(where);
}

static void app_page(const char *package)
{
	App *a = find_app(package);
	add_back();
	if (!a) {
		add(label("%s", "This app isn't in the App Store now.", "store-dim"));
		return;
	}
	char *license = NULL;
	g_autofree char *by = made_by(a, &license);
	Info *i = info_of(a->package);
	if (i && i->license && !license)
		license = g_strdup(i->license);
	/* Its icon, name, line and button. */
	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 22);
	gtk_box_pack_start(GTK_BOX(top), icon(a, 128), FALSE, FALSE, 0);
	GtkWidget *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
	gtk_widget_set_valign(words, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(words), label("%s", a->name, "store-h1"), FALSE, FALSE, 0);
	GtkWidget *blurb = label("%s", a->blurb, "store-lead");
	gtk_label_set_max_width_chars(GTK_LABEL(blurb), 50);
	gtk_box_pack_start(GTK_BOX(words), blurb, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(words), label("%s", by, "store-dim"), FALSE, FALSE, 0);
	if (!a->curated && !g_str_has_prefix(a->package, "g4linux/"))
		gtk_box_pack_start(GTK_BOX(words), label("%s", "Not one of the App Store's own choices: we haven't tried it.", "store-dim"), FALSE, FALSE, 0);
	GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_margin_top(buttons, 8);
	gtk_widget_set_size_request(buttons, -1, 32);     /* (its ring is taller than GET: the page stays still) */
	gtk_box_pack_start(GTK_BOX(buttons), action(a, FALSE), FALSE, FALSE, 0);
	const char *said = NULL;
	if (installed(a->package) && !core(a->package) && !busy_with(a, &said)) {
		GtkWidget *r = gtk_button_new_with_label("Remove…");
		gtk_style_context_add_class(gtk_widget_get_style_context(r), "store-link");
		g_signal_connect(r, "clicked", G_CALLBACK(on_remove), a);
		gtk_box_pack_start(GTK_BOX(buttons), r, FALSE, FALSE, 0);
	}
	if (busy_with(a, &said) && said) {
		GtkWidget *l = label("%s", said, "store-dim");
		gtk_box_pack_start(GTK_BOX(buttons), l, FALSE, FALSE, 0);
		if (job.app && !strcmp(job.app->package, a->package)) {
			page_status = l;
			g_object_add_weak_pointer(G_OBJECT(l), (gpointer *)&page_status);
		}
	}
	gtk_box_pack_start(GTK_BOX(words), buttons, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), words, TRUE, TRUE, 0);
	add(top);
	add_shots(a);
	/* Information: who made it, its size, its version and so on. */
	add(heading("Information", NULL));
	GtkWidget *g = gtk_grid_new();
	gtk_grid_set_column_spacing(GTK_GRID(g), 24);
	gtk_grid_set_row_spacing(GTK_GRID(g), 6);
	int r = 0;
	info_row(g, r++, "Made by", g_str_has_prefix(a->package, "g4linux/") ? "G4 Linux" : by + strlen("From "));
	if (a->category)
		info_row(g, r++, "Category", a->category);
	int others;
	gint64 down = download_of(a->package, &others);
	if (down > 0) {
		g_autofree char *size = g_format_size(down), *own = g_format_size(MAX(i->size, 0)), *all = NULL;
		all = others > 0 && !installed(a->package)
			      ? g_strdup_printf("%s to download: %s for %s, and %d more %s it needs", size, own, a->name, others,
						others == 1 ? "package" : "packages")
			      : g_strdup_printf("%s to download", own);
		info_row(g, r++, "Size", all);
	}
	g_autofree char *mine = installed_version(a->package);
	if (i && i->version) {
		g_autofree char *v = mine && vercmp(i->version, mine) > 0 ? g_strdup_printf("%s (this Mac has %s)", i->version, mine)
								     : g_strdup(i->version);
		info_row(g, r++, "Version", v);
	} else if (mine) {
		info_row(g, r++, "Version", mine);
	}
	if (license)
		info_row(g, r++, "Licence", license);
	info_row(g, r++, "Package", a->package);
	add(g);
	g_free(license);
}

/* The page where it was (or, by Back, where it was left), once it's long enough: laid
 * out, and not yet drawn. */
static gboolean on_put_back(gpointer gen)
{
	if (GPOINTER_TO_UINT(gen) == page_gen) {
		GtkAdjustment *v = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
		if (gtk_adjustment_get_upper(v) - gtk_adjustment_get_page_size(v) >= put_at || !rest_due) {
			gtk_adjustment_set_value(v, put_at);
			put_at = 0;
		}
	}
	return G_SOURCE_REMOVE;
}

static void put_back(void)
{
	if (put_at > 0)
		g_idle_add_full(GDK_PRIORITY_REDRAW - 5, on_put_back, GUINT_TO_POINTER(page_gen), NULL);
}

static void show_page(void)
{
	page_gen++;
	if (put_at <= 0)
		put_at = gtk_adjustment_get_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller)));
	read_installed();
	GList *kids = gtk_container_get_children(GTK_CONTAINER(content));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	g_clear_pointer(&apps_shown, g_ptr_array_unref);
	g_clear_pointer(&everything_shown, g_ptr_array_unref);
	g_clear_pointer(&rest_shelf, g_ptr_array_unref);
	g_clear_pointer(&rest_found, g_ptr_array_unref);
	rest_grid = NULL;
	rest_due = FALSE;
	if (!strcmp(page, "discover"))
		discover_page();
	else if (!strcmp(page, "categories"))
		categories_page();
	else if (!strcmp(page, "updates"))
		updates_page();
	else if (!strcmp(page, "search"))
		search_page();
	else if (g_str_has_prefix(page, "cat:"))
		category_page(page + 4);
	else if (g_str_has_prefix(page, "app:"))
		app_page(page + 4);
	else
		group_page(page);
	gtk_widget_show_all(content);
	put_back();
	/* The Updates row's count: what Software Update last found. */
	g_autofree char *state = update_found(NULL, NULL);
	gtk_widget_set_visible(updates_badge, state && !strcmp(state, "available"));
}

/* ---- What is installing (along the bottom) ---- */

static gboolean act_pulse(gpointer u)
{
	(void)u;
	gtk_progress_bar_pulse(GTK_PROGRESS_BAR(act.bar));
	return G_SOURCE_CONTINUE;
}

static void show_activity(void)
{
	if (!act.revealer)
		return;
	GList *kids = gtk_container_get_children(GTK_CONTAINER(act.icon_box));
	gboolean same = job.app && g_object_get_data(G_OBJECT(act.icon_box), "package") &&
			!strcmp(g_object_get_data(G_OBJECT(act.icon_box), "package"), job.app->package);
	if (!same) {      /* its icon draws from the job's own copy: gone with the job */
		for (GList *k = kids; k; k = k->next)
			gtk_widget_destroy(k->data);
		g_object_set_data_full(G_OBJECT(act.icon_box), "package", job.app ? g_strdup(job.app->package) : NULL, g_free);
		if (job.app) {
			GtkWidget *i = icon(job.app, 32);
			gtk_widget_show(i);
			gtk_box_pack_start(GTK_BOX(act.icon_box), i, FALSE, FALSE, 0);
		}
	}
	g_list_free(kids);
	gtk_revealer_set_reveal_child(GTK_REVEALER(act.revealer), job.app != NULL);
	if (!job.app) {
		if (act.pulse)
			g_source_remove(act.pulse), act.pulse = 0;
		return;
	}
	g_autofree char *title = g_markup_printf_escaped(job.removing ? "<b>Removing %s</b>" : "<b>Installing %s</b>", job.app->name);
	gtk_label_set_markup(GTK_LABEL(act.name), title);
	gtk_label_set_text(GTK_LABEL(act.status), job.line ? job.line : "");
	if (page_status)
		gtk_label_set_text(GTK_LABEL(page_status), job.line ? job.line : "");
	gtk_widget_set_visible(act.stop, !job.removing);
	gtk_widget_set_sensitive(act.stop, !job.stopping);
	if (job.fraction >= 0) {
		if (act.pulse)
			g_source_remove(act.pulse), act.pulse = 0;
		gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(act.bar), job.fraction);
	} else if (!act.pulse) {
		act.pulse = g_timeout_add(150, act_pulse, NULL);
	}
	/* Whatever waits its turn. */
	GString *next = g_string_new(NULL);
	guint n = g_queue_get_length(&waiting), i = 0;
	for (GList *l = waiting.head; l; l = l->next, i++) {
		App *w = l->data;
		if (i == 3) {
			g_string_append_printf(next, " and %u more", n - 3);
			break;
		}
		if (i)
			g_string_append(next, i == n - 1 ? " and " : ", ");
		g_string_append(next, w->name);
	}
	if (n)
		g_string_prepend(next, "Then: ");
	gtk_label_set_text(GTK_LABEL(act.next), next->str);
	gtk_widget_set_visible(act.next, n > 0);
	g_string_free(next, TRUE);
}

static void on_act_stop(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	if (job.app)
		stop(job.app->package);
}

static GtkWidget *activity_bar(void)
{
	act.revealer = gtk_revealer_new();
	gtk_revealer_set_transition_type(GTK_REVEALER(act.revealer), GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
	gtk_revealer_set_transition_duration(GTK_REVEALER(act.revealer), 180);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_style_context_add_class(gtk_widget_get_style_context(box), "store-activity");
	act.icon_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_valign(act.icon_box, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(box), act.icon_box, FALSE, FALSE, 0);
	GtkWidget *words = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_valign(words, GTK_ALIGN_CENTER);
	act.name = gtk_label_new(NULL);
	act.status = gtk_label_new(NULL);
	act.next = gtk_label_new(NULL);
	GtkWidget *labels[] = {act.name, act.status, act.next};
	for (guint i = 0; i < G_N_ELEMENTS(labels); i++) {
		gtk_label_set_xalign(GTK_LABEL(labels[i]), 0);
		gtk_label_set_ellipsize(GTK_LABEL(labels[i]), PANGO_ELLIPSIZE_END);
	}
	gtk_style_context_add_class(gtk_widget_get_style_context(act.status), "store-dim");
	gtk_style_context_add_class(gtk_widget_get_style_context(act.next), "store-dim");
	gtk_widget_set_no_show_all(act.next, TRUE);
	act.bar = gtk_progress_bar_new();
	gtk_progress_bar_set_pulse_step(GTK_PROGRESS_BAR(act.bar), 0.08);
	GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	gtk_box_pack_start(GTK_BOX(top), act.name, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(top), act.status, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(words), top, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(words), act.bar, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(words), act.next, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), words, TRUE, TRUE, 0);
	act.stop = gtk_button_new_with_label("Stop");
	gtk_widget_set_valign(act.stop, GTK_ALIGN_CENTER);
	gtk_widget_set_no_show_all(act.stop, TRUE);
	gtk_widget_show(gtk_bin_get_child(GTK_BIN(act.stop)));
	g_signal_connect(act.stop, "clicked", G_CALLBACK(on_act_stop), NULL);
	gtk_box_pack_end(GTK_BOX(box), act.stop, FALSE, FALSE, 0);
	gtk_container_add(GTK_CONTAINER(act.revealer), box);
	return act.revealer;
}

/* Closing the window while it works lets it finish out of sight: opening the App
 * Store again shows it still at work. */
static gboolean on_delete(GtkWidget *w, GdkEvent *e, gpointer u)
{
	(void)e; (void)u;
	if (!job.app && g_queue_is_empty(&waiting))
		return FALSE;
	gtk_widget_hide(w);
	return TRUE;
}

/* ---- The window ---- */

static gboolean on_first_draw(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)cr; (void)u;
	g_signal_handlers_disconnect_by_func(w, on_first_draw, NULL);
	g_printerr("g4-store: shown %.0f ms after starting\n", (g_get_monotonic_time() - started) / 1000.0);
	return FALSE;
}

static void go(const char *where)
{
	if (page && !strcmp(page, where))
		return;
	put_at = 0;
	go_to(where);
}

static void go_to(const char *where)
{
	GtkAdjustment *v = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller));
	if (page) {
		if (!places)
			places = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		double at = gtk_adjustment_get_value(v);
		g_hash_table_replace(places, g_strdup(page), g_memdup2(&at, sizeof at));
	}
	if (g_str_has_prefix(where, "app:") && page && !g_str_has_prefix(page, "app:")) {
		g_free(before_app);
		before_app = g_strdup(page);
	}
	g_free(page);
	page = g_strdup(where);
	/* The sidebar marks where it is (an app's page: where it came from). */
	const char *mark = g_str_has_prefix(where, "app:") ? before_app : where;
	if (!mark)
		mark = "discover";
	if (g_str_has_prefix(mark, "cat:"))
		mark = "categories";
	if (!strcmp(mark, "own") || !strcmp(mark, "made"))
		mark = "discover";
	/* (Search results: none of them.) */
	GtkListBoxRow *row = NULL;
	for (int i = 0; !row; i++) {
		GtkListBoxRow *r = gtk_list_box_get_row_at_index(GTK_LIST_BOX(sidebar), i);
		if (!r)
			break;
		if (!strcmp(g_object_get_data(G_OBJECT(r), "page"), mark))
			row = r;
	}
	g_object_set_data(G_OBJECT(sidebar), "quiet", GINT_TO_POINTER(1));
	g_object_set_data(G_OBJECT(sidebar), "marked", row);
	if (row)
		gtk_list_box_select_row(GTK_LIST_BOX(sidebar), row);
	else
		gtk_list_box_unselect_all(GTK_LIST_BOX(sidebar));
	g_object_set_data(G_OBJECT(sidebar), "quiet", NULL);
	gtk_adjustment_set_value(v, 0);
	show_page();
}

static void on_side(GtkListBox *lb, GtkListBoxRow *r, gpointer again)
{
	(void)lb;
	/* (GTK says a row is selected when it only gets the focus: not news, if it's the one marked) */
	if (!r || (!again && r == g_object_get_data(G_OBJECT(sidebar), "marked")) || g_object_get_data(G_OBJECT(sidebar), "quiet"))
		return;
	gtk_entry_set_text(GTK_ENTRY(search), "");
	go(g_object_get_data(G_OBJECT(r), "page"));
}

static void on_search(GtkSearchEntry *e, gpointer u)
{
	(void)u;
	const char *q = gtk_entry_get_text(GTK_ENTRY(e));
	/* (Where it was before the search, to go back to when the search is cleared.) */
	static char *before_search;
	if (!*q) {
		g_autofree char *back = g_steal_pointer(&before_search);
		if (page && !strcmp(page, "search"))
			go(back && !g_str_has_prefix(back, "app:") ? back : "discover");
		return;
	}
	fetch_everything();
	if (page && strcmp(page, "search")) {
		g_free(before_search);
		before_search = g_strdup(page);
	}
	if (page && !strcmp(page, "search")) {
		gtk_adjustment_set_value(gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroller)), 0);
		show_page();
	} else {
		go("search");
	}
}

/* Return in the search: its first result; Down: into the results. */
static void on_search_return(GtkEntry *e, gpointer u)
{
	(void)u;
	if (*gtk_entry_get_text(e))
		on_search(GTK_SEARCH_ENTRY(e), NULL);   /* (typed faster than it looks) */
	if (page && !strcmp(page, "search") && first_found) {
		g_autofree char *where = g_strdup(first_found);
		go(where);
	}
}

static gboolean on_search_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)w; (void)u;
	if (e->keyval != GDK_KEY_Down)
		return FALSE;
	gtk_widget_child_focus(content, GTK_DIR_TAB_FORWARD);
	return TRUE;
}

/* (a click on the row it's under already: up from an app's page, or a shelf's) */
static void on_side_again(GtkListBox *lb, GtkListBoxRow *r, gpointer u)
{
	(void)u;
	on_side(lb, r, r);
}

/* Tab goes from the sidebar to the page (row by row, it would have changed the page at each). */
static gboolean on_side_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)w; (void)u;
	if (e->keyval == GDK_KEY_Tab)
		gtk_widget_child_focus(content, GTK_DIR_TAB_FORWARD);
	else if (e->keyval == GDK_KEY_ISO_Left_Tab)
		gtk_widget_grab_focus(search);
	else
		return FALSE;
	return TRUE;
}

static GtkWidget *side(const char *title, const char *where, const char *icon_name)
{
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	GtkWidget *im = gtk_image_new_from_icon_name(icon_name, GTK_ICON_SIZE_LARGE_TOOLBAR);
	gtk_image_set_pixel_size(GTK_IMAGE(im), 20);
	gtk_box_pack_start(GTK_BOX(box), im, FALSE, FALSE, 0);
	GtkWidget *l = gtk_label_new(title);
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_box_pack_start(GTK_BOX(box), l, TRUE, TRUE, 0);
	GtkWidget *r = gtk_list_box_row_new();
	gtk_style_context_add_class(gtk_widget_get_style_context(r), "store-side-row");
	gtk_container_add(GTK_CONTAINER(r), box);
	g_object_set_data_full(G_OBJECT(r), "page", g_strdup(where), g_free);
	gtk_list_box_insert(GTK_LIST_BOX(sidebar), r, -1);
	return box;
}

/* The window's look, in the theme's colours (Light and Dark both). */
static const char *CSS =
	".store-side { background: alpha(@theme_fg_color, 0.05); border-right: 1px solid alpha(@theme_fg_color, 0.12); }"
	".store-side list { background: transparent; }"
	".store-side-row { padding: 7px 14px; font-size: 11.25pt; }"
	".store-side-row:selected { background: alpha(@theme_fg_color, 0.12); color: @theme_fg_color; }"
	".store-side-row:selected image, .store-side-row:selected label { color: @theme_fg_color; }"
	".store-side-row image { color: alpha(@theme_fg_color, 0.6); }"
	".store-badge { background: #ff3b30; color: white; border-radius: 9px; padding: 0 6px; font-size: 8.25pt; font-weight: 700; }"
	".store-content, .store-content flowbox, .store-content flowboxchild { background-color: @theme_base_color; }"
	".store-content { padding: 22px 26px 26px; }"
	".store-content flowboxchild:focus { outline: 2px solid @theme_selected_bg_color; outline-offset: -2px; -gtk-outline-radius: 8px; }"
	".store-h1 { font-size: 19.5pt; font-weight: 700; }"
	".store-h2 { font-size: 14.25pt; font-weight: 700; }"
	".store-lead { font-size: 11.25pt; }"
	".store-dim { color: alpha(@theme_fg_color, 0.6); }"
	".store-shelf { margin-top: 12px; padding-top: 12px; border-top: 1px solid alpha(@theme_fg_color, 0.12); }"
	".store-row { padding: 10px 0; border-bottom: 1px solid alpha(@theme_fg_color, 0.08); }"
	".store-row-name { font-size: 10.5pt; }"
	".store-pill, .store-pill-white { border-radius: 14px; padding: 1px 15px; min-height: 22px; font-size: 9pt;"
	"  font-weight: 700; background-image: none; border: none; box-shadow: none; }"
	".store-pill { background-color: alpha(@theme_fg_color, 0.08); }"
	".store-pill label { color: @theme_selected_bg_color; }"
	".store-pill:hover { background-color: alpha(@theme_fg_color, 0.14); }"
	".store-pill:disabled label { color: alpha(@theme_fg_color, 0.45); }"
	".store-pill-white { background-color: rgba(255,255,255,0.92); }"
	".store-pill-white label { color: #0a5fd8; }"
	".store-pill-white:hover { background-color: white; }"
	".store-ring { background: none; border: none; box-shadow: none; padding: 2px; min-height: 0; min-width: 0; }"
	".store-ring:hover { background-color: alpha(@theme_fg_color, 0.08); border-radius: 15px; }"
	".store-link { background: none; border: none; box-shadow: none; padding: 2px 4px; min-height: 0; }"
	".store-link label { color: @theme_selected_bg_color; }"
	".store-hero label { color: white; text-shadow: 0 1px 2px alpha(black, 0.3); }"
	".store-kicker { font-size: 8.25pt; font-weight: 700; letter-spacing: 1px; color: alpha(white, 0.85); }"
	".store-hero-title { font-size: 21pt; font-weight: 700; }"
	".store-hero .store-pill-white label { color: #0a5fd8; text-shadow: none; }"
	".store-hero .store-pill-white:disabled label { color: alpha(#0a5fd8, 0.5); }"
	".store-card { background: alpha(@theme_fg_color, 0.045); border-radius: 12px; padding: 18px 20px; }"
	".store-kicker-dim { font-size: 8.25pt; font-weight: 700; letter-spacing: 1px; color: alpha(@theme_fg_color, 0.55); }"
	".store-card-title { font-size: 14.25pt; font-weight: 700; }"
	".store-tile { border-radius: 12px; padding: 16px; background-image: none; box-shadow: none;"
	"  background-color: alpha(@theme_fg_color, 0.045); border: none; }"
	".store-tile:hover { background-color: alpha(@theme_fg_color, 0.09); }"
	".store-activity { padding: 10px 26px 12px; border-top: 1px solid alpha(@theme_fg_color, 0.12);"
	"  background: alpha(@theme_fg_color, 0.03); }";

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

/* ---- The menu bar's menus (g4menu.h): each item an action of the App Store's ---- */

static void a_close(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; if (win) gtk_window_close(GTK_WINDOW(win)); }
static void a_back(GSimpleAction *a, GVariant *v, gpointer u)
{
	(void)a; (void)v; (void)u;
	if (g_str_has_prefix(page, "app:") || g_str_has_prefix(page, "cat:") || !strcmp(page, "own") || !strcmp(page, "made"))
		on_back(NULL, NULL);
}
static void a_search(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)v; (void)u; gtk_widget_grab_focus(search); }
static void a_go(GSimpleAction *a, GVariant *v, gpointer u) { (void)a; (void)u; go(g_variant_get_string(v, NULL)); }

static const GActionEntry actions[] = {
	{"close", a_close, NULL, NULL, NULL, {0}}, {"search", a_search, NULL, NULL, NULL, {0}},
	{"back", a_back, NULL, NULL, NULL, {0}},
	{"go", a_go, "s", NULL, NULL, {0}},
};

static const G4Menu menu[] = {
	{"App Store", NULL, NULL},
	{"Hide App Store", "app.hide", "<Primary>h"}, {"-", NULL, NULL}, {"Quit App Store", "app.quit", "<Primary>q"},
	{"File", NULL, NULL},
	{"Close", "app.close", "<Primary>w"},
	{"Edit", NULL, NULL},
	{"Cut", "app.cut", "<Primary>x"}, {"Copy", "app.copy", "<Primary>c"}, {"Paste", "app.paste", "<Primary>v"},
	{"Select All", "app.select-all", "<Primary>a"}, {"-", NULL, NULL}, {"Search", "app.search", "<Primary>f"},
	{"Store", NULL, NULL},
	{"Back", "app.back", "<Primary>bracketleft"}, {"-", NULL, NULL},
	{"Discover", "app.go::discover", "<Primary>1"}, {"Create", "app.go::create", "<Primary>2"},
	{"Work", "app.go::work", "<Primary>3"}, {"Play", "app.go::play", "<Primary>4"},
	{"Develop", "app.go::develop", "<Primary>5"}, {"Categories", "app.go::categories", "<Primary>6"},
	{"-", NULL, NULL}, {"Updates", "app.go::updates", "<Primary>7"},
};

static void activate(GtkApplication *app, gpointer u)
{
	char **start = u;
	if (win) {
		gtk_window_present(GTK_WINDOW(win));
		return;
	}
	g4_colour_fallback();
	GtkCssProvider *css = gtk_css_provider_new();
	gtk_css_provider_load_from_data(css, CSS, -1, NULL);
	gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(css),
						  GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
	load_store();
	g_action_map_add_action_entries(G_ACTION_MAP(app), actions, G_N_ELEMENTS(actions), NULL);
	g4_menus_set(app, menu, G_N_ELEMENTS(menu));
	win = gtk_application_window_new(app);
	gtk_window_set_title(GTK_WINDOW(win), "App Store");
	gtk_window_set_role(GTK_WINDOW(win), "g4-store");
	gtk_window_set_icon_name(GTK_WINDOW(win), "system-software-install");
	GdkMonitor *mon = gdk_display_get_monitor(gdk_display_get_default(), 0);
	GdkRectangle geo = {0, 0, 1024, 768};
	if (mon)
		gdk_monitor_get_workarea(mon, &geo);
	gtk_window_set_default_size(GTK_WINDOW(win), MIN(940, geo.width - 30), MIN(640, geo.height - 40));
	gtk_window_set_position(GTK_WINDOW(win), GTK_WIN_POS_CENTER);

	GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_container_add(GTK_CONTAINER(win), outer);
	GtkWidget *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
	gtk_style_context_add_class(gtk_widget_get_style_context(left), "store-side");
	gtk_widget_set_size_request(left, 196, -1);
	search = gtk_search_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(search), "Search");
	gtk_widget_set_margin_start(search, 14);
	gtk_widget_set_margin_end(search, 14);
	gtk_widget_set_margin_top(search, 14);
	g_signal_connect(search, "search-changed", G_CALLBACK(on_search), NULL);
	g_signal_connect(search, "activate", G_CALLBACK(on_search_return), NULL);
	g_signal_connect(search, "key-press-event", G_CALLBACK(on_search_key), NULL);
	gtk_box_pack_start(GTK_BOX(left), search, FALSE, FALSE, 0);
	sidebar = gtk_list_box_new();
	side("Discover", "discover", "starred-symbolic");
	side("Create", "create", "applications-graphics-symbolic");
	side("Work", "work", "mail-send-symbolic");
	side("Play", "play", "applications-games-symbolic");
	side("Develop", "develop", "applications-engineering-symbolic");
	side("Categories", "categories", "view-app-grid-symbolic");
	GtkWidget *up = side("Updates", "updates", "software-update-available-symbolic");
	updates_badge = gtk_label_new("1");
	gtk_style_context_add_class(gtk_widget_get_style_context(updates_badge), "store-badge");
	gtk_widget_set_valign(updates_badge, GTK_ALIGN_CENTER);
	gtk_widget_set_no_show_all(updates_badge, TRUE);
	gtk_box_pack_end(GTK_BOX(up), updates_badge, FALSE, FALSE, 0);
	g_signal_connect(sidebar, "row-selected", G_CALLBACK(on_side), NULL);
	g_signal_connect(sidebar, "key-press-event", G_CALLBACK(on_side_key), NULL);
	g_signal_connect(sidebar, "row-activated", G_CALLBACK(on_side_again), NULL);
	gtk_box_pack_start(GTK_BOX(left), sidebar, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(outer), left, FALSE, FALSE, 0);

	scroller = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
	gtk_style_context_add_class(gtk_widget_get_style_context(content), "store-content");
	gtk_container_add(GTK_CONTAINER(scroller), content);
	GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_pack_start(GTK_BOX(right), scroller, TRUE, TRUE, 0);
	gtk_box_pack_end(GTK_BOX(right), activity_bar(), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(outer), right, TRUE, TRUE, 0);
	g_signal_connect(win, "delete-event", G_CALLBACK(on_delete), NULL);

	if (g_getenv("G4_STORE_TIMING"))
		g_signal_connect_after(win, "draw", G_CALLBACK(on_first_draw), NULL);
	gtk_widget_show_all(win);
	go(start[1] && *start[1] ? start[1] : "discover");
	if (start[0] && *start[0])
		gtk_entry_set_text(GTK_ENTRY(search), start[0]);
	/* Then, while it's shown: the repository's list (sizes, versions, updates), and the
	 * website's newest shelves. */
	g_idle_add(start_index, NULL);
	if (!g_getenv("G4_STORE_OFFLINE"))
		fetch_store();
}

int main(int argc, char **argv)
{
	static char *start[2];          /* the search, and the page to start on */
	started = g_get_monotonic_time();
	int keep = 1;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--search") && i + 1 < argc)
			start[0] = argv[++i];
		else if (!strcmp(argv[i], "--page") && i + 1 < argc)
			start[1] = argv[++i];
		else
			argv[keep++] = argv[i];
	}
	argc = keep;
	GtkApplication *app = gtk_application_new("org.g4linux.Store", G_APPLICATION_DEFAULT_FLAGS);
	g_signal_connect(app, "activate", G_CALLBACK(activate), start);
	g_signal_connect(app, "shutdown", G_CALLBACK(g_application_quit), NULL);        /* (what still waits is for a window that's gone) */
	int r = g_application_run(G_APPLICATION(app), argc, argv);
	g_object_unref(app);
	return r;
}
