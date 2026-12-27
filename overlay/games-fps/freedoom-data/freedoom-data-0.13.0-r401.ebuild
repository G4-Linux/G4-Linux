# Copyright 1999-2026 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux's Freedoom: the released WAD files as Freedoom publishes them, not built again
# from source (Gentoo's builds them with deutex, which Gentoo masks on big-endian; WAD files
# are little-endian by design and Crispy Doom reads them right on PowerPC). With Doom
# (games-fps/doom), which plays it, so the App Store's Freedoom plays at once.

EAPI=8

inherit xdg

DESCRIPTION="Freedoom: a complete, free game for Doom engines (both phases)"
HOMEPAGE="https://freedoom.github.io/"
SRC_URI="https://github.com/freedoom/freedoom/releases/download/v${PV}/freedoom-${PV}.zip"
S="${WORKDIR}/freedoom-${PV}"

LICENSE="BSD"
SLOT="0"
KEYWORDS="~ppc"

RDEPEND="games-fps/doom"
BDEPEND="app-arch/unzip"

src_install() {
	insinto /usr/share/doom
	doins freedoom1.wad freedoom2.wad
	# (the icon and the program are Doom's)
	insinto /usr/share/applications
	doins "${FILESDIR}"/g4-freedoom.desktop
	dodoc CREDITS.txt CREDITS-MUSIC.txt README.html freedoom-manual-en.pdf
}
