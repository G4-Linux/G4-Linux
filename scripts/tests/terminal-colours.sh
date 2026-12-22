#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Terminal's colours as GTK reads them, with the numbers of a region that writes a half 0.5 and of one that writes it
# 0,5 (Germany): every one must be a colour with both. In the build machine; no screen or bus is needed, and nothing is written but a folder of its own.
#   bash scripts/tests/terminal-colours.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
W="$(mktemp -d "${TMPDIR:-/var/tmp}/terminal-colours.XXXXXX")" || exit 2
trap 'rm -rf "${W:?}"' EXIT
localedef -i de_DE -f UTF-8 "$W/de_DE.UTF-8" 2>/dev/null
[ -d "$W/de_DE.UTF-8" ] || { echo "SKIP: this machine can't make a German locale (package locales)"; exit 2; }
cat > "$W/colours.c" <<'C'
#include "terminal.h"
#include <locale.h>
static int wrong;
static void bad(GtkCssProvider *p, GtkCssSection *s, GError *e, gpointer u)
{
	(void)p; (void)s; (void)u;
	if (!wrong++)
		printf("     %s\n", e->message);
}
int main(int n, char **arg)
{
	const char *l = setlocale(LC_ALL, "");
	g_autofree char *half = g_strdup_printf("%.1f", .5);
	if (n < 2 || !l || strcmp(half, arg[1])) {
		printf("FAIL %s writes a half as %s\n", l ? l : "no locale:", half);
		return 1;
	}
	profiles_init();
	g_autofree char *css = profiles_css();
	GtkCssProvider *p = gtk_css_provider_new();
	g_signal_connect(p, "parsing-error", G_CALLBACK(bad), NULL);
	gtk_css_provider_load_from_data(p, css, -1, NULL);
	printf("%s %s: %d of the colours can't be read\n", wrong ? "FAIL" : "ok  ", l, wrong);
	return wrong != 0;
}
C
# shellcheck disable=SC2046
cc -std=gnu11 -Wall -Wextra -include string.h -I"$ROOT/apps/terminal" -o "$W/colours" "$W/colours.c" "$ROOT/apps/terminal/profiles.c" \
	$(pkg-config --cflags --libs gtk+-3.0 vte-2.91) || { echo "FAIL it doesn't build"; exit 1; }
failed=0
env -u LC_ALL LANG=C.UTF-8 "$W/colours" 0.5 || failed=1
env -u LC_ALL -u LC_NUMERIC LOCPATH="$W" LANG=de_DE.UTF-8 "$W/colours" 0,5 || failed=1
exit $failed
