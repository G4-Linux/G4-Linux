/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A stand-in for the kernel, preloaded into tests/check: /dev/video77 is a Video4Linux webcam
 * and /dev/fw77 a FireWire camera (IIDC), as far as Camera's code can tell. It checks what
 * it's asked as the kernel would. It says nothing about real cameras.
 *   FAKECAM_TIGHT=1   USB has no room for anything over 320 by 240
 *   FAKECAM_GONE=N    unplugged after N pictures
 *   FAKECAM_LOSE=1    a FireWire packet lost now and then
 *   FAKECAM_LATE=1    the FireWire camera is sending before it has answered that it will
 *   FAKECAM_STUCK=MS  the webcam takes that long over each picture's size, and refuses it */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/firewire-cdev.h>
#include <linux/firewire-constants.h>
#include <linux/videodev2.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <unistd.h>

static int vfd = -1, ffd = -1;
static int (*r_open)(const char *, int, ...);
static int (*r_ioctl)(int, unsigned long, ...);
static ssize_t (*r_read)(int, void *, size_t);
static void *(*r_mmap)(void *, size_t, int, int, int, off_t);
static int (*r_munmap)(void *, size_t);
static int (*r_close)(int);
static void *(*r_mmap64)(void *, size_t, int, int, int, off64_t);

/* (as this is loaded, or before: another library may open a file while it's being set up, and the sanitizer does) */
__attribute__((constructor)) static void init(void)
{
	r_open = dlsym(RTLD_NEXT, "open");
	r_ioctl = dlsym(RTLD_NEXT, "ioctl");
	r_read = dlsym(RTLD_NEXT, "read");
	r_mmap = dlsym(RTLD_NEXT, "mmap");
	r_mmap64 = dlsym(RTLD_NEXT, "mmap64");
	r_munmap = dlsym(RTLD_NEXT, "munmap");
	r_close = dlsym(RTLD_NEXT, "close");
}

#define REAL(f) (r_##f ? r_##f : (init(), r_##f))

static int env(const char *n) { const char *v = getenv(n); return v ? atoi(v) : 0; }
static void wrong(const char *what) { fprintf(stderr, "fakecam: WRONG: %s\n", what); setenv("FAKECAM_WRONG", what, 1); }

/* ---- Video4Linux ---- */

static struct { int w, h, on, queued[8], nq, n, pics; unsigned fmt; unsigned char *mem[8]; size_t len; } v;

