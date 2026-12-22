/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The cameras this Mac has, and reading one through Video4Linux: the kernel fills a few
 * buffers mapped here, and the newest is taken (a slow Mac misses pictures, never falls
 * behind). The test picture, for tests and for a Mac without a camera, goes the same way. */
#include "camera.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <math.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <unistd.h>
#include "g4tr.h"

Cam *cam_new(const char *id, const char *name)
{
	Cam *c = g_new0(Cam, 1);
	c->id = g_strdup(id);
	c->name = g_utf8_make_valid(name, -1);
	return c;
}

void cam_free(Cam *c)
{
	if (!c)
		return;
	g_free(c->id);
	g_free(c->name);
	g_free(c);
}

static int xioctl(int fd, unsigned long req, void *arg)
{
	int r;
	do
		r = ioctl(fd, req, arg);
	while (r < 0 && errno == EINTR);
	return r;
}

static const struct {
	guint32 v4l;
	Pix pix;
} formats[] = {
	{V4L2_PIX_FMT_YUYV, PIX_YUYV}, {V4L2_PIX_FMT_YVYU, PIX_YVYU}, {V4L2_PIX_FMT_UYVY, PIX_UYVY},
	{V4L2_PIX_FMT_YUV420, PIX_YUV420}, {V4L2_PIX_FMT_YVU420, PIX_YVU420}, {V4L2_PIX_FMT_NV12, PIX_NV12},
	{V4L2_PIX_FMT_MJPEG, PIX_JPEG}, {V4L2_PIX_FMT_JPEG, PIX_JPEG},
	{V4L2_PIX_FMT_RGB24, PIX_RGB24}, {V4L2_PIX_FMT_BGR24, PIX_BGR24}, {V4L2_PIX_FMT_GREY, PIX_GREY},
	{V4L2_PIX_FMT_SBGGR8, PIX_BGGR}, {V4L2_PIX_FMT_SGBRG8, PIX_GBRG},
	{V4L2_PIX_FMT_SGRBG8, PIX_GRBG}, {V4L2_PIX_FMT_SRGGB8, PIX_RGGB},
};

/* Closest to the size asked for comes first, then a rate fit to look at, then what costs the
 * processor least. */
double shape_score(const Shape *s, int w, int h)
{
	double want = (double)w * h, have = (double)s->w * s->h;
	if (want <= 0 || have <= 0)
		return -1e9;
	double off = fabs(log(have / want));
	double fps = s->fps > 0 ? MIN(s->fps, 30) : 15;
	double cost = s->pix == PIX_JPEG ? 1.5 : s->pix == PIX_GREY ? 6 : 0;
	return -off * 40 + fps - cost - (have > want * 1.05 ? 6 : 0);
}

/* ---- Video4Linux ---- */

#define BUFFERS 4
#define LONGEST (8 * G_USEC_PER_SEC)    /* spent on finding a picture the camera will send */

typedef struct {
	Source s;
	void *map[BUFFERS];
	size_t len[BUFFERS];
	int n, held;            /* held: the buffer lent out, or -1 */
} V4l;

static gboolean can_capture(int fd, struct v4l2_capability *cap)
{
	memset(cap, 0, sizeof *cap);
	if (xioctl(fd, VIDIOC_QUERYCAP, cap) < 0)
		return FALSE;
	guint32 c = cap->capabilities & V4L2_CAP_DEVICE_CAPS ? cap->device_caps : cap->capabilities;
	return (c & V4L2_CAP_VIDEO_CAPTURE) && (c & V4L2_CAP_STREAMING);
}

typedef struct {
	Shape s;
	guint32 v4l;
	guint32 num, den;       /* a picture's time, as a fraction; 0: not said */
} Offer;

static gint better(gconstpointer a, gconstpointer b, gpointer size)
{
	const int *wh = size;
	double x = shape_score(&((const Offer *)a)->s, wh[0], wh[1]), y = shape_score(&((const Offer *)b)->s, wh[0], wh[1]);
	return x < y ? 1 : x > y ? -1 : 0;
}

