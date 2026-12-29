# Copyright 1999-2026 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux's copy of Gentoo's quake2-demodata: the free version of Quake II (3.14), with a
# PowerPC keyword and with everything that is in id Software's archive, its agreement among it:
# that allows it to be passed on free of charge and by electronic means, so it's in the App
# Store and never on a disc. Never any other of id Software's games: they are still sold.

EAPI=8

DESCRIPTION="The free version of Quake II (3.14), free to share, not for sale"
HOMEPAGE="https://en.wikipedia.org/wiki/Quake_II"
SRC_URI="mirror://gentoo/q2-314-demo-x86.exe"
S="${WORKDIR}"

LICENSE="quake2-demodata"
SLOT="0"
KEYWORDS="~ppc"
RESTRICT="strip"

RDEPEND="!games-fps/quake2-data"
BDEPEND="app-arch/unzip"

QA_PREBUILT="*"

src_unpack() {
	# (A program for Windows that unpacks itself: unzip says so with a 1, and unpacks it.)
	unzip -qo "${DISTDIR}/${A}"
	[[ $? -le 1 && -f Install/Data/baseq2/pak0.pak && -f Install/Data/DOCS/license.txt ]] || die "not the archive it was"
}

src_install() {
	insinto /usr/share/quake2/demo
	doins -r Install/Data/baseq2/.
	dodoc Install/Data/DOCS/*.txt
	rm -r Install/Data/baseq2 || die
	# (The rest of the archive: the agreement, the handbook, the programs for Windows.)
	insinto /usr/share/quake2/as-published
	doins -r .
}
