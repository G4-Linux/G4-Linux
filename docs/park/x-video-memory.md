# X: programs' large pictures in the graphics card's memory (GeForce FX Go5200)

Tried on 31 December 2026 on a 12-inch PowerBook (PowerBook6,2, 998 MHz, 28.5 MB of usable video memory), with four trial drivers. Not in any
update: the best one missed one of the limits set beforehand, and its long test never ran. This is what was learned, for whoever takes it up again.

## The idea

GTK programs draw a window into a pixmap of their own and copy it over. The nouveau driver leaves such pixmaps in main memory, so X draws them
with the processor and sends them over AGP. Kept in video memory, the card would draw them. The trials gave memory to pixmaps from 64 KB up,
with a ceiling for all of them and 2 MB always left free for windows.

Limits: at least 30 % less of X's time for each size drawn in three of four programs, nothing slower by more than 3 %, no wrong point against
the same drawing in main memory.

## The fourth driver: the best, and still a miss

Two pairs of rounds, each pair in a login of its own, "as it is" always first. Both sides had the mended EXA (see below), so only the driver differs.
X's processor time: resizing in ms for each size drawn, the rest in ms for the whole action.

| | as it is | trial | as it is, again | trial, again | mean | |
|---|---|---|---|---|---|---|
| resizing Text | 52.3 | 23.5 | 50.2 | 19.0 | 51.2 -> 21.2 | -59 % |
| resizing Files | 57.6 | 32.7 | 57.4 | 33.2 | 57.5 -> 33.0 | -43 % |
| resizing the Browser | 71.4 | 41.3 | 70.0 | 48.6 | 70.7 -> 45.0 | -36 % |
| resizing System Settings | 67.7 | 42.6 | 67.4 | 71.4 | 67.6 -> 57.0 | -16 %, the pairs disagree |
| scrolling Text | 810 | 440 | 780 | 440 | 795 -> 440 | -45 % |
| scrolling Files | 660 | 490 | 650 | 490 | 655 -> 490 | -25 % |
| scrolling the Browser | 740 | 560 | 720 | 580 | 730 -> 570 | -22 % |
| typing in Text | 400 | 300 | 390 | 300 | 395 -> 300 | -24 % |
| the Dock's menu | 460 | 260 | 440 | 260 | 450 -> 260 | -42 % |
| **a Files window opened** | 160 | 210 | 160 | 200 | 160 -> 205 | **+28 %: over the limit** |

- Three of four programs reached the 30 %. The window opened was allowed 3 %, or 20 ms, and took 45: a miss.
- No wrong point in 154 pictures, 57 million points, letters among them. No window's own picture was pushed out of video memory. X never hung.
- **The soak of 4,600 pictures never ran.** It was to follow only if every limit was reached.
- The third driver, for comparison: Text -57 %, Files -33 %, the Browser -7 %, System Settings +2 %, a window opened +25 %.

## Where the 45 ms go

They're processor time in the 6 seconds around the opening, not a delay: how long the window takes to appear was never measured. The time inside EXA by the clock
didn't grow (254 and 284 ms as it is, 255 and 238 with the trial). So the 45 ms can't be added up from the parts; two causes can be named:

- **The kit itself.** It leaves each Files window open: a second start of Files hands its folder to the one that runs with the desktop, which the kit doesn't end. So "as it is"
  always opened its window with no other there, and the trial always had an older one behind, which is drawn again as it loses the keyboard. In every run of all the kits,
  9 rounds of "as it is" have 137 to 164 trapezoid steps, and the 15 rounds after them, whatever the driver's values, 251 to 274. How many of the 45 ms this is can't be told: no round has the
  other order. The limit stands as it was set; it's a reason to turn the order round before anybody measures this again.
- **An icon of 128x128 points**, twice at each opening. GTK makes an old-style icon and its mask for each window (`gdk_window_set_icon_list()`), with an operator the card doesn't have
  and into a picture of one bit a point. At 64 KB it's just large enough to be given video memory, where the processor then reads it: about 69 ms by the clock instead of 41.

Not a cause: read-backs (3 as it is, 786,000 points; none with the trial) and what's sent to the card (614,000 points in 5 goes; 534,000 in 350).

A later driver would have to leave pictures in main memory when the card can't do the operation they're made for, instead of going by their size alone.

System Settings: 116 refusals for want of room in the first pair, 588 in the second, where they took about a second of the processor's drawing. The card was full (26 of 28.5 MB, 2 kept free).

## What costs the time

- One step left to the processor spoils the rest: reading or blending into video memory through AGP is far dearer than the same in main memory.
  26 labels in a Files window took about 55 ms, a title bar's gradient 8 ms instead of 0.4.
- Letters: EXA puts a run of letters together in a small mask, marked as scratch, in main memory, and the processor then blends it into video
  memory. This was the largest item in System Settings and Files, until the fourth driver gave these masks video memory too.
