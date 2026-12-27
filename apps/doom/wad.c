/* SPDX-License-Identifier: GPL-2.0-or-later */
/* wad.c: see wad.h. A WAD file is a list of named pieces ("lumps"). The games are told apart by pieces that only one of them has, whatever
 * the file is called: people's copies are often DOOM2(1).WAD, or tnt.wad.bak. The numbers in the file are little-endian. */
#include "wad.h"

#include <dirent.h>
#include <errno.h>
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

const char *const wad_names[WAD_KINDS] = {
	[WAD_SHAREWARE] = "doom1.wad", [WAD_DOOM] = "doom.wad", [WAD_ULTIMATE] = "doom.wad", [WAD_DOOM2] = "doom2.wad", [WAD_TNT] = "tnt.wad",
	[WAD_PLUTONIA] = "plutonia.wad", [WAD_FREEDOOM1] = "freedoom1.wad", [WAD_FREEDOOM2] = "freedoom2.wad", [WAD_FREEDM] = "freedm.wad",
	[WAD_HACX] = "hacx.wad", [WAD_CHEX] = "chex.wad", [WAD_REKKR] = "rekkrsa.wad",
};
/* (the games' own names, the same in every language) */
const char *const wad_titles[WAD_KINDS] = {      /* no-tr */
	[WAD_SHAREWARE] = "Doom", [WAD_DOOM] = "Doom", [WAD_ULTIMATE] = "The Ultimate Doom", [WAD_DOOM2] = "Doom II", [WAD_TNT] = "Final Doom: TNT: Evilution",      /* no-tr */
	[WAD_PLUTONIA] = "Final Doom: The Plutonia Experiment", [WAD_FREEDOOM1] = "Freedoom: Phase 1", [WAD_FREEDOOM2] = "Freedoom: Phase 2",      /* no-tr */
	[WAD_FREEDM] = "FreeDM", [WAD_HACX] = "HACX", [WAD_CHEX] = "Chex Quest", [WAD_REKKR] = "REKKR",      /* no-tr */
};

