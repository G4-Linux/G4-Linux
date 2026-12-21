# SPDX-License-Identifier: GPL-2.0-or-later
# g4linux/languages: the translations, compiled for the C library.
PREFIX ?= /usr
DESTDIR ?=
PYTHON ?= python3
PO := $(wildcard po/*.po)

all: $(PO:po/%.po=mo/%/LC_MESSAGES/g4linux.mo)
mo/%/LC_MESSAGES/g4linux.mo: po/%.po g4tr.py
	$(PYTHON) g4tr.py compile $< $@

install: all
	install -d $(DESTDIR)$(PREFIX)/share/locale
	[ ! -d mo ] || cp -R mo/. $(DESTDIR)$(PREFIX)/share/locale/

.PHONY: all install
