/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Undo and redo for a GtkTextView (GTK 3 has none): typed words, pasted and deleted text,
 * each put back with the cursor where it was. Plain text only: formatting isn't followed.
 *
 *   text_undo_attach(view)        from here on, what's changed can be undone (Ctrl/Command-Z,
 *                                 with Shift to redo); what's there already can't
 *   text_undo(view), text_redo(view)     FALSE: there's nothing to undo
 *   text_undo_clear(view)         forget it all (another text was put in)
 * Shared by the apps that have such a view (a copy in each, like g4menu.h). */
#ifndef TEXTUNDO_H
#define TEXTUNDO_H
#include <gtk/gtk.h>
#include <string.h>

typedef struct {
	gboolean insert;
	int at;                   /* in characters */
	char *text;
	guint group;              /* changes made in one go are undone in one go */
} TextUndoStep;

typedef struct {
	GtkTextBuffer *buf;
	GPtrArray *undo, *redo;
	gsize bytes;              /* kept for undoing (a limit: these are small Macs) */
	guint group;
	int depth;
	gboolean own;             /* it's undoing: not something to record */
	gboolean typing;          /* the last step is a word being typed */
} TextUndo;

#define TEXTUNDO_MAX (4 << 20)

static void textundo_step_free(gpointer p)
{
	TextUndoStep *s = p;
	g_free(s->text);
	g_free(s);
}

static void textundo_free(gpointer p)
{
	TextUndo *t = p;
	g_ptr_array_free(t->undo, TRUE);
	g_ptr_array_free(t->redo, TRUE);
	g_free(t);
}

static void textundo_add(TextUndo *t, gboolean insert, int at, char *text)
{
	glong n = g_utf8_strlen(text, -1);
	TextUndoStep *last = t->undo->len ? t->undo->pdata[t->undo->len - 1] : NULL;
	g_ptr_array_set_size(t->redo, 0);
	gboolean space = n == 1 && g_unichar_isspace(g_utf8_get_char(text));
	if (last && t->typing && n == 1 && last->insert == insert && strlen(last->text) < 4096) {
		glong ln = g_utf8_strlen(last->text, -1);
		char *join = NULL;
		gboolean after_space = g_unichar_isspace(g_utf8_get_char(g_utf8_offset_to_pointer(last->text, ln - 1)));
		if (insert && at == last->at + ln && !(after_space && !space))
			join = g_strconcat(last->text, text, NULL);
		else if (!insert && at + 1 == last->at)      /* Backspace */
			join = g_strconcat(text, last->text, NULL), last->at = at;
		else if (!insert && at == last->at)          /* Delete */
			join = g_strconcat(last->text, text, NULL);
		if (join) {
			t->bytes += strlen(text);
			g_free(last->text);
			last->text = join;
			g_free(text);
			return;
		}
	}
	TextUndoStep *s = g_new0(TextUndoStep, 1);
	s->insert = insert;
	s->at = at;
	s->text = text;
	s->group = t->group;
	t->bytes += strlen(text);
	t->typing = n == 1;
	g_ptr_array_add(t->undo, s);
	while (t->bytes > TEXTUNDO_MAX && t->undo->len > 1) {
		t->bytes -= MIN(t->bytes, strlen(((TextUndoStep *)t->undo->pdata[0])->text));
		g_ptr_array_remove_index(t->undo, 0);
	}
}

static void textundo_insert(GtkTextBuffer *b, GtkTextIter *at, char *text, int len, TextUndo *t)
{
	(void)b;
	if (!t->own && len)
		textundo_add(t, TRUE, gtk_text_iter_get_offset(at), g_strndup(text, len < 0 ? strlen(text) : (gsize)len));
}

static void textundo_delete(GtkTextBuffer *b, GtkTextIter *from, GtkTextIter *to, TextUndo *t)
{
	if (t->own)
		return;
	int a = gtk_text_iter_get_offset(from), z = gtk_text_iter_get_offset(to);
	if (a == z)
		return;
	/* (a picture in the text counts as one character, so the places stay right) */
	char *s = gtk_text_buffer_get_slice(b, from, to, TRUE);
	textundo_add(t, FALSE, MIN(a, z), s);
}

static void textundo_begin(GtkTextBuffer *b, TextUndo *t)
{
	(void)b;
	if (!t->depth++)
		t->group++;
}

