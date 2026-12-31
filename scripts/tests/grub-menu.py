#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""GRUB's menu is made anew beside a kernel's update, and whatever happens there's one that starts this Mac (forge/portage/patches/sys-boot/grub/whole-menu.patch).

  scripts/tests/grub-menu.py [PART...] [--source GRUB.tar.xz] [--mixed N] [--seed N] [--runs N] [--now]   (in the forge VM)

The real grub-mkconfig, from GRUB's source with our patch, on a disk of 32 MB with two kernels, and Debian's own grub-script-check. The parts:
  ways     what it did before it still does: the first menu, its owner and rights, a link to a menu elsewhere, a mistake in a script
  full     the disk is full, but for 0, 1, 2 ... 24 blocks: the new menu or the old one, whole, and it says which
  package  the kernel's package (its newest ebuild) with a menu that can't be made: it fails, and the old menu stays
  power    a kernel comes, the menu is made, an older kernel goes, the menu is made: the power goes after each write to the disk. By GRUB's own reading
           of it, is there a menu, and is the first kernel it names there, to the last byte? And the same where the menu can't be made: the
           kernel's package fails, and g4-update's clean-up leaves what the old menu starts
("full" and "power" show, too, how it was before: without the patch, and with a package and a clean-up that go on without a menu. That's no failure. With --now they don't.)
"""
import argparse
import glob
import os
import random
import re
import subprocess
import sys

import power_cut
from power_cut import MB, Mounted, Record, make, place, reads, sh, write

HERE = os.path.abspath(__file__)
TREE = os.path.realpath(os.path.join(os.path.dirname(HERE), "../.."))
PATCH = TREE + "/forge/portage/patches/sys-boot/grub/whole-menu.patch"
MENU = "/boot/grub/grub.cfg"
passed = failed = 0


def said(right, what, *more):
    global passed, failed
    passed, failed = passed + bool(right), failed + (not right)
    print("PASS" if right else "FAIL", what, *(() if right else more), flush=True)


def kernel(r):
    return random.Random(r).randbytes(MB)


def furnish(m, source):
    """Two kernels, GRUB's scripts, and grub-mkconfig as it's installed (mkconfig) and as it comes (before)."""
    for r in ("r23", "r24"):
        write(f"{m.at}/boot/vmlinux-7.3.9-g4linux-{r}", kernel(r))
    write(m.at + "/etc/grub.d/10_linux", """#!/bin/sh
set -e
. /usr/share/grub/grub-mkconfig_lib
echo 'set default="0"'
for k in $(ls /boot/vmlinux-* | sort -rV); do
	gettext_printf "Found linux image: %s\\n" "$k" >&2
	printf "menuentry 'G4 Linux, %s' {\\n\\tlinux\\t%s root=/dev/sda3 ro quiet\\n}\\n" "${k##*/}" "$k"
done
""", 0o755)
    # (Something else that a menu has in it, so that it is as long as one of ours, and with one kernel more takes a block more of the disk.)
    more = lambda n: write(m.at + "/etc/grub.d/41_g4linux", f"#!/bin/sh\nset -e\nyes '# (something else)' | head -c {n}\necho\n", 0o755)
    more(1)
    write(m.at + "/etc/grub.d/45_g4linux_update", "#!/bin/sh\nset -e\nexit 0\n", 0o755)
    write(m.at + "/stubs/grub-probe", "#!/bin/sh\ncase \"$*\" in *device*/*) echo /dev/sda3;; *) echo ext2;; esac\n", 0o755)
    write(m.at + "/stubs/g4-on-disk", open(TREE + "/installer/g4-on-disk").read(), 0o755)
    os.makedirs(m.at + "/tmp", exist_ok=True)
    for name, patched in (("grub-mkconfig", True), ("before", False)):
        d = f"{m.at}/tmp/{name}"
        os.makedirs(d)
        sh("tar", "-xJf", source, "-C", d, "--strip-components=1", "--wildcards", "*/util/grub-mkconfig.in")
        if patched:
            sh("patch", "-s", "-p1", "-d", d, "-i", PATCH)
        text = open(d + "/util/grub-mkconfig.in").read()
        for k, v in dict(prefix="/usr", exec_prefix="/usr", datarootdir="/usr/share", datadir="/usr/share", localedir="/usr/share/locale", sbindir="/stubs", bindir="/usr/bin", sysconfdir="/etc", PACKAGE="grub",
                         PACKAGE_NAME="GRUB", PACKAGE_VERSION="2", host_os="linux", grub_probe="grub-probe", grub_file="grub-file", grub_editenv="grub-editenv", grub_script_check="grub-script-check").items():
            text = text.replace(f"@{k}@", v)
        text = text.replace("/usr/libexec/g4linux/g4-on-disk", "/stubs/g4-on-disk")
        assert not re.search("@[a-zA-Z_]+@", text), "something of it isn't filled in"
        write(f"{m.at}/stubs/{name}", text, 0o755)
    os.makedirs(m.at + "/boot/grub")
    m.run("grub-mkconfig", "-o", MENU)
    more(5 * 4096 - 19 - os.path.getsize(m.at + MENU))
    r = m.run("grub-mkconfig", "-o", MENU)
    assert os.path.getsize(m.at + MENU) == 5 * 4096 - 20, (os.path.getsize(m.at + MENU), r.stdout)
    assert not r.returncode and whole(open(m.at + MENU, "rb").read()) == "r24", r.stdout


def whole(menu):
    """The kernel that a menu starts, or what's wrong with it."""
    if not menu:
        return "no menu"
    first = re.search(rb"^\s*linux\s+/boot/vmlinux-\S+-(r\d+) root=", menu, re.M)
    return first[1].decode() if first and menu.rstrip().endswith(b"### END /etc/grub.d/45_g4linux_update ###") else "half a menu"


