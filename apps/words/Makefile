# SPDX-License-Identifier: GPL-2.0-or-later
# The word list for spell checking (/usr/share/g4linux/words), made from Hunspell's English dictionaries.
#   make && make DESTDIR=... install         make check: the tests (GTK, and a display)

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=
DICT ?= /usr/share/hunspell

GLIB = $(shell $(PKG_CONFIG) --cflags --libs glib-2.0)
GTK = $(shell $(PKG_CONFIG) --cflags --libs gtk+-3.0)
WARN = -std=gnu11 -Wall -Wextra

all: words

mkwords: mkwords.c
	$(CC) $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ mkwords.c $(GLIB)

words: mkwords nz.txt
	./mkwords $@ nz.txt $(foreach l,GB AU US CA ZA,$(DICT)/en_$(l))

spell-test: test.c spell.h
	$(CC) $(CFLAGS) $(WARN) $(LDFLAGS) -o $@ test.c $(GTK)

check: words spell-test
	G4_WORDS=words ./spell-test

# The dictionaries' own notes and licence go with them.
README ?= $(firstword $(wildcard $(DICT)/../doc/myspell-en*/README_en_GB*))

words-credits.txt: CREDITS
	@test -n "$(README)" || { echo "no README of myspell-en beside $(DICT)"; exit 1; }
	{ cat CREDITS; bzcat -f "$(README)" 2>/dev/null || cat "$(README)"; } > $@

install: words words-credits.txt
	install -d $(DESTDIR)$(PREFIX)/share/g4linux
	install -m 644 words $(DESTDIR)$(PREFIX)/share/g4linux/words
	install -m 644 words-credits.txt $(DESTDIR)$(PREFIX)/share/g4linux/words-credits.txt

clean:
	rm -f mkwords words words-credits.txt spell-test

.PHONY: all check install clean
