# X: programs' large pictures in the graphics card's memory (GeForce FX Go5200)

Tried on 31 December 2026 on a 12-inch PowerBook (PowerBook6,2, 998 MHz, 28.5 MB of usable video memory), with four trial drivers. Not in any
update: the limits set beforehand were missed. This is what was learned, for whoever takes it up again.

## The idea

GTK programs draw a window into a pixmap of their own and copy it over. The nouveau driver leaves such pixmaps in main memory, so X draws them
with the processor and sends them over AGP. Kept in video memory, the card would draw them. The trials gave memory to pixmaps from 64 KB up,
with a ceiling for all of them and 2 MB always left free for windows.

Limits: at least 30 % less of X's time for each size drawn in three of four programs, nothing slower by more than 3 %, no wrong point against
the same drawing in main memory.

## The best that was measured (third driver, two pairs of rounds)

| X's processor time | as it is | trial | |
|---|---|---|---|
| resizing Text, ms a size | 51.6 | 22.0 | -57 % |
| resizing Files | 57.0 | 38.1 | -33 % |
| resizing the Browser | 69.2 | 64.6 | -7 %, the two pairs disagree |
| resizing System Settings | 67.3 | 68.9 | +2 %, the two pairs disagree |
| scrolling Text, ms in all | 840 | 440 | -48 % |
| scrolling the Browser | 705 | 565 | -20 % |
| scrolling Files | 640 | 560 | -12 % |
| typing in Text | 385 | 305 | -21 % |
| the Dock's menu | 450 | 290 | -36 % |
| a Files window opened | 180 | 225 | +25 % |

Two of four programs reached the 30 %, and a window opened more slowly. No window's own picture was pushed out of video memory.

## What costs the time

- One step left to the processor spoils the rest: reading or blending into video memory through AGP is far dearer than the same in main memory.
  26 labels in a Files window took about 55 ms, a title bar's gradient 8 ms instead of 0.4.
- Letters: EXA puts a run of letters together in a small mask, marked as scratch, in main memory, and the processor then blends it into video
  memory. This was the largest item in System Settings and Files.
- Gradients: the driver can't draw them, so the processor does, straight into video memory. The largest item in the Browser.
- Room: System Settings and the Browser were refused memory in the first pair and hardly in the second. That goes with their results disagreeing.
- Rules that made it worse: giving no memory again to a picture that had been read back, and refusing large one-byte masks.
- A repeating source was suspected and isn't it: EXA itself drops a repeat that isn't needed.

## The fourth driver, and why it stopped

It put the masks for letters into video memory too, and drew gradients in main memory for the card to blend. It was stopped by its first
comparison, 4 pictures of letters: 3,141 of 1.4 million points were wrong, by up to 117 of 255. Its speed was never measured, nor its gradients.

The wrong points aren't from what it added. `exaCompositeRects()` in the X server blends letters that have a cover for each colour and no mask in two
passes over the whole run: first all are taken away, then all added. Where two letters overlap, that isn't the same as one after the other. The
same two passes done on purpose in software gave the same 3,141 points, with the same colours at the places looked at. Letters with a mask, and those with one
cover for all colours, had no wrong point.

From reading the code, not measured: the driver as shipped has this fault as well, for windows. cairo asks for a mask where letters may overlap, so programs
that draw with cairo don't meet it.

## To take it up again

1. Mend `exaCompositeRects()` first, or leave this one kind out of the comparison: the two passes only when no two letters of the run overlap,
   otherwise letter by letter. It's a fault of its own, worth sending to X.Org.
2. Then the fourth driver from the start, with the same limits: comparison, times, and 4,600 pictures of soak. About 30 minutes on a PowerBook.
3. Try a trial driver by a mount from /run over /etc/X11/xorg.conf.d, taken away once X is up: any restart then has the installed driver.

The kit (counting libexa, the driver's changes, the comparison, the scripts) isn't in the repository: out/u1/xbuf-kit, with XBUF.md,
which has every count.
