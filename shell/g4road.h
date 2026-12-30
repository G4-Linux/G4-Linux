/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4road.h: the road from memory to the graphics chip, and the clocks along it: what an ordinary user can read of them.
 * Only files are read, and nothing asks the chip (but for a PCI card whose bus doesn't say its clock: the first 64 bytes of its configuration
 * space, open to everybody, say whether it can do 66 MHz):
 *
 *   /proc/device-tree             the bus's clock, the memory's kind, a PCI bus's clock, and a Radeon's clocks as the firmware has them
 *   /sys/devices/system/cpu       the processor's clock now, and its highest
 *   /sys/bus/pci/devices          the chip, its driver, and whether its host bridge is the AGP one
 *   /sys/module/nouveau|radeon    what the driver was told about AGP, and whether pictures have gone that way (linux/0118)
 *   /run/g4linux/power            the GeForce FX Go5200's clocks, which g4-power reads as root (shell/g4-power.c)
 *   the X server's log            which driver draws, and at which rate it uses AGP
 *
 * What none of them says is 0 or "" here, never a guess. The AGP rate itself is in the chip's configuration space beyond the first
 * 64 bytes, which only root may read.
 *
 * Copies beside the programs that use it (Benchmark, System Information); scripts/tests/benchmark-road.sh keeps them the same. */
#ifndef G4ROAD_H
#define G4ROAD_H
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define G4_AGP_MHZ (200 / 3.0)		/* AGP's own clock, by its specification; a rate of 2x or 4x moves 2 or 4 times 4 bytes in each cycle */

enum g4_road_kind {
	G4_ROAD_UNKNOWN,
	G4_ROAD_PCI,
	G4_ROAD_AGP_AS_PCI,		/* the chip is on AGP, and its driver uses that as PCI at AGP's clock */
	G4_ROAD_AGP_UP,			/* pictures go to the chip over AGP; everything else, and all that comes back, as over PCI */
	G4_ROAD_AGP,			/* the driver was told to use AGP both ways */
};
enum g4_draws { G4_DRAWS_PROCESSOR, G4_DRAWS_NOUVEAU, G4_DRAWS_RADEON, G4_DRAWS_OTHER };	/* who draws for the X server */

struct g4_road {
	int there;			/* there's a graphics chip */
	unsigned vendor, device;
	char sys[160];			/* its folder in /sys */
	char driver[24];		/* the kernel's driver for it */
	enum g4_draws draws;
	enum g4_road_kind kind;
	int rate;			/* 1, 2, 4: AGP's; 0: not known, or it isn't used */
	double pci_mhz;			/* the clock of what's used as PCI */
	double up_most, back_most;	/* MB/s (10^6 bytes) to the chip, and back: what the road can carry */
	double cpu, cpu_most, bus;	/* MHz, as all below */
	char memory[24], memory_speed[12];	/* "DDR SDRAM", "PC2700": as the modules say */
	double core, core_most, vram;	/* the chip and its memory, read by g4-power */
	double core_set, vram_set;	/* the same as the firmware has them: what it set, not what was read */
};

/* A file's first N - 1 bytes, with a NUL after them: how many there were */
static inline size_t g4_road_file(const char *root, const char *path, char *b, size_t n)
{
	char p[512];
	size_t got = 0;
	b[0] = 0;
	if (snprintf(p, sizeof p, "%s%s", root, path) >= (int)sizeof p) return 0;
	FILE *f = fopen(p, "rb");
	if (f) {
		got = fread(b, 1, n - 1, f);
		fclose(f);
	}
	b[got] = 0;
	return got;
}

static inline double g4_road_number(const char *root, const char *path)		/* decimal; 0 where there's none */
{
	char b[64];
	return g4_road_file(root, path, b, sizeof b) ? strtod(b, NULL) : 0;
}

static inline unsigned long g4_road_cell(const char *root, const char *path)	/* the device tree's numbers: big-endian, 4 bytes */
{
	char b[8];
	const unsigned char *u = (const unsigned char *)b;
	return g4_road_file(root, path, b, 5) == 4 ? (unsigned long)u[0] << 24 | (unsigned long)u[1] << 16 | (unsigned long)u[2] << 8 | u[3] : 0;
}

/* MHz from Hz, or 0 if that can't be a clock of these Macs */
static inline double g4_road_mhz(double hz, double least, double most) { return hz >= least * 1e6 && hz <= most * 1e6 ? hz / 1e6 : 0; }

/* The first folder in DIR whose name begins with START: its path, without the root */
static inline int g4_road_find(const char *root, const char *dir, const char *start, char *b, size_t n)
{
	char p[512];
	int found = 0;
	snprintf(p, sizeof p, "%s%s", root, dir);
	DIR *d = opendir(p);
	for (struct dirent *e; d && !found && (e = readdir(d));) found = !strncmp(e->d_name, start, strlen(start)) && snprintf(b, n, "%s/%s", dir, e->d_name) < (int)n;
	if (d) closedir(d);
	return found;
}

/* ---- What changes while a Mac runs: the clocks ---- */

