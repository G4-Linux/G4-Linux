/* SPDX-License-Identifier: GPL-2.0-or-later */
/* G4 Linux's mark, made by branding/art/make-mark.py from mark.svg: change it there.
 * As distances from its outline, negative inside, in units (the letters 24 tall and 44 wide), centred, y up:
 * for drawing it at any size, bevelled, or cut into glass. And paua's colours, across it. */
static float mark_box(float x, float y, float x0, float y0, float x1, float y1)
{
	float cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, hx = (x1 - x0) / 2, hy = (y1 - y0) / 2;
	float dx = fabsf(x - cx) - hx, dy = fabsf(y - cy) - hy;
	float ox = fmaxf(dx, 0), oy = fmaxf(dy, 0);
	return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0);
}

static float mark_g(float x, float y)
{
	float ring = fmaxf(mark_box(x, y, 8, 8, 12, 16) - 8, 3 - mark_box(x, y, 8, 8, 12, 16));
	float mouth = mark_box(x, y, 7.5f, 7.2f, 25, 11.2f);
	float bar = mark_box(x, y, 10.4f, 11.2f, 20, 15.6f);
	return fminf(fmaxf(ring, -mouth), bar);
}

static float mark_4(float x, float y)
{
	float stem = mark_box(x, y, 12, 0, 17, 24), bar = mark_box(x, y, 0, 14.2f, 20, 19);
	/* The slope: 4.5 thick, between its outer edge and the counter's. */
	float in = (x - 11.2f) * .79935f + y * .60086f;
	bar = fmaxf(bar, -in);                  /* (its tip is cut by the slope) */
	float slope = fmaxf(fmaxf(-in, in - 4.5f), fmaxf(fmaxf(-y, -x), fmaxf(y - 19, x - 17)));
	return fminf(fminf(stem, bar), slope);
}

static float mark_distance(float X, float Y)
{
	float x = X + 22, y = 12 - Y;
	return fminf(mark_g(x, y), mark_4(x - 24, y));
}

/* Teal, blue, violet: the colour (0 to 255) at X, -22 to 22. */
static void mark_colour_at(float X, float c[3])
{
	static const float paua[3][3] = {{31, 193, 160}, {30, 143, 232}, {124, 92, 232}};
	float t = fminf(fmaxf((X + 22) / 44, 0), 1) * 2;
	int i = t >= 1;
	for (int k = 0; k < 3; k++)
		c[k] = paua[i][k] + (paua[i + 1][k] - paua[i][k]) * (t - i);
}
