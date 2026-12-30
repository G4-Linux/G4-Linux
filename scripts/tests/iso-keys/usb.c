/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The two keys that change places, on USB keyboards: hid-input.c's table of keys and hid-apple.c's own code (driver.c),
 * around a pretend input layer. before: without 0130, the 2005 PowerBooks' have to be wrong. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <linux/input-event-codes.h>
typedef unsigned char u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t __s32; typedef uint8_t __u8; typedef uint16_t __u16;
#define BIT(n) (1UL << (n))
#define BITS (8 * sizeof(long))
#define DECLARE_BITMAP(n, b) unsigned long n[(b) / BITS + 1]
#define set_bit(n, a) ((a)[(n) / BITS] |= 1UL << ((n) % BITS))
#define clear_bit(n, a) ((a)[(n) / BITS] &= ~(1UL << ((n) % BITS)))
#define test_bit(n, a) (!!((a)[(n) / BITS] >> ((n) % BITS) & 1))
#define ARRAY_SIZE(a) (sizeof(a) / sizeof *(a))
#define module_param(n, t, m) struct none
#define MODULE_PARM_DESC(n, x) struct none
struct timer_list { int x; }; struct led_classdev { int x; }; struct hid_report;
struct input_dev { unsigned long key[KEY_CNT / BITS + 1], led[1], keybit[KEY_CNT / BITS + 1]; int code; };
struct hid_usage { unsigned hid; u16 code; u8 type; };
struct hid_device { u32 vendor, product, country; const char *name; void *data; };
struct hid_device_id { u32 bus, vendor, product; unsigned long driver_data; };
#define hid_get_drvdata(h) ((h)->data)
#define HID_USB_DEVICE(v, p) .bus = 3, .vendor = (v), .product = (p)
#define HID_BLUETOOTH_DEVICE(v, p) .bus = 5, .vendor = (v), .product = (p)
#define EV_MSC_SCAN 0
static void input_event(struct input_dev *d, int type, int code, int v)
{
	if (type != EV_KEY) return;
	d->code = code; if (v) set_bit(code, d->key); else clear_bit(code, d->key);
}
#define unk KEY_UNKNOWN
#include "ids.h"
#include "keys.h"
#include "driver.c"
static int bad;
/* a key down and up: what a program gets. As hid-input does it: its own table, then the driver if it has this keyboard */
static int typed(unsigned product, unsigned country, unsigned raw)
{
	const struct hid_device_id *i = apple_devices; struct input_dev in; struct apple_sc sc; struct hid_device h = { 0x05ac, product, country, "Apple", &sc };
	struct hid_usage u = { 0x70000 | raw, hid_keyboard[raw], EV_KEY }; int v, code[2];
	memset(&in, 0, sizeof in); memset(&sc, 0, sizeof sc);
	while (i->vendor && !(i->bus == 3 && i->product == product)) i++;
	sc.quirks = i->driver_data;
	for (v = 1; v >= 0; v--) {
		if (!i->vendor || !(sc.quirks & APPLE_HAS_FN) || !hidinput_apple_event(&h, &in, &u, v)) input_event(&in, u.type, u.code, v);
		code[v] = in.code;
	}
	return code[0] == code[1] ? code[0] : -1;
}
static void is(unsigned product, unsigned country, unsigned left_of_1, unsigned by_shift, int wrong, const char *what)
{
	int a = typed(product, country, left_of_1), b = by_shift ? typed(product, country, by_shift) : KEY_102ND;
	int ok = wrong ? a == KEY_102ND && b == KEY_GRAVE : a == KEY_GRAVE && b == KEY_102ND;
	printf("%s USB %04x, country %2u, %s: %s\n", ok ? "ok  " : "FAIL", product, country, what, a == KEY_GRAVE && b == KEY_102ND ? "right" : a == KEY_102ND && b == KEY_GRAVE ? "changed places" : "neither"); bad += !ok;
}
int main(int argc, char **argv)
{
	static const unsigned countries[] = { 0, 13, 33 }; int before = argc > 1 && !strcmp(argv[1], "before"), c;
	/* the PowerBooks of 2005: the key left of 1 sends 0x64 there, the one beside the left Shift 0x35. Whatever country they say */
	for (c = 0; c < 3; c++) {
		is(0x020f, countries[c], 0x64, 0x35, before, "PowerBook, February 2005, ISO"); is(0x0215, countries[c], 0x64, 0x35, before, "PowerBook, October 2005, ISO");
	}
	is(0x020e, 0, 0x35, 0, 0, "PowerBook, February 2005, ANSI"); is(0x0214, 0, 0x35, 0, 0, "PowerBook, October 2005, ANSI"); is(0x0214, 33, 0x35, 0, 0, "PowerBook, October 2005, ANSI");
	is(0x0218, 13, 0x64, 0x35, 0, "MacBook, ISO");
	/* Apple's own keyboards for the desk send them as the standard has it, those that hid-apple doesn't know too */
	is(0x0202, 13, 0x35, 0x64, 0, "the first USB keyboard, ISO"); is(0x0205, 13, 0x35, 0x64, 0, "Pro Keyboard, ISO"); is(0x020c, 13, 0x35, 0x64, 0, "white keyboard, ISO");
	is(0x0221, 13, 0x35, 0x64, 0, "aluminium keyboard, ISO"); is(0x0250, 13, 0x35, 0x64, 0, "aluminium keyboard, second, ISO"); is(0x0220, 0, 0x35, 0, 0, "aluminium keyboard, ANSI");
	/* its switch, and other keys */
	if (!before) { iso_layout = 0; is(0x020f, 13, 0x35, 0x64, 0, "iso_layout=0, a PowerBook as the standard has it"); iso_layout = -1; }
	for (c = 4; c < 0x65; c++)
		if (c != 0x35 && c != 0x64 && hid_keyboard[c] != unk && typed(0x020f, 13, c) != typed(0x020e, 0, c)) { printf("FAIL key 0x%02x differs from the ANSI keyboard's\n", c); bad++; }
	return bad != 0;
}
