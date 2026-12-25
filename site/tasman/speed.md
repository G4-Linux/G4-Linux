<!--
The words of /speed and of its pages, and which part comes where. The figures are timings.csv; speed.py makes the graphs, and
says how a row is written.

- "# " is the overview, /speed. "## web | The web" is a page, /speed/web. "### " is a program or a part, as in timings.csv's first
  column. Every program of G4 Linux has its heading here, also one that nothing has been measured of: the page says so by itself.
- "= App | what was measured | words" is a figure at the top of the overview: its first version against its newest.
- "+ App | what was measured" under a page's name: one of the graphs that the overview shows of it.
- "~ one | " and "~ none | " stand before the parts without a graph, and for those without a figure; the parts with graphs come first.
- "% " is said at the top of every page.
- "## emulated | ..." has no page: its words stand above the emulated graphs, at the end of the page that they belong to.
- What got slower stays on the page like what got faster, and is named in the words where it's more than chance.
- New rows: python3 site/tasman/speed.py add FILE.csv
-->

# Speed, measured

How long things take on a G4, from G4 Linux 27 to today's {last}, with every graph's figures under it: {values} of them, in {graphs} graphs.

= Browser | A long encyclopedia article, until it has loaded | for a long encyclopedia article to load
= Browser | To-do list: opened, filled, ticked, half cleared | for a to-do list on the web: opened, filled, ticked and half cleared
= Browser | A newspaper's front page, just left open | goes to a newspaper's front page that's only left open
= Browser | A newspaper's front page, until its first contents | until that front page shows its first contents. That's slower
= Notes | A letter in a note of 200 lines, processor time | of the processor for a letter typed in a note of 200 lines
= Windows | Hidden and shown again | until a window that was hidden is back
= Disk | A read while something large is written, on average | until a program can read a little while something large is written
= Calculator | Start, until its window is drawn | to open Calculator

% Unless it's marked "emulated", everything here was measured on one Mac, a 12-inch PowerBook G4 (PowerBook6,2) from 2003: 1 GHz, 1.25 GB of memory, a GeForce FX Go5200 and an SSD. Another G4 will be faster or slower, but what changed from one version to the next should look much the same.

% **Compare figures only within one graph.** Its dots or bars were measured in exactly the same way. Another graph may have been measured on another day, or up to another moment. Where a title names a run, the same thing was measured more than once.

A line begins at the first version that was measured. Few things were measured in 27 itself in the way they are now, so many begin at update 7. A dot is the middle one of its runs. Of two in the middle, it's the one that makes less of the change. What got slower is here like what got faster, and a difference of 1 or 2 % says nothing.

## web | The web

+ Browser | A long encyclopedia article, until it has loaded
+ Browser | To-do list: opened, filled, ticked, half cleared

### Browser

Pages are saved copies that this Mac sends to itself, so the Internet's own pace isn't in it. Two things got slower. A newspaper's front page shows its first contents later since update 9, though it's complete sooner. And since update 6 a script that one site has used no longer starts quickly on another: that could tell the second site where you'd been.

### Scrolling in the Browser

Each graph is one page and one size of step, 32 dots for a small one and 128 for a big one. 27 made a big step down the encyclopedia page slower, and update 1 mended that.

### Typing in the Browser

From a key to the letter on the screen, and what it takes of the processor: 30 letters each, 5 a second, and again 10 a second.

### JavaScript

The engine by itself. A page also has to be fetched, laid out and drawn. These tests haven't been run with an update yet.

## apps | Apps

+ Notes | A letter in a note of 200 lines, processor time
+ Calculator | Start, until its window is drawn
~ one | The apps from here on were measured in one version so far. The same measurement of every version is being made, and will be added.
~ none | Nothing has been measured yet of {apps}.


### Mail
### Files
### Photos
### Music
### Videos
### App Store
### Calendar
### Contacts
### Reminders
### Notes

Since update 9, only the line that you type in is drawn again.

### Stickies
### Voice Memos
### Text
### Calculator
### Pictures
### Books
### Dictionary
### Podcasts
### Radio
### Camera
### Scan
### Lathe
### Guide
### MSX games

## utilities | Settings and utilities

+ Terminal | A letter in a line of 200 letters, processor time
+ Activity Monitor | Left alone, processor
~ one | The apps from here on were measured in one version so far. The same measurement of every version is being made, and will be added.
~ none | Nothing has been measured yet of {apps}.

### Terminal
### System Settings
### Activity Monitor
### Disk Utility
### Archive Utility
### Console
### Passwords
### Font Book
### Benchmark
### Backups
### Software Update
### Sound Mixer
### Help
### Help Improve G4 Linux

## windows | Windows and graphics

+ Windows | The whole window drawn again
+ Desktop effects | The whole screen drawn, one window open

### Windows

A test window with a list, icons and text. Since update 8 the screen's program uses the same memory again for each picture: that's quicker, and it keeps more memory for it.

### Desktop effects

30 frames a second is as fast as the effects go: a steady pace that a GeForce FX can hold.

### Drawing in memory

What the processor draws by itself, before it reaches the screen.

### Pictures and letters
### Films and sound

## disk | Disk, memory, processor and network

+ Disk | A read while something large is written, on average
+ Files in memory | A file read that's in the processor's cache, 64 KB at a time

### Disk

Since update 9 a program that needs a little from the disk waits less while something large is written. The writing takes longer for it.

### Files in memory
### Programs
### Processor

### Secure connections
### Network

Within this Mac only, from one program to another: no cable and no Wi-Fi. Small packets got a little slower with 27.

## emulated | Emulated

These were measured in an emulated Mac, which runs at another speed than a real one. Compare them with nothing else on this page.