static void textundo_end(GtkTextBuffer *b, TextUndo *t)
{
	(void)b;
	if (t->depth && !--t->depth)
		t->group++;
}

static TextUndo *textundo_of(GtkTextView *v)
{
	return v ? g_object_get_data(G_OBJECT(gtk_text_view_get_buffer(v)), "text-undo") : NULL;
}

static gboolean textundo_run(GtkTextView *v, gboolean redo)
{
	TextUndo *t = textundo_of(v);
	GPtrArray *from = t ? (redo ? t->redo : t->undo) : NULL, *to = t ? (redo ? t->undo : t->redo) : NULL;
	if (!from || !from->len)
		return FALSE;
	guint group = ((TextUndoStep *)from->pdata[from->len - 1])->group;
	t->own = TRUE;
	t->typing = FALSE;
	int cursor = 0;
	gtk_text_buffer_begin_user_action(t->buf);
	while (from->len && ((TextUndoStep *)from->pdata[from->len - 1])->group == group) {
		TextUndoStep *s = g_ptr_array_steal_index(from, from->len - 1);
		int n = (int)g_utf8_strlen(s->text, -1);
		GtkTextIter a, b;
		gtk_text_buffer_get_iter_at_offset(t->buf, &a, s->at);
		if (s->insert == redo) {
			gtk_text_buffer_insert(t->buf, &a, s->text, -1);
			cursor = s->at + n;
		} else {
			gtk_text_buffer_get_iter_at_offset(t->buf, &b, s->at + n);
			gtk_text_buffer_delete(t->buf, &a, &b);
			cursor = s->at;
		}
		g_ptr_array_add(to, s);
	}
	gtk_text_buffer_end_user_action(t->buf);
	t->own = FALSE;
	GtkTextIter c;
	gtk_text_buffer_get_iter_at_offset(t->buf, &c, cursor);
	gtk_text_buffer_place_cursor(t->buf, &c);
	gtk_text_view_scroll_mark_onscreen(v, gtk_text_buffer_get_insert(t->buf));
	return TRUE;
}

static inline gboolean text_undo(GtkTextView *v)
{
	return textundo_run(v, FALSE);
}

static inline gboolean text_redo(GtkTextView *v)
{
	return textundo_run(v, TRUE);
}

static inline void text_undo_clear(GtkTextView *v)
{
	TextUndo *t = textundo_of(v);
	if (!t)
		return;
	g_ptr_array_set_size(t->undo, 0);
	g_ptr_array_set_size(t->redo, 0);
	t->bytes = 0;
	t->typing = FALSE;
}

static gboolean textundo_key(GtkWidget *w, GdkEventKey *e, gpointer u)
{
	(void)u;
	guint mods = e->state & gtk_accelerator_get_default_mod_mask() & ~GDK_SHIFT_MASK;
	guint k = gdk_keyval_to_lower(e->keyval);
	if (k != GDK_KEY_z || (mods != GDK_CONTROL_MASK && mods != GDK_SUPER_MASK && mods != GDK_META_MASK))
		return FALSE;
	if (!textundo_run(GTK_TEXT_VIEW(w), (e->state & GDK_SHIFT_MASK) != 0))
		gtk_widget_error_bell(w);
	return TRUE;
}

static inline void text_undo_attach(GtkTextView *v)
{
	TextUndo *t = g_new0(TextUndo, 1);
	t->buf = gtk_text_view_get_buffer(v);
	t->undo = g_ptr_array_new_with_free_func(textundo_step_free);
	t->redo = g_ptr_array_new_with_free_func(textundo_step_free);
	g_signal_connect_data(t->buf, "insert-text", G_CALLBACK(textundo_insert), t, NULL, 0);
	g_signal_connect_data(t->buf, "delete-range", G_CALLBACK(textundo_delete), t, NULL, 0);
	g_signal_connect_data(t->buf, "begin-user-action", G_CALLBACK(textundo_begin), t, NULL, 0);
	g_signal_connect_data(t->buf, "end-user-action", G_CALLBACK(textundo_end), t, NULL, 0);
	g_signal_connect(v, "key-press-event", G_CALLBACK(textundo_key), NULL);
	g_object_set_data_full(G_OBJECT(t->buf), "text-undo", t, textundo_free);
}
#endif
