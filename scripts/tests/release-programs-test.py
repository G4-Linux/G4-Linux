#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the package index says for the App Store's search beyond its shelves (forge/release-index.py programs), and what the
website's copy of the shelves says is left out on purpose (site/build.py). Made-up systems, no network.

    scripts/tests/release-programs-test.py
"""
import ast, configparser, importlib.util, os, pathlib, re, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("release_index", ROOT / "forge/release-index.py")
ri = importlib.util.module_from_spec(spec); spec.loader.exec_module(ri)
fail = 0


def check(ok, what, detail=""):
    global fail
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok or not detail else f": {detail}"))
    fail |= not ok


def install(root, cpv, built, about, files=(), entries={}):
    d = root / "var/db/pkg" / cpv
    d.mkdir(parents=True)
    (d / "BUILD_TIME").write_text(f"{built}\n"); (d / "DESCRIPTION").write_text(about + "\n")
    lines = ["dir /usr/bin"] + [f"obj {f} 0123 1" for f in files]
    for name, text in entries.items():
        (root / "usr/share/applications").mkdir(parents=True, exist_ok=True)
        (root / "usr/share/applications" / name).write_text(text)
        lines.append(f"obj /usr/share/applications/{name} 0123 1")
    (d / "CONTENTS").write_text("\n".join(lines) + "\n")


ENTRY = "[Desktop Entry]\nName=X\nExec=x\n"
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t); disc, build = t / "disc", t / "build"
    install(disc, "app-editors/nano-9.0", 1, "On each Mac", ["/usr/bin/nano"])
    install(build, "app-editors/nano-9.0", 1, "On each Mac", ["/usr/bin/nano"])
    install(build, "media-gfx/magic-7.1-r2", 2, "Pictures:  any\n  of them", ["/usr/bin/convert", "/usr/bin/magic", "/usr/bin/Magic-config", "/usr/lib/libmagic.so", "/usr/share/doc/bin/no"])
    install(build, "media-libs/libfoo-1", 3, "A library", ["/usr/bin/foo-info"])
    install(build, "app-text/libbar-1", 3, "A library elsewhere", ["/usr/bin/bar2text"])
    install(build, "dev-games/onlyconfig-1", 3, "For compilers", ["/usr/bin/only-config", "/usr/bin/powerpc-unknown-linux-gnut64-only"])
    install(build, "dev-qt/tools-6", 4, "Tools", ["/usr/bin/zz"], {"org.qt.Tool.desktop": ENTRY, "hidden.desktop": ENTRY + "NoDisplay=true\n", "xfce.desktop": ENTRY + "OnlyShowIn=XFCE;\n",
            "action.desktop": ENTRY + "\n[Desktop Action a]\nNoDisplay=true\n"})
    install(build, "games-x/shared-1", 6, "Data", ["/usr/games/shared"])
    index = t / "Packages"
    names = [("app-editors/nano-9.0", 1), ("media-gfx/magic-7.1-r2", 2), ("media-libs/libfoo-1", 3), ("app-text/libbar-1", 3), ("dev-games/onlyconfig-1", 3), ("dev-qt/tools-6", 4), ("games-x/shared-1", 5)]
    header = "ARCH: ppc\nPACKAGES: 7\nURI: https://example.org"
    index.write_text("\n\n".join([header] + [f"BUILD_TIME: {b}\nCPV: {c}\nPATH: p/{c.replace('/', '--')}.gpkg.tar\nSIZE: 9" for c, b in names]).replace("SIZE: 9", "SIZE: 9\nDESC: from before\nPROGRAMS: before") + "\n")
    was = index.read_text()
    known, said = ri.programs(str(index), str(disc), str(build))
    head, blocks = ri.blocks_of(index.read_text()); f = {ri.fields(b)["CPV"]: ri.fields(b) for b in blocks}
    check(head == header and len(blocks) == 7 and (known, said) == (6, 2), "the header and every package are there", f"{known} {said}")
    check(all(f[c][k] == v for b in ri.blocks_of(was)[1] for c in [ri.fields(b)["CPV"]] for k, v in ri.fields(b).items() if k not in ("DESC", "PROGRAMS")), "all else is as it was")
    check(f["media-gfx/magic-7.1-r2"].get("PROGRAMS") == "convert magic" and f["media-gfx/magic-7.1-r2"]["DESC"] == "Pictures: any of them", "a program: its commands and its description, on one line", str(f["media-gfx/magic-7.1-r2"]))
    check(f["dev-qt/tools-6"].get("PROGRAMS") == "org.qt.Tool.desktop action.desktop zz", "what shows in Applications counts, also in a category of modules; what's hidden or another desktop's doesn't", str(f["dev-qt/tools-6"]))
    for cpv, why in (("app-editors/nano-9.0", "what's on the disc"), ("media-libs/libfoo-1", "a library with a command"), ("app-text/libbar-1", "a library in another category"), ("dev-games/onlyconfig-1", "commands for compilers alone")):
        check("PROGRAMS" not in f[cpv] and f[cpv]["DESC"] not in ("", "from before"), f"{why} isn't a program", str(f[cpv]))
    check(f["games-x/shared-1"]["PROGRAMS"] == "before" and f["games-x/shared-1"]["DESC"] == "from before", "of another build than the one installed, what was said stays", str(f["games-x/shared-1"]))
    once = index.read_text(); ri.programs(str(index), str(disc), str(build))
    check(index.read_text() == once, "a second time changes nothing")

# The website's list, by site/build.py's own function (all of build.py wants the website's pictures)
source = (ROOT / "site/build.py").read_text(encoding="utf-8")
part = next(ast.get_source_segment(source, n) for n in ast.parse(source).body if isinstance(n, ast.FunctionDef) and n.name == "store_tested")
space = {"re": re}; exec(part, space)
shelves = (ROOT / "shell/store.conf").read_text(encoding="utf-8")
whole, web = configparser.ConfigParser(interpolation=None, strict=False), configparser.ConfigParser(interpolation=None, strict=False)
whole.read_string(shelves); web.read_string(space["store_tested"](shelves))
hidden = {n for n in whole.sections() if whole[n].get("untested", "").lower() == "true"}
check(set(web.sections()) == set(whole.sections()) - hidden, "the website's list has every app but those that are left out")
check(set(filter(None, web["Store"].get("withheld", "").split(";"))) == {whole[n]["package"] for n in hidden}, "and names the packages of those", web["Store"].get("withheld", ""))
check(web["Store"]["categories"] == whole["Store"]["categories"], "its categories are the same")
check("withheld" not in space["store_tested"]("[Store]\ncategories=A;\n\n[X]\npackage=a/b\n"), "nothing left out: nothing said")
sys.exit(fail)
