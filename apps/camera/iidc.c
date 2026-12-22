/* SPDX-License-Identifier: GPL-2.0-or-later */
/* FireWire cameras that follow the 1394 Trade Association's digital camera specification
 * (IIDC), the iSight among them, read straight through the kernel's /dev/fw* (as
 * libdc1394 does, without the library). The camera is a set of registers: it says which
 * pictures it can send, is told one, a channel and to begin; the picture then arrives as
 * isochronous packets, the first of each picture marked (sy = 1).
 *
 * Registers and packet headers are big-endian, whatever the processor. */
#include "camera.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/firewire-cdev.h>
#include <linux/firewire-constants.h>
#include <poll.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include "g4tr.h"

#define CSR 0xfffff0000000ull
/* A configuration ROM's keys (IEEE 1212): two bits of kind, six of what it is. */
#define K_UNIT_DIR 0xd1
#define K_SPECIFIER 0x12
#define K_DEPENDENT_DIR 0xd4
#define R_FORMATS 0x100
#define R_MODES 0x180
#define R_RATES 0x200
#define R_RATE 0x600
#define R_MODE 0x604
#define R_FORMAT 0x608
#define R_CHANNEL 0x60c
#define R_POWER 0x610
#define R_GO 0x614

/* Format 0's modes that are read here, in the specification's order. */
static const struct { int mode, w, h; Pix pix; int bits; } modes[] = {
	{1, 320, 240, PIX_UYVY, 16}, {2, 640, 480, PIX_YUV411, 12}, {3, 640, 480, PIX_UYVY, 16},
	{4, 640, 480, PIX_RGB24, 24}, {5, 640, 480, PIX_GREY, 8},
};

#define BLOCK 64                /* packets between the kernel's words to us: 8 ms */
#define BLOCKS 16               /* ...and what it can keep while a picture is worked on: 128 ms */

typedef struct {
	Source s;
	guint64 regs;
	guint32 generation, iso, resource;
	gboolean running;
	guint8 *ring;
	gsize ring_len;
	int packet;                     /* a packet's bytes */
	int block;                      /* the next to come */
	guint8 *pic[2];                 /* one being put together, one whole */
	gsize need, have;
	int into;
	gboolean seen, whole;           /* a start was seen; the other one is a picture */
	guint64 ask;
} Iidc;

/* An event as read(2) gives it: a union, with room for a block's packet headers. */
typedef union {
	struct fw_cdev_event_common common;
	struct fw_cdev_event_bus_reset reset;
	struct fw_cdev_event_response response;
	struct fw_cdev_event_iso_interrupt iso;
	struct fw_cdev_event_iso_resource resource;
	guint8 room[sizeof(struct fw_cdev_event_iso_interrupt) + 4 * BLOCK * BLOCKS];
} Event;

static gboolean packets(Iidc *c, const struct fw_cdev_event_iso_interrupt *iso);

/* Waits for the answer closure is about (or an event of that type), keeping up with bus resets and
 * with the picture: packets that come meanwhile aren't dropped, or all after them would be read
 * one block out. */
static gboolean wait_event(Iidc *c, guint32 type, guint64 closure, Event *e, int ms)
{
	gint64 until = g_get_monotonic_time() + ms * 1000;
	for (;;) {
		int left = (int)((until - g_get_monotonic_time()) / 1000);
		struct pollfd p = {c->s.fd, POLLIN, 0};
		if (left <= 0 || poll(&p, 1, left) <= 0)
			return FALSE;
		ssize_t n = read(c->s.fd, e, sizeof *e);
		if (n < (ssize_t)sizeof e->common)
			return FALSE;
		if (e->common.type == FW_CDEV_EVENT_BUS_RESET)
			c->generation = e->reset.generation;
		else if (e->common.type == FW_CDEV_EVENT_ISO_INTERRUPT && !packets(c, &e->iso))
			return FALSE;
		else if (e->common.type == type && e->common.closure == closure)
			return TRUE;
	}
}

