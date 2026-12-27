# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

# Doom in the App Store: its launcher (apps/doom), which goes straight into the first episode
# and finds the games that somebody has of their own; Crispy Doom plays them.

EAPI=8

inherit toolchain-funcs xdg

DESCRIPTION="Doom: the first episode, ready to play, and a place for your own Doom games"
HOMEPAGE="https://github.com/fabiangreffrath/crispy-doom"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/doom"

LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="~ppc"
RESTRICT="fetch mirror"

DEPEND="x11-libs/gtk+:3[X]"
RDEPEND="${DEPEND}
	games-fps/crispy-doom
	games-fps/doom-data
	virtual/opengl
"
BDEPEND="virtual/pkgconfig"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	emake CC="$(tc-getCC)" PKG_CONFIG="$(tc-getPKG_CONFIG)"
}

src_install() {
	emake DESTDIR="${D}" PREFIX=/usr install
}
