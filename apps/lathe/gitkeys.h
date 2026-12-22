/* SPDX-License-Identifier: GPL-2.0-or-later */
/* gitkeys.h: which of a project's own git settings are known to do no harm. No GTK here (tests/test-core.c). */
#pragma once
#include <glib.h>

/* A server's address, as most projects have: https, ssh, git or name:path. Not a folder on this
 * computer (a push would run its hooks), nor "ext::program" (git runs that). */
gboolean git_address_plain(const char *v);
/* key as "git config --list" gives it. top: the project's folder; git_dir: its .git. */
gboolean git_key_harmless(const char *key, const char *value, const char *top, const char *git_dir);
