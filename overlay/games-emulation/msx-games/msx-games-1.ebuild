# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

EAPI=8

inherit desktop xdg

DESCRIPTION="Games for the MSX by today's authors, ready to play in openMSX (not for sale)"
# (the App Store names the first one as where they come from: two of the three are RetroWorks')
HOMEPAGE="https://www.retroworks.es
	https://locomalito.com/games/mutants-from-the-deep
	https://github.com/santiontanon/triton
	https://github.com/fjpena/sword-of-ianna-msx2"
# Each from its author's or publisher's own page. They go in exactly as published: never patch,
# rename or repack a ROM (Mutants from the Deep's licence forbids it).
SRC_URI="
	https://github.com/santiontanon/triton/releases/download/v1.2/triton.rom -> msx-triton-1.2.rom
	https://raw.githubusercontent.com/santiontanon/triton/v1.2/LICENSE -> msx-triton-1.2-LICENSE
	https://www.retroworks.es/upload/Mutants%20from%20the%20deep.zip -> msx-mutants-from-the-deep-20210513.zip
	https://www.retroworks.es/php/download.php?file=ianna-msx2-1_2.zip -> msx-ianna-1.2.zip
"
S="${WORKDIR}"

# triton, ianna: Apache-2.0. mutants: CC-BY-NC-ND-4.0 (accepted for this package alone, in the
# profile's package.license).
LICENSE="Apache-2.0 CC-BY-NC-ND-4.0"
SLOT="0"
KEYWORDS="~ppc"

RDEPEND="games-emulation/openmsx"
BDEPEND="app-arch/unzip"

src_unpack() {
	mkdir triton mutants ianna || die
	cp "${DISTDIR}"/msx-triton-1.2.rom triton/triton.rom || die
	cp "${DISTDIR}"/msx-triton-1.2-LICENSE triton/LICENSE || die
	unzip -q "${DISTDIR}"/msx-mutants-from-the-deep-20210513.zip -d mutants || die
	unzip -q "${DISTDIR}"/msx-ianna-1.2.zip -d ianna || die
}

src_install() {
	local folder title rom mapper about
	insinto /usr/share/msx-games
	doins "${FILESDIR}"/games.list
	while IFS='|' read -r folder title rom mapper about; do
		[[ -z ${folder} || ${folder} == "#"* ]] && continue
		[[ -s ${folder}/${rom} && -s ${folder}/LICENSE ]] || die "${title}: no ROM or no licence"
		insinto /usr/share/msx-games/"${folder}"
		doins "${folder}"/*
		newins "${FILESDIR}"/${folder}-CREDITS.txt CREDITS.txt
		# (its tile, as G4 Linux's icon set draws it: g4linux/icons, files/g4/apps.py)
		newicon -s scalable "${FILESDIR}"/${folder}.svg "msx-${folder}.svg"
		make_desktop_entry --eapi9 msx-game -a "${folder}" -n "${title}" -i "msx-${folder}" \
			-d "msx-${folder}" -c "Game;ArcadeGame" -C "${about}"
	done < "${FILESDIR}"/games.list
	dobin "${FILESDIR}"/msx-game
	insinto /usr/share/openmsx/scripts
	doins "${FILESDIR}"/g4_msx_games.tcl
}
