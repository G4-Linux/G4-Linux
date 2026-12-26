# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by run.sh and store-apps.sh. own_group NAME WEIGHT: this shell, and all it starts from then on, get a share of the forge VM's processors
# of their own (100 is one user's). Everything that comes in through one ssh connection shares one group; a weight set on that is set for
# every builder in it. It isn't an error if it can't be done (no systemd, as in isolate.sh's systems): the share is then the one it had.
own_group() {
	local p=$BASHPID n u; n=$(tr -cs 'A-Za-z0-9\n' - <<<"$1")-$BASHPID; u=$(id -u)
	local s=user-$u.slice d=user.slice/user-$u.slice
	sudo -n systemd-run --quiet --collect --scope --slice="$s" --unit="$n" -p CPUWeight="$2" -p IOWeight="$2" \
		sh -c "echo $p > '/sys/fs/cgroup/$d/$n.scope/cgroup.procs'" < /dev/null > /dev/null 2>&1
	[[ $(cut -d: -f3 "/proc/$p/cgroup" 2> /dev/null) = */$n.scope ]]
}
