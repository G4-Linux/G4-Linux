/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The arrow keys and Delete with Command in what's written on a web page (command-keys-web.sh drives it). The page puts what's written
 * and where the cursor is into its title, and every new title is printed. */
#include <webkit2/webkit2.h>
static void titled(WebKitWebView *v, GParamSpec *p, gpointer u) { (void)p; (void)u; g_print("%s\n", webkit_web_view_get_title(v)); fflush(stdout); }
int main(int c, char **a)
{
	gtk_init(&c, &a);
	GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL), *v = webkit_web_view_new_with_context(webkit_web_context_new_ephemeral());
	gtk_window_set_title(GTK_WINDOW(win), "cmdkeysweb"); gtk_window_set_default_size(GTK_WINDOW(win), 600, 400); gtk_container_add(GTK_CONTAINER(win), v);
	g_signal_connect(v, "notify::title", G_CALLBACK(titled), NULL);
	webkit_web_view_load_html(WEBKIT_WEB_VIEW(v), "<!DOCTYPE html><title>loading</title><textarea id=t rows=8 cols=40></textarea><script>"
		"const t=document.getElementById('t');t.value='one two\\nthree four\\nfive';t.focus();"
		"const say=()=>document.title='['+t.value.replaceAll('\\n','/')+'] '+t.selectionStart+'-'+t.selectionEnd;"
		"document.onselectionchange=t.oninput=t.onselectionchange=say;setInterval(say,100);say()</script>", NULL);
	gtk_widget_show_all(win); gtk_widget_grab_focus(v); gtk_main(); return 0;
}