static gboolean reg(Iidc *c, guint32 at, guint32 *value, gboolean write)
{
	for (int try = 0; try < 4; try++) {
		guint32 be = GUINT32_TO_BE(*value);
		struct fw_cdev_send_request r = {
			.tcode = write ? TCODE_WRITE_QUADLET_REQUEST : TCODE_READ_QUADLET_REQUEST, .length = 4,
			.offset = c->regs + at, .closure = ++c->ask, .data = write ? (guint64)(gsize)&be : 0,
			.generation = c->generation,
		};
		Event e;
		if (ioctl(c->s.fd, FW_CDEV_IOC_SEND_REQUEST, &r) < 0 ||
		    !wait_event(c, FW_CDEV_EVENT_RESPONSE, c->ask, &e, 500))
			return FALSE;
		if (e.response.rcode == RCODE_COMPLETE) {
			if (!write && e.response.length >= 4) {
				memcpy(&be, e.response.data, 4);
				*value = GUINT32_FROM_BE(be);
			}
			return write || e.response.length >= 4;
		}
		g_usleep(20000);        /* (busy, or the bus was reset meanwhile) */
	}
	return FALSE;
}

static gboolean get(Iidc *c, guint32 at, guint32 *v) { *v = 0; return reg(c, at, v, FALSE); }
static gboolean set(Iidc *c, guint32 at, guint32 v) { return reg(c, at, &v, TRUE); }

/* Where the camera's registers are, from its configuration ROM (0: it isn't an IIDC camera). */
static guint64 find_regs(const guint32 *rom, guint n)
{
	if (n < 6)
		return 0;
	guint root = 1 + (rom[0] >> 24);
	if (root >= n)
		return 0;
	for (guint i = root + 1; i <= root + (rom[root] >> 16) && i < n; i++) {
		if (rom[i] >> 24 != K_UNIT_DIR)
			continue;
		guint unit = i + (rom[i] & 0xffffff);
		if (unit >= n)
			continue;
		gboolean cam = FALSE;
		guint dep = 0;
		for (guint k = unit + 1; k <= unit + (rom[unit] >> 16) && k < n; k++) {
			if (rom[k] == ((guint32)K_SPECIFIER << 24 | 0x00a02d))
				cam = TRUE;
			if (rom[k] >> 24 == K_DEPENDENT_DIR)
				dep = k + (rom[k] & 0xffffff);
		}
		if (!cam || !dep || dep >= n)
			continue;
		for (guint k = dep + 1; k <= dep + (rom[dep] >> 16) && k < n; k++)
			if (rom[k] >> 24 == 0x40)       /* command_regs_base, in quadlets */
				return CSR + 4ull * (rom[k] & 0xffffff);
	}
	return 0;
}

static gboolean queue(Iidc *c, int block)
{
	guint32 p[BLOCK];
	for (int i = 0; i < BLOCK; i++)
		p[i] = FW_CDEV_ISO_PAYLOAD_LENGTH((guint32)c->packet) | FW_CDEV_ISO_HEADER_LENGTH(4u) |
		       (i == BLOCK - 1 ? FW_CDEV_ISO_INTERRUPT : 0);
	struct fw_cdev_queue_iso q = {
		.packets = (guint64)(gsize)p, .size = sizeof p, .handle = c->iso,
		.data = (guint64)(gsize)(c->ring + (gsize)block * BLOCK * c->packet),
	};
	return ioctl(c->s.fd, FW_CDEV_IOC_QUEUE_ISO, &q) >= 0 && q.size == 0;
}

/* One packet: len bytes, sy its mark. A picture that lost packets is left out. */
static void packet(Iidc *c, const guint8 *data, gsize len, int sy)
{
	if (!len)
		return;                 /* (between pictures the camera sends empty ones) */
	if (sy) {
		c->seen = TRUE;
		c->have = 0;
	}
	if (!c->seen || len != (gsize)c->packet)
		return;
	if (c->have + len > c->need) {
		c->seen = FALSE;
		return;
	}
	memcpy(c->pic[c->into] + c->have, data, len);
	c->have += len;
	if (c->have == c->need) {
		c->into ^= 1;
		c->whole = TRUE;
		c->seen = FALSE;
	}
}

