/* SPDX-License-Identifier: GPL-2.0-or-later */
/* "Clear cookies and website data…" in the menu: what the site in front has left on this Mac, or what all of them have. It asks first,
 * for whoever clears it is logged out. History, bookmarks, downloads and settings aren't touched.
 * A site is its whole domain, as WebKit counts it too: forums.example.com's data goes with example.com's. */

/* (Not that a site wants to be asked for by https only: that's for the person's safety, and says nothing about them.) */
#define SITE_DATA ((WebKitWebsiteDataTypes)(WEBKIT_WEBSITE_DATA_ALL & ~WEBKIT_WEBSITE_DATA_HSTS_CACHE))
enum { SITE_DATA_ONE = 1, SITE_DATA_ALL_OF_THEM };

static void site_data_gone(GObject *manager, GAsyncResult *r, gpointer one)
{
	g_autoptr(GError) e = NULL;
	if (!(one ? webkit_website_data_manager_remove_finish : webkit_website_data_manager_clear_finish)(WEBKIT_WEBSITE_DATA_MANAGER(manager), r, &e))
		g_warning("website data: %s", e ? e->message : "not cleared");
}

static void site_data_found(GObject *manager, GAsyncResult *r, gpointer u)
{
	g_autofree char *site = u;
	g_autoptr(GError) e = NULL;
	GList *all = webkit_website_data_manager_fetch_finish(WEBKIT_WEBSITE_DATA_MANAGER(manager), r, &e), *its = NULL;
	for (GList *l = all; l; l = l->next)
		if (!g_strcmp0(webkit_website_data_get_name(l->data), site))
			its = g_list_prepend(its, l->data);
	if (its)
		webkit_website_data_manager_remove(WEBKIT_WEBSITE_DATA_MANAGER(manager), SITE_DATA, its, NULL, site_data_gone, GINT_TO_POINTER(TRUE));
	g_list_free(its);
	g_list_free_full(all, (GDestroyNotify)webkit_website_data_unref);
}

static void on_clear_site_data(GtkMenuItem *i, Browser *b)
{
	(void)i;
	WebKitWebView *v = current_view(b);
	char *site = site_of(v ? webkit_web_view_get_uri(v) : NULL);
	GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(b->window), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					      GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Clear cookies and website data?");
	gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "You’ll be logged out, and websites forget what you chose there. "
						 "Your history, bookmarks and downloads stay.");
	gtk_dialog_add_button(GTK_DIALOG(d), "Cancel", GTK_RESPONSE_CANCEL);
	gtk_dialog_add_button(GTK_DIALOG(d), "All Websites", SITE_DATA_ALL_OF_THEM);
	if (site) {
		g_autofree char *only = g_strdup_printf("Only %s", site);
		gtk_dialog_add_button(GTK_DIALOG(d), only, SITE_DATA_ONE);
	}
	gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_CANCEL);
	int answer = gtk_dialog_run(GTK_DIALOG(d));
	gtk_widget_destroy(d);

	WebKitWebsiteDataManager *manager = webkit_web_context_get_website_data_manager(context);
	if (answer == SITE_DATA_ONE || answer == SITE_DATA_ALL_OF_THEM)
		looks_clear(answer == SITE_DATA_ONE ? site : NULL);
	if (answer == SITE_DATA_ONE)
		webkit_website_data_manager_fetch(manager, SITE_DATA, NULL, site_data_found, g_steal_pointer(&site));
	else if (answer == SITE_DATA_ALL_OF_THEM)
		webkit_website_data_manager_clear(manager, SITE_DATA, 0, NULL, site_data_gone, NULL);
	g_free(site);
}
