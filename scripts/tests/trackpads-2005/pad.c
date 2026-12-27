// SPDX-License-Identifier: GPL-2.0-or-later
/* The libinput that G4 Linux ships, with a made-up USB trackpad of 2005 in place of the kernel's: the program answers what libinput and
 * libevdev ask the device and udev, and sends the events that the kernel's appletouch sends, its smoothing included.
 *   pad PRODUCT [log]      PRODUCT: 020e 020f 030a 030b 0214 0215 0216. LIBINPUT_QUIRKS_DIR says where the quirks are. A line for each thing
 *   tried, "NAME NUMBER...": how far the pointer went, in points; for how many packets of 8 ms it stood still; buttons. run.sh reads them.
 *   Where fingers are is said in millimetres, of the 104 by 75 that libinput takes every Apple trackpad for. */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <linux/input.h>
#include "libinput.h"

static int product, columns, rows, fuzz, ours = -1, kernel = -1;
static char product_text[40];
static struct input_absinfo axis[ABS_CNT];

/* ---- the kernel's device: what ioctl() says about it */
#define BIT(a, n) ((a)[(n) / (8 * sizeof(long))] |= 1UL << (n) % (8 * sizeof(long)))
static int answer(unsigned long req, void *arg)
{
	unsigned nr = _IOC_NR(req), size = _IOC_SIZE(req); unsigned long b[32] = {0};
	struct input_id id = {BUS_USB, 0x05ac, product, 0x11b};
	if (_IOC_TYPE(req) != 'E') { errno = ENOTTY; return -1; }
	if (nr == _IOC_NR(EVIOCGVERSION)) { *(int *)arg = 0x10001; return 0; }
	if (nr == _IOC_NR(EVIOCGID)) { memcpy(arg, &id, sizeof id); return 0; }
	if (nr == _IOC_NR(EVIOCGNAME(0))) { snprintf(arg, size, "appletouch"); return 11; }
	if (nr == _IOC_NR(EVIOCGPHYS(0)) || nr == _IOC_NR(EVIOCGUNIQ(0))) { errno = ENOENT; return -1; }
	if (_IOC_DIR(req) == _IOC_WRITE) return 0;                              /* (the clock, a grab, an axis) */
	if (nr >= 0x40 && nr < 0x40 + ABS_CNT) { memcpy(arg, &axis[nr - 0x40], sizeof *axis); return 0; }
	if (nr == 0x20) { BIT(b, EV_SYN); BIT(b, EV_KEY); BIT(b, EV_ABS); }
	if (nr == 0x20 + EV_KEY) { BIT(b, BTN_LEFT); BIT(b, BTN_TOUCH); BIT(b, BTN_TOOL_FINGER); BIT(b, BTN_TOOL_DOUBLETAP); BIT(b, BTN_TOOL_TRIPLETAP); }
	if (nr == 0x20 + EV_ABS) { BIT(b, ABS_X); BIT(b, ABS_Y); BIT(b, ABS_PRESSURE); }
	if (size > sizeof b) { memset(arg, 0, size); size = sizeof b; }
	memcpy(arg, b, size); return size;                                      /* (no properties, nothing held down) */
}
static int any_ioctl(int fd, unsigned long req, void *arg) { return fd == ours ? answer(req, arg) : syscall(SYS_ioctl, fd, req, arg); }
int ioctl(int fd, unsigned long req, ...) { va_list v; va_start(v, req); void *a = va_arg(v, void *); va_end(v); return any_ioctl(fd, req, a); }
int __ioctl_time64(int fd, unsigned long req, ...) { va_list v; va_start(v, req); void *a = va_arg(v, void *); va_end(v); return any_ioctl(fd, req, a); }

/* ---- and udev */
struct udev { int x; } the_udev; struct udev_device { int x; } the_device;
struct udev *udev_new(void) { return &the_udev; }
struct udev *udev_ref(struct udev *u) { return u; }
struct udev *udev_unref(struct udev *u) { (void)u; return NULL; }
struct udev_device *udev_device_new_from_devnum(struct udev *u, char t, dev_t d) { (void)u; (void)t; (void)d; return &the_device; }
struct udev_device *udev_device_new_from_syspath(struct udev *u, const char *p) { (void)u; (void)p; return NULL; }
struct udev_device *udev_device_ref(struct udev_device *d) { return d; }
struct udev_device *udev_device_unref(struct udev_device *d) { (void)d; return NULL; }
struct udev_device *udev_device_get_parent(struct udev_device *d) { (void)d; return NULL; }
struct udev *udev_device_get_udev(struct udev_device *d) { (void)d; return &the_udev; }
int udev_device_get_is_initialized(struct udev_device *d) { (void)d; return 1; }
const char *udev_device_get_devnode(struct udev_device *d) { (void)d; return "/dev/null"; }
const char *udev_device_get_sysname(struct udev_device *d) { (void)d; return "event5"; }
const char *udev_device_get_syspath(struct udev_device *d) { (void)d; return "/sys/devices/made-up/input5/event5"; }
const char *udev_device_get_property_value(struct udev_device *d, const char *k)
{
	(void)d;
	if (!strcmp(k, "ID_INPUT") || !strcmp(k, "ID_INPUT_TOUCHPAD")) return "1";
	if (!strcmp(k, "NAME")) return "\"appletouch\"";
	if (!strcmp(k, "PRODUCT")) return product_text;
	if (fuzz && (!strcmp(k, "LIBINPUT_FUZZ_00") || !strcmp(k, "LIBINPUT_FUZZ_01"))) return "16";
	return NULL;
}

