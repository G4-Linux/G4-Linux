/* SPDX-License-Identifier: GPL-2.0-or-later */
/* light.c: a laptop's screen on its battery, left alone: its light goes down to a quarter.
 *
 * The light is most of what a resting laptop uses. After dim-on-battery (2 minutes; ~/.config/
 * g4linux/lock) without a key or the pointer it goes to a quarter of what it was, and never
 * below 63 of 255: a Radeon's lower levels are as good as black (13 was, on a PowerBook5,4).
 * One write down and one back, as each keeps the Radeon's driver busy for a fifth of a second.
 * idle.c says when, and dims by the gamma only where this hasn't: nothing is dimmed twice.
 *
 * The level is written by elogind (Session.SetBrightness), which lets the person at the Mac do it,
 * as System Settings has it done; by a program of its own (dbus-send), so that the locker waits for
 * nothing. Not where the owner has pbbuttonsd dim (onBattery_DimTime in /etc/pbbuttonsd.cnf).
 *
 * The brightness keys are pbbuttonsd's. If one of them is the key that wakes the screen, pbbuttonsd
 * counts from the lowered level, at the same moment as the light goes back: it may end up next to the
 * lowered one. A lid opened again ends there too. So for a moment after going back it's looked at, and a level
 * that has come to rest down there is put right, until the light has been seen up. What somebody sets from
 * the full light stays: also when the key for darker woke it, and pbbuttonsd took its step after the light was back.
 *
 * What the light was is noted in $XDG_RUNTIME_DIR/g4-lock/light: a locker that's started again finds it.
 * A Mac that wakes, or whose lid opens, tells the locker (g4-lock --awake): as good as a touch. */
#define _GNU_SOURCE
#include "lock.h"

#include <dirent.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define TOP "/sys/class/backlight"
#define LOWEST (63 / 255.)
#define LOOK .5                 /* after going back: a look this often, */
#define LOOKS 40                /* this many times at most (a lid's light can take 17 s to come back) */

static char name[64];           /* the lowered light, and what it was */
static int was, low, most;
static bool lowered;
static pid_t setter;            /* writing a level: done when it has ended */
static int looks, last_level;
static bool righted;            /* it has been put right once */
static double look_at;

static int number(const char *light, const char *what)
{
	char path[300];
	int v = -1;
	snprintf(path, sizeof path, TOP "/%s/%s", light, what);
	FILE *f = fopen(path, "re");
	if (!f)
		return -1;
	if (fscanf(f, "%d", &v) != 1)
		v = -1;
	fclose(f);
	return v;
}

/* The backlight to use: the firmware's, then the platform's, then the graphics driver's (as System
 * Settings picks). Looked for each time: the graphics driver can come after the desktop. */
static bool find(char *out, size_t room)
{
	DIR *d = opendir(TOP);
	int best = 99;
	for (struct dirent *e; d && (e = readdir(d));) {
		char path[300], type[32] = "";
		if (e->d_name[0] == '.' || strlen(e->d_name) >= room || strpbrk(e->d_name, " \t\n"))
			continue;
		snprintf(path, sizeof path, TOP "/%.63s/type", e->d_name);
		FILE *f = fopen(path, "re");
		if (f && !fgets(type, sizeof type, f))
			type[0] = 0;
		if (f)
			fclose(f);
		int rank = !strncmp(type, "firmware", 8) ? 0 : !strncmp(type, "platform", 8) ? 1 : 2;
		if (!strncmp(e->d_name, "appledisplay", 12))
			rank = 3;       /* a screen of Apple's on USB: only where the Mac has no light of its own */
		if (rank < best) {
			best = rank;
			snprintf(out, room, "%s", e->d_name);
		}
	}
	if (d)
		closedir(d);
	return best < 99;
}

/* Does the owner have pbbuttonsd dim on the battery? */
static bool pbbuttonsd_dims(void)
{
	FILE *f = fopen("/etc/pbbuttonsd.cnf", "re");
	char line[256];
	int t = 0;
	while (f && fgets(line, sizeof line, f))
		sscanf(line, " onBattery_DimTime = %d", &t);
	if (f)
		fclose(f);
	return t > 0;
}

