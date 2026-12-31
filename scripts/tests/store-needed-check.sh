#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Each App Store add-on's libraries, against what installing it would give: every shared
# library (soname) its packages need (REQUIRES in the binary packages' index) must be on the
# disc (its installed packages' PROVIDES) or come with the add-on, through the dependencies
# its packages declare (RDEPEND, followed). A library a build picked up on its own, without
# declaring it (an "automagic" dependency), is in the build root, so it builds and runs there,
# but not on a Mac: this finds it. (wxGTK linked libxkbcommon that way, so FileZilla, from
# the App Store, could not start.)
# And each package its packages declare, followed the same way, must be on the disc or have a
# binary package: Portage on a Mac refuses to install the add-on otherwise. (Frozen-Bubble's
# Perl modules were in the build root, but had no binary packages.)
# And a Mac's Portage must take each: one that Gentoo hasn't marked as tested on PowerPC needs a
# line in our own profile, overlay/profiles/g4linux/powerbook-g4/package.accept_keywords, which every
# Mac has. (Qt's lines went with the last program on the disc that used it. SuperTux, mGBA and FCEUX
# were on the shelves, with all their packages, and couldn't be installed on any Mac with 27.)
# And each of those packages must be the one the release would take: for a package that is
# installed in the build root, forge/release.sh takes that version's, so a newer one that was
# only put among the binary packages would never reach the App Store. Nor would one that has
# an ebuild in overlay/ but was never built. (goffice, which shows numbers right, XBoard,
# which brings an opponent, and openMSX were like that.)
# And the program that Open starts (open= in shell/store.conf) must be in what the app brings or
# on the disc: looked up in the packages themselves, for every app in the list. (Freeciv's was
# called freeciv-sdl there, and is freeciv-sdl2: it installed, and Open did nothing.) So must the
# program of its entry in Launchpad: GLib leaves out an entry whose program is missing. An app
# whose own entries are all like that fails; a single one is a NOTE.
#   bin/forge run scripts/tests/store-needed-check.sh [CATEGORY/NAME...]
#     (default: every package= in shell/store.conf with a binary package, but before= ones)
#   bin/forge run scripts/tests/store-needed-check.sh --release
#     as forge/release.sh runs it before it starts: also fails for an app that has no package at
#     all; what's wrong with a hidden one (untested=true) is said, but doesn't fail
#   STORE_PKGDIR=DIR[:DIR...]  binary packages elsewhere than the build root's ($WORK/binpkgs);
#                      several: the first one's build of a package wins
#   G4_STORE_CONF=FILE another list than shell/store.conf
#   G4_KEYWORDS=FILE   other keywords than our profile's
#   G4_STORE_ENTRIES=FILE  also writes down there, as JSON, which entries for Launchpad and which icons
#                      each app would bring to a Mac (for store-names.py)
#   G4_IMAGE_VDB=DIR   the disc's installed-package database ($WORK/image-root/var/db/pkg)
#   G4_BUILDROOT_VDB=DIR  the build root's (its var/db/pkg); "none": not the release's choice
#                      (packages that are only being tried, not in the build root yet)
# Exit status 1, with each missing library and who needs it, and each package the release
# would take an older one of, if there is any.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
python3 - "${STORE_PKGDIR:-$WORK/binpkgs}" "${G4_IMAGE_VDB:-$WORK/image-root/var/db/pkg}" \
	"${G4_BUILDROOT_VDB:-$BR/var/db/pkg}" "$ROOT/overlay" "${G4_STORE_CONF:-$ROOT/shell/store.conf}" "$@" <<'PY'
import functools, json, os, re, shlex, subprocess, sys, tarfile

pkgdir, vdb, brvdb, overlay, conf, atoms = *sys.argv[1:6], sys.argv[6:]
release = atoms == ["--release"]
if release:
    atoms = []

def sonames(field):
    """'ppc_32: libfoo.so.1 libbar.so.2' (one or more ABIs) -> the set of sonames"""
    out = set()
    for tok in (field or "").split():
        if not tok.endswith(":"):
            out.add(tok)
    return out