/* ---- what the driver sends for fingers whose middle is at x, y millimetres: atp_complete_geyser_1_2() */
static struct libinput *li;
static struct { double x, y, path, jump; int moves, buttons[16], n; double scroll; int watch, still, most; } got;
static double now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static struct input_event out[16]; static int n_out;
static void ev(int type, int code, int value)
{
	static int seen_key[KEY_CNT], seen_abs[ABS_CNT];
	if (type == EV_KEY) { if (seen_key[code] == value) return; seen_key[code] = value; }     /* (as the input layer: only what changed) */
	if (type == EV_ABS) { if (seen_abs[code] == value) return; seen_abs[code] = value; }
	double t = now_ms(); struct input_event *e = &out[n_out++];
	memset(e, 0, sizeof *e); e->input_event_sec = t / 1e3; e->input_event_usec = fmod(t, 1e3) * 1e3; e->type = type; e->code = code; e->value = value;
}
static void take(void)
{
	struct libinput_event *e;
	libinput_dispatch(li);
	while ((e = libinput_get_event(li))) {
		enum libinput_event_type t = libinput_event_get_type(e);
		if (t == LIBINPUT_EVENT_POINTER_MOTION) {
			struct libinput_event_pointer *p = libinput_event_get_pointer_event(e);
			double x = libinput_event_pointer_get_dx(p), y = libinput_event_pointer_get_dy(p);
			got.x += x; got.y += y; got.path += hypot(x, y); got.moves++; if (got.watch && fabs(x) > got.jump) got.jump = fabs(x);
		} else if (t == LIBINPUT_EVENT_POINTER_BUTTON) {
			struct libinput_event_pointer *p = libinput_event_get_pointer_event(e);
			if (libinput_event_pointer_get_button_state(p) && got.n < 16) got.buttons[got.n++] = libinput_event_pointer_get_button(p);
		} else if (t == LIBINPUT_EVENT_POINTER_SCROLL_FINGER)
			got.scroll += libinput_event_pointer_get_scroll_value(libinput_event_get_pointer_event(e), LIBINPUT_POINTER_AXIS_SCROLL_VERTICAL);
		libinput_event_destroy(e);
	}
}
static void sit(double ms) { double end = now_ms() + ms, n; while ((n = now_ms()) < end) { struct pollfd p = {libinput_get_fd(li), POLLIN, 0}; poll(&p, 1, end - n < 1 ? 1 : end - n); take(); } }
static void packet(double mx, double my, int fingers, int button)
{
	static int x_old = -1, y_old = -1, f_old; static double next;
	int x = 0, y = 0;
	if (fingers) {
		x = axis[ABS_X].minimum + mx / 104 * (axis[ABS_X].maximum - axis[ABS_X].minimum);
		y = axis[ABS_Y].minimum + my / 75 * (axis[ABS_Y].maximum - axis[ABS_Y].minimum);
	}
	n_out = 0;
	if (x && y && fingers == f_old) {
		if (x_old != -1) {
			x = (x_old * 7 + x) >> 3; y = (y_old * 7 + y) >> 3;
			ev(EV_KEY, BTN_TOUCH, 1); ev(EV_ABS, ABS_X, x); ev(EV_ABS, ABS_Y, y); ev(EV_ABS, ABS_PRESSURE, 200);
			ev(EV_KEY, BTN_TOOL_FINGER, fingers == 1); ev(EV_KEY, BTN_TOOL_DOUBLETAP, fingers == 2); ev(EV_KEY, BTN_TOOL_TRIPLETAP, fingers > 2);
		}
		x_old = x; y_old = y;
	} else if (!x && !y) {
		x_old = y_old = -1; f_old = 0;
		ev(EV_KEY, BTN_TOUCH, 0); ev(EV_ABS, ABS_PRESSURE, 0); ev(EV_KEY, BTN_TOOL_FINGER, 0); ev(EV_KEY, BTN_TOOL_DOUBLETAP, 0); ev(EV_KEY, BTN_TOOL_TRIPLETAP, 0);
	}
	if (fingers != f_old) x_old = y_old = -1;
	f_old = fingers;
	ev(EV_KEY, BTN_LEFT, button);
	if (n_out) { ev(EV_SYN, SYN_REPORT, 0); if (send(kernel, out, n_out * sizeof *out, 0) < 0) { perror("send"); exit(2); } }
	/* one every 8 ms, as the pad has them; late ones don't add up */
	double n = now_ms(); int moves = got.moves; next = next < n ? n + 8 : next + 8; sit(next - n);
	if (got.watch) { got.still = got.moves == moves ? got.still + 1 : 0; if (got.still > got.most) got.most = got.still; }
}

