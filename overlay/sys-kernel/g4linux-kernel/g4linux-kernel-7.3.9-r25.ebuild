# 7.3.9: Linux 7.3.9 (511 fixes upstream, FireWire's build_tree use-after-free among them),
#     with G4 Linux's patches (kernel/patches/linux).
# 7.3.9-r1 (G4 Linux 27): the desktops' drivers as modules (35-desktops.config), file
#     capabilities kept (EXT4_FS_SECURITY, SQUASHFS_XATTR), and a second flavour,
#     g4linux-kernel-smp, for the dual Power Macs.
# 7.3.9-r16: on the 12-inch PowerBook G4 with a GeForce FX (PowerBook6,2) the graphics chip takes the pictures drawn for it
#     over AGP, at 4x (0118); nouveau.agp_up=0 has the way over PCI back, as on every other Mac.
# 7.3.9-r15: the display's light of the iBooks and PowerBooks with a Radeon has no dark steps, and is on again with the
#     first press of its key (0117).
# 7.3.9-r14: a GeForce's pictures come back into its own memory (0113), and nothing is left undrawn when that's full (0114, 0115).
# 7.3.9-r13: both plugs of Apple's GeForce 4 MX, ADC and VGA, each with a screen of its own (0112), and the brightness of
#     Apple's ADC screens over USB (0111).
# 7.3.9-r12: the pointer keeps still under a resting finger on the trackpads of the 2005 PowerBooks and iBook, and a finger
#     that comes down softly is seen (0019). r11 was for a trial only.
# 7.3.9-r10: the fan of an iBook or PowerBook changes its speed in small steps and goes by the warmer of its two
#     sensors; a misread temperature no longer turns it up; it stands still again three degrees under both limits (0104,
#     0105). r8 and r9 were for trials only.
# 7.3.9-r7: FireWire disks and a PowerBook's media bay are there from the start, their drivers built in, and a
#     system's disk that comes late is waited for (0021, 0090); a page is copied by reading it whole first,
#     on the G4s where that's faster (0089); a slow drive gets the time the ATA standard allows (0084, 0091);
#     Radeons (0070-0072) and USB trackpads (0015, 0016) mended; smaller code for what seldom runs (0092).
#     No terminals by their old names are made any more, and ram disks are a module, so a start has far
#     fewer devices to go over: pty.legacy_count=256 and "modprobe brd" bring them back, and
#     altivec_copy=page,user,csum the page copy of r6.
# 7.3.9-r6: encrypted disks can be opened (XTS); the live disc is unpacked by a faster loop (0060);
#     the instruction cache is flushed only for pages that can be run (0040), pages, long copies and
#     checksums go through AltiVec (0041-0043), registers come back a cache line at a time (0050), and
#     less work for a GeForce's buffers and the disc's checksums (0061, 0062). icache_flush=all,
#     altivec_copy=off and regs_by_line=0 have the old ways back. With two processors only the
#     first two are new, unless asked for.
# 7.3.9-r5: FireWire is there at every start: a port that doesn't answer at first is switched
#     off and on, and asked again (0024).
# 7.3.9-r4: the system's disk found by its UUID, with the disk controllers' drivers built in;
#     the palette for 8-bit screens, the Rage 128's own driver, the eMac's screen; the
#     15-inch iMac G4 no longer offers a Sleep it can't wake from (0012); cameras as modules.
#     And a file's resource fork shows on an HFS+ disk (0022).
#     The Mac's own sleep is in it, and off: nouveau.pmac_sleep=1 or radeon.pmac_sleep=1 (0030-0035).
# 7.3.9-r3: the CD's HFS+ side writes nothing on a read-only volume (0011).
# 7.3.9-r2: a quiet start says nothing before the splash: prom_init now reads the boot
#     arguments (0010 used a phandle test that skipped /chosen on a Mac).
# r7: the root cause of r6's oops: a fence found already passed let go of its channel (0009).
#     And each revision is now its own kernel (7.3.8-g4linux-r7) in its own slot, so an
#     update keeps the one before in GRUB's menu, as a new version always did.
# r6: nouveau fence sync no longer reads through a dead channel (an oops that killed X).
# r5: no rfkill: b43 read the AirPort Extreme's (absent) hardware Wi-Fi switch as off.
# r4: USB storage built in, so the live system starts from a USB stick.
# r3: nouveau fixes for the GeForce FX and GeForce4: GPU sync between programs on
# big-endian, a retried command submission left unrelocated (GPU faults), and more.
# G4 Linux's kernel, as a package, so Software Update can bring a new one.
# Made from the forge's kernel build (bin/forge kernel) by forge/overlay.sh.
# Each version and revision has its own slot: the previous kernel stays in
# GRUB's menu until the next update, in case a new one does not start.
#
# Two flavours, from this same file: sys-kernel/g4linux-kernel for every G4 with one
# processor, and sys-kernel/g4linux-kernel-smp (a copy of this file) for the dual
# Power Macs (kernel/build.sh --flavour smp). g4-install puts one on each Mac by the
# processors Open Firmware lists, and Software Update keeps it (g4-kernel-flavour).
# The image carries both; the installer copies only the Mac's own.
EAPI=8

