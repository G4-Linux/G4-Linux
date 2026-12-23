/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * A plugin for QEMU (10.0) that keeps the book a G4's caches would: is every instruction that runs one that was
 * written back from the data cache (dcbst, dcbf) and thrown out of the instruction cache (icbi) since its line was
 * last written to? QEMU itself has no caches, so in it a kernel that forgets a flush works; with this, it's told.
 * For every 32-byte line of the emulated Mac's memory:
 *   DIRTY   a store since the last dcbst or dcbf: an instruction fetch may read what was there before
 *   CACHED  an instruction in it has run since the last icbi: the instruction cache may hold it
 *   STALE   CACHED, then written to: the instruction cache may hold what was there before
 * Running a line that is DIRTY or STALE is counted, once for each line and time it's written, by the case of kernel-icache.c it
 * happened in, and by who wrote it last: what the kernel wrote, the kernel owes a flush; what a program wrote, the program does. It's the letter of the
 * architecture, stricter than the hardware (where a dirty line may have left the cache by itself).
 * Not seen: what a device writes to memory by itself (use a RAM disk), and dcbz by a program (it writes only zeros).
 *
 *   qemu-system-ppc -M mac99,via=pmu ... -plugin ./kernel-icache-plugin.so,base=0x90000000,mb=512,out=FILE
 * base: the kernel's PAGE_OFFSET (what's translated there gives the start of memory); mb: the emulated Mac's memory.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "qemu-plugin.h"

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

enum { DIRTY = 1, CACHED = 2, STALE = 4 };
static uint8_t *line;		/* for each line of memory */
static uint32_t *writer;	/* the program counter of the last store to it */
static uint64_t mem, page_offset = 0x90000000;
static char *ram;		/* where the emulated memory starts in QEMU */
static FILE *out;
static uint64_t user_lines, kernel_lines, flushes;
static unsigned at;		/* the case that kernel-icache.c said has begun (mark()); 60 to 62: the emulated run's three parts */
static uint64_t bad[64][2][2];	/* by case; run by a program or the kernel; last written by a program or the kernel */

static void on_mark(unsigned int cpu, void *data) { at = (unsigned)(uintptr_t)data & 63; }

static void on_line(unsigned int cpu, void *data)
{
	uint64_t v = (uintptr_t)data, l = v >> 32;
	uint32_t pc = (uint32_t)v;
	uint8_t s = line[l];

	if (s & (DIRTY | STALE)) {
		int k = pc >= 0x80000000u, w = writer[l] >= 0x80000000u;
		if (++bad[at][k][w] <= 6) {
			fprintf(out, "case %u: %s runs %08x (memory %08" PRIx64 "):%s%s, last written by %s at %08x\n", at, k ? "THE KERNEL" : "a program", pc, l << 5,
				s & DIRTY ? " not written back" : "", s & STALE ? " old instructions may be cached" : "", w ? "THE KERNEL" : "a program", writer[l]);
			fflush(out);
		}
		line[l] = s & ~(DIRTY | STALE);	/* once */
	}
	if (!(s & CACHED)) {
		line[l] |= CACHED;
		if (pc < 0x80000000u) user_lines++; else kernel_lines++;
	}
}

/* Where in memory an access goes, or NOT_MEMORY. QEMU is asked only about a program's addresses: asked about a device's after a store that
 * moved the device (a PCI base address), it ends with an assertion. The kernel's own memory starts at page_offset, so that's a subtraction;
 * what else is up there (devices, vmalloc) holds no code while no module is loaded. */
#define NOT_MEMORY (~0ull)
static uint64_t where(qemu_plugin_meminfo_t info, uint64_t vaddr)
{
	struct qemu_plugin_hwaddr *h;

	vaddr &= 0xffffffff;
	if (vaddr >= 0x80000000u)
		return ram && vaddr >= page_offset && vaddr < page_offset + mem ? vaddr - page_offset : NOT_MEMORY;
	h = qemu_plugin_get_hwaddr(info, vaddr);
	if (!h || qemu_plugin_hwaddr_is_io(h) || qemu_plugin_hwaddr_phys_addr(h) >= mem)
		return NOT_MEMORY;
	return qemu_plugin_hwaddr_phys_addr(h);
}

static void on_store(unsigned int cpu, qemu_plugin_meminfo_t info, uint64_t vaddr, void *data)
{
	uint64_t p = where(info, vaddr);
	if (p == NOT_MEMORY) return;
	uint64_t l = p >> 5, e = (p + (1u << qemu_plugin_mem_size_shift(info)) - 1) >> 5;
	for (; l <= e && l < mem >> 5; l++) {
		line[l] |= DIRTY | (line[l] & CACHED ? STALE : 0);
		writer[l] = (uint32_t)(uintptr_t)data;
	}
}

