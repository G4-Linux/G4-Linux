#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Certificates of authorities that stand between a website's own certificate and a root (between.pem), see README.md.

  between.py renew [FOLDER]              fetch the database's reports, or take those in the folder, and write between.pem from them
  between.py resource FOLDER             write them out for glib-compile-resources, each under its name and key
"""
import base64
import csv
import datetime
import hashlib
import os
import subprocess
import sys
import tempfile
import textwrap
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
OURS = os.path.join(HERE, "between.pem")
REPORTS = "https://ccadb.my.salesforce-sites.com/ccadb/"
RECORDS = "AllCertificateRecordsCSVFormatV4a"               # what's known about each one, also whether it was withdrawn
PEMS = "AllCertificatePEMsCSVFormat?NotBeforeDecade="       # the certificates themselves, those that begin in ten years at a time
TITLE = {"2.5.4.3": "CN", "2.5.4.11": "OU", "2.5.4.10": "O", "2.5.4.7": "L", "2.5.4.8": "ST", "2.5.4.6": "C"}
WEBSITES, ANYTHING = "1.3.6.1.5.5.7.3.1", "2.5.29.37.0"


# As much of DER as a certificate needs.

def element(data, at):
    """the element that begins at at: its tag, where its contents begin and end"""
    tag, size, at = data[at], data[at + 1], at + 2
    if size & 0x80:
        n = size & 0x7F
        size, at = int.from_bytes(data[at:at + n], "big"), at + n
    if at + size > len(data):
        raise ValueError("an element is longer than the certificate")
    return tag, at, at + size


def elements(data, begin, end):
    """what's in a part of data: for each element its tag, its beginning, and where its contents begin and end"""
    found = []
    while begin < end:
        tag, a, z = element(data, begin)
        found.append((tag, begin, a, z))
        begin = z
    return found


