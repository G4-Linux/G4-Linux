/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Network: how this Mac gets its address, for its network socket and for each Wi-Fi network it has joined: from the
 * router (DHCP), or one given by hand. dhcpcd sets the addresses; those given by hand are in a part of its
 * /etc/dhcpcd.conf that's System Settings' own (ipv4.h), which anyone may read and the helper writes, as root. The
 * helper also tries a new address where that connection is up, and goes back if it doesn't work. */
#define _GNU_SOURCE
#include "settings.h"

#include <ifaddrs.h>
#include <string.h>
#include "g4tr.h"
#include "ipv4.h"

typedef struct {
	gboolean wifi;
	char *name;             /* the interface, or the Wi-Fi network */
	char *card;             /* the interface it's up on now, or NULL */
} Conn;

typedef struct { char *address, *mask, *router, *dns; } Hand;

static GtkWidget *which, *how, *now, *apply, *spinner, *entries[4], *rows[4];
static GPtrArray *conns;        /* Conn * */
static GHashTable *by_hand;     /* "interface eth0" or "ssid Home" -> Hand * */
static gboolean filling, busy, picked;    /* (picked: somebody has chosen a connection) */

static void conn_free(gpointer p)
{
	Conn *c = p;
	g_free(c->name);
	g_free(c->card);
	g_free(c);
}

static void hand_free(gpointer p)
{
	Hand *h = p;
	g_free(h->address);
	g_free(h->mask);
	g_free(h->router);
	g_free(h->dns);
	g_free(h);
}

static char *mask_text(int prefix)
{
	struct in_addr a = {htonl(ip4_mask(prefix))};
	char s[INET_ADDRSTRLEN];
	return g_strdup(inet_ntop(AF_INET, &a, s, sizeof s));
}

/* ---- What's in dhcpcd's file ---- */

static void read_conf(void)
{
	g_autofree char *f = sys_path("/etc/dhcpcd.conf"), *text = NULL;
	g_hash_table_remove_all(by_hand);
	if (!g_file_get_contents(f, &text, NULL, NULL))
		return;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	gboolean in = FALSE;
	Hand *h = NULL;
	for (char **l = lines; *l; l++) {
		if (!strcmp(*l, ADDRESSES_BEGIN) || !strcmp(*l, ADDRESSES_END)) {
			in = !strcmp(*l, ADDRESSES_BEGIN);
			h = NULL;
		} else if (in && (g_str_has_prefix(*l, "interface ") || g_str_has_prefix(*l, "ssid "))) {
			h = g_new0(Hand, 1);
			g_hash_table_replace(by_hand, g_strdup(*l), h);
		} else if (h && g_str_has_prefix(*l, "static ip_address=")) {
			g_auto(GStrv) v = g_strsplit(strchr(*l, '=') + 1, "/", 2);
			int prefix = v[0] && v[1] ? ip4_prefix(v[1]) : -1;
			g_free(h->address);
			g_free(h->mask);
			h->address = g_strdup(v[0]);
			h->mask = prefix > 0 ? mask_text(prefix) : g_strdup("");
		} else if (h && g_str_has_prefix(*l, "static routers=")) {
			g_free(h->router);
			h->router = g_strdup(strchr(*l, '=') + 1);
		} else if (h && g_str_has_prefix(*l, "static domain_name_servers=")) {
			g_auto(GStrv) v = g_strsplit(strchr(*l, '=') + 1, " ", -1);
			g_free(h->dns);
			h->dns = g_strjoinv(", ", v);
		}
	}
}

static Conn *chosen(void)
{
	int i = gtk_combo_box_get_active(GTK_COMBO_BOX(which));
	return i >= 0 && conns && i < (int)conns->len ? conns->pdata[i] : NULL;
}

static Hand *hand_of(const Conn *c)
{
	g_autofree char *key = c ? g_strconcat(c->wifi ? "ssid " : "interface ", c->name, NULL) : NULL;
	return key ? g_hash_table_lookup(by_hand, key) : NULL;
}

/* ---- What a connection has now ---- */

