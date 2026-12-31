/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * diskcheck.h: the disk G4 Linux is on has an error noted on it, so a restart is due, for the start checks and mends it.
 * (A part of g4-shell.c.)
 *
 * ext4 counts its errors on the disk itself, until e2fsck has looked at it (/sys/fs/ext4/DISK/errors_count). Nothing else
 * says so: the Mac goes on as if all was well, and what's damaged may grow. So there's a notification, once from each start
 * on. If the start's check didn't clear the errors, another restart won't either: then it says so, and what to do.
 *
 * With a kernel that lacks patch 0132 it says nothing: after an error on the disk, and with a deleted file still in use at the
 * restart, such a kernel doesn't mount the disk again. It's told by the patch's own words in the kernel's file, which is only
 * read when there is an error. */
#include <sys/sysmacros.h>
#include <sys/utsname.h>

#define DISKCHECK_WORDS "left to the next mount or e2fsck"

typedef enum { DISK_FINE, DISK_SAID, DISK_RESTART, DISK_NOT_MENDED } DiskSay;

static gboolean disk_kernel(const char *vmlinux)
{
	GMappedFile *m = g_mapped_file_new(vmlinux, FALSE, NULL);
	gboolean has = m && g_mapped_file_get_length(m) &&
		memmem(g_mapped_file_get_contents(m), g_mapped_file_get_length(m), DISKCHECK_WORDS, strlen(DISKCHECK_WORDS));
	if (m)
		g_mapped_file_unref(m);
	return has;
}

/* How many errors are noted; -1: it isn't ext4, or this can't be known. */
static long disk_errors(void)
{
	struct stat st;
	const char *file = g_getenv("G4_DISK_ERRORS");       /* (for the tests) */
	g_autofree char *path = NULL, *text = NULL;
	if (!file) {
		if (stat("/", &st))
			return -1;
		g_autofree char *dev = g_strdup_printf("/sys/dev/block/%u:%u", major(st.st_dev), minor(st.st_dev));
		g_autofree char *to = g_file_read_link(dev, NULL), *name = to ? g_path_get_basename(to) : NULL;
		if (!name)
			return -1;
		file = path = g_strdup_printf("/sys/fs/ext4/%s/errors_count", name);
	}
	return g_file_get_contents(file, &text, NULL, NULL) && g_ascii_isdigit(*text) ? strtol(text, NULL, 10) : -1;
}

/* kept: a file with the start (boot) in which it was said last; it's there as long as there are errors. */
static DiskSay disk_say(long errors, const char *boot, const char *kept)
{
	g_autofree char *said = NULL;
	if (errors < 0)
		return DISK_SAID;
	if (!errors) {
		g_unlink(kept);
		return DISK_FINE;
	}
	gboolean before = g_file_get_contents(kept, &said, NULL, NULL);
	if (before && !strcmp(g_strstrip(said), boot))
		return DISK_SAID;
	g_autofree char *dir = g_path_get_dirname(kept);
	g_mkdir_with_parents(dir, 0700);
	g_file_set_contents(kept, boot, -1, NULL);
	return before ? DISK_NOT_MENDED : DISK_RESTART;
}

static void disk_act(const char *key, gpointer say)
{
	(void)key;
	if (GPOINTER_TO_INT(say) == DISK_RESTART)
		on_restart(NULL, NULL);
	else
		run("g4-help");
}

static gboolean disk_look(gpointer again)
{
	static const char *const restart[] = {"default", N_("Restart…"), NULL}, *const help[] = {"default", N_("Help"), NULL};
	g_autofree char *boot = NULL, *kept = g_build_filename(g_get_user_config_dir(), "g4linux", "disk-errors", NULL);
	long errors = disk_errors();
	if (errors > 0) {
		struct utsname u;
		const char *test = g_getenv("G4_DISK_KERNEL");       /* (for the tests) */
		g_autofree char *vmlinux = test ? g_strdup(test) : uname(&u) ? NULL : g_strdup_printf("/boot/vmlinux-%s", u.release);
		if (!vmlinux || !disk_kernel(vmlinux))
			return G_SOURCE_REMOVE;
	}
	if (!g_file_get_contents("/proc/sys/kernel/random/boot_id", &boot, NULL, NULL))
		return G_SOURCE_REMOVE;
	DiskSay say = disk_say(errors, g_strstrip(boot), kept);
	if (say == DISK_RESTART || say == DISK_NOT_MENDED) {
		g_autofree char *mend = g_strdup_printf(_("Something on it isn’t right. Restart your %s when it suits you: it checks and mends the disk while it starts. That can take some minutes."), machine_kind());
		g_autoptr(GdkPixbuf) icon = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "drive-harddisk", 40, GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
		note_send(0, _("Disk"), say == DISK_RESTART ? _("Your disk needs a check") : _("Your disk still isn’t right"),
			  say == DISK_RESTART ? mend : _("The check at the start didn’t mend it, or something new went wrong. Copy what you need to another disk, and write to us with Help Improve G4 Linux."),
			  icon, say == DISK_RESTART ? restart : help, -1, 0, disk_act, GINT_TO_POINTER(say), NULL);
	}
	if (!again)
		g_timeout_add_seconds(600, disk_look, GINT_TO_POINTER(1));
	return again != NULL;
}