static pid_t set(int level)
{
	char light[80], value[32];
	snprintf(light, sizeof light, "string:%s", name);
	snprintf(value, sizeof value, "uint32:%d", level);
	char *argv[] = {"dbus-send", "--system", "--print-reply", "--reply-timeout=10000", "--dest=org.freedesktop.login1",
			"/org/freedesktop/login1/session/auto", "org.freedesktop.login1.Session.SetBrightness",
			"string:backlight", light, value, NULL};
	pid_t p = fork();
	if (p) {
		setter = p > 0 ? p : 0;
		return p;
	}
	/* (Not ended with the locker: a light that's to go back goes back.) */
	setsid();
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	if (!freopen("/dev/null", "w", stdout) || !freopen("/dev/null", "w", stderr)) {}
	execv("/usr/bin/dbus-send", argv);
	_exit(127);
}

/* Is a level the lowered one, or a few steps of the keys from it? Not where it's nearer to what the light was. */
static bool down_there(int level)
{
	return level <= low + most / 8 + 2 && 2 * level < low + was;
}

static void note(bool there)
{
	char path[600];
	if (!state_path("light", path, sizeof path))
		return;
	if (!there) {
		unlink(path);
		return;
	}
	FILE *f = fopen(path, "we");
	if (f) {
		fprintf(f, "%s %d %d\n", name, was, low);
		fclose(f);
	}
}

bool light_lowered(void) { return lowered; }

void light_child_exited(pid_t pid)
{
	if (pid == setter)
		setter = 0;
}

/* On its battery, and left alone long enough: lower it. False: there's nothing to lower here. */
bool light_lower(void)
{
	if (lowered)
		return true;
	char light[sizeof name];
	if (pbbuttonsd_dims() || !find(light, sizeof light))
		return false;
	int top = number(light, "max_brightness"), level = number(light, "brightness");
	if (top < 4 || level <= 0)
		return false;
	int to = (int)ceil(fmax(level / 4., top * LOWEST));
	if (level - to < top / 16. + 1)         /* (dark enough already: a step of the keys, or less) */
		return false;
	was = level;
	snprintf(name, sizeof name, "%s", light);
	most = top;
	low = to;
	looks = 0;
	lowered = true;
	note(true);
	if (set(low) < 0) {
		lowered = false;
		note(false);
	}
	return lowered;
}

/* Someone is back, or the power adapter is. */
void light_back(double t)
{
	if (!lowered)
		return;
	lowered = false;
	/* Somebody else has set another level meanwhile (System Settings, from far away): that one stays. */
	int level = number(name, "brightness");
	if (!down_there(level)) {
		note(false);
		return;
	}
	set(was);
	looks = LOOKS;
	last_level = -1;
	righted = false;
	look_at = t + LOOK;
}

void light_timers(double t, double *next)
{
	if (!looks)
		return;
	if (t >= look_at) {
		int level = number(name, "brightness");
		looks--;
		look_at = t + LOOK;
		if (setter)
			level = -1;             /* (elogind hasn't got to it yet) */
		if (level >= 0 && down_there(level) && (level == last_level || !looks)) {
			set(was);               /* (and looked at again: a key pressed just now can do the same once more) */
			righted = true;
			level = -1;
		} else if (level >= 0 && !down_there(level) && (level == last_level || righted))
			looks = 0;
		if (!looks) {
			note(false);
			return;
		}
		last_level = level;
	}
	if (look_at < *next)
		*next = look_at;
}

/* A locker that stopped with the light down has left what it was: it's down still, and idle.c puts it back
 * once someone's there, or at once if they are already. */
void light_init(void)
{
	char path[600];
	FILE *f = state_path("light", path, sizeof path) ? fopen(path, "re") : NULL;
	if (!f)
		return;
	int n = fscanf(f, "%63s %d %d", name, &was, &low);
	fclose(f);
	char light[sizeof name];
	if (n == 3 && find(light, sizeof light) && !strcmp(light, name) && (most = number(name, "max_brightness")) >= 4 &&
	    was > low && low > 0 && was <= most) {
		say("the last locker stopped with the screen's light down");
		lowered = true;
	} else
		note(false);
}

/* Stopping: put back, and waited for (elogind takes a moment). */
void light_finish(void)
{
	if (!lowered)
		return;
	lowered = false;
	pid_t p = set(was);
	for (int i = 0; p > 0 && i < 30 && waitpid(p, NULL, WNOHANG) == 0; i++)
		usleep(100000);
	note(false);
}
