/* SPDX-License-Identifier: GPL-2.0-or-later */
/* g4-camera: G4 Linux's Camera.
 *
 *   g4-camera      the Camera window (the one already open, if there is one) */
#include "camera.h"
#include "g4tr.h"

int main(int argc, char **argv)
{
	g4_tr_init();
	return cam_run(argc, argv);
}
