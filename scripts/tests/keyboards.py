#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Every keyboard G4 Linux offers exists, in the forge VM:

  scripts/tests/keyboards.py [ROOT]      ROOT: a G4 Linux system (default: the build root)

For each one g4-setup knows: X has its layout and variant, and the console its keymap. (Asked for one it doesn't
have, X says nothing and takes the U.S. one, and the Setup Assistant's screen keeps the one before: the password is
then typed in another layout than the log-in window's.) It types a to z and the digits with no more than Shift, or
nobody could give an account its name (keyboards-typed.py presses the keys). And the lists agree: what the Setup
Assistant and System Settings offer is what g4-setup sets, Settings has every one the Setup Assistant has, its helper
takes them all, and each country's is one of them."""
import glob, os, re, string, subprocess, sys, tempfile

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")
ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/work/buildroot-ppc")
DATA = next((d for d in ("/usr/share/xkeyboard-config-2", "/usr/share/X11/xkb") if os.path.isdir(ROOT + d + "/symbols")), None)
if not DATA:
    sys.exit(f"no keyboards in {ROOT} (run this in the forge VM)")
DATA, bad = ROOT + DATA, 0


def ok(what, fine, why=""):
    global bad
    print(f"   {'ok' if fine else 'FAILED'}: {what}{'' if fine else ': ' + why}")
    bad |= not fine


def source(path, first=None):
    text = open(os.path.join(HERE, path), encoding="utf-8").read()
    return text[text.index(first):].split("\n};", 1)[0] if first else text


setup = {n: (l, v) for n, _, l, v in re.findall(r"^\t\t([a-z-]+)\) +kmap=([\w-]+); layout=(\w+)(?:; variant=(\w+))?",
                                                source("branding/system/g4-setup"), re.M)}
keymaps = dict(re.findall(r"^\t\t([a-z-]+)\) +kmap=([\w-]+);", source("branding/system/g4-setup"), re.M))
row = r'^\t\{"([a-z-]+)", (?:N_\()?"[^"]*"\)?, "(\w+)", (?:NULL|"(\w+)")'
assistant = {n: (l, v) for n, l, v in re.findall(row, source("apps/setup/assistant.c", "Layout LAYOUTS[] = {"), re.M)}
settings = {n: (l, v) for n, l, v in re.findall(row, source("apps/settings/apply.c", "KeyLayout key_layouts[] = {"), re.M)}
helper = re.findall(r'"([a-z-]+)"', re.search(r"known\[\] = \{(.*?)\};", source("apps/settings/helper.c"), re.S)[1])
countries = set(re.findall(r'"([a-z-]+)"\},$', source("apps/setup/assistant.c", "Country REGIONS[] = {"), re.M))

print("== Each keyboard: X's layout, what it types, and the console's keymap")
with tempfile.TemporaryDirectory(prefix="keyboards.", dir="/var/tmp") as t:
    for name, (layout, variant) in setup.items():
        symbols = f"{layout}({variant})" if variant else layout
        with open(t + "/k.xkb", "w") as f:
            f.write('xkb_keymap { xkb_keycodes { include "evdev+aliases(qwerty)" }; xkb_types { include "complete" }; '
                    'xkb_compat { include "complete" }; xkb_symbols { include "pc+%s+inet(evdev)" }; };\n' % symbols)
        # (It ends with 0 even when a layout is missing: what it says counts.)
        said = subprocess.run(["xkbcomp", "-w", "0", "-I", "-I" + DATA, "-xkb", t + "/k.xkb", t + "/whole.xkb"],
                              cwd=DATA, capture_output=True, text=True).stderr
        error = re.search(r"^Error: *(.*)", said, re.M)
        keymap = glob.glob(f"{ROOT}/usr/share/keymaps/**/{keymaps[name]}.map*", recursive=True)
        # What each key types alone and with Shift: the first two of its list.
        whole = "" if error else open(t + "/whole.xkb", encoding="latin-1").read().replace("[Group1]", "")
        typed = {k.strip() for keys in re.findall(r"^ *key +<[^>]+> \{[^\[}]*\[([^\]]*)\]", whole, re.M) for k in keys.split(",")[:2]}
        missing = [c for c in string.ascii_lowercase + string.digits if c not in typed]
        ok(f"{name}: {symbols}, {keymaps[name]}", not error and not missing and keymap,
           error[1] if error else f"no key types {' '.join(missing)}" if missing else f"the console has no keymap {keymaps[name]}")

print("== The lists")


def same(what, theirs):
    wrong = [f"{n} is {k}, not {setup.get(n, 'known')}" for n, k in theirs.items() if setup.get(n) != k]
    ok(what, len(theirs) > 5 and not wrong, "; ".join(wrong) or "not read")


same("what the Setup Assistant offers is what g4-setup sets", assistant)
same("what System Settings offers, too", settings)
for what, missing in (("Settings has every keyboard the Setup Assistant has", assistant.keys() - settings.keys()),
                      ("its helper takes them all, for the log-in window", settings.keys() - set(helper)),
                      ("each country's is one of them", countries - assistant.keys())):
    ok(what, not missing, "not " + ", ".join(sorted(missing)))
print("KEYBOARDS: " + ("FAILED" if bad else "passed"))
sys.exit(bad)
