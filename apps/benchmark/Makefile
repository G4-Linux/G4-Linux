# SPDX-License-Identifier: GPL-2.0-or-later
# g4-bench: how fast is this Mac, and did a change make it faster? The C library and nothing else.
# g4-benchmark: its window (GTK 3), which lets g4-bench do the measuring. (The road to the graphics chip it measures itself, in a process of its own.)
#   make && make DESTDIR=... install; make check

PREFIX ?= /usr
DESTDIR ?=
CC ?= cc
PKG_CONFIG ?= pkg-config
CFLAGS ?= -O2 -pipe
LDFLAGS ?=

# The measured code has to be the same whatever flags a build has: a loop written in plain C must not turn into AltiVec, or
# into a call of memcpy, or be left out as it's known what comes of it.
WORK = -std=gnu11 -Wall -Wextra -O2 -fno-tree-vectorize -fno-tree-slp-vectorize -fno-tree-loop-distribute-patterns -fno-builtin -fno-unroll-loops -fno-lto
# As every program of the disc is built (its compiler sets both by itself): without them a 32-bit program asks for times, files and folders by
# older system calls than those programs do.
WORK += -D_FILE_OFFSET_BITS=64 -D_TIME_BITS=64
ifneq (,$(findstring powerpc,$(shell $(CC) -dumpmachine)))
WORK += -mno-altivec
VECTOR = -maltivec -mabi=altivec
endif

SRC = main.c engine.c work.c clock.c stats.c noise.c json.c machine.c private.c report.c cpu.c vector.c vector-altivec.c memory.c copy.c libc.c kernel.c kernel-work.c altivec.c disk.c
OBJ = $(SRC:.c=.o)
# g4-bench-x, the same with the tests that need a display. It's a program of its own, so that g4-bench needs none.
XOBJ = main.o engine-x.o work.o clock.o stats.o noise.o json.o machine.o private.o report.o altivec.o disk.o x.o gl.o

APP = app.c send.c road.c road-run.c results.c names.c reference.c json.c

all: g4-bench g4-benchmark

g4-benchmark: $(APP) app.h json.h g4menu.h g4road.h g4tr.h Makefile
	$(CC) -std=gnu11 -Wall -Wextra -D_FILE_OFFSET_BITS=64 $(CFLAGS) $(CPPFLAGS) $(shell $(PKG_CONFIG) --cflags gtk+-3.0 x11 xext xcomposite) $(LDFLAGS) -o $@ $(APP) $(shell $(PKG_CONFIG) --libs gtk+-3.0 x11 xext xcomposite) -lm

g4-bench: $(OBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -pthread -o $@ $(OBJ) -lm

$(filter-out vector-altivec.o,$(OBJ)): %.o: %.c bench.h json.h work.h Makefile
	$(CC) $(CFLAGS) $(WORK) -pthread -c -o $@ $<

# The one file with AltiVec in it; the program looks at the processor before it goes there.
vector-altivec.o: vector-altivec.c vector.h
	$(CC) $(CFLAGS) $(WORK) $(VECTOR) -c -o $@ $<

vector.o: vector.h

graphics: g4-bench-x
g4-bench-x: $(XOBJ)
	$(CC) $(CFLAGS) $(LDFLAGS) -pthread -o $@ $(XOBJ) -lXrender -lXext -lX11 -lGL -lm

engine-x.o: engine.c bench.h work.h Makefile
	$(CC) $(CFLAGS) $(WORK) -DGRAPHICS -pthread -c -o $@ $<

x.o gl.o: %.o: %.c bench.h Makefile
	$(CC) $(CFLAGS) $(WORK) -pthread -c -o $@ $<

install: all
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/libexec/g4linux $(DESTDIR)$(PREFIX)/share/g4linux/benchmark $(DESTDIR)$(PREFIX)/share/applications $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps
	install -m 755 g4-bench $(DESTDIR)$(PREFIX)/bin/g4-bench
	install -m 755 g4-benchmark $(DESTDIR)$(PREFIX)/bin/g4-benchmark
	install -m 755 g4-bench-send $(DESTDIR)$(PREFIX)/libexec/g4linux/g4-bench-send
	install -m 644 g4-benchmark.desktop $(DESTDIR)$(PREFIX)/share/applications/g4-benchmark.desktop
	install -m 644 g4-benchmark.png $(DESTDIR)$(PREFIX)/share/icons/hicolor/128x128/apps/g4-benchmark.png
	install -m 644 schema/g4-bench-1.schema.json $(DESTDIR)$(PREFIX)/share/g4linux/benchmark/g4-bench-1.schema.json

check: all
	tests/check.sh

clean:
	rm -f g4-bench g4-bench-x $(OBJ) $(XOBJ)

.PHONY: all graphics install clean check
