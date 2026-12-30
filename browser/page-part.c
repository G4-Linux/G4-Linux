/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * g4-page.so: WebKit loads it into each page's process. It tells the tab which process its page is in, by the number
 * WebKit has started it with (the first word after the program's name). WebKit itself doesn't tell, and the Browser wants to know
 * it exactly: giveway.h. It answers when the Browser asks whether the page is there: noanswer.h. It moves the process's
 * memory out when the Browser asks for that: putaway.h. And when the process ends by a fault it says where: lastwords.h. Nothing else. */
#define _GNU_SOURCE
#include <gio/gunixfdlist.h>
#include <stdlib.h>
#include <string.h>
#include <webkit2/webkit-web-extension.h>
#include "lastwords.h"
#include "putaway.h"

static int number;
static guint64 away_page;      /* the page whose tab asked for it */
static WebKitWebExtension *extension;
static GUnixFDList *last;      /* the file for its last words */

static void say(WebKitWebPage *page)
{
	webkit_web_page_send_message_to_view(page, webkit_user_message_new_with_fd_list("g4-process", g_variant_new_int32(number), last), NULL, NULL, NULL);
}

static void on_away(guint mb)
{
	WebKitWebPage *page = webkit_web_extension_get_page(extension, away_page);
	if (page)
		webkit_web_page_send_message_to_view(page, webkit_user_message_new("g4-away", g_variant_new_int32(mb)), NULL, NULL, NULL);
}

static gboolean on_asked(WebKitWebPage *page, WebKitUserMessage *m, gpointer unused)
{
	(void)unused;
	const char *what = webkit_user_message_get_name(m);
	if (!strcmp(what, "g4-there")) {
		webkit_web_page_send_message_to_view(page, webkit_user_message_new("g4-here", NULL), NULL, NULL, NULL);
	} else if (!strcmp(what, "g4-put-away")) {
		away_page = webkit_web_page_get_id(page);
		if (!away_start(on_away))
			on_away(0);
	} else if (!strcmp(what, "g4-stay")) {
		away_stop();
	} else {
		return FALSE;
	}
	return TRUE;
}

static void on_page(WebKitWebExtension *e, WebKitWebPage *page, gpointer unused)
{
	(void)e; (void)unused;
	say(page);
	/* (Once more with each document: a page that goes to another site may get another process, and at first the tab doesn't listen to that one.) */
	g_signal_connect(page, "document-loaded", G_CALLBACK(say), NULL);
	g_signal_connect(page, "user-message-received", G_CALLBACK(on_asked), NULL);
}

G_MODULE_EXPORT void webkit_web_extension_initialize(WebKitWebExtension *e)
{
	g_autofree char *s = NULL;
	gsize len = 0;
	extension = e;
	if (g_file_get_contents("/proc/self/cmdline", &s, &len, NULL) && strlen(s) + 1 < len)
		number = atoi(s + strlen(s) + 1);
	if (number <= 0)
		return;
	int words = last_words_start();
	if (words >= 0) {
		last = g_unix_fd_list_new();
		g_unix_fd_list_append(last, words, NULL);
	}
	g_signal_connect(e, "page-created", G_CALLBACK(on_page), NULL);
}
