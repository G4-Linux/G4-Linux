# SPDX-License-Identifier: GPL-2.0-or-later
# g4-lathe: G4 Linux's code editor (GTK 3 and VTE 2.91).
#   make && make DESTDIR=... install; make check

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=

PKGS = gtk+-3.0 vte-2.91 x11
# (files of 2 GB and more can be looked at on a 32-bit Mac too, if only to be refused)
LFS = -D_FILE_OFFSET_BITS=64
override CFLAGS += -std=gnu11 -Wall -Wextra $(LFS) $(shell $(PKG_CONFIG) --cflags $(PKGS))
LDLIBS += $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm

SRC = main.c window.c session.c prefs.c file.c edit.c access.c buf.c syntax.c tree.c palette.c trust.c gitkeys.c search.c git.c panel.c place.c profiles.c lsp.c json.c
OBJ = $(SRC:.c=.o)

all: g4-lathe

g4-lathe: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

$(OBJ): g4tr.h g4keep.h lathe.h edit.h buf.h syntax.h file.h Makefile
window.o: g4menu.h g4glass.h g4frame.h
main.o: linger.h
panel.o place.o: place.h
panel.o profiles.o: profiles.h
lsp.o json.o: json.h
git.o gitkeys.o: gitkeys.h

# The parts without a window: the text, its colours, finding, places in output, JSON
check:
	$(CC) -std=gnu11 -g -O1 -Wall -Wextra $(LFS) -fsanitize=address,undefined -fno-sanitize-recover=undefined -o test-core \
		tests/test-core.c buf.c syntax.c place.c json.c gitkeys.c file.c $(shell $(PKG_CONFIG) --cflags --libs gio-2.0)
	./test-core

install: g4-lathe
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/applications
	install -m 755 g4-lathe $(DESTDIR)$(PREFIX)/bin/g4-lathe
	install -m 644 g4-lathe.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-lathe.desktop

clean:
	rm -f g4-lathe test-core $(OBJ)

.PHONY: all check install clean
