// SPDX-License-Identifier: GPL-2.0-or-later
// grub-memory.c: a plugin for QEMU, for grub-memory.sh: which bytes of memory the programs in the lower 1.75 GB
// read and wrote. Until Linux runs that is GRUB and nothing else: the firmware is at the very top.
// Written to out=FILE when Linux starts, or when QEMU ends: "r|w START END PC" for each run of bytes, PC being
// who touched its first word first; "R|W" for a page above 2 GB, where only the screen is.
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

// (QEMU's plugin interface: the few lines of qemu-plugin.h this needs, which Debian doesn't pack.)
typedef uint64_t qemu_plugin_id_t;
typedef uint32_t qemu_plugin_meminfo_t;
struct qemu_plugin_tb;
struct qemu_plugin_insn;
void qemu_plugin_register_vcpu_tb_trans_cb (qemu_plugin_id_t, void (*) (qemu_plugin_id_t, struct qemu_plugin_tb *));
size_t qemu_plugin_tb_n_insns (const struct qemu_plugin_tb *);
struct qemu_plugin_insn *qemu_plugin_tb_get_insn (const struct qemu_plugin_tb *, size_t);
uint64_t qemu_plugin_insn_vaddr (const struct qemu_plugin_insn *);
void qemu_plugin_register_vcpu_mem_cb (struct qemu_plugin_insn *, void (*) (unsigned int, qemu_plugin_meminfo_t, uint64_t, void *), int flags, int rw, void *);
unsigned int qemu_plugin_mem_size_shift (qemu_plugin_meminfo_t);
bool qemu_plugin_mem_is_store (qemu_plugin_meminfo_t);
void qemu_plugin_register_atexit_cb (qemu_plugin_id_t, void (*) (qemu_plugin_id_t, void *), void *);
__attribute__ ((visibility ("default"))) int qemu_plugin_version = 2;

#define LOW 0x80000000u         // memory watched byte by byte; what's above is only counted by its page
#define LINUX 0x70000000u       // from here on it's Linux that runs: a program of its, or its kernel (at 2 GB or 3)
#define FIRMWARE 0xf0000000u
static uint8_t *touched[2];     // a bit for each byte: read, written
static uint32_t *first[2];      // for each word: who was first
static uint8_t *high[2];        // a byte for each page of 4 GB
static uint32_t *highpc[2];
static const char *out;
static bool over;

static void
write_down (void)
{
  if (over)
    return;
  over = true;
  FILE *f = fopen (out, "w");
  if (!f)
    return;
  for (int w = 0; w < 2; w++) {
    for (uint32_t a = 0; a < LOW;) {
      if (!(a & 63) && !*(uint64_t *) &touched[w][a >> 3]) {
        a += 64;
        continue;
      }
      if (!(touched[w][a >> 3] >> (a & 7) & 1)) {
        a++;
        continue;
      }
      uint32_t b = a, who = first[w][a >> 2];
      while (b < LOW && touched[w][b >> 3] >> (b & 7) & 1 && first[w][b >> 2] == who)
        b++;
      fprintf (f, "%c %#x %#x %#x\n", "rw"[w], a, b, first[w][a >> 2]);
      a = b;
    }
    for (uint32_t p = LOW >> 12; p < 1u << 20; p++)
      if (high[w][p])
        fprintf (f, "%c %#x %#" PRIx64 " %#x\n", "RW"[w], p << 12, ((uint64_t) p + 1) << 12, highpc[w][p]);
  }
  fclose (f);
}

static void
on_memory (unsigned int cpu, qemu_plugin_meminfo_t info, uint64_t at, void *pc)
{
  if (over)
    return;
  int w = qemu_plugin_mem_is_store (info);
  uint32_t a = at, n = 1u << qemu_plugin_mem_size_shift (info);
  if (a >= LOW) {
    if (!high[w][a >> 12]) {
      high[w][a >> 12] = 1;
      highpc[w][a >> 12] = (uintptr_t) pc;
    }
    return;
  }
  for (; n; n--, a++) {
    touched[w][a >> 3] |= 1 << (a & 7);
    if (!first[w][a >> 2])
      first[w][a >> 2] = (uintptr_t) pc;
  }
}

static void
on_translate (qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
  size_t n = qemu_plugin_tb_n_insns (tb);
  uint32_t pc = n ? qemu_plugin_insn_vaddr (qemu_plugin_tb_get_insn (tb, 0)) : LOW;
  if (pc >= LINUX && pc < FIRMWARE)
    write_down ();
  if (over || pc >= LINUX || pc < 0x10000)      // (the exceptions are far below)
    return;
  for (size_t i = 0; i < n; i++) {
    struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn (tb, i);
    qemu_plugin_register_vcpu_mem_cb (insn, on_memory, 0, 3, (void *) (uintptr_t) qemu_plugin_insn_vaddr (insn));
  }
}

// (Almost all of it is never touched, and takes no memory then.)
static void *
zeros (size_t n)
{
  void *p = mmap (NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED)
    abort ();
  return p;
}

static void
at_the_end (qemu_plugin_id_t id, void *unused)
{
  write_down ();
}

__attribute__ ((visibility ("default"))) int
qemu_plugin_install (qemu_plugin_id_t id, const void *info, int argc, char **argv)
{
  for (int i = 0; i < argc; i++)
    if (!strncmp (argv[i], "out=", 4))
      out = strdup (argv[i] + 4);
  if (!out)
    return -1;
  for (int w = 0; w < 2; w++) {
    touched[w] = zeros (LOW >> 3);
    first[w] = zeros (LOW);
    high[w] = zeros (1u << 20);
    highpc[w] = zeros (4u << 20);
  }
  qemu_plugin_register_vcpu_tb_trans_cb (id, on_translate);
  qemu_plugin_register_atexit_cb (id, at_the_end, NULL);
  return 0;
}
