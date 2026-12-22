/* SPDX-License-Identifier: GPL-2.0-or-later */
/* run.c: doing things to disks. Through udisks where it has a way (mounting, unmounting,
 * ejecting; erasing and partitioning are in their own files), each method asking polkit
 * as udisks does; and through the helper (pkexec g4-diskutil-helper) for the rest, its
 * progress read a line at a time as it goes. An image for the helper is opened here, as
 * the person using Disk Utility, and handed over as its standard input. */
#include "diskutil.h"
#include <string.h>

GVariant *no_options(void)
{
	GVariantBuilder b;
	g_variant_builder_init(&b, G_VARIANT_TYPE_VARDICT);
	return g_variant_builder_end(&b);
}

char *udisks_error(GError *e)
{
	if (!e)
		return g_strdup("It stopped without saying why.");
	/* The password window was closed: nothing to say. */
	if (g_error_matches(e, UDISKS_ERROR, UDISKS_ERROR_NOT_AUTHORIZED_DISMISSED) ||
	    g_error_matches(e, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return NULL;
	if (g_error_matches(e, UDISKS_ERROR, UDISKS_ERROR_NOT_AUTHORIZED) ||
	    g_error_matches(e, UDISKS_ERROR, UDISKS_ERROR_NOT_AUTHORIZED_CAN_OBTAIN))
		return g_strdup("You aren't allowed to do this. An administrator of this Mac can.");
	if (g_error_matches(e, UDISKS_ERROR, UDISKS_ERROR_DEVICE_BUSY))
		return g_strdup("It's in use: a program has a file open on it. Quit the program, then try again.");
	g_dbus_error_strip_remote_error(e);
	return g_strdup(e->message);
}

/* ---- The helper ---- */

struct Job {
	GSubprocess *proc;
	GDataInputStream *out;
	GCancellable *cancel;
	JobLine line;
	JobDone done;
	gpointer data;
	GOutputStream *errs;
	gboolean read_done, exited, errs_done, cancelled;
	int status;
};

static void job_finish(Job *j)
{
	if (!j->read_done || !j->exited || !j->errs_done)
		return;
	g_autofree char *err = NULL;
	gsize n = g_memory_output_stream_get_data_size(G_MEMORY_OUTPUT_STREAM(j->errs));
	if (n)
		err = g_strndup(g_memory_output_stream_get_data(G_MEMORY_OUTPUT_STREAM(j->errs)), n);
	if (j->status == 0) {
		j->done(TRUE, NULL, j->data);
	} else if (j->cancelled || j->status == 126 || j->status == 3) {
		/* Stopped, or the password window was closed. */
		j->done(FALSE, NULL, j->data);
	} else if (j->status == 127 && (!err || !strstr(err, "g4-diskutil-helper"))) {
		j->done(FALSE, "You aren't allowed to do this. An administrator of this Mac can.", j->data);
	} else {
		/* The helper's last message, for people: "g4-diskutil-helper: why" becomes "Why." */
		const char *why = "It stopped without saying why.";
		g_autofree char *msg = NULL;
		if (err) {
			g_strstrip(err);
			char *last = strrchr(err, '\n');
			const char *t = last ? last + 1 : err;
			if (g_str_has_prefix(t, "g4-diskutil-helper: "))
				t += strlen("g4-diskutil-helper: ");
			if (*t) {
				msg = g_strdup(t);
				msg[0] = g_ascii_toupper(msg[0]);
				size_t l = strlen(msg);
				if (l && !strchr(".!?", msg[l - 1])) {
					char *m2 = g_strconcat(msg, ".", NULL);
					g_free(msg);
					msg = m2;
				}
				why = msg;
			}
		}
		j->done(FALSE, why, j->data);
	}
	g_object_unref(j->proc);
	g_object_unref(j->out);
	g_object_unref(j->errs);
	g_object_unref(j->cancel);
	g_free(j);
}

static void read_next(Job *j);

static void on_line(GObject *src, GAsyncResult *res, gpointer u)
{
	Job *j = u;
	gsize len;
	g_autoptr(GError) e = NULL;
	g_autofree char *line = g_data_input_stream_read_line_finish_utf8(G_DATA_INPUT_STREAM(src), res, &len, &e);
	if (!line) {
		j->read_done = TRUE;
		job_finish(j);
		return;
	}
	if (len >= 2 && line[1] == ' ' && !j->cancelled) {
		char kind = line[0];
		const char *text = line + 2;
		double frac = 0;
		if (kind == 'P') {
			char *end;
			long pm = strtol(text, &end, 10);
			frac = pm < 0 ? -1 : pm / 1000.0;
			text = *end == ' ' ? end + 1 : end;
		}
		if (j->line)
			j->line(kind, text, frac, j->data);
	}
	read_next(j);
}

static void read_next(Job *j)
{
	g_data_input_stream_read_line_async(j->out, G_PRIORITY_DEFAULT, j->cancel, on_line, j);
}

static void on_proc_exit(GObject *src, GAsyncResult *res, gpointer u)
{
	Job *j = u;
	g_subprocess_wait_finish(G_SUBPROCESS(src), res, NULL);
	j->status = g_subprocess_get_if_exited(j->proc) ? g_subprocess_get_exit_status(j->proc) : 128;
	j->exited = TRUE;
	job_finish(j);
}

static void on_errs(GObject *src, GAsyncResult *res, gpointer u)
{
	Job *j = u;
	g_output_stream_splice_finish(G_OUTPUT_STREAM(src), res, NULL);
	j->errs_done = TRUE;
	job_finish(j);
}

static Job *run_helper(const char *const *args, const char *input, GSubprocessFlags flags, JobLine line, JobDone done, gpointer data)
{
	g_autoptr(GPtrArray) a = g_ptr_array_new();
	g_ptr_array_add(a, (gpointer) "pkexec");
	g_ptr_array_add(a, (gpointer)HELPER);
	for (const char *const *p = args; *p; p++)
		g_ptr_array_add(a, (gpointer)*p);
	g_ptr_array_add(a, NULL);
	g_autoptr(GSubprocessLauncher) l = g_subprocess_launcher_new(flags | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
	/* The image, opened by us (as the person using Disk Utility), read by the helper. */
	if (input)
		g_subprocess_launcher_set_stdin_file_path(l, input);
	g_autoptr(GError) e = NULL;
	GSubprocess *p = g_subprocess_launcher_spawnv(l, (const char *const *)a->pdata, &e);
	if (!p) {
		done(FALSE, e ? e->message : "Disk Utility's helper couldn't be started.", data);
		return NULL;
	}
	Job *j = g_new0(Job, 1);
	j->proc = p;
	j->line = line;
	j->done = done;
	j->data = data;
	j->cancel = g_cancellable_new();
	j->out = g_data_input_stream_new(g_subprocess_get_stdout_pipe(p));
	g_data_input_stream_set_newline_type(j->out, G_DATA_STREAM_NEWLINE_TYPE_LF);
	j->errs = g_memory_output_stream_new_resizable();
	g_output_stream_splice_async(j->errs, g_subprocess_get_stderr_pipe(p), G_OUTPUT_STREAM_SPLICE_CLOSE_SOURCE,
				     G_PRIORITY_DEFAULT, NULL, on_errs, j);
	g_subprocess_wait_async(p, NULL, on_proc_exit, j);
	read_next(j);
	return j;
}

Job *helper_run(const char *const *args, const char *input, JobLine line, JobDone done, gpointer data)
{
	return run_helper(args, input, G_SUBPROCESS_FLAGS_NONE, line, done, data);
}

/* Stop: close our end of its output. Its next word finds no one listening, and it stops
 * what it's doing (it runs as root: it can't be sent a signal from here). */
void job_cancel(Job *j)
{
	if (!j || j->cancelled)
		return;
	j->cancelled = TRUE;
	g_cancellable_cancel(j->cancel);
	g_input_stream_close(g_subprocess_get_stdout_pipe(j->proc), NULL, NULL);
}

/* ---- Holding a disk ---- */

/* udisks is asked by name, and may do it only seconds later (when it has asked for a
 * password, or is busy): a check here, just before, can't rule out another disk by then.
 * So the helper keeps the disk open during a task, and no other can take its name. */
typedef struct {
	Job *job;
	JobDone ready;       /* until it's held */
	gpointer data;
	guint alive_id;
} Hold;
static Hold *held;

/* The helper lets go when it hears nothing for some minutes. */
static gboolean still_alive(gpointer u)
{
	Hold *h = u;
	g_output_stream_write_async(g_subprocess_get_stdin_pipe(h->job->proc), "\n", 1, G_PRIORITY_DEFAULT, NULL, NULL, NULL);
	return G_SOURCE_CONTINUE;
}

static void on_hold_line(char kind, const char *text, double frac, gpointer u)
{
	(void)frac;
	Hold *h = u;
	if (kind != 'I' || strcmp(text, "held") || !h->ready)
		return;
	JobDone ready = h->ready;
	h->ready = NULL;
	test_reach("held");
	ready(TRUE, NULL, h->data);
}

static void on_hold_ended(gboolean ok, const char *why, gpointer u)
{
	Hold *h = u;
	if (held == h)
		held = NULL;
	if (h->alive_id)
		g_source_remove(h->alive_id);
	if (h->ready)
		h->ready(FALSE, ok ? "The disk couldn't be kept open." : why, h->data);
	g_free(h);
}

void hold_disk(const Item *it, const char *ident, JobDone ready, gpointer data)
{
	release_disk();
	/* (A disk inside the Mac stays where it is; a disk image's loop device goes only by its Eject.) */
	if (!helper_can_write(item_disk(it))) {
		ready(TRUE, NULL, data);
		return;
	}
	Hold *h = held = g_new0(Hold, 1);
	h->ready = ready;
	h->data = data;
	g_autofree char *id = g_strconcat("id=", ident, NULL), *device = g_strdup(it->device);
	const char *args[] = {"hold", device, id, NULL};
	Job *j = run_helper(args, NULL, G_SUBPROCESS_FLAGS_STDIN_PIPE, on_hold_line, on_hold_ended, h);
	if (j) {                /* (else h has gone already) */
		h->job = j;
		h->alive_id = g_timeout_add_seconds(30, still_alive, h);
	}
}

void release_disk(void)
{
	Hold *h = held;
	held = NULL;
	if (h && h->job)
		job_cancel(h->job);     /* (it ends when it finds its output closed) */
}

/* ---- Through udisks: unmount, mount, eject ---- */

#define NOT_IT "This isn't the disk that was there when you chose it, so it was left alone."

typedef struct {
	GPtrArray *paths;    /* object paths of file systems to unmount */
	char *device, *ident;   /* the disk they were on (NULL: not known) */
	guint next;
	JobDone done;
	gpointer data;
} Unmount;

static void unmount_next(Unmount *u);

static void unmount_end(Unmount *u, gboolean ok, const char *why)
{
	u->done(ok, why, u->data);
	g_ptr_array_free(u->paths, TRUE);
	g_free(u->device);
	g_free(u->ident);
	g_free(u);
}

static void on_unmounted(GObject *src, GAsyncResult *res, gpointer p)
{
	Unmount *u = p;
	g_autoptr(GError) e = NULL;
	if (!udisks_filesystem_call_unmount_finish(UDISKS_FILESYSTEM(src), res, &e)) {
		g_autofree char *why = udisks_error(e);
		unmount_end(u, FALSE, why);
		return;
	}
	unmount_next(u);
}

static void unmount_next(Unmount *u)
{
	while (u->next < u->paths->len) {
		const char *path = u->paths->pdata[u->next++];
		UDisksObject *o = udisks_client_peek_object(model_client(), path);
		UDisksFilesystem *fs = o ? udisks_object_peek_filesystem(o) : NULL;
		if (!fs)
			continue;
		const char *const *mp = udisks_filesystem_get_mount_points(fs);
		if (!mp || !mp[0])
			continue;
		/* (Another stick with its name may be in the middle of a copy.) */
		if (u->ident && !same_disk(u->device, u->ident)) {
			unmount_end(u, FALSE, NOT_IT);
			return;
		}
		set_proxy_timeout(fs);
		udisks_filesystem_call_unmount(fs, no_options(), NULL, on_unmounted, u);
		return;
	}
	unmount_end(u, TRUE, NULL);
}

void unmount_all(const Item *it, JobDone done, gpointer data)
{
	Unmount *u = g_new0(Unmount, 1);
	u->paths = g_ptr_array_new_with_free_func(g_free);
	u->device = g_strdup(item_disk(it)->device);
	u->ident = g_strdup(item_disk(it)->ident);
	u->done = done;
	u->data = data;
	if (it->is_disk) {
		for (guint i = 0; i < it->kids->len; i++) {
			Item *v = it->kids->pdata[i];
			if (v->mount && v->path && *v->path)
				g_ptr_array_add(u->paths, g_strdup(v->path));
		}
	} else if (it->mount && it->path && *it->path)
		g_ptr_array_add(u->paths, g_strdup(it->path));
	unmount_next(u);
}

typedef struct {
	JobDone done;
	gpointer data;
} Cb;

static void on_mounted(GObject *src, GAsyncResult *res, gpointer p)
{
	Cb *c = p;
	g_autoptr(GError) e = NULL;
	g_autofree char *where = NULL;
	gboolean ok = udisks_filesystem_call_mount_finish(UDISKS_FILESYSTEM(src), &where, res, &e);
	g_autofree char *why = ok ? NULL : udisks_error(e);
	if (c->done)
		c->done(ok, why, c->data);
	g_free(c);
}

void mount_volume_path(const char *path, JobDone done, gpointer data)
{
	UDisksObject *o = path ? udisks_client_peek_object(model_client(), path) : NULL;
	UDisksFilesystem *fs = o ? udisks_object_peek_filesystem(o) : NULL;
	if (!fs) {
		if (done)
			done(FALSE, "That volume can't be mounted.", data);
		return;
	}
	Cb *c = g_new0(Cb, 1);
	c->done = done;
	c->data = data;
	set_proxy_timeout(fs);
	udisks_filesystem_call_mount(fs, no_options(), NULL, on_mounted, c);
}

void mount_volume(const char *device, JobDone done, gpointer data)
{
	Item *v = model_find(device);
	UDisksFilesystem *fs = v ? item_fs(v) : NULL;
	if (!fs) {
		done(FALSE, "That volume can't be mounted.", data);
		return;
	}
	Cb *c = g_new0(Cb, 1);
	c->done = done;
	c->data = data;
	set_proxy_timeout(fs);
	udisks_filesystem_call_mount(fs, no_options(), NULL, on_mounted, c);
}

typedef struct {
	char *path, *drive_path, *device, *ident;
	gboolean loop, ejectable, poweroff;
	JobDone done;
	gpointer data;
} Eject;

static void eject_free(Eject *x)
{
	g_free(x->path);
	g_free(x->drive_path);
	g_free(x->device);
	g_free(x->ident);
	g_free(x);
}

static void on_ejected(GObject *src, GAsyncResult *res, gpointer p)
{
	Eject *x = p;
	g_autoptr(GError) e = NULL;
	gboolean ok;
	if (UDISKS_IS_LOOP(src))
		ok = udisks_loop_call_delete_finish(UDISKS_LOOP(src), res, &e);
	else if (x->ejectable)
		ok = udisks_drive_call_eject_finish(UDISKS_DRIVE(src), res, &e);
	else
		ok = udisks_drive_call_power_off_finish(UDISKS_DRIVE(src), res, &e);
	/* A USB disk that can't be powered off is still safe to unplug once unmounted. */
	if (!ok && !UDISKS_IS_LOOP(src) && !x->ejectable)
		ok = TRUE;
	if (ok)
		x->done(TRUE, NULL, x->data);
	else {
		g_autofree char *why = udisks_error(e);
		x->done(FALSE, why, x->data);
	}
	eject_free(x);
}

static void eject_unmounted(gboolean ok, const char *error, gpointer p)
{
	Eject *x = p;
	if (!ok) {
		x->done(FALSE, error, x->data);
		eject_free(x);
		return;
	}
	if (x->ident && !same_disk(x->device, x->ident)) {
		x->done(FALSE, NOT_IT, x->data);
		eject_free(x);
		return;
	}
	UDisksClient *c = model_client();
	if (x->loop) {
		UDisksObject *o = udisks_client_peek_object(c, x->path);
		UDisksLoop *lp = o ? udisks_object_peek_loop(o) : NULL;
		if (lp) {
			set_proxy_timeout(lp);
			udisks_loop_call_delete(lp, no_options(), NULL, on_ejected, x);
			return;
		}
	} else if (x->drive_path) {
		UDisksObject *o = udisks_client_peek_object(c, x->drive_path);
		UDisksDrive *d = o ? udisks_object_peek_drive(o) : NULL;
		if (d && (x->ejectable || x->poweroff)) {
			set_proxy_timeout(d);
			if (x->ejectable)
				udisks_drive_call_eject(d, no_options(), NULL, on_ejected, x);
			else
				udisks_drive_call_power_off(d, no_options(), NULL, on_ejected, x);
			return;
		}
	}
	x->done(TRUE, NULL, x->data);
	eject_free(x);
}

void eject_item(const Item *it, JobDone done, gpointer data)
{
	const Item *d = item_disk(it);
	Eject *x = g_new0(Eject, 1);
	x->path = g_strdup(d->path);
	x->drive_path = g_strdup(d->drive_path);
	x->device = g_strdup(d->device);
	x->ident = g_strdup(d->ident);
	x->loop = d->loop;
	x->ejectable = d->ejectable && !d->loop && (d->optical || d->media == MEDIA_CARD || !d->can_poweroff);
	x->poweroff = d->can_poweroff;
	x->done = done;
	x->data = data;
	unmount_all(d, eject_unmounted, x);
}
