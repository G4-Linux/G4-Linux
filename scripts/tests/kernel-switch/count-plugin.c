/* A qemu plugin: how many instructions the kernel spends on something, and how many of the slow kinds. The program under test marks the
 * beginning with "ori 0,0,0x5300" and the end with "ori 0,0,0x5301" (count.c). Counts only what runs at the kernel's addresses. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* What is used of qemu-plugin.h (Debian's packages don't have the file) */
typedef uint64_t qemu_plugin_id_t;
struct qemu_plugin_tb;
struct qemu_plugin_insn;
struct qemu_plugin_scoreboard;
typedef struct { struct qemu_plugin_scoreboard *score; size_t offset; } qemu_plugin_u64;
void qemu_plugin_register_vcpu_tb_trans_cb(qemu_plugin_id_t, void (*)(qemu_plugin_id_t, struct qemu_plugin_tb *));
size_t qemu_plugin_tb_n_insns(const struct qemu_plugin_tb *);
struct qemu_plugin_insn *qemu_plugin_tb_get_insn(const struct qemu_plugin_tb *, size_t);
uint64_t qemu_plugin_insn_vaddr(const struct qemu_plugin_insn *);
size_t qemu_plugin_insn_data(const struct qemu_plugin_insn *, void *, size_t);
struct qemu_plugin_scoreboard *qemu_plugin_scoreboard_new(size_t);
uint64_t qemu_plugin_u64_sum(qemu_plugin_u64);
void qemu_plugin_register_vcpu_insn_exec_cb(struct qemu_plugin_insn *, void (*)(unsigned int, void *), int, void *);
void qemu_plugin_register_vcpu_insn_exec_inline_per_vcpu(struct qemu_plugin_insn *, int, qemu_plugin_u64, uint64_t);
void qemu_plugin_outs(const char *);
#define EXPORT __attribute__((visibility("default")))
EXPORT int qemu_plugin_version = 2;
enum { ALL, LOAD, STORE, MTSR, MFSR, MTSPR, MFSPR, MTMSR, SYNC, ISYNC, EIEIO, TLBIE, TLBSYNC, LWARX, STWCX, DCBZ, RFI, VEC, DSI, ISI, KINDS };
static const char *const kind[KINDS] = { "instructions", "loads", "stores", "mtsr", "mfsr", "mtspr", "mfspr", "mtmsr", "sync", "isync", "eieio", "tlbie", "tlbsync",
	"lwarx", "stwcx.", "dcbz", "rfi", "lvx/stvx", "data faults", "code faults" };
static struct qemu_plugin_scoreboard *score;
static qemu_plugin_u64 n[KINDS];
static uint64_t start[KINDS], kernel = 0x90000000;

static void mark(unsigned cpu, void *p)
{
	(void)cpu;
	if (p) {
		char l[1000] = "count:";
		for (int k = 0; k < KINDS; k++) snprintf(l + strlen(l), sizeof l - strlen(l), " %s=%llu", kind[k], (unsigned long long)(qemu_plugin_u64_sum(n[k]) - start[k]));
		strcat(l, "\n");
		qemu_plugin_outs(l);
	}
	for (int k = 0; k < KINDS; k++) start[k] = qemu_plugin_u64_sum(n[k]);
}

static int slow(uint32_t w)
{
	uint32_t op = w >> 26, x = w >> 1 & 1023;
	if (op == 19) return x == 150 ? ISYNC : x == 50 ? RFI : -1;
	if (op != 31) return -1;
	switch (x) {
	case 210: case 242: return MTSR;
	case 595: case 659: return MFSR;
	case 467: { uint32_t s = (w >> 16 & 31) | (w >> 6 & 0x3e0); return s == 8 || s == 9 ? -1 : MTSPR; }       /* not LR and CTR */
	case 339: { uint32_t s = (w >> 16 & 31) | (w >> 6 & 0x3e0); return s == 8 || s == 9 ? -1 : MFSPR; }
	case 371: return MFSPR;                         /* mftb */
	case 146: return MTMSR;
	case 598: return SYNC;
	case 854: return EIEIO;
	case 306: return TLBIE;
	case 566: return TLBSYNC;
	case 20: return LWARX;
	case 150: return STWCX;
	case 1014: return DCBZ;
	case 103: case 231: return VEC;
	}
	return -1;
}

static int memory(uint32_t w)                           /* 1: a load, 2: a store */
{
	uint32_t op = w >> 26, x = w >> 1 & 1023;
	if (op >= 32 && op <= 55) return (op >= 36 && op <= 39) || op == 44 || op == 45 || op == 47 || op >= 52 ? 2 : 1;
	if (op != 31) return 0;
	switch (x) {
	case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375: case 534: case 790: case 535: case 599: case 20: case 103: return 1;
	case 151: case 183: case 215: case 247: case 407: case 439: case 662: case 918: case 663: case 727: case 150: case 231: return 2;
	}
	return 0;
}

static void block(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	(void)id;
	for (size_t i = 0; i < qemu_plugin_tb_n_insns(tb); i++) {
		struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(tb, i);
		uint64_t a = qemu_plugin_insn_vaddr(in);
		uint8_t b[4];
		if (qemu_plugin_insn_data(in, b, 4) != 4) continue;
		uint32_t w = (uint32_t)b[0] << 24 | b[1] << 16 | b[2] << 8 | b[3];
		if (w == 0x60005300 || w == 0x60005301) {
			qemu_plugin_register_vcpu_insn_exec_cb(in, mark, 0, (void *)(uintptr_t)(w & 1));
			continue;
		}
		if (a < kernel && a >= 0x10000) continue;               /* the exceptions' first instructions run at 0x300 and so on */
		int k = slow(w), m = memory(w);
#define ADD(x) qemu_plugin_register_vcpu_insn_exec_inline_per_vcpu(in, 0, n[x], 1)
		ADD(ALL);
		if (k >= 0) ADD(k);
		if (m) ADD(m == 1 ? LOAD : STORE);
		if (a == 0x300 || a == kernel + 0x300) ADD(DSI);
		if (a == 0x400 || a == kernel + 0x400) ADD(ISI);
	}
}

EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const void *info, int argc, char **argv)
{
	(void)info;
	for (int i = 0; i < argc; i++) if (!strncmp(argv[i], "kernel=", 7)) kernel = strtoull(argv[i] + 7, NULL, 0);
	score = qemu_plugin_scoreboard_new(sizeof(uint64_t) * KINDS);
	for (int k = 0; k < KINDS; k++) { n[k].score = score; n[k].offset = k * sizeof(uint64_t); }
	qemu_plugin_register_vcpu_tb_trans_cb(id, block);
	return 0;
}
