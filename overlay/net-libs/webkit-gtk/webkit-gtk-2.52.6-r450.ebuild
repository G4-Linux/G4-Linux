# Copyright 1999-2026 Gentoo Authors
# Distributed under the terms of the GNU General Public License v2

# G4 Linux: r430 is r420 with 15 more of WebKit's security fixes (0152 to 0166), less painted, moved and converted when a page scrolls
# (0041 to 0049), no GStreamer for a page's first SVG picture (0072), and a JavaScript interpreter that does less for each instruction
# (0167 to 0170). r431 is r430 with 0051: a scroll step paints its strip again, not half the page. r432 is r431 with 0178: the script
# cache's files belong to the site they were made on. r433 is r432 with 0180 to 0185 (cookies, dragged addresses, replace() without
# memory, elliptic curve keys) and 0190 to 0194 (regular expressions that gave a wrong answer). r434 is r433 with 0187 and 0188: a page kept
# in the disk cache is checked at its own server, after a redirect too, and the disk cache is emptied once. r435 is
# r434 with a Baseline JIT for PowerPC (0171, 0172, 0174 to 0176 and 0196; off unless JSC_useBaselineJIT=true asks for it), a quicker writing
# of the script cache (0177), less work for what moves, scrolls or can't be seen (0052 to 0060), and 0186. r436 is r435 with 0197
# (no styles for ::before and ::after that no rule gives any content), 0198 (a late style sheet with @supports or @keyframes
# restyles what it is about, not the page), 0199 (text in an SVG drawing no longer empties the table of fonts)
# and 0200 (the margin of a block in an inline box is neither lost nor counted twice). r437 is r436 with 0201 to 0212: scrolling lays out
# and paints less and its edges are right (that needs cairo-1.18.4-r2), a letter typed into a long text paints only what it changes, SHA-1
# takes less work, and mends for frames, columns, tables of mails, positioned boxes, filters and blurs. r438 is r437 with 0214: an underline
# knows the letters above it. r439 is r438 with 0215 and 0216: a page that has been laid out is shown before its other messages are handled,
# and a video's controls come after that. r440 is r439 with 0217 to 0230, 0232 to 0236, 0239 and 0240: pages load and restyle with less
# work (web fonts, widths of words, rules, the parser, letters, fontconfig, colour profiles, the content blocker), the interpreter does more
# by itself, the garbage collector needs fewer fences, typing repaints less, a film keeps the screen on, and the engine's processes start
# sooner. r441 is r440 without 0217 and with 0241 to 0252, 0254 to 0256, 0258, 0260 to 0266, 0268, 0270, 0274, 0276, 0278, 0280 and 0281:
# less work for tables, styles, pictures and missing fonts, JavaScript's interpreter in ten more steps, a site's next page finds what the
# one before has compiled, films and a page's own sound that broke off or ended the page, and the Baseline JIT's rules for what it compiles
# (it's still off unless JSC_useBaselineJIT=true asks for it). r442 is r441 with 0283 and 0284: typing into a forum's reply no longer lays out
# every positioned box of the thread for each letter, and a page isn't searched for links to load ahead after each change. r443 is r442
# with 0285: letters, clicks and drags reach a page that's behind with its work in the order in which they were done. r444 is built as
# a whole again, in one folder (r431 to r443 were put together from r430's pieces and new ones). So 0203 and 0213 are in it, which r443 lacks. The
# Baseline JIT, still off, takes what goes on running often (0280) and waits for a page only when it's asked to (0244).
# r445 is r444 with 0286: an animation without an end that's in view is drawn less often when its pictures take long, so it no longer keeps the processor busy.
# And with 0287: a bar or button that stays where it is while a page scrolls no longer moves along and jumps back.
# r446 is r445 with 0288 (a site's service worker is asked for with the site's own cookies), 0289 (scroll bars that can be seen) and 0290 (moving
# pictures have a share of the time).
# And with 0291 (a selection made with the mouse stays out of an editor within the editor) and 0292 (a page stops when the key does).
# r447 is r446 with 0293 (deleting stops when the key does), 0294, 0295 and 0297 (blurs), 0296 (a film's picture has its memory as long as it's there),
# 0298 (text that comes in pieces), 0299 and 0300 (films).
# And with 0301 (a frame from another site may go while a worker runs).
# r448 is r447 with 0302 (a film that goes round), 0303 to 0305 (held keys: a page stops still closer to the key's end, and a key that's held stays so when
# another is let go) and 0306 (Option with an arrow goes back only if the page leaves it; the Browser needs that).
# What each patch is: forge/portage/patches/net-libs/webkit-gtk/README.
# r449 is r448 with 0307 (a key that's held over a page's menu is still held when the menu has gone), 0308 (a film in full screen by its own
# button is seen), 0309 (a film beside a page on the disk plays) and 0312 (a page that crashes in full screen gives the screen back).
# r450 is r449 with 0313 and 0314 (a film's controls cost less while they're shown, and rest while they're hidden), 0315 (a film that's put to its very end
# is there) and 0316 (a long film in one load costs the same to its end). 0310 and 0311 are kept for later.

