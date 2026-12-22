# SPDX-License-Identifier: GPL-2.0-or-later
# g4-camera: G4 Linux's Camera (GTK 3; Video4Linux and FireWire straight from the kernel;
# libjpeg-turbo; GStreamer for videos).
#   make && make check && make DESTDIR=... install

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=

PKGS = gtk+-3.0 gstreamer-1.0 libjpeg x11 xext
override CFLAGS += -std=gnu11 -Wall -Wextra $(shell $(PKG_CONFIG) --cflags $(PKGS))
LDLIBS += $(shell $(PKG_CONFIG) --libs $(PKGS)) -lm

CORE = convert.o effects.o source.o iidc.o engine.o record.o save.o
OBJ = main.o window.o $(CORE)

all: g4-camera

g4-camera: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

# The parts without a window, tested; and timed (bench SECONDS-A-TEST).
check: tests/check tests/fakecam.so
	tests/check
	LD_PRELOAD=tests/fakecam.so tests/check fake
	FAKECAM_TIGHT=1 FAKECAM_LOSE=1 LD_PRELOAD=tests/fakecam.so tests/check fake
	FAKECAM_LATE=1 LD_PRELOAD=tests/fakecam.so tests/check fake
	FAKECAM_GONE=12 LD_PRELOAD=tests/fakecam.so tests/check fake
	FAKECAM_STUCK=4500 LD_PRELOAD=tests/fakecam.so tests/check stuck
	tests/check film
tests/check: tests/check.o $(CORE)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/check.o $(CORE) $(LDLIBS)
tests/bench: tests/bench.o $(CORE)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ tests/bench.o $(CORE) $(LDLIBS)
tests/fakecam.so: tests/fakecam.c
	$(CC) -std=gnu11 -Wall -Wextra -O1 -fPIC -shared -o $@ $< -ldl

$(OBJ) tests/check.o tests/bench.o: camera.h g4tr.h g4menu.h g4frame.h g4glass.h g4save.h Makefile

install: g4-camera
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/applications \
		$(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps
	install -m 755 g4-camera $(DESTDIR)$(PREFIX)/bin/g4-camera
	install -m 644 g4-camera.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-camera.desktop
	install -m 644 g4-camera.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps/g4-camera.png

clean:
	rm -f g4-camera $(OBJ) tests/check tests/bench tests/*.o tests/*.so

.PHONY: all check install clean
