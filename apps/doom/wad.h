/* SPDX-License-Identifier: GPL-2.0-or-later */
/* wad.h: which game is in a WAD file, by what's in it, and where a person's own games are. Plain C, no libraries: g4-doom is to be in the
 * game at once. */
#pragma once
#include <limits.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum {
	WAD_NOT,                /* no WAD file, or a damaged one */
	WAD_ADDON,              /* levels, pictures or sounds for a game (a "PWAD") */
	WAD_OTHER,              /* a game of its own that isn't Doom: Heretic, Hexen, Strife */
	WAD_SHAREWARE, WAD_DOOM, WAD_ULTIMATE, WAD_DOOM2, WAD_TNT, WAD_PLUTONIA, WAD_FREEDOOM1, WAD_FREEDOOM2, WAD_FREEDM, WAD_HACX, WAD_CHEX, WAD_REKKR,
	WAD_KINDS
} WadKind;

typedef struct {
	char path[PATH_MAX];
	WadKind kind;
	bool maps1, maps2;      /* levels named as Doom's (E1M1) and as Doom II's (MAP01) are */
	bool own;               /* the person's, not one that came with G4 Linux */
} Wad;

#define WAD_MOST 64
#ifndef WAD_SHARED
#define WAD_SHARED "/usr/share/doom"
#endif

extern const char *const wad_names[WAD_KINDS];  /* the name the engine knows each game's file by, or NULL */
extern const char *const wad_titles[WAD_KINDS];

WadKind wad_look(const char *path, Wad *w);     /* fills in W */
int wad_find(Wad *all, int most);               /* every game and add-on on this Mac: the person's own first */
const char *wad_folder(void);                   /* ~/Games/Doom (it needn't be there) */
void wad_remember(const char *path);            /* opened from somewhere else: offered from then on */
const Wad *wad_base(const Wad *all, int n, const Wad *addon);   /* the game an add-on is played with, or NULL */
bool wad_dirs(char *path);                      /* makes the folders that PATH is in */
const char *wad_data(void);                     /* ~/.local/share */
