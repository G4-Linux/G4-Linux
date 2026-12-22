#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# `g4 remove` says so when something still needs a package, and leaves it chosen; else it removes it. In a private
# namespace, with a stand-in emerge that prints what Portage does: no real package is touched.
#   scripts/tests/g4-remove.sh
set -u
G4=$(cd "$(dirname "$0")/../.." && pwd)/installer/g4
[ -n "${G4_REMOVE_IN:-}" ] || exec unshare -rm env G4_REMOVE_IN=1 bash "$(cd "$(dirname "$0")" && pwd)/$(basename "$0")"
mount -t tmpfs none /var || exit 1      # (this namespace's own: gone when it ends)
mkdir -p /var/{bin,tmp,lib/portage,cache/g4linux} /var/db/pkg/{x-a/kept-1.0,x-a/user-2.0-r1,x-a/loose-1.0}
export TMPDIR=/var/tmp PATH=/var/bin:$PATH
printf 'VERSION: 0\n\nCPV: x-a/kept-1.0\n\nCPV: x-a/loose-1.0\n' > /var/cache/g4linux/Packages
printf 'x-a/kept\nx-a/loose\n' > /var/lib/portage/world
cat > /var/bin/emerge <<'E'
#!/bin/bash
w=/var/lib/portage/world; last=${!#}
case "$*" in
*--deselect*) grep -vxF "$last" $w > $w.new; mv $w.new $w ;;
*--noreplace*) echo "$last" >> $w ;;
*--depclean*kept) printf 'Calculating dependencies... done!\n  x-a/kept-1.0 pulled in by:\n    @selected requires x-a/other\n    x-a/user-2.0-r1 requires >=x-a/kept-0.9\n\n>>> No packages selected for removal by depclean\n' ;;
*--depclean*loose) trap 'echo interrupted; exit 130' INT; sleep .8 & wait $!; rmdir /var/db/pkg/x-a/loose-1.0; echo '>>> Unmerging (1 of 1) x-a/loose-1.0...' ;;
esac
E
# (the checked list of packages, which Software Update keeps)
printf '#!/bin/sh\necho /var/cache/g4linux/Packages\n' > /var/bin/g4-update
chmod +x /var/bin/emerge /var/bin/g4-update
f=0; ok() { if eval "$2"; then echo "PASS  $1"; else echo "FAIL  $1"; sed 's/^/      /' /var/out; f=1; fi; }
for w in "" --watched; do
	mkdir -p /var/db/pkg/x-a/loose-1.0; printf 'x-a/kept\nx-a/loose\n' > /var/lib/portage/world
	bash "$G4" remove $w x-a/kept < /dev/null > /var/out 2>&1; c=$?
	ok "remove $w: one that's needed: fails, and says by what" '[ $c = 1 ] && grep -q "x-a/kept is still needed by .*x-a/user" /var/out && ! grep -q "^Done" /var/out'
	ok "remove $w: ...and is still among those chosen" 'grep -qx x-a/kept /var/lib/portage/world'
	bash "$G4" remove $w x-a/loose < /dev/null > /var/out 2>&1; c=$?
	ok "remove $w: one that isn't: gone" '[ $c = 0 ] && ! [ -e /var/db/pkg/x-a/loose-1.0 ] && grep -q "^Done" /var/out && ! grep -q loose /var/lib/portage/world'
done
mkdir -p /var/db/pkg/x-a/loose-1.0; printf 'x-a/loose\n' > /var/lib/portage/world
(for i in 1 2 3 4 5 6 7 8 9 10; do echo stop; sleep .2; done) 2> /dev/null | bash "$G4" remove --watched x-a/loose > /var/out 2>&1; c=${PIPESTATUS[1]}
ok "remove --watched: asked to stop, it goes on to its end" '[ $c = 0 ] && ! [ -e /var/db/pkg/x-a/loose-1.0 ] && ! grep -q interrupted /var/out'
exit $f
