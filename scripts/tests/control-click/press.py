#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""control-click.sh's hands: presses a keyboard's keys, a mouse's buttons and a trackpad, and checks what a program (events.c) is sent,
all of it and in its order. After each step it waits for what should come of it, however long that takes on a busy machine; what
shouldn't have come ends the case there.
   press.py here XORG-COMMAND... -- EVENTS LOG     as root: devices of the kernel's own (uhid), and an X server for them
   press.py mac QMP-SOCKET SERIAL-LOG              the emulated Mac's keyboard and mouse, through QEMU"""
import json, os, re, select, signal, socket, struct, subprocess, sys, threading, time

PATIENCE = float(os.environ.get("G4_PATIENCE", "60"))
KEYS = {"C": ("ctrl", 0x01), "S": ("shift", 0x02), "A": ("alt", 0x04), "M": ("meta_l", 0x08), "D": ("ctrl_r", 0x10)}

class Mac:
    """The emulated Mac's, by QMP. Its log is the serial port's."""
    pad = second = False
    def __init__(self, qmp, log):
        s = socket.socket(socket.AF_UNIX); s.connect(qmp); self.f = s.makefile("rw"); self.logfile = log
        json.loads(self.f.readline()); self.cmd("qmp_capabilities")
    def cmd(self, c, **a):
        self.f.write(json.dumps({"execute": c, "arguments": a}) + "\n"); self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if "return" in r: return r
            if "error" in r: sys.exit(str(r))
    def send(self, *events): self.cmd("input-send-event", events=[{"type": t, "data": d} for t, d in events])
    def key(self, k, down): self.send(("key", {"down": down, "key": {"type": "qcode", "data": KEYS[k][0] if k in KEYS else k}}))
    def button(self, b, down): self.send(("btn", {"down": down, "button": {"B": "left", "R": "right"}[b]}))
    def move(self): self.send(("rel", {"axis": "x", "value": 6}), ("rel", {"axis": "y", "value": 4}))
    def ask(self, c): self.key(c, True); time.sleep(.1); self.key(c, False)
    def alive(self): return True

class Device:
    """A HID device of ours, by the kernel's uhid."""
    def __init__(self, name, product, rdesc, features={}):
        self.fd, self.features, self.started = os.open("/dev/uhid", os.O_RDWR | os.O_CLOEXEC), features, threading.Event()
        os.write(self.fd, struct.pack("<L128s64s64sHHLLLL4096s", 11, name.encode(), b"g4-control-click", b"", len(rdesc), 6, 0x1209, product, 1, 0, rdesc))
        threading.Thread(target=self.answer, daemon=True).start()
    def answer(self):
        while True:
            try: e = os.read(self.fd, 4380)
            except OSError: return
            if not e: return
            kind = struct.unpack_from("<L", e)[0]
            if kind == 2: self.started.set()
            elif kind == 9:      # (a report it's asked for)
                i, n, _ = struct.unpack_from("<LBB", e, 4); d = self.features.get(n)
                os.write(self.fd, struct.pack("<LLHH", 10, i, 0 if d else 5, len(d or b"")) + (d or b""))
            elif kind == 13:
                os.write(self.fd, struct.pack("<LLH", 14, struct.unpack_from("<L", e, 4)[0], 0))
    def report(self, *data): d = bytes(data); os.write(self.fd, struct.pack("<LH", 12, len(d)) + d)
    def unplug(self): os.write(self.fd, struct.pack("<L", 1))

KEYBOARD = bytes.fromhex("05010906a101050719e029e71500250175019508810295017508810395067508150025650507190029658100c0")
MOUSE = bytes.fromhex("05010902a1010901a1000509190129031500250195037501810295017505810305010930093109381581257f750895038106c0c0")
def trackpad_descriptor():
    """A trackpad as many laptops have: two fingers, 100 by 60 mm, one button under it."""
    finger = "0922a102150025010942950175018102" "09477501950181 02".replace(" ", "") + "250309517502950181 02750495018103".replace(" ", "") + \
             "0501150026e8037510550e65110930350046e803950181 02".replace(" ", "") + "265802465802093181 02".replace(" ", "") + "c0"
    return bytes.fromhex("050d0905a1018501" + finger + "050d" + finger + "550c66011047ffff000027ffff0000751095010 50d09568102".replace(" ", "") +
                         "0954250575089501810205090901250175019501810295078103" + "050d8502095525057508950 1b102".replace(" ", "") + "c0")

