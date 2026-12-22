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
#   bin/forge run scripts/tests/store-needed-check.sh [CATEGORY/NAME...]
#     (default: every package= in shell/store.conf with a binary package, but before= ones)
#   STORE_PKGDIR=DIR[:DIR...]  binary packages elsewhere than the build root's ($WORK/binpkgs);
#                      several: the first one's build of a package wins
#   G4_IMAGE_VDB=DIR   the disc's installed-package database ($WORK/image-root/var/db/pkg)
# Exit status 1, with each missing library and who needs it, if any is missing.
set -u
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
python3 - "${STORE_PKGDIR:-$WORK/binpkgs}" "${G4_IMAGE_VDB:-$WORK/image-root/var/db/pkg}" \
	"$ROOT/shell/store.conf" "$@" <<'PY'
import os, re, sys

pkgdir, vdb, conf, atoms = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4:]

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

# The binary packages: their newest build of each package, and of each of its slots.
pkgs, slotted = {}, {}
def keep(e):
    if "CPV" not in e:
        return
    cp = cp_of_cpv(e["CPV"])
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
        if n:
            e["BUILD_TIME"] = str(int(e.get("BUILD_TIME", "0")) + 1)  # (ties: the earlier directory)
        keep(e)

# The disc: its packages (and their slots) and the libraries they provide.
on_disc, disc_slots, disc_provides = set(), set(), set()
for cat in os.listdir(vdb):
    d = os.path.join(vdb, cat)
    if not os.path.isdir(d):
        continue
    for pf in os.listdir(d):
        cp = cp_of_cpv(f"{cat}/{pf}")
        on_disc.add(cp)
        sf = os.path.join(d, pf, "SLOT")
        disc_slots.add((cp, open(sf).read().strip().split("/")[0] if os.path.exists(sf) else "0"))
        p = os.path.join(d, pf, "PROVIDES")
        if os.path.exists(p):
            disc_provides |= sonames(open(p).read())

if not atoms:
    name = pkg = before = None
    for line in open(conf).read().splitlines() + ["[end]"]:
        if re.match(r"^\[.*\]$", line):
            if name not in (None, "Store") and pkg and not before and pkg in pkgs:
                atoms.append(pkg)
            name, pkg, before = line[1:-1], None, None
        elif re.match(r"^\s*package\s*=", line):
            pkg = line.split("=", 1)[1].strip()
        elif re.match(r"^\s*before\s*=", line):
            before = line.split("=", 1)[1].strip()
    atoms = sorted(set(atoms))

bad = 0
for atom in atoms:
    if atom in on_disc:
        continue
    if atom not in pkgs:
        print(f"FAIL  {atom}: no binary package in {pkgdir}")
        bad += 1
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
        todo += list(dep_cps(e.get("RDEPEND", "")))
    have = set(disc_provides)
    for e in brought.values():
        have |= sonames(e.get("PROVIDES"))
    missing = {}
    for cpv, e in sorted(brought.items()):
        for so in sorted(sonames(e.get("REQUIRES")) - have):
            missing.setdefault(so, []).append(cp_of_cpv(cpv))
    nopkg = {}
    for cpv, e in sorted(brought.items()):
        for a in sorted(absent(dep_tree(e.get("RDEPEND", "")))):
            nopkg.setdefault(a, []).append(cp_of_cpv(cpv))
    for a, who in sorted(nopkg.items()):
        print(f"FAIL  {atom}: {a}, which {', '.join(who)} depends on, has no binary package and isn't on the disc")
    if missing or nopkg:
        bad += 1
        for so, who in sorted(missing.items()):
            print(f"FAIL  {atom}: {so}, needed by {', '.join(who)}, is neither on the disc nor declared")
    else:
        print(f"ok    {atom}: {len(brought)} packages, all they depend on, and every library they need, on the disc or with them")
print(f"{len(atoms)} add-ons checked, {bad} with something missing")
sys.exit(1 if bad else 0)
PY
