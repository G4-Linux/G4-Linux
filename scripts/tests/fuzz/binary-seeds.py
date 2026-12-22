#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Seeds that aren't text, made here: binary-seeds.py OUTDIR  (OUTDIR/TARGET/...)"""
import io
import os
import struct
import sys
import tarfile
import zipfile
import zlib

here = os.path.dirname(os.path.abspath(__file__))
out = sys.argv[1]


def put(target, name, blob):
    os.makedirs(os.path.join(out, target), exist_ok=True)
    with open(os.path.join(out, target, name), 'wb') as f:
        f.write(blob)


# ---- Mail: a bracket that closes nothing; a literal where a word is read ----
for i, answer in enumerate((b'* X )', b'* )', b'* 1 )', b'* {3}\r\nBYE', b'* {10}\r\nCAPABILITY', b'* BYE', b'* CAPABILITY')):
    put('mail_imap', 'odd-%d' % i, b'\2' + answer + b'\r\nG0001 OK done\r\n')

# ---- Mail: long, and once slow for its length squared ----
put('mail_text', 'breaks', b'\0' + b'<br><p>' * 9000)
put('mail_text', 'quotes', b'\0' + b'<blockquote><ul>' * 2000 + b'<li>x<br>y' * 2000)
put('mail_text', 'words', b'\3' + b'=?a?B? ' * 9000)
put('mail_text', 'spaces', b'\0<img src=' + b' ' * 60000 + b'x><img src=//t.example/p>')

# ---- the classic Mac's archives (as archive-mac.sh makes them), the small ones ----
os.environ.setdefault('MACDECOMP_C', os.path.join(here, '../../../apps/archive/macdecomp.c'))
sys.path.insert(0, os.path.join(here, '../archive-mac'))
import macfiles as mac  # noqa: E402

small = [('dir', 'Folder', [('file', 'Read Me', b'TEXT', b'ttxt', 0, b'kia ora ' * 12, b'', None)]),
         ('file', 'Two', b'APPL', b'aust', 0, b'data ' * 9, b'rsrc' * 12, None)]
for label, method in {'stored': 0, 'rle': 1, 'lzw': 2, 'huff': 3, 'lz': 13, 'lzfix': (13, 1),
                      'arsenic': 15}.items():
    items = mac.with_method(small, method)
    put('archive_mac', label + '.sit', mac.sit_classic(items))
    put('archive_mac', label + '.sit5', mac.sit5(items))