VER = re.compile(r"-[0-9][0-9.]*[a-z]?(_(alpha|beta|pre|rc|p)[0-9]*)*(-r[0-9]+)?$")
def cp_of_cpv(cpv):
    return VER.sub("", cpv)

def dep_cps(dep):
    """the (CATEGORY/NAME, SLOT or None) a dependency string names (blockers left out)"""
    out = set()
    for tok in (dep or "").split():
        if tok.startswith("!") or tok in ("||", "(", ")") or tok.endswith("?"):
            continue
        a = re.sub(r"^[<>=~]+", "", tok)
        a = re.sub(r"\[.*$", "", a)
        a, _, slot = a.partition(":")
        if "/" not in a:
            continue
        if re.match(r"^[<>=~]", tok):
            a = VER.sub("", a.rstrip("*"))
        slot = slot.split("/")[0].rstrip("=*") or None
        out.add((a, slot))
    return out

def needs(e):
    """all that Portage brings along with a binary package (PDEPEND: after it, as Qt's translations with Qt)"""
    return " ".join(e.get(k, "") for k in ("RDEPEND", "PDEPEND", "IDEPEND"))

def dep_tree(dep):
    """a dependency string as a list of tokens, ("||", [...]) and ("&&", [...])"""
    root = []; stack = [root]; kind = "&&"
    for tok in (dep or "").split():
        if tok == "||":
            kind = "||"
        elif tok == "(":
            group = []; stack[-1].append((kind, group)); stack.append(group); kind = "&&"
        elif tok == ")":
            stack.pop()
        elif not tok.startswith("!") and not tok.endswith("?"):
            stack[-1].append(tok)
    return root

def available(cp, slot):
    if slot is None:
        return cp in on_disc or cp in pkgs
    return (cp, slot) in disc_slots or (cp, slot) in slotted

def absent(tree):
    """what a dependency tree asks for that is neither on the disc nor a binary package"""
    out = set()
    for t in tree:
        if isinstance(t, str):
            out |= {cp + (":" + slot if slot else "") for cp, slot in dep_cps(t) if not available(cp, slot)}
        elif t[0] == "&&":
            out |= absent(t[1])
        else:   # any one of them will do
            each = [absent([x]) for x in t[1]]
            if each and all(each):
                out |= min(each, key=len)
    return out

def vercmp(a, b):
    """-1, 0 or 1: Portage's order of two versions (1.2b_rc3-r4)"""
    def parts(v):
        m = re.match(r"^([0-9.]+)([a-z]?)((?:_(?:alpha|beta|pre|rc|p)[0-9]*)*)(?:-r([0-9]+))?$", v)
        nums, letter, suffixes, rev = m.groups()
        order = {"alpha": 0, "beta": 1, "pre": 2, "rc": 3, "p": 5}
        return (nums.split("."), letter, [(order[k], int(n or 0)) for k, n in
                re.findall(r"_(alpha|beta|pre|rc|p)([0-9]*)", suffixes)] + [(4, 0)], int(rev or 0))
    (na, la, sa, ra), (nb, lb, sb, rb) = parts(a), parts(b)
    for i, (x, y) in enumerate(zip(na, nb)):
        # (after the first, a number that starts with 0 is compared as a fraction is)
        x, y = (x.rstrip("0"), y.rstrip("0")) if i and "0" in (x[:1], y[:1]) else (int(x), int(y))
        if x != y:
            return 1 if x > y else -1
    x, y = (len(na), la, sa, ra), (len(nb), lb, sb, rb)
    return (x > y) - (x < y)

