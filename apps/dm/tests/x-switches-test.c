/* SPDX-License-Identifier: GPL-2.0-or-later */
/* x_switches(): which Macs' X servers keep their large blocks, and that a switch from the start-up menu stays beside it.
 *   gcc -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -I.. -o /var/tmp/t x-switches-test.c ../util.c && /var/tmp/t
 * With a number, what the C library itself makes of it: takes and gives back NUMBER blocks of 3 MB, and says how many pages the
 * kernel had to give it. Built for a G4 (32-bit), with and without the switches in its environment. */
#include "../dm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#define KEEPS "glibc.malloc.mmap_threshold=16777216:glibc.malloc.trim_threshold=25165824"
#define ALTIVEC "GLIBC_TUNABLES=glibc.cpu.hwcaps=-altivec"
static int failed;

static void expect(const char *what, const char *given, long mb, const char *want)
{
	char out[512], *got = x_switches(out, sizeof out, given, mb * 1024 - 20000);     /* (the kernel has its part) */
	int good = got && want ? !strcmp(got, want) : got == want;
	printf("%s: %s%s%s\n", good ? "ok" : "FAIL", what, good ? "" : ": ", good ? "" : got ? got : "nothing");
	failed += !good;
}

int main(int argc, char **argv)
{
	if (argc > 1) {
		struct rusage a, b;
		getrusage(RUSAGE_SELF, &a);
		for (int i = atoi(argv[1]); i > 0; i--) {
			char *volatile p = malloc(3 << 20);
			if (!p)
				return 2;
			memset(p, i, 3 << 20);
			free(p);
		}
		getrusage(RUSAGE_SELF, &b);
		printf("%ld page faults\n", b.ru_minflt - a.ru_minflt);
		return 0;
	}
	expect("256 MB: nothing", NULL, 256, NULL);
	expect("384 MB: nothing", NULL, 384, NULL);
	expect("512 MB: nothing", NULL, 512, NULL);
	expect("640 MB: nothing", NULL, 640, NULL);
	expect("768 MB: kept", NULL, 768, "GLIBC_TUNABLES=" KEEPS);
	expect("2 GB: kept", NULL, 2048, "GLIBC_TUNABLES=" KEEPS);
	expect("256 MB, started without AltiVec: only that", ALTIVEC, 256, ALTIVEC);
	expect("1 GB, started without AltiVec: both", ALTIVEC, 1024, ALTIVEC ":" KEEPS);
	expect("1 GB, started with a choice for the memory: that one", "GLIBC_TUNABLES=glibc.malloc.trim_threshold=1", 1024, "GLIBC_TUNABLES=glibc.malloc.trim_threshold=1");
	printf("%s\n", failed ? "FAILED" : "all right");
	return failed != 0;
}
