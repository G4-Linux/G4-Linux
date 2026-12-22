/* SPDX-License-Identifier: GPL-2.0-or-later */
/* accounts.c: whose a home folder in a backup is.
 *
 * Login names and user numbers can both change hands: after a clean install, the person who was 1000 may be 1001,
 * and somebody else 1000. So a home folder in a backup is somebody's only if the login and the number it was made
 * with (the backup's own list of accounts) are both theirs now; or if an administrator has said that the old account
 * and the new one are the same person's (link), which is kept in LINKS: "MAC/LOGIN:UID=NEWLOGIN:NEWUID". */
#include "engine.h"

#include <pwd.h>

#define LINKS P("/etc/g4linux/backup-accounts")

static void old_add(Old **v, int *n, const char *login, uid_t uid, gid_t gid, const char *name)
{
	*v = xrealloc(*v, sizeof **v * (size_t)(*n + 1));
	Old *o = *v + (*n)++;
	snprintf(o->login, sizeof o->login, "%s", login);
	snprintf(o->name, sizeof o->name, "%s", name);
	o->uid = uid;
	o->gid = gid;
}

/* The accounts whose home folders are in a backup */
int accounts_in(int mac, const char *snap, Old **out)
{
	int n = 0;
	*out = NULL;
	char *p = xasprintf("%s/home", snap), *l = NULL;
	int home = open_ours(mac, p), dir = open_ours(mac, snap);
	free(p);
	int fd = dir < 0 ? -1 : openat(dir, "accounts", O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
	FILE *f = fd < 0 ? NULL : fdopen(fd, "r");
	struct stat st;
	size_t cap = 0;
	ssize_t len;
	while (home >= 0 && f && (len = getline(&l, &cap, f)) > 0) {       /* LOGIN:UID:GID:NAME */
		char *c[4] = {l, "", "", ""}, *e1, *e2;
		if (l[len - 1] != '\n')
			break;
		l[len - 1] = 0;
		int k = 1;
		for (; k < 4 && (c[k] = strchr(c[k - 1], ':')); k++)
			*c[k]++ = 0;
		if (k < 4 || !*c[1] || !*c[2] || !safe_rel(l) || strchr(l, '/') || strlen(l) >= sizeof (*out)->login)
			continue;
		unsigned long u = strtoul(c[1], &e1, 10), g = strtoul(c[2], &e2, 10);
		path_unescape(c[3]);
		if (!*e1 && !*e2 && u && u <= LAST_UID && !fstatat(home, l, &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode))
			old_add(out, &n, l, (uid_t)u, (gid_t)g, c[3]);
	}
	free(l);
	/* The list is lost: each home folder's owner is as good a word. */
	DIR *d = f || home < 0 ? NULL : fdopendir(dup(home));
	struct dirent *e;
	while (d && (e = readdir(d)))
		if (e->d_name[0] != '.' && strlen(e->d_name) < sizeof (*out)->login && !fstatat(home, e->d_name, &st, AT_SYMLINK_NOFOLLOW) &&
		    S_ISDIR(st.st_mode) && st.st_uid >= FIRST_UID && st.st_uid <= LAST_UID)
			old_add(out, &n, e->d_name, st.st_uid, st.st_gid, "");
	if (d)
		closedir(d);
	if (f)
		fclose(f);
	else if (fd >= 0)
		close(fd);
	if (home >= 0)
		close(home);
	if (dir >= 0)
		close(dir);
	return n;
}

static char *link_key(const char *login, uid_t uid)
{
	return xasprintf("%s/%s:%u", mac_name, login, (unsigned)uid);
}

/* Which account in a backup is P's. 1: found */
int account_in(int mac, const char *snap, const struct passwd *p, Old *out)
{
	Old *v;
	Keys k;
	int n = accounts_in(mac, snap, &v), found = 0;
	if (keys_read_at(AT_FDCWD, LINKS, &k))
		memset(&k, 0, sizeof k);
	char *me = xasprintf("%s:%u", p->pw_name, (unsigned)p->pw_uid);
	for (int linked = 0; linked < 2 && !found; linked++)
		for (int i = 0; i < n && !found; i++) {
			char *key = link_key(v[i].login, v[i].uid);
			if (linked ? !strcmp(keys_get(&k, key, ""), me) : !strcmp(v[i].login, p->pw_name) && v[i].uid == p->pw_uid) {
				*out = v[i];
				found = 1;
			}
			free(key);
		}
	free(me);
	free(v);
	keys_free(&k);
	return found;
}

/* The old accounts in this Mac's backups that are nobody's here now: how many, one of each */
int accounts_unlinked(int mac, Old **out)
{
	Snap *s;
	Keys k;
	int ns = snaps_list(mac, &s), n = 0;
	*out = NULL;
	if (keys_read_at(AT_FDCWD, LINKS, &k))
		memset(&k, 0, sizeof k);
	for (int i = ns - 1; i >= 0; i--) {
		Old *v;
		int m = accounts_in(mac, s[i].name, &v);
		for (int j = 0; j < m; j++) {
			struct passwd *p = account(0, v[j].login);
			int skip = p && p->pw_uid == v[j].uid;
			for (int q = 0; q < n; q++)
				skip |= !strcmp((*out)[q].login, v[j].login) && (*out)[q].uid == v[j].uid;
			char *key = link_key(v[j].login, v[j].uid);
			const char *to = keys_get(&k, key, "");
			char who[300];
			snprintf(who, sizeof who, "%.*s", (int)strcspn(to, ":"), to);
			struct passwd *q = *to ? account(0, who) : NULL;
			char *is = q ? xasprintf("%s:%u", q->pw_name, (unsigned)q->pw_uid) : NULL;
			skip |= is && !strcmp(is, to);
			free(is);
			free(key);
			if (!skip)
				old_add(out, &n, v[j].login, v[j].uid, v[j].gid, v[j].name);
		}
		free(v);
	}
	free(s);
	keys_free(&k);
	return n;
}

/* OLD's files (its login and number, in this Mac's folder on the disk) are P's from now on; or, without P, no more */
int account_link(const char *login, uid_t uid, const struct passwd *p)
{
	Keys k, out = {0};
	if (keys_read_at(AT_FDCWD, LINKS, &k))
		memset(&k, 0, sizeof k);
	char *key = link_key(login, uid);
	int had = 0;
	if (strpbrk(key, "=\n")) {          /* (a name from a disk: it would write a line of its own) */
		free(key);
		return -1;
	}
	for (int i = 0; i < k.n; i++)
		if (strcmp(k.kv[i].key, key))
			keys_set(&out, k.kv[i].key, "%s", k.kv[i].val);
		else
			had = 1;
	if (p)
		keys_set(&out, key, "%s:%u", p->pw_name, (unsigned)p->pw_uid);
	int r = p || had ? keys_write_at(AT_FDCWD, LINKS, &out, 0600) : -1;
	if (!r)
		say(p ? "the backups of %s (%u) are now %s's" : "the backups of %s (%u) are nobody's now", login, (unsigned)uid, p ? p->pw_name : "");
	free(key);
	keys_free(&k);
	keys_free(&out);
	return r;
}

/* link OLD[:UID] NEW, and unlink OLD[:UID] */
int cmd_link(int mac, const char *old, const char *to)
{
	char login[256];
	const char *c = strchr(old, ':');
	snprintf(login, sizeof login, "%.*s", (int)(c ? c - old : (long)strlen(old)), old);
	struct passwd *p = to ? account(0, to) : NULL;
	if (to && (!p || p->pw_uid < FIRST_UID || p->pw_uid > LAST_UID)) {
		complain("There's no account %s on this Mac.", to);
		return X_FAIL;
	}
	int did = 0;
	Old *v = NULL;
	Keys k;
	if (to) {
		struct passwd keep = *p;
		int n = accounts_unlinked(mac, &v);
		for (int i = 0; i < n; i++)
			if (!strcmp(v[i].login, login) && (!c || v[i].uid == (uid_t)strtoul(c + 1, NULL, 10)))
				did += !account_link(login, v[i].uid, &keep);
	} else if (!keys_read_at(AT_FDCWD, LINKS, &k)) {
		char *pre = xasprintf("%s/%s:", mac_name, login);
		for (int i = 0; i < k.n; i++)
			if (!strncmp(k.kv[i].key, pre, strlen(pre)) && (!c || !strcmp(k.kv[i].key + strlen(pre), c + 1)))
				did += !account_link(login, (uid_t)strtoul(k.kv[i].key + strlen(pre), NULL, 10), NULL);
		free(pre);
		keys_free(&k);
	}
	free(v);
	if (!did) {
		complain(to ? "There's no old account %s in the backups that isn't somebody's here already." : "No old account %s is linked.", login);
		return X_FAIL;
	}
	return 0;
}
