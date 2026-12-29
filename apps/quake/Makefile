# SPDX-License-Identifier: GPL-2.0-or-later
# The three Quakes in the App Store: a launcher that goes straight into the game, and its few words (GTK 3).
#   make GAME=1 && make GAME=1 DESTDIR=... install      (1: Quake, 2: Quake II, 3: Quake III Arena)

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=
GAME ?= 1

NAME = g4-quake$(filter-out 1,$(GAME))
override CFLAGS += -std=gnu11 -Wall -Wextra -DGAME=$(GAME) -DLIBEXEC='"$(PREFIX)/libexec"'
GTK = $(shell $(PKG_CONFIG) --cflags gtk+-3.0)
LDLIBS = $(shell $(PKG_CONFIG) --libs gtk+-3.0)

all: $(NAME) $(NAME)-window

$(NAME): main.c Makefile
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ main.c -ldl

$(NAME)-window: window.c g4tr.h Makefile
	$(CC) $(CFLAGS) $(GTK) $(LDFLAGS) -o $@ window.c $(LDLIBS)

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/libexec $(DESTDIR)$(PREFIX)/share/applications \
		$(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps
	install -m 755 $(NAME) $(DESTDIR)$(PREFIX)/bin/$(NAME)
	install -m 755 $(NAME)-window $(DESTDIR)$(PREFIX)/libexec/$(NAME)-window
	install -m 644 $(NAME).desktop $(DESTDIR)$(PREFIX)/share/applications/$(NAME).desktop
	install -m 644 $(NAME).svg $(DESTDIR)$(PREFIX)/share/icons/hicolor/scalable/apps/

clean:
	rm -f g4-quake g4-quake2 g4-quake3 g4-quake-window g4-quake2-window g4-quake3-window

.PHONY: all install clean
