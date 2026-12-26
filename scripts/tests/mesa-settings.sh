#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Mesa's settings for programs, as forge/portage/patches/media-libs/mesa/0007-* shortens them for a PowerPC: read as XML, each file holds the same as
# before in the same order, but for programs whose file name ends like a Windows program's or names an x86 processor. In the forge VM, a few seconds:
#   scripts/tests/mesa-settings.sh
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
T=$(mktemp -d "$WORK/mesa-settings.XXXXXX"); trap 'rm -rf "${T:?}"' EXIT; cd "$T" || exit 1; mkdir mesa short
src=$(ls "$BR"/var/cache/distfiles/mesa-2*.tar.xz | sort -V | tail -1); [ -f "$src" ] || { echo "no source of Mesa in the build root" >&2; exit 2; }
tar -xJf "$src" --strip-components=1 -C mesa --wildcards '*/00-*.conf' '*/src/util/meson.build' '*/src/util/driconf.dtd' && patch -s -p1 -d mesa < "$(ls "$ROOT"/forge/portage/patches/media-libs/mesa/0007-*.patch)" || { echo "FAILED: the patch doesn't fit"; exit 1; }
find mesa/src -name '00-*.conf' ! -path '*/tests/*' | sort > files
while read -r f; do python3 -I mesa/src/util/drirc_short.py "$f" "short/$(basename "$f")" || { echo "FAILED: $f"; exit 1; }; done < files
python3 -I - <<'P' && echo "== passed"
import os, sys, xml.etree.ElementTree as E
def key(e): return e.tag, tuple(e.attrib.items()), (e.text or "").strip(), tuple(key(x) for x in e)
def foreign(name): return name.lower().endswith(".exe") or any(name.endswith(x) and len(name) > len(x) and not name[-len(x) - 1].islower() for x in ("x86", "x64", "x86_64", "i386", "i486", "i586", "i686", "amd64", "linux64"))
bad = total = 0; was = now = 0
for f in open("files").read().split():
    old, new = E.parse(f).getroot(), E.parse("short/" + os.path.basename(f)).getroot(); out = []
    for d in old:
        for a in list(d):
            if a.tag == "application" and foreign(a.get("executable", "")): out.append(a.get("executable")); d.remove(a)
    if key(old) != key(new): print("FAILED:", f, "has something else missing or changed"); bad = 1
    total += len(out); was += os.path.getsize(f); now += os.path.getsize("short/" + os.path.basename(f))
    if f.endswith("00-mesa-defaults.conf"): print(f"ok    the main file: {len(out)} programs left out, {sum(len(d) for d in new)} stay; {os.path.getsize(f)} -> {os.path.getsize('short/' + os.path.basename(f))} bytes")
if not total: print("FAILED: nothing was left out"); bad = 1
if not bad: print(f"ok    {len(open('files').read().split())} files of all drivers: the rest is the same in the same order; {total} left out, {was} -> {now} bytes")
sys.exit(bad)
P