static uint32_t le32(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static const char *base(const char *path) { const char *s = strrchr(path, '/'); return s ? s + 1 : path; }

WadKind wad_look(const char *path, Wad *w)
{
	unsigned char head[12];
	struct stat st;
	memset(w, 0, sizeof *w);
	snprintf(w->path, sizeof w->path, "%s", path);
	if (stat(path, &st) || !S_ISREG(st.st_mode))      /* (nothing that waits: a pipe, a terminal) */
		return WAD_NOT;
	FILE *f = fopen(path, "rb");
	if (!f)
		return WAD_NOT;
	bool ok = fread(head, 1, 12, f) == 12 && (!memcmp(head, "IWAD", 4) || !memcmp(head, "PWAD", 4));
	uint32_t n = ok ? le32(head + 4) : 0, at = ok ? le32(head + 8) : 0;
	unsigned char *dir = NULL;
	ok = ok && n && n <= 65536 && (uint64_t)at + (uint64_t)n * 16 <= (uint64_t)st.st_size && !fseek(f, (long)at, SEEK_SET) &&
	     (dir = malloc((size_t)n * 16)) && fread(dir, 16, n, f) == n;
	fclose(f);
	if (!ok) {
		free(dir);
		return WAD_NOT;
	}
	enum { E1M1, E3M1, E4M1, MAP01, FREEDOOM, FREEDM, REDTNT2, CAMO1, HACX, TITLE, TITLEPIC, ENDSTRF, NAMES };
	static const char *const names[NAMES] = {"E1M1", "E3M1", "E4M1", "MAP01", "FREEDOOM", "FREEDM", "REDTNT2", "CAMO1", "HACX-R", "TITLE", "TITLEPIC", "ENDSTRF"};
	bool has[NAMES] = {false};
	for (uint32_t i = 0; i < n; i++) {
		const char *l = (const char *)dir + i * 16 + 8;
		for (int k = 0; k < NAMES; k++)
			if (!strncasecmp(l, names[k], 8))
				has[k] = true;
		if ((l[0] == 'E' || l[0] == 'e') && l[1] >= '1' && l[1] <= '9' && (l[2] == 'M' || l[2] == 'm') && l[3] >= '1' && l[3] <= '9' && !l[4])
			w->maps1 = true;
		if (!strncasecmp(l, "MAP", 3) && l[3] >= '0' && l[3] <= '9' && l[4] >= '0' && l[4] <= '9' && !l[5])
			w->maps2 = true;
	}
	free(dir);
	const char *b = base(path);
	if (head[0] == 'P' || (!has[E1M1] && !has[MAP01]))
		w->kind = WAD_ADDON;
	else if (has[ENDSTRF] || (has[TITLE] && !has[TITLEPIC]))
		w->kind = WAD_OTHER;
	else if (has[FREEDM])
		w->kind = WAD_FREEDM;
	else if (has[FREEDOOM])
		w->kind = has[MAP01] ? WAD_FREEDOOM2 : WAD_FREEDOOM1;
	else if (has[HACX])
		w->kind = WAD_HACX;
	else if (!strcasecmp(b, "chex.wad"))
		w->kind = WAD_CHEX;
	else if (!strncasecmp(b, "rekkr", 5))
		w->kind = WAD_REKKR;
	else if (has[MAP01])
		w->kind = has[REDTNT2] ? WAD_TNT : has[CAMO1] ? WAD_PLUTONIA : WAD_DOOM2;
	else
		w->kind = has[E4M1] ? WAD_ULTIMATE : has[E3M1] ? WAD_DOOM : WAD_SHAREWARE;
	return w->kind;
}

static const char *home(void)
{
	const char *h = getenv("HOME");
	if (h && h[0] == '/')
		return h;
	struct passwd *p = getpwuid(getuid());
	return p ? p->pw_dir : "/";
}

const char *wad_folder(void)
{
	static char s[PATH_MAX];
	if (!s[0])
		snprintf(s, sizeof s, "%s/Games/Doom", home());
	return s;
}

const char *wad_data(void)
{
	static char s[PATH_MAX];
	const char *x = getenv("XDG_DATA_HOME");
	if (!s[0]) {
		if (x && x[0] == '/')
			snprintf(s, sizeof s, "%s", x);
		else
			snprintf(s, sizeof s, "%s/.local/share", home());
	}
	return s;
}

bool wad_dirs(char *path)
{
	for (char *p = path + 1; (p = strchr(p, '/')); p++) {
		*p = 0;
		int r = mkdir(path, 0755);
		*p = '/';
		if (r && errno != EEXIST)
			return false;
	}
	return true;
}

static int add(Wad *all, int n, int most, const char *path, bool own)
{
	struct stat a, b;
	if (n >= most || stat(path, &a))
		return n;
	for (int i = 0; i < n; i++)      /* (the same file by another way: a link, or remembered and in the folder) */
		if (!stat(all[i].path, &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino)
			return n;
	if (wad_look(path, &all[n]) < WAD_ADDON)
		return n;
	/* A second copy of a game that's there already isn't another game. */
	for (int i = 0; i < n && all[n].kind > WAD_OTHER; i++)
		if (all[i].kind == all[n].kind)
			return n;
	all[n].own = own;
	return n + 1;
}

static int names_in_order(const struct dirent **a, const struct dirent **b) { return strcasecmp((*a)->d_name, (*b)->d_name); }

static int in_folder(Wad *all, int n, int most, const char *dir, int deep, bool own)
{
	struct dirent **e;
	int k = scandir(dir, &e, NULL, names_in_order);
	for (int i = 0; i < k; i++) {
		char p[PATH_MAX];
		const char *d = e[i]->d_name;
		size_t l = strlen(d);
		struct stat st;
		if (d[0] != '.' && (size_t)snprintf(p, sizeof p, "%s/%s", dir, d) < sizeof p) {
			if (l > 4 && !strcasecmp(d + l - 4, ".wad"))
				n = add(all, n, most, p, own);
			else if (deep > 0 && !stat(p, &st) && S_ISDIR(st.st_mode))
				n = in_folder(all, n, most, p, deep - 1, own);
		}
		free(e[i]);
	}
	if (k >= 0)
		free(e);
	return n;
}

static const char *list_file(void)
{
	static char s[PATH_MAX];
	if (!s[0] && (size_t)snprintf(s, sizeof s, "%s/g4-doom/games", wad_data()) >= sizeof s)
		s[0] = 0;
	return s;
}

static int remembered(Wad *all, int n, int most)
{
	char l[PATH_MAX];
	FILE *f = fopen(list_file(), "r");
	while (f && fgets(l, sizeof l, f)) {
		l[strcspn(l, "\n")] = 0;
		if (l[0] == '/')
			n = add(all, n, most, l, true);
	}
	if (f)
		fclose(f);
	return n;
}

void wad_remember(const char *path)
{
	static Wad all[WAD_MOST];
	struct stat a, b;
	if (strchr(path, '\n') || stat(path, &a))
		return;
	for (int i = 0, n = wad_find(all, WAD_MOST); i < n; i++)
		if (!stat(all[i].path, &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino)
			return;
	char p[PATH_MAX];
	snprintf(p, sizeof p, "%s", list_file());
	wad_dirs(p);
	FILE *f = fopen(p, "a");
	if (f) {
		fprintf(f, "%s\n", path);
		fclose(f);
	}
}

int wad_find(Wad *all, int most)
{
	char p[PATH_MAX];
	int n = in_folder(all, 0, most, wad_folder(), 3, true);
	n = remembered(all, n, most);
	/* Where Chocolate Doom looked: its people's files stay where they are. */
	const char *e = getenv("DOOMWADDIR");
	if (e && *e)
		n = in_folder(all, n, most, e, 0, true);
	if ((e = getenv("DOOMWADPATH")) && *e) {
		char *s = strdup(e), *save = NULL;
		for (char *d = s ? strtok_r(s, ":", &save) : NULL; d; d = strtok_r(NULL, ":", &save))
			n = in_folder(all, n, most, d, 0, true);
		free(s);
	}
	snprintf(p, sizeof p, "%s/Games", home());
	n = in_folder(all, n, most, p, 0, true);
	snprintf(p, sizeof p, "%s/games/doom", wad_data());
	n = in_folder(all, n, most, p, 0, true);
	n = in_folder(all, n, most, "/usr/local/share/doom", 0, true);
	n = in_folder(all, n, most, "/usr/local/share/games/doom", 0, true);
	return in_folder(all, n, most, WAD_SHARED, 0, false);
}

static const Wad *first_of(const Wad *all, int n, const WadKind *kinds)
{
	for (; *kinds; kinds++)
		for (int i = 0; i < n; i++)
			if (all[i].kind == *kinds)
				return &all[i];
	return NULL;
}

const Wad *wad_base(const Wad *all, int n, const Wad *addon)
{
	/* (Freedoom has all that Doom's levels need. The first episode alone hasn't, and its makers asked that it isn't used for them.) */
	static const WadKind one[] = {WAD_ULTIMATE, WAD_DOOM, WAD_FREEDOOM1, 0}, two[] = {WAD_DOOM2, WAD_PLUTONIA, WAD_TNT, WAD_FREEDOOM2, 0},
		any[] = {WAD_DOOM2, WAD_ULTIMATE, WAD_DOOM, WAD_FREEDOOM2, WAD_FREEDOOM1, 0};
	return first_of(all, n, addon->maps2 ? two : addon->maps1 ? one : any);
}
