# SPDX-License-Identifier: GPL-2.0-or-later
# g4-scan: G4 Linux's Scan (GTK 3; libsoup 3 and libxml2 to talk to the scanner; libjpeg-turbo;
# Avahi over D-Bus).
#   make && make check && make DESTDIR=... install

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=

PKGS = gtk+-3.0 libsoup-3.0 libxml-2.0 libjpeg x11
override CFLAGS += -std=gnu11 -Wall -Wextra $(shell $(PKG_CONFIG) --cflags $(PKGS))
LDLIBS += $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm

CORE = escl.o find.o doc.o
OBJ = main.o window.o $(CORE)

all: g4-scan

g4-scan: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

check: tests/check
	tests/check
tests/check: tests/check.o $(CORE)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/check.o $(CORE) $(LDLIBS)

$(OBJ) tests/check.o: scan.h g4tr.h g4menu.h g4frame.h g4glass.h g4save.h Makefile

install: g4-scan
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/applications \
		$(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps
	install -m 755 g4-scan $(DESTDIR)$(PREFIX)/bin/g4-scan
	install -m 644 g4-scan.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-scan.desktop
	install -m 644 g4-scan.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps/g4-scan.png

clean:
	rm -f g4-scan $(OBJ) tests/check tests/*.o

.PHONY: all check install clean
