/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The kernel's copies and checksums with AltiVec (kernel/patches/linux/0041 to 0043 and 0089), as a program: the kernel's own files,
 * built for user space by kernel-copy.sh, against plain C and against the kernel's ordinary routines. Checked each time:
 * the bytes, what's before and after them, the count of bytes not copied, all 32 vector registers, VSCR and the MSR, and
 * that preemption and page faults are on again.
 * Pages are missing (to be brought in by a fault), not there at all, or taken away in the middle; around every buffer's
 * page is one that may not be touched.
 */
#define _GNU_SOURCE
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>
#include <asm/ptrace.h>
#include "stubs/kernel.h"

#define PG 4096
#define PAGES 8

extern uint32_t __start___ex_table[], __stop___ex_table[];
void copy_page(void *, void *);
void __copy_page(void *, void *);
unsigned long __copy_tofrom_user(void *, const void *, unsigned long);
unsigned long copy_tofrom_user_altivec(void *, const void *, unsigned long);
#ifdef HAVE_CSUM
__wsum __csum_partial(const void *, int, __wsum);
__wsum __csum_partial_base(const void *, int, __wsum);
__wsum csum_partial_altivec(const void *, int, __wsum);
extern bool altivec_csum;
#endif
extern bool altivec_copy_user;
unsigned long __copy_tofrom_user_altivec(void *, const void *, unsigned long);
extern const char __csum_or_end[];
extern const struct kernel_param_ops *param_altivec_copy;
int initcall_start_altivec_copy(void);
/* registers.S */
void vec_load(const void *); void vec_store(void *);
uint32_t get_msr(void); void set_msr(uint32_t);

unsigned long TASK_SIZE;
int preempt_count, pagefaults_off, resched, decs, has_altivec = 1;
uint32_t test_pvr = 0x80030101;

enum { HERE, MISSING, NOT_THERE };
static uint8_t *user, *kern;			/* PAGES pages each, a forbidden one on both sides */
static int state[PAGES];			/* of the user's pages */
static long faults, brought_in, fixups, vec_fixups, checks, failures;
static long by_entry[9];			/* how often each access of the AltiVec loops was the one that faulted */
static int steal = -1;				/* this page goes away as soon as page faults are off */
static uint8_t vr_in[33 * 16] __attribute__((aligned(16))), vr_out[33 * 16] __attribute__((aligned(16)));

extern uint32_t vec_entries[];		/* registers.S: the exception entries of the AltiVec loops, which kernel-copy.sh puts first */

static void fail(const char *what, long a, long b, long c, long d)
{
	if (++failures <= 20) printf("FAIL %s: %ld %ld %ld %ld\n", what, a, b, c, d);
}

void taken_away(void)
{
	if (steal < 0 || state[steal] != HERE) return;
	mprotect(user + steal * PG, PG, PROT_NONE);
	state[steal] = MISSING;
	steal = -1;
}

static void segv(int sig, siginfo_t *i, void *uc_)
{
	ucontext_t *uc = uc_;
	unsigned long *ip = &uc->uc_mcontext.uc_regs->gregs[PT_NIP], a = (unsigned long)i->si_addr;
	faults++;
	if (a >= (unsigned long)user && a < (unsigned long)user + PAGES * PG) {
		int p = (a - (unsigned long)user) / PG;
		if (state[p] == MISSING && !faulthandler_disabled()) {
			mprotect(user + p * PG, PG, PROT_READ | PROT_WRITE);
			state[p] = HERE; brought_in++;
			return;
		}
		for (uint32_t *e = __start___ex_table; e < __stop___ex_table; e += 2)
			if (e[0] == *ip) {
				*ip = e[1]; fixups++;
				if (faulthandler_disabled()) vec_fixups++;
				for (int k = 0; k < 9; k++) if (e == vec_entries + 2 * k) by_entry[k]++;
				return;
			}
		if ((*(uint32_t *)*ip & 0xfc0007fe) == 0x7c0007ec) { *ip += 4; return; }	/* the dcbz that plays dcba, which never faults */
	}
	printf("a fault nobody expects: address %lx (user %p, kernel %p), instruction %lx, signal %d\n", a, user, kern, *ip, sig);
	fflush(stdout);
	_exit(1);
}

