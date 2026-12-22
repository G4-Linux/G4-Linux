/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-scan: G4 Linux's Scan.
 *
 *   g4-scan             the Scan window (the one already open, if there is one)
 *   g4-scan --photos    ...set to save pictures in Pictures, for Photos */
#include "scan.h"
#include "g4tr.h"

int main(int argc, char **argv)
{
	g4_tr_init();
	return scan_run(argc, argv);
}
