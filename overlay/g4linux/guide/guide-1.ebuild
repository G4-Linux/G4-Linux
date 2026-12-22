# Copyright 2026 G4 Linux
# Distributed under the terms of the GNU General Public License v2

# Guide: G4 Linux's user guide. Its pages (Markdown, drawn in a text view), a search over
# all of them, and the list of them that the menu bar's Help menu and Search read
# (/usr/share/g4linux/guide/topics).
EAPI=8
inherit toolchain-funcs xdg

DESCRIPTION="Guide: how to do things with G4 Linux"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/guide"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	x11-libs/gtk+:3[X]
	x11-libs/libX11
"
RDEPEND="${DEPEND}
	media-fonts/inter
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