/* now and then, between any two instructions of the AltiVec loops, the user's pages go away: another processor can do that */
static void tick(int sig, siginfo_t *i, void *uc_)
{
	unsigned long ip = ((ucontext_t *)uc_)->uc_mcontext.uc_regs->gregs[PT_NIP];
	(void)sig; (void)i;
	if (!pagefaults_off || ip < (unsigned long)__copy_tofrom_user_altivec || ip >= (unsigned long)__csum_or_end) return;
	for (int p = 0; p < PAGES; p++) if (state[p] == HERE) { mprotect(user + p * PG, PG, PROT_NONE); state[p] = MISSING; }
}

static void *area(int pages)
{
	uint8_t *p = mmap(0, (pages + 2) * PG, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED || mprotect(p + PG, pages * PG, PROT_READ | PROT_WRITE)) exit(2);
	return p + PG;
}
static uint32_t rnd = 1;
static uint32_t r32(void) { rnd ^= rnd << 13; rnd ^= rnd >> 17; return rnd ^= rnd << 5; }
static void fill(uint8_t *p, size_t n) { for (size_t i = 0; i < n; i++) p[i] = r32() >> 11 | 1; }	/* never 0: a zeroed byte shows */

static void before(void) { vec_load(vr_in); set_msr(0x9032); }
static void after(const char *what, long a, long b, long c)
{
	uint32_t m = get_msr();
	vec_store(vr_out);
	if (memcmp(vr_in, vr_out, sizeof vr_in)) fail("vector registers", a, b, c, 0);
	if (m != 0x9032) fail("the MSR", a, b, c, m);
	if (preempt_count || pagefaults_off) fail("preemption or page faults left off", a, b, c, 0);
	(void)what; checks++;
}

static void pages_are(int which, int st)
{
	for (int i = 0; i < PAGES; i++) {
		int want = i == which ? st : HERE;
		if (state[i] != want) { mprotect(user + i * PG, PG, want == HERE ? PROT_READ | PROT_WRITE : PROT_NONE); state[i] = want; }
	}
}

typedef unsigned long (*ufn)(void *, const void *, unsigned long);
static uint8_t was[PAGES * PG];

/* one user copy: up = the user's offset, kp = the kernel's, which page is how */
static unsigned long one(ufn f, int to_user, size_t up, size_t kp, size_t n, int which, int st, int stolen)
{
	uint8_t *d = to_user ? user + up : kern + kp, *s = to_user ? kern + kp : user + up, *D = to_user ? user : kern;
	pages_are(-1, HERE);
	memcpy(was, D, sizeof was);
	pages_are(which, st);
	steal = stolen;
	before();
	unsigned long left = f(d, s, n);
	after("user copy", up, kp, n);
	steal = -1;
	pages_are(-1, HERE);
	size_t o = d - D, done = n - left;
	if (left > n) { fail("more left than asked for", up, kp, n, left); return left; }
	if (memcmp(d, s, done)) fail(to_user ? "bytes to the user" : "bytes from the user", up, kp, n, left);
	if (memcmp(D, was, o)) fail("written before the start", up, kp, n, left);
	if (memcmp(D + o + n, was + o + n, sizeof was - o - n)) fail("written after the end", up, kp, n, left);
	memcpy(D, was, sizeof was);
	return left;
}

