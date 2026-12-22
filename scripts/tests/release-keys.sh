#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Software Update trusts the keys in G4 Linux's keyring and no others: one taken out of it is
# gone at the next update (branding/system/g4-setup). Throwaway keys, in a temporary folder.
#   bin/forge run scripts/tests/release-keys.sh
set -u
S=$(cd "$(dirname "$0")/../.." && pwd); T=$(mktemp -d /var/tmp/release-keys.XXXX); fails=0
trap 'GNUPGHOME=$T/g gpgconf --kill all 2>/dev/null; rm -rf "$T"' EXIT
check() { if eval "$2"; then echo "PASS $1"; else echo "FAIL $1"; fails=$((fails + 1)); fi; }
mkdir -m 700 "$T/g"; mkdir -p "$T/keyring.new"
for k in old new; do GNUPGHOME=$T/g gpg --batch --quiet --passphrase '' --quick-generate-key "$k@example.invalid" ed25519 sign never 2>/dev/null; done
# g4-setup's own lines, with their two places in the temporary folder.
sed -n "/in_root sh -c 'K=/,/' 2>\/dev\/null ||/p" "$S/branding/system/g4-setup" | sed -e "1s/.*in_root sh -c '//" -e "\$s/' 2>.*//" \
  -e "s|/etc/portage/g4linux-gnupg|$T/keyring|; s|/usr/share/g4linux/keys/g4linux-release.gpg|$T/release.gpg|" > "$T/set-up"
[ "$(wc -l < "$T/set-up")" -gt 5 ] || { echo "FAIL g4-setup's lines not found"; exit 1; }
setup() { rm -rf "$T/keyring.new"; mkdir -p "$T/keyring.new"; sh "$T/set-up" > "$T/said" 2>&1; }
trusts() { gpg --homedir "$T/keyring" --batch --with-colons --list-keys 2>/dev/null | grep -c "^pub:u:.*" ; }
has() { gpg --homedir "$T/keyring" --batch --list-keys "$1@example.invalid" >/dev/null 2>&1; }
GNUPGHOME=$T/g gpg --batch --export > "$T/release.gpg"; setup; rc=$?
check "both keys in the keyring are trusted" '[ $rc = 0 ] && has old && has new && [ "$(trusts)" = 2 ]'
GNUPGHOME=$T/g gpg --batch --export new@example.invalid > "$T/release.gpg"; setup
check "one taken out is trusted no longer" '! has old && has new && [ "$(trusts)" = 1 ] && [ ! -e $T/keyring.new ] && [ ! -e $T/keyring.old ]'
echo damaged > "$T/release.gpg"; setup; rc=$?
check "a damaged keyring changes nothing" '[ $rc != 0 ] && has new'
echo "release-keys: $fails failed"; [ $fails = 0 ]