/* The quickest the camera goes at this size (not more than 30 a second: a G4 has other work). */
static void rates(int fd, Offer *o)
{
	for (guint i = 0; i < 64; i++) {
		struct v4l2_frmivalenum v = {.index = i, .pixel_format = o->v4l, .width = o->s.w, .height = o->s.h};
		if (xioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &v) < 0)
			break;
		struct v4l2_fract f = v.type == V4L2_FRMIVAL_TYPE_DISCRETE ? v.discrete : v.stepwise.min;
		if (v.type != V4L2_FRMIVAL_TYPE_DISCRETE && f.numerator && (double)f.denominator / f.numerator > 30)
			f = (struct v4l2_fract){1, 30};
		double fps = f.numerator ? (double)f.denominator / f.numerator : 0;
		if (fps <= 30.5 && fps > o->s.fps) {
			o->s.fps = fps;
			o->num = f.numerator;
			o->den = f.denominator;
		}
		if (v.type != V4L2_FRMIVAL_TYPE_DISCRETE)
			break;
	}
}

static GArray *offers(int fd, int w, int h)
{
	GArray *a = g_array_new(FALSE, FALSE, sizeof(Offer));
	for (guint i = 0; i < 64; i++) {
		struct v4l2_fmtdesc d = {.index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE};
		if (xioctl(fd, VIDIOC_ENUM_FMT, &d) < 0)
			break;
		Pix pix = PIX_NONE;
		for (gsize k = 0; k < G_N_ELEMENTS(formats); k++)
			if (formats[k].v4l == d.pixelformat)
				pix = formats[k].pix;
		if (pix == PIX_NONE || (d.flags & V4L2_FMT_FLAG_EMULATED))
			continue;
		guint k = 0;
		for (; k < 64; k++) {
			struct v4l2_frmsizeenum z = {.index = k, .pixel_format = d.pixelformat};
			if (xioctl(fd, VIDIOC_ENUM_FRAMESIZES, &z) < 0)
				break;
			Offer o = {{pix, w, h, 0, 0}, d.pixelformat, 0, 0};
			if (z.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
				o.s.w = (int)z.discrete.width;
				o.s.h = (int)z.discrete.height;
			} else {
				o.s.w = CLAMP(w, (int)z.stepwise.min_width, (int)z.stepwise.max_width);
				o.s.h = CLAMP(h, (int)z.stepwise.min_height, (int)z.stepwise.max_height);
			}
			if (o.s.w >= 2 && o.s.h >= 2 && o.s.w <= MAX_SIDE && o.s.h <= MAX_SIDE) {
				rates(fd, &o);
				g_array_append_val(a, o);
			}
			if (z.type != V4L2_FRMSIZE_TYPE_DISCRETE)
				break;
		}
		if (!k) {               /* (it doesn't list sizes: asked for, it gives its nearest) */
			Offer o = {{pix, w, h, 0, 0}, d.pixelformat, 0, 0};
			g_array_append_val(a, o);
		}
	}
	int wh[2] = {w, h};
	g_array_sort_with_data(a, better, wh);
	return a;
}