/* The kernel's word that blocks are full (it comes at each one's end): read, and given back. */
static gboolean packets(Iidc *c, const struct fw_cdev_event_iso_interrupt *iso)
{
	guint count = MIN(iso->header_length / 4, BLOCK * BLOCKS);
	for (guint i = 0; i < count; i += BLOCK) {
		for (guint k = 0; k < BLOCK && i + k < count; k++) {
			guint32 h = GUINT32_FROM_BE(iso->header[i + k]);
			gsize got = MIN((gsize)(h >> 16), (gsize)c->packet);
			packet(c, c->ring + (gsize)(c->block * BLOCK + k) * c->packet, got, h & 15);
		}
		if (!queue(c, c->block))
			return FALSE;
		c->block = (c->block + 1) % BLOCKS;
	}
	return TRUE;
}

static int iidc_frame(Source *s, const guint8 **data, gsize *len)
{
	Iidc *c = (Iidc *)s;
	for (;;) {
		struct pollfd p = {s->fd, POLLIN, 0};
		if (poll(&p, 1, 0) <= 0)
			break;
		Event e;
		ssize_t n = read(s->fd, &e, sizeof e);
		if (n < (ssize_t)sizeof e.common) {
			if (n >= 0)
				errno = ENODEV;
			return -1;
		}
		if (e.common.type == FW_CDEV_EVENT_BUS_RESET)
			c->generation = e.reset.generation;
		if (e.common.type == FW_CDEV_EVENT_ISO_INTERRUPT && !packets(c, &e.iso))
			return -1;
	}
	if (!c->whole)
		return 0;
	c->whole = FALSE;
	*data = c->pic[c->into ^ 1];
	*len = c->need;
	return 1;
}

static void iidc_done(Source *s) { (void)s; }

static void iidc_close(Source *s)
{
	Iidc *c = (Iidc *)s;
	if (c->running) {
		struct fw_cdev_stop_iso st = {c->iso};
		set(c, R_GO, 0);
		ioctl(s->fd, FW_CDEV_IOC_STOP_ISO, &st);
	}
	if (c->ring)
		munmap(c->ring, c->ring_len);
	close(s->fd);                   /* (which gives the bus its channel back) */
	g_free(c->pic[0]);
	g_free(c->pic[1]);
	g_free(c);
}

static gboolean start(Iidc *c, const Shape *s, int mode, int rate)
{
	c->s.shape = *s;
	c->need = pix_bytes(s->pix, s->stride, s->w, s->h);
	/* A picture is 240 packets at 30 a second, 480 at 15, 960 at 7.5. */
	c->packet = (int)(c->need / (240u << (4 - rate)));
	c->ring_len = (gsize)c->packet * BLOCK * BLOCKS;
	int speed = ioctl(c->s.fd, FW_CDEV_IOC_GET_SPEED);
	speed = CLAMP(speed, SCODE_100, SCODE_400);
	if (c->packet > 1024 << speed)
		return FALSE;
	set(c, R_POWER, 0x80000000u);    /* (one without the switch says no, and is on) */
	if (!set(c, R_GO, 0) || !set(c, R_RATE, (guint32)rate << 29) || !set(c, R_MODE, (guint32)mode << 29) ||
	    !set(c, R_FORMAT, 0))
		return FALSE;
	struct fw_cdev_allocate_iso_resource r = {
		.closure = ++c->ask, .channels = ~0ull,
		.bandwidth = (guint32)((c->packet / 4 + 3) * (16 >> speed)),
	};
	Event e;
	if (ioctl(c->s.fd, FW_CDEV_IOC_ALLOCATE_ISO_RESOURCE, &r) < 0 ||
	    !wait_event(c, FW_CDEV_EVENT_ISO_RESOURCE_ALLOCATED, c->ask, &e, 1000) || e.resource.channel < 0) {
		errno = EBUSY;
		return FALSE;
	}
	guint32 channel = (guint32)e.resource.channel;
	struct fw_cdev_create_iso_context k = {
		.type = FW_CDEV_ISO_CONTEXT_RECEIVE, .header_size = 4, .channel = channel, .speed = (guint32)speed,
	};
	if (ioctl(c->s.fd, FW_CDEV_IOC_CREATE_ISO_CONTEXT, &k) < 0)
		return FALSE;
	c->iso = k.handle;
	c->ring = mmap(NULL, c->ring_len, PROT_READ | PROT_WRITE, MAP_SHARED, c->s.fd, 0);
	if (c->ring == MAP_FAILED) {
		c->ring = NULL;
		return FALSE;
	}
	c->pic[0] = g_try_malloc(c->need);
	c->pic[1] = g_try_malloc(c->need);
	if (!c->pic[0] || !c->pic[1])
		return FALSE;
	for (int i = 0; i < BLOCKS; i++)
		if (!queue(c, i))
			return FALSE;
	struct fw_cdev_start_iso st = {.cycle = -1, .sync = 0, .tags = FW_CDEV_ISO_CONTEXT_MATCH_ALL_TAGS, .handle = c->iso};
	if (ioctl(c->s.fd, FW_CDEV_IOC_START_ISO, &st) < 0)
		return FALSE;
	c->running = TRUE;
	return set(c, R_CHANNEL, channel << 28 | (guint32)speed << 24) && set(c, R_GO, 0x80000000u);
}

