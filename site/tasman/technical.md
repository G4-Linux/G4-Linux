# Technical bits

<!-- The technical page's words: technical.py makes the page of them. An item ends with what it bought, how it was checked
     and where it is, a line each. -->

G4 Linux is a Linux for one family of computers: the 32-bit, big-endian PowerPC G4s. Making it quick on a 1 GHz processor took work in every layer, and much of that work is useful without our desktop. This page lists it: what was slow or wrong and why it's so on this processor, what we changed, what that bought, and where the patch is.

It's for people who build or maintain software for 32-bit PowerPC: kernels, drivers, distributions, browsers and codecs. Take whatever helps.

**What you may reuse.** Our patches to the Linux kernel are GPL-2.0-only, as the kernel is. Our patches to other packages follow each package's own licence. Our own programs are GPL-2.0-or-later. Some of the best pieces here are other people's work that we build, test and carry, and each is marked with its author. Where no author is named, the work is the G4 Linux project's own.

**Where the numbers come from.** Unless an item says otherwise, from one real computer: a 12-inch PowerBook G4 with a 7447 processor at 998 MHz, 1.25 GB of memory, a GeForce FX Go5200 (NV34) with 32 MB of its own, and a 1024x768 screen. A number from an emulated G4 says *emulated*. Where we never measured a gain, it says *not measured*. Where an item compares *before* and *after* on 23 December 2026, that's the same system without the change and with it. One computer isn't every computer, so measure on yours.

**Where each piece is.** *In Tasman* means in G4 Linux 27 Tasman. *On trial* means written, and waiting for somebody with that computer to try it. *Draft* means tried, and not finished.

## What makes it different

Most Linux desktops for old computers are put together from parts that were made for every computer. In G4 Linux everything you see is ours, made together for the G4, and most of what's under it is changed for the G4. From the top down:

```layers
Apps | From many projects, each with its own look | ours | {Apps}, made together in one style
Menu bar, Dock and Launchpad | A panel from another project | ours | One program, with every app's menus at the top
Windows and effects | A window manager, and perhaps a compositor from another project | ours | Both made for the G4's graphics chips
Log-in and lock screen | From another project again | ours | The same look, from the first second
Toolkit and drawing | As released | changed | GTK, cairo, pixman and Pango with {n:forge/portage/patches/x11-libs/gtk+:3 forge/portage/patches/x11-libs/cairo forge/portage/patches/x11-libs/pixman forge/portage/patches/x11-libs/pango} patches: less drawn, and more of it with AltiVec
Web engine | As released, where it still runs on a G4 | changed | WebKit with {n:forge/portage/patches/net-libs/webkit-gtk} patches
X server | X.Org | same | X.Org, too
Graphics drivers and OpenGL | As released, mostly tried on other processors | changed | {n:forge/portage/patches/x11-drivers/xf86-video-nouveau forge/portage/patches/x11-drivers/xf86-video-ati forge/portage/patches/x11-drivers/xf86-video-r128 forge/portage/patches/x11-drivers/xf86-video-fbdev forge/portage/patches/media-libs/mesa forge/portage/patches/media-libs/mesa-amber} patches for GeForce, Radeon and Rage 128
C library | One build for every PowerPC | changed | Built for the G4, copying memory with AltiVec
Kernel | One build for many computers | changed | Linux with {n:kernel/patches/linux} patches, built only for the G4
```

The patches we carry aren't all our own: some are other people's work, and those are marked with their authors. All of them are in our repository, for anyone to use.

## What bought the most

