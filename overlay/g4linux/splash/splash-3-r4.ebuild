# splash-3: the new G4, in paua's colours or the accent of whoever logged in last, and the
# release's name under it (a picture made here from os-release and Inter: no font library at boot).
# G4 Linux's boot screen: the G4 fills with colour as the Mac starts.
EAPI=8

inherit toolchain-funcs

DESCRIPTION="G4 Linux's boot screen: the G4 fills with colour as the services start"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/splash"
LICENSE="GPL-2+ CC-BY-SA-4.0"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror test"

BDEPEND="
	media-fonts/inter
	media-libs/freetype
	virtual/pkgconfig
"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	emake CC="$(tc-getCC)" CFLAGS="${CFLAGS}" LDFLAGS="${LDFLAGS}" PKG_CONFIG="$(tc-getPKG_CONFIG)" \
		FONT="${BROOT}/usr/share/fonts/inter/Inter-Regular.ttf" all
}

src_install() {
	emake DESTDIR="${D}" PREFIX="${EPREFIX}/usr" install
	newinitd g4-splash.initd g4-splash
	newinitd g4-splash-down.initd g4-splash-down
	newinitd g4-splash-end.initd g4-splash-end
}
