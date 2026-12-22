/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <glib.h>

/* Does this line of output name a line of a file that's there? dir: where the program was
 * working. severity: 1 error, 2 warning, 3 note, 0 not said. */
gboolean place_find(const char *line, const char *dir, const char *root, char **path, int *l, int *c, int *severity, char **text);
/* "make[1]: Entering directory '/x'": /x, or NULL. */
char *place_dir(const char *line, gboolean *leaves);
