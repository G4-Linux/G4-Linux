/* SPDX-License-Identifier: GPL-2.0-or-later */
/* For fontconfig-scan.sh: what the rules for a scanned font file make of a font, for each family name on stdin; then the same with rules that are
 * added afterwards. With a number: from that many threads at once, each of which has to get the same. */
#include <fontconfig/fontconfig.h>
#include <malloc.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static char **names; static int n;
static pthread_barrier_t start;

static void one(FILE *o, FcConfig *c, const char *a, const char *b, int generic)
{
	FcPattern *p = FcPatternCreate();
	FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)a);
	if (b) FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)b);
	if (generic >= 0) FcPatternAddInteger(p, FC_GENERIC_FAMILY, generic);
	FcBool ok = FcConfigSubstitute(c, p, FcMatchScan);
	FcChar8 *s = FcNameUnparse(p);
	fprintf(o, "%s|%s|%d: %d %s", a, b ? b : "", generic, ok, s);
	for (int i = 0, g; FcPatternGetInteger(p, FC_GENERIC_FAMILY, i, &g) == FcResultMatch; i++) fprintf(o, " %d", g);
	fputc('\n', o);
	FcStrFree(s);
	FcPatternDestroy(p);
}

static char *all(FcConfig *c)
{
	char *t; size_t l;
	FILE *o = open_memstream(&t, &l);
	for (int i = 0; i < n; i++) {
		one(o, c, names[i], NULL, -1);
		one(o, c, names[i], names[(i * 7 + 3) % n], -1);
		one(o, c, names[i], NULL, i % 7);
	}
	fclose(o);
	return t;
}

static void *thread(void *c) { pthread_barrier_wait(&start); return all(c); }

int main(int argc, char **argv)
{
	int threads = argc > 1 ? atoi(argv[1]) : 1, bad = 0;
	char line[512];
	while (fgets(line, sizeof line, stdin)) {
		line[strcspn(line, "\n")] = 0;
		names = realloc(names, (n + 1) * sizeof *names);
		names[n++] = strdup(line);
	}
	size_t before = mallinfo2().uordblks;
	FcConfig *c = FcInitLoadConfig();
	fprintf(stderr, "the rules take %zu bytes\n", mallinfo2().uordblks - before);
	for (int round = 0; round < 2; round++) {
		pthread_t t[64]; char *r[64];
		pthread_barrier_init(&start, NULL, threads);
		for (int i = 0; i < threads; i++) pthread_create(&t[i], NULL, thread, c);
		for (int i = 0; i < threads; i++) pthread_join(t[i], (void **)&r[i]);
		for (int i = 1; i < threads; i++) bad += !!strcmp(r[0], r[i]);
		printf("== round %d\n%s", round, r[0]);
		for (int i = 0; i < threads; i++) free(r[i]);
		if (!round && !FcConfigParseAndLoadFromMemory(c, (const FcChar8 *)"<fontconfig><match target=\"scan\"><test name=\"family\"><string>Inter</string></test><edit name=\"family\"><string>Between</string></edit></match>"
			"<alias binding=\"same\"><family>monospace</family><prefer><family>Inter</family><family>Between</family></prefer><default><family>Nobody</family></default></alias>"
			"<alias><family>serif</family><accept><family>Nobody</family></accept></alias></fontconfig>", FcTrue)) return 2;
	}
	if (bad) fprintf(stderr, "THREADS DIFFER: %d\n", bad);
	FcConfigDestroy(c);
	return bad != 0;
}
