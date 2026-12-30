#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Programs' last words (shell/lastwords.h): what programs started from the Dock say on stderr is kept, 64 KB each at most, for their
owner only; one that says nothing leaves nothing; and none is held up or ended by it, even when the shell ends first. With the
shell's own code in a small program. Needs a C compiler and GLib, no screen. last-words.py"""
import os, stat, subprocess, sys, tempfile, time
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.realpath(__file__)))); bad = 0; MAX = 65536


def ok(what, right, said=""):
    global bad
    bad += not right
    print(("ok: " if right else "FAIL: ") + what + ("" if right else f" ({said})"), flush=True)


with tempfile.TemporaryDirectory() as T:
    open(T + "/t.c", "w").write('''#define _GNU_SOURCE
#define WORDS_SOON 1
#define WORDS_LATER 2
#include "lastwords.h"
#include <stdio.h>
static gboolean line(int fd, GIOCondition c, gpointer loop)
{
	(void)fd; (void)c;
	char s[4096];
	if (!fgets(s, sizeof s, stdin)) { g_main_loop_quit(loop); return G_SOURCE_REMOVE; }
	s[strcspn(s, "\\n")] = 0;
	if (*s == '?') { g_autofree char *n = words_name(s + 1); puts(n ? n : "-"); }
	else { words_run(s); puts("started"); }
	fflush(stdout);
	return G_SOURCE_CONTINUE;
}
int main(void)
{
	setvbuf(stdin, NULL, _IONBF, 0);
	GMainLoop *l = g_main_loop_new(NULL, FALSE);
	g_unix_fd_add(0, G_IO_IN | G_IO_HUP, line, l);
	g_main_loop_run(l);
}
''')
    flags = subprocess.run(["pkg-config", "--cflags", "--libs", "glib-2.0"], capture_output=True, text=True).stdout.split()
    subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-O1", "-g", "-fsanitize=address,undefined", "-I", R + "/shell", "-o", T + "/t", T + "/t.c", *flags], check=True)
    os.mkdir(T + "/home"); os.mkdir(T + "/bin"); D = T + "/cache/g4linux/last-words"

    def program(name, text):
        open(f"{T}/bin/{name}", "w").write("#!/usr/bin/env python3\nimport os, sys, time\nT = " + repr(T) + "\n" + text); os.chmod(f"{T}/bin/{name}", 0o755)

    env = dict(os.environ, HOME=T + "/home", XDG_CACHE_HOME=T + "/cache", PATH=T + "/bin:" + os.environ["PATH"], ASAN_OPTIONS="detect_leaks=0")
    shell = subprocess.Popen([T + "/t"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env)

    def ask(s):
        shell.stdin.write(s + "\n"); shell.stdin.flush()
        return shell.stdout.readline().strip()

    def words(name):
        try: return open(f"{D}/{name}", encoding="utf-8").read()
        except FileNotFoundError: return None

    def within(seconds, what):
        end = time.time() + seconds
        while time.time() < end and not what(): time.sleep(.05)
        return what()

    def done(name): return within(20, lambda: os.path.exists(f"{T}/{name}.done")) and (os.unlink(f"{T}/{name}.done"), time.sleep(.5))
    END = "\nopen(T + '/' + os.path.basename(sys.argv[0]) + '.done', 'w').close()\n"

    names = {"g4-files": "g4-files", "exec g4-today --toggle": "g4-today", "/usr/bin/gimp-2.10 %U": "gimp-2.10", "env LANG=C MOZ=1 browser -new": "browser", "LANG=C mail": "mail",
             "python3 /usr/bin/thing.py x": "thing.py", "pgrep -x picom >/dev/null || exec picom --config /x": "picom", "g4-terminal --title='A B' -x iwctl": "g4-terminal",
             "../../etc/passwd": "passwd", "'a b'": "-", ".hidden": "-", "a$(id)": "-", "'open": "-", "": "-"}
    got = {c: ask("?" + c) for c in names}
    ok(f"{len(names)} commands: each program's name, or none", got == names, {c: g for c, g in got.items() if g != names[c]})

    program("quiet", "print('on stdout only')" + END); ask("quiet"); done("quiet")
    ok("one that says nothing: no file, no folder", not os.path.exists(T + "/cache"), subprocess.run(["find", T + "/cache"], capture_output=True, text=True).stdout)
    program("falls", "sys.stderr.write('can\\'t open the thing\\nGoodbye\\n')" + END + "os.abort()\n"); ask("falls"); done("falls")
    ok("one that says why and falls over: both lines", (words("falls") or "").startswith("can't open the thing\nGoodbye\n"), words("falls"))   # (some sh add "Aborted")
    ok("...for its owner only", [stat.S_IMODE(os.stat(p).st_mode) for p in (D, D + "/falls")] == [0o700, 0o600])
    program("falls", "pass" + END); ask("falls"); done("falls")
    ok("started again, silent: the old words are gone", words("falls") is None and os.listdir(D) == [], os.listdir(D))

    program("much", "for i in range(20000): os.write(2, b'line %d\\n' % i)" + END); ask("much"); done("much"); w = words("much") or ""
    ok(f"200 KB in one go: the last {len(w)} bytes, from the start of a line", MAX - 100 < len(w) <= MAX and w.startswith("line ") and w.endswith("\nline 19999\n"), (len(w), w[:20], w[-20:]))
    program("flood", """n = 0
for i in range(400000):
    try: os.write(2, b'line %d of a flood that nobody can read as fast as it comes\\n' % i)
    except BlockingIOError: n += 1
time.sleep(.5); os.write(2, b'the end\\n')""" + END); t = time.time(); ask("flood"); done("flood"); w = words("flood") or ""
    ok(f"25 MB in one go: not held up ({time.time() - t:.1f} s), the last {len(w)} bytes", MAX - 200 < len(w) <= MAX and w.endswith("\nthe end\n"), (len(w), w[-60:]))

    program("talks", "for i in range(60): sys.stderr.write('%d ' % i + 'x' * 3000 + '\\n'); sys.stderr.flush(); time.sleep(.1)" + END); ask("talks")
    ok("one that talks on: its words are there while it runs", within(4, lambda: words("talks")) and not os.path.exists(T + "/talks.done"))
    most, writes, last = 0, 0, None
    while not os.path.exists(T + "/talks.done"):
        s = os.stat(D + "/talks"); most = max(most, s.st_size); writes += s.st_ino != last; last = s.st_ino; time.sleep(.02)
    done("talks"); w = words("talks")
    ok(f"...never more than 64 KB ({most}), and written now and then ({writes} times in 6 s)", most <= MAX and writes <= 5 and w.splitlines()[-1].startswith("59 "), (most, writes))

    program("twice", "sys.stderr.write(sys.argv[1] + ' here\\n'); sys.stderr.flush(); time.sleep(float(sys.argv[2])); sys.stderr.write(sys.argv[1] + ' ends\\n')\nsys.stderr.flush()" + END)
    ask("twice one 1.5"); time.sleep(.6); ask("twice two 0.1"); done("twice"); done("twice")
    ok("a second copy while the first still runs: both", words("twice") == "one here\ntwo here\ntwo ends\none ends\n", words("twice"))

    before = len(os.listdir(f"/proc/{shell.pid}/fd"))
    for i in range(100): ask("quiet")
    time.sleep(1); within(20, lambda: len(os.listdir(f"/proc/{shell.pid}/fd")) <= before)
    ok("a hundred starts leave no open file behind", len(os.listdir(f"/proc/{shell.pid}/fd")) <= before, (before, os.listdir(f"/proc/{shell.pid}/fd")))

    program("outlives", """sys.stderr.write('before\\n'); sys.stderr.flush()
while os.path.exists('/proc/%s' % sys.argv[1]): time.sleep(.05)
lost = 0
for i in range(100000):
    try: os.write(2, b'nobody listens\\n')
    except BlockingIOError: lost += 1
open(T + '/lost', 'w').write(str(lost))""" + END); ask(f"outlives {shell.pid}"); within(5, lambda: words("outlives"))
    shell.kill(); shell.wait()
    ok("the shell ends first: the program says 1.5 MB more to nobody, and isn't held up or ended", done("outlives") and int(open(T + "/lost").read()) > 1000)
    ok("...what it had said by then is there", words("outlives") == "before\n", words("outlives"))
print(f"{bad} faults")
sys.exit(bool(bad))
