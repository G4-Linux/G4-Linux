/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * lastwords.h: a page's process that comes to its end says where in the engine it was. (A part of page-part.c.)
 *
 * A failed check in the engine ends the process with abort(), and the kernel says nothing about that. So for the six signals that
 * mean a fault there's a handler here. It writes into a file in memory that was made when the process began and that the window has
 * too (pageends.h keeps what's in it, or throws it away), and then the signal does what it always does.
 *
 * What it says: the signal, the thread's name, how long the process ran, how much memory it had, and which code it was in, and that was
 * called from which: LIBRARY+PLACE IN ITS FILE, "(compiled code)" for what JavaScript's compiler has made. Never what's in the
 * memory: a number that isn't a place in a library is only called by its kind, since it may be a piece of a text.
 *
 * exit(), called by something in the process rather than at the end of its main(), is written down as well: a library may do that when
 * it loses its connection. (_exit() can't be seen from here.)
 *
 * In a handler only system calls are allowed: no memory is asked for, no lock is taken. Every address is tried before it's read.
 * The main thread's handler has a stack of its own, for the thread's own may be what has run out; other threads use theirs.
 * A signal that something else has a handler for already is left to that. */
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define WORDS_FRAMES 32
#define WORDS_STACK (64 * 1024)     /* (touched only when it's used) */
#ifdef __powerpc__
#define WORDS_CALL 4                /* A place to go back to is behind the call: the call itself is meant, for behind the last one of a function comes another function. */
#else
#define WORDS_CALL 1
#endif

typedef unsigned long Word;
typedef struct { Word at; char name[72]; } Place;

static struct {
	int fd, maps, pid;
	long began;
	atomic_int busy;
	char out[1024], line[4400], in[4096];
	int n;
	Place place[WORDS_FRAMES + 4];
	int places;
	Word stack_used;
	char stack[WORDS_STACK] __attribute__((aligned(64)));
} words;       /* (all zero, so that it takes no memory until it's needed) */

static const struct { int number; const char *name; } words_for[] = {
	{ SIGSEGV, "SEGV" }, { SIGBUS, "BUS" }, { SIGILL, "ILL" }, { SIGFPE, "FPE" }, { SIGTRAP, "TRAP" }, { SIGABRT, "ABRT" } };
#define WORDS_SIGNALS (sizeof words_for / sizeof *words_for)

static void words_out(void)
{
	for (int at = 0, k; at < words.n; at += k)
		if ((k = write(words.fd, words.out + at, words.n - at)) <= 0)
			break;
	words.n = 0;
}

static void say_text(const char *s)
{
	for (; *s; s++) {
		if (words.n == sizeof words.out)
			words_out();
		words.out[words.n++] = *s;
	}
}

static void say_number(long v, int base)
{
	char d[24], *p = d + sizeof d;
	Word u = v < 0 && base == 10 ? -(Word)v : (Word)v;
	*--p = '\0';
	do *--p = "0123456789abcdef"[u % base]; while (u /= base);
	if (v < 0 && base == 10)
		*--p = '-';
	say_text(p);
}

/* Can two words be read there? The kernel looks at them before it finds that there's nothing it was asked to do. */
static int words_there(Word at)
{
	return at && !(at % sizeof at) && !(syscall(SYS_rt_sigprocmask, ~0, (void *)at, NULL, 8) && errno == EFAULT) &&
	       !(syscall(SYS_rt_sigprocmask, ~0, (void *)(at + sizeof at), NULL, 8) && errno == EFAULT);
}

static void place_add(Word at)
{
	Place *p = &words.place[words.places++];
	p->at = at;
	strcpy(p->name, at < 4096 ? "(near nothing)" : "(nowhere)");
}

/* Who called whom, from the thread's stack: each frame begins with the address of the one before it, and that one has the place to go back to. */
static void places_of(Word frame)
{
	for (int i = 0; i < WORDS_FRAMES && words_there(frame); i++) {
		Word next = *(Word *)frame, back;
#if defined(__powerpc__)
		if (next <= frame || next - frame > 8 << 20 || !words_there(next))
			break;
		back = ((Word *)next)[1];
#else
		back = ((Word *)frame)[1];
#endif
		if (!back)
			break;
		place_add(back - WORDS_CALL);
		if (next <= frame || next - frame > 8 << 20)
			break;
		frame = next;
	}
}

static Word hex(const char **s)
{
	Word v = 0;
	for (; ; (*s)++) {
		char c = **s;
		if (c >= '0' && c <= '9') v = v * 16 + c - '0';
		else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10;
		else return v;
	}
}

/* A line of /proc/self/maps: START-END rwxp OFFSET DEVICE INODE  FILE */
static void map_line(const char *l, Word stack)
{
	Word a = hex(&l), b = (l += *l == '-', hex(&l)), off;
	const char *how = l + 1, *file, *base, *end;
	if (strlen(l) < 7)
		return;
	l += 6;
	off = hex(&l);
	for (int i = 0; i < 2 && *l; i++) {
		while (*l == ' ') l++;
		while (*l && *l != ' ') l++;
	}
	while (*l == ' ') l++;
	file = base = l;
	for (; *l; l++)
		if (*l == '/')
			base = l + 1;
	int code = how[2] == 'x', library = *file == '/' && (code || strstr(base, ".so")) && strncmp(file, "/memfd:", 7) && strncmp(file, "/dev/", 5);
	int gone = (end = strstr(base, " (deleted)")) != NULL;
	if (!end)
		end = l;
	if (stack >= a && stack < b)
		words.stack_used = b - stack;
	for (int i = 0; i < words.places; i++) {
		Place *p = &words.place[i];
		if (p->at < a || p->at >= b)
			continue;
		if (!library) {
			strcpy(p->name, code ? !strcmp(file, "[vdso]") ? "(the kernel's own code)" : "(compiled code)" : "(memory, no code)");
			continue;
		}
		char *o = p->name;
		for (const char *s = base; s < end && o < p->name + 40; s++)
			*o++ = *s <= ' ' || *s > '~' ? '_' : *s;
		*o++ = '+';
		Word v = p->at - a + off;
		int shift = 28;
		while (shift && !(v >> shift & 15)) shift -= 4;
		for (; shift >= 0; shift -= 4)
			*o++ = "0123456789abcdef"[v >> shift & 15];
		strcpy(o, "");
		if (gone)       /* (an update has put another one there; before the name, which stays the last word) */
			memmove(p->name + 9, p->name, o - p->name + 1), memcpy(p->name, "replaced ", 9);
	}
}

static void places_named(Word stack)
{
	int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC), n = 0, k;
	if (fd < 0 && (fd = words.maps) >= 0)      /* (no more files can be opened: that may be why it ends) */
		lseek(fd, 0, SEEK_SET);
	while (fd >= 0 && (k = read(fd, words.in, sizeof words.in)) > 0)
		for (int i = 0; i < k; i++) {
			if (words.in[i] != '\n') {
				if (n < (int)sizeof words.line - 1)
					words.line[n++] = words.in[i];
				continue;
			}
			words.line[n] = '\0';
			map_line(words.line, stack);
			n = 0;
		}
	if (fd >= 0 && fd != words.maps)
		close(fd);
}

static long seconds(clockid_t c)
{
	struct timespec t = { 0 };
	clock_gettime(c, &t);
	return t.tv_sec;
}

static void say_since(void)
{
	char s[96] = "";
	int fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC), k = fd < 0 ? 0 : read(fd, s, sizeof s - 1);
	const char *p = k > 0 ? strchr(s, ' ') : NULL;
	long pages = 0;
	if (fd >= 0)
		close(fd);
	while (p && *++p >= '0' && *p <= '9')
		pages = pages * 10 + *p - '0';
	say_text("after: "); say_number(seconds(CLOCK_MONOTONIC) - words.began, 10);
	say_text(" s, "); say_number(pages * (sysconf(_SC_PAGESIZE) / 1024) / 1024, 10); say_text(" MB\n");
}

