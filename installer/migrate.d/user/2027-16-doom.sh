# SPDX-License-Identifier: GPL-2.0-or-later
# Chocolate Doom's icon in the Dock is Doom's now (its settings and saved games: g4-doom copies them itself).
f="${XDG_CONFIG_HOME:-$HOME/.config}/g4linux/dock.conf"
[ -f "$f" ] && grep -qx 'Exec=chocolate-doom' "$f" && ! grep -qxF '[Doom]' "$f" || exit 0
f=$(readlink -f "$f"); tmp="$f.migrate.$$"
cp -p "$f" "$tmp" && sed 's/^\[Chocolate Doom\]$/[Doom]/; s/^\(Exec\|Icon\)=chocolate-doom$/\1=g4-doom/; /^Match=/s/chocolate-doom/g4-doom/g' "$f" > "$tmp" && mv -f "$tmp" "$f" || { rm -f "$tmp"; exit 1; }
