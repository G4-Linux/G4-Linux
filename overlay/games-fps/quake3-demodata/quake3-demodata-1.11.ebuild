# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

# The free version of Quake III Arena (the demo, 1.11): everything that is in id Software's
# archive, its agreement among it (Help/Q3A_EULA.txt): that allows copies to be passed on free
# of charge as long as it accompanies them. The game's files aren't changed. The archive's own
# engine is for x86 and old: ioquake3 plays it here. Never any other of id Software's games:
# they are still sold.

EAPI=8

MY_F="linuxq3ademo-1.11-6.x86.gz.sh"
DESCRIPTION="The free version of Quake III Arena (the demo, 1.11), free to share, not for sale"
HOMEPAGE="https://en.wikipedia.org/wiki/Quake_III_Arena"
SRC_URI="https://ftp.gamers.org/pub/idgames/idstuff/quake3/linux/${MY_F}"
S="${WORKDIR}"

LICENSE="Q3AEULA-20000111"
SLOT="0"
KEYWORDS="~ppc"
RESTRICT="strip"

QA_PREBUILT="*"
# (Its own programs, for x86, aren't run: what they'd need isn't needed.)
REQUIRES_EXCLUDE="*"
PROVIDES_EXCLUDE="*"

src_unpack() {
	# (A shell script with the archive behind it, which begins at this byte.)
	tail -c +5469 "${DISTDIR}/${MY_F}" | tar -xz --no-same-owner || die "not the archive it was"
	[[ -f demoq3/pak0.pk3 && -f Help/Q3A_EULA.txt ]] || die "not the archive it was"
}

src_install() {
	insinto /usr/share/quake3
	doins -r .
	dodoc Help/Q3A_EULA.txt
}
