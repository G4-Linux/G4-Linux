# Installing on a Mac whose CD drive is broken, over a FireWire cable (31 December 2026)

An owner asked for it: a 12-inch PowerBook with a bad drive that doesn't start from USB either, and a second G4 beside it. Not tried by us. By the source of
`installer/g4-install`:

- A G4 that is started with T held is a FireWire disk for the other one. The other one starts from the disc, and the installer offers that disk like any FireWire disk
  (`disks()`: type "disk" or "rbc"; an owner has G4 Linux on such a disk, and used it in two Macs).
- What is fitted to the Mac it runs on, and would be wrong if the two aren't alike: the kernel's flavour (one processor or two, `choose_kernel`) and the firmware's
  start-up disk (`set_boot_device`): that of the Mac with the disc is changed, not that of the Mac with the disk.

So with two Macs of one processor each it should go like this: install, turn both off, take the cable out. The Mac with the new system: hold Option at the start and choose
the disk. The other one: hold Option as well, choose its own disk, and set it as its start-up disk again.

What's missing before it can be offered:

1. The installer sees that the disk is a Mac in target disk mode or any FireWire disk, and asks: "Is this disk to stay in another Mac?" Then it leaves this Mac's start-up disk
   alone, and takes the kernel for one processor or two by asking.
2. G4 Linux sets its own Mac's start-up disk at the first start, if the firmware names another one (`boot_device()` is there already).
3. One try with two real Macs. The owner who asked has two, and offered the first one's help.
