#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What Files says when a stick or disk doesn't open: plain words for what mount says most, and mount's own underneath. mount is really asked, with
# files that aren't what it's told. In the build VM (needs sudo for mount):
#   scripts/tests/files-disk-trouble.sh
set -u
cd "$(dirname "$0")/../.." || exit 2
sudo -n true 2>/dev/null || { echo "NOT TESTED: mount needs sudo"; exit 2; }
T=$(mktemp -d); trap 'rm -rf "${T:?}"' EXIT; bad=0
{ printf '#include <gio/gio.h>\n#include <stdio.h>\n#include <string.h>\n#define _(s) s\n#define N_(s) s\nchar *volume_trouble(const char *said);\n'; sed -n '/^char \*volume_trouble(const char \*said)$/,/^}/p' apps/files/volumes.c
  echo 'int main(int n, char **v) { (void)n; g_autofree char *s = volume_trouble(v[1]); puts(s); return 0; }'; } > "$T/trouble.c"
gcc -Wall -Wextra -Werror -fsanitize=address -o "$T/trouble" "$T/trouble.c" $(pkg-config --cflags --libs gio-2.0) || exit 1
says() { # WHAT PLAIN-WORDS SAID
	local got; got=$("$T/trouble" "$3")
	case "$got" in "$2"*$'\n\n'"$3") echo "ok   $1: ${3#*: }" ;; *) echo "FAIL $1: $got"; bad=1 ;; esac
}
asked() { sudo -n env LC_ALL=C mount "$@" "$T/at" 2>&1 | head -1 | sed 's/^mount: [^:]*: /Error mounting \/dev\/sdb2 at \/run\/media\/ana\/STICK: /'; }
mkdir "$T/at"; truncate -s 4M "$T/empty"
says "nothing that mount knows" "Its format is damaged, or one" "$(asked -o loop,ro -t vfat "$T/empty")"
says "a format that isn't there, for which it has the same words" "Its format is damaged, or one" "$(asked -o loop,ro -t nosuchfs "$T/empty")"
says "a format by name, as it can be too" "Its format is one that" "Error mounting /dev/sdb1 at /run/media/ana/STICK: unknown filesystem type 'nosuchfs'"
says "a disk that can't be read" "It couldn’t be read." "Error mounting /dev/sdb1 at /run/media/ana/STICK: can't read superblock on /dev/sdb1"
got=$("$T/trouble" "Not authorized to perform operation"); [ "$got" = "Not authorized to perform operation" ] && echo "ok   anything else stays as it is" || { echo "FAIL anything else: $got"; bad=1; }
exit $bad
