#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""towns.py FOLDER: makes towns.xz, the towns the weather can be for, from GeoNames' lists.

FOLDER holds cities1000.txt, countryInfo.txt and admin1CodesASCII.txt from https://download.geonames.org/export/dump/
(GeoNames, Creative Commons Attribution 4.0). Every town of more than about a thousand people, the largest first. Lines:
  Z<tab>Pacific/Auckland              the time zones, numbered from 0
  R<tab>Tasman, New Zealand           the regions, numbered from 0
  Motueka<tab><tab>12<tab>3<tab>-41.13<tab>173.01     a town: name, what to look for if that isn't the name as it's
                                      written (no accents; or its English name), region, time zone, latitude, longitude
"""
import lzma, os, sys, unicodedata

ENGLISH = {"Köln": "Cologne", "Göteborg": "Gothenburg", "Nürnberg": "Nuremberg", "Sevilla": "Seville", "Torino": "Turin", "Genova": "Genoa",
           "Zaragoza": "Saragossa", "Antwerpen": "Antwerp", "Gent": "Ghent", "Brugge": "Bruges", "Den Haag": "The Hague", "Livorno": "Leghorn"}


def rows(folder, name):
    with open(os.path.join(folder, name), encoding="utf-8") as f:
        for line in f:
            if not line.startswith("#"):
                yield line.rstrip("\n").split("\t")


def plain(s):
    s = s.replace("ʻ", "").replace("’", "'").replace("‘", "")
    return "".join(c for c in unicodedata.normalize("NFKD", s) if not unicodedata.combining(c))


def main(folder):
    countries = {r[0]: r[4] for r in rows(folder, "countryInfo.txt")}
    regions = {r[0]: r[1] for r in rows(folder, "admin1CodesASCII.txt")}
    towns, seen = [], set()
    for r in rows(folder, "cities1000.txt"):
        if r[7] in ("PPLX", "PPLH", "PPLQ", "PPLW") or not r[17]:      # parts of towns, and those that are no more
            continue
        region = regions.get(r[8] + "." + r[10], "")
        towns.append((-int(r[14] or 0), r[1], r[2], ", ".join(x for x in (region, countries.get(r[8], r[8])) if x), r[17], float(r[4]), float(r[5])))
    towns.sort()
    z, g, out = {}, {}, []
    for _, name, ascii_name, region, zone, lat, lon in towns:
        if (name, region) in seen or "\t" in name:
            continue
        seen.add((name, region))
        look = ENGLISH.get(name) or ("" if name.isascii() else plain(name) if plain(name).isascii() else ascii_name)
        out.append("%s\t%s\t%d\t%d\t%.2f\t%.2f\n" % (name, look, g.setdefault(region, len(g)), z.setdefault(zone, len(z)), lat, lon))
    text = "# Towns: GeoNames (geonames.org), Creative Commons Attribution 4.0\n" + "".join("Z\t%s\n" % k for k in z) + "".join("R\t%s\n" % k for k in g) + "".join(out)
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "towns.xz"), "wb") as f:
        f.write(lzma.compress(text.encode(), check=lzma.CHECK_CRC32, preset=9 | lzma.PRESET_EXTREME))
    print(len(out), "towns,", len(z), "time zones,", len(g), "regions;", len(text.encode()) // 1024, "KB, packed", os.path.getsize(os.path.join(here, "towns.xz")) // 1024, "KB")


if __name__ == "__main__":
    main(sys.argv[1])
