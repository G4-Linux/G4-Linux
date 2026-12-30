/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Loaded into a program (LD_PRELOAD): keeps the last 16 lists of commands it handed to a Radeon, in the file FREEZE_LISTS names
 * (in memory, /dev/shm: nothing is written to a disk). radeon-freeze.py saves them if the chip stands still. Everything in the Mac's
 * own byte order: a page with "G4FL", how many lists there were; then 16 places of 16384 + 4 words: number, milliseconds, how many
 * words (what's over 16384 is left out, the number says it), how many buffers it names, and the words. */
#define _GNU_SOURCE
#include <drm/radeon_drm.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

enum { PLACES = 16, WORDS = 16384, PLACE = 4 + WORDS, SIZE = 4096 + PLACES * PLACE * 4 };
static uint32_t *at;

static void keep(const struct drm_radeon_cs *cs)
{
	static int tried; int fd; const char *name;
	if (!at && !tried++ && (name = getenv("FREEZE_LISTS")) && (fd = open(name, O_RDWR | O_CREAT | O_CLOEXEC, 0644)) >= 0) {
		if (!ftruncate(fd, SIZE) && (at = mmap(NULL, SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) != MAP_FAILED) at[0] = 0x4734464c; else at = NULL;
		close(fd);
	}
	if (!at) return;
	const uint64_t *chunks = (const uint64_t *)(uintptr_t)cs->chunks; uint32_t n = at[1], *p = at + 1024 + n % PLACES * PLACE; struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t); p[0] = n; p[1] = t.tv_sec * 1000 + t.tv_nsec / 1000000; p[2] = p[3] = 0;
	for (unsigned i = 0; i < cs->num_chunks; i++) {
		const struct drm_radeon_cs_chunk *c = (const void *)(uintptr_t)chunks[i];
		if (c->chunk_id == RADEON_CHUNK_ID_IB) { p[2] = c->length_dw; memcpy(p + 4, (const void *)(uintptr_t)c->chunk_data, 4 * (c->length_dw < WORDS ? c->length_dw : WORDS)); }
		if (c->chunk_id == RADEON_CHUNK_ID_RELOCS) p[3] = c->length_dw * 4 / sizeof(struct drm_radeon_cs_reloc);
	}
	at[1] = n + 1;
}
static int pass(const char *name, void **real, int fd, unsigned long request, void *arg)
{
	static __thread int inside;	/* (one of the two may call the other) */
	if (!*real) *real = dlsym(RTLD_NEXT, name);
	if (!inside && (uint32_t)request == (uint32_t)DRM_IOCTL_RADEON_CS) keep(arg);
	inside++; int r = ((int (*)(int, unsigned long, void *))*real)(fd, request, arg); inside--;
	return r;
}
#define ONE(symbol, function) int function(int fd, unsigned long request, ...) __asm__(symbol); int function(int fd, unsigned long request, ...) { static void *real; va_list a; va_start(a, request); void *arg = va_arg(a, void *); va_end(a); return pass(symbol, &real, fd, request, arg); }
ONE("ioctl", ioctl_as_ever)
ONE("__ioctl_time64", ioctl_with_long_time)	/* (what a 32-bit program with 64-bit time calls) */