# What a Mac's Portage takes: marked as tested on PowerPC ("ppc"), or allowed by our profile, which every Mac has.
kwfile, allowed = os.environ.get("G4_KEYWORDS") or os.path.join(overlay, "profiles/g4linux/powerbook-g4/package.accept_keywords"), []
for line in open(kwfile):
    words = line.split("#")[0].split()
    if words:
        op, name = re.match(r"^([<>=~]*)([^:\[]+)", words[0]).groups()
        cp = VER.sub("", name.rstrip("*")) if op else name
        allowed.append((cp, op, name[len(cp) + 1:] if op else "", words[1:] or ["~ppc"]))
def taken(e):
    """whether a Mac's Portage would take this package, by its keywords"""
    cp, marks = cp_of_cpv(e["CPV"]), e.get("KEYWORDS", "").split()
    if "ppc" in marks:
        return True
    ver = e["CPV"][len(cp) + 1:]
    fits = {"": lambda v: True, "=": lambda v: ver.startswith(v[:-1]) if v.endswith("*") else vercmp(ver, v) == 0,
            "~": lambda v: vercmp(ver.split("-r")[0], v) == 0, "<": lambda v: vercmp(ver, v) < 0, "<=": lambda v: vercmp(ver, v) <= 0,
            ">": lambda v: vercmp(ver, v) > 0, ">=": lambda v: vercmp(ver, v) >= 0}
    return any("**" in ks or "~ppc" in ks and "~ppc" in marks for c, op, v, ks in allowed if c == cp and fits[op](v))
def refused(e):
    """the packages that come with this one, itself too, that a Mac's Portage wouldn't take: {package: who needs it}"""
    out, seen = {}, set()
    def package(cp, slot):
        """what would be installed for it: nothing, if the disc has it (or if there is none: absent() says that)"""
        return None if (cp in on_disc if slot is None else (cp, slot) in disc_slots) else pkgs.get(cp) if slot is None else slotted.get((cp, slot))
    def at_once(tree):
        return sum(len(t[1]) and at_once(t[1]) if not isinstance(t, str) else
                   sum(1 for d in dep_cps(t) if (p := package(*d)) and not taken(p)) for t in tree)
    def follow(e, who):
        if not taken(e):
            out.setdefault(e["CPV"], []).append(who)
        if e["CPV"] not in seen:
            seen.add(e["CPV"]); walk(dep_tree(needs(e)), cp_of_cpv(e["CPV"]))
    def walk(tree, who):
        for t in tree:
            if isinstance(t, str):
                for p in filter(None, (package(*d) for d in dep_cps(t))):
                    follow(p, who)
            elif t[0] == "&&":
                walk(t[1], who)
            else:   # one of them will do: the first that's there and taken
                there = [[x] for x in t[1] if not absent([x])]
                if there:
                    walk(min(there, key=at_once), who)
    follow(e, "the app itself")
    return out

# The binary packages: their newest build of each package, and of each of its slots; and all.
pkgs, slotted, builds = {}, {}, {}
def keep(e):
    if "CPV" not in e:
        return
    cp = cp_of_cpv(e["CPV"])
    builds.setdefault(cp, []).append(e)
    for table, key in ((pkgs, cp), (slotted, (cp, e.get("SLOT", "0").split("/")[0]))):
        if key not in table or int(e.get("BUILD_TIME", "0")) > int(table[key].get("BUILD_TIME", "0")):
            table[key] = e
for n, d in enumerate(reversed(pkgdir.split(":"))):
    # (later directories first, so that the first one's builds are kept when newer or equal)
    blocks = open(os.path.join(d, "Packages")).read().split("\n\n")
    for b in blocks[1:]:
        e = {}
        for line in b.splitlines():
            k, _, v = line.partition(": ")
            e[k] = v
        e["BUILT"] = e.get("BUILD_TIME", "")
        if n:
            e["BUILD_TIME"] = str(int(e.get("BUILD_TIME", "0")) + 1)  # (ties: the earlier directory)
        keep(e)

