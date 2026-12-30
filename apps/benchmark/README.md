# g4-bench: how fast is this Mac, and did a change make it faster?

    g4-bench run                      a quick run, about a minute       g4-bench list           every test
    g4-bench run --full               everything, under 15 minutes      g4-bench show FILE      a result, for people
    g4-bench run --only mem.move,kernel.switch                          g4-bench compare BEFORE.json AFTER.json

    g4-bench send FILE                shows what would go to G4 Linux, and asks

It needs nothing but the C library, runs as an ordinary user, installs nothing and leaves nothing running or lying about, and it never talks to a network: `send` is a
program of its own (g4-bench-send, Python), see "Sending a result". Its window, `g4-benchmark`,
is a program of its own (app.c) and measures nothing: it starts `run --events --wait --output FILE`, which says each step in a line of JSON and then waits for a line back. The
window draws between a line and its answer, and only every few seconds, so its drawing never falls into a measurement; if the window goes away, the run stops.
Its bars are against `reference.c`, made by `tests/reference.py` from a PowerBook's results.

## Why it can be believed

- **Rounds, not samples, are what counts.** Every test runs in 6 rounds (8 in a full run), each in a new process, with new memory, in a new order. Within one
  process a hundred samples can agree to 0.1% and the next process be 15% off, because it got other pages of memory: the copies of 1 MB measured
  on a PowerBook on 22 December 2026 gave 331 MB/s in one run and 396 in another. An interval made from samples would have called that a sure difference.
- **Each round starts g4-bench afresh.** A copy of a running program (fork) has its addresses, all of them, and those can decide: in two runs of one PowerBook with nothing
  changed, `cpu.vec.transform.altivec` came to 33.5 in all eight rounds of the first and to 34.7 in all eight of the second. Rounds that agree like that make chance look like
  a sure difference. With addresses of their own the rounds show it: both values came up within each of three runs of 1.1. A round that can't start, or ends too early, is a failed test and is said to be one.
- **Pages in a random order.** The kernel hands the pages one process gave back to the next, in the same order, so all rounds would have the same luck
  with the second-level cache. `pages()` touches them in a random order. Where a test's memory is about as large as that cache (64 KB to 2.5 MB), **every sample**
  gets other pages, at the same addresses and with the same contents: a round is then the middle of several draws, and `mad` says how far they lie apart.
- **The clock** is the PowerPC's time base, held against the kernel's clock before it's believed. Loop counts are found so that a sample lasts 2 to 50 ms; what
  that takes is the warm-up and isn't kept.
- **A wrong answer is a failed test, not a fast one.** Every test's work ends in something that's checked: against an answer worked out another way
  (`tests/golden.py`), against the original, or by all 32 AltiVec registers being what they were.
- **What disturbs it is said.** The processor's clock is measured before and after each test in each round (a chain of additions, one a cycle), the
  sensors are read, and so is the time others had the processor. It's in the result, in `notes` and in each test's `flags`. Nothing is left out or put right.
- **The compiler can't cheat**: no vectorising, no turning loops into calls, inputs it can't know. The copies with `dcbz`, `dst` and AltiVec are assembler.

## How `compare` decides

Welch's t test between the rounds' medians, on a logarithmic scale, then Holm's correction over all tests compared: with two hundred tests, "95% sure" for
each would give ten differences where there is none. A difference counts if **even one false one among them all** would come up less than once in 20 comparisons,
and if it's at least 2% (`--least`). For the rest it says "no real difference", or, where a test varies so much that a change of 5% wouldn't show, that it can't say.
`tests/truth.c` tries it on thousands of made-up results: no difference is taken for one in 1 to 3% of comparisons, 5% is found in 97% of the tests of a quick
run and 99.9% of a full one, and in noise of 10% nothing is claimed.

**A quick run and a full one aren't compared.** With nothing changed the PowerBook's differed by 9% in `kernel.fork`, 6% in a pipe and 5% in the second-level cache: other tests ran before each, and for less time.

Whether a round was disturbed is decided without looking at its result: others had over a fifth of the processor, or its clock was down. The run measures such a round once more and keeps the calmer one; `compare` and `spread` leave out what's still disturbed, and a test with more than half of its rounds like that isn't judged at all, because its numbers are about whoever disturbed it. `--anyway` takes everything.

**What a run can't know of itself** is how much the next one differs. `noise.c` has it for each test, made by `tests/noise.py` from three runs of one PowerBook with nothing
changed: the more of what the test did and what others of its kind did. `compare` adds that, and counts in that a table from a few runs isn't sure either. `disk.read.cached`, for
one, reads 360 or 430 MB/s, and a whole run can keep to one of the two. Tried on runs it wasn't made from (a table from two of the three, then each of those against the third),
it claimed no difference in six comparisons of 189 tests.