EAPI=8
PYTHON_REQ_USE="xml(+)"
PYTHON_COMPAT=( python3_{12..14} )
USE_RUBY="ruby32 ruby33 ruby34 ruby40"

inherit check-reqs flag-o-matic gnome2 optfeature python-any-r1 ruby-single toolchain-funcs cmake

MY_P="webkitgtk-${PV}"
DESCRIPTION="Open source web browser engine"
HOMEPAGE="https://www.webkitgtk.org"
SRC_URI="https://www.webkitgtk.org/releases/${MY_P}.tar.xz"

S="${WORKDIR}/${MY_P}"

LICENSE="LGPL-2+ BSD"
SLOT="4.1/0" # soname version of libwebkit2gtk-4.1
KEYWORDS="amd64 arm arm64 ~loong ~ppc ppc64 ~riscv ~sparc x86"

IUSE="aqua avif cpu_flags_x86_sse cpu_flags_x86_sse2 custom-cflags examples gamepad keyring +gstreamer +introspection pdf jpegxl +jumbo-build lcms seccomp spell systemd wayland X"
REQUIRED_USE="|| ( aqua wayland X )"

# Tests do not run when built from tarballs
# https://bugs.webkit.org/show_bug.cgi?id=215986
RESTRICT="test"

# Dependencies can be found in Source/cmake/OptionsGTK.cmake.
#
# * Missing WebRTC support, but ENABLE_WEB_RTC is experimental upstream.
#
# * media-libs/mesa dep is for libgbm
#
# * >=gst-plugins-opus-1.14.4-r1 for opusparse (required by MSE)
#
# * TODO: gst-plugins-base[X] is only needed when build configuration ends up
#         with GLX set, but that's a bit automagic too to fix
#
# * Cairo is only needed on big-endian systems, where Skia is not officially
#   supported (the build system will choose a backend for you). We could probably
#   hard-code a list of BE arches here, to avoid the extra dependency? But I am
#   holding out hope that this might actually get fixed before we need to do that.
#
# * dev-util/sysprof-capture is disabled because it was a new dependency in 2.46
#   and we don't need any more new problems.
#
RDEPEND="
	app-accessibility/at-spi2-core:2
	dev-db/sqlite:3
	dev-libs/expat
	dev-libs/glib:2
	dev-libs/hyphen
	dev-libs/icu:=
	dev-libs/libgcrypt:0=
	dev-libs/libtasn1:=
	dev-libs/libxml2:2=
	dev-libs/libxslt
	media-libs/fontconfig:1.0
	media-libs/freetype:2
	media-libs/harfbuzz:=[icu(+)]
	media-libs/libjpeg-turbo:0=
	media-libs/libepoxy[egl(+)]
	media-libs/libglvnd
	media-libs/libpng:0=
	media-libs/libwebp:=
	media-libs/mesa[opengl]
	media-libs/svt-av1
	media-libs/woff2
	net-libs/libsoup:3.0[introspection?]
	virtual/zlib:=
	>=x11-libs/cairo-1.18.4-r2[X?]
	x11-libs/gtk+:3[aqua?,introspection?,wayland?,X?]
	x11-libs/libdrm
	avif? ( media-libs/libavif:= )
	gamepad? ( dev-libs/libmanette )
	gstreamer? (
		media-libs/gstreamer:1.0
		media-libs/gst-plugins-base:1.0[egl,opengl,X?]
		media-plugins/gst-plugins-opus:1.0
		media-libs/gst-plugins-bad:1.0
	)
	introspection? ( >=dev-libs/gobject-introspection-1.82.0-r2:= )
	jpegxl? ( media-libs/libjxl:= )
	keyring? ( app-crypt/libsecret )
	lcms? ( media-libs/lcms:2 )
	seccomp? (
		sys-apps/bubblewrap
		sys-libs/libseccomp
		sys-apps/xdg-dbus-proxy
	)
	spell? ( app-text/enchant:2 )
	systemd? ( sys-apps/systemd:= )
	X? ( x11-libs/libX11 )
	wayland? (
		dev-libs/wayland
		dev-libs/wayland-protocols
	)