# The disc: its packages (and their slots) and the libraries they provide.
on_disc, disc_slots, disc_provides = set(), set(), set()
disc_use = {}      # CATEGORY/NAME -> (its USE flags that are on, all it knows)
for cat in os.listdir(vdb):
    d = os.path.join(vdb, cat)
    if not os.path.isdir(d):
        continue
    for pf in os.listdir(d):
        cp = cp_of_cpv(f"{cat}/{pf}")
        on_disc.add(cp)
        sf = os.path.join(d, pf, "SLOT")
        disc_slots.add((cp, open(sf).read().strip().split("/")[0] if os.path.exists(sf) else "0"))
        on, known = (set(open(f).read().replace("+", " ").split()) if os.path.exists(f := os.path.join(d, pf, k)) else set()
                     for k in ("USE", "IUSE"))
        disc_use[cp] = (on, known)
        p = os.path.join(d, pf, "PROVIDES")
        if os.path.exists(p):
            disc_provides |= sonames(open(p).read())

# What forge/release.sh would put in the App Store of a package: each version installed in the
# build root (the very build, or else that version's newest); of one that isn't, the newest build.
in_br = {}      # CATEGORY/NAME -> [(CATEGORY/NAME-VERSION, slot, build time)]
if brvdb != "none":
    for cat in os.listdir(brvdb):
        d = os.path.join(brvdb, cat)
        for pf in os.listdir(d) if os.path.isdir(d) else ():
            if pf.startswith("-MERGING-"):
                continue
            slot, built = ((open(os.path.join(d, pf, f)).read().strip() if os.path.exists(os.path.join(d, pf, f)) else "")
                           for f in ("SLOT", "BUILD_TIME"))
            in_br.setdefault(cp_of_cpv(f"{cat}/{pf}"), []).append((f"{cat}/{pf}", slot.split("/")[0], built))
def ours(cp, slot):
    """the newest version of our own ebuild for it in overlay/, or None"""
    d, vs = os.path.join(overlay, cp), []
    for f in os.listdir(d) if os.path.isdir(d) else ():
        if f.endswith(".ebuild"):
            m = re.search(r'^SLOT="?([^"/\n]*)', open(os.path.join(d, f)).read(), re.M)
            if m and (m[1] == slot or "$" in m[1]):
                vs.append(f[len(cp.split("/")[1]) + 1:-len(".ebuild")])
    return max(vs, key=functools.cmp_to_key(vercmp), default=None)
def newest(es):
    return max(es, key=lambda e: int(e.get("BUILD_TIME", "0") or 0))
def slot_of(e):
    return e.get("SLOT", "0").split("/")[0]
def older_taken(e):
    """why the release would not have the newest package of this one's slot, or None"""
    cp, slot = cp_of_cpv(e["CPV"]), slot_of(e)
    ver = lambda e: e["CPV"][len(cp) + 1:]
    order = functools.cmp_to_key(lambda a, b: vercmp(ver(a), ver(b)) or
                                 int(a.get("BUILD_TIME", "0") or 0) - int(b.get("BUILD_TIME", "0") or 0))
    best = max((b for b in builds[cp] if slot_of(b) == slot), key=order)
    if cp not in in_br:
        took, why = newest(builds[cp]), "the last one built"
    else:
        have = [(cpv, built) for cpv, s, built in in_br[cp] if s == slot]
        if not have:
            return f"nothing of slot {slot}, which isn't installed in the build root, but {ver(best)} is among the packages"
        took, why = None, "installed in the build root"
        for cpv, built in have:
            same = [b for b in builds[cp] if b["CPV"] == cpv]
            if not same:
                return f"nothing: there is no package of {cpv}, {why}; the newest is {ver(best)}"
            took = newest([b for b in same if b["BUILT"] == built] or same)
    own = ours(cp, slot)
    if own and vercmp(own, ver(took)) > 0 and vercmp(own, ver(best)) > 0:
        return f"{ver(took)} ({why}), not our own {own}, which has no package yet"
    if took is best:
        return None
    if took["CPV"] == best["CPV"]:
        return f"an older build of {ver(took)} ({why}), not the newest"
    return f"{ver(took)} ({why}), not {ver(best)}"

