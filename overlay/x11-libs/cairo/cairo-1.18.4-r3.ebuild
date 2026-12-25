# Copyright 1999-2026 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux revision of Gentoo's cairo-1.18.4-r1, with
# - twelve safety fixes from cairo 1.18.6, each as upstream published it (files/): fonts are checked
#   more strictly, on the screen and when a document is printed or saved as PDF;
# - G4 Linux's patches (forge/portage/patches/x11-libs/cairo), so that letters aren't cut off at their
#   edges, above all where only a part of a window is drawn again.
# Gentoo has 1.18.6 for testing only so far. It also changes how rectangles are rounded, so compare
# pictures before it's taken; the twelve patches go then.
# A new revision of Gentoo's 1.18.4 doesn't come before this ebuild, for this repository's priority is
# the higher one: so ours is compared with Gentoo's at every update.
# One of cairo's own tests changes from pass to fail with G4 Linux's, record2x-text-transform: its
# reference picture lacks the tips of four letters, which are drawn now. Drawn straight at double
# size, as the test says its reference is made, the text looks as it does with the patches.
# On an X window, text drawn with the operators IN, OUT, DEST_IN or DEST_ATOP can leave a row or a
# column more uncleared than before (cairo's newest source does too). GTK, VTE, Pango, WebKit and G4
# Linux's own programs never draw text that way.
# The revision is so Software Update installs the patched build over the plain one.

EAPI=8

PYTHON_COMPAT=( python3_{11..14} )
inherit flag-o-matic meson-multilib python-any-r1

if [[ ${PV} == *9999* ]]; then
	inherit git-r3
	EGIT_REPO_URI="https://gitlab.freedesktop.org/cairo/cairo.git"
else
	SRC_URI="https://gitlab.freedesktop.org/cairo/cairo/-/archive/${PV}/cairo-${PV}.tar.bz2"
	KEYWORDS="~alpha amd64 arm arm64 ~hppa ~loong ~m68k ~mips ppc ppc64 ~riscv ~s390 ~sparc x86 ~arm64-macos ~x64-macos ~x64-solaris"
fi

DESCRIPTION="A vector graphics library with cross-device output support"
HOMEPAGE="https://www.cairographics.org/ https://gitlab.freedesktop.org/cairo/cairo"
LICENSE="|| ( LGPL-2.1 MPL-1.1 )"
SLOT="0"
IUSE="X aqua debug +glib gtk-doc lzo test"
# Tests need more wiring up like e.g. https://gitlab.freedesktop.org/cairo/cairo/-/blob/master/.gitlab-ci.yml
# any2ppm tests seem to hang for now.
RESTRICT="test !test? ( test )"

RDEPEND="
	>=media-libs/fontconfig-2.13.92[${MULTILIB_USEDEP}]
	>=media-libs/freetype-2.13:2[png,${MULTILIB_USEDEP}]
	>=media-libs/libpng-1.6.10:0=[${MULTILIB_USEDEP}]
	>=virtual/zlib-1.2.8-r1:=[${MULTILIB_USEDEP}]
	>=x11-libs/pixman-0.42.3[${MULTILIB_USEDEP}]
	debug? ( sys-libs/binutils-libs:0=[${MULTILIB_USEDEP}] )
	glib? ( >=dev-libs/glib-2.34.3:2[${MULTILIB_USEDEP}] )
	lzo? ( >=dev-libs/lzo-2.06-r1:2[${MULTILIB_USEDEP}] )
	X? (
		>=x11-libs/libXrender-0.9.8[${MULTILIB_USEDEP}]
		>=x11-libs/libXext-1.3.2[${MULTILIB_USEDEP}]
		>=x11-libs/libX11-1.6.2[${MULTILIB_USEDEP}]
		>=x11-libs/libxcb-1.9.1:=[${MULTILIB_USEDEP}]
	)"
DEPEND="${RDEPEND}
	test? (
		app-text/ghostscript-gpl
		app-text/poppler[cairo]
		gnome-base/librsvg
	)
	X? ( x11-base/xorg-proto )"
BDEPEND="
	${PYTHON_DEPS}
	virtual/pkgconfig
	gtk-doc? ( dev-util/gtk-doc )"

PATCHES=(
	"${FILESDIR}"/${PN}-respect-fontconfig.patch
	"${FILESDIR}"/${P}-01-clip-all-clipped.patch
	"${FILESDIR}"/${P}-02-glyph-size-overflow.patch
	"${FILESDIR}"/${P}-03-scan-converter-jmp-buf.patch
	"${FILESDIR}"/${P}-04-colour-glyph-assert.patch
	"${FILESDIR}"/${P}-05-cff-subrs-offset.patch
	"${FILESDIR}"/${P}-06-cff-fdselect-range.patch
	"${FILESDIR}"/${P}-07-cff-range-checks.patch
	"${FILESDIR}"/${P}-08-cff-dictionary-end.patch
	"${FILESDIR}"/${P}-09-cff-fdselect-bounds.patch
	"${FILESDIR}"/${P}-10-cff-operator-sizes.patch
	"${FILESDIR}"/${P}-11-cff-offset-overflow.patch
	"${FILESDIR}"/${P}-12-type1-charstring-end.patch
)

src_configure() {
	# Upstream build w/ -fno-strict-aliasing but >= GCC 17 makes
	# -Werror=strict-aliasing (set by the user here) effective even with
	# that, so disable both rather than just the error to be safe.
	append-flags $(test-flags-CC -fno-strict-aliasing -Wno-error=strict-aliasing)
	multilib-minimal_src_configure
}

multilib_src_configure() {
	local emesonargs=(
		-Ddwrite=disabled
		-Dfontconfig=enabled
		-Dfreetype=enabled
		-Dpng=enabled
		$(meson_feature aqua quartz)
		$(meson_feature X tee)
		$(meson_feature X xcb)
		$(meson_feature X xlib)
		-Dxlib-xcb=disabled
		-Dzlib=enabled

		# Requires poppler-glib (poppler[cairo]) which isn't available in multilib
		$(meson_native_use_feature test tests)

		$(meson_feature lzo)
		-Dgtk2-utils=disabled

		$(meson_feature glib)
		-Dspectre=disabled # only used for tests
		$(meson_feature debug symbol-lookup)

		$(meson_use gtk-doc gtk_doc)
	)

	meson_src_configure
}

multilib_src_test() {
	multilib_is_native_abi && meson_src_test
}

multilib_src_install_all() {
	einstalldocs

	if use gtk-doc; then
		mkdir -p "${ED}"/usr/share/gtk-doc/cairo || die
		mv "${ED}"/usr/share/gtk-doc/{html/cairo,cairo/html} || die
		rmdir "${ED}"/usr/share/gtk-doc/html || die
	fi
}
