#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Check the assembled system image (forge/image.sh's output) before it goes on
# a CD: every program the dock and menus start, every icon they name, every
# service in a runlevel, the kernels and their modules, G4 Linux's own programs
# and look, that each of its packages is made from these sources, that it holds
# nothing of the machine it was made on, and a public edition nothing it may
# not. Runs inside the forge VM (about three minutes):
#
#   scripts/tests/check-image.sh [IMAGE_ROOT]     default: $WORK/image-root
#
# Prints one line per problem and exits 1 if there were any.
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
. "$ROOT/forge/lib.sh"
IMG="${1:-$WORK/image-root}"
[ -d "$IMG/usr" ] || { echo "no image at $IMG: run bin/forge image" >&2; exit 2; }

problems=0
bad() { echo "PROBLEM: $*"; problems=$((problems + 1)); }
note() { echo "note: $*"; }

# Which of G4 Linux's larger sets this image has (the CD edition lacks some;
# their programs start through g4-run, which offers to fetch them).
has_set() { compgen -G "$IMG/var/db/pkg/g4linux/$1-[0-9]*" >/dev/null; }
missing_sets=""
for s in apps media web; do has_set "$s" || missing_sets="$missing_sets $s"; done
[ -z "$missing_sets" ] || note "this image is without:$missing_sets (their programs are not checked)"

