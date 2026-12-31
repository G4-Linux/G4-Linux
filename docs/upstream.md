# Fixes to send upstream

G4 Linux carries these fixes as Portage patches. Each one is a bug in the upstream
project on any big-endian machine (32- or 64-bit PowerPC, s390x and others), and
each is small. They are written up here so they can be sent to the projects; they
have not been sent yet.

Gentoo masked WebKitGTK's dependants on big-endian on 2026-12-03
(`profiles/features/big-endian/package.use.mask`, "net-libs/webkit-gtk
casualties"), so these may help well beyond G4 Linux.

## WebKit (bugs.webkit.org, component WebCore or JavaScriptCore)

All four are in `forge/portage/patches/net-libs/webkit-gtk/`, against WebKitGTK 2.52.6.
`scripts/tests/browser/checks.js` and `scripts/tests/webkit-be.html` show each one, and
show it fixed, on PowerPC (run in the preview: PowerPC code under emulation).

1. **CompactVariant puts its alternatives in the bytes that hold its tag.**
   `0002-compactvariant-big-endian.patch`, `Source/WTF/wtf/CompactVariantOperations.h`.
   `encodedPayload()` builds an alternative of up to four bytes with placement new at
   the start of a `uint64_t`, and keeps the index in bits 48 to 55 and asserts the top
   byte is clear. On a big-endian machine the start of the word is its top bytes, so
   any non-zero value fails the `RELEASE_ASSERT`, and a release build aborts without a
   word (`CRASH()` is `std::abort()`). Every `Style::LengthPercentage`, which means any
   rounded corner or positioned gradient stop, crashes the web process: Google, and
   most of the web. The fix builds and reads the alternative in the word's low-order
   bytes on big-endian machines. A test program built with WebKit's own flags aborts
   on "14px" before the fix and passes after it.

2. **The SIMD scanners read 16-bit characters' bytes the wrong way round.**
   `0001-simd-big-endian.patch`. `SIMD::findInterleaved` (SIMDHelpers.h) and
   `Uint8Array.fromHex`'s 16-bit path load characters with `vld2q_u8` and treat
   `val[0]` as the low bytes, which is true only on little-endian machines. The HTML
   fragment parser's fast path then never finds a `<` in a string holding any
   character beyond Latin-1: `innerHTML` with a curly apostrophe, an emoji or Cyrillic
   shows its tags as text. Also in that patch: `fromHex`'s 8-bit decoder and `toHex`
   read 16-bit lanes as byte pairs, so "41" decoded as 0x14 and each byte's digits
   came out swapped. Fixed with a swap of `val[0]` and `val[1]`, and `vrev16q_u8`, on
   big-endian machines only.

3. **Canvas pixels and software filters use the wrong byte order with Cairo.**
   `0003-cairo-pixels-big-endian.patch`, `Source/WebCore/platform/graphics/PixelBufferConversion.cpp`.
   The Cairo backend calls its surfaces `PixelFormat::BGRA8`, but they are
   native-endian ARGB words: on big-endian machines their bytes are A, R, G, B.
   `getImageData` returned orange (200, 60, 20) as (253, 246, 179, 20), and CSS
   filters drawn in software were wrong too. The fix reverses each pixel's bytes in
   the unaccelerated conversion when a side is Cairo's.

4. **The AVIF decoder writes BGRA into ARGB words.**
   `0004-avif-big-endian.patch`, `Source/WebCore/platform/image-decoders/avif/AVIFImageReader.cpp`.
   Same cause as 3: on big-endian machines it asks libavif for `AVIF_RGB_FORMAT_ARGB`.

## GStreamer (gitlab.freedesktop.org/gstreamer/gstreamer, gst-plugins-base)

`forge/portage/patches/media-libs/gst-plugins-base/0001-no-orc-pixel-order-big-endian.patch`,
`gst-libs/gst/video/video-converter.c`, against 1.26.11.

On big-endian machines the converter swaps its I420 and A420 to ARGB and BGRA functions
(`#if G_BYTE_ORDER == G_LITTLE_ENDIAN`, five places), for the byte order ORC's generated
code writes. Built without ORC (`-Dorc=disabled`, or where ORC has no code generator),
the functions are the C versions in `video-orc-dist.c`, which write the same byte order
on every machine, so the swap reverses every pixel: I420 to xRGB gives `15 39 c6 ff` for
orange instead of `ff c6 39 15`. Every H.264 or VP9 video in WebKitGTK was invisible.
The fix makes the swap only when ORC is in use (`|| defined (DISABLE_ORC)`).
`scripts/tests/gst-colours.sh` converts an orange frame from each format and checks it.

## GIMP (gitlab.gnome.org/GNOME/gimp)

The first four are in `forge/portage/patches/media-gfx/gimp/`, against 3.2.8.
`scripts/tests/gimp-numbers.sh` makes the files byte by byte, has GIMP open and save them,
and compares every point; it also reads settings with GIMP's own library.

1. **Whole numbers in settings are read as 0 (32-bit big-endian only).**
   `0001-whole-numbers-on-32-bit-big-endian.patch`, `libgimpconfig/gimpscanner.c` and
   `gimpconfig-deserialize.c`. The scanner is set up with `store_int64 = TRUE`, so GLib
   puts a whole number into `value.v_int64`. Where a fraction may stand, and in colours,
   the code reads `value.v_int`, an `unsigned long`: on a 32-bit big-endian machine that is
   the upper half, always 0. `(brush-size 200)` is refused, `(opacity 25)` is 0, and
   `(color-rgb 1 0 0)` is black. The plug-ins' arguments come the same way, so a default
   that is a whole number is 0 or refused, and JPEG and PSD can't be exported at all
   ("Expected gdouble, got gboolean"). The fix reads `v_int64`.

2. **PSD's lengths are read into the wrong end of larger variables (any big-endian).**
   `0002-psd-lengths-on-big-endian.patch`, `plug-ins/file-psd/`. `psd_read()` puts 2 or 4
   bytes at the start of variables of 4 or 8, such as `block_len` and `rle_pack_len[]`;
   what follows swaps only for little-endian. No PSD opens ("Unsupported compression
   mode"). The fix reads into the last bytes of the variable on big-endian machines
   (`PSD_NUMBER (variable, bytes)`).

3. **TIFF: a preview is offered as a second picture (any big-endian).**
   `0003-tiff-previews-on-big-endian.patch`, `plug-ins/file-tiff/file-tiff-load.c`.
   `TIFFTAG_SUBFILETYPE` is a `uint32_t`, read into a `gushort`: 0 on big-endian, and four
   bytes written into two everywhere. So "Import from TIFF" doesn't know a reduced page for
   what it is and offers it beside the real one. GIMP saves such a preview into its own
   TIFFs. The fix is the right type.

4. **OTB: sizes of one byte (any big-endian; two bytes are right).**
   `0004-otb-sizes-on-big-endian.patch`, `plug-ins/common/file-wbmp.c`. One byte is read
   into the start of a `gushort`, so a picture is 256 times as wide and high. On
   little-endian machines the branch for the extended header has the opposite fault: it
   swaps a size of one byte. The fix puts the number together from its bytes.

5. **ICNS: some icons of 16, 32 or 48 points are saved broken (every computer; no patch of
   ours).** `plug-ins/file-icns/file-icns-export.c`, `icns_compress()`. A run of single
   bytes ends at 128, but its last step can add two (`run_length[i]` is 2), so it gets 129.
   Its length is written as 128, `0x80`, which means "compressed" to whoever reads it. A
   photo of 48x48 saved and opened again was wrong at every point; one of 32x32 was right.
   The loop has to end while `run + run_length[i] <= max_raw`.