class Here:
    """This machine's kernel, libinput, X server and driver, with devices that aren't there."""
    pad = second = True
    def __init__(self, xorg, events, log):
        self.xorg, self.events, self.logfile, self.x, self.p = xorg, events, log, None, None
        self.mods, self.buttons = 0, {"m": 0, "n": 0}
        self.tag = os.environ["G4_TAG"]     # (the X server takes no device but those with this in their name)
        self.plug_keyboard(); self.mouse = {"m": self.plug_mouse("mouse", 2), "n": self.plug_mouse("second mouse", 3)}
        self.touch = Device(self.tag + " trackpad", 4, trackpad_descriptor(), {2: bytes([2, 2])}); self.when = 0
        r, w = os.pipe()
        self.x = subprocess.Popen(xorg + ["-displayfd", str(w)], pass_fds=[w], stdin=subprocess.DEVNULL, stdout=open(log + ".x", "w"), stderr=subprocess.STDOUT)
        os.close(w)
        if not select.select([r], [], [], PATIENCE)[0]: self.end(); sys.exit("the X server didn't start: " + open(log + ".x").read()[-800:])
        n = os.read(r, 16).decode().strip()
        if not n: self.end(); sys.exit("the X server didn't start: " + open(log + ".x").read()[-800:])
        self.env = {"DISPLAY": ":" + n, "PATH": "/usr/bin:/bin", "HOME": "/nonexistent"}
        self.p = subprocess.Popen([events], env=self.env, stdin=subprocess.PIPE, stdout=open(log, "w"))
    def plug_keyboard(self): self.keyboard = Device(self.tag + " keyboard", 1, KEYBOARD)
    def plug_mouse(self, name, n): return Device(self.tag + " " + name, n, MOUSE)
    def key(self, k, down):
        bit = KEYS[k][1]; self.mods = self.mods | bit if down else self.mods & ~bit
        self.keyboard.report(self.mods, 0, 0, 0, 0, 0, 0, 0)
    def button(self, b, down, mouse="m"):
        bit = {"B": 1, "R": 2}[b]; self.buttons[mouse] = self.buttons[mouse] | bit if down else self.buttons[mouse] & ~bit
        self.mouse[mouse].report(self.buttons[mouse], 0, 0, 0)
    def move(self, mouse="m"): self.mouse[mouse].report(self.buttons[mouse], 6, 4, 0)
    def fingers(self, n, down):
        """N fingers on the trackpad, or coming off it."""
        self.when = (self.when + 80) & 0xffff
        at = b"".join(struct.pack("<BHH", (3 if down else 2) | i << 2, 300 + 200 * i, 250) for i in range(n))
        self.touch.report(1, *at.ljust(10, b"\0"), *struct.pack("<H", self.when), n, 0)
    def tap(self, n):
        for down in (True, True, False): self.fingers(n, down); time.sleep(.012)
    def ask(self, c): self.p.stdin.write(c.encode()); self.p.stdin.flush()
    def alive(self): return self.x.poll() is None and self.p.poll() is None
    def end(self):
        for p in (self.p, self.x):
            if p and p.poll() is None:
                p.terminate()
                try: p.wait(20)
                except subprocess.TimeoutExpired: p.kill(); p.wait()
        for d in (self.keyboard, *self.mouse.values(), self.touch):
            try: d.unplug()
            except OSError: pass

signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))     # (and so ends the X server)
i = sys.argv.index("--") if "--" in sys.argv else 0
h = Mac(*sys.argv[2:4]) if sys.argv[1] == "mac" else Here(sys.argv[2:i], *sys.argv[i + 1:i + 3])
def log(): return re.findall(r"^CC (.*?)\r?\n", open(h.logfile, errors="replace").read(), re.M)     # (whole lines: one may be half written)
def wait(true, patience=PATIENCE):
    end = time.monotonic() + patience
    while not true():
        if not os.path.exists(h.logfile): sys.exit("stopped")       # (control-click.sh is gone, and its folder with it)
        if time.monotonic() > end or not h.alive(): return False
        time.sleep(.02)
    return True
passed = fails = 0
def say(ok, what, why=""):
    global passed, fails
    passed += bool(ok); fails += not ok
    print(("PASS " if ok else "FAIL ") + what + ("" if ok else ": " + why), flush=True)
def ask(c, answer):
    """Ask the program for something: its answer (which starts with ANSWER)."""
    n = len(log()); h.ask(c)
    wait(lambda: any(l.startswith(answer) for l in log()[n:]))
    return next((l for l in log()[n:] if l.startswith(answer)), "nothing")

def do(x):
    """C+ C- Control, D+ D- the right Control key, S Shift, A Option, M Command, B the main button, R the right one, 2B 2R the
    second mouse's, m a move, tap and tap2 the trackpad's with one finger and two, a number: that many seconds."""
    if x == "m":
        for _ in range(5): h.move(); time.sleep(.01)
    elif x == "2m": h.move("n")
    elif x == "tap": h.tap(1)
    elif x == "tap2": h.tap(2)
    elif x == "switch off": ask("o", "off")
    elif x == "unplug mouse": h.mouse["m"].unplug(); h.buttons["m"] = 0
    elif x == "unplug keyboard": h.keyboard.unplug(); h.mods = 0
    elif x[0].isdigit() and x[1:2] in ("B", "R"): h.button(x[1], x[2] == "+", "n")
    elif x[0] in KEYS: h.key(x[0], x[1] == "+")
    elif x[0] in "BR": h.button(x[0], x[1] == "+")
    else: time.sleep(float(x))

def case(what, *steps, after=lambda: None):
    """STEPS: what to do, "=" and what the program should be told of it, in its order: "3+" the right button pressed, "1+c" the main one
    with Control held, "c+" Control pressed, "c+?" that it may or may not be, "moved". At the end nothing may be held: not by the program,
    nor by X."""
    n, want, why = len(log()), [[]], ""      # (WANT: each list of events that would be right)
    short = lambda l: re.sub(r"^button([+-]) (\d) control=(\d)(?: shift=1)?$", lambda m: m[2] + m[1] + ("c" if m[3] == "1" else ""), l).replace("control", "c")
    got = lambda: [short(l) for l in log()[n:] if re.match("button|control|moved", l)]
    for step in steps:
        do_, _, told = step.partition("=")
        for x in ([do_.strip()] if re.match(" *(unplug|switch)", do_) else do_.split()): do(x)
        told = [w for w in told.split() if w != "nothing"]
        for w in told: want = [l + [w.rstrip("?")] for l in want] + (want if w[-1] == "?" else [])
        def settled(): seen = got(); return seen in want or not any(l[:len(seen)] == seen for l in want)     # (all of it, or something else)
        wait(settled)
        if not told: time.sleep(.4)     # (what comes later than that, the next step sees)
        seen = got()
        if seen not in want: why = f"after {do_.strip()}: wanted [{'] or ['.join(' '.join(l) for l in want)}] saw [{' '.join(seen)}]"; break
    if why:         # let go of everything, and wait for that
        for up in [lambda k=k: h.key(k, False) for k in KEYS] + [lambda b=b: h.button(b, False) for b in "BR"] + [lambda b=b: h.button(b, False, "n") for b in "BR" if h.second]:
            try: up()
            except OSError: pass        # (that one's pulled out)
    after()
    held = lambda: ask("q", "held")
    if not wait(lambda: held() == "held control=0 buttons=0"): why = (why + ", then " if why else "") + held()
    # what went down came up, each once
    down = {"1": 0, "3": 0, "c": 0}
    for l in got():
        m = re.fullmatch(r"([13c])([+-])c?", l)
        if m: down[m[1]] += 1 if m[2] == "+" else -1
        if min(down.values()) < 0 or max(down["1"], down["3"]) > 1 or down["c"] > 2: why = why or f"{l} twice: [{' '.join(got())}]"
    if any(down.values()): why = why or f"left down: [{' '.join(got())}]"
    say(not why, what, why)

