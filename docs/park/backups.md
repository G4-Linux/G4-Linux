# Backups

`g4-backup` (C, libc only, root) makes the backups; `g4-backups` (GTK 3) is the app. Source: `apps/backups`.

## On the disk

    G4 Linux Backups/                 root, 0700; `format` says "g4-backup 1"
      NAME-xxxxxxxx/                  one per Mac; `mac` has its name and a hash of its hardware, `key` a secret
        000012_2026-12-22_10-15-00/   a finished backup: info, manifest, accounts, problems, damaged, home/, system/
        .try-000013/                  one under way, or cut short; never listed, its files used by the next

Backups are ordered by number, never by date: a G4 with a flat clock battery starts in 1970 or 2001.
Unchanged files are hard links to the backup before. A new tree is always built beside the old ones and renamed
last, after syncfs, reading every new file back uncached, and writing the manifest (MD5s, with one of its own). What has
been renamed must be the very folder that was filled, or the run fails.

## Rules

- Only ext4 and ext3: FAT, exFAT and HFS+ can't keep owners, permissions or links. The engine never formats.
- Not a disk with anybody's home folder on it, wherever that is. After it's mounted its UUID is read again: the name may have
  become another disk's since it was found (`right_one`).
- Full disk: the need is worked out first (what `rsync -n` lists, by the blocks each file really has, and places for files),
  then the oldest go, never the newest nor the newest of those with the fewest problems, and none at all if the new one still
  wouldn't fit. Home folders that weren't there count before any other problem (`homes_missing`): after somebody's own disk has
  died, that one is the last with their files. Before any of them goes what a run that was cut short had only half copied.
  One that files are being restored from is waited for (`snap_hold`, a lock on its `info`), ten minutes at most, then the next
  oldest goes; `remove` refuses it.
  If rsync ends badly without a word, the room is worked out again: too little counts as a full disk, anything else as a fault.
- A file written to while it's copied can be half one writing and half the next. So once all is copied, each new copy's size and
  date are compared with the Mac's file, and those that changed are copied again: twice at most, for one that never stops.
- The disk is mounted in a private mount namespace, nosuid, nodev, noexec, and nosymfollow. rsync follows links by itself
  all the same, so for each home folder it runs in a root of its own (`alone_enter`) with nothing in it but programs, that
  home folder, and that person's part of the backups it links to: a link can lead to nothing that isn't theirs. Every folder of ours on the way must be root's and nobody else's to write
  (`open_ours`), and `key` must be the same as `/etc/g4linux/backup.key`, so another disk with the same UUID is refused.
- That namespace holds copies of all the Mac's mounts, and a disk that's ejected from the Mac would stay mounted in it, not
  written to its end. So the copies of disks that can come off are detached at once (`disks_let_go`), and what's worked in is opened
  before (`mounts_keep`), so that its disk says it's in use. What's mounted on the Mac is read from the list as it was opened before.
- Nothing of the caller's counts: not the environment, nor signals, timers and limits (`main`). With SIGCHLD ignored, `waitpid`
  can't say how rsync ended, and one that broke off would look finished.
- A backup isn't clean (`problems`) if a home folder is missing, not mounted or empty when it wasn't before, or has another
  disk mounted in it (unless that folder is left out); the names are in `problems` and `homes-missing`.
- A home folder in a backup is somebody's only if login and number both match the backup's own `accounts`; after a clean
  install an administrator says who's who (`accounts`, `link OLD[:NUMBER] LOGIN`, `unlink`; kept in
  `/etc/g4linux/backup-accounts`). `import` links the two by itself. Old numbers are shown as the new ones by an ID-mapped
  mount (Linux 5.12, `CONFIG_USER_NS`).
- `browse` and `restore` show a process with the person's uid their own home folder in each backup, read-only, and nothing
  else of the disk. Restoring is always done as that person: files in a home folder that its owner can't read stay in the
  backup, and are named. For an administrator (`--user`) rsync's reading half can also read those (CAP_DAC_READ_SEARCH, nothing
  else); its writing half (`--as-receiver`) and g4-backup itself can't. All that's restored is the person's. The system's settings can't be restored by the engine.
