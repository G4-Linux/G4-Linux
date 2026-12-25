<!--
The words of /steps: every step forward since G4 Linux 27, update by update. steps.py makes the page of them, and counts.
By hand, with every update:

- A new "## Update N" on top. The page takes its date and its release notes' address from site/data/release.json, and isn't
  built while that doesn't have the update: nothing is listed before it's out.
- One line is one thing an owner gets, "- Faster: ", "- New: ", "- Fixed: " or "- Safer: ", the program or part first. About
  25 words at most, for somebody who doesn't program. No thing twice, and none cut in two to make more of it.
- Figures only from the release notes or from a commit's "Tested:". Nothing measured, no figure.
- What had only run in an emulated Mac ends with "*Seen in an emulated Mac.*"
- Under the lines, not counted: what an update costs, what was changed back, what's still open.
- Not here: tests, notes, the website, what is built but switched off. About a security fix, only what the release notes say.

    python3 site/tasman/steps.py        the count by update and kind, and the lines that are too long
-->

# Every step

{steps} steps forward in {updates} updates, since G4 Linux 27 came out on {since}. Everything an owner gets is here, however small.

Each line is one thing: **faster**, **new**, **fixed** or **safer**. The times were measured on a 12-inch PowerBook G4 at 1 GHz, before and after. Where nothing was measured, there's no figure. *Seen in an emulated Mac* means that it hadn't been tried on a real one when the update came out. Some other lines had only been tried on the computer that G4 Linux is built on by then. All nine updates have since been installed on that PowerBook.

## Update 9

- Faster: **Browser:** Small style sheets that arrive late restyle only what they're about; with the next two steps, a long Wikipedia article loads in 8.9 seconds, not 14.3.
- Faster: **Browser:** It no longer works out the look of ornaments that a page leaves empty, which nobody could ever see.
- Faster: **Browser:** Text in a page's drawings no longer has the whole page styled and laid out a second time.
- Faster: **Browser:** Animations that nobody can see no longer keep the processor busy: a newspaper's front page, left open, took 94 % of it, now 0.2 to 0.3 %.
- Faster: **Browser:** Spinners and shimmering placeholders take less work for each picture: the page's rules aren't all searched again.
- Faster: **Browser:** It no longer asks for AVIF pictures, by far the most work to unpack, so websites that offer a choice send WebP or JPEG. *Seen in an emulated Mac.*
- Faster: **Browser:** Keeping a page's scripts for the next visit takes less work, above all when they're large. *Seen in an emulated Mac.*
- Faster: **Disk:** While something large is being written, a program that needs a little waits 16 thousandths of a second on average, not 24, measured with an SSD.
- Faster: **Notes:** A letter you type has only its line drawn again: with 200 lines, 17 to 30 thousandths of a second of processor time, not about 100.
- Faster: **Browser:** Scripts take a shortcut: at its slower steps, the engine finds its place in a script with one subtraction, not three calls. *Seen in an emulated Mac.*
- New: **Benchmark:** After each whole test, it asks whether you'd like to send the figures to G4 Linux, and can show you all that would go out.
- New: **Benchmark:** A result also notes which update was installed, so you can tell later what was measured.
- Fixed: **Browser:** WebP pictures with see-through parts no longer stay blank, or too dark, when they arrive slowly. *Seen in an emulated Mac.*
- Fixed: **Browser:** Text on some pages no longer disappears for good when a script or the pointer changes something around it. *Seen in an emulated Mac.*
- Fixed: **Browser:** After a page has crashed, the window shows the notice about it, and no longer the dead page. *Seen in an emulated Mac.*
- Fixed: **Browser:** Gaps between blocks are no longer left out or counted twice, which put the rest of some pages too high or too low. *Seen in an emulated Mac.*
- Fixed: **Trackpads of the PowerBooks and iBooks of 2005:** Slow fingers and taps count almost anywhere on the pad, and no longer only near its top. *Seen in an emulated Mac.*

**What it costs:** writing something large takes about 4 % longer. On those trackpads, a wide palm resting low can now make the pointer tremble a little, and the lowest seventh still leaves out taps and slow fingers.

