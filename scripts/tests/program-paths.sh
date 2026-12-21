#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# In the VM: program-paths.sh ROOT [SOURCE]. Every program of ours that the sources name by its full path
# (/usr/libexec/..., /usr/bin/g4-...) is in ROOT, an installed system (the disc's image root). Reads only.
ROOT=${1:?an installed system}; cd "${2:-$(dirname "$0")/../..}" || exit 2; bad=0; n=0
while read -r p; do
	n=$((n + 1)); sudo test -e "$ROOT$p" && continue
	bad=$((bad + 1)); echo "NOT THERE $p: $(grep -rlF --include='*.[ch]' --include='*.sh' --include='g4-*' --include='*.desktop' --include='*.policy' -- "$p" apps shell branding installer splash 2>/dev/null | grep -v /tests/ | tr '\n' ' ')"
done < <(grep -rhoE --exclude-dir=tests '/usr/(libexec/[A-Za-z0-9_./-]*[A-Za-z0-9]|s?bin/g4-[a-z0-9-]*[a-z0-9])' apps shell branding installer splash 2>/dev/null | grep -v 'savers/NAME\|libexec/Xorg$' | sort -u)
echo "$n paths, $bad not there"; [ $bad = 0 ]
