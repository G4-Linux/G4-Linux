#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Runs a test in a system of its own inside the forge VM, which other builders share:
#   scripts/tests/isolate.sh COMMAND...
# The command gets its own processes (nothing outside can be seen, or reached by pkill), its own
# /tmp, /run and loopback network (so any X display number is free), and its own /etc, /usr and
# /var, written in a scratch folder over the VM's. A system bus and polkit of its own run there,
# so a test may install policies and "restart polkit" without the VM's ever knowing. All of it
# goes when the command ends. Needs sudo without a password, as the forge VM has.
set -u
if [ "${1:-}" != --inside ]; then
	S=${G4_ISOLATE_DIR:-$HOME/work/isolate}.$$
	mkdir -p "$S"
	# (sudo keeps no variables: those the tests are given come along by hand)
	V=()
	while IFS= read -r -d '' v; do
		case $v in G4*|FILES_SRC=*|MACARC_SRC=*|CFLAGS_EXTRA=*|ASAN_OPTIONS=*|UBSAN_OPTIONS=*) V+=("$v") ;; esac
	done < <(env -0)
	sudo -n unshare --mount --pid --fork --kill-child --mount-proc --uts --ipc --net --propagation private \
		bash "$0" --inside "$S" "$(id -u)" "$(id -g)" "$HOME" "$PWD" env "${V[@]}" "$@"
	r=$?
	sudo -n rm -rf --one-file-system "$S"
	exit $r
fi
shift
S=$1 MYUID=$2 MYGID=$3 MYHOME=$4 DIR=$5; shift 5
ip link set lo up 2>/dev/null
for d in etc usr var; do
	mkdir -p "$S/$d/up" "$S/$d/work"
	mount -t overlay overlay -o "lowerdir=/$d,upperdir=$S/$d/up,workdir=$S/$d/work" "/$d" || exit 1
done
mkdir -p "$S/tmp" && chmod 1777 "$S/tmp" && mount --bind "$S/tmp" /tmp
mount -t tmpfs tmpfs /run && mkdir -p /run/dbus /run/lock /run/polkit-1/rules.d "/run/user/$MYUID" && chown "$MYUID:$MYGID" "/run/user/$MYUID"
# What the tests ask of the VM's own services, answered here.
mkdir -p /var/log/isolate && chmod 777 /var/log/isolate
cat > /usr/bin/systemctl <<'X'
#!/bin/bash
[ "$*" = "restart polkit" ] || { echo "isolate: systemctl $*: not here" >&2; exit 1; }
[ -f /run/polkit.pid ] && kill "$(cat /run/polkit.pid)" 2>/dev/null && sleep .3
setsid /usr/lib/polkit-1/polkitd --no-debug > /var/log/isolate/polkit 2>&1 < /dev/null &
echo $! > /run/polkit.pid
X
printf '#!/bin/bash\n[ "$1" = -t ] && shift 2\necho "$*" >> /var/log/isolate/logger\n' > /usr/bin/logger
printf '#!/bin/bash\ncat /var/log/isolate/logger 2>/dev/null\n' > /usr/bin/journalctl
chmod 755 /usr/bin/systemctl /usr/bin/logger /usr/bin/journalctl
touch /var/log/isolate/logger; chmod 666 /var/log/isolate/logger
dbus-daemon --system --fork || exit 1
systemctl restart polkit
cd "$DIR" || exit 1
setpriv --reuid "$MYUID" --regid "$MYGID" --init-groups env G4_ISOLATED=1 HOME="$MYHOME" XDG_RUNTIME_DIR="/run/user/$MYUID" "$@"
