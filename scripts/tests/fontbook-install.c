/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Font Book: two different fonts whose files have the same name are both kept; the same one twice is one file.
 *   fontbook-install A/font.ttf B/font.ttf   (HOME a scratch one) */
#include "fontbook.h"
#include <stdio.h>

gint64 started;

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	char *one[] = {argv[1], NULL}, *two[] = {argv[2], NULL}, *bad = NULL;
	fonts_install(one, NULL, NULL, &bad);
	fonts_install(two, NULL, NULL, &bad);
	fonts_install(one, NULL, NULL, &bad);
	fonts_install(two, NULL, NULL, &bad);
	printf("couldn't: %s\n", bad ? bad : "none");
	return bad != NULL;
}
