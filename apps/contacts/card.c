/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The card: the picture in a circle (or the initials), the name large and
 * the company under it, then each phone, email, address and web page with its label,
 * the birthday and the notes. Edit turns it into fields where it stands: a red minus
 * takes a line away, "add phone" (and so on) adds one, and the labels can be any word. */
#include "contacts.h"
#include "textundo.h"
#include "spell.h"
#include "g4print.h"

#include <langinfo.h>
#include <stdlib.h>
#include <string.h>
#include "g4tr.h"

typedef struct {
	FieldKind kind;
	GtkWidget *box, *label, *value;
	GtkWidget *street, *city, *region, *code, *country;
	char *pobox, *extended;         /* an address's parts not shown, kept */
	const char *given;              /* a new address's country, filled in here */
} FRow;

static GtkWidget *root, *content, *edit_btn, *share_btn;
static GtkWidget *avatar;
static GtkWidget *e_first, *e_last, *e_org, *e_job, *e_company, *e_bday, *e_note, *e_nick;
static GtkWidget *sections[F_KINDS];
static GPtrArray *frows;
static Contact *cur;
static gboolean editing;

static const char *const add_words[F_KINDS] = {N_("add phone"), N_("add email"), N_("add address"), N_("add URL")};
static const char *const placeholders[F_KINDS] = {N_("Phone"), N_("Email"), "", N_("URL")};

Contact *card_contact(void)
{
	return cur;
}

gboolean card_editing(void)
{
	return editing && cur;
}

gboolean card_has_keys(void)
{
	GtkWidget *focus = main_window ? gtk_window_get_focus(GTK_WINDOW(main_window)) : NULL;
	return card_editing() && focus && gtk_widget_is_ancestor(focus, root);
}

/* Undo, while the note's being typed: FALSE if it isn't. */
gboolean card_undo_note(gboolean redo)
{
	if (!card_editing() || !e_note || !gtk_widget_has_focus(e_note))
		return FALSE;
	if (!(redo ? text_redo(GTK_TEXT_VIEW(e_note)) : text_undo(GTK_TEXT_VIEW(e_note))))
		gtk_widget_error_bell(e_note);
	return TRUE;
}

void card_forget(Contact *c)
{
	if (c && c == cur) {
		cur = NULL;
		editing = FALSE;
	}
}

static void frow_free(FRow *r)
{
	g_free(r->pobox);
	g_free(r->extended);
	g_free(r);
}

static void clear(void)
{
	GList *kids = gtk_container_get_children(GTK_CONTAINER(content));
	for (GList *k = kids; k; k = k->next)
		gtk_widget_destroy(k->data);
	g_list_free(kids);
	if (frows)
		g_ptr_array_set_size(frows, 0);
	memset(sections, 0, sizeof sections);
	avatar = e_first = e_last = e_org = e_job = e_company = e_bday = e_note = e_nick = NULL;
}

/* ---- The picture ---- */

static gboolean draw_avatar(GtkWidget *w, cairo_t *cr, gpointer u)
{
	(void)u;
	if (!cur)
		return FALSE;
	int s = MIN(gtk_widget_get_allocated_width(w), gtk_widget_get_allocated_height(w));
	cairo_arc(cr, s / 2.0, s / 2.0, s / 2.0, 0, 2 * G_PI);
	cairo_clip(cr);
	g_autoptr(GdkPixbuf) pb = contact_photo(cur, s);
	if (pb) {
		gdk_cairo_set_source_pixbuf(cr, pb, 0, 0);
		cairo_paint(cr);
	} else {
		cairo_pattern_t *g = cairo_pattern_create_linear(0, 0, 0, s);
		cairo_pattern_add_color_stop_rgb(g, 0, 0.66, 0.67, 0.71);
		cairo_pattern_add_color_stop_rgb(g, 1, 0.50, 0.51, 0.55);
		cairo_set_source(cr, g);
		cairo_paint(cr);
		cairo_pattern_destroy(g);
		g_autofree char *ini = contact_initials(cur);
		PangoLayout *l = gtk_widget_create_pango_layout(w, ini);
		PangoFontDescription *fd = pango_font_description_from_string("Inter Semi-Bold");
		pango_font_description_set_absolute_size(fd, s * 0.38 * PANGO_SCALE);
		pango_layout_set_font_description(l, fd);
		pango_font_description_free(fd);
		int lw, lh;
		pango_layout_get_pixel_size(l, &lw, &lh);
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_move_to(cr, (s - lw) / 2.0, (s - lh) / 2.0);
		pango_cairo_show_layout(cr, l);
		g_object_unref(l);
	}
	if (editing) {
		cairo_set_source_rgba(cr, 0, 0, 0, 0.45);
		cairo_rectangle(cr, 0, s * 0.72, s, s * 0.28);
		cairo_fill(cr);
		PangoLayout *l = gtk_widget_create_pango_layout(w, _("edit"));
		int lw, lh;
		pango_layout_get_pixel_size(l, &lw, &lh);
		cairo_set_source_rgb(cr, 1, 1, 1);
		cairo_move_to(cr, (s - lw) / 2.0, s * 0.72 + (s * 0.28 - lh) / 2.0);
		pango_cairo_show_layout(cr, l);
		g_object_unref(l);
	}
	return TRUE;
}

