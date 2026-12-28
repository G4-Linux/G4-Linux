/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-doom: Doom in the App Store. Straight into the game, played by Crispy Doom.
 *
 *   g4-doom                      the first episode; or, for somebody with games of their own, a window with all of them
 *   g4-doom --choose             that window, always
 *   g4-doom FILE.wad...          that game, or that add-on with the game it needs; the game is offered from then on
 *   g4-doom --freedoom [1|2]     Freedoom's phase 1 or 2 (2 without a number)
 *   ... -- ARGUMENTS             the rest goes to Crispy Doom as it is
 *
 * It's plain C with no libraries but the C one, so that nothing stands between a click and the game. The window and its words are
 * g4-doom-window's (window.c). What this does before the first game: it brings over what somebody has from Chocolate Doom, and sets the
 * picture as this Mac can show it (settings() below). Later it leaves the settings alone: they're the player's.
 *
 * The person's own things: games in ~/Games/Doom, or wherever they were opened from (~/.local/share/g4-doom/games has the list); saved games
 * and settings in ~/.local/share/crispy-doom, which Crispy Doom keeps. */
#include "wad.h"

#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef LIBEXEC
#define LIBEXEC "/usr/libexec"
#endif
#define WINDOW LIBEXEC "/g4-doom-window"
#define ENGINE "crispy-doom"

static const char *under(const char *dir, const char *name)      /* a path in the person's data, good until the fourth next one */
{
	static char s[4][PATH_MAX];
	static int k;
	k = (k + 1) % 4;
	if ((size_t)snprintf(s[k], PATH_MAX, "%s/%s/%s", wad_data(), dir, name) >= PATH_MAX)
		exit(1);
	return s[k];
}
static bool there(const char *path) { return !access(path, F_OK); }

/* ---- What this Mac can do ---- */

/* Is there OpenGL that the graphics chip does? 0: no (then SDL draws by itself, and not Mesa in software); 1: yes; 2: and it can draw into a
 * picture of its own, which smooth scaling needs: without that the screen would stay black. */
static int chip_draws(void)
{
	const char *e = getenv("G4_DOOM_GL");      /* (for the tests) */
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
	int can = 0;
	struct visual *v = choose(d, screen(d), want);
	void *c = v ? context(d, v, NULL, 1) : NULL;
	if (c) {
		struct { unsigned long pixmap, pixel, border_pixmap, border; int g[2], store; unsigned long planes, back; int under; long events, not; int redirect; unsigned long map, cursor; } a;
		memset(&a, 0, sizeof a);
		a.map = colormap(d, root(d), v->visual, 0);
		unsigned long w = window(d, root(d), 0, 0, 16, 16, 0, v->depth, 1, v->visual, 1 << 3 /* border */ | 1 << 13 /* colours */, &a);
		if (w && current(d, w, c)) {
			const char *r = string(0x1F01 /* GL_RENDERER */);
			const char *x = string(0x1F03 /* GL_EXTENSIONS */);
			if (r && direct(d, c) && !strstr(r, "llvmpipe") && !strstr(r, "softpipe") && !strstr(r, "swrast") && !strstr(r, "Software"))
				can = x && strstr(x, "GL_EXT_framebuffer_object") ? 2 : 1;
			current(d, 0, NULL);
		}
	}
	close_(d);
	return can;
}

static int megahertz(void)
{
	char l[256];
	int m = 0;
	const char *e = getenv("G4_DOOM_MHZ");      /* (for the tests) */
	if (e)
		return atoi(e);
	FILE *f = fopen("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", "r");
	if (f) {
		if (fscanf(f, "%d", &m) == 1)
			m /= 1000;
		fclose(f);
	}
	if (m <= 0 && (f = fopen("/proc/cpuinfo", "r"))) {
		while (fgets(l, sizeof l, f))
			if (!strncmp(l, "clock", 5) && strchr(l, ':'))
				m = atoi(strchr(l, ':') + 1);
		fclose(f);
	}
	return m;
}

/* ---- Settings: Crispy Doom's own file, a NAME and a VALUE on each line ---- */

typedef struct { const char *name; int value; } Set;

