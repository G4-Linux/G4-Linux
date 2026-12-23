# Benchmark: how fast this Mac is, and whether a change made it faster (g4-bench, in Terminal).
# The processor with and without AltiVec, memory, the C library, the kernel and the disk (a file
# of its own, taken away afterwards; never a device): 49 tests in about a minute, or all of them
# in about 13. It keeps a run in one file, and tells a real difference between two from chance.
# Nothing is sent anywhere, and nothing runs when it isn't asked to. It needs the C library only.
EAPI=8
inherit toolchain-funcs

DESCRIPTION="Benchmark: how fast this Mac is, and whether a change made it faster"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/benchmark"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	emake CC="$(tc-getCC)"
}

src_install() {
	emake DESTDIR="${D}" PREFIX=/usr install
}