# A command's program, found the way a shell in the image would find it.
have_program() {
  local p="$1" f="" t d i
  case "$p" in
    /*) f="$IMG$p" ;;
    *)  for d in /usr/local/bin /usr/bin /bin /usr/sbin /sbin; do
          if [ -e "$IMG$d/$p" ] || [ -L "$IMG$d/$p" ]; then f="$IMG$d/$p"; break; fi
        done ;;
  esac
  [ -n "$f" ] || return 1
  # Follow links as the image would: an absolute target is inside the image.
  for i in 1 2 3 4 5 6 7 8; do
    [ -L "$f" ] || break
    t=$(readlink "$f")
    case "$t" in /*) f="$IMG$t" ;; *) f="$(dirname "$f")/$t" ;; esac
  done
  [ -x "$f" ]
}

# Every program in a command line that something will start: the first word,
# and the program after "-e" for terminals and after "sudo". "g4-run SET
# COMMAND" is checked as COMMAND when the image has SET.
check_command() {
  local where="$1" cmd="$2" words w next=first
  read -r -a words <<< "$cmd"
  if [ "${words[0]}" = g4-run ]; then
    have_program g4-run || bad "$where runs g4-run, which the image doesn't have"
    has_set "${words[1]}" || return 0
    words=("${words[@]:2}")
  fi
  for w in "${words[@]}"; do
    if [ "$next" = first ] || [ "$next" = run ]; then
      have_program "$w" || bad "$where runs '$w', which the image doesn't have ($cmd)"
      next=""
      [ "$w" = sudo ] && next=run
      continue
    fi
    [ "$w" = "-e" ] && next=run
  done
}

DATA="$IMG/usr/share/g4linux"
EDITION="$(cat "$IMG/etc/g4linux-edition" 2>/dev/null || echo personal)"

# The Dock (the system's and the live CD's), the Programs menu and the
# Applications folder: every command they start, and every icon they name.
for dock in "$DATA/shell/dock.conf" "$DATA/live/dock.conf"; do
  [ -f "$dock" ] || { bad "missing ${dock#$IMG}"; continue; }
  while IFS= read -r cmd; do check_command "the Dock (${dock#$IMG})" "$cmd"; done < <(sed -n 's/^Exec=//p' "$dock")
  while IFS= read -r icon; do
    # (as the shell finds them, shell/g4-shell.c: a path; G4 Linux's Mac, Dock and own
    # pictures, with or without "g4-"; an icon theme's; Launchpad's it draws itself)
    s="${icon#g4-}"
    case "$icon" in /*) [ -f "$IMG$icon" ] ;;
      launchpad) true ;;
      *) for d in mac dock apps; do [ -f "$DATA/icons/$d/$icon.png" ] || [ -f "$DATA/icons/$d/$s.png" ] && break; done ||
         [ -n "$(find "$IMG/usr/share/icons" \( -name "$icon.png" -o -name "$icon.svg" \) -print -quit 2>/dev/null)" ] ;;
    esac || bad "the Dock's icon $icon has no picture"
  done < <(sed -n 's/^Icon=//p' "$dock")
done
[ -f "$DATA/shell/menu.conf" ] || bad "missing /usr/share/g4linux/shell/menu.conf"
while IFS= read -r cmd; do check_command "the Programs menu" "$cmd"; done < <(grep -E '^[^#[].*=' "$DATA/shell/menu.conf" | cut -d= -f2-)
ls "$IMG"/Applications/*.desktop >/dev/null 2>&1 || bad "the Applications folder is empty"
for f in "$IMG"/Applications/*.desktop "$IMG"/Applications/Utilities/*.desktop; do
  [ -f "$f" ] || continue
  [ -x "$f" ] || bad "${f#$IMG} is not executable (the file browser would not run it)"
  check_command "${f#$IMG}" "$(sed -n 's/^Exec=//p' "$f" | sed 's/ %[UFuf]//')"
done


# Services in runlevels point at real init scripts.
for link in "$IMG"/etc/runlevels/*/*; do
  [ -e "$link" ] || [ -L "$link" ] || continue
  t="$(readlink "$link")"
  [ -x "$IMG$t" ] || bad "runlevel $(basename "$(dirname "$link")") has $(basename "$link"), but $t is missing"
done
for svc in g4-splash g4-splash-down g4-splash-end g4-live display-manager g4-desktop-first iwd dhcpcd nftables zram-init dbus elogind cronie; do
  ls "$IMG"/etc/runlevels/*/"$svc" >/dev/null 2>&1 || bad "service $svc is in no runlevel"
done

# The login screen and session: g4-dm, its PAM services, the login window's account.
sudo grep -q 'DISPLAYMANAGER="g4-dm"' "$IMG/etc/conf.d/display-manager" 2>/dev/null || bad "display-manager isn't set to g4-dm"
for f in /etc/pam.d/g4-dm /etc/pam.d/g4-dm-autologin /etc/g4linux/login.conf; do
  [ -e "$IMG$f" ] || bad "missing $f"
done
grep -q '^g4-greeter:' "$IMG/etc/passwd" 2>/dev/null || bad "there's no g4-greeter account for the login window"
sudo grep -qE '^autologin=[^[:space:]]' "$IMG/etc/g4linux/login.conf" 2>/dev/null && bad "the image logs someone in by itself (autologin= in login.conf)"
[ -e "$IMG/usr/bin/wdm" ] && bad "WDM is still on the image"
ls "$IMG"/var/db/pkg/x11-wm/windowmaker-* >/dev/null 2>&1 && bad "Window Maker (WINGs) is still on the image"

# The look, Software Update's key, the browser's post-quantum TLS.
for f in /usr/share/g4linux/welcome-g4.png /usr/share/g4linux/sounds/welcome.wav \
         /usr/share/themes/G4/gtk-3.0/gtk.css /usr/share/icons/G4/index.theme \
         /usr/share/icons/G4-Own/index.theme /usr/share/icons/macOS/index.theme /usr/share/icons/default/index.theme \
         /etc/fonts/conf.d/11-g4-rendering.conf /etc/gnutls/config /usr/share/g4linux/keys/g4linux-release.gpg \
         /lib/firmware/radeon/R300_cp.bin /lib/firmware/rt2870.bin /usr/share/g4linux/models.txt; do
  [ -e "$IMG$f" ] || bad "missing $f"
done
ls "$IMG"/usr/share/g4linux/wallpapers/*.jpg >/dev/null 2>&1 || bad "there are no wallpapers"
sudo test -r "$IMG/etc/portage/g4linux-gnupg/pubring.kbx" || bad "Software Update has no keyring for G4 Linux's signed packages"
ls "$IMG"/etc/portage/g4linux-gnupg/S.* >/dev/null 2>&1 && bad "a gpg-agent's sockets were left in Software Update's keyring"
# The AirPort Extreme's firmware, active on both editions (efc5051: Wi-Fi never came up on
# the public discs while it was switched off).
[ -e "$IMG/lib/firmware/b43/ucode5.fw" ] || bad "no AirPort Extreme firmware in /lib/firmware/b43"
if [ "$EDITION" != personal ]; then
  ls "$IMG"/var/cache/distfiles/g4-personal-* >/dev/null 2>&1 && bad "the public edition holds the personal extras' sources"
  ls "$IMG"/usr/share/fonts/apple-sf >/dev/null 2>&1 && bad "the public edition holds Apple's fonts"
  # Nothing of the personal build's (the build root is one: g4linux/personal brings Apple's
  # wallpapers, icons and fonts; the Mac Look, Apple's fonts and pictures fetched on a Mac).
  for p in g4linux/personal g4linux/mac-look; do
    installed_pvr "$IMG" "$p" >/dev/null && bad "the public edition holds $p"
  done
  for d in usr/share/icons/G4-Mac usr/share/g4linux/icons/mac usr/share/g4linux/icons/models \
           usr/share/fonts/g4-mac-look etc/fonts/conf.d/90-g4-mac-fonts.conf; do
    sudo test -e "$IMG/$d" && bad "the public edition holds /$d (the personal build's)"
  done
  # Every wallpaper is a package's own: none left from the personal build's, which put
  # Apple's in the same folder as G4 Linux's.
  owned="$(sudo cat "$IMG"/var/db/pkg/*/*/CONTENTS 2>/dev/null | awk '$1 == "obj" { print $2 }' | grep '^/usr/share/g4linux/wallpapers/' | sort -u)"
  stray="$( (cd "$IMG" && sudo find usr/share/g4linux/wallpapers -type f 2>/dev/null) | sed 's|^|/|' | sort |
            comm -23 - <(printf '%s\n' "$owned"))"
  [ -z "$stray" ] || bad "the public edition holds wallpapers no package owns (the personal build's?): $(echo $stray | head -c 300)"