- Gradients: the driver can't draw them, so the processor did, straight into video memory. The largest item in the Browser, until the fourth driver
  had them drawn in main memory for the card to blend.
- Room: what's refused memory costs more than before. It's why System Settings' pairs disagree.
- Rules that made it worse: giving no memory again to a picture that had been read back, and refusing large one-byte masks.
- A repeating source was suspected and isn't it: EXA itself drops a repeat that isn't needed.

## The fault in EXA that stopped the fourth driver at first

Its first comparison had 3,141 wrong points of 1.4 million, by up to 117 of 255. They weren't from what it added: `exaCompositeRects()` in the X server blended letters that have a cover for each
colour and no mask in two passes over the whole run, first all taken away, then all added. Where two letters cover the same point, that's too bright.

It's mended, not in an update: forge/portage/patches/x11-base/xorg-server 0001, on the branch u25/exa-letters, test scripts/tests/exa-letters.sh. With its first form the same
comparison had no wrong point, on this PowerBook too. It waits for another reason to build the X server anew, and is a candidate to be reported to X.Org.

**What it would change for owners: nothing they'd see.** The G4's own programs and fonts, in qemu, with every run of letters noted that they send to X (Text, Files, System Settings, the
Browser's bar, light and dark; then a page of each size and weight of Inter and JetBrains Mono):

- Letters are smoothed for coloured stripes on every Mac (rgb in our fontconfig, settings.ini and Xresources), so they do come this way.
- Letters that really overlap don't: for accents of their own, Hindi, Arabic, tightly set or slanted text cairo asks for a mask. It does so when a letter's box, taken from its outline,
  reaches into the box round all letters before it. The pictures are up to a pixel wider on either side, so what comes without a mask is neighbours whose rims share a point.
- There the fault is 0.1 of 255 at most in those programs, and 3.7 at most in any size or weight, at single points of white text.
- Cutting a run wherever two letters share a point, as the mend did at first, meant 29 % more passes to prepare in the light appearance, 26 % in the dark, 60 % for scrolling Text. Now
  it's cut only where more than a fiftieth of the text's colour would be too much (5 of 255 for white): never in any of these.
- The looking takes 2.3 to 2.8 us a run on this PowerBook. Of X's time for scrolling, as counted here, that's under 0.1 % in Text and about 0.3 % in Files. On a Radeon it isn't measured.

Which Macs come this way:

- The 12-inch PowerBook doesn't: with 32 MB, the NVIDIA driver leaves the store of letters in main memory, so the processor draws all text. Looked at with the driver as installed: no point differs.
- From reading the code, not seen on a Mac: NVIDIA cards with more than 32 MB, and Radeons that draw with EXA, from 24 MB up.

## GTK's old-style icon: tried, left out

`gdk_window_update_icon()` (gdk/x11/gdkwindow-x11.c) draws each window's icon once more, as a picture and a mask of one bit a point, and names them in WM_HINTS beside `_NET_WM_ICON`. It
does so twice at each opening, because our patch 0010 sends two sizes first and the others after the first picture. Nothing here reads them: g4-wm takes only input, urgency, group and first state
from WM_HINTS; the title bars and the Dock take `_NET_WM_ICON`; the compositor (All Windows) reads neither. By the ICCCM a window manager may use the old one, and ours announces `_NET_WM_ICON`.

A patch that leaves them out where the window manager announces `_NET_WM_ICON`, on a PowerBook6,2 with the installed driver, six openings each, the two libraries in the order a b b a:

| Window | There and drawn | X's processor time |
|---|---|---|
| Files | 1036 -> 1029 ms | 193 -> 171 ms |
| Text | 760 -> 772 ms | 197 -> 166 ms |
| System Settings | 785 -> 786 ms | 158 -> 135 ms |

The limit was 15 ms sooner in the mean of the three, and nothing slower. It's 2 ms later, and Text 12, so it's left out. The openings differ among themselves by 19 to 65 ms (standard deviation), so
six can't tell a few ms from nothing. X's 22 to 31 ms are saved in all three, but not where the window waits for them. The icons were the same in the title bars, the Dock and All Windows.
Patch and test are kept in out/u1/icon-kit/patch, for when something else makes the window wait for X.

## To take it up again

1. Turn the order of the rounds round in every second pair, and end the Files windows the kit opens.
2. Leave the icon in main memory (see below for not making it at all).
3. The soak of 4,600 pictures before anybody works with it.
4. Try a trial driver by a mount from /run over /etc/X11/xorg.conf.d, taken away once X is up: any restart then has the installed driver.

The kit isn't in the repository: out/u1/xbuf-kit, with XBUF.md, which has every count. `eye.sh on` and `eye.sh off` there put the fourth driver on
the PowerBook for a person to look at, and take it away again. Tried there once each way: a new desktop after 8 to 9 s, the installed driver back, no restart.