"
DEPEND="${RDEPEND}"
# Need real bison, not yacc
BDEPEND="
	${PYTHON_DEPS}
	${RUBY_DEPS}
	app-accessibility/at-spi2-core
	dev-lang/perl
	>=dev-util/gdbus-codegen-2.80.5-r1
	dev-util/glib-utils
	dev-util/gperf
	dev-util/unifdef
	sys-devel/bison
	sys-devel/gettext
	virtual/pkgconfig
	wayland? ( dev-util/wayland-scanner )
"

CHECKREQS_DISK_BUILD="18G" # and even this might not be enough, bug #417307

PATCHES=(
	# https://bugs.gentoo.org/938162, see also mycmakeargs
	"${FILESDIR}"/2.48.3-fix-ftbfs-riscv64.patch
	"${FILESDIR}"/2.50.4-disable-native-simd-on-riscv.patch
	"${FILESDIR}"/2.50.4-prefer-pthread.patch
	"${FILESDIR}"/2.52.1-documentloader-eventloop-h.patch
	"${FILESDIR}"/2.52.3-disable-nvidia-dmabuf.patch
	"${FILESDIR}"/2.52.6-no-sse2.patch
	"${FILESDIR}"/2.52.6-no-video.patch
)

pkg_pretend() {
	if [[ ${MERGE_TYPE} != "binary" ]] ; then
		if is-flagq "-g*" && ! is-flagq "-g*0" ; then
			einfo "Checking for sufficient disk space to build ${PN} with debugging CFLAGS"
			check-reqs_pkg_pretend
		fi
	fi
}

pkg_setup() {
	if [[ ${MERGE_TYPE} != "binary" ]] && is-flagq "-g*" && ! is-flagq "-g*0" ; then
		check-reqs_pkg_setup
	fi

	python-any-r1_pkg_setup
}

src_prepare() {
	# use cmake_prepare as it doesn't eapply ${PATCHES[@]}
	cmake_prepare
	gnome2_src_prepare

	# We don't want -Werror for gobject-introspection (bug #947761)
	sed -i -e "s:--warn-error::" Source/cmake/FindGI.cmake || die
}

