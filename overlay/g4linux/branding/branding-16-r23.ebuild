# branding-16-r13: the screen of the 15- and 17-inch PowerBooks doesn't follow the light sensor into the dark.
# branding-16-r11: the USB trackpads of 2005 take a finger anywhere (udev learns how far down they reach).
# branding-16-r9: models.txt knows the PowerBook G3 of 2000 (PowerBook3,1), for one with a G4 upgrade.
# branding-16-r8 (27, update 3): the menu bar and the Dock are never given up on; programs built with
# -static link again (the C library's static files, which 27's disc left out).
# branding-16-r2: G4 Linux's new icons for the programs (copies of the icons package's), and the icon
#                 theme looks in G4-Accent-blue and G4-Set (icons-1-r8) before WhiteSur.
# branding-16-r1 (G4 Linux 27): g4-graphics leaves a graphics chip's settings alone where
# someone has written their own; no page flipping on the Radeons today's Mesa draws.
# branding-16 (G4 Linux 27): Bluetooth's settings (BlueZ's main.conf, bluealsa's conf.d, and the
# udev rule that starts both as an adapter appears; g4-setup puts them in place), and printing's
# setup: CUPS and Avahi after the login screen, no publishing, mDNS through the firewall, A4.
# G4 Linux's look and settings: the artwork and wallpapers, the GTK theme,
# the fetch, Window Maker's settings, and the system's defaults.
EAPI=8
inherit gnome2-utils tmpfiles

DESCRIPTION="G4 Linux's artwork, desktop session and system settings"
SRC_URI="g4-${P}.tar.gz"
S="${WORKDIR}/branding"
# LGPL-2.1+: the theme's widgets.css, GTK's Adwaita widget rules (scripts/theme/trim-adwaita.py)
# CC-BY-2.0 CC-BY-3.0 public-domain: the Tasman wallpapers' photographs (art/wallpapers/g4/CREDITS.md)
LICENSE="GPL-2+ CC-BY-SA-4.0 LGPL-2.1+ CC-BY-2.0 CC-BY-3.0 public-domain"
SLOT="0"
KEYWORDS="ppc"
RESTRICT="fetch mirror"

DEPEND="x11-misc/compose-tables"
RDEPEND="
	app-misc/fastfetch
	dev-libs/openssl
"

pkg_nofetch() {
	einfo "${A} is made from the G4 Linux source tree by forge/overlay.sh."
}

