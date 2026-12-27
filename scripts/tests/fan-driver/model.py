#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""The fan driver itself, before and after a change, on the same temperatures: how often the fan starts, stops and changes its speed.

  model.py BEFORE.C AFTER.C [LOG]

LOG: from a real Mac, lines "seconds sensor1 sensor2 ..." (log.sh); without it only made-up temperatures are used.
Part 1 gives both the same temperatures, whatever the fan does. Part 2 lets the fan cool: a simple PRETEND PowerBook whose figures are assumed
(see PLANT). Its results say which rule is calmer, not what a real one will read."""
import os, random, subprocess, sys, tempfile
here = os.path.dirname(os.path.abspath(__file__))
C = r'''
#include "pretend.h"
#include <math.h>
static struct i2c_client chip = { 0x2e, { &node, NULL }, NULL };
static struct thermostat *th;
static void somebody_reads_the_fan(void) { }
static double T[2], T0[2], T1[2], rpm, a, tau, now, hi, lo, aa[2], tt[2], ta; static int plant; static FILE *in;
/* PLANT: speed to revolutions: 64, 91 and 145 were read on a PowerBook6,2, 255 is assumed */
static double turns(int s) { static const double x[] = { 0, 64, 91, 145, 255 }, y[] = { 0, 4812, 5700, 7070, 9000 }; int i = 1; while (i < 4 && s > x[i]) i++; return y[i - 1] + (s - x[i - 1]) * (y[i] - y[i - 1]) / (x[i] - x[i - 1]); }
static double noise(void) { return (rand() / (double)RAND_MAX - 0.5) * 0.6; }
static void time_goes_by(int ms)
{
	int k; double g;
	if (plant == 2) for (k = 0; k < ms; k += 100) {     /* the heat of a real Mac's log, see replay.py */
		rpm += (turns(reg[0x30]) - rpm) * 0.1;
		for (int i = 0; i < 2; i++) T[i] += (T0[i] - (1 + aa[i] * rpm / 4812) * (T[i] - ta)) * 0.1 / tt[i];
	}
	else if (plant) for (k = 0; k < ms; k += 100) {          /* each sensor goes towards what the load and the fan make of it */
		now += 0.1; rpm += (turns(reg[0x30]) - rpm) * 0.1; g = 1 + a * rpm / 4812;
		double load = lo + hi > 0 && fmod(now, lo + hi) >= lo ? 1 : 0;
		T[0] += ((30 + ((load ? T1[0] : T0[0]) - 30) / g) - T[0]) * 0.1 / (tau / g);
		T[1] += ((30 + ((load ? T1[1] : T0[1]) - 30) / g) - T[1]) * 0.1 / (tau / 3 / g);
	}
	for (k = 0; k < ms; k += 500) printf("%d%s", reg[0x30], k + 500 < ms ? " " : "");
	printf(" ");
}
static void put(void)
{
	int x, y;
	if (plant == 2) { if (fscanf(in, "%lf %lf", &T0[0], &T0[1]) != 2) exit(0); reg[0x25] = (int)(T[0] + 0.5); reg[0x27] = (int)(T[1] + 0.5); }
	else if (plant) { reg[0x25] = (int)(T[0] + noise()); reg[0x27] = (int)(T[1] + noise()); }
	else if (fscanf(in, "%d %d", &x, &y) == 2) { reg[0x25] = x; reg[0x27] = y; } else exit(0);
}
int main(int c, char **v)       /* TYPE curve FILE | TYPE plant LOOKS A TAU LOW HIGH T0CPU T1CPU T0GPU T1GPU */
{
	int n;
	(void)c; type = atoi(v[1]); reg[0x40] = 1; reg[0x25] = reg[0x27] = reg[0x26] = 30; reg[0x5c] = reg[0x5d] = 0x22;
	probe_thermostat(&chip); th = chip.data;
	if (!strcmp(v[2], "curve")) { in = fopen(v[3], "r"); n = 1 << 30; }
	else if (!strcmp(v[2], "heat")) { in = fopen(v[3], "r"); n = 1 << 30; plant = 2; aa[0] = atof(v[4]); tt[0] = atof(v[5]); aa[1] = atof(v[6]); tt[1] = atof(v[7]); ta = atof(v[8]); T[0] = atof(v[9]); T[1] = atof(v[10]); rpm = atof(v[11]); }
	else { plant = 1; n = atoi(v[3]); a = atof(v[4]); tau = atof(v[5]); lo = atof(v[6]); hi = atof(v[7]); T0[0] = atof(v[8]); T1[0] = atof(v[9]); T0[1] = atof(v[10]); T1[1] = atof(v[11]); T[0] = T[1] = 42; srand(1); }
	while (n--) { put(); printf("%d %d ", reg[0x25], reg[0x27]); looks_left = 1; monitor_task(th); printf("| %d\n", reg[0x30]); }
	return 0;
}
'''
def build(src, d, name):
    e = os.path.join(d, name); os.mkdir(e); t = open(src).read().splitlines(); open(e + "/driver.c", "w").write("\n".join("" if l.startswith("#include") else l for l in t) + "\n")
    open(e + "/pretend.h", "w").write(open(here + "/pretend.h").read()); open(e + "/m.c", "w").write(C)
    subprocess.run(["gcc", "-O1", "-w", "-o", e + "/m", e + "/m.c", "-lm"], check=True); return e + "/m"
def run(exe, *args):
    """[(t1, t2, [the speed in each half second])] for each look: read, set, then wait until the next"""
    out = subprocess.run([exe, *map(str, args)], check=True, capture_output=True, text=True).stdout.splitlines(); rows = []
    for l in out:
        f = l.split("|")[0].split(); rows.append((int(f[0]), int(f[1]), int(l.split("|")[1])))
    # the order in one line: the temperatures put, the wait with the speed there was, then the look: so the wait's steps belong to the look before
    steps = [[int(x) for x in l.split("|")[0].split()[2:]] for l in out]; return [(rows[i][0], rows[i][1], [rows[i][2]] + (steps[i + 1][1:] if i + 1 < len(out) else [])) for i in range(len(out))]
def count(rows, skip=0):
    s = [x for r in rows[skip:] for x in (r[2] + [r[2][-1]] * (4 - len(r[2])))]; m = len(s) / 1200 or 1; d = [b - a for a, b in zip(s, s[1:])]
    big = sum(1 for a, b in zip(s, s[1:]) if a and b and abs(b - a) >= 20); turn = 0; last = 0
    for x in d:
        if x and last and (x > 0) != (last > 0): turn += 1
        last = x or last
    return dict(starts=sum(1 for a, b in zip(s, s[1:]) if b and not a) / m, stops=sum(1 for a, b in zip(s, s[1:]) if a and not b) / m, jumps=big / m, turns=turn / m, steps=sum(1 for x in d if x) / m, mean=sum(s) / len(s), on=100 * sum(1 for x in s if x) / len(s), t=max(r[0] for r in rows[skip:]), m1=sum(r[0] for r in rows[skip:]) / len(rows[skip:]))
def show(name, *cs):
    print(f"  {name:<44}" + "   ".join(f"{c['starts']:5.1f} {c['stops']:5.1f} {c['jumps']:5.1f} {c['turns']:5.1f} {c['steps']:6.1f} {c['mean']:5.0f} {c['on']:4.0f}%" for c in cs))
HEAD = "  " + " " * 44 + "   ".join(f"{'start':>5} {'stop':>5} {'jump':>5} {'turn':>5} {'steps':>6} {'mean':>5} {'on':>5}" for _ in (0, 1))
def main():
    with tempfile.TemporaryDirectory() as d:
        old, new = build(sys.argv[1], d, "old"), build(sys.argv[2], d, "new"); f = d + "/curve"
        both = lambda typ, temps: (open(f, "w").write("".join(f"{a} {b}\n" for a, b in temps)), run(old, typ, "curve", f), run(new, typ, "curve", f))[1:]
        print("Per 10 minutes, before on the left, after on the right. start, stop; jump: 20 of 255 or more at once while it runs; turn: from faster to slower or back;\nsteps: every change of the speed; mean: the speed's mean, of 255; on: how much of the time it runs\n\n1. The same temperatures for both, whatever the fan does"); print(HEAD)
        tri = lambda lo, hi, secs, n: [lo + round((hi - lo) * (1 - abs((i * 2 % secs) / secs * 2 - 1))) for i in range(n)]
        for name, typ, temps in [
                ("ASSUMED: sensor 1 from 47 to 53 and back, 60 s", 1, [(t, 45) for t in tri(47, 53, 60, 1800)]), ("ASSUMED: 47 to 55, 120 s", 1, [(t, 45) for t in tri(47, 55, 120, 1800)]),
                ("ASSUMED: 52 to 56, 40 s", 1, [(t, 45) for t in tri(52, 56, 40, 1800)]), ("ASSUMED: 55 still, sensor 2 at 71 (ADT7467)", 1, [(55, 71)] * 1800), ("the same (ADT7460)", 0, [(55, 71)] * 1800)]:
            show(name, *map(count, both(typ, temps)))
        if len(sys.argv) > 3:
            log = [l.split() for l in open(sys.argv[3]) if l[:1].isdigit()]; temps = [(int(l[1]), int(l[2])) for l in log]
            for typ, n in ((0, "ADT7460"), (1, "ADT7467")): show(f"MEASURED: {os.path.basename(sys.argv[3])}, {len(temps) / 30:.0f} min ({n})", *map(count, both(typ, temps)))
        # is it ever slower than before at a temperature that stays?
        print("\n2. Is it ever slower than before? Still temperatures (90 s), reached in made-up ways, with a sensor at its limit or above"); rng = random.Random(1); walk = (-6, -2, -1, -1, 0, 1, 1, 2, 6)
        for typ in (0, 1):
            for which in ("sensor 1 alone", "sensor 2 alone", "both"):
                low = []; n = lag = longest = 0
                for _ in range(20):
                    temps = []; marks = []; a, b = 45, 55
                    for _ in range(150):
                        for _ in range(rng.randrange(1, 12)):
                            if which != "sensor 2 alone": a = min(75, max(38, a + rng.choice(walk)))
                            if which != "sensor 1 alone": b = min(90, max(45, b + rng.choice(walk)))
                            temps.append((a, b))
                        temps += [(a, b)] * 45; marks.append(len(temps) - 1)
                    o, w = both(typ, temps); behind = 0
                    for m in marks:
                        if temps[m][0] < 50 and temps[m][1] < 70: continue
                        n += 1; x, y = o[m][2][-1], w[m][2][-1]
                        if y < x: low.append((*temps[m], x, y))
                    for m in range(len(temps) - 1):
                        # (what it runs at because of a temperature that's gone isn't counted here: it's listed above)
                        for x, y in zip((o[m][2] * 4)[:4], w[m][2]):
                            behind = behind + 1 if y < x and (temps[m][0] >= 50 or temps[m][1] >= 70) else 0; lag = max(lag, x - y if behind else 0); longest = max(longest, behind) if which != "both" else 0
                print(f"  {'ADT7467' if typ else 'ADT7460'}, {which}: {n} places, slower in {len(low)} {low[:5] or ''}; on the way at most {lag} of 255 behind" + (f", for {longest / 2:g} s at most" if which != "both" else ""))
        print("  full speed (253 or more): sensor 1, before", end=" ")
        for exe in (old, new):
            for t in range(50, 80):
                open(f, "w").write(f"40 45\n" * 3 + f"{t} 45\n" * 60)
                if run(exe, 1, "curve", f)[-1][2][-1] >= 253: print(f"{t} C", end=", after " if exe == old else "\n"); break
        # and does it ever stand still where it ran on before? Every pair of temperatures round the limits, for 3.5 minutes each, coming from a hot Mac
        # (in two steps: the one before 0105 doesn't start again if it's back at once where it was before it stopped)
        warmer = []; stops = [[], []]; spots = [(a, b) for a in range(40, 61) for b in range(55, 81)]
        for typ in (0, 1):
            o, w = both(typ, [t for s in spots for t in [(53, 60)] * 2 + [(58, 75)] * 3 + [s] * 105])
            for i, s in enumerate(spots):
                x, y = (e[i * 110 + 109][2][-1] for e in (o, w)); assert o[i * 110 + 4][2][-1] and w[i * 110 + 4][2][-1], "it doesn't run while it's hot"
                if not x: stops[0].append(s)
                if not y: stops[1].append(s)
                if x and not y: warmer.append((typ, *s))
        print(f"  it stands still at {len(stops[1])} of {2 * len(spots)} pairs of temperatures, before at {len(stops[0])}; the warmest: sensor 1 {max(s[0] for s in stops[1])} C, before {max(s[0] for s in stops[0])}; sensor 2 {max(s[1] for s in stops[1])} C, before {max(s[1] for s in stops[0])}")
        print("  FAIL, it stands still where it ran on before: " + str(warmer[:8]) if warmer else "  ok, nowhere does it stand still where it ran on before")
        print("\n3. The fan cools: a pretend PowerBook, ALL OF IT ASSUMED but the revolutions at 64, 91 and 145. 40 minutes, the last 30 counted"); print(HEAD); tot = [[], []]; hotter = 0; runs = 0
        for a in (0.3, 0.6, 1.0):
            for tau in (45, 120, 240):
                for load, args in (("steady", [(0, 0, t, t, t + 8, t + 8) for t in range(50, 92, 3)]), ("in bursts, 8 s of 33", [(25, 8, t, t + 25, t + 5, t + 30) for t in range(46, 80, 3)])):
                    cs = [[], []]
                    for x in args:
                        for typ in (0, 1):
                            for k, exe in enumerate((old, new)): cs[k].append(count(run(exe, typ, "plant", 1200, a, tau, *x), 300))
                            hotter = max(hotter, cs[1][-1]["t"] - cs[0][-1]["t"]); runs += 1
                    mean = [{q: sum(c[q] for c in cc) / len(cc) for q in cc[0]} for cc in cs]; show(f"cooling {a}, {tau} s, {load}", *mean); [tot[k].extend(cs[k]) for k in (0, 1)]
        show(f"all {runs}, the mean", *[{q: sum(c[q] for c in cc) / len(cc) for q in cc[0]} for cc in tot]); show("the worst of each", *[{q: max(c[q] for c in cc) for q in cc[0]} for cc in tot]); print(f"  the warmest moment with the new rule against the old: at most {hotter:+d} C; its mean: {sum(c['m1'] for c in tot[1]) / len(tot[1]) - sum(c['m1'] for c in tot[0]) / len(tot[0]):+.1f} C")
if __name__ == "__main__": main()