- Once a restore has begun it goes on to its end, whether the window it was asked from is still there or not; if nobody's waiting for it
  any more before that, it doesn't begin (`begin`). It prints `begun PID`: that process is the person's own by then, so the window can stop
  it (SIGTERM; it asks first when it's closed), and it stops in good order, exit code 3. While a whole home folder is being put back, a note is in
  it, "Restoring Isn't Finished.txt". It goes when all of it is there, so it stays if the power goes.
- Exit code 10: restored but for the things it names (`missing PATH`). A partial copy never takes the place of what's there:
  it goes beside it, "NAME (part, from DATE)", and `kept PATH` says what wasn't replaced. 11: the account had another number.
- `verify` and `problems` tell people the names of their own files only, and how many others there are.
- Restoring asks first whether there's room on the Mac's disk (`need` and `free`, exit code 8). What it has copied is on the disk
  (syncfs) before what was there goes to the Trash, and before it says `restored`. A temporary folder (`.g4-restore-XXXXXX`) that a power cut
  left behind goes with the next restore into the same folder.
- Restoring checks the file against the manifest, works in a temporary folder and never replaces without being told:
  exit code 6 says something is there; `--keep-both`, `--replace` (the old goes in the Trash; not if another disk is mounted in
  it, which would be emptied with the Trash), `--merge`.
  `--anyway` gives a damaged file, or one whose backup has a damaged manifest.

## From another Mac, or before a clean install

`scan` lists the backups, and plain copies of home folders (made by hand, on ext4, FAT32, exFAT or HFS+), on the disks here.
`import` puts one in a new account's home folder: only a new one, never one with a file of its own in it (exit code 6). It
copies as the new person, whose process keeps one power, reading any file (CAP_DAC_READ_SEARCH). No devices, set-user-ID
or file capabilities. DVDs, NTFS disks and archives aren't searched.
One cut short goes on from where it was, into the same account only, and only while the Mac is still being set up. What it had
brought out of a plain copy is read again then, on both disks (a backup has its manifest to go by).
The half copy that a power cut leaves is cleared away first (`half_clear`).
The home folder's own permissions are kept in its mark (`mode`), because rsync gives it the disk's while it copies. With another source,
what the first one brought is put in a folder of its own first (`aside Brought Before`): never deleted, as its disk may be
failing. `import --none LOGIN` ends it. A `._NAME` file is a part of NAME (a classic Mac file's resource fork) and comes too; on HFS+
that part can't be seen, so `import` says `unseen`, and set-up says to keep the disk. A picture chosen in the assistant (`.face`) is kept, and the backup's isn't missed.

`restore` gives files back without set-user-ID and set-group-ID, as `import` does; a folder keeps its set-group-ID.

A FAT disk is erased in Disk Utility: `g4-diskutil --erase-for-backups DEVICE IDENT`. IDENT (ident.h) is which disk it was when
`g4-backup disks` read its name and size: read before and after them, and udev's record must be of that disk too; the sheet opens for that disk or not at all. scripts/tests/backups-erase.sh tries it.

## Starting by itself

udev (`g4-backup plugged`) when a disk appears, and cron.hourly (`run --auto`), which leaves at once if none is due. For the first
five minutes after the Mac was started, neither begins one. By itself it runs at the lowest priority, for the disk as well; when asked for, at a low one.
Word for the desktop is in `/run/g4-backup/desktop`: `active`, `attention`, `offer` (shell/backup.h watches it).

## Tests

`scripts/tests/backup-engine.sh [--sanitize] [TEST...]` and `scripts/tests/backups-app.sh build && ... flow`, in the forge VM,
on loop files only. `powercut` and `restorecut` write down every write to the disk (dm-log-writes) and start again from what would have
been there if the power had gone at that moment; G4B_CUTS says how many moments. `many` takes G4B_MANY files.

## Known

- Two Macs whose start-up disks are copies of each other have the same `backup.conf` and key, so they write into one folder in turn
  (`hardware` is only compared by `setup`). Each backup is whole, but the last one may be the other Mac's.
- On a disk that's Mac OS Extended, Linux can't see resource forks, so they can't be brought (see `unseen`, above).
- `restore --merge`, where a folder with things in it now has the name of a file in the backup: the folder stays, nothing is lost and the
  exit code is 10, but there's no `missing` line, so the window can't say which one it was. (rsync puts no quotes round that name:
  "could not make way for new regular file: ...". `copy_result` only takes what's in quotes.)

## Later

Encryption; network folders over SSH; keeping fewer of the older backups (weekly, monthly).
