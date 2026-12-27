# SPDX-License-Identifier: GPL-2.0-or-later
# Doom in the App Store: g4-doom, which goes straight into the game, and its window (GTK 3).
#   make && make DESTDIR=... install

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=

override CFLAGS += -std=gnu11 -Wall -Wextra -DLIBEXEC='"$(PREFIX)/libexec"' -DBINDIR='"$(PREFIX)/bin"'
GTK = $(shell $(PKG_CONFIG) --cflags gtk+-3.0)
LDLIBS = $(shell $(PKG_CONFIG) --libs gtk+-3.0)

all: g4-doom g4-doom-window

g4-doom: main.c wad.c wad.h Makefile
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ main.c wad.c -ldl

g4-doom-window: window.c wad.c wad.h g4tr.h Makefile
	$(CC) $(CFLAGS) $(GTK) $(LDFLAGS) -o $@ window.c wad.c $(LDLIBS)

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/libexec $(DESTDIR)$(PREFIX)/share/applications \
		$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps
	install -m 755 g4-doom $(DESTDIR)$(PREFIX)/bin/g4-doom
	install -m 755 g4-doom-window $(DESTDIR)$(PREFIX)/libexec/g4-doom-window
	install -m 644 g4-doom.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-doom.desktop
	install -m 644 g4-doom.svg g4-freedoom.svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/

clean:
	rm -f g4-doom g4-doom-window

.PHONY: all install clean
