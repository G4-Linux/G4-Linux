#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Does anything in a system image say who made it, or where?

  sudo python3 -I scripts/tests/image-names.py IMAGE USER MACHINE "FULL NAME" OWNER/PROJECT

check-image.sh runs it in the forge VM and asks that machine for the names, so that none is written here. It only reads:
every file but Gentoo's own tree, what is packed in it too (gz, bz2, xz, zstd, zip, tar, the text in a PNG picture), and
the names of files and what links point to. It prints a line for each of these:
  - anywhere: the build machine's user or name, the full name of its person, a link to a session;
  - in G4 Linux's own files, and in what Portage kept of each build: the person's first or last name alone, and a
    private key. In others' files such a word is somebody else, a word in a dictionary or a programming language.
The project's own address, OWNER/PROJECT, is no name.
"""
import bz2, gzip, io, lzma, os, re, stat, subprocess, sys, tarfile, zipfile, zlib
from concurrent.futures import ProcessPoolExecutor

root, user, machine, full, project = [a.strip() for a in sys.argv[1:6]]
root = root.rstrip("/")
OWN = re.compile(r"^/(etc/|root/|home/|Applications/|usr/(s?bin|libexec|share|lib)/(g4|g4linux)|boot/"
                 r"|var/db/(repos|pkg)/g4linux/|var/db/pkg/(sys-kernel/g4linux-|[^/]+/[^/]+/environment\.bz2$)|var/lib/)")
# (Made of the names of all the world's hardware; and the release key, whose own name is the address the project had
# when it was made: only who has the secret key can change it.)
NOT_OWN = {"/etc/udev/hwdb.bin", "/usr/share/g4linux/keys/g4linux-release.gpg", "/etc/portage/g4linux-gnupg/pubring.kbx"}
MOST = 1 << 30                        # nothing unpacked beyond this many bytes

def word(w): return re.escape(w.lower()).replace(r"\ ", r"[\s._,+-]{1,3}")
people = [w for w in re.split(r"\s+", full) if len(w) > 2 and w.lower() != user.lower()]
# (a short user's name, "sam", is a part of many words: only as a home folder then)
anywhere = [word(user) if len(user) > 7 else "/(home|users)/" + word(user) + r"\b"] + ([word(machine)] if len(machine) > 7 else [])
if len(people) > 1: anywhere += [word(" ".join(people)), word(people[-1] + " " + people[0])]
anywhere += [r"claude\.ai/[a-z]+/[a-z0-9_]{6}", r"claude-[s]ession"]
own = anywhere + [word(w) for w in people] + [r"begin [a-z ]*private key"]
ANYWHERE, INOWN = (re.compile("|".join(l).encode()) for l in (anywhere, own))
ADDRESS = project.lower().encode()
# What a file must hold for the slower look: the words themselves, and as two bytes a letter.
plain = {w.lower().encode() for w in people + [user, machine, "claude", "private key"] if w}
QUICK = plain | {w.decode().encode("utf-16-le")[:-1] for w in plain}

def packed(b):
    """What is packed in b, unpacked: (kind, bytes)."""
    if b[:2] == b"\x1f\x8b": yield "gz", gzip.GzipFile(fileobj=io.BytesIO(b)).read(MOST)
    elif b[:3] == b"BZh": yield "bz2", bz2.BZ2Decompressor().decompress(b, MOST)
    elif b[:6] == b"\xfd7zXZ\0": yield "xz", lzma.LZMADecompressor().decompress(b, MOST)
    elif b[:4] == b"\x28\xb5\x2f\xfd": yield "zstd", subprocess.run(["zstd", "-dc"], input=b, stdout=subprocess.PIPE, check=True).stdout
    elif b[:4] == b"PK\3\4":
        with zipfile.ZipFile(io.BytesIO(b)) as z:
            for i in z.infolist(): yield i.filename, z.read(i)
    elif b[257:262] == b"ustar":      # (its files are searched with the whole: only what is packed once more)
        with tarfile.open(fileobj=io.BytesIO(b)) as t:
            for m in t:
                if m.isfile() and m.size:
                    for kind, c in packed(t.extractfile(m).read()): yield m.name + " > " + kind, c
    elif b[:8] == b"\x89PNG\r\n\x1a\n":
        at = 8
        while at + 8 <= len(b):
            size, kind = int.from_bytes(b[at:at + 4], "big"), b[at + 4:at + 8]
            if kind in (b"zTXt", b"iTXt"):
                text = b[at + 8:at + 8 + size]
                for m in re.finditer(rb"\x78[\x01\x5e\x9c\xda]", text):      # (where zlib's data may begin)
                    try: yield "text", zlib.decompress(text[m.start():]); break
                    except zlib.error: pass
            at += size + 12

def look(b, where, rx, depth=0):
    low = b.lower()
    if any(q in low for q in QUICK):
        for form in (low, low.replace(b"\0", b"")) if b"\0" in low else (low,):
            for m in rx.finditer(form.replace(ADDRESS, b"") if ADDRESS else form):
                form_ = m.string; s = form_[max(0, m.start() - 30):m.end() + 30].decode("utf-8", "replace")
                return [f'{where} says "{m.group().decode("utf-8", "replace")}": ...{" ".join("".join(c if c.isprintable() else " " for c in s).split())}...']
    if depth < 4:
        try:
            for kind, c in packed(b):
                found = look(c, f"{where} ({kind})", rx, depth + 1)
                if found: return found
        except Exception as e:      # (cut short on purpose, or only looks packed: said, not hidden, where it's ours)
            if rx is INOWN and not isinstance(e, (EOFError, zlib.error, lzma.LZMAError, OSError, ValueError)): return [f"{where} couldn't be unpacked: {type(e).__name__}"]
    return []

def files(batch):
    out = []
    for rel in batch:
        with open(root + rel, "rb") as f: out += look(f.read(), rel, INOWN if OWN.match(rel) and rel not in NOT_OWN else ANYWHERE)
    return out

def main():
    dev, seen, batches, batch, size, found, n = os.lstat(root).st_dev, set(), [], [], 0, [], 0
    for d, folders, names in os.walk(root):
        rel = d[len(root):]
        folders[:] = [x for x in folders if rel + "/" + x != "/var/db/repos/gentoo" and os.lstat(d + "/" + x).st_dev == dev]
        for x in folders + names:
            p = rel + "/" + x; st = os.lstat(root + p); rx = INOWN if OWN.match(p) and p not in NOT_OWN else ANYWHERE
            for what, text in (("the name of", x), ("where the link leads:", os.readlink(root + p) if stat.S_ISLNK(st.st_mode) else "")):
                m = rx.search(text.lower().encode("utf-8", "surrogateescape").replace(ADDRESS or b"\0", b""))
                if m: found.append(f"{what} {p} says \"{m.group().decode('utf-8', 'replace')}\"")
            if not stat.S_ISREG(st.st_mode) or not st.st_size or st.st_ino in seen: continue
            if st.st_nlink > 1: seen.add(st.st_ino)
            n += 1; batch.append(p); size += st.st_size
            if size > 20_000_000 or len(batch) > 1000: batches.append(batch); batch, size = [], 0
    with ProcessPoolExecutor(len(os.sched_getaffinity(0))) as pool:
        for r in pool.map(files, batches + [batch]): found += r
    if n < 1: sys.exit("no files there")
    for l in sorted(found): print(l)

if __name__ == "__main__": main()
