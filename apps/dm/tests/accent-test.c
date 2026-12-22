/* SPDX-License-Identifier: GPL-2.0-or-later */
/* note_accent() against files as they should be and as they shouldn't. As root (it becomes nobody):
 *   gcc -std=gnu11 -Wall -Wextra -fsanitize=address,undefined -I.. -o /var/tmp/t accent-test.c ../accent.c ../procs.c ../util.c && sudo /var/tmp/t */
#include "../dm.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char dir[] = "/var/tmp/g4-accent-XXXXXX", home[80], file[160], to[80];
static int failed;

static void put(const char *text, size_t n)
{
	unlink(file);
	int fd = open(file, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || write(fd, text, n) != (ssize_t)n)
		exit(2);
	close(fd);
}

static void expect(const char *what, const char *want)
{
	char got[64] = "";
	double t = now();
	note_accent("tester", home, 65534, 65534, to);
	t = now() - t;
	int fd = open(to, O_RDONLY);
	if (fd >= 0) {
		ssize_t n = read(fd, got, sizeof got - 1);
		got[n > 0 ? n : 0] = 0;
		close(fd);
	}
	int good = !strcmp(got, want) && t < 1;
	printf("%s: %s (%.0f ms)\n", good ? "ok" : "FAIL", what, t * 1000);
	failed += !good;
}

int main(void)
{
	log_echo = true;
	if (!mkdtemp(dir))
		return 2;
	chmod(dir, 0755);
	snprintf(home, sizeof home, "%s/home", dir);
	snprintf(to, sizeof to, "%s/boot-colour", dir);
	mkdir(home, 0755);
	snprintf(file, sizeof file, "%s/.config", home);
	mkdir(file, 0755);
	strcat(file, "/g4linux");
	mkdir(file, 0755);
	strcat(file, "/appearance");
	expect("no file: no colour", "");
	put("# x\nmode=dark\naccent=purple\n", 28);
	expect("purple", "purple\n");
	put("accent=Graphite", 15);
	expect("another case, no newline", "graphite\n");
	put("accent=../../etc/passwd\n", 24);
	expect("not one of the eight: none", "");
	put("accent=red\n", 11);
	expect("red", "red\n");
	put("mode=dark\n", 10);
	expect("no accent chosen: none", "");
	put("accent=green\n", 13);
	expect("green", "green\n");
	unlink(file);
	symlink("/etc/shadow", file);
	expect("a link: left as it was", "green\n");
	unlink(file);
	mkfifo(file, 0666);
	expect("a pipe: left as it was, at once", "green\n");
	put("accent=blue\n", 12);
	chmod(file, 0);
	expect("not readable by them: left as it was", "green\n");
	static char big[1 << 20];
	memset(big, 'a', sizeof big);
	put(big, sizeof big);
	expect("a megabyte of nothing: none", "");
	put("accent=\0blue\n", 13);
	expect("a zero byte: none", "");
	put("accent=pink\n", 12);
	expect("pink", "pink\n");
	struct stat a, b;
	stat(to, &a);
	note_accent("tester", home, 65534, 65534, to);
	stat(to, &b);
	int same = a.st_ino == b.st_ino && (a.st_mode & 0777) == 0644;
	printf("%s: not written again when it hasn't changed\n", same ? "ok" : "FAIL");
	printf("(its folder: %s)\n", dir);
	return failed || !same;
}