def number(data):
    """an object identifier, written with dots"""
    parts, value = [], 0
    for byte in data:
        value = value << 7 | byte & 0x7F
        if not byte & 0x80:
            parts.append(value)
            value = 0
    first = min(parts[0] // 40, 2)
    return ".".join(str(n) for n in [first, parts[0] - 40 * first] + parts[1:])


class Certificate:
    def __init__(self, der):
        self.der, self.key, self.issuer_key, self.authority, self.purposes = der, None, None, False, None
        _, a, z = element(der, 0)
        if z != len(der):
            raise ValueError("something follows the certificate")
        parts = elements(der, a, z)
        self.signed = number(der[slice(*elements(der, *parts[1][2:])[0][2:])])
        fields = elements(der, *parts[0][2:])
        if fields[0][0] == 0xA0:        # the version
            fields = fields[1:]
        whole = lambda f: der[f[1]:f[3]]
        self.issuer, self.name = whole(fields[2]), whole(fields[4])
        self.begins, self.ends = (self.day(tag, der[a:z]) for tag, _, a, z in elements(der, *fields[3][2:]))
        for f in fields[6:]:
            if f[0] != 0xA3:
                continue
            for e in elements(der, *elements(der, *f[2:])[0][2:]):
                parts = elements(der, *e[2:])
                self.extension(number(der[parts[0][2]:parts[0][3]]), der, *parts[-1][2:])

    def extension(self, which, der, a, z):
        inside = lambda: elements(der, *elements(der, a, z)[0][2:])
        if which == "2.5.29.14":
            _, _, a, z = elements(der, a, z)[0]
            self.key = der[a:z]
        elif which == "2.5.29.35":
            for tag, _, a, z in inside():
                if tag == 0x80:
                    self.issuer_key = der[a:z]
        elif which == "2.5.29.19":
            self.authority = any(tag == 1 and der[a] for tag, _, a, z in inside())
        elif which == "2.5.29.37":
            self.purposes = {number(der[a:z]) for _, _, a, z in inside()}

    @staticmethod
    def day(tag, text):
        text = text.decode("ascii")
        if tag == 0x17:                 # two digits for the year
            text = ("20" if int(text[:2]) < 50 else "19") + text
        return text[:14]

    def title(self):
        """its name for people"""
        found = {}
        for _, _, a, z in elements(self.name, *element(self.name, 0)[1:]):
            for _, _, a, z in elements(self.name, a, z):
                which, text = elements(self.name, a, z)
                words = self.name[text[2]:text[3]].decode("utf-16-be" if text[0] == 0x1E else "utf-8", "replace")
                found.setdefault(number(self.name[which[2]:which[3]]), " ".join(words.split()))
        return "; ".join(f"{short}={found[which]}" for which, short in TITLE.items() if which in found)

    def worth(self):
        """which one to take of several for one key: the one that's good for longer, then the one whose signature a G4 checks
        sooner (about 4 ms for RSA, 7 for ECDSA with P-256, 15 with P-384)"""
        sooner = 2 if self.signed.startswith("1.2.840.113549.1.1.") else self.signed == "1.2.840.10045.4.3.2"
        return self.ends[:8], sooner, self.der

    def place(self):
        """where the certificate is found: glib-networking makes the same from the issuer's name and key in the
        certificate that it has (find_missing_issuer in its patch). A name in DER says how long it is itself."""
        return hashlib.sha256(self.name + self.key).hexdigest()


def read(pem):
    lines = pem.replace("'", "").split("\n")
    return Certificate(base64.b64decode("".join(l.strip() for l in lines if l and not l.startswith(("-----", "#")))))


def all_in(path):
    with open(path, encoding="utf-8") as f:
        text = f.read()
    return [read(part.split("-----END CERTIFICATE-----")[0]) for part in text.split("-----BEGIN CERTIFICATE-----")[1:]]


def report(which, folder, sums):
    """the rows of one of the database's reports"""
    if folder:
        with open(os.path.join(folder, which.replace("?", "-") + ".csv"), "rb") as f:
            data = f.read()
    else:
        with urllib.request.urlopen(REPORTS + which, timeout=300) as f:
            data = f.read()
    sums.append((which, hashlib.sha256(data).hexdigest()))
    return list(csv.DictReader(data.decode("utf-8").splitlines(True)))


def renew(folder=None, roots="/etc/ssl/certs/ca-certificates.crt"):
    roots = os.environ.get("ROOTS", roots)
    now = datetime.datetime.now(datetime.timezone.utc)
    today = now.strftime("%Y%m%d%H%M%S")
    csv.field_size_limit(1 << 24)
    ours, sums = all_in(roots), []
    left = {"withdrawn": 0, "not trusted by Mozilla": 0, "not good today": 0, "for no website": 0, "a root's other certificate": 0, "without a root here": 0, "a second one for the same key": 0}
    # Only those of which the database says in so many words that they aren't withdrawn, and that Mozilla trusts them,
    # whose programme our roots come from. (It doesn't trust some under roots that it has for other uses only.)
    # The days in the records only tell what to fetch; what counts is what's in the certificate.
    rows = [r for r in report(RECORDS, folder, sums) if r["Certificate Record Type"] == "Intermediate Certificate"]
    wanted = {}
    for row in rows:
        if row["Revocation Status"] != "Not Revoked":
            left["withdrawn"] += 1
        elif row["Mozilla Status"] != "Trusted":
            left["not trusted by Mozilla"] += 1
        elif row["Valid To (GMT)"] < f"{now:%Y.%m.%d}":
            left["not good today"] += 1
        else:
            wanted[row["SHA-256 Fingerprint"]] = row["Valid From (GMT)"]
    ders = {}
    for decade in sorted({day[:3] + "0" for day in wanted.values()}):
        for row in report(PEMS + decade, folder, sums):
            if row["SHA-256 Fingerprint"] in wanted:
                c = read(row["X.509 Certificate (PEM)"].split("-----END CERTIFICATE-----")[0])
                if hashlib.sha256(c.der).hexdigest().upper() != row["SHA-256 Fingerprint"]:
                    sys.exit(f"the sum of {c.title()} is another one")
                ders[row["SHA-256 Fingerprint"]] = c
    if len(ders) < len(wanted) and os.environ.get("FEWER") != "yes":
        sys.exit(f"{len(ders)} certificates for {len(wanted)} records: are the reports whole? FEWER=yes takes them all the same")
    rest, titles = [], {c.der: c.title() for c in ders.values()}
    known = {(r.name, r.key) for r in ours}
    for c in ders.values():
        if not c.authority or not c.key or c.purposes is not None and not c.purposes & {WEBSITES, ANYTHING}:
            left["for no website"] += 1
        elif not c.begins <= today < c.ends:
            left["not good today"] += 1
        elif (c.name, c.key) in known:
            left["a root's other certificate"] += 1
        else:
            rest.append(c)
    # From the roots down, so that whatever is taken leads to one of them. One for each name and key: the one that's
    # nearest to a root, good for the longest time and checked soonest.
    taken, above = {}, known
    while True:
        level = {}
        for c in rest:
            if (c.issuer, c.issuer_key) in above and (c.name, c.key) not in taken:
                k = c.name, c.key
                if k not in level or c.worth() > level[k].worth():
                    level[k] = c
        if not level:
            break
        taken.update(level)
        above = set(level)
    chosen = {c.der for c in taken.values()}
    for c in rest:
        if c.der not in chosen:
            left["a second one for the same key" if (c.name, c.key) in taken else "without a root here"] += 1
    chosen = sorted(taken.values(), key=lambda c: (titles[c.der].lower(), c.der))
    # A report that ends in the middle still reads like a whole one.
    last = all_in(OURS) if os.path.exists(OURS) else []
    gone = [c for c in last if (c.name, c.key) not in taken and c.ends > today]
    if (len(chosen) < 0.95 * len(last) or len(gone) > 0.02 * len(last)) and os.environ.get("FEWER") != "yes":
        sys.exit(f"{len(chosen)} certificates, and the last list has {len(last)}, of which {len(gone)} are gone that haven't expired: "
                 "is the report whole? FEWER=yes takes it all the same")
    # OpenSSL checks every signature, up to a root.
    with tempfile.TemporaryDirectory() as t:
        with open(f"{t}/all.pem", "w") as f:
            f.writelines(pem(c) for c in chosen)
        for i, c in enumerate(chosen):
            with open(f"{t}/{i}.pem", "w") as f:
                f.write(pem(c))
        for i in range(0, len(chosen), 200):
            r = subprocess.run(["openssl", "verify", "-no-CApath", "-no-CAstore", "-CAfile", roots, "-untrusted", f"{t}/all.pem"]
                               + [f"{t}/{n}.pem" for n in range(i, min(i + 200, len(chosen)))], capture_output=True, text=True)
            if r.returncode:
                sys.exit(f"OpenSSL refuses some of them:\n{r.stdout[-2000:]}{r.stderr[-2000:]}")
    with open(OURS + ".new", "w", encoding="utf-8") as f:
        f.write(f"# Certificates of authorities between websites' own and the roots, as of {now:%Y-%m-%d}: {len(chosen)}.\n"
                "# From the Common CA Database (CCADB, https://www.ccadb.org) under the\n"
                "# Community Data License Agreement - Permissive - Version 2.0 (https://cdla.dev/permissive-2-0/).\n"
                f"# Its reports at {REPORTS} and their SHA-256:\n" + "".join(f"# {s} {w}\n" for w, s in sums) + "# Written by between.py; see README.md.\n")
        for c in chosen:
            f.write(f"\n# {titles[c.der]}\n{pem(c)}")
    os.replace(OURS + ".new", OURS)
    print(f"{len(chosen)} of {len(rows)} certificates; left out: " + ", ".join(f"{n} {why}" for why, n in left.items()))
    print(f"{len(gone)} of the last list are gone, though they haven't expired")


def pem(c):
    return "-----BEGIN CERTIFICATE-----\n" + "\n".join(textwrap.wrap(base64.b64encode(c.der).decode(), 64)) + "\n-----END CERTIFICATE-----\n"


def resource(folder, path=OURS):
    os.makedirs(folder, exist_ok=True)
    places = {}
    for c in all_in(path):
        if places.setdefault(c.place(), c.der) != c.der:
            sys.exit("two certificates for one name and key")
    for place, der in places.items():
        with open(os.path.join(folder, place), "wb") as f:
            f.write(der)
    with open(os.path.join(folder, "between.gresource.xml"), "w") as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?>\n<gresources>\n  <gresource prefix="/between">\n'
                + "".join(f"    <file>{p}</file>\n" for p in sorted(places)) + "  </gresource>\n</gresources>\n")
    print(len(places), "certificates")


if __name__ == "__main__":
    if sys.argv[1:2] == ["renew"] and len(sys.argv) < 4:
        renew(*sys.argv[2:])
    elif sys.argv[1:2] == ["resource"] and len(sys.argv) in (3, 4):
        resource(*sys.argv[2:])
    else:
        sys.exit(__doc__)
