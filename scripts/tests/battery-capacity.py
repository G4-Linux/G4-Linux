#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A battery that has nonsense for its capacity (a PowerBook5,5's said 65399 mAh, -137 as 16 bits, with 425 in it): the menu bar and
its details, the login window and lock screen, System Information, Activity Monitor and Energy Saver say that it isn't known, and nobody says 1 %. With their own
functions, taken out of the sources, and a made-up /proc/pmu and /sys/class/power_supply; needs a C compiler and GTK 3, no screen.
battery-capacity.py"""
import os, re, subprocess, sys, tempfile
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__)))); bad = 0


def src(p): return open(f"{R}/{p}", encoding="utf-8").read()


def fn(s, name):
    m = re.search(r"^static [^\n;]*\b%s\([^;{]*\)\n\{.*?^\}\n" % name, s, re.M | re.S); assert m, name; return m[0]


def check(what, right, got=""):
    global bad
    bad += not right; print("ok:" if right else "BAD:", what, "" if right else got)


with tempfile.TemporaryDirectory(prefix="battery-") as T:
    head = src("shell/g4battery.h")
    for d in ("activity", "settings", "lock"): check(f"apps/{d}/g4battery.h is shell/g4battery.h", src(f"apps/{d}/g4battery.h") == head)
    shell, stats, info, act, pane = (src(p) for p in ("shell/g4-shell.c", "shell/stats.h", "shell/g4-sysinfo.c", "apps/activity/system.c", "apps/settings/pane-energy.c"))
    here = lambda s: s.replace('"/proc/pmu/', f'"{T}/pmu/').replace('"/sys/class/power_supply"', f'"{T}/ps"').replace('"/sys/class/power_supply/', f'"{T}/ps/').replace('"/run/g4linux/power"', f'"{T}/power"')
    top = '#include <gtk/gtk.h>\n#include <math.h>\n#include "g4battery.h"\n#define _(s) (s)\n'
    open(T + "/g4battery.h", "w", encoding="utf-8").write(here(head))
    for p in ("shell/g4-login.c", "apps/lock/ui.c"): check(p + " asks as the menu bar does", "battery_unknown = g4_battery_look(&battery," in fn(src(p), "read_hardware"))
    progs = {
        # the menu bar, and its Activity and battery menus
        "bar": "static double battery = -1; static gboolean charging, battery_unknown;\n" + re.search(r"^typedef struct \{[^}]*\} Stats;\n", stats, re.M)[0] + fn(shell, "read_battery") + fn(stats, "text_value") + fn(stats, "look_power")
               + 'int main(void) { Stats s = {0}; read_battery(); look_power(&s); printf("%.0f %d, %.0f %d\\n", battery, battery_unknown, s.battery_pc, s.battery_unknown); return 0; }',
        "sysinfo": here(info).replace("int main(", "int its_own_main(") + '\nint main(void) { Battery b; read_battery(&b); printf("%d %d %lld\\n", b.present, b.unknown, b.max); return 0; }',
        "pane": 'static GtkWidget *status; static char *said;\n#define gtk_label_set_text(l, s) (said = g_strdup(s), (void)(l))\n#undef GTK_LABEL\n#define GTK_LABEL(l) l\nstatic char *sys_path(const char *p) { return g_strdup(p); }\n'
                + fn(pane, "fill_status") + 'int main(void) { fill_status(NULL); puts(said); return 0; }',
    }
    flags = subprocess.run(["pkg-config", "--cflags", "--libs", "gtk+-3.0"], capture_output=True, text=True, check=True).stdout.split()
    for n, c in progs.items():
        open(f"{T}/{n}.c", "w", encoding="utf-8").write(c if n == "sysinfo" else top + here(c))
        subprocess.run(["cc", "-w", "-std=gnu11", "-I", T, "-I", R + "/shell", "-o", f"{T}/{n}", f"{T}/{n}.c", *flags, "-lm"], check=True)
    # Activity Monitor has a variable for the folder.
    open(T + "/act.c", "w", encoding="utf-8").write(act + '\nint main(void) { look_power(); printf("%d %.0f %ld\\n", sys.have_battery, sys.battery_pc, sys.minutes_left); return 0; }')
    subprocess.run(["cc", "-w", "-std=gnu11", "-I", R + "/apps/activity", "-Wl,--unresolved-symbols=ignore-all", "-no-pie", "-o", T + "/act", T + "/act.c", *flags, "-lm"], check=True)

    def mac(charge, full, there=1, charging=0):
        os.system(f"rm -rf '{T}/pmu' '{T}/ps'"); b = f"{T}/ps/PMU_battery_0"; a = f"{T}/ps/PMU_AC"
        for d in (T + "/pmu", b, a): os.makedirs(d)
        w = lambda p, v: open(p, "w").write(f"{v}\n")
        w(T + "/pmu/info", f"PMU driver version     : 2\nAC Power               : {charging}\nBattery count          : 1")
        w(T + "/pmu/battery_0", f"\nflags      : {there + 2 * charging:08x}\ncharge     : {charge}\nmax_charge : {full}\ncurrent    : {'' if charging else '-'}1500\nvoltage    : 11800\ntime rem.  : {charge * 3600 // 1500}")
        for k, v in (("type", "Battery"), ("present", there), ("energy_full", full * 1000), ("energy_avg", charge * 1000), ("status", "Charging" if charging else "Discharging")): w(f"{b}/{k}", v)
        w(a + "/type", "Mains"); w(a + "/online", charging)
        env = {**os.environ, "G4_ACTIVITY_PMU_DIR": T + "/pmu", "LC_ALL": "C.UTF-8"}
        return {n: subprocess.run([f"{T}/{n}"], capture_output=True, text=True, env=env, check=True).stdout.strip() for n in ("bar", "sysinfo", "pane", "act")}

    WORDS = "Capacity unknown: the battery may be worn out"
    for full in (65399, 32768, 0):
        o = mac(425, full); check(f"425 of {full} mAh: not known, anywhere", o == {"bar": "-1 1, -1 1", "sysinfo": "1 1 0", "pane": f"Power source: Battery. {WORDS}", "act": "1 -1 17"}, o)
    o = mac(425, 65399, charging=1); check("the same, charging: no time until it's full either", o["act"] == "1 -1 -1" and WORDS in o["pane"], o)
    o = mac(3000, 4000); check("3000 of 4000 mAh: 75 %, as before", o == {"bar": "75 0, 75 0", "sysinfo": "1 0 4000", "pane": "Power source: Battery. Battery 75%", "act": "1 75 120"}, o)
    o = mac(400, 32767); check("32767 is still a number", o["bar"] == "1 0, 1 0", o)
    o = mac(0, 0, there=0); check("no battery in it: none, and nothing is said of its capacity", o["bar"] == "-1 0, -1 0" and o["sysinfo"] == "0 0 0" and o["act"].startswith("0 ") and "unknown" not in o["pane"], o)
print(f"{bad} faults"); sys.exit(bad > 0)