static void choose_picture(GtkMenuItem *i, gpointer u)
{
	(void)i; (void)u;
	if (!cur)
		return;
	GtkFileChooserNative *fc = gtk_file_chooser_native_new(_("Choose a Picture"), GTK_WINDOW(main_window),
							       GTK_FILE_CHOOSER_ACTION_OPEN, _("Choose"), _("Cancel"));
	GtkFileFilter *f = gtk_file_filter_new();
	gtk_file_filter_set_name(f, _("Pictures"));
	gtk_file_filter_add_pixbuf_formats(f);
	gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
	g_autofree char *pics = g_build_filename(g_get_home_dir(), "Pictures", NULL);
	gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), pics);
	g_autofree char *uid = g_strdup(cur->uid);              /* (it can go meanwhile, and another be shown) */
	if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(fc)) == GTK_RESPONSE_ACCEPT && cur && !g_strcmp0(cur->uid, uid)) {
		g_autofree char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
		GError *err = NULL;
		if (!contact_set_photo(cur, path, &err)) {
			window_status(err->message, TRUE);
			g_error_free(err);
		}
		gtk_widget_queue_draw(avatar);
	}
	g_object_unref(fc);
}

static void remove_picture(GtkMenuItem *i, gpointer u)
{
	(void)i; (void)u;
	if (cur) {
		contact_clear_photo(cur);
		gtk_widget_queue_draw(avatar);
	}
}

static gboolean on_avatar(GtkWidget *w, GdkEventButton *e, gpointer u)
{
	(void)u;
	if (!editing || e->type != GDK_BUTTON_PRESS)
		return FALSE;
	if (!card_has_keys())
		gtk_entry_grab_focus_without_selecting(GTK_ENTRY(cur->company ? e_org : e_first));     /* (a search that takes effect meanwhile leaves this card open) */
	GtkWidget *m = gtk_menu_new();
	GtkWidget *a = gtk_menu_item_new_with_label(_("Choose a Picture…"));
	g_signal_connect(a, "activate", G_CALLBACK(choose_picture), NULL);
	gtk_menu_shell_append(GTK_MENU_SHELL(m), a);
	if (vcard_get(cur->card, "PHOTO")) {
		GtkWidget *r = gtk_menu_item_new_with_label(_("Remove the Picture"));
		g_signal_connect(r, "activate", G_CALLBACK(remove_picture), NULL);
		gtk_menu_shell_append(GTK_MENU_SHELL(m), r);
	}
	gtk_widget_show_all(m);
	gtk_menu_attach_to_widget(GTK_MENU(m), w, NULL);
	gtk_menu_popup_at_pointer(GTK_MENU(m), (GdkEvent *)e);
	return TRUE;
}

static GtkWidget *avatar_new(int size)
{
	GtkWidget *ev = gtk_event_box_new();
	avatar = gtk_drawing_area_new();
	gtk_widget_set_size_request(avatar, size, size);
	g_signal_connect(avatar, "draw", G_CALLBACK(draw_avatar), NULL);
	gtk_container_add(GTK_CONTAINER(ev), avatar);
	g_signal_connect(ev, "button-press-event", G_CALLBACK(on_avatar), NULL);
	gtk_widget_set_valign(ev, GTK_ALIGN_START);
	return ev;
}

/* ---- Birthdays in words ---- */

static char *bday_words(const char *b)
{
	if (!b)
		return NULL;
	int y = 0, m = 0, d = 0;
	if (g_str_has_prefix(b, "--"))
		sscanf(b + 2, "%2d-%2d", &m, &d);
	else
		sscanf(b, "%4d-%2d-%2d", &y, &m, &d);
	if (m < 1 || m > 12)
		return g_strdup(b);
	/* (a leap year, for 29 February without a year) */
	g_autoptr(GDateTime) day = g_date_time_new_utc(y ? y : 2000, m, d, 12, 0, 0);
	return day ? g4_date(day, y ? G4_DAY_YEAR : G4_DAY) : g_strdup(b);
}

