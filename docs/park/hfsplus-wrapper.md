# HFS+ inside an HFS wrapper, and Apple's partition map: checks for a later kernel patch

Seen on 31 December 2026 while 0131 was made. Nothing is changed yet.

Old Mac disks carry their HFS+ volume inside a small HFS volume, the wrapper. Linux 7.3.9 reads from the wrapper where the volume begins
(`hfsplus_read_mdb()` in fs/hfsplus/wrapper.c), goes there, and looks again from the top (`goto reread`). Nothing checks where it is sent:

- A damaged wrapper whose first block and embedded extent both say 0 sends it to itself: it reads the same sector for ever, and
  the mount never comes back. Files mounts what is plugged in by itself, so a damaged stick would be enough.
- The same `goto reread` follows an entry of the partition map (`hfs_part_find()`) that points at another map or at itself.
- An embedded volume may be said to lie beyond the wrapper's end.

From reading the code; not tried.

Newer kernels have two fixes, in the HFS maintainers' tree (kernel/git/vdubeyko/hfs.git, branch for-next), not in 7.3.9:

1. "hfsplus: validate the HFS wrapper before following it": the wrapper's own map and first block have to come after its header, the embedded
   volume has to lie inside it, and what is found there has to be the kind of volume the wrapper named.
2. "hfsplus: validate the partition map entry before following it": map, wrapper, volume, in this order, each step once.

Both are written against that tree (it reads the wrapper through `struct hfs_mdb`), so they need fitting to ours. They change the same function as
0131, which comes after them then. "hfsplus: keep a corrupted volume read-only on remount" from there is what 0131 follows; when a kernel brings it
along, 0131 has to be fitted to it (the flag is the same: HFSPLUS_SB_CORRUPTED, 8).

To test: images with a wrapper that points at itself, one that points beyond its end, a map entry that points at the map, and a good disk with a wrapper
(hfsplus-second-header.sh has the way of doing it, with a user-mode Linux and a limit on the time).