# Which programs and which entries for Launchpad a package has, out of the package itself.
BINS = ("/usr/local/bin", "/usr/local/sbin", "/usr/bin", "/usr/sbin", "/bin", "/sbin", "/usr/games/bin", "/usr/games")
disc = vdb.rstrip("/").removesuffix("/var/db/pkg")
UNPACK = {".zst": ["zstd", "-dcq"], ".xz": ["xz", "-dc"], ".bz2": ["bzip2", "-dc"], ".gz": ["gzip", "-dc"]}
@functools.cache
def files_of(path):
    """what a package (.gpkg.tar) installs: {path: a link's target, or whether it can be run}, and
    its entries for Launchpad, {path: text} (G4 Linux's own packages put theirs into /Applications at once)"""
    files, entries = {}, {}
    with tarfile.open(path) as whole:
        inner = next(m for m in whole if os.path.basename(m.name).startswith("image.tar"))
    with open(path, "rb") as f:
        f.seek(inner.offset_data)
        part = subprocess.Popen(["head", "-c", str(inner.size)], stdin=f, stdout=subprocess.PIPE)
    out = subprocess.Popen(UNPACK.get(os.path.splitext(inner.name)[1], ["cat"]), stdin=part.stdout, stdout=subprocess.PIPE)
    part.stdout.close()
    with tarfile.open(fileobj=out.stdout, mode="r|") as image:
        for m in image:
            name = "/" + m.name.partition("/")[2]
            if m.issym():
                files[name] = os.path.normpath(os.path.join(os.path.dirname(name), m.linkname))
            elif not m.isdir():
                files[name] = bool(m.mode & 0o111)
                if m.isfile() and re.match(r"/(usr/(local/)?share/applications|Applications)/.*\.desktop$", name):
                    entries[name] = image.extractfile(m).read().decode("utf-8", "replace")
    out.stdout.read()
    if out.wait() or part.wait():
        raise OSError(f"{path} can't be unpacked")
    return files, entries
def there(path, files, hops=8):
    """whether a file is there to be run: brought by the app, or on the disc"""
    got = files.get(path)
    if got is None:
        real = disc + path
        if os.path.islink(real):
            return hops > 0 and there(os.path.normpath(os.path.join(os.path.dirname(path), os.readlink(real))), files, hops - 1)
        return os.path.isfile(real) and os.access(real, os.X_OK)
    return got if isinstance(got, bool) else hops > 0 and there(got, files, hops - 1)
def lacking(command, files):
    """the programs a command line starts that aren't there: its first, and the one this starts"""
    words, out = [w for w in shlex.split(command) if not re.match(r"%[a-zA-Z]$", w)], []
    while words:
        prog, words = words[0], words[1:]
        if not any(there(p, files) for p in ([prog] if prog.startswith("/") else [f"{d}/{prog}" for d in BINS])):
            out.append(prog)
        name = os.path.basename(prog)
        if name == "g4-terminal":       # (-x PROGRAM...)
            words = words[words.index("-x") + 1:] if "-x" in words else []
        elif name in ("env", "g4-play"):        # (their own options and settings first)
            while words and (words[0].startswith("-") or name == "env" and "=" in words[0]):
                words.pop(0)
        else:
            break
    return out
def keys_of(text):
    """what an entry's [Desktop Entry] says"""
    out, here = {}, False
    for line in text.splitlines():
        if line.startswith("["):
            here = line.strip() == "[Desktop Entry]"
        elif here and "=" in line and not line.startswith("#"):
            k, v = line.split("=", 1)
            out.setdefault(k.strip(), v.strip())
    return out
