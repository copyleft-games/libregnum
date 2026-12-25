/* lrg-grain.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGrain.
 */

#include "config.h"

#include <math.h>

#include "lrg-grain.h"
#include "lrg-make-private.h"

G_DEFINE_BOXED_TYPE (LrgGrain, lrg_grain, lrg_grain_copy, lrg_grain_free)

GType
lrg_grain_break_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GRAIN_BREAK_ACROSS, "LRG_GRAIN_BREAK_ACROSS", "across" },
			{ LRG_GRAIN_BREAK_SPLIT, "LRG_GRAIN_BREAK_SPLIT", "split" },
			{ LRG_GRAIN_BREAK_SHEAR, "LRG_GRAIN_BREAK_SHEAR", "shear" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgGrainBreak", values));
	}
	return type;
}

LrgGrain *
lrg_grain_copy (const LrgGrain *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_grain_free (LrgGrain *self)
{
	g_free (self);
}

void
lrg_grain_read (LrgGrain       *self,
                const LrgStuff *stuff)
{
	const gdouble ratio = make_within (lrg_stuff_ask_or (stuff, "grain-ratio", 1.0), 1e-4, 1.0);
	gdouble       guess;

	g_return_if_fail (self != NULL && stuff != NULL);
	self->stiffness = make_within (lrg_stuff_ask_or (stuff, "stiffness", 1e9), 1.0, 1e15);
	self->poisson_ratio = make_within (lrg_stuff_ask_or (stuff, "poisson-ratio", 0.3), 0.0, 0.49);
	self->stiffness_across = self->stiffness * make_within (lrg_stuff_ask_or (stuff, "grain-stiffness", ratio), 1e-4, 1.0);
	guess = ratio < 0.99 ? self->stiffness / 16.0 : 0.5 * self->stiffness / (1.0 + self->poisson_ratio);
	self->shear_stiffness = make_within (lrg_stuff_ask_or (stuff, "shear-stiffness", guess), 0.1, 1e15);
	self->tension = make_within (lrg_stuff_ask_or (stuff, "tensile-strength", lrg_stuff_ask_or (stuff, "yield-strength", 1e6)), 1.0, 1e13);
	self->compression = make_within (lrg_stuff_ask_or (stuff, "compressive-strength", self->tension), 1.0, 1e13);
	self->shear = make_within (lrg_stuff_ask_or (stuff, "shear-strength", self->tension * (ratio < 0.99 ? 0.1 : 0.577)), 1.0, 1e13);
	self->tension_across = self->tension * ratio;
	/* fibres that are pressed together hold more than those pulled apart */
	self->compression_across = MIN (self->compression, MAX (self->compression * ratio, self->tension_across));
}

gdouble
lrg_grain_hankinson (gdouble along,
                     gdouble across,
                     gdouble angle,
                     gdouble power)
{
	const gdouble s = pow (fabs (sin (angle)), power);
	const gdouble c = pow (fabs (cos (angle)), power);
	const gdouble below = along * s + across * c;

	return along > 0.0 && across > 0.0 && below > 0.0 ? along * across / below : 0.0;
}

gdouble
lrg_grain_get_stiffness (const LrgGrain *self,
                         gdouble         angle)
{
	const gdouble c2 = cos (angle) * cos (angle);
	const gdouble s2 = 1.0 - c2;

	g_return_val_if_fail (self != NULL, 0.0);
	return 1.0 / (c2 * c2 / self->stiffness + (1.0 / self->shear_stiffness - 2.0 * self->poisson_ratio / self->stiffness) * s2 * c2 + s2 * s2 / self->stiffness_across);
}

gdouble
lrg_grain_get_load (const LrgGrain *self,
                    gdouble         along,
                    gdouble         across,
                    gdouble         shear,
                    LrgGrainBreak  *out_break)
{
	gdouble a;
	gdouble b;
	gdouble s;

	g_return_val_if_fail (self != NULL, 0.0);
	a = along / (along >= 0.0 ? self->tension : self->compression);
	b = across / (across >= 0.0 ? self->tension_across : self->compression_across);
	s = shear / self->shear;
	if (out_break != NULL)
		*out_break = fabs (s) >= fabs (a) && fabs (s) >= fabs (b) ? LRG_GRAIN_BREAK_SHEAR :
		             fabs (b) > fabs (a) ? LRG_GRAIN_BREAK_SPLIT : LRG_GRAIN_BREAK_ACROSS;
	return sqrt (MAX (a * a - along * across / ((along >= 0.0 ? self->tension : self->compression) * (along >= 0.0 ? self->tension : self->compression)) + b * b + s * s, 0.0));
}

gdouble
lrg_grain_get_strength (const LrgGrain *self,
                        gdouble         angle,
                        gboolean        pressed,
                        LrgGrainBreak  *out_break)
{
	const gdouble sign = pressed ? -1.0 : 1.0;
	const gdouble c = cos (angle);
	const gdouble s = sin (angle);
	gdouble       load;

	g_return_val_if_fail (self != NULL, 0.0);
	load = lrg_grain_get_load (self, sign * c * c, sign * s * s, sign * s * c, out_break);
	return load > 0.0 ? 1.0 / load : 0.0;
}

gdouble
lrg_grain_get_crack (const LrgGrain *self,
                     gdouble         angle)
{
	gdouble best = 0.0;
	gdouble most = -1.0;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	/* a crack square to the pull; @turn is how far it kinks out of its line */
	for (i = 0; i <= 180; i++)
	{
		const gdouble turn = ((gdouble) i - 90.0) * G_PI / 180.0;
		const gdouble way = angle + 0.5 * G_PI + turn;       /* against the grain */
		const gdouble opens = pow (cos (0.5 * turn), 3.0);   /* hoop stress of mode I */
		const gdouble s2 = sin (way) * sin (way);
		const gdouble holds = self->tension * s2 + self->tension_across * (1.0 - s2);

		if (opens / holds > most * (1.0 + 1e-9))
		{
			most = opens / holds;
			best = way;
		}
	}
	best = fabs (remainder (best, G_PI));
	return best < 0.5 * G_PI / 180.0 ? 0.0 : best;
}
