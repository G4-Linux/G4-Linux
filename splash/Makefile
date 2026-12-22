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
	$(CC) $(CFLAGS) -Wno-unused-function -fsanitize=address,undefined -o $@ test-screen.c $(LDLIBS) && ./$@

install: g4-splash
	install -Dm755 g4-splash $(DESTDIR)$(PREFIX)/bin/g4-splash

clean:
	rm -f g4-splash mkwords words.h test-render test-colour test-quiet test-screen *.ppm

.PHONY: test test-colour test-quiet test-screen install clean