static char *router_now(const char *card)
{
	g_autofree char *text = NULL;
	if (!g_file_get_contents("/proc/net/route", &text, NULL, NULL))
		return NULL;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	for (char **l = lines; *l; l++) {
		char dev[32], s[INET_ADDRSTRLEN];
		unsigned to, via;
		if (sscanf(*l, "%31s %x %x", dev, &to, &via) == 3 && !to && via && !strcmp(dev, card))
			return g_strdup(inet_ntop(AF_INET, &(struct in_addr){via}, s, sizeof s));
	}
	return NULL;
}

static char *dns_now(void)
{
	g_autofree char *text = NULL;
	if (!g_file_get_contents("/etc/resolv.conf", &text, NULL, NULL))
		return NULL;
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	GString *s = g_string_new(NULL);
	int n = 0;
	for (char **l = lines; *l; l++) {
		uint32_t a;
		if (!g_str_has_prefix(*l, "nameserver "))
			continue;
		const char *one = g_strstrip(*l + 11);
		if (n < 3 && ip4_read(one, &a))
			g_string_append_printf(s, "%s%s", n++ ? ", " : "", one);
	}
	return g_string_free(s, FALSE);
}

static Hand *has_now(const char *card)
{
	struct ifaddrs *all, *i;
	Hand *h = g_new0(Hand, 1);
	if (!card || getifaddrs(&all))
		return h;
	for (i = all; i && !h->address; i = i->ifa_next)
		if (!strcmp(i->ifa_name, card) && i->ifa_addr && i->ifa_addr->sa_family == AF_INET && i->ifa_netmask) {
			char s[INET_ADDRSTRLEN];
			h->address = g_strdup(inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr, s, sizeof s));
			h->mask = g_strdup(inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)i->ifa_netmask)->sin_addr, s, sizeof s));
		}
	freeifaddrs(all);
	if (h->address) {
		h->router = router_now(card);
		h->dns = dns_now();
	}
	return h;
}

/* ---- The form ---- */

static void form_state(void)
{
	Conn *c = chosen();
	gboolean hand = gtk_combo_box_get_active(GTK_COMBO_BOX(how)) == 1;
	gtk_widget_set_sensitive(which, !busy && c);
	gtk_widget_set_sensitive(how, !busy && c);
	for (int i = 0; i < 4; i++) {
		row_set_visible(rows[i], hand);
		gtk_widget_set_sensitive(entries[i], !busy);
	}
	/* (automatic already: nothing to apply) */
	gtk_widget_set_sensitive(apply, !busy && c && (hand || hand_of(c)));
	(busy ? gtk_spinner_start : gtk_spinner_stop)(GTK_SPINNER(spinner));
	settings_fit();
}

static void put(const Hand *h)
{
	const char *v[] = {h->address, h->mask, h->router, h->dns};
	for (int i = 0; i < 4; i++)
		gtk_entry_set_text(GTK_ENTRY(entries[i]), v[i] ? v[i] : "");
}

static void say_now(void)
{
	Conn *c = chosen();
	Hand *h = has_now(c ? c->card : NULL);
	g_autofree char *s = NULL;
	if (busy)
		s = g_strdup(_("Trying it…"));
	else if (!c)
		s = g_strdup(_("This Mac has no network socket that Linux can use, and has joined no Wi-Fi network yet."));
	else if (h->address && h->router)
		s = g_strdup_printf(_("Connected now, with the address %s. The router is %s."), h->address, h->router);
	else if (h->address)
		s = g_strdup_printf(_("Connected now, with the address %s."), h->address);
	else if (c->card)
		s = g_strdup(_("Connected, but it has no address yet."));
	else
		s = g_strdup(_("Not connected now. What you choose here counts from the next time."));
	gtk_label_set_text(GTK_LABEL(now), s);
	hand_free(h);
}

/* The chosen connection, as it's set. */
static void fill(void)
{
	Hand *h = hand_of(chosen());
	filling = TRUE;
	gtk_combo_box_set_active(GTK_COMBO_BOX(how), h ? 1 : 0);
	put(h ? h : &(Hand){0});
	filling = FALSE;
	say_now();
	form_state();
}

