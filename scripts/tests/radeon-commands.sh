#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Does another Mesa draw the same on a Radeon 9600 to X800 as the one we know? No such Mac is needed for it: Mesa's own stand-in for the Radeon's kernel
# driver (src/amd/drm-shim) runs under emulation, for the G4, and writes down everything the real r300 driver hands to the chip: the commands and what's in
# each buffer. The same bytes draw the same picture. In the forge VM, two programs at a time, in memory:
#   scripts/tests/radeon-commands.sh OLD NEW     (each: a mesa-*.gpkg.tar, or "disc" for the image's own; OLD alone: only what comes first)
# First OLD against itself, which has to be the same, and against itself with one number changed by 0.003 % (in the driver's fog), which has to be noticed.
# Then OLD against NEW, for three cards. A difference isn't an error by itself, but each has to be explained. Commands, not pictures: whether OLD draws
# rightly is for a real Mac to say. SHOW=40: more of the differences. KEEP=FOLDER: the recordings, to look at afterwards (about 100 MB).
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"; . "$ROOT/forge/lib.sh"
if [ "${1:-}" != --in ]; then
	[ $# -ge 1 ] || { sed -n 3,11p "$0"; exit 2; }
	a=(); for f in "$@"; do if [ "$f" = disc ]; then a+=("$f"); elif [ -f "$f" ]; then a+=("$(realpath "$f")"); else echo "no such package: $f"; exit 2; fi; done
	T=$(mktemp -d "$WORK/radeon-commands.XXXXXX"); [ -z "${KEEP:-}" ] || KEEP=$(realpath -m "$KEEP")
	sudo -n SHOW="${SHOW:-12}" KEEP="${KEEP:-}" nice -n 19 unshare --mount --pid --ipc --fork --kill-child --propagation private bash "$0" --in "$T" "$WORK" "$(id -u):$(id -g)" "${a[@]}"; r=$?; rmdir "$T"; exit $r
fi
T=$2 WORK=$3 me=$4; shift 4; H=$ROOT/scripts/tests/radeon-commands
mount -t tmpfs -o size=3g tmpfs "$T" && mount -t proc proc /proc && mount -t tmpfs tmpfs /tmp && mkdir -p /tmp/.X11-unix && chmod 1777 /tmp /tmp/.X11-unix && mkdir -p "$T"/{x/gl,x/bin,x/shaders,up,wk,cross,src,got} || exit 2
stop() { echo "$*"; exit 2; }
files=$WORK/buildroot-ppc/var/cache/distfiles; mesa=$(ls "$files"/mesa-2[2-9].*.tar.xz | sort -V | tail -1); demos=$(ls "$files"/mesa-demos-*.tar.xz | sort -V | tail -1)
tar xJf "$mesa" -C "$T/src" --strip-components=1 --wildcards '*/include' '*/src/util' '*/src/c11' '*/src/drm-shim' '*/src/amd/drm-shim' '*/src/amd/common/amd_family.*' && tar xJf "$demos" -C "$T/x/shaders" --strip-components=2 --wildcards '*/src/fp' '*/src/vp' '*/src/glsl' '*/src/fpglsl' '*/src/vpglsl' || exit 2
cp "$H"/* "$ROOT"/scripts/tests/gl/{fbotest,uploadtest,evicttest}.c "$T/src/"; gcc -O1 -w -o "$T/desk" "$H/desk.c" -lX11 -lm || exit 2

# ---- the stand-in with the recorder, OpenGL without a screen, and the programs, for the G4 ----
python3 -I - "$T/src" <<'P' || exit 2
import sys
d = sys.argv[1]; s = open(d + '/src/amd/drm-shim/radeon_noop_drm_shim.c').read()
for a, b in (('static ioctl_fn_t driver_ioctls[] = {', '#include "record.h"\nstatic ioctl_fn_t driver_ioctls[] = {'),
             ('[DRM_RADEON_CS] = radeon_ioctl_noop,', '[DRM_RADEON_CS] = rec_cs, [DRM_RADEON_GEM_BUSY] = radeon_ioctl_noop,'),
             # a new buffer is empty, whatever was at that place before
             ('   drm_shim_bo_init(bo, size);\n', '   drm_shim_bo_init(bo, size);\n   fallocate64(shim_device.mem_fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, bo->mem_addr, size);\n')):
    if s.count(a) != 1: sys.exit('Mesa\'s stand-in has changed: "%s" is there %d times' % (a.strip(), s.count(a)))
    s = s.replace(a, b)
open(d + '/stand-in.c', 'w').write('#define _GNU_SOURCE\n#include <fcntl.h>\n' + s)
P
cat > "$T/src/build.sh" <<'B'
cd /src || exit 2; CC="powerpc-unknown-linux-gnut64-gcc --sysroot=/sysroot -mcpu=7450 -maltivec -mabi=altivec -D_TIME_BITS=64 -D_FILE_OFFSET_BITS=64 -O2 -fPIC"
has=$(for h in PTHREAD=1 MEMFD_CREATE=1 SECURE_GETENV=1 SYSCONF=1 PROGRAM_INVOCATION_NAME=1 STRUCT_TIMESPEC FUNC_ATTRIBUTE_{FORMAT,PACKED,CONST,MALLOC} __BUILTIN_{CLZ,CLZLL,CTZ,EXPECT,FFS,FFSLL,POPCOUNT,POPCOUNTLL,UNREACHABLE,TYPES_COMPATIBLE_P}; do echo "-DHAVE_$h"; done)
F="-std=gnu11 -w -D_GNU_SOURCE $has -DUTIL_ARCH_LITTLE_ENDIAN=0 -DUTIL_ARCH_BIG_ENDIAN=1 -DPACKAGE_VERSION=\"0\" -I. -Iinclude -Isrc -Isrc/amd -Iinclude/drm-uapi $(pkg-config --cflags libdrm)"
o=; for f in stand-in.c time64.c src/drm-shim/{device,drm_shim}.c src/c11/impl/threads_posix.c src/util/{hash_table,set,ralloc,vma,log,os_misc,os_file,anon_file,u_debug,simple_mtx,futex,u_call_once,fast_urem_by_const,u_printf,memstream,rwlock,u_thread,u_process,blob,half_float,softfloat}.c; do
	[ -f $f ] || continue; n=$(basename $f .c).o; o="$o $n"; $CC $F $([ $f != time64.c ] || echo -fno-builtin) -c -o $n $f || exit 2
done
$CC -shared -o /x/radeon.so $o $(pkg-config --libs libdrm) -ldl -lpthread -lm -Wl,-z,defs || exit 2
echo 'void glBegin(unsigned m) { }' | $CC -shared -Wl,-soname,libGL-own.so -o libGL-own.so -x c - && cp -L /sysroot/usr/lib/libGL.so.1 /x/gl/libGL-own.so || exit 2
$CC -std=gnu17 -shared -Wl,-soname,libGL.so.1 -Wl,-Bsymbolic -o /x/gl/libGL.so.1 gl-on-egl.c -Wl,--no-as-needed ./libGL-own.so -lOpenGL -lEGL -lX11 -ldl || exit 2
for p in shaders scenes fbotest uploadtest evicttest; do $CC -std=gnu17 -w -o /x/bin/$p $p.c -lGL -lX11 -lm || exit 2; done
B
mount -t overlay overlay -o "lowerdir=$WORK/crossroot-amd64,upperdir=$T/up,workdir=$T/wk" "$T/cross" && mkdir -p "$T"/cross/{sysroot,src,x} && mount --bind "$WORK/buildroot-ppc" "$T/cross/sysroot" && mount -o remount,bind,ro "$T/cross/sysroot" && mount --bind "$T/src" "$T/cross/src" && mount --bind "$T/x" "$T/cross/x" && mount --rbind /dev "$T/cross/dev" || exit 2
chroot "$T/cross" /usr/bin/env -i PATH=/usr/bin:/bin PKG_CONFIG_LIBDIR=/sysroot/usr/lib/pkgconfig:/sysroot/usr/share/pkgconfig PKG_CONFIG_SYSROOT_DIR=/sysroot bash /src/build.sh || stop "The stand-in from $(basename "$mesa") can't be built as this script does it"

# ---- each Mesa in a layer over the image ----
layer() {   # NAME PACKAGE
	mkdir -p "$T/$1"; [ "$2" = disc ] || { m=$(tar tf "$2" | grep -E '/image\.tar[^/]*$' | grep -v '\.sig$') && tar xOf "$2" "$m" | zstd -dc | tar x --strip-components=1 -C "$T/$1"; } || stop "$2 can't be read"
}
layer old "$1"; [ $# = 1 ] || layer new "$2"
from=$(ls "$T"/old/usr/lib/libgallium-*.so 2>/dev/null) || from=$(ls "$WORK"/image-root/usr/lib/libgallium-*.so); layer fault "$1"; mkdir -p "$T/fault/usr/lib"
python3 -I - "$from" "$T/fault/usr/lib/$(basename "$from")" <<'P' || stop "The fault can't be planted: this driver doesn't have 1/sqrt(ln 2) once, as a double. Find another number for it"
import os, struct, sys
b = bytearray(open(sys.argv[1], 'rb').read()); k = struct.pack('>d', 1.201122408786449815); at = b.find(k)
if at < 0 or b.find(k, at + 1) >= 0: sys.exit(1)
b[at + 3] ^= 0x20; open(sys.argv[2], 'wb').write(b); os.chmod(sys.argv[2], 0o755)
P

# ---- a program over the stand-in ----
record() {   # LAYER CARD NAME WHICH PROGRAM...: into got/LAYERWHICH/CARD-NAME
	local l=$1 card=$2 n=$3 out=$T/got/$1$4/$2-$3 r=$T/run/$1$4-$2-$3; shift 4; mkdir -p "$out" "$r"; (
	mount -t tmpfs tmpfs "$r" && mkdir -p "$r"/{up,wk,m} && x=$r/m && mount -t overlay overlay -o "lowerdir=$T/$l:$WORK/image-root,upperdir=$r/up,workdir=$r/wk" "$x" || exit 2
	mount -t proc proc "$x/proc"; mount --rbind /dev "$x/dev"; mount --rbind /sys "$x/sys"; mount -t tmpfs tmpfs "$x/run"; mount -t tmpfs tmpfs "$x/tmp"; mkdir -p "$x/x" "$x/got" "$x/tmp/.X11-unix"; mount --bind "$T/x" "$x/x"; mount --bind "$out" "$x/got"; mount --bind /tmp/.X11-unix "$x/tmp/.X11-unix"
	exec 5> "$r/screen"; Xvfb -displayfd 5 -screen 0 1024x768x24 -nolisten tcp -ac -noreset > /dev/null 2>&1 & X=$!   # (it takes the first free number and says which)
	s=; for _ in $(seq 60); do s=$(cat "$r/screen"); [ -z "$s" ] || break; sleep 0.5; done; [ -n "$s" ] || exit 2
	timeout -k 3 "${LIMIT:-240}" chroot "$x" /usr/bin/env -i QEMU_CPU=7447a HOME=/root PATH=/usr/bin:/bin DISPLAY=:"$s" LD_LIBRARY_PATH=/x/gl LD_PRELOAD="/x/radeon.so /x/gl/libGL.so.1" RADEON_GPU_ID="$card" MESA_LOADER_DRIVER_OVERRIDE=r300 RADEON_THREAD=false GALLIUM_THREAD=0 \
		MESA_SHADER_CACHE_DISABLE=true __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json RECORD=/got/commands GL_ON_EGL_FRAMES="${FRAMES:-12}" G4_NO_CHECK=1 LANG=C.UTF-8 "$@" > "$out/said" 2>&1 < /dev/null & p=$!
	[ "$n" != desktop ] || { DISPLAY=:$s timeout 170 "$T/desk"; sleep 2; kill $p; }   # (the desktop's effects end when nothing is left to show)
	wait $p; [ $? != 124 ] || { echo "   $l, $n: not through in its time"; touch "$T/not-drawn"; }
	kill $X; exit 0 ); umount -l "$r"
	grep -q "ATI R" "$out/said" && [ -s "$out/commands" ] || { echo "   $l, $n: it didn't draw with r300:"; tail -3 "$out/said" | sed 's/^/      /'; touch "$T/not-drawn"; }
}
both() { wait $(jobs -p); }
wide() { record $1 $2 shaders "$3" /x/bin/shaders /x/shaders/{fp,vp,glsl,fpglsl,vpglsl} & record $1 $2 scenes "$3" /x/bin/scenes & both; }
desktop() { LIMIT=180 FRAMES=100000 record $1 $A desktop "$2" g4-compositor --debug --try; }
all() {   # LAYER WHICH: two at a time
	local S=/usr/libexec/g4linux/savers; wide $1 $A "$2"
	record $1 $A gears "$2" glxgears & record $1 $A glass "$2" $S/glass-g4 --test --seed 7 --frames 12 & both
	record $1 $A aurora "$2" $S/aurora --test --seed 7 --frames 12 & record $1 $A cross "$2" $S/southern-cross --test --seed 7 --frames 12 & both
	record $1 $A fbotest "$2" /x/bin/fbotest & record $1 $A uploadtest "$2" /x/bin/uploadtest & both
	record $1 $A evicttest "$2" /x/bin/evicttest & desktop $1 "$2" & both
}
desktops() {   # WHICH: 0 if one of its recordings of the desktop is the same as one of OLD's. Which of X's messages the effects draw in one picture isn't always the same: so up to five of each
	local t x y l=${1%-again}; for t in 0 1 2 3 4; do
		[ $t = 0 ] || { desktop old +$t & desktop $l ++$t & both; [ ! -e "$T/not-drawn" ] || return 2; }
		for x in "$T"/got/old*/$A-desktop; do for y in "$T/got/$1/$A-desktop" "$T/got/$l"++*/$A-desktop; do [ "$x" != "$y" ] && [ -d "$y" ] && python3 -I "$H/compare.py" "$x/commands" "$y/commands" 0 > "$T/words" && { head -1 "$T/words"; return 0; }; done; done
	done; python3 -I "$H/compare.py" "$T/got/old/$A-desktop/commands" "$T/got/$1/$A-desktop/commands" "$SHOW"; return 1
}
against() {   # A B: 0 if all is the same (what isn't there to be compared is no difference: the test ends)
	local d n r=0; [ ! -e "$T/not-drawn" ] || stop "FAILED: not everything was drawn (above)"
	for d in "$T/got/$2"/*; do n=$(basename "$d"); printf '   %-18s ' "$n:"; [ $n != $A-desktop ] || { desktops $2; case $? in 0) ;; 1) r=1 ;; *) stop "FAILED: the desktop can't be recorded" ;; esac; continue; }
		python3 -I "$H/compare.py" "$T/got/$1/$n/commands" "$d/commands" "$SHOW" 2>&1; case $? in 0) ;; 1) r=1 ;; *) stop "FAILED: the recordings can't be compared" ;; esac
		diff <(grep -vE "Mesa [0-9]|processor" "$T/got/$1/$n/said") <(grep -vE "Mesa [0-9]|processor" "$d/said") > "$T/words" || { echo "      it says something else:"; head -"$SHOW" "$T/words" | cut -c1-200 | sed 's/^/      /'; r=1; }
	done; return $r
}
A=0x4E50   # the PowerBooks' 9600 and 9700
echo "== OLD against itself"; all old ""; all old -again; against old old-again || stop "FAILED: the same driver doesn't do the same twice, so nothing can be said about another"
echo "== with the planted fault"; wide fault $A ""; against old fault && stop "FAILED: the fault wasn't noticed, so nothing can be said about another Mesa"; echo "   noticed, as it should be"
differ=0; [ $# = 1 ] || { all new ""; for c in 0x4150 0x4A49; do wide old $c ""; wide new $c ""; done; echo "== OLD against NEW"; against old new || differ=1; }   # (and the last eMac's 9600, and an X800)
[ -z "$KEEP" ] || { mkdir -p "$KEEP" && cp -r "$T/got/." "$KEEP/" && chown -R "$me" "$KEEP"; }
[ $# = 2 ] || { echo "== the recorder is good"; exit 0; }
[ $differ = 0 ] && echo "== the same: no Radeon is needed to try it" || echo "== NOT the same: each difference has to be explained, or a real Radeon asked"; exit $differ
