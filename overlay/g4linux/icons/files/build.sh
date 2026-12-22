#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# G4 Linux's icon themes, all of them made here: WhiteSur without its look-alikes, our own set
# in every accent, the one-colour glyphs, Dark's. Icons are data, the same on every machine, so
# this runs on the computer that builds G4 Linux (forge/icons.sh packs the result); under
# emulation each of the 12,000 or so pictures takes 30 times as long. icons-1-rN installs them.
#   build.sh WHITESUR-FOLDER OUT [JOBS]     OUT (new) becomes the package's root folder
# Needs bash, python3, rsvg-convert, gtk-encode-symbolic-svg and gtk-update-icon-cache.
export LC_ALL=C
FILESDIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[[ $# -ge 2 && -f $1/install.sh && ! -e $2 ]] || { echo "usage: build.sh WHITESUR-FOLDER OUT [JOBS]  (OUT must be new)" >&2; exit 2; }
mkdir -p "$2/usr/share" || exit 1
ED="$(cd "$2" && pwd)"; JOBS="${3:-$(nproc)}"
T="$(mktemp -d "${TMPDIR:-/var/tmp}/g4-icons.XXXXXX")" || exit 1
trap 'rm -rf "${T:?}"' EXIT; trap 'exit 1' TERM INT
die() { echo "icons: $*" >&2; kill -s TERM $$; exit 1; }     # (from a subshell too)
einfo() { echo " * $*"; }
makeopts_jobs() { echo "${JOBS}"; }
for t in python3 rsvg-convert gtk-encode-symbolic-svg gtk-update-icon-cache; do
	command -v "${t}" >/dev/null || die "no ${t} here"
done
cd "$1" || exit 1

# Symbolic icons pre-rendered, at the sizes G4 Linux's programs draw them (SYMBOLIC_SIZES),
# with GTK's own gtk-encode-symbolic-svg: NAME.symbolic.png beside the theme's SVGs. GTK
# takes such a picture before the SVG in the same folder, and colours it as it would the
# SVG (Light, Dark, the accent, warnings), but without librsvg: on a G4 an icon takes
# 0.8 ms rather than 8-14 (System Settings' 15 at its start: 13.5 ms, not 200). The SVGs
# stay, for the sizes not rendered. 16 px only: the size nearly all of them are drawn at
# (36 of the 52 G4 Linux's programs draw, in 17 programs); at 16 the picture GTK would take
# is known for certain (its own folder's, else its symbolic folder's), and each comes out
# the same as the SVG would, to the pixel, in Light, Dark and the accent (400 checked).
# (System Settings' panes, at 30, it keeps in a cache of its own.)
SYMBOLIC_SIZES="16"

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

# The folder SECTION (Fixed, SIZE px) in THEME's index.theme, listed just before BEFORE
# (so that at that size GTK finds it first), if it isn't there.
g4_index_dir() {
	local index=$1 section=$2 size=$3 context=$4 before=$5
	grep -q "^\[${section}\]" "${index}" && return
	sed -i -e "s|^Directories=\(.*\)\b${before}\b|Directories=\1${section},${before}|" "${index}" || die
	printf '\n[%s]\nSize=%s\nContext=%s\nType=Fixed\n' "${section}" "${size}" "${context}" >> "${index}" || die
}

# No Apple logo in G4 Linux's interface (the owner's rule). WhiteSur draws it in a few icons,
# in every size folder they have (and many names link to them): start-here and its KDE and
# Whisker Menu names (the logo itself), computer and gnome-dev-computer (an iMac with it on
# its chin), folder-apple, and the iPod mini. Each becomes a neutral one: G4 Linux's own mark
# (files/, from branding/art/menu-g4.svg) for start-here, the laptop beside it for the
# computer, the plain folder, the iPod without the logo. Done before the symbolic icons are
# pre-rendered, so their pictures come from these.
g4_no_apple_logo() {
	local ws=$1 f d n
	while IFS= read -r -d '' f; do
		d=${f%/*}; n=${f##*/}; n=${n%.svg}
		case ${n} in
		start-here|start-here-kde|start-here-kde-plasma)
			rm -f "${f}" && cp "${FILESDIR}/g4-start-here.svg" "${f}" || die ;;
		start-here-symbolic|start-here-kde-symbolic|start-here-kde-plasma-symbolic)
			rm -f "${f}" && cp "${FILESDIR}/g4-start-here-symbolic.svg" "${f}" || die ;;
		xfce4-whiskermenu)
			# (in the status folders it's the logo; in apps it's Xfce's own, left be)
			[[ $(readlink "${f}") == start-here* ]] || continue
			rm -f "${f}" && cp "${FILESDIR}/g4-start-here-symbolic.svg" "${f}" || die ;;
		folder-apple)
			rm -f "${f}" || die; [[ -e ${d}/folder.svg ]] && ln -s folder.svg "${f}" ;;
		folder-apple-symbolic)
			rm -f "${f}" || die; [[ -e ${d}/folder-symbolic.svg ]] && ln -s folder-symbolic.svg "${f}" ;;
		computer)
			rm -f "${f}" || die; [[ -e ${d}/computer-laptop.svg ]] && ln -s computer-laptop.svg "${f}" ;;
		multimedia-player-ipod-mini*)
			rm -f "${f}" || die; [[ -e ${d}/gnome-dev-ipod.svg ]] && ln -s gnome-dev-ipod.svg "${f}" ;;
		esac
	done < <(find "${ws}" \( -name 'start-here*.svg' -o -name 'xfce4-whiskermenu.svg' -o -name 'folder-apple*.svg' \
		-o -name 'computer.svg' -o -name 'multimedia-player-ipod-mini*.svg' \) -print0)
	# The mouse, without the logo on its back (a shape of its own, in #999).
	while IFS= read -r -d '' f; do
		sed -i 's|<path fill="#999" d="M31\.35 48\.268[^>]*/>||g' "${f}" || die
		grep -q 'M31\.35 48\.268' "${f}" && die "Apple's logo is still on the mouse: ${f}"
	done < <(find "${ws}" -name 'input-mouse.svg' -type f -print0)
	# The television is an iMac: the plain screen's picture where the theme has one, else none.
	# A film file is QuickTime's mark: G4 Linux's own (files/g4-video-file.svg).
	while IFS= read -r -d '' f; do
		d=${f%/*}; rm -f "${f}" || die
		[[ -e ${d}/computer-laptop.svg ]] && { ln -s computer-laptop.svg "${f}" || die; }
	done < <(find "${ws}" -name 'video-television.svg' -type f -print0)
	while IFS= read -r -d '' f; do
		cp "${FILESDIR}/g4-video-file.svg" "${f}" || die
	done < <(find "${ws}" -path '*/mimes/scalable/video-x-generic.svg' -type f -print0)
	# What's left must hold none of them: the logo's path in start-here, and the files by name.
	grep -rlF "0.55189-0.68713" "${ws}" && die "Apple's logo is still in WhiteSur's start-here"
	f=$(find "${ws}" \( -name 'folder-apple*.svg' -o -name 'computer.svg' -o -name 'multimedia-player-ipod-mini*.svg' \) -type f)
	[[ -z ${f} ]] || die "an icon with Apple's logo is still a picture of its own: ${f}"
	einfo "WhiteSur's icons with Apple's logo made neutral"
}