/* "17/5/1990", "17 May 1990", "1990-05-17", "17/5" (no year); 5/17 where the region writes the month first. NULL if it isn't a date. */
static char *parse_bday(const char *s)
{
	g_autofree char *t = g_strstrip(g_utf8_strdown(s, -1));
	if (!*t)
		return g_strdup("");
	static const char *const mon[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
	g_auto(GStrv) parts = g_regex_split_simple("[\\s/.,年月日-]+", t, 0, 0);
	int nums[3], nn = 0, m = 0;
	for (int i = 0; parts[i]; i++) {
		if (!*parts[i])
			continue;
		if (g_ascii_isdigit(parts[i][0])) {
			if (nn < 3)
				nums[nn++] = atoi(parts[i]);
		} else {
			for (int k = 0; k < 12; k++)
				if (!strncmp(parts[i], mon[k], 3))
					m = k + 1;
			/* The region's own name, whole or in part. */
			for (int k = 1; !m && k <= 12 && g_utf8_strlen(parts[i], -1) >= 3; k++) {
				g_autoptr(GDateTime) in = g_date_time_new_utc(2026, k, 1, 12, 0, 0);
				g_autofree char *name = g_date_time_format(in, "%OB");
				g_autofree char *a = g_utf8_casefold(name, -1), *typed = g_utf8_casefold(parts[i], -1);
				if (g_str_has_prefix(a, typed))
					m = k;
			}
		}
	}
	int y = 0, d = 0;
	if (m && nn >= 1) {
		d = nums[0];
		y = nn >= 2 ? nums[1] : 0;
	} else if (nn == 3 && nums[0] > 31) {
		y = nums[0];
		m = nums[1];
		d = nums[2];
	} else if (nn >= 2) {
		gboolean month_first = !g_str_has_prefix(g4_date_pattern(G4_DAY), "%-d");
		d = nums[month_first];
		m = nums[!month_first];
		y = nn == 3 ? nums[2] : 0;
	}
	if (y && y < 100)
		y += y > 30 ? 1900 : 2000;
	if (m < 1 || m > 12 || d < 1 || d > 31 || y > 9999 || !g_date_valid_dmy(d, m, y ? y : 2000))
		return NULL;
	return y ? g_strdup_printf("%04d-%02d-%02d", y, m, d) : g_strdup_printf("--%02d-%02d", m, d);
}

/* ---- Showing ---- */

static GtkWidget *key(const char *t, gboolean edit)
{
	GtkWidget *l = gtk_label_new(t);
	gtk_label_set_xalign(GTK_LABEL(l), 1);
	gtk_label_set_yalign(GTK_LABEL(l), 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(l), edit ? "key-edit" : "key");
	gtk_widget_set_size_request(l, 92, -1);
	return l;
}

static GtkWidget *value_label(const char *text, const char *link)
{
	GtkWidget *l = gtk_label_new(NULL);
	if (link) {
		g_autofree char *mk = g_markup_printf_escaped("<a href=\"%s\">%s</a>", link, text);
		gtk_label_set_markup(GTK_LABEL(l), mk);
	} else {
		gtk_label_set_text(GTK_LABEL(l), text);
	}
	gtk_label_set_xalign(GTK_LABEL(l), 0);
	gtk_label_set_selectable(GTK_LABEL(l), TRUE);
	gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
	gtk_widget_set_can_focus(l, FALSE);
	return l;
}

/* An address in Maps: in its search field, and nowhere else until the person presses Return there. */
static void open_in_maps(GtkWidget *b, gpointer u)
{
	(void)u;
	g_autofree char *arg = g_strconcat("--search=", (const char *)g_object_get_data(G_OBJECT(b), "address"), NULL);
	char *argv[] = {(char *)"g4-maps", arg, NULL};
	g_autoptr(GError) err = NULL;
	if (!g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, &err))
		window_status(err->message, TRUE);
}

static GtkWidget *address_value(const char *text)
{
	g_autofree char *maps = g_find_program_in_path("g4-maps");
	if (!maps || !*text)
		return value_label(text, NULL);
	GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0), *b = gtk_button_new_with_label(_("Open in Maps"));
	g_auto(GStrv) lines = g_strsplit(text, "\n", -1);
	g_object_set_data_full(G_OBJECT(b), "address", g_strjoinv(", ", lines), g_free);
	gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "add-link");
	gtk_style_context_add_class(gtk_widget_get_style_context(b), "in-maps");
	gtk_widget_set_halign(b, GTK_ALIGN_START);
	g_signal_connect(b, "clicked", G_CALLBACK(open_in_maps), NULL);
	gtk_box_pack_start(GTK_BOX(box), value_label(text, NULL), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
	return box;
}

static void rule(GtkWidget *box)
{
	GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(r), "rule");
	gtk_widget_set_margin_top(r, 6);
	gtk_widget_set_margin_bottom(r, 6);
	gtk_box_pack_start(GTK_BOX(box), r, FALSE, FALSE, 0);
}

static void row(GtkWidget *box, const char *label, GtkWidget *value)
{
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_box_pack_start(GTK_BOX(h), key(label, FALSE), FALSE, FALSE, 0);
	gtk_box_pack_start(GTK_BOX(h), value, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 2);
}

static char *address_text(Field *f)
{
	GString *s = g_string_new("");
	for (int i = 0; i < 3; i++)
		if (f->parts[i] && *f->parts[i])
			g_string_append_printf(s, "%s%s", s->len ? "\n" : "", f->parts[i]);
	GString *line = g_string_new("");
	if (f->parts[3] && *f->parts[3])
		g_string_append(line, f->parts[3]);
	if (f->parts[4] && *f->parts[4])
		g_string_append_printf(line, "%s%s", line->len ? " " : "", f->parts[4]);
	if (f->parts[5] && *f->parts[5])
		g_string_append_printf(line, "%s%s", line->len ? " " : "", f->parts[5]);
	if (line->len)
		g_string_append_printf(s, "%s%s", s->len ? "\n" : "", line->str);
	g_string_free(line, TRUE);
	if (f->parts[6] && *f->parts[6])
		g_string_append_printf(s, "%s%s", s->len ? "\n" : "", f->parts[6]);
	return g_string_free(s, FALSE);
}

