# Six of XScreenSaver's screen savers for G4 Linux's lock screen (g4linux/lock), without
# XScreenSaver itself: the lock screen is the one that starts them, and System Settings has
# them in its list as soon as they're installed. Each is XScreenSaver's own program (with patches
# for the colours of its pictures on a G4, for Pipes' speed, for Earth on small graphics cards and
# for what it says when it can't draw), in /usr/libexec/g4linux/savers-classic, and a small one
# of ours in savers/ that starts it (files/starter.c). An add-on in the App Store.
#
# They draw with OpenGL 1.x and no shaders. Not here: Lava Lamp (very slow, says its author, and
# the lamp's shape is a trademark), Flying Toasters (its name was one), Molecule (nerve gas and
# heroin among its molecules), and all that take a picture of the screen or read from the web.
EAPI=8
inherit flag-o-matic toolchain-funcs

DESCRIPTION="Classic screen savers from XScreenSaver, for G4 Linux's lock screen"
HOMEPAGE="https://www.jwz.org/xscreensaver/"
SRC_URI="https://www.jwz.org/xscreensaver/xscreensaver-${PV}.tar.gz"
S="${WORKDIR}/xscreensaver-${PV}"

# XScreenSaver's own terms (as Gentoo's x11-misc/xscreensaver has them), and ours for the starter
LICENSE="BSD HPND GPL-2+"
SLOT="0"
KEYWORDS="ppc"

DEPEND="
	media-libs/libglvnd[X]
	virtual/glu
	x11-libs/gdk-pixbuf:2
	x11-libs/libX11
	x11-libs/libXext
	x11-libs/libXft
	x11-libs/libXt
"
RDEPEND="${DEPEND}
	g4linux/lock
"
DEPEND+=" x11-base/xorg-proto"
BDEPEND="
	dev-lang/perl
	sys-apps/file
	sys-devel/gettext
	x11-libs/gdk-pixbuf:2
	virtual/pkgconfig
"

# NAME | what it's called | its description | its settings. Thirty frames a second at most (--delay
# is the pause between two of them, in microseconds).
SAVERS=(
	'pipes|3D Pipes|Pipes that grow through the dark, with joints and valves, until there is no room left.|"--delay", "33000",'
	'atlantis|Atlantis|Whales, dolphins and sharks swimming past, deep in the sea.|"--delay", "33000",'
	'boing|Boing Ball|The Amiga'"'"'s red and white ball of 1984, bouncing.|"--delay", "33000", "--smooth", "--lighting",'
	'glmatrix|Digital Rain|Green characters streaming down through the dark.|"--delay", "33000",'
	'moebiusgears|Möbius Gears|A ring of gears with a twist in it, every one turning the next.|"--delay", "33000",'
	'glplanet|Earth|The Earth from space, by day and by night.|"--delay", "33000", "--mode", "globe",'
)

PATCHES=(
	"${FILESDIR}/xscreensaver-${PV}-big-endian-textures.patch"
	"${FILESDIR}/xscreensaver-${PV}-cant-run-here.patch"
	"${FILESDIR}/xscreensaver-${PV}-earth.patch"
	"${FILESDIR}/xscreensaver-${PV}-pipes-stay.patch"
)

src_prepare() {
	default
	# The Earth's maps at half their size, 2048x1024: more than a screen of these Macs shows, a
	# quarter of the memory to unpack them, and a smaller download. The saver halves them further
	# where the graphics card has little memory.
	local m
	for m in earth earth_night; do
		gdk-pixbuf-thumbnailer -s 2048 "hacks/images/${m}.png" "${T}/${m}.png" || die
		[[ $(file "${T}/${m}.png") == *"2048 x 1024"* ]] || die "${m}.png isn't 2048x1024"
		mv "${T}/${m}.png" "hacks/images/${m}.png" || die
	done
}

src_configure() {
	# As Gentoo's: some of its files take __VEC__ for Apple's compiler
	filter-flags -maltivec -mabi=altivec
	append-flags -U__VEC__

	# (Not an ordinary configure script: it wants --with-X=no for some.) Without all that
	# locks, sets up or records. It ends with an error where it only means to warn (as without
	# GTK, for its settings window): the Makefiles are what counts. GLX, not EGL: it's what the
	# starter asks, and what the lock screen's other savers draw with.
	local conf=(
		--prefix="${EPREFIX}/usr"
		--build="${CBUILD}" --host="${CHOST}"
		--disable-locking
		--without-pam --without-gtk --without-motif --without-kerberos --without-systemd
		--without-elogind --without-wayland --without-gle --without-gles --without-setuid-hacks
		--with-gl --with-glx --with-xft=yes --with-pixbuf --with-jpeg=no --with-record-animation=no
		--with-hackdir="${EPREFIX}/usr/libexec/g4linux/savers-classic"
	)
	CC="$(tc-getCC)" CFLAGS="${CFLAGS}" LDFLAGS="${LDFLAGS}" ./configure "${conf[@]}"
	[[ -f hacks/glx/Makefile ]] || die "configure failed"
	grep -q '^#define HAVE_GL 1' config.h || die "XScreenSaver found no OpenGL"
}

src_compile() {
	local s name title text args
	emake -C hacks/images
	# (First what they share, as its own "make all" does; then one at a time: hacks/glx starts a make
	# of its own for each thing it misses there, and two at once get in each other's way.)
	emake -C utils
	for s in "${SAVERS[@]}"; do
		IFS='|' read -r name title text args <<< "${s}"
		emake -j1 -C hacks/glx "${name}"
		$(tc-getCC) ${CPPFLAGS} ${CFLAGS} -std=gnu11 -Wall -Wextra ${LDFLAGS} \
			-DPROGRAM="\"${EPREFIX}/usr/libexec/g4linux/savers-classic/${name}\"" -DARGS="${args}" \
			-o "${T}/${name}" "${FILESDIR}/starter.c" -lGL -lX11 || die
	done
}

src_install() {
	local s name title text args
	for s in "${SAVERS[@]}"; do
		IFS='|' read -r name title text args <<< "${s}"
		exeinto /usr/libexec/g4linux/savers-classic
		doexe "hacks/glx/${name}"
		exeinto /usr/libexec/g4linux/savers
		doexe "${T}/${name}"
		printf '[Saver]\nName=%s\nComment=%s\nOpenGL=yes\n' "${title}" "${text}" > "${T}/${name}.saver" || die
		insinto /usr/libexec/g4linux/savers
		doins "${T}/${name}.saver"
	done

	# The authors ask that their notices go with it: from each source file that is in the programs.
	local o f
	for o in hacks/glx/*.o hacks/*.o utils/*.o; do
		f="${o%.o}.c"
		[[ -f ${f} ]] || continue
		awk -v name="${f}" '
			!inside && /^[ \t]*\/\*/ { inside = 1; block = "" }
			inside { block = block $0 "\n" }
			inside && /\*\// { inside = 0; if (block ~ /[Cc]opyright|[Pp]ermission/) said = said block }
			END { if (said) print "=== " name "\n" said }' "${f}" >> "${T}/NOTICES" || die
	done
	insinto /usr/share/licenses/g4linux-savers-classic
	doins "${T}/NOTICES"
}