# G4 Linux's own icon set (files/g4: drawn as SVG by draw.py, rules in STYLE.md). install.py makes the themes
# G4-Set (our apps, file types, devices, alerts), G4-Accent-ID (Files, the folders and the Trash in each of
# Settings' accents) and G4-Tint-ID (our apps in its shades), the index-only themes g4-settingsd chooses
# between, and g4-shell's pictures; and it puts ours in place of WhiteSur's own pictures of the same things,
# by content, everywhere in the theme. It stops the build if one of those, or Apple's logo, is left.
g4_own_icons() {
	local ws=$1 share=${1%/icons/WhiteSur} t n
	# One-colour glyphs (menus, sidebars), before the 16-pixel pictures are made from them: Files' and
	# Browser's, each one file that nautilus-symbolic, internet-web-browser-symbolic and the rest link
	# to, and Passwords' (its sidebar asks for dialog-password-symbolic).
	for n in apps/symbolic/system-file-manager-symbolic:files apps/symbolic/web-browser-symbolic:browser \
		status/symbolic/dialog-password-symbolic:passwords apps/symbolic/seahorse-symbolic:passwords; do
		t=$(readlink -f "${ws}/${n%:*}.svg") && [[ -f ${t} ]] || die "WhiteSur has no ${n%:*}"
		cp "${FILESDIR}/g4-${n#*:}-symbolic.svg" "${t}" || die
	done
	for n in nautilus:files org.gnome.Nautilus:files internet-web-browser:browser; do
		cmp -s "$(readlink -f "${ws}/apps/symbolic/${n%:*}-symbolic.svg")" "${FILESDIR}/g4-${n#*:}-symbolic.svg" ||
			die "${n%:*}-symbolic doesn't show G4 Linux's own ${n#*:}"
	done
	python3 -B "${FILESDIR}/g4/draw.py" "${T}/g4-svg" || die "drawing G4 Linux's icons failed"
	python3 -B "${FILESDIR}/g4/install.py" "${T}/g4-svg" "${share}" "$(makeopts_jobs)" || die "G4 Linux's icons weren't installed"
	for t in "${share}"/icons/G4-{Set,Accent-*,Tint-*}; do
		gtk-update-icon-cache -q -f -t "${t}" || die
	done
}

