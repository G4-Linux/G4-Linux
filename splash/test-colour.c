/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The boot screen's colour file, as it should be and as it shouldn't: whatever is there, an answer at once,
 * and paua's colours for all but the eight names.   make test-colour */
#define SPLASH_TEST
#define NO_WORDS
#include "g4-splash.c"

static int failed;

static void expect(const char *what, const char *path, int accent)
{
	double t = now();
	choose_colours(path);
	t = now() - t;
	const unsigned char *want = accent < 0 ? PAUA[1] : ACCENTS[accent].rgb;
	int good = !memcmp(ramp[1], want, 3) && t < 0.1;
	printf("%s: %s (%.2f ms)\n", good ? "ok" : "FAIL", what, t * 1000);
	failed += !good;
}

static void put_file(const char *path, const char *text, size_t n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || write(fd, text, n) != (ssize_t)n)
		exit(2);
	close(fd);
}

int main(void)
{
	char dir[] = "/var/tmp/g4-splash-XXXXXX", f[64], g[64];
	if (!mkdtemp(dir))
		return 2;
	snprintf(f, sizeof f, "%s/boot-colour", dir);
	snprintf(g, sizeof g, "%s/other", dir);
	expect("no file", f, -1);
	expect("no folder", "/nowhere/boot-colour", -1);
	expect("a folder", dir, -1);
	put_file(f, "", 0);
	expect("empty", f, -1);
	for (int i = 0; i < 8; i++) {
		char line[32];
		put_file(f, line, (size_t)snprintf(line, sizeof line, "%s\n", ACCENTS[i].name));
		expect(ACCENTS[i].name, f, i);
	}
	put_file(f, "blue", 4);
	expect("no newline", f, 0);
	put_file(f, "bluebluebluebluebluebluebluebluebluebluebluebluebluebluebluebluebluebl", 70);
	expect("too long", f, -1);
	put_file(f, "\0\377\376blue\n", 8);
	expect("not text", f, -1);
	put_file(g, "red\n", 4);
	unlink(f);
	if (symlink(g, f))
		return 2;
	expect("a link", f, -1);
	unlink(f);
	if (mkfifo(f, 0666))
		return 2;
	expect("a pipe nobody writes to", f, -1);
	expect("/dev/zero", "/dev/zero", -1);
	expect("a console", "/dev/tty", -1);
	unlink(f);
	unlink(g);
	rmdir(dir);
	return failed != 0;
}