static int vioctl(unsigned long req, void *a)
{
	switch (req) {
	case VIDIOC_QUERYCAP: {
		struct v4l2_capability *c = a;
		memset(c, 0, sizeof *c);
		strcpy((char *)c->card, "Fake Webcam: Fake Webcam");
		c->device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
		c->capabilities = c->device_caps | V4L2_CAP_DEVICE_CAPS;
		return 0;
	}
	case VIDIOC_ENUM_FMT: {
		struct v4l2_fmtdesc *d = a;
		static const unsigned f[] = {V4L2_PIX_FMT_PAC207, V4L2_PIX_FMT_MJPEG, V4L2_PIX_FMT_YUYV};
		if (d->index >= 3) break;
		d->flags = 0;
		d->pixelformat = f[d->index];
		return 0;
	}
	case VIDIOC_ENUM_FRAMESIZES: {
		struct v4l2_frmsizeenum *z = a;
		static const int s[][2] = {{1280, 720}, {640, 480}, {320, 240}};
		if (z->pixel_format == V4L2_PIX_FMT_PAC207) wrong("sizes of a format it can't read");
		if (z->index >= 3) break;
		z->type = V4L2_FRMSIZE_TYPE_DISCRETE;
		z->discrete.width = s[z->index][0];
		z->discrete.height = s[z->index][1];
		return 0;
	}
	case VIDIOC_ENUM_FRAMEINTERVALS: {
		struct v4l2_frmivalenum *f = a;
		if (f->index >= 2) break;
		f->type = V4L2_FRMIVAL_TYPE_DISCRETE;
		f->discrete = (struct v4l2_fract){1, f->index ? 15 : 30};
		return 0;
	}
	case VIDIOC_S_FMT: {
		struct v4l2_format *f = a;
		if (env("FAKECAM_STUCK")) { usleep(env("FAKECAM_STUCK") * 1000); errno = EIO; return -1; }
		if (v.on || v.n) { errno = EBUSY; return -1; }
		v.w = f->fmt.pix.width;
		v.h = f->fmt.pix.height;
		v.fmt = f->fmt.pix.pixelformat;
		f->fmt.pix.bytesperline = v.fmt == V4L2_PIX_FMT_YUYV ? v.w * 2 + 32 : 0;        /* (padded rows) */
		f->fmt.pix.sizeimage = v.len = (size_t)(v.w * 2 + 32) * v.h;
		return 0;
	}
	case VIDIOC_S_PARM: return 0;
	case VIDIOC_REQBUFS: {
		struct v4l2_requestbuffers *r = a;
		if (v.on && !r->count) wrong("buffers freed while it runs");
		for (int i = 0; i < v.n; i++) { free(v.mem[i]); v.mem[i] = NULL; }
		if (r->count > 3) r->count = 3;         /* (fewer than asked) */
		v.n = r->count;
		v.nq = 0;
		for (int i = 0; i < v.n; i++) v.mem[i] = aligned_alloc(4096, (v.len + 4095) & ~4095ul);
		return 0;
	}
	case VIDIOC_QUERYBUF: {
		struct v4l2_buffer *b = a;
		if ((int)b->index >= v.n) break;
		b->length = v.len;
		b->m.offset = b->index << 20;
		return 0;
	}
	case VIDIOC_QBUF: {
		struct v4l2_buffer *b = a;
		if ((int)b->index >= v.n || v.nq >= v.n) { wrong("a buffer given back twice"); break; }
		v.queued[v.nq++] = b->index;
		return 0;
	}
	case VIDIOC_STREAMON:
		if (env("FAKECAM_TIGHT") && v.w > 320) { errno = ENOSPC; return -1; }
		v.on = 1;
		return 0;
	case VIDIOC_STREAMOFF: v.on = 0; v.nq = 0; return 0;
	case VIDIOC_DQBUF: {
		struct v4l2_buffer *b = a;
		uint64_t t;
		if (env("FAKECAM_GONE") && v.pics >= env("FAKECAM_GONE")) { errno = ENODEV; return -1; }
		if (!v.nq) { errno = EAGAIN; return -1; }
		if (REAL(read)(vfd, &t, 8) != 8) { errno = EAGAIN; return -1; }
		b->index = v.queued[0];
		memmove(v.queued, v.queued + 1, sizeof(int) * --v.nq);
		b->flags = ++v.pics % 5 ? 0 : V4L2_BUF_FLAG_ERROR;      /* (every fifth is damaged) */
		b->bytesused = v.len;
		unsigned char *p = v.mem[b->index];
		for (int y = 0; y < v.h; y++)
			for (int x = 0; x < v.w; x++) {                 /* left half red, right half blue; the top tenth green */
				unsigned char *q = p + y * (v.w * 2 + 32) + x * 2;
				int top = y < v.h / 10;
				q[0] = top ? 145 : x < v.w / 2 ? 81 : 41;
				q[1] = x & 1 ? (top ? 34 : x < v.w / 2 ? 240 : 110) : (top ? 54 : x < v.w / 2 ? 90 : 240);
			}
		return 0;
	}
	}
	errno = EINVAL;
	return -1;
}

/* ---- FireWire: a camera of registers, and its packets ---- */

typedef struct Ev { struct Ev *next; size_t len; unsigned char d[]; } Ev;
static struct {
	pthread_mutex_t lock;
	Ev *first, **last;
	uint32_t reg[0x200], packet;
	unsigned char *ring;
	size_t ring_len;
	struct { size_t at; uint32_t size, n; } q[64];
	int nq, go, iso, stop, reads;
	pthread_t thread;
	uint64_t ask;
} f = {.lock = PTHREAD_MUTEX_INITIALIZER};

static void say(const void *d, size_t n, const void *more, size_t m)
{
	Ev *e = calloc(1, sizeof *e + n + m);
	uint64_t one = 1;
	e->len = n + m;
	memcpy(e->d, d, n);
	memcpy(e->d + n, more, m);
	pthread_mutex_lock(&f.lock);
	*f.last = e;
	f.last = &e->next;
	pthread_mutex_unlock(&f.lock);
	if (write(ffd, &one, 8) != 8) wrong("eventfd");
}

static void picture(unsigned char *p)           /* 640x480 4:1:1: the same picture */
{
	for (int y = 0; y < 480; y++)
		for (int x = 0; x < 640; x += 4, p += 6) {
			int l = x < 320, top = y < 48;
			p[0] = top ? 54 : l ? 90 : 240; p[3] = top ? 34 : l ? 240 : 110;
			p[1] = p[2] = p[4] = p[5] = top ? 145 : l ? 81 : 41;
		}
}

