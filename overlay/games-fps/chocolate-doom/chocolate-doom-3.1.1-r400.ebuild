# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

# Chocolate Doom's place is taken by Doom (games-fps/doom). This has no files: it's what a Mac
# with Chocolate Doom gets by an ordinary update, and it brings the new one. Then
# installer/migrate.d/2027-16-doom.sh puts Doom in its place and takes this away.
# (Not a "move" in profiles/updates: that only reaches packages that came from this overlay,
# and Chocolate Doom came from Gentoo.) Saved games and settings are people's own: g4-doom
# copies them at its first start, and nothing removes them.

EAPI=8

DESCRIPTION="Chocolate Doom's place is taken by Doom, which this brings"
HOMEPAGE="https://www.chocolate-doom.org"
S="${WORKDIR}"

LICENSE="metapackage"
SLOT="0"
KEYWORDS="~ppc"

RDEPEND="games-fps/doom"
