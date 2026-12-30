# Benchmark: how fast this Mac is, and whether a change made it faster. g4-bench measures (in
# Terminal it does so by itself, and needs the C library only); g4-benchmark is its window.
# The processor with and without AltiVec, memory, the C library, the kernel and the disk (a file
# of its own, taken away afterwards; never a device): 49 tests in about a minute, or all of them
# in about 13. It keeps a run in one file, and tells a real difference between two from chance.
# Nothing runs when it isn't asked to, and nothing is sent: only if the owner presses Send after a
# run, and has it asked for each one, does g4-bench-send (Python) take that result to G4 Linux.
EAPI=8
inherit toolchain-funcs xdg

DESCRIPTION="Benchmark: how fast this Mac is, and whether a change made it faster"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/benchmark"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	>=dev-libs/glib-2.70:2
	x11-libs/gtk+:3[X]
	x11-libs/libX11
	x11-libs/libXcomposite
	x11-libs/libXext
"
RDEPEND="${DEPEND}
	dev-lang/python:*
	media-fonts/inter
"
BDEPEND="virtual/pkgconfig"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	emake CC="$(tc-getCC)" PKG_CONFIG="$(tc-getPKG_CONFIG)" all
}

src_install() {
	emake DESTDIR="${D}" PREFIX=/usr install
}