static GtkWidget *header(void)
{
	GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
	gtk_box_pack_start(GTK_BOX(h), avatar_new(84), FALSE, FALSE, 0);
	GtkWidget *v = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_widget_set_valign(v, GTK_ALIGN_CENTER);
	gtk_box_pack_start(GTK_BOX(h), v, TRUE, TRUE, 0);
	if (!editing) {
		GtkWidget *n = gtk_label_new(cur->display);
		gtk_label_set_xalign(GTK_LABEL(n), 0);
		gtk_label_set_line_wrap(GTK_LABEL(n), TRUE);
		gtk_label_set_selectable(GTK_LABEL(n), TRUE);
		gtk_widget_set_can_focus(n, FALSE);
		gtk_style_context_add_class(gtk_widget_get_style_context(n), "name");
		gtk_box_pack_start(GTK_BOX(v), n, FALSE, FALSE, 0);
		GString *sub = g_string_new("");
		if (cur->job)
			g_string_append(sub, cur->job);
		if (!cur->company && cur->org)
			g_string_append_printf(sub, "%s%s", sub->len ? ", " : "", cur->org);
		if (sub->len) {
			GtkWidget *c = gtk_label_new(sub->str);
			gtk_label_set_xalign(GTK_LABEL(c), 0);
			gtk_label_set_line_wrap(GTK_LABEL(c), TRUE);
			gtk_style_context_add_class(gtk_widget_get_style_context(c), "company");
			gtk_box_pack_start(GTK_BOX(v), c, FALSE, FALSE, 0);
		}
		g_string_free(sub, TRUE);
		return h;
	}
	GtkWidget *names = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	e_first = gtk_entry_new();
	e_last = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(e_first), _("First"));
	gtk_entry_set_placeholder_text(GTK_ENTRY(e_last), _("Last"));
	gtk_entry_set_text(GTK_ENTRY(e_first), cur->first ? cur->first : "");
	gtk_entry_set_text(GTK_ENTRY(e_last), cur->last ? cur->last : "");
	gtk_entry_set_width_chars(GTK_ENTRY(e_first), 12);
	gtk_entry_set_width_chars(GTK_ENTRY(e_last), 12);
	gtk_box_pack_start(GTK_BOX(names), first_name_last ? e_last : e_first, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(names), first_name_last ? e_first : e_last, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(v), names, FALSE, FALSE, 0);
	e_job = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(e_job), _("Job title"));
	gtk_entry_set_text(GTK_ENTRY(e_job), cur->job ? cur->job : "");
	gtk_box_pack_start(GTK_BOX(v), e_job, FALSE, FALSE, 0);
	e_org = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(e_org), _("Company"));
	gtk_entry_set_text(GTK_ENTRY(e_org), cur->org ? cur->org : "");
	gtk_box_pack_start(GTK_BOX(v), e_org, FALSE, FALSE, 0);
	e_company = gtk_check_button_new_with_label(_("Company"));
	gtk_widget_set_tooltip_text(e_company, _("Show this card by its company's name"));
	gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(e_company), cur->company);
	gtk_box_pack_start(GTK_BOX(v), e_company, FALSE, FALSE, 0);
	return h;
}

/* ---- Editing: a line of a kind ---- */

static void on_minus(GtkButton *b, gpointer u)
{
	(void)b;
	FRow *r = u;
	gtk_widget_destroy(r->box);
	g_ptr_array_remove(frows, r);
}

static GtkWidget *small_entry(const char *placeholder, const char *text, int chars)
{
	GtkWidget *e = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(e), placeholder);
	gtk_entry_set_text(GTK_ENTRY(e), text ? text : "");
	gtk_entry_set_width_chars(GTK_ENTRY(e), chars);
	return e;
}

/* The region's own country, in its own words ("New Zealand", "Deutschland"), or "". */
static const char *own_country(void)
{
	locale_t l = newlocale(LC_ADDRESS_MASK, setlocale(LC_TIME, NULL), (locale_t)0);
	const char *name = g_intern_string(l ? nl_langinfo_l(_NL_ADDRESS_COUNTRY_NAME, l) : "");
	if (l)
		freelocale(l);
	return name;
}