/* ---- fingers */
static double noise(void) { static unsigned s = 5; s = s * 1103515245u + 12345u; return ((s >> 16) & 1023) / 511.5 - 1; }
/* From x, y in a straight line by dx, dy in ms; button: held; rough: how much the position trembles, in mm. */
static void slide(double x, double y, double dx, double dy, double ms, int fingers, int button, double rough)
{
	int n = ms / 8; for (int i = 0; i < n; i++) packet(x + dx * i / n + rough * noise(), y + dy * i / n + rough * noise(), fingers, button);
}
static void lift(double ms) { packet(0, 0, 0, 0); sit(ms); }
static void fresh(void) { lift(700); memset(&got, 0, sizeof got); }
static const char *clicks(void)
{
	static char s[80]; s[0] = 0;
	for (int i = 0; i < got.n; i++) strcat(s, got.buttons[i] == BTN_LEFT ? "left " : got.buttons[i] == BTN_RIGHT ? "right " : "other ");
	return got.n ? s : "none ";
}

static int open_it(const char *p, int f, void *d) { (void)p; (void)f; (void)d; return ours; }
static void close_it(int fd, void *d) { (void)d; close(fd); }
static void say(struct libinput *l, enum libinput_log_priority p, const char *f, va_list a) { (void)l; (void)p; fputs("log ", stdout); vprintf(f, a); }

