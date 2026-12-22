/* SPDX-License-Identifier: GPL-2.0-or-later */
/* engine.h: the parts of g4-backup, G4 Linux's backup engine (libc only: it runs as root).
 *
 * On the backup disk, all inside one folder that belongs to root:
 *
 *   G4 Linux Backups/                       0700
 *     format                                "g4-backup 1"
 *     HOST-ID/                              one for each Mac (0755)
 *       key                                 the same as this Mac's /etc/g4linux/backup.key (0600)
 *       mac                                 its name, and a mark of its hardware
 *       000012_2026-12-22_10-15-00/         a finished backup: only ever made by renaming a .try-
 *         info  manifest  accounts  problems  damaged
 *         home/LOGIN/...                    each home folder, as it was
 *         system/etc/...                    the system's settings, if asked for
 *       .try-000013/                        a backup under way, or one cut short
 *       .deleting-000003/                   a backup being deleted
 *
 * Backups are in the order of their numbers, never of their dates: an old Mac with a flat clock battery
 * can start in 1970. A file that hasn't changed is a hard link to the last backup's. */
#pragma once
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <sys/fsuid.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* The tests' build keeps its settings, state and accounts under TESTROOT, and takes loop and
 * device-mapper disks, which the installed one never does. */
#ifndef TESTROOT
#define TESTROOT ""
#define TESTING 0
#else
#define TESTING 1
#endif
#define P(path) TESTROOT path

#define CONF P("/etc/g4linux/backup.conf")
#define STATE_DIR P("/var/lib/g4linux/backup")
#define RUN_DIR P("/run/g4-backup")
#define LOG_FILE P("/var/log/g4-backup.log")
#define VIEW RUN_DIR "/view"
#define FOLDER "G4 Linux Backups"
#define FORMAT "g4-backup 1\n"
#ifndef FIRST_UID
#define FIRST_UID 1000
#endif
#define LAST_UID 59999

enum { X_OK_ = 0, X_FAIL = 1, X_USAGE = 2, X_STOPPED = 3, X_BUSY = 4, X_NODISK = 5, X_EXISTS = 6, X_DAMAGED = 7, X_FULL = 8, X_POWER = 9,
       X_PARTLY = 10 /* restored, but for some of it */, X_WHOSE = 11 /* another account's, until an administrator links it */ };

struct passwd;

/* ---- util.c ---- */
typedef struct { char *key, *val; } KV;
typedef struct { KV *kv; int n; } Keys;
int keys_read_at(int dir, const char *path, Keys *k);      /* 0, or -1 */
const char *keys_get(const Keys *k, const char *key, const char *def);
long long keys_num(const Keys *k, const char *key, long long def);
void keys_set(Keys *k, const char *key, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int keys_write_at(int dir, const char *path, const Keys *k, mode_t mode);   /* whole, synced, renamed */
void keys_free(Keys *k);

typedef struct { char **v; int n, cap; } Strs;
void strs_add(Strs *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void strs_push(Strs *s, char *own);
void strs_free(Strs *s);

time_t wall(void);
long still_starting(void);                         /* the Mac's just been started: leave it alone for so many seconds more */
void *xmalloc(size_t n);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);
char *xasprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));     /* the log */
void complain(const char *fmt, ...) __attribute__((format(printf, 1, 2)));/* stderr and the log; kept in last_error */
extern char last_error[512];
char *path_escape(const char *raw);                /* control characters and \ as \ooo */
void path_unescape(char *s);
void rsync_unescape(char *s);                      /* rsync's own \#ooo */
int path_order(const char *a, const char *b);      /* the order a manifest is in */
int safe_rel(const char *p);                       /* a relative path with no . or .. in it */
int write_all(int fd, const void *b, size_t n);
int mkdirs(const char *path, mode_t mode);
int remove_tree_at(int dir, const char *name);     /* 0, or -1; never follows a link or leaves the disk */
int mounted_in(const char *path);                        /* another disk is mounted at PATH, or in it */
int home_waits(const char *home);                       /* fstab says a disk is to be mounted there, and it isn't */
void dirs_shut(const char *from, Strs *shut);       /* the folders in FROM their owner can't write in */
void dirs_lock(Strs *shut, const char *to);         /* and so in TO, now that all is in them */
int open_beneath(int dir, const char *rel, int flags);   /* no links on the way, and never out of DIR */
int open_ours(int dir, const char *rel);           /* a folder only root can have made or changed */

enum { READ_NO, READ_ALL, READ_HAND_ON };
int only_reading(int on);                          /* after giving up root (PR_SET_KEEPCAPS first): may read any file, and no more */

typedef struct { uint32_t s[4]; uint64_t len; unsigned char buf[64]; } MD5;
void md5_init(MD5 *m);
void md5_add(MD5 *m, const void *data, size_t n);
void md5_end(MD5 *m, unsigned char out[16]);
void md5_hex(const unsigned char d[16], char out[33]);
int md5_unhex(const char *s, unsigned char d[16]);

/* inode number -> a file's MD5. checked: it has been read back, and is that; stale: the Mac's was written to as it was copied */
typedef struct { uint64_t ino; unsigned char md5[16]; unsigned char used, checked, stale; } InoSum;
typedef struct { InoSum *v; size_t n, cap; } InoMap;
InoSum *ino_get(InoMap *m, uint64_t ino);
InoSum *ino_put(InoMap *m, uint64_t ino, const unsigned char md5[16]);
void ino_free(InoMap *m);

