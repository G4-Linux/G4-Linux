# SPDX-License-Identifier: GPL-2.0-or-later
PREFIX ?= /usr
CC ?= cc
CXX ?= c++
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
CXXFLAGS ?= -O2 -pipe
# (libxml2 for Reader: Calendar and Contacts use it too, and WebKit itself)
override CFLAGS += -std=gnu11 -Wall -Wextra -Wno-unused-parameter $(shell $(PKG_CONFIG) --cflags webkit2gtk-4.1 gtk+-3.0 libsoup-3.0 libxml-2.0)
override LDLIBS += $(shell $(PKG_CONFIG) --libs webkit2gtk-4.1 gtk+-3.0 libsoup-3.0 libxml-2.0) -lm

# The libraries that most of the Browser's names are in are searched first, so it starts sooner. STRICT=1: stop if the list is out of date.
STRICT ?= 0
READELF ?= readelf
FIRST := $(shell CC='$(CC)' CFLAGS='$(filter -m%,$(CFLAGS))' LDFLAGS='$(LDFLAGS)' READELF="$(READELF)" STRICT="$(STRICT)" ./first-libraries.sh first-libraries || echo stop)
ifeq ($(lastword $(FIRST)),stop)
$(error first-libraries is out of date)
endif

# The blocker's lists (scripts/browser/make-blocklist.py makes them).
LISTS := $(sort $(wildcard blocklist/g4-*.json))

all: g4-browser g4-page.so filters

g4-browser: g4-browser.c reader.c reader.h g4pages.h standstill.h tabsleep.h compiler.h kept.h startpage.h marksbar.h bookmarks.h bookmarks-file.h markicons.h iconpng.h settings.h sitedata.h giveway.h noanswer.h wholescreen.h pageends.h lightway.h lastlook.h first-libraries
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(FIRST) g4-browser.c reader.c $(LDLIBS)

# (goes into the pages' processes, which have these libraries already)
g4-page.so: page-part.c putaway.h lastwords.h
	$(CC) $(CFLAGS) $(LDFLAGS) -shared -fPIC -o $@ $< -Wl,--as-needed $(LDLIBS)

compile-blocklists: compile-blocklists.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

join-blocklists: join-blocklists.cc
	$(CXX) $(CXXFLAGS) -std=c++20 -Wall -Wextra $(LDFLAGS) -o $@ $<

# The lists in WebKit's compiled form, which is in the CPU's byte order: made on the kind
# of machine they're for (for a G4, in the PowerPC build root), never copied across.
filters: compile-blocklists join-blocklists $(LISTS) blocklist/SOURCES
	rm -rf filters.tmp
	./compile-blocklists filters.tmp $(LISTS)
	./join-blocklists filters.tmp/ContentRuleList-*
	for l in $(LISTS); do basename $$l .json; done > filters.tmp/lists
	cp blocklist/SOURCES filters.tmp/SOURCES
	rm -rf filters && mv filters.tmp filters

install: g4-browser g4-page.so filters
	install -Dm755 g4-browser $(DESTDIR)$(PREFIX)/bin/g4-browser
	install -Dm755 g4-page.so $(DESTDIR)$(PREFIX)/lib/g4-browser/g4-page.so
	install -Dm644 limits.conf $(DESTDIR)/etc/security/limits.d/g4-browser.conf
	install -Dm755 g4-watch $(DESTDIR)$(PREFIX)/bin/g4-watch
	install -Dm644 start.html $(DESTDIR)$(PREFIX)/share/g4-browser/start.html
	install -d $(DESTDIR)$(PREFIX)/share/g4-browser/filters
	install -m644 filters/* $(DESTDIR)$(PREFIX)/share/g4-browser/filters/
	install -Dm644 blocklist/LICENSE $(DESTDIR)$(PREFIX)/share/g4-browser/filters/LICENSE
	install -Dm644 g4-browser.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-browser.desktop

clean:
	rm -rf g4-browser g4-page.so compile-blocklists join-blocklists filters filters.tmp

.PHONY: all install clean
