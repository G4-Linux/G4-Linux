#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Everything made from the mark (mark.svg), pictures too. Runs in the VM (needs rsvg-convert):
#   bin/forge run branding/art/make-mark.sh
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
python3 make-mark.py
python3 ../fetch/make-logo.py > ../fetch/g4-logo.txt
python3 ../fetch/make-logo.py --narrow > ../fetch/g4-logo-narrow.txt
rsvg-convert -h 200 mark-paua.svg -o welcome-g4.png          # the Setup Assistant's