static void v4l_unmap(V4l *v)
{
	for (int i = 0; i < v->n; i++)
		if (v->map[i])
			munmap(v->map[i], v->len[i]);
	v->n = 0;
	struct v4l2_requestbuffers r = {.count = 0, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
	xioctl(v->s.fd, VIDIOC_REQBUFS, &r);
}

static gboolean v4l_try(V4l *v, const Offer *o)
{
	int fd = v->s.fd;
	struct v4l2_format f = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE};
	f.fmt.pix.width = o->s.w;
	f.fmt.pix.height = o->s.h;
	f.fmt.pix.pixelformat = o->v4l;
	f.fmt.pix.field = V4L2_FIELD_ANY;
	if (xioctl(fd, VIDIOC_S_FMT, &f) < 0)
		return FALSE;
	if (f.fmt.pix.pixelformat != o->v4l || f.fmt.pix.width < 2 || f.fmt.pix.height < 2 ||
	    f.fmt.pix.width > MAX_SIDE || f.fmt.pix.height > MAX_SIDE) {
		errno = EINVAL;
		return FALSE;
	}
	v->s.shape = o->s;
	v->s.shape.w = (int)f.fmt.pix.width;
	v->s.shape.h = (int)f.fmt.pix.height;
	v->s.shape.stride = o->s.pix == PIX_JPEG ? 0
			  : MAX((int)f.fmt.pix.bytesperline, pix_stride(o->s.pix, (int)f.fmt.pix.width));
	if (o->num) {
		struct v4l2_streamparm p = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE};
		p.parm.capture.timeperframe.numerator = o->num;
		p.parm.capture.timeperframe.denominator = o->den;
		xioctl(fd, VIDIOC_S_PARM, &p);          /* (one that can't change its rate still works) */
	}
	struct v4l2_requestbuffers r = {.count = BUFFERS, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
	if (xioctl(fd, VIDIOC_REQBUFS, &r) < 0 || r.count < 1)
		return FALSE;
	int e = 0;
	for (guint i = 0; i < MIN(r.count, BUFFERS) && !e; i++) {
		struct v4l2_buffer b = {.index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
		if (xioctl(fd, VIDIOC_QUERYBUF, &b) < 0) {
			e = errno;
			break;
		}
		v->map[i] = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, b.m.offset);
		v->len[i] = b.length;
		v->n = (int)i + 1;
		if (v->map[i] == MAP_FAILED) {
			v->map[i] = NULL;
			e = errno;
		} else if (xioctl(fd, VIDIOC_QBUF, &b) < 0) {
			e = errno;
		}
	}
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	if (!e && xioctl(fd, VIDIOC_STREAMON, &type) < 0)
		e = errno;              /* (ENOSPC: USB has no room for so much; a smaller picture may fit) */
	if (e) {
		v4l_unmap(v);
		errno = e;
		return FALSE;
	}
	return TRUE;
}

static int v4l_frame(Source *s, const guint8 **data, gsize *len)
{
	V4l *v = (V4l *)s;
	for (;;) {
		struct v4l2_buffer b = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
		if (xioctl(s->fd, VIDIOC_DQBUF, &b) < 0) {
			if (errno != EAGAIN && errno != EIO)
				return -1;
			break;
		}
		if (b.index >= (guint)v->n) {
			errno = EIO;
			return -1;
		}
		if ((b.flags & V4L2_BUF_FLAG_ERROR) || !b.bytesused) {
			if (xioctl(s->fd, VIDIOC_QBUF, &b) < 0)
				return -1;
			continue;
		}
		if (v->held >= 0)
			s->done(s);
		v->held = (int)b.index;
		*data = v->map[b.index];
		*len = MIN((gsize)b.bytesused, v->len[b.index]);
	}
	return v->held >= 0;
}

