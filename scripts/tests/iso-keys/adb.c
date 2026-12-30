/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The two keys that change places, on ADB keyboards: adbhid.c itself (driver.c), a keyboard of each kind on a pretend bus. */
#include "pretend.h"
static int bad;
static int typed(int raw)
{
	unsigned char down[3] = { ADB_KEYBOARD << 4 | 0x0c, raw, 0xff }; char *s; int code = 0;
	at = 0; said[0] = 0; adbhid_keyboard_input(down, 3, 1);
	if ((s = strstr(said, " 1 "))) code = atoi(s + 3);
	down[1] |= 0x80; adbhid_keyboard_input(down, 3, 1);
	return code;
}
static void is(const char *what, int left_of_1, int by_shift)
{
	int ok = (!left_of_1 || typed(left_of_1) == KEY_GRAVE) && (!by_shift || typed(by_shift) == KEY_102ND);
	printf("%s ADB 0x%02x, %s: %d %d\n", ok ? "ok  " : "FAIL", keyboard, what, typed(left_of_1), typed(by_shift)); bad += !ok;
}
int main(void)
{
	/* what Apple calls them (Gestalt.h): the numbers of G4 laptops and of Apple's own ADB keyboards */
	static const int ansi[] = { 0x02, 0x1c, 0xc3, 0xc6 }, iso[] = { 0x05, 0x1d, 0xc4, 0xc7 }; unsigned i;
	adbhid_init();
	for (i = 0; i < ARRAY_SIZE(ansi); i++) { keyboard = ansi[i]; adbhid_probe(); is("ANSI", 0x32, 0); }
	/* ISO: Apple's code 0x0a is the key left of 1, 0x32 the one beside the left Shift (Events.h: kVK_ISO_Section, kVK_ANSI_Grave) */
	for (i = 0; i < ARRAY_SIZE(iso); i++) { keyboard = iso[i]; adbhid_probe(); is("ISO", 0x0a, 0x32); }
	return bad != 0;
}
