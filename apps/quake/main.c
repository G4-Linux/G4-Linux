/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-quake, g4-quake2 and g4-quake3: the three Quakes in the App Store, one source built three times (GAME=1, 2, 3). Each starts at once
 * with the free version that id Software gave away; whoever has the full game puts its files in a folder of their own, and plays that.
 *
 *   g4-quake                 the full game if its files are there, otherwise the free version
 *   g4-quake --free          the free version, always
 *   g4-quake --add           how the full game gets here, and its folder
 *   ... -- ARGUMENTS         the rest goes to the engine as it is
 *
 * The engines (QuakeSpasm, Yamagi Quake II, ioquake3) want their files under fixed names, in small letters, in one folder; old CDs have them in
 * capitals, and the free ones lie in the system. So each start makes a folder of links, ~/.local/share/g4-quake/GAME/{free,full}, and gives the
 * engine that. Nothing of anybody's is moved, copied or renamed. Settings are written once, before the first game; then they're the player's.
 *
 * Plain C with no libraries but the C one, as Doom's: nothing stands between a click and the game. The words are in window.c. */
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef LIBEXEC
#define LIBEXEC "/usr/libexec"
#endif
#ifndef SHARED
#define SHARED "/usr/share"             /* (the tests have their own) */
#endif
#define MB (1024 * 1024LL)

#if GAME == 1
#define PROG "g4-quake"
#define ENGINE "quakespasm"
#define OWN "Quake"                     /* the person's folder, in ~/Games */
#define BASE "id1"                      /* where the engine looks, and where the full game has its files */
#define FREE_BASE "id1"
#elif GAME == 2
#define PROG "g4-quake2"
#define ENGINE "yquake2"
#define OWN "Quake II"
#define BASE "baseq2"
#define FREE_BASE "baseq2"
#elif GAME == 3
#define PROG "g4-quake3"
#ifndef ENGINE
#define ENGINE "/usr/lib/ioquake3/ioquake3"     /* (it looks for its renderer beside itself, by the name it's called with) */
#endif
#ifndef NATIVE
#define NATIVE "/usr/lib/ioquake3/native"       /* the game's own code, compiled for the G4 */
#endif
#define OWN "Quake III Arena"
#define BASE "baseq3"
#define FREE_BASE "demoq3"
#else
#error GAME has to be 1, 2 or 3
#endif
#define WINDOW LIBEXEC "/" PROG "-window"

/* ---- Files ---- */

static void path(char *to, const char *a, const char *b)
{
	if ((size_t)snprintf(to, PATH_MAX, "%s/%s", a, b) >= PATH_MAX) {
		fprintf(stderr, PROG ": a path that's too long: %s\n", a);
		exit(1);
	}
}

static const char *home(void)
{
	const char *h = getenv("HOME");
	return h && h[0] == '/' ? h : "/";
}

static const char *data(void)           /* ~/.local/share */
{
	static char s[PATH_MAX];
	const char *x = getenv("XDG_DATA_HOME");
	if (x && x[0] == '/')
		snprintf(s, sizeof s, "%s", x);
	else
		path(s, home(), ".local/share");
	return s;
}

static bool folders(const char *dir)    /* mkdir -p */
{
	char s[PATH_MAX];
	snprintf(s, sizeof s, "%s", dir);
	for (char *p = s + 1; *p; p++)
		if (*p == '/') {
			*p = 0;
			mkdir(s, 0755);
			*p = '/';
		}
	return !mkdir(s, 0755) || errno == EEXIST;
}

/* NAME in DIR, in capitals or small letters: its path in TO */
static bool inside(const char *dir, const char *name, char *to)
{
	DIR *d = opendir(dir);
	bool found = false;
	for (struct dirent *e; d && !found && (e = readdir(d));)
		if (!strcasecmp(e->d_name, name)) {
			path(to, dir, e->d_name);
			found = !access(to, R_OK);
		}
	if (d)
		closedir(d);
	return found;
}

/* A file or folder of the person's: in ~/Games/Quake, or in the id1 folder there, as the game itself had it */
static bool own(const char *name, char *to)
{
	char games[PATH_MAX], sub[PATH_MAX];
	path(games, home(), "Games/" OWN);
	return inside(games, name, to) || (inside(games, BASE, sub) && inside(sub, name, to));
}

/* Is this one of the games' packed files, of MIN bytes at least? (Not a half copied one's name, nor a web page saved under it.) */
static bool packed(const char *file, long long min)
{
	char b[4] = "";
	struct stat s;
	FILE *f = fopen(file, "rb");
	bool ok = f && fread(b, 1, 4, f) == 4 && !memcmp(b, GAME == 3 ? "PK\3\4" : "PACK", 4) && !stat(file, &s) && s.st_size >= min;
	if (f)
		fclose(f);
	return ok;
}

