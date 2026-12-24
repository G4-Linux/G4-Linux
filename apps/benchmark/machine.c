/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Which Mac it is, and what state it's in: what a result needs so that it can be compared, and nothing that says
 * WHOSE it is. No host name, user name, serial number, network address or disk's name is read, let alone written. */
#define _GNU_SOURCE
#include "bench.h"

#include <ctype.h>
#include <dirent.h>
#include <gnu/libc-version.h>
#include <link.h>
#include <math.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/auxv.h>
#include <sys/utsname.h>
#include <unistd.h>

/* A small file's first line, without its line end; "" where there's none. */
static const char *line_of(const char *path, char *b, size_t n)
{
	FILE *f = fopen(path, "r");
	b[0] = 0;
	if (f) {
		size_t got = fread(b, 1, n - 1, f);
		b[got] = 0;
		fclose(f);
	}
	b[strcspn(b, "\n")] = 0;
	for (char *p = b; *p; p++) if ((unsigned char)*p < 0x20) *p = ' ';
	return b;
}

int has_altivec(void)
{
#ifdef __powerpc__
	return (getauxval(AT_HWCAP) & 0x10000000) != 0;	/* PPC_FEATURE_HAS_ALTIVEC */
#else
	return 0;
#endif
}

int cpus(void)
{
	cpu_set_t s;
	return sched_getaffinity(0, sizeof s, &s) ? 1 : CPU_COUNT(&s);
}

static long sized(const char *s)
{
	char *e;
	long v = strtol(s, &e, 10);
	return *e == 'K' ? v << 10 : *e == 'M' ? v << 20 : v;
}

static void caches(struct machine *m)
{
	for (int i = 0; i < 8 && m->ncaches < 8; i++) {
		char p[128], b[64];
		struct cache c = { 0 };
		static const char *const what[] = { "level", "type", "size", "coherency_line_size", "ways_of_associativity" };
		for (int k = 0; k < 5; k++) {
			snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu0/cache/index%d/%s", i, what[k]);
			line_of(p, b, sizeof b);
			if (k == 0) c.level = atoi(b);
			if (k == 1) snprintf(c.type, sizeof c.type, "%.11s", b);
			if (k == 2) c.bytes = sized(b);
			if (k == 3) c.line = atol(b);
			if (k == 4) c.ways = atol(b);
		}
		for (char *t = c.type; *t; t++) *t = (char)tolower((unsigned char)*t);
		int twice = 0;	/* an Open Firmware tree can name the same cache twice */
		for (int k = 0; k < m->ncaches; k++) twice |= m->cache[k].level == c.level && !strcmp(m->cache[k].type, c.type);
		if (c.level && !twice) m->cache[m->ncaches++] = c;
	}
}

static int cell(const char *path, uint32_t *v)		/* a number in the Open Firmware tree: big-endian */
{
	unsigned char b[4];
	FILE *f = fopen(path, "rb");
	int ok = f && fread(b, 1, 4, f) == 4;
	if (f) fclose(f);
	if (ok) *v = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
	return ok;
}

/* The version of an installed package, "2.52.6-r436": its folder's name in Portage's database. The newest, where there are several. */
static void package(struct machine *m, const char *group, const char *name)
{
	char p[64], best[32] = "";
	size_t n = strlen(name);
	snprintf(p, sizeof p, "/var/db/pkg/%s", group);
	DIR *d = opendir(p);
	for (struct dirent *e; d && (e = readdir(d));) {
		const char *v = e->d_name + n + 1;
		if (strncmp(e->d_name, name, n) || e->d_name[n] != '-' || !isdigit((unsigned char)*v) || strlen(v) >= sizeof best) continue;
		if (strverscmp(v, best) > 0) snprintf(best, sizeof best, "%s", v);
	}
	if (d) closedir(d);
	if (!best[0]) return;
	snprintf(m->package[m->npackages].name, sizeof m->package->name, "%s", name);
	snprintf(m->package[m->npackages++].version, sizeof m->package->version, "%s", best);
}

/* The C library's own code, as a checksum: two builds of the same version are told apart by it. */
static int library(struct dl_phdr_info *i, size_t n, void *p)
{
	struct machine *m = p;
	(void)n;
	if (!i->dlpi_name || !strstr(i->dlpi_name, "libc.so")) return 0;
	m->linked_static = 0;
	for (int k = 0; k < i->dlpi_phnum; k++) {
		const ElfW(Phdr) *h = &i->dlpi_phdr[k];
		if (h->p_type != PT_LOAD || !(h->p_flags & PF_X) || (h->p_flags & PF_W)) continue;
		snprintf(m->libc_id, sizeof m->libc_id, "%08x", (unsigned)crc32_of((const void *)(i->dlpi_addr + h->p_vaddr), h->p_filesz));
		return 1;
	}
	return 1;
}