src_configure() {
	# Respect CC, otherwise fails on prefix #395875
	tc-export CC

	if use custom-cflags; then
		# Bug 641398
		append-cppflags -DRELEASE_WITHOUT_OPTIMIZATIONS
	else
		# ODR violations, bug 915230.
		# https://bugs.webkit.org/show_bug.cgi?id=233007
		filter-lto

		# Bug 965483
		if is-flagq '-g?(gdb)?([2-9])'; then
			replace-flags '-g?(gdb)?([2-9])' -g1
			ewarn "-g2+/-ggdb* *FLAGS replaced with -g1"
		fi
	fi

	# It does not compile on alpha without this in LDFLAGS
	# https://bugs.debian.org/cgi-bin/bugreport.cgi?bug=648761
	use alpha && append-ldflags "-Wl,--no-relax"

	# Sigbuses on SPARC with mcpu and co., bug #???
	use sparc && filter-flags "-mvis"

	# https://bugs.webkit.org/show_bug.cgi?id=42070 , #301634
	use ppc64 && append-flags "-mminimal-toc"

	# Try to use less memory, bug #469942 (see Fedora .spec for reference)
	append-ldflags $(test-flags-CCLD "-Wl,--no-keep-memory")

	# Ruby situation is a bit complicated. See bug 513888
	local rubyimpl
	local ruby_interpreter=""
	local RUBY
	for rubyimpl in ${USE_RUBY}; do
		if has_version -b "virtual/rubygems[ruby_targets_${rubyimpl}(-)]"; then
			RUBY="$(type -P ${rubyimpl})"
			ruby_interpreter="-DRUBY_EXECUTABLE=${RUBY}"
		fi
	done
	# This will rarely occur. Only a couple of corner cases could lead us to
	# that failure. See bug 513888
	[[ -z ${ruby_interpreter} ]] && die "No suitable ruby interpreter found"
	# JavaScriptCore/Scripts/postprocess-asm invokes another Ruby script directly
	# so it doesn't respect RUBY_EXECUTABLE, bug #771744.
	sed -i -e "s:#!/usr/bin/env ruby:#!${RUBY}:" $(grep -rl "/usr/bin/env ruby" Source/JavaScriptCore || die) || die

	# TODO: Check Web Audio support
	# should somehow let user select between them?
	local mycmakeargs=(
		-DPython_EXECUTABLE="${PYTHON}"
		${ruby_interpreter}
		# If bubblewrap[suid] then portage makes it go-r and cmake find_program fails with that
		-DBWRAP_EXECUTABLE:FILEPATH="${EPREFIX}"/usr/bin/bwrap
		-DDBUS_PROXY_EXECUTABLE:FILEPATH="${EPREFIX}"/usr/bin/xdg-dbus-proxy
		-DPORT=GTK
		# Source/cmake/WebKitFeatures.cmake
		-DENABLE_API_TESTS=OFF
		-DENABLE_BUBBLEWRAP_SANDBOX=$(usex seccomp)
		-DENABLE_DRAG_SUPPORT=ON
		-DENABLE_GAMEPAD=$(usex gamepad)
		-DENABLE_GEOLOCATION=ON # Runtime optional (talks over dbus service)
		-DENABLE_MINIBROWSER=$(usex examples)
		-DENABLE_PDFJS=$(usex pdf)
		-DENABLE_SPEECH_SYNTHESIS=OFF
		-DENABLE_SPELLCHECK=$(usex spell)
		-DENABLE_TOUCH_EVENTS=ON
		-DENABLE_UNIFIED_BUILDS=$(usex jumbo-build)
		-DENABLE_VIDEO=$(usex gstreamer)
		-DENABLE_WEB_AUDIO=$(usex gstreamer)
		-DENABLE_WEB_CODECS=$(usex gstreamer) # https://bugs.webkit.org/show_bug.cgi?id=269147
		# Since 2.44 the GTK4(6.0) SLOT also
		# ships the WebKitWebDriver binary; WebKitWebDriver is an automation
		# tool for web developers, which lets  one control the browser via
		# WebDriver API - only one SLOT can ship it
		-DENABLE_WEBDRIVER=OFF
		# No WebGL on G4 Linux (GL 1.5 can't run it; Browser and Mail turned it off anyway): this
		# leaves ANGLE out of the build. OffscreenCanvas keeps its 2D context.
		-DENABLE_WEBGL=OFF
		-DUSE_AVIF=$(usex avif)
		# Source/cmake/GStreamerDependencies.cmake
		-DENABLE_MEDIA_TELEMETRY=OFF
		-DUSE_GSTREAMER=$(usex gstreamer)
		-DUSE_GSTREAMER_WEBRTC=OFF # https://bugs.webkit.org/show_bug.cgi?id=235885
		# Source/cmake/OptionsGTK.cmake
		-DENABLE_DOCUMENTATION=OFF
		-DENABLE_INTROSPECTION=$(usex introspection)
		-DENABLE_JOURNALD_LOG=$(usex systemd)
		-DENABLE_QUARTZ_TARGET=$(usex aqua)
		-DENABLE_WAYLAND_TARGET=$(usex wayland)
		-DENABLE_X11_TARGET=$(usex X)
		-DUSE_GBM=ON
		-DUSE_GTK4=OFF
		-DUSE_JPEGXL=$(usex jpegxl)
		-DUSE_LCMS=$(usex lcms)
		-DUSE_LIBBACKTRACE=OFF
		-DUSE_LIBDRM=ON
		-DUSE_LIBHYPHEN=ON
		-DUSE_LIBSECRET=$(usex keyring)
		-DUSE_SYSPROF_CAPTURE=OFF
		-DUSE_WOFF2=ON
	)

	# Do our best to support x86 machines lacking SSE,
	# https://bugs.gentoo.org/730044
	if use x86; then
		if use cpu_flags_x86_sse2; then
			# These are normally added by the build system, but our
			# patch changes the way an x86 CPU is detected, bypassing
			# that addition.
			append-flags "-msse2 -mfpmath=sse"
		elif use cpu_flags_x86_sse; then
			# If you have SSE1 but not SSE2, these are needed to
			# avoid static_assert failures.
			append-flags "-msse -mfpmath=sse"
		else
			# Neither? This is reportedly crashy, but better than
			# nothing if you really don't have the hardware.
			mycmakeargs+=( -DENABLE_WEBGL=OFF )
			append-cppflags -DSKCMS_HAS_MUSTTAIL=0
		fi
	fi

	if use ppc; then
		# G4 Linux: JavaScriptCore's LLInt in PowerPC assembly (instead of the C_LOOP) with the
		# RegExp JIT on and the Baseline JIT off by default (forge/portage/patches 0030-0040).
		# JSC_useJIT=false turns the JIT off at run time (Browser's menu does it for new pages).
		# The engine's processes look into the libraries with the most of their names first (0239; scripts/browser/library-order.py).
		local first=$(sed -n 's/^lib\(.*\)\.so\..*/\1/p' "${FILESDIR}"/first-libraries | tr '\n' ';')
		[[ ${first} ]] || die "files/first-libraries is empty"
		mycmakeargs+=(
			-DWEBKIT_FIRST_LIBRARIES="${first%;}"
			-DENABLE_C_LOOP=OFF
			-DENABLE_JIT=ON
			-DENABLE_DFG_JIT=OFF
			-DENABLE_FTL_JIT=OFF
			-DENABLE_WEBASSEMBLY=OFF
			-DENABLE_SAMPLING_PROFILER=OFF
		)
	fi

	if use riscv || use ppc64; then
		# https://bugs.gentoo.org/970556
		# https://bugs.webkit.org/show_bug.cgi?id=305745
		append-cppflags -DSKCMS_HAS_MUSTTAIL=0
	fi

	if use riscv; then
		# Workaround for bug 938162 (upstream bug 271371).
		mycmakeargs+=(
			-DENABLE_WEBASSEMBLY=OFF
		)
	fi

	# https://bugs.gentoo.org/761238
	append-cppflags -DNDEBUG

	WK_USE_CCACHE=NO cmake_src_configure
}

pkg_postinst() {
	optfeature "geolocation service (used at runtime if available)" "app-misc/geoclue"
	optfeature "Common Multimedia codecs" "media-plugins/gst-plugins-meta"
	optfeature "VAAPI encoding support" "media-libs/gst-plugins-bad[vaapi]"
	optfeature "MPEG-DASH support" "media-plugins/gst-plugins-dash"
	optfeature "HTTP live streaming (HLS) support" "media-plugins/gst-plugins-hls"
}
