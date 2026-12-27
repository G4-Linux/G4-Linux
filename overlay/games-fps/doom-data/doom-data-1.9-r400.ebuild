# Copyright 1999-2026 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux's copy of Gentoo's doom-data: the shareware episode, unmodified, with a PowerPC
# keyword and with its licence beside it. Never any other of id Software's games: they are
# still sold.

EAPI=8

DESCRIPTION="Doom's first episode (the shareware version, 1.9), free to share"
HOMEPAGE="https://www.idsoftware.com"
SRC_URI="https://distro.ibiblio.org/pub/linux/distributions/slitaz/sources/packages/d/doom1.wad"
S="${WORKDIR}"

LICENSE="freedist"
SLOT="0"
KEYWORDS="~ppc"

src_unpack() { :; }

src_install() {
	insinto /usr/share/doom
	doins "${DISTDIR}"/doom1.wad
	dodoc "${FILESDIR}"/LICENCE.txt
	# (not packed: it's read by whoever wants to know)
	docompress -x /usr/share/doc/${PF}
}
