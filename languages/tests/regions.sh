# SPDX-License-Identifier: GPL-2.0-or-later
# Regions for a test, made in a folder of its own: a machine without German would run a "German" test in English, and
# pass it. Source this, then:
#   regions FOLDER de_DE fr_FR...   makes them there (FOLDER/de_DE.UTF-8) and sets LOCPATH; 77 (skipped) if one can't be
regions() {
	local d=$1 l; shift; mkdir -p "$d"
	for l; do
		[ -d "$d/$l.UTF-8" ] || localedef -i "$l" -f UTF-8 "$d/$l.UTF-8" 2>/dev/null
		# (localedef can grumble and still make it: ask the C library, which answers "C" for one it hasn't got)
		LOCPATH=$d LC_ALL=$l.UTF-8 locale charmap 2>/dev/null | grep -qx UTF-8 ||
			{ echo "SKIPPED: the region $l can't be made here (localedef)" >&2; return 77; }
	done
	export LOCPATH=$d
}
