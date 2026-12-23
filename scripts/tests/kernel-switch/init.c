/* The first program of a tiny system: runs the tests in an emulated Mac and switches it off. What it does stands on the kernel's command line:
 *   kt=stress:30,forks:20,flip:30,time     flip: stress, while regs_by_line is changed 100 times a second; strict: stress -V */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#define P "/sys/module/kernel/parameters/"

static int put(const char *path, const char *v) { int f = open(path, O_WRONLY), r = f < 0 ? -1 : (int)write(f, v, strlen(v)); if (f >= 0) close(f); return r; }
static void show(const char *path) { char b[2000]; int f = open(path, O_RDONLY), n = f < 0 ? -1 : (int)read(f, b, sizeof b - 1); if (f >= 0) close(f); if (n > 0) { b[n] = 0; printf("%s: %s%s", path, b, b[n - 1] == '\n' ? "" : "\n"); } }

static int run(const char *prog, const char *secs, int flip, const char *opt)
{
	pid_t c = fork(), f = -1;
	if (c == 0) { chdir("/tmp"); execl(prog, prog, secs ? "-t" : "-q", secs ? secs : opt, secs ? opt : NULL, (char *)NULL); _exit(127); }
	if (flip && (f = fork()) == 0) for (int i = 0;; i++) { if (put(P "regs_by_line", i & 1 ? "0" : "1") < 0) _exit(1); usleep(10000); }
	int st = 0;
	waitpid(c, &st, 0);
	if (f > 0) { int fs; if (waitpid(f, &fs, WNOHANG) == f) printf("KT flip: there's no regs_by_line in this kernel\n"); else { kill(f, SIGKILL); waitpid(f, NULL, 0); } put(P "regs_by_line", "1"); }
	printf("KT %s%s: %s %d\n", prog, flip ? " while flipping" : "", WIFEXITED(st) ? "exit" : "signal", WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st));
	return st;
}

int main(void)
{
	mount("dev", "/dev", "devtmpfs", 0, NULL);
	int tty = open("/dev/console", O_RDWR);
	if (tty >= 0) { dup2(tty, 0); dup2(tty, 1); dup2(tty, 2); }
	setvbuf(stdout, NULL, _IOLBF, 0);
	mkdir("/proc", 0755); mkdir("/sys", 0755); mkdir("/tmp", 01777);
	mount("proc", "/proc", "proc", 0, NULL); mount("sys", "/sys", "sysfs", 0, NULL); mount("tmp", "/tmp", "tmpfs", 0, NULL);
	char line[2000] = "", *l, *t;
	int f = open("/proc/cmdline", O_RDONLY), bad = 0;
	if (f >= 0) { int n = read(f, line, sizeof line - 1); line[n > 0 ? n : 0] = 0; close(f); }
	printf("KT begins\n");
	show("/proc/version"); show(P "regs_by_line"); show(P "fork_flush_copied"); show(P "altivec_copy"); show(P "icache_flush");
	put("/proc/sys/kernel/printk", "4");
	if ((l = strstr(line, "kt="))) {
		l += 3; l[strcspn(l, " \n")] = 0;
		for (t = strtok(l, ","); t; t = strtok(NULL, ",")) {
			char *s = strchr(t, ':'), prog[40];
			if (s) *s++ = 0;
			int flip = !strcmp(t, "flip"), strict = !strcmp(t, "strict");
			snprintf(prog, sizeof prog, "/%s", flip || strict ? "stress" : !strcmp(t, "time") ? "swtime" : t);
			bad |= run(prog, s, flip, strict ? "-V" : NULL) != 0;
		}
	}
	printf("KT RESULT: %s\n", bad ? "BAD" : "good");
	sync(); sleep(1);
	reboot(RB_AUTOBOOT);
	for (;;) pause();
}
