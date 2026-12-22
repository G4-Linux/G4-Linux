# SPDX-License-Identifier: GPL-2.0-or-later
# Backups: the engine (g4-backup, libc only: it runs as root) and its window (g4-backups, GTK 3).
#   make && make DESTDIR=... install
# The polkit policy names the engine at /usr/bin/g4-backup: keep PREFIX=/usr for an installed system.

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=
WARN = -std=gnu11 -Wall -Wextra

ENGINE = main.c util.c disk.c accounts.c snap.c run.c restore.c import.c

APP = app.c client.c look.c
APP_CFLAGS := $(shell $(PKG_CONFIG) --cflags gtk+-3.0 x11)
APP_LIBS := $(shell $(PKG_CONFIG) --libs gtk+-3.0 x11)

all: g4-backup g4-backups

g4-backups: $(APP) app.h g4menu.h g4glass.h g4frame.h Makefile
	$(CC) $(WARN) $(CFLAGS) $(CPPFLAGS) $(APP_CFLAGS) $(LDFLAGS) -o $@ $(APP) $(APP_LIBS)

g4-backup: $(ENGINE) engine.h Makefile
	$(CC) $(WARN) $(CFLAGS) $(CPPFLAGS) -D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64 $(LDFLAGS) -o $@ $(ENGINE)

# For the tests, never for installing: its settings, state and accounts under TEST_ROOT, and loop disks allowed.
TEST_ROOT ?= /var/tmp/g4-backup-test/root
test-engine: $(ENGINE) engine.h Makefile
	$(CC) $(WARN) $(CFLAGS) $(CPPFLAGS) -D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64 -DTESTROOT='"$(TEST_ROOT)"' $(LDFLAGS) \
		-o g4-backup-test $(ENGINE)

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/applications $(DESTDIR)$(PREFIX)/share/polkit-1/actions \
		$(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps $(DESTDIR)/etc/cron.hourly $(DESTDIR)$(PREFIX)/lib/udev/rules.d \
		$(DESTDIR)$(PREFIX)/lib/tmpfiles.d
	install -m 755 g4-backup $(DESTDIR)$(PREFIX)/bin/g4-backup
	install -m 755 g4-backups $(DESTDIR)$(PREFIX)/bin/g4-backups
	install -m 644 g4-backups.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-backups.desktop
	install -m 644 g4-backups.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps/g4-backups.png
	install -m 644 org.g4linux.backup.policy $(DESTDIR)$(PREFIX)/share/polkit-1/actions/org.g4linux.backup.policy
	install -m 755 g4-backup.cron $(DESTDIR)/etc/cron.hourly/g4-backup
	install -m 644 72-g4-backup.rules $(DESTDIR)$(PREFIX)/lib/udev/rules.d/72-g4-backup.rules
	install -m 644 g4-backup.tmpfiles $(DESTDIR)$(PREFIX)/lib/tmpfiles.d/g4-backup.conf

clean:
	rm -f g4-backup g4-backups g4-backup-test *.o

.PHONY: all install test-engine clean
