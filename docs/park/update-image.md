# An update as one image: naming one, and what is open (31 December 2026)

From update 26 on every Mac has `g4-update-image`, which puts an update in place in one go instead of package by package (what it does, in which order, is at the
top of `installer/g4-update-image`; how an image is made, in `forge/update-image.py`). No image is named for anybody yet: updates come by the packages, as ever
(`scripts/tests/update-no-image.sh`).

## Naming one for everyone

`forge/update-meta.py --images UPDATE.JSON LIST...` writes it into `update.json`. From then on every Mac takes it that's in just the state it was made for, so not before:
- an image of a real update, from 26 to the next, has gone well in the emulator: for one processor and for two, on Macs from 27's disc and from 27.1's
  (so far 22 to 23 on one from 27's, for both kinds; on one from 27.1's only an image of the update it had already);
- the same on a real Mac, with somebody beside it and a disc at hand, and with the power really cut in the middle;
- the program of that update finishes what 26's wrote (`update-image-small.py kept`, see `JOURNAL` in the program).

## Trying one on a single Mac

Never by `update.json`: that's for every Mac. The three files (`.list`, `.list.sig`, `.data`) lie beside the release's packages, or in any folder, and that Mac is told:
1. First by hand, as root, whether it fits: `/usr/libexec/g4linux/g4-update-image fits LIST PACKAGES` (PACKAGES: the release's own list of them). It ends with 0,
   or says why not and ends with 3 (4: no room). It goes by `/etc/portage` too, which `g4-update` brings up to date before it asks: if it names a file of that,
   it's no answer yet. With programs from the App Store it needs `G4_EMERGE`, as `g4-update` has it.
2. Then in a shell of root's (`sudo -i`): `G4_UPDATE_IMAGE=1 g4-update --yes`, or the folder's path or address instead of 1. **Not as a user**: `g4-update`
   then starts itself again by `sudo`, which drops the variable, and the Mac gets the packages without a word about the image.
3. If it was the image after all: `/var/log/g4-update.log` has "Installing it..." and no `>>>` of Portage's. If not, the reason is there, in brackets.

## Left as it is

- Settings that the owner changes while an update waits for a start stay, with the new ones beside them (`._cfg`), and Portage is told that they were offered. If the
  power goes a second time just between the two, it isn't told: the next update that has these settings offers them once more. Nothing is lost by it.
