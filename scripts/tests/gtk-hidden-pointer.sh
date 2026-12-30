#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A text field hides the pointer while one types in it. It must be there again as soon as it's moved: over the rest of the window, back in the
# field, outside, and as it comes back into the window of a program that is busy. On a screen of its own, natively in the VM.
#   scripts/tests/gtk-hidden-pointer.sh [FOLDER]      FOLDER: where a GTK of ours, built for this machine, has its libgtk-3.so.0. Without it the
#                                                     machine's own GTK is tried, which has these faults.
set -u; H=$(cd "$(dirname "$0")" && pwd); mkdir -p "$HOME/work"; T=$(mktemp -d "$HOME/work/hidden-pointer.XXXXXX") || exit 2; X=
trap 'kill $X 2> /dev/null; rm -rf "${T:?}"' EXIT
gcc -std=gnu11 -O1 -Wall -Wextra -o "$T/t" "$H/gtk-hidden-pointer.c" $(pkg-config --cflags --libs gtk+-3.0 x11 xtst xfixes) || exit 2
exec 3<> <(:); Xvfb -displayfd 3 -screen 0 1024x768x24 -nolisten tcp > /dev/null 2>&1 & X=$!
read -r -t 20 n <&3 || exit 2
export DISPLAY=:$n HOME="$T" XDG_RUNTIME_DIR="$T" NO_AT_BRIDGE=1 GTK_THEME=Adwaita GDK_BACKEND=x11 GSETTINGS_BACKEND=memory DBUS_SESSION_BUS_ADDRESS=disabled:
if [ -n "${1:-}" ]; then export LD_LIBRARY_PATH=$1; ldd "$T/t" | grep -q "$1/libgtk-3" || { echo "no libgtk-3.so.0 in $1"; exit 2; }; fi
timeout 100 "$T/t" 2> "$T/said"; r=$?
case $r in 0) echo "all passed" ;; *) head -5 "$T/said"; echo "failed ($r)"; exit 1 ;; esac
