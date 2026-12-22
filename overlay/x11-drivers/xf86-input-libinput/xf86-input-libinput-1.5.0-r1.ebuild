# Copyright 1999-2025 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux revision of Gentoo's xf86-input-libinput-1.5.0, unchanged but for this note: built
# with G4 Linux's patch (forge/portage/patches/x11-drivers/xf86-input-libinput) so that
# holding Control as you click is a right click. The revision is so Software Update installs
# the patched build over the plain one.

EAPI=8

inherit linux-info xorg-3

DESCRIPTION="X.org input driver based on libinput"

KEYWORDS="~alpha amd64 arm arm64 ~hppa ~loong ~m68k ~mips ppc ppc64 ~riscv ~s390 ~sparc x86"

RDEPEND=">=dev-libs/libinput-1.23.0:0="
DEPEND="${RDEPEND}
	>=x11-base/xorg-proto-2021.5"

DOCS=( "README.md" )

pkg_pretend() {
	CONFIG_CHECK="~TIMERFD"
	check_extra_config
}
