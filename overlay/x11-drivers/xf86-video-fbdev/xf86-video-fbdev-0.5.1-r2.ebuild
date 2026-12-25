# Copyright 1999-2025 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux revision of Gentoo's xf86-video-fbdev-0.5.1, unchanged but for this note: built
# with G4 Linux's patches (forge/portage/patches/x11-drivers/xf86-video-fbdev) so that Safe
# graphics works on the 8-bit screen Open Firmware leaves, and what has changed goes to the
# screen by 16 bytes at a time. The revision is so Software Update installs the patched build
# over the one before.

EAPI=8
inherit xorg-3

DESCRIPTION="video driver for framebuffer device"
KEYWORDS="~alpha amd64 arm ~arm64 ~hppa ~loong ~m68k ~mips ppc ppc64 ~riscv ~sparc x86"
