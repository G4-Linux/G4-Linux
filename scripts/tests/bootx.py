# SPDX-License-Identifier: GPL-2.0-or-later
"""bootx.py REPO DISK-IMAGE: the boot partition of an installed disk (HFS), only read: each
file's type and creator from the catalogue itself, and which files are in the blessed folder."""
import struct, subprocess, sys
root, disk = sys.argv[1], sys.argv[2]
off, size = map(int, subprocess.check_output(['python3', root + '/scripts/tests/apm-partition.py', disk, 'bootstrap']).split()[:2])
with open(disk, 'rb') as f:
    f.seek(off); d = f.read(size)
mdb = d[1024:1024 + 162]
assert mdb[:2] == b'BD', mdb[:2]
absz, = struct.unpack('>I', mdb[20:24]); alst, = struct.unpack('>H', mdb[28:30])
blessed, = struct.unpack('>I', mdb[92:96])
print('partition', size, 'bytes; volume', mdb[37:37 + mdb[36]].decode('mac_roman'), '; blessed folder', blessed)
# the catalogue file's first three extents
ext = struct.unpack('>6H', mdb[150:162]); cat = b''
for i in range(0, 6, 2):
    s = alst * 512 + ext[i] * absz; cat += d[s:s + ext[i + 1] * absz]
node, = struct.unpack('>H', cat[32:34]); folders = {}; files = []
for n in range(0, len(cat), node):
    b = cat[n:n + node]
    if len(b) < node or b[8] != 0xff: continue            # leaves only
    recs, = struct.unpack('>H', b[10:12])
    for r in range(recs):
        o, = struct.unpack('>H', b[node - 2 * (r + 1):node - 2 * r or None])
        kl = b[o]; parent, = struct.unpack('>I', b[o + 2:o + 6]); nl = b[o + 6]; name = b[o + 7:o + 7 + nl].decode('mac_roman')
        p = o + 1 + kl; p += p & 1
        if b[p] == 1: folders[struct.unpack('>I', b[p + 6:p + 10])[0]] = (parent, name)
        elif b[p] == 2: files.append((parent, name, b[p + 4:p + 8], b[p + 8:p + 12], struct.unpack('>I', b[p + 26:p + 30])[0]))
def path(i):
    s = []
    while i in folders: i, nm = folders[i]; s.insert(0, nm)
    return ':'.join(s)
for parent, name, t, c, size in files:
    print('%-44s type %r creator %r %9d bytes%s' % (path(parent) + ':' + name, t.decode('mac_roman'), c.decode('mac_roman'), size, '   <- in the blessed folder' if parent == blessed else ''))
