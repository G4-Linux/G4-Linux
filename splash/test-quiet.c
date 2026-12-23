/* SPDX-License-Identifier: GPL-2.0-or-later */
/* When the boot screen gives up and shows the text console: five minutes after the last service
 * started, not after the boot began; and half an hour for a disk check. At once if that check
 * gives up (what OpenRC 0.64 leaves then: nothing). And what it says about that, and about a start that
 * goes on without this screen, on the first console.
 * make test-quiet */
#define SPLASH_TEST
#define NO_WORDS
#define RC_DIR "test-rc"        /* (in the folder made below) */
#define FIRST_CONSOLE "first-console"
#define FIRST_SCREEN "first-screen"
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

static void expect_true(const char *what, int is)
{
	printf("%s: %s\n", is ? "ok" : "FAIL", what);
	failed += !is;
}

/* Lines for the first console: they fit the smallest screen, in letters every console font has, and
 * no console can keep the boot screen waiting (the alarm would end this test). WANT: words that are in them. */
static void lines_of(void (*speak)(void), const char *want)
{
	char b[4096];
	struct stat st;
	alarm(20);
	speak();
	expect_true("no first console: nothing said, nothing made", lstat(FIRST_CONSOLE, &st) != 0);
	if (mkfifo(FIRST_CONSOLE, 0600))
		exit(2);
	speak();
	expect_true("a console nobody has open: no waiting", 1);
	int in = open(FIRST_CONSOLE, O_RDONLY | O_NONBLOCK), out = open(FIRST_CONSOLE, O_WRONLY | O_NONBLOCK);
	memset(b, 'x', sizeof b);
	while (write(out, b, sizeof b) > 0 || write(out, b, 1) > 0)
		;
	speak();
	expect_true("a console that takes nothing: no waiting", in >= 0 && out >= 0);
	close(in);
	close(out);
	unlink(FIRST_CONSOLE);
	mark(FIRST_CONSOLE);
	speak();
	alarm(0);
	in = open(FIRST_CONSOLE, O_RDONLY);
	ssize_t n = read(in, b, sizeof b - 1);
	close(in);
	unlink(FIRST_CONSOLE);
	b[n > 0 ? n : 0] = 0;
	int lines = 0, wide = 0, widest = 0, odd = 0;
	for (char *c = b; *c; c++) {
		if (!strncmp(c, "\033[1m", 4) || !strncmp(c, "\033[0m", 4)) { c += 3; continue; }     /* bold, and not */
		if (*c == '\n') { lines++; wide = 0; continue; }
		if (++wide > widest) widest = wide;
		odd += *c < 32 || *c > 126;
	}
	printf("%s(%d lines, %d wide)\n", b, lines, widest);
	expect_true("what it says: 12 lines at most, 70 letters wide at most, plain letters", lines > 5 && lines <= 12 && widest <= 70 && !odd);
	expect_true(want, strstr(b, want) != NULL);
}

/* (There's no FIRST_SCREEN here: where the cursor is can't be known, so the words are said once.) */
static void starting_with(const char *service, const char *want)
{
	char f[96];
	snprintf(f, sizeof f, "test-rc/starting/%s", service);
	usleep(20000);          /* the newest */
	if (symlink("/nowhere/service", f))
		exit(2);
	lines_of(say_still_starting, want);
	unlink(f);
}

static void level_is(const char *level)
{
	FILE *f = fopen("test-rc/softlevel", "w");
	if (!f)
		exit(2);
	fprintf(f, "%s\n", level);
	fclose(f);
}

static void nothing_said(const char *what)
{
	struct stat st;
	mark(FIRST_CONSOLE);
	alarm(20);
	say_still_starting();
	alarm(0);
	expect_true(what, stat(FIRST_CONSOLE, &st) == 0 && st.st_size == 0);
	unlink(FIRST_CONSOLE);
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
	lines_of(say_check_failed, "sudo fsck -A -f -y");
	/* A start that goes on (the check above gave up: that's forgotten once one has worked) */
	mark("test-rc/started/fsck");
	check_failed(3000);
	planned = 47;
	lines_of(say_still_starting, "That's taking longer than usual.\nIt goes on by itself.\n\n(Started so far: 2 of 47.)");
	for (int i = 0; i < 20; i++) {          /* news: it isn't quiet any more */
		snprintf(f, sizeof f, "test-rc/started/s%d", i);
		mark(f);
	}
	gone_quiet(now());
	for (int i = 0; i < 20; i++) {
		snprintf(f, sizeof f, "test-rc/started/s%d", i);
		unlink(f);
	}
	starting_with("udev-trigger", "It's waiting for its own parts, such as graphics and sound.\nIt goes on");
	if (symlink("/nowhere/cupsd", "test-rc/starting/cupsd"))
		return 2;
	starting_with("a-service-with-a-name-that-is-much-too-long-for-one-line", "(Now: a-service-with-a-name-that-is-. Started so far: 2 of 47.)");
	starting_with("localmount", "It's waiting for its disk.\n");
	starting_with("fsck", "It's checking its disk for faults.");
	unlink("test-rc/starting/cupsd");
	mark("test-rc/started/display-manager");
	if (mkdir("test-rc/rc.starting", 0755))
		return 2;
	lines_of(say_still_starting, "one of the many things it starts");
	level_is("shutdown");
	nothing_said("someone turns the Mac off: it isn't starting any more");
	level_is("boot");
	unlink("test-rc/started/fsck");
	if (symlink("/nowhere/fsck", "test-rc/starting/fsck"))
		return 2;
	expect_failed("checking once more", 4000, 0);
	unlink("test-rc/starting/fsck");
	expect_failed("it's gone", 4001, 0);
	level_is("shutdown");
	nothing_said("someone turned the Mac off during the check: nothing about a fault");
	level_is("boot");
	lines_of(say_still_starting, "This Mac's disk has a fault");
	mark("test-rc/started/fsck");
	unlink("test-rc/softlevel");
	rmdir("test-rc/rc.starting");
	nothing_said("all has started: nothing more is said");
	unlink("test-rc/started/display-manager");
	unlink("test-rc/started/root");
	unlink("test-rc/started/fsck");
	rmdir("test-rc/started");
	rmdir("test-rc/starting");
	rmdir("test-rc");
	if (chdir("/") || rmdir(dir))
		return 2;
	return failed != 0;
}
