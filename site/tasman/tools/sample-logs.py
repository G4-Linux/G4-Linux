#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A morning of the sample computer's system log, for the launch page's picture of Console: made up, in the words
G4 Linux's own services use (sysklogd's format). No address, name or serial number in it is anyone's.

    sample-logs.py DIR        DIR/messages, DIR/syslog, DIR/g4-dm.log and DIR/Xorg.0.log (G4SITE_LOGS)
"""
import os
import sys

D = sys.argv[1]
os.makedirs(D, exist_ok=True)
START = """kernel: Linux version 7.3.9-g4linux #1 PREEMPT
kernel: Using PowerMac machine description
kernel: Memory: 1229512K/1310720K available
kernel: PMU driver v2 initialized for Core99, firmware: 0c
kernel: cpufreq: Registering PowerMac CPU frequency driver
kernel: adb: starting probe task...
kernel: input: PowerBook/iBook Keyboard as /devices/virtual/input/input0
kernel: sd 0:0:0:0: [sda] Attached SCSI disk
kernel: EXT4-fs (sda3): mounted filesystem r/w with ordered data mode
kernel: usbcore: registered new interface driver usb-storage
kernel: snd-aoa-fabric-layout: Using direct GPIOs
kernel: sungem 0002:20:0f.0 eth0: Link is down
iwd[512]: Wireless daemon version 3.9
iwd[512]: wlan0: connecting to Harbour House
iwd[512]: wlan0: connected
dhcpcd[498]: wlan0: soliciting a DHCP lease
dhcpcd[498]: wlan0: adding default route
chronyd[602]: Selected source nz.pool.ntp.org
chronyd[602]: System clock was stepped by 0.412 seconds
crond[655]: (CRON) INFO (running with inotify support)""".split("\n")
LATER = """09:01:02 CROND[2044]: (root) CMD (run-parts /etc/cron.hourly)
09:12:40 dhcpcd[498]: wlan0: Router Advertisement from the gateway
09:31:07 kernel: usb 2-1: new high-speed USB device number 3 using ehci-pci
09:31:07 kernel: usb 2-1: New USB device strings: Mfr=1, Product=2, SerialNumber=0
09:31:07 kernel: usb 2-1: Product: USB Stick
09:31:07 kernel: usb-storage 2-1:1.0: USB Mass Storage device detected
09:31:08 kernel: scsi host2: usb-storage 2-1:1.0
09:31:09 kernel: sd 2:0:0:0: [sdb] 15728640 512-byte logical blocks: (8.05 GB/7.50 GiB)
09:31:09 kernel: sd 2:0:0:0: [sdb] Attached SCSI removable disk
09:31:11 udisksd[731]: Mounted /dev/sdb1 at /run/media/aroha/KAYAKS on behalf of uid 1000
09:38:52 udisksd[731]: Unmounted /dev/sdb1 on behalf of uid 1000
09:38:55 kernel: usb 2-1: USB disconnect, device number 3
09:44:19 cupsd[2210]: Started for a print job from Text
09:44:21 cupsd[2210]: Job 14 queued on Library_Printer
09:44:58 cupsd[2210]: Job 14 completed
09:52:03 kernel: usb 2-1: new high-speed USB device number 4 using ehci-pci
09:52:03 kernel: usb 2-1: Product: Card Reader
09:52:03 kernel: usb-storage 2-1:1.0: USB Mass Storage device detected
09:52:05 kernel: sd 3:0:0:0: [sdb] Attached SCSI removable disk
09:52:07 udisksd[731]: Mounted /dev/sdb1 at /run/media/aroha/CAMERA on behalf of uid 1000
10:01:01 CROND[2387]: (root) CMD (run-parts /etc/cron.hourly)
10:02:30 kernel: usb 2-1: USB disconnect, device number 4
10:04:12 kernel: usb 1-1: new full-speed USB device number 5 using ohci-pci
10:04:12 kernel: usb 1-1: Product: USB Headset
10:04:13 kernel: usbcore: registered new interface driver snd-usb-audio""".split("\n")
lines = ["Dec 18 08:41:%02d g4 %s" % (4 + i, s) for i, s in enumerate(START)]
lines += ["Dec 18 %s g4 %s" % tuple(s.split(" ", 1)) for s in LATER]
open(D + "/messages", "w").write("\n".join(lines) + "\n")
open(D + "/syslog", "w").write("\n".join(lines) + "\n")
open(D + "/g4-dm.log", "w").write("2026-12-18 08:41:22 g4-dm[688]: the login window is up\n2026-12-18 08:41:36 g4-dm[688]: the session started\n")
open(D + "/Xorg.0.log", "w").write("[     9.104] X.Org X Server\n[     9.310] (II) Loading the glamor module\n")
print("sample-logs: %s: %d lines" % (D, len(lines)))
