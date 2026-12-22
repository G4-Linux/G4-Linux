#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Is every G4 Linux package in ROOT (a system image, or the build root) made from the sources as they are now?
# Runs inside the forge VM and reads only:
#
#   scripts/tests/check-sources.sh [--rebuild] [ROOT]     default: $WORK/image-root
#
# It goes by content, never by dates or versions: each package keeps the checksums of what it was made from
# (G4_SOURCES: the profile's profile.bashrc), and forge/overlay.sh --sums makes the archives again from this tree.
#   - a package made from sources in this tree: its archive is the one the tree makes now;
#   - any package of our overlay: it's the newest version there (not Gentoo's older one of the same name), and its
#     ebuild is that file, its comments apart: nothing is made from those; and where it kept checksums, its
#     downloads are the Manifest's and its ebuild's extra files are the overlay's;
#   - a package we patch (forge/portage/patches): it was built with every patch there is now, and no other. By the
#     patches' names: Portage keeps a checksum of each whole file, which a word in its description changes too.
# Prints a line for each that isn't, with its name and why, and exits 1 if there were any.
# --rebuild prints their names alone, for emerge (packages built before checksums were kept are among them, once).
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
NAMES=""; [ "${1:-}" != --rebuild ] || { NAMES=1; shift; }
SYS="${1:-$WORK/image-root}"
[ -d "$SYS/var/db/pkg/g4linux" ] || { echo "no G4 Linux system at $SYS" >&2; exit 2; }
sums="$("$ROOT/forge/overlay.sh" --sums)" && [ "$(wc -l <<<"$sums")" -gt 20 ] || { echo "forge/overlay.sh --sums failed" >&2; exit 2; }

wrong=0; right=0; unknown=0
bad() {   # bad PACKAGE WHY
  wrong=$((wrong + 1))
  if [ -n "$NAMES" ]; then echo "$1"; else echo "$1: $2"; fi
}
code() { grep -vE '^[[:space:]]*(#([^!]|$)|$)' "$1"; }      # an ebuild without comments and empty lines (#! may begin a script it writes)
for repo in "$SYS"/var/db/pkg/*/*/repository; do
  d="${repo%/repository}"; pf="${d##*/}"; cat="$(basename "$(dirname "$d")")"
  [ -d "$ROOT/overlay/$cat" ] || [ "$(cat "$repo")" = g4linux ] || continue
  pn="$(sed -E 's/-r[0-9]+$//; s/-[0-9][^-]*$//' <<<"$pf")"; pkg="$cat/$pn"; o="$ROOT/overlay/$pkg"
  case "$pkg" in
    g4linux/personal) continue ;;              # (never in a public image: check-image.sh)
    sys-kernel/g4linux-kernel*) continue ;;    # (several side by side; check-image.sh compares the kernel itself)
  esac
  newest="$(ls "$o"/*.ebuild 2>/dev/null | sort -V | tail -n 1)"; newest="${newest##*/}"; newest="${newest%.ebuild}"
  case "$(cat "$repo")" in
    g4linux|velocity) ;;       # (velocity: our repository's name until December 2026)
    *) # Gentoo's own package, where ours is newer: a driver we patch takes the place of theirs (in the same slot).
      [ -n "$newest" ] && [ "$newest" != "$pf" ] && [ "$(printf '%s\n' "$pf" "$newest" | sort -V | tail -n 1)" = "$newest" ] || continue
      slot="$(sed -nE 's/^SLOT="?([^"/ ]+).*/\1/p' "$o/$newest.ebuild" | head -n 1)"
      [ "${slot:-0}" = "$(cut -d/ -f1 "$d/SLOT")" ] || continue
      bad "$pkg" "$pf is Gentoo's, overlay/ has $newest"; continue ;;
  esac
  if [ -z "$newest" ]; then bad "$pkg" "$pf isn't in overlay/ any more"; continue; fi
  if [ "$newest" != "$pf" ]; then bad "$pkg" "$pf is installed, $newest is the newest"; continue; fi
  if ! cmp -s <(code "$d/$pf.ebuild") <(code "$o/$pf.ebuild"); then bad "$pkg" "$pf was made by another ebuild than overlay/$pkg/$pf.ebuild is now"; continue; fi
  ours="$(awk -v p="$pkg" '$1 == p { print $3 }' <<<"$sums")"
  has="$(cat "$d/G4_SOURCES" 2>/dev/null)"
  if [ -n "$ours" ]; then
    if [ -z "$has" ]; then bad "$pkg" "$pf doesn't say what it was made from (built before that was kept)"; continue; fi
    if ! awk -v s="$ours" '$1 == "archive" && $3 == s { ok = 1 } END { exit !ok }' <<<"$has"; then
      bad "$pkg" "$pf was made from other sources than this tree's"; continue
    fi
  elif [ -n "$has" ]; then
    why=""
    while read -r kind name sum; do
      [ "$kind" != archive ] || grep -qE "^DIST $name .* SHA512 $sum( |$)" "$o/Manifest" 2>/dev/null || why="$why $name"
    done <<<"$has"
    if [ -n "$why" ]; then bad "$pkg" "$pf was made from other archives than its Manifest's:$why"; continue; fi
    f="$(awk '$1 == "files" { print $2 }' <<<"$has")"
    if [ -n "$f" ] && [ "$f" != "$(cd "$o/files" 2>/dev/null && find . -type f ! -name '*.pyc' -print0 | LC_ALL=C sort -z | xargs -0 -r sha512sum | sha512sum | cut -d' ' -f1)" ]; then
      bad "$pkg" "$pf was made with other files than overlay/$pkg/files holds now"; continue
    fi
  elif [ "$pkg" = g4linux/icons ]; then
    bad "$pkg" "$pf doesn't say what it was made from (built before that was kept)"; continue
  else
    unknown=$((unknown + 1))      # (a list of programs, or another project's program from before checksums were kept)
  fi
  right=$((right + 1))
done
declare -A want=()
for p in "$ROOT"/forge/portage/patches/*/*/; do
  cat="$(basename "$(dirname "$p")")"
  names="$(ls "$p" | grep -E '\.(patch|diff)$')" || continue
  for pf in $(patched_installed "$SYS" "$cat" "$(basename "$p")"); do want[$cat/$pf]+="$names"$'\n'; done
done
for k in "${!want[@]}"; do
  # (user_patch.digests: checksum, name, checksum, name..., each ended by a zero byte)
  had="$(sudo cat "$SYS/var/db/pkg/$k/user_patch.digests" 2>/dev/null | tr '\0' '\n' | awk 'NR % 2 == 0' | sort -u)"
  now="$(sort -u <<<"${want[$k]}" | sed '/^$/d')"
  [ "$had" = "$now" ] && continue
  without="$(comm -13 <(printf '%s\n' "$had") <(printf '%s\n' "$now") | paste -sd' ' -)"; more="$(comm -23 <(printf '%s\n' "$had") <(printf '%s\n' "$now") | paste -sd' ' -)"
  bad "$(sed -E 's/-r[0-9]+$//; s/-[0-9][^-]*$//' <<<"$k")" "${k#*/} was built${without:+ without $(head -c 200 <<<"$without")}${more:+ with $(head -c 200 <<<"$more"), which is gone from forge/portage/patches}"
done
[ -n "$NAMES" ] || echo "G4 Linux's packages in ${SYS##*/}: $right made from these sources ($unknown of them told by their ebuild alone), $wrong not"
[ "$wrong" = 0 ]
