# Certificates that websites leave out

A website proves who it is with a certificate. It should also send those of the authorities between its own and a root that the computer trusts. Some websites forget to, and then G4 Linux can't tell who signed the certificate. `between.pem` has the certificates of these authorities. glib-networking (Browser and every program that connects through GIO) looks there when one is missing in a chain.

**None of them is trusted by itself.** A chain that was completed from here is checked like any other: every signature, the dates, the name, the purposes, and that it ends at a root in `app-misc/ca-certificates`. A complete chain doesn't need this file.

These cases are left as they were without the list: the signer of an OCSP answer, a root's other certificate that an older authority has signed, a certificate that signed itself, one with more than 15 purposes, and a gap whose authority in the list has expired.

A website that leaves a certificate out and also staples an OCSP answer mostly stays closed: GnuTLS needs the missing one for the answer too, and doesn't look here for it.

Nothing is fetched while you browse. Asking the authority for the missing certificate would go unencrypted and tell it which website you visit.

## Where they're from

[Mozilla's report](https://ccadb.my.salesforce-sites.com/mozilla/MozillaIntermediateCertsCSVReport) of the certificates between websites and the roots in its programme, from the [Common CA Database (CCADB)](https://www.ccadb.org). It leaves out withdrawn and expired ones. Firefox carries the same kind of list for the same reason.

The data is under the [Community Data License Agreement, Permissive, version 2.0](https://cdla.dev/permissive-2-0/) (`LICENSE`). Its text goes with the list wherever it's passed on, and the database is named. Neither CCADB nor Mozilla endorses G4 Linux.

`between.pem` has those that

- are for websites (or for anything),
- are good on the day of the list,
- lead to a root that G4 Linux carries, with every signature checked by OpenSSL.

There's one for each name and key: the one that's nearest to a root and good for the longest time. Other certificates of a root itself aren't needed.

## A new list

**A step of every update of G4 Linux**, since authorities come and go. New ones are missing in an old list, and one that was withdrawn since can still fill a gap, just as it's still accepted from a website that sends it.

On a Linux system with today's roots and OpenSSL 3:

    python3 certificates/between.py renew

`ROOTS=file` names another list of roots. It stops if there are clearly fewer than in the last list, or if more than 2 % of the last list are gone that haven't expired, as the report may be cut off; `FEWER=yes` takes it all the same. It says how many are gone: some are withdrawn each time. Then give the ebuild in `overlay/g4linux/certificates` the day that's in the first line of `between.pem` as its version, and run

    scripts/tests/certificate-missing.sh

Nothing else has to be built again.