static FRow *add_frow(FieldKind k, Field *f)
{
	FRow *r = g_new0(FRow, 1);
	r->kind = k;
	r->box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	GtkWidget *minus = gtk_button_new_with_label("−");
	gtk_style_context_add_class(gtk_widget_get_style_context(minus), "minus");
	gtk_widget_set_valign(minus, GTK_ALIGN_START);
	gtk_widget_set_margin_top(minus, 5);
	gtk_widget_set_tooltip_text(minus, _("Take this away"));
	g_signal_connect(minus, "clicked", G_CALLBACK(on_minus), r);
	gtk_box_pack_start(GTK_BOX(r->box), minus, FALSE, FALSE, 0);
	r->label = gtk_combo_box_text_new_with_entry();
	const char *const *labels = field_labels(k);
	for (int i = 0; labels[i]; i++)
		gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(r->label), label_shown(labels[i]));
	GtkWidget *le = gtk_bin_get_child(GTK_BIN(r->label));
	gtk_entry_set_width_chars(GTK_ENTRY(le), 8);
	gtk_entry_set_text(GTK_ENTRY(le), label_shown(f ? f->label : labels[0]));
	gtk_widget_set_valign(r->label, GTK_ALIGN_START);
	gtk_box_pack_start(GTK_BOX(r->box), r->label, FALSE, FALSE, 0);
	if (k == F_ADDRESS) {
		GtkWidget *g = gtk_grid_new();
		gtk_grid_set_row_spacing(GTK_GRID(g), 4);
		gtk_grid_set_column_spacing(GTK_GRID(g), 4);
		r->street = small_entry(_("Street"), f ? f->parts[2] : NULL, 22);
		r->city = small_entry(_("City"), f ? f->parts[3] : NULL, 10);
		r->region = small_entry(_("Region"), f ? f->parts[4] : NULL, 8);
		r->code = small_entry(_("Postcode"), f ? f->parts[5] : NULL, 6);
		r->given = f ? NULL : own_country();
		r->country = small_entry(_("Country"), f ? f->parts[6] : r->given, 14);
		r->pobox = g_strdup(f ? f->parts[0] : NULL);
		r->extended = g_strdup(f ? f->parts[1] : NULL);
		gtk_grid_attach(GTK_GRID(g), r->street, 0, 0, 2, 1);
		gtk_grid_attach(GTK_GRID(g), r->city, 0, 1, 1, 1);
		gtk_grid_attach(GTK_GRID(g), r->region, 1, 1, 1, 1);
		gtk_grid_attach(GTK_GRID(g), r->code, 0, 2, 1, 1);
		gtk_grid_attach(GTK_GRID(g), r->country, 1, 2, 1, 1);
		gtk_box_pack_start(GTK_BOX(r->box), g, TRUE, TRUE, 0);
	} else {
		r->value = small_entry(placeholders[k], f ? f->value : NULL, 20);
		if (k == F_EMAIL)
			gtk_entry_set_input_purpose(GTK_ENTRY(r->value), GTK_INPUT_PURPOSE_EMAIL);
		else if (k == F_PHONE)
			gtk_entry_set_input_purpose(GTK_ENTRY(r->value), GTK_INPUT_PURPOSE_PHONE);
		else
			gtk_entry_set_input_purpose(GTK_ENTRY(r->value), GTK_INPUT_PURPOSE_URL);
		gtk_box_pack_start(GTK_BOX(r->box), r->value, TRUE, TRUE, 0);
	}
	g_ptr_array_add(frows, r);
	return r;
}

static void on_add(GtkButton *b, gpointer u)
{
	(void)b;
	FieldKind k = GPOINTER_TO_INT(u);
	/* A label not yet used, if there is one. */
	const char *const *labels = field_labels(k);
	const char *pick = labels[0];
	for (int i = 0; labels[i]; i++) {
		gboolean used = FALSE;
		for (guint j = 0; j < frows->len; j++) {
			FRow *r = frows->pdata[j];
			if (r->kind == k && !strcmp(label_kept(gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(r->label))))), labels[i]))
				used = TRUE;
		}
		if (!used) {
			pick = labels[i];
			break;
		}
	}
	Field *f = field_new(pick, "");
	FRow *r = add_frow(k, f);
	field_free(f);
	gtk_box_pack_start(GTK_BOX(sections[k]), r->box, FALSE, FALSE, 0);
	gtk_widget_show_all(r->box);
	gtk_widget_grab_focus(r->value ? r->value : r->street);
}

/* ---- Building it ---- */