def grub(disk):
    """What GRUB starts from this disk, and whether that's wrong."""
    k = whole(reads(disk, MENU))
    if not k.startswith("r"):
        return k, True
    return (k, False) if reads(disk, f"/boot/vmlinux-7.3.9-g4linux-{k}") == kernel(k) else (f"{k}, which isn't whole", True)


# ---- The parts ----
def ways(W, _):
    def mac():
        sh("cp", W + "/disk", W + "/now")
        return Mounted(W + "/now", W + "/mac")
    text = lambda m, p=MENU: open(m.at + p, "rb").read()
    boot = lambda m: sorted(os.listdir(m.at + "/boot/grub"))
    new = lambda m: write(m.at + "/boot/vmlinux-7.3.9-g4linux-r25", kernel("r25"))
    with mac() as m:
        os.unlink(m.at + MENU)
        r = m.run("grub-mkconfig", "-o", MENU)
        said(not r.returncode and whole(text(m)) == "r24" and boot(m) == ["grub.cfg"] and os.stat(m.at + MENU).st_mode & 0o777 == 0o600, "the first menu of a Mac: only root reads it", r.stdout, boot(m))
        os.chmod(m.at + MENU, 0o640), os.chown(m.at + MENU, 0, 6), new(m)
        write(m.at + MENU + ".new", "half"), os.link(m.at + MENU, m.at + MENU + ".g4-old")
        r = m.run("grub-mkconfig", "-o", MENU)
        s = os.stat(m.at + MENU)
        said(not r.returncode and whole(text(m)) == "r25" and boot(m) == ["grub.cfg"] and (oct(s.st_mode & 0o777), s.st_gid, s.st_nlink) == ("0o640", 6, 1),
             "a new kernel: it's in it, the file's rights and group are the same, and nothing is left beside it, nor of one that was cut off", r.stdout, boot(m), s)
    for what, there in (("a link to a menu elsewhere", True), ("... where there's none yet", False)):
        with mac() as m:
            new(m), os.makedirs(m.at + "/boot/other"), os.symlink("../other/menu", m.at + "/boot/grub/link")
            there and write(m.at + "/boot/other/menu", "old")
            r = m.run("grub-mkconfig", "-o", "/boot/grub/link")
            said(not r.returncode and os.path.islink(m.at + "/boot/grub/link") and whole(text(m, "/boot/other/menu")) == "r25" and os.listdir(m.at + "/boot/other") == ["menu"], f"{what}: it stays one", r.stdout)
    with mac() as m:
        new(m), os.mkfifo(m.at + "/tmp/pipe")
        r = m.run("sh", "-c", "cat /tmp/pipe > /tmp/came & grub-mkconfig -o /tmp/pipe; s=$?; wait; exit $s")
        said(not r.returncode and whole(text(m, "/tmp/came")) == "r25" and not os.path.isfile(m.at + "/tmp/pipe"), "to something that isn't a file: into it", r.stdout)
    with mac() as m:
        new(m)
        r = m.run("sh", "-c", "grub-mkconfig 2> /dev/null")
        said(not r.returncode and whole(r.stdout.encode()) == "r25", "to the terminal")
    with mac() as m:
        new(m)
        old = text(m)
        write(m.at + "/etc/grub.d/10_linux", open(m.at + "/etc/grub.d/10_linux").read().replace("root=/dev/sda3", "root="), 0o755)
        r = m.run("grub-mkconfig", "-o", MENU)
        said(r.returncode and text(m) == old, "it isn't known where the system is: it fails, and the old menu stays", r.stdout)
    for what, script in (("writes what GRUB can't read", "echo 'menuentry {'"), ("ends in the middle", "echo '# 1'; exit 1")):
        with mac() as m:
            new(m)
            old = text(m)
            write(m.at + "/etc/grub.d/42_mine", f"#!/bin/sh\n{script}\n", 0o755)
            r = m.run("grub-mkconfig", "-o", MENU)
            said(r.returncode and text(m) == old, f"a script {what}: it fails, and the old menu stays", r.stdout)