static void *isoc(void *u)
{
	(void)u;
	size_t need = 640 * 480 * 3 / 2, at = need;
	unsigned char *pic = malloc(need);
	int cycle = 0, sent = 0;
	picture(pic);
	while (!f.stop) {
		usleep(4000);           /* (twice real time) */
		pthread_mutex_lock(&f.lock);
		if (!f.go || !f.iso || !f.nq) { pthread_mutex_unlock(&f.lock); continue; }
		size_t base = f.q[0].at; uint32_t size = f.q[0].size, n = f.q[0].n;
		memmove(f.q, f.q + 1, sizeof f.q[0] * --f.nq);
		pthread_mutex_unlock(&f.lock);
		struct fw_cdev_event_iso_interrupt e = {.type = FW_CDEV_EVENT_ISO_INTERRUPT, .header_length = n * 4};
		uint32_t h[64];
		for (uint32_t i = 0; i < n; i++, cycle++) {
			if (cycle % 267 == 0) at = 0;
			uint32_t len = at < need ? size : 0, sy = at == 0 && len;
			if (len) { memcpy(f.ring + base + i * size, pic + at, len); at += len; }
			if (env("FAKECAM_LOSE") && ++sent % 700 == 0) len = 0;
			h[i] = htonl(len << 16 | 1u << 14 | 5u << 8 | 0xau << 4 | sy);
		}
		say(&e, offsetof(struct fw_cdev_event_iso_interrupt, header), h, n * 4);
	}
	free(pic);
	return NULL;
}

static int fioctl(unsigned long req, void *a)
{
	switch (req) {
	case FW_CDEV_IOC_GET_INFO: {
		struct fw_cdev_get_info *i = a;
		/* bus block of 4; root: vendor, unit 1 (another kind), unit 2 (the camera) -> its own directory */
		static const uint32_t rom[] = {
			0x04040000, 0x31333934, 0, 0, 0,
			0x00030000, 0x03000a27, 0xd1000002, 0xd1000004,
			0x00020000, 0x12000a27, 0x13000010,
			0x00030000, 0x1200a02d, 0x13000102, 0xd4000001,
			0x00010000, 0x403c0000,
		};
		if (i->rom) memcpy((void *)(uintptr_t)i->rom, rom, i->rom_length < sizeof rom ? i->rom_length : sizeof rom);
		i->rom_length = sizeof rom;
		if (i->bus_reset) {
			struct fw_cdev_event_bus_reset *b = (void *)(uintptr_t)i->bus_reset;
			b->type = FW_CDEV_EVENT_BUS_RESET;
			b->generation = 7;
		}
		return 0;
	}
	case FW_CDEV_IOC_GET_SPEED: return SCODE_400;
	case FW_CDEV_IOC_SEND_REQUEST: {
		struct fw_cdev_send_request *r = a;
		struct fw_cdev_event_response e = {.closure = r->closure, .type = FW_CDEV_EVENT_RESPONSE, .rcode = RCODE_COMPLETE};
		uint64_t base = 0xfffff0000000ull + 4 * 0x3c0000ull;
		uint32_t reg = (uint32_t)(r->offset - base), be = 0;
		if (r->generation != 7) e.rcode = RCODE_GENERATION;
		else if (r->offset < base || reg >= 0x800 || r->length != 4) { wrong("an address outside the camera"); e.rcode = RCODE_ADDRESS_ERROR; }
		else if (++f.reads % 6 == 0) e.rcode = RCODE_BUSY;
		else if (r->tcode == TCODE_WRITE_QUADLET_REQUEST) {
			memcpy(&be, (void *)(uintptr_t)r->data, 4);
			f.reg[reg / 4] = ntohl(be);
			if (reg == 0x614) {
				if (ntohl(be) >> 31 && (f.reg[0x604 / 4] >> 29 != 2 || f.reg[0x600 / 4] >> 29 != 4 || f.reg[0x60c / 4] != 0x52000000))
					wrong("started without its mode, rate and channel");
				f.go = ntohl(be) >> 31;
				if (f.go && env("FAKECAM_LATE")) usleep(50000);
			}
		} else {
			uint32_t x = reg == 0x100 ? 0x80000000 : reg == 0x180 ? 0x60000000 : reg == 0x204 || reg == 0x208 ? 0x38000000 : f.reg[reg / 4];
			be = htonl(x);
			e.length = 4;
		}
		say(&e, offsetof(struct fw_cdev_event_response, data), &be, e.length);
		return 0;
	}
	case FW_CDEV_IOC_ALLOCATE_ISO_RESOURCE: {
		struct fw_cdev_allocate_iso_resource *r = a;
		struct fw_cdev_event_iso_resource e = {.closure = r->closure, .type = FW_CDEV_EVENT_ISO_RESOURCE_ALLOCATED, .channel = 5, .bandwidth = (int)r->bandwidth};
		if (r->bandwidth < 1920 || r->bandwidth > 4915) wrong("bandwidth");
		say(&e, sizeof e, NULL, 0);
		return 0;
	}
	case FW_CDEV_IOC_CREATE_ISO_CONTEXT: {
		struct fw_cdev_create_iso_context *c = a;
		if (c->channel != 5 || c->header_size != 4 || c->type != FW_CDEV_ISO_CONTEXT_RECEIVE) wrong("the receiving context");
		c->handle = 0;
		return 0;
	}
	case FW_CDEV_IOC_QUEUE_ISO: {
		struct fw_cdev_queue_iso *q = a;
		const uint32_t *p = (void *)(uintptr_t)q->packets;
		uint32_t n = q->size / 4;
		pthread_mutex_lock(&f.lock);
		size_t at = (size_t)((unsigned char *)(uintptr_t)q->data - f.ring);
		for (uint32_t i = 0; i < n; i++)
			if ((p[i] & 0xffff) != 1920 || p[i] >> 24 != 4 || !(p[i] >> 16 & 1) != (i != n - 1)) wrong("a packet's control word");
		if (at + (size_t)n * 1920 > f.ring_len || f.nq >= 64) wrong("queued outside the buffer");
		f.q[f.nq].at = at; f.q[f.nq].size = 1920; f.q[f.nq++].n = n;
		pthread_mutex_unlock(&f.lock);
		q->size = 0;
		return 0;
	}
	case FW_CDEV_IOC_START_ISO:
		f.iso = 1;
		pthread_create(&f.thread, NULL, isoc, NULL);
		return 0;
	case FW_CDEV_IOC_STOP_ISO:
		if (f.go) wrong("the camera wasn't told to stop first");
		f.stop = 1;
		pthread_join(f.thread, NULL);
		f.iso = 0;
		return 0;
	}
	errno = EINVAL;
	return -1;
}