fi

# Both kernels (for one processor and for two) with their modules, the kernel build's very
# files (not an older build's of the same name), and no third.
release="$(cat "$ROOT/out/kernel/current/release" 2>/dev/null)"
[ -n "$release" ] || bad "out/kernel/current has no kernel to compare the image's with"
releases=" "
for k in "$ROOT/out/kernel/current" "$ROOT/out/kernel/current-smp"; do
  r="$(cat "$k/release" 2>/dev/null)" || continue
  releases="$releases$r "
  cmp -s "$k/vmlinux" "$IMG/boot/vmlinux-$r" || bad "/boot/vmlinux-$r isn't the kernel in ${k#"$ROOT"/}, or isn't there"
  [ -s "$IMG/lib/modules/$r/modules.dep" ] || bad "kernel $r has no list of its modules (depmod)"
  w="$(python3 - "$k/modules.tar" "$IMG" <<'PY'
import os, sys, tarfile
n, wrong = 0, []
with tarfile.open(sys.argv[1]) as tar:
    for m in tar:
        if not m.isfile() or not m.name.endswith(".ko"): continue
        n += 1
        path = os.path.join(sys.argv[2], m.name)
        same = os.path.isfile(path) and open(path, "rb").read() == tar.extractfile(m).read()
        if not same: wrong.append(os.path.basename(m.name))
if wrong or n < 100: print(f"{len(wrong)} of the kernel build's {n} modules aren't on the image as built: {' '.join(wrong[:5])}")
PY
)" || w="its modules could not be compared (${k#"$ROOT"/}/modules.tar)"
  [ -z "$w" ] || bad "kernel $r: $w"
done
for v in "$IMG"/boot/vmlinux-*; do
  case "$releases" in *" ${v##*/vmlinux-} "*) ;; *) bad "a kernel that isn't this release's: ${v#"$IMG"}" ;; esac
done

