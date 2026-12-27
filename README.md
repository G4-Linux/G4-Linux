# G4 Linux

[![Check](https://github.com/G4-Linux/G4-Linux/actions/workflows/check.yml/badge.svg)](https://github.com/G4-Linux/G4-Linux/actions/workflows/check.yml) · [Homepage](https://g4linux.com) · [Using G4 Linux](docs/USING.md) · [Discussions](https://github.com/G4-Linux/G4-Linux/discussions)

**The AI-built Linux for every G4 Mac**: the PowerBook G4 and iBook G4, the iMac G4 and eMac, every Power Mac G4, the G4 Cube and the Mac mini G4.
G4 Linux is a community project, developed with Claude, an AI from Anthropic:
Claude reads decades-old driver code, finds the bugs, writes the fixes and
proves them on a real PowerBook. It stands on Linux, Gentoo and
thousands of upstream projects; the G4-specific work on top (kernel and
graphics-driver patches, the installer, the desktop, the App Store, updates)
is AI-built.

What you get: the latest kernel, accelerated graphics, Wi-Fi, modern TLS and
networking, and Minerale, G4 Linux's own desktop: a menu bar, a Dock, windows, a
login screen and about thirty programs, compiled for the G4 and its AltiVec unit.
G4 Linux is an independent project, not affiliated with Apple or Anthropic.
It is built from Gentoo. (Its early codename was Velocity, and the build VM is
still called velocity-forge.)

**This is the source of G4 Linux 27 Tasman: [what's new](release-notes/2027.md).** The newest release
to download is always at [Releases](https://github.com/G4-Linux/G4-Linux/releases/latest), and
[Using G4 Linux](docs/USING.md) says how to install it. (Still on 2026.12?
[Its guide](https://github.com/G4-Linux/G4-Linux/blob/stable/2026.12.5/docs/USING.md) is kept for you.)

## Which Macs

Four models have sent reports, all from 2026.12: the 12-inch PowerBook at 1 GHz (the one G4 Linux is
made on) and at 1.5 GHz, the iBook G4 of 2004, and the Mac mini of 2005. The others have their drivers built
in, but nobody has shown them working yet. [Tell us how yours
goes](https://github.com/G4-Linux/G4-Linux/discussions).

| Machine | Graphics | Notes |
| --- | --- | --- |
| PowerBook G4 12-inch (2003-2005) | NVIDIA GeForce4 420 Go / FX Go5200 (nouveau) | The machine it is made for |
| PowerBook G4 15- and 17-inch aluminium (2003-2005) | ATI Mobility Radeon 9600/9700 (radeon); the first 17-inch has a GeForce4 440 Go (nouveau) | Up to 2 GB of memory |
| iBook G4 (2003-2005) | ATI Radeon 9200/9550 (radeon) | |
| PowerBook G4 Titanium (2001-2002) | ATI Rage 128 on the first (aty128fb), then Radeon Mobility, 7500 and 9000 (radeon) | Rage 128: runs on a Power Mac and a Cube, not tried on a Titanium yet. No Wi-Fi with the original AirPort card |
| iMac G4 (2002-2004) | NVIDIA GeForce2 MX / GeForce4 MX / GeForce FX 5200 (nouveau) | The screen's brightness can't be changed |
| eMac (2002-2005) | NVIDIA GeForce2 MX, or ATI Radeon 7500/9200/9600 (radeon) | The 2004 and 2005 models' own screen: mended, but not tried on one yet |
| Mac mini G4 (2005) | ATI Radeon 9200 (radeon) | If a DVI screen stays dark, the start-up menu has a choice for it; VGA works |
| Power Mac G4 (1999-2004) | Whatever card it has: ATI Rage 128 to Radeon 9800, NVIDIA GeForce2 MX to GeForce4 Ti | Two processors have their own kernel. Rage 128: tried on one with two processors and a large monitor |
| Power Mac G4 Cube (2000) | ATI Rage 128 Pro or the optional Radeon / GeForce2 MX | Rage 128: the desktop runs on one at 1920x1080. No fan: keep it cool |

The original AirPort card, in most G4s from before 2003, has no driver in Linux any more: use Ethernet
or a USB Wi-Fi adapter. A Mac with 128 MB of memory or less needs more first.


[docs/models.md](docs/models.md) has every model, part by part.

The installer and the desktop work out which machine they are on from its
firmware. The screen's size comes from the panel itself, 1024x768 to 1680x1050.

## How it works

The G4 never compiles anything. A Linux VM on an iMac (the *forge*)
builds the kernel and every package for it, assembles them into a live CD
with an installer, and boot-tests it in an emulated G4 (QEMU `mac99`).

```
iMac ── Lima VM "velocity-forge" (Debian 13)
         ├── kernel build   kernel.org GCC 15.3 cross-compiler
         ├── build root     Gentoo ppc stage3 (64-bit time, OpenRC) under qemu-user,
         │                  emulating the G4's 7447A so AltiVec code runs
         ├── distcc helper  native GCC 16 cross-compiler: compile jobs run at full speed
         ├── image + CD     squashfs system + busybox initramfs + GRUB -> g4linux.iso
         └── QEMU mac99     emulated G4 with a PMU, 1.25 GB RAM, boots the CD
```

## What's on it

Everything here is on the CD. The programs without a maker's name are G4 Linux's own, written in C
on GTK for the G4.

| Area | Programs |
| --- | --- |
| Desktop | The menu bar, Dock, Launchpad and Search (`g4-shell`), the window manager (`g4-wm`) with an OpenGL compositor, the login screen and lock screen, four screen savers, the Today panel, nine photographs for the wallpaper, light and dark, and a boot screen on which the G4 fills with colour |
| Settling in | The graphical installer, the Setup Assistant, a welcome film at the first login, the Guide, and Help Improve G4 Linux |
| Shutting down | The boot screen backwards: the G4's colour drains away (`g4-splash-down`), and a warning, or Esc, brings the text console instead |
| Files and disks | Files, Disk Utility, Archive Utility (zip, and old Mac archives such as StuffIt). USB drives mount by themselves: NTFS (ntfs-3g), HFS+, exFAT, FAT and APFS (read-only). Printing through CUPS, without drivers |
| Backups | Backups (`g4-backup`): dated copies of the home folders on a USB or FireWire disk formatted as ext4, each file read back after it's copied, and any of them put back |
| Web and mail | Browser (WebKitGTK 2.52: tabs, an ad and tracker blocker, a Reader, sound and video, post-quantum TLS), Mail, Calendar, Contacts |
| Writing | Text, Notes, Reminders, Stickies, Dictionary, Books |
| Pictures | Photos, Pictures (photographs and PDFs, with Markup), AVIF, HEIC and WebP |
| Cameras | Camera: photos and videos from USB webcams (UVC, and many older kinds) and FireWire cameras (IIDC); a sign in the menu bar while any program has a camera open |
| Scanners | Scan: pages and photos from scanners on the network that need no driver (eSCL, also called AirScan or Mopria), to PDF and JPEG |
| Music and video | Music (your songs, CDs, internet radio), Podcasts, Videos (films and DVDs), Voice Memos; FFmpeg 8 with AltiVec, AV1 (dav1d), mpv and yt-dlp underneath |
| Making things | Lathe, an editor for programs; Terminal; Python 3.14, GCC 16 and QuickJS-ng (`qjs`) |
| Looking after it | System Settings, App Store, Software Update, Passwords, Activity Monitor, System Information, Console, Font Book, Calculator |
| System | Linux 7.3, OpenSSL 4.1 with post-quantum TLS 1.3, curl with HTTP/3 and Encrypted Client Hello, iwd for Wi-Fi, BlueZ for Bluetooth, an nftables firewall, zram swap, signed packages |

More is in the App Store, ready-built: AbiWord, Transmission, WeeChat, Git, Vim, WireGuard, games and others.

## Getting started

Lima (the VM manager) is unpacked into `.tools/lima/`; nothing is installed
system-wide. Homebrew ships no prebuilt Lima/QEMU/Docker for Intel Macs, so
we use Lima's signed release binary. To set it up on a fresh checkout:

```sh
V=2.3.1
curl -fsSLO https://github.com/lima-vm/lima/releases/download/v$V/lima-$V-Darwin-x86_64.tar.gz
curl -fsSLO https://github.com/lima-vm/lima/releases/download/v$V/SHA256SUMS
grep " lima-$V-Darwin-x86_64.tar.gz\$" SHA256SUMS | shasum -a 256 -c -
mkdir -p .tools/lima && tar -xzf lima-$V-Darwin-x86_64.tar.gz -C .tools/lima
```

Then:

```sh
bin/forge up                   # create/start the build VM (first run: ~3 min)
bin/forge kernel               # the kernel for G4s with one processor -> out/kernel/<version>/
bin/forge kernel --flavour smp # and for Power Macs with two (an image needs both)
bin/forge buildroot            # the Gentoo PowerPC build root, once
bin/forge distcc               # the cross-compiling helper, once
bin/forge overlay              # pack G4 Linux's own sources for its packages
bin/forge build                # every package, in stages (hours under emulation)
bin/forge image                # assemble the system      -> root.sfs
bin/forge iso                  # make the boot CD         -> out/g4linux.iso
bin/forge qemu-cd --check      # boot the CD unattended, with screenshots in out/screens/
bin/forge qemu-cd              # boot it interactively: watch at vnc://localhost:5901
```

## Installing what you built

Burn `out/g4linux.iso` to a CD-R or DVD-R (in Terminal, `hdiutil burn out/g4linux.iso` asks for a blank
disc and checks it after writing), put it in the G4 and hold **C** as it chimes. G4 Linux starts from
the disc, and **Install G4 Linux** in its Dock asks which disk to use: all of it, or the free space
beside Mac OS X. Nothing changes until you confirm. At the first start the Setup Assistant asks for your
country, keyboard, Wi-Fi and account.

The start-up menu also has a text installer, with no desktop, and choices for a screen that goes
wrong. [Using G4 Linux](docs/USING.md#starting) says more.

The image has to fit a 700 MB CD-R: `forge/iso.sh` refuses one that doesn't (`G4_ALLOW_DVD=1` lets a
bigger build of your own through).

### From a USB stick instead of a CD

The same ISO starts from a USB stick of 1 GB or more (it erases the stick).
On the iMac, with the stick plugged in (`diskN` is the stick in `diskutil list`;
if it asks to let Terminal use removable volumes, allow it):

```sh
diskutil list
diskutil unmountDisk /dev/diskN
sudo dd if=out/g4linux.iso of=/dev/rdiskN bs=4m
```

Plug the stick into the G4, hold **⌘⌥OF** as it chimes, and at Open
Firmware's prompt type `boot ud:,\\:tbxi`. The same menu appears, though it can
take a few minutes, and the installer leaves the stick alone (the kernel has USB
storage built in for this). Some G4s need
[another way](docs/USING.md#if-the-usb-stick-doesnt-start), and some need a disc.

If the Mac doesn't start G4 Linux by itself, hold **Option** as it chimes
and pick the disk. The installer says so when it couldn't set this up for you.

### Trying a new build on an installed G4

```sh
bin/forge serve           # on the iMac: shares the built packages on port 8080
g4-get --update           # on the G4, on the same network: brings it up to date from there
```

It installs ready-built packages; nothing compiles on the G4 (`--pretend` shows what it would do).

## Software Update

Each release on GitHub carries the CD and every package in it, ready-built for
the G4 and signed with G4 Linux's release key (fingerprint
`791F FE9B CB8C 8890 542A A352 8A4F BFA9 62F6 DEBC`), plus the package
settings they were built with. On an installed Mac, **System Settings ▸ Software Update**
(`g4-update`) installs a newer release's packages: it checks the signatures, never compiles
anything, and keeps the running kernel beside a new one.

A new year's release (28 after 27) is downloaded as the Mac runs and installed at a restart, with the
system before it kept for 14 days. 27 itself is a new install: 2026.12 isn't updated to it, by Software
Update or by the CD. `forge/update-policy.conf` says which versions may take which release.

## Editions and releases

`bin/forge image` makes a **personal** edition when the untracked `personal/` folder exists: it adds
fonts and pictures of your own that may not be passed on. `bin/forge image --public` makes the edition
releases carry, and refuses an image that still holds any of them. A release:

```sh
bin/forge image --public && bin/forge iso    # out/g4linux-public.iso
bin/forge run forge/release.sh 2027          # out/release/2027: signed packages, CD, update.json
scripts/publish-release.sh 2027 --hold       # on the Mac: puts it on GitHub, not offered to anyone yet
scripts/publish-release.sh 2027 --go         # once it has been tried on a real Mac
```

G4 Linux 27 is version 2027 underneath, and 27.1 is 2027.1: 2026.12's Software Update compares
versions, and 27 would look older than 2026.

Both editions carry the firmware the AirPort Extreme needs, switched on, so Wi-Fi works from the CD.
It is Broadcom's and isn't free software (`overlay/g4linux/wifi-firmware`).

## Layout

| Path | What |
| --- | --- |
| `apps/` | G4 Linux's own programs, a folder each; also the window manager (`wm`), the login (`dm`) and lock screens, the installer's window and Setup Assistant (`setup`), and the Guide (`guide`) |
| `shell/` | The menu bar, Dock, Launchpad and Search (`g4-shell`), the desktop's effects (`g4-compositor`), the App Store (`g4-store`) and the login window (`g4-login`) |
| `browser/`, `radio/` | g4-browser, with its ad and tracker lists; the internet radio program |
| `certificates/` | Certificates that some websites leave out, for the Browser and other programs, and how the list is made |
| `installer/` | The installer's engine, the live session, Software Update (`g4-update`), the `g4` command, reports, the Wi-Fi firmware |
| `help/` | Help Improve G4 Linux, and the help sessions' agent |
| `languages/` | Every text of G4 Linux's own, and its translations ([docs/languages.md](docs/languages.md)) |
| `branding/` | Artwork and wallpapers, icons, sounds, the GTK theme, system settings |
| `splash/` | The boot screen |
| `mac-look/` | An add-on for 2026.12 only |
| `bin/forge` | Drives the build VM, from the iMac |
| `forge/lima.yaml` | The build VM: Debian 13, 12 CPUs, 24 GB, Apple Virtualization |
| `forge/buildroot.sh`, `forge/portage/` | The Gentoo PowerPC build root, its Portage settings, and our patches to other projects |
| `forge/build.sh`, `forge/build-addons.sh` | Build the package sets in stages, and the App Store's add-ons, logging to `out/logs/` |
| `forge/overlay.sh`, `forge/icons.sh` | Packs our programs' sources for the packages, and makes the icons' archive (`g4-icons-*.tar.xz`, drawn in the VM: under emulation it takes far longer) |
| `forge/image.sh`, `forge/initramfs.sh`, `forge/iso.sh` | System image (personal or public edition), CD start-up program, boot CD |
| `forge/release.sh`, `forge/release-key.sh`, `scripts/publish-release.sh` | Releases: signed packages, the CD, update.json, and putting them on GitHub |
| `forge/update-meta.py`, `forge/update-policy.conf` | What update.json says, and which versions may take a release in place |
| `overlay/` | G4 Linux's Gentoo profile and packages (`g4linux/*`: the sets and our programs) |
| `kernel/kernel.env` | Pinned kernel and compiler versions |
| `kernel/config/*.config` | Kernel config layers on top of upstream `pmac32_defconfig` |
| `kernel/patches/` | Our kernel patches, and APFS for big-endian CPUs |
| `kernel/build.sh` | Fetch, verify, configure, check, build, collect |
| `kernel/check-config.sh` | Fails the build if Kconfig silently dropped any setting we asked for |
| `live/` | The CD's start-up program and GRUB menu |
| `docs/`, `release-notes/` | The user guide, notes on models and measurements, and what each release brought |
| `site/` | The homepage, https://g4linux.com (`site/update.sh`) |
| `video/` | The launch film |
| `rootfs/make-test-image.sh` | Gentoo stage3 (signature-checked) -> ext4 test disk |
| `scripts/qemu-g4.sh`, `scripts/qemu-cd.sh` | Boot the emulated G4 from the test disk or the CD |
| `scripts/perf/` | Measures the desktop and programs on a real G4 ([docs/perf-27.md](docs/perf-27.md)) |
| `scripts/tests/` | Tests: booting and installing, updates, the programs, the browser |
| `out/` | Build outputs (not in git) |
| `personal/` | Fonts and pictures for a personal build that can't be passed on (not in git, never published) |

## Kernel config layers

| File | Purpose |
| --- | --- |
| `00-powerbook6_2.config` | Every G4 Mac: the CPU, nouveau, radeon and aty128fb, b43, the PMU, snd-aoa, CardBus, and removal of drivers for hardware no G4 has |
| `10-lowmem.config` | 1.25 GB mapped directly (kernel at 0x90000000, 2 GB user space), HIGHMEM only for machines with more. GRUB needs our patch to start a kernel there (`forge/portage/patches/sys-boot/grub/`) |
| `20-performance.config` | zram, MGLRU, PSI, lazy preemption, init-system needs |
| `30-net-modern.config` | IPv6, BBR, fq_codel/CAKE, kTLS, WireGuard, nftables, iwd's crypto needs |
| `35-bluetooth.config` | Built-in and USB Bluetooth, as modules: a Mac without it loads none |
| `35-desktops.config` | What only the desktop G4s have, and the cards their owners fitted, as modules |
| `40-media.config` | The live CD (squashfs, overlayfs, loop, ISO 9660) and the file systems of USB drives and DVDs: HFS+, FAT, exFAT, UDF, FUSE for NTFS |
| `42-encrypted-disks.config` | Encrypted disks (LUKS): the cipher cryptsetup uses, as a module |
| `45-cameras.config` | Webcams and other cameras, loaded only when one is plugged in |
| `50-diagnostics.config` | The kernel's log sent over the network, to catch a freeze |
| `90-qemu.config` | Drivers only the emulator needs (as modules) |
| `smp/smp.config` | The second kernel, for Power Macs and Xserves with two processors |
| (module) | APFS: linux-apfs-rw, built with the kernel and patched for big-endian CPUs (`kernel/patches/apfs/`) |

## Thanks

G4 Linux stands on other people's work, and some of it is G4 work in its own right:

- **PowerPC Ports** (MacPorts for PowerPC), by Sergey Fedorov (barracuda156) and
  contributors: https://codeberg.org/macos-powerpc/powerpc-ports. G4 Linux's video speed is
  their AltiVec work: the FFmpeg patches (H.264, HEVC, VP9, AAC, Opus, audio resampling and
  scaling) and the dav1d AV1 kernels are theirs, taken as published with each author kept.
  Their FFmpeg set also carries ports of PowerVLC's patches (github.com/Olsro/powervlc).
- **Gentoo**, whose PowerPC packages and tools build every G4 Linux image.
- **The English dictionaries** that spelling is checked with are kept by Marco A.G. Pinto,
  on the work of Kevin Atkinson, David Bartlett, Brian Kelk, Andrew Brown and many others:
  https://proofingtoolgui.org.
- **Linux, Mesa, WebKitGTK, GTK** and the thousands of upstream projects G4 Linux installs.

## Licence

G4 Linux's own software is free software: you can redistribute it and/or modify it
under the GNU General Public License, version 2 or (at your option) any later version
(SPDX: `GPL-2.0-or-later`; the text of version 2 is in `LICENSE`). Its patches to the
Linux kernel (`kernel/`) are under version 2 only, as the kernel is, and its patches to
other projects follow those projects' licences. Its artwork is under Creative Commons
Attribution-ShareAlike 4.0 (`LICENSE-artwork`), like Gentoo's artwork; the wallpapers'
photographs are their photographers', under the licences listed in
`branding/art/wallpapers/g4/CREDITS.md`. The browser's ad and tracker lists are made
from EasyList and EasyPrivacy by the EasyList authors, under the GNU GPL version 3 or
Creative Commons Attribution-ShareAlike 3.0 (`browser/blocklist/LICENSE`). The certificates in
`certificates/` are from the Common CA Database (CCADB), as Mozilla lists them, under the Community
Data License Agreement, Permissive, version 2.0 (`certificates/LICENSE`). The programs it installs
keep their own licences.

The firmware for Broadcom's Wi-Fi chips, which the CD carries, is Broadcom's and not free software.
Fonts, pictures and system software that can't be passed on are not in this repository or in public
images. G4 Linux is not affiliated with Apple. Mac, PowerBook and iBook are Apple's trademarks; AltiVec
and the other names here belong to their owners.
