#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""What the ADB trackpad of a G4 laptop from before 2005 can do, and what it sends with one finger and with two.

  sudo python3 probe.py            its three registers: 1 second, no fingers needed
  sudo python3 probe.py --watch    then also 50 seconds of fingers, five steps, said on the screen
  sudo python3 probe.py --watch --raw    and every packet at the end, for the driver's test

IT WRITES NOTHING TO THE TRACKPAD, and changes no setting. No file is written, nothing is installed.

- The registers: /dev/adb is asked with "Talk", ADB's word for reading. A question has to be written to that file to be
  asked, two bytes: 0, then the trackpad's address and the register. talk() below is the only place that does it, and it
  refuses anything that isn't a Talk of register 1, 2 or 3 to the trackpad. "Listen" (writing), "Flush" and "Reset" aren't in here.
  pbbuttonsd asks for registers 1 and 2 in the same way whenever somebody starts to type.
- The packets (--watch): nothing is asked of the trackpad at all. The kernel's PMU driver keeps the last thing it received in 88 bytes
  of its own memory; they are read, only read, about 1000 times a second through /proc/kcore, at the address the kernel's
  own System.map gives. Two checks come first: that map and the running kernel must be the same one, or it stops.

THE KEYBOARD goes through the same 88 bytes. A packet that isn't the trackpad's is dropped by its first bytes: not looked at, counted, kept or
printed. Still, best type nothing while it runs.
"""
import errno, os, struct, sys, time

PACKET, QUERY, GETDEVINFO, MOUSE = 0, 7, 1, 3          # linux/adb.h
ADB, AUTO = 0x10, 0x04                                 # linux/pmu.h: an ADB packet, sent by the device itself
FILLING = 1                                            # via-pmu.c, enum int_data_state: a packet is coming in just now
ORDER = sys.byteorder
STEPS = (("Take your hands off the trackpad.", 4),
         ("ONE finger: move the pointer in slow circles.", 9),
         ("TWO fingers side by side: slide them up and down, then left and right.", 14),
         ("ONE finger, keep it moving. Put a second one beside it, lift it, again and again.", 11),
         ("Tap three times with one finger. Then press the trackpad's button twice.", 9),
         ("Lay the side of your hand on the trackpad, and lift it.", 7))


def stop(why): sys.exit("Stopped: " + why)


# ------------------------------------------------------------------------------------------------ the registers

def answer(fd, question):
    """Asks /dev/adb and waits 2 seconds at most for what comes back."""
    if os.write(fd, question) != len(question): stop("/dev/adb took only a part of the question")
    end = time.monotonic() + 2
    while True:
        try: return os.read(fd, 32)
        except BlockingIOError:
            if time.monotonic() > end: stop("/dev/adb doesn't answer")
            time.sleep(.002)
        except OSError as e:
            if e.errno == errno.EIO: return b""
            raise


def talk(fd, address, register):
    """Reads one register of the device at an address: its bytes, without the command that comes first."""
    command = address << 4 | 0x0C | register
    if address not in range(1, 16) or register not in (1, 2, 3) or command & 0x0C != 0x0C: raise ValueError("only a Talk of register 1, 2 or 3")
    return answer(fd, bytes((PACKET, command)))[1:]


def find(fd):
    """The mice's addresses, out of the kernel's own list: nothing goes over the bus for that."""
    out = []
    for a in range(1, 16):
        r = answer(fd, bytes((QUERY, GETDEVINFO, a)))
        if len(r) == 2 and r[0] == MOUSE: out.append((a, r[1]))
    return out


def show(b): return " ".join("%02x" % x for x in b) or "(no answer)"


def registers():
    try: fd = os.open("/dev/adb", os.O_RDWR | os.O_NONBLOCK)
    except OSError as e: stop("/dev/adb: %s. Is this run with sudo, on a Mac with ADB?" % e.strerror)
    try:
        mice = find(fd)
        if not mice: stop("the kernel knows of no ADB mouse or trackpad in this Mac")
        pad = None
        for a, handler in mice:
            one = talk(fd, a, 1)
            print("\nADB address %d, handler %#04x" % (a, handler))
            print("  register 1: %s" % show(one))
            if one[:4] != b"tpad": print("    not an Apple trackpad: left alone"); continue
            pad = a; three = talk(fd, a, 3); two = talk(fd, a, 2)
            print("  register 2: %s" % show(two)); print("  register 3: %s" % show(three))
            explain(one, two, three)
        if pad is None: stop("no Apple trackpad among them")
        return pad
    finally: os.close(fd)


def explain(one, two, three):
    """What each byte should mean. SURE: more than one source, the kernel's own driver among them. LIKELY: two public sources that agree.
    ONE SOURCE: Apple's published driver alone (facts about the bytes, none of its code is here). UNKNOWN: said so."""
    say = lambda what, value, meaning, how: print("    %-10s %-12s %s  [%s]" % (what, value, meaning, how))
    print("  register 1")
    say("0 to 3", show(one[:4]), '"tpad", an Apple trackpad', "SURE")
    if len(one) < 8: print("    only %d bytes: this pad says no more" % len(one)); return
    say("4 and 5", show(one[4:6]), "%d steps to the inch" % (one[4] << 8 | one[5]), "LIKELY")
    say("6", show(one[6:7]), {0: "absolute positions", 3: "relative movement, what the kernel sets", 13: "the mode in which register 2 is set"}.get(one[6], "a mode nobody describes"), "SURE" if one[6] in (3, 13) else "LIKELY")
    say("7", show(one[7:8]), {4: "says 4 buttons: W-ENHANCED, it reports two fingers by itself", 2: "says 2 buttons: NOT W-enhanced, it can't tell two fingers from one"}.get(one[7], "a number of buttons nobody describes"), "SURE" if one[7] == 4 else "ONE SOURCE")
    print("  register 2")
    if len(two) < 8: print("    %d bytes: nothing to explain" % len(two))
    elif one[6] != 13: print("    it says how tapping is set only in mode 0x0d, and this is %#04x: not explained. Ask pbbcmd query SYSINFO TPMode" % one[6])
    else:
        say("0", show(two[:1]), "tapping %s" % ("on" if two[0] & 128 else "off"), "SURE")
        say("1", show(two[1:2]), "tap and drag %s" % ("on" if two[1] & 128 else "off"), "SURE")
        say("2, 4 to 6", show(two[2:3] + two[4:7]), "times and limits", "UNKNOWN")
        say("3", show(two[3:4]), "drag lock %s" % ("on" if two[3] == 0xff else "off"), "LIKELY")
        say("7", show(two[7:8]), "its lower half, %d, is the width that counts as a palm" % (two[7] & 15), "ONE SOURCE")
    print("  register 3")
    if len(three) >= 2: say("0 and 1", show(three[:2]), "its address, %d, and its handler, %#04x" % (three[0] & 15, three[1]), "SURE")


