# SPDX-License-Identifier: GPL-2.0-or-later
# Doom takes the place of Chocolate Doom. The update has brought games-fps/doom along with a
# last chocolate-doom that has no files; what the Mac's owner chose is Doom from now on, and
# the empty package goes, so that Doom can be removed in the App Store like any other app.
DB=${G4_PKGDB:-/var/db/pkg}/games-fps W=${G4_WORLD:-/var/lib/portage/world}
old=$(ls -d "$DB"/chocolate-doom-[0-9]* 2>/dev/null | head -n 1)
[ -n "$old" ] || exit 0
# (Not until both are there: a Mac may be between two steps of an update. Then again next time.)
case "$old" in *-r4[0-9][0-9]) ;; *) exit 1 ;; esac
ls -d "$DB"/doom-[0-9]* > /dev/null 2>&1 || exit 1
if grep -qx games-fps/chocolate-doom "$W" 2>/dev/null; then
	cp -p "$W" "$W.migrate" && sed 's|^games-fps/chocolate-doom$|games-fps/doom|' "$W" | sort -u > "$W.migrate" && sync -f "$W.migrate" && mv -f "$W.migrate" "$W" || exit 1
fi
${G4_EMERGE:-emerge} --unmerge --ask=n --quiet --color=n games-fps/chocolate-doom > /dev/null 2>&1
! ls -d "$DB"/chocolate-doom-[0-9]* > /dev/null 2>&1
