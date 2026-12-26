#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The packages that an update publishes (forge/release.sh): the disc's, the App Store's add-ons, and what each of them asks for,
also at the moment it's installed. The C library asks for locale-gen then, and the disc is made without it: with no locale-gen
to be had, Portage leaves a Mac's old C library there and says that all went well.
And a package is needed in its slot: a disc with GTK 3 has nothing for an app that asks for GTK 2, though the name is the same.

    python3 scripts/tests/release-packages-test.py      (anywhere: on a small tree made for it)
"""
import os, pathlib, re, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
PICK = re.search(r"^sudo python3 - \"\$BR/var/cache/binpkgs\"[^\n]*<<'PY'\n(.*?)^PY$", (ROOT / "forge/release.sh").read_text(), re.S | re.M).group(1)
BUILT = {   # what the build machine has: what each asks for, by kind
    "sys-libs/glibc-2.43-r7": {"IDEPEND": "sys-apps/locale-gen"},
    "sys-apps/locale-gen-3.10": {"RDEPEND": "app-shells/bash"},
    "app-shells/bash-5.3": {},
    "app-crypt/pinentry-1.3.3": {"IDEPEND": ">=app-eselect/eselect-pinentry-0.7.4"},
    "app-eselect/eselect-pinentry-0.7.4-r1": {"RDEPEND": ">=app-admin/eselect-1.2.4"},
    "app-admin/eselect-1.4.30": {},
    "media-plugins/gst-plugins-soup-1.26.5": {"RDEPEND": "net-libs/soup"},
    "net-libs/soup-3": {},
    "games-puzzle/tiles-2": {"RDEPEND": "sys-libs/glibc", "IDEPEND": "app-eselect/eselect-tiles", "BDEPEND": "dev-build/meson"},
    "app-eselect/eselect-tiles-1": {},
    "dev-build/meson-1.9": {},
    "x11-libs/gtk+-3.24.52": {"SLOT": "3"},
    "x11-libs/gtk+-2.24.33-r4": {"SLOT": "2", "RDEPEND": "x11-themes/adwaita"},
    "x11-themes/adwaita-3.28": {},
    "dev-lang/lua-5.1.5-r200": {"SLOT": "5.1"},
    "dev-lang/lua-5.4.8": {"SLOT": "5.4"},
    "dev-lang/python-3.13.9": {"SLOT": "3.13"},
    "dev-lang/python-3.14.2": {"SLOT": "3.14"},
    "games-board/chess-4": {"RDEPEND": "x11-libs/gtk+:2 x11-libs/gtk+:3 >=dev-lang/lua-5.4:5.4=[deprecated] || ( dev-lang/python:3.14 dev-lang/python:3.13 )"},
}
DISC = ["sys-libs/glibc-2.43-r7", "app-shells/bash-5.3", "app-crypt/pinentry-1.3.3", "x11-libs/gtk+-3.24.52", "dev-lang/lua-5.1.5-r200", "dev-lang/python-3.13.9"]
fail = 0
def check(ok, what, detail=""):
    global fail
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else f": {detail}"))
    fail |= not ok

def installed(db, cpvs):
    for cpv in cpvs:
        (db / cpv).mkdir(parents=True)
        (db / cpv / "BUILD_TIME").write_text("1760000000\n")
        for kind, atoms in BUILT[cpv].items():
            (db / cpv / kind).write_text(atoms + "\n")

def published(ready):
    """The packages it takes, with READY of them ready-built; and those it stops for."""
    with tempfile.TemporaryDirectory() as t:
        t = pathlib.Path(t)
        pkgs, disc, stage, store = t / "br/var/cache/binpkgs", t / "image/var/db/pkg", t / "stage", t / "store.conf"
        installed(t / "br/var/db/pkg", BUILT); installed(disc, DISC); stage.mkdir()
        index = ["PACKAGES: 1"]
        for cpv in ready:
            path = f"{cpv}-1.gpkg.tar"
            (pkgs / path).parent.mkdir(parents=True, exist_ok=True); (pkgs / path).write_bytes(b"package")
            index.append(f"CPV: {cpv}\nBUILD_TIME: 1760000000\nBUILD_ID: 1\nPATH: {path}\nSLOT: {BUILT[cpv].get('SLOT', '0')}")
        (pkgs / "Packages").write_text("\n\n".join(index) + "\n\n")
        store.write_text("package=games-puzzle/tiles\npackage=games-board/chess\n")
        r = subprocess.run([sys.executable, "-", pkgs, disc, stage, store], input=PICK, text=True, capture_output=True)
        if r.returncode:
            print(r.stderr[-600:])
        lines = lambda f: (stage / f).read_text().splitlines() if (stage / f).exists() else []
        return {l.split("\t")[0] for l in lines("CHOSEN")}, lines("MISSING")

got, missing = published(BUILT)
check(set(DISC) <= got, "the disc's packages", sorted(got))
check({"sys-apps/locale-gen-3.10", "app-eselect/eselect-pinentry-0.7.4-r1"} <= got, "what they ask for when they're installed", sorted(got))
check("app-admin/eselect-1.4.30" in got, "...and what that needs itself", sorted(got))
check({"games-puzzle/tiles-2", "net-libs/soup-3", "app-eselect/eselect-tiles-1"} <= got, "the add-ons, and what they ask for", sorted(got))
check("dev-build/meson-1.9" not in got, "not what's needed only to build one", sorted(got))
check(not missing, "nothing is missing", missing)
check({"x11-libs/gtk+-2.24.33-r4", "dev-lang/lua-5.4.8"} <= got, "a package that the disc has in another slot only", sorted(got))
check("x11-themes/adwaita-3.28" in got, "...and what that needs itself", sorted(got))
check("dev-lang/python-3.14.2" not in got, "either of two will do, and the disc has one: not the other", sorted(got))
got, missing = published([c for c in BUILT if not c.startswith("sys-apps/locale-gen")])
check(any("sys-apps/locale-gen" in m for m in missing), "with no ready-built locale-gen it stops, and names it", missing)
sys.exit(fail)
