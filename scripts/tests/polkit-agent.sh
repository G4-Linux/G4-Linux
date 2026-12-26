#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# The password prompt's agent (g4-polkit-agent.c, built into a test with AddressSanitizer; no polkitd,
# nobody asked): a request cancelled in the very moment its window answers; and whose name the prompt
# gives, for programs of ours and for ones that only call themselves that; and polkit's own words, its command
# line only where the name doesn't say what's to run.
#   scripts/tests/polkit-agent.sh [AGENTDIR]      (default apps/polkit), in the forge VM, not as root
[ "$(uname)" = Linux ] || { echo "run this in the forge VM (bin/forge run)"; exit 2; }
cd "$(dirname "$0")/../.."
SRC=$(realpath "${1:-apps/polkit}"); T=$(mktemp -d /var/tmp/polkit-agent.XXXXXX); trap 'rm -rf --one-file-system "$T"' EXIT
mkdir -p $T/bin $T/data/applications
printf '#!/bin/sh\nsleep 0.3\necho cancel\nsleep 1\n' > $T/dialog; chmod +x $T/dialog
cp /bin/sleep $T/bin/g4-store; cp /bin/sleep $T/bin/thing
printf '[Desktop Entry]\nType=Application\nName=Software Update\nExec=%s/bin/thing\n' $T > $T/data/applications/thing.desktop
printf 'import time\ntime.sleep(60)\n' > $T/bin/script.py
cat > $T/t.c <<'C'
#define main agent_main
#include "g4-polkit-agent.c"
#undef main
static int bad;
static void name(const char *what, const char *action, const char *program, const char *message, GPid pid, const char *want)
{
	PolkitDetails *d = polkit_details_new();
	g_autofree char *p = g_strdup_printf("%d", pid);
	if (program) polkit_details_insert(d, "program", program);
	if (pid) polkit_details_insert(d, "polkit.subject-pid", p);
	g_autofree char *got = who_asks(action, d, message);
	gboolean ok = !strcmp(got, want);
	printf(ok ? "   ok: %s: %s\n" : "   FAILED: %s: %s, not %s\n", what, got, want);
	bad |= !ok;
	g_object_unref(d);
}
static void words(const char *what, const char *action, const char *program, const char *message, const char *want)
{
	PolkitDetails *d = polkit_details_new();
	if (program) polkit_details_insert(d, "program", program);
	g_autofree char *got = words_for(action, d, message);
	gboolean ok = !g_strcmp0(got, want);
	printf(ok ? "   ok: %s: %s\n" : "   FAILED: %s: %s, not %s\n", what, got ? got : "nothing under it", want ? want : "nothing");
	bad |= !ok;
	g_object_unref(d);
}
static GPid start(char **argv) { GPid p = 0; g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, &p, NULL); g_usleep(400000); return p; }
static GCancellable *can;
static int answered;
static void done(GObject *o, GAsyncResult *r, gpointer u) { (void)o; (void)u; g_autoptr(GError) e = NULL; g_task_propagate_boolean(G_TASK(r), &e); answered++; }
static gboolean together(gpointer u) { (void)u; g_usleep(700000); g_cancellable_cancel(can); return G_SOURCE_REMOVE; }
int main(int argc, char **argv)
{
	(void)argc;
	const char *X = "org.freedesktop.policykit.exec", *T = argv[1];
	g_autofree char *fake = g_strdup_printf("%s/bin/g4-update", T), *fakesay = g_strdup_printf("needed to run `%s --yes' as the super user", fake);
	g_autofree char *store = g_strdup_printf("%s/bin/g4-store", T), *thing = g_strdup_printf("%s/bin/thing", T), *script = g_strdup_printf("%s/bin/script.py", T);
	g_autofree char *qfake = g_strdup_printf("“%s”", fake), *qstore = g_strdup_printf("“%s”", store), *qthing = g_strdup_printf("“%s”", thing), *qscript = g_strdup_printf("“%s”", script);
	setvbuf(stdout, NULL, _IOLBF, 0);
	name("our updater", X, "/usr/bin/g4-update", "needed to run `/usr/bin/g4-update --yes' as the super user", 0, "Software Update");
	name("our updater, by the message", X, NULL, "needed to run `/usr/bin/g4-update --yes' as the super user", 0, "Software Update");
	name("a g4-update of someone's own", X, fake, fakesay, 0, qfake);
	const char *ours = "Authentication is needed to run `/usr/bin/g4-update --yes' as the super user", *other = "Authentication is needed to run `/usr/bin/thing' as the super user";
	words("our updater", X, "/usr/bin/g4-update", ours, NULL);
	words("a g4-update of someone's own", X, fake, fakesay, fakesay);
	words("a program without a name", X, "/usr/bin/thing", other, other);
	words("what a program asks in its own words", "org.test", NULL, "Authentication is required to format a disk", "Authentication is required to format a disk");
	GPid a = start((char *[]){store, "60", NULL}), b = start((char *[]){thing, "60", NULL}), c = start((char *[]){"python3", script, NULL}), e = start((char *[]){"/bin/sleep", "60", NULL});
	name("a g4-store of someone's own, asking", "org.test", NULL, "", a, qstore);
	name("one with a menu entry of its own making", "org.test", NULL, "", b, qthing);
	name("a script of someone's own", "org.test", NULL, "", c, qscript);
	name("a system program with no name", "org.test", NULL, "", e, "A program");
	kill(a, SIGTERM); kill(b, SIGTERM); kill(c, SIGTERM); kill(e, SIGTERM);
	signal(SIGPIPE, SIG_IGN);
	GMainLoop *loop = g_main_loop_new(NULL, FALSE);
	PolkitAgentListener *l = g_object_new(g4_listener_get_type(), NULL);
	can = g_cancellable_new();
	initiate(l, "org.test", "message", "", NULL, "cookie", g_list_append(NULL, polkit_unix_user_new(getuid())), can, done, NULL);
	g_timeout_add(50, together, NULL);
	g_timeout_add(2500, (GSourceFunc)g_main_loop_quit, loop);
	fflush(stdout);
	g_main_loop_run(loop);
	printf(answered == 1 ? "   ok: cancelled as it was answered: one answer\n" : "   FAILED: %d answers\n", answered);
	return bad || answered != 1;
}
C
gcc -g -fsanitize=address,undefined -I"$SRC" -DDIALOG="\"$T/dialog\"" $(pkg-config --cflags polkit-agent-1) -o $T/t $T/t.c $(pkg-config --libs polkit-agent-1) > $T/build.log 2>&1 || { grep -m3 error $T/build.log; exit 2; }
XDG_DATA_HOME=$T/data ASAN_OPTIONS=detect_leaks=0 timeout 60 $T/t $T 2> $T/err; st=$?
grep -m1 SUMMARY $T/err | sed 's/^/   FAILED: /'
[ $st = 0 ] && echo "POLKIT AGENT: passed" || echo "POLKIT AGENT: FAILED"
exit $st
