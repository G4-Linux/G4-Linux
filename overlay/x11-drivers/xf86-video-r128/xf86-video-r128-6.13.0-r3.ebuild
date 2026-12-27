# Copyright 1999-2025 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux revision of Gentoo's xf86-video-r128-6.13.0, built with G4 Linux's patch
# (forge/portage/patches/x11-drivers/xf86-video-r128): without it the driver stops with a
# segmentation fault on every Mac. Nothing chooses it (g4-graphics gives a Rage 128 fbdev):
# it's a trial that the owner of such a Mac starts, with g4-rage128, installed here with the
# small program it measures and checks the drawing with. On other Macs both do nothing.
# The revision is so Software Update installs this build over the plain one.

EAPI=8

inherit flag-o-matic toolchain-funcs xorg-3

DESCRIPTION="ATI Rage128 video driver"
LICENSE+=" GPL-2+"

KEYWORDS="~alpha amd64 ~loong ppc ppc64 ~sparc x86"

DEPEND="
	x11-libs/libX11
	x11-libs/libXext
	x11-libs/libXrender
	x11-libs/libXv
"
RDEPEND="${DEPEND}
	app-shells/bash
	sys-apps/kbd
"

src_configure() {
	# always use C11 semantics
	append-cflags -std=gnu11

	local XORG_CONFIGURE_OPTIONS=(
		--disable-dri
	)
	xorg-3_src_configure
}

src_compile() {
	xorg-3_src_compile
	$(tc-getCC) ${CPPFLAGS} ${CFLAGS} ${LDFLAGS} -o "${T}"/rage128-chip \
		"${FILESDIR}"/rage128-chip.c -lXv -lXrender -lXext -lX11 || die
}

src_install() {
	xorg-3_src_install
	dobin "${FILESDIR}"/g4-rage128
	exeinto /usr/libexec/g4linux
	doexe "${T}"/rage128-chip
}

# A trial's archive from a help session puts the command in /usr/local, where Terminal finds it
# before this one. What is installed here is newer: only this one stays.
pkg_postinst() {
	xorg-3_pkg_postinst
	local kit="${EROOT}"/usr/local/lib/rage128 link="${EROOT}"/usr/local/bin/g4-rage128
	[[ $(readlink "${link}") != ../lib/rage128/g4-rage128 ]] || rm -f "${link}"
	[[ -d ${kit} ]] || return 0
	rm -f "${kit}"/{g4-rage128,rage128-chip,r128_drv.so,libexa.so,fbdev_drv.so}
	rmdir --ignore-fail-on-non-empty "${kit}"
}