static void user_copies(int quick)
{
	static const size_t some[] = { 0, 1, 2, 4, 7, 8, 12, 15, 16, 17, 20, 28, 31 };
	static const size_t lens[] = { 1023, 1024, 1025, 1039, 1055, 1056, 1087, 2048, 4095, 4096, 4097, 5000, 8191, 8192, 8225, 12345 };
	ufn altivec = copy_tofrom_user_altivec;
	for (int to = 0; to < 2; to++) {
		/* every pair of alignments; every length from 64 to 300, and longer ones over the pages' ends */
		for (int u = 0; u < 32; u += quick ? 5 : 1) for (int k = 0; k < 32; k += quick ? 3 : 1) {
			for (size_t n = 64; n < 300; n += quick ? 13 : 1)
				if (one(altivec, to, PG - 100 + u, PG + 32 + k, n, -1, HERE, -1)) fail("left something", to, u, k, n);
			for (size_t l = 0; l < ARRAY_SIZE(lens); l += quick ? 5 : 1)
				if (one(__copy_tofrom_user, to, u, k + PG - 48, lens[l], -1, HERE, -1)) fail("left something", to, u, k, lens[l]);
		}
		/* up to the last byte of the last page, and from the first of the first */
		for (size_t n = 1024; n < 1100; n++) {
			if (one(__copy_tofrom_user, to, PAGES * PG - n, PAGES * PG - n, n, -1, HERE, -1)) fail("left something", to, -1, -1, n);
			if (one(__copy_tofrom_user, to, 0, PAGES * PG - n, n, -1, HERE, -1)) fail("left something", to, -2, -1, n);
			if (one(__copy_tofrom_user, to, PAGES * PG - n, 0, n, -1, HERE, -1)) fail("left something", to, -1, -2, n);
		}
		/* a page that isn't there, one that has to be brought in, one that's taken away in the middle */
		for (size_t u = 0; u < ARRAY_SIZE(some); u += quick ? 3 : 1) for (size_t k = 0; k < ARRAY_SIZE(some); k += quick ? 4 : 1)
			for (size_t l = 1; l < ARRAY_SIZE(lens); l += quick ? 4 : 1)
				for (size_t start = 0; start < 3; start++) for (int page = 1; page < 5; page++) {
					size_t up = PG + (start == 0 ? 0 : start == 1 ? 2000 : PG - 64) + some[u], kp = PG + some[k], n = lens[l];
					if (page > (int)((up + n - 1) / PG)) continue;
					unsigned long was_left = one(__copy_tofrom_user_base, to, up, kp, n, page, NOT_THERE, -1);
					unsigned long left = one(__copy_tofrom_user, to, up, kp, n, page, NOT_THERE, -1);
					if (left != was_left) fail("not the ordinary count", to, up, n, (long)(left - was_left));
					if (page >= (int)(up / PG) && left != n - (page * PG > (int)up ? page * PG - up : 0)) fail("not the true count", to, up, n, left);
					if (one(__copy_tofrom_user, to, up, kp, n, page, MISSING, -1)) fail("left something of a page brought in", to, up, kp, n);
					if (one(__copy_tofrom_user, to, up, kp, n, -1, HERE, page)) fail("left something of a page taken away", to, up, kp, n);
				}
	}
	/* where faults can't be handled, no AltiVec: MSR never on. And if somebody waits, the decrementer is set */
	long v = vec_fixups;
	pagefaults_off = 1; before();
	unsigned long left = __copy_tofrom_user(kern, user, 5000);
	pagefaults_off = 0; after("page faults off", 0, 0, 5000);
	if (left || vec_fixups != v) fail("page faults off", left, 0, 0, 0);
	decs = 0; resched = 1; __copy_tofrom_user(kern, user, 5000); resched = 0;
	if (!decs) fail("nobody reschedules", 0, 0, 0, 0);
	decs = 0; __copy_tofrom_user(kern, user, 5000);
	if (decs) fail("rescheduled for nobody", 0, 0, 0, 0);
	/* random ones */
	for (int i = 0; i < (quick ? 2000 : 40000); i++) {
		size_t u = r32() % (4 * PG), k = r32() % (4 * PG), n = r32() % (4 * PG - 1);
		int page = r32() % PAGES, st = r32() % 3, to = r32() & 1;
		unsigned long a = one(__copy_tofrom_user_base, to, u, k, n, page, st, -1), b = one(__copy_tofrom_user, to, u, k, n, page, st, r32() % PAGES);
		if (a != b) fail("random: not the ordinary count", u, k, n, (long)(b - a));
	}
	pages_are(-1, HERE);
}

