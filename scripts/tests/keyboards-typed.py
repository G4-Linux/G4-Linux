#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the keys of each keyboard G4 Linux offers type, against what's printed on them, in the forge VM:

  scripts/tests/keyboards-typed.py [ROOT]      ROOT: a G4 Linux system (default: the build root)

g4-setup's own set_keyboard writes each keyboard into a folder. X's part of it is loaded on a screen of the test's own
(Xvfb), with the system's own keyboard data, and every key is pressed there, alone, with Shift, and with Option where
that has a sign people need, into an ordinary text field. The console's part goes through the system's own loadkeys, which
makes the kernel's tables of it. Then the same on a laptop, whose keyboard has no right Option key: every letter, digit and
sign people need is typed with the keys it has. Where that takes the small Enter key in the place of that one, it is no longer
the right click, System Settings asks X for the same as g4-setup, and it and the Setup Assistant name the very signs that
take it. Return is always Return. And on a desktop Mac the keypad's Enter and the right Command key are keys, not the mouse's
buttons."""
import os, re, shutil, subprocess, sys, tempfile

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")
ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/work/buildroot-ppc")
DATA = ROOT + "/usr/share/xkeyboard-config-2"
if not os.path.isdir(DATA + "/symbols"):
    sys.exit(f"no keyboards in {ROOT} (run this in the forge VM)")

# The keys, as X names them, with the kernel's numbers (X's are 8 more).
CODE = {"TLDE": 41, "BKSL": 43, "LSGT": 86, "AE13": 124, "AB11": 89}
CODE |= {f"AE{i:02}": 1 + i for i in range(1, 13)} | {f"AD{i:02}": 15 + i for i in range(1, 13)}
CODE |= {f"AC{i:02}": 29 + i for i in range(1, 12)} | {f"AB{i:02}": 43 + i for i in range(1, 11)}
ROWS = (["TLDE"] + [f"AE{i:02}" for i in range(1, 13)] + [f"AD{i:02}" for i in range(1, 13)] + [f"AC{i:02}" for i in range(1, 12)] +
        ["BKSL", "LSGT"] + [f"AB{i:02}" for i in range(1, 11)])
US = ("`1234567890-=qwertyuiop[]asdfghjkl;'\\…zxcvbnm,./", '~!@#$%^&*()_+QWERTYUIOP{}ASDFGHJKL:"|…ZXCVBNM<>?')
SWISS = "@oAC05 #oAE03 [oAE05 ]oAE06 |oAE07 {oAE08 }oAE09 \\OAE07 ~oAB06 €oAD03"
# What's printed, from the layouts these Macs came with (as the Unicode project publishes them; Japanese: the JIS
# standard's): the key left of 1, the digits' row, the rows of letters, the key by the left Shift before the last; alone,
# then with Shift. Then signs with Option (o) or Shift and Option (O), and the key each is on. An accent's own key is
# followed by the space bar, which makes ´ and ¨ plain ' and ". …: no such key, or another sign than the one printed, known.
PRINTED = {
    "nz-mac": (*US, "āoAC01 ēoAD03 īoAD08 ōoAD09 ūoAD07"),
    "us-mac": (*US, "€OAE02"),
    "us": (*US, ""),
    "gb-mac": ("§1234567890-=qwertyuiop[]asdfghjkl;'\\`zxcvbnm,./", '±!@£$%^&*()_+QWERTYUIOP{}ASDFGHJKL:"|~ZXCVBNM<>?', "#oAE03 €oAE02"),
    "gb": ("`1234567890-=qwertyuiop[]asdfghjkl;'#\\zxcvbnm,./", '¬!"£$%^&*()_+QWERTYUIOP{}ASDFGHJKL:@~|ZXCVBNM<>?', ""),
    "de-mac": ("^1234567890ß'qwertzuiopü+asdfghjklöä#<yxcvbnm,.-", '°!"§$%&/()=?`QWERTZUIOPÜ*ASDFGHJKLÖÄ\'>YXCVBNM;:_',
               "@oAC09 [oAE05 ]oAE06 |oAE07 {oAE08 }oAE09 \\OAE07 ~oAB06 €oAD03"),
    "fr-mac": ("@&é\"'(§è!çà)-azertyuiop^$qsdfghjklmù`<wxcvbn,;:=", '#1234567890°_AZERTYUIOP"*QSDFGHJKLM%£>WXCVBN?./+',
               "{oAE05 }oAE11 [OAE05 ]OAE11 \\OAB09 |OAC09 ~oAB06 €oAD12"),
    "es-mac": ("º1234567890'¡qwertyuiop`+asdfghjklñ'ç<zxcvbnm,.-", 'ª!"·$%&/()=?¿QWERTYUIOP^*ASDFGHJKLÑ"Ç>ZXCVBNM;:_',
               "\\oTLDE |oAE01 @oAE02 #oAE03 [oAD11 ]oAD12 {oAC11 }oBKSL ~oAC10 €oAD03"),
    "it-mac": ("\\1234567890'ìqwertyuiopè+asdfghjklòàù<zxcvbnm,.-", '|!"£$%&/()=?^QWERTYUIOPé*ASDFGHJKLç°§>ZXCVBNM;:_',
               "@oAC10 #oAC11 [oAD11 ]oAD12 {OAD11 }OAD12 ~oAE12 €oAD03"),
    "pt-mac": ("…1234567890'+qwertyuiopº'asdfghjklç~\\<zxcvbnm,.-", '…!"#$%&/()=?*QWERTYUIOPª`ASDFGHJKLÇ^|>ZXCVBNM;:_',
               "@oAE02 [oAE08 ]oAE09 {OAE08 }OAE09 €oAD03"),
    "ch-de-mac": ("§1234567890'^qwertzuiopü\"asdfghjklöä$<yxcvbnm,.-", '°+"*ç%&/()=?`QWERTZUIOPè!ASDFGHJKLéà£>YXCVBNM;:_', SWISS),
    "ch-fr-mac": ("§1234567890'^qwertzuiopè\"asdfghjkléà$<yxcvbnm,.-", '°+"*ç%&/()=?`QWERTZUIOPü!ASDFGHJKLöä£>YXCVBNM;:_', SWISS),
    "jp-mac": ("…1234567890-^qwertyuiop@[asdfghjkl;:]…zxcvbnm,./", "…!\"#$%&'()…=~QWERTYUIOP`{ASDFGHJKL+*}…ZXCVBNM<>?", "_sAB11 |sAE13"),
}
NEEDED = "abcdefghijklmnopqrstuvwxyz0123456789@[]{}\\|~#"
bad = 0


def ok(what, wrong):
    global bad
    print(f"   {'FAILED' if wrong else 'ok'}: {what}{': ' + '; '.join(wrong[:12]) if wrong else ''}{' …' if len(wrong) > 12 else ''}")
    bad |= bool(wrong)


# Presses each key it's given (X's number, after s Shift, o the right Option key, O both, e the small Enter key, E that with
# Shift; or a sign by its number, after u) and says what came into a text field (⏎: what Return does in one).
PRESS = r"""
#include <gtk/gtk.h>
#include <gdk/gdkx.h>
#include <X11/extensions/XTest.h>
static guint released;
static gboolean up(GtkWidget *w, GdkEventKey *e, gpointer u) { (void)w; (void)u; released = e->hardware_keycode; return FALSE; }
static void done(GtkEntry *e, gpointer u) { (void)u; gtk_entry_set_text(e, "⏎"); }
static void key(Display *d, guint code, int down, int gone)
{
	released = 0;
	if (down) XTestFakeKeyEvent(d, code, True, 0);
	if (gone) XTestFakeKeyEvent(d, code, False, 0);
	XFlush(d);
	for (int i = 0; gone && released != code && i < 5000; i++) {
		while (gtk_events_pending()) gtk_main_iteration();
		g_usleep(released == code ? 0 : 1000);
	}
}
int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	Display *d = GDK_DISPLAY_XDISPLAY(gdk_display_get_default());
	GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL), *field = gtk_entry_new();
	gtk_container_add(GTK_CONTAINER(win), field);
	g_signal_connect(win, "key-release-event", G_CALLBACK(up), NULL);
	g_signal_connect(field, "activate", G_CALLBACK(done), NULL);
	gtk_widget_show_all(win);
	for (int i = 0; !gtk_widget_has_focus(field) && i < 5000; i++) {
		while (gtk_events_pending()) gtk_main_iteration();
		if (i % 200 == 100) XSetInputFocus(d, GDK_WINDOW_XID(gtk_widget_get_window(win)), RevertToParent, CurrentTime);
		g_usleep(1000);
	}
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		char how = g_ascii_isalpha(*a) ? *a++ : 0;
		guint option = how == 'o' || how == 'O' ? 108 : how == 'e' || how == 'E' ? 104 : 0, shift = how && strchr("sOE", how) ? 50 : 0;
		gtk_entry_set_text(GTK_ENTRY(field), "");
		if (how == 'u') {           /* Control-Shift-U, the number (its keys on these layouts), the space bar */
			static const int digits[] = {19, 10, 11, 12, 13, 14, 15, 16, 17, 18, 38, 56, 54, 40, 26, 41};
			key(d, 37, 1, 0), key(d, 50, 1, 0), key(d, 30, 1, 1), key(d, 50, 0, 1), key(d, 37, 0, 1);
			for (; *a; a++)
				key(d, digits[g_ascii_xdigit_value(*a)], 1, 1);
			a = "65";
		}
		if (option) key(d, option, 1, 0);
		if (shift) key(d, shift, 1, 0);
		key(d, atoi(a), 1, 1);
		if (shift) key(d, shift, 0, 1);
		if (option) key(d, option, 0, 1);
		if (!*gtk_entry_get_text(GTK_ENTRY(field)))
			key(d, 65, 1, 1);
		g_print("%s\t", gtk_entry_get_text(GTK_ENTRY(field)));
	}
	return 0;
}
"""


def wanted(name):
    """Each key to press, as PRESS takes it, and the sign printed there."""
    alone, shifted, signs = PRINTED[name]
    assert len(alone) == len(shifted) == len(ROWS), (name, len(alone), len(shifted), len(ROWS))
    return ([("", k, c) for k, c in zip(ROWS, alone) if c != "…"] + [("s", k, c) for k, c in zip(ROWS, shifted) if c != "…"] +
            [(s[1], s[2:], s[0]) for s in signs.split()])


HOW = {"": "", "s": "Shift-", "o": "Option-", "O": "Shift-Option-", "e": "Enter-", "E": "Shift-Enter-"}


def set_keyboard(root, what, laptop=False):
    """g4-setup's own lines, on the system in the folder root."""
    text = open(HERE + "/branding/system/g4-setup", encoding="utf-8").read()
    lines = text[text.index("\nunservice() {"):text.index("\n# The locales ready made")]
    run = subprocess.run(["bash", "-c", f'laptop() {{ {"true" if laptop else "false"}; }}; desktop() {{ ! laptop; }}\n' + 'R=$1; say() { :; }; service() { :; }; die() { echo "$*" >&2; exit 1; }\n' + lines + "\n" + what, "g4-setup", root],
                         capture_output=True, text=True)
    return run.stderr


