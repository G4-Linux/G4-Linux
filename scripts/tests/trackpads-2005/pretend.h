/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What the kernel's appletouch.c needs of the kernel, for replay.py: only its arithmetic is used, the rest does nothing. */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32;
#define BIT(n) (1u << (n))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define min(a, b) ((a) < (b) ? (a) : (b))
#define likely(x) (x)
#define unlikely(x) (x)
#define fallthrough __attribute__((fallthrough))
#define container_of(p, t, m) ((t *)((char *)(p) - offsetof(t, m)))
#define MODULE_AUTHOR(x)
#define MODULE_DESCRIPTION(x)
#define MODULE_LICENSE(x)
#define MODULE_PARM_DESC(a, b)
#define MODULE_DEVICE_TABLE(a, b)
#define module_param(a, b, c)
#define KERN_DEBUG
#define printk(...) ((void)0)
#define dev_err(...) ((void)0)
#define dev_info(...) ((void)0)
#define dev_warn(...) ((void)0)
#define dev_dbg(...) ((void)0)
#define GFP_KERNEL 0
#define GFP_ATOMIC 0
#define kmalloc(n, f) malloc(n)
#define kfree free
enum { EV_KEY = 1, EV_ABS = 3, ABS_X = 0, ABS_Y = 1, ABS_PRESSURE = 24, BTN_LEFT = 272, BTN_TOOL_FINGER = 325, BTN_TOUCH = 330, BTN_TOOL_DOUBLETAP = 333, BTN_TOOL_TRIPLETAP = 334 };
struct device { int x; }; struct work_struct { int x; };
struct usb_device_id { int match_flags, idVendor, idProduct, bInterfaceClass, bInterfaceProtocol; unsigned long driver_info; };
#define USB_DEVICE_ID_MATCH_DEVICE 0
#define USB_DEVICE_ID_MATCH_INT_CLASS 0
#define USB_DEVICE_ID_MATCH_INT_PROTOCOL 0
struct usb_device { struct device dev; }; struct usb_interface { struct device dev; };
struct urb { void *context; int status, actual_length; };
struct input_dev { int x; };
#define USB_DIR_IN 0
#define USB_DIR_OUT 0
#define USB_TYPE_CLASS 0
#define USB_RECIP_INTERFACE 0
#define usb_control_msg(...) 8
#define usb_rcvctrlpipe(...) 0
#define usb_sndctrlpipe(...) 0
#define usb_submit_urb(...) 0
#define schedule_work(w) ((void)(w))
#define input_set_abs_params(d, a, lo, hi, f, r) ((void)(d))
static int at[512];
#define input_report_key(d, k, v) ((void)(d), at[k] = !!(v))
#define input_report_abs(d, k, v) ((void)(d), at[k] = (v))
#define input_sync(d) ((void)(d))