/* Those that stand in FILE already get their new value, the rest are added. Written beside it first: a full disk leaves the old one. */
static bool put(const char *file, const Set *set, int n)
{
	char tmp[PATH_MAX], l[512], name[80];
	bool done[32] = {false};
	if ((size_t)snprintf(tmp, sizeof tmp, "%s.new", file) >= sizeof tmp)
		return false;
	FILE *in = fopen(file, "r"), *out = fopen(tmp, "w");
	if (!out) {
		if (in)
			fclose(in);
		return false;
	}
	while (in && fgets(l, sizeof l, in)) {
		int k = n;
		if (sscanf(l, "%79s", name) == 1)
			for (k = 0; k < n && strcmp(set[k].name, name); k++)
				;
		if (k < n) {
			if (!done[k])
				fprintf(out, "%-29s %d\n", name, set[k].value);
			done[k] = true;
		} else
			fputs(l, out);
	}
	for (int k = 0; k < n; k++)
		if (!done[k])
			fprintf(out, "%-29s %d\n", set[k].name, set[k].value);
	bool ok = !ferror(out);
	ok = !fclose(out) && ok;
	if (in)
		fclose(in);
	if (!ok || rename(tmp, file)) {
		unlink(tmp);
		return false;
	}
	return true;
}

static void copy(const char *from, const char *to)      /* never over something that's there */
{
	char b[16384], tmp[PATH_MAX];
	size_t n;
	if (there(to) || (size_t)snprintf(tmp, sizeof tmp, "%s.new", to) >= sizeof tmp)
		return;
	FILE *in = fopen(from, "rb"), *out = in ? fopen(tmp, "wb") : NULL;
	bool ok = out;
	while (ok && (n = fread(b, 1, sizeof b, in)) > 0)
		ok = fwrite(b, 1, n, out) == n;
	ok = ok && !ferror(in);
	if (out)
		ok = !fclose(out) && ok;
	if (in)
		fclose(in);
	if (out && (!ok || rename(tmp, to)))
		unlink(tmp);
}

/* Somebody who had Chocolate Doom: saved games and settings, copied. Its own stay where they are. */
static void from_chocolate(void)
{
	char p[PATH_MAX], q[PATH_MAX];
	copy(under("chocolate-doom", "default.cfg"), under("crispy-doom", "default.cfg"));
	copy(under("chocolate-doom", "chocolate-doom.cfg"), under("crispy-doom", "crispy-doom.cfg"));
	DIR *games = opendir(under("chocolate-doom", "savegames"));
	for (struct dirent *e; games && (e = readdir(games));) {
		if (e->d_name[0] == '.' || (size_t)snprintf(p, sizeof p, "%s/%s", under("chocolate-doom", "savegames"), e->d_name) >= sizeof p)
			continue;
		DIR *saves = opendir(p);
		for (struct dirent *s; saves && (s = readdir(saves));) {
			char from[PATH_MAX];
			size_t l = strlen(s->d_name);
			if (l < 4 || strcasecmp(s->d_name + l - 4, ".dsg") || (size_t)snprintf(from, sizeof from, "%s/%s", p, s->d_name) >= sizeof from ||
			    (size_t)snprintf(q, sizeof q, "%s/%s/%s", under("crispy-doom", "savegames"), e->d_name, s->d_name) >= sizeof q)
				continue;
			wad_dirs(q);
			copy(from, q);
		}
		if (saves)
			closedir(saves);
	}
	if (games)
		closedir(games);
}

/* This Mac, in a word: another one (a disk moved over, a home folder brought along) gets its picture set anew. */
static void this_mac(char *s, size_t n)
{
	s[0] = 0;
	FILE *f = fopen("/proc/device-tree/model", "r");
	if (f) {
		if (!fgets(s, (int)n, f))
			s[0] = 0;
		fclose(f);
	}
	if (!s[0])
		snprintf(s, n, "?");
	s[strcspn(s, "\n")] = 0;
}

static bool chip;       /* the graphics chip draws (known only when it was found out just now) */

/* The picture, for what this Mac is: once, before the first game. (Chosen to be on the light side; nothing here was measured.) From then on
 * the settings are the player's, in the game's own menu, and no update comes back to them. Only on another Mac, those that go by what a Mac can
 * do are looked at again. */
