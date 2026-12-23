/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The run: every wanted test, round after round, each time in a new order and a new process, and a watch kept on
 * what could make the numbers worth less: the processor's clock, the heat, and whoever else is working. */
#define _GNU_SOURCE
#include "work.h"

#include <errno.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <math.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/statfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

const char *const units[] = { "ns", "us", "ms", "MB/s", "Mop/s", "a second" };
int unit_better(enum unit u) { return u == NS || u == US || u == MS ? LOWER : HIGHER; }
const char *const groups[] = { "processor", "memory", "kernel", "disk", "graphics", NULL };
const char *const group_titles[] = { "Processor", "Memory", "Kernel", "Disk", "Graphics" };

#ifdef GRAPHICS		/* g4-bench-x: the same engine with other tests */
static const struct test *const tables[] = { x_tests, gl_tests };
#else
static const struct test *const tables[] = { cpu_tests, vector_tests, memory_tests, copy_tests, libc_tests, kernel_tests, work_tests, disk_tests };
#endif
const struct test *test_at(int i)
{
	for (size_t k = 0; k < sizeof tables / sizeof *tables; k++)
		for (const struct test *t = tables[k]; t->name; t++) if (i-- == 0) return t;
	return NULL;
}

volatile sig_atomic_t stop;
static volatile pid_t now;		/* the test at work */

static void stopped(int s)
{
	stop = s;
	if (now > 0) kill(-now, SIGKILL);
}

int name_matches(const char *name, const char *patterns)
{
	char p[1024];
	snprintf(p, sizeof p, "%s", patterns);
	for (char *save, *w = strtok_r(p, ", ", &save); w; w = strtok_r(NULL, ", ", &save)) {
		size_t n = strlen(w);
		if (strpbrk(w, "*?[") ? !fnmatch(w, name, 0) : !strcmp(name, w) || (!strncmp(name, w, n) && (name[n] == '.' || w[n - 1] == '.'))) return 1;
	}
	return 0;
}

/* Named tests run whether they're in a quick run or not; a group's name stands for its tests. */
int test_wanted(const struct test *t, const struct options *o)
{
	if (o->only) return name_matches(t->name, o->only) || name_matches(t->group, o->only);
	return o->full || (t->flags & QUICK);
}

static double seconds(void) { return now_ns() / 1e9; }

