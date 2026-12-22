/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What a result must not say. */
#define _GNU_SOURCE
#include "bench.h"

#include <ctype.h>
#include <string.h>

/* The kernel's command line, without what belongs to this one Mac: its disks' UUIDs and labels, network settings, names.
 * What's left out shows as "...", so that nobody thinks it wasn't there. */
void cmdline_clean(const char *in, char *out, size_t n)
{
	static const char *const own[] = { "UUID=", "LABEL=", "ip=", "nfsroot=", "nfsaddrs=", "hostname=", "user=", "serial", "mac=", "ether",
		"cryptdevice=", "luks", "key", "pass", "token", "ssid", "wpa", "url=", "://", NULL };
	size_t o = 0;
	out[0] = 0;
	while (*in) {
		while (isspace((unsigned char)*in)) in++;
		size_t w = strcspn(in, " \t\r\n");
		if (!w) break;
		char word[512];
		snprintf(word, sizeof word, "%.*s", (int)(w < 511 ? w : 511), in);
		in += w;
		int hide = 0;
		for (int i = 0; own[i]; i++) if (strcasestr(word, own[i])) hide = 1;
		int colons = 0;
		for (char *p = word; *p; p++) colons += *p == ':';
		if (colons >= 5) hide = 1;		/* an Ethernet address */
		if (hide) {
			char *e = strchr(word, '=');
			strcpy(e && e - word < 500 ? e + 1 : word, "...");
		}
		int k = snprintf(out + o, n - o, "%s%s", o ? " " : "", word);
		if (k < 0 || (size_t)k >= n - o) { out[o] = 0; break; }
		o += (size_t)k;
	}
}
