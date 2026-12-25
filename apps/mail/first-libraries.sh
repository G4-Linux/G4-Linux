#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# first-libraries.sh LIST: what to tell the linker so that a program's libraries are searched in LIST's order (scripts/browser/library-order.py says why).
# A library that's gone, or has another name than in the list, is left out and reported. With STRICT=1 that's an error, as in G4 Linux's packages.
# browser and apps/mail have the same copy of this.
words= bad=0
for so in $(sed 's/#.*//' "$1"); do
	name=${so%%.so.*}; name=${name#lib}
	file=$(${CC:-cc} $CFLAGS $LDFLAGS -print-file-name="lib$name.so")
	case $file in
	/*) has=$(${READELF:-readelf} -d "$file" 2>/dev/null | sed -n 's/.*(SONAME).*\[\(.*\)\].*/\1/p') ;; # (libc.so is a text for the linker)
	*) has=none ;;
	esac
	if [ "${has:-$so}" = "$so" ]; then words="$words -l$name"
	else echo "first-libraries.sh: $1 has $so, here it's $has. Run scripts/browser/library-order.py again." >&2; bad=1; fi
done
[ -z "$words" ] || echo "-Wl,--push-state,--no-as-needed$words -Wl,--pop-state"
[ "$bad" = 0 ] || [ "${STRICT:-0}" = 0 ]