/* A file on the disk, that has no name from the start: whatever happens to this program, nothing stays behind. */
static int disk_file(struct run *r, uint64_t bytes, char *why, size_t whyn)
{
	struct statfs s;
	const char *dir = r->o.dir ? r->o.dir : "/var/tmp";
	char p[600];
	if (statfs(dir, &s)) { snprintf(why, whyn, "its folder: %s", strerror(errno)); return -1; }
	unsigned long type = (unsigned long)s.f_type & 0xffffffffu;
	if (type == 0x01021994 || type == 0x858458f6 || type == 0x794c7630) {	/* tmpfs, ramfs, overlayfs */
		snprintf(why, whyn, "its folder is in memory, not on a disk (--dir takes another)");
		return -1;
	}
	double room = (double)s.f_bavail * (double)s.f_bsize, whole = (double)s.f_blocks * (double)s.f_bsize;
	if (room < (double)bytes * 1.5 + whole * 0.03) { snprintf(why, whyn, "there isn't room for its file of %.0f MB", (double)bytes / 1048576); return -1; }
	int fd = open(dir, O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
	if (fd < 0) {
		snprintf(p, sizeof p, "%.580s/g4-bench-XXXXXX", dir);
		fd = mkostemp(p, O_CLOEXEC);
		if (fd >= 0) unlink(p);
	}
	if (fd < 0) snprintf(why, whyn, "its file: %s", strerror(errno));
	return fd;
}

static void heat(struct run *r)
{
	static double last;
	double t = seconds();
	if (last > 0 && t - last < 2) return;	/* the sensors are slow to ask */
	last = t;
	for (int i = 0; i < r->nsensors; i++) {
		struct sensor *s = &r->sensor[i];
		s->last = sensor_read(s);
		if (!(s->most >= s->last)) s->most = s->last;
	}
}

static int got_all(int fd, void *p, size_t n, double until)
{
	char *c = p;
	while (n) {
		struct pollfd q = { fd, POLLIN, 0 };
		double left = until - seconds();
		if (left <= 0 || stop) return 0;
		int k = poll(&q, 1, left > 1000 ? 1000000 : (int)(left * 1000) + 1);
		if (k < 0 && errno != EINTR) return 0;
		if (k <= 0) continue;
		ssize_t g = read(fd, c, n);
		if (g < 0 && errno == EINTR) continue;
		if (g <= 0) return 0;
		c += g; n -= (size_t)g;
	}
	return 1;
}

/* Each round's process starts g4-bench afresh. A copy of this one (fork) has the same addresses as all the others, and those can decide: on the
 * PowerBook cpu.vec.transform.altivec came to 33.5 in all eight rounds of one run, and to 34.7 in all eight of the next. The rounds agreed, and the two
 * runs seemed to differ by 3.4%, surely. Now each round has its own, and the rounds say how much that does. */
static int afresh;

static int starts_again(void)
{
	pid_t p = fork();
	int st = 0;
	if (!p) { execv(self_start[0], self_start); _exit(9); }
	if (p > 0) while (waitpid(p, &st, 0) < 0 && errno == EINTR) ;
	return p > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 7;
}

static void start_round(const struct test *t, int fd, double slot, uint64_t loops, unsigned seed, int disk, uint64_t disk_bytes)
{
	char *v[40], w[8][40];
	int n = 0;
	while (strcmp(self_start[n], "--nothing")) { v[n] = self_start[n]; n++; }	/* the way it was started itself, the loader too */
	snprintf(w[0], sizeof *w, "%d", fd); snprintf(w[1], sizeof *w, "%a", slot); snprintf(w[2], sizeof *w, "%llu", (unsigned long long)loops); snprintf(w[3], sizeof *w, "%u", seed);
	snprintf(w[4], sizeof *w, "%d", disk); snprintf(w[5], sizeof *w, "%llu", (unsigned long long)disk_bytes); snprintf(w[6], sizeof *w, "%d", clock_is_timebase); snprintf(w[7], sizeof *w, "%a", timebase_hz);
	v[n++] = (char *)"--round";
	v[n++] = (char *)t->name;
	for (int i = 0; i < 8; i++) v[n++] = w[i];
	v[n] = NULL;
	fcntl(fd, F_SETFD, 0);
	if (disk >= 0) fcntl(disk, F_SETFD, 0);
	execv(v[0], v);
	_exit(9);
}

/* The other side of that: "g4-bench --round NAME ..." is one test, once. */
int bench_round(char **a)
{
	const struct test *t = NULL;
	for (int i = 0; test_at(i) && !t; i++) if (!strcmp(test_at(i)->name, a[0])) t = test_at(i);
	if (!t) return 9;
	int fd = atoi(a[1]), disk = atoi(a[5]);
	fcntl(fd, F_SETFD, FD_CLOEXEC);
	if (disk >= 0) fcntl(disk, F_SETFD, FD_CLOEXEC);
	clock_is_timebase = atoi(a[7]);
	timebase_hz = strtod(a[8], NULL);
	work(t, fd, strtod(a[2], NULL), strtoull(a[3], NULL, 10), (unsigned)strtoul(a[4], NULL, 10), disk, strtoull(a[6], NULL, 10), getenv("G4_BENCH_SPOIL"));
	return 9;
}

/* One test, one round. */
static enum state one(struct run *r, const struct test *t, uint64_t loops, unsigned seed, int disk, uint64_t disk_bytes, struct round *out, char *why, size_t whyn)
{
	int p[2];
	struct head h;
	memset(out, 0, sizeof *out);
	out->state = FAILED;
	if (pipe2(p, O_CLOEXEC)) { snprintf(why, whyn, "no pipe: %s", strerror(errno)); return FAILED; }
	pid_t me = getpid(), kid = fork();
	if (kid < 0) { snprintf(why, whyn, "no new process: %s", strerror(errno)); close(p[0]); close(p[1]); return FAILED; }
	if (!kid) {
		setpgid(0, 0);				/* so that all it starts can be stopped with it */
		prctl(PR_SET_PDEATHSIG, SIGKILL);
		if (getppid() != me) _exit(0);
		signal(SIGINT, SIG_DFL); signal(SIGTERM, SIG_DFL); signal(SIGHUP, SIG_DFL);
		close(p[0]);
		if (!(t->flags & ALLCPUS)) {		/* one processor, the last: the first has the most interrupts */
			cpu_set_t s, last;
			CPU_ZERO(&last);
			if (!sched_getaffinity(0, sizeof s, &s))
				for (int i = CPU_SETSIZE - 1; i >= 0; i--) if (CPU_ISSET(i, &s)) { CPU_SET(i, &last); sched_setaffinity(0, sizeof last, &last); break; }
		}
		if (afresh) start_round(t, p[1], r->slot, loops, seed, disk, disk_bytes);
		work(t, p[1], r->slot, loops, seed, disk, disk_bytes, r->o.spoil);
	}
	setpgid(kid, kid);
	now = kid;
	if (stop) kill(-kid, SIGKILL);
	close(p[1]);
	double limit = r->slot * 20 > 30 ? r->slot * 20 : 30, until = seconds() + limit;
	int ok = got_all(p[0], &h, sizeof h, until) && h.magic == HEAD_MAGIC && h.n >= 0 && h.n <= 1000;
	if (ok && h.n) {
		out->v = malloc((size_t)h.n * sizeof *out->v);
		ok = got_all(p[0], out->v, (size_t)h.n * sizeof *out->v, until);
	}
	close(p[0]);
	/* Its group goes while its first process still holds the number, so nobody else can have it by now. */
	for (int k = 0; ok && k < 500; k++) {
		siginfo_t i;
		i.si_pid = 0;
		if (waitid(P_PID, (id_t)kid, &i, WEXITED | WNOWAIT | WNOHANG) || i.si_pid) break;
		usleep(k < 20 ? 500 : 10000);
	}
	int late = !ok && !stop && seconds() >= until, st = 0;
	kill(-kid, SIGKILL);
	kill(kid, SIGKILL);
	now = 0;
	while (waitpid(kid, &st, 0) < 0 && errno == EINTR) ;
	if (!ok) {
		if (late) snprintf(why, whyn, "it took longer than %.0f s", limit);
		else if (stop) snprintf(why, whyn, "stopped");
		else if (WIFSIGNALED(st)) snprintf(why, whyn, "it crashed: %s", strsignal(WTERMSIG(st)));
		else snprintf(why, whyn, "it ended with status %d", WEXITSTATUS(st));
		free(out->v);
		out->v = NULL;
		return FAILED;
	}
	out->state = h.state;
	out->loops = h.loops;
	out->n = h.n;
	out->mhz[0] = h.mhz[0]; out->mhz[1] = h.mhz[1];
	out->stolen = h.stolen;
	r->partners += h.partners / 1e9;
	h.why[sizeof h.why - 1] = 0;
	if (h.state != OK) snprintf(why, whyn, "%s", h.why);
	return h.state;
}

static void __attribute__((format(printf, 3, 4))) note(struct run *r, const char *kind, const char *fmt, ...)
{
	va_list a;
	if (r->nnotes >= (int)(sizeof r->note / sizeof *r->note)) return;
	snprintf(r->note[r->nnotes].kind, sizeof r->note->kind, "%s", kind);
	va_start(a, fmt);
	vsnprintf(r->note[r->nnotes++].text, sizeof r->note->text, fmt, a);
	va_end(a);
}

/* What the rounds come to, and what disturbed them: said, never put right. */
static void sum_up(struct run *r)
{
	int slow = 0, busy = 0, all = 0, noisy = 0, bad = 0;
	double worst = 0;
	for (int i = 0; i < r->nout; i++)
		for (int k = 0; k < r->out[i].nrounds; k++)
			for (int e = 0; e < 2; e++) {
				double m = r->out[i].r[k].mhz[e];
				if (!(m > 0)) continue;
				if (m > r->mhz_most) r->mhz_most = m;
				if (!(r->mhz_least > 0) || m < r->mhz_least) r->mhz_least = m;
			}
	for (int i = 0; i < r->nout; i++) {
		struct outcome *o = &r->out[i];
		int n = 0, total = 0;
		double *mid = calloc((size_t)o->nrounds + 1, sizeof *mid);
		for (int k = 0; k < o->nrounds; k++) {
			struct round *q = &o->r[k];
			if (q->state != OK || !q->n) continue;
			mid[n++] = median(q->v, q->n);
			total += q->n;
			all++;
			int s = (q->mhz[0] > 0 && q->mhz[0] < 0.97 * r->mhz_most) || (q->mhz[1] > 0 && q->mhz[1] < 0.97 * r->mhz_most);
			int l = q->stolen > 0.03;
			slow += s; busy += l;
			o->f_clock |= s; o->f_load |= l;
			if (q->stolen > worst) worst = q->stolen;
		}
		if (n) {
			double *v = malloc((size_t)total * sizeof *v);
			int c = 0;
			for (int k = 0; k < o->nrounds; k++)
				if (o->r[k].state == OK) for (int j = 0; j < o->r[k].n; j++) v[c++] = o->r[k].v[j];
			o->mid = interval_of(mid, n);
			o->mad = mad(v, c);
			o->f_noisy = n > 1 && o->mid.high / o->mid.low > 1.1;
			noisy += o->f_noisy;
			free(v);
		} else o->mid.middle = o->mid.low = o->mid.high = o->mad = NAN;
		bad += o->state == FAILED;
		free(mid);
	}
	if (slow) note(r, "clock", "The processor's clock changed: it ran at %.0f to %.0f MHz, and in %d of %d measurements it was more than 3%% below its fastest.", r->mhz_least, r->mhz_most, slow, all);
	if (!(r->m.clock_top_mhz > 0)) r->m.clock_top_mhz = r->m.clock_mhz > r->mhz_most ? r->m.clock_mhz : r->mhz_most;
	if (r->mhz_most > 0 && r->mhz_most < 0.97 * r->m.clock_top_mhz) note(r, "clock", "The processor's top speed is %.0f MHz, but it never ran faster than %.0f.", r->m.clock_top_mhz, r->mhz_most);
	if (r->busy_before > 0.05) note(r, "load", "Something else was working before it began: %.0f%% of the processor.", r->busy_before * 100);
	if (busy) note(r, "load", "In %d of %d measurements something else had the processor for more than 3%% of the time (%.0f%% at the most).", busy, all, worst * 100);
#ifndef GRAPHICS		/* there the X server is what's measured */
	else if (r->busy_other > 0.10) note(r, "load", "Other programs and the kernel used %.0f%% of the processor during the run.", r->busy_other * 100);
#endif
	for (int i = 0; i < r->nsensors; i++)
		if (r->sensor[i].most - r->sensor[i].first >= 10) note(r, "heat", "It got warmer: %s, from %.0f to %.0f degrees C.", r->sensor[i].name, r->sensor[i].first, r->sensor[i].most);
	if (!strcmp(r->m.power, "battery")) note(r, "power", "It ran on the battery: some Macs are slower then.");
	if (fabs(timebase_off) > 0.001) note(r, "clock", "The Mac's two clocks differ by %.2f%%.", timebase_off * 100);
	if (noisy) note(r, "noise", "%d of %d tests varied by more than 5%% either way from round to round: small differences in those can't be seen.", noisy, r->nout);
	if (bad) note(r, "failed", "%d of %d tests failed.", bad, r->nout);
	if (r->rounds < 3) note(r, "rounds", "Fewer than three rounds: compare won't judge by this result.");
	if (!r->finished) note(r, "stopped", "The run was stopped before its end.");
}

static void event(const struct run *r, const char *what, const struct outcome *o, int round, int done, int all)
{
	if (!r->o.events) return;
	printf("{\"event\":\"%s\"", what);
	if (o) {
		const struct round *q = &o->r[round];
		printf(",\"name\":");
		json_puts(stdout, o->t->name);
		printf(",\"round\":%d,\"state\":\"%s\",\"value\":", round + 1, q->state == OK ? "ok" : q->state == SKIPPED ? "skipped" : "failed");
		json_putn(stdout, q->n ? median(q->v, q->n) : NAN);
		printf(",\"unit\":\"%s\"", units[o->t->unit]);
	}
	if (r->next) { printf(",\"next\":"); json_puts(stdout, r->next); }
	printf(",\"rounds\":%d,\"done\":%d,\"all\":%d}\n", r->rounds, done, all);
	fflush(stdout);
	/* A window that draws while a test runs takes time from it: with --wait it draws now. When it's gone, so are we. */
	char c = 0;
	while (r->o.wait && strcmp(what, "end") && !stop && c != '\n') {
		struct pollfd q = { 0, POLLIN, 0 };
		int k = poll(&q, 1, 1000);
		if (k > 0 && read(0, &c, 1) <= 0) stop = 1;
	}
}

int bench_run(struct run *r)
{
	int n = 0, tty = isatty(2) && !r->o.quiet && !r->o.events, wants_disk = 0;
	for (int i = 0; test_at(i); i++) n += test_wanted(test_at(i), &r->o);
	if (!n) { fprintf(stderr, "g4-bench: no test is called %s (g4-bench list has them all)\n", r->o.only ? r->o.only : "that"); return 2; }
	r->out = calloc((size_t)n, sizeof *r->out);
	for (int i = 0; test_at(i); i++) {
		const struct test *t = test_at(i);
		if (!test_wanted(t, &r->o)) continue;
		struct outcome *o = &r->out[r->nout++];
		o->t = t;
		o->state = OK;
		o->r = calloc((size_t)r->o.rounds, sizeof *o->r);
		wants_disk |= (t->flags & DISK) != 0;
	}
	time_t w = time(NULL);
	struct timespec up;
	clock_gettime(CLOCK_BOOTTIME, &up);
	r->up = (double)up.tv_sec;
	strftime(r->date, sizeof r->date, "%Y-%m-%dT%H:%M:%SZ", gmtime(&w));
	struct sigaction a = { .sa_handler = stopped };
	sigaction(SIGINT, &a, NULL); sigaction(SIGTERM, &a, NULL); sigaction(SIGHUP, &a, NULL);
	signal(SIGPIPE, SIG_IGN);

	clock_start();
	machine_read(&r->m);
	if (!(afresh = starts_again())) note(r, "noise", "g4-bench can't start itself again here, so all rounds had the same addresses. What those do can't be seen in this result.");
#ifdef GRAPHICS
	graphics_name(r->m.card, sizeof r->m.card);
#endif
	r->nsensors = sensors_find(r->sensor, 6);
	for (int i = 0; i < r->nsensors; i++) r->sensor[i].first = r->sensor[i].last = r->sensor[i].most = sensor_read(&r->sensor[i]);

	/* A look at the Mac before anything starts: is it quiet? */
	double all0, all1, b0 = busy_now(&all0);
	usleep(r->o.full ? 2000000 : 1000000);
	double b1 = busy_now(&all1), begin = seconds();
	r->busy_before = all1 > all0 ? (b1 - b0) / (all1 - all0) : 0;

	/* What needs the file, and can't have it, is out of it at once. */
	uint64_t disk_bytes = (uint64_t)(r->o.full ? 256 : 48) << 20;
	char why[200] = "stopped";
	int disk = -1;
	if (wants_disk && !stop) {
		disk = disk_file(r, disk_bytes, why, sizeof why);
		if (tty) fprintf(stderr, "\rWriting the file for the disk's tests...\033[K");
		if (disk >= 0 && !disk_fill(disk, disk_bytes)) { snprintf(why, sizeof why, "its file couldn't be written: %s", strerror(errno)); close(disk); disk = -1; }
		if (disk >= 0 && !stop) usleep(r->o.full ? 3000000 : 1500000);		/* a solid-state disk goes on tidying up after so much writing */
	}
	int left = 0;
	for (int i = 0; i < r->nout; i++) {
		struct outcome *o = &r->out[i];
		const char *not = NULL;
		if ((o->t->flags & DISK) && disk < 0) not = why;
		else if ((o->t->flags & ALTIVEC) && !r->m.altivec) not = "this processor has no AltiVec";
		else if ((o->t->flags & ALLCPUS) && r->m.cpus < 2) not = "this Mac has one processor";
		if (not) { o->state = SKIPPED; snprintf(o->why, sizeof o->why, "%s", not); }
		else left++;
	}

	/* The time there is, shared out. */
	r->rounds = r->o.rounds;
	double budget = r->o.seconds > 0 ? r->o.seconds : r->o.only ? 0 : r->o.full ? 780 : 60;
	double spent = seconds() - begin;
	r->slot = left && budget > 0 ? (budget - spent) / r->rounds / left : r->o.full ? 0.6 : 0.2;
	if (r->slot < 0.05) r->slot = 0.05;
	if (r->slot > (r->o.seconds > 0 ? 10 : 1)) r->slot = r->o.seconds > 0 ? 10 : 1;

	int *order = calloc((size_t)r->nout, sizeof *order), done = 0, k;
	uint32_t s = r->o.seed | 1;
	event(r, "start", NULL, 0, 0, left * r->rounds);
	for (k = 0; k < r->rounds && !stop; k++) {
		double t0 = seconds();
		for (int i = 0; i < r->nout; i++) order[i] = i;
		for (int i = r->nout - 1; i > 0; i--) { int j = (int)(rnd(&s) % (unsigned)(i + 1)), x = order[i]; order[i] = order[j]; order[j] = x; }
		for (int i = 0; i < r->nout && !stop; i++) {
			struct outcome *o = &r->out[order[i]];
			if (o->state != OK) continue;
			if (tty) fprintf(stderr, "\r%3d%%  round %d of %d  %s\033[K", done * 100 / (left * r->rounds), k + 1, r->rounds, o->t->title);
			heat(r);
			struct round *q = &o->r[k];
			enum state st = one(r, o->t, k ? o->r[k - 1].loops : 0, rnd(&s), disk, disk_bytes, q, o->why, sizeof o->why);
			if (!stop && st == OK && q->stolen > 0.2) {		/* somebody else was at work: once more, and the calmer of the two counts. The result isn't looked at. */
				struct round x;
				char w[200];
				enum state sx = one(r, o->t, q->loops, rnd(&s), disk, disk_bytes, &x, w, sizeof w);
				if (sx == OK && x.stolen < q->stolen) { free(q->v); *q = x; } else free(x.v);
				if (sx == FAILED && !stop) { st = q->state = FAILED; memcpy(o->why, w, sizeof o->why); }	/* a wrong answer is one, the second time too */
				q->again = 1;
			}
			q->temperature = r->nsensors ? r->sensor[0].last : NAN;
			if (stop) break;
			o->nrounds = k + 1;
			o->state = st;
			done++;
			r->next = NULL;
			for (int n = i + 1; n < r->nout && !r->next; n++) if (r->out[order[n]].state == OK) r->next = r->out[order[n]].t->name;
			event(r, "test", o, k, done, left * r->rounds);
		}
		if (stop) break;
		/* Tests that need long to get ready take more than their share: then the others get less, and if that
		 * isn't enough there are fewer rounds, but never fewer than three. */
		double took = seconds() - t0, gone = seconds() - begin;
		int more = r->rounds - k - 1;
		if (budget > 0 && more && k + 1 >= 3 && gone + took > budget * 1.2) { r->rounds = k + 1; break; }
		if (budget > 0 && more && gone + took * more > budget) {
			double over = took - r->slot * left, share = ((budget - gone) / more - over) / left;
			r->slot = share < r->slot * 0.4 ? r->slot * 0.4 : share;
			if (r->slot < 0.05) r->slot = 0.05;
		}
	}
	r->finished = !stop;
	if (stop) r->rounds = k;
	if (tty) fprintf(stderr, "\r\033[K");
	if (disk >= 0) close(disk);
	r->took = seconds() - begin;
	heat(r);
	struct rusage u, own;
	getrusage(RUSAGE_CHILDREN, &u);
	getrusage(RUSAGE_SELF, &own);
	double mine = (double)(u.ru_utime.tv_sec + u.ru_stime.tv_sec + own.ru_utime.tv_sec + own.ru_stime.tv_sec) + (double)(u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6;
	b1 = busy_now(&all1) - b1 - mine - r->partners;
	r->busy_other = b1 > 0 && r->took > 0 ? b1 / r->took / r->m.cpus : 0;
	sum_up(r);
	event(r, "end", NULL, 0, done, left * r->rounds);
	free(order);
	return 0;
}
