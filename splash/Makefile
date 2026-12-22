PREFIX ?= /usr
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
override CFLAGS += -std=gnu99 -Wall -Wextra
override LDLIBS += -lm

# The words under the G4: the release's name and number, as a picture (mkwords.c). WORDS is
# number (Tasman 27), name (Tasman), full (G4 Linux 27, Tasman under it) or none.
OS_RELEASE ?= ../branding/system/os-release
FONT ?= /usr/share/fonts/inter/Inter-Regular.ttf
WORDS ?= number

all: g4-splash g4-splash-down

# What the shutdown screen says: after ten seconds; and once all is closed, for a Mac whose power
# doesn't go off, or that doesn't start again.
SLOW ?= Still closing things down. Please leave the Mac on.
STAYS_ON ?= If the Mac stays on, hold its power button for five seconds.
NO_RESTART ?= If the Mac doesn’t restart, hold its power button for five seconds.

g4-splash-down: g4-splash-down.c g4-splash.c mark.h down.h
	$(CC) $(CFLAGS) -Wno-unused-function $(LDFLAGS) -Wl,-z,now -o $@ $< $(LDLIBS)

down.h: mkwords $(OS_RELEASE)
	./mkwords $(OS_RELEASE) $(FONT) say "$(SLOW)" "$(STAYS_ON)" "$(NO_RESTART)" > $@.new && mv $@.new $@

g4-splash: g4-splash.c mark.h words.h
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LDLIBS)

mkwords: mkwords.c
	$(CC) $(CFLAGS) $$($(PKG_CONFIG) --cflags freetype2) $(LDFLAGS) -o $@ $< $$($(PKG_CONFIG) --libs freetype2)

words.h: mkwords $(OS_RELEASE)
	if [ $(WORDS) = none ]; then : > $@; else ./mkwords $(OS_RELEASE) $(FONT) $(WORDS) > $@.new && mv $@.new $@; fi

test: test-render.c g4-splash.c mark.h words.h
	$(CC) $(CFLAGS) -o test-render test-render.c $(LDLIBS) && ./test-render

test-colour: test-colour.c g4-splash.c mark.h
	$(CC) $(CFLAGS) -Wno-unused-function -fsanitize=address,undefined -o $@ test-colour.c $(LDLIBS) && ./$@

test-quiet: test-quiet.c g4-splash.c mark.h
	$(CC) $(CFLAGS) -Wno-unused-function -fsanitize=address,undefined -o $@ test-quiet.c $(LDLIBS) && ./$@

test-screen: test-screen.c g4-splash.c mark.h words.h
	$(CC) $(CFLAGS) -Wno-unused-function -fsanitize=address,undefined -pthread -o $@ test-screen.c $(LDLIBS) && ./$@ && ./$@ kept

test-down: test-down.c g4-splash-down.c g4-splash.c mark.h down.h
	$(CC) $(CFLAGS) -Wno-unused-function -fsanitize=address,undefined -o $@ test-down.c $(LDLIBS) && ./$@

install: all
	install -Dm755 g4-splash $(DESTDIR)$(PREFIX)/bin/g4-splash
	install -Dm755 g4-splash-down $(DESTDIR)$(PREFIX)/bin/g4-splash-down

clean:
	rm -f g4-splash g4-splash-down mkwords words.h down.h test-render test-colour test-quiet test-screen test-down *.ppm

.PHONY: all test test-colour test-quiet test-screen test-down install clean
