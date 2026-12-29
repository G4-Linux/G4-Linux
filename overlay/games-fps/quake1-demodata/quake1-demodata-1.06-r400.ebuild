# Copyright 1999-2026 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux's copy of Gentoo's quake1-demodata: Quake's first episode (the shareware version,
# 1.06), with a PowerPC keyword and with everything that is in id Software's archive, its
# agreement among it: that allows it to be passed on free of charge, compressed, and as a
# whole. Never any other of id Software's games: they are still sold.

EAPI=8

DESCRIPTION="Quake's first episode (the shareware version, 1.06), free to share, not for sale"
HOMEPAGE="https://en.wikipedia.org/wiki/Quake_(video_game)"
SRC_URI="mirror://gentoo/quake106.zip"
S="${WORKDIR}"

LICENSE="quake1-demodata"
SLOT="0"
KEYWORDS="~ppc"
IUSE="symlink"
RESTRICT="strip"

RDEPEND="!games-fps/quake1-data"
BDEPEND="
	app-arch/lha
	app-arch/unzip
"

QA_PREBUILT="*"

src_unpack() {
	unpack ${A}
	mkdir whole original || die
	mv resource.1 resource.x || die
	cd whole || die
	lha xfq ../resource.x || die "lha failed"
	cd .. || die
	mv resource.x original/resource.1 || die
	[[ -f whole/ID1/PAK0.PAK && -f whole/SLICNSE.TXT ]] || die "not the archive it was"
}

src_install() {
	insinto /usr/share/quake1/demo
	doins -r whole/ID1/.
	rm -r whole/ID1 || die
	# (The rest of the archive: the agreement, the instructions, the programs for DOS.)
	insinto /usr/share/quake1/as-published
	doins -r whole/. install.bat deice.exe resource.dat
	use symlink && dosym demo /usr/share/quake1/id1
	dodoc whole/*.TXT
}
