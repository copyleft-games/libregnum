/* lrg-depth-ears.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDepthEars.
 */

#include "config.h"

#include <math.h>

#include "lrg-depth-ears.h"

#define OPENS  2000.0        /* Pa */
#define LOCKS  12000.0
#define HURTS  8000.0
#define TEARS  35000.0
#define CLEARS 0.3           /* s */

G_DEFINE_BOXED_TYPE (LrgDepthEars, lrg_depth_ears, lrg_depth_ears_copy, lrg_depth_ears_free)

LrgDepthEars *
lrg_depth_ears_copy (const LrgDepthEars *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_depth_ears_free (LrgDepthEars *self)
{
	g_free (self);
}

void
lrg_depth_ears_step (LrgDepthEars *self,
                     gdouble       pressure,
                     gboolean      swallows,
                     gdouble       dt)
{
	g_return_if_fail (self != NULL);
	if (!(pressure >= 0.0 && pressure < 1e12) || !(dt > 0.0))
		return;
	if (!(self->middle > 0.0) || self->torn)
		self->middle = pressure;
	/* out it goes by itself, down to what holds the tube shut */
	if (self->middle - pressure > OPENS)
		self->middle = pressure + OPENS + (self->middle - pressure - OPENS) * exp (-dt / CLEARS);
	else if (swallows && pressure - self->middle < LOCKS)
		self->middle = pressure + (self->middle - pressure) * exp (-dt / CLEARS);
	self->squeeze = pressure - self->middle;
	if (fabs (self->squeeze) >= TEARS)
	{
		self->torn = TRUE;
		self->pain = 1.0;
		self->middle = pressure;
		self->squeeze = 0.0;
		return;
	}
	if (self->torn)
		self->pain = MAX (self->pain - dt / 60.0, 0.0);
	else
		self->pain = CLAMP ((fabs (self->squeeze) - HURTS) / (TEARS - HURTS), 0.0, 1.0);
}
