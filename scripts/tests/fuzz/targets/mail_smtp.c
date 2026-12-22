/* Mail: an SMTP server's answers. */
#include "smtp.c"
#include "fakeconn.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if (!size)
		return 0;
	the_conn = (Conn){(const char *)data + 1, size - 1, 0};
	GError *e = NULL;
	GPtrArray *to = g_ptr_array_new();
	g_ptr_array_add(to, (gpointer)"a@example.org");
	g_ptr_array_add(to, (gpointer)"b@example.org");
	GBytes *m = g_bytes_new_static("Subject: x\n\n.\nhi", 16);
	smtp_send("server", 587, data[0] & 1, "me", "secret", data[0] & 2, "me@example.org", to, m, NULL, NULL, &e);
	g_bytes_unref(m);
	g_ptr_array_free(to, TRUE);
	g_clear_error(&e);
	return 0;
}