static void on_which(GtkComboBox *b, gpointer u)
{
	(void)b; (void)u;
	if (filling)
		return;
	picked = TRUE;
	fill();
}

/* By Hand, for the first time: what it has now is what to start from. */
static void on_how(GtkComboBox *b, gpointer u)
{
	(void)u;
	if (filling)
		return;
	Conn *c = chosen();
	if (gtk_combo_box_get_active(b) == 1 && !*gtk_entry_get_text(GTK_ENTRY(entries[0]))) {
		Hand *h = has_now(c ? c->card : NULL);
		if (!h->mask)
			h->mask = g_strdup("255.255.255.0");
		put(h);
		hand_free(h);
	}
	form_state();
}

static void on_applied(gboolean ok, const char *error, gpointer u)
{
	(void)u;
	busy = FALSE;
	if (ok) {
		network_shown();
		return;
	}
	/* What was typed stays, to be put right. */
	read_conf();
	say_now();
	form_state();
	if (error)
		message(_("The network couldn't be set that way."), error);
}

static char *typed(int i)
{
	return g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(entries[i]))));
}

/* The DNS servers as the helper takes them: with commas. NULL if one isn't an address, or there are too many. */
static char *dns_typed(void)
{
	g_autofree char *t = typed(3);
	g_auto(GStrv) v = g_strsplit_set(t, " ,;", -1);
	GString *s = g_string_new(NULL);
	int n = 0;
	for (char **one = v; *one; one++) {
		uint32_t a;
		if (!**one)
			continue;
		if (!ip4_read(*one, &a) || ++n > 3) {
			g_string_free(s, TRUE);
			return NULL;
		}
		g_string_append_printf(s, "%s%s", s->len ? "," : "", *one);
	}
	return g_string_free(s, FALSE);
}

static void on_apply(GtkWidget *w, gpointer u)
{
	(void)w; (void)u;
	Conn *c = chosen();
	if (!c || busy)
		return;
	const char *kind = c->wifi ? "wifi" : "wired";
	if (gtk_combo_box_get_active(GTK_COMBO_BOX(how)) != 1) {
		const char *args[] = {"network-address", kind, c->name, "automatic", "", "", "", NULL};
		busy = TRUE;
		run_helper(args, NULL, on_applied, NULL);
	} else {
		g_autofree char *address = typed(0), *mask = typed(1), *router = typed(2), *dns = dns_typed();
		uint32_t a = 0, r = 0;
		int prefix = ip4_prefix(mask);
		const char *wrong = !ip4_read(address, &a) ? N_("The IP address is four numbers with dots, such as 192.168.1.20.")
				    : prefix < 0 ? N_("The subnet mask is four numbers with dots, such as 255.255.255.0.")
				    : *router && !ip4_read(router, &r) ? N_("The router's address is four numbers with dots, such as 192.168.1.1.")
				    : !dns ? N_("DNS servers are addresses such as 192.168.1.1: up to three, with commas between them.")
				    : ip4_wrong(a, prefix, r);
		if (wrong) {
			message(_("Something in this address isn't right yet."), _(wrong));
			return;
		}
		g_autofree char *bits = g_strdup_printf("%d", prefix);
		/* (Without a DNS server no name would be found: the router answers for it, as nearly all do.) */
		const char *args[] = {"network-address", kind, c->name, address, bits, router, *dns ? dns : router, NULL};
		busy = TRUE;
		run_helper(args, NULL, on_applied, NULL);
	}
	if (busy) {
		say_now();
		form_state();
	}
}

/* ---- The connections ---- */

static Conn *add_conn(gboolean wifi, const char *name, const char *card)
{
	for (guint i = 0; i < conns->len; i++) {
		Conn *c = conns->pdata[i];
		if (c->wifi == wifi && !strcmp(c->name, name)) {
			if (card && !c->card)
				c->card = g_strdup(card);
			return c;
		}
	}
	Conn *c = g_new0(Conn, 1);
	c->wifi = wifi;
	c->name = g_strdup(name);
	c->card = g_strdup(card);
	g_ptr_array_add(conns, c);
	return c;
}