def look(pkg, command, brought):
    """an app's Open and its entries, with what installing it brings: what's wrong, and notes"""
    files, entries, own, wrong, notes = {}, {}, {}, [], []
    for e in brought.values():
        at = next((p for d in pkgdir.split(":") if os.path.exists(p := os.path.join(d, e.get("PATH", "?")))), None)
        if not at:
            return [f"the package of {e['CPV']} isn't there ({e.get('PATH')})"], []
        f, d = files_of(at)
        files.update(f); entries.update(d)
        if cp_of_cpv(e["CPV"]) == pkg:
            own = d
    for p in lacking(command, files):
        wrong.append(f"Open starts {p}, which is neither in what it brings nor on the disc")
    alive = dead = 0
    for path, text in sorted(entries.items()):
        k = keys_of(text)
        if k.get("Type", "Application") != "Application" or k.get("Hidden", "").lower() == "true":
            continue
        no = lacking(k.get("Exec", ""), files) + lacking(k.get("TryExec", ""), files)
        if no:
            notes.append(f"Launchpad leaves out {os.path.basename(path)} (\"{k.get('Name', '')}\"): it starts {no[0]}, which isn't there")
        if path in own and k.get("NoDisplay", "").lower() != "true":
            alive, dead = alive + (not no), dead + bool(no)
    if dead and not alive:
        wrong.append("it would have no entry in Launchpad: none of its own starts a program that's there")
    return wrong, notes

def written_down(name, pkg, brought):
    """an app's line in G4_STORE_ENTRIES: {entry's path: [its package, text]}, and the icons' paths"""
    entries, icons = {}, []
    for e in brought.values():
        at = next((p for d in pkgdir.split(":") if os.path.exists(p := os.path.join(d, e.get("PATH", "?")))), None)
        f, d = files_of(at) if at else ({}, {})
        entries.update({path: [cp_of_cpv(e["CPV"]), text] for path, text in d.items()})
        icons += [p for p in f if p.startswith(("/usr/share/icons/", "/usr/share/pixmaps/"))]
    return {"app": name, "package": pkg, "on the disc": pkg in on_disc, "entries": entries, "icons": icons}

def rebuilt(dep):
    """packages the disc has, but without a USE flag that a dependency asks for (net-libs/ngtcp2[gnutls]): Portage
    brings the binary package that has it in their place, so what that provides counts"""
    out = []
    for tok in (dep or "").split():
        m = re.match(r"^[<>=~]*[^!|()\[]+\[(.+)\]$", tok)
        for cp, slot in dep_cps(tok) if m else ():
            if not (cp in on_disc if slot is None else (cp, slot) in disc_slots):
                continue
            flags = {re.sub(r"\([+-]\)$", "", f) for f in m[1].split(",") if not re.match(r"[-!]|.*[?=]$", f)}
            have, known = disc_use.get(cp, (set(), set()))
            if flags & known - have:
                fit = [e for e in builds.get(cp, []) if flags & known <= set(e.get("USE", "").split())]
                if fit:
                    out.append(max(fit, key=lambda e: int(e.get("BUILD_TIME", "0") or 0)))
    return out

hidden, shown, none_at_all, opens, some = set(), set(), [], [], set(atoms)
app = {}
for line in open(conf).read().splitlines() + ["[end]"]:
    m = re.match(r"^\[(.*)\]$", line)
    if m:
        pkg = app.get("package")
        if app.get("name") not in (None, "Store") and pkg and not app.get("before"):
            (hidden if app.get("untested", "").lower() == "true" else shown).add(pkg)
            if not some or pkg in some:
                opens.append((app["name"], pkg, app.get("open", "")))
            if pkg in pkgs and not some:
                atoms.append(pkg)
            elif release and pkg not in on_disc:
                none_at_all.append((app["name"], pkg))
        app = {"name": m[1]}
    elif "=" in line and not line.lstrip().startswith("#"):
        k, v = line.split("=", 1)
        app[k.strip()] = v.strip()
atoms = sorted(set(atoms))
hidden -= shown     # (one package, two apps)
def problem(who, text):
    """says it; 1 if it counts: not for the release, if every app it's about is hidden"""
    fails = not release or any(w not in hidden for w in who)
    print("FAIL  " + text if fails else "      (hidden) " + text)
    return int(fails)

