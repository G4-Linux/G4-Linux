# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

# Basilisk II, a Macintosh with a 68k processor in a window (System 6 to Mac OS 8.1), for the
# App Store. Christian Bauer's program as it's kept up today, from its development tree of 26
# December 2026: SDL 2 for the picture and the sound, GTK 3 for its settings. It has no faster
# way to run 68k code on a PowerPC than its interpreter.
#
# It needs a ROM file from a Macintosh of the owner's, and Apple's system software. Neither is
# in here, and neither ever may be.

EAPI=8

inherit autotools toolchain-funcs xdg

COMMIT="1087827042c35d83b0098dd44c6bb04d92791519"
DESCRIPTION="A 68k Macintosh emulator (needs a ROM file of your own)"
HOMEPAGE="https://github.com/kanjitalk755/macemu https://basilisk.cebix.net/"
SRC_URI="https://github.com/kanjitalk755/macemu/archive/${COMMIT}.tar.gz -> macemu-${PV#*_p}.tar.gz"
S="${WORKDIR}/macemu-${COMMIT}/BasiliskII/src/Unix"

# (The network of its own, slirp, is under BSD licences without the advertising clause.)
LICENSE="GPL-2+ BSD BSD-2"
SLOT="0"
KEYWORDS="~ppc"

DEPEND="
	dev-libs/glib:2
	media-libs/libsdl2[sound,video,X]
	x11-libs/gtk+:3[X]
	x11-libs/libX11
"
RDEPEND="${DEPEND}"
BDEPEND="virtual/pkgconfig"

src_prepare() {
	default
	# (its own autogen.sh, without starting configure)
	eaclocal -I m4
	eautoheader
	eautoconf
}

src_configure() {
	tc-export CC CXX
	econf \
		--enable-sdl-video \
		--enable-sdl-audio \
		--with-gtk=gtk3 \
		--disable-jit-compiler \
		--disable-xf86-dga \
		--disable-xf86-vidmode \
		--disable-fbdev-dga \
		--without-esd \
		--without-mon \
		--without-vdeplug
}

src_install() {
	emake DESTDIR="${D}" install
	dodoc ../../{ChangeLog,README,TECH}
}
