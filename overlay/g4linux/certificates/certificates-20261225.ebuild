# Certificates of authorities that stand between websites' own certificates and the roots (app-misc/ca-certificates):
# for websites that forget to send theirs. glib-networking looks here for one that's missing in a chain; none of them
# is trusted by itself. The version is the day of the list. A new list is made by certificates/between.py (README.md there)
# and needs nothing else to be built again.
EAPI=8
PYTHON_COMPAT=( python3_{11..14} )
inherit python-any-r1

DESCRIPTION="Certificates of authorities between websites and the roots, for servers that leave them out"
HOMEPAGE="https://www.ccadb.org https://wiki.mozilla.org/CA/Intermediate_Certificates"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/certificates"
LICENSE="CDLA-Permissive-2.0"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

BDEPEND="
	${PYTHON_DEPS}
	dev-util/glib-utils
"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	"${EPYTHON}" between.py resource found || die
	glib-compile-resources --sourcedir=found --target=between.gresource found/between.gresource.xml || die
}

src_install() {
	insinto /usr/share/g4linux/certificates
	doins between.gresource LICENSE
	dodoc README.md
}
