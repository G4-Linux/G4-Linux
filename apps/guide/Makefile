# SPDX-License-Identifier: GPL-2.0-or-later
# g4-guide: Guide, G4 Linux's user guide (GTK 3), and its pages (pages/*.md, listed in pages/topics).
#   make && make DESTDIR=... install; make check

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=
DATA = $(PREFIX)/share/g4linux/guide

override CFLAGS += -std=gnu11 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -DGUIDE_DIR='"$(DATA)"' $(shell $(PKG_CONFIG) --cflags gtk+-3.0 x11)
LDLIBS += $(shell $(PKG_CONFIG) --libs gtk+-3.0 x11) -lm

OBJ = main.o window.o view.o page.o

# The list as it's installed: Title[de]=... and the like wait until someone who speaks the language has read them (add them
# here, and their pages to install). The pages' own headings, [files], have nothing before the bracket: they stay.
LIST = sed '/^[A-Za-z][A-Za-z]*\[/d' pages/topics

all: g4-guide

g4-guide: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJ) $(LDLIBS)

$(OBJ): page.h g4tr.h Makefile
main.o window.o view.o: guide.h
main.o: linger.h
window.o: g4menu.h g4glass.h g4frame.h

# The reader and the search, without a window, on bad pages too; then every page: its links, its place in topics
check:
	$(CC) -std=gnu11 -g -O1 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
		-o test-page tests/test-page.c page.c $(shell $(PKG_CONFIG) --cflags --libs gio-2.0)
	./test-page pages
	# (and with the list as it's installed)
	rm -rf test-pages; mkdir test-pages; cp pages/*.md test-pages/; $(LIST) > test-pages/topics; ./test-page test-pages; r=$$?; rm -rf test-pages; exit $$r

install: g4-guide
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/share/applications $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps $(DESTDIR)$(DATA)
	install -m 755 g4-guide $(DESTDIR)$(PREFIX)/bin/g4-guide
	install -m 644 g4-guide.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-guide.desktop
	install -m 644 g4-guide.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps/g4-guide.png
	install -m 644 pages/*.md $(DESTDIR)$(DATA)/
	$(LIST) > $(DESTDIR)$(DATA)/topics
	chmod 644 $(DESTDIR)$(DATA)/topics

clean:
	rm -rf g4-guide test-page test-pages $(OBJ)

.PHONY: all check install clean
