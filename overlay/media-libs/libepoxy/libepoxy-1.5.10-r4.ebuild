# Copyright 1999-2025 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux revision of Gentoo's libepoxy-1.5.10-r3, unchanged but for this note: linked with
# G4 Linux's setting (forge/portage/env/bind-own-names.conf), so that programs start faster, which
# the patch in forge/portage/patches/media-libs/libepoxy lets through (its own build asks for less).
# The revision is so Software Update installs that build over the plain one. It's
# the next one and no higher, so that Gentoo's own next version or revision, which may
# mend a security hole, comes before it; the setting is for that too. Drop this ebuild then.

EAPI=8

PYTHON_COMPAT=( python3_{10..14} )
PYTHON_REQ_USE='xml(+)'
inherit meson-multilib python-any-r1 virtualx

if [[ ${PV} = 9999* ]]; then
	EGIT_REPO_URI="https://github.com/anholt/${PN}.git"
	inherit git-r3
else
	SRC_URI="https://github.com/anholt/${PN}/archive/${PV}.tar.gz -> ${P}.tar.gz"
	KEYWORDS="~alpha amd64 arm arm64 ~hppa ~loong ~mips ppc ppc64 ~riscv ~s390 ~sparc x86"
fi

DESCRIPTION="Library for handling OpenGL function pointer management"
HOMEPAGE="https://github.com/anholt/libepoxy"

LICENSE="MIT"
SLOT="0"
IUSE="test +X"

RESTRICT="!test? ( test )"

RDEPEND="
	media-libs/libglvnd[X?,${MULTILIB_USEDEP}]
"
DEPEND="${RDEPEND}
	X? (
		x11-base/xorg-proto
		x11-libs/libX11[${MULTILIB_USEDEP}]
	)
"
BDEPEND="${PYTHON_DEPS}
	virtual/pkgconfig
"

PATCHES=(
	"${FILESDIR}"/libepoxy-1.5.10-libopengl-fallback.patch
	"${FILESDIR}"/libepoxy-1.5.10-riscv.patch
)

multilib_src_configure() {
	local emesonargs=(
		-Degl=yes
		-Dglx=$(usex X)
		$(meson_use X x11)
		$(meson_use test tests)
	)
	meson_src_configure
}

multilib_src_test() {
	virtx meson_src_test
}