Source *iidc_open(const char *path, int w, int h, GError **error)
{
	Iidc *c = g_new0(Iidc, 1);
	c->s.frame = iidc_frame;
	c->s.done = iidc_done;
	c->s.close = iidc_close;
	c->s.fd = open(path, O_RDWR | O_CLOEXEC);
	const char *why = cam_silent();
	int code = G_IO_ERROR_FAILED;
	if (c->s.fd < 0) {
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				    errno == EACCES ? _("This account isn’t allowed to use the camera.") : why);
		g_free(c);
		return NULL;
	}
	guint32 rom[256] = {0};
	struct fw_cdev_event_bus_reset now = {0};
	struct fw_cdev_get_info info = {
		.version = 5, .rom_length = sizeof rom, .rom = (guint64)(gsize)rom, .bus_reset = (guint64)(gsize)&now,
	};
	if (ioctl(c->s.fd, FW_CDEV_IOC_GET_INFO, &info) >= 0) {
		c->generation = now.generation;
		c->regs = find_regs(rom, MIN(info.rom_length / 4, G_N_ELEMENTS(rom)));
	}
	guint32 have = 0, has_modes = 0;
	if (c->regs && get(c, R_FORMATS, &have) && have >> 31 && get(c, R_MODES, &has_modes)) {
		Shape best = {0};
		int mode = -1, rate = 0;
		for (gsize i = 0; i < G_N_ELEMENTS(modes); i++) {
			guint32 rates;
			if (!(has_modes << modes[i].mode >> 31) || !get(c, R_RATES + 4 * modes[i].mode, &rates))
				continue;
			for (int r = 2; r <= 4; r++) {          /* 7.5, 15 and 30 a second */
				if (!(rates << r >> 31))
					continue;
				Shape s = {modes[i].pix, modes[i].w, modes[i].h, modes[i].w * modes[i].bits / 8, 30.0 / (1 << (4 - r))};
				if (mode < 0 || shape_score(&s, w, h) > shape_score(&best, w, h)) {
					best = s;
					mode = modes[i].mode;
					rate = r;
				}
			}
		}
		if (mode < 0)
			why = _("Camera can’t read the kind of picture this camera sends.");
		else if (start(c, &best, mode, rate))
			return &c->s;
		else if (errno == EBUSY) {
			why = _("Another program is using the camera, or FireWire has no room left for its picture.");
			code = G_IO_ERROR_BUSY;
		} else
			why = _("The camera didn’t start.");
	}
	iidc_close(&c->s);
	g_set_error_literal(error, G_IO_ERROR, code, why);
	return NULL;
}

/* The kernel lists each FireWire device's units: a camera's is 0x00a02d:0x00010x. */
void iidc_list(GPtrArray *cams)
{
	const char *base = "/sys/bus/firewire/devices";
	GDir *d = g_dir_open(base, 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d))) {
		if (!g_str_has_prefix(n, "fw") || strchr(n, '.'))
			continue;
		g_autofree char *uf = g_build_filename(base, n, "units", NULL), *mf = g_build_filename(base, n, "model_name", NULL);
		g_autofree char *units = NULL, *model = NULL;
		if (!g_file_get_contents(uf, &units, NULL, NULL) || !strstr(units, "0x00a02d:0x00010"))
			continue;
		g_autofree char *id = g_strdup_printf("iidc:/dev/%s", n);
		if (g_file_get_contents(mf, &model, NULL, NULL))
			g_strstrip(model);
		g_ptr_array_add(cams, cam_new(id, model && *model ? model : _("FireWire Camera")));
	}
	if (d)
		g_dir_close(d);
}
