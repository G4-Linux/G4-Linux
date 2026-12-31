#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# For varargs.sh, among the cross compiler's own files: the plugin, the program that asks the libraries for their properties (/w/props), the planted faults, and then every C and C++ source in /w/src, as its Makefile has it built
CC="powerpc-unknown-linux-gnut64-gcc --sysroot=/sysroot -mcpu=7450 -maltivec -mabi=altivec -D_TIME_BITS=64 -D_FILE_OFFSET_BITS=64"; gst=$(pkg-config --cflags gstreamer-1.0); ln -s /k/cc-check /w/cxx-check
g++ -shared -fPIC -fno-rtti -O1 -I"$(powerpc-unknown-linux-gnut64-gcc -print-file-name=plugin)/include" -o /w/varargs.so /k/varargs.cc || exit 2
$CC -O1 -Wall $gst -c -o /w/props.o /k/props.c && powerpc-unknown-linux-gnut64-gcc -o /w/props /w/props.o -L/w/link -Wl,--allow-shlib-undefined -lgstreamer-1.0 -lgobject-2.0 -lglib-2.0 || exit 2
cp /k/faults.c /w/faults.cc; plugin="-fsyntax-only -fplugin=/w/varargs.so -fplugin-arg-varargs-out=/w/faults.json $gst $(pkg-config --cflags gtk+-3.0)"
$CC -w $plugin /k/faults.c && ${CC/-gcc/-g++} -w -fpermissive $plugin /w/faults.cc || exit 2
cd /w/src || exit 2; touch /w/calls.json /w/said /w/read /w/failed
tools=(CC=/k/cc-check CXX=/w/cxx-check PKG_CONFIG=pkg-config AR=true OBJCOPY=true READELF=true RANLIB=true STRIP=true)
for m in $(find . -name Makefile | sort); do make -j"${JOBS:-3}" -k -B -C "${m%/Makefile}" "${tools[@]}" > /dev/null 2>&1; done
# what no Makefile makes by itself (scripts/tests has sources of other projects' kinds: only those that a Makefile makes)
F=$(for p in gtk+-3.0 gstreamer-1.0 webkit2gtk-4.1 libsoup-3.0 json-glib-1.0 sqlite3 libxml-2.0 x11 xi xrandr libdrm; do pkg-config --cflags $p 2>/dev/null; done | tr '\n' ' ')
left() { comm -13 <(xargs -r realpath -m < /w/read | sort -u) <(find /w/src -name '*.c' -o -name '*.cc' | sort); }
given() { case $1 in */savers-classic/files/starter.c) echo '-DPROGRAM="saver" -DARGS="1",' ;; esac; }   # what its ebuild gives a source, by name
for s in $(left); do case $s in */xf86-video-r128/*|/w/src/kernel/*|/w/src/scripts/*) ;; *) (cd "$(dirname "$s")" && /k/cc-check -std=gnu11 -D_GNU_SOURCE $(given "$s") $F -I. -I.. -I../.. -I/w/src/apps -I/w/src/shell -c "$(basename "$s")") ;; esac; done
# (the shutdown screen's words are drawn by a tool that has to run while it's built; the kernel's and the X driver's own sources need theirs)
echo "   $(xargs -r realpath -m < /w/read | sort -u | wc -l) sources read"; { xargs -r realpath -m < /w/failed; left; } | sort -u | sed 's|^/w/src/||' | grep -vE '^(scripts/|splash/|kernel/|overlay/x11-drivers/)' > /w/unread; sed 's/^/   not read to its end: /' /w/unread
grep -hE 'warning:.*\[-Wformat=\]|warning:.*Wformat-extra' /w/said | sort -u | sed 's/^/   the compiler says: /'
exit 0
