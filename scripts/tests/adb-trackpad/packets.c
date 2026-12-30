/* SPDX-License-Identifier: GPL-2.0-or-later */
/* packets SEED COUNT [on]: the driver started as on a 12-inch PowerBook of 2003, then COUNT packets of every kind, and all it asked and told.
 * run.sh compares the driver before and after the patch by that, as long as two_finger_scroll is off. */
#include "pretend.h"
int main(int c, char **v)
{
	static const unsigned char pads[4][8] = { "tpad\1\x90\3\4", "tpad\1\x90\3\2", "\x9a\x21\0\0\0\0\0\0", "KOIT" };
	int i, n, kind; unsigned char b[32]; srand(atoi(v[1]));
	(void)c; kind = atoi(v[1]) % 6; handler = kind == 4 ? 0x2f : kind == 5 ? 2 : 4; memcpy(one, pads[kind % 4], 8); one_len = kind == 3 ? 8 : atoi(v[1]) % 5 ? 8 : 4;
	adbhid_init();
	for (i = 0; i < atoi(v[2]); i++) {
		static const int ids[8] = { 2, 3, 3, 3, 3, 3, 7, 5 }; int id = ids[rand() % 8], k;
		for (k = 0; k < 32; k++) b[k] = rand() >> 7;
		b[0] = id << 4 | 0x0c | (rand() % 20 ? 0 : rand() & 3); n = rand() % 3 ? 5 + rand() % 2 : 1 + rand() % 9;
		interrupt = 1; (id == 2 ? adbhid_keyboard_input : id == 7 ? adbhid_buttons_input : adbhid_mouse_input)(b, n, 1); interrupt = 0;
		if (i % 500 == 499) adb_message_handler(NULL, i % 1000 == 999 ? ADB_MSG_POST_RESET : ADB_MSG_POWERDOWN, NULL);
	}
	fwrite(said, 1, at, stdout); printf("errors %d\n", errors); return 0;
}