/* ---- What somebody has of the full game ---- */

typedef enum { NOTHING, SOME, FULL } Have;

/* MISSING gets the names of what isn't there. SOME: not enough to play. (Quake II plays without its last update, but has faults that it mended:
 * FULL, and MISSING says so.) */
static Have have(char *missing, size_t n)
{
	char p[PATH_MAX];
	missing[0] = 0;
#if GAME == 1
	/* (its first file is the free version's too, or nearly; the second is what one pays for) */
	bool first = own("pak0.pak", p) && packed(p, MB), second = own("pak1.pak", p) && packed(p, MB);
	snprintf(missing, n, "%s", !first ? "PAK0.PAK" : !second ? "PAK1.PAK" : "");
	return first && second ? FULL : first || second ? SOME : NOTHING;
#else
	int last = GAME == 2 ? 2 : 8;
	const char *end = GAME == 2 ? "pak" : "pk3";
	bool first = own(GAME == 2 ? "pak0.pak" : "pak0.pk3", p) && packed(p, (GAME == 2 ? 100 : 400) * MB), all = true, any = false;
	for (int i = 1; i <= last; i++) {
		char name[24];
		snprintf(name, sizeof name, "pak%d.%s", i, end);
		if (own(name, p) && packed(p, 1)) {
			any = true;
			continue;
		}
		all = false;
		size_t l = strlen(missing);
		snprintf(missing + l, n - l, "%s%s", l ? ", " : "", name);
	}
	if (!first) {
		snprintf(missing, n, "pak0.%s", end);
		return any ? SOME : NOTHING;
	}
	return all || GAME == 2 ? FULL : SOME;
#endif
}

/* ---- The folder of links ---- */

static void only_links_away(const char *dir)
{
	char p[PATH_MAX];
	struct stat s;
	DIR *d = opendir(dir);
	for (struct dirent *e; d && (e = readdir(d));) {
		path(p, dir, e->d_name);
		if (!lstat(p, &s) && S_ISLNK(s.st_mode))
			unlink(p);
	}
	if (d)
		closedir(d);
}

static bool link_to(const char *file, const char *dir, const char *name)
{
	char p[PATH_MAX];
	path(p, dir, name);
	return !symlink(file, p);
}

/* false: the free version isn't there (somebody took its package away), or the disk is full */
static bool view(bool full, char *top)
{
	char sub[PATH_MAX], p[PATH_MAX];
	path(p, data(), "g4-quake/" OWN);
	path(top, p, full ? "full" : "free");
	path(sub, top, full ? BASE : FREE_BASE);
	if (!folders(sub))
		return false;
	only_links_away(top);
	only_links_away(sub);
	bool ok = true;
	if (full) {
		int last = GAME == 1 ? 1 : GAME == 2 ? 2 : 8;
		for (int i = 0; i <= last; i++) {
			char name[24];
			snprintf(name, sizeof name, "pak%d.%s", i, GAME == 3 ? "pk3" : "pak");
			if (own(name, p))
				ok = link_to(p, sub, name) && ok;
		}
		static const char *const more[] = {"music", "video", "players", "maps", NULL};      /* (folders beside the packed files) */
		for (int i = 0; more[i]; i++)
			if (own(more[i], p))
				link_to(p, sub, more[i]);
	}
#if GAME == 1
	if (!full)
		ok = !access(SHARED "/quake1/demo/PAK0.PAK", R_OK) && link_to(SHARED "/quake1/demo/PAK0.PAK", sub, "pak0.pak");
	link_to(SHARED "/quake1/quakespasm.pak", top, "quakespasm.pak");
#elif GAME == 2
	if (!full) {
		ok = !access(SHARED "/quake2/demo/pak0.pak", R_OK) && link_to(SHARED "/quake2/demo/pak0.pak", sub, "pak0.pak");
		link_to(SHARED "/quake2/demo/players", sub, "players");
	}
#else
	if (!full)
		ok = !access(SHARED "/quake3/demoq3/pak0.pk3", R_OK) && link_to(SHARED "/quake3/demoq3/pak0.pk3", sub, "pak0.pk3");
	DIR *d = opendir(NATIVE);
	for (struct dirent *e; d && (e = readdir(d));) {
		size_t l = strlen(e->d_name);
		if (l > 3 && !strcmp(e->d_name + l - 3, ".so")) {
			path(p, NATIVE, e->d_name);
			link_to(p, sub, e->d_name);
		}
	}
	if (d)
		closedir(d);
#endif
	return ok;
}

/* ---- What this Mac can do ---- */

