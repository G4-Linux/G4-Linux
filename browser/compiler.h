/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * JavaScript's compiler (WebKit's Baseline JIT): when the Browser asks for it, and the way back from it.
 *
 * It's off in the engine; the Browser asks for it in the environment of the page processes started from then on.
 * settings.ini has the person's choice, compiler= under [engine]:
 *   auto    functions that run often in a short time are compiled; not on a Mac with two processors, until
 *           one has shown that code made on one is seen by the other, and not with little memory, since it takes some
 *   always  every function that has run a few times, whatever the memory. Only for whoever writes it here: the Settings
 *           don't offer it, since most pages take longer with it on a G4 at 1 GHz, on later visits too
 *   off     none
 * Nothing chosen: COMPILER_DEFAULT.
 * G4_BROWSER_COMPILER= has the same three for one start, on any Mac. JSC_useBaselineJIT in the Browser's own
 * environment is left as it is. An engine without the compiler ignores all of it.
 *
 * When a page's process crashes with the compiler on, it may have been the compiler. So:
 *   the first time    pages start without it until the Browser is opened again, and the page is opened once more
 *   crashes again so  the same page, soon after and without the compiler: that wasn't it. It's back on, nothing is noted
 *   a second time     within a week, with the same engine: off until the engine changes, which every update of it does
 *   ended from outside  what's known a moment later (pageends.h): the page's process was ended by signal 9 and had no last word.
 *                     A fault in compiled code leaves one. It's back on, and nothing is noted
 * The person's choice stays as it is throughout. A page that's ended for want of memory doesn't count. */
#include <dlfcn.h>
#include <glib/gstdio.h>
#include <string.h>

#define COMPILER_DEFAULT COMPILER_AUTO     /* (measured on a G4 at 1 GHz: busy pages up to a quarter faster, one short page 2 % slower) */
#define COMPILER_LEAST_MB 384              /* (MemTotal, which is a little less than what's built in) */
#define COMPILER_WEEK (7 * 24 * 3600)
#define COMPILER_SAME 5                    /* seconds: tabs that share a process all hear of its one crash */

typedef enum { COMPILER_OFF, COMPILER_AUTO, COMPILER_ALWAYS } CompilerMode;
typedef enum { COMPILER_UNTOUCHED, COMPILER_RESTS, COMPILER_STAYS_OFF } CompilerVerdict;

static struct {
	gboolean on;               /* page processes started now have it */
	gboolean rests;            /* off until the Browser is opened again */
	gint64 crashed;            /* when a crash was last counted, by the steady clock, seconds */
	CompilerVerdict verdict;   /* and what came of it */
	int counted;               /* how many processes that ended had a part in it */
} compiler;

/* The engine in use, by its file's size and time: an update of it is another one. Asked for once, at the start: later the
 * file may be a newer one than the one that runs. */
static const char *compiler_engine(void *in_it)
{
	static char name[48];
	Dl_info lib;
	GStatBuf st;
	if (!*name && in_it && dladdr(in_it, &lib) && lib.dli_fname && g_stat(lib.dli_fname, &st) == 0)
		g_snprintf(name, sizeof name, "%" G_GINT64_FORMAT "-%" G_GINT64_FORMAT, (gint64)st.st_size, (gint64)st.st_mtime);
	return *name ? name : "unknown";
}

static CompilerMode compiler_word(const char *s, CompilerMode otherwise)
{
	return !s || !*s ? otherwise : !strcmp(s, "always") ? COMPILER_ALWAYS :
	       !strcmp(s, "off") || !strcmp(s, "false") || !strcmp(s, "0") ? COMPILER_OFF : COMPILER_AUTO;
}

/* What the pages started from now on get; path: settings.ini. */
static CompilerMode compiler_mode(const char *path)
{
	if (compiler.rests)
		return COMPILER_OFF;
	const char *env = g_getenv("G4_BROWSER_COMPILER");
	if (env && *env)
		return compiler_word(env, COMPILER_AUTO);
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *choice = NULL, *off = NULL, *mem = NULL;
	if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) {
		choice = g_key_file_get_string(k, "engine", "compiler", NULL);
		off = g_key_file_get_string(k, "engine", "compiler-off", NULL);
	}
	if ((off && !strcmp(off, compiler_engine(NULL))) || g_get_num_processors() > 1)
		return COMPILER_OFF;
	CompilerMode m = compiler_word(choice, COMPILER_DEFAULT);
	if (m != COMPILER_AUTO)
		return m;
	const char *total = g_file_get_contents("/proc/meminfo", &mem, NULL, NULL) ? strstr(mem, "MemTotal:") : NULL;
	return total && g_ascii_strtoull(total + strlen("MemTotal:"), NULL, 10) >= COMPILER_LEAST_MB * 1024 ? m : COMPILER_OFF;
}

