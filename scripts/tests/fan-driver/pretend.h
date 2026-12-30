/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A pretend kernel and a pretend ADT7460/ADT7467 around the fan driver itself (driver.c): for run.sh and model.py.
 * Whoever includes it says what happens as time goes by. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <errno.h>
#include <sys/types.h>
#include <arpa/inet.h>
typedef unsigned char u8; typedef unsigned short u16; typedef unsigned int __be32;
#define __init
#define __exit
#define KERN_WARNING "<4>"
#define KERN_INFO "<6>"
#define KERN_DEBUG "<7>"
#define S_IRUGO 0444
#define S_IWUSR 0200
#define S_IRUSR 0400
#define S_IRGRP 0040
#define S_IROTH 0004
static int warned, readagain;
#define printk(...) do { char l_[400]; snprintf(l_, sizeof l_, __VA_ARGS__); warned += !strncmp(l_, "<4>", 3); readagain += !!strstr(l_, "read again"); } while (0)
#define dev_err(d, ...) printk(__VA_ARGS__)
static int depth, deepest;       /* of locks held */
struct mutex { int x; };
#define mutex_init(m) ((m)->x = 1)
#define mutex_lock(m) do { if (!(m)->x) abort(); if (++depth > deepest) deepest = depth; } while (0)
#define mutex_unlock(m) (depth--)
struct task_struct { int x; };
struct device_node { int x; };
struct device { struct device_node *of_node; void *data; };
struct device_attribute { int x; };
#define DEVICE_ATTR(n, m, s, t) struct device_attribute dev_attr_##n; static ssize_t (*use_##n)(struct device *, struct device_attribute *, char *) __attribute__((unused)) = s
#define dev_get_drvdata(d) ((d)->data)
#define dev_set_drvdata(d, v) ((d)->data = (v))
static int device_create_file(struct device *d, struct device_attribute *a) { (void)d; (void)a; return 0; }
static void device_remove_file(struct device *d, struct device_attribute *a) { (void)d; (void)a; }
struct platform_device { struct device dev; };
struct i2c_client { int addr; struct device dev; void *data; };
struct i2c_device_id { const char *name; unsigned long driver_data; };
struct i2c_driver { struct { const char *name; } driver; int (*probe)(struct i2c_client *); void (*remove)(struct i2c_client *); const struct i2c_device_id *id_table; };
#define i2c_set_clientdata(c, d) ((c)->data = (d))
#define i2c_get_clientdata(c) ((c)->data)
#define kzalloc_obj(t) calloc(1, sizeof(t))
#define kfree free
#define simple_strtol strtol
static void time_goes_by(int ms);
#define msleep_interruptible(n) time_goes_by(n)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define max3(a, b, c) max(max(a, b), c)
#define clamp(v, l, h) min(max(v, l), h)
static int slept;
#define try_to_freeze() (slept ? (slept = 0, 1) : 0)
#define set_freezable() ((void)0)
#define ERR_PTR(e) ((void *)(long)(e))
#define request_module(n) ((void)0)
#define be32_to_cpup(p) ntohl(*(p))
#define MODULE_AUTHOR(x) struct none
#define MODULE_DESCRIPTION(x) struct none
#define MODULE_LICENSE(x) struct none
#define MODULE_PARM_DESC(n, x) struct none
#define MODULE_DEVICE_TABLE(b, t) struct none
#define module_param(n, t, m) struct none
#define module_init(f) struct none
#define module_exit(f) struct none
static struct device_node node;
static const unsigned char version1[4] = { 0, 0, 0, 1 };
static const void *of_get_property(struct device_node *n, const char *p, int *l) { (void)n; (void)l; return strstr(p, "version") ? (const void *)version1 : (const void *)"BACKSIDE\0CPU TOPSIDE\0GPU ON DIE"; }
static int of_property_present(struct device_node *n, const char *p) { (void)n; (void)p; return 1; }
/* the pretend chip: its registers, the one number it remembers, and what goes wrong */
static int reg[256], ptr, wrong_reg, wrong_n, wrong_as, dead, meddle, meddling, sent;
static void somebody_reads_the_fan(void);
static int i2c_master_send(struct i2c_client *c, const void *b, int n)
{
	const u8 *p = b;
	(void)c; sent++;
	if (dead) return -ENXIO;
	ptr = p[0];
	if (n == 2) reg[p[0]] = p[1];
	else if (meddle && !meddling && !depth) { meddling = 1; somebody_reads_the_fan(); meddling = 0; }
	return n;
}
static int i2c_master_recv(struct i2c_client *c, void *b, int n)
{
	(void)c;
	if (dead) return -ENXIO;
	if (ptr == wrong_reg && wrong_n) { wrong_n--; if (wrong_as < 0) return wrong_as; *(u8 *)b = wrong_as; return n; }
	*(u8 *)b = reg[ptr];
	return n;
}
static int type;
static const struct i2c_device_id ids[2] = { { "MAC,adt7460", 0 }, { "MAC,adt7467", 1 } };
static const struct i2c_device_id *i2c_client_get_device_id(struct i2c_client *c) { (void)c; return &ids[type]; }
static struct task_struct task;
static struct task_struct *kthread_run(int (*f)(void *), void *d, const char *n) { (void)f; (void)d; (void)n; return &task; }
static int looks_left;
static int kthread_should_stop(void) { return looks_left-- <= 0; }
static void kthread_stop(struct task_struct *t) { (void)t; }
static int i2c_add_driver(struct i2c_driver *d) { (void)d; return 0; }
static void i2c_del_driver(struct i2c_driver *d) { (void)d; }
static struct platform_device pdev;
static int powerbook68; static int of_machine_is_compatible(const char *m) { return powerbook68 && !strcmp(m, "PowerBook6,8"); }
static struct platform_device *of_platform_device_create(struct device_node *n, const char *b, struct device *p) { (void)n; (void)b; (void)p; return &pdev; }
static void of_device_unregister(struct platform_device *d) { (void)d; }
#include "driver.c"
