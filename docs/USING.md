# Using G4 Linux

A short guide to G4 Linux 27 Tasman, on any G4 Mac. Your Mac has a longer one: choose
**G4 Linux Guide** from the **Help** menu, in any program. (On G4 Linux 2026.12? [Its guide is
here](https://github.com/G4-Linux/G4-Linux/blob/stable/2026.12.5/docs/USING.md).)

## Starting

- **From the disc:** put it in and hold **C** as the Mac chimes. G4 Linux starts from the disc, and
  nothing on your Mac changes until you choose to install.
  On a PowerBook from 2000 with a G4 upgrade, the list that **Option** shows can leave the
  screen blank while G4 Linux starts behind it: one owner found that, and holding C helped.
- **From a USB stick:** write the disc's ISO to a stick of 1 GB or more
  (balenaEtcher, or `sudo dd if=g4linux-VERSION.iso of=/dev/rdiskN bs=4m` in
  Terminal on a newer Mac, where `diskN` is the stick in `diskutil list`). Plug it
  straight into the G4, hold **⌘⌥OF** as it chimes, and type `boot ud:,\\:tbxi`.
  The menu can take a few minutes to appear. Some G4s need
  [another way](#if-the-usb-stick-doesnt-start), and some need a disc.
- **Installing:** click **Install G4 Linux**, the first icon in the Dock. It asks which disk to
  use: all of it, or the free space beside Mac OS X (at least 8 GB). Nothing changes until you
  confirm. A laptop needs its power adapter plugged in. It took 18 minutes from a DVD-R on a 1 GHz
  PowerBook. At the end, hold the trackpad or mouse button as the Mac restarts, and the disc comes out.
  If it stops with "Could not write a partition map", something still had the disk
  open, such as a window in Files. Start from the disc again and install first of all.
- **Setting up:** the first time it starts, G4 Linux asks for your country, your keyboard, a Wi-Fi
  network, and your name and password. Then it shows you the desktop.
- **Coming from G4 Linux 2026.12?** The disc doesn't update it. The installer erases the older G4
  Linux, so copy your files to another disk first. From 27 on, new versions come through
  [Software Update](#software-update) and keep your files.
- **Keeping Mac OS X:** make at least 8 GB of room first, in Mac OS X's Disk Utility: choose the
  disk, then Partition, and make Mac OS X's partition smaller. Leave the room empty: a second
  partition made there counts as used, and the installer can't offer it (take it away again with
  the minus button). Afterwards,
  a line at the top of the screen says "Press X for Mac OS X" for three seconds as the Mac starts.
  Macs that can start Mac OS 9 get a 9 there too. Holding **Option** as it chimes shows every disk.
  G4 Linux's own start-up menu lists Mac OS X as well, but can't start it: that entry stops at
  Open Firmware's prompt, with the command to type.
- **Mac OS X every time instead,** or if its choice ever goes: in Mac OS X, **System
  Preferences > Startup Disk**, or at Open Firmware's prompt (hold **⌘⌥OF** as it
  chimes) `setenv boot-device hd:3,\\:tbxi` then `reset-all`, with Mac OS X's partition
  number for 3 (Mac OS X's Disk Utility shows it as disk0s3). G4 Linux is then started
  with Option. To choose from the firmware's own list at every start:
  `setenv boot-command multi-boot`, then `reset-all` (and `setenv boot-command mac-boot`
  to undo it).

### If the USB stick doesn't start

Open Firmware may say it can't open `ud`, or the G4 may start from its own disk. Look for the stick
yourself: hold **⌘⌥OF** as the G4 chimes, and at the prompt type

```
dev usb1 ls
```

The stick is there if the list has `/disk@1`. If it hasn't, type `dev usb0 ls`, which is another
port. Then start from the port that has it, `usb1` here:

```
boot usb1/disk@1:,\System\Library\CoreServices\grub.elf
```

Give the menu a few minutes. An iBook G4 started this way when the first way didn't work.

If no port shows the stick, try an older one: a USB 2 stick was found where a new USB 3 one wasn't.
Our 12-inch PowerBook from 2003 hasn't started from a stick yet. A disc is the sure way.

### If the screen goes wrong

The disc's start-up menu, and an installed Mac's, has **Graphics (if the screen goes wrong)**. The
disc's menu waits eight seconds and an installed Mac's three: press an arrow key to keep it there.

- **Without effects** first: the desktop as usual, drawn more simply.
- **Without 3D** next, if that doesn't help.
- **Safe graphics** last: a plain desktop in fewer colours, on the screen just as the Mac's firmware set it.
- **The graphics chip's own driver** is there on a Mac that G4 Linux was installed on from Safe graphics, and on some
  with a GeForce 4 (below). Use the desktop for five minutes and it stays.
- **Mac mini: a DVI screen that stays dark** is for a Mac mini on DVI. A VGA screen works too.

A Mac that G4 Linux is installed on from Safe graphics starts with Safe graphics afterwards, too.

**GeForce 4 MX, 420 Go or 440 Go** (some Power Mac G4s, the PowerBook G4s of January 2003, some 17-inch iMac G4s of
2003): on some of these Macs the screen stays dark with NVIDIA's driver. Choose **Safe graphics**; after you've used the
desktop for five minutes, the installed system goes on starting that way.

If the desktop still doesn't come, **Install G4 Linux (text installer, no desktop)** in the disc's
menu installs from the keyboard. It asks for your account and time zone as well, and can use
partitions you've made yourself.

## The desktop

- **The menu bar** has the **G4 menu** at its left: About This PowerBook (or iBook, iMac, eMac,
  Power Mac, Cube or Mac mini), System Settings, the App Store, the things you opened lately, Force
  Quit, Sleep, Restart, Shut Down, Lock Screen and Log Out. Next to it are the menus of the program
  you're using. On the right are Wi-Fi, the volume, the battery and the clock.
- **Today** slides in from the right when you click its picture at the end of the menu bar: your
  events, reminders, the weather, other cities' time, and the notices you've had.
- **The Dock** opens and switches programs. Right-click an icon for its windows and more. Documents
  and Downloads, near the Trash, open in place to show what's new in them. It can stand at the left
  or the right of the screen too: **System Settings ▸ Desktop & Dock ▸ Position on screen**. And it
  can hide: **Hide the Dock automatically** gives windows the whole screen, and the Dock comes back
  when you hold the pointer at its edge for a moment. With a second display right beyond that edge,
  the Dock stays where it is.
- **Launchpad**, in the Dock, shows every program you have. **Search** (⌘ Space) finds programs,
  files and settings, does sums and converts units.
- **Windows** close, minimise and fill the screen with the three buttons at their top left. Drag
  one to the side or a corner of the screen to fill half or a quarter of it.
- **System Settings** has everything you can change: light or dark, the accent colour, the
  wallpaper, the Dock, screen savers, displays, printers, and **Accessibility**, with larger text and
  pointer, more contrast, less movement, zoom, and help with the keys.

**Smooth effects** are windows that pour into the Dock, a desktop that turns as a cube, and every
window at a glance. They're on from the start on Macs with a GeForce FX and enough memory. On other
Macs you can turn them on in **System Settings ▸ Desktop & Dock**. If the graphics chip can't draw
them properly they turn themselves off. If you'd rather have windows shrink straight into the Dock,
choose **Scale effect** beside **Minimise windows using** there.

**Shutting down** and restarting show the G4 losing its colour. If it takes more than ten seconds, a
line says the Mac is still at work. Press **Esc** for the text console, where anything that goes wrong is
written.

## The trackpad and keyboard

- **Click** by tapping the trackpad or pressing its button.
- **Right-click:** hold **Control** and click, or press the small **Enter** key beside the space
  bar. The **right ⌘** key is the middle button.
- **@, €, # and [ ]** on a laptop with a British, French, German, Italian, Portuguese,
  Spanish or Swiss keyboard, where some are the third sign on a key: hold the small
  **Enter** key. It isn't the right click on those: hold **Control** as you click.
- **€ and macrons** (ā ē ī ō ū) aren't on the keys of a laptop with a New Zealand or U.S.
  keyboard, nor € on a Japanese one's. Most programs take a sign by its number: hold
  **Control** and **Shift** and press **U**, type the number, then press the space bar.
  € is 20ac, ā 0101, ē 0113, ī 012b, ō 014d and ū 016b.
- **Scroll** with the arrow keys, or with two fingers on the 2005 models'
  trackpads. Some laptops from before 2005 can, too: if yours can, **Scroll with two
  fingers** is in System Settings > Keyboard & Trackpad, off until you switch it on.

| Keys | What they do |
| --- | --- |
| ⌘ Space | Search |
| F8 | Launchpad |
| ⌘ Tab | Go to another program |
| ⌘ ` | The program's next window |
| ⌘ W, ⌘ M, ⌘ H | Close the window, minimise it, hide the program |
| ⌃ ⌘ F | Fill the screen with the window |
| ⌥ ⌘ and an arrow | Fill the left or right half, or the whole screen, or put it back |
| ⌃ ⌘ ←, ⌃ ⌘ → | The desktop on the left or right |
| ⌃ ↑, ⌃ ↓, F11 | Every window, the program's windows, and the desktop (with Smooth effects) |
| ⇧ ⌘ 3, ⇧ ⌘ 4 | A picture of the whole screen, or of part of it |
| ⇧ ⌘ 5 | Choose what to take a picture of, or record the screen |
| ⌃ ⌘ D | Look up the selected word |
| ⌃ ⌥ M, ⌃ ⌥ D | Use the menu bar, or the Dock, from the keyboard |
| ⌘ and an arrow, ⌥ ←, ⌥ → | In a text: to the end of the line or of the text, or word by word (⇧ selects) |
| ⌘ Delete, ⌥ Delete | In a text: delete to the start of the line, or the word before |
| ⌥ ⌘ Esc | Force a program to quit |
| ⌃ ⌘ Q | Lock the screen |

G4 Linux's programs use **⌘** for their commands: ⌘ C copies, ⌘ V pastes. In a program from the
App Store that doesn't answer to ⌘, try **⌃** instead. The Guide's **Keyboard Shortcuts** has them
all, and **System Settings ▸ Keyboard & Trackpad** can change some.

On a laptop, **F1** and **F2** dim and brighten the screen, **F3** mutes, and **F4** and **F5** turn
the volume down and up. Hold **fn** with them for F1 to F12. The 15- and 17-inch aluminium PowerBooks
use F8, F9 and F10 for the light under the keyboard, so open Launchpad from the Dock there.

## Wi-Fi

Click the Wi-Fi icon in the menu bar, choose a network, and type its password. **Wi-Fi Settings…**
in the same menu has the networks you've joined, and networks that hide their name.

The AirPort Extreme works from the start, on the disc and once installed. It needs Broadcom's
firmware, which isn't open source: G4 Linux carries it for you.

**No AirPort Extreme?** The Titanium PowerBooks and most G4s from before 2003 took the original
AirPort card. It can't join today's protected networks and Linux has dropped its driver, so G4 Linux
doesn't use it. Many Power Macs, iMacs and eMacs have no card at all. On any of them, use Ethernet,
a phone's USB tethering, or one of these:

- **A USB Wi-Fi adapter** with one of these chips, whose drivers and firmware are in
  G4 Linux and are at home on big-endian computers like the G4: Atheros AR9271
  (the Alfa AWUS036NHA, or the TP-Link TL-WN722N version 1), Ralink RT3070, RT3572
  or RT5370 (many small "RT5370" adapters, the Alfa AWUS036NH) and Atheros AR9170
  (the Netgear WNDA3100 v1, the TP-Link TL-WN821N v2). Plug it in and it appears in
  the Wi-Fi menu. Realtek RTL8188 and RTL8192 and MediaTek MT7601 adapters have
  drivers too, but the chips above are the surest. Skip adapters that need a driver
  from the maker's website (most "AC" adapters): there's none for PowerPC.
- **A Broadcom CardBus card** (BCM4306 or BCM4318, such as the Linksys WPC54G v1-v3)
  in a Titanium's PC Card slot: it uses the same driver and firmware as the AirPort
  Extreme.

Nobody has told us yet how one of these runs on their G4. If you try one, please
[say so](https://github.com/G4-Linux/G4-Linux/discussions).

## Bluetooth and printing

**Bluetooth** is in System Settings: turn the device on, wait for it to appear, and click **Pair**.
Headphones and speakers then show in Sound. A Mac without Bluetooth can use a USB adapter.

**Printing** needs no driver with a printer that speaks IPP Everywhere, AirPrint or Mopria, as most
recent ones do. On the same network it shows in every Print window by itself. **System Settings ▸
Printers & Scanners** adds one by its address.

## Sleep

Closing a laptop's lid turns the screen off, and **System Settings ▸ Lock Screen** can have it lock
too. **Sleep** in the G4 menu is grey on a Mac that G4 Linux can't be sure of waking again.

With the lid closed the Mac is still on, and still warm. Shut it down before it goes in a bag.

## Software Update

Choose **Software Update…** in the G4 menu, at the top left (or open **System Settings ▸ Software Update**). When
there's something new, the menu says how many updates are waiting, "2 updates" for example. They're installed all at
once: the newest holds those before it. **Update Now** asks for your password and installs only what changed,
ready-built for the G4 and signed with G4 Linux's release key. If there's a new kernel, it offers to
restart. **Automatically keep my Mac up to date** does all that by itself.

Next year's version will come here too. It downloads first and installs as the Mac restarts, and the
version before is kept for 14 days in case you want to go back.

## The App Store

Choose **App Store…** in the G4 menu, or click it in the Dock. **Get** installs
an app (it asks for your password), **Open** starts it, and **Installed** shows
what you have, with **Remove**. The search box looks through everything in G4
Linux's repository.

Apps from other projects follow Light and Dark too. FileZilla, built
on another toolkit, takes its colours when it starts: after switching between
Light and Dark, quit and reopen it for its lists to match.

## Installing software

In Terminal, the `g4` command does what the App Store does:

```
g4 search chess        # what there is
g4 info htop           # what it is, and whether you have it
g4 install htop        # install it, with what it needs
g4 remove htop         # and remove it again
g4 upgrade             # everything up to date (Software Update)
```

Everything comes signed with G4 Linux's release key, and nothing is compiled on
the Mac.

## Programs

These are on the disc, and in Launchpad:

- **Browser**, with tabs, an ad and tracker blocker, and a Reader that shows only the article.
  Its menu has two choices for the site you're on, both much quicker on a G4: **Always use Reader for
  this site**, and, for the few that have one, **Use this site's light edition**.
  **Show pages as they were while they load**, in its Settings, is off until you choose it: a page you've
  had before is there at once as a picture, with working links, until the new one has loaded.
  Middle-click a link to open it in a new tab. Downloads go to your Downloads folder.
  Its Settings choose what the first window shows, and whether there's a bar with your bookmarks. Right-click a bookmark,
  there or in the menu, to rename or remove it. **Import bookmarks…** in the menu reads the file another browser exports,
  icons included; if you imported yours before there were icons, import the same file again and they're added.
  **All bookmarks…** in the menu opens a window with all of them: choose several with Shift or Command, or all with
  Command-A, and remove them together. **Undo** brings back what you removed last, until you close that window.
  When a page doesn't answer for 15 seconds, a bar offers to wait or to stop it.
- **Mail**, **Calendar** and **Contacts**, with your own accounts: see [Mail and calendar
  accounts](#mail-and-calendar-accounts).
- **Files**, for your folders and disks. Press the space bar to look at a file without opening it.
  With **Windows Sharing** from the App Store it opens a Windows PC's shared folders: **Go ▸ Connect to Server…**, then
  `smb://` and the computer's name.
- **Photos** and **Pictures**: your library and albums, and one picture or PDF at a time, with tools
  to crop, draw and sign.
- **Camera**, for photos, and videos of up to ten minutes. Choose a webcam that needs no driver of its
  own (its box says "UVC" or "USB Video Class"), or a FireWire camera, and it appears when you plug it
  in. Space takes the picture. The menu bar shows a green camera while any program has one open.
- **Scan**, for pages and photos from a scanner on your network that needs no driver, as most printers
  with a scanner made since about 2012 do. It can't use one that's connected by USB.
- **Music**, **Podcasts** and **Videos**: your songs, CDs and radio stations, the shows you follow,
  and films. On a DVD, choose the title and chapter from Videos' menus: it doesn't show the disc's own.
- **Notes**, **Reminders**, **Stickies**, **Voice Memos**, **Books** and **Calculator**.
- **Dictionary**. Its words are a free download, which it offers the first time.
- **Text**, for letters and plain text, and **Terminal**.
- **Lathe**, for writing programs. Open a folder and its files are at the side: Command-P goes to one by a few letters
  of its name, Shift-Command-P finds any command. Command-R builds and runs, and Command-E goes to the next mistake the
  compiler found. With Git from the App Store it shows what you've changed, and commits, pulls and pushes.
- **Passwords**, for your own passwords and secure notes, and the ones programs save. It makes
  strong ones too.
- **Disk Utility**, **Activity Monitor**, **System Information**, **Console**, **Font Book** and
  **Archive Utility**, which opens zip files and old Mac archives.

**Web video:** on a YouTube, Vimeo or Dailymotion page, **Watch in mpv** in the browser's toolbar
plays the video at a size a G4 can manage. (The browser's menu has it for any page.) In
Terminal: `g4-watch ADDRESS`.

**From the App Store:** AbiWord for word processing, Gnumeric for spreadsheets, Transmission for torrents, WeeChat for IRC, Git
and other tools for programmers, and games.

## Mail and calendar accounts

In Mail, choose **Add Account** from the File menu. In Calendar and Contacts, choose **Accounts** from
the program's own menu. Mail knows iCloud, Gmail, Yahoo, Fastmail, Xtra, One NZ and Fasthosts, and takes
any other provider that has IMAP or POP3, and SMTP. Calendar and Contacts know iCloud and Fastmail, and take any CalDAV or
CardDAV server. (We've tried those two with a server of our own, not yet with a real iCloud or Fastmail
account.)

- For a **mail server of your own**, type its names and ports. Mail finds out by itself whether a port wants TLS or
  STARTTLS; without either it doesn't sign in.
- An account is **IMAP** or **POP3**. With IMAP your mail stays on the server and looks the same on all your devices.
  Mail uses it wherever it finds it, and asks you first if a server answers only for POP3. You can also choose POP3
  yourself under **Account Type**. (To change it later, add the account again.)
- With **POP3**, Mail copies new messages to this computer; your mailboxes, drafts and sent messages are only here, and
  Backups copies them with your other files. Mail leaves your messages on the server: deleting one here doesn't delete it
  there. If the mailbox there gets full, empty it at your provider's website. If a message doesn't come whole, Mail keeps
  what came and asks for it again.
- If Mail says that it **can't open a file** and can't show your mail without it, the file may belong to `root`: that happens if Mail
  was once started with `sudo`. To have it back, type `sudo chown -R "$USER" ~/.local/share/g4linux/mail` in Terminal.
- Many providers want an **app password**: a long one, made for one program. Mail says when, and shows
  how to get it.
- **Gmail** works in Mail with an app password.
- **Outlook.com** and Hotmail can't sign in yet, and neither can **Google's** calendars and contacts.
  Use Browser for those for now.

## Mailboxes in Mail

To make a mailbox of your own, choose **Mailbox ▸ New Mailbox…**, or right-click in the
list of mailboxes; a mailbox can go inside another. The same menus rename and delete one.
They change on your mail server too, so your other devices show the same (a POP3 account's are only on this computer). When a mailbox is
deleted its messages move to the Trash (with Gmail they stay in All Mail).

Drag messages from the list to a mailbox to move them there, or to the Trash to delete
them. Command-Z puts them back.

## Invitations in Mail

When someone invites you to something, Mail shows what it is, when and where above the message, and tells you if you
already have something on then. Click **Accept**, **Maybe** or **Decline**: the event goes into your calendar (or comes out
of it), and your answer is sent to whoever invited you. If you're offline it waits in the Outbox. You can change your mind
from the same message.

If the event is cancelled, the message has a **Remove from Calendar** button. When people answer an invitation of yours,
**Update Calendar** notes what they said. Double-click the event in Calendar to see who's coming.

## Spelling

Mail, Notes, Stickies, Reminders, Calendar and Contacts check your spelling as you
write: a word that isn't known gets a red line when it's finished. Right-click it for
other spellings, or to keep it: **Ignore Spelling** for now, **Learn Spelling** for good.
Command-; goes to the next one. Nothing is ever changed by itself.

English is checked as it's written where you live: Australia, Britain, Canada, New
Zealand (with te reo Māori's words, whānau or whanau), South Africa or the United States. With
G4 Linux in another language there's no list of words yet, so nothing is checked. To turn
it off, right-click where you write and choose **Check Spelling While Typing**.

## Wallpapers

**System Settings ▸ Desktop & Dock** shows them all: nine photographs of Tasman, the region, and of
other places named after Abel Tasman, with G4 Linux's own pictures. **Choose a Picture…** takes one
of yours, and pictures you put in Pictures ▸ Wallpapers appear there too.

## Disks and USB

USB drives and discs appear in Files by themselves: NTFS (Windows), HFS+ (Mac OS X), FAT and exFAT,
and APFS (newer Macs, read-only). Before you unplug one, click the eject button beside its name and
wait for it to go.

## Backups

Connect a USB or FireWire disk and G4 Linux asks whether to use it for backups. Say yes, and this
Mac's home folders are copied to it each day it's connected. **Backups**, in Launchpad, has every date
there is: choose one, look through your files as they were, and choose **Restore**. In Files, **Restore
an Earlier Version…** on a file shows only the dates it was different. Nothing of yours is replaced
without asking.

- **Most USB drives have to be erased first, which deletes everything on them.** They're sold as FAT32
  or exFAT, and Backups needs Linux's own format, ext4. Copy what you want to keep somewhere else, then
  let Disk Utility erase the drive.
- When the disk is full the oldest backups make way for new ones, never the only one.
- Backups wait while a laptop runs on its battery. Caches and the Trash are left out, and **Leave Out
  Folders…**, in the File menu, adds folders of yours.
- After a new install, the Setup Assistant can bring your files in from a backup, or from a home folder
  you copied to a disk by hand.
- The backups aren't encrypted: anyone who has the disk can read them.
- Backups is new. Keep another copy of anything that matters.

## Help

The **Help** menu in every program opens the Guide at the right page, and ⌘ ? does the same.

Ask on the [Discussions](https://github.com/G4-Linux/G4-Linux/discussions),
or report a problem in [Issues](https://github.com/G4-Linux/G4-Linux/issues).
A hardware report for your model helps everyone.

## Thanks

- **Marco A.G. Pinto** keeps the English dictionaries that spelling is checked with, built
  on the work of Kevin Atkinson, David Bartlett, Brian Kelk, Andrew Brown and many others:
  [proofingtoolgui.org](https://proofingtoolgui.org). Their licence is in
  `/usr/share/g4linux/words-credits.txt`.
- Everybody else whose work G4 Linux stands on is in the
  [README](https://github.com/G4-Linux/G4-Linux#thanks).

## Helping

G4 Linux is tuned for each G4 Mac, model by model. **Help Improve G4 Linux**, in Launchpad, lets
yours help:

- **Send a Report**: a few quick checks (sound, the keys, Wi-Fi, the trackpad), then a report of the
  Mac's hardware, disks, drivers and error messages. Your files, passwords and network names aren't in
  it, and neither are your name, your addresses on the network or your devices' serial numbers.
  With two processors it also says how often each driver was called, and on which of them.
  When a page in the Browser stopped by itself, it says when, and where in the Browser's engine that
  was, but never which page.
- **A help session**: the G4 Linux team works on your Mac over the internet
  while you watch. The window shows whether they're connected, what they found
  and fixed, and every command they ran; a lifebuoy in the menu bar shows while
  it runs. Each command must carry the team's signature, which your Mac checks:
  not even G4 Linux's website can make it run anything. **Stop** ends it at
  once, and it ends by itself after the time you choose at the start, 4 to 48 hours. It carries on if
  the Mac restarts, so the team can try a new kernel.