How small a change can be shown there, over all tests at once: with one result a side the middle test shows 6.5%, a quarter of them 2%. With three a side the middle one
shows 2.9%, half of them 3%, a third 2%. Making a fresh page (`kernel.fault.fresh`) and writing to a file in memory (`disk.write.cached`) show only large ones. `--json` has the limit for each (`smallest_seen`).
For `kernel.fault.fresh` that's because of one run: in two of its eight rounds, one after the other, a fresh page took 31 us instead of 15.7. Other tests that take new memory were slower
there as well, nothing else was, and no other program was busy. The cause isn't known. Those rounds are kept, and the limit is as wide as they make it (50% with three results a side).

**One result a side can't see what changes from one start of the Mac to the next.** For a kernel, take two or three of each, with a restart between:
`compare A1.json,A2.json,A3.json B1.json,B2.json,B3.json`. It then uses the files as what varies, if they do.
Several results from one start show how much the numbers move from hour to hour, but not where the kernel's own data comes to lie the next time; `compare` says so when that's all it has. A C library can be changed while the Mac runs: there one start is enough, and best is to alternate (before, after, before, after).

**Which tests differ from start to start, and by how much?** `spread A1.json,A2.json,A3.json`, of one Mac with nothing changed, ranks them, and says how small a change
each could show.

## The result file

`schema/g4-bench-1.schema.json` describes it: the Mac, its processor and clocks, caches, memory, kernel, command line, C library, the conditions, and for each
test every sample of every round. `c_library_code` is a checksum of the library's code, so two builds of one version can be told apart. No host or user
name, serial number, network address or disk's name is in it; on the kernel's command line those are "...". `update` is the update of G4 Linux the Mac had, and `packages` the
versions of glibc, webkit-gtk, xorg-server and mesa: written down when it's measured, because by the time a result is sent or compared the Mac may have others.

There is no score. A slow disk and a quick processor don't add up to a number that says anything about either.

## Sending a result

After every run that came to its end the window asks whether the result may go to G4 Linux (send.c), so that speed is on record by model and by update. Not after a run that was
stopped, and not when an old result is opened; File > Send to G4 Linux does that. There's no "don't ask again" and no answer given beforehand: Return and Esc mean Don't Send,
wherever the keyboard is. Nothing goes out before Send is pressed, not even a question whether the website is there.

`g4-bench-send --text FILE` makes what goes out, without a network. The window shows that text and hands the same bytes to `--post`, so what's sent is what was shown.

- **Only what's named goes.** The fields are listed in g4-bench-send, each with what it may look like; anything else stays, whatever it's called. A note goes only if it's one of the
  sentences engine.c makes, and a kernel's own name only if it's G4 Linux's. `scripts/tests/benchmark-send.sh` plants names, numbers and addresses everywhere and looks for them.
- **Each round's middle goes, not its samples**: 80 KB for a full run instead of 360. With it the lowest clock around the round and the part others had of the processor.
- **No number that says two results are one Mac's** (though two from a rare model may well look it): none for the Mac, not even a random one, and none for the run (`seed`). The day without the time, and how long the Mac was on in minutes: together
  the full ones would give the second it started.
- **The website** (`site/api/help/benchmarks.js`) checks every field again, by itself, and keeps no address with it; for its limit of 10 an hour it has a keyed hash of the address, for two hours at most. The number it gives, B-DAY-..., comes from what's in the result: sent twice in a day
  it's kept once. The Mac keeps the numbers in `~/.local/share/g4linux/benchmark/sent.txt`, so that an owner can have a result deleted.
- **For the team**: `scripts/g4-remote.mjs benchmarks`, with `table` for a table by Mac and update, quick and full runs apart.

A field that's to be sent has to be added in both places, and to what the question says if it's of another kind.

## What a PowerBook G4 measures

A 12-inch PowerBook G4 (PowerBook6,2: a 7447/7457 at 998.4 MHz, 133 MHz bus, 1.25 GB) on 23 December 2026: the middle of three runs of `run --full`, 745 to 773 seconds each, 189 of 194
tests. Two need a second processor, and three a kernel that encrypts for programs. "The manual" is Motorola's MPC7450 User's Manual (rev. 3.1, chapter 6). A result far off that is a mistake in the test, or a discovery.

| Test | Measured | The manual, or another program |
|---|---|---|
| `mem.latency.16k` | 3.02 ns | 3 cycles from the first-level cache (table 6-7): 3.00 |
| `mem.latency.128k` | 10.3 ns | 9 cycles from the second level (6.7.6.5.5): 9.0, and some TLB misses |
| `mem.latency.8m` | 129 ns | |
| `mem.tlb.512` over `.64` | 32.8 over 3.03 ns | the TLB has 128 entries, for 512 KB |
| `mem.move.gpr.8k` | 1318 MB/s | a load and a store of 4 bytes take 2 cycles: 1997 at most |
| `mem.move.fpr.8k` | 2618 MB/s | a `stfd` alone takes 3 cycles: 2662 at most |
| `mem.move.altivec.8k` | 6172 MB/s | 16 bytes in 2 cycles: 7987 at most |
| `mem.move.altivec-dcbt.8m` | 364 MB/s (360 to 369) | 330, with another program |
| `cpu.int.divide` | 27.1 ns | `divwu` 23 cycles, `mullw` 4, `subf` 1: 28.0, if none overlap |
| `cpu.fp.divide` | 46.4 ns | `fdiv` 35, `fadd` 5, `fmul` 5: 45.1 |
| `kernel.fault.fresh` | 15.7 us | 16, with another program |
| `kernel.switch` | 17.2 us (17.1 to 17.2) | 18, with another program and a copy on each side |

