#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# A small PNG whose packed texts unpack to gigabytes mustn't take a Mac's memory, and every other PNG must look as it did.
# gdk-pixbuf is built for this machine twice, as it comes and with forge/portage/patches, with the libpng that the Macs have. Both
# read two such files, pictures of every depth and kind of colour, interlaced or not, with texts and a colour profile, large ones
# whose pixels are in one piece (libpng holds every piece's length to the same limit), gdk-pixbuf's own test pictures, and this
# repository's; then gdk-pixbuf's own tests run on the patched one. (gio_sniffing off: GIO calls an animated PNG image/apng, which gdk-pixbuf
# then has no loader for, before and after.) In the forge VM, some minutes; nothing on a screen.
#   scripts/tests/pixbuf-png-texts.sh [FOLDER...]        (FOLDER: more PNGs to compare)
set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd); BR=${G4_BUILDROOT:-$HOME/work/buildroot-ppc}; bad=0
W=$(mktemp -d "$HOME/work/pixbuf-png.XXXXXX") || exit 1; trap 'rm -rf "${W:?}"' EXIT; export TMPDIR=$W
ok() { echo "ok    $1"; }
no() { echo "FAIL  $1${2:+: $2}"; bad=1; }
src=$(ls "$BR"/var/cache/distfiles/gdk-pixbuf-[0-9]*.tar.xz 2>/dev/null | sort -V | tail -1)
[ -f "$src" ] || { echo "no gdk-pixbuf in $BR/var/cache/distfiles" >&2; exit 2; }
png=$(ls "$BR"/var/cache/distfiles/libpng-1.6.*.tar.xz 2>/dev/null | sort -V | tail -1); [ -f "$png" ] || { echo "no libpng in $BR/var/cache/distfiles" >&2; exit 2; }
mkdir "$W/png" && tar xf "$png" -C "$W/png" --strip-components=1 && (cd "$W/png" && ./configure --prefix="$W/libpng" --disable-static && make -j3 && make install) > "$W/png.log" 2>&1 ||
	{ echo "libpng doesn't build: $(tail -2 "$W/png.log")" >&2; exit 2; }
export PKG_CONFIG_PATH=$W/libpng/lib/pkgconfig LD_LIBRARY_PATH=$W/libpng/lib
echo "      ${src##*/}, libpng $(pkg-config --modversion libpng)"

cat > "$W/load.c" <<'C'
/* load memory HOW FILE: open it, and the most memory that took, in MB. load all: each file named on standard input, both ways: its
 * size, its pixels' checksum, its texts' and its profile's. Each in a process of its own, with 1.5 GB: some of gdk-pixbuf's are meant to fail. */
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
static GdkPixbuf *load(const char *how, const char *file, GError **e)
{
	if (!strcmp(how, "file"))
		return gdk_pixbuf_new_from_file(file, e);
	GdkPixbufLoader *l = gdk_pixbuf_loader_new();
	char *d = NULL; gsize n = 0, i;
	g_file_get_contents(file, &d, &n, NULL);
	for (i = 0; i < n; i += 4096)
		if (!gdk_pixbuf_loader_write(l, (guchar *)d + i, MIN(4096, n - i), e))
			break;
	gdk_pixbuf_loader_close(l, e && !*e ? e : NULL);
	GdkPixbuf *p = e && *e ? NULL : gdk_pixbuf_loader_get_pixbuf(l);
	if (p)
		g_object_ref(p);
	g_object_unref(l);
	g_free(d);
	return p;
}
int main(int c, char **v)
{
	if (c > 3) {
		struct rlimit l = {3000u << 20, 3000u << 20}; struct rusage r;
		setrlimit(RLIMIT_AS, &l);
		GError *e = NULL; int w = 0, h = 0;
		if (!strcmp(v[2], "info")) {
			gdk_pixbuf_get_file_info(v[3], &w, &h);
		} else {
			GdkPixbuf *p = load(v[2], v[3], &e);
			w = p ? gdk_pixbuf_get_width(p) : 0; h = p ? gdk_pixbuf_get_height(p) : 0;
		}
		getrusage(RUSAGE_SELF, &r);
		printf("%dx%d %ld\n", w, h, r.ru_maxrss / 1024);
		return 0;
	}
	char f[4096];
	while (fgets(f, sizeof f, stdin)) {
		f[strcspn(f, "\n")] = 0;
		for (int k = 0; k < 2; k++) {
			int status = 0;
			fflush(stdout);
			pid_t child = fork();
			if (child) {
				waitpid(child, &status, 0);
				if (!WIFEXITED(status) || WEXITSTATUS(status))
					printf("%s %d: ended with %d\n", f, k, status);
				continue;
			}
			struct rlimit l = {1500u << 20, 1500u << 20};
			setrlimit(RLIMIT_AS, &l);
			GError *e = NULL;
			GdkPixbuf *p = load(k ? "bits" : "file", f, &e);
			if (!p) {
				printf("%s %d: %s\n", f, k, e ? e->message : "nothing");
				fflush(stdout); _exit(0);      /* (not exit(): that puts the list, which we share, back to where we had read it) */
			}
			GChecksum *s = g_checksum_new(G_CHECKSUM_SHA256);
			int w = gdk_pixbuf_get_width(p), h = gdk_pixbuf_get_height(p), n = gdk_pixbuf_get_n_channels(p);
			for (int y = 0; y < h; y++)
				g_checksum_update(s, gdk_pixbuf_read_pixels(p) + y * gdk_pixbuf_get_rowstride(p), w * n);
			printf("%s %d: %dx%dx%d %.16s", f, k, w, h, n, g_checksum_get_string(s));
			g_checksum_free(s);
			GHashTable *o = gdk_pixbuf_get_options(p);
			GList *names = g_list_sort(g_hash_table_get_keys(o), (GCompareFunc)strcmp);
			for (GList *i = names; i; i = i->next) {
				const char *t = g_hash_table_lookup(o, i->data);
				char *sum = g_compute_checksum_for_string(G_CHECKSUM_MD5, t, -1);
				printf(" %s=%zu/%.8s", (char *)i->data, strlen(t), sum);
				g_free(sum);
			}
			g_list_free(names); g_hash_table_unref(o);
			printf("\n");
			fflush(stdout); _exit(0);
		}
	}
	return 0;
}
C
python3 -I - "$W" <<'P'
import os, random, struct, sys, zlib
out = sys.argv[1]; rnd = random.Random(27); os.mkdir(out + "/made")
def chunk(t, d): return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
def packed(key, text): return chunk(b"zTXt", key + b"\0\0" + zlib.compress(text, 9))
def profile(n, space):      # the least that libpng takes for a colour profile
    p = bytearray(rnd.randbytes(n)); p[0:4] = struct.pack(">I", n); p[8:24] = b"\x02\x40\0\0mntr" + space + b"XYZ "
    p[36:40] = b"acsp"; p[64:80] = struct.pack(">IIII", 0, 0xf6d6, 0x10000, 0xd32d); p[128:132] = bytes(4)
    return chunk(b"iCCP", b"profile\0\0" + zlib.compress(bytes(p)))
