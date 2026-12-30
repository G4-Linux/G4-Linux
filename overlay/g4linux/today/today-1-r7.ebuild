# Today: the Today view (g4-today). A panel that
# slides in from the right under the menu bar: Night Shift and Do Not Disturb, the day
# in a sentence, and widgets for Calendar, Reminders, the weather (MET Norway's free
# forecast) and a World Clock; and a Notifications tab with the day's history, which
# g4-shell keeps. The menu bar's ☰ opens it; the session starts g4-today --daemon so it
# opens at once, asleep meanwhile.
EAPI=8
inherit toolchain-funcs

DESCRIPTION="Today: the day's calendar, weather, reminders and notifications in a panel"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/today"
# (the towns: GeoNames, CC BY 4.0)
LICENSE="GPL-2+ CC-BY-4.0"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

# (the forecast comes over HTTPS: glib-networking; the World Clock's places: the system's
# time zones. Calendar's events and Reminders' lists are read when they're there.)
DEPEND="
	x11-libs/gtk+:3[X]
	x11-libs/libX11
	dev-libs/libical:=
	net-libs/libsoup:3.0
	dev-libs/json-glib
"
RDEPEND="${DEPEND}
	net-libs/glib-networking
	sys-libs/timezone-data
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
