# Lathe: G4 Linux's code editor. A folder's files, tabs and two editors side by side, a
# terminal, builds with their errors marked, git (when dev-vcs/git is installed) and language
# servers (off unless one is installed and chosen).
EAPI=8
inherit toolchain-funcs xdg

DESCRIPTION="Lathe: G4 Linux's code editor, with a terminal, builds and git"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/lathe"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	x11-libs/gtk+:3[X]
	x11-libs/vte:2.91
	dev-libs/libpcre2
	x11-libs/libX11
"
RDEPEND="${DEPEND}
	media-fonts/jetbrains-mono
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