static void build(void)
{
	clear();
	if (!cur) {
		GtkWidget *e = gtk_label_new(_("No Card Selected"));
		gtk_style_context_add_class(gtk_widget_get_style_context(e), "empty");
		gtk_widget_set_vexpand(e, TRUE);
		gtk_widget_set_valign(e, GTK_ALIGN_CENTER);
		gtk_box_pack_start(GTK_BOX(content), e, TRUE, TRUE, 0);
		gtk_widget_show_all(content);
		gtk_widget_set_sensitive(edit_btn, FALSE);
		gtk_widget_set_sensitive(share_btn, FALSE);
		gtk_button_set_label(GTK_BUTTON(edit_btn), _("Edit"));
		gtk_style_context_remove_class(gtk_widget_get_style_context(edit_btn), "done");
		return;
	}
	gtk_widget_set_sensitive(edit_btn, book_writable(cur->book));
	gtk_widget_set_sensitive(share_btn, TRUE);
	gtk_button_set_label(GTK_BUTTON(edit_btn), editing ? _("Done") : _("Edit"));
	if (editing)
		gtk_style_context_add_class(gtk_widget_get_style_context(edit_btn), "done");
	else
		gtk_style_context_remove_class(gtk_widget_get_style_context(edit_btn), "done");
	gtk_box_pack_start(GTK_BOX(content), header(), FALSE, FALSE, 0);
	rule(content);
	static const char *const urls[F_KINDS] = {"tel:", "mailto:", NULL, ""};
	for (int k = 0; k < F_KINDS; k++) {
		GPtrArray *fs = cur->fields[k];
		if (!editing) {
			for (guint i = 0; i < fs->len; i++) {
				Field *f = fs->pdata[i];
				if (k == F_ADDRESS) {
					g_autofree char *t = address_text(f);
					row(content, label_shown(f->label), address_value(t));
					continue;
				}
				g_autofree char *link = NULL;
				if (k == F_URL)
					link = strstr(f->value, "://") ? g_strdup(f->value) : g_strconcat("https://", f->value, NULL);
				else if (k == F_EMAIL)
					link = g_strconcat(urls[k], f->value, NULL);
				row(content, label_shown(f->label), value_label(f->value, link));
			}
			if (fs->len)
				rule(content);
			continue;
		}
		sections[k] = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
		for (guint i = 0; i < fs->len; i++)
			gtk_box_pack_start(GTK_BOX(sections[k]), add_frow(k, fs->pdata[i])->box, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(content), sections[k], FALSE, FALSE, 0);
		GtkWidget *add = gtk_button_new_with_label(_(add_words[k]));
		gtk_button_set_relief(GTK_BUTTON(add), GTK_RELIEF_NONE);
		gtk_style_context_add_class(gtk_widget_get_style_context(add), "add-link");
		gtk_widget_set_halign(add, GTK_ALIGN_START);
		gtk_widget_set_margin_start(add, 24);
		g_signal_connect(add, "clicked", G_CALLBACK(on_add), GINT_TO_POINTER(k));
		gtk_box_pack_start(GTK_BOX(content), add, FALSE, FALSE, 0);
		rule(content);
	}
	if (!editing) {
		g_autofree char *b = bday_words(cur->bday);
		if (b)
			row(content, _("birthday"), value_label(b, NULL));
		if (cur->nickname)
			row(content, _("nickname"), value_label(cur->nickname, NULL));
		if (cur->note)
			row(content, _("note"), value_label(cur->note, NULL));
	} else {
		GtkWidget *h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
		gtk_box_pack_start(GTK_BOX(h), key(_("birthday"), TRUE), FALSE, FALSE, 0);
		g_autofree char *b = bday_words(cur->bday);
		g_autofree char *such = bday_words("1990-05-17");
		e_bday = small_entry(such, b, 18);
		gtk_box_pack_start(GTK_BOX(h), e_bday, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(content), h, FALSE, FALSE, 2);
		h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
		gtk_box_pack_start(GTK_BOX(h), key(_("nickname"), TRUE), FALSE, FALSE, 0);
		e_nick = small_entry(_("Nickname"), cur->nickname, 18);
		gtk_box_pack_start(GTK_BOX(h), e_nick, FALSE, FALSE, 0);
		gtk_box_pack_start(GTK_BOX(content), h, FALSE, FALSE, 2);
		h = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
		gtk_box_pack_start(GTK_BOX(h), key(_("note"), TRUE), FALSE, FALSE, 0);
		e_note = gtk_text_view_new();
		gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(e_note), GTK_WRAP_WORD_CHAR);
		gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(e_note)), cur->note ? cur->note : "", -1);
		text_undo_attach(GTK_TEXT_VIEW(e_note));
		spell_attach(GTK_TEXT_VIEW(e_note));
		GtkWidget *f = gtk_frame_new(NULL);
		gtk_widget_set_size_request(f, -1, 70);
		gtk_container_add(GTK_CONTAINER(f), e_note);
		gtk_box_pack_start(GTK_BOX(h), f, TRUE, TRUE, 0);
		gtk_box_pack_start(GTK_BOX(content), h, FALSE, FALSE, 2);
	}
	gtk_widget_show_all(content);
}

void card_show(Contact *c)
{
	if (editing && cur && c != cur)
		card_edit(FALSE);
	cur = c;
	editing = FALSE;
	build();
}

static char *entry_text(GtkWidget *e)
{
	if (!e)
		return NULL;
	const char *t = gtk_entry_get_text(GTK_ENTRY(e));
	char *s = g_strstrip(g_strdup(t));
	if (!*s) {
		g_free(s);
		return NULL;
	}
	return s;
}

static gboolean same_field(const Field *a, const Field *b)
{
	if (g_strcmp0(a->value, b->value))
		return FALSE;
	for (int i = 0; i < 7; i++)
		if (g_strcmp0(a->parts[i], b->parts[i]))
			return FALSE;
	return TRUE;
}

