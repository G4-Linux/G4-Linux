/* vmshot FILE.png [X Y W H]: save the X screen (or part) as a PNG, for headless tests. */
#include <gtk/gtk.h>
#include <stdlib.h>
int main(int argc, char **argv)
{
	gtk_init(&argc, &argv);
	GdkWindow *root = gdk_get_default_root_window();
	int x = 0, y = 0, w = gdk_window_get_width(root), h = gdk_window_get_height(root);
	if (argc >= 6) {
		x = atoi(argv[2]); y = atoi(argv[3]); w = atoi(argv[4]); h = atoi(argv[5]);
	}
	GdkPixbuf *pb = gdk_pixbuf_get_from_window(root, x, y, w, h);
	return pb && gdk_pixbuf_save(pb, argv[1], "png", NULL, NULL) ? 0 : 1;
}