**Changed back:** the Browser's new engine can scroll a page without laying out again what's fixed to the window. That left the tips of some letters missing, so we switched it off before the update went out. The Browser and Mail scroll such pages as they did before.

**Still open:** at the edge of some letters, a column one pixel wide can be missing until that part of the page is painted again. That was so before this update as well.

## Update 8

- Faster: **Browser:** Some large pages are no longer read thousands of times over for Reader: one of 700 KB shows its first picture after 4.9 seconds, not 7.4.
- Faster: **WebP pictures:** They're decoded with AltiVec: photos 47 % faster, pictures with see-through parts 44 %, and lossless ones 18 %.
- Faster: **Secure connections:** The list of certificate authorities is read once, not twice; with the next step, a program's first connection is ready after 0.13 seconds, not 0.20.
- Faster: **Secure connections:** Five libraries for encryption find their own functions at once, where a program's other libraries used to be searched for each one first.
- Faster: **Secure connections:** Programs ask first for the encryption that suits a G4, about a fifth of the work for each byte; the website decides.
- Faster: **Text:** The first letter of each font in a program takes half the time.
- Faster: **Windows:** One that a program hides and shows again is drawn once, not twice, and is back after 0.50 seconds, not 0.59.
- Faster: **Menus:** One that opens over a list no longer has the list drawn twice: 148 thousandths of a second of processor time, not 329.
- Faster: **Files:** Each step of resizing its window draws the window once, not twice. *Seen in an emulated Mac.*
- Faster: **Font Book:** Each step of resizing its window draws the samples once, not twice. *Seen in an emulated Mac.*
- Faster: **Scrolling, with 768 MB of memory or more:** The screen's program uses the same memory again for each picture; with the next step, icons scroll about a tenth faster.
- Faster: **Scrolling, with NVIDIA graphics:** The driver uses the same buffers again; with the step above, a whole window is drawn in 28 thousandths of a second, not 35.
- Faster: **After a click or a key:** If there's work to do, the processor is at full speed after 0.15 seconds, not after about one second.
- Faster: **Dock:** With the effects on, it sends the graphics chip less for each picture as it magnifies. *Seen in an emulated Mac.*
- New: **Help Improve G4 Linux:** Its report names the Mac's screen, by type, size and resolution, without a serial number.
- Fixed: **Help Improve G4 Linux:** Its report finds the fan controller, the temperature sensors and the keyboard light's controller, where it used to say that there were none.
- Fixed: **Software Update:** If you've changed the encryption settings yourself, your files stay as they are, and no question is left over about them. *Seen in an emulated Mac.*
- Safer: **Secure connections:** GnuTLS 3.8.14 mends three faults that could end a program when memory ran out; we don't know of any attack.

**What it costs:** the new GnuTLS is stricter about certificates. Of 77 websites that we tried because this could concern them, one no longer opens. And where scrolling uses the same memory again, the screen's program keeps some 20 MB more of it.

## Update 7

- Safer: **Browser:** A different website can no longer get at a page that the Browser had kept on the disk, even one you had signed in to see. *Seen in an emulated Mac.*

**What it costs:** the copies kept until then were thrown away once, so most websites took a little longer the first time after the update.

## Update 6

- Safer: **Browser:** A specially made link that you drag onto another page can no longer run its script there. *Seen in an emulated Mac.*
- Safer: **Browser and Mail:** Files from the disk and windows opened by another site no longer send a site's cookies along; no letter's pictures keep any for the next. *Seen in an emulated Mac.*
- Safer: **Browser:** Keys for encryption that aren't valid are no longer accepted from web pages. *Seen in an emulated Mac.*
- Safer: **Browser:** When memory runs out while a script replaces text, it gets an error, and no longer a wrong text. *Seen in an emulated Mac.*
- Safer: **Browser:** The scripts it remembers are kept apart for each website, so that no site can find out from them where else you've been. *Seen in an emulated Mac.*
- Fixed: **Browser:** Scripts that search a text with emoji in it no longer miss a match or find a wrong one. *Seen in an emulated Mac.*
- Fixed: **Browser:** A search pattern that was used on plain text first no longer misses a match in a text in another alphabet. *Seen in an emulated Mac.*
- Fixed: **Browser:** A part of a search pattern that had no share in the match no longer claims to have found something. *Seen in an emulated Mac.*
- Fixed: **Browser:** A script that looks for one of several words at the start of a line gets the right one. *Seen in an emulated Mac.*
- Fixed: **Browser:** A search pattern with tens of thousands of nested groups gives the page an error, and no longer ends it. *Seen in an emulated Mac.*