bad, asked, brings = 0, {}, {}
for name, pkg in none_at_all:
    bad += problem([pkg], f"[{name}] {pkg}: no package at all")
for atom in atoms:
    if atom in on_disc:
        continue
    if atom not in pkgs:
        bad += problem([atom], f"{atom}: no binary package in {pkgdir}")
        continue
    # What installing it brings: it, and what it declares, followed, but for what the disc has.
    # (A slot asked for is the disc's only if the disc has that slot: GTK 2 isn't GTK 3.)
    brought, todo = {}, [(atom, None)]
    while todo:
        cp, slot = todo.pop()
        if slot is None:
            if cp in on_disc:
                continue
            e = pkgs.get(cp)
        else:
            if (cp, slot) in disc_slots:
                continue
            e = slotted.get((cp, slot))
        if e is None or e["CPV"] in brought:
            continue
        brought[e["CPV"]] = e
        asked.setdefault((cp_of_cpv(e["CPV"]), slot_of(e)), (e, []))[1].append(atom)
        todo += list(dep_cps(needs(e)))
        for r in rebuilt(needs(e)):
            if r["CPV"] not in brought:
                brought[r["CPV"]] = r
                asked.setdefault((cp_of_cpv(r["CPV"]), slot_of(r)), (r, []))[1].append(atom)
    brings[atom] = brought
    have = set(disc_provides)
    for e in brought.values():
        have |= sonames(e.get("PROVIDES"))
    missing = {}
    for cpv, e in sorted(brought.items()):
        for so in sorted(sonames(e.get("REQUIRES")) - have):
            missing.setdefault(so, []).append(cp_of_cpv(cpv))
    nopkg = {}
    for cpv, e in sorted(brought.items()):
        for a in sorted(absent(dep_tree(needs(e)))):
            nopkg.setdefault(a, []).append(cp_of_cpv(cpv))
    for a, who in sorted(nopkg.items()):
        problem([atom], f"{atom}: {a}, which {', '.join(who)} depends on, has no binary package and isn't on the disc")
    no = refused(pkgs[atom])
    for cpv, who in sorted(no.items()):
        problem([atom], f"{atom}: a Mac refuses {cpv}, for {', '.join(sorted(set(who)))}: Gentoo hasn't marked it as tested on PowerPC, and our profile's package.accept_keywords has no line for it")
    if missing or nopkg or no:
        bad += int(not release or atom not in hidden)
        for so, who in sorted(missing.items()):
            problem([atom], f"{atom}: {so}, needed by {', '.join(who)}, is neither on the disc nor declared")
    else:
        print(f"ok    {atom}: {len(brought)} packages a Mac takes, all they depend on, and every library they need, on the disc or with them")
dead, down = 0, []
for name, pkg, command in opens:
    if pkg not in brings and pkg not in on_disc:
        continue        # (no package: said above, or not made yet)
    wrong, notes = look(pkg, command, brings.get(pkg, {}))
    down.append(written_down(name, pkg, brings.get(pkg, {})))
    for text in wrong:
        dead += problem([pkg], f"[{name}] {pkg}: {text}")
    for text in notes:
        print(f"NOTE  [{name}] {pkg}: {text}")
print(f"{len(opens)} apps in the list, {dead} that couldn't be opened")
if os.environ.get("G4_STORE_ENTRIES"):
    with open(os.environ["G4_STORE_ENTRIES"], "w") as f:
        json.dump(down, f)
old = 0
for (cp, slot), (e, who) in sorted(asked.items()) if brvdb != "none" else ():
    why = older_taken(e)
    if why:
        old += problem(who, f"{cp}: the release would take {why} (for {', '.join(who[:4])}{' and more' if len(who) > 4 else ''})")
print(f"{len(atoms)} add-ons checked, {bad} with something missing; "
      + (f"{len(asked)} packages, {old} that the release would take an older one of" if brvdb != "none" else "not what the release would take"))
sys.exit(1 if bad or old or dead else 0)
PY
