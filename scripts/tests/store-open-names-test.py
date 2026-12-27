#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""store-needed-check.sh finds an app that couldn't be opened: whose open= in the list names a program
that its packages don't have, or whose entries for Launchpad all start one that isn't there. And one that
couldn't be installed, because a Mac's Portage refuses a package it needs by its keywords. On made-up
packages, a made-up disc, and a list and a profile of its own.
  bin/forge run scripts/tests/store-open-names-test.py"""
import io, os, subprocess, sys, tarfile, tempfile
here = os.path.dirname(os.path.abspath(__file__)); bad = 0
top = tempfile.TemporaryDirectory(); T = top.name; pkgs, disc = T + "/pkgs", T + "/disc"; index = ["PACKAGES: 0"]

def check(ok, what, more=""):
    global bad
    print(("ok    " if ok else "FAIL  ") + what + ("" if ok else f": {more}")); bad += not ok
def add(tar, name, data=b"", mode=0o644, link=None):
    m = tarfile.TarInfo(name); m.mode = mode; m.size = len(data)
    if link: m.type, m.linkname, m.size = tarfile.SYMTYPE, link, 0
    tar.addfile(m, io.BytesIO(data))
def package(cpv, files, needs="", marks="ppc", after=""):
    """a package as Portage makes them: {path: its text, a link's "-> target", or None for a program}"""
    raw = io.BytesIO(); pf = cpv.split("/")[1]
    with tarfile.open(fileobj=raw, mode="w") as t:
        for path, what in files.items():
            if what is None: add(t, "image" + path, b"\x7fELF", 0o755)
            elif what.startswith("-> "): add(t, "image" + path, link=what[3:])
            else: add(t, "image" + path, what.encode())
    image = subprocess.run(["zstd", "-qc"], input=raw.getvalue(), stdout=subprocess.PIPE, check=True).stdout
    os.makedirs(f"{pkgs}/{cpv.split('/')[0]}", exist_ok=True)
    with tarfile.open(f"{pkgs}/{cpv}-1.gpkg.tar", "w") as t:
        add(t, pf + "/gpkg-1"); add(t, pf + "/image.tar.zst", image); add(t, pf + "/Manifest", b"after it\n" * 99)
    index.append(f"CPV: {cpv}\nBUILD_TIME: 1\nPATH: {cpv}-1.gpkg.tar\nSLOT: 0\nKEYWORDS: {marks}\nRDEPEND: {needs}\nPDEPEND: {after}")
def entry(name, runs, more=""):
    return f"[Desktop Entry]\nType=Application\nName={name}\nExec={runs}\n{more}[Desktop Action New]\nExec=nothing-here\n"
A = "/usr/share/applications/"

os.makedirs(disc + "/usr/bin"); os.makedirs(disc + "/var/db/pkg/g4linux/tools-1")
for f in ("g4-terminal", "g4-calc", "env"): open(f"{disc}/usr/bin/{f}", "w").close(); os.chmod(f"{disc}/usr/bin/{f}", 0o755)
os.symlink("/usr/bin/g4-calc", disc + "/usr/bin/calc"); os.symlink("/usr/bin/gone", disc + "/usr/bin/dangling")
package("games/good-1", {"/usr/bin/good": None, A + "good.desktop": entry("Good", 'env A=b good --new "a file" %U')})
package("games/link-1", {"/usr/bin/link": "-> ../lib/link/run", "/usr/lib/link/run": None})
package("games/loop-1", {"/usr/bin/loop": "-> pool", "/usr/bin/pool": "-> loop"})
package("games/needs-1", {A + "needs.desktop": entry("Needs", "engine")}, ">=games/engine-1")
package("games/engine-1", {"/usr/games/bin/engine": None, A + "engine-setup.desktop": entry("Engine Setup", "engine-setup")})
package("games/wrong-1", {"/usr/bin/right2": None, A + "right.desktop": entry("Right", "right2"), A + "wrong.desktop": entry("Wrong", "right")})
package("games/text-1", {"/usr/bin/text": "not a program"})
package("games/unseen-1", {"/usr/bin/unseen": None, A + "unseen.desktop": entry("Unseen", "/usr/bin/unsean")})
package("games/helper-1", {"/usr/bin/helper": None, A + "helper.desktop": entry("Helper", "helpr", "NoDisplay=true\n")})
package("games/shell-1", {"/usr/bin/shell": None})
T_ = "~amd64 ~ppc"      # (being tested on PowerPC)
package("qt/base-6.1-r2", {}, marks=T_, after="~qt/words-6.1"); package("qt/words-6.1", {}, marks=T_)
package("games/direct-1", {"/usr/bin/direct": None}, "qt/base"); package("games/sound-1", {}, "|| ( qt/base:0 kde/base )")
package("games/through-1", {"/usr/bin/through": None}, "games/sound"); package("games/either-1", {"/usr/bin/either": None}, "|| ( qt/base games/good )")
package("games/itself-1", {"/usr/bin/itself": None}, marks=T_); package("games/other-1", {"/usr/bin/other": None}, marks="~amd64")
open(pkgs + "/Packages", "w").write("\n\n".join(index) + "\n")

def allow(*lines): open(T + "/keywords", "w").write("# made up\n" + "\n".join(lines) + "\n")
allow()
def run(apps, *args):
    open(T + "/store.conf", "w").write("[Store]\nname=x\n\n" + "\n".join(f"[{n}]\npackage={p}\nopen={o}\n{m}" for n, p, o, m in apps))
    r = subprocess.run(["bash", here + "/store-needed-check.sh", *args], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       env={**os.environ, "G4_STORE_CONF": T + "/store.conf", "STORE_PKGDIR": pkgs, "G4_IMAGE_VDB": disc + "/var/db/pkg", "G4_BUILDROOT_VDB": "none", "G4_KEYWORDS": T + "/keywords"})
    return r.returncode, r.stdout
def one(package, opens, more="", *args):
    code, said = run([("App", package, opens, more)], *(args or ("--release",)))
    return code, [l for l in said.splitlines() if l[:4] != "ok  " and "[App]" in l], said

for p, o, what in (("games/good", "good", "a program that's there"), ("games/good", "g4-terminal --title=x -x good -v", "one in Terminal"),
                   ("games/link", "link", "a link to a program"), ("games/shell", "/usr/bin/shell", "one by its whole path"),
                   ("g4linux/tools", "g4-calc", "one on the disc"), ("g4linux/tools", "calc", "a link on the disc"),
                   ("games/good", "", "an app without an Open")):
    code, lines, said = one(p, o); check(code == 0 and not lines, f"nothing said of {what}", said)
for p, o, prog, what in (("games/wrong", "right", "right", "a program by a name it hasn't"), ("games/good", "g4-terminal -x god", "god", "a wrong one in Terminal"),
                         ("games/good", "g4-termnal -x good", "g4-termnal", "a wrong Terminal"), ("games/loop", "loop", "loop", "a link that goes nowhere"),
                         ("games/text", "text", "text", "a file that isn't a program"), ("g4linux/tools", "g4-clac", "g4-clac", "a wrong one of the disc's"),
                         ("g4linux/tools", "dangling", "dangling", "a link on the disc to nothing"), ("games/shell", "/opt/shell", "/opt/shell", "a wrong path")):
    code, lines, said = one(p, o)
    check(code == 1 and any(l.startswith("FAIL") and f"Open starts {prog}," in l for l in lines), f"found: {what}", said)
code, lines, said = one("games/needs", "engine")
check(code == 0 and [l[:4] for l in lines] == ["NOTE"] and "engine-setup" in lines[0], "a program that comes with it counts; a dead entry beside it is a NOTE", said)
code, lines, said = one("games/wrong", "right2")
check(code == 0 and len(lines) == 1 and "wrong.desktop" in lines[0], "one dead entry beside one that works is a NOTE", said)
code, lines, said = one("games/unseen", "unseen")
check(code == 1 and any(l.startswith("FAIL") and "no entry in Launchpad" in l for l in lines), "found: an app whose only entry is dead", said)
code, lines, said = one("games/helper", "helper")
check(code == 0 and [l[:4] for l in lines] == ["NOTE"], "a dead entry that isn't to be shown is a NOTE", said)
code, lines, said = one("games/wrong", "right", "untested=true\n")
check(code == 0 and any("(hidden)" in l and "Open starts right," in l for l in lines), "a hidden app's is said, and doesn't stop the release", said)
code, lines, said = one("games/wrong", "right", "untested=true\n", "games/wrong")
check(code == 1 and any(l.startswith("FAIL") for l in lines), "but fails when that app is asked for by name", said)
code, said = run([("One", "games/good", "good", ""), ("Two", "games/good", "goood", "shares=One\n")], "--release")
check(code == 1 and "[Two]" in said and "[One]" not in said, "two apps of one package, each by itself", said)

# What a Mac's Portage refuses by a package's keywords, and what our profile allows.
def refused(package, *lines):
    allow(*lines); code, _, said = one(package, package.split("/")[1]); allow()
    return sorted({l.split(" a Mac refuses ")[1].split(",")[0] for l in said.splitlines() if l.startswith("FAIL") and " a Mac refuses " in l}), code, said
both = ["qt/base-6.1-r2", "qt/words-6.1"]
for package_, lines, want, what in (
        ("games/direct", (), both, "found: a package in testing, and the one that comes after it"),
        ("games/direct", ("<qt/base-9999 ~ppc",), both[1:], "found: a line for one of the two is not enough"),
        ("games/direct", ("<qt/base-9999 ~ppc", "qt/words ~ppc"), [], "a line for each, and it's taken"),
        ("games/through", (), both, "found: through another package, the only one there of two"),
        ("games/either", (), [], "one of two that's refused doesn't matter, if the other is taken"),
        ("games/itself", (), ["games/itself-1"], "found: the app's own package"),
        ("games/itself", ("games/itself ** # any",), [], "allowed without any keyword"),
        ("games/other", ("games/other ~ppc",), ["games/other-1"], "found: one without a word on PowerPC isn't in testing there"),
        ("games/other", ("games/other **",), [], "but ** allows it"),
        ("games/direct", ("=qt/base-6.1* ~ppc", ">=qt/words-6.1 ~ppc"), [], "lines for some versions, this one among them"),
        ("games/direct", ("=qt/base-6.1 ~ppc", "~qt/base-6.2 ~ppc", ">qt/words-6.1 ~ppc", "<qt/words-6.1 ~ppc"), both, "found: lines for other versions only"),
        ("games/direct", ("~qt/base-6.1 ~ppc", "<=qt/words-6.1 ~ppc"), [], "any revision of a version")):
    got, code, said = refused(package_, *lines); check(got == want and code == (1 if want else 0), what, said)
sys.exit(bool(bad))
