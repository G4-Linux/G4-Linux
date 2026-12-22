# SPDX-License-Identifier: GPL-2.0-or-later
# g4-podcasts: G4 Linux's Podcasts (GTK 3, GStreamer, libsoup 3, libxml2, json-glib, SQLite).
#   make && make DESTDIR=... install

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=

PKGS = gtk+-3.0 gstreamer-1.0 libsoup-3.0 libxml-2.0 json-glib-1.0 sqlite3 libpng x11
override CFLAGS += -std=gnu11 -Wall -Wextra $(shell $(PKG_CONFIG) --cflags $(PKGS))
LDLIBS += $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm

SRC = main.c window.c list.c rows.c feed.c notes.c store.c net.c art.c player.c
OBJ = $(SRC:.c=.o)
SHARED = g4audio.h g4frame.h g4glass.h g4menu.h g4mpris.h g4save.h g4tr.h g4transport.h

all: g4-podcasts

g4-podcasts: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

$(OBJ): podcasts.h feed.h $(SHARED) Makefile

install: g4-podcasts
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/applications \
		$(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps
	install -m 755 g4-podcasts $(DESTDIR)$(PREFIX)/bin/g4-podcasts
	install -m 644 g4-podcasts.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-podcasts.desktop
	install -m 644 g4-podcasts.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps/g4-podcasts.png

clean:
	rm -f g4-podcasts $(OBJ)

.PHONY: all install clean
