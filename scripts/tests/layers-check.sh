#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# layers-check.sh COMPOSITOR.c > CHECKED.c: the compositor, checking itself: each box of each
# frame, effects playing or not, is drawn twice, with every layer and then without what's
# covered, over a loud colour both times, and read back. Where the two differ it says so and
# ends (abort). Any of the compositor's tests can be run on what this writes.
awk '
/^static void paint\(void\)$/ {
	print "static void checked_scene(double t)"
	print "{"
	print "\tstatic long boxes_, based_, frames_said;"
	print "\tint x = clip[0], y = sh - clip[3], w = clip[2] - clip[0], h = clip[3] - clip[1], was = occlusion;"
	print "\tif (w <= 0 || h <= 0) { draw_scene(t); return; }"
	print "\tunsigned int *px[2];"
	print "\tfor (int k = 0; k < 2; k++) {"
	print "\t\tpx[k] = malloc((size_t)w * h * 4);"
	print "\t\tglDisable(GL_TEXTURE_RECTANGLE_ARB); glDisable(GL_BLEND);"
	print "\t\tglColor4f(1, 0, 1, 1);"
	print "\t\tglBegin(GL_QUADS); glVertex2f(0, 0); glVertex2f(sw, 0); glVertex2f(sw, sh); glVertex2f(0, sh); glEnd();"
	print "\t\tglColor4f(1, 1, 1, 1);"
	print "\t\tunder_ok = 0;"
	print "\t\tocclusion = k ? was < 0 ? -1 : was : 0;"
	print "\t\tint b0 = based_boxes;"
	print "\t\tdraw_scene(t);"
	print "\t\tif (k) based_ += based_boxes > b0;"
	print "\t\tglPixelStorei(GL_PACK_ROW_LENGTH, 0);"
	print "\t\tglReadPixels(x, y, w, h, GL_BGRA, GL_UNSIGNED_INT_8_8_8_8_REV, px[k]);"
	print "\t}"
	print "\tboxes_++;"
	print "\tstatic long seen_[9]; int with[9] = {0};"
	print "\tstatic const char *what_[9] = {\"see-through\", \"round corners\", \"a shadow\", \"glass\", \"faded\", \"opening or closing\", \"the Dock\", \"jelly\", \"over it all\"};"
	print "\tfor (Win *v = wins; v; v = v->next) {"
	print "\t\tif (!reaches(v, clip)) continue;"
	print "\t\twith[0] |= v->argb; with[1] |= corner_radius(v) > 0; with[2] |= fx.shadows && v->managed; with[3] |= glass_here(v);"
	print "\t\twith[4] |= v->opacity < 0.999f; with[5] |= v->anim == A_OPEN || v->anim == A_CLOSE;"
	print "\t\twith[6] |= v->anim == A_MIN || v->anim == A_RESTORE; with[7] |= v->wob != 0;"
	print "\t}"
	print "\twith[8] = fading_cover() != NULL;"
	print "\tfor (int k = 0; k < 9; k++) seen_[k] += with[k] != 0;"
	print "\tfor (long i = 0; i < (long)w * h; i++)"
	print "\t\tif ((px[0][i] ^ px[1][i]) & 0xffffff) {"
	print "\t\t\tfprintf(stderr, \"g4-compositor: LAYERS DIFFER at %ld,%ld: %06x with every layer, %06x without what is covered; box %d,%d-%d,%d\\n\","
	print "\t\t\t\tx + i % w, clip[3] - 1 - i / w, px[0][i] & 0xffffff, px[1][i] & 0xffffff, clip[0], clip[1], clip[2], clip[3]);"
	print "\t\t\tfor (Win *v = wins; v; v = v->next)"
	print "\t\t\t\tif (showing(v)) fprintf(stderr, \"   %lx %dx%d+%d+%d argb %d managed %d glass %d/%d anim %d wob %d zoom %.2f opacity %.3f shape %d round %d here %d\\n\", v->id, v->tw, v->th, v->x, v->y, v->argb, v->managed, v->glass_said, v->nglass, v->anim, v->wob != 0, v->zoom, v->opacity, v->nshape, v->round, here(v));"
	print "\t\t\tabort();"
	print "\t\t}"
	print "\tfree(px[0]); free(px[1]);"
	print "\tif (boxes_ >= frames_said + 5) {"
	print "\t\tframes_said = boxes_;"
	print "\t\tfprintf(stderr, \"g4-compositor: checked %ld boxes, %ld of them without the wallpaper; with a window:\", boxes_, based_);"
	print "\t\tfor (int k = 0; k < 9; k++) fprintf(stderr, \" %s %ld%s\", what_[k], seen_[k], k < 8 ? \",\" : \"\\n\");"
	print "\t}"
	print "}"
	print ""
}
/^\t\tdraw_scene\(t\);$/ { sub("draw_scene", "checked_scene"); n++ }
{ print }
END { if (n != 1) { print "layers-check: the place to check was not found" > "/dev/stderr"; exit 1 } }' "$1"
