# Backups

Backups keeps copies of your files on another disk. If you delete a file, or this Mac's own disk fails, you can get your files back.

## Choosing a disk {#disk}

Connect a USB or FireWire disk. G4 Linux asks whether to use it for backups. If it doesn't ask, open Backups from Launchpad and click **Choose a Disk…**

Most USB disks have to be erased before they can keep backups. Backups says so if yours does.

> Erasing a disk deletes everything on it. First copy what you want to keep to somewhere else.

## What happens then {#running}

Once a day, while the disk is connected, this Mac copies what's new to it. The first backup takes the longest. You can go on working. A laptop waits until it's plugged in.

A small disk shows in the menu bar while a backup is being made. With an exclamation mark, something needs looking at. Click it to see what.

To start one yourself, click **Back Up Now** in Backups.

Before you unplug the disk, wait until the small disk goes from the menu bar. If the disk is listed at the left of a Files window, click the eject button beside its name too.

## Getting a file back {#restore}

1. Open Backups and click a date in the list at the left.
2. Open the folder the file was in, and click the file.
3. Click **Restore**.

If there's a file with that name already, Backups asks whether to keep both or replace it. A file that's replaced goes in the Trash.

In Files, you can also right-click a file and choose **Restore an Earlier Version…** It shows only the dates when the file was different.

## Getting everything back {#everything}

To put your whole home folder back as it was, click a date, then click **Restore Everything…** What's replaced is kept in a folder of its own. What's new since then stays.

If it stops before the end, a note in your home folder says so. Click **Restore Everything…** again to finish.

If you install G4 Linux again, or move to another Mac, connect the disk before you make your account. Setup asks whether to bring your files from the backup.

## Good to know

- Backups copies the home folders of everyone who uses this Mac, and the Mac's settings if you want them. It doesn't copy your apps.
- When the disk is full, the oldest backups are deleted to make room for new ones.
- Caches and the Trash are left out. To leave out more folders, click **Edit…** beside **Leave out**.
- Anyone who has the disk can read what's on it, so keep it somewhere safe.