static gboolean has_field(GPtrArray *fields, const Field *f)
{
	for (guint i = 0; i < fields->len; i++)
		if (same_field(fields->pdata[i], f))
			return TRUE;
	return FALSE;
}

/* The row as it was put there from f, not changed since. */
static gboolean row_is(FRow *r, FieldKind k, const Field *f)
{
	if (r->kind != k)
		return FALSE;
	if (k != F_ADDRESS) {
		g_autofree char *v = entry_text(r->value);
		return !g_strcmp0(v, f->value);
	}
	GtkWidget *e[] = {r->street, r->city, r->region, r->code, r->country};
	for (int i = 0; i < 5; i++) {
		g_autofree char *v = entry_text(e[i]);
		if (g_strcmp0(v ? v : "", f->parts[i + 2] ? f->parts[i + 2] : ""))
			return FALSE;
	}
	return TRUE;
}

static void merge_entry(GtkWidget *e, const char *was, const char *now)
{
	g_autofree char *t = entry_text(e);
	if (g_strcmp0(was ? was : "", now ? now : "") && !strcmp(t ? t : "", was ? was : ""))
		gtk_entry_set_text(GTK_ENTRY(e), now ? now : "");
}

/* The card being changed here was changed elsewhere (another device, through the sync), from c to now: what's
 * different there goes into the fields nobody has touched here, so that Done keeps both. */
void card_merge(Contact *c, Contact *now)
{
	if (!card_editing() || c != cur || !e_first)
		return;
	merge_entry(e_first, c->first, now->first);
	merge_entry(e_last, c->last, now->last);
	merge_entry(e_org, c->org, now->org);
	merge_entry(e_job, c->job, now->job);
	merge_entry(e_nick, c->nickname, now->nickname);
	if (g_strcmp0(c->bday, now->bday)) {
		g_autofree char *t = entry_text(e_bday), *b = t ? parse_bday(t) : NULL;
		if (!g_strcmp0(b && *b ? b : NULL, c->bday)) {
			g_autofree char *n = bday_words(now->bday);
			gtk_entry_set_text(GTK_ENTRY(e_bday), n ? n : "");
		}
	}
	GtkTextBuffer *nb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(e_note));
	GtkTextIter a, z;
	gtk_text_buffer_get_bounds(nb, &a, &z);
	g_autofree char *note = gtk_text_buffer_get_text(nb, &a, &z, FALSE);
	if (g_strcmp0(c->note, now->note) && !strcmp(note, c->note ? c->note : ""))
		gtk_text_buffer_set_text(nb, now->note ? now->note : "", -1);
	for (int k = 0; k < F_KINDS; k++) {
		for (guint i = 0; i < c->fields[k]->len; i++) {
			Field *f = c->fields[k]->pdata[i];
			for (guint j = 0; j < frows->len && !has_field(now->fields[k], f); j++) {
				FRow *r = frows->pdata[j];
				if (row_is(r, k, f)) {
					gtk_widget_destroy(r->box);
					g_ptr_array_remove_index(frows, j);
					break;
				}
			}
		}
		for (guint i = 0; i < now->fields[k]->len; i++) {
			Field *f = now->fields[k]->pdata[i];
			gboolean there = has_field(c->fields[k], f);
			for (guint j = 0; j < frows->len && !there; j++)
				there = row_is(frows->pdata[j], k, f);
			if (!there) {
				FRow *r = add_frow(k, f);
				gtk_box_pack_start(GTK_BOX(sections[k]), r->box, FALSE, FALSE, 0);
				gtk_widget_show_all(r->box);
			}
		}
	}
}

/* Done: what's in the fields becomes the card. */
static void commit(void)
{
	if (!cur || !e_first)
		return;
	contact_catch_up(cur);
	g_free(cur->first);
	g_free(cur->last);
	g_free(cur->org);
	g_free(cur->job);
	g_free(cur->nickname);
	cur->first = entry_text(e_first);
	cur->last = entry_text(e_last);
	cur->org = entry_text(e_org);
	cur->job = entry_text(e_job);
	cur->nickname = entry_text(e_nick);
	cur->company = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(e_company)) && cur->org;
	g_autofree char *bt = entry_text(e_bday);
	if (!bt) {
		g_clear_pointer(&cur->bday, g_free);
	} else {
		char *b = parse_bday(bt);
		if (b) {
			g_free(cur->bday);
			cur->bday = *b ? b : (g_free(b), NULL);
		} else {
			window_status(_("The birthday wasn't a date Contacts understands, so it wasn't changed."), TRUE);
		}
	}
	GtkTextBuffer *nb = gtk_text_view_get_buffer(GTK_TEXT_VIEW(e_note));
	GtkTextIter a, z;
	gtk_text_buffer_get_bounds(nb, &a, &z);
	g_free(cur->note);
	cur->note = gtk_text_buffer_get_text(nb, &a, &z, FALSE);
	if (!*g_strstrip(cur->note))
		g_clear_pointer(&cur->note, g_free);
	for (int k = 0; k < F_KINDS; k++)
		g_ptr_array_set_size(cur->fields[k], 0);
	for (guint i = 0; i < frows->len; i++) {
		FRow *r = frows->pdata[i];
		const char *label = label_kept(gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(r->label)))));
		Field *f = field_new(*label ? label : "other", NULL);
		if (r->kind == F_ADDRESS) {
			f->parts[0] = g_strdup(r->pobox);
			f->parts[1] = g_strdup(r->extended);
			f->parts[2] = entry_text(r->street);
			f->parts[3] = entry_text(r->city);
			f->parts[4] = entry_text(r->region);
			f->parts[5] = entry_text(r->code);
			f->parts[6] = entry_text(r->country);
			gboolean empty = !f->parts[6] || !g_strcmp0(f->parts[6], r->given);
			for (int p = 0; p < 6; p++)
				empty &= !f->parts[p];
			if (empty) {
				field_free(f);
				continue;
			}
		} else {
			g_free(f->value);
			f->value = entry_text(r->value);
			if (!f->value) {
				field_free(f);
				continue;
			}
		}
		g_ptr_array_add(cur->fields[r->kind], f);
	}
	GError *err = NULL;
	if (!contact_save(cur, &err)) {
		window_status(err->message, TRUE);
		g_error_free(err);
	}
}