# -------------------------------------------------------------------------------------------------- the packets

class Kernel:
    """The running kernel's memory, read only, and where its own map says things are."""
    WANTED = ("interrupt_data", "int_data_last", "int_data_state", "interrupt_data_len", "linux_banner", "adb_request", "_sdata", "_end")

    def __init__(self, release=None, root=""):
        release = release or os.uname().release; path = "%s/boot/System.map-%s" % (root, release); self.at = {}
        try:
            with open(path) as f:
                for line in f:
                    w = line.split()
                    if len(w) == 3 and w[2] in self.WANTED:
                        if w[2] in self.at: stop("%s has %s twice" % (path, w[2]))
                        self.at[w[2]] = int(w[0], 16)
        except OSError as e: stop("%s: %s" % (path, e.strerror))
        missing = [w for w in self.WANTED if w not in self.at]
        if missing: stop("%s hasn't got %s" % (path, ", ".join(missing)))
        try: self.fd = os.open(root + "/proc/kcore", os.O_RDONLY)
        except OSError as e: stop("/proc/kcore: %s. Is this run with sudo?" % e.strerror)
        self.parts = self.segments()
        # First check: a function is where the map says. Second: the kernel's own words are there too, the same as /proc/version.
        with open(root + "/proc/kallsyms") as f: there = [int(l.split()[0], 16) for l in f if l.split()[2:3] == ["adb_request"]]
        if there == [0]: stop("this kernel hides its addresses (kernel.kptr_restrict)")
        if there != [self.at["adb_request"]]: stop("the map in /boot isn't this kernel's (adb_request)")
        with open(root + "/proc/version", "rb") as f: words = f.read().strip()
        if not words or self.read(self.at["linux_banner"], len(words)) != words: stop("the map in /boot isn't this kernel's (its name)")
        d = self.at["interrupt_data"]; self.first = d; self.size = self.at["interrupt_data_len"] + 8 - d
        if not self.at["_sdata"] <= d < d + self.size <= self.at["_end"] or not 72 <= self.size <= 128: stop("the packets aren't kept as this program expects")
        self.state, self.lens = self.at["int_data_state"] - d, self.at["interrupt_data_len"] - d

    def segments(self):
        """/proc/kcore is an ELF file: which addresses are where in it."""
        head = os.pread(self.fd, 64, 0)
        if head[:4] != b"\x7fELF": stop("/proc/kcore isn't what it should be")
        big, wide = "<>"[head[5] - 1], head[4] == 2
        if wide: off, size, n = *struct.unpack_from(big + "Q", head, 32), *struct.unpack_from(big + "HH", head, 54)
        else: off, size, n = *struct.unpack_from(big + "I", head, 28), *struct.unpack_from(big + "HH", head, 42)
        out = []
        for i in range(n):
            p = os.pread(self.fd, size, off + i * size)
            if wide: kind, _, at, v, _, length = struct.unpack_from(big + "IIQQQQ", p)
            else: kind, at, v, _, length = struct.unpack_from(big + "IIIII", p)
            if kind == 1: out.append((v, length, at))
        return out

    def where(self, address, size):
        for v, length, at in self.parts:
            if v <= address and address + size <= v + length: return at + address - v
        stop("%#x isn't in this kernel's memory" % address)

    def read(self, address, size): return os.pread(self.fd, size, self.where(address, size))


