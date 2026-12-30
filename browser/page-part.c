/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * g4-page.so: WebKit loads it into each page's process. It tells the tab which process its page is in, by the number
 * WebKit has started it with (the first word after the program's name). WebKit itself doesn't tell, and the Browser wants to know
 * it exactly: giveway.h. And it answers when the Browser asks whether the page is there: noanswer.h. Nothing else. */
#include <stdlib.h>
#include <string.h>
#include <webkit2/webkit-web-extension.h>

static int number;

static void say(WebKitWebPage *page)
{
	webkit_web_page_send_message_to_view(page, webkit_user_message_new("g4-process", g_variant_new_int32(number)), NULL, NULL, NULL);
}

static gboolean on_asked(WebKitWebPage *page, WebKitUserMessage *m, gpointer unused)
{
	(void)unused;
	if (strcmp(webkit_user_message_get_name(m), "g4-there"))
		return FALSE;
	webkit_web_page_send_message_to_view(page, webkit_user_message_new("g4-here", NULL), NULL, NULL, NULL);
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
	if (g_file_get_contents("/proc/self/cmdline", &s, &len, NULL) && strlen(s) + 1 < len)
		number = atoi(s + strlen(s) + 1);
	if (number > 0)
		g_signal_connect(e, "page-created", G_CALLBACK(on_page), NULL);
}