def full(W, a):
    for name in ("grub-mkconfig", "before")[:1 if a.now else 2]:
        came, wrong, spoiled = {}, [], 0
        for blocks in range(25):
            sh("cp", W + "/disk", W + "/now")
            with Mounted(W + "/now", W + "/mac") as m:
                write(m.at + "/boot/vmlinux-7.3.9-g4linux-r25", kernel("r25"))
                m.fill(blocks)
                r = m.run(name, "-o", MENU)
            k, bad = grub(W + "/now")
            what = f"{k}, and it says {'so' if (k == 'r25') == (not r.returncode) else 'something else'}"
            came[what] = came.get(what, 0) + 1
            spoiled += bad
            if bad or (k == "r25") != (not r.returncode):
                wrong.append((blocks, k, r.returncode, r.stdout[-300:]))
        what = f"the disk is full, but for 0 to 24 blocks. GRUB starts {', '.join(f'{k} ({v} times)' for k, v in came.items())}"
        if name == "before":
            print(f"     (as it was: {what}. {spoiled} of 25 without a menu that starts something)")
        else:
            said(not wrong and len(came) == 2, what, *wrong[:4])


def package_step():
    ebuild = max(glob.glob(os.path.join(TREE, "overlay/sys-kernel/g4linux-kernel/*.ebuild")), key=lambda p: [int(n) for n in re.findall(r"\d+", os.path.basename(p)[14:])])
    return os.path.basename(ebuild), re.search(r"^pkg_postinst\(\) \{.*?^\}", open(ebuild).read(), re.S | re.M)[0]


def package(W, _):
    ebuild, step = package_step()
    for what, blocks, right in (("with room", 30, "r25"), ("on a full disk", 2, "r24"), ("not on an installed Mac", 30, "no menu")):
        sh("cp", W + "/disk", W + "/now")
        with Mounted(W + "/now", W + "/mac") as m:
            write(m.at + "/boot/vmlinux-7.3.9-g4linux-r25", kernel("r25")), write(m.at + "/etc/default/grub", "# g4linux.root=\n"), write(m.at + "/stubs/depmod", "#!/bin/sh\n", 0o755)
            right != "no menu" or os.unlink(m.at + MENU)
            m.fill(blocks)
            r = m.run("bash", "-c", f'die() {{ echo "ERROR: $*"; exit 1; }}; ewarn() {{ echo "* $*"; }}\n{step}\npkg_postinst', KV="7.3.9-g4linux-r25", ROOT="")
        k = grub(W + "/now")[0]
        said(k == right and (r.returncode, "ERROR: GRUB's menu could not be made" in r.stdout) == ((1, True) if right == "r24" else (0, False)), f"the kernel's package ({ebuild}) {what}: "
             f"{'it fails' if r.returncode else 'fine'}, GRUB starts {k}", r.returncode, r.stdout)


