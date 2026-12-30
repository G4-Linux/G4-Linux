/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Fingers on a pretend trackpad: what the pointer does and what the wheel does. */
#include "pretend.h"
static int bad;
static void is(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad += !ok; }
enum { ONE = 0, TWO = 1, PALM = 2, EDGE = 4, NONE = 8, BUTTON = 16, TAP = 32 };
static int px, py, left, scrolled_y, scrolled_x, steps_y, steps_x;
static struct input_dev *named(const char *n) { int i; for (i = 0; i < 16; i++) if (devices[i] && !strcmp(devices[i]->name, n)) return devices[i]; return NULL; }
#define pointer() named("ADB mouse")
#define wheel() named("ADB trackpad scrolling")
static void clear(void) { at = 0; said[0] = 0; px = py = scrolled_x = scrolled_y = steps_x = steps_y = 0; }
static int five = 1;      /* packets of five bytes, as a PowerBook5,5 sends them; or of four */
/* one packet as the pad sends it, every hundredth of a second; what the desktop would have of it is added up */
static void bytes(unsigned char *b, int n)
{
	struct input_dev *p = pointer(), *w = wheel(); size_t from = at; char *s;
	memset(p->wheels, 0, sizeof p->wheels); if (w) memset(w->wheels, 0, sizeof w->wheels);
	jiffies += 10; interrupt = 1; adbhid_mouse_input(b, n, 1); interrupt = 0;
	px += p->wheels[REL_X]; py += p->wheels[REL_Y]; if (w) { scrolled_y += w->wheels[REL_WHEEL_HI_RES]; scrolled_x += w->wheels[REL_HWHEEL_HI_RES]; steps_y += w->wheels[REL_WHEEL]; steps_x += w->wheels[REL_HWHEEL]; }
	for (s = said + from; (s = strstr(s, " 1 272 ")); s++) left = s[7] == '1';
}
static void go(int x, int y, int f)
{
	unsigned char b[6] = { 0x3c, (y & 0x7f) | (f & BUTTON ? 0 : 0x80), (x & 0x7f) | (f & TAP ? 0 : 0x80), (y >> 7 & 7) << 4 | (x >> 7 & 7) | (five || f & PALM ? 0 : 8) | (f & EDGE ? 0 : 0x80), (y >> 10 & 7) << 4 | (x >> 10 & 7) | (f & NONE ? 8 : 0) | (f & TWO ? 0 : 0x80), (y >> 13 & 7) << 4 | (x >> 13 & 7) | 0x88 };
	bytes(b, 5 + five);
}
static void many(int n, int x, int y, int f) { while (n--) go(x, y, f); }
static void lift(void) { go(0, 0, NONE); clear(); }
static int turn(const char *v) { return two_finger_scroll_set(v, &use_two_finger_scroll); }
static void start(int len, int last) { memcpy(one, "tpad\1\x90\3\4", 8); one[7] = last; one_len = len; adbhid_probe(); clear(); }
int main(void)
{
	int i; char b[8]; memcpy(one, "tpad\1\x90\3\4", 8); one_len = 8; adbhid_init();
	is("a pad that can: counted, off, and one device as ever", two_finger_pads == 1 && !two_finger_scroll && pointer() && !wheel());
	clear(); many(20, 0, 5, TWO); is("off: two fingers move the pointer", py == 100 && !scrolled_y);
	lift(); is("on: the wheel is there", !turn("1") && wheel() && param_get_bool(b, &use_two_finger_scroll) && *b == 'Y' && !strstr(said, "adb "));
	is("and is a mouse with two wheels", test_bit(REL_X, wheel()->relbit) && test_bit(BTN_LEFT, wheel()->keybit) && test_bit(REL_WHEEL_HI_RES, wheel()->relbit) && test_bit(REL_HWHEEL_HI_RES, wheel()->relbit) && strcmp(wheel()->phys, pointer()->phys));
	is("on again: no second one", !turn("1") && strstr(said, "+ ") == strrchr(said, '+')); clear();

	many(30, 4, -3, ONE); is("one finger points as ever", px == 120 && py == -90 && !scrolled_y && !scrolled_x);
	lift(); many(2, 2, 2, TWO); is("two fingers land: nothing moves at first", !px && !py && !scrolled_y && !scrolled_x);
	lift(); go(0, 0, TWO); many(24, 0, 5, TWO); is("two fingers go down 120: the wheel turns two steps down, the pointer stays", !px && !py && scrolled_y == -240 && steps_y == -2 && !scrolled_x);
	many(24, 0, -5, TWO); is("and back up", scrolled_y == 0 && steps_y == 0 && !py);
	clear(); many(200, 0, 1, TWO); is("slowly, 1 at a time: nothing is lost", scrolled_y == -400 && steps_y >= -4 && steps_y <= -3);
	two_finger_step = 700; clear(); many(700, 0, 1, TWO); is("far slower than one part of a step: nothing is lost either", scrolled_y >= -121 && scrolled_y <= -119); two_finger_step = 60;
	lift(); many(3, 0, 0, TWO); many(30, 1, 6, TWO); is("nearly straight down: not sideways", scrolled_y == -360 && !scrolled_x);
	lift(); many(3, 0, 0, TWO); many(30, 6, -1, TWO); is("across, to the right", scrolled_x == 360 && !scrolled_y && steps_x == 3);
	lift(); many(3, 0, 0, TWO); many(30, 4, 4, TWO); is("at a slant: both", scrolled_x == 240 && scrolled_y == -240);
	lift(); many(3, 0, 0, TWO); many(30, 0, 6, TWO); many(30, 6, 0, TWO); is("down, then across: it follows", scrolled_y <= -350 && scrolled_x >= 250);
	lift(); many(3, 0, 0, TWO); for (i = 0; i < 60; i++) go(i % 2, i % 8 < 4 ? 5 : -5, TWO); is("up and down on the spot: not sideways", !scrolled_x);
	lift(); many(3, 0, 0, TWO); many(7, 0, 0, TWO); many(4, 0, 300, TWO); is("a fast swipe, 300 a packet: the high bits count, the right way", scrolled_y == -2400);
	lift(); many(10, 0, 0, TWO); many(2, 0, 9000, TWO); is("those of the fifth byte too", scrolled_y == -36000); lift(); many(10, 0, 0, TWO); many(2, 9000, 0, TWO); is("and across", scrolled_x == 36000);
	lift(); many(10, 0, 0, TWO); many(4, -300, 0, TWO); is("the same to the left", scrolled_x == -2400);

	/* a second finger comes to the first, and what the position does then: made-up runs, of the shape that a PowerBook5,5 sent */
	for (i = 1; i < 6; i++) {
		int waits; char what[120]; lift(); many(30, 3, 0, ONE); many(i, 1, 1, TWO); waits = px == 90 && !py; many(30, 3, 0, ONE); many(i, 1, 1, TWO); many(100, 3, 0, ONE);
		sprintf(what, "a second contact for %d packets, late, and again: no scrolling, the pointer waits so long and goes on", i); is(what, waits && px == 480 && !py && !scrolled_y && !scrolled_x);
	}
	lift(); many(30, 3, 0, ONE); many(6, 0, 4, TWO); is("late, six packets: nothing has moved yet", !scrolled_y && !py); many(15, 0, 4, TWO); is("but a second finger that stays scrolls", scrolled_y == -120 && !py && px == 90);
	lift(); many(30, 3, 0, ONE); many(4, 0, 4, TWO); go(0, 4, ONE); many(3, 0, 4, TWO); many(15, 0, 4, TWO); is("late, and the pad loses one of them for a packet: it takes one off, it doesn't start again", scrolled_y == -120 && py == 4);
	lift(); many(20, 3, 0, ONE); go(0, 4, TWO); many(15, 0, 4, ONE); is("0.2 s after the first: they came down together, and one packet is enough", scrolled_y == -120 && !py && px == 60);
	lift(); many(21, 3, 0, ONE); go(0, 4, TWO); many(15, 0, 4, ONE); is("any later: it isn't", !scrolled_y && py == 60);
	lift(); go(0, 0, ONE); go(-2, 0, TWO); many(60, 0, 4, ONE); is("a light touch, the pad says two only once: it scrolls until it's lifted", scrolled_y == -480 && !py && !px);
	lift(); go(0, 0, ONE); jiffies += 2000; many(5, 3, 0, TWO); many(20, 3, 0, ONE); is("a finger that lay still for two seconds, and a thumb brushes the pad: no scrolling", !scrolled_x && px == 60);
	lift(); go(0, 0, ONE); go(0, 0, TWO); jiffies += 2000; many(15, 0, 4, ONE); is("two that lay still together: they scroll", scrolled_y == -120 && !py);
	lift(); many(30, 3, 0, ONE); many(4, 0, 0, TWO); lift(); go(0, 0, ONE); jiffies += 300; many(4, 0, 0, TWO); many(20, 0, 4, ONE); is("a thumb that brushes the pad in one touch and in the next: not added up", !scrolled_y && py == 80);
	lift(); jiffies = -50UL; go(0, 0, ONE); go(0, 0, TWO); many(15, 0, 4, ONE); is("as the clock runs over: they came down together all the same", scrolled_y == -120 && !py);
	lift(); go(0, 0, NONE | BUTTON); go(0, 0, TWO); many(15, 0, 4, ONE); is("the button without a finger, then two: at once", scrolled_y == -120 && !py);
	lift(); go(0, 0, TWO); go(0, 0, NONE); jiffies += 150; many(30, 0, 4, ONE); is("one finger, soon after two were lifted: it points", py == 120 && !scrolled_y);
	lift(); many(30, 3, 0, ONE); go(0, 0, NONE); clear(); go(0, 0, ONE); go(0, 0, TWO); many(15, 0, 4, TWO); is("two, soon after one finger that pointed: they scroll at once", scrolled_y == -120 && !py);
	lift(); many(30, 2, 0, ONE); many(60, 1, 1, TWO | EDGE); is("a thumb that lies at the edge while a finger points: it goes on pointing", px == 120 && py == 60 && !left && !scrolled_y && !scrolled_x);
	lift(); many(5, 1, 0, ONE); many(3, 0, 0, TWO); many(20, 0, 6, TWO); is("the second a little after the first: at once", scrolled_y == -240 && px == 5);
	lift(); many(30, 2, 0, ONE); { static const int l[][2] = { {5, -3}, {29, -24}, {20, -16}, {12, -11}, {8, -7}, {5, -3}, {3, -1} }; for (i = 0; i < 7; i++) go(l[i][0], l[i][1], TWO); } is("the leap as a second finger lands doesn't move the pointer", px == 60 && !py && !scrolled_x && !scrolled_y);
	{ static const int l[][2] = { {-1, 0}, {-48, 4}, {-32, 3}, {-21, 1}, {-13, 2}, {-8, 1}, {-5, 0}, {-2, 0} }; for (i = 0; i < 8; i++) go(l[i][0], l[i][1], ONE); } is("it scrolls by then, and the leap back as it goes turns nothing", px == 60 && !py && !scrolled_x);
	lift(); many(30, 2, 0, ONE); many(3, 1, 0, TWO); { static const int l[][2] = { {-1, 0}, {-48, 4}, {-32, 3}, {-21, 1}, {-13, 2}, {-8, 1}, {-5, 0}, {-2, 0} }; for (i = 0; i < 8; i++) go(l[i][0], l[i][1], ONE); } is("nor does the leap of a thumb that goes again move the pointer", px == 59 && !py && !scrolled_x); many(10, 2, 0, ONE); is("then it points as before", px == 79);
	lift(); many(3, 0, 0, TWO); many(20, 0, 6, TWO); i = scrolled_y; { static const int l[][2] = { {3, 5}, {5, 1}, {47, -4}, {29, -2}, {18, -1} }; int k; for (k = 0; k < 5; k++) go(l[k][0], l[k][1], ONE); } go(0, 0, NONE); is("both lift, one first: the leap turns nothing", i == -240 && scrolled_y >= -252 && !scrolled_x && !px && !py);
	lift(); many(3, 0, 0, TWO); many(20, 6, 0, TWO); i = scrolled_x; { static const int l[][2] = { {5, 0}, {66, 0}, {41, 0}, {20, -3}, {11, 0}, {4, 0} }; int k; for (k = 0; k < 6; k++) go(l[k][0], l[k][1], ONE); } go(0, 0, NONE); is("nor across", i == 240 && scrolled_x == 250 && !px);
	lift(); go(0, 0, ONE); { static const int l[][2] = { {-2, 0}, {-3, 0}, {-5, 1}, {-29, 2}, {-18, 1}, {-11, 1}, {-6, 0}, {-2, 0} }; int k; for (k = 0; k < 8; k++) go(l[k][0], l[k][1], TWO); } go(0, 0, TWO); many(30, 0, 4, TWO); is("the drift as they land doesn't choose the direction: all of the way down is scrolled", scrolled_y == -240 && !px && !py && scrolled_x >= -30);
	lift(); for (i = 0; i < 24; i++) go(0, 5, i % 6 < 3 ? TWO : ONE); is("the pad says two and one by turns from the start: it scrolls at once", scrolled_y == -230 && !py);
	lift(); many(3, 0, 0, TWO); many(20, 6, 0, TWO); i = scrolled_x; many(3, 4, 0, ONE); many(4, 23, 0, ONE); go(0, 0, NONE); is("nor one that keeps its size for a few packets", i == 240 && scrolled_x == 264 && !px);
	lift(); many(3, 0, 0, TWO); many(4, 0, 5, TWO); for (i = 1; i < 40; i++) go(0, i < 20 ? i : 40 - i, TWO); is("a quick swipe, faster and slower, isn't one", scrolled_y == -840);
	lift(); many(3, 0, 0, TWO); for (i = 0; i < 40; i++) go(0, 3, i % 10 > 6 ? ONE : TWO); is("the pad loses one of the two now and then: it goes on scrolling, the pointer stays", !py && scrolled_y == -240);
	lift(); many(3, 0, 0, TWO); many(8, 0, 3, TWO); many(190, 0, 1, ONE); many(8, 0, 3, TWO); is("and for two seconds: the same, nothing is lost", !py && scrolled_y == -476);
	lift(); many(30, 0, 0, ONE); for (i = 0; i < 200; i++) go(0, 5, i % 10 == 9 ? TWO : ONE); is("late, two for a moment again and again: it goes on pointing", !scrolled_y && py == 900);
	lift(); many(30, 0, 0, ONE); for (i = 0; i < 200; i++) go(0, 5, i % 10 > 5 ? TWO | EDGE : ONE); is("and at the edge: the pointer doesn't even wait", !scrolled_y && py == 1000);
	lift(); many(3, 0, 0, TWO); many(12, 0, 5, TWO); go(9, 9, NONE); is("both lift: what they did as they went moves nothing", !px && !py && scrolled_y == -120);
	many(5, 2, 0, ONE); is("the next touch points at once", px == 10);
	lift(); many(200, 30, -45, ONE); is("one finger, however fast: the pointer as ever", px == 6000 && py == -9000 && !scrolled_y);

	lift(); many(3, 0, 0, TWO); many(10, 0, 6, TWO); clear(); many(10, 0, 6, TWO | BUTTON); is("the button held: no scrolling, the pointer as ever", !scrolled_y && py == 60 && left);
	many(3, 0, 6, TWO); is("let go: said at once, and no scrolling yet", !left && !scrolled_y && py == 60); many(3, 0, 0, TWO); clear(); many(10, 0, 6, TWO); is("and it scrolls again, as late fingers do", scrolled_y == -120 && !py);
	lift(); go(0, 0, ONE | TAP); is("a tap is a click", left); go(0, 0, NONE); is("and its end", !left);
	many(5, 3, 0, ONE | TAP); is("tap and drag: the pointer moves, held", left && px == 15); go(0, 0, NONE);
	lift(); many(5, 0, 5, TWO | TAP); is("two fingers that tap and drag: as ever", py == 25 && !scrolled_y && left); go(0, 0, NONE);
	five = 0; lift(); many(3, 0, 0, TWO); many(20, 0, 6, TWO | PALM); is("four bytes, a palm among two: nothing at all", !px && !py && !scrolled_y);
	lift(); many(3, 0, 0, TWO); many(20, 0, 6, TWO); is("four bytes: two fingers scroll", scrolled_y == -240 && !py); lift(); many(10, 0, 0, TWO); many(4, -300, 0, TWO); is("their high bits count", scrolled_x == -2400);
	lift(); many(10, 3, -3, ONE); is("one finger points", px == 30 && py == -30 && !scrolled_y); five = 1;
	lift(); many(10, 1, 1, ONE | PALM); is("a palm alone: as ever", px == 10 && py == 10);
	lift(); many(3, 0, 0, TWO); many(20, 0, 6, TWO | EDGE); is("at the edge: it scrolls", scrolled_y == -240);

	lift(); for (i = 1; i < 9; i++) { unsigned char d[9] = { 0x3c, 0x85, 0x83, 8, 0, 0, 0, 0, 0 }; if (i != 5 && i != 6) bytes(d, i); } is("packets of any other length: no wheel", !scrolled_y && !scrolled_x);
	is("and the pointer as ever", px == 3 * 6 && py == 5 * 6);
	lift(); two_finger_step = 0; many(3, 0, 0, TWO); many(20, 0, 6, TWO); two_finger_step = 60; is("a step of 0 is taken for 10, not divided by", scrolled_y == -1440);

	/* sleep, and pads that change */
	adb_message_handler(NULL, ADB_MSG_POWERDOWN, NULL); adb_message_handler(NULL, ADB_MSG_POST_RESET, NULL); is("after a sleep: still on, the same devices", wheel() && two_finger_pads == 1 && !strstr(said, "+ ") && !strstr(said, "- "));
	lift(); many(3, 0, 0, TWO); many(10, 0, 6, TWO); is("and it scrolls", scrolled_y == -120);
	no_mouse = 1; adbhid_probe(); is("the pad is gone after a sleep: both devices go", !wheel() && !pointer() && !two_finger_pads); no_mouse = 0; adbhid_probe(); is("it's back: both are back", wheel() && pointer() && two_finger_pads == 1);
	clear(); is("off: the wheel goes, the pointer's device stays", !turn("0") && !wheel() && pointer() && !strstr(said, "+ ") && !strstr(said, "adb "));
	clear(); many(20, 0, 5, TWO); is("two fingers move the pointer again", py == 100);
	is("on, off, on", !turn("Y") && wheel() && !turn("n") && !wheel() && !turn("1") && wheel());
	is("nonsense: refused, and off", turn("maybe") == -EINVAL && !two_finger_scroll && !wheel());
	fails = 1; is("no memory: said, off, the pointer stays", turn("1") == -ENOMEM && !two_finger_scroll && !wheel() && pointer());
	fails = 2; is("nor for the second piece", turn("1") == -ENOMEM && !two_finger_scroll && !wheel()); fails = 0;
	refuses = 1; is("the input layer refuses: the same", turn("1") == -ENODEV && !two_finger_scroll && !wheel() && pointer());
	start(8, 2); is("a pad that says two buttons: none that can", !two_finger_pads && !turn("1") && two_finger_scroll && !wheel()); clear(); many(20, 0, 5, TWO); is("on changes nothing for it", py == 100 && !scrolled_y);
	start(4, 4); is("a pad that says only its name: the same, and the driver says it's too short, as ever", !two_finger_pads && !wheel() && errors == 1); errors = 0;
	memcpy(one, "\x9a\x21\0\0\0\0\0\4", 8); one_len = 8; adbhid_probe(); is("a mouse with a 4 there: the same", !two_finger_pads && !wheel());
	start(8, 4); is("a pad that can, while it's on: the wheel comes by itself", two_finger_pads == 1 && wheel());
	lift(); { unsigned char k[3] = { 0x2c, 0x00, 0xff }; interrupt = 1; adbhid_keyboard_input(k, 3, 1); interrupt = 0; } is("a key is a key", strstr(said, " 1 30 1") != NULL && !scrolled_y);
	turn("0"); no_mouse = 1; adbhid_probe(); for (i = 0; i < 16; i++) if (adbhid[i]) adbhid_input_unregister(i);
	is("nothing left behind, no lock held, nothing said that's wrong", !kept && !spinning && !holding && !errors && !loud);
	if (kept || errors || loud) printf("     kept %d, errors %d, warnings %d\n", kept, errors, loud);
	printf("%d failed\n", bad); return bad > 0;
}