# G4 Linux's own packages: each one that the sets here ask for, with every program it
# installed still there, and each made from these sources (by content: check-sources.sh).
for s in system desktop apps web; do
  has_set "$s" || continue
  e="$(ls "$ROOT/overlay/g4linux/$s"/*.ebuild | sort -V | tail -n 1)"
  for p in $(sed -n '/^RDEPEND="/,/^"/p' "$e" | grep -E '^[[:space:]]+(g4linux|sys-kernel)/' ); do
    installed_pvr "$IMG" "$p" >/dev/null || bad "$p, which g4linux/$s asks for, isn't on the image"
  done
done
while IFS= read -r f; do
  [ -x "$IMG$f" ] || bad "$f, a program of ours, is gone from the image (or can't be run)"
done < <(sudo cat "$IMG"/var/db/pkg/g4linux/*/CONTENTS 2>/dev/null | sed -nE 's/^obj ((\/usr)?\/s?bin\/.*) [0-9a-f]{32} [0-9]+$/\1/p')
while IFS= read -r l; do bad "$l"; done < <(bash "$ROOT/scripts/tests/check-sources.sh" "$IMG" 2>&1 | grep -v "^G4 Linux's packages in ")

while IFS= read -r l; do note "the sources name a program that isn't on the image: ${l#NOT THERE }"; done < <(
  bash "$ROOT/scripts/tests/program-paths.sh" "$IMG" "$ROOT" | grep '^NOT THERE')

# GRUB by its own code, whatever its package's record says: without our corrections a real Mac can stop before
# the menu, and no emulated one does.
while IFS= read -r l; do bad "$l"; done < <(python3 -I "$ROOT/scripts/tests/grub-code.py" "$IMG/usr/lib/grub/powerpc-ieee1275" 2>&1)

# The programs that make G4 Linux what it is.
# G4 Linux's own Files, Terminal, Text and Pictures: nothing of XFCE on the image.
xf=$(ls "$IMG/var/db/pkg/xfce-base" "$IMG/var/db/pkg/x11-terms" 2>/dev/null | grep -E "^(thunar|exo|xfconf|libxfce|tumbler|xfce4-terminal)" | tr "\n" " ")
[ -z "$xf" ] || bad "XFCE on the image: $xf"
programs="g4-session g4-install g4-splash g4-get g4-run g4-update g4-wifi-firmware
          g4-shell g4-login g4-welcome fastfetch g4-wm g4-dm startx xterm g4-terminal g4-files g4-text g4-pictures iwctl dhcpcd
          nft sudo grub-install grub-mkconfig parted hformat rsync dialog ntfs-3g udisksctl gcc openssl gpgv
          b43-fwcutter aplay curl localedef g4-lathe g4-guide g4-podcasts g4-backup g4-backups g4-bench g4-benchmark"
files="/etc/skel/.config/gtk-3.0/bookmarks /usr/share/g4linux/words /usr/share/g4linux/certificates/between.gresource"
# GStreamer's list of plugins for new accounts, with every plugin there is in it (forge/image.sh makes it).
if have_program gst-inspect-1.0; then
  l=$(sudo find "$IMG/etc/skel/.cache/gstreamer-1.0" -name 'registry.*.bin' -size +0 2>/dev/null | head -n 1)
  [ -n "$l" ] || bad "/etc/skel has no list of GStreamer's plugins"
  for f in "$IMG"/usr/lib/gstreamer-1.0/*.so; do
    [ -z "$l" ] || sudo grep -qaF "${f#"$IMG"}" "$l" || bad "GStreamer's list of plugins for new accounts lacks ${f##*/}"
  done
fi
# Not part of G4 Linux: a build root that had it before mustn't bring it along.
[ ! -e "$IMG/usr/bin/claude-g4" ] || bad "claude-g4 is on the image"
# Software Update's year's releases in place (docs/park/major-updates.md).
files="$files /usr/libexec/g4linux/g4-major /usr/libexec/g4linux/g4-update-pick /usr/libexec/g4linux/g4-update-needs /usr/libexec/g4linux/g4-update-image /usr/libexec/g4linux/g4-after-packages /usr/libexec/g4linux/g4-index /usr/libexec/g4linux/g4-migrate
       /usr/libexec/g4linux/migrate-lib.sh /etc/init.d/g4-update-boot /etc/runlevels/boot/g4-update-boot
       /etc/grub.d/45_g4linux_update"
