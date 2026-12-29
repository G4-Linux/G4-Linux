# Copyright 2026 The G4 Linux Project
# Distributed under the terms of the GNU General Public License v2

# ioquake3, the engine of the App Store's Quake III Arena (games-fps/quake3): SDL 2 and
# OpenGL 1, with the game's own code compiled for the G4 (the code in the free version is too
# old for this engine). Its sound is mixed by the engine itself, as in the original. Without
# voice chat, downloads from game servers and the renderer for newer chips. From its
# development tree of 27 December 2026.

EAPI=8

inherit cmake

COMMIT="d145e39361b1463814d27476c319438b9e65877e"
DESCRIPTION="The Quake III Arena engine, kept up by the ioquake3 project"
HOMEPAGE="https://ioquake3.org/"
SRC_URI="https://github.com/ioquake/ioq3/archive/${COMMIT}.tar.gz -> ${P}.tar.gz"
S="${WORKDIR}/ioq3-${COMMIT}"

LICENSE="GPL-2+"
SLOT="0"
KEYWORDS="~ppc"

DEPEND="
	media-libs/libjpeg-turbo:=
	media-libs/libogg
	media-libs/libsdl2[joystick,opengl,sound,video]
	media-libs/libvorbis
	media-libs/opus
	media-libs/opusfile
	virtual/opengl
	virtual/zlib:=
"
RDEPEND="${DEPEND}"
BDEPEND="virtual/pkgconfig"

src_configure() {
	local mycmakeargs=(
		-DBUILD_SERVER=OFF
		-DBUILD_RENDERER_GL2=OFF
		-DBUILD_GAME_QVMS=OFF
		-DUSE_RENDERER_DLOPEN=ON
		-DUSE_VOIP=OFF
		-DUSE_MUMBLE=OFF
		-DUSE_HTTP=OFF
		-DUSE_OPENAL=OFF
		-DUSE_INTERNAL_LIBS=OFF
		-DUSE_INTERNAL_SDL=OFF
		-DUSE_INTERNAL_ZLIB=OFF
		-DUSE_INTERNAL_JPEG=OFF
		-DUSE_INTERNAL_OGG=OFF
		-DUSE_INTERNAL_VORBIS=OFF
		-DUSE_INTERNAL_OPUS=OFF
	)
	cmake_src_configure
}

src_install() {
	local out
	out=$(dirname "$(find "${BUILD_DIR}" -name renderer_opengl1.so -type f)") || die
	# (The engine looks for its renderer beside itself.)
	exeinto /usr/lib/ioquake3
	doexe "${out}"/{ioquake3,renderer_opengl1.so}
	# (Each game's folder gets links to these: games-fps/quake3 sees to that.)
	exeinto /usr/lib/ioquake3/native
	doexe "${out}"/baseq3/{cgame,qagame,ui}.so
	dodoc ChangeLog README.md
}