try:
    if not wait(lambda: any(l.startswith("ready") for l in log()), float(os.environ.get("G4_START", "5400"))): sys.exit("the program that's to be clicked never started")
    # (X may still be finding the devices)
    if h.pad:
        there = lambda n: lambda: ask("d", "devices").startswith(f"devices {n},")
        if not wait(there(4)): sys.exit("X doesn't have the devices: " + ask("d", "devices"))
        print("the driver: " + ask("d", "devices"), flush=True)
    def first():
        h.move(); time.sleep(.3)
        return "moved" in log()
    if not wait(first): sys.exit("the mouse isn't there")

    case("a click", "B+ = 1+", "B- = 1-")
    case("the right button", "R+ = 3+", "R- = 3-")
    case("Control and a click: a right click, without Control", "C+ = c+", "B+ = c- 3+", "B- = 3- c+", "C- = c-")
    case("... Control let go before the button", "C+ = c+", "B+ = c- 3+", "C- = nothing", "B- = 3-")
    case("... twice, Control held", "C+ = c+", "B+ = c- 3+", "B- = 3- c+", "B+ = c- 3+", "B- = 3- c+", "C- = c-")
    case("... a drag", "C+ = c+", "B+ = c- 3+", "m = moved", "B- = 3- c+", "C- = c-")
    case("... a drag, Control let go on the way", "C+ = c+", "B+ = c- 3+", "m = moved", "C- = nothing", "B- = 3-")
    case("... let go and pressed again on the way", "C+ = c+", "B+ = c- 3+", "C- = nothing", "C+ = c+", "B- = 3-c", "C- = c-")
    case("... the right Control key", "D+ = c+", "B+ = c- 3+", "B- = 3- c+", "D- = c-")
    case("... both Control keys, one let go on the way", "C+ = c+", "D+ = c+", "B+ = c- c- 3+", "D- = nothing", "B- = 3- c+", "C- = c-")
    case("... with Shift too: the same", "S+ C+ = c+", "B+ = c- 3+", "B- = 3- c+", "C- S- = c-")
    case("with Option too: as it was (it moves windows, and turns the cube)", "A+ C+ = c+", "B+ = 1+c", "B- = 1-c", "C- A- = c-")
    case("with Command too: as it was", "M+ C+ = c+", "B+ = 1+c", "B- = 1-c", "C- M- = c-")
    case("Control pressed after the button: still the same click", "B+ = 1+", "C+ = c+", "B- = 1-c", "C- = c-")
    case("... and the same drag", "B+ = 1+", "m = moved", "C+ = c+", "m = moved", "B- = 1-c", "C- = c-")
    case("the right button with Control: as it was", "C+ = c+", "R+ = 3+c", "R- = 3-c", "C- = c-")
    case("the right button too, while it's held: pressed once, let go once", "C+ = c+", "B+ = c- 3+", "R+ = nothing", "R- = nothing", "B- = 3- c+", "C- = c-")
    case("... and let go last", "C+ = c+", "B+ = c- 3+", "R+ = nothing", "B- = c+", "C- = c-", "R- = 3-")
    case("the main button, while the right one is held", "R+ = 3+", "C+ = c+", "B+ = c-", "R- = nothing", "B- = 3- c+", "C- = c-")
    for i in range(8): case(f"again and again ({i + 1})", "C+ = c+", "B+ = c- 3+", "B- = 3- c+", "C- = c-", "B+ = 1+", "B- = 1-")
    ask("g", "grab"); case("a program that has taken the pointer gets the click as it is", "C+ = c+", "B+ = 1+c", "B- = 1-c", "C- = c-"); ask("u", "ungrab")
    ask("p", "paused"); case("so does one that asked for it", "C+ = c+", "B+ = 1+c", "B- = 1-c", "C- = c-"); ask("n", "normal")
    ask("o", "off"); case("switched off in Settings: as it was", "C+ = c+", "B+ = 1+c", "B- = 1-c", "C- = c-")
    ask("n", "normal"); case("switched on again", "C+ = c+", "B+ = c- 3+", "B- = 3- c+", "C- = c-")
    case("switched off while the button's down: it comes up as it went down", "C+ = c+", "B+ = c- 3+", "switch off = nothing", "B- = 3- c+", "C- = c-",
         after=lambda: ask("n", "normal"))
    if h.second:
        case("two mice at once", "C+ = c+", "B+ = c- 3+", "2B+ = 1+", "2B- = 1-", "B- = 3- c+", "C- = c-")
        case("... and with Control for the other", "2B+ = 1+", "C+ = c+", "B+ = c- 3+", "2B- = 1-", "B- = 3- c+", "C- = c-")
    if h.pad:
        case("a trackpad's tap", "tap = 1+ 1-")
        case("... with Control: a right click", "C+ = c+", "tap = c- 3+ 3- c+", "C- = c-")
        case("... two fingers: a right click by itself", "tap2 = 3+ 3-")
        # Read in the wrong order: a busy computer reads the keyboard to its end, and then the mouse.
        bad = ""
        for _ in range(5):
            n = len(log()); os.kill(h.x.pid, signal.SIGSTOP)
            for x in "C+ .06 B+ .06 B- .06 C-".split(): do(x)
            os.kill(h.x.pid, signal.SIGCONT)
            buttons = lambda: [l[6:9] for l in log()[n:] if l.startswith("button")]
            wait(lambda: len(buttons()) >= 2 and "control-" in log()[n:])
            if buttons() != ["+ 3", "- 3"]: bad = str(log()[n:]); break
        say(not bad, "the X server held up, and all of it read at once: a right click, five times", bad)
    # Sticky Keys: Control pressed and let go holds for what's pressed next. (So the driver leaves the Control keys alone then.)
    ask("s", "sticky")
    case("Sticky Keys: Control, then a click: a right click, and Control is let go", "C+ C- = c+ c-", "B+ = 3+c", "B- = 3-c", "B+ = 1+", "B- = 1-")
    case("... held down for it: X keeps it for the next click too, and then lets go", "C+ = c+", "B+ = 3+c", "B- = 3-c", "C- = c-", "B+ = 3+c", "B- = 3-c", "B+ = 1+", "B- = 1-")
    ask("t", "sticky")
    if h.pad:
        # Pulled out between press and release. (Plugged in again, or another: it has the number the last one had.)
        def mouse(): wait(there(3)); h.mouse["m"] = h.plug_mouse("mouse", 2); wait(there(4))
        # (Control comes back if libinput saw it go, not if X did, which then has taken the driver away.)
        case("the mouse is pulled out, held down: the button comes up", "C+ = c+", "B+ = c- 3+", "unplug mouse = 3- c+?", "C- = c-?", after=mouse)
        case("... and works again", "C+ = c+", "B+ = c- 3+", "B- = 3- c+", "C- = c-")
        def board(): wait(there(3)); h.plug_keyboard(); wait(there(4))
        case("the keyboard is pulled out, Control held: nothing is pressed on the next one", "C+ = c+", "B+ = c- 3+", "unplug keyboard = nothing", "B- = 3-", after=board)
        case("... and works again", "C+ = c+", "B+ = c- 3+", "B- = 3- c+", "C- = c-")
    h.ask("x"); wait(lambda: "end" in log())
finally:
    if hasattr(h, "end"): h.end()
print(f"{passed} passed, {fails} failed"); sys.exit(fails > 0)
