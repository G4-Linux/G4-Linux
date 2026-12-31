#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""radeon-freeze: which kind of OpenGL drawing stops this Mac's Radeon, and what the chip was doing then.

Started as root on a Mac with someone logged in at the desktop, with `steps` and `record.so` beside it:

    setsid -f nohup python3 -I /var/tmp/radeon-freeze/radeon-freeze.py > /dev/null 2>&1

One kind of drawing after the other in a small window, then two games, about three minutes. Everything is on the disk
before a step begins. If the chip stands still for two seconds, whatever draws is stopped (so that nothing asks the kernel
to reset the chip, which can freeze the whole Mac), the chip's registers are saved, and all that isn't on the disk yet is
written. After 20 seconds more every other program is stopped too. The picture stands still from the beginning of this.

THE MAC DOESN'T RESTART BY ITSELF. Tell its owner before: when the picture stands still, wait for a whole minute, then
hold the power button until the Mac is off, and start it as usual.

Started once more after that, it goes on with the step that failed: with all of the driver's switches off, then with
all but one off. The one it fails with is the one that matters. At most two or three restarts.

It doesn't begin when the disk has an error noted on it (up to kernel r24 such a Mac may not start again once it went down
like this), nor with a disk mounted that needs a program or a network to be written to. The disk is never forced to
read-only: that is what kept a Mac from starting.

    radeon-freeze.py            the next part, whichever it is
    radeon-freeze.py restarts   the same, but the Mac restarts by itself after it has saved everything
    radeon-freeze.py results    what is known so far (from /var/tmp/radeon-freeze/data)
    radeon-freeze.py live       only after a start with radeon.lockup_timeout=0: the step that failed once more, and then
                                a minute of looking whether the Mac goes on with its chip standing still
    radeon-freeze.py forget     begin from the beginning
