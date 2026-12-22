# Podcasts: G4 Linux's podcast player. Shows by their feed's address, a list (OPML) or a search
# of gpodder.net's open directory; Up Next, downloads, chapters, and 0.8 to 2 times the speed
# at the same pitch (g4-podcasts).
EAPI=8
inherit toolchain-funcs xdg

DESCRIPTION="Podcasts: G4 Linux's podcast player, with downloads, Up Next, chapters and speeds"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/podcasts"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	dev-db/sqlite:3
	dev-libs/json-glib
	dev-libs/libxml2:=
	media-libs/gstreamer:1.0
	media-libs/libpng:=
	net-libs/libsoup:3.0
	x11-libs/gtk+:3[X]
	x11-libs/libX11
"
# (scaletempo, which changes the speed and not the pitch, is gst-plugins-good's; MP3 and AAC
# are libav's to decode, and souphttpsrc plays an episode as it comes.)
RDEPEND="${DEPEND}
	media-libs/gst-plugins-base:1.0[alsa,ogg,vorbis]
	media-libs/gst-plugins-good:1.0
	media-plugins/gst-plugins-libav:1.0
	media-plugins/gst-plugins-opus:1.0
	media-plugins/gst-plugins-soup:1.0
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
