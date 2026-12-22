#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Backups' icon (g4-backups.png), drawn here: a disk from the front, and a page with its copy.
  make-icon.py | rsvg-convert -w 128 -h 128 > g4-backups.png   (or ImageMagick's convert svg:- png:-)"""
print('''<svg xmlns="http://www.w3.org/2000/svg" width="128" height="128" viewBox="0 0 128 128">
<defs>
<linearGradient id="d" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#f4f5f7"/><stop offset="1" stop-color="#b4b8c0"/></linearGradient>
<linearGradient id="f" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#9aa0aa"/><stop offset="1" stop-color="#7d838e"/></linearGradient>
<linearGradient id="g" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffa63d"/><stop offset="1" stop-color="#ef7a0e"/></linearGradient>
</defs>
<rect x="12" y="25" width="104" height="80" rx="13" fill="#000" opacity=".16"/>
<rect x="12" y="22" width="104" height="80" rx="13" fill="url(#d)" stroke="#8d929b"/>
<path d="M12.5 82H115.500V89a13 13 0 0 1-13 13H25.500a13 13 0 0 1-13-13Z" fill="url(#f)"/>
<circle cx="26" cy="92" r="3.200" fill="#7df0a0"/>
<rect x="84" y="90" width="20" height="4" rx="2" fill="#5f656f"/>
<circle cx="80" cy="74" r="35" fill="#fff"/>
<circle cx="80" cy="74" r="32" fill="url(#g)"/>
<rect x="65" y="56" width="23" height="29" rx="3" fill="#fff" opacity=".62"/>
<rect x="73" y="63" width="23" height="29" rx="3" fill="#fff" stroke="#e8740c" stroke-width="2"/>
<path d="M78.500 71H90.500M78.500 77H90.500M78.500 83H86.500" stroke="#e8740c" stroke-width="2.600" stroke-linecap="round"/>
</svg>''')
