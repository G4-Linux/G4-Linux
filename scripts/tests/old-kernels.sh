#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# What an update leaves of an older kernel goes: its modules' folder and its line in GRUB's menu; the running kernel's,
# every kernel's that is in /boot, and an owner's own stay. The real g4-setup's old_kernels, on folders.
#   scripts/tests/old-kernels.sh [TREE]      (default: this one)
cd "${1:-$(dirname "$0")/../..}" || exit 2
T=$(mktemp -d /var/tmp/old-kernels.XXXXXX); fail=0; trap 'rm -r "${T:?}"' EXIT
ok() { if [ "$2" = "$3" ]; then echo "   ok: $1"; else echo "   FAILED: $1: wanted '$3', got '$2'"; fail=1; fi; }
{ sed -n '/^old_kernels() {/,/^}/p' branding/system/g4-setup; cat <<'F'
say() { echo "$*"; }
uname() { echo "$RUNS"; }
in_root() { echo "$*" >> "$R/made"; [ -z "$BROKEN" ]; }
old_kernels
F
} > "$T/run"; grep -q '^old_kernels() {' "$T/run" || { echo "   FAILED: g4-setup has no old_kernels"; exit 1; }
# mac NAME "KERNELS IN /boot" "FOLDERS OF MODULES" "KERNELS IN GRUB'S MENU"
mac() { R=$T/$1; mkdir -p "$R"/{boot/grub,lib/modules}; for k in $2; do echo k > "$R/boot/vmlinux-$k"; done; for k in $3; do mkdir -p "$R/lib/modules/$k/kernel"; echo m > "$R/lib/modules/$k/kernel/a.ko"; done
	for k in $4; do printf '\tlinux\t/boot/vmlinux-%s root=/dev/sda3 ro\n' "$k"; done > "$R/boot/grub/grub.cfg"; }
run() { (export R RUNS=$1 BROKEN=${2:-}; bash "$T/run" 2>&1); }
left() { ls "$R/lib/modules" | tr '\n' ' '; }
made() { cat "$R/made" 2>/dev/null; }
r6=7.3.9-g4linux-r6 r7=7.3.9-g4linux-r7 r8=7.3.9-g4linux-r8 smp=7.3.9-g4linux-smp-r6; G="grub-mkconfig -o /boot/grub/grub.cfg"
mac gone "$r7 $r8" "$r6 $r7 $r8" "$r8 $r7 $r6"; ok "the older kernel is gone: nothing is said" "$(run $r7)" ""; ok "  its folder goes, the others stay" "$(left)" "$r7 $r8 "; ok "  the menu is made again" "$(made)" "$G"
mac right "$r7 $r8" "$r7 $r8" "$r8 $r7"; run $r7; ok "all there: nothing goes" "$(left)" "$r7 $r8 "; ok "  and the menu isn't touched" "$(made)" ""
mac runs "$r8" "$r7 $r8" "$r8"; run $r7; ok "the running kernel's modules stay, though it's gone from /boot" "$(left)" "$r7 $r8 "
mac own "$r8" "7.3.9-g4linux-mine 7.3.9-g4linux-r6fw 6.12.0-gentoo $r8" "$r8 7.3.9-g4linux-mine 6.12.0-gentoo"; run $r8; ok "an owner's own kernels stay" "$(left)" "6.12.0-gentoo 7.3.9-g4linux-mine 7.3.9-g4linux-r6fw $r8 "; ok "  and their lines in the menu" "$(made)" ""
mac smp "$smp" "$r6 $smp" "$smp $r6"; run $smp; ok "two processors: the other flavour's folder goes" "$(left)" "$smp "; ok "  and its line" "$(made)" "$G"
mac away "" "$r7 $r8" "$r8 $r7"; run $r8; ok "/boot isn't there: nothing goes" "$(left)" "$r7 $r8 "; ok "  and the menu isn't touched" "$(made)" ""
for t in g4-start-kit g4-trial; do mac $t "$r8" "$r7 $r8" "$r8 $r7"; mkdir "$R/boot/$t"; run $r8; ok "a kernel is on trial ($t): nothing goes, and the menu isn't touched" "$(left)$(made)" "$r7 $r8 "; done
mac broken "$r8" "$r8" "$r8 $r7"; ok "GRUB's program fails: it's said, and the update goes on" "$(run $r8 1)" "(GRUB's menu could not be made again)"
mac link "$r8" "$r8" "$r8"; mkdir "$R/elsewhere"; ln -s "$R/elsewhere" "$R/lib/modules/$r6"; run $r8; ok "a link instead of a folder stays, and what it leads to" "$(left)$(ls -d "$R/elsewhere" | wc -l | tr -d ' ')" "$r6 $r8 1"
exit $fail
