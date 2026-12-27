# Copyright 1999-2026 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux's Crispy Doom, the engine of the App Store's Doom (games-fps/doom) and Freedoom:
# Gentoo's 7.2 with a PowerPC keyword and Doom alone, without the programs for Heretic, Hexen
# and Strife, whose games G4 Linux can't bring; and with the lighter of two music
# emulators.

EAPI=8

PYTHON_COMPAT=( python3_{12..14} )

inherit autotools prefix python-any-r1

DESCRIPTION="A limit-removing enhanced-resolution Doom source port based on Chocolate Doom"
HOMEPAGE="https://github.com/fabiangreffrath/crispy-doom/"
SRC_URI="https://github.com/fabiangreffrath/crispy-doom/archive/${P}.tar.gz"
S=${WORKDIR}/${PN}-${P}

LICENSE="BSD GPL-2+"
SLOT="0"
KEYWORDS="~ppc"
IUSE="+png +zlib"

DEPEND="
	media-libs/libsdl2[video]
	media-libs/sdl2-mixer[midi]
	media-libs/sdl2-net
	png? ( media-libs/libpng:= )
	zlib? ( virtual/zlib:= )
"
RDEPEND="${DEPEND}"
# ${PYTHON_DEPS} for the manual pages
BDEPEND="${PYTHON_DEPS}"

PATCHES=(
	"${FILESDIR}"/${P}-light-music.patch
)

src_prepare() {
	default
	hprefixify src/d_iwad.c
	eautoreconf
}

src_configure() {
	local myconf=(
		--disable-bash-completion
		--enable-doc
		--disable-fonts
		--disable-icons
		--without-libsamplerate
		$(use_with png libpng)
		--enable-sdl2mixer
		--enable-sdl2net
		--without-fluidsynth
		--disable-truecolor
		$(use_with zlib)
		--disable-zpool
	)

	econf "${myconf[@]}"
}

src_install() {
	local DOCS=() d
	default
	# Doom, its setup and the server for a network game; the games' launchers are games-fps/doom's.
	for d in heretic hexen strife; do
		rm -r "${ED}"/usr/share/doc/crispy-${d} || die
		find "${ED}" -name "*${d}*" -delete || die
	done
	mv "${ED}"/usr/share/doc/crispy-doom/* "${ED}"/usr/share/doc/${PF}/ || die
	rmdir "${ED}"/usr/share/doc/crispy-doom || die
	rm -rf "${ED}"/usr/share/{applications,metainfo,appdata,icons} || die
}