def x_says(root):
    text = open(root + "/etc/X11/xorg.conf.d/00-keyboard.conf").read()
    return dict(re.findall(r'Option "Xkb(\w+)" "(.*?)"', text))


def console_tables(root):
    """What the console types: loadkeys' tables of the keymap and what's put over it."""
    conf = dict(re.findall(r'^(\w+)="(.*?)"', open(root + "/etc/conf.d/keymaps").read(), re.M))
    found = subprocess.run(["find", ROOT + "/usr/share/keymaps", "-name", conf["keymap"] + ".map*"], capture_output=True, text=True).stdout.split()
    if not found:
        return {}, f"no keymap {conf['keymap']}"
    over = [root + f for f in conf["extended_keymaps"].split()]
    run = subprocess.run(["qemu-ppc", "-cpu", "7450", "-L", ROOT, ROOT + "/usr/bin/loadkeys", "-q", "-u", "--mktable", found[0], *over], capture_output=True, text=True,
                         env=dict(os.environ, LOADKEYS_KEYMAP_PATH=ROOT + "/usr/share/keymaps/**"))
    return ({n: [int(v, 16) for v in re.findall(r"0x[0-9a-f]+", body)] for n, body in re.findall(r"(\w+)_map\[NR_KEYS\] = \{(.*?)\};", run.stdout, re.S)}, run.stderr)