ADAM7 = (0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)
def png(name, w, h, depth, colour, lace, before=b"", after=b"", level=9):
    ch = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour]; top = (1 << depth) - 1
    px = [[rnd.randint(0, top) for _ in range(w * ch)] for _ in range(h)]
    raw = bytearray()
    for x0, y0, dx, dy in ADAM7 if lace else ((0, 0, 1, 1),):
        if x0 >= w or y0 >= h: continue
        for y in range(y0, h, dy):
            v = [px[y][x * ch + k] for x in range(x0, w, dx) for k in range(ch)]
            raw.append(0)
            if depth == 16: raw += struct.pack(">%dH" % len(v), *v)
            else:
                per = 8 // depth; v += [0] * (-len(v) % per)
                for i in range(0, len(v), per):
                    b = 0
                    for s in v[i:i + per]: b = b << depth | s
                    raw.append(b)
    d = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, colour, 0, 0, lace)) + before
    if colour == 3: d += chunk(b"PLTE", rnd.randbytes(3 * (top + 1))) + chunk(b"tRNS", rnd.randbytes((top + 1) // 2 + 1))
    d += chunk(b"IDAT", zlib.compress(bytes(raw), level)) + after + chunk(b"IEND", b"")
    open(out + "/" + name + ".png", "wb").write(d); return len(d)
texts = chunk(b"tEXt", b"Title\0A picture") + chunk(b"tEXt", b"Thumb::URI\0file:///home/aroha/x.png") + chunk(b"tEXt", b"Thumb::MTime\x001766400000")
texts += packed(b"Comment", b"abc " * 25000) + chunk(b"iTXt", b"Author\0\0\0en\0Author\0" + "Ngaio Tūī".encode()) + chunk(b"pHYs", struct.pack(">IIB", 5669, 5669, 1))
n = 0
for colour, depths in (0, (1, 2, 4, 8, 16)), (2, (8, 16)), (3, (1, 2, 4, 8)), (4, (8, 16)), (6, (8, 16)):
    for depth in depths:
        for lace in 0, 1:
            for plain in 0, 1:
                p = b"" if plain else profile(3144, b"GRAY" if colour in (0, 4) else b"RGB ")
                png("made/%d-%d-%d-%d" % (colour, depth, lace, plain), 61, 47, depth, colour, lace, p + (b"" if plain else texts), b"" if plain else packed(b"After", b"later " * 999)); n += 1
png("made/many-texts", 40, 30, 8, 2, 0, b"".join(chunk(b"tEXt", b"k%d\0value %d" % (i, i)) for i in range(60)))
png("made/long-text-and-profile", 40, 30, 8, 6, 0, profile(400000, b"RGB ") + packed(b"Long", b"0123456789" * 40000))
png("made/not-packed", 900, 700, 8, 2, 0, texts, level=0)       # (its pixels in one piece of 1.9 MB)
# Large ones, of noise: their pixels in one piece. What's packed in blocks of 100 bytes takes more room than the pixels themselves.
def blocks(raw): return b"\x78\x01" + b"".join(struct.pack("<BHH", i + 100 >= len(raw), len(raw[i:i + 100]), len(raw[i:i + 100]) ^ 0xffff) + raw[i:i + 100]
                                              for i in range(0, len(raw), 100)) + struct.pack(">I", zlib.adler32(raw))
def noise(w, h, depth, lace):
    return b"".join(b"\0" + rnd.randbytes(len(range(x0, w, dx)) * 3 * depth // 8) for x0, y0, dx, dy in (ADAM7 if lace else ((0, 0, 1, 1),)) for _ in range(y0, h, dy))
def large(name, w, h, depth, lace, before=b"", after=b"", pack=lambda raw: zlib.compress(raw, 1)):
    d = pack(noise(w, h, depth, lace))
    open(out + "/" + name + ".png", "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, 2, 0, 0, lace)) + before + chunk(b"IDAT", d) + after + chunk(b"IEND", b""))
    print("      %s.png: %d x %d, its pixels in one piece of %.1f MB" % (name.split("/")[-1], w, h, len(d) / 1e6))
exif = b"MM\0*\0\0\0\x08\0\0\0\0\0\0"
for depth in 8, 16:
    for lace in 0, 1: large("made/large-%d-%s" % (depth, "interlaced" if lace else "plain"), 1600, 1200, depth, lace, texts)
large("made/large-blocks", 1200, 900, 8, 0, pack=blocks); large("made/large-blocks-interlaced", 1200, 900, 8, 1, pack=blocks); large("made/large-exif", 1200, 900, 8, 0, chunk(b"eXIf", exif))
part = lambda n, w, h: chunk(b"fcTL", struct.pack(">IIIIIHHBB", n, w, h, 0, 0, 1, 10, 0, 0))      # (an animated one: its still picture is what's read)
large("made/large-animated", 1200, 900, 8, 0, chunk(b"acTL", struct.pack(">II", 3, 0)) + part(0, 1200, 900),
      b"".join(part(2 * k - 1, 1200, 900) + chunk(b"fdAT", struct.pack(">I", 2 * k) + zlib.compress(noise(1200, 900, 8, 0), 1)) for k in (1, 2)))
os.mkdir(out + "/over")     # what's too long in these two is left out, and the picture is as it was
large("over/profile-of-700-KB", 1200, 900, 8, 0, profile(700000, b"RGB ") + texts); large("over/exif-of-700-KB", 1200, 900, 8, 0, texts + chunk(b"eXIf", exif + rnd.randbytes(700000)))
z = zlib.compress(b"a" * 7900000, 9)
for name, k in ("few", 60), ("many", 900):
    s = png(name, 40, 30, 8, 2, 0, b"".join(chunk(b"zTXt", b"k%d\0\0" % i + z) for i in range(k)))
    print("      %s.png: %d KB, %d texts of 7.9 MB each when unpacked" % (name, s // 1024, k))
P
export GIO_USE_VFS=local G_MESSAGES_DEBUG=
for v in was now; do
	mkdir "$W/$v" && tar xf "$src" -C "$W/$v" --strip-components=1 || exit 1
	[ $v = was ] || for p in "$REPO"/forge/portage/patches/x11-libs/gdk-pixbuf/*.patch; do
		(cd "$W/now" && patch -s -p1 < "$p") && ok "${p##*/} fits" || { no "${p##*/} doesn't fit"; exit 1; }
	done
	(cd "$W/$v" && meson setup b --buildtype=release -Dbuiltin_loaders=all -Dothers=enabled -Dglycin=disabled -Dgio_sniffing=false -Dintrospection=disabled \
		-Dman=false -Dinstalled_tests=false -Dtests=true && ninja -j3 -C b) > "$W/$v.log" 2>&1 || { no "$v builds" "$(tail -3 "$W/$v.log")"; exit 1; }
	L=$W/$v/b/gdk-pixbuf
	gcc -O1 -Wall -I"$W/$v" -I"$W/$v/b" -o "$W/load-$v" "$W/load.c" $(pkg-config --cflags gio-2.0) -L"$L" -l:libgdk_pixbuf-2.0.so.0 $(pkg-config --libs gobject-2.0) || exit 1
done
[ "$(grep -c 'io-png.c.*warning:' "$W/now.log")" = 0 ] && ok "io-png.c compiles without a warning" || no "io-png.c" "$(grep 'io-png.c.*warning:' "$W/now.log" | head -2)"
load() { local v=$1; shift; LD_LIBRARY_PATH=$W/$v/b/gdk-pixbuf:$W/libpng/lib timeout 400 "$W/load-$v" "$@"; }

for f in few many; do for how in info file bits; do
	was=$(load was memory $how "$W/$f.png" 2>/dev/null) || was="${was:-not opened, all of 3000 MB used}"; now=$(load now memory $how "$W/$f.png" 2>&1)
	[ "${now% *}" = 40x30 ] && [ "${now#* }" -lt 64 ] && ok "$f.png, $how: ${now#* } MB (as it comes: ${was#* }$([[ $was = *used ]] || echo " MB"))" || no "$f.png, $how" "$now"
done; done

{ find "$W/made" "$W/was/tests" -name '*.png'; find "$REPO" -path "$REPO/out" -prune -o -name '*.png' -print; for d in "$@"; do find "$d" -name '*.png'; done; } | sort > "$W/list"
for v in was now; do load $v all < "$W/list" > "$W/$v.txt" 2> "$W/$v.err" || no "the ordinary pictures, $v" "$(tail -1 "$W/$v.err")"; done
n=$(wc -l < "$W/list"); r=$(wc -l < "$W/now.txt")
[ "$n" -gt 60 ] && [ "$r" = $((2 * n)) ] && cmp -s "$W/was.txt" "$W/now.txt" && ok "$n other PNGs, read whole and bit by bit: the same pixels, texts and profiles" ||
	no "$n other PNGs ($r of $((2 * n)) read)" "$(diff "$W/was.txt" "$W/now.txt" | head -4)"
full=$(grep -c "/made/.*icc-profile=.*Author=.*Comment=100000/.*Title=" "$W/now.txt"); [ "$full" = 60 ] && ok "the made ones' texts and profiles are there" || no "the made ones' texts and profiles" "$full of 60"
long=$(grep -cE "long-text.*icc-profile=5333[0-9]{2}/.*tEXt::Long=400000/|many-texts.*tEXt::k59=" "$W/now.txt"); [ "$long" = 4 ] && ok "...and 60 texts, a text of 400,000 letters and a profile of 400 KB" || no "60 texts, or a long one" "$long of 4: $(grep -E 'long-text|many-texts' "$W/now.txt" | cut -c1-300 | head -2)"

big=$(grep -c "/made/large-.*1[26]00x[0-9]*x3 " "$W/now.txt"); [ "$big" = 16 ] && ok "...among them 8 large ones, whose pixels are in one piece" || no "the large ones" "$big of 16"
for v in was now; do find "$W/over" -name '*.png' | sort | load $v all > "$W/$v.over" 2>&1; sed 's/ icc-profile=[^ ]*//' "$W/$v.over" > "$W/$v.over2"; done
[ "$(grep -c '1200x900x3 .*Title=' "$W/now.over2")" = 4 ] && cmp -s "$W/was.over2" "$W/now.over2" && [ "$(grep -c icc-profile= "$W/now.over")" = 0 ] &&
	ok "a colour profile and camera's notes of 700 KB are left out, and their pictures are the same" || no "a profile, or camera's notes, of 700 KB" "$(diff "$W/was.over2" "$W/now.over2" | head -3; cut -c1-120 "$W/now.over")"

for v in was now; do (cd "$W/$v" && meson test -C b --no-rebuild -t 8 --num-processes 3) > "$W/$v.tests" 2>&1; done
sum() { sed -nE 's/^(Ok|Fail|Expected Fail|Unexpected Pass|Skipped|Timeout): +([0-9]+).*/\1 \2/p' "$W/$1.tests" | tr '\n' ' '; }
wrong() { grep -E ' (FAIL|TIMEOUT|ERROR)' "$W/$1.tests" | grep -oE '(pixbuf|animation|cve)[a-z0-9-]*' | sort -u | tr '\n' ' '; }
if [ -z "$(sum now)" ]; then no "gdk-pixbuf's own tests didn't run" "$(tail -2 "$W/now.tests")"
elif [ -z "$(wrong now)" ]; then ok "gdk-pixbuf's own tests: $(sum now)"
else no "gdk-pixbuf's own tests: $(sum now)" "$(wrong now)(as it comes: $(wrong was))"; fi
for t in pixbuf-icc pixbuf-dpi pixbuf-fail pixbuf-reftest pixbuf-save pixbuf-stream; do grep -qE "$t +OK" "$W/now.tests" || no "gdk-pixbuf's $t" "$(grep -E "$t " "$W/now.tests" | head -1)"; done
[ $bad = 0 ] && echo "pixbuf-png-texts: all passed" || echo "pixbuf-png-texts: FAILED"
exit $bad