/* ---- disk.c ---- */
typedef struct {
	char dev[64], uuid[64], label[128], type[24], name[128], why[200];
	unsigned long long size;
	int external, usable, is_system;
	char ident[320];               /* which disk it is (ident.h), read with all this; "" if that can't be said */
	int old_words;                 /* its name, format and label are of a disk that was here before it */
} Disk;
int disks_list(Disk **out);
int disk_find(const char *uuid, Disk *out);        /* 0; -1 not here; -2 more than one */
extern Disk disk_used;                             /* the one disk_attach found */
int disk_attach(const char *uuid, int *readonly);  /* its folder's fd (and the working directory); -1: said why */
int disk_reads_still(void);
int disk_lost(void);                                   /* and says so, once */
int folder_open(int root, int make);               /* FOLDER on a mounted disk */
int disk_alive(int dir);
void disk_detach(void);
char *system_disk(void);                           /* the disk G4 Linux is on: sda */
typedef struct { dev_t dev; char *at, *type, *from; } Mounted;
int mounts_list(Mounted **out);                    /* what's mounted on this Mac (not in our own view of it) */
void mounts_free(Mounted *m, int n);
int under(const char *path, const char *top);      /* PATH is TOP, or in it */
FILE *mounts_open(void);
enum { SYSTEM_PATHS = 7 };
extern const char *const system_paths[SYSTEM_PATHS];   /* what's backed up of the system, when that's asked for */
void mounts_keep(const char *path);                /* a folder this works in: its disk can't be ejected meanwhile */
void mounts_keep_in(const char *path);             /* that, and each disk that's mounted in it */
int private_mounts(void);
int disk_readable(const Disk *k);                  /* a format files can be brought from */
int disk_open_ro(const Disk *k);                   /* its top folder, only to read; -1 */
void disk_close_ro(void);
int disk_reads(const Disk *k);                     /* is it still there? */
int disk_gone(void);                               /* the attached disk has been unplugged */
int fs_errors(void);                               /* ext4 has written down errors on it */

/* ---- snap.c ---- */
typedef struct { char name[32]; unsigned long seq; long long time; int problems, damaged; } Snap;
int snap_seq(const char *name, unsigned long *seq);     /* is it a finished backup's name? */
int snaps_list(int mac, Snap **out);                    /* in order, oldest first */
unsigned long next_seq(int mac);
int snap_delete(int mac, const char *name);
enum { NO_HOLD = -2 };
int snap_hold(int mac, const char *name, int alone);    /* its fd; -1: in use; NO_HOLD: nothing to lock */
double now_s(void);                                /* seconds, whatever the clock's set to */
int has_room(int mac, unsigned long long need, unsigned long long files);
int make_room(int mac, unsigned long long need, unsigned long long files, int *deleted, unsigned long long lack[2]);
/* How a line of a backup's "problems" begins when somebody's home folder wasn't there: make_room looks for it, in old backups too */
#define HOME_MISSING "The home folder of "

/* manifests */
typedef struct { FILE *f; char *line; size_t cap; char type; unsigned char md5[16]; long long size; char *path; int ended; MD5 sum; } Manifest;
int manifest_open(Manifest *m, int dir, const char *path);
int manifest_next(Manifest *m);                    /* 1; 0 at its proper end; -1 cut short or spoiled */
void manifest_close(Manifest *m);

/* ---- run.c ---- */
typedef struct { char *login, *home, *name; uid_t uid; gid_t gid; int gone; } User;    /* gone: no home folder */
int users_list(User **out);
int cmd_run(int automatic, int now);
int cmd_verify(const char *snap, int all, uid_t who);
int temp_name(const char *name);                   /* ".NAME.a1B2c3": as rsync calls what it hasn't finished */
int tick(void);                                    /* often, from long work: 0, or an exit status to stop with */
void job_alone(void);                              /* from now on it goes on whether anybody's waiting for it or not */
void job_state(const char *state);
extern int job_progress;
extern double job_fraction;
extern unsigned long long job_bytes, job_files;
int hash_file(int dir, const char *path, unsigned char md5[16], long long *size, int fresh);
int take_lock(int wait);
void state_save(Keys *k);
void state_disk(Keys *st, int mac);
int mac_open(int root, const Keys *conf);
extern char mac_name[256];                         /* the folder mac_open opened */
#define KEY_FILE P("/etc/g4linux/backup.key")
void gentle(int now);
int rsync_run(char **argv, int in, const char *prefix, FILE *sums, Strs *problems, int *full);
extern volatile sig_atomic_t stop_asked;

/* ---- accounts.c: whose a home folder in a backup is ---- */
typedef struct { char login[256], name[256]; uid_t uid; gid_t gid; } Old;
int accounts_in(int mac, const char *snap, Old **out);
int account_in(int mac, const char *snap, const struct passwd *p, Old *out);
int accounts_unlinked(int mac, Old **out);
int account_link(const char *login, uid_t uid, const struct passwd *p);
int cmd_link(int mac, const char *old, const char *to);

/* ---- restore.c ---- */
int cmd_browse(uid_t who);
int cmd_restore(int argc, char **argv, uid_t who);
struct passwd *account(uid_t uid, const char *login);

/* ---- import.c ---- */
typedef int (*Each)(int dir, const char *name, const char *rel, const struct stat *st, void *u);
int walk(int dir, const char *rel, dev_t dev, int depth, Each fn, void *u);     /* every name under DIR */
int cmd_import(int argc, char **argv);
int cmd_scan(void);
