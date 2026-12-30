/* SPDX-License-Identifier: GPL-2.0-or-later */
/* ipv4.h: an address given by hand (System Settings > Network): read, and whether it can be right. The pane and
 * the helper that writes it as root both check with these. Plain C. */
#ifndef G4_IPV4_H
#define G4_IPV4_H
#include <arpa/inet.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifndef N_
#define N_(s) s
#endif

/* "192.168.1.20": four numbers of 0 to 255 and nothing else, in the Mac's own byte order. */
static inline bool ip4_read(const char *s, uint32_t *out)
{
	struct in_addr a;
	if (!s || strlen(s) > 15 || inet_pton(AF_INET, s, &a) != 1)
		return false;
	*out = ntohl(a.s_addr);
	return true;
}

static inline uint32_t ip4_mask(int prefix) { return prefix <= 0 ? 0 : 0xffffffffu << (32 - prefix); }

/* "255.255.255.0", "24" or "/24": 24; -1 if it's no mask. */
static inline int ip4_prefix(const char *s)
{
	uint32_t m;
	if (ip4_read(s, &m)) {
		for (int i = 1; i <= 32; i++)
			if (m == ip4_mask(i))
				return i;
		return -1;
	}
	if (*s == '/')
		s++;
	if (!*s || strlen(s) > 2 || strspn(s, "0123456789") != strlen(s))
		return -1;
	int n = atoi(s);
	return n >= 1 && n <= 32 ? n : -1;
}

/* One computer's address: not 0.x, not this Mac itself (127.x), not for many at once (224 and up). */
static inline bool ip4_one(uint32_t a) { return a >> 24 && a >> 24 != 127 && a >> 24 < 224; }

/* What's wrong with an address, its mask and its router (0: none), in words; NULL if nothing is. */
static inline const char *ip4_wrong(uint32_t a, int prefix, uint32_t router)
{
	uint32_t m = ip4_mask(prefix);
	if (!ip4_one(a))
		return N_("A computer can't have that IP address.");
	if (prefix < 8 || prefix > 30)
		return N_("That subnet mask can't be right: most networks have 255.255.255.0.");
	if (!(a & ~m) || (a & ~m) == ~m)
		return N_("That IP address is the network's own, not one for a computer: its last number is usually 1 to 254.");
	if (!router)
		return NULL;
	if ((router & m) != (a & m))
		return N_("The router isn't in the same network as the IP address. Check both, and the subnet mask.");
	if (router == a)
		return N_("The router and this Mac can't have the same address.");
	if (!(router & ~m) || (router & ~m) == ~m)
		return N_("That router's address is the network's own, not a router's.");
	return NULL;
}

/* The part of /etc/dhcpcd.conf that's System Settings' own. What follows an "interface" or "ssid" line there is for
 * that connection only, up to the next one: so it's kept at the file's end. */
#define ADDRESSES_BEGIN "# ---- Addresses by hand (System Settings > Network) ----"
#define ADDRESSES_END "# ---- End of the addresses by hand ----"
#endif