/* Is there OpenGL that the graphics chip does? (As in Doom's launcher.) */
static bool chip_draws(void)
{
	const char *e = getenv("G4_QUAKE_GL");      /* (for the tests) */
	if (e)
		return atoi(e);
	void *x = dlopen("libX11.so.6", RTLD_NOW), *g = dlopen("libGL.so.1", RTLD_NOW);
	if (!x || !g)
		return false;
	void *(*open)(const char *) = (void *(*)(const char *))dlsym(x, "XOpenDisplay");
	unsigned long (*root)(void *) = (unsigned long (*)(void *))dlsym(x, "XDefaultRootWindow");
	int (*screen)(void *) = (int (*)(void *))dlsym(x, "XDefaultScreen"), (*close_)(void *) = (int (*)(void *))dlsym(x, "XCloseDisplay");
	unsigned long (*window)(void *, unsigned long, int, int, unsigned, unsigned, unsigned, int, unsigned, void *, unsigned long, void *) =
		(unsigned long (*)(void *, unsigned long, int, int, unsigned, unsigned, unsigned, int, unsigned, void *, unsigned long, void *))dlsym(x, "XCreateWindow");
	unsigned long (*colormap)(void *, unsigned long, void *, int) = (unsigned long (*)(void *, unsigned long, void *, int))dlsym(x, "XCreateColormap");
	struct visual { void *visual; unsigned long id; int screen, depth; } *(*choose)(void *, int, int *) = (struct visual *(*)(void *, int, int *))dlsym(g, "glXChooseVisual");
	void *(*context)(void *, struct visual *, void *, int) = (void *(*)(void *, struct visual *, void *, int))dlsym(g, "glXCreateContext");
	int (*current)(void *, unsigned long, void *) = (int (*)(void *, unsigned long, void *))dlsym(g, "glXMakeCurrent"), (*direct)(void *, void *) = (int (*)(void *, void *))dlsym(g, "glXIsDirect");
	const char *(*string)(unsigned) = (const char *(*)(unsigned))dlsym(g, "glGetString");
	if (!open || !root || !screen || !close_ || !window || !colormap || !choose || !context || !current || !direct || !string)
		return false;
	void *d = open(NULL);
	if (!d)
		return false;
	int want[] = {4 /* RGBA */, 5 /* double buffer */, 0};
	bool can = false;
	struct visual *v = choose(d, screen(d), want);
	void *c = v ? context(d, v, NULL, 1) : NULL;
	if (c) {
		struct { unsigned long pixmap, pixel, border_pixmap, border; int g[2], store; unsigned long planes, back; int under; long events, not; int redirect; unsigned long map, cursor; } a;
		memset(&a, 0, sizeof a);
		a.map = colormap(d, root(d), v->visual, 0);
		unsigned long w = window(d, root(d), 0, 0, 16, 16, 0, v->depth, 1, v->visual, 1 << 3 /* border */ | 1 << 13 /* colours */, &a);
		if (w && current(d, w, c)) {
			const char *r = string(0x1F01 /* GL_RENDERER */);
			if (r && direct(d, c) && !strstr(r, "llvmpipe") && !strstr(r, "softpipe") && !strstr(r, "swrast") && !strstr(r, "Software"))
				can = true;
			current(d, 0, NULL);
		}
	}
	close_(d);
	return can;
}

/* ---- Settings, once ---- */

#if GAME != 3
static void first_settings(const char *dir, const char *text)
{
	char p[PATH_MAX], q[PATH_MAX];
	path(p, dir, "config.cfg");
	if (!access(p, F_OK) || !folders(dir))
		return;
	path(q, dir, "config.new");
	FILE *f = fopen(q, "w");
	if (!f)
		return;
	bool ok = fputs(text, f) >= 0;
	ok = !fclose(f) && ok;
	if (!ok || rename(q, p))
		unlink(q);
}
#endif

static bool marked(const char *what)    /* has this been done before? From now on it has. */
{
	char d[PATH_MAX], p[PATH_MAX];
	path(d, data(), "g4-quake/" OWN);
	path(p, d, what);
	if (!access(p, F_OK))
		return true;
	FILE *f = folders(d) ? fopen(p, "w") : NULL;
	if (f)
		fclose(f);
	return false;
}

/* ---- The game ---- */

static int window(const char *option, const char *word, bool wait)
{
	pid_t p = wait ? fork() : 0;
	if (p > 0) {
		while (waitpid(p, NULL, 0) < 0 && errno == EINTR)
			;
		return 0;
	}
	execl(WINDOW, PROG "-window", option, word, NULL);
	fprintf(stderr, PROG ": %s can't be started: %s\n", WINDOW, strerror(errno));
	if (wait && !p)
		_exit(127);
	return 1;
}

