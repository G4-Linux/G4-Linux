# Translations that no Mac can show, in the App Store's packages

31 December. A program speaks a language only if the C library has a locale for it. G4 Linux's Macs have locales
for eight: English, German, French, Spanish, Italian, Dutch, Portuguese and Japanese (`/etc/locale.gen`, and the
countries in `apps/setup/assistant.c`). The disc leaves out all translations but the English ones
(`forge/image.sh`). The App Store's packages bring every language their makers have.

GIMP, exiv2, GEGL and AppStream leave them out as their packages are made: `forge/portage/env/usable-languages.conf`,
named in `forge/portage/package.env/g4linux`. For the next large update, the same for the others. Measured, unpacked:

| Package | Translations | In languages no Mac has a locale for |
| --- | --- | --- |
| Inkscape | 47.3 MB | 37.5 MB |
| Audacity | 16.0 MB | 12.9 MB |

The rest of the store isn't measured yet. Each needs a new package, so an owner who has the app downloads it once
more: best together with a new version of the app. When it's done, compare the old and the new package: only `*.mo`
files under `/usr/share/locale` may be missing, and every program has to be the same.

Beside it, also for later: Poppler brings NSS and NSPR (4.2 MB to download, 16 MB unpacked) only for signatures in
PDFs (`USE=nss`). Inkscape, Scribus, Claws Mail and GIMP share it.
