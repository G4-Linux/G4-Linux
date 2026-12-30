# Windows shares (SMB) in Files: the parts of GVfs that Gentoo's gnome-base/gvfs leaves out
# without USE=samba, alone. The GVfs on the disc is built without, as Samba's libraries are a big
# download for something few Macs need. This has the same source and the same version, and
# packs only what the disc's hasn't: gvfsd-smb (a share), gvfsd-smb-browse (a server's shares),
# what tells gvfsd about them, and their settings schema, which gvfsd-smb doesn't start
# without. They use the private libraries of the GVfs that is installed, so the version is
# always that one's: a new gnome-base/gvfs needs a copy of this beside it.
EAPI=8
inherit gnome2-utils meson

DESCRIPTION="Windows shares (SMB) for Files, through GVfs and Samba's client library"
HOMEPAGE="https://gitlab.gnome.org/GNOME/gvfs"
SRC_URI="mirror://gnome/gvfs/$(ver_cut 1-2)/gvfs-${PV}.tar.xz"
S="${WORKDIR}/gvfs-${PV}"
LICENSE="LGPL-2+"
SLOT="0"
KEYWORDS="ppc"

RDEPEND="
	>=dev-libs/glib-2.83.0:2
	~gnome-base/gvfs-${PV}[-samba(-)]
	>=net-fs/samba-4[client]
"
DEPEND="${RDEPEND}
	>=gnome-base/gsettings-desktop-schemas-3.33.0
"
BDEPEND="
	dev-util/gdbus-codegen
	dev-util/glib-utils
	>=sys-devel/gettext-0.19.8
	virtual/pkgconfig
"

src_configure() {
	local o emesonargs=( -Dsmb=true -Dsystemduserunitdir=no -Dtmpfilesdir=no )
	for o in admin afc afp archive burn cdda dnssd goa google gphoto2 http mtp nfs onedrive sftp \
		udisks2 wsdd bluray fuse gcr gcrypt gudev keyring logind libusb man; do
		emesonargs+=( -D${o}=false )
	done
	meson_src_configure
}

src_install() {
	meson_install
	mv "${ED}" "${T}/all" || die
	local f
	for f in usr/libexec/gvfsd-smb usr/libexec/gvfsd-smb-browse \
		usr/share/gvfs/mounts/smb.mount usr/share/gvfs/mounts/smb-browse.mount \
		usr/share/glib-2.0/schemas/org.gnome.system.smb.gschema.xml; do
		[[ -f ${T}/all/${f} ]] || die "GVfs made no ${f}"
		mkdir -p "${ED}/${f%/*}" || die
		cp -p "${T}/all/${f}" "${ED}/${f}" || die
	done
	dodoc NEWS
}

# gvfsd reads its list of mounts again when it's told to, and what is mounted stays so. Files
# looks for smb.mount itself (apps/files/server.c): nobody has to log out.
pkg_postinst() {
	gnome2_schemas_update
	[[ -n ${ROOT} ]] || pkill -USR1 -x gvfsd
	return 0
}

pkg_postrm() {
	gnome2_schemas_update
	[[ -n ${ROOT} ]] || pkill -USR1 -x gvfsd
	return 0
}
