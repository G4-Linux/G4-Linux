/* SPDX-License-Identifier: GPL-2.0-or-later */
/* When the boot screen gives up and shows the text console: five minutes after the last service
 * started, not after the boot began; and half an hour for a disk check. At once if that check
 * gives up (what OpenRC 0.64 leaves then: nothing).   make test-quiet */
#define SPLASH_TEST
#define NO_WORDS
#define RC_DIR "test-rc"        /* (in the folder made below) */
#include "g4-splash.c"

static int failed;

static void expect(const char *what, double t, int want)
{
	int got = gone_quiet(t);
	printf("%s: %s\n", got == want ? "ok" : "FAIL", what);
	failed += got != want;
}

static void mark(const char *path)
{
	int fd = open(path, O_WRONLY | O_CREAT, 0644);
	if (fd < 0)
		exit(2);
	close(fd);
}

static void expect_failed(const char *what, double t, int want)
{
	int got = check_failed(t);
	printf("%s: %s\n", got == want ? "ok" : "FAIL", what);
	failed += got != want;
}

int main(void)
{
	char dir[] = "/var/tmp/g4-splash-XXXXXX", f[64];
	if (!mkdtemp(dir) || chdir(dir))
		return 2;
	expect("no records yet", 1000, 0);
	expect("no records, 299 s", 1299, 0);
	expect("no records, 301 s: text", 1301, 1);
	if (mkdir("test-rc", 0755) || mkdir("test-rc/started", 0755) || mkdir("test-rc/starting", 0755))
		return 2;
	double t = 2000;
	int late = 0;
	for (int i = 0; i < 10; i++, t += 280) {        /* 47 minutes in all */
		snprintf(f, sizeof f, "test-rc/started/s%d", i);
		mark(f);
		late += gone_quiet(t) + gone_quiet(t + 279);
	}
	printf("%s: a service every 280 s, for 47 minutes\n", late ? "FAIL" : "ok"); failed += late;
	expect("nothing for 301 s: text", t - 280 + 301, 1);
	mark("test-rc/started/root");
	expect("something started again", 10000, 0);
	/* (OpenRC's marks are links to the service's script, which may lead nowhere here) */
	if (symlink("/nowhere/fsck", "test-rc/starting/fsck"))
		return 2;
	expect("checking the disk, 301 s", 10301, 0);
	expect("checking the disk, 1799 s", 11799, 0);
	expect("checking the disk, 1801 s: text", 11801, 1);
	unlink("test-rc/starting/fsck");
	mark("test-rc/started/fsck");
	expect("the check is done", 11802, 0);
	expect("quiet 299 s after it", 12101, 0);
	expect("quiet 301 s after it: text", 12103, 1);
	/* The same check, as check_failed sees it */
	unlink("test-rc/started/fsck");
	if (mkdir("test-rc/rc.starting", 0755))
		return 2;
	expect_failed("no check has run", 100, 0);
	expect_failed("no check has run, later", 200, 0);
	if (symlink("/nowhere/fsck", "test-rc/starting/fsck"))
		return 2;
	expect_failed("checking", 300, 0);
	expect_failed("still checking, 20 minutes on", 1500, 0);
	mark("test-rc/started/fsck");
	expect_failed("done, and still in both lists", 1501, 0);
	unlink("test-rc/starting/fsck");
	expect_failed("done", 1502, 0);
	expect_failed("done, later", 1600, 0);
	unlink("test-rc/started/fsck");
	expect_failed("stopped after it was done", 1700, 0);
	expect_failed("stopped, later", 1800, 0);
	if (symlink("/nowhere/fsck", "test-rc/starting/fsck"))
		return 2;
	expect_failed("checking again", 1900, 0);
	unlink("test-rc/starting/fsck");
	expect_failed("in neither list for a moment", 1901, 0);
	expect_failed("in neither list, half a second", 1901.5, 0);
	mark("test-rc/started/fsck");
	expect_failed("then done after all", 1901.6, 0);
	unlink("test-rc/started/fsck");
	if (symlink("/nowhere/fsck", "test-rc/starting/fsck"))
		return 2;
	expect_failed("checking a third time", 2000, 0);
	unlink("test-rc/starting/fsck");
	expect_failed("it gave up", 2001, 0);
	expect_failed("a second later: the messages", 2002.1, 1);
	if (symlink("/nowhere/fsck", "test-rc/starting/fsck"))
		return 2;
	expect_failed("checking a fourth time", 2100, 0);
	rmdir("test-rc/rc.starting");
	expect_failed("OpenRC is gone, the mark is not", 2101, 0);
	expect_failed("a second later: the messages, all the same", 2102.1, 1);
	unlink("test-rc/starting/fsck");
	mark("test-rc/started/fsck");
	unlink("test-rc/started/s0");
	unlink("test-rc/started/s1");
	expect("services that stop are not news", 12104, 1);
	for (int i = 2; i < 10; i++) {
		snprintf(f, sizeof f, "test-rc/started/s%d", i);
		unlink(f);
	}
	unlink("test-rc/started/root");
	unlink("test-rc/started/fsck");
	rmdir("test-rc/started");
	rmdir("test-rc/starting");
	rmdir("test-rc");
	if (chdir("/") || rmdir(dir))
		return 2;
	return failed != 0;
}