def packets(now, before, state, lens, command):
    """The trackpad's packets in the two places where the kernel keeps what came, if they changed since the last look."""
    word = lambda at: int.from_bytes(now[at:at + 4], ORDER)
    for k in 0, 1:
        n = word(lens + 4 * k); b = now[32 * k:32 * k + 32]
        if word(state + 4 * k) == FILLING or b[0] & (ADB | AUTO) != ADB | AUTO or b[1] != command or not 3 <= n <= 32:
            before[k] = b""; continue           # (coming in, the keyboard's, or none: the next one is new, even if it's the same again)
        if b[:n] != before[k]: before[k] = b[:n]; yield b[2:n]


def count_of_adb():
    """ADB packets of every kind since the Mac started, or None."""
    try:
        with open("/proc/pmu/interrupts") as f:
            for l in f:
                if "ADB" in l: return int(l.split()[1])
    except (OSError, ValueError, IndexError): pass
    return None


def meaning(p):
    """A packet of 4 bytes, as Apple's published driver takes a W-enhanced trackpad's, or of 5, as a PowerBook5,5's sends them. In 5 the palm's bit is always 0."""
    if len(p) < 4: return "%d bytes" % len(p)
    f = [w for w, on in (("button", not p[0] & 128), ("tap", not p[1] & 128), ("TWO FINGERS", not p[3] & 128), ("palm", len(p) == 4 and not p[2] & 8), ("edge", not p[2] & 128), ("no finger", p[3] & 8)) if on]
    return "%d bytes: %s" % (len(p), ", ".join(f) or "one finger")


def moved(p):
    """Movement in x and y: 7 bits each, and 3 more in every further byte."""
    y, x, bits = p[0] & 127, p[1] & 127, 7
    for b in p[2:5]: y |= (b >> 4 & 7) << bits; x |= (b & 7) << bits; bits += 3
    return tuple(v - (1 << bits) if v >> bits - 1 else v for v in (x, y))


def watch(pad, raw):
    k = Kernel(); at = k.where(k.first, k.size); command = pad << 4 | 0x0C; before = [b"", b""]; everything = []
    print("\nNow the fingers. Five steps, a little under a minute. Please type nothing meanwhile.")
    for number, (text, seconds) in enumerate(STEPS):
        print("\n%s%s   (%d seconds)" % ("" if not number else "%d. " % number, text, seconds), flush=True)
        got = []; looks = 0; adb = count_of_adb(); list(packets(os.pread(k.fd, k.size, at), before, k.state, k.lens, command)); start = time.monotonic(); end = start + seconds
        while (now := time.monotonic()) < end:
            looks += 1
            for p in packets(os.pread(k.fd, k.size, at), before, k.state, k.lens, command): got.append((now - start, p))
            time.sleep(.0006)
        everything.append(got); after = count_of_adb()
        say(got, looks / seconds, None if adb is None or after is None else after - adb)
    if raw:
        print("\nEvery packet: seconds, bytes. This is how fingers moved, and nothing else.")
        for number, got in enumerate(everything):
            print("step %d" % number)
            for i in range(0, len(got), 6): print("  " + "  ".join("%.3f %s" % (t, p.hex()) for t, p in got[i:i + 6]))
    print("\nDone. Thank you.")


def say(got, looks, adb):
    print("   %d packets seen, %.0f looks a second%s" % (len(got), looks, "" if adb is None else ", the kernel counted %d (the keyboard's among them)" % adb))
    runs = []
    for t, p in got:
        m = meaning(p); x, y = moved(p)
        if runs and runs[-1][0] == m and t - runs[-1][2] < .5: r = runs[-1]; r[2] = t; r[3] += 1; r[4] += x; r[5] += y; r[6] = max(r[6], abs(x), abs(y))
        else: runs.append([m, t, t, 1, x, y, max(abs(x), abs(y)), p])
    for m, a, b, n, x, y, most, p in runs[:30]: print("   %6.2f to %5.2f s  %4d x  %-34s x %+5d y %+5d, most %3d; first %s" % (a, b, n, m, x, y, most, p.hex(" ")))
    if len(runs) > 30: print("   and %d more changes" % (len(runs) - 30))


def main(a):
    if a in (["-h"], ["--help"]): print(__doc__); return
    if set(a) - {"--watch", "--raw"} or a == ["--raw"]: sys.exit(__doc__)
    try:
        with open("/proc/device-tree/model") as f: model = f.read().strip("\0\n")
    except OSError: model = "?"
    print("%s, kernel %s" % (model, os.uname().release)); pad = registers()
    if "--watch" in a: watch(pad, "--raw" in a)


if __name__ == "__main__": main(sys.argv[1:])
