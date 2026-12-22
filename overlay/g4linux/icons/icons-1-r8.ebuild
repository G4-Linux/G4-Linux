# icons-1-r8: G4 Linux's own icon set (files/g4), in place of WhiteSur's apps, folders, Trash, file types,
#             devices and alerts, and of the pictures r4 and r5 drew: flat, one real object each. Files, the
#             folders and the Trash in Settings' eight accents; our apps in their shades for Tint app icons.
#             (And Apple's logo in preferences-desktop-icons, which r3 and r7 missed.)
#             WhiteSur's drawings of other companies' programs are left out (files/g4/names.py): a
#             program shows the icon it brings.
#             All of it is made on the building computer (files/build.sh, by forge/icons.sh)
#             and only installed here: icons are data, and emulated it took far longer.
# icons-1-r7: two pictures that still had Apple's logo (the mouse, and the iMac standing for a
#             television) and the film file's QuickTime mark (g4_no_apple_logo).
# icons-1-r6: Dark's icons: WhiteSur-dark, only the action and place icons at 16-24 px that
#             WhiteSur draws in dark grey (toolbars, buttons, lists), drawn light, and G4-Dark,
#             the G4 theme with them first, which g4-settingsd chooses in Dark (g4_dark_icons).
#             Other programs' toolbar icons stay visible on a dark window.
# icons-1-r5: the App Store's "A" (and Software Update's) and Photos' petals go too: G4 Linux's
#             own App Store, Software Update and Photos, matched by picture, not only by name
#             (g4_replace); the build stops if a copy of a replaced picture is left. And
#             Passwords (a key on its ring) and Sound Mixer (faders) in place of another
#             program's keyhole-in-a-ring mark and a music note with a gear, the keyhole's
#             one-colour glyphs too (g4_replace_files); Passwords' own name shows the key
#             at every size, its small padlocks and keyhole tile too (g4_own_name).
# icons-1-r4: G4 Linux's own Files, Browser and Mail (files/make-own-icons.py) in place of
#             WhiteSur's Finder face, Safari compass and Mail, and their one-colour glyphs
#             (g4_own_icons); the Dock's
#             list without programs G4 Linux no longer has.
# icons-1-r3: no Apple logo anywhere: WhiteSur's few icons that draw it (start-here, the
#             iMac of "computer", folder-apple, the iPod mini) made neutral (g4_no_apple_logo).
# icons-1-r2: symbolic icons pre-rendered (see g4_symbolic_pngs).
# icons-1-r1: Launchpad's Dock picture (WhiteSur's view-app-grid, a tile of coloured squares).
# Mac-style icons for G4 Linux 27: WhiteSur, Vince Liu's GPL-3 icon theme drawn after
# macOS's, as part of the system (it was the Mac Look add-on's, downloaded on the Mac),
# and the Dock's 128-pixel pictures made from it at build time. It lives as "WhiteSur",
# apart from the Mac Look's G4-MacLook, so taking the Mac Look away can't take it too.
EAPI=8
inherit multiprocessing xdg

DESCRIPTION="G4 Linux's icons: its own set, and WhiteSur for the rest"
HOMEPAGE="https://github.com/vinceliuice/WhiteSur-icon-theme"
SRC_URI="g4-${PF}.tar.xz"
S="${WORKDIR}/g4-icons"
LICENSE="GPL-3"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror binchecks strip"

BDEPEND="
	app-shells/bash
	x11-libs/gtk+:3
	x11-themes/adwaita-icon-theme
"

SYMBOLIC_SIZES="16"      # (as files/build.sh, which says why)

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/icons.sh"
	einfo "(bin/forge run forge/icons.sh, or bin/forge overlay for all of them)."
}

# g4_symbolic_pngs SVGDIR OUTDIR SIZE: each *-symbolic.svg in SVGDIR rendered into
# OUTDIR at SIZE (but for those already there), several at once.
g4_symbolic_pngs() {
	local from=$1 to=$2 size=$3
	mkdir -p "${to}" || die
	find "${from}" -maxdepth 1 -name '*-symbolic.svg' \( -type f -o -type l \) -print0 |
		xargs -0 -r -P "$(makeopts_jobs)" -I{} sh -c '
			n=${1##*/}; n=${n%.svg}
			[ -e "$2/${n}.symbolic.png" ] || gtk-encode-symbolic-svg -o "$2" "$1" "$3x$3" 2>/dev/null || :
		' _ {} "${to}" "${size}" || die
}

src_install() {
	local size ctx name n
	mkdir -p "${ED}/usr" || die
	cp -a usr/share "${ED}/usr/" || die
	[[ -f ${ED}/usr/share/icons/G4-Set/index.theme && -f ${ED}/usr/share/icons/G4-Dark/index.theme ]] || die "the icons aren't all there"
	# (GTK goes by a theme's cache: what isn't in it isn't looked for.)
	for name in "${ED}"/usr/share/icons/{WhiteSur,WhiteSur-dark,G4-Set,G4-Accent-*,G4-Tint-*}; do
		gtk-update-icon-cache -q -f -t "${name}" || die "no icon cache for ${name##*/}"
	done
	# Adwaita's symbolic icons too (Gentoo's adwaita-icon-theme), into Adwaita's own
	# SIZExSIZE folders, which its index.theme lists before its symbolic ones: ours, beside
	# Gentoo's files. All of them, though WhiteSur has most of the names: a personal build's
	# Mac icons (G4-Mac) come before WhiteSur and inherit Adwaita, so there Adwaita's are
	# the ones drawn. (587 pictures, 0.15 MB.)
	local aw="${EPREFIX}/usr/share/icons/Adwaita"
	for size in ${SYMBOLIC_SIZES}; do
		for ctx in "${aw}"/symbolic/*; do
			[[ -d ${ctx} ]] || continue
			name=${ctx##*/}
			grep -q "^\[${size}x${size}/${name}\]" "${aw}/index.theme" || continue
			g4_symbolic_pngs "${ctx}" "${ED}/usr/share/icons/Adwaita/${size}x${size}/${name}" "${size}"
		done
	done
	n=$(find "${ED}/usr/share/icons/Adwaita" -name '*.symbolic.png' | wc -l)
	[[ ${n} -gt 100 ]] || die "too few of Adwaita's symbolic icons pre-rendered (${n})"
	dodoc CREDITS.md README-WhiteSur.md AUTHORS
}