static void say_places(int from)
{
	for (int i = from; i < words.places; i++) {
		say_text("#"); say_number(i - from + 1, 10); say_text(" "); say_text(words.place[i].name); say_text("\n");
	}
	words_out();
}

static void on_last(int sig, siginfo_t *si, void *context)
{
	int was = errno;
	if (getpid() != words.pid) {      /* (a child of it, before it runs another program) */
		signal(sig, SIG_DFL);
		raise(sig);
		return;
	}
	if (atomic_exchange(&words.busy, 1)) {      /* another thread's at it: it ends the process for this one too */
		struct timespec t = { 3, 0 };
		nanosleep(&t, NULL);
	} else {
		ucontext_t *u = context;
		Word at = 0, link = 0, count = 0, stack = 0, frame = 0;
		const char *name = "?";
		char thread[17] = "";
#if defined(__powerpc__) && !defined(__powerpc64__)
		Word *r = (Word *)u->uc_mcontext.uc_regs->gregs;
		at = r[32]; count = r[35]; link = r[36]; frame = stack = r[1];
#elif defined(__x86_64__)
		at = u->uc_mcontext.gregs[REG_RIP]; stack = u->uc_mcontext.gregs[REG_RSP]; frame = u->uc_mcontext.gregs[REG_RBP];
#else
		(void)u;
#endif
		for (unsigned i = 0; i < WORDS_SIGNALS; i++)
			if (words_for[i].number == sig)
				name = words_for[i].name;
		prctl(PR_GET_NAME, thread);
		say_text("signal: "); say_number(sig, 10); say_text(" "); say_text(name); say_text(", code "); say_number(si->si_code, 10);
		say_text(syscall(SYS_gettid) == words.pid ? ", main thread" : ", thread "); say_text(syscall(SYS_gettid) == words.pid ? "" : thread); say_text("\n");
		say_since();
		words_out();       /* (what follows can go wrong: so much is there then) */
		words.places = 0;
		place_add(at);
		place_add(link >= 4096 ? link - WORDS_CALL : link);
		place_add(count);
		place_add(si->si_code > 0 && (sig == SIGSEGV || sig == SIGBUS) ? (Word)si->si_addr : 0);
		places_of(frame);
		places_named(stack);
		say_text("nip: "); say_text(words.place[0].name);
#if defined(__powerpc__)
		say_text("\nlr: "); say_text(words.place[1].name);
		say_text("\nctr: "); say_text(words.place[2].name);
#endif
		if (words.place[3].at || (si->si_code > 0 && sig == SIGSEGV)) {
			say_text("\nwanted: "); say_text(words.place[3].name);
			if (words.place[3].at < 4096) { say_text(" "); say_number(words.place[3].at, 10); }
			else if (words.place[3].at == 0xbbadbeef) say_text(" bbadbeef");
		}
		say_text("\nr1: ");
		if (words.stack_used) { say_number(words.stack_used / 1024, 10); say_text(" KB of its stack used\n"); }
		else say_text("past the end of its stack\n");
		say_places(4);
	}
	for (unsigned i = 0; i < WORDS_SIGNALS; i++)
		signal(words_for[i].number, SIG_DFL);
	/* Back to where it happened: it happens again, and the kernel ends the process and writes its line as if there were nothing here. What
	 * somebody sent doesn't happen again (nor does a trap on every machine), so it's sent once more; it comes when this returns. */
#if defined(__powerpc__)
	if (si->si_code <= 0)
#else
	if (si->si_code <= 0 || sig == SIGTRAP)
#endif
		syscall(SYS_tgkill, words.pid, syscall(SYS_gettid), sig);
	errno = was;
}