/* dcbst, dcbf and icbi: QEMU carries them out as a load from the line. data: the state they end */
static void on_flush(unsigned int cpu, qemu_plugin_meminfo_t info, uint64_t vaddr, void *data)
{
	uint64_t p = where(info, vaddr);
	if (p != NOT_MEMORY) { line[p >> 5] &= ~(uint8_t)(uintptr_t)data; flushes++; }
}

static void on_tb(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	uint64_t seen = ~0ull;

	for (size_t i = 0; i < n; i++) {
		struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(tb, i);
		uint64_t va = qemu_plugin_insn_vaddr(in) & 0xffffffff;
		char *ha = qemu_plugin_insn_haddr(in);
		uint8_t b[4] = { 0 };
		qemu_plugin_insn_data(in, b, 4);
		uint32_t op = (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3], xo = op >> 1 & 1023;

		if (!ram && ha && va >= page_offset && va < page_offset + mem && va < page_offset + (64u << 20)) {
			ram = ha - (va - page_offset);
			fprintf(out, "memory found at kernel address %08" PRIx64 "\n", va); fflush(out);
		}
		if (ram && ha >= ram && ha < ram + mem) {
			uint64_t l = (uint64_t)(ha - ram) >> 5;
			if (l != seen) {
				qemu_plugin_register_vcpu_insn_exec_cb(in, on_line, QEMU_PLUGIN_CB_NO_REGS, (void *)(uintptr_t)(l << 32 | va));
				seen = l;
			}
		}
		if (op == 0x3c006b63u && i + 1 < n) {	/* lis 0,0x6b63; ori 0,0,case */
			uint8_t c[4] = { 0 };
			qemu_plugin_insn_data(qemu_plugin_tb_get_insn(tb, i + 1), c, 4);
			if (c[0] == 0x60 && c[1] == 0) qemu_plugin_register_vcpu_insn_exec_cb(in, on_mark, QEMU_PLUGIN_CB_NO_REGS, (void *)(uintptr_t)c[3]);
		}
		if (op >> 26 == 31 && (xo == 54 || xo == 86))
			qemu_plugin_register_vcpu_mem_cb(in, on_flush, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_R, (void *)(uintptr_t)DIRTY);
		else if (op >> 26 == 31 && xo == 982)
			qemu_plugin_register_vcpu_mem_cb(in, on_flush, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_R, (void *)(uintptr_t)(CACHED | STALE));
		else
			qemu_plugin_register_vcpu_mem_cb(in, on_store, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_W, (void *)(uintptr_t)va);
	}
}

static void on_exit_(qemu_plugin_id_t id, void *data)
{
	uint64_t t[2][2] = { { 0 } };
	fprintf(out, "END: programs ran %" PRIu64 " new lines, the kernel %" PRIu64 "; %" PRIu64 " lines flushed\n", user_lines, kernel_lines, flushes);
	for (int c = 0; c < 64; c++) for (int k = 0; k < 2; k++) for (int w = 0; w < 2; w++) if (bad[c][k][w]) {
		t[k][w] += bad[c][k][w];
		fprintf(out, "END: case %d: %" PRIu64 " lines run by %s, not flushed since %s wrote them\n", c, bad[c][k][w], k ? "THE KERNEL" : "a program", w ? "THE KERNEL" : "a program");
	}
	fprintf(out, "END: all: run by programs: %" PRIu64 " written by the kernel, %" PRIu64 " by programs; run by the kernel: %" PRIu64 " and %" PRIu64 "\n", t[0][1], t[0][0], t[1][1], t[1][0]);
	fclose(out);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	uint64_t mb = 512;
	out = stderr;
	for (int i = 0; i < argc; i++) {
		if (!strncmp(argv[i], "base=", 5)) page_offset = strtoull(argv[i] + 5, 0, 0);
		else if (!strncmp(argv[i], "mb=", 3)) mb = strtoull(argv[i] + 3, 0, 0);
		else if (!strncmp(argv[i], "out=", 4)) { if (!(out = fopen(argv[i] + 4, "w"))) return -1; }
		else { fprintf(stderr, "kernel-icache-plugin: %s?\n", argv[i]); return -1; }
	}
	mem = mb << 20;
	line = calloc(mem >> 5, 1);
	writer = calloc(mem >> 5, 4);
	if (!line || !writer) return -1;
	qemu_plugin_register_vcpu_tb_trans_cb(id, on_tb);
	qemu_plugin_register_atexit_cb(id, on_exit_, 0);
	return 0;
}
