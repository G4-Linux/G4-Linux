#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The Mirrored Drive Doors' fan driver (kernel/patches/to-test/0017) against a pretend thermometer
# and fan controller: when a reading can't be believed the fan goes to full speed, never stays as it was.
#   scripts/tests/drive-doors-fan.sh THERM_WINDTUNNEL.C
set -u
src=$(readlink -f "$1") || exit 2; T=$(mktemp -d); trap 'rm -r "${T:?}"' EXIT
sed -e '/^#include/d' -e '/^module_/d' -e '/^MODULE_/d' "$src" > "$T/driver.c"
cat > "$T/t.c" <<'C'
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <sys/types.h>
typedef unsigned char u8;
#define __init
#define __exit
#define KERN_ERR
#define KERN_WARNING
#define KERN_INFO
#define KERN_DEBUG
#define ENODEV_ 1
#define EPROBE_DEFER 517
#define S_IRUGO 0444
#define PAGE_SIZE 4096
static int printk(const char *f, ...) { (void)f; return 0; }
struct mutex { int locked; };
#define mutex_init(m) ((m)->locked = 0)
#define mutex_lock(m) ((m)->locked++)
#define mutex_unlock(m) ((m)->locked--)
struct task_struct { int x; };
struct device_node { int x; };
struct device { struct device_node *of_node; };
struct device_attribute { int x; };
#define DEVICE_ATTR(n, m, s, t) struct device_attribute dev_attr_##n; static ssize_t (*use_##n)(struct device *, struct device_attribute *, char *) __attribute__((unused)) = s
static int device_create_file(struct device *d, struct device_attribute *a) { (void)d; (void)a; return 0; }
static void device_remove_file(struct device *d, struct device_attribute *a) { (void)d; (void)a; }
struct platform_device { struct device dev; };
struct i2c_adapter { const char *name; struct device dev; };
struct i2c_client { int addr; struct i2c_adapter *adapter; struct device dev; };
#define I2C_NAME_SIZE 20
#define I2C_CLIENT_END 0xfffe
#define I2C_FUNC_SMBUS_WORD_DATA 1
#define I2C_FUNC_SMBUS_WRITE_BYTE 2
struct i2c_board_info { char type[I2C_NAME_SIZE]; };
struct i2c_device_id { const char *name; unsigned long driver_data; };
struct of_device_id { const char *name, *compatible; };
struct i2c_driver { struct { const char *name; } driver; int (*probe)(struct i2c_client *); void (*remove)(struct i2c_client *); const struct i2c_device_id *id_table; };
struct platform_driver { struct { const char *name; const struct of_device_id *of_match_table; } driver; int (*probe)(struct platform_device *); void (*remove)(struct platform_device *); };
#define strscpy(a, b, n) snprintf(a, n, "%s", b)
#define msleep_interruptible(n) ((void)0)
/* the pretend chips */
static int thermo, thermo_fails, wedged, reg_ptr, fan_reg[256], thermo_reg[4], have_thermo;
static struct i2c_adapter bus = { "uni-n 0", { 0 } };
static struct i2c_client T_ = { 0x49, &bus, { 0 } }, F_ = { 0x2c, &bus, { 0 } };
static int i2c_master_send(struct i2c_client *c, const void *b, int n)
{
	const u8 *p = b;
	if (c == &F_ ? wedged : thermo_fails) return -EIO;
	reg_ptr = p[0];
	if (n == 2 && c == &F_) fan_reg[p[0]] = p[1];
	return n;
}
static int i2c_master_recv(struct i2c_client *c, void *b, int n)
{
	u8 *p = b; int v = c == &F_ ? fan_reg[reg_ptr] : reg_ptr ? thermo_reg[reg_ptr] : thermo;
	if (c == &F_ ? wedged : thermo_fails) return -EIO;
	if (n == 2) { p[0] = v >> 8; p[1] = v; } else p[0] = v;
	return n;
}
static int i2c_check_functionality(struct i2c_adapter *a, int f) { (void)a; (void)f; return 1; }
static struct i2c_device_id of_t = { "MAC,ds1775", 0 }, of_f = { "MAC,adm1030", 1 };
static const struct i2c_device_id *i2c_client_get_device_id(struct i2c_client *c) { return c == &F_ ? &of_f : &of_t; }
static struct task_struct task;
static struct task_struct *kthread_run(int (*f)(void *), void *d, const char *n) { (void)f; (void)d; (void)n; return &task; }
static int kthread_should_stop(void) { return 1; }
static void restore_now(void);
static void kthread_stop(struct task_struct *t) { (void)t; restore_now(); }
static struct i2c_driver *drv;
static int i2c_add_driver(struct i2c_driver *d) { drv = d; d->probe(&F_); if (have_thermo) d->probe(&T_); return 0; }
static void i2c_del_driver(struct i2c_driver *d) { if (have_thermo) d->remove(&T_); d->remove(&F_); }
static struct i2c_adapter *i2c_get_adapter(int n) { return n ? NULL : &bus; }
static void i2c_put_adapter(struct i2c_adapter *a) { (void)a; }
static struct i2c_client *i2c_new_scanned_device(struct i2c_adapter *a, struct i2c_board_info *i, const unsigned short *l, void *p) { (void)a; (void)i; (void)l; (void)p; return NULL; }
static struct device_node node;
static struct device_node *of_node_get(struct device_node *n) { return n; }
static void of_node_put(struct device_node *n) { (void)n; }
static struct device_node *of_find_compatible_node(struct device_node *f, void *t, const char *c) { (void)f; (void)t; (void)c; return &node; }
static struct device_node *of_find_node_by_name(struct device_node *f, const char *n) { (void)f; (void)n; return &node; }
static const u8 info3[4] = { 3 };
static const void *of_get_property(struct device_node *n, const char *p, int *l) { (void)n; (void)p; (void)l; return info3; }
static int of_machine_is_compatible(const char *m) { (void)m; return 1; }
static struct platform_device pdev;
static struct platform_device *of_platform_device_create(struct device_node *n, const char *b, struct device *p) { (void)n; (void)b; (void)p; return &pdev; }
static void of_platform_device_destroy(struct device *d, void *p) { (void)d; (void)p; }
static int probe_rc;
static int platform_driver_register(struct platform_driver *d) { probe_rc = d->probe(&pdev); return 0; }
static void platform_driver_unregister(struct platform_driver *d) { if (!probe_rc) d->remove(&pdev); }
#include "driver.c"
static void restore_now(void) { restore_regs(); }
static int bad;
static void is(const char *what, int ok) { printf("%s %s\n", ok ? "ok  " : "FAIL", what); bad |= !ok; }
static void mac(int temp, int described)      /* a Mac started with this reading */
{
	memset(&x, 0, sizeof x); memset(fan_reg, 0, sizeof fan_reg);
	fan_reg[0] = 0x91; fan_reg[1] = 0x7f; fan_reg[0x22] = 0x05; fan_reg[0x25] = 0x5f; fan_reg[0x3d] = 0x30; fan_reg[0x3e] = 0x41;
	thermo = temp; thermo_fails = wedged = 0; thermo_reg[2] = 75 << 8; thermo_reg[3] = 80 << 8;
	T_.dev.of_node = described ? &node : NULL;
	have_thermo = temp != -1;
	g4fan_init();
	if (x.running) setup_hardware();
}
static int full(void) { return !(fan_reg[0] & 0x80) && (fan_reg[0x22] & 0x0f) == 0x0f; }
static int automatic(void) { return fan_reg[0] == 0x95; }
static void polls(int n) { while (n--) poll_temp(); }
int main(void)
{
	mac(45 << 8, 0); polls(3);
	is("45 C: run by its temperature, slowest", x.running && automatic() && x.fan_level == 11);
	thermo = 62 << 8; polls(1);
	is("62 C: its fastest setting", automatic() && x.fan_level == 2);
	mac(18 << 8, 0); polls(3);
	is("a cold room, 18 C: the thermometer is used", x.running && automatic());
	mac(66 << 8, 0); polls(1);
	is("66 C as it loads: used, and the fan at its fastest setting", x.running && x.fan_level == 2);
	mac(45 << 8, 0); polls(1); thermo_fails = 1; polls(1);
	is("one failed reading: nothing changes", automatic());
	thermo_fails = 0; polls(1); thermo_fails = 1; polls(2);
	is("two more after a good one: nothing changes", automatic());
	polls(1);
	is("three in a row: full speed", full());
	thermo_fails = 0; polls(1);
	is("it reads again: run by its temperature again", automatic() && !x.full && x.fan_level == 11);
	thermo = 0; polls(3);
	is("it reads 0 C: full speed", full());
	mac(45 << 8, 0); thermo = 0xffff; polls(3);
	is("it reads all ones: full speed", full());
	mac(45 << 8, 0); polls(1); thermo_fails = wedged = 1; polls(3); wedged = 0; polls(1);
	is("the fan chip didn't answer either: tried again until it does", full());
	mac(0, 1); polls(3);
	is("described by Open Firmware and reading 0 C: full speed", x.running && full());
	mac(0, 0);
	is("not described, reading 0 C: not taken for one, full speed", !x.running && full() && !probe_rc);
	mac(-1, 0);
	is("no thermometer at all: full speed", !x.running && full() && !probe_rc);
	g4fan_exit();
	is("unloaded: the firmware's settings are back", fan_reg[0] == 0x91 && fan_reg[1] == 0x7f && fan_reg[0x22] == 0x05);
	mac(45 << 8, 0); polls(1); thermo_fails = 1; polls(3); g4fan_exit();
	is("unloaded from full speed: the same", fan_reg[0] == 0x91 && fan_reg[0x22] == 0x05 && fan_reg[0x25] == 0x5f);
	is("every lock let go of", x.lock.locked == 0);
	return bad;
}
C
gcc -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-const-variable -Wno-parentheses -o "$T/t" "$T/t.c" || exit 2
"$T/t"
