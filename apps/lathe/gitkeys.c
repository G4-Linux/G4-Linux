/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The settings a project's own .git/config may have without a question. Many of git's settings
 * name a program for it to run, or a place to send things, and new ones come with new versions
 * (config hooks did); so the list is of what's harmless, and all the rest asks. Checked against
 * Documentation/config and the source of git 2.56.1, the version G4 Linux has. */
#include "gitkeys.h"

#include <string.h>

gboolean git_address_plain(const char *v)
{
	static const char *const schemes[] = {"https://", "http://", "ssh://", "git://"};
	for (const char *p = v; *p; p++)
		if ((guchar)*p < 0x20 || *p == 0x7f)
			return FALSE;
	if (strstr(v, "::"))
		return FALSE;
	for (guint i = 0; i < G_N_ELEMENTS(schemes); i++)
		if (g_str_has_prefix(v, schemes[i])) {
			const char *host = v + strlen(schemes[i]);
			return *host && *host != '-' && *host != '/' && !strstr(host, "@-");
		}
	if (strstr(v, "://"))                           /* (another kind: git looks for a program to do it) */
		return FALSE;
	/* name@host:path, as ssh has it: the colon comes before any slash */
	gsize n = strcspn(v, ":/");
	return n > 0 && v[n] == ':' && v[n + 1] && *v != '-' && !strstr(v, "@-");
}

/* The name of a remote ("origin"), or "." for this project itself */
static gboolean remote_name(const char *v)
{
	if (!strcmp(v, "."))
		return TRUE;
	if (!g_ascii_isalnum(*v))
		return FALSE;
	for (const char *p = v; *p; p++)
		if (!g_ascii_isalnum(*p) && !strchr("._-", *p))
			return FALSE;
	return !strstr(v, "..");
}

gboolean git_key_harmless(const char *key, const char *value, const char *top, const char *git_dir)
{
	/* (git gives the section and the last part in small letters; what's between is as written) */
	static const char *const fine[] = {
		"core.repositoryformatversion", "core.bare", "core.filemode", "core.ignorecase", "core.precomposeunicode", "core.symlinks",
		"core.logallrefupdates", "core.autocrlf", "core.eol", "core.safecrlf", "core.quotepath", "core.whitespace", "core.abbrev",
		"core.compression", "core.loosecompression", "core.trustctime", "core.checkstat", "core.preloadindex", "core.untrackedcache",
		"core.protecthfs", "core.protectntfs", "core.hidedotfiles", "core.sharedrepository", "core.sparsecheckout",
		"core.sparsecheckoutcone", "core.commitgraph", "core.multipackindex", "core.splitindex", "index.version",
		"extensions.objectformat", "extensions.worktreeconfig", "extensions.preciousobjects", "extensions.relativeworktrees",
		"user.name", "user.email", "user.signingkey", "user.useconfigonly", "author.name", "author.email", "committer.name", "committer.email",
		"init.defaultbranch", "pull.rebase", "pull.ff", "push.default", "push.autosetupremote", "push.followtags", "fetch.prune",
		"fetch.prunetags", "branch.autosetupmerge", "branch.autosetuprebase", "branch.sort", "rerere.enabled", "diff.algorithm", "diff.renames",
		"merge.conflictstyle", "gc.auto", "lfs.repositoryformatversion", "gui.wmstate", "gui.geometry", NULL};
	static const char *const branch[] = {"merge", "rebase", "description", NULL};
	static const char *const remote[] = {"fetch", "push", "prune", "prunetags", "tagopt", "mirror", "skipdefaultupdate", "skipfetchall", NULL};
	if (g_strv_contains(fine, key))
		return TRUE;
	if (!strcmp(key, "core.fsmonitor"))             /* (off; anything else can be a program) */
		return !strcmp(value, "false") || !strcmp(value, "0");
	if (!strcmp(key, "core.worktree")) {            /* (a submodule's points back at its own folder) */
		if (!top || !git_dir || !*value)
			return FALSE;
		g_autofree char *to = g_canonicalize_filename(value, git_dir), *here = g_canonicalize_filename(top, "/");
		return !strcmp(to, here);
	}
	if (!strcmp(key, "remote.pushdefault"))
		return remote_name(value);
	const char *dot = strchr(key, '.'), *last = strrchr(key, '.');
	if (!dot || last == dot)
		return FALSE;
	last++;
	if (g_str_has_prefix(key, "branch."))
		return !strcmp(last, "remote") || !strcmp(last, "pushremote") ? remote_name(value) : g_strv_contains(branch, last);
	if (g_str_has_prefix(key, "remote.")) {
		g_autofree char *name = g_strndup(dot + 1, (gsize)(last - 1 - dot - 1));
		if (!remote_name(name))                 /* (the name can be used as an address) */
			return FALSE;
		return !strcmp(last, "url") || !strcmp(last, "pushurl") ? git_address_plain(value) : g_strv_contains(remote, last);
	}
	if (g_str_has_prefix(key, "submodule."))
		return !strcmp(last, "url") ? git_address_plain(value) : !strcmp(last, "active");
	return FALSE;
}
