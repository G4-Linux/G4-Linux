# SPDX-License-Identifier: GPL-2.0-or-later
# Sourced by the tools here: REPO, the folder of the repository they're in. A copy of these tools inside it, as final.py
# makes one in out/, finds the same.
REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
while [ -n "$REPO" ] && [ ! -e "$REPO/.git" ]; do REPO=${REPO%/*}; done
[ -n "$REPO" ] || { echo "${0##*/}: no repository around ${BASH_SOURCE[0]}" >&2; exit 1; }
