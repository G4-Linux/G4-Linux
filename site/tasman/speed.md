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

= Starting the Mac | Until the desktop is drawn | from the kernel's first moment until the desktop is drawn, with one processor
= Notes | Start with 600 notes, until its first picture | to open Notes with 600 notes in it
= Browser | A newspaper's front page, until its contents are on the screen | until a newspaper's front page is on the screen
= Scrolling in the Browser | Newspaper's front page, 102 dots a step | for a step down that front page
= Browser | To-do list: opened, filled, ticked, half cleared | for a to-do list on the web: opened, filled, ticked and half cleared
= Secure connections | Receiving, AES-128 | through a secure connection, with the web's most common encryption
= Terminal | A letter in a window with 200 lines, processor time | of the processor for a letter typed in a full Terminal window
= Notes | A letter in a note of 200 lines, processor time | of the processor for a letter typed in a note of 200 lines
= Browser | A long encyclopedia article without its scripts, until it has loaded | for a long encyclopedia article without its scripts to load. That's slower, though it's on the screen sooner

% Unless it's marked "emulated", everything here was measured on one Mac, a 12-inch PowerBook G4 (PowerBook6,2) from 2003: 1 GHz, 1.25 GB of memory, a GeForce FX Go5200 and an SSD. Another G4 will be faster or slower, but what changed from one version to the next should look much the same.

% **Compare figures only within one graph.** Its dots or bars were measured in exactly the same way. Another graph may have been measured on another day, or up to another moment. Where a title names a run, the same thing was measured more than once.

A line begins at the first version that was measured. Few things were measured in 27 itself in the way they are now, so many begin at update 7, and some at update 9. A dot is the middle one of its runs. Of two in the middle, it's the one that makes less of the change. What got slower is here like what got faster, and a difference of 1 or 2 % says nothing.

## web | The web

+ Browser | A newspaper's front page, until its contents are on the screen
+ Scrolling in the Browser | Newspaper's front page, 102 dots a step

### Browser

Pages are saved copies that this Mac sends to itself, so the Internet's own pace isn't in it. Not every copy is whole: the newspaper's front page is without its own scripts, its font and its biggest picture. The encyclopedia page in 27's first graphs has lost its styles too and most of its pictures, so it's plain text; the long article has its styles. "Until its contents are on the screen" is what you'd see yourself. The first contents and "loaded" are what the engine counts, and a page can be read long before it has loaded.

Since update 10, a page is drawn while the rest of it is still arriving. A newspaper's front page, which update 9 had made slower to appear, is on the screen in about half the time.

With update 12, a news page shows its first text and pictures after 4.6 seconds instead of 5.5, and has loaded after 5.6 instead of 6.6. It's the newspaper's front page again, but measured in another way, so it has graphs of its own.

This got slower with update 10. A long article without its scripts counts as loaded after 4.2 seconds instead of 2.8, though it's on the screen 0.8 seconds sooner, and a short page after 0.53 instead of 0.44, though it's on the screen as soon as before. A page with a film shows its contents after 1 second instead of 1.9, but its last part after 3.5 instead of 3.4. And since update 6 a script that one site has used no longer starts quickly on another: that could tell the second site where you'd been.

### Scrolling in the Browser

Each graph is one page and one size of step, 32 dots for a small one and 128 for a big one. The encyclopedia page is a copy without its styles: plain text from top to bottom. 27 made a big step down it slower, and update 1 mended that. Since update 10, a step no longer lays out the page again. That helps a page of many parts most: a step down a newspaper's front page takes 0.1 seconds instead of 0.27. An encyclopedia article with its scripts gains a tenth, and the encyclopedia page without its styles next to nothing.

### Typing in the Browser

From a key to the letter on the screen, and what it takes of the processor: 30 letters each, 5 a second, and again 10 a second.

Until update 9, a G4 couldn't keep up with 10 letters a second in a forum's editor with 200 lines: the last one came more than half a second late. Now it's 0.07 seconds. The time until a letter is on the screen looks shorter there for the updates before, but the picture that was counted showed an older letter.

This got slower with update 10: without the page's scripts, a letter in such an editor takes 3 to 7 % more of the processor, and at 10 a second it's on the screen 5 thousandths of a second later.

### JavaScript

The engine by itself. A page also has to be fetched, laid out and drawn.

With update 12, 33 test programs take 11 % less time in all, the best of them about half. Four take 1 to 2 % longer.

## apps | Apps

With update 12, Files, Mail, Notes, System Settings and Text show their first picture after 0.73 to 1 second instead of 0.84 to 1.16: 14 % less in all. Each was started ten times with update 11, and ten times after installing update 12 on the same Mac.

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

Since update 9, only the line that you type in is drawn again. Since update 12, a list of hundreds of notes makes its rows as they come into sight.

This got slower with update 12: scrolling through a whole list of 600 notes, a window's height at a time and right after opening, takes 8.9 seconds instead of 5.2. It's the same with a long list in Contacts. Opening and scrolling together take 10.0 seconds instead of 10.5, and the End key gets there in under a tenth of a second.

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

+ Terminal | A letter in a window with 200 lines, processor time
+ Activity Monitor | Left alone, processor
~ one | The apps from here on were measured in one version so far. The same measurement of every version is being made, and will be added.
~ none | Nothing has been measured yet of {apps}.

### Terminal

Since update 10, its window comes first and the shell after it, and what the greeting says is kept from one window to the next. The first window after an update has to ask for all of it again, so there it takes a little longer until you can type. That one isn't among the graphs yet.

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

+ Windows | A whole picture of a window brought to the screen
+ Desktop effects | The whole screen drawn, one window open

### Windows

A test window with a list, icons and text. Since update 8 the screen's program uses the same memory again for each picture: that's quicker, and it keeps more memory for it.

### Desktop effects

30 frames a second is as fast as the effects go: a steady pace that a GeForce FX can hold.

### 3D

On a GeForce FX Go5200. Since update 22 the chip keeps its pictures in small blocks, which it fills up to three times faster.

### Drawing in memory

What the processor draws by itself, before it reaches the screen.

### Pictures and letters
### Films and sound

## disk | The start, disk, memory, processor and network

+ Starting the Mac | Until the desktop's program begins
+ Disk | A read while something large is written, on average

### Starting the Mac

With an SSD, counted from when the kernel begins. Since update 10, the start no longer waits for random numbers that were on the disk all along, and the login screen and the desktop come before the services they don't need. So Wi-Fi begins about 6 seconds later than before, and printing about 5. One start before and two after. Since update 12, a new kernel starts sooner on a G4 with one processor: two starts with each, without a disc in the drive.

### Disk

Since update 9 a program that needs a little from the disk waits less while something large is written. The writing takes longer for it.

### Files in memory
### Programs
### Processor

### Secure connections

Since update 10, AltiVec undoes the encryption of what comes in.

### Network

Within this Mac only, from one program to another: no cable and no Wi-Fi. Small packets got a little slower with 27.

## emulated | Emulated

These were measured in an emulated Mac, which runs at another speed than a real one. Compare them with nothing else on this page.