static char *net_file(const char *name, const char *file)
{
	g_autofree char *dir = sys_path("/sys/class/net"), *f = g_build_filename(dir, name, file, NULL);
	char *text = NULL;
	g_file_get_contents(f, &text, NULL, NULL);
	return text ? g_strstrip(text) : NULL;
}

/* This Mac's own sockets (and USB ones): Ethernet, a real device, and no Wi-Fi card. */
static void wired(void)
{
	g_autofree char *dir = sys_path("/sys/class/net");
	g_autoptr(GDir) d = g_dir_open(dir, 0, NULL);
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func(g_free);
	for (const char *n; d && (n = g_dir_read_name(d));) {
		g_autofree char *phy = g_build_filename(dir, n, "phy80211", NULL), *old = g_build_filename(dir, n, "wireless", NULL);
		g_autofree char *device = g_build_filename(dir, n, "device", NULL), *type = net_file(n, "type");
		if (!g_strcmp0(type, "1") && g_file_test(device, G_FILE_TEST_EXISTS) && !g_file_test(phy, G_FILE_TEST_EXISTS) &&
		    !g_file_test(old, G_FILE_TEST_EXISTS))
			g_ptr_array_add(names, g_strdup(n));
	}
	g_ptr_array_sort_values(names, (GCompareFunc)strcmp);
	for (guint i = 0; i < names->len; i++) {
		g_autofree char *carrier = net_file(names->pdata[i], "carrier");
		add_conn(FALSE, names->pdata[i], !g_strcmp0(carrier, "1") ? names->pdata[i] : NULL);
	}
}

/* The list, with the one that was chosen chosen again (else one that's connected). */
static void show_conns(const char *was, gboolean was_wifi)
{
	int at = -1, sockets = 0;
	for (guint i = 0; i < conns->len; i++)
		sockets += !((Conn *)conns->pdata[i])->wifi;
	filling = TRUE;
	gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(which));
	for (guint i = 0; i < conns->len; i++) {
		Conn *c = conns->pdata[i];
		g_autofree char *s = c->wifi ? g_strdup_printf("Wi-Fi: %s", c->name)
					     : sockets > 1 ? g_strdup_printf("%s (%s)", _("Ethernet"), c->name) : g_strdup(_("Ethernet"));
		gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(which), s);
		if (was && c->wifi == was_wifi && !strcmp(c->name, was))
			at = (int)i;
	}
	for (guint i = 0; at < 0 && i < conns->len; i++)
		if (((Conn *)conns->pdata[i])->card)
			at = (int)i;
	gtk_combo_box_set_active(GTK_COMBO_BOX(which), at < 0 && conns->len ? 0 : at);
	filling = FALSE;
	fill();
}

