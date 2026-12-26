#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Runs a test in a system of its own inside the forge VM, which other builders share:
#   scripts/tests/isolate.sh [--disks] COMMAND...
# The command gets its own processes (nothing outside can be seen, or reached by pkill), its own
# /tmp, /run and loopback network (so any X display number is free), and its own /etc, /usr and
# /var, written in a scratch folder over the VM's. A system bus and polkit of its own run there,
# so a test may install policies and "restart polkit" without the VM's ever knowing. All of it
# goes when the command ends. Needs sudo without a password, as the forge VM has.
# --disks: for tests that put "sticks" (loop devices on files of their own) in and out. A udisks of its
# own runs there too; what is mounted there stays there, so no other builder's program can keep a stick in
# use, nor this one theirs; none of the VM's own disks can be opened, not even by root; /run/udev is the VM's,
# to be read only. (The network is the VM's then: udev's news of devices comes over it.)
set -u
DISKS="" NET=--net
if [ "${1:-}" != --inside ]; then
	[ "${1:-}" != --disks ] || { shift; DISKS=1 NET=""; }
	S=${G4_ISOLATE_DIR:-$HOME/work/isolate}.$$
	mkdir -p "$S"
	# (sudo keeps no variables: those the tests are given come along by hand)
	V=()
	while IFS= read -r -d '' v; do
		case $v in G4*|FILES_SRC=*|MACARC_SRC=*|CFLAGS_EXTRA=*|ASAN_OPTIONS=*|UBSAN_OPTIONS=*) V+=("$v") ;; esac
	done < <(env -0)
	sudo -n unshare --mount --pid --fork --kill-child --mount-proc --uts --ipc $NET --propagation private \
		bash "$0" --inside "$S" "$(id -u)" "$(id -g)" "$HOME" "$PWD" "$DISKS" env "${V[@]}" "$@"
	r=$?
	# Loop devices a test left on files in there: found by the file, as its path means nothing out here
	[ -z "$DISKS" ] || sudo -n losetup -l -n -O NAME,BACK-MAJ:MIN,BACK-INO | while read -r l m i; do
		[ "$m" = "$(stat -c %Hd:%Ld "$S")" ] && [ -n "$(sudo -n find "$S" -xdev -inum "$i" 2>/dev/null)" ] && sudo -n losetup -d "$l" && echo "isolate: $l was left attached"
	done
	sudo -n rm -rf --one-file-system "$S"
	exit $r
fi
shift
S=$1 MYUID=$2 MYGID=$3 MYHOME=$4 DIR=$5 DISKS=$6; shift 6
if [ -n "$DISKS" ]; then
	# (Everything mounted in the VM was copied in here, and what is on loop devices would keep them in use.)
	awk '$1 ~ /^\/dev\/(loop|dm-|mapper\/)/ && $2 != "/" { print $2 }' /proc/self/mounts | tac | while read -r m; do umount -l "$(printf %b "$m")"; done
	# (-c: or mount takes /dev/dm-1 for its name in /dev/mapper, and shuts only that. Other builders' come and go meanwhile.)
	shut() {
		local i
		for i in 1 2 3; do
			[ -b "$1" ] || return 0
			mount -c --bind "$1" "$1" && mount -c -o remount,bind,nodev "$1" && ! ( : < "$1" ) && return 0
		done
		return 1
	} 2> /dev/null
	for d in /sys/block/*; do
		case $d in */loop*) continue ;; esac
		for n in "$d" "$d/${d##*/}"*; do
			shut "/dev/${n##*/}" || { echo "isolate: /dev/${n##*/} can still be opened; stopped"; exit 1; }
		done
	done
	mkdir -p "$S/udev" && mount --bind /run/udev "$S/udev" && mount -o remount,bind,ro "$S/udev" || exit 1
	mount -t tmpfs -o mode=755 tmpfs /media || exit 1
else ip link set lo up 2>/dev/null; fi
for d in etc usr var; do
	mkdir -p "$S/$d/up" "$S/$d/work"
	mount -t overlay overlay -o "lowerdir=/$d,upperdir=$S/$d/up,workdir=$S/$d/work" "/$d" || exit 1
done
mkdir -p "$S/tmp" && chmod 1777 "$S/tmp" && mount --bind "$S/tmp" /tmp
mount -t tmpfs -o mode=755 tmpfs /run && mkdir -p /run/dbus /run/lock /run/polkit-1/rules.d "/run/user/$MYUID" && chmod 1777 /run/lock && chown "$MYUID:$MYGID" "/run/user/$MYUID"
[ -z "$DISKS" ] || { mkdir -p /run/udev /run/udisks2 && mount --move "$S/udev" /run/udev; } || exit 1
# What the tests ask of the VM's own services, answered here.
mkdir -p /var/log/isolate && chmod 777 /var/log/isolate
cat > /usr/bin/systemctl <<'X'
#!/bin/bash
pid() { cat /run/$1.pid 2>/dev/null; }
up() { [ -n "$(pid $1)" ] && [ -d "/proc/$(pid $1)" ]; }
stop() { up $1 && kill "$(pid $1)"; for _ in $(seq 50); do up $1 || break; sleep .1; done; }
start() { setsid "${@:3}" > /var/log/isolate/$1 2>&1 < /dev/null & echo $! > /run/$1.pid
	for _ in $(seq 100); do dbus-send --system --print-reply --dest=org.freedesktop.DBus / org.freedesktop.DBus.NameHasOwner string:$2 2>/dev/null | grep -q true && return; sleep .1; done; echo "isolate: $1 didn't start" >&2; return 1; }
[ -f /run/disks ] || [ "$*" = "restart polkit" ] || { echo "isolate: systemctl $*: not here" >&2; exit 1; }
case "$*" in
"restart polkit") stop polkit; start polkit org.freedesktop.PolicyKit1 /usr/lib/polkit-1/polkitd --no-debug ;;
"start udisks2") up udisks2 || start udisks2 org.freedesktop.UDisks2 /usr/libexec/udisks2/udisksd ;;
"stop udisks2") stop udisks2 ;;
*) echo "isolate: systemctl $*: not here" >&2; exit 1 ;;
esac
X
[ -z "$DISKS" ] || touch /run/disks
printf '#!/bin/bash\n[ "$1" = -t ] && shift 2\necho "$*" >> /var/log/isolate/logger\n' > /usr/bin/logger
printf '#!/bin/bash\ncat /var/log/isolate/logger 2>/dev/null\n' > /usr/bin/journalctl
chmod 755 /usr/bin/systemctl /usr/bin/logger /usr/bin/journalctl
touch /var/log/isolate/logger; chmod 666 /var/log/isolate/logger
dbus-daemon --system --fork || exit 1
systemctl restart polkit
[ -z "$DISKS" ] || systemctl start udisks2 || exit 1
cd "$DIR" || exit 1
setpriv --reuid "$MYUID" --regid "$MYGID" --init-groups env G4_ISOLATED=1 HOME="$MYHOME" XDG_RUNTIME_DIR="/run/user/$MYUID" "$@"
