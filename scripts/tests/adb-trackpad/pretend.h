/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A pretend kernel, ADB bus and input layer around the ADB keyboard and mouse driver itself (driver.c), for run.sh. What the driver asks of the
 * bus and tells the input layer is written down, call by call: said[]. */
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <errno.h>
#include <linux/input-event-codes.h>
typedef unsigned char u8; typedef uint16_t u16; typedef int32_t s32; typedef uint32_t u32;
#define CONFIG_PPC_PMAC 1
#define CONFIG_PMAC_BACKLIGHT 1
#define __init
#define __exit
#define KERN_DEBUG ""
#define fallthrough __attribute__((fallthrough))
static char said[1 << 22]; static size_t at; static int errors, loud;
static __attribute__((format(printf, 1, 2))) void say(const char *f, ...) { va_list a; va_start(a, f); if (at < sizeof said - 200) at += vsnprintf(said + at, 200, f, a); va_end(a); }
#define printk(...) ((void)0)
#define pr_info(...) ((void)0)
#define pr_warn(...) (loud++)
#define pr_err(...) (errors++)
#define MODULE_AUTHOR(x) struct none
#define MODULE_PARM_DESC(n, x) struct none
#define module_param(n, t, m) struct none
#define module_init(f) struct none
#define module_exit(f) struct none
struct kernel_param { void *arg; };
struct kernel_param_ops { unsigned flags; int (*set)(const char *, const struct kernel_param *); int (*get)(char *, const struct kernel_param *); };
#define KERNEL_PARAM_OPS_FL_NOARG 1
#define module_param_cb(n, o, a, m) static const struct kernel_param use_##n __attribute__((unused)) = { a }
static int param_set_bool(const char *v, const struct kernel_param *k)
{
	if (!v) v = "1";
	if (!strchr("yYtT1nNfF0", *v) || !*v) return -EINVAL;
	*(bool *)k->arg = strchr("yYtT1", *v) != NULL; return 0;
}
static int param_get_bool(char *b, const struct kernel_param *k) { return sprintf(b, "%c\n", *(bool *)k->arg ? 'Y' : 'N'); }
/* locks: a sleeping call under a spinlock, or one taken twice, ends the test */
static int spinning, holding, interrupt;
struct mutex { int x; }; typedef struct { int x; } spinlock_t;
#define DEFINE_MUTEX(n) struct mutex n = { 0 }
#define DEFINE_SPINLOCK(n) spinlock_t n = { 0 }
static void may_sleep(const char *what) { if (spinning || interrupt) { printf("FAIL %s where nothing may sleep\n", what); exit(1); } }
#define mutex_lock(m) do { may_sleep("mutex_lock"); if (holding++) { printf("FAIL a mutex taken twice\n"); exit(1); } } while (0)
#define mutex_unlock(m) ((void)holding--)
static void spin(int d) { spinning += d; if (spinning < 0 || spinning > 1) { printf("FAIL a spinlock taken twice\n"); exit(1); } }
#define spin_lock_irqsave(l, f) ((f) = 0, (void)(f), spin(1))
#define spin_unlock_irqrestore(l, f) spin(-1)
#define spin_lock_irq(l) spin(1)
#define spin_unlock_irq(l) spin(-1)
#define READ_ONCE(x) (x)
/* the time, a thousandth of a second each; it runs over soon after the start */
static unsigned long jiffies = -5000UL;
#define msecs_to_jiffies(n) ((unsigned long)(n))
#define time_after(a, b) ((long)((b) - (a)) < 0)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define clamp(v, l, h) min(max(v, l), h)
#define swap(a, b) do { __typeof__(a) t_ = (a); (a) = (b); (b) = t_; } while (0)
static s32 sign_extend32(u32 v, int i) { return (s32)(v << (31 - i)) >> (31 - i); }
#define ARRAY_SIZE(a) (sizeof(a) / sizeof *(a))
#define BITS (8 * sizeof(long))
#define BIT_MASK(n) (1UL << ((n) % BITS))
#define BIT_WORD(n) ((n) / BITS)
#define set_bit(n, a) ((a)[BIT_WORD(n)] |= BIT_MASK(n))
#define test_bit(n, a) (!!((a)[BIT_WORD(n)] & BIT_MASK(n)))
/* memory: what is left at the end, and an allocation that fails */
static int kept, fails;
#define GFP_KERNEL 0
static void *get(size_t n) { may_sleep("an allocation"); if (fails && !--fails) return NULL; kept++; return calloc(1, n); }
#define kzalloc_obj(t) get(sizeof(t))
static void *kmemdup(const void *p, size_t n, int f) { void *q = get(n); (void)f; return q ? memcpy(q, p, n) : NULL; }
static void kfree(const void *p) { if (p) { kept--; free((void *)p); } }
/* notifiers, the machine */
struct notifier_block { int (*notifier_call)(struct notifier_block *, unsigned long, void *); };
struct blocking { int x; }; static struct blocking adb_client_list;
#define blocking_notifier_chain_register(l, n) ((void)(l), (void)(n))
#define NOTIFY_DONE 0
enum { ADB_MSG_POWERDOWN, ADB_MSG_PRE_RESET, ADB_MSG_POST_RESET };
#define machine_is(x) 1
#define pmac_call_feature(...) 0
enum { PMAC_TYPE_COMET = 1, PMAC_TYPE_HOOPER, PMAC_TYPE_KANGA };
static void pmac_backlight_key_down(void) { say("backlight down\n"); }
static void pmac_backlight_key_up(void) { say("backlight up\n"); }
/* the input layer */
#define BUS_ADB 0x17
struct timer_list { int x; };
#define timer_delete_sync(t) ((void)(t))
struct input_id { u16 bustype, vendor, product, version; };
struct input_dev { const char *name, *phys; struct input_id id; unsigned long evbit[1], keybit[KEY_CNT / BITS + 1], relbit[1], ledbit[1], led[1]; void *keycode, *data;
	unsigned keycodemax, keycodesize; int (*event)(struct input_dev *, unsigned, unsigned, int); int rep[2]; struct timer_list timer; int number, wheels[REL_CNT], frames; };