int main(int argc, char **argv)
{
	static const struct libinput_interface io = {open_it, close_it}; int s[2];
	product = argc > 1 ? strtol(argv[1], NULL, 16) : 0;
	bool last = product >= 0x214 && product <= 0x216;
	if (!last && product != 0x20e && product != 0x20f && product != 0x30a && product != 0x30b) { fprintf(stderr, "pad: which product?\n"); return 2; }
	columns = last ? 15 : 16; rows = last ? 9 : 16; fuzz = last ? 0 : 16; snprintf(product_text, sizeof product_text, "3/5ac/%x/11b", product);
	axis[ABS_X] = (struct input_absinfo){.minimum = 4 * 64, .maximum = (columns + 3) * 64 - 1};         /* (linux/0015; fuzz: udev's rule takes it to libinput) */
	axis[ABS_Y] = (struct input_absinfo){.minimum = 4 * 43, .maximum = (rows + 3) * 43 - 1};
	axis[ABS_PRESSURE] = (struct input_absinfo){.maximum = 300};
	setenv("LIBINPUT_RUNNING_TEST_SUITE", "1", 0);          /* (no question about which Mac this is) */
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, s)) return 2;
	ours = s[0]; kernel = s[1];
	li = libinput_path_create_context(&io, NULL);
	if (argc > 2) { libinput_log_set_handler(li, say); libinput_log_set_priority(li, LIBINPUT_LOG_PRIORITY_DEBUG); } else libinput_log_set_priority(li, LIBINPUT_LOG_PRIORITY_ERROR);
	struct libinput_device *d = libinput_path_add_device(li, "/dev/null");
	if (!d) { fprintf(stderr, "pad: libinput doesn't take it\n"); return 2; }
	/* As /etc/X11/xorg.conf.d/20-g4-input.conf has it, and as xf86-input-libinput asks for what is the default */
	enum libinput_config_click_method m = libinput_device_config_click_get_default_method(d);
	printf("tapping %d\n", !libinput_device_config_tap_set_enabled(d, LIBINPUT_CONFIG_TAP_ENABLED));
	printf("ordinary-scrolling %d\n", !libinput_device_config_scroll_set_natural_scroll_enabled(d, 0));
	printf("click-method %s %s\n", m == LIBINPUT_CONFIG_CLICK_METHOD_CLICKFINGER ? "clickfinger" : m ? "areas" : "none", libinput_device_config_click_set_method(d, m) ? "refused" : "set");
	printf("left-handed %d\n", libinput_device_config_left_handed_is_available(d));
	printf("speed %d\n", libinput_device_config_accel_is_available(d));
	take();

	fresh(); slide(30, 35, 32, 0, 800, 1, 0, 0); lift(50); printf("stroke %.0f\n", got.x);
	/* The button is pressed while the finger is on its way, and it goes on */
	fresh(); slide(30, 35, 16, 0, 400, 1, 0, 0); got.watch = 1; slide(46, 35, 16, 0, 400, 1, 1, 0); got.watch = 0; lift(50); printf("stroke-pressed %.0f %d %.1f %s\n", got.x, got.most, got.jump, clicks());
	/* The same, slowly: 10 mm in a second */
	fresh(); slide(30, 35, 5, 0, 500, 1, 0, 0); got.watch = 1; slide(35, 35, 5, 0, 500, 1, 1, 0); got.watch = 0; lift(50); printf("slow-pressed %.0f %d %.1f\n", got.x, got.most, got.jump);
	/* A drag: pressed while the finger rests, then 10 mm; and one of 1.4 mm, as for a slider or the end of a word */
	fresh(); slide(40, 35, 0, 0, 300, 1, 0, 0); slide(40, 35, 0, 0, 100, 1, 1, 0); slide(40, 35, 10, 0, 500, 1, 1, 0); slide(50, 35, 0, 0, 150, 1, 1, 0); lift(50); printf("drag %.0f %s\n", got.x, clicks());
	fresh(); slide(40, 35, 0, 0, 300, 1, 0, 0); slide(40, 35, 0, 0, 100, 1, 1, 0); slide(40, 35, 1.4, 0, 250, 1, 1, 0); slide(41.4, 35, 0, 0, 150, 1, 1, 0); lift(50); printf("small-drag %.1f\n", got.x);
	/* Low on the pad: a finger that goes slowly, and one that only rests and trembles, for 2.5 seconds */
	fresh(); slide(30, 71, 10, 0, 1000, 1, 0, 0); lift(50); printf("low-finger %.0f\n", got.x);
	fresh(); slide(45, 72, 0, 0, 2500, 1, 0, 1.5); lift(50); printf("low-rest %.0f\n", got.path);
	fresh(); slide(45, 35, 0, 0, 2500, 1, 0, 1.5); lift(50); printf("middle-rest %.0f\n", got.path);
	/* Clicks and taps */
	fresh(); packet(0, 0, 0, 1); sit(80); lift(50); printf("click-0 %s\n", clicks());
	fresh(); slide(40, 35, 0, 0, 400, 1, 0, 0); slide(40, 35, 0, 0, 80, 1, 1, 0); slide(40, 35, 0, 0, 80, 1, 0, 0); lift(400); printf("click-1 %s\n", clicks());
	fresh(); slide(40, 35, 0, 0, 400, 2, 0, 0); slide(40, 35, 0, 0, 80, 2, 1, 0); slide(40, 35, 0, 0, 80, 2, 0, 0); lift(400); printf("click-2 %s\n", clicks());
	fresh(); slide(40, 35, 0, 0, 80, 1, 0, 0); lift(400); printf("tap-1 %s\n", clicks());
	fresh(); slide(40, 35, 0, 0, 80, 2, 0, 0); lift(400); printf("tap-2 %s\n", clicks());
	fresh(); slide(40, 35, 0, 0, 80, 1, 0, 0); lift(60); slide(40, 35, 10, 0, 500, 1, 0, 0); lift(500); printf("tap-drag %.0f %s\n", got.x, clicks());
	/* A finger comes down, the button is pressed at once, and both are gone within a tap's time */
	fresh(); slide(40, 35, 0, 0, 48, 1, 0, 0); slide(40, 35, 0, 0, 56, 1, 1, 0); slide(40, 35, 0, 0, 24, 1, 0, 0); lift(500); printf("quick-click %s\n", clicks());
	fresh(); slide(40, 35, 0, 0, 80, 1, 0, 0); slide(40, 35, 0, 0, 80, 1, 1, 0); slide(40, 35, 0, 0, 80, 1, 0, 0); lift(500); printf("click-240ms %s\n", clicks());
	fresh(); slide(40, 35, 0, 0, 300, 1, 0, 0); slide(40, 35, 0, 0, 40, 1, 1, 0); lift(500); printf("rested-quick-click %s\n", clicks());
	fresh(); slide(40, 25, 0, 20, 500, 2, 0, 0); lift(50); printf("scroll %.0f\n", got.scroll);
	libinput_unref(li);
	return 0;
}
