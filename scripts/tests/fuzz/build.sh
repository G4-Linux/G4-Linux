#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build fuzz targets: build.sh [TARGET...]   (all of them with none named)
# Into $FUZZ_OUT (default ~/work/fuzz/bin), from the tree this script is in.
# Engine: ours with gcc; libFuzzer with CC=clang.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; tree="$(cd "$here/../../.." && pwd)"
out="${FUZZ_OUT:-$HOME/work/fuzz/bin}"; mkdir -p "$out"
CC="${CC:-gcc}"
san="-g -O1 -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined"
case "$CC" in
  *clang*) cov="-fsanitize=fuzzer-no-link"; link="-fsanitize=fuzzer"; engine= ;;
  *) cov="-fsanitize-coverage=trace-pc"; link=; engine="$out/engine.o"
     "$CC" -g -O2 -Wall -Wextra -c -o "$engine" "$here/engine.c" ;;
esac
# target: folder of the app, its pkg-config packages, other sources of the app's, other flags
spec() {
  case "$1" in
    mail_mime|mail_text) echo "mail|glib-2.0 gio-2.0 gtk+-3.0 openssl sqlite3|util.c|" ;;
    mail_imap|mail_smtp) echo "mail|glib-2.0 gio-2.0 gtk+-3.0 openssl sqlite3|util.c mime.c|" ;;
    archive_mac) echo "archive|glib-2.0|macdecomp.c|" ;;
    archive_paths) echo "archive|gtk+-3.0 libarchive|macarc.c macdecomp.c|" ;;
    dav_reply) echo "dav|libsoup-3.0 libxml-2.0 gtk+-3.0|accounts.c|" ;;
    dav_merge) echo "dav|gtk+-3.0||" ;;
    dav_names) echo "dav|libsoup-3.0 libxml-2.0 gtk+-3.0|merge.c http.c accounts.c|" ;;
    contacts_vcard) echo "contacts|gtk+-3.0||-I$tree/apps/dav" ;;
    calendar_ics) echo "calendar|gtk+-3.0 libical libsoup-3.0 libxml-2.0|settings.c time.c recur.c birthdays.c io.c ../dav/sync.c ../dav/merge.c ../dav/http.c ../dav/accounts.c|-I$tree/apps/dav" ;;
    books_epub) echo "books|gtk+-3.0 libarchive libxml-2.0||" ;;
    photos_exif) echo "photos|gtk+-3.0 sqlite3||" ;;
    dictionary_wn) echo "dictionary|gtk+-3.0||" ;;
    mail_oauth) echo "mail|glib-2.0 gio-2.0 gtk+-3.0 openssl sqlite3|util.c|" ;;
    text_rtf) echo "text|gtk+-3.0 gtksourceview-4||" ;;
    text_doc) echo "text|gtk+-3.0 gtksourceview-4||" ;;
    shell_icon) echo "shell|gtk+-3.0||" ;;
    files_media) echo "files|gtk+-3.0 gio-unix-2.0||" ;;
    pictures_meta) echo "pictures|glib-2.0||" ;;
    today_weather) echo "today|gtk+-3.0 json-glib-1.0 libsoup-3.0||" ;;
    music_lists) echo "music|gtk+-3.0 json-glib-1.0 libsoup-3.0 taglib_c gstreamer-1.0 gstreamer-pbutils-1.0||" ;;
    shell_notes) echo "shell|gtk+-3.0||" ;;
    podcast_feed|podcast_text) echo "podcasts|glib-2.0 json-glib-1.0 libxml-2.0|notes.c|" ;;
    podcast_art) echo "podcasts|gtk+-3.0 libpng||" ;;
    podcast_search) echo "podcasts|gtk+-3.0 json-glib-1.0 libsoup-3.0 libxml-2.0|feed.c notes.c|-no-pie -Wl,--unresolved-symbols=ignore-all -Wl,-z,lazy" ;;
    lathe_syntax|lathe_edit|lathe_text) echo "lathe|glib-2.0|buf.c syntax.c place.c json.c|" ;;
    lathe_git) echo "lathe|glib-2.0|gitkeys.c|" ;;
    lathe_doc) echo "lathe|gtk+-3.0||" ;;
    maps_search) echo "maps|gtk+-3.0 json-glib-1.0 libsoup-3.0||" ;;
    maps_tiles) echo "maps|gtk+-3.0 json-glib-1.0 libsoup-3.0|services.c|" ;;
    *) [ -f "$here/targets/$1.spec" ] && cat "$here/targets/$1.spec" || { echo "no such target: $1" >&2; exit 2; } ;;
  esac
}
[ $# -gt 0 ] || set -- $(cd "$here/targets" && ls ./*.c | sed 's,^\./,,;s,\.c$,,')
for t in "$@"; do
  IFS='|' read -r app pkgs srcs flags < <(spec "$t")
  dir="$tree/apps/$app"; [ -d "$dir" ] || dir="$tree/$app"
  # functions taken out of a header too big to include: the shell's
  [ "$t" != shell_notes ] || sed -n '/^static char \*note_markup(/,/^}/p; /^static GdkPixbuf \*note_image_data(/,/^}/p' \
    "$tree/shell/notify.h" > "$out/shell_notes.part.h"
  [ "$t" != shell_icon ] || sed -n '/^static cairo_surface_t \*icon_of_window(/,/^}/{s/unsigned long/guint32/g;p}' \
    "$tree/shell/g4-shell.c" > "$out/shell_icon.part.h"
  files=(); for s in $srcs; do files+=("$dir/$s"); done
  # shellcheck disable=SC2046,SC2086
  "$CC" -std=gnu11 -w -include stdint.h -D_GNU_SOURCE $san $cov $link -I"$dir" -I"$here/targets" -I"$out" $flags $(pkg-config --cflags $pkgs) -o "$out/$t" \
    "$here/targets/$t.c" "${files[@]}" $engine $(pkg-config --libs $pkgs) -lm
  echo "built $t"
done