void machine_read(struct machine *m)
{
	char l[1100], b[1100];
	FILE *f = fopen("/proc/cpuinfo", "r");
	memset(m, 0, sizeof *m);
	while (f && fgets(l, sizeof l, f)) {
		char *v = strchr(l, ':');
		if (!v) continue;
		l[strcspn(l, "\n")] = 0;
		*v++ = 0;
		while (*v == ' ') v++;
		for (char *e = l + strlen(l); e > l && isspace((unsigned char)e[-1]);) *--e = 0;
		if ((!strcmp(l, "cpu") || !strcmp(l, "model name")) && !m->processor[0]) snprintf(m->processor, sizeof m->processor, "%.95s", v);
		else if ((!strcmp(l, "clock") || !strcmp(l, "cpu MHz")) && !(m->clock_mhz > 0)) m->clock_mhz = atof(v);
		else if (!strcmp(l, "machine") || (!strcmp(l, "model") && strstr(v, ","))) snprintf(m->model, sizeof m->model, "%.63s", v);
		else if (!strcmp(l, "revision") && strstr(v, "pvr")) {
			unsigned a, c;
			if (sscanf(strstr(v, "pvr"), "pvr %x %x", &a, &c) == 2) snprintf(m->pvr, sizeof m->pvr, "%04x%04x", a & 0xffff, c & 0xffff);
		}
	}
	if (f) fclose(f);
	m->clock_top_mhz = atof(line_of("/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq", b, sizeof b)) / 1e3;	/* kHz */
	if (line_of("/proc/device-tree/model", b, sizeof b)[0]) snprintf(m->model, sizeof m->model, "%.63s", b);
	if (!m->model[0]) snprintf(m->model, sizeof m->model, "not a Mac with a PowerPC");
	DIR *d = opendir("/proc/device-tree/cpus");
	for (struct dirent *e; d && (e = readdir(d));) {
		uint32_t v;
		if (e->d_name[0] == '.' || strlen(e->d_name) > 60) continue;
		snprintf(l, sizeof l, "/proc/device-tree/cpus/%s/bus-frequency", e->d_name);
		if (cell(l, &v)) m->bus_mhz = v / 1e6;
	}
	if (d) closedir(d);
	caches(m);
	m->cpus = cpus();
	m->altivec = has_altivec();
	m->page = sysconf(_SC_PAGESIZE);
	m->memory = (long)(sysconf(_SC_PHYS_PAGES) / 1024) * (m->page / 1024) ;	/* MB: a long is 32 bits on a G4 */
	struct utsname u;
	uname(&u);					/* its nodename is the Mac's name: not used */
	snprintf(m->kernel, sizeof m->kernel, "%.95s", u.release);
	snprintf(m->build, sizeof m->build, "%.159s", u.version);
	cmdline_clean(line_of("/proc/cmdline", b, sizeof b), m->cmdline, sizeof m->cmdline);
	snprintf(m->libc, sizeof m->libc, "glibc %.20s", gnu_get_libc_version());
	m->linked_static = 1;
	dl_iterate_phdr(library, m);
	const char *tune = getenv("GLIBC_TUNABLES");
	snprintf(m->tunables, sizeof m->tunables, "%.199s", tune ? tune : "");
	/* Which G4 Linux: its update is what Software Update installed last (installer/g4-update). It's written down now, not when a result is sent:
	 * by then the Mac may have another. */
	m->update = -1;
	f = fopen("/etc/os-release", "r");
	while (f && fgets(l, sizeof l, f))
		if (!strcmp(l, "ID=g4linux\n")) m->update = atoi(line_of("/etc/g4linux/revision", b, sizeof b));
		else if (!strncmp(l, "PRETTY_NAME=", 12)) {
			char *s = l + 12;
			if (*s == '"' || *s == '\'') s++;
			s[strcspn(s, "\"'\n")] = 0;
			snprintf(m->os, sizeof m->os, "%.95s", s);
		}
	if (f) fclose(f);
	package(m, "sys-libs", "glibc");
	package(m, "net-libs", "webkit-gtk");
	package(m, "x11-base", "xorg-server");
	package(m, "media-libs", "mesa");
	for (int i = 0; i < 4 && !m->card[0]; i++) {
		char v[16], c[16];
		snprintf(l, sizeof l, "/sys/class/drm/card%d/device/vendor", i);
		line_of(l, v, sizeof v);
		snprintf(l, sizeof l, "/sys/class/drm/card%d/device/device", i);
		line_of(l, c, sizeof c);
		if (v[0] && c[0]) snprintf(m->card, sizeof m->card, "%.6s:%.6s", v + 2, c + 2);
	}
	/* on the battery, some Macs run slower */
	d = opendir("/sys/class/power_supply");
	for (struct dirent *e; d && (e = readdir(d));) {
		if (e->d_name[0] == '.' || strlen(e->d_name) > 60) continue;
		snprintf(l, sizeof l, "/sys/class/power_supply/%s/online", e->d_name);
		if (line_of(l, b, sizeof b)[0] && !(m->power[0] == 'm')) snprintf(m->power, sizeof m->power, "%s", b[0] == '1' ? "mains" : "battery");
	}
	if (d) closedir(d);
	f = m->power[0] ? NULL : fopen("/proc/pmu/info", "r");
	while (f && fgets(l, sizeof l, f))
		if (!strncmp(l, "AC Power", 8) && strchr(l, ':')) snprintf(m->power, sizeof m->power, "%s", atoi(strchr(l, ':') + 1) ? "mains" : "battery");
	if (f) fclose(f);
}

