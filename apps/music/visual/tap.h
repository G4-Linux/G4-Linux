/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tap.h: hearing what a GStreamer playbin plays (tap.c). */
#pragma once
#include "vis.h"
#include <gst/gst.h>

void tap_prepare(GstElement *playbin);  /* once, before it first plays: puts a pass-through element in its way */
bool tap_open(void);                    /* start listening; false: can't */
void tap_close(void);
const Ring *tap_ring(void);
/* The running time of the sound being heard now, `ahead` ns from now; false: nothing plays. */
bool tap_heard(int64_t ahead, int64_t *ns);
/* How much sound is ready beyond what is heard now, in ns; negative: not known. */
int64_t tap_ready(void);
