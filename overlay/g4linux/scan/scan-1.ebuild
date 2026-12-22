# Scan: pages and pictures from a scanner on the network, by eSCL (AirScan, Mopria): plain
# HTTP and XML, with no driver. Scanners are found through Avahi; pages are kept as the
# scanner sent them, in a PDF or as JPEG (g4-scan).
EAPI=8
inherit toolchain-funcs xdg

DESCRIPTION="Scan: G4 Linux's scanning, from network scanners that need no driver"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/scan"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	x11-libs/gtk+:3[X]
	media-libs/libjpeg-turbo
	net-libs/libsoup:3.0
	dev-libs/libxml2:=
"
RDEPEND="${DEPEND}
	net-dns/avahi[dbus]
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