static void settings(void)
{
	char mac[128], was[128] = "", own[PATH_MAX], mark[PATH_MAX];
	snprintf(own, sizeof own, "%s", under("crispy-doom", "crispy-doom.cfg"));
	snprintf(mark, sizeof mark, "%s", under("g4-doom", "mac"));
	wad_dirs(own);
	wad_dirs(mark);
	this_mac(mac, sizeof mac);
	FILE *f = fopen(mark, "r");
	if (f) {
		if (!fgets(was, sizeof was, f))
			was[0] = 0;
		was[strcspn(was, "\n")] = 0;
		fclose(f);
	}
	if (!was[0])
		from_chocolate();
	if (there(own) && !strcmp(was, mac))
		return;
	int gl = chip_draws();
	bool quick = megahertz() >= 900;      /* (a 1 GHz G4 says 999) */
	chip = gl > 0;
	Set s[] = {
		{"force_software_renderer", !chip},
		{"crispy_hires", chip && quick},                /* 640x400, or Doom's own 320x200 */
		{"crispy_smoothscaling", gl == 2 && quick},
		{"crispy_uncapped", chip || quick},             /* more pictures than the 35 a second of 1993 */
		{"crispy_fpslimit", chip ? 0 : 60},
		{"crispy_vsync", chip},
		{"fullscreen", 1},
		{"aspect_ratio_correct", 1},
		{"crispy_widescreen", 1},
	};
	if (put(own, s, was[0] ? 6 : 9) && (f = fopen(mark, "w"))) {
		fprintf(f, "%s\n", mac);
		fclose(f);
	}
}

/* ---- The game ---- */

static char *rest[64];  /* what goes to the engine as it is */
static int n_rest;

static int engine(char **a)
{
	signal(SIGINT, SIG_IGN);
	pid_t p = fork();
	if (p < 0)
		return -1;
	if (!p) {
		signal(SIGINT, SIG_DFL);
		execvp(ENGINE, a);
		fprintf(stderr, "g4-doom: %s can't be started: %s\n", ENGINE, strerror(errno));
		_exit(127);
	}
	int st = -1;
	while (waitpid(p, &st, 0) < 0 && errno == EINTR)
		;
	return st;
}

static int window(const char *option, const char *word)
{
	execl(WINDOW, "g4-doom-window", option, word, NULL);
	fprintf(stderr, "g4-doom: %s can't be started: %s\n", WINDOW, strerror(errno));
	return 1;
}

/* The engine tells some games by the file's name alone, so it's given the one it knows: a link, if the file is called something else. */
static const char *called(const Wad *w)
{
	static char s[PATH_MAX];
	const char *b = strrchr(w->path, '/'), *name = wad_names[w->kind];
	b = b ? b + 1 : w->path;
	if (!name || !strcasecmp(b, name) || (w->kind == WAD_REKKR && !strcasecmp(b, "rekkrsl.wad")))
		return w->path;
	const char *c = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
	int n = c && c[0] == '/' ? snprintf(s, sizeof s, "%s/g4-doom/%s", c, name) : snprintf(s, sizeof s, "%s/.cache/g4-doom/%s", h ? h : "", name);
	if (n < 0 || (size_t)n >= sizeof s || !wad_dirs(s))
		return w->path;
	unlink(s);
	return symlink(w->path, s) ? w->path : s;
}

static int play(const Wad *game, char *const *files, int n_files)
{
	char *a[256];
	int n = 0;
	settings();
	a[n++] = ENGINE;
	a[n++] = "-iwad";
	a[n++] = (char *)called(game);
	for (int pass = 0; pass < 2; pass++) {      /* (the add-ons, then the patches among them) */
		bool said = false;
		for (int i = 0; i < n_files && n < 180; i++) {
			size_t l = strlen(files[i]);
			bool patch = l > 4 && (!strcasecmp(files[i] + l - 4, ".deh") || !strcasecmp(files[i] + l - 4, ".bex"));
			if (patch != (pass == 1))
				continue;
			if (!said)
				a[n++] = pass ? "-deh" : "-file";
			said = true;
			a[n++] = files[i];
		}
	}
	for (int i = 0; i < n_rest; i++)
		a[n++] = rest[i];
	a[n] = NULL;
	/* (its window belongs to the icon it was started with, in the Dock) */
	setenv("SDL_VIDEO_X11_WMCLASS", game->own || game->kind < WAD_FREEDOOM1 || game->kind > WAD_FREEDOOM2 ? "g4-doom" : "g4-freedoom", 0);
	time_t began = time(NULL);
	int st = engine(a);
	/* A driver that can't: once more without it, and so from then on. */
	if (st != -1 && WIFSIGNALED(st) && WTERMSIG(st) != SIGTERM && WTERMSIG(st) != SIGKILL && WTERMSIG(st) != SIGINT && chip && time(NULL) - began < 20) {
		Set s[] = {{"force_software_renderer", 1}, {"crispy_smoothscaling", 0}, {"crispy_vsync", 0}};
		put(under("crispy-doom", "crispy-doom.cfg"), s, 3);
		setenv("SDL_FRAMEBUFFER_ACCELERATION", "0", 1);      /* (or SDL shows the finished picture by the same driver) */
		st = engine(a);
	}
	if (st == -1 || !WIFEXITED(st))
		return 1;
	return WEXITSTATUS(st);
}