**What it costs:** a web page saved on your disk no longer shows what needs a login elsewhere.

## Update 5

- New: **ATI Rage 128 graphics:** A driver with which the chip itself moves and scrolls windows, as a trial that you start yourself in Terminal. *Seen in an emulated Mac.*
- Fixed: **PowerBook G3 of 2000 with a G4 upgrade:** The installer, the Setup Assistant and Help know its name, and that it's a laptop.

**What it costs:** with that driver, text may be drawn a good deal more slowly.

## Update 4

- New: **Help Improve G4 Linux:** You choose how long a help session may last: 4, 8, 12, 24 or 48 hours.
- New: **Help Improve G4 Linux:** Alt+S starts a help session from the keyboard.

## Update 3

- New: **Help Improve G4 Linux:** If the menu bar and the Dock have stopped, its report says when and how.
- Fixed: **Browser:** A right-click on a web page opens its menu, where it used to end the Browser, on every computer.
- Fixed: **Menu bar and Dock:** They're always started again; after stopping several times in a row, they used to stay away until you logged in again.
- Fixed: **Building your own programs:** `-static` works again, as the C library's static files are back.

All three faults were found in reports sent with Help Improve G4 Linux. Thank you!

## Update 2

- New: **Help Improve G4 Linux:** A page called Take Part says what helps G4 Linux most right now.
- New: **Help Improve G4 Linux:** You can send us an idea in a few lines, without an account.
- New: **Help Improve G4 Linux:** A list shows what's being looked at, what's being built and what's done, and you can say which you'd like too.
- Fixed: **Software Update:** A service that you switched off, printing for instance, stays off after an update.

## Update 1

- Faster: **Browser:** Scrolling a long encyclopedia page in big steps takes 63 thousandths of a second a step, not 99.
- Faster: **Effects:** What a window hides, the wallpaper included, isn't drawn beneath it: with one window open, the whole screen takes 26 thousandths of a second, not 33.
- Faster: **Start-up screen, with GeForce graphics:** Each step sends the display only what changed, about 60 KB, not nearly a megabyte; the shutdown screen sends less too.
- Fixed: **Menu bar:** It no longer shows half of one program's name and half of another's while a window opens, closes or goes into the Dock.
- Fixed: **Start-up:** Esc brings up the text at any moment, not only in the first seconds. *Seen in an emulated Mac.*
- Fixed: **Help Improve G4 Linux:** A help session carries on after an answer that got lost or broken on the way.
- Fixed: **Help Improve G4 Linux:** From this version on, a help session carries on through an update too.
- Fixed: **Help Improve G4 Linux:** If the website's address looks wrong, it says so in plain words.
- Fixed: **Help Improve G4 Linux:** It says that a report was sent only when it has arrived.
- Fixed: **Browser:** In Dark, the chosen tab's name can be read.
- Fixed: **Videos:** There are no black corners behind the controls any more.
- Fixed: **Software Update:** Your own changes to the settings files of the firewall, sudo, Wi-Fi, Bluetooth, memory and keyboard light stay, where each update used to undo them.
- Fixed: **Software Update:** No question is left over about settings files that G4 Linux looks after itself.
- Fixed: **Software Update:** When it's done, it says 27, not 2027.
- Fixed: **Wallpapers:** Tōtaranui and Tokangawhā are spelled as they should be, in Settings and in the Wallpaper menu.
- Safer: **Help Improve G4 Linux:** It talks only to the address it was given, and no longer lets a website send it on to another.