void card_edit(gboolean on)
{
	if (!cur || (on && !book_writable(cur->book)))
		return;
	if (!on && editing) {
		commit();
		editing = FALSE;
		build();
		window_refresh();       /* (its name may sort it elsewhere) */
		window_sync(FALSE);
		return;
	}
	editing = on;
	build();
	if (on && e_first)
		gtk_widget_grab_focus(cur->company ? e_org : e_first);
}

static void on_edit(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	window_search_now();
	card_edit(!editing);
}

static void on_share(GtkButton *b, gpointer u)
{
	(void)b; (void)u;
	window_search_now();
	if (!cur)
		return;
	GtkFileChooserNative *fc = gtk_file_chooser_native_new(_("Export vCard"), GTK_WINDOW(main_window), GTK_FILE_CHOOSER_ACTION_SAVE,
							       _("Export"), _("Cancel"));
	gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
	g_autofree char *name = g_strconcat(cur->display, ".vcf", NULL), *uid = g_strdup(cur->uid);
	gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), name);
	if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(fc)) == GTK_RESPONSE_ACCEPT && cur && !g_strcmp0(cur->uid, uid)) {
		g_autofree char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
		g_autoptr(GPtrArray) one = g_ptr_array_new();
		g_ptr_array_add(one, cur);
		GError *err = NULL;
		if (!export_vcf(one, path, &err)) {
			window_status(err->message, TRUE);
			g_error_free(err);
		}
	}
	g_object_unref(fc);
}

/* Print: the card as it's shown (its picture, name and fields), through GTK's print dialog (g4print.h),
 * whose Print to File makes a PDF. */
void card_print(GtkWindow *parent)
{
	Contact *c = card_contact();
	if (!c || card_editing() || !content)
		return;
	g4_print_widget(parent, c->display && *c->display ? c->display : _("Contact"), NULL, content);
}

GtkWidget *card_new(void)
{
	frows = g_ptr_array_new_with_free_func((GDestroyNotify)frow_free);
	root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_style_context_add_class(gtk_widget_get_style_context(root), "card");
	gtk_style_context_add_class(gtk_widget_get_style_context(root), "g4-content");
	GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
	gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
	gtk_container_set_border_width(GTK_CONTAINER(content), 26);
	gtk_container_add(GTK_CONTAINER(sw), content);
	gtk_box_pack_start(GTK_BOX(root), sw, TRUE, TRUE, 0);
	GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_style_context_add_class(gtk_widget_get_style_context(bar), "bottom");
	GtkWidget *add = gtk_menu_button_new();
	gtk_button_set_label(GTK_BUTTON(add), "+");
	gtk_widget_set_tooltip_text(add, _("New contact or group"));
	gtk_menu_button_set_popup(GTK_MENU_BUTTON(add), window_add_menu());
	gtk_box_pack_start(GTK_BOX(bar), add, FALSE, FALSE, 0);
	share_btn = gtk_button_new_from_icon_name("document-send-symbolic", GTK_ICON_SIZE_MENU);
	gtk_widget_set_tooltip_text(share_btn, _("Export this card"));
	g_signal_connect(share_btn, "clicked", G_CALLBACK(on_share), NULL);
	gtk_box_pack_end(GTK_BOX(bar), share_btn, FALSE, FALSE, 0);
	edit_btn = gtk_button_new_with_label(_("Edit"));
	gtk_widget_set_size_request(edit_btn, 72, -1);
	g_signal_connect(edit_btn, "clicked", G_CALLBACK(on_edit), NULL);
	gtk_box_pack_end(GTK_BOX(bar), edit_btn, FALSE, FALSE, 0);
	gtk_box_pack_end(GTK_BOX(root), bar, FALSE, FALSE, 0);
	return root;
}