| What | Before | After | Where |
|---|---|---|---|
| OpenGL on the GeForce FX | 0.2 frames a second, drawn by the processor | 21, drawn by the chip | DRI3 for the X drivers |
| Regular expressions in the Browser (SunSpider's regexp-dna) | 1158 ms | 88 ms | A RegExp JIT for PowerPC, WebKit 0036 to 0039 |
| Fading Launchpad in | 3.8 frames a second | about 30 | Compositor and shell |
| One frame of the Dock | 54 ms | 8.5 ms | Shell |
| Copying 4 KB in the cache | 3.14 µs | 0.80 µs | AltiVec copies for glibc |
| The Browser's own window, from its start | 2.58 s | 1.92 s | Browser |
| A key typed in the Browser's address box | 43.5 ms | 12.8 ms | Browser |
| Drawing the whole screen, a window open | 37.3 ms | 30.1 ms | Compositor (update 1) |
| A 128-pixel step down a long page of plain text in the Browser | 99 ms | 63 ms | WebKit 0051 (update 1) |
| Calculator, from its start to its window on the screen | 1.06 s | 0.79 s | GTK 0003 to 0005, `fontconfig/0001` |
| JavaScript, 33 tests, once more | The engine without the four patches | 1.2 times as fast | WebKit 0167 to 0170 |
| Dragging a window | 20 frames a second | a steady 30, a quarter of the time spent drawing | X driver, Mesa, kernel and compositor |
| Drawing from vertex buffers | 105 frames a second at 72% of the processor | 119 at 8% | Mesa 0001 for the GeForce FX |
| Scrolling a view of icons, one step | 102 ms | 41 ms | GTK 0001 |
| The All Windows overview | 16.3 frames a second | 29.5 | Compositor |
| 64 KB written to a pipe and read back | 156 µs | 77 µs | kernel 0042 |
| A program's fresh page of memory | 15.1 µs | 8.4 µs | kernel 0040 |
| Drawing a scaled picture from memory | 12.3 million pixels a second | 34.4 | `pixman/0002` |
| The first film or sound in a new account, from a cold disk | 3.1 s before it starts | 0.23 s | GStreamer's list, made with the disc |
| Working out what Gnumeric's install needs, the first time | 241 s | 45 s | The ebuilds' metadata, stored |
| Decoding a DVD's MPEG-2 | FFmpeg in C | 1.74 times as fast | FFmpeg's own AltiVec code, switched on |
| Copying 4 MB in memory | 21.0 ms | 12.8 ms | AltiVec copies for glibc |
| Unpacking the live disc, 40 blocks of it | 3.10 s | 2.03 s | kernel 0060 |
| Scrolling and copying a window in memory | 924 ms | about 710 ms | AltiVec copies for glibc |
| Decoding VP9, a 10-second 360p clip | 6.98 s | 4.54 s | FFmpeg's AltiVec patches, by PowerPC Ports |
| Turning the cube back to a desktop of large windows | 19.8 frames a second | 29 | Window manager and Files |
| SunSpider, the whole suite | 6523 ms | 5320 ms | A PowerPC assembly interpreter, WebKit 0030 to 0040 |

## The kernel

Linux 7.3.9, built with GCC 15.3.0 for this processor. All 32 patches in `kernel/patches/linux` are in Tasman's kernel; the ones that do nothing until they're asked say so. Those for graphics chips are under Graphics, those that copy with vectors under Memory and AltiVec, those that quieten the start under Starting up, and those that read the disc under Disks and files.

The newest eight, 0040 to 0062, have never run on a computer with two processors. In the kernel for two, all but 0060 keep to the old way, and the words at the top of each patch say whether the new one can be asked for.

### All 1.25 GB of memory, mapped directly

32-bit PowerPC Linux normally maps 768 MB of memory directly. Anything above that is `HIGHMEM`, where every access from the kernel needs a temporary mapping. A PowerBook with 1.25 GB has 512 MB on the slow side of that line.

We moved the line. The kernel starts at `0x90000000`, maps the first 1.25 GB directly, and leaves each program 2 GB of address space. A computer with more memory still reaches the rest through `HIGHMEM`.

```
CONFIG_LOWMEM_SIZE=0x50000000
CONFIG_PAGE_OFFSET=0x90000000
CONFIG_TASK_SIZE=0x80000000
```

**What it bought:** not measured on its own. Before you copy it: GRUB's 32-bit PowerPC loader can't start such a kernel without a patch (see Starting up).
**Where:** `kernel/config/10-lowmem.config` · Linux 7.3.9 · In Tasman

### No locks for a processor that isn't there

Most G4s have one processor, and a kernel built for two makes them pay for it. We build two: one without `CONFIG_SMP`, and one with it for the Power Mac G4s that have two processors. The installer reads the number from the Open Firmware tree and picks.

**What it bought:** on one processor, the SMP kernel runs 0.6% more instructions for a system call, 7.5% more for a context switch, 10.5% more for a fork and exit, and 3.8% more to start (emulated, instructions counted). A real G4 pays more, because a real `sync` waits. The second kernel adds 11 MB to the disc.
**Where:** `kernel/config/smp/smp.config` · Linux 7.3.9 · In Tasman

### Registers, one of each cache line first

At its first vector instruction after a switch, a program gets its 32 vector registers back from memory: 512 bytes, or 16 cache lines. Loaded in order, each line waited for the one before it. Now one register of each line is loaded first, and up to five lines are on their way together. The floating-point registers are loaded the same way.

**What it bought:** nothing you'd notice. A whole switch between two programs that use vectors takes 9.02 µs, and took 9.01.
**Checked with:** 237,275 rounds of a stress test on the PowerBook, with no register lost.
**Where:** `kernel/patches/linux/0050` · Linux 7.3.9 · In Tasman; `regs_by_line=0` goes back

### Swapping to memory, and saying so

Half of the memory is offered as compressed swap (zram with lz4), worked out at each start rather than fixed: 256 MB on a 512 MB iBook, 1 GB on a 2 GB PowerBook. Under 400 MB, it's three quarters. Swapping there is far quicker than to a laptop's disk and gains nothing from reading ahead, so `vm.swappiness` is 150 and `vm.page-cluster` is 0. `CONFIG_LRU_GEN` chooses what goes.

**What it bought:** not measured.
**Where:** `branding/system/sysctl.conf`, `branding/system/zram-init.conf`, `kernel/config/20-performance.config` · In Tasman

### Changing speed stops the clock

On the 12-inch PowerBook every change of processor speed stops the processor for 30 to 40 ms, so the kernel's driver refuses the `ondemand` governor. A small daemon of ours does the job: down after eight quiet seconds, and up when there is work. At rest it looks once a second. A key or a click makes it look every 40 ms for two seconds, so that work which follows gets the full speed after about 120 ms. It learns only that something was touched, never which key. It sets the GeForce FX's core too, 150 MHz on the power adapter and 100 on the battery.

**What it bought:** from the graphics core alone, glxgears went from 166 to 214 frames a second and a textured fill of the screen from 9.0 to 7.65 ms, for 4 °C more under full load. In a model, a second or more of work after a click ends about 0.2 s sooner than with one look a second; not yet measured on a Mac.
**Where:** `shell/g4-power.c`, `shell/power-speed.h` · In Tasman

### Buffers the hardware can reach

Two drivers assumed memory zones that a 32-bit PowerPC doesn't have.

- `b43`: the BCM4306 and BCM4318 address 30 bits, the first gigabyte. There are no bounce buffers here, so with 1.25 GB mapped directly the driver was handed memory its chip couldn't reach, and each failed mapping left a stack trace. Receive buffers and headers now come from `GFP_DMA`, and an outgoing frame above the line is copied down first (`b43_dma_reachable()`).
- `firewire-ohci`: `alloc_pages_bulk()` with `GFP_DMA32` falls back to one page and says so. The driver took that for no memory at all. Now it asks again until its array is full.

**What it bought:** two faults removed; speed not measured.
**Where:** `kernel/patches/linux/0002` and `0003` · Linux 7.3.9 · In Tasman

### FireWire that's slow to answer

A Mac's FireWire is off until its driver switches it on. At one start of a 12-inch PowerBook, the port's PHY hadn't come up in time and `firewire-ohci` gave up for good: "failed to read phy reg 4", error -16. Now, on a Power Mac, the driver switches the port off, waits 100 ms, switches it on and sets the controller up again, three times in all.

**What it bought:** FireWire at the second or third try, and not only after a restart. On that PowerBook we kept the PHY's first answer from the driver, then the first two, and it came up each time.
**Where:** `kernel/patches/linux/0024-firewire-ohci-a-silent-phy-off-and-on.patch` · Linux 7.3.9 · In Tasman

### Sleep, written and switched off

The Radeon laptops could sleep under the old frame buffer driver, `radeonfb`, and never under today's `radeon`. The GeForce ones never could. Seven patches are there to change that.

- The kernel decides early whether the computer can sleep. Now it's asked again when a graphics driver loads late (0030).
- `nouveau` brings the NV11, NV17, NV18 and NV34 back with the init scripts in the firmware's own table (0031). It sets the chip's byte order first, because a GeForce that has lost its power comes back little-endian (0033, register `0x000004`).
- `radeon` gets `radeon_pmac.c`, 2,260 lines carried over from `radeonfb`: the work of Ben Herrenschmidt and Paul Mackerras (0032).
- The fan controller gets its settings back (0035), and the 15-inch iMac G4 offers sleep only when its display can wake (0012).
- For testing, the computer can wake after a set time, and the clock chip keeps the last stage it reached (0034).

**What it bought:** nothing yet. It's off unless the command line asks for it (`nouveau.pmac_sleep=1`, `radeon.pmac_sleep=1`, `therm_adt746x.pmac_sleep=1`), and no G4 has slept with it. An emulated one passed every `pm_test` step, with an earlier kernel that had these patches.
**Where:** `kernel/patches/linux/0012` and `0030` to `0035` · Linux 7.3.9 · In Tasman, off

### Waiting for somebody with that computer

Written, compiled, and checked as far as we could without the hardware. They're in `kernel/patches/to-test`, with a README that says how to try each. None is in the system.

| Patch | What it's for |
|---|---|
| 0010 | GeForce laptops: the refresh interrupt, switched on again after the panel's power scripts. Without it a game's change of screen size left no refresh interrupts, and each frame waited two seconds. Tasman's compositor keeps going by the clock instead |
| 0011 | Mac mini G4: the DVI output keeps the clock settings the firmware left (`TMDS_PLL_CNTL`) instead of staying dark |
| 0012 | The trackpads of 2005 PowerBooks and iBooks: sensors that only report noise no longer pull the pointer about |
| 0014 | A Radeon 9600 card in any Power Mac G4: the right table of connectors |
| 0016 | iMac G4: brightness of the built-in screen |
| 0017 | Power Mac G4 (Mirrored Drive Doors): a fan controller that can't believe its thermometer goes to full speed. Run against a pretend chip |

**Where:** `kernel/patches/to-test` · Linux 7.3.9 · On trial

## Memory and AltiVec

### `memcpy`, `memmove` and `memset` with vectors

glibc's versions of these for 32-bit PowerPC don't use a G4's vector unit. We wrote some that do, and `mempcpy`, in assembly for the 745x. They're chosen when a program starts (IFUNC), and only when the kernel reports AltiVec, so the same library still runs on a G3.

**Vectors start at 2,048 bytes.** Our first version used them for short copies too, and in a bare loop that was up to four times as fast. In whole programs that take turns it could lose. A program that touches a vector register makes the kernel save and load all 32 at each switch, and with cold caches, starting at 64 bytes cost up to 8%. A copy of 2,048 bytes is long enough to pay for it. Shorter ones use ordinary registers, in fewer steps than before.

| One call | Before | After |
|---|---|---|
| 4 KB copied, in the cache | 3.14 µs | 0.80 µs |
| 4 KB filled with a byte that isn't zero | 1.49 µs | 0.41 µs |
| 4 MB copied, in memory | 20.95 ms | 12.83 ms |

What we learnt on the way:

- **In the cache it's the vectors; in memory it's the prefetch.** In a bare test loop, vectors without a prefetch copied 3 MB at 205 MB/s, exactly as the old code did. One `dcbt` 128 bytes ahead took it to 371. On memory that isn't cached or isn't there, `dcbt` does nothing, so it needs no care at the end of the source.
- **No `dcbz` in a copy.** It traps on memory that isn't cached, such as a mapped frame buffer. Neither it nor `dcba` was worth more than a few per cent here anyway: the 7447 merges two 16-byte stores to one 32-byte cache line, and then doesn't read the line first.
- **Clearing is the exception.** From 192 bytes up, glibc's existing `dcbz` loop clears 16 KB at 25 GB/s where vectors reach 10. So `memset` to zero still goes there, and only other values use vectors, from 4,096 bytes up.
- **`lvx` ignores the low four bits of its address**, so an unaligned source is read in whole quadwords that each hold at least one byte the caller named, and no other page is touched.
- **Only v0, v1 and v14 to v18 are used.** None of them carries arguments, so a copy made while the dynamic linker resolves a function with vector arguments can't lose them. `VRSAVE` is left alone: Linux saves every vector register whatever it says.

**What it bought in programs:** scrolling and copying a window in memory takes 23% less time (19 to 26). sqlite3, Python, grep and a program's start show no difference that can be told. That's 27 rounds in turns, each library in the system's own place.
**Checked with:** on the PowerBook, 413,428 comparisons with plain C and 392,712 of registers and signals, none wrong; 2,291,707 more with vectors and as many without (emulated). `GLIBC_TUNABLES=glibc.cpu.hwcaps=-altivec` switches them off for one program. Not tried on a G5.
**Where:** `forge/portage/patches/sys-libs/glibc` · glibc 2.43 · LGPL-2.1-or-later · In Tasman

### The kernel's own copies, with borrowed registers

The kernel copies all day: a page after a fork, a file it already has in memory, what goes through a pipe or to the X server's socket. It did that 4 bytes at a time. The usual way to use vectors in the kernel (`enable_kernel_altivec()`) costs more than one page gains, because a program's 32 registers are saved and loaded again. These loops borrow four, keep them on the stack for the length of a page, and put them back.

| Microseconds, the median | Before | After |
|---|---|---|
| A page copied after a fork, in the cache | 17.07 | 9.98 |
| 4 KB through a pipe | 9.22 | 4.09 |
| 4 KB through a pipe, unaligned | 13.80 | 4.53 |
| 64 KB through a pipe | 155.5 | 77.1 |
| 64 KB through a local socket | 143.5 | 73.4 |
| 4 KB read from a file already in memory | 5.42 | 3.01 |
| 64 KB read from a file already in memory | 74.2 | 35.5 |

In the lines for pipes and sockets one program writes and reads back; with a second one at the other end, switching between the two takes its share: 64 KB through a pipe are then 1.7 times as fast, and through a local socket 1.5 times. Copies from and to programs change from 1,024 bytes up. Checksums of 256 bytes and more are added up 16 bytes at a time: Wi-Fi and USB Ethernet need one for every packet, where the built-in Ethernet has the chip do it.

**What it didn't buy:** a file read from main memory and not from the cache gains 3%, and a page copied from there gains nothing, because the bus is the limit. A ping to itself of 256 or 512 bytes takes up to 2% longer (8 KB takes 14% less), and writing a 16 KB file up to 1.6% longer.
**Checked with:** 20,820 copies on the PowerBook, each compared, none wrong.
**Where:** `kernel/patches/linux/0041` to `0043` · Linux 7.3.9 · In Tasman; `altivec_copy=off` goes back

### More of pixman with vectors

pixman is what X, cairo and GTK draw through. Its AltiVec code knew a handful of operations, 4 pixels at a time, with single pixels at both ends of every row. Everything else took the general way, where each row is fetched, masked and combined in passes of its own.

- Pictures drawn see-through or through a mask, a colour into or added through a mask, and masks on masks now have vectors too (`pixman/0001`). They and the ones pixman had take 16 pixels at a time, and what will be read is asked for 128 bytes ahead wherever that won.
- Pictures scaled with smoothing go 4 pixels at a time, and come out the same to the bit (`pixman/0002`).
- A gradient turned a double into 64 bits and 64 bits into a float for every pixel. A 32-bit PowerPC has no instruction for either. All but the farthest positions fit in 32 bits, and the processor converts those itself (`pixman/0003`).

| Millions of pixels a second, from memory | Before | After |
|---|---|---|
| `add_n_8_8` | 61.0 | 210.6 |
| `in_8_8` | 64.6 | 208.5 |
| `over_x888_8_8888` | 17.0 | 47.8 |
| A picture, scaled | 12.3 | 34.4 |
| A picture, scaled, over another | 11.2 | 23.9 |
| `over_n_8_8888` (text) | 38.7 | 62.3 |
| `src_n_8_8888` (text in one colour) | 49.1 | 78.8 |
| `over_8888_8888` | 35.9 | 55.2 |
| A gradient, across | 22.2 | 34 |

These are pixman's own loops. What a window gains depends on how much of it the processor draws, and we haven't measured that. Shapes of 8 by 8 pixels gain little, 1.0 to 1.3 times. `over_8888_8888` loses 5% in shapes of 32 by 32 drawn one below another, and a scaled picture without alpha, copied from memory, is no faster.

**Checked with:** all 34 programs of pixman's own tests: 33 emulated, and the last on the PowerBook. Random rows give the same pixels with vectors and without (emulated). `PIXMAN_DISABLE=vmx` switches off all of pixman's vectors.
**Where:** `forge/portage/patches/x11-libs/pixman` · pixman 0.46.4 · In Tasman

### AltiVec you already have, if you build it

None of this is our work, but it's worth knowing that it's there.

**libjpeg-turbo** decodes a photo of 1680x1260 in 52 ms with its AltiVec code and 144 without (`JSIMD_FORCENONE=1` turns it off, so you can check). **libpng** has none for a G4: its PowerPC filters need the VSX of a POWER7. **zlib-ng** isn't worth changing to: it inflates 4 MB in the same 84 ms as zlib, with `adler32` 26% quicker and `crc32` 19% slower.

**pixman** has AltiVec paths of its own (`pixman-vmx.c`), without our patches. Against its C code, in millions of pixels a second:

| Operation | C, in the cache | AltiVec, in the cache | C, in memory | AltiVec, in memory |
|---|---|---|---|---|
| `over_8888_8888` | 35.5 | 206.3 | 18.1 | 32.3 |
| `over_n_8888` | 32.7 | 277.6 | 24.9 | 61.6 |
| `over_n_8_8888` (text) | 28.1 | 83.6 | 19.8 | 39.3 |
| `add_8_8` | 122.7 | 1680.6 | 66.4 | 155.4 |

**Where:** libjpeg-turbo 3.1.4.1 and pixman 0.46.4, upstream's own code · In Tasman

### The instruction cache, flushed only for code

A G4 doesn't keep its instruction cache in step with memory, and its MMU can't mark one page as not executable. So Linux flushed the instruction cache for every page a program touched for the first time, though nearly all of them hold data. Now it does that only for pages mapped with `PROT_EXEC`. The others are flushed if they're made executable later.

A mistake here would show as a program running old code, now and then. So a test puts code into pages in 27 ways and runs it: mapped from a file, copied, forked, moved, paged out and back, written by a debugger. With no flush at all the PowerBook ran old code in 154 of 512 lines, so the test does see the fault on a real chip.

**What it bought:** a program's fresh page of data costs 8.4 µs and not 15.1, and a page of code 11.0 and not 15.1. With all of this kernel's patches, a program of 8 MB forks, exits and is waited for in about 1.4 ms and not 1.6 (one run each).
**Checked with:** the 27 cases twice on the PowerBook with this kernel, and not one old line.
**Where:** `kernel/patches/linux/0040` · Linux 7.3.9 · In Tasman; `icache_flush=all` goes back

## Graphics

The chips are GeForce2 to GeForce FX, Radeon 7000 to 9800, and Rage 128. The drivers for all of them still exist. Most hadn't met a big-endian processor, or 32 MB of video memory, for a long time.

### 3D from the chip at all

Today's Mesa reaches a chip only through DRI3. The X drivers here still offered DRI2, so every OpenGL program was drawn by the processor, and nothing said so. The fix is one line of X's configuration: `Option "DRI" "3"`.

Today's Mesa has also dropped the chips before the Radeon 9500 and the GeForce FX. For those, Mesa Amber 21.3.9 sits beside it through libglvnd, and a script reads the chip's family from the kernel at each start and picks.

**What it bought:** 21 frames a second on the GeForce FX, where the processor managed 0.2.
**Where:** `branding/system/g4-graphics` · In Tasman

### The GeForce FX fetches its own vertices

Since 2009, Mesa's `nv30` driver has pushed every vertex through the processor on big-endian machines: an `if (1)` with the comment "Figure out where the buffers are getting messed up".

Here's where. The chip's 3D object is bound big-endian, so it fetches 32-bit components the right way round by itself. Only bytes and shorts packed into a word come out reversed. So now only those layouts go through the processor, as floats, and the chip fetches everything else. The same patch corrects an index that was wrong on any computer (`strides[i]` for `strides[b]` in `nv30_update_user_vbufs()`).

**What it bought:** 105 frames a second at 72% of the processor became 119 at 8%, and every test picture is the same, pixel for pixel.
**Where:** `forge/portage/patches/media-libs/mesa/0001-nv30-big-endian-vertices.patch` · Mesa 26.2.7 · In Tasman

### Two channels waiting for each other, for ever

When two programs share a buffer, `nouveau` has one channel wait for the other on the chip itself, with a semaphore. On a big-endian G4 that wait never ends. The first program to share a buffer with X, such as a compositor, stopped both, and nothing was logged.

There the processor now does the waiting (`nouveau.nv17_gpu_sync`, off on big-endian machines). The same patch reserves room in both rings before it takes a semaphore's number, because one that's taken and never released blocks every wait after it. And a fence wait that spun without pause, which on one processor starves the very program the chip is working for, now sleeps 10 to 50 microseconds at a time.

**What it bought:** a compositor and direct rendering that work.
**Where:** `kernel/patches/linux/0005-nouveau-nv3x-sync-and-waits.patch` · Linux 7.3.9 · In Tasman

### Sharing 32 MB

One screen of 1024x768 is 3 MB. A compositor wants several, plus one for every window, so buffers move in and out of video memory all day. That's when the paths nobody tests get used. We fixed these:

- Mesa forced every texture into video memory. One that's only read may now live in system memory, where the chip reads it over the bus (Mesa 0004).
- Copies between the two memories guessed which one a buffer was in. They now take it from the kernel's relocations (Mesa 0004).
- On a 32 MB card the X driver gave pixmaps no buffer on the chip, so handing a window to a compositor over DRI3 failed, and it drew black. Windows now get one (`xf86-video-nouveau` 0001).
- When a submission was interrupted, the kernel told the program its buffers' new addresses while the commands still held the old ones. The second try saw nothing to correct, and the chip stopped with a fault (kernel 0006).
- A buffer move that ran late fell back to a copy by the processor while the chip's own was still queued, and a copy could be dropped while its fence said it was done (kernel 0007).
- A program that uploaded a texture before it had drawn anything crashed. Until its first request for room, a new context's command buffer had no memory. `nv50` and `nvc0` ask at once, and now `nv30` does too (Mesa 0005).

**What it bought:** a compositor that copies nothing. Dragging a window went from 20 frames a second to 52.
**Where:** `kernel/patches/linux/0006` and `0007` (Linux 7.3.9), `forge/portage/patches/media-libs/mesa/0004` and `0005` (Mesa 26.2.7), `forge/portage/patches/x11-drivers/xf86-video-nouveau/0001` · In Tasman

### Nothing to write back, so nothing to walk

Each time a program sent drawing to the chip, `nouveau` went through every page of its buffers in system memory, to have the caches written back for the chip. On a 32-bit PowerPC that write does nothing, since the bus keeps the caches in step. But the walk stayed: every page, for nothing. Now the driver asks first whether there's anything to do.

**What it bought:** not measured.
**Where:** `kernel/patches/linux/0061` · Linux 7.3.9 · In Tasman

### A fence that outlived its channel

On GeForces before the G84, a program that drew with OpenGL and then quit could leave a finished fence pointing at a channel that was gone, and the next look at it stopped X. We clear the pointer in `nouveau_fence_no_signaling()`.

Upstream found the same fault independently: `91b0c2dc7d3b`, by Beomseok Kim, in mainline since 5 December 2026. It isn't in 7.3.9, so we carry our patch until a stable release has theirs.

**Where:** `kernel/patches/linux/0008` and `0009` · Linux 7.3.9 · In Tasman

### Two-byte textures with their bytes swapped

On a big-endian computer the GeForce FX reads `L8A8` and `R8G8` texels the wrong way round. Luminance and alpha trade places, and a see-through glow becomes a solid black square. We no longer offer the two formats for sampling, so Mesa stores such textures as RGBA: twice the memory, and right.

**Where:** `forge/portage/patches/media-libs/mesa/0006-nv30-big-endian-l8a8.patch` · Mesa 26.2.7 · In Tasman

### What drawing costs on an NV34

For anybody writing for this chip: milliseconds for one pass over a 1024x768 screen, three runs. At 30 frames a second there are 33 to spend.

| What | ms |
|---|---|
| An opaque rectangle, plain colour | 4.2 |
| One texture | 5.8 |
| `glClear` | 8.1 |
| A blended layer | 8.4 to 8.7 |
| A rectangle texture, one to one | 8.7 |
| Two textures at once | 12.2 |
| Fog, on top of the rest | about 11 |
| 1,000 blended sprites of 24 pixels, all of them | 2.5 |
| 256 KB of vertices sent to the chip | 0.7 |

So an opaque background is cheaper than clearing first, and a second texture unit saves nothing over a second pass. `glCopyTexSubImage2D` gives black on this chip; a framebuffer object works.

**Where:** `scripts/tests/saverbench.c`

### Radeon 9000 and 9200: the missing triangles

In Mesa Amber's `r200` driver, quads from a display list read their indices from the start of the buffer, and ignored where their own began. Gears lost most of their faces. It isn't a matter of byte order, so it should be the same on any computer. The `r100` driver shares the code.

**What it bought:** 23 known pictures, drawn on a real Radeon 9200: 6 were wrong before, none is now.
**Where:** `forge/portage/patches/media-libs/mesa-amber/0001-quads-from-lists-start-at-their-indices.patch` · Mesa Amber 21.3.9 · In Tasman

### Radeon 9200: a big screen on a small card

A Mac mini G4 driving a 1920x1080 screen took 150 to 1600 ms a frame, though nothing fell back to software. A full-screen buffer there is 7.9 MiB, and our compositor wanted five of them, 39.5 MiB on a 32 MB card. The rest is fetched on every redraw across the bus, at best about 100 MB a second.

So the compositor now asks the card how much memory it has (`GLX_MESA_query_renderer`) and fits its effects to that: all of them, a lighter set, or none. It also asks for a drawing surface with no depth or stencil buffer, because the first configuration GL offered had one. That gives back 3 MB of 32 at 1024x768.

**What it bought:** frame times since then are not measured.
**Where:** `shell/g4-compositor.c` · In Tasman

### Brightness on GeForce laptops

`nouveau` only knew the backlight of the GeForce 6 and later. The GeForce4 Go and GeForce FX Go dim through one register, PMC `0x10f0`: bits 16 to 30, from `0x158` to `0x534`, as the old `nvidiafb` driver had it.

**Where:** `kernel/patches/linux/0001-nouveau-powerbook-backlight.patch` · Linux 7.3.9 · In Tasman

### A black screen as X comes and goes

`xf86-video-nouveau` gave its picture back with `drmModeRmFB()` while it was still on the screen. The kernel then turns the screen off, and a laptop's panel takes half a second to come back: black at every log-in and every log-out. With `drmModeCloseFB()`, in the kernel since 6.8, the picture stays until the next one takes its place. And when X starts with `-background none`, the driver now copies the console's picture to its own screen, which it used to clear.

**What it bought:** an X server reset and ended on a 12-inch PowerBook left the panel dark for 0.76 and 0.54 seconds. Now it stays lit.
**Where:** `forge/portage/patches/x11-drivers/xf86-video-nouveau/0002` and `0003` · version 1.0.18 · In Tasman

### Fixed, and not yet seen on a real chip

These are in Tasman. They were read from the source, compiled, and tested as the table says. If you have one of these computers, [we'd like to hear]({project}/discussions).

| For | What was wrong | Tested | Where |
|---|---|---|---|
| Radeon 9500 to X1950 | With EXA, the X driver described imported buffers through a surface manager that exists only from the R600 on. Every DRI3 import failed, and the screen went black when a compositor started | The driver's own functions on a pretend R300 | `x11-drivers/xf86-video-ati/0001`, version 22.0.0 |
| Rage 128 | `pcim_request_region()` returns 0 when it works, and `aty128fb` took 0 for a failure, so it gave up on every one. It also keeps the firmware's screen mode now, if that makes sense | The whole desktop, on an emulated Rage 128 Pro | `kernel/patches/linux/0014` |
| Any chip without a driver | A G4 starts Linux at 8 bits a pixel, and X stopped before it drew. The kernel now loads a 6 x 6 x 6 cube of colours through Open Firmware, and X draws at 32 bits and dithers to it | The whole desktop, on an emulated G4's 8-bit screen | `kernel/patches/linux/0013` with `x11-drivers/xf86-video-fbdev/0001`, version 0.5.1 |
| eMac with a Radeon | The tube shows only a few scan rates. If it doesn't answer over DDC, `radeon` now takes its description from the Open Firmware tree | Compiled | `kernel/patches/linux/0023` |

The X drivers' patches are in `forge/portage/patches`.

### GTK 3 scrolls by copying again

Since 3.16, GTK repaints the whole view for every step of a scroll. On a G4, where X draws much of that with the processor, the repaint is most of what a scroll costs.

Our first patch brings the copy back: one `XCopyArea` of the pixels that stay, clipped to exactly where they may land, and a repaint of only the new strip. It copies nothing from under another window, turns X's `GraphicsExpose` events into repaints, and paints pieces that are far apart in separate passes instead of one big box. The second does the same inside GTK's own pixel cache, which moved its content through a temporary surface.

| Milliseconds a step | GTK's own | First patch | Both |
|---|---|---|---|
| Plain scrolled view | 84 | 69 | 51 |
| List or tree | 130 | 114 | 105 |
| Text | 66 | 54 | 51 |

Those are steps of 70 pixels. In an earlier run a view of icons went from 102 to 41 ms with the first patch, which also took 60 to 85% off X's share of the processor.

**Checked with:** a comparison with a full repaint, pixel by pixel, at 16 and 24 bits. `G4_GDK_BLIT=0` turns it off.
**Where:** `forge/portage/patches/x11-libs/gtk+:3/0001` and `0002` · GTK 3.24.52 · In Tasman

## The compositor

`shell/g4-compositor.c` is our own, written for chips of this age: OpenGL 1.x, fixed functions, no shaders. It binds each window's pixmap as a texture and copies nothing. The rest of its speed comes from drawing less. All of it is in Tasman.

### Draw only what changed

A whole screen of 1024x768 takes a GeForce FX 30 to 40 ms, which is all the time there is at 30 frames a second. So the back buffer is kept as a picture of the screen. Only what changed is drawn to it, and only that goes to the front, with `glXCopySubBufferMESA` at the refresh (`GLX_OML_sync_control`).

- X tells us the bounding box of what was drawn, which is often far less than the window. If the box lies inside an opaque window at the top, only that window is drawn there, and none of the layers under it: 22 ms of drawing a frame became 7 to 10.
- An opaque window that fills the screen draws straight to it: Chromium B.S.U. went from 13 to 16.5 frames a second.
- What a window hides isn't drawn beneath it, the wallpaper included (update 1). On the 12-inch PowerBook the whole screen went from 37.3 to 30.1 ms with one window open and from 41.5 to 34.2 with four, and a changed part of 621x484 from 20.1 to 15.4.
- Frames are timed only while something moves. At rest, only another program's drawing wakes the compositor.

**What it bought:** the drawing in each frame of a dragged window went from 18 to 8 ms. Left to run as fast as it could, that was 53 to 59.5 frames a second.

### A steady 30 beats an uneven 50

Effects used to run as fast as they could, and looked it. Now a frame comes every second refresh, a pace the chip can hold. A window shrinking into the Dock ran at 51 frames a second and came back at 42, unevenly. Now it's 30 both ways. Dragging a window keeps the same pace.

### Draw while it waits

Most pictures of a window being dragged were cut in two: the top in its new place, the rest still in the old one. The compositor did wait for the refresh, with `glXWaitForMscOML()`, and only then copied the changed part to the front. But the drawing it had asked for was still in Mesa's buffer. The chip began on it when the wait was over, so the picture reached the screen 5 ms into the refresh, with the panel already reading the window's lines. One `glFlush()` before the wait has the chip draw while the processor waits, and the picture is there 1.3 ms after the refresh.

A screenshot can't show a torn picture, so we counted them another way. The compositor noted when each copy began and ended, against the refresh's own time stamp, and a small program read from the chip which line the panel was at. On this panel the first line comes 0.79 ms after the time stamp, and each line takes 20.7 µs. A picture is torn if the panel was reading the window's lines while the copy ran. Holding the copy back until the panel had passed the window was no better, so that's left out.

**What it bought:** 215 of 310 pictures of a dragged window were torn. Now it's 8 of 321, at the same pace.
**Where:** `shell/g4-compositor.c` · In Tasman

### Let the chip do the fading

Launchpad drew the whole screen again for every frame of its fade, and the curves in its search field sent X into software drawing each time. Now the shell draws it once and sets two properties on the window, `_NET_WM_WINDOW_OPACITY` and our own `_G4_WINDOW_ZOOM`, and the compositor blends one texture: 3.8 frames a second to about 30. The All Windows overview keeps its still background as two textures: 53 to 20 ms of drawing a frame.

### Turning the cube to a busy desktop

The windows of other desktops used to be unmapped, so every program drew its windows afresh while the cube was still turning. The window manager now leaves them mapped, below everything else, where they take no clicks and no keys (19.8 to 22.6 frames a second). It also stopped rewriting a work area that hadn't changed, which had made the file manager draw its desktop again (22.6 to 29).

**Where:** `apps/wm`

### Another console isn't a chip that hangs

A watchdog ends the compositor when a frame takes five seconds, and X draws the desktop itself. But while another console is in front, X answers no OpenGL at all, and the watchdog took that for a dead chip. Now it reads `/sys/class/tty/tty0/active` and counts only the time with the session's own console in front.

**Where:** `shell/g4-compositor.c`

## The browser engine

The Browser is built on WebKitGTK 2.52.6, with Cairo doing the drawing. In August 2026 upstream removed JavaScript values for 32-bit processors (`29ceb3c03d`), so the 2.52 branch is the last that runs on a G4. We carry 116 patches on it: one with the branch's own 109 later commits, 74 security backports, and 41 of ours. They're numbered, with a README, in `forge/portage/patches/net-libs/webkit-gtk`, and all are in Tasman.

### Right answers first

The engine's vector helpers, its pixels and one of its newest data structures all took a little-endian processor for granted.

| What you saw | Why | Patch |
|---|---|---|
| Any page with a rounded corner ended its process | `CompactVariant` writes its value to the first bytes of a `uint64_t`. Here those are the top bytes, where it keeps its tag | 0002 |
| `innerHTML` showed its tags as text, if there was a curly apostrophe or an emoji among them | After `vld2q_u8` the high and low bytes of each character have changed places, so `findInterleaved` never found the `<` | 0001 |
| An orange of 200, 60, 20 was read back from a canvas as 253, 246, 179 | Cairo's pixels are 32-bit words, and the code read bytes | 0003, and 0004 for AVIF |
| A photo's orange turned red | Its colour profile was applied to the bytes in the wrong order | 0021 |
| A script that reads one buffer both as bytes and as numbers got nonsense | The web is little-endian. Typed arrays are now stored that way, and read with `lhbrx` and `lwbrx` | 0027, 0028 |

**Checked with:** 48 checks of typed arrays on the PowerBook, of which 34 passed before and all do now, and 3,313 of test262's with none worse (emulated).

### An interpreter in PowerPC assembly

JavaScriptCore's interpreter is written in an assembly language of its own, `offlineasm`. A processor without a backend for it gets the interpreter translated to C++, the `C_LOOP`. We wrote the backend for 32-bit PowerPC (`offlineasm/ppc.rb`). What a G4 asks of it:

- **There's no `fcfid`.** An integer becomes a double by way of memory and two constants, 2^52 and 2^52 + 2^31, that stay in f30 and f31.
- **Overflow is worked out from the signs.** `XER[SO]` stays set until it's cleared, and clearing it (`mtxer`) makes the processor finish everything it has started.
- **A conditional branch reaches 32 KB.** One that needs more becomes a short one, inverted, over a plain `b`.
- **Nothing is stored below r1.** 32-bit PowerPC Linux has no red zone, and a signal's frame goes there.
- **C code gets a stack aligned to 16 bytes.** GCC spills vectors with `stvx`, which drops the low four bits of the address without a word.
- **`CPU(PPC)` was never true.** `PlatformCPU.h` tested the byte order before defining it, so a 32-bit PowerPC counted as an unknown processor.

Several ideas come from TenFourFox, by Cameron Kaiser. No code does.

**What it bought:** against a plain `C_LOOP`, SunSpider went from 6931 to 6655 ms (4%) and Octane from 162.6 to 173.4 (6.6%). Code full of calls gained most: DeltaBlue 21%, Richards 15%.
**Checked with:** 4,626 of JavaScriptCore's stress tests, with no wrong answer (emulated).
**Where:** 0030 to 0034a

### Four more steps for the interpreter

Each bytecode instruction ended by looking up the code of the next one, in steps that each waited for the one before, and then jumped there. A G4 can't predict that jump, so it stood still meanwhile. Now the lookup runs at the start, beside the instruction's own first loads (0167). Numbers with a fraction are loaded from where they are, and not by way of two stores (0168). Storing into an array skips an address it doesn't need (0169), and a register's index stays in a register for longer (0170).

| Milliseconds | Before | After |
|---|---|---|
| navier-stokes | 1,232 | 730 |
| access-nbody | 237 | 149 |
| crypto | 1,070 | 774 |
| regexp-dna | 111 | 110 |

**What it bought:** 33 tests, SunSpider's 26 and seven of V8's, take 0.832 of the time (95%: 0.825 to 0.839; ten rounds in turns), so JavaScript runs 1.2 times as fast. 29 of them gain, four don't change, none is slower. That's the engine by itself. How much of it a web page shows, we haven't measured.
**Checked with:** 4,701 of WebKit's stress tests, and 4,210 again with the bytecode cache (emulated). All but one of those that fail do so without the four patches too, and that one aborts by chance with and without them.
**Where:** 0167, 0168, 0169 and 0170

### A JIT, for regular expressions only

A whole JavaScript JIT is a lot of code to trust. YARR, the part of WebKit that runs regular expressions, has a small one, which upstream leaves off on 32-bit processors. We wrote the `MacroAssembler` it needs for PowerPC, and turned it on. The JavaScript JITs stay off.

| Best of three | `C_LOOP`, profile-guided | Assembly and RegExp JIT |
|---|---|---|
| regexp-dna | 1158 ms | 88 ms |
| string-tagcloud | 270 ms | 159 ms |
| SunSpider, all of it | 6523 ms | 5320 ms |
| Octane, geometric mean | 176.4 | 215.1 |

Read that with care. Of the 1,203 ms SunSpider gained, 1,182 are in the first two rows. Everything else is about level with a `C_LOOP` that GCC has tuned with profiles. With one more fix, and still without the four steps above, it measured 5359 ms and 209.5 (best of two).

**Checked with:** 2,382 regular-expression tests from test262 and WebKit, none worse than with YARR's interpreter (emulated).
**Where:** 0036 to 0040. `JSC_useRegExpJIT=false` turns it off, and `JSC_useJIT=false` leaves no executable memory at all.

### For any 32-bit build without a JIT

The first four help a `C_LOOP` on any 32-bit processor. The counts are of instructions, emulated.

| What | What it bought | Patch |
|---|---|---|
| `store2ia` and `load2ia` for the `C_LOOP` | The 2.52 branch builds again on 32 bits without a JIT | 0017 |
| No profiles kept for a JIT that isn't there | 5 to 13% fewer in the seven tests we counted | 0018 |
| `-Bsymbolic-functions`: the library calls itself directly | 2,744 PLT slots became 637, and starting takes 13.6 million, not 16.7 | 0019 |
| Entering a function without the full slow path | 18.6% fewer in controlflow-recursive, 12.7% in DeltaBlue | 0020 |
| A stack trace stops after 128 hidden frames in a row | With the assembly interpreter, one stress test took 107 s and now takes 1.7 | 0035 |

Building the `C_LOOP` with GCC's profiles was worth 4% in SunSpider and 7% in Octane on the PowerBook. `-O3` and `bmalloc` gave nothing.

### Scrolling and pictures

- **Scrolling copies (0024).** GDK 3 no longer moves pixels when a view scrolls, so each step drew and uploaded the whole page. Now X moves them with `XCopyArea`, and only the new strip is drawn, with any header that stays put. `WEBKIT_DISABLE_SCROLL_BLIT=1` turns it off.
- **Less moved and less drawn at each step.** The window's own copy of the page keeps its rows in a ring, so a scroll changes which row is the first and moves none of them (0047). The scroll bar is drawn again only where its thumb was and is (0041).
- **A step paints its strip again, not half the page (0051, update 1).** WebKit paints all of the box round what changed once a quarter of it has changed. With only the scroll bar's thumb drawn again (0041), that box had become smaller, so the rule was met at much smaller steps. Now it's asked twice, as things are and as if all of the scroll bar had changed, and the box is painted only if both agree: 123,000 pixels a step and not 245,000. On the 12-inch PowerBook a step of 128 pixels down a long encyclopedia page, saved without its styles, went from 99 to 63 ms, and one of 102 from 71 to 59. Steps of 32 pixels and the two other pages we tried stayed as they were.
- **Shadows are kept (0048).** A box's shadow was drawn and blurred afresh at every repaint. Now up to eight finished ones are kept, and the blur works on Cairo's own pixels. Not measured on its own.
- **Canvas pixels by the word (0049).** `getImageData()`, `putImageData()`, filters and PNG export took a pixel's bytes one by one. On a big-endian processor the two formats are a rotation apart. Not measured on its own.
- **A picture isn't a film (0072).** Before a page's first SVG picture, the engine asked whether SVG is a kind of video. That question started GStreamer while the page waited. Now the answer is no, without asking.
- **Cheap scaling on the move (0023).** Pictures get the quick filter while the page scrolls and the good one when it stops. Not measured on its own.
- **Big scripts' bytecode is kept on disk (0025).** The 30 biggest scripts of one news site load in 2 s and not 10 (emulated).
- **Photos decoded at the size they're shown (0022, 0043).** libjpeg can decode a photo at close to that size, with less work. At first the engine forgot the small copy after each repaint and decoded it again, so we had it off. It keeps the copy now, and it's on. Its speed isn't measured yet.

### The quickest script is the one that isn't loaded

The Browser blocks advertisements and trackers with WebKit's own content filters, made from EasyList and EasyPrivacy. WebKit compiles such lists to a file in the processor's byte order. We do that when we build, so a G4 never has to.

**What it bought:** 58% less JavaScript time, 46% less processor time, 54% fewer requests and 35% less memory over six pages, recorded and played back. That was an x86-64 build of the engine with its JIT off. Not measured on a G4.
**Where:** `browser/`

## Video and sound

### Switch on the AltiVec that's there

FFmpeg has had AltiVec code for a long time. Gentoo builds it with `--disable-asm` on every PowerPC, because of failures on 64-bit POWER. One line brings it back:

```
EXTRA_ECONF="--enable-asm --enable-altivec --cpu=7450"
```

**What it bought:** a DVD's MPEG-2 decodes 1.74 times as fast and H.264 1.31 times. Every frame is the same as the C code's, bit for bit.
**Where:** `forge/portage/env/ffmpeg-altivec.conf` · FFmpeg 8.1.3 · In Tasman

### The new codecs, by PowerPC Ports

The largest piece of AltiVec work in the system isn't ours. The 55 patches for FFmpeg and 6 for dav1d are by Sergey Fedorov (barracuda156) and the contributors to [PowerPC Ports](https://codeberg.org/macos-powerpc/powerpc-ports). The VP9 code began in Jazzzny's platform-uxp, and patches 0033 to 0038 come from PowerVLC, by Olsro. Our part was to build, test and measure them.

| What the 55 are for | How many |
|---|---|
| VP9: motion, loop filters, inverse transforms | 7 |
| H.264: prediction, loop filters, CABAC, prefetch | 8 |
| HEVC: motion, SAO, deblocking | 5 |
| VP8, half-pixel motion and picture edges | 5 |
| Sound: FFT, Opus, AAC, AC-3, resampling, mixing | 15 |
| Scaling and packed 4:2:2 (`swscale`) | 7 |
| Tests for `checkasm` | 5 |
| Tuning, processor by processor: what loses to C is off | 3 |

| Ten seconds of film, one thread | Before | After |
|---|---|---|
| VP9, 360p | 6.98 s | 4.54 s |
| AV1, 360p (with dav1d's) | 17.19 s | 14.23 s |
| H.264, 360p | 4.44 s | 3.69 s |
| H.264, 720p | 12.65 s | 11.49 s |

FFmpeg already had AltiVec code for H.264 and none for VP9, so H.264 gains less. Three things in these patches are worth knowing before you write your own:

- A block's rows needn't share an alignment, so `vec_lvsl` belongs inside the loop when the stride isn't a multiple of 16.
- `vec_st` drops the low four bits of its address, so a narrow store has to look after what lies beside it.
- On a big-endian processor bytes widen with `vec_mergeh(zero, v)`, the zero first.

**Checked with:** every frame identical to the unpatched decoders', on the PowerBook. FFmpeg's `checkasm` passes 1,251 of 1,251 and dav1d's 658 of 658 (emulated).
**Where:** `forge/portage/patches/media-video/ffmpeg` (FFmpeg 8.1.3), `forge/portage/patches/media-libs/dav1d` · In Tasman

### Let the chip convert and scale

The Videos program hands each picture to XVideo as it was decoded, planar 4:2:0, and the graphics chip turns it to RGB and scales it. H.264's deblocking is skipped on frames that no other frame refers to. While a video plays, the compositor stands aside.

**What it bought:** the last of those took a DVD in a window from 64 to 69% of the processor, with up to 249 late frames in half a minute, to 55% with about 1% late.
**Where:** `apps/videos/engine.c` · In Tasman

### Sound chips that start in odd places

The TAS3001 and TAS3004 in many G4s have tone controls, a compressor and a digital gain, and the drivers don't start them where you'd expect.

- Bass and treble start at 0, which is 18 dB down. Flat is 36.
- PCM and Master go up to +18 dB. 0 dB is 36 steps below the top, and with both at the top every sound clipped.
- The TAS3004's compressor starts at about -36 dB under `snd-powermac` and holds everything to one quiet level. We set it to 175, about -24 dB, by ear.
- The TAS3004's input starts on Line, so a laptop's own microphone gives silence.

**Where:** `branding/system/g4-sound.initd` · In Tasman

## Starting up

### GRUB and a kernel that isn't at 0xc0000000

GRUB's loader found a 32-bit kernel's entry point by masking its address with `0xc0000000`. Ours starts at `0x90000000`, to map more memory directly, so GRUB put it at `0x2040000`, jumped to `0x12040000`, and the computer stopped. Now it takes the address from the program header of the segment that holds the entry.

**Where:** `forge/portage/patches/sys-boot/grub/ppc32-kernel-start.patch` · In Tasman

### Firmware that leaves something at one megabyte

On the iBook G4 of 2004, and others with Boot ROM 4.8.7f1, the firmware leaves a stale translation for the page at `0x100000`. GRUB takes its heap from the lowest free memory, so the code of its modules lands there, and running it stops the computer with "Invalid memory access". Void Linux's FAQ describes the same fault. GRUB has a flag that leaves the first 1.5 MiB alone (`GRUB_IEEE1275_FLAG_NO_PRE1_5M_CLAIM`), and we set it. To get round it by hand, type `dev /memory@0 100000 1000 do-unmap` at the firmware's prompt first.

**Checked with:** the emulator, with 256 and 512 MB. Still to be tried on one of those iBooks.
**Where:** `forge/portage/patches/sys-boot/grub/macrisc-no-low-claim.patch` · In Tasman

### A quiet start that still says what broke

With `quiet`, nothing is written between the menu and the splash, and a panic still gives its reason. Upstream's test for whether there are boot arguments to read, `(long)prom.chosen > 0`, fails on a G4: its device-tree handles are high addresses, and so negative numbers. `PHANDLE_VALID()` is the right test.

**Where:** `kernel/patches/linux/0004` and `0010` (Linux 7.3.9), GRUB's `quiet-start.patch` and `quiet-entries.patch` · In Tasman

### Finding the disk without an initramfs

An installed system starts straight from the kernel, which knew its disk as `/dev/sda3`, a name that moves when another disk is plugged in. The kernel's own `root=PARTUUID=` can't help, because the partition map here has no such number. With `g4linux.root=UUID` it reads 120 bytes of each partition and takes the ext2, ext3 or ext4 file system with that number.

**Checked with:** not yet run on a real G4.
**Where:** `kernel/patches/linux/0021` · Linux 7.3.9 · In Tasman

### Less to start, and less to run

- Services with nothing to do on a G4 are left out until they have: 23 at start-up became 17, and 13 in the default level became 12, at about half a second each. The start as a whole: not measured.
- `therm_adt746x` is loaded at the start. Without it a laptop's fan waits for the firmware's own limits, 80 °C for the processor and 109 for the graphics chip.
- `CONFIG_RFKILL` is off. With it, `b43` reads a Wi-Fi switch that no G4 laptop has, finds it off, and there's no Wi-Fi. `iwd` insists on `/dev/rfkill`, so it gets a stand-in.
- The daily rebuild of the manual pages' index is off. It kept a G4 busy for a quarter of an hour.

**Where:** `branding/system/g4-setup`, `kernel/config` · In Tasman

## The desktop's own programs

### Where a program's start goes

For a GTK 3 program on the PowerBook, before the changes in the next item: about 90 ms of linking, 105 for `gtk_init`, 320 to 850 for the first text (the first Pango context and style), and 145 for the first icon.

- The small one-colour icons are drawn to pictures when we build, about 4,200 of them in 1 MB, so GTK needn't start `librsvg`: 8 to 14 ms an icon became 0.8.
- The theme is one trimmed stylesheet that no longer imports GTK's own: 192 to 126 ms to read, for each program (emulated).
- Changing between Light and Dark sends the new colours to the open programs, so none of them reads the theme again: four programs in 0.90 s, from 1.86 (emulated).

On 22 December, before those changes too, twelve of our programs were ready in 1.6 to 3.4 seconds with their files in memory, and in 2.2 to 4.4 the first time.

**Where:** `scripts/perf/gtkstart.c` measures it, `scripts/theme/trim-adwaita.py` trims the theme · In Tasman

### The same work at every start

Every GTK 3 program did the same things each time it started. It read the whole theme, about 1,000 rules with 2,000 selectors. It looked for icons in folders that don't exist. And fontconfig read about 45 files of font rules that aren't in use, only to be able to list them. Now:

- The theme is read with much less work: a table says what each character can be, and the tree of selectors is built with shared counts (GTK 0003).
- What a rule sets is worked out when something first matches the rule (GTK 0004).
- Icon folders are looked for only where the theme itself can have them (GTK 0005).
- The unused font rules are read when somebody asks for the list of them (`fontconfig/0001`).

| Until the first window is drawn | Before | After |
|---|---|---|
| Calculator | 1,062 ms | 785 ms |
| Notes | 1,531 ms | 1,246 ms |

Those are windows on the screen, eight starts each in turns, of programs that had run before. The first start after switching on takes longer. In a small window that's never on the screen, 696 ms became 482. There fontconfig's patch alone brought 75, 0003 brought 113, and 0004 brought 55. What 0005 brings can't be told there, but looking up icons by itself takes 47 ms and not 72.

**Checked with:** GTK's 193 tests of its style sheets; 520,000 icon lookups and 11,580 requests for a font, with the same answers; and pictures of six programs in Light and Dark, where no pixel differs (emulated).
**Where:** `forge/portage/patches/x11-libs/gtk+:3/0003` to `0005` · GTK 3.24.52 · `forge/portage/patches/media-libs/fontconfig/0001` · fontconfig 2.18.4 · In Tasman

### The Browser's window first, its page's processes after

At a start the Browser asked for its first page while its window was still being made. That starts three more processes, and on one processor the window had to wait for its share. Now the first page waits until the window has been drawn. And at each key in the address box, the title and address of up to 2,000 pages were turned to small letters again. Now that's done once, when a page comes into the list.

**What it bought:** the window is there after 1.92 seconds and not 2.58, and the page is no later. A key costs 12.8 ms and not 43.5.
**Checked with:** 9,140 suggestions on the PowerBook, all the same as before.
**Where:** `browser/g4-browser.c` · In Tasman

### Lists that the disc can bring along

- GStreamer keeps a list of its plugins in each home folder. Without one it loads all of them, one after another, before the first film or sound. Now the list is made with the disc and put into every new account: 0.23 seconds from a cold disk, and not 3.1.
- Portage keeps what it knows of each package beside its recipes. Ours had nothing there, and some of Gentoo's no longer fitted, so the first install of a big program worked out 173 of them on the G4. Now that's done when we build. For Gnumeric and what it needs, ten packages, the first look takes 45 seconds and not 241. Fetching and installing come after that, and take as long as before.

**Where:** `forge/image.sh` and `forge/lib.sh` · In Tasman

### Keep pictures on the X server, and sit still

- The Dock drew its icons, corners, dots and badges afresh for every frame. Now each is a pixmap on the X server, at the sizes it's shown: 54 to 8.5 ms a frame for the icons, and later 1190 to 580 ms of the shell's time for a sweep along the Dock.
- The lock screen has X say when the idle time reaches a mark (XSync's `IDLETIME` counter), and inotify say when a setting changes. It used to ask every second or so. Now it doesn't wake at all (measured in the virtual machine).
- The password prompt's helper takes 0.8 MB, not 18.6. Its window is a second program, started when it's needed.
- Activity Monitor looks every five seconds and writes only the values that changed: 4.3 to 1.5% of the processor. It also shows how much each program uses AltiVec, from the processor's own performance counters. A video runs about 27 million vector instructions a second.

**Where:** `shell/`, `apps/` · In Tasman

### Other programs, wrong bytes

Fixes that any big-endian computer needs. They're in Tasman, and in `forge/portage/patches` unless it says otherwise.

| Program | What was wrong |
|---|---|
| GStreamer (`gst-plugins-base/0001`) | Built without ORC, its conversion from I420 wrote each pixel's bytes in reverse. Opaque became see-through, and every video in a web page was invisible |
| BlueZ (`0003`) | Two messages between it and the kernel were in the wrong byte order. The kernel read a count of 2 as 512 |
| Remmina (`0001`) | It asked a VNC server for big-endian pixels and read them as little-endian. White came out yellow |
| openMSX 19.1 (in `overlay/games-emulation/openmsx`) | Every pixel had its bytes swapped, so blue was yellow |

## Disks and files

- The disc is squashfs with xz, 1 MiB blocks and the filter for PowerPC code: `mksquashfs -comp xz -Xbcj powerpc -b 1M`. The filter rewrites relative branches as absolute ones, so calls to one function look the same and pack better.
- Unpacking it keeps the processor busy whenever the system runs from the disc. The kernel's loop for xz wrote its state to memory at every bit and read it back, and a G4 waits some 7 cycles for a value it has just stored. Now the state stays in registers (kernel 0060): 40 blocks in 2.03 s and not 3.10, and all of the disc in about 106 s of processor time and not 162. `xz_dec.regs=0` goes back.
- Every one of those blocks has a checksum. The kernel looked it up a byte at a time, and now it takes a word (kernel 0062). Not measured on a G4.
- Encrypted disks open. The kernel had no XTS, the mode that nearly every LUKS disk uses, so it refused the right password. LUKS2, LUKS1 and the older CBC were each made, opened, written, closed and read back (emulated). Not yet tried with a real USB disk.
- `hfsplus` wrote to a volume that was mounted read-only: `hfsplus_file_fsync()` always wrote the volume's header, and a CD answered with an I/O error in the middle of the start (kernel 0011).
- `hfsplus` lost the last letter of every extended attribute's name, so none could be read by the name it was listed under. It now also lists a file's resource fork with its length, so a program can tell that a copy would lose it (kernel 0022; 29 of 29 checks, on a little-endian processor).
- An installed system is ext4 with `noatime,commit=60`, so that a laptop's disk is written less often. Not measured.

**Where:** `forge/image.sh`, `kernel/patches/linux/0011`, `0022`, `0060` and `0062` (Linux 7.3.9), `kernel/config/42-encrypted-disks.config`, `installer/g4-install` · In Tasman

## How we measure and test

### An emulated G4 for right, a real one for quick

QEMU runs every test that asks "is it right": whole systems on its `mac99` machine as a 7447A, a 7400 and a 7410, and single programs under user-mode emulation. It counts instructions exactly, which is how we compare two builds of an interpreter. It says nothing about caches, the bus, or a graphics chip, so a speed only counts when it comes from the PowerBook.

There, what we compare runs in pairs, before and after in turn, usually three times. Each kit checks first that nobody is using the computer and that it's cool enough, notes the temperatures and the load beside the results, and stops by itself if the processor or the graphics chip gets too warm.

### Pictures before speeds

Our first patch for the GeForce FX's vertices was faster than the one we ship: 185 frames a second at 9% of the processor. It drew nothing. Since then a speed doesn't count without a picture.

`g4gltest` draws fixed scenes, and `ppmdiff.py` compares them with the ones the original driver drew. `uploadtest` found that another patch of ours, 11% faster at uploads, let one picture's rows be overwritten before the chip had read them, so we took it out. On the desktop, a gate of tests checks that what's on the screen is each window's own picture before a compositor goes near a real computer.

**Where:** `scripts/tests/gl`, `scripts/tests/compositor-gate.sh`

### A benchmark that says when it can't tell

`g4-bench` times the processor, memory, AltiVec, the C library, the kernel and the disk, in about 190 tests. They run in rounds, each round in new processes with fresh memory and in a new order. Every test's work is checked, and a wrong answer has no speed. `compare` calls a difference real only if chance alone would show one like it, in any of the tests, less than once in 20 comparisons. Benchmark is its window, with our PowerBook's results beside your own.

Since update 9 it asks after each run whether to send the result to us, so that we can see how fast each kind of G4 is and whether updates help. It can show the whole text first, exactly as it goes out, and nothing goes out before Send is clicked. The sender knows by name which fields may go, and each has to look the way `g4-bench` writes it, so a field added later stays behind until we decide about it. There's no name, serial number, address or command line in a result, and no number that says which Mac it came from. The website checks it all again and keeps nothing about the sender with it. To stop floods it counts how many come from one address, only as a keyed hash, for two hours at most.

**Where:** `apps/benchmark`, `site/api/help/benchmarks.js` · In Tasman

### Who is keeping it awake

`perfwin` times a program from its start to the last thing it draws, with X's Damage extension. `xactivity` watches an idle desktop and names the program that keeps X busy, and with what. `effects.sh` gives a line for each effect: frames, late ones, and where each frame's time went. `saverbench`, `fillbench` and `g4bench` say what a chip charges for each kind of drawing.

**Where:** `scripts/perf`, `scripts/tests`

### Hardware that isn't there

An emulator has no Wi-Fi, no Bluetooth, and none of these computers' fans. Wi-Fi is tested with the kernel's simulated radios (`mac80211_hwsim`), and Bluetooth with two pretend controllers (`hci_vhci`) that pair and play sound to each other. A fan driver is compiled against a pretend thermometer that lies, and an X driver's functions against a pretend Radeon.

27 fuzz targets feed our own file, disk and network parsers whatever bytes they like, built with AddressSanitizer and UBSan. They run on a little-endian 64-bit processor, so a sum that only overflows in 32 bits still has to be found by reading.

**Where:** `scripts/tests`, `scripts/tests/fuzz`

### A log that survives a freeze

When a G4 freezes, the kernel's last words go with it. The kernel has `ramoops`, and its settings are ready: a slice at the top of memory, mapped uncached (`mem_type=1`), so that each line reaches the memory at once and isn't still in the cache when the restart comes. For a 1.25 GB computer:

```
mem=1279M ramoops.mem_address=0x4ff00000 ramoops.mem_size=0x100000 ramoops.mem_type=1
ramoops.console_size=0x80000 ramoops.pmsg_size=0x10000 ramoops.record_size=0x10000 ramoops.ecc=16
```

Nobody has yet shown on a real G4 that the firmware leaves that slice alone during a restart.

**Where:** `docs/freeze-log.md`, `kernel/config/50-diagnostics.config` · In Tasman's kernel, off

## Using the patches

Each patch lies where Portage looks for it: `forge/portage/patches/CATEGORY/PACKAGE` in the repository is `/etc/portage/patches/CATEGORY/PACKAGE` on a Gentoo system, so there you only copy a folder. Anywhere else, apply them with `patch -p1` in the order of their names, to the version the item gives. Most begin with a few lines on what was wrong and why. The big sets (WebKit, FFmpeg, dav1d and the kernel's `to-test`) have a README.

For the kernel, apply `kernel/patches/linux` in order to 7.3.9 and add the fragments in `kernel/config`. Everything is built with `-O2 -pipe -mcpu=7450 -maltivec -mabi=altivec`.

If something looks wrong, turn a piece off first and see whether it goes away:

| Set this | And this is off |
|---|---|
| `G4_GDK_BLIT=0` | GTK's scroll copies |
| `WEBKIT_DISABLE_SCROLL_BLIT=1` | The Browser's scroll copies |
| `JSC_useRegExpJIT=false` | The JIT for regular expressions |
| `G4_NO_OCCLUSION=1` | The compositor's drawing of only the top window |
| `GLIBC_TUNABLES=glibc.cpu.hwcaps=-altivec` | The C library's vector copies |
| `PIXMAN_DISABLE=vmx` | All of pixman's vectors, its own and ours |
| `WEBKIT_DISABLE_BACKING_STORE_RING=1` | The Browser's ring of rows |
| `WEBKIT_DISABLE_FAST_SHADOWS=1` | The Browser's kept shadows |
| `WEBKIT_DISABLE_FAST_PIXELS=1` | Canvas pixels by the word |

And these go on the kernel's command line, at GRUB's menu:

| Add this | And this is off |
|---|---|
| `altivec_copy=off` | The kernel's vector copies and checksums |
| `icache_flush=all` | The flush of only the pages with code in them |
| `regs_by_line=0` | Registers, one of each cache line first |
| `xz_dec.regs=0` | The quicker loop for xz |
| `crc32.slices=0` | The disc's checksums by the word |

The WebKit and GStreamer fixes are written up in `docs/upstream.md`, ready for those projects. They haven't been sent yet.

## What comes next

- **Next to try:** GTK without the checks of its own calls, and the disc packed with zstd. The same 40 blocks unpack in 0.98 s and not 2.03 that way, but the disc grows.
- **In drafts:** upload buffers used again in `xf86-video-nouveau`, which has shown no gain yet.
- **Still without AltiVec:** the places we know of are WebKit's text helpers, UTF-8 conversion and JSON scanning, which all run without vectors on a G4 today. (WebKit goes through SIMDe, whose own AltiVec code is only for a POWER5 and later.)

What we can't do is try things on computers we don't have. If yours is in one of the two tables of untried patches, an evening with it would tell us what we can't find out here. [Tell us how it goes]({project}/discussions).

## Whose work this stands on

Named above, and worth finding for yourself: Sergey Fedorov (barracuda156) and PowerPC Ports, Olsro's PowerVLC and Jazzzny's platform-uxp for AltiVec in video and sound; Ben Herrenschmidt and Paul Mackerras for the Radeon's sleep; Beomseok Kim for the fence in `nouveau`; Cameron Kaiser's TenFourFox for how to write a JIT for these processors. And under all of it, the people who still keep 32-bit PowerPC working in Linux, GCC, glibc, Mesa, X.Org, pixman, FFmpeg and Gentoo.
