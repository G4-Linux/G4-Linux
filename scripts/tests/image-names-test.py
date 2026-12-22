#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""image-names.py on made-up images: each kind of place it must refuse, one at a time, and those it must let through.

Runs in the forge VM (it needs zstd), a few seconds: python3 scripts/tests/image-names-test.py
The names are made up. Prints a line for each and exits 1 if one isn't as wanted.
"""
import bz2, gzip, io, lzma, os, subprocess, sys, tarfile, tempfile, zipfile, zlib
tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "image-names.py"); bad = n_all = 0
def run(files, links=()):
    with tempfile.TemporaryDirectory() as t:
        for p, b in files.items():
            os.makedirs(os.path.dirname(t + p), exist_ok=True); open(t + p, "wb").write(b)
        for p, to in links: os.makedirs(os.path.dirname(t + p), exist_ok=True); os.symlink(to, t + p)
        r = subprocess.run([sys.executable, "-I", tool, t, "arohangata", "kauri-forge", "Aroha Ngata", "arngata77/G4-Linux"], capture_output=True, text=True)
        return r.stdout.replace(t, "") + r.stderr
def png(kind, data):
    c = lambda k, d: len(d).to_bytes(4, "big") + k + d + zlib.crc32(k + d).to_bytes(4, "big")
    return b"\x89PNG\r\n\x1a\n" + c(b"IHDR", b"\0" * 13) + c(kind, data) + c(b"IEND", b"")
def tar(name, data):
    o = io.BytesIO()
    with tarfile.open(fileobj=o, mode="w") as t: i = tarfile.TarInfo(name); i.size = len(data); t.addfile(i, io.BytesIO(data))
    return o.getvalue()
def zipped(name, data):
    o = io.BytesIO()
    with zipfile.ZipFile(o, "w", zipfile.ZIP_DEFLATED) as z: z.writestr(name, data)
    return o.getvalue()
def refuse(what, files, links=(), want=1):
    global bad, n_all; n_all += 1; out = run(files, links); n = len(out.splitlines()); ok = n == want and "Traceback" not in out; bad += not ok
    print(("ok    " if ok else "FAIL  ") + what + (": " + out.strip()[:150] if out else ""))
def allow(what, files, links=()): refuse("let through: " + what, files, links, 0)
N = b"made in /home/arohangata.guest/work/build"; F = b"by Aroha Ngata, with care"; O = "/usr/share/g4linux/x"; T = "/usr/share/other/x"
refuse("the user in anybody's file", {T: N}); refuse("the full name in anybody's file", {T: F}); refuse("in capitals, the other way round", {T: b"NGATA, AROHA"})
refuse("a dot between", {T: b"aroha.ngata at home"}); refuse("the machine's name", {T: b"root@kauri-forge"}); refuse("first name alone in ours", {O: b"(Aroha, 18 December)"})
refuse("last name alone in ours", {O: b"mrs_ngata"}); refuse("a private key in ours", {"/etc/g4/x": b"-----BEGIN OPENSSH PRIVATE " + b"KEY-----"}); refuse("a link to a session", {T: b"https://claude." + b"ai/code/session_01abc"})
for k, f in (("gz", gzip.compress), ("bz2", bz2.compress), ("xz", lzma.compress), ("zstd", lambda b: subprocess.run(["zstd", "-qc"], input=b, stdout=subprocess.PIPE).stdout)):
    refuse(k, {"/var/db/pkg/a/b-1/environment." + k: f(b"declare -x SUDO_USER=\"arohangata\"\n")})
refuse("xz in a tar in gz", {T: gzip.compress(tar("in.xz", lzma.compress(N)))}); refuse("the owner in a tar's header", {T: lzma.compress(tar("arohangata", b"x"))}); refuse("zip in a zip", {T: zipped("a.zip", zipped("b", N))})
refuse("a picture's packed text", {O + ".png": png(b"zTXt", b"Author\0\0" + zlib.compress(F))}); refuse("the same, iTXt", {O + ".png": png(b"iTXt", b"Author\0\1\0en\0Auteur\0" + zlib.compress(F))})
refuse("two bytes a letter", {T: b"\0" + "Aroha Ngata".encode("utf-16-le")}); refuse("the same, big end first", {T: "Aroha Ngata".encode("utf-16-be")}); refuse("a file's name", {"/home/arohangata/x": b"x"})
refuse("where a link leads", {T: b"x"}, [("/usr/lib/modules/7/build", "/home/arohangata.guest/work/build/linux")]); refuse("two files, two lines", {T: N, O: F}, want=2)
refuse("a broken archive of ours", {O: b"PK\3\4" + b"x" * 90})
allow("the project's address, in ours", {O: b"REPO=arngata77/G4-Linux https://github.com/arngata77/G4-Linux/issues"}); allow("somebody else's first name", {T: b"Aroha Tane, Moana Ngata"})
refuse("the address' account by itself", {O: b"ask arngata77"}); allow("Gentoo's tree", {"/var/db/repos/gentoo/x": N, T: b"x"}); allow("an empty file", {T: b"", T + "2": b"x"}); refuse("a saved environment with another address", {"/var/db/pkg/sys-libs/glibc-2/environment.bz2": bz2.compress(b"declare -x U=\"https://github.com/arngata77/Other\"\n")}); allow("one with this address", {"/var/db/pkg/sys-libs/glibc-2/environment.bz2": bz2.compress(b"declare -x U=\"https://github.com/arngata77/G4-Linux/issues\"\n")})
allow("the release key's own name", {"/etc/portage/g4linux-gnupg/pubring.kbx": b"G4 Linux releases (https://github.com/arngata77/Other)", "/usr/share/g4linux/keys/g4linux-release.gpg": b"G4 Linux releases (https://github.com/arngata77/Other)"}); allow("the made-up person of the tests", {T: b"Aroha"})
allow("others' packed files that are cut short", {T: gzip.compress(b"x" * 999)[:-9]})
print(f"{n_all} places, all as wanted" if not bad else f"{bad} of {n_all} places NOT as wanted"); sys.exit(bad > 0)