def power(W, a):
    rnd = random.Random(a.seed)

    def work(name):
        def update(m):
            r = m.run("sh", "-c", f"""set -e; cd /boot
cp /tmp/r25 .new; mv .new vmlinux-7.3.9-g4linux-r25; {name} -o {MENU}; sleep 1.5
rm vmlinux-7.3.9-g4linux-r24; {name} -o {MENU}""")
            return r.returncode, r.stdout, whole(open(m.at + MENU, "rb").read())
        return update

    def unmade(name):
        """The kernel's package and g4-update's clean-up as they are, or as they were."""
        now = name != "before"
        text = open(TREE + "/installer/g4-update").read()
        cleanup = "\n".join(re.search(p, text, re.S | re.M)[0] for p in (r"^MENU=.*?^own_menu\(\)[^\n]*", r"^\t?stay=\(\).*?^\t?emerge --depclean[^\n]*")) if now else "emerge --depclean"
        script = f"""die() {{ echo "ERROR: $*"; exit 1; }}; ewarn() {{ :; }}
emerge() {{ case "$*" in *7.3.9-r24*) ;; *) rm /boot/vmlinux-7.3.9-g4linux-r24;; esac; }}
{package_step()[1] if now else f"pkg_postinst() {{ {name} -o {MENU}; }}"}
cp /tmp/r25 /boot/.new; mv /boot/.new /boot/vmlinux-$KV; (pkg_postinst); sleep 1; LIBEXEC=/stubs
{cleanup}
[ -z "${{unmade:-}}" ] || echo "it can't be made"; ls /boot"""

        def update(m):
            write(m.at + "/etc/grub.d/42_mine", "#!/bin/sh\nexit 1\n", 0o755)
            r = m.run("bash", "-c", script, KV="7.3.9-g4linux-r25", ROOT="", G4_KERNEL_FLAVOUR="up")
            return 0, r.stdout, "r25" if not now or "ERROR: " in r.stdout and "it can't be made" in r.stdout and "r24" in r.stdout else r.stdout
        return update
    with Mounted(W + "/disk", W + "/mac") as m:
        write(m.at + "/tmp/r25", kernel("r25")), write(m.at + "/etc/default/grub", "# g4linux.root=\n"), write(m.at + "/stubs/depmod", "#!/bin/sh\n", 0o755)
        write(m.at + "/stubs/g4-kernel-flavour", open(TREE + "/installer/g4-kernel-flavour").read(), 0o755)
    for do, name, ends in ((work, "grub-mkconfig", {"r24", "r25"}), (work, "before", None), (unmade, "grub-mkconfig", {"r24"}), (unmade, "before", None)):
        if a.now and ends is None:
            continue
        for n in range(2 * a.runs):
            r = Record(W, do(name), 4, n % 2)
            assert r.result[0] == 0 and r.result[2] == "r25", r.result
            what = "an older one goes" if do is work else "the menu can't be made"
            print(f"  A kernel comes, and {what}; somebody else has the disk written {'often' if n % 2 else 'when it likes'}{', as it was before' * (ends is None)}:")
            for how, (seen, wrong) in (("the power goes after each write", r.each(grub)), ("... with some of the last ones on the disk and others not", r.mixed(grub, a.mixed, rnd))):
                what = f"{how}: {sum(seen.values())} places. GRUB starts {', '.join(f'{k} ({v})' for k, v in seen.items())}"
                if ends is None:
                    print(f"     ({what}. {len(wrong)} without a menu that starts something)", flush=True)
                else:
                    said(not wrong and set(seen) <= ends and ("..." in how or set(seen) == ends), what, *wrong[:6])


PARTS = dict(ways=ways, full=full, package=package, power=power)


def main():
    a = argparse.ArgumentParser()
    a.add_argument("parts", nargs="*", default=list(PARTS))
    a.add_argument("--source", default=next(iter(sorted(glob.glob(os.path.expanduser("~/work/distfiles/grub-2*.tar.xz")), reverse=True)), ""))
    a.add_argument("--mixed", type=int, default=300), a.add_argument("--seed", type=int, default=random.randrange(10**6)), a.add_argument("--runs", type=int, default=1), a.add_argument("--now", action="store_true")
    a = a.parse_args()
    if not os.path.exists(a.source):
        print("couldn't run: GRUB's source isn't in ~/work/distfiles")
        return 2
    if os.getuid():
        sys.argv += [] if "--source" in sys.argv else ["--source", a.source]
    power_cut.begin(HERE, "grub-script-check", "patch")
    print(f"(--seed {a.seed}, {os.path.basename(a.source)})", flush=True)
    left = ""
    with place("grub-menu") as W:
        make(W, 32)
        with Mounted(W + "/disk", W + "/mac") as m:
            furnish(m, a.source)
        assert grub(W + "/disk") == ("r24", False)
        for p in a.parts:
            print(f"---- {p}", flush=True)
            if p == "power" and not power_cut.can_record():
                left = "left out: the power, as nothing here can record what's written to a disk (dm-log-writes)"
                print(left)
                continue
            PARTS[p](W, a)
    print(f"{passed} passed, {failed} failed{', ' * bool(left)}{left}")
    return 1 if failed else 77 if left else 0


if __name__ == "__main__":
    sys.exit(main())
