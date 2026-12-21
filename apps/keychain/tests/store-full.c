/* SPDX-License-Identifier: GPL-2.0-or-later */
/* A password that can't be written (a full disk: here, a limit on the file's size) must not be said to be saved.
 *   gcc -o store-full tests/store-full.c store.c $(pkg-config --cflags --libs sqlite3 glib-2.0) && ./store-full FILE */
#include "../kc.h"
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>

static int rows;
static void count(const KcRow *r, void *d) { (void)r; (void)d; rows++; }

int main(int argc, char **argv)
{
	if (argc < 2)
		return 2;
	sqlite3 *db = kc_store_open(argv[1]);
	unsigned char big[3000];
	char name[32];
	int saved = 0, refused = 0;
	memset(big, 7, sizeof big);
	for (int i = 0; i < 40; i++) {
		if (i == 20) {
			struct stat st;
			stat(argv[1], &st);
			struct rlimit l = {(rlim_t)st.st_size, (rlim_t)st.st_size};
			signal(SIGXFSZ, SIG_IGN);
			setrlimit(RLIMIT_FSIZE, &l);
		}
		snprintf(name, sizeof name, "site %d", i);
		if (kc_item_put(db, "web", name, "me", name, big, sizeof big) >= 0)
			saved++;
		else
			refused++;
	}
	sqlite3_close(db);
	db = kc_store_open(argv[1]);
	kc_item_list(db, NULL, count, NULL);
	printf("%s  said to be saved: %d, really there: %d (refused: %d)\n", saved == rows && refused ? "PASS" : "FAIL", saved, rows, refused);
	return saved == rows && refused ? 0 : 1;
}