static void list_all(GVariant *objects)
{
	Conn *c = chosen();
	g_autofree char *was = c && picked ? g_strdup(c->name) : NULL;
	gboolean was_wifi = c && c->wifi;
	g_ptr_array_set_size(conns, 0);
	wired();
	if (objects) {
		/* iwd: the network its card is in, then those it knows. */
		GVariantIter it;
		const char *path;
		GVariant *ifaces;
		g_autofree char *joined = NULL, *card = NULL;
		g_autoptr(GPtrArray) known = g_ptr_array_new_with_free_func(g_free);
		g_autoptr(GHashTable) names = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
		g_variant_iter_init(&it, objects);
		while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &ifaces)) {
			g_autoptr(GVariant) station = g_variant_lookup_value(ifaces, "net.connman.iwd.Station", NULL);
			g_autoptr(GVariant) device = g_variant_lookup_value(ifaces, "net.connman.iwd.Device", NULL);
			g_autoptr(GVariant) net = g_variant_lookup_value(ifaces, "net.connman.iwd.Network", NULL);
			g_autoptr(GVariant) old = g_variant_lookup_value(ifaces, "net.connman.iwd.KnownNetwork", NULL);
			char *name = NULL;
			if (station && !joined && g_variant_lookup(station, "ConnectedNetwork", "o", &joined) && device)
				g_variant_lookup(device, "Name", "s", &card);
			if (net && g_variant_lookup(net, "Name", "s", &name))
				g_hash_table_insert(names, g_strdup(path), name);
			if (old && g_variant_lookup(old, "Name", "s", &name))
				g_ptr_array_add(known, name);
			g_variant_unref(ifaces);
		}
		const char *here = joined ? g_hash_table_lookup(names, joined) : NULL;
		if (here && card)
			add_conn(TRUE, here, card);
		g_ptr_array_sort_values(known, (GCompareFunc)g_utf8_collate);
		for (guint i = 0; i < known->len; i++)
			add_conn(TRUE, known->pdata[i], NULL);
	}
	/* And any that has an address by hand, so that it can be taken away. */
	GHashTableIter hi;
	gpointer key;
	g_hash_table_iter_init(&hi, by_hand);
	while (g_hash_table_iter_next(&hi, &key, NULL)) {
		if (g_str_has_prefix(key, "ssid "))
			add_conn(TRUE, (char *)key + 5, NULL);
	}
	show_conns(was, was_wifi);
}

static void on_objects(GObject *o, GAsyncResult *res, gpointer u)
{
	(void)u;
	g_autoptr(GVariant) r = g_dbus_connection_call_finish(G_DBUS_CONNECTION(o), res, NULL);
	g_autoptr(GVariant) objects = r ? g_variant_get_child_value(r, 0) : NULL;
	/* (somebody's typing already: the list can wait until the pane's shown again) */
	if (objects && !busy && !(gtk_combo_box_get_active(GTK_COMBO_BOX(how)) == 1 && !hand_of(chosen())))
		list_all(objects);
}

void network_shown(void)
{
	if (busy)
		return;
	read_conf();
	list_all(NULL);
	GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
	if (!bus)
		return;
	g_dbus_connection_call(bus, "net.connman.iwd", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL,
			       G_VARIANT_TYPE("(a{oa{sa{sv}}})"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 3000, NULL, on_objects, NULL);
	g_object_unref(bus);
}

GtkWidget *network_build(void)
{
	static const char *const ways[] = {N_("Automatically (DHCP)"), N_("By Hand"), NULL};
	static const char *const names[] = {N_("IP address"), N_("Subnet mask"), N_("Router"), N_("DNS servers")};
	static const char *const samples[] = {"192.168.1.20", "255.255.255.0", "192.168.1.1", "192.168.1.1, 1.1.1.1"};
	conns = g_ptr_array_new_with_free_func(conn_free);
	by_hand = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, hand_free);
	GtkWidget *page = page_new();
	GtkWidget *g = group_new(page, NULL);
	which = gtk_combo_box_text_new();
	g_signal_connect(which, "changed", G_CALLBACK(on_which), NULL);
	group_row(g, _("Connection"), which);
	how = combo_new(ways, 0, G_CALLBACK(on_how), NULL);
	group_row(g, _("Gets its address"), how);
	for (int i = 0; i < 4; i++) {
		entries[i] = gtk_entry_new();
		gtk_entry_set_max_length(GTK_ENTRY(entries[i]), 63);
		gtk_entry_set_placeholder_text(GTK_ENTRY(entries[i]), samples[i]);
		g_signal_connect(entries[i], "activate", G_CALLBACK(on_apply), NULL);
		rows[i] = group_row(g, _(names[i]), entries[i]);
	}
	GtkWidget *end = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
	apply = gtk_button_new_with_label(_("Apply"));
	g_signal_connect(apply, "clicked", G_CALLBACK(on_apply), NULL);
	spinner = gtk_spinner_new();
	gtk_box_pack_start(GTK_BOX(end), apply, FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(end), spinner, FALSE, FALSE, 0);
	group_row(g, NULL, end);
	now = row_note(page, "");
	gtk_widget_show_all(page);
	network_shown();
	return page;
}
