# SPDX-License-Identifier: GPL-2.0-or-later
# g4-today: the Today panel (GTK 3, libical, libsoup 3, json-glib).
#   make && make DESTDIR=... install

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=

PKGS = gtk+-3.0 libical libsoup-3.0 json-glib-1.0 x11
override CFLAGS += -std=gnu11 -Wall -Wextra -DG_LOG_DOMAIN=\"g4-today\" $(shell $(PKG_CONFIG) --cflags $(PKGS))
LDLIBS += $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm

SRC = main.c panel.c glass.c widgets.c weather.c notes.c places.c towns.c settings.c data.c
OBJ = $(SRC:.c=.o)

all: g4-today towns

# The towns the weather can be for, made by towns.py
towns: towns.xz
	xz -dc towns.xz > $@.new && mv $@.new $@

g4-today: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

$(OBJ): today.h g4temp.h repeat.h rrule.h Makefile

# ticking reminders, without the panel
today-test: test.o data.o
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)
test.o: today.h Makefile

install: g4-today towns
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/g4linux
	install -m 644 towns $(DESTDIR)$(PREFIX)/share/g4linux/towns
	install -m 755 g4-today $(DESTDIR)$(PREFIX)/bin/g4-today

clean:
	rm -f today-test test.o g4-today towns towns.new $(OBJ)

.PHONY: all install clean