# Dark's icons. WhiteSur draws its small action and place icons (16-24 px: toolbars, buttons,
# lists) in dark grey, #363636, which can't be seen on a dark window; its install.sh makes a
# -dark theme with them in #dedede. G4 Linux keeps of it only those: each name in WhiteSur-dark's
# actions and places at 16, 22 and 24 whose picture is WhiteSur's own with that one colour
# changed (so not the ones G4 Linux replaced in WhiteSur, nor those already the same), and it
# inherits WhiteSur for everything else. (Symbolic icons GTK colours itself.) G4-Dark is G4 with
# WhiteSur-dark before WhiteSur; g4-settingsd chooses it in Dark, G4 in Light.
g4_dark_icons() {
	local icons=$1 ws=$1/WhiteSur dk=$1/WhiteSur-dark tmp=${T}/g4-dark d n i p t l h k=0 sections=""
	local -a ent=() lit=() er=() lr=() del=() bad=()
	local -A lsha=() dsha=() rsha=() keep=() final=()
	[[ -d ${dk} ]] || die "WhiteSur's install.sh made no -dark theme"
	# Each entry (picture or link) with a WhiteSur namesake: not symbolic icons (GTK colours
	# those), nor the names g4_no_apple_logo makes neutral in WhiteSur.
	for d in actions/16 actions/22 actions/24 places/16 places/22 places/24; do
		[[ -d ${dk}/${d} ]] || die "WhiteSur-dark has no ${d}"
		while IFS= read -r -d '' p; do
			n=${p##*/}
			case ${n} in
			*-symbolic*|start-here*|xfce4-whiskermenu*|folder-apple*|computer.svg|multimedia-player-ipod-mini*) continue ;;
			esac
			[[ -e ${ws}/${d}/${n} ]] || continue
			ent+=("${p}"); lit+=("${ws}/${d}/${n}")
		done < <(find "${dk}/${d}" -mindepth 1 -maxdepth 1 -print0)
	done
	# The pictures they lead to, and fingerprints: WhiteSur's, WhiteSur-dark's, and WhiteSur-dark's
	# with the grey put back. All in a few processes (one or more each is slow in an emulated build).
	mapfile -d '' er < <(printf '%s\0' "${ent[@]}" | xargs -0 realpath -m -z)
	mapfile -d '' lr < <(printf '%s\0' "${lit[@]}" | xargs -0 realpath -m -z)
	[[ ${#er[@]} == "${#ent[@]}" && ${#lr[@]} == "${#lit[@]}" ]] || die "realpath lost some of WhiteSur-dark's icons"
	while read -r h p; do lsha[${p}]=${h}; done < <(printf '%s\0' "${lr[@]}" | sort -zu | xargs -0 sha256sum 2>/dev/null)
	while read -r h p; do dsha[${p}]=${h}; done < <(printf '%s\0' "${er[@]}" | sort -zu | xargs -0 sha256sum 2>/dev/null)
	mkdir -p "${tmp}" || die
	printf '%s\0' "${!dsha[@]}" | tar --null -T - -cf - 2>/dev/null | tar -xf - -C "${tmp}" || die
	find "${tmp}" -type f -print0 | xargs -0 sed -i 's/#dedede/#363636/g' || die
	while read -r h p; do rsha[/${p#${tmp}/}]=${h}; done < <(find "${tmp}" -type f -print0 | xargs -0 sha256sum)
	rm -rf "${tmp}" || die
	# Kept: WhiteSur's picture with its grey made light, and nothing else changed.
	for i in "${!ent[@]}"; do
		t=${er[i]} l=${lr[i]}
		[[ -n ${dsha[${t}]:-} && -n ${lsha[${l}]:-} ]] || continue
		[[ ${dsha[${t}]} != "${lsha[${l}]}" && ${rsha[${t}]:-} == "${lsha[${l}]}" ]] || continue
		keep[${ent[i]}]=1; final[${ent[i]}]=${t}
		[[ -L ${ent[i]} && ${t%/*} == "${ent[i]%/*}" ]] && keep[${t}]=1      # (and the picture it shows)
	done
	for d in actions/16 actions/22 actions/24 places/16 places/22 places/24; do
		while IFS= read -r -d '' p; do
			[[ -n ${keep[${p}]:-} ]] || del+=("${p}")
		done < <(find "${dk}/${d}" -mindepth 1 -maxdepth 1 -print0)
	done
	printf '%s\0' "${del[@]}" | xargs -0 rm -f || die
	# Links that led through what went, or to another folder: straight to their picture, or a copy of it.
	mapfile -d '' bad < <(find "${dk}"/{actions,places}/{16,22,24} -mindepth 1 -maxdepth 1 \( -xtype l -o -lname '*/*' \) -print0)
	for p in "${bad[@]}"; do
		t=${final[${p}]:-}
		[[ -n ${t} ]] || die "WhiteSur-dark's ${p#${dk}/} leads to nothing kept"
		if [[ ${t%/*} == "${p%/*}" ]]; then ln -sfn "${t##*/}" "${p}" || die
		else cp --remove-destination "${t}" "${p}" || die; fi
	done
	# What isn't action or place icons at those sizes goes (only now: links led there).
	find "${dk}" -mindepth 1 -maxdepth 1 ! -name actions ! -name places ! -name index.theme -exec rm -rf {} + || die
	find "${dk}"/actions "${dk}"/places -mindepth 1 -maxdepth 1 ! -name 16 ! -name 22 ! -name 24 -exec rm -rf {} + || die
	[[ -z $(find "${dk}" -xtype l) ]] || die "WhiteSur-dark has links to nothing: $(find "${dk}" -xtype l | head -n 3)"
	grep -rlF "0.55189-0.68713" "${dk}" && die "Apple's logo is in WhiteSur-dark"
	for d in actions/16 actions/22 actions/24 places/16 places/22 places/24; do
		n=${d%/*}
		sections+=$(printf '\n[%s]\nSize=%s\nContext=%s\nType=Fixed\n' "${d}" "${d#*/}" "${n^}")
		sections+=$'\n'
	done
	cat > "${dk}/index.theme" <<-EOF || die
	[Icon Theme]
	Name=WhiteSur-dark
	Comment=WhiteSur's small action and place icons, drawn light for Dark (G4 Linux)
	Inherits=WhiteSur
	Directories=actions/16,actions/22,actions/24,places/16,places/22,places/24
	EOF
	printf '%b' "${sections}" >> "${dk}/index.theme" || die
	gtk-update-icon-cache -q -f -t "${dk}" || die
	k=$(find "${dk}" -type f -name '*.svg' | wc -l)
	mkdir -p "${icons}/G4-Dark" || die
	cp "${FILESDIR}/G4-Dark.theme" "${icons}/G4-Dark/index.theme" || die
	einfo "Dark's icons: ${k} pictures of WhiteSur-dark's (${#keep[@]} names), $(du -sh "${dk}" | cut -f1)"
	[[ ${k} -gt 1000 ]] || die "too few of WhiteSur-dark's icons kept (${k})"
}

icons_build() {
	bash ./install.sh -d "${ED}/usr/share/icons" -n WhiteSur >/dev/null || die "WhiteSur's install.sh failed"
	# (It makes -dark and -light siblings too: the first is the one G4 Linux uses, and of
	# -dark Dark keeps a little, below.)
	rm -rf "${ED}"/usr/share/icons/WhiteSur-light || die
	[[ -d ${ED}/usr/share/icons/WhiteSur ]] || die "no WhiteSur theme"
	g4_no_apple_logo "${ED}/usr/share/icons/WhiteSur"
	g4_own_icons "${ED}/usr/share/icons/WhiteSur"

	# Its symbolic icons, pre-rendered into its SIZE folders (listed before its symbolic
	# ones, so GTK finds them first at that size): those of the folder itself first (GTK
	# would have taken them there), then those of the symbolic folder.
	local ws="${ED}/usr/share/icons/WhiteSur" ctx name size n svg d
	for size in ${SYMBOLIC_SIZES}; do
		for ctx in "${ws}"/*/symbolic; do
			[[ -d ${ctx} ]] || continue
			name=${ctx%/symbolic}; name=${name##*/}
			g4_index_dir "${ws}/index.theme" "${name}/${size}" "${size}" "${name^}" "${name}/symbolic"
			[[ -d ${ws}/${name}/${size} ]] && g4_symbolic_pngs "${ws}/${name}/${size}" "${ws}/${name}/${size}" "${size}"
			g4_symbolic_pngs "${ctx}" "${ws}/${name}/${size}" "${size}"
		done
	done
	# At 2x, its NAME@2x/SIZE folders are links to the NAME/SIZE ones (whose SVGs draw at any
	# scale), so the SIZE-pixel glyphs just made there would be taken for 2x pictures and drawn
	# at half size (a 2x screen's sidebars and buttons; the launch page's 2x screenshots): those
	# folders out of its list (ScaledDirectories), and 2x draws the glyphs from their SVGs.
	for size in ${SYMBOLIC_SIZES}; do
		sed -i -e "/^ScaledDirectories=/{s|,[a-z]*@2x/${size}\b||g;s|=[a-z]*@2x/${size},|=|}" "${ws}/index.theme" || die
		grep -E "^ScaledDirectories=.*@2x/${size}(,|$)" "${ws}/index.theme" && die "WhiteSur's ${size}-pixel 2x folders are still listed"
	done
	# Its icon cache made again, with the new folders (install.sh made one before them, and
	# GTK goes by the cache: what isn't in it isn't looked for).
	gtk-update-icon-cache -q -f -t "${ws}" || die
	# Dark's: compared with WhiteSur as G4 Linux has it now (replacements and all).
	g4_dark_icons "${ED}/usr/share/icons"
	n=$(find "${ED}/usr/share/icons" -name '*.symbolic.png' | wc -l)
	# No icon caches in the archive: they follow the order files happen to have on this disk, so
	# they'd differ each time. The package makes them as it's installed.
	find "${ED}" -name icon-theme.cache -delete || die
	[[ ${n} -gt 3000 ]] || die "too few symbolic icons pre-rendered (${n})"
	einfo "${n} symbolic icons pre-rendered at ${SYMBOLIC_SIZES} px"
}
icons_build
