# Backups: this Mac's home folders (and its settings, if wanted), kept on another disk, day by
# day: g4-backup, the engine (rsync, hard-linked snapshots, every one checked), and g4-backups,
# the app. A disk plugged in starts it (udev), and an hourly look says whether one is due (cron).
EAPI=8
inherit tmpfiles toolchain-funcs udev xdg

DESCRIPTION="Backups: dated, checked copies of the home folders on another disk"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/backups"
LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	>=dev-libs/glib-2.70:2
	x11-libs/gtk+:3[X]
	x11-libs/libX11
"
RDEPEND="${DEPEND}
	net-misc/rsync[acl,xattr]
	sys-auth/polkit
	sys-process/cronie
	virtual/udev
	media-fonts/inter
"
BDEPEND="virtual/pkgconfig"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	emake CC="$(tc-getCC)" PKG_CONFIG="$(tc-getPKG_CONFIG)" all
}

src_install() {
	emake DESTDIR="${D}" PREFIX=/usr install
}

pkg_postinst() {
	tmpfiles_process g4-backup.conf
	udev_reload
	xdg_pkg_postinst
}

pkg_postrm() {
	udev_reload
	xdg_pkg_postrm
}
