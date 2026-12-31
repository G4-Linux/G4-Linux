# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

# SheepShaver, a Power Macintosh in a window (Mac OS 7.5.2 to 9.0.4), for the App Store. By
# Christian Bauer and Marc Hellwig, as it's kept up today, from its development tree of 26
# December 2026: SDL 2 for the picture and the sound, GTK 3 for its settings.
#
# It could run Mac OS's code on a G4's processor itself (--enable-ppc-emulator=no). That way
# brings its own threads, from before glibc had the ones of today, which SDL and GTK can't live
# with. So it's built with its emulated processor, which is a good deal slower.
#
# It needs a ROM file from a Power Macintosh of the owner's, and Apple's system software.
# Neither is in here, and neither ever may be.

EAPI=8

inherit autotools desktop toolchain-funcs xdg

COMMIT="1087827042c35d83b0098dd44c6bb04d92791519"
DESCRIPTION="A Power Macintosh emulator (needs a ROM file of your own)"
HOMEPAGE="https://github.com/kanjitalk755/macemu https://sheepshaver.cebix.net/"
SRC_URI="https://github.com/kanjitalk755/macemu/archive/${COMMIT}.tar.gz -> macemu-${PV#*_p}.tar.gz"
S="${WORKDIR}/macemu-${COMMIT}/SheepShaver/src/Unix"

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
		--enable-ppc-emulator=yes \
		--disable-jit \
		--enable-sdl-video \
		--enable-sdl-audio \
		--with-gtk=gtk3 \
		--disable-xf86-dga \
		--disable-xf86-vidmode \
		--disable-fbdev-dga \
		--without-esd \
		--without-mon \
		--without-vdeplug
}

src_install() {
	emake DESTDIR="${D}" install
	# (its own icon, the 256-point picture out of src/MacOSX/SheepShaver.icns)
	newicon -s 256 "${FILESDIR}"/sheepshaver-256.png sheepshaver.png
	make_desktop_entry SheepShaver SheepShaver sheepshaver "Utility;Emulator"
	dodoc ../../NEWS
}