/* ---- Heat. PowerBooks and iBooks: therm_adt746x's sensor1 and sensor2; the mirrored-door Power Mac: therm_windtunnel's; later
 * Power Macs and iMacs: windfarm's; anything else: hwmon. ---- */

double sensor_read(const struct sensor *s)
{
	char b[48], *e;
	double v = strtod(line_of(s->path, b, sizeof b), &e);
	if (e == b) return NAN;
	return strstr(s->path, "/hwmon") ? v / 1000 : v;
}

static int add(struct sensor *s, int n, int max, const char *path, const char *name)
{
	if (n >= max) return n;
	memset(&s[n], 0, sizeof s[n]);
	snprintf(s[n].path, sizeof s[n].path, "%.159s", path);
	snprintf(s[n].name, sizeof s[n].name, "%.47s", name);
	double v = sensor_read(&s[n]);
	return v > 0 && v < 130 ? n + 1 : n;
}

int sensors_find(struct sensor *s, int max)
{
	int n = 0;
	char p[192], b[64];
	static const char *const dirs[] = { "/sys/devices/platform/temperatures", "/sys/devices/temperatures", "/sys/devices/platform/temperature", NULL };
	for (int i = 0; dirs[i] && !n; i++) {
		for (int k = 1; k <= 2; k++) {
			snprintf(p, sizeof p, "%s/sensor%d_location", dirs[i], k);
			line_of(p, b, sizeof b);
			snprintf(p, sizeof p, "%s/sensor%d_temperature", dirs[i], k);
			n = add(s, n, max, p, b[0] ? b : k == 1 ? "sensor 1" : "sensor 2");
		}
		snprintf(p, sizeof p, "%s/cpu_temperature", dirs[i]);
		n = add(s, n, max, p, "processor");
		snprintf(p, sizeof p, "%s/case_temperature", dirs[i]);
		n = add(s, n, max, p, "case");
	}
	DIR *d = opendir("/sys/devices/platform/windfarm.0");
	for (struct dirent *e; d && (e = readdir(d));)
		if (strstr(e->d_name, "temp") && strlen(e->d_name) < 60) {
			snprintf(p, sizeof p, "/sys/devices/platform/windfarm.0/%.60s", e->d_name);
			n = add(s, n, max, p, e->d_name);
		}
	if (d) closedir(d);
	for (int h = 0; h < 12 && n < max; h++)
		for (int k = 1; k <= 4; k++) {
			char name[64];
			snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/name", h);
			if (!line_of(p, name, sizeof name)[0]) break;
			snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/temp%d_label", h, k);
			line_of(p, b, sizeof b);
			snprintf(p, sizeof p, "/sys/class/hwmon/hwmon%d/temp%d_input", h, k);
			n = add(s, n, max, p, b[0] ? b : name);
		}
	return n;
}

/* What every processor has done since the Mac started, in seconds, and the time there was for it. */
double busy_now(double *all)
{
	unsigned long long v[8] = { 0 };
	char b[256];
	double hz = (double)sysconf(_SC_CLK_TCK), sum = 0;
	line_of("/proc/stat", b, sizeof b);
	if (sscanf(b, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) < 4) { *all = 0; return 0; }
	for (int i = 0; i < 8; i++) sum += (double)v[i];
	*all = sum / hz;
	return (sum - (double)v[3] - (double)v[4]) / hz;	/* less idle and waiting for a disk */
}
