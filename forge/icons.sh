#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# G4 Linux's icons, made here rather than in the emulated build (they're data, the same on
# every machine): overlay/g4linux/icons/files/build.sh, on one fixed version of WhiteSur, packed
# as g4-icons-1-rN.tar.xz where Portage keeps downloads, with its line in the Manifest. It isn't
# published anywhere by itself: whoever builds G4 Linux makes it, as they do the other g4-*.tar.gz.
# forge/overlay.sh runs this; it makes them again only when something they come from has changed.
#   bin/forge run forge/icons.sh [JOBS]
#   bin/forge run forge/icons.sh --stamp   what they'd be made from now, as one number (it's in the
#                                          package too: /usr/share/g4linux/icons/made-from)
#   bin/forge run forge/icons.sh --check   is the archive there, whole, up to date and the Manifest's?
set -euo pipefail
export LC_ALL=C
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
. "$ROOT/forge/lib.sh"
WS=2026-09-10
WS_SHA512=d80c152055759d6df932748f81c4a6e93853c78417f3e507c21c8045a39325f03bf2999be16c364febb6c5c63e7e1c57f26f593d591ee186cde83603ebd1fea9
PKG="$ROOT/overlay/g4linux/icons"
pf="$(basename "$(ls "$PKG"/*.ebuild | sort -V | tail -n 1)" .ebuild)"
name="g4-$pf.tar.xz"; out="$WORK/distfiles/$name"; src="$WORK/distfiles/WhiteSur-icon-theme-$WS.tar.gz"
for t in python3 rsvg-convert gtk-encode-symbolic-svg gtk-update-icon-cache xz; do
  command -v "$t" >/dev/null || { echo "forge/icons.sh: no $t here (Debian: librsvg2-bin, libgtk-3-bin)" >&2; exit 1; }
done

# Everything they come from: these scripts, the drawings, WhiteSur's version, and the programs that draw and pack.
stamp="$( { echo "$WS $WS_SHA512"; rsvg-convert --version; python3 --version; xz --version | head -n 1; tar --version | head -n 1
  dpkg-query -W -f '${Package} ${Version}\n' librsvg2-2 libcairo2 libgtk-3-bin libgtk-3-0t64 libgdk-pixbuf-2.0-0 libpng16-16t64 zlib1g 2>/dev/null || :
  sha256sum < "$ROOT/forge/icons.sh"
  cd "$PKG/files"; find . -type f ! -path '*__pycache__*' | sort | tr '\n' '\0' | xargs -0 sha256sum; } | sha256sum | cut -d' ' -f1)"
[ "${1:-}" != --stamp ] || { echo "$stamp"; exit 0; }

# NAME.from, beside the archive: what it was made from, and its own sum.
whole() { [ -s "$out" ] && [ "$(cat "$out.from" 2>/dev/null)" = "$stamp $(sha512sum < "$out" | cut -d' ' -f1)" ]; }
if [ "${1:-}" = --check ]; then
  [ -s "$out" ] || { echo "the icons aren't made: no $out (run forge/icons.sh)" >&2; exit 1; }
  whole || { echo "the icons are out of date or damaged: $out (run forge/icons.sh)" >&2; exit 1; }
  grep -qF "DIST $name $(stat -c %s "$out") " "$PKG/Manifest" && grep -qF " SHA512 $(sha512sum < "$out" | cut -d' ' -f1)" "$PKG/Manifest" ||
    { echo "the icons aren't the ones in $PKG/Manifest (run forge/icons.sh)" >&2; exit 1; }
  exit 0
fi

if ! whole; then
  if [ ! -s "$src" ]; then
    log "Downloading WhiteSur $WS"
    curl -fsSL --retry 3 -o "$src.part" "https://github.com/vinceliuice/WhiteSur-icon-theme/archive/refs/tags/$WS.tar.gz"
    mv "$src.part" "$src"
  fi
  echo "$WS_SHA512  $src" | sha512sum -c --quiet || { echo "$src isn't the WhiteSur the icons are made from" >&2; exit 1; }
  rm -f "$out" "$out.from"      # (a failure below leaves none, never the old ones)
  tmp="$(mktemp -d "$WORK/icons-build.XXXXXX")"
  trap 'rm -rf "${tmp:?}"' EXIT
  mkdir "$tmp/src" "$tmp/finished"; tar -xzf "$src" -C "$tmp/src"; ws="$tmp/src/WhiteSur-icon-theme-$WS"
  log "Making the icons ($pf)"
  nice bash "$PKG/files/build.sh" "$ws" "$tmp/g4-icons" "${1:-$(nproc)}"
  echo "$stamp" > "$tmp/g4-icons/usr/share/g4linux/icons/made-from"
  cp "$ws/COPYING" "$ws/AUTHORS" "$tmp/g4-icons/"; cp "$ws/README.md" "$tmp/g4-icons/README-WhiteSur.md"
  cp "$PKG/files/CREDITS.md" "$tmp/g4-icons/"
  # The same sources always give the same archive, and so the same Manifest: names in order, no
  # dates or owners, one xz thread (its output depends on how many there are).
  tar -C "$tmp" --format=gnu --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=u=rwX,go=rX \
    -cf - g4-icons | xz -T1 -6 > "$out.part"
  # The finished archive, unpacked again: no other company's mark in it, and no link to nothing.
  tar -xJf "$out.part" -C "$tmp/finished"
  python3 -B "$PKG/files/g4/marks.py" "$ws" "$tmp/finished/g4-icons"
  mv "$out.part" "$out"; echo "$stamp $(sha512sum < "$out" | cut -d' ' -f1)" > "$out.from"
fi
python3 - "$out" "$PKG/Manifest" <<'PY'
import hashlib, os, sys
path, manifest = sys.argv[1:]
data = open(path, "rb").read(); name = os.path.basename(path)
keep = [l for l in open(manifest) if l.split()[:2] != ["DIST", name]] if os.path.exists(manifest) else []
open(manifest, "w").write("".join(keep) + "DIST {} {} BLAKE2B {} SHA512 {}\n".format(
    name, len(data), hashlib.blake2b(data).hexdigest(), hashlib.sha512(data).hexdigest()))
PY
log "Packed $name ($(du -h "$out" | cut -f1))"