# Backups: what starts it when a disk is plugged in, and the folders it keeps its word in.
files="$files /usr/lib/udev/rules.d/72-g4-backup.rules /usr/lib/tmpfiles.d/g4-backup.conf"
if has_set apps; then
  programs="$programs g4-music mpv mupdf qjs"
fi
has_set media && programs="$programs vlc"
if has_set web; then
  programs="$programs g4-browser"
  files="$files /usr/share/g4-browser/start.html /usr/share/g4-browser/filters/lists /usr/share/g4-browser/filters/ContentRuleList-g4-ads"
fi
for p in $programs; do
  have_program "$p" || bad "program $p is missing"
done
for f in $files; do
  # (A link is followed inside the image: /etc/runlevels/boot/g4-update-boot points at
  # /etc/init.d/g4-update-boot, the image's, not this machine's.)
  if [ -L "$IMG$f" ]; then
    t="$(readlink "$IMG$f")"; case "$t" in /*) t="$IMG$t" ;; *) t="$(dirname "$IMG$f")/$t" ;; esac
    [ -e "$t" ] || bad "missing $f (what its link points at)"
  else
    [ -e "$IMG$f" ] || bad "missing $f"
  fi
done

# Backups: its hourly look (cron) is there, only root can change it, and cron can run it. From the disc it does
# nothing: tried here with a disk chosen and a stand-in for the engine, once with the disc's command line for the
# kernel and once with an installed Mac's, where it has to start one.
hourly=/etc/cron.hourly/g4-backup
if ! sudo test -f "$IMG$hourly" || [ "$(sudo stat -c '%U %a' "$IMG$hourly")" != "root 755" ]; then
  bad "Backups' hourly look ($hourly) isn't there, or not root's alone to change and for cron to run"
else
  t="$(mktemp -d)"; printf '#!/bin/sh\n: > "%s/ran"\n' "$t" > "$t/engine"; chmod 755 "$t/engine"; : > "$t/conf"
  sudo cat "$IMG$hourly" | sed "s|/etc/g4linux/backup\.conf|$t/conf|g; s|/proc/cmdline|$t/cmdline|g; s|/usr/bin/g4-backup|$t/engine|g" > "$t/hourly"
  echo "g4linux.live console=tty0 quiet splash" > "$t/cmdline"; sh "$t/hourly"
  [ ! -e "$t/ran" ] || bad "Backups' hourly look ($hourly) would back up from the live disc too"
  rm -f "$t/ran"; echo "root=UUID=1 ro quiet splash" > "$t/cmdline"; sh "$t/hourly"
  [ -e "$t/ran" ] || bad "Backups' hourly look ($hourly) starts nothing on an installed Mac"
  rm -rf "$t"
fi

# Every language and country the Setup Assistant offers has its formats (dates, numbers, money), and
# C.UTF-8, every session's sorting order, is there; and not the whole world's, which came with the
# build root (233 MB: g4-setup makes ours). The image's own locale, emulated, says what there is.
there="$(sudo chroot "$IMG" /usr/bin/env -i PATH=/usr/bin:/bin /usr/bin/locale -a 2>/dev/null)"
for l in C $(grep -ohE '"[a-z]{2}_[A-Z]{2}\.UTF-8"' "$ROOT"/apps/setup/assistant.c "$ROOT"/apps/setup/setup-ui.c | tr -d '"' | sed 's/\..*//' | sort -u); do
  grep -qx "$l.utf8" <<<"$there" || bad "no formats for $l.UTF-8 (g4-setup's LOCALES)"
done
n=$(wc -l <<<"$there"); [ "$n" -lt 60 ] || bad "$n countries' formats are on the image: the build root's own (g4-setup --image makes ours)"