static inline void g4_road_clocks(struct g4_road *r, const char *root)
{
	char p[256], b[1024];
	r->cpu = g4_road_number(root, "/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq") / 1e3;	/* (kHz) */
	r->cpu_most = g4_road_number(root, "/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq") / 1e3;
	r->bus = 0;
	double made = 0;
	snprintf(p, sizeof p, "%s/proc/device-tree/cpus", root);
	DIR *d = opendir(p);
	for (struct dirent *e; d && (e = readdir(d));) {
		if (e->d_name[0] == '.' || strlen(e->d_name) > 60) continue;
		snprintf(p, sizeof p, "/proc/device-tree/cpus/%.60s/bus-frequency", e->d_name);
		if (!(r->bus > 0)) r->bus = g4_road_mhz((double)g4_road_cell(root, p), 30, 1000);
		snprintf(p, sizeof p, "/proc/device-tree/cpus/%.60s/clock-frequency", e->d_name);
		if (!(made > 0)) made = g4_road_mhz((double)g4_road_cell(root, p), 100, 4000);
	}
	if (d) closedir(d);
	if (!(r->cpu_most > 0)) r->cpu_most = made;
	if (!(r->cpu > 0)) r->cpu = r->cpu_most;		/* (no cpufreq: it has one clock) */

	r->core = r->core_most = r->vram = 0;
	g4_road_file(root, "/run/g4linux/power", b, sizeof b);
	for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
		double *v = !strncmp(l, "gpu_core_mhz=", 13) ? &r->core : !strncmp(l, "gpu_memory_mhz=", 15) ? &r->vram : !strncmp(l, "gpu_high_mhz=", 13) ? &r->core_most : NULL;
		if (v) *v = strtod(strchr(l, '=') + 1, NULL);
	}
}

/* ---- The X server's log ---- */

/* Which driver draws (the last that speaks for screen 0), and the rate at which nouveau's says it uses AGP */
static inline int g4_road_log(const char *root, char *driver, size_t n, int *by_hand)
{
	const char *display = getenv("DISPLAY"), *home = getenv("HOME");
	char p[512], l[600];
	int number = display && *display == ':' ? atoi(display + 1) : 0, rate = 0;
	driver[0] = 0;
	*by_hand = 0;
	snprintf(p, sizeof p, "%s/var/log/Xorg.%d.log", root, *root ? 0 : number);
	FILE *f = fopen(p, "r");
	if (!f && !*root && home) {
		snprintf(p, sizeof p, "%s/.local/share/xorg/Xorg.%d.log", home, number);
		f = fopen(p, "r");
	}
	while (f && fgets(l, sizeof l, f)) {
		char *z = strstr(l, "(0): "), *a = z;
		if (!z) continue;
		while (a > l && isalnum((unsigned char)a[-1])) a--;
		*z = 0;
		z += 5;
		/* ("GLX(0)", "EXA(0)" and the like are the server's own) */
		static const char *const drivers[] = { "NOUVEAU", "RADEON", "R128", "FBDEV", "modeset", "NV", "ATI" };
		for (size_t i = 0; i < sizeof drivers / sizeof *drivers; i++) if (!strcmp(a, drivers[i])) snprintf(driver, n, "%s", drivers[i]);
		if (strstr(z, "Acceleration disabled") || strstr(z, "using shadowfb")) *by_hand = 1;
		char *over = strstr(z, "over AGP, at ");
		if (over) rate = atoi(over + 13);
	}
	if (f) fclose(f);
	return rate;
}

/* ---- All of it, once ---- */

static inline int g4_road_agp_bridge(unsigned long id)		/* Apple's host bridges with AGP: linux/pci_ids.h, drivers/char/agp/uninorth-agp.c */
{
	return id == 0x20 || id == 0x27 || id == 0x2d || id == 0x34 || id == 0x4b || id == 0x58 || id == 0x59 || id == 0x66;
}

static inline unsigned long g4_road_id(const char *root, const char *slot, const char *what)
{
	char p[160], b[32];
	snprintf(p, sizeof p, "/sys/bus/pci/devices/%.40s/%s", slot, what);
	return g4_road_file(root, p, b, sizeof b) ? strtoul(b, NULL, 16) : 0;
}