The processor's clock is measured with a chain of additions, one a cycle. Until 23 December 2026 the measuring loop's own count and branch weren't taken into account, so results from before
have it 1.5% too low (984 MHz for 998.4). `show`, `compare` and the window put that right when they read such a result. It never touched a test's number, and `compare` holds
a round's clock only against others of the same run.

## What the names mean

- `mem.move.REGISTERS-HELP.SIZE`: the same copy with plain, floating-point or AltiVec registers; `dcbt` and `dst` ask for memory ahead of time, `dcbz` makes a line of
  the destination without reading it first. The best of them is what a copy routine in the kernel or the C library could reach on this Mac. (`dcbz` can't be used on memory that isn't cached.)
- `libc.*.mix`: sizes and alignments as programs have them, in an order the processor can't foresee.
- `kernel.switch`: to another process and back, by two pipes, on one processor; `.altivec`: both have AltiVec registers in use, which the kernel must save and bring back.
- `kernel.read.64k.hot`: one block again and again, from the processor's cache; without `.hot` it goes through 8 MB of memory.
- `kernel.udp.checksum` against `kernel.udp`: the loopback device never needs a checksum, so a plain datagram (and all of TCP to itself) has none. Sent in parts it has: see kernel.c.
- `kernel.exec` starts g4-bench itself, for nothing, the way it was started: by `ld.so.1 --library-path DIR g4-bench run` it's that C library's start that is measured.
- `kernel.sha256`, `kernel.aes`: the kernel's own, asked for through a socket. `kernel.pack`, `kernel.unpack`: a page into zram and out again, with all that belongs to it; only where
  zram is the first swap, so that nothing is written to a disk.
- `disk.*` uses one file without a name in `/var/tmp` (`--dir`), 48 MB in a quick run and 256 in a full one, never a device. In a live system there's no disk to test, and it says so.

## Graphics: g4-bench-x

`make graphics` builds a second program with the same commands, the same result file and other tests: `x.*` (the X server: rectangles, scrolling, pictures with and without shared
memory, XRender's see-through pictures, scaling and letters) and `gl.*` (OpenGL 1.3, no shaders). It's apart so that g4-bench needs no display and no library for one.
Every sample ends with a pixel read back, or `glFinish()`: asking is quick, the drawing is what takes time. Afterwards each kind of drawing is done once more from something
known, and every pixel is compared. While it runs, a window stands in the middle of the screen; with the desktop's effects on, their part is in the numbers.

## The road to the graphics chip

A page of the window (road.c) that has nothing to do with g4-bench: a drawing of the road from memory to the graphics chip with the clocks along it, and three bars while it
measures. It isn't part of a result, has no place in the file, and is neither kept nor sent.

- **What's read** (`g4road.h`, for System Information too: `shell/g4road.h` is the same file, and a test holds them together) can be read by everybody: the device tree, `/sys`, X's log, and
  `/run/g4linux/power`, where Energy Saver's service writes the clocks of a GeForce FX Go5200. An owner can't read the chip's AGP registers, so the rate is from X's log, or from what the
  kernel's driver was told. What nothing says is "not known". A Radeon's clocks are the firmware's (`ATY,SCLK`, `ATY,MCLK`), and it says so.
- **The most a road can carry** follows from its clock: 4 bytes at 33.33 or 66.67 MHz, and for AGP that times its rate.
- **What's measured** (`g4-benchmark --road`, road-run.c): a picture of 1000 x 640 put into a window from shared memory, read back, and moved by 74 lines within the window. 20 samples of 0.2 s
  each; the last figure is their middle. The window is one nobody sees, with a picture of its own in the chip's memory. Each road ends with a look whether the right picture is there.
- **The page draws between two samples** and only then answers; the next sample begins 60 ms after its picture is done. It doesn't answer while its window isn't in front. Stop, another
  page, or closing the window ends the process that measures.
- Measured are chips that nouveau or the Radeon driver draws with. With Safe graphics the processor draws, and the page says so.

In Terminal: `yes "" | g4-benchmark --road`.

## Tests

`make check`, or for another processor `BENCH=ppc/g4-bench RUN="qemu-ppc -L ROOT" tests/check.sh --short`. An emulator shows that the work is right. It never says how fast.
`scripts/tests/benchmark-road.sh` tries the road's page, on Macs that are made up. `scripts/tests/benchmark-app.sh` tries the window (`send` is the question, against `tests/fake-site.py`), `scripts/tests/benchmark-send.sh` what goes out and the website's side.
`G4_BENCH_SPOIL=all` makes every test's work wrong before it's checked: `make check` asks that not one of them passes then.
