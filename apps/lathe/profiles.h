/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Terminal's profiles and font (apps/terminal/terminal.h), read and never written here. */
#pragma once
#include <gtk/gtk.h>

typedef struct {
	const char *name;
	GdkRGBA fg, bg, cursor, cursor_text, sel;
	GdkRGBA bold;           /* alpha 0: bold text in the text colour */
	GdkRGBA palette[16];
	double opacity;
	gboolean dark;
} Profile;

void profiles_init(void);
int profile_count(void);
const Profile *profile_nth(int i);
const Profile *profile_find(const char *name);
const Profile *profile_default(void);

typedef struct {
	char *profile, *font;
	int font_size;
} Settings;

extern Settings settings;
void settings_load(void);
