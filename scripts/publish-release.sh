#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Put a release made by forge/release.sh on GitHub (needs gh, signed in):
# its packages as a pre-release named packages-VERSION, then the release
# itself, vVERSION, which becomes "latest" for Software Update and the website.
#   scripts/publish-release.sh VERSION
#   scripts/publish-release.sh VERSION --hold    all of it, but vVERSION as a pre-release:
#        its CD and packages are there (a Mac installed from it finds its own packages),
#        while Software Update still offers the last release. Then, once it's been
#        tried on a real Mac:  scripts/publish-release.sh VERSION --go
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
V="${1:?a version}"; D="out/release/$V"; REPO="${G4_REPO:-G4-Linux/G4-Linux}"
# What people see, as the image's os-release has it: "G4 Linux 27 Tasman" for 2027.
name_of() {
  python3 -c 'import json, sys
v = sys.argv[2]
print(next((e.get("name") for e in json.load(open(sys.argv[1])).get("releases", []) if e.get("version") == v and e.get("name")), "G4 Linux " + v))' "$1" "$V"
}

# G4 Linux's part of the package settings by itself (none in a release made before 27's update 14).
own_settings() { [ ! -f "$D/settings-$1.tar.xz.sig" ] || printf '%s\n' "$D/settings-$1.tar.xz" "$D/settings-$1.tar.xz.sig"; }

# A package update (forge/release.sh VERSION --update N): its packages as the pre-release
# packages-VERSION-uN (packages-VERSION.N for 2026.12.x), then vVERSION's update.json
# replaced by its own, which points Software Update there. In that order, so no Mac reads
# of packages not yet uploaded.
if [ "${2:-}" = --update ]; then
  N="${3:?--update needs a number}"; F="$V-u$N"; case "$V" in 2026.*) F="$V.$N" ;; esac
  D="out/release/$F"; T="packages-$F"
  [ -f "$D/update.json.sig" ] || { echo "no update in $D: bin/forge run forge/release.sh $V --update $N" >&2; exit 1; }
  name=$(name_of "$D/update.json")
  # Its notes: release-notes/VERSION-uN.md when written, else a line saying what it is.
  un="release-notes/$F.md"
  if [ -f "$un" ]; then set -- --notes-file "$un"
  else set -- --notes "Updated packages for $name, signed with G4 Linux's release key: Software Update and g4 install them."; fi
  gh release view "$T" -R "$REPO" >/dev/null 2>&1 ||
    gh release create "$T" -R "$REPO" --prerelease --title "$name: update $N" "$@"
  (cd "$D/packages" && ls | xargs -n 40 gh release upload "$T" -R "$REPO" --clobber)
  gh release upload "$T" -R "$REPO" --clobber "$D/repos-$F.tar.xz" "$D/repos-$F.tar.xz.sig" $(own_settings "$F")
  gh release upload "v$V" -R "$REPO" --clobber "$D/update.json" "$D/update.json.sig"
  # Macs read update.json from whichever release is "latest": after Tasman, a 2026.12.5
  # hotfix's file (which lists every line) goes there too.
  latest=$(gh release view -R "$REPO" --json tagName -q .tagName 2>/dev/null || true)
  if [ -n "$latest" ] && [ "$latest" != "v$V" ]; then
    gh release upload "$latest" -R "$REPO" --clobber "$D/update.json" "$D/update.json.sig"
  fi
  echo "Published: https://github.com/$REPO/releases/tag/$T (Software Update now offers it)"
  exit 0
fi
# A held release, tried and good: it becomes "latest", and Software Update offers it.
if [ "${2:-}" = --go ]; then
  gh release edit "v$V" -R "$REPO" --prerelease=false --latest
  echo "Released: https://github.com/$REPO/releases/tag/v$V (Software Update now offers it)"
  exit 0
fi
hold=""; [ "${2:-}" = --hold ] && hold=1
[ -f "$D/update.json.sig" ] || { echo "no release in $D: bin/forge run forge/release.sh $V" >&2; exit 1; }
name=$(name_of "$D/update.json")
gh release view "packages-$V" -R "$REPO" >/dev/null 2>&1 ||
  gh release create "packages-$V" -R "$REPO" --prerelease --title "$name: packages" \
    --notes "Ready-built packages for Software Update (g4-update), signed with G4 Linux's release key. Not for downloading by hand: get the CD from the $name release."
(cd "$D/packages" && ls | xargs -n 40 gh release upload "packages-$V" -R "$REPO" --clobber)
notes="release-notes/$V.md"; [ -f "$notes" ] || notes=/dev/null
gh release create "v$V" -R "$REPO" --title "$name" --notes-file "$notes" \
  $([ -n "$hold" ] && echo --prerelease || echo --latest) \
  "$D/g4linux-$V.iso" "$D/SHA256SUMS" "$D/SHA256SUMS.sig" "$D/update.json" "$D/update.json.sig" \
  "$D/repos-$V.tar.xz" "$D/repos-$V.tar.xz.sig" $(own_settings "$V")
echo "Published: https://github.com/$REPO/releases/tag/v$V${hold:+ (held: a pre-release until --go)}"
