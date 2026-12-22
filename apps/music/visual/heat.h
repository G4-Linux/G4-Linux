/* SPDX-License-Identifier: GPL-2.0-or-later */
/* heat.h: how warm the Mac is, for a picture that may be left on for a whole album. */
#pragma once

/* Where a sensor gives no limit of its own (heat.c says how one that does is read): */
#define HEAT_LESS 68                    /* C: less detail; */
#define HEAT_SLOW 71                    /* and fewer frames; */
#define HEAT_REST 74                    /* and none, until it has cooled */
#define HEAT_BACK 5                     /* each step is taken back this far under where it began */

int heat_now(void);                     /* the warmest sensor, in C; -1: this Mac has none we can read */
int heat_felt(void);                    /* the same, but each sensor against its own limit, as if all had the steps below */
int heat_blind(void);                   /* after either: 1 if the processor or the graphics chip has no sensor we can read */
int heat_step(int step, int c);         /* from this step (0 cool, 1 less, 2 slow, 3 rest), the next at this temperature */