int open(const char *path, int flags, ...)
{
	va_list l;
	va_start(l, flags);
	int mode = flags & (O_CREAT | __O_TMPFILE) ? va_arg(l, int) : 0;
	va_end(l);
	if (!strcmp(path, "/dev/video77")) {
		memset(&v, 0, sizeof v);
		vfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK);
		struct itimerspec it = {{0, 10000000}, {0, 10000000}};
		timerfd_settime(vfd, 0, &it, NULL);
		return vfd;
	}
	if (!strcmp(path, "/dev/fw77")) {
		f.first = NULL; f.last = &f.first; f.nq = f.go = f.iso = f.stop = 0;
		return ffd = eventfd(0, EFD_SEMAPHORE);
	}
	return REAL(open)(path, flags, mode);
}
int open64(const char *path, int flags, ...) __attribute__((alias("open")));

int ioctl(int fd, unsigned long req, ...)
{
	va_list l;
	va_start(l, req);
	void *a = va_arg(l, void *);
	va_end(l);
	req &= 0xffffffffu;
	return fd >= 0 && fd == vfd ? vioctl(req, a) : fd >= 0 && fd == ffd ? fioctl(req, a) : REAL(ioctl)(fd, req, a);
}
/* (32-bit programs with 64-bit time call it this) */
int __ioctl_time64(int fd, unsigned long req, ...)
{
	va_list l;
	va_start(l, req);
	void *a = va_arg(l, void *);
	va_end(l);
	return ioctl(fd, req, a);
}

ssize_t read(int fd, void *to, size_t n)
{
	if (fd < 0 || fd != ffd)
		return REAL(read)(fd, to, n);
	uint64_t one;
	if (REAL(read)(fd, &one, 8) != 8)
		return -1;
	pthread_mutex_lock(&f.lock);
	Ev *e = f.first;
	f.first = e->next;
	if (!f.first)
		f.last = &f.first;
	pthread_mutex_unlock(&f.lock);
	size_t m = e->len < n ? e->len : n;
	memcpy(to, e->d, m);
	free(e);
	return (ssize_t)m;
}

static void *map(int fd, size_t len, off64_t at)
{
	if (fd == vfd)
		return v.mem[at >> 20];
	f.ring_len = len;
	return f.ring = calloc(1, len);
}
void *mmap(void *a, size_t len, int prot, int flags, int fd, off_t at)
{
	return fd >= 0 && (fd == vfd || fd == ffd) ? map(fd, len, at) : REAL(mmap)(a, len, prot, flags, fd, at);
}
void *mmap64(void *a, size_t len, int prot, int flags, int fd, off64_t at)
{
	return fd >= 0 && (fd == vfd || fd == ffd) ? map(fd, len, at) : REAL(mmap64)(a, len, prot, flags, fd, at);
}
int munmap(void *a, size_t len)
{
	for (int i = 0; i < 8; i++)
		if (a && a == v.mem[i])
			return 0;
	if (a && a == f.ring) {
		free(f.ring);
		f.ring = NULL;
		return 0;
	}
	return REAL(munmap)(a, len);
}
int close(int fd)
{
	if (fd >= 0 && fd == vfd)
		vfd = -1;
	if (fd >= 0 && fd == ffd)
		ffd = -1;
	return REAL(close)(fd);
}