Nothing is installed, no setting is changed, and nothing is sent anywhere.
"""
import ctypes, glob, json, mmap, os, platform, pwd, queue, re, shutil, signal, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.environ.get("FREEZE_DATA", "/var/tmp/radeon-freeze/data")
LOG, STATE = DATA + "/log.txt", DATA + "/state.json"
LISTS = os.environ.get("FREEZE_SHM", "/dev/shm") + "/radeon-freeze.lists"
LEAST = 12                      # seconds for a step that failed before, now that it may run
STILL, BUDGET = 2.0, 8.0        # seconds without progress that are a stall; and until everything should be on the disk (the kernel resets the chip after 10)
READ, DOWN = 20, 30             # seconds for whoever is connected to read the end of the log, before all stops; and for an orderly restart
START = open("/proc/sys/kernel/random/boot_id").read().strip() if os.path.exists("/proc/sys/kernel/random/boot_id") else "?"
TEST = os.environ.get("FREEZE_TEST")            # a file that stands in for the registers; nothing is restarted

STEPS = [                       # (name, what it is, seconds, command, more of the environment)
    ("clear", "a window that only changes colour", 6, ["steps", "clear"], {}),
    ("quads", "flat pictures, their corners read from the Mac's memory", 6, ["steps", "quads"], {"RADEON_DEBUG": "noimmd"}),
    ("depth", "the same with a depth buffer", 6, ["steps", "depth"], {}),
    ("indices", "meshes with numbered corners", 8, ["steps", "indices"], {}),
    ("lights", "lists and lights", 8, ["steps", "lights"], {}),
    ("pictures", "many pictures, new ones all the time", 8, ["steps", "pictures"], {}),
    ("all", "all of it at once, 640x480", 15, ["steps", "all"], {}),
    ("game-idle", "Chromium B.S.U. in a window, the chip left out", 12, ["chromium-bsu", "-w"], {"RADEON_NOOP": "1"}),
    ("game", "Chromium B.S.U. in a window", 25, ["chromium-bsu", "-w"], {}),
    ("pinball", "Emilia Pinball in its window", 25, ["pinball"], {}),
    ("game-full", "Chromium B.S.U. on the full screen", 25, ["chromium-bsu", "-f"], {}),
]
SWITCHES = [("the picture's tiles", "notiling"), ("the fast colour clear", "nocbzb"), ("the shaders' optimiser", "noopt"), ("waiting for the screen", None)]

REGISTERS = [("RBBM_STATUS", 0xe40), ("CP_STAT", 0x7c0), ("CP_RB_RPTR", 0x710), ("CP_RB_WPTR", 0x714), ("CP_IB_BASE", 0x738), ("CP_IB_BUFSZ", 0x73c), ("CP_CSQ_STAT", 0x7f8),
             ("CP_CSQ2_STAT", 0x7fc), ("CP_CSQ_MODE", 0x744), ("CP_CSQ_CNTL", 0x740), ("CP_RB_CNTL", 0x704), ("GEN_INT_CNTL", 0x40), ("GEN_INT_STATUS", 0x44), ("BUS_CNTL", 0x30),
             ("MC_STATUS", 0x150), ("MC_FB_LOCATION", 0x148), ("MC_AGP_LOCATION", 0x14c), ("HOST_PATH_CNTL", 0x130), ("AIC_CNTL", 0x1d0), ("AIC_LO_ADDR", 0x1dc), ("AIC_HI_ADDR", 0x1e0), ("AIC_TLB_ADDR", 0x1e4)]
STATUS, RPTR, WPTR, IBSZ = 0xe40, 0x710, 0x714, 0x73c       # (only the command processor's, the bus's and the memory's: the kernel's own report reads the same; a 3D block's could hang the Mac)
BUSY = [(31, "GUI_ACTIVE"), (27, "CBA2D"), (26, "GA (triangles set up)"), (25, "TIM"), (24, "PB"), (23, "TDM (textures read)"), (22, "TAM (textures' addresses)"), (21, "RE (rasteriser)"),
        (20, "VAP (corners)"), (19, "RB3D (colour and depth written)"), (18, "RB2D"), (17, "E2 (2D)"), (16, "CP_CMDSTRM (commands read)"), (15, "ENG_EV"), (14, "CF_PIPE")]


def names(status):
    return "nothing answers" if status == 0xffffffff else ", ".join(n for b, n in BUSY if status >> b & 1) or "idle"


class Chip:
    def __init__(self, writes=False):
        if TEST:
            path, size = TEST, 0x10000
        else:
            path, size = None, 0x10000
            for dev in glob.glob("/sys/bus/pci/drivers/radeon/0*"):
                for i, line in enumerate(open(dev + "/resource").read().split("\n")[:6]):
                    f = line.split()
                    if len(f) == 3 and int(f[1], 16) - int(f[0], 16) + 1 == size and int(f[2], 16) & 0x200:
                        path = "%s/resource%d" % (dev, i)
            if not path:
                raise SystemExit("radeon-freeze: no Radeon with the kernel's driver here.")
        fd = os.open(path, (os.O_RDWR if writes else os.O_RDONLY) | os.O_SYNC)
        self.m = memoryview(mmap.mmap(fd, size, mmap.MAP_SHARED, mmap.PROT_READ | (mmap.PROT_WRITE if writes else 0))).cast("I")     # (whole words: one bus access each)
        os.close(fd)

    def read(self, at):
        v = self.m[at >> 2]
        return int.from_bytes(v.to_bytes(4, "little"), "big") if sys.byteorder == "big" else v

    def write(self, at, v):
        self.m[at >> 2] = int.from_bytes(v.to_bytes(4, "little"), "big") if sys.byteorder == "big" else v


class Log:                      # every line on the disk before the next thing is done; the ones on the way by a thread, as a disk can take its time
    def __init__(self):
        os.makedirs(DATA, exist_ok=True)
        self.f, self.q, self.lock = open(LOG, "a"), queue.Queue(), threading.Lock()
        threading.Thread(target=self.later, daemon=True).start()

    def now(self, s):
        with self.lock:
            self.f.write("%s %s\n" % (time.strftime("%H:%M:%S"), s))
            self.f.flush()
            os.fsync(self.f.fileno())

    def soon(self, s):
        self.q.put(s)

    def later(self):
        while True:
            s = [self.q.get()]
            while not self.q.empty():
                s.append(self.q.get())
            self.now("\n         ".join(s))


def load():
    try:
        state = json.load(open(STATE))
    except (OSError, ValueError):
        return {"done": []}
    state["done"] = [d for d in state["done"] if d["how"] != "began" or d["start"] != START]        # (begun since this start of the Mac: this program was ended, not the Mac)
    return state


def save(state):                # the new one whole and on the disk before it takes the old one's place, and the folder after it
    with open(STATE + ".new", "w") as f:
        json.dump(state, f, indent=1)
        f.flush()
        os.fsync(f.fileno())
    os.replace(STATE + ".new", STATE)
    fd = os.open(DATA, os.O_RDONLY)
    os.fsync(fd)
    os.close(fd)


def person():                   # who is logged in at the desktop: (user, environment), from the one of their programs that knows the most of it
    keep, best = ("DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS", "PATH", "LANG", "USER", "LOGNAME", "SHELL"), None
    for p in sorted(filter(str.isdigit, os.listdir("/proc")), key=int):
        try:
            uid = os.stat("/proc/" + p).st_uid
            env = dict(v.split("=", 1) for v in open("/proc/%s/environ" % p, errors="surrogateescape").read().split("\0") if "=" in v)
        except OSError:
            continue
        env = {k: v for k, v in env.items() if k in keep}
        if (uid >= 1000 or TEST) and env.get("DISPLAY", "").startswith(":") and (not best or len(env) > len(best[1])):
            best = uid, env
    if not best:
        raise SystemExit("radeon-freeze: nobody is logged in at the desktop.")
    user = pwd.getpwuid(best[0])
    best[1].setdefault("XAUTHORITY", user.pw_dir + "/.Xauthority")
    return user, best[1]


def drawers():                  # everyone who has the chip open: X, the effects, the program on trial
    out = {}
    for p in filter(str.isdigit, os.listdir("/proc")):
        try:
            for fd in os.listdir("/proc/%s/fd" % p):
                if os.readlink("/proc/%s/fd/%s" % (p, fd)).startswith("/dev/dri/"):
                    out[int(p)] = open("/proc/%s/comm" % p).read().strip()
                    break
        except OSError:
            pass
    return out


def look(p):                    # a process's state: T stopped, D waiting in the kernel for good
    try:
        return open("/proc/%d/stat" % p).read().rpartition(")")[2].split()[0]
    except (OSError, IndexError):
        return "gone"


def sysrq(key):                 # s and b only. Never u: a disk forced to read-only while deleted files are in use is marked as faulty, and up to r24 the Mac never starts again
    with open("/proc/sysrq-trigger", "w") as f:
        f.write(key)


def written(seconds):           # everything on the disk? By a process of its own, as a disk may not answer
    p = os.fork()
    if not p:
        os.sync()
        os._exit(0)
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if os.waitpid(p, os.WNOHANG)[0]:
            return True
        time.sleep(0.05)
    return False


def unfit():                    # why this Mac's disks aren't fit for being switched off in the middle, or None
    for f in sorted(glob.glob(os.environ.get("FREEZE_EXT4", "/sys/fs/ext4") + "/*/errors_count")):
        try:
            n = open(f).read().strip()
        except OSError:
            continue
        if n != "0":
            return "%s has an error noted on it (%s). It must be checked first, and until then the Mac must not be switched off with the power button" % (f.split("/")[-2], n)
    for l in open(os.environ.get("FREEZE_MOUNTS", "/proc/mounts")):
        dev, at, kind = l.split()[:3]
        if kind in ("fuseblk", "nfs", "nfs4", "cifs", "smb3", "afs", "ceph", "9p"):
            return "%s is mounted at %s (%s). Eject it first" % (dev, at.replace("\\040", " "), kind)
    return None


def leave(log, stuck, itself):  # everything is saved: all other programs stop, and the owner switches the Mac off, or it restarts by itself
    if written(4):
        log.now("everything is on the disk: the Mac can be switched off")
    else:
        log.now("the disk hasn't taken everything yet: wait a minute before the Mac is switched off")
    if TEST:
        log.now("(a test: all other programs would stop now%s)" % (", and the Mac restart" if itself else ""))
        return
    if not stuck:               # (with one stuck in the kernel, the whole Mac may freeze at any moment: no time for this)
        time.sleep(READ)
        written(4)
    os.kill(-1, signal.SIGSTOP)
    sysrq("s")                  # (what the others wrote in the last moment)
    time.sleep(3)
    if itself:
        if not os.fork():       # (this one sees to it, should the orderly way hang on the chip)
            time.sleep(DOWN)
            sysrq("b")
            time.sleep(60)
        ctypes.CDLL(None).reboot(0x01234567)       # RB_AUTOBOOT: as "b", but the machine is told
    while True:
        time.sleep(60)


def stalled(log, chip, state, step, began, say, live, itself):
    who = drawers()
    for p in () if live else who:
        try:
            os.kill(p, signal.SIGSTOP)
        except OSError:
            pass
    shots = [[chip.read(a) for _, a in REGISTERS]]
    log.now("STALL in step %s: %s" % (step, names(shots[0][0])))
    n = len(glob.glob(DATA + "/stall-*.txt")) + 1
    out = open("%s/stall-%d.txt" % (DATA, n), "w")

    def put(s):
        out.write(s + "\n")
        out.flush()
        os.fsync(out.fileno())
    time.sleep(0.1)
    shots.append([chip.read(a) for _, a in REGISTERS])
    put("step %s\n%s" % (step, "\n".join("%-16s %08x%s" % (r[0], a, "" if a == b else " then %08x" % b) for r, a, b in zip(REGISTERS, *shots))))
    put("busy: " + names(shots[0][0]))
    put("who draws: " + ", ".join("%s %s" % (c, look(p)) for p, c in who.items()))
    put("the program's last words:\n" + say())
    try:
        shutil.copyfile(LISTS, "%s/stall-%d.lists" % (DATA, n))
        fd = os.open("%s/stall-%d.lists" % (DATA, n), os.O_RDONLY)
        os.fsync(fd)
        os.close(fd)
    except OSError as e:
        put("no lists of commands: %s" % e)
    state["done"][-1]["how"] = "stalled"
    save(state)
    # What the command processor had read already. The place to read is set by writing its number, as the kernel's own report does: last, because all else is on the disk.
    if not TEST or os.access(TEST, os.W_OK):
        try:
            w = Chip(True)
            fifo = []
            for i in range(1024):
                w.write(0x7f0, i << 2)
                fifo.append("%08x" % w.read(0x7f4))
            put("commands read already (CP_CSQ, 0 to 1023):\n" + "\n".join(" ".join(fifo[i:i + 16]) for i in range(0, 1024, 16)))
        except (OSError, ValueError, SystemExit) as e:
            put("the commands read already can't be seen: %s" % e)
    try:
        put("the kernel:\n" + "\n".join(subprocess.run(["dmesg"], capture_output=True, text=True, timeout=1).stdout.split("\n")[-25:]))
    except (OSError, subprocess.SubprocessError):
        pass
    if live:                    # (the kernel was told never to reset the chip)
        for i in range(60):
            time.sleep(1)
            if i % 5 == 4:
                log.now("the Mac runs, %d s after the chip stood still; %s; %s" % (time.monotonic() - began, names(chip.read(STATUS)), ", ".join("%s %s" % (c, look(p)) for p, c in who.items())))
        state["lives"] = True
        save(state)
        began = time.monotonic()
    log.now("saved (%.1f s after the last progress)" % (time.monotonic() - began))
    leave(log, any(look(p) == "D" for p in who), itself)       # (one that waits in the kernel, and can't be stopped, will ask for the reset itself)


def run(log, chip, state, name, seconds, command, env, who, live=False, itself=False):       # one step: "well", "ended early", or it doesn't come back
    user, base = who
    program = shutil.which(command[0], path="%s:/usr/bin:/usr/games/bin" % HERE)
    if not program:
        log.now("step %s left out: there's no %s here" % (name, command[0]))
        return "left out"
    if os.stat(program).st_mode & 0o6000:          # (one with a group of its own takes no word from outside: a copy without it does)
        shutil.copyfile(program, DATA + "/" + command[0])
        program = DATA + "/" + command[0]
        os.chmod(program, 0o755)
    if command[0] == "steps":
        command = command + [str(seconds)] + (["640", "480"] if command[1] == "all" else [])
    home = DATA + "/home"
    if not os.path.isdir(home):
        os.mkdir(home, 0o700)
        if os.getuid() == 0:
            os.chown(home, user.pw_uid, user.pw_gid)
    try:
        os.unlink(LISTS)
    except OSError:
        pass
    env = dict(base, HOME=home, FREEZE_LISTS=LISTS, LD_PRELOAD=os.environ.get("FREEZE_RECORD", HERE + "/record.so"), **env)
    said = "%s/said.txt" % DATA

    def become():
        os.setsid()
        if os.getuid() == 0 and user.pw_uid:
            os.initgroups(user.pw_name, user.pw_gid)
            os.setgid(user.pw_gid)
            os.setuid(user.pw_uid)
    state["done"].append({"step": name, "how": "began", "start": START})
    save(state)
    os.sync()                   # (then there's little left to write if this one stops the chip)
    log.now("step %s begins (%s)" % (name, " ".join("%s=%s" % (k, env[k]) for k in ("RADEON_DEBUG", "RADEON_NOOP", "vblank_mode") if k in env) or "as ever"))
    with open(said, "w") as f:
        p = subprocess.Popen([program] + command[1:], stdin=subprocess.DEVNULL, stdout=f, stderr=f, env=env, cwd="/", preexec_fn=become)

    def say():
        return "\n".join(open(said, errors="replace").read().split("\n")[-13:])[-1500:].strip()
    t0 = moved = beat = time.monotonic()
    last, told, high, sent, looks, busy = None, 0, 0, 0, 0, 0
    try:
        while time.monotonic() - t0 < seconds + 6 and p.poll() is None:
            if command[0] != "steps" and time.monotonic() - t0 > seconds:
                break
            now, s, r = time.monotonic(), chip.read(STATUS), (chip.read(RPTR), chip.read(IBSZ))
            looks, busy = looks + 1, busy + (s >> 31)
            if s != 0xffffffff and (not s >> 31 or r != last):
                high, moved, last = max(high, now - moved), now, r
            still = now - moved
            if still > STILL:
                stalled(log, chip, state, name, moved, say, live, itself)
                return "stalled"
            if still > 0.5 and moved > told:
                told = now
                log.soon("no progress for half a second: %s, %08x" % (names(s), s))
            if now - beat > 0.5:
                beat = now
                log.soon("%5.1f s  status %08x  read %05x of %05x  %s" % (now - t0, s, r[0], chip.read(WPTR), say().rpartition("\n")[2][:70]))
            time.sleep(0.02)
    finally:
        if p.poll() is None:
            for sig, wait in ((signal.SIGTERM, 4), (signal.SIGKILL, 4)):
                try:
                    os.killpg(p.pid, sig)
                except OSError:
                    pass
                try:
                    p.wait(wait)
                    break
                except subprocess.TimeoutExpired:
                    pass
    early = p.returncode not in (0, -signal.SIGTERM, -signal.SIGKILL) or (command[0] != "steps" and time.monotonic() - t0 < seconds - 1)
    how = "ended early (%s)" % p.returncode if early else "well"
    state["done"][-1]["how"] = how
    save(state)
    log.now("step %s: %s; the chip was at work %d%% of the time, the longest without progress %.2f s\n         %s" % (name, how, 100 * busy / max(1, looks), high, say().replace("\n", "\n         ")))
    time.sleep(1)
    return how


def switched(step, on):         # the step with every switch off but one (None: all off)
    name, what, seconds, command, env = next(s for s in STEPS if s[0] == step)
    env = dict(env)
    words = [w for n, w in SWITCHES if w and n != on] + ([env["RADEON_DEBUG"]] if "RADEON_DEBUG" in env else [])
    env["RADEON_DEBUG"] = ",".join(words)
    if on != "waiting for the screen":
        env["vblank_mode"] = "0"
    return "%s, %s" % (step, "all switches off" if on is None else "all off but " + on), max(LEAST, seconds), command, env


def failed(d):
    return d["how"] in ("began", "stalled")         # ("began": the Mac froze, or was switched off, before the step had ended)


def verdict(state):
    done, out = state["done"], []
    first = next((d for d in done if failed(d) and "," not in d["step"]), None)
    if not first:
        return "Nothing has stopped the chip." if any(d["step"] == STEPS[-1][0] for d in done) else "Not at the end yet."
    out.append("The chip stood still in step \"%s\" (%s)%s." % (first["step"], next(s[1] for s in STEPS if s[0] == first["step"]), "" if first["how"] == "stalled" else "; the whole Mac stopped before anything could be saved"))
    off = next((d for d in done if d["step"].endswith("all switches off")), None)
    if off:
        out.append("With all switches off it %s." % ("failed too: none of them helps" if failed(off) else "ran"))
    one = [d["step"].partition("all off but ")[2] for d in done if "all off but" in d["step"] and failed(d)]
    if one:
        out.append("It fails as soon as this is on: %s." % one[0])
    elif sum("all off but" in d["step"] for d in done) == len(SWITCHES):
        out.append("It ran with each one alone: only several of them together stop it, or it doesn't happen every time.")
    if state.get("lives"):
        out.append("Without the kernel's reset the Mac went on, with its picture standing still.")
    return "\n".join(out)


def main():
    way, itself = sys.argv[1] if len(sys.argv) > 1 else "", "restarts" in sys.argv[1:]
    way = "" if way == "restarts" else way
    if way == "results":
        print(verdict(load()) + "\n")
        for f in [LOG] + sorted(glob.glob(DATA + "/stall-*.txt")):
            print("== %s\n%s" % (f, open(f, errors="replace").read() if os.path.exists(f) else "(nothing)"))
        return
    if way == "forget":
        if os.path.isdir(DATA) and not os.path.islink(DATA):
            os.rename(DATA, DATA + time.strftime("-%m%d-%H%M%S"))
        return
    if way not in ("", "live"):
        raise SystemExit(__doc__)
    if os.getuid() and not TEST:
        raise SystemExit("radeon-freeze: this has to be root's (the chip's registers).")
    why = unfit()
    if why:
        Log().now("not begun: %s." % why)          # (what it says itself is thrown away by the command above)
        raise SystemExit("radeon-freeze: not begun: %s." % why)
    chip, who, log, state = Chip(), person(), Log(), load()
    try:
        never = open("/sys/module/radeon/parameters/lockup_timeout").read().strip() == "0"
    except OSError:
        never = bool(TEST)
    if way == "live" and not never:
        raise SystemExit("radeon-freeze: for this the Mac has to be started with radeon.lockup_timeout=0.")
    if not TEST:
        try:
            ctypes.CDLL(None).mlockall(3)           # (nothing of this is to be fetched from the disk when it matters)
            os.sched_setscheduler(0, os.SCHED_RR | os.SCHED_RESET_ON_FORK, os.sched_param(5))        # (only this: what it starts runs as ever)
        except OSError:
            pass
    fail = next((d["step"] for d in state["done"] if failed(d) and "," not in d["step"]), None)
    plan = []
    if way == "live":
        if not fail:
            raise SystemExit("radeon-freeze: no step has failed yet.")
        s = next(s for s in STEPS if s[0] == fail)
        plan = [("%s, without the kernel's reset" % fail, s[2], s[3], s[4])]
    elif not fail:
        had = [d["step"] for d in state["done"]]
        plan = [(s[0], s[2], s[3], s[4]) for s in STEPS if s[0] not in had]
    else:
        had = {d["step"]: failed(d) for d in state["done"]}
        ways = [switched(fail, None)] + [switched(fail, n) for n, _ in SWITCHES]
        if not had.get(ways[0][0]) and not any(had.get(v[0]) for v in ways[1:]):
            plan = [v for v in ways if v[0] not in had]
    if not plan:
        log.now("nothing is left to do:\n" + verdict(state))
        return
    xrandr = ["runuser", "-u", who[0].pw_name, "--", "xrandr"] if os.getuid() == 0 and who[0].pw_uid else ["xrandr"]

    def screen(*more):
        try:
            return subprocess.run(xrandr + list(more), env=dict(os.environ, **who[1]), capture_output=True, text=True, timeout=10).stdout
        except (OSError, subprocess.SubprocessError):
            return ""
    was = re.search(r"^(\S+) connected[^\n]*\n(?:[ \t][^\n]*\n)*?\s+(\d+x\d+)[^\n]*\*", screen(), re.M)
    log.now("radeon-freeze, %s, Linux %s, %s; the kernel resets the chip: %s; who draws: %s; screen %s\n         now: %s" % (
        time.strftime("%Y-%m-%d"), platform.release(), " ".join(re.findall(r"\S*(?:radeon|agpmode)\S*", open("/proc/cmdline").read())) or "nothing about radeon on the kernel's line",
        "never" if never else "after 10 s", ", ".join(sorted(set(drawers().values()))) or "?", was[2] if was else "?", ", ".join(v[0] for v in plan)))
    began = [l for l in subprocess.run(["dmesg"], capture_output=True, text=True, errors="replace").stdout.split("\n") if "EXT4-fs" in l and re.search("recover|orphan|error", l)]
    log.now("the disk at this start of the Mac: " + ("\n         ".join(began[:6]) or "nothing to put right"))
    for name, seconds, command, env in plan:
        how = run(log, chip, state, name, seconds, command, env, who, way == "live", itself)
        now = re.search(r"^(\S+) connected[^\n]*\n(?:[ \t][^\n]*\n)*?\s+(\d+x\d+)[^\n]*\*", screen(), re.M)
        if was and now and now[2] != was[2]:
            screen("--output", was[1], "--mode", was[2])
        if how == "stalled":
            return
    shutil.rmtree(DATA + "/home", ignore_errors=True)
    log.now("ended:\n" + verdict(state))


if __name__ == "__main__":
    main()
