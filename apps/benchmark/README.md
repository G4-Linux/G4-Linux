# g4-bench: how fast is this Mac, and did a change make it faster?

    g4-bench run                      a quick run, about a minute       g4-bench list           every test
    g4-bench run --full               everything, under 15 minutes      g4-bench show FILE      a result, for people
    g4-bench run --only mem.move,kernel.switch                          g4-bench compare BEFORE.json AFTER.json

It needs nothing but the C library, runs as an ordinary user, installs nothing and leaves nothing running or lying about. A window for it can be
made from `list --json`, `run --events --output FILE` (a line of JSON for each step) and the result file.

## Why it can be believed

- **Rounds, not samples, are what counts.** Every test runs in 6 rounds (8 in a full run), each in a new process, with new memory, in a new order. Within one
  process a hundred samples can agree to 0.1% and the next process be 15% off, because it got other pages of memory: the copies of 1 MB measured
  on a PowerBook on 22 December 2026 gave 331 MB/s in one run and 396 in another. An interval made from samples would have called that a sure difference.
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

**One result a side can't see what changes from one start of the Mac to the next.** For a kernel, take two or three of each, with a restart between:
`compare A1.json,A2.json,A3.json B1.json,B2.json,B3.json`. It then uses the files as what varies, if they do.

**Which tests differ from start to start, and by how much?** `spread A1.json,A2.json,A3.json`, of one Mac with nothing changed, ranks them, and says how small a change
each could show. No G4 has been asked yet.

## The result file

`schema/g4-bench-1.schema.json` describes it: the Mac, its processor and clocks, caches, memory, kernel, command line, C library, the conditions, and for each
test every sample of every round. `c_library_code` is a checksum of the library's code, so two builds of one version can be told apart. No host or user
name, serial number, network address or disk's name is in it; on the kernel's command line those are "...".

**Scores**: 1000 is the reference Mac, 2000 one twice as fast, the geometric mean over a group's tests. There is no reference Mac yet: until a real G4's full run is
put at `/usr/share/g4linux/benchmark/reference.json` it says "not measured yet". No number for it is made up.

## What to expect of a 1 GHz 7447 or 7457 (nothing here is measured by g4-bench yet)

From the MPC7450 User's Manual (rev. 3.1, chapter 6), at one cycle a nanosecond. A result far off is a mistake in the test, or a discovery.

| Test | Should be | Why |
|---|---|---|
| `mem.latency.16k` | 3.0 ns | a load from the first-level cache takes 3 cycles (table 6-7) |
| `mem.latency.128k` | 9 ns | 9 cycles from the second level (6.7.6.5.5); 33 from a third at 4:1 |
| `mem.tlb.512` over `.64` | more | the TLB has 128 entries, for 512 KB |
| `mem.move.gpr.8k`, `.fpr.8k` | under 2000 MB/s | a load and a store of 4 bytes take 2 cycles; a `stfd` alone takes 3 |
| `mem.move.altivec.8k` | under 8000 MB/s | 16 bytes in 2 cycles; 5100 was measured with another program |
| `mem.move.altivec-dcbt.8m` | about 330 MB/s | measured with another program |
| `cpu.int.divide` | about 28 ns | `divwu` 23 cycles, `mullw` 4, `subf` 1 |
| `cpu.fp.divide` | about 45 ns | `fdiv` 35, `fadd` 5, `fmul` 5 |
| `kernel.fault.fresh` | about 16 us | measured with another program |
| `kernel.switch` | under 18 us | 18 us measured with another program, with a copy on each side |

## What the names mean

- `mem.move.REGISTERS-HELP.SIZE`: the same copy with plain, floating-point or AltiVec registers; `dcbt` and `dst` ask for memory ahead of time, `dcbz` makes a line of
  the destination without reading it first. The best of them is what a copy routine in the kernel or the C library could reach on this Mac. (`dcbz` can't be used on memory that isn't cached.)
- `libc.*.mix`: sizes and alignments as programs have them, in an order the processor can't foresee.
- `kernel.switch`: to another process and back, by two pipes, on one processor; `.altivec`: both have AltiVec registers in use, which the kernel must save and bring back.
- `kernel.read.64k.hot`: one block again and again, from the processor's cache; without `.hot` it goes through 8 MB of memory.
- `kernel.udp.checksum` against `kernel.udp`: the loopback device never needs a checksum, so a plain datagram (and all of TCP to itself) has none. Sent in parts it has: see kernel.c.
- `kernel.exec` starts g4-bench itself, for nothing, the way it was started: by `ld.so.1 --library-path DIR g4-bench run` it's that C library's start that is measured.
- `disk.*` uses one file without a name in `/var/tmp` (`--dir`), 48 MB in a quick run and 256 in a full one, never a device. In a live system there's no disk to test, and it says so.

## Tests

`make check`, or for another processor `BENCH=ppc/g4-bench RUN="qemu-ppc -L ROOT" tests/check.sh --short`. An emulator shows that the work is right. It never says how fast.
`G4_BENCH_SPOIL=all` makes every test's work wrong before it's checked: `make check` asks that not one of them passes then.