static void taken_in_the_middle(int seconds)
{
	struct sigaction sa = { .sa_sigaction = tick, .sa_flags = SA_SIGINFO | SA_ONSTACK }; time_t end = time(0) + seconds; long n = 0; int all = 0;
	sigaction(SIGALRM, &sa, 0);
	while (time(0) < end && !(all && n > 3000)) {
		struct itimerval t = { .it_value.tv_usec = 20 + r32() % 400 }; setitimer(ITIMER_REAL, &t, 0);
		size_t u = r32() % PG, k = r32() % PG, l = 1024 + r32() % (3 * PG); if (r32() & 1) k = (k & -16) | (u & 15);
		if (one(__copy_tofrom_user, r32() & 1, u, k, l, -1, HERE, -1)) fail("left something of pages taken away in the middle", u, k, l, 0);
		n++; all = 1; for (int e = 0; e < 9; e++) if (!by_entry[e]) all = 0;
	}
	struct itimerval z = { 0 }; setitimer(ITIMER_REAL, &z, 0);
	printf("taken away in the middle: %ld copies, %ld failures; faults at each access:", n, failures); for (int e = 0; e < 9; e++) printf(" %ld", by_entry[e]); printf("\n");
	if (!all) fail("an access never faulted, so its exception entry wasn't tested", 0, 0, 0, 0);
}

static void page_copies(const char *ways)
{
	uint8_t *a = area(1), *b = area(1);
	if (param_altivec_copy->set(ways, 0)) fail(ways, 0, 0, 0, 0);
	initcall_start_altivec_copy();
	for (int i = 0; i < 200; i++) {
		fill(a, PG); fill(b, PG);
		before(); copy_page(b, a); after("copy_page", i, 0, 0);
		if (memcmp(a, b, PG)) fail("copy_page", i, 0, 0, 0);
	}
}

#ifdef HAVE_CSUM
static uint16_t fold(uint32_t s) { s = (s >> 16) + (s & 0xffff); s = (s >> 16) + (s & 0xffff); return s; }
static uint16_t plain(const uint8_t *p, size_t n, uint32_t sum)
{
	uint64_t s = (uint64_t)(sum >> 16) + (sum & 0xffff);
	for (size_t i = 0; i < n; i++) s += i & 1 ? p[i] : p[i] << 8;
	while (s >> 16) s = (s >> 16) + (s & 0xffff);
	return s;
}
static void csums(int quick)
{
	uint8_t *p = area(PAGES + 160), *end = p + (PAGES + 160) * PG;
	for (int kind = 0; kind < 3; kind++) {
		if (kind == 0) fill(p, end - p); else memset(p, kind == 1 ? 0xff : 0, end - p);
		for (int o = 0; o < 32; o++) for (size_t n = 32; n < 700; n += quick ? 7 : 1) for (int at_end = 0; at_end < 2; at_end++) {
			uint8_t *q = at_end ? end - n - (o & 1 ? 0 : o) : p + o;
			uint32_t s = n % 5 ? r32() : n % 2 ? 0xffffffff : 0;
			before(); uint32_t a = csum_partial_altivec(q, n, s); after("csum", o, n, 0);
			before(); uint32_t b = __csum_partial(q, n, s); after("csum", o, n, 1);
			uint16_t want = plain(q, n, s);
			if (fold(a) != want || fold(b) != want) fail("checksum", kind, o, n, at_end);
		}
		for (int i = 0; i < (quick ? 30 : 300); i++) {
			size_t o = r32() % 64, n = i < 4 ? 0x80000 - 32 + i * 21 : r32() % 65536;
			uint32_t s = r32();
			before(); uint32_t a = __csum_partial(p + o, n, s); after("csum", o, n, 2);
			if (fold(a) != plain(p + o, n, s)) fail("long checksum", kind, o, n, 0);
		}
	}
	/* a length below nothing is nobody's, but it mustn't become a long one */
	before(); __csum_partial(p, 0, 5); after("csum", 0, 0, 3);
}
#endif

