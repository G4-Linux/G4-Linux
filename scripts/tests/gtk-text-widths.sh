#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A window with a long text in it is drawn wider and narrower: for each width only the paragraphs in sight are laid out, those below once the width
# rests, and then the text is as high as it should be. On a screen of its own, natively in the VM.
#   scripts/tests/gtk-text-widths.sh [FOLDER]      FOLDER: where a GTK of ours, built for this machine, has its libgtk-3.so.0. Without it the
#                                                  machine's own GTK is tried, which lays out a hundred more for each width.
set -u; H=$(cd "$(dirname "$0")" && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/text-widths.XXXXXX") || exit 2; X=
trap 'kill $X 2> /dev/null; rm -rf "${T:?}"' EXIT
gcc -std=gnu11 -O1 -Wall -Wextra -rdynamic -o "$T/t" "$H/gtk-text-widths.c" $(pkg-config --cflags --libs gtk+-3.0) -ldl || exit 2
exec 3<> <(:); Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & X=$!
read -r -t 20 n <&3 || exit 2
export DISPLAY=:$n HOME="$T" XDG_RUNTIME_DIR="$T" NO_AT_BRIDGE=1 GTK_THEME=Adwaita GDK_BACKEND=x11 GSETTINGS_BACKEND=memory DBUS_SESSION_BUS_ADDRESS=disabled:
if [ -n "${1:-}" ]; then export LD_LIBRARY_PATH=$1; ldd "$T/t" | grep -q "$1/libgtk-3" || { echo "no libgtk-3.so.0 in $1"; exit 2; }; fi
timeout 200 "$T/t" 2> "$T/said"; r=$?
case $r in 0) echo "all passed" ;; *) head -5 "$T/said"; echo "failed ($r)"; exit 1 ;; esac
