#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Stand-ins for g4-update and pkexec, for the launch page's pictures of Software Update only: on Settings' PATH
# (sample-update.sh DIR), they say what g4-update says when nothing is newer (SAMPLE_UPDATE=current), when next
# year's release has been downloaded and checked (central), and while an update installs (updating). They ask
# nobody and change nothing.
set -eu
D=$1; mkdir -p "$D"
cat > "$D/g4-update" <<'SH'
#!/bin/sh
case "${SAMPLE_UPDATE:-current} $*" in
central*) printf '[Status]\nstate=current\nmajor_stage=ready\nmajor_name=G4 Linux 28 Central\nmajor_minutes=60\n' ;;
*--local*) printf '[Status]\nmajor_stage=none\n' ;;
updating*) printf '[Status]\nstate=available\nkind=packages\nshown=27\nrevision=1\nname=G4 Linux 27\n' ;;
*) printf '[Status]\nstate=current\n' ;;
esac
SH
cat > "$D/pkexec" <<'SH'
#!/bin/sh
printf '%s\n' "Updating (sample)" ">>> Emerging binary (14 of 38) g4linux/photos-27.1::g4linux"
exec sleep 60
SH
chmod 755 "$D/g4-update" "$D/pkexec"
echo "sample-update: $D"