int main(int argc, char **argv)
{
	int middle = argc > 1 && !strcmp(argv[1], "middle"), quick = argc > 1;
	stack_t ss = { .ss_sp = malloc(65536), .ss_size = 65536 };
	sigaltstack(&ss, 0);
	struct sigaction s = { .sa_sigaction = segv, .sa_flags = SA_SIGINFO | SA_NODEFER | SA_ONSTACK };
	sigaction(SIGSEGV, &s, 0); sigaction(SIGBUS, &s, 0);
	/* the user's half of memory below the kernel's */
	uint8_t *a = area(PAGES), *b = area(PAGES);
	user = a < b ? a : b; kern = a < b ? b : a; TASK_SIZE = (unsigned long)kern - PG;
	fill(user, PAGES * PG); fill(kern, PAGES * PG); fill(vr_in, sizeof vr_in);
	memset(vr_in + 32 * 16, 0, 16);	/* VSCR */

	/* the word on the command line, and what the kernel says is in use */
#ifdef HAVE_CSUM
#define ALL "page,user,csum" BLOCK
#else
#define ALL "page,user"
#endif
#ifdef HAVE_BLOCK
#define BLOCK ",block"
	/* nothing on the command line: the processor's number decides */
	static const struct { uint32_t pvr; int block; } cpus[] = { { 0x000c0209, 0 }, { 0x800c1104, 0 }, { 0x80000201, 0 }, { 0x80000203, 0 }, { 0x80000210, 0 },
		{ 0x80010201, 0 }, { 0x80010302, 0 }, { 0x80010303, 1 }, { 0x80010304, 1 }, { 0x80020101, 1 }, { 0x80030101, 1 }, { 0x80040202, 1 } };
	for (unsigned i = 0; i < ARRAY_SIZE(cpus); i++) {
		char used[4096]; test_pvr = cpus[i].pvr; initcall_start_altivec_copy(); param_altivec_copy->get(used, 0);
		if (!!strstr(used, "block") != (cpus[i].block && !IS_ENABLED(CONFIG_SMP))) { fail("processor", test_pvr, 0, 0, 0); printf("%s", used); }
	}
	printf("%zu processors: %ld failures\n", ARRAY_SIZE(cpus), failures); test_pvr = 0x80030101;
#else
#define BLOCK ""
#endif
	static const struct { const char *word; int altivec, ok; const char *used; } words[] = {
		{ 0, 0, 1, "off\n" }, { 0, 1, 1, IS_ENABLED(CONFIG_SMP) ? "off\n" : ALL "\n" },	/* nothing on the command line */
		{ "off", 1, 1, "off\n" }, { "page", 1, 1, "page\n" }, { "usr", 1, 0, "page\n" }, { "user,", 1, 1, "user\n" }, { "user,pag", 1, 0, "user\n" },
		{ "", 1, 1, "off\n" }, { "user,page", 1, 1, "page,user\n" }, { ALL, 0, 1, "off\n" }, { ALL, 1, 1, ALL "\n" },
#ifdef HAVE_BLOCK
		{ "block", 1, 1, "off\n" }, { "block,page", 1, 1, "page,block\n" }, { ALL, 1, 1, ALL "\n" },
#endif
	};
	for (unsigned i = 0; i < ARRAY_SIZE(words); i++) {
		char used[4096]; altivec_copy_user = false; has_altivec = 0;
		if (words[i].word && (param_altivec_copy->set(words[i].word, 0) == 0) != words[i].ok) fail(words[i].word, i, 0, 0, 0);
		has_altivec = words[i].altivec;
		if (has_altivec) initcall_start_altivec_copy(); else { initcall_start_altivec_copy(); }
		param_altivec_copy->get(used, 0);
		if (has_altivec ? strcmp(used, words[i].used) : altivec_copy_user) { fail("in use", i, 0, 0, 0); printf("%s: %s", words[i].word ? words[i].word : "no word", used); }
	}
	printf("%zu words for the command line%s: %ld failures\n", ARRAY_SIZE(words), IS_ENABLED(CONFIG_SMP) ? ", as with CONFIG_SMP" : "", failures);
	if (argc > 1 && !strcmp(argv[1], "words")) return failures != 0;

	if (middle) { taken_in_the_middle(60); printf("%s\n", failures ? "FAILED" : "PASSED"); return failures != 0; }
	page_copies("off"); page_copies("page");
#ifdef HAVE_BLOCK
	page_copies("page,block");
#endif
	param_altivec_copy->set(ALL, 0); initcall_start_altivec_copy();
	printf("page copies: %ld checks, %ld failures\n", checks, failures);
	user_copies(quick);
	printf("user copies: %ld checks, %ld failures; %ld faults, %ld pages brought in, %ld found by the exception table, %ld of them with AltiVec on\n",
		checks, failures, faults, brought_in, fixups, vec_fixups);
	if (!vec_fixups || !brought_in) fail("the faults never came", 0, 0, 0, 0);
#ifdef HAVE_CSUM
	csums(quick); printf("checksums: %ld checks, %ld failures\n", checks, failures);
#endif
	printf("%s\n", failures ? "FAILED" : "PASSED");
	return failures != 0;
}
