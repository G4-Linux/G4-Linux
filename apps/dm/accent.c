/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The boot screen's colour: the accent of whoever logged in last.
 *
 * The accent belongs to a person (~/.config/g4linux/appearance, System Settings writes it) and
 * the boot screen to the system, so g4-dm carries it across: a child that has become the person
 * reads their file and answers with a number, its exit status, and nothing else of the file gets
 * out of it. Root then writes one of the eight names below to /etc/g4linux/boot-colour, for
 * g4-splash; or, where they've chosen no accent, takes the file away (the boot is paua's colours). */
#include "dm.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const char *const names[] = {"blue", "purple", "pink", "red", "orange", "yellow", "green", "graphite"};
#define N ((int)(sizeof names / sizeof names[0]))
enum { NONE = 20, UNSURE = 21 };        /* no accent chosen; can't tell */

/* The accent in an appearance file: 0 to N-1, NONE, or UNSURE. Anything may be at that path. */
static int read_accent(const char *path)
{
	char buf[4097];
	struct stat st;
	int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
	if (fd < 0)
		return errno == ENOENT ? NONE : UNSURE;
	ssize_t n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? read(fd, buf, sizeof buf - 1) : -1;
	close(fd);
	if (n < 0)
		return UNSURE;
	buf[n] = 0;
	int found = NONE;
	char *save = NULL;
	for (char *line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
		if (!strncmp(line, "accent=", 7)) {
			found = NONE;
			for (int i = 0; i < N; i++)
				if (!strcasecmp(line + 7, names[i]))
					found = i;
		}
	return found;
}

void note_accent(const char *name, const char *home, uid_t uid, gid_t gid, const char *to)
{
	char path[400], now_there[32] = "", want[32] = "";
	int status = 0;
	if (snprintf(path, sizeof path, "%s/.config/g4linux/appearance", home) >= (int)sizeof path)
		return;
	pid_t pid = fork_as(uid, gid);
	if (pid == 0)
		_exit(read_accent(path));
	if (pid < 0)
		return;
	if (!wait_pid(pid, 2000, &status)) {    /* (a home on a disk that has gone away) */
		kill(pid, SIGKILL);
		wait_pid(pid, 1000, NULL);
		return;
	}
	int got = WIFEXITED(status) ? WEXITSTATUS(status) : UNSURE;
	if (got != NONE && (got < 0 || got >= N))
		return;
	if (got != NONE)
		snprintf(want, sizeof want, "%s\n", names[got]);

	int fd = open(to, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
	if (fd >= 0) {
		ssize_t n = read(fd, now_there, sizeof now_there - 1);
		now_there[n > 0 ? n : 0] = 0;
		close(fd);
	}
	if (got == NONE) {
		if (unlink(to) == 0)
			say("%s has chosen no accent: the boot screen is in its own colours", name);
		return;
	}
	if (!strcmp(now_there, want))
		return;
	if (write_file(to, want, strlen(want), 0644, (uid_t)-1, (gid_t)-1))
		say("the boot screen takes %s's accent, %s", name, names[got]);
	else
		say("can't write %s: %s", to, strerror(errno));
}
