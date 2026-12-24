/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-bench: how fast is this Mac, and did a change make it faster? */
#define _GNU_SOURCE
#include "bench.h"

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>


char self_path[PATH_MAX];
char *self_start[24];

/* What starts this program the way it was started. By "ld.so.1 --library-path DIR g4-bench run" the loader and its options come first: kernel.exec
 * then starts a program with that C library too, not with the Mac's. The kernel still has the whole line; ld.so took its part away from argv. */
static void find_self(const char *own)
{
	static char line[8192];
	char exe[PATH_MAX];
	int n = 0;
	ssize_t e = readlink("/proc/self/exe", exe, sizeof exe - 1);
	exe[e > 0 ? e : 0] = 0;
	if (!strchr(own, '/') || !realpath(own, self_path)) snprintf(self_path, PATH_MAX, "%s", exe);
	FILE *f = strcmp(exe, self_path) ? fopen("/proc/self/cmdline", "r") : NULL;
	if (f) {
		size_t len = fread(line, 1, sizeof line - 1, f), at = 0;
		fclose(f);
		while (at < len && n < 20 && strcmp(line + at, own)) { self_start[n++] = line + at; at += strlen(line + at) + 1; }
		if (at >= len || n == 20) n = 0;		/* its own name isn't in it: not started that way */
	}
	self_start[n++] = self_path;
	self_start[n++] = (char *)"--nothing";
	self_start[n] = NULL;
}

/* Sending a result to G4 Linux is another program's work (g4-bench-send): this one never talks to a network. It's beside this one where that was built. */
static int send_with(char **a)
{
	char p[PATH_MAX];
	const char *slash = strrchr(self_path, '/');
	if (slash && (size_t)snprintf(p, sizeof p, "%.*s/g4-bench-send", (int)(slash - self_path), self_path) < sizeof p) execv(p, a);
	execv("/usr/libexec/g4linux/g4-bench-send", a);
	fprintf(stderr, "g4-bench: the program that sends a result can't be started: %s\n", strerror(errno));
	return 2;
}

static int usage(FILE *f)
{
	fputs("g4-bench: how fast is this Mac, and did a change make it faster?\n\n"
		"  g4-bench list [--json]                every test there is\n"
		"  g4-bench run                          a quick run, about a minute\n"
		"     --full                             every test, under 15 minutes\n"
		"     --only NAMES                       these only: a name, its beginning, a group, or a pattern (mem.*,kernel)\n"
		"     --output FILE                      where the result goes (else g4-bench-DATE.json, here)\n"
		"     --rounds N, --seconds N            how often each test runs, and how long it may all take\n"
		"     --dir FOLDER                       the disk to test (else /var/tmp's)\n"
		"     --events [--wait]                  what's happening, a line of JSON for each step (and wait for a line back)\n"
		"  g4-bench show FILE [--details]\n"
		"  g4-bench compare BEFORE AFTER         what's faster, what's slower, and what only looks it\n"
		"     --all                              also what's no different\n"
		"     --least PERCENT                    the smallest difference that counts (2)\n"
		"     --anyway                           also what was disturbed, and quick runs against full ones\n"
		"     --json                             for a program\n"
		"     Several results for each side are better: A1.json,A2.json B1.json,B2.json\n"
		"  g4-bench spread A1,A2,A3              several results of one Mac with nothing changed: which tests differ, and by how much\n"
		"  g4-bench send FILE                    to G4 Linux, for a record of how fast each kind of G4 is: it shows what goes out, and asks\n", f);
	return f == stdout ? 0 : 2;
}

static int list(int json)
{
	const char *group = "";
	if (json) printf("[");
	for (int i = 0; test_at(i); i++) {
		const struct test *t = test_at(i);
		if (json) {
			printf("%s\n{\"name\":", i ? "," : "");
			json_puts(stdout, t->name);
			printf(",\"group\":\"%s\",\"title\":", t->group);
			json_puts(stdout, t->title);
			printf(",\"unit\":\"%s\",\"better\":\"%s\",\"quick\":%s,\"altivec\":%s}", units[t->unit], unit_better(t->unit) == LOWER ? "lower" : "higher",
				t->flags & QUICK ? "true" : "false", t->flags & ALTIVEC ? "true" : "false");
			continue;
		}
		if (strcmp(group, t->group)) { printf("%s%s\n", *group ? "\n" : "", t->group); group = t->group; }
		printf("  %-34s %-48s %-8s %s better%s\n", t->name, t->title, units[t->unit], unit_better(t->unit) == LOWER ? "lower" : "higher", t->flags & QUICK ? ", quick" : "");
	}
	if (json) printf("\n]\n");
	return 0;
}

static int split(char *s, char **v, int most)
{
	int n = 0;
	for (char *save, *w = strtok_r(s, ",", &save); w && n < most; w = strtok_r(NULL, ",", &save)) v[n++] = w;
	return n;
}