/* exit() has been called. By main()'s end, that is by the C library itself: nothing to say. */
static void on_exits(int status, void *unused)
{
	(void)unused;
	Dl_info lib, caller, program;
	if (getpid() != words.pid || atomic_exchange(&words.busy, 1))
		return;
	words.places = 0;
	places_of((Word)__builtin_frame_address(0));
	int i = 0;
	if (dladdr((void *)exit, &lib))
		while (i < words.places && dladdr((void *)words.place[i].at, &caller) && caller.dli_fbase == lib.dli_fbase)
			i++;
	/* (main() is called by the C library, and that by the program's first few steps: if those come next, it was main()'s end) */
	if (!(i < words.places && dladdr((void *)words.place[i].at, &caller) && dladdr((void *)getauxval(AT_ENTRY), &program) && caller.dli_fbase == program.dli_fbase)) {
		places_named(0);
		say_text("exit: "); say_number(status, 10); say_text("\n");
		say_since();
		say_places(0);
	}
	atomic_store(&words.busy, 0);
}

/* Once, when the process begins; what to give the window, or -1. */
static int last_words_start(void)
{
	stack_t stack = { .ss_sp = words.stack, .ss_size = sizeof words.stack };
	struct sigaction on = { .sa_sigaction = on_last, .sa_flags = SA_SIGINFO | SA_ONSTACK }, now;
	words.fd = memfd_create("last-words", MFD_CLOEXEC);
	if (words.fd < 0)
		return -1;
	words.maps = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
	words.pid = getpid();
	words.began = seconds(CLOCK_MONOTONIC);
	sigaltstack(&stack, NULL);
	sigfillset(&on.sa_mask);
	for (unsigned i = 0; i < WORDS_SIGNALS; i++)
		if (!sigaction(words_for[i].number, NULL, &now) && !(now.sa_flags & SA_SIGINFO) && now.sa_handler == SIG_DFL)
			sigaction(words_for[i].number, &on, NULL);
	on_exit(on_exits, NULL);
	return words.fd;
}