# The kernel's own name (uname -r): 7.3.8-g4linux-r7 (kernel/kernel.env's revision),
# 7.3.9-g4linux-smp-r1 for the dual-processor flavour.
FLAVOUR=""
[[ ${PN} == *-smp ]] && FLAVOUR="-smp"
KV="${PV}-g4linux${FLAVOUR}"
[[ ${PR} != r0 ]] && KV+="-${PR}"
if [[ -n ${FLAVOUR} ]]; then
	DESCRIPTION="G4 Linux's kernel for the dual-processor Power Mac G4s, with its modules"
else
	DESCRIPTION="G4 Linux's kernel for every G4 Mac with one processor, with its modules"
fi
SRC_URI="${PN}-${PVR}.tar.xz"
S="${WORKDIR}"
LICENSE="GPL-2"
SLOT="${PVR}"
KEYWORDS="ppc"
RESTRICT="fetch mirror strip binchecks"
# (Its grub-mkconfig makes the menu, below: the new one, if an update brings both.)
RDEPEND="sys-boot/grub"

pkg_nofetch() {
	einfo "${A} is made from the forge's kernel build by forge/overlay.sh."
}

src_install() {
	# The tarball must hold this revision's kernel, or its files would be misnamed.
	[[ $(<release) == "${KV}" ]] || die "the tarball holds kernel $(<release), not ${KV}"
	insinto /boot
	newins vmlinux "vmlinux-${KV}"
	newins System.map "System.map-${KV}"
	newins config "config-${KV}"
	# The modules, wherever this system keeps them (merged /usr or not).
	local moddir=/lib/modules
	[[ -L ${EROOT}/lib ]] && moddir=/usr/lib/modules
	dodir "${moddir}"
	cp -a "modules/lib/modules/${KV}" "${ED}${moddir}/" || die
}

pkg_postinst() {
	[[ -n ${ROOT} && ${ROOT} != / ]] && return
	depmod -a "${KV}" || ewarn "depmod failed"
	# An installed machine: GRUB's menu from the kernels in /boot. (Not on the
	# live CD or while the system image is being made: they have no menu.)
	if [[ -f /boot/grub/grub.cfg ]]; then
		# Its disk by UUID as well as by name (kernel/patches/linux/0021): with more disk
		# drivers built in, a card's disk can now be sda and the Mac's own sdb.
		if [[ -f /etc/default/grub ]] && ! grep -q 'g4linux\.root=' /etc/default/grub; then
			# (In a copy, checked before it takes the file's place: the menu is made from it.)
			local new
			new=$(mktemp /etc/default/grub.XXXXXX) && cp -p /etc/default/grub "${new}" &&
				{ [[ -z $(tail -c 1 "${new}") ]] || echo >> "${new}"; } && cat >> "${new}" <<-'EOF' &&
			# The disk of this system, whatever it is called today (added by a kernel update).
			GRUB_CMDLINE_LINUX="${GRUB_CMDLINE_LINUX:+$GRUB_CMDLINE_LINUX }g4linux.root=$(grub-probe --target=fs_uuid / 2>/dev/null || true)"
			EOF
				sh -n "${new}" 2>/dev/null && mv "${new}" /etc/default/grub ||
				{ ewarn "/etc/default/grub was left as it is"; [[ -z ${new} ]] || rm -f "${new}"; }
		fi
		# (Without it this kernel never starts, and the menu there is starts an older one, which a clean-up would take away.)
		grub-mkconfig -o /boot/grub/grub.cfg ||
			die "GRUB's menu could not be made: this Mac goes on starting the kernel it had. (Is the disk full?) To make it: grub-mkconfig -o /boot/grub/grub.cfg"
	fi
}
