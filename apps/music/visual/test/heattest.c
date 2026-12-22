/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Tests of heat.c: the steps and their way back, sensors that lie, and a Mac with none. */
#include "../heat.c"
#include <glib.h>
#include <glib/gstdio.h>
#include <stdio.h>
int main(void)
{
	int bad = 0;
	static const struct { int from, c, to; } t[] = {{0, 61, 0}, {0, 67, 0}, {0, 68, 1}, {1, 66, 1}, {1, 63, 0}, {1, 71, 2}, {2, 67, 2}, {2, 66, 1},
		{2, 74, 3}, {3, 73, 3}, {3, 70, 3}, {3, 69, 2}, {0, 90, 3}, {3, 40, 0}, {3, -1, 0}, {0, -1, 0}};
	for (unsigned i = 0; i < G_N_ELEMENTS(t); i++)
		if (heat_step(t[i].from, t[i].c) != t[i].to) {
			printf("FAIL from %d at %d C: %d, not %d\n", t[i].from, t[i].c, heat_step(t[i].from, t[i].c), t[i].to);
			bad++;
		}
	g_autofree char *d = g_dir_make_tmp("heat-XXXXXX", NULL), *a = g_build_filename(d, "sensor1_temperature", NULL), *b = g_build_filename(d, "sensor2_temperature", NULL);
	g_file_set_contents(a, "47\n", -1, NULL);
	g_file_set_contents(b, "61\n", -1, NULL);
	g_setenv("G4_VISUAL_SENSORS", d, TRUE);
	bad += heat_now() != 61;
	g_file_set_contents(b, "255\n", -1, NULL);
	for (int i = 0; i < 6; i++)
		bad += heat_now() != 61;        /* nonsense for once: what it said last */
	bad += heat_now() != 47;                /* for good: left out */
	g_unlink(b);
	bad += heat_now() != 47;
	g_unlink(a);
	for (int i = 0; i < 6; i++)
		heat_now();
	bad += heat_now() != -1;                /* and none */
	g_rmdir(d);
	/* what is measured: both parts, or we're blind */
	static const struct { const char *one, *two; int blind; } w[] = {{"CPU TOPSIDE", "GPU ON DIE", 0}, {"CPU TOPSIDE", "BATTERY", 1}, {"CPU TOPSIDE", NULL, 1}, {NULL, NULL, 1}};
	for (unsigned i = 0; i < G_N_ELEMENTS(w); i++) {
		g_autofree char *e = g_dir_make_tmp("heat-XXXXXX", NULL);
		const char *n[4] = {"sensor1_temperature", "sensor2_temperature", "sensor1_location", "sensor2_location"}, *v[4] = {"47", "61", w[i].one, w[i].two};
		char *p[4];
		for (int k = 0; k < 4; k++) {
			p[k] = g_build_filename(e, n[k], NULL);
			if (v[k])
				g_file_set_contents(p[k], v[k], -1, NULL);
		}
		g_setenv("G4_VISUAL_SENSORS", e, TRUE);
		while (files > 0)
			g_free(file[--files]);
		files = -1;
		memset(last, 0, sizeof last);
		memset(missed, 0, sizeof missed);
		if (heat_felt() != 61 || heat_blind() != w[i].blind) {
			printf("FAIL parts %u: blind %d\n", i, heat_blind());
			bad++;
		}
		g_file_set_contents(p[0], "60", -1, NULL);      /* the processor's own steps begin at 59; an unnamed one's at 68 */
		if (heat_felt() != (w[i].one ? 69 : 61)) {
			printf("FAIL the processor at 60: felt %d\n", heat_felt());
			bad++;
		}
		for (int k = 0; k < 4; k++) {
			g_unlink(p[k]);
			g_free(p[k]);
		}
		g_rmdir(e);
	}
	/* limits of their own: a graphics chip good for 95 steps at 85; the lower of max and crit; a fan's start, not under 68 */
	static const struct { const char *name, *limit, *limits, *crit, *crits; int milli, c, felt; } l[] = {
		{"temp1_input", "temp1_max", "95000", NULL, NULL, 1, 80, 63}, {"temp1_input", "temp1_max", "95000", "temp1_crit", "90000", 1, 80, 68},
		{"temp1_input", NULL, NULL, NULL, NULL, 1, 70, 70}, {"sensor1_temperature", "sensor1_limit", "50", NULL, NULL, 0, 55, 55},
		{"sensor1_temperature", "sensor1_limit", "80", NULL, NULL, 0, 75, 65}};
	for (unsigned i = 0; i < G_N_ELEMENTS(l); i++) {
		g_autofree char *e = g_dir_make_tmp("heat-XXXXXX", NULL), *p = g_build_filename(e, l[i].name, NULL), *v = g_strdup_printf("%d", l[i].c * (l[i].milli ? 1000 : 1));
		g_autofree char *q = l[i].limit ? g_build_filename(e, l[i].limit, NULL) : NULL, *r = l[i].crit ? g_build_filename(e, l[i].crit, NULL) : NULL;
		g_file_set_contents(p, v, -1, NULL);
		if (q) g_file_set_contents(q, l[i].limits, -1, NULL);
		if (r) g_file_set_contents(r, l[i].crits, -1, NULL);
		g_setenv("G4_VISUAL_SENSORS", e, TRUE);
		while (files > 0)
			g_free(file[--files]);
		files = -1;
		memset(last, 0, sizeof last);
		memset(missed, 0, sizeof missed);
		if (heat_felt() != l[i].felt || heat_now() != l[i].c) {
			printf("FAIL limits %u: felt %d, not %d\n", i, heat_felt(), l[i].felt);
			bad++;
		}
		g_unlink(p); if (q) g_unlink(q); if (r) g_unlink(r);
		g_rmdir(e);
	}
	while (files > 0)
		g_free(file[--files]);
	printf("%s  heat\n", bad ? "FAIL" : "ok  ");
	return bad != 0;
}