def console_types(value):
    """One entry of those: a character, or a kind and a number."""
    if value < 0xf000:
        return chr(value)
    kind, number = (value >> 8) - 0xf0, value & 0xff
    return bytes([number]).decode("latin-1") if kind in (0, 11) else "`'^~\",°\""[number] if kind == 4 and number < 8 else ""


with tempfile.TemporaryDirectory(prefix="keyboards-typed.", dir="/var/tmp") as t:
    os.mkdir(t + "/run", 0o700)
    open(t + "/press.c", "w").write(PRESS)
    flags = subprocess.run(["pkg-config", "--cflags", "--libs", "gtk+-3.0", "x11", "xtst"], capture_output=True, text=True).stdout.split()
    built = subprocess.run(["gcc", "-O1", "-o", t + "/press", t + "/press.c", *flags], capture_output=True, text=True)
    # System Settings' own way of asking X, and what X then says it was asked for.
    open(t + "/ask.c", "w").write("""
#include "apply.c"
int main(int argc, char **argv)
{
	Display *d = XOpenDisplay(NULL);
	char *rules = NULL;
	XkbRF_VarDefsRec v = {0};
	if (argc < 2 || !apply_keyboard_layout(d, argv[1]) || !XkbRF_GetNamesProp(d, &rules, &v))
		return 1;
	const char *signs = key_layout_enter(argv[1]);
	printf("%s|%s|%s|%s", v.layout, v.variant ? v.variant : "", v.options ? v.options : "", signs ? signs : "");
	return 0;
}
""")
    flags = subprocess.run(["pkg-config", "--cflags", "--libs", "gtk+-3.0", "x11", "xi", "xrandr", "xkbfile"], capture_output=True, text=True).stdout.split()
    also = subprocess.run(["gcc", "-O1", "-g", "-fsanitize=address,undefined", "-I" + HERE + "/apps/settings", "-I" + HERE + "/languages", "-o", t + "/ask", t + "/ask.c", HERE + "/apps/settings/kv.c", *flags, "-lm"],
                          capture_output=True, text=True)
    if built.returncode or also.returncode:
        sys.exit("the test's programs don't build here: " + (built.stderr + also.stderr)[:600])
    root = t + "/root"
    os.makedirs(root + "/etc/conf.d")
    fresh = 'keymap="us"\nwindowkeys="NO"\nextended_keymaps=""\ndumpkeys_charset=""\nfix_euro="NO"\n'
    r, w = os.pipe()
    screen = subprocess.Popen(["Xvfb", "-displayfd", str(w), "-screen", "0", "640x480x24", "-noreset", "-nolisten", "tcp"], pass_fds=[w],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.close(w)
    try:
        env = dict(os.environ, DISPLAY=":" + os.read(r, 20).decode().strip(), HOME=t, XDG_RUNTIME_DIR=t + "/run", DBUS_SESSION_BUS_ADDRESS="disabled:",
                   NO_AT_BRIDGE="1", GTK_IM_MODULE="gtk-im-context-simple", LANG="C.UTF-8", GSETTINGS_BACKEND="memory")
        for name in PRINTED:
            open(root + "/etc/conf.d/keymaps", "w").write(fresh)
            said = set_keyboard(root, "set_keyboard " + name)
            if said:
                ok(name, [said.strip()])
                continue
            x, keys = x_says(root), wanted(name)
            ask = ["setxkbmap", "-I" + DATA, "-rules", "evdev", "-model", x["Model"], "-layout", x["Layout"], "-variant", x.get("Variant", ""), "-option", x.get("Options", ""), "-print"]
            open(t + "/k", "w").write(subprocess.run(ask, env=env, capture_output=True, text=True).stdout)
            # (It ends with 0 even when a layout is missing: what it says counts. X itself takes the U.S. one then.)
            said = subprocess.run(["xkbcomp", "-w", "0", "-I", "-I" + DATA, t + "/k", env["DISPLAY"]], cwd=DATA, env=env, capture_output=True, text=True).stderr
            error = re.search(r"^Error: *(.*)", said, re.M)
            if error:
                ok(f"{name} on the screen", [error[1]])
            else:
                typed = subprocess.run([t + "/press", *(how + str(CODE[k] + 8) for how, k, _ in keys)], env=env, capture_output=True, text=True, timeout=300).stdout.split("\t")[:-1]
                ok(f"{name} on the screen: {len(keys)} keys pressed", [f"{HOW[how]}{k} is printed {c}, types {g.strip() or 'nothing'}" for (how, k, c), g in zip(keys, typed) if g != c]
                   or ([] if len(typed) == len(keys) else ["not all were pressed"]))
            tables, said = console_tables(root)
            if "plain" not in tables:
                ok(f"{name} on the console", [said.strip()[:200] or "no tables"])
                continue
            which = {"": tables["plain"], "s": tables["shift"], "o": tables.get("altgr"), "O": tables.get("shift_altgr") or tables.get("altgr_shift")}
            wrong = []
            for how, k, c in keys:
                if ord(c) > 255 and c != "€" or c == "€" and name == "us-mac":       # (no macrons there, and the U.S. console has no € key)
                    continue
                g = console_types(which[how][CODE[k]]) if which[how] else ""
                if g != c:
                    wrong.append(f"{HOW[how]}{k} is printed {c}, types {g.strip() or 'nothing'}")
            # Shift and Option can be let go of in every table they lead to.
            for n in ("shift", "altgr", "shift_altgr", "altgr_shift"):
                if n in tables and {tables[n][42], tables[n][54]} != {0xf700}:
                    wrong.append(f"Shift stays down ({n})")
            ok(f"{name} on the console", wrong)

        print("== On a laptop")
        os.makedirs(t + "/mac/proc/device-tree")
        button = root + "/etc/sysctl.d/91-g4-keyboard.conf"
        rows = open(HERE + "/apps/setup/assistant.c", encoding="utf-8").read().split("Layout LAYOUTS[] = {", 1)[1].split("\n};", 1)[0]
        assistant = {n: s.replace("\\\\", "\\") for n, s in re.findall(r"""^\t\{"([a-z-]+)", .*, '[AIJ]', "(.*)"\},$""", rows, re.M)}
        for name in PRINTED:
            open(root + "/etc/conf.d/keymaps", "w").write(fresh)
            wrong = []
            for laptop in (False, True):
                set_keyboard(root, "set_keyboard " + name, laptop)
                x = x_says(root)
                open(t + "/mac/proc/device-tree/model", "w").write("PowerBook6,8\0" if laptop else "PowerMac10,1\0")
                asked = subprocess.run([t + "/ask", name], env=env | {"G4_SETTINGS_ROOT": t + "/mac", "ASAN_OPTIONS": "detect_leaks=0"}, capture_output=True, text=True)
                want = "|".join(x.get(w, "") for w in ("Layout", "Variant", "Options"))
                said = asked.stdout.split("|", 3) + [""] * 4      # (the signs may have a | among them)
                asks, says = "|".join(said[:3]), said[3]
                if asks != want or says and not laptop:
                    wrong.append(f"System Settings asks X for {asked.stdout or asked.stderr[:200]}, g4-setup for {want}{'' if laptop else ' (not on a laptop)'}")
                enter = x.get("Options") == "lv3:enter_switch"
                clicks = open(button).read() if os.path.exists(button) else ""
                if ("mouse_button_emulation = 0\n" in clicks) == laptop:
                    wrong.append("a laptop has lost its right click" if laptop else "on a desktop Mac the keypad's Enter and the right Command key click the mouse")
                if enter and not laptop or enter != ("mouse_button3_keycode = 0\n" in clicks):
                    wrong.append("the small Enter key is the right click as well, or neither")
            # (X has what Settings asked for now. Where that key is the right click, X never sees it.)
            signs = [("e" if how == "o" else "E", k, c) for how, k, c in wanted(name) if how in ("o", "O") and enter]
            every = [(how, k) for how in (("", "s", "e", "E") if enter else ("", "s")) for k in ROWS + ["AE13", "AB11"] * (name == "jp-mac")]
            typed = subprocess.run([t + "/press", *(how + str(CODE[k] + 8) for how, k, *_ in signs + every), "u20ac", "u0101", "36"], env=env,
                                   capture_output=True, text=True, timeout=300).stdout.split("\t")[:-1]
            wrong += [f"{HOW[how]}{k} is printed {c}, types {g.strip() or 'nothing'}" for (how, k, c), g in zip(signs, typed) if g != c]
            alone = {c for (how, *_), c in zip(signs + every, typed) if how in ("", "s")}
            takes = {c for c in NEEDED + "€" if c in typed[:-3] and c not in alone}
            for who, names in ("System Settings", says), ("the Setup Assistant", assistant.get(name, "")):
                if set(names.split()) != takes:
                    wrong.append(f"{who} says {names or 'none'} take the small Enter key, {' '.join(sorted(takes)) or 'none'} do")
            missing = [c for c in NEEDED + "€" * enter if c not in typed[:-3]]
            if missing:
                wrong.append("no key types " + " ".join(missing))
            if typed[-1:] != ["⏎"]:
                wrong.append("Return doesn't end a line")
            if not enter and typed[-3:-1] != ["€", "ā"]:
                wrong.append(f"by their numbers, € and ā come out as {typed[-3:-1]}")
            tables, said = console_tables(root)
            if enter and {v[96] for n, v in tables.items() if n in ("plain", "shift", "altgr", "shift_altgr", "altgr_shift")} != {0xf701}:
                wrong.append("on the console the small Enter key isn't Option's")
            ok(f"{name}: {len(typed)} keys pressed, the small Enter key {'for the third signs' if enter else 'left as the right click'}", wrong)
    finally:
        screen.terminate()
        screen.wait()
print("KEYBOARDS TYPED: " + ("FAILED" if bad else "passed"))
sys.exit(bad)
