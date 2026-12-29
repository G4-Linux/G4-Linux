# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

# Quake III Arena in the App Store: its launcher (apps/quake, built for this game), which goes straight
# into the free version, or into the full game when somebody has put its files in their own
# folder; ioquake3 plays both.

EAPI=8

inherit toolchain-funcs xdg

DESCRIPTION="Quake III Arena: the free version, ready to play, and a place for your own full game"
HOMEPAGE="https://g4linux.com"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/quake"

LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="~ppc"
RESTRICT="fetch mirror"

DEPEND="x11-libs/gtk+:3[X]"
RDEPEND="${DEPEND}
	games-fps/ioquake3
	games-fps/quake3-demodata
	virtual/opengl
"
BDEPEND="virtual/pkgconfig"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	emake GAME=3 CC="$(tc-getCC)" PKG_CONFIG="$(tc-getPKG_CONFIG)"
}

src_install() {
	emake GAME=3 DESTDIR="${D}" PREFIX=/usr install
}