# What the work on the image must not leave behind: stand-ins for the cache tools, logs, root's own
# files, keys and memories of the build machine.
for f in "$IMG"/usr/bin/.*.real; do [ -e "$f" ] && bad "a cache tool is still a stand-in: ${f#"$IMG"}"; done
while IFS= read -r f; do bad "left behind: ${f#"$IMG"}"; done < <(
  sudo find "$IMG"/var/log "$IMG"/root "$IMG"/home "$IMG"/tmp "$IMG"/var/tmp "$IMG"/var/lib/iwd "$IMG"/var/lib/bluetooth \
    "$IMG"/var/lib/dhcpcd "$IMG"/var/lib/seedrng "$IMG"/var/lib/dbus "$IMG"/var/spool/cups "$IMG"/var/spool/mail \
    -xdev -type f -size +0 2>/dev/null
  sudo find "$IMG"/etc/ssh "$IMG"/etc/machine-id "$IMG"/etc/cups/ssl "$IMG"/etc/ssl/private -type f -size +0 \
    \( -name 'ssh_host_*' -o -name machine-id -o -name '*.key' -o -name '*.pem' \) 2>/dev/null)

# Every file belongs to somebody the image knows, none to a number that a person's account gets on the
# Mac (1000 and up: the first account's own group is 1000). Portage runs what's in its repositories as root,
# so there only root may write (Gentoo's tree is its own user's, portage).
while IFS= read -r l; do bad "$l"; done < <(sudo find "$IMG" -xdev -printf '%U %G %m %y /%P\n' | awk -v p="$IMG/etc/passwd" -v g="$IMG/etc/group" '
  BEGIN { while ((getline l < p) > 0) { split(l, f, ":"); user[f[3]] = f[1] }; while ((getline l < g) > 0) { split(l, f, ":"); group[f[3]] = f[1] } }
  { split($5, d, "/"); top = "/" d[2] "/" d[3] (d[4] != "" ? "/" d[4] : "") (d[5] != "" ? "/" d[5] : "") }
  !($1 in user) || !($2 in group) || ($1 >= 1000 && $1 < 65534) || ($2 >= 1000 && $2 < 65534) { n[top " belong to user " $1 ", group " $2 ", numbers of the build machine"]++; next }
  $5 ~ /^\/var\/db\/repos\// && $4 != "l" && (($2 != 0 && substr($3, length($3) - 1, 1) ~ /[2367]/ && $2 != 250) || substr($3, length($3), 1) ~ /[2367]/) { n[top " can be written by others than root"]++ }
  END { for (k in n) print n[k] " file(s) of " k }' | sort)

# Nothing in it says who made it or where: no user, home folder or name of the build machine, no name of
# its person, no link to a session, no private key (image-names.py: every file but Gentoo's own tree, and what
# is packed in it). The names are asked of this machine, so that none is written here; only the project's
# address may be there, today's.
me="$(id -un)"; project="$(sed -nE 's|^BUG_REPORT_URL="https://github.com/([^/"]+/[^/"]+).*|\1|p' "$ROOT/branding/system/os-release")"
[ -n "$project" ] || bad "branding/system/os-release has no address at GitHub (BUG_REPORT_URL)"
while IFS= read -r l; do bad "$l"; done < <(
  sudo python3 -I "$ROOT/scripts/tests/image-names.py" "$IMG" "$me" "$(hostname -s | sed 's/^lima-//')" \
    "$(getent passwd "$me" | cut -d: -f5 | cut -d, -f1)" "$project" 2>&1 || echo "the search for names came to no end")

# OpenRC's list of services, ready made (forge/image.sh). One that's older than a service's script or its
# settings is made again at every start from the disc, before anything is on the screen.
list="$IMG/var/cache/rc/deptree"
if ! grep -qs "_service='g4-splash'" "$list"; then
  bad "no ready-made list of services (/var/cache/rc/deptree)"
else
  late="$(find "$IMG/etc/init.d" "$IMG/etc/conf.d" "$IMG/etc/rc.conf" -newer "$list" -printf ' /%P' -quit)"
  [ -z "$late" ] || bad "the list of services is older than what it's made from:$late"
fi

size=$(sudo du -sm "$IMG" | cut -f1)
echo "image: ${size} MB uncompressed, kernel $release, $problems problem(s)"
[ "$problems" -eq 0 ]
