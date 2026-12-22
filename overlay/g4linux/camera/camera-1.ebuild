# Camera: photos and short videos from a webcam (Video4Linux) or a FireWire camera (IIDC),
# straight from the kernel: no camera library. Videos are the camera's own JPEG pictures and
# the microphone's sound in a QuickTime film, which a G4 can write as they come (g4-camera).
EAPI=8
inherit toolchain-funcs xdg

DESCRIPTION="Camera: G4 Linux's photos and short videos from a webcam"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/camera"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	x11-libs/gtk+:3[X]
	media-libs/libjpeg-turbo
	media-libs/gstreamer:1.0
	x11-libs/libX11
	x11-libs/libXext
"
# (alsasrc, audioconvert and appsrc are gst-plugins-base's; qtmux is gst-plugins-good's.)
RDEPEND="${DEPEND}
	media-libs/gst-plugins-base:1.0[alsa]
	media-libs/gst-plugins-good:1.0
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