int main(int argc, char **argv)
{
	/* What kernel.exec starts: nothing at all. */
	if (argc == 2 && !strcmp(argv[1], "--nothing")) _exit(7);
	find_self(argv[0]);
	if (argc == 11 && !strcmp(argv[1], "--round")) return bench_round(argv + 2);
	if (argc < 2 || !strcmp(argv[1], "help") || !strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) return usage(argc < 2 ? stderr : stdout);
	if (!strcmp(argv[1], "--version")) { puts("g4-bench " BENCH_VERSION); return 0; }
	if (!strcmp(argv[1], "send")) return send_with(argv + 1);

	static struct run r;
	const char *cmd = argv[1], *output = NULL, *file[2] = { NULL, NULL };
	int json = 0, all = 0, details = 0, nf = 0;
	double least = 2;
	r.o.seed = (unsigned)time(NULL) * 2654435761u ^ (unsigned)getpid();
	r.o.spoil = getenv("G4_BENCH_SPOIL");
	for (int i = 2; i < argc; i++) {
		const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
		char *end = NULL;
		int takes = 1;
		if (!strcmp(a, "--json")) json = 1, takes = 0;
		else if (!strcmp(a, "--all")) all = 1, takes = 0;
		else if (!strcmp(a, "--anyway")) compare_anyway = 1, takes = 0;
		else if (!strcmp(a, "--details")) details = 1, takes = 0;
		else if (!strcmp(a, "--quick")) r.o.full = 0, takes = 0;
		else if (!strcmp(a, "--full")) r.o.full = 1, takes = 0;
		else if (!strcmp(a, "--events")) r.o.events = 1, takes = 0;
		else if (!strcmp(a, "--wait")) r.o.wait = 1, takes = 0;
		else if (!strcmp(a, "--quiet")) r.o.quiet = 1, takes = 0;
		else if (a[0] != '-') { if (nf == 2) return usage(stderr); file[nf++] = a; takes = 0; }
		else if (!v) { fprintf(stderr, "g4-bench: %s: what's missing after it, or it isn't known\n", a); return 2; }
		else if (!strcmp(a, "--only")) r.o.only = v;
		else if (!strcmp(a, "--output")) output = v;
		else if (!strcmp(a, "--dir")) r.o.dir = v;
		else {
			double d = strtod(v, &end);
			if (*end || end == v || !(d >= 0)) { fprintf(stderr, "g4-bench: %s %s: not a number\n", a, v); return 2; }
			if (!strcmp(a, "--rounds") && d >= 1 && d <= 100) r.o.rounds = (int)d;
			else if (!strcmp(a, "--seconds") && d >= 1) r.o.seconds = d;
			else if (!strcmp(a, "--seed")) r.o.seed = (unsigned)d;
			else if (!strcmp(a, "--least")) least = d;
			else { fprintf(stderr, "g4-bench: %s %s: that can't be\n", a, v); return 2; }
		}
		i += takes;
	}

	if (!strcmp(cmd, "list") && !nf) return list(json);
	if (!strcmp(cmd, "show") && nf == 1) return show(file[0], details);
	if (!strcmp(cmd, "compare") && nf == 2) {
		char *a[64], *b[64], *x = strdup(file[0]), *y = strdup(file[1]);
		int na = split(x, a, 64), nb = split(y, b, 64);
		if (!na || !nb) return usage(stderr);
		return compare(a, na, b, nb, least / 100, json, all);
	}
	if (!strcmp(cmd, "spread") && nf == 1) {
		char *a[64], *x = strdup(file[0]);
		int na = split(x, a, 64);
		return na ? spread(a, na) : usage(stderr);
	}
	if (strcmp(cmd, "run") || nf) return usage(stderr);

	if (!r.o.rounds) r.o.rounds = r.o.full ? 8 : 6;		/* rounds tell more than samples do: tests/truth.c has how much */
	char name[64], part[PATH_MAX];
	if (!output) {
		time_t t = time(NULL);
		strftime(name, sizeof name, "g4-bench-%Y-%m-%d-%H%M%S.json", localtime(&t));
		output = name;
	}
	/* Better now than after a quarter of an hour. */
	if ((size_t)snprintf(part, sizeof part, "%s.part", output) >= sizeof part) return 2;
	FILE *f = fopen(part, "we");
	if (!f) { fprintf(stderr, "g4-bench: %s: %s\n", part, strerror(errno)); return 2; }
	int e = bench_run(&r);
	if (e) { fclose(f); unlink(part); return e; }
	int ok = result_write(&r, f);
	ok &= !fclose(f);
	if (!ok || rename(part, output)) { fprintf(stderr, "g4-bench: %s: %s\n", output, strerror(errno)); unlink(part); return 2; }
	if (!r.o.events && !r.o.quiet) {
		show(output, 0);
		printf("\nThe whole result: %s\n", output);
		if (r.finished && !r.o.only) printf("G4 Linux keeps a record of how fast each kind of G4 is. To add this one: g4-bench send %s (it shows what goes out, and asks).\n", output);
	}
	for (int i = 0; i < r.nout; i++) if (r.out[i].state == FAILED) return 1;
	return r.finished ? 0 : 3;
}