static void v4l_done(Source *s)
{
	V4l *v = (V4l *)s;
	if (v->held < 0)
		return;
	struct v4l2_buffer b = {.index = (guint)v->held, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
	v->held = -1;
	xioctl(s->fd, VIDIOC_QBUF, &b);
}

static void v4l_close(Source *s)
{
	V4l *v = (V4l *)s;
	int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	xioctl(s->fd, VIDIOC_STREAMOFF, &type);
	v4l_unmap(v);
	close(s->fd);
	g_free(v);
}

const char *cam_silent(void) { return _("The camera didn’t answer. Unplug it, and plug it in again."); }

static gboolean told_to_stop(int stop)
{
	struct pollfd p = {stop, POLLIN, 0};
	return stop >= 0 && poll(&p, 1, 0) > 0;
}

static Source *v4l_open(const char *path, int w, int h, int stop, GError **error)
{
	gint64 until = g_get_monotonic_time() + LONGEST;
	int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC), e = errno;
	struct v4l2_capability cap;
	if (fd < 0 || !can_capture(fd, &cap)) {
		if (fd >= 0)
			close(fd);
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED,
				    fd < 0 && e == EACCES ? _("This account isn’t allowed to use the camera.") : cam_silent());
		return NULL;
	}
	V4l *v = g_new0(V4l, 1);
	v->s.fd = fd;
	v->s.frame = v4l_frame;
	v->s.done = v4l_done;
	v->s.close = v4l_close;
	v->held = -1;
	g_autoptr(GArray) a = offers(fd, w, h);
	e = 0;
	for (guint i = 0; i < a->len; i++) {
		if (v4l_try(v, &g_array_index(a, Offer, i)))
			return &v->s;
		e = errno;
		if (e == EBUSY || e == ENODEV || told_to_stop(stop))
			break;
		if (g_get_monotonic_time() > until) {   /* (each try can take a camera that has gone quiet five seconds) */
			e = ETIMEDOUT;
			break;
		}
	}
	close(fd);
	g_free(v);
	g_set_error_literal(error, G_IO_ERROR, e == EBUSY ? G_IO_ERROR_BUSY : G_IO_ERROR_FAILED,
			    !a->len ? _("Camera can’t read the kind of picture this camera sends.")
			    : e == ETIMEDOUT ? cam_silent()
			    : e == EBUSY ? _("Another program is using the camera. Close it, and try again.")
			    : e == ENOSPC ? _("There’s no room left on this USB port for the camera’s picture. Unplug "
					    "other USB devices, or try the port on the other side.")
			    : _("The camera didn’t start."));
	return NULL;
}

static int by_number(gconstpointer a, gconstpointer b)
{
	return atoi(*(char *const *)a + 5) - atoi(*(char *const *)b + 5);
}

gboolean cams_there(void)
{
	const char *test = g_getenv("G4_CAMERA_TEST"), *n;
	if (test && *test)
		return strcmp(test, "none") != 0;
	gboolean any = FALSE;
	GDir *d = g_dir_open("/dev", 0, NULL);
	while (d && !any && (n = g_dir_read_name(d)))
		any = g_str_has_prefix(n, "video") && g_ascii_isdigit(n[5]);
	if (d)
		g_dir_close(d);
	g_autoptr(GPtrArray) fw = g_ptr_array_new_with_free_func((GDestroyNotify)cam_free);
	if (!any)
		iidc_list(fw);
	return any || fw->len;
}

/* in_use (NULL: none) is on the list if it's still there, and isn't opened only to ask its name:
 * some cameras don't like that. */
GPtrArray *cams_list(const Cam *in_use)
{
	GPtrArray *a = g_ptr_array_new_with_free_func((GDestroyNotify)cam_free);
	const char *test = g_getenv("G4_CAMERA_TEST");
	if (test && *test) {
		g_auto(GStrv) ids = g_strsplit(test, ",", -1);
		for (int i = 0; ids[i] && strcmp(ids[i], "none"); i++)
			g_ptr_array_add(a, cam_new(ids[i], i ? _("Second Test Camera") : _("Test Camera")));
		return a;
	}
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
	GDir *d = g_dir_open("/dev", 0, NULL);
	const char *n;
	while (d && (n = g_dir_read_name(d)))
		if (g_str_has_prefix(n, "video") && g_ascii_isdigit(n[5]))
			g_ptr_array_add(names, g_strdup(n));
	if (d)
		g_dir_close(d);
	g_ptr_array_sort(names, by_number);
	for (guint i = 0; i < names->len; i++) {
		g_autofree char *path = g_strdup_printf("/dev/%s", (char *)names->pdata[i]);
		if (in_use && g_str_has_prefix(in_use->id, "v4l2:") && !strcmp(in_use->id + 5, path)) {
			g_ptr_array_add(a, cam_new(in_use->id, in_use->name));
			continue;
		}
		int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		struct v4l2_capability cap;
		if (can_capture(fd, &cap)) {
			g_autofree char *id = g_strdup_printf("v4l2:%s", path);
			g_autofree char *card = g_strndup((const char *)cap.card, sizeof cap.card);
			/* (UVC says "Maker Model: Maker Model") */
			char *colon = strstr(card, ": ");
			if (colon)
				*colon = 0;
			g_ptr_array_add(a, cam_new(id, *card ? card : _("USB Camera")));
		}
		close(fd);
	}
	iidc_list(a);
	return a;
}