src_install() {
	insinto /usr/share/g4linux
	doins fetch/g4-logo.txt fetch/g4-logo-narrow.txt desktop/Xresources system/models.txt art/welcome-g4.png
	# Software Update trusts G4 Linux's release key (forge/release-key.sh).
	if [[ -f system/g4linux-release.gpg ]]; then
		insinto /usr/share/g4linux/keys
		doins system/g4linux-release.gpg system/g4linux-release.asc
	fi
	insinto /usr/share/g4linux/sounds
	doins sounds/welcome.wav
	# The Dock's pictures, and G4 Linux's own wallpapers (a personal build
	# adds the Mac's).
	insinto /usr/share/g4linux/icons/apps
	doins art/apps/dock/*.png
	insinto /usr/share/g4linux/wallpapers
	doins art/wallpapers/g4/*.jpg
	# Who took the photographs, and their licences (CC BY and BY-SA ask for this).
	doins art/wallpapers/g4/CREDITS.md
	insinto /usr/share/g4linux/wallpapers/thumbs
	doins art/wallpapers/g4/thumbs/*.jpg
	if [[ -d art/wallpapers/g4/large ]]; then
		insinto /usr/share/g4linux/wallpapers/large
		doins art/wallpapers/g4/large/*.jpg
	fi
	# Tokangawha's old name (split-apple.jpg, before G4 Linux 27), a link in each size's folder,
	# so a wallpaper chosen by it still shows (the choosers list it once, by its own name).
	local size
	for size in "" thumbs/ large/; do
		[[ -e ${ED}/usr/share/g4linux/wallpapers/${size}tokangawha.jpg ]] &&
			dosym tokangawha.jpg "/usr/share/g4linux/wallpapers/${size}split-apple.jpg"
	done
	# The C library's static files, for the Macs installed from 27's disc, which left them out (branding-16-r8;
	# g4-setup puts back those that belong to that Mac's C library).
	mkdir "${T}/static" && cp "${ESYSROOT}"/usr/lib/lib{c,g,m,dl,rt,util,anl,pthread,resolv,mcheck,BrokenLocale}.a "${T}/static/" || die
	tar -C "${T}/static" --sort=name --mtime=@0 --owner=0 --group=0 -cf - . | xz -9e > "${T}/static-libraries.tar.xz" || die
	insinto /usr/share/g4linux
	doins "${T}/static-libraries.tar.xz"
	insinto /usr/share/g4linux/system
	doins system/{os-release,nftables.rules,sudoers,zram-init.conf,seedrng.confd,dhcpcd.conf,resolv.conf.tail,iwd.conf,iwd.confd,pbbuttonsd.confd,60-g4-disk.rules}
	# Bluetooth (branding-16): BlueZ's settings, bluealsa's, and the udev rule that starts both
	# as an adapter appears (g4-setup puts them in place).
	doins system/{bluetooth-main.conf,bluealsa.confd,70-g4-bluetooth.rules,known-defaults}
	# Mesa's settings (branding-10): glxgears without waiting for the refresh.
	insinto /usr/share/drirc.d
	newins desktop/drirc 90-g4linux.conf

	# The look: G4 Linux's GTK theme, its icon theme (the Mac's icons when a
	# personal build has them), and a black pointer by default.
	insinto /usr/share/themes/G4
	doins -r desktop/theme/.
	insinto /usr/share/icons/G4
	doins desktop/icons/G4/index.theme
	insinto /usr/share/icons/default
	doins desktop/icons/default/index.theme
	insinto /usr/share/icons/G4-Own
	doins desktop/icons/G4-Own/index.theme
	insinto /usr/share/icons/G4-Own/128x128/apps
	local icon
	for icon in art/apps/128/*.png; do
		newins "${icon}" "g4-${icon##*/}"
	done

	# /Applications: a launcher for each program, and Utilities.
	insinto /Applications
	insopts -m0755
	doins desktop/applications/*.desktop
	insinto /Applications/Utilities
	doins desktop/applications/Utilities/*.desktop
	insopts -m0644
	insinto /etc/skel/.config/gtk-3.0
	newins desktop/gtk-bookmarks bookmarks

	# The sound driver each Mac needs (snd-powermac for those snd-aoa declines).
	newinitd system/g4-sound.initd g4-sound
	# X's graphics driver for this Mac's chip: nouveau, radeon or fbdev (g4-graphics).
	newinitd system/g4-graphics.initd g4-graphics
	# GRUB's Graphics submenu (Safe graphics, Without 3D, Without effects) on installed Macs.
	exeinto /etc/grub.d
	doexe system/41_g4linux
	# Mac OS X and Mac OS 9 beside G4 Linux: in GRUB's menu, and Open Firmware's own menu
	# before GRUB, which is what starts them (g4-macos-boot).
	doexe system/42_macos
	newinitd system/g4-power.initd g4-power
	# The login screen first, then the services it doesn't need.
	newinitd system/g4-desktop-first.initd g4-desktop-first
	exeinto /usr/libexec/g4linux
	doexe fetch/fetch-info system/g4-setup system/g4-graphics system/g4-start-graphics system/g4-fb-size system/g4-applications-sync system/g4-macos-boot
	# The fan controller's limits per model, run by g4-power's service (docs/models.md).
	doexe system/g4-thermal
	# A notebook's hard disk on the power adapter; pbbuttonsd runs it too, as the adapter comes or goes and after sleep.
	doexe system/g4-disk-rest
	dosym ../../../usr/libexec/g4linux/g4-disk-rest /etc/power/event.d/g4-disk-rest
	# Portage runs g4-applications-sync after each install and removal.
	insinto /etc/portage
	newins system/portage-bashrc bashrc
	dobin desktop/g4-session

	insinto /etc/xdg/fastfetch
	doins fetch/config.jsonc
	insinto /etc/gnutls
	newins system/gnutls.config config
	insinto /etc/sysctl.d
	newins system/sysctl.conf 90-g4linux.conf
	# Xlib's table of composed characters, ready-made (system/compose/README): only if it's the one of the text that's
	# installed here (x11-misc/compose-tables). Xlib itself only looks whether the table is newer: its time is now.
	if ( cd "${ESYSROOT}/usr/share/X11/locale" && sha256sum --status -c "${S}/system/compose/made-from" ); then
		insinto /var/cache/libx11/compose
		doins system/compose/B4_*
		touch "${ED}"/var/cache/libx11/compose/B4_* || die
	else
		ewarn "The table of composed characters is of another text: left out (scripts/tests/compose-table.sh --make)"
	fi
	# Modules for every start: the laptops' thermal and fan controller.
	insinto /usr/lib/modules-load.d
	newins system/modules-load.conf g4linux.conf
	# What pam_lastlog and polkitd look for at each start and login: made at once and at each start.
	newtmpfiles system/g4linux.tmpfiles g4linux.conf
	insinto /etc/polkit-1/rules.d
	# Before polkit's own 50-default.rules, whose admin rule (root) would answer first.
	newins system/polkit.rules 40-g4linux.rules
	insinto /etc/gtk-3.0
	doins desktop/settings.ini
	insinto /etc/X11/xorg.conf.d
	doins desktop/20-g4-input.conf desktop/30-g4-fonts.conf
	# The 2005 PowerBooks' and iBook's USB trackpads: their built-in keyboard known as
	# such, so typing pauses the trackpad (docs/models.md).
	insinto /usr/share/libinput
	doins desktop/60-g4linux-trackpads.quirks
	# The same trackpads' true height: libinput took a finger below their top third for a resting thumb.
	insinto /usr/lib/udev/rules.d
	doins desktop/61-g4linux-trackpads.rules
	doins system/62-g4linux-cards.rules
	# How text is drawn on an LCD, and the desktop's fonts for any program that
	# asks for sans-serif or monospace.
	insinto /etc/fonts/conf.d
	doins desktop/fonts/11-g4-rendering.conf
	insinto /etc/bash/bashrc.d
	newins desktop/bashrc-fetch.sh 90-g4-fetch.sh
	insinto /etc/xdg
	doins desktop/mimeapps.list

	# New accounts start Audacious in its Winamp-style skinned look. The
	# registry is in an older format on purpose: Audacious then takes only the
	# on/off choices from it and rescans its plugins.
	# mpv for a G4: XVideo, no frame dropping, web video as H.264 up to 480p.
	insinto /etc/mpv
	doins desktop/mpv.conf
	# File dialogs that fit the 12-inch's screen.
	insinto /usr/share/glib-2.0/schemas
	doins desktop/90-g4linux.gschema.override
}

pkg_postinst() {
	gnome2_schemas_update
	tmpfiles_process g4linux.conf
	elog "G4 Linux's settings for the parts of the system other packages own"
	elog "(services, locale, login screen, Window Maker) are applied by"
	elog "    /usr/libexec/g4linux/g4-setup --image"
	elog "which the system image runs once. Run it again to restore them."
}

pkg_postrm() {
	gnome2_schemas_update
}