static int play(bool full, char *const *rest, int n_rest)
{
	char top[PATH_MAX], p[PATH_MAX];
	char *a[128];
	int n = 0;
	bool chip = chip_draws();
	if (GAME != 2 && !chip)
		return window("--no-3d", NULL, false);
	if (!view(full, top))
		return window("--missing", NULL, false);
	a[n++] = ENGINE;
#if GAME == 1
	path(p, home(), ".quakespasm/id1");
	first_settings(p, "vid_fullscreen \"1\"\nvid_desktopfullscreen \"1\"\nvid_vsync \"1\"\ncl_alwaysrun \"1\"\n"
		"bind \"w\" \"+forward\"\nbind \"s\" \"+back\"\nbind \"a\" \"+moveleft\"\nbind \"d\" \"+moveright\"\nbind \"SPACE\" \"+jump\"\nbind \"MOUSE1\" \"+attack\"\n+mlook\n");
	a[n++] = "-basedir";
	a[n++] = top;
#elif GAME == 2
	path(p, data(), "YamagiQ2/baseq2");
	first_settings(p, chip ?
		"set vid_renderer \"gl1\"\nset vid_fullscreen \"1\"\nset r_mode \"-2\"\nset r_vsync \"1\"\n"
		"bind w \"+forward\"\nbind s \"+back\"\nbind a \"+moveleft\"\nbind d \"+moveright\"\nbind e \"use power shield\"\nbind SPACE \"+moveup\"\n" :
		"set vid_renderer \"soft\"\nset vid_fullscreen \"1\"\nset r_mode \"-1\"\nset r_customwidth \"512\"\nset r_customheight \"384\"\n"
		"bind w \"+forward\"\nbind s \"+back\"\nbind a \"+moveleft\"\nbind d \"+moveright\"\nbind e \"use power shield\"\nbind SPACE \"+moveup\"\n");
	a[n++] = "-datadir";
	a[n++] = top;
#else
	(void)p;
	/* (the game's own code compiled for the G4: the free version's is too old for this engine. Servers on the internet that insist on the CD's get that) */
	static char *const always[] = {"+set", "fs_basepath", NULL, "+set", "cl_renderer", "opengl1", "+set", "vm_game", "0", "+set", "vm_cgame", "0", "+set", "vm_ui", "0", "+set", "sv_pure", "0"};
	for (size_t i = 0; i < sizeof always / sizeof *always; i++)
		a[n++] = always[i] ? always[i] : top;
	if (!full) {
		a[n++] = "+set";
		a[n++] = "com_basegame";
		a[n++] = FREE_BASE;
	}
	if (!marked(full ? "set-full" : "set-free")) {
		static char *const first[] = {"+set", "r_fullscreen", "1", "+set", "r_mode", "-2", "+set", "r_swapInterval", "1"};
		for (size_t i = 0; i < sizeof first / sizeof *first; i++)
			a[n++] = first[i];
	}
#endif
	for (int i = 0; i < n_rest && n < 127; i++)
		a[n++] = rest[i];
	a[n] = NULL;
	/* (its window belongs to the icon it was started with, in the Dock: SDL 2's name for that, and SDL 3's) */
	setenv("SDL_VIDEO_X11_WMCLASS", PROG, 0);
	setenv("SDL_APP_ID", PROG, 0);
	signal(SIGINT, SIG_IGN);
	pid_t child = fork();
	if (!child) {
		signal(SIGINT, SIG_DFL);
		execvp(ENGINE, a);
		fprintf(stderr, PROG ": %s can't be started: %s\n", ENGINE, strerror(errno));
		_exit(127);
	}
	int st = -1;
	while (child > 0 && waitpid(child, &st, 0) < 0 && errno == EINTR)
		;
	int r = child > 0 && WIFEXITED(st) ? WEXITSTATUS(st) : 1;
	if (!full && !r && !marked("hinted"))
		window("--hint", NULL, true);
	return r;
}

int main(int argc, char **argv)
{
	bool free_one = false;
	char missing[160];
	int i = 1;
	for (; i < argc; i++) {
		if (!strcmp(argv[i], "--")) {
			i++;
			break;
		}
		if (!strcmp(argv[i], "--free"))
			free_one = true;
		else if (!strcmp(argv[i], "--add"))
			return window("--add", NULL, false);
		else {
			printf("Usage: " PROG " [--free | --add] [-- what the engine is told]\n");
			return strcmp(argv[i], "--help") ? 2 : 0;
		}
	}
	Have h = free_one ? NOTHING : have(missing, sizeof missing);
	if (h == SOME)          /* (said each time: they're waiting for the full game; then the free one) */
		window("--some", missing, true);
	else if (h == FULL && missing[0] && !marked("said-update"))
		window("--update", missing, true);
	return play(h == FULL, argv + i, argc - i);
}