/* ---- The test picture: pattern:KIND:WxH@FPS, sent as a camera of that kind would.
 * G4_CAMERA_TEST_GONE=N: unplugged after N pictures; G4_CAMERA_TEST_SILENT=N: still there, but no more come.
 * G4_CAMERA_TEST=none: no camera. ---- */

typedef struct {
	Source s;
	guint8 *buf;
	gsize len;
	Pic pic;
	guint n;
	int left, talks;                /* pictures until it's unplugged, or falls silent; -1: never */
} Pattern;

static void paint(Pic *p, guint n)
{
	static const guint32 bars[] = {0xc8c8c8, 0xc8c800, 0x00c8c8, 0x00c800, 0xc800c8, 0xc80000, 0x0000c8};
	for (int y = 0; y < p->h; y++)
		for (int x = 0; x < p->w; x++)
			p->px[(gsize)y * p->w + x] = y < p->h * 2 / 3 ? bars[x * 7 / p->w] : (guint32)(x * 255 / p->w) * 0x010101u;
	int side = p->h / 6, bx = (int)(n * 4 % (guint)MAX(1, p->w - side)), by = p->h * 2 / 3 + side / 4;
	for (int y = by; y < MIN(p->h, by + side); y++)
		for (int x = bx; x < MIN(p->w, bx + side); x++)
			p->px[(gsize)y * p->w + x] = 0xff8000;
}

static guint8 lum(guint32 c) { return (guint8)(16 + ((c >> 16 & 255) * 66 + (c >> 8 & 255) * 129 + (c & 255) * 25) / 256); }
static guint8 cb(guint32 c) { return (guint8)(128 + (-(int)(c >> 16 & 255) * 38 - (int)(c >> 8 & 255) * 74 + (int)(c & 255) * 112) / 256); }
static guint8 cr(guint32 c) { return (guint8)(128 + ((int)(c >> 16 & 255) * 112 - (int)(c >> 8 & 255) * 94 - (int)(c & 255) * 18) / 256); }

static void pack(Pattern *t)
{
	Shape *s = &t->s.shape;
	Pic *p = &t->pic;
	if (s->pix == PIX_JPEG) {
		free(t->buf);
		t->buf = pic_to_jpeg(p, 80, &t->len);
		return;
	}
	for (int y = 0; y < s->h; y++) {
		guint8 *d = t->buf + (gsize)y * s->stride;
		const guint32 *r = p->px + (gsize)y * p->w;
		for (int x = 0; x < s->w; x++) {
			guint32 c = r[x], e = r[x & ~1], q = r[x & ~3];
			switch (s->pix) {
			case PIX_YUYV: d[x * 2] = lum(c); d[x * 2 + 1] = x & 1 ? cr(e) : cb(e); break;
			case PIX_UYVY: d[x * 2 + 1] = lum(c); d[x * 2] = x & 1 ? cr(e) : cb(e); break;
			case PIX_YUV411: {
				guint8 *g = d + x / 4 * 6;
				g[0] = cb(q);
				g[3] = cr(q);
				g[(const int[]){1, 2, 4, 5}[x & 3]] = lum(c);
				break;
			}
			case PIX_BGGR: d[x] = (guint8)(c >> (y & 1 ? (x & 1 ? 16 : 8) : (x & 1 ? 8 : 0))); break;
			case PIX_YUV420: {
				d[x] = lum(c);
				gsize cs = (gsize)(s->stride + 1) / 2, ch = (gsize)(s->h + 1) / 2, at = (gsize)(y / 2) * cs + (gsize)x / 2;
				guint8 *u = t->buf + (gsize)s->stride * s->h;
				u[at] = cb(c);
				u[cs * ch + at] = cr(c);
				break;
			}
			default: d[x] = lum(c);
			}
		}
	}
}