int main(int argc, char **argv)
{
	static Wad all[WAD_MOST];
	char *files[64];
	int n_files = 0, freedoom = 0;
	bool choose = false, picked = false;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--")) {
			while (++i < argc && n_rest < 63)
				rest[n_rest++] = argv[i];
		} else if (!strcmp(argv[i], "--choose"))
			choose = true;
		else if (!strcmp(argv[i], "--picked"))      /* (from the window: that's the choice) */
			picked = true;
		else if (!strcmp(argv[i], "--freedoom")) {
			freedoom = 2;
			if (i + 1 < argc && (!strcmp(argv[i + 1], "1") || !strcmp(argv[i + 1], "2")))
				freedoom = atoi(argv[++i]);
		} else if (!strcmp(argv[i], "--settings")) {      /* (for the tests: only what comes before the game) */
			settings();
			return 0;
		} else if (argv[i][0] == '-') {
			printf("Usage: g4-doom [--choose | --freedoom [1|2] | FILE.wad...] [-- what Crispy Doom is told]\n");
			return strcmp(argv[i], "--help") ? 2 : 0;
		} else if (n_files < 64)
			files[n_files++] = argv[i];
	}
	if (choose)
		return window("--choose", NULL);
	int n = wad_find(all, WAD_MOST);

	if (freedoom) {
		for (int i = 0; i < n; i++)
			if (all[i].kind == (freedoom == 1 ? WAD_FREEDOOM1 : WAD_FREEDOOM2))
				return play(&all[i], NULL, 0);
		return window("--missing", "freedoom");
	}

	if (n_files) {
		static Wad w, game, addon;
		char *add[64];
		int n_add = 0;
		bool a_wad = false;
		for (int i = 0; i < n_files; i++) {
			char *full = realpath(files[i], NULL);
			size_t l = strlen(files[i]);
			if (!full)
				return window("--not-doom", files[i]);
			if (l > 4 && (!strcasecmp(files[i] + l - 4, ".deh") || !strcasecmp(files[i] + l - 4, ".bex"))) {
				add[n_add++] = full;
				continue;
			}
			WadKind k = wad_look(full, &w);
			if (k == WAD_NOT || k == WAD_OTHER)
				return window(k == WAD_NOT ? "--not-doom" : "--other-game", files[i]);
			if (k == WAD_ADDON) {
				add[n_add++] = full;
				if (!a_wad || w.maps1 || w.maps2)
					addon = w;
				a_wad = true;
			} else {
				game = w;
				game.own = strncmp(full, WAD_SHARED "/", strlen(WAD_SHARED) + 1) != 0;
				if (!picked && game.own)
					wad_remember(full);
			}
		}
		if (game.kind)
			return play(&game, add, n_add);
		const Wad *base = wad_base(all, n, &addon);
		if (!base)
			return window("--needs", addon.maps1 && !addon.maps2 ? "doom" : "doom2");
		return play(base, add, n_add);
	}

	const Wad *first = NULL;
	for (int i = 0; i < n; i++) {
		if (all[i].own)
			return window("--choose", NULL);
		if (all[i].kind == WAD_SHAREWARE)
			first = &all[i];
	}
	if (!first)
		return window("--missing", "doom");
	int r = play(first, NULL, 0);
	/* Once, after the first time: how the rest of Doom gets here. */
	const char *told = under("g4-doom", "told");
	if (!r && !there(told)) {
		int f = open(told, O_CREAT | O_WRONLY, 0644);
		if (f >= 0) {
			close(f);
			return window("--hint", NULL);
		}
	}
	return r;
}
