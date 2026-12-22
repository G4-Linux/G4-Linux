# Fuzzing our own parsers

Our apps read files, disks and network answers from strangers, in C. Each `targets/NAME.c`
feeds one of those parsers whatever bytes it's given, built with AddressSanitizer and
UBSan. Run in the forge VM:

    bin/forge run bash scripts/tests/fuzz/seeds.sh [TARGET...]    # every seed once: the regression test
    bin/forge run bash scripts/tests/fuzz/build.sh TARGET         # into ~/work/fuzz/bin
    bin/forge run bash scripts/tests/fuzz/run.sh TARGET SECONDS   # look for new ones, at nice 19

`run.sh` starts again after each crash and keeps one input for each place it happens in
`~/work/fuzz/work/TARGET/crashes`, with its log. To see one again: `~/work/fuzz/bin/TARGET FILE`.

- `engine.c` is a small coverage-guided fuzzer, for gcc has none; with `CC=clang` the same
  targets use libFuzzer. A call longer than `-t` milliseconds of
  processor time is kept as slow, and one of ten times that is stopped as a hang.
- `seeds/TARGET/` are inputs written by hand: ordinary ones, and one for each fault found.
  Those that aren't text are made by `binary-seeds.py`. `dict/` holds words worth inserting.
- `targets/outside.h` gives a target a folder of its own, and fails if anything beside it is
  touched ("../", links). `fakesoup.h` and `fakeconn.h` stand in for the network.
- Most targets `#include` the app's source, to reach its static functions. `build.sh` lists
  each one's packages and other sources.

A new target: `targets/NAME.c` with `LLVMFuzzerTestOneInput`, a line in `build.sh`'s
`spec()`, and a few seeds. When it finds something, keep the smallest input as a seed.

The G4 is 32-bit and big-endian; these run on the VM's own processor, so sizes that come
round at 4 GB (`offset + length > size`) don't show here: look for them by reading. Slow
`g_strsplit` and `strstr` on long inputs are AddressSanitizer's, not ours.