/* jit: machine code is wanted at all (the "Fast JavaScript engine" in the menu). */
static void compiler_apply(const char *path, gboolean jit)
{
	static int theirs = -1;    /* asked for in the person's own environment: left as it is */
	if (theirs < 0)
		theirs = g_getenv("JSC_useBaselineJIT") != NULL;
	if (theirs)
		return;
	CompilerMode m = jit ? compiler_mode(path) : COMPILER_OFF;
	compiler.on = m != COMPILER_OFF;
	if (m == COMPILER_OFF) {
		g_unsetenv("JSC_useBaselineJIT");
		g_unsetenv("WEBKIT_COMPILER_SHARE_KB");
		g_unsetenv("WEBKIT_COMPILER_TIMES");
		g_unsetenv("JSC_thresholdForJITAfterWarmUp");
		return;
	}
	g_setenv("JSC_useBaselineJIT", "true", TRUE);
	/* Compiled is what gets through 2,000 steps again and again while all functions together did only so many that this, times the
	 * size of the function's bytecode, is 4 KB at most, and that four times in a row, a large function more often (WebKit patch 0280
	 * says why); or always, after 500 steps. (A call counts 15 steps, a turn of a loop one.) */
	g_setenv("WEBKIT_COMPILER_SHARE_KB", m == COMPILER_ALWAYS ? "0" : "4", TRUE);
	if (m == COMPILER_ALWAYS)
		g_unsetenv("WEBKIT_COMPILER_TIMES");
	else
		g_setenv("WEBKIT_COMPILER_TIMES", "4", TRUE);
	g_setenv("JSC_thresholdForJITAfterWarmUp", m == COMPILER_ALWAYS ? "500" : "2000", TRUE);
}

static void compiler_note(const char *path, const char *key, const char *value)
{
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *dir = g_path_get_dirname(path);
	g_key_file_load_from_file(k, path, G_KEY_FILE_KEEP_COMMENTS, NULL);
	if (value)
		g_key_file_set_string(k, "engine", key, value);
	else if (!g_key_file_remove_key(k, "engine", key, NULL))
		return;
	g_mkdir_with_parents(dir, 0700);
	g_key_file_save_to_file(k, path, NULL);
}

/* A page's process that had the compiler has crashed. now: the time of day, for the week, which outlasts the Browser; steady: a clock that nobody sets, for this run of it. In seconds. */
static CompilerVerdict compiler_crashed(const char *path, gint64 now, gint64 steady)
{
	if (compiler.verdict != COMPILER_UNTOUCHED && steady - compiler.crashed <= COMPILER_SAME)
		return compiler.verdict;
	g_autoptr(GKeyFile) k = g_key_file_new();
	g_autofree char *before = NULL;
	if (g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL))
		before = g_key_file_get_string(k, "engine", "compiler-crash", NULL);
	char *engine = NULL;
	gint64 then = before ? g_ascii_strtoll(before, &engine, 10) : 0;
	gboolean second = then && *engine == ' ' && !strcmp(engine + 1, compiler_engine(NULL)) && now >= then && now - then < COMPILER_WEEK;
	if (second) {
		compiler_note(path, "compiler-off", compiler_engine(NULL));
	} else {
		g_autofree char *one = g_strdup_printf("%" G_GINT64_FORMAT " %s", now, compiler_engine(NULL));
		compiler_note(path, "compiler-crash", one);
	}
	compiler.rests = TRUE;
	compiler.crashed = steady;
	compiler.counted = 0;
	return compiler.verdict = second ? COMPILER_STAYS_OFF : COMPILER_RESTS;
}

/* The page crashed again without it: what was counted for it is taken back. */
static void compiler_cleared(const char *path)
{
	compiler_note(path, compiler.verdict == COMPILER_STAYS_OFF ? "compiler-off" : "compiler-crash", NULL);
	compiler.rests = FALSE;
	compiler.crashed = 0;
	compiler.verdict = COMPILER_UNTOUCHED;
}

/* One of the processes counted for it was ended from outside: TRUE if there was no other, and it's taken back. */
static gboolean compiler_acquitted(const char *path)
{
	if (!compiler.rests || compiler.counted < 1 || --compiler.counted)
		return FALSE;
	compiler_cleared(path);
	return TRUE;
}
