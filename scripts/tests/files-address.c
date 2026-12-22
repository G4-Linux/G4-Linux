/* SPDX-License-Identifier: GPL-2.0-or-later */
/* What Connect to Server makes of what people type, and its list of servers. From the repository:
 *   cc -std=gnu11 -Wall -Wextra -o T scripts/tests/files-address.c $(pkg-config --cflags --libs gtk+-3.0 gio-unix-2.0 x11) && XDG_CONFIG_HOME=EMPTY-FOLDER ./T */
#include "../../apps/files/server.c"

GList *windows;
void win_go(Win *w, GFile *l, gboolean h, GFile *s) { (void)w; (void)l; (void)h; (void)s; }

static int bad;
static void is(const char *typed, const char *want)
{
	const char *why;
	g_autofree char *got = server_address(typed, &why);
	gboolean ok = !g_strcmp0(got, want) && (got != NULL) == (why == NULL);
	printf("%s “%s”: %s\n", ok ? "PASS" : "FAIL", typed, got ? got : why ? why : "nothing said");
	bad += !ok;
}

int main(void)
{
	is("nas.local", "sftp://nas.local/");
	is("  me@10.0.0.4 ", "sftp://me@10.0.0.4/");
	is("SSH://me@host:2222/srv/My Files", "sftp://me@host:2222/srv/My%20Files");
	is("sftp://h/a%20b", "sftp://h/a%20b");
	is("smb://nas/share", "smb://nas/share");
	is("\\\\nas\\share", "smb://nas/share");
	is("https://dav.example.org/f", "davs://dav.example.org/f");
	is("sftp://[fe80::1]/x", "sftp://[fe80::1]/x");
	is("sftp://me:secret@host/", NULL);
	is("gopher://host/", NULL);
	is("sftp://", NULL);
	is("sftp:///etc", NULL);
	is("", NULL);
	is("two words", NULL);
	for (int i = 0; i < 12; i++) {
		g_autofree char *u = g_strdup_printf("sftp://h%d/", i);
		servers_note(u, TRUE);
	}
	servers_note("sftp://h5/", TRUE);
	servers_note("sftp://h11/", FALSE);
	GPtrArray *a = servers_load();
	gboolean ok = a->len == 9 && !strcmp(a->pdata[0], "sftp://h5/") && !strcmp(a->pdata[1], "sftp://h10/");
	printf("%s servers: ten kept, the newest first, none twice, one removed\n", ok ? "PASS" : "FAIL");
	g_ptr_array_unref(a);
	return bad || !ok;
}