put('archive_mac', 'rle.cpt', mac.cpt(small))
put('archive_mac', 'lzh.cpt', mac.cpt(small, lzh=True))
one = small[1][1:7]
put('archive_mac', 'one.hqx', mac.binhex(*one))
HQX = b'!"#$%&\'()*+,-012345689@ABCDEFGHIJKLMNPQRSTUVXYZ[`abcdefhijklmpqr'
b = b'\x90\x01' + b'\0' * 40         # a repeat before there's anything to repeat
b = int.from_bytes(b, 'big'), len(b) * 8
put('archive_mac', 'repeat-first.hqx', b'(This file must be converted with BinHex 4.0)\n\n:' +
    bytes(HQX[b[0] >> (b[1] - 6 * i - 6) & 63] for i in range(b[1] // 6)) + b':\n')
put('archive_mac', 'one.bin', mac.macbinary(*one))
put('archive_mac', 'one.as', mac.applesingle(*one))


def hfs(overflow=((0, 5, 3, ((9, 1), (0, 0), (0, 0))),)):
    """A tiny HFS volume: 32 blocks of 512; a folder, and a file in four pieces."""
    img = bytearray(1024 + 512 + 40 * 512)
    first = 3                                       # block 0 is at 3 * 512
    def rec(key, data):
        k = bytes([len(key)]) + key
        return k + bytes(len(k) & 1) + data
    def node(recs, kind=0xFF):
        n = bytearray(512)
        n[8] = kind
        struct.pack_into('>H', n, 10, len(recs))
        at = 14
        for i, r in enumerate(recs):
            n[at:at + len(r)] = r
            struct.pack_into('>H', n, 510 - 2 * i, at)
            at += len(r)
        struct.pack_into('>H', n, 510 - 2 * len(recs), at)
        return n
    def head():
        n = bytearray(512)
        n[8] = 1
        struct.pack_into('>H', n, 10, 3)
        struct.pack_into('>HIIII', n, 14, 1, 1, 2, 1, 1)
        return n
    def key(parent, name):
        return struct.pack('>BIB', 0, parent, len(name)) + name
    def folder(ident):
        d = bytearray(70)
        d[0] = 1
        struct.pack_into('>I', d, 6, ident)
        return bytes(d)
    def fil(ident, dlen, ext):
        d = bytearray(102)
        d[0] = 2
        d[4:12] = b'TEXTttxt'
        struct.pack_into('>I', d, 20, ident)
        struct.pack_into('>I', d, 26, dlen)
        for k, e in enumerate(ext):
            struct.pack_into('>HH', d, 74 + 4 * k, *e)
        return bytes(d)
    cat = head() + node([rec(key(1, b'Disk'), folder(2)), rec(key(2, b'In'), folder(16)),
                         rec(key(16, b'File'), fil(5, 2000, ((5, 1), (7, 1), (11, 1))))])
    ovf = head() + node([rec(struct.pack('>BIH', fork, ident, fabn),
                             b''.join(struct.pack('>HH', *e) for e in ext))
                         for fork, ident, fabn, ext in overflow])
    m = bytearray(162)
    struct.pack_into('>H', m, 0, 0x4244)
    struct.pack_into('>H', m, 14, 3)
    struct.pack_into('>H', m, 18, 32)
    struct.pack_into('>I', m, 20, 512)
    struct.pack_into('>H', m, 28, first)
    m[36:41] = b'\4Disk'
    struct.pack_into('>I', m, 130, len(ovf))
    struct.pack_into('>HH', m, 134, 0, 2)
    struct.pack_into('>I', m, 146, len(cat))
    struct.pack_into('>HH', m, 150, 2, 2)
    img[1024:1024 + 162] = m
    img[first * 512:first * 512 + 1024] = ovf
    img[first * 512 + 1024:first * 512 + 2048] = cat
    for i in range(4, 32):
        img[(first + i) * 512:(first + i + 1) * 512] = bytes([64 + i]) * 512
    return bytes(img)


put('archive_mac', 'tiny.dsk', hfs())
# a fork's next piece that is no piece at all (once read for ever)
put('archive_mac', 'empty-piece.dsk', hfs(((0, 5, 3, ((0, 0), (0, 0), (0, 0))),)))
# a comment said to run past the end of the file
put('archive_mac', 'comment.cpt', b'\1\1\0\0' + struct.pack('>I', 65529) + bytes(65527) + b'\xff')


# ---- names and links that try to leave the folder ----
def tar(entries):
    b = io.BytesIO()
    with tarfile.open(fileobj=b, mode='w', format=tarfile.GNU_FORMAT) as t:
        for name, kind, what in entries:
            i = tarfile.TarInfo(name)
            i.mode = 0o4777
            i.type = kind
            if kind == tarfile.REGTYPE:
                i.size = len(what)
                t.addfile(i, io.BytesIO(what))
            else:
                i.linkname = what
                t.addfile(i)
    return b.getvalue()


R, S, H, D = tarfile.REGTYPE, tarfile.SYMTYPE, tarfile.LNKTYPE, tarfile.DIRTYPE
put('archive_paths', 'plain.tar', tar([('d', D, ''), ('d/a', R, b'hello'), ('d/b', H, 'd/a'), ('d/c', S, 'a')]))
put('archive_paths', 'dotdot.tar', tar([('../../../keep/file', R, b'x'), ('a/../../x', R, b'x'), ('/etc/x', R, b'x')]))
put('archive_paths', 'through-link.tar', tar([('l', S, '../../../keep'), ('l/file', R, b'x'), ('l/new', R, b'x'),
                                              ('l', D, ''), ('l/file', R, b'x')]))
put('archive_paths', 'write-link.tar', tar([('l', S, '../../../keep/file'), ('l', R, b'x')]))
put('archive_paths', 'hard-to-link.tar', tar([('l', S, '../../../keep/file'), ('h', H, 'l'), ('h', R, b'x')]))
put('archive_paths', 'hard-through.tar', tar([('l', S, '../../../keep'), ('h', H, 'l/file'), ('h', R, b'x')]))
put('archive_paths', 'hard-out.tar', tar([('h', H, '../../../keep/file'), ('h', R, b'x')]))
put('archive_paths', 'link-dir.tar', tar([('l', S, '../../../keep'), ('l', D, ''), ('l/', D, '')]))
for how in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', how) as z:
        z.writestr('d/a.txt', 'hello')
        z.writestr('../../../keep/file', 'x')
        z.writestr('__MACOSX/d/._a.txt', 'x')
        i = zipfile.ZipInfo('l')
        i.create_system = 3
        i.external_attr = 0o120777 << 16
        z.writestr(i, '../../../keep')
        z.writestr('l/new', 'x')
    put('archive_paths', 'zip%d.zip' % how, b.getvalue())
b = b''.join(b'070707' + b'%06o%06o%06o%06o%06o%06o%06o%011o%06o%011o' % (1, i, m, 0, 0, 1, 0, 0, len(n) + 1, len(d)) + n + b'\0' + d
             for i, (n, m, d) in enumerate(((b'l', 0o120777, b'../../../keep'), (b'l/new', 0o100644, b'x'),
                                            (b'..', 0o40755, b''), (b'TRAILER!!!', 0, b''))))
put('archive_paths', 'links.cpio', b)

# ---- Text: a file in every encoding; a zero character, or half of one, in a UTF-16 file ----
words = 'Kia ora, G4.\nMāori: ā ē\n'
for name, blob in (('utf8', words.encode()), ('utf8-bom.txt', b'\xef\xbb\xbf' + words.encode()),
                   ('utf16le', b'\xff\xfe' + words.encode('utf-16-le')), ('utf16be', b'\xfe\xff' + words.encode('utf-16-be')),
                   ('utf16-crlf', b'\xff\xfe' + words.replace('\n', '\r\n').encode('utf-16-le')),
                   ('mark-not-utf8', b'\xef\xbb\xbfKia ora\x93\n'),
                   ('mac', b'caf\x8e\rx\x81\r'), ('windows', b'caf\xe9\r\n\x93x\x94\r\n'),
                   ('utf16-zero', b'\xff\xfe' + 'one\0two\n'.encode('utf-16-le')),
                   ('utf16be-zero', b'\xfe\xff' + 'one\0two\n'.encode('utf-16-be')),
                   ('utf16-odd', b'\xff\xfe' + 'one\n'.encode('utf-16-le') + b'x'),
                   ('utf16-half-pair', b'\xff\xfe' + 'one'.encode('utf-16-le') + b'\x3d\xd8')):
    put('text_doc', name, blob)
    put('lathe_doc', name, blob)

# ---- The shell: a window's icons ----
icon = lambda w, h: struct.pack('<%dI' % (2 + w * h), w, h, *[0xff336699] * (w * h))
put('shell_icon', 'ordinary', icon(16, 16) + icon(48, 48) + icon(128, 128))
put('shell_icon', 'cut-short', icon(16, 16) + icon(48, 48)[:-4])
put('shell_icon', 'size-wraps', struct.pack('<4I', 65536, 65536, 0, 0))
put('shell_icon', 'size-wraps-2', struct.pack('<8I', 0x80000001, 2, 0, 0, 0, 0, 0, 0))

# ---- Calendar: three texts to merge: parts within parts; an event with 1,500 changed days ----
put('dav_merge', 'deep', b'\n%%\n'.join([b'BEGIN:A\n' * 9000 + b'END:A\n' * 9000] * 3))
days = lambda t: ('BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nUID:1\r\nRRULE:FREQ=MINUTELY\r\nEND:VEVENT\r\n' + ''.join(
    'BEGIN:VEVENT\r\nRECURRENCE-ID:%dT%02d%02d00Z\r\nSUMMARY:%s%d\r\nEND:VEVENT\r\n' % (20270101 + i // 1440, i // 60 % 24, i % 60, t, i)
    for i in range(1500)) + 'END:VCALENDAR\r\n').encode()
put('dav_merge', 'many-days', b'\n%%\n'.join((days('a'), days('b'), days('a'))))

# ---- Podcasts: artwork, ordinary, and one pixel wide ----
def png(w, h, row):
    chunk = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress((b'\0' + row * w) * h)) + chunk(b'IEND', b''))


put('podcast_art', 'square.png', png(200, 200, b'\x33\x66\x99'))
put('podcast_art', 'wide.png', png(300, 100, b'\x33\x66\x99'))
put('podcast_art', 'thin.png', png(1, 6000, b'\x33\x66\x99'))
put('podcast_art', 'flat.png', png(6000, 1, b'\x33\x66\x99'))
put('podcast_art', 'too-big.png', png(6000, 5000, b'\0\0\0')[:400])
put('podcast_art', 'one.gif', b'GIF89a\2\0\2\0\x80\0\0\xff\xff\xff\0\0\0,\0\0\0\0\2\0\2\0\0\2\2\x84Q\0;')

# ---- The same thing thousands of times over: once slow, or too deep ----
put('podcast_text', 'links-side-by-side', b'n' + b'http://(' * 9000)
put('podcast_text', 'nested', b'n' + b'<b>' * 30000)
put('podcast_text', 'nested-p', b'n' + b'<p><i>' * 15000)
put('podcast_text', 'times', b'n' + b'1:11 <a href="http://a.b">x</a>' * 2500)
put('podcast_text', 'deep-json', b'c{"chapters":' + b'[' * 50000)
put('podcast_text', 'lists', b'n' + b'<ul>' * 9 + b'<li>' * 20000)
put('today_weather', 'deep', b'[' * 60000)
put('books_epub', 'one-word', b'\0<html><body><p>' + b'abcdefghij' * 6000 + b'</p>')
