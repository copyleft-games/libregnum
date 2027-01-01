/* lrg-casing.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-detmath-private.h"
#include "lrg-casing.h"

#define MOST_PIECES 20000u

GType
lrg_casing_shape_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CASING_SHAPE_BALL, "LRG_CASING_SHAPE_BALL", "ball" },
			{ LRG_CASING_SHAPE_TUBE, "LRG_CASING_SHAPE_TUBE", "tube" },
			{ 0, NULL, NULL }
		};
		const GType made = g_enum_register_static ("LrgCasingShape", values);

		g_once_init_leave (&type, made);
	}
	return type;
}

gboolean
lrg_casing_init (LrgCasing   *self,
                 const gchar *name)
{
	/* rounded from what encyclopedias say of such things */
	static const struct { const gchar *name; LrgCasing casing; } known[] = {
		{ "none", { LRG_CASING_SHAPE_BALL, 0.0, 1.0, FALSE, 7850.0 } },
		{ "hand-grenade", { LRG_CASING_SHAPE_BALL, 0.21, 0.15, FALSE, 7850.0 } },
		{ "shell-105", { LRG_CASING_SHAPE_TUBE, 12.0, 3.0, FALSE, 7850.0 } }
	};
	guint i;

	g_return_val_if_fail (self != NULL, FALSE);
	*self = known[0].casing;
	for (i = 0; i < G_N_ELEMENTS (known); i++)
		if (g_strcmp0 (known[i].name, name) == 0)
		{
			*self = known[i].casing;
			return TRUE;
		}
	return name == NULL || *name == '\0';
}

gdouble
lrg_casing_get_speed (const LrgCasing *self,
                      const gchar     *explosive,
                      gdouble          charge)
{
	/* sqrt (2 E) of each, m/s: Cooper 1996, table 27.1 */
	static const struct { const gchar *name; gdouble speed; } gurney[] = {
		{ "tnt", 2440.0 }, { "c4", 2700.0 }, { "petn", 2930.0 }, { "comp-b", 2770.0 }, { "anfo", 1900.0 }, { "black-powder", 900.0 }
	};
	gdouble fast = gurney[0].speed;
	guint   i;

	g_return_val_if_fail (self != NULL, 0.0);
	if (!(charge > 0.0) || !(self->mass > 0.0) || !isfinite (charge))
		return 0.0;
	for (i = 0; i < G_N_ELEMENTS (gurney); i++)
		if (g_strcmp0 (gurney[i].name, explosive) == 0)
			fast = gurney[i].speed;
	return fast / sqrt (self->mass / charge + (self->shape == LRG_CASING_SHAPE_BALL ? 0.6 : 0.5));
}

static gint
heavier (gconstpointer a,
         gconstpointer b)
{
	const LrgFragment *x = a, *y = b;

	return x->mass > y->mass ? -1 : x->mass < y->mass ? 1 : 0;
}

guint
lrg_casing_break (const LrgCasing *self,
                  const gchar     *explosive,
                  gdouble          charge,
                  guint64          seed,
                  LrgFragment     *out,
                  guint            n_out,
                  guint           *out_all)
{
	const gdouble          speed = lrg_casing_get_speed (self, explosive, charge);
	g_autofree LrgFragment *all = NULL;
	guint64                rng = lrg_dsp_rng_seed (seed);
	gdouble                mean, sum = 0.0;
	guint                  n, i;

	g_return_val_if_fail (out != NULL || n_out == 0, 0);
	if (out_all != NULL)
		*out_all = 0;
	if (!(speed > 0.0) || !(self->piece > 0.0))
		return 0;
	mean = MAX (1e-3 * self->piece, self->mass / (gdouble) MOST_PIECES);
	n = MAX ((guint) (self->mass / mean + 0.5), 1u);
	all = g_new (LrgFragment, n);
	for (i = 0; i < n; i++)
	{
		LrgFragment  *one = &all[i];
		const gdouble u = MAX (lrg_dsp_rng_unit (&rng), 1e-9), round = 2.0 * LRG_DET_PI * lrg_dsp_rng_unit (&rng), v = lrg_dsp_rng_unit (&rng);
		const gdouble log_ = lrg_det_log (u);
		gdouble       up, across;

		/* N (m) = N0 exp (-sqrt (m / mu)), whose mean is 2 mu */
		one->mass = self->even ? mean : 0.5 * mean * log_ * log_;
		sum += one->mass;
		if (self->shape == LRG_CASING_SHAPE_BALL)
			up = 2.0 * v - 1.0;
		else
		{
			/* within some fifteen degrees of square to the tube; one in ten comes from its ends */
			const gdouble w = lrg_dsp_rng_unit (&rng);

			up = v < 0.1 ? (w < 0.5 ? -1.0 : 1.0) * (0.7 + 0.3 * lrg_dsp_rng_unit (&rng)) : 0.26 * (w + lrg_dsp_rng_unit (&rng) - 1.0);
		}
		across = sqrt (MAX (1.0 - up * up, 0.0));
		one->way[0] = across * lrg_det_cos (round);
		one->way[1] = up;
		one->way[2] = across * lrg_det_sin (round);
		/* the ends of a tube are slower, and no two are the same */
		one->speed = speed * (0.88 + 0.16 * lrg_dsp_rng_unit (&rng)) * (self->shape == LRG_CASING_SHAPE_TUBE && fabs (up) > 0.6 ? 0.6 : 1.0);
	}
	for (i = 0; i < n; i++)
	{
		gdouble edge;

		/* all of them together are the casing */
		all[i].mass *= self->mass / sum;
		/* 2 m / (rho Cd A) with 1.2 for a tumbling chunk, whose area is 1.5 times that of a cube's face (TM 5-1300
		 * has much the same) */
		edge = lrg_det_cbrt (all[i].mass / self->density);
		all[i].reach = 2.0 * all[i].mass / (1.2 * 1.2 * 1.5 * edge * edge);
	}
	qsort (all, n, sizeof *all, heavier);
	if (out_all != NULL)
		*out_all = n;
	n = MIN (n, n_out);
	if (n > 0)
		memcpy (out, all, n * sizeof *all);
	return n;
}