static int pattern_frame(Source *s, const guint8 **data, gsize *len)
{
	Pattern *t = (Pattern *)s;
	guint64 ticks = 0;
	if (read(s->fd, &ticks, sizeof ticks) != sizeof ticks)
		return errno == EAGAIN ? 0 : -1;
	if (t->left >= 0 && t->left-- == 0) {
		errno = ENODEV;
		return -1;
	}
	if (t->talks >= 0 && t->talks-- == 0) {
		t->talks = 0;
		return 0;
	}
	t->n += (guint)ticks;
	paint(&t->pic, t->n);
	pack(t);
	*data = t->buf;
	*len = t->len;
	return t->buf != NULL;
}

static void pattern_done(Source *s) { (void)s; }

static void pattern_close(Source *s)
{
	Pattern *t = (Pattern *)s;
	close(s->fd);
	free(t->buf);
	pic_free(&t->pic);
	g_free(t);
}

static Source *pattern_open(const char *spec, GError **error)
{
	static const struct { const char *name; Pix pix; } kinds[] = {
		{"yuyv", PIX_YUYV}, {"uyvy", PIX_UYVY}, {"jpeg", PIX_JPEG}, {"yuv420", PIX_YUV420}, {"yuv411", PIX_YUV411},
		{"bggr", PIX_BGGR}, {"grey", PIX_GREY},
	};
	char kind[16] = "yuyv";
	int w = 640, h = 480;
	double fps = 30;
	Pix pix = PIX_NONE;
	sscanf(spec, "%15[a-z0-9]:%dx%d@%lf", kind, &w, &h, &fps);
	for (gsize i = 0; i < G_N_ELEMENTS(kinds); i++)
		if (!strcmp(kinds[i].name, kind))
			pix = kinds[i].pix;
	Pattern *t = g_new0(Pattern, 1);
	if (pix == PIX_NONE || w < 16 || h < 16 || fps < 1 || fps > 100 || !pic_size(&t->pic, w, h)) {
		g_free(t);
		g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, _("The test camera isn’t there."));
		return NULL;
	}
	t->s.shape = (Shape){pix, w, h, pix_stride(pix, w), fps};
	t->len = pix_bytes(pix, t->s.shape.stride, w, h);
	t->buf = t->len ? calloc(1, t->len) : NULL;
	const char *gone = g_getenv("G4_CAMERA_TEST_GONE"), *silent = g_getenv("G4_CAMERA_TEST_SILENT");
	t->left = gone ? atoi(gone) : -1;
	t->talks = silent ? atoi(silent) : -1;
	t->s.frame = pattern_frame;
	t->s.done = pattern_done;
	t->s.close = pattern_close;
	t->s.fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
	long ns = (long)(1e9 / fps);
	struct itimerspec it = {{ns / 1000000000, ns % 1000000000}, {ns / 1000000000, ns % 1000000000}};
	timerfd_settime(t->s.fd, 0, &it, NULL);
	return &t->s;
}

Source *source_open(const char *id, int w, int h, int stop, GError **error)
{
	if (g_str_has_prefix(id, "v4l2:"))
		return v4l_open(id + 5, w, h, stop, error);
	if (g_str_has_prefix(id, "iidc:"))
		return iidc_open(id + 5, w, h, error);
	if (g_str_has_prefix(id, "pattern:"))
		return pattern_open(id + 8, error);
	g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, _("The camera isn’t there any more."));
	return NULL;
}