static inline void g4_road_read(struct g4_road *r, const char *root)
{
	char p[512], b[512], slot[48] = "", x[16];
	int agp = 0, by_hand;
	memset(r, 0, sizeof *r);
	g4_road_clocks(r, root);

	/* the memory: the first module's words */
	if (g4_road_find(root, "/proc/device-tree", "memory", p, sizeof p - 16)) {
		size_t at = strlen(p), n;
		strcpy(p + at, "/dimm-types");
		n = g4_road_file(root, p, b, sizeof b);
		for (size_t i = 0; i < n && !r->memory[0]; i += strlen(b + i) + 1) snprintf(r->memory, sizeof r->memory, "%.23s", b + i);
		strcpy(p + at, "/dimm-speeds");
		n = g4_road_file(root, p, b, sizeof b);
		for (size_t i = 0; i < n && !r->memory_speed[0]; i += strlen(b + i) + 1)	/* "PC2700U-25330" */
			if (!strncmp(b + i, "PC", 2) && isdigit((unsigned char)b[i + 2])) snprintf(r->memory_speed, sizeof r->memory_speed, "%.*s", 2 + (int)strspn(b + i + 2, "0123456789"), b + i);
	}

	/* the chip, and the host bridge it's behind: on the same bus, if there's no other bridge between */
	snprintf(p, sizeof p, "%s/sys/bus/pci/devices", root);
	DIR *d = opendir(p);
	for (struct dirent *e; d && (e = readdir(d));)
		if (g4_road_id(root, e->d_name, "class") >> 16 == 3 && (!slot[0] || strcmp(e->d_name, slot) < 0)) snprintf(slot, sizeof slot, "%.47s", e->d_name);
	if (d) rewinddir(d);
	size_t bus = strcspn(slot, ":");
	if (slot[bus]) bus += 1 + strcspn(slot + bus + 1, ":");
	for (struct dirent *e; d && slot[0] && (e = readdir(d));)
		agp |= !strncmp(e->d_name, slot, bus + 1) && g4_road_id(root, e->d_name, "class") >> 8 == 0x0600 && g4_road_id(root, e->d_name, "vendor") == 0x106b && g4_road_agp_bridge(g4_road_id(root, e->d_name, "device"));
	if (d) closedir(d);
	if (!slot[0]) return;
	r->there = 1;
	r->vendor = (unsigned)g4_road_id(root, slot, "vendor");
	r->device = (unsigned)g4_road_id(root, slot, "device");
	snprintf(r->sys, sizeof r->sys, "/sys/bus/pci/devices/%s", slot);
	snprintf(p, sizeof p, "%s%s/driver", root, r->sys);
	ssize_t k = readlink(p, b, sizeof b - 1);
	if (k > 0) {
		b[k] = 0;
		snprintf(r->driver, sizeof r->driver, "%.23s", strrchr(b, '/') ? strrchr(b, '/') + 1 : b);
	}

	/* a Radeon's clocks, in kHz: the kernel's radeon_clocks.c starts from these too. They're what the firmware set. */
	snprintf(p, sizeof p, "%s/of_node/ATY,SCLK", r->sys);
	r->core_set = g4_road_mhz((double)g4_road_cell(root, p) * 1e3, 20, 2000);
	snprintf(p, sizeof p, "%s/of_node/ATY,MCLK", r->sys);
	r->vram_set = g4_road_mhz((double)g4_road_cell(root, p) * 1e3, 20, 2000);

	/* who draws */
	int logged = g4_road_log(root, x, sizeof x, &by_hand);
	const char *name = x[0] ? x : !strcmp(r->driver, "nouveau") ? "NOUVEAU" : !strcmp(r->driver, "radeon") ? "RADEON" : r->driver[0] ? "" : "FBDEV";
	r->draws = by_hand || !strcmp(name, "FBDEV") ? G4_DRAWS_PROCESSOR : !strcmp(name, "NOUVEAU") ? G4_DRAWS_NOUVEAU : !strcmp(name, "RADEON") ? G4_DRAWS_RADEON : G4_DRAWS_OTHER;

	/* the road */
	if (agp) {
		r->kind = G4_ROAD_AGP_AS_PCI;
		r->pci_mhz = G4_AGP_MHZ;
		if (r->draws == G4_DRAWS_NOUVEAU && g4_road_number(root, "/sys/module/nouveau/parameters/agp_up_changes") > 0) {
			/* (the X server's buffers are in the aperture; its driver says the rate, or whoever chose one) */
			double told = g4_road_number(root, "/sys/module/nouveau/parameters/agp_up");
			r->kind = G4_ROAD_AGP_UP;
			r->rate = logged ? logged : told > 0 ? (int)told : 0;
		} else if (r->draws == G4_DRAWS_RADEON && g4_road_number(root, "/sys/module/radeon/parameters/agpmode") > 0) {
			r->kind = G4_ROAD_AGP;
			r->rate = (int)g4_road_number(root, "/sys/module/radeon/parameters/agpmode");
		}
	} else {
		r->kind = G4_ROAD_PCI;
		snprintf(p, sizeof p, "%s/of_node/../clock-frequency", r->sys);
		r->pci_mhz = g4_road_mhz((double)g4_road_cell(root, p), 20, 140);
		/* not said: a card that can't do 66 MHz (PCI_STATUS_66MHZ, in the status at 6) makes the bus run at 33 */
		snprintf(p, sizeof p, "%s/config", r->sys);
		if (!(r->pci_mhz > 0) && g4_road_file(root, p, b, 65) >= 8 && !(b[6] & 0x20)) r->pci_mhz = 100 / 3.0;
	}
	/* 32 bits a cycle */
	r->back_most = r->kind == G4_ROAD_AGP ? r->rate * G4_AGP_MHZ * 4 : r->pci_mhz * 4;
	r->up_most = r->kind == G4_ROAD_AGP || r->kind == G4_ROAD_AGP_UP ? r->rate * G4_AGP_MHZ * 4 : r->back_most;
}
#endif