static struct input_dev *devices[16]; static int refuses;
static struct input_dev *input_allocate_device(void) { return get(sizeof(struct input_dev)); }
#define input_free_device(d) kfree(d)
#define input_set_drvdata(d, p) ((d)->data = (p))
#define input_get_drvdata(d) ((d)->data)
static int input_register_device(struct input_dev *d)
{
	int i = 0; may_sleep("input_register_device");
	if (refuses) { refuses--; return -ENODEV; }
	while (devices[i]) i++;
	devices[i] = d; d->number = i;
	say("+ %d \"%s\" %s %04x:%04x:%04x:%04x ev %lx rel %lx\n", i, d->name, d->phys, d->id.bustype, d->id.vendor, d->id.product, d->id.version, d->evbit[0], d->relbit[0]);
	return 0;
}
static void input_unregister_device(struct input_dev *d) { may_sleep("input_unregister_device"); say("- %d\n", d->number); devices[d->number] = NULL; kfree(d); }
static void event(struct input_dev *d, int type, int code, int v)
{
	if (type == EV_REL ? !test_bit(code, d->relbit) : type == EV_KEY && !test_bit(code, d->keybit)) { printf("FAIL %s sends what it never said it would: %d %d\n", d->name, type, code); exit(1); }
	if (type == EV_REL) d->wheels[code] += v;
	say("%d %d %d %d\n", d->number, type, code, v);
}
#define input_report_key(d, c, v) event(d, EV_KEY, c, !!(v))
#define input_report_rel(d, c, v) event(d, EV_REL, c, v)
static void input_sync(struct input_dev *d) { d->frames++; say("%d sync\n", d->number); }
/* the bus: a keyboard at 2, a pad or mouse at 3, buttons at 7. Its registers, and every question and every byte written */
#define ADB_FLUSH(id) (0x01 | ((id) << 4))
#define ADB_WRITEREG(id, reg) (0x08 | (reg) | ((id) << 4))
#define ADB_READREG(id, reg) (0x0C | (reg) | ((id) << 4))
enum { ADB_KEYBOARD = 2, ADB_MOUSE = 3, ADB_MISC = 7 };
#define ADBREQ_REPLY 1
#define ADBREQ_SYNC 2
struct adb_request { int reply_len, complete; unsigned char reply[32]; };
struct adb_ids { int nids; unsigned char id[16]; };
static unsigned char one[8]; static int one_len, no_mouse, handler = 4, keyboard = 0xc4;
static int adb_request(struct adb_request *q, void (*done)(struct adb_request *), int flags, int n, ...)
{
	va_list a; int i, b, c = 0; (void)done;
	if (flags & ADBREQ_SYNC) may_sleep("a synchronous question to the bus");
	say("adb"); va_start(a, n); for (i = 0; i < n; i++) { b = va_arg(a, int) & 255; if (!i) c = b; say(" %02x", b); } va_end(a); say("\n");
	memset(q, 0, sizeof *q); q->complete = 1;
	if (c == ADB_READREG(3, 1) && one_len) { q->reply[0] = c; memcpy(q->reply + 1, one, one_len); q->reply_len = one_len + 1; }
	return 0;
}
static int adb_register(int id, int h, struct adb_ids *ids, void (*f)(unsigned char *, int, int)) { (void)h; (void)f; ids->nids = id != ADB_MOUSE || !no_mouse; ids->id[0] = id; return ids->nids; }
static int adb_try_handler_change(int id, int h) { return id != 3 || h == handler; }
static int adb_get_infos(int id, int *o, int *h) { *o = id; *h = id == 2 ? keyboard : id == 7 ? 0x1f : 1; return 1; }
static void adb_poll(void) { }
#include "driver.c"
