/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A printer's window in Settings (Printers & Scanners), without the rest of it: for still-in-use.sh, which has hands.c
 * press Pause Printer and close the window while a pkexec of the test's is still at it. */
#include "pane-printers.c"

GtkWidget *settings_window;

void settings_fit(void) {}
void settings_lock_refresh(void) {}

int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	settings_window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
	gtk_widget_show(settings_window);
	open_queue("office", "Office");
	gtk_main();
	return 0;
}
