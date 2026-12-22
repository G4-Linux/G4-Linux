# The words for spell checking in Mail, Notes, Stickies, Reminders, Calendar and Contacts: Hunspell's English dictionaries
# (app-dicts/myspell-en) written out as one packed list that the apps map, 1.3 MB, and New Zealand's words. The file is the
# same on every machine (its numbers are written byte by byte), and its credits and licence go with it.
EAPI=8
inherit toolchain-funcs

DESCRIPTION="English words for spell checking in G4 Linux's apps"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/words"
LICENSE="LGPL-3+ GPL-2+"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="
	dev-libs/glib:2
	app-dicts/myspell-en
"
BDEPEND="virtual/pkgconfig"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_compile() {
	emake CC="$(tc-getCC)" PKG_CONFIG="$(tc-getPKG_CONFIG)" DICT="${ESYSROOT}/usr/share/hunspell" words words-credits.txt
}

src_install() {
	emake DESTDIR="${D}" PREFIX=/usr DICT="${ESYSROOT}/usr/share/hunspell" install
}
