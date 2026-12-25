/* lrg-ageing-map.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A spot is bare from the month on in which its coat, a little thicker or thinner than
 * the mean, was worn, or in which rust had crept so far from a scratch.  From there on
 * it has lost what bare metal loses: its doses add up, and the loss is that to the
 * power of the law.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ageing-private.h"
#include "lrg-ageing-map.h"

#define SHADES   (96u)
#define THINNEST (1e-8)      /* m of loss where the shades begin */
#define RUNS     (0.35)      /* m that rust runs down until most of it is off */
#define STAYS    (0.0016)    /* share of what is washed off that stays on the way */
#define TINTS    (1.5e-6)    /* m of metal in a stain that hides what is under it */

static gdouble
lattice (gint    x,
         gint    y,
         guint32 seed)
{
	guint32 h = seed ^ ((guint32) x * 0x9E3779B1u) ^ ((guint32) y * 0x85EBCA77u);

	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	h *= 0x297A2D39u;
	h ^= h >> 15;
	return h / 4294967296.0;
}

/* smooth, 0 to 1 */
static gdouble
cloud (gdouble x,
       gdouble y,
       guint32 seed)
{
	const gdouble fx = floor (x), fy = floor (y);
	const gint    ix = (gint) fx, iy = (gint) fy;
	gdouble       u = x - fx, v = y - fy;

	u = u * u * (3.0 - 2.0 * u);
	v = v * v * (3.0 - 2.0 * v);
	return (lattice (ix, iy, seed) * (1.0 - u) + lattice (ix + 1, iy, seed) * u) * (1.0 - v) +
	       (lattice (ix, iy + 1, seed) * (1.0 - u) + lattice (ix + 1, iy + 1, seed) * u) * v;
}

/* near to a normal distribution: patches of a hand, a finger and a grain */
static gdouble
uneven (gdouble x,
        gdouble y,
        guint32 seed)
{
	const gdouble sum = 0.45 * cloud (x * 9.0, y * 9.0, seed) + 0.55 * cloud (x * 31.0, y * 31.0, seed + 1) +
	                    0.60 * cloud (x * 90.0, y * 90.0, seed + 2) + 0.55 * cloud (x * 260.0, y * 260.0, seed + 3) +
	                    0.45 * cloud (x * 700.0, y * 700.0, seed + 4);

	/* a cloud has a mean of 1/2 and a variance of some 0.046 */
	return (sum - 1.30) / (sqrt (0.046 * (0.45 * 0.45 + 0.55 * 0.55 + 0.6 * 0.6 + 0.55 * 0.55 + 0.45 * 0.45)));
}

/* the dose there was when the column @of of the marks came to @value; below 0: not yet */
static gdouble
dose_when (const AgeingMark *marks,
           guint             n,
           gboolean          creep,
           gdouble           value)
{
	guint low = 0, high = n;

#define OF(i) (creep ? marks[i].creep : marks[i].coat)
	if (n == 0 || OF (n - 1) < value)
		return -1.0;
	while (low < high)
	{
		const guint middle = (low + high) / 2;

		if (OF (middle) < value)
			low = middle + 1;
		else
			high = middle;
	}
	if (low == 0)
		return marks[0].dose;
	return marks[low - 1].dose + (marks[low].dose - marks[low - 1].dose) * (value - OF (low - 1)) / MAX (OF (low) - OF (low - 1), 1e-300);
#undef OF
}

void
lrg_ageing_keep_map (LrgAgeing *self)
{
	g_return_if_fail (LRG_IS_AGEING (self));
	_lrg_ageing_keep_marks (self);
}

/* What a condition has: m of rust, how much of each spot paint covers, kg/m2 of streaks. */
typedef struct
{
	gfloat *loss;
	gfloat *covered;
	gfloat *stain;
} Seen;

static void
seen_clear (Seen *seen)
{
	g_free (seen->loss);
	g_free (seen->covered);
	g_free (seen->stain);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (Seen, seen_clear)

static void
read_condition (const LrgCondition *condition,
                LrgConditionKinds  *kinds,
                guint               width,
                guint               height,
                Seen               *out)
{
	const gsize        n = (gsize) width * height;
	const gint         rust = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_RUST);
	g_autofree guint8 *bytes = g_malloc (n);
	gdouble            most = 0.0;
	gsize              i;
	guint              k;

	out->loss = g_new0 (gfloat, n);
	out->covered = g_new0 (gfloat, n);
	out->stain = g_new0 (gfloat, n);
	if (rust >= 0)
	{
		const guint detail = lrg_condition_get_detail (condition);

		for (k = 0; k < detail; k++)
			most = MAX (most, detail > 1 ? lrg_condition_get_at (condition, (guint) rust, k) : lrg_condition_get (condition, (guint) rust));
		if (most > 0.0)
			lrg_condition_fill_texture (condition, rust, most, 1.0, width, height, bytes);
		for (i = 0; i < n && most > 0.0; i++)
			out->loss[i] = (gfloat) (bytes[i] * most / 255.0);
	}
	for (k = 0; k < lrg_condition_get_n_layers (condition); k++)
	{
		const LrgConditionLayerKind *layer;
		gboolean                     streaks;
		gdouble                      full;
		guint                        kind;

		(void) lrg_condition_get_layer (condition, k, -1, &kind, NULL);
		layer = lrg_condition_kinds_get_layer (kinds, kind);
		if (layer == NULL)
			continue;
		streaks = strcmp (layer->name, "rust-stain") == 0;
		if (!streaks && !(layer->seal > 0.0))
			continue;
		full = streaks ? 0.12 : layer->seal;
		lrg_condition_fill_texture (condition, -1 - (gint) k, full, 1.0, width, height, bytes);
		for (i = 0; i < n; i++)
			if (streaks)
				out->stain[i] += (gfloat) (bytes[i] * full / 255.0);
			else
				out->covered[i] = 1.0f - (1.0f - out->covered[i]) * (1.0f - (gfloat) bytes[i] / 255.0f);
	}
}

void
lrg_ageing_fill_map (LrgAgeing          *self,
                     const LrgCondition *condition,
                     LrgConditionKinds  *kinds,
                     const gfloat       *scratches,
                     gdouble             across,
                     guint               width,
                     guint               height,
                     guint32             seed,
                     gfloat             *out_colors,
                     gfloat             *out_relief,
                     gfloat             *out_crust)
{
	g_auto(Seen)       seen = { NULL, NULL, NULL };
	const AgeingMark  *marks;
	g_autofree gfloat *run = NULL;
	AgeingLook         look;
	gdouble            shades[SHADES][3];
	gdouble            step, stays, top;
	guint              n, x, y, i, c;

	g_return_if_fail (LRG_IS_AGEING (self));
	g_return_if_fail (out_colors != NULL);
	g_return_if_fail (condition == NULL || LRG_IS_CONDITION_KINDS (kinds));
	if (width == 0 || height == 0)
		return;
	across = ageing_within (across, 1e-4, 1e5);
	step = across / width;
	marks = _lrg_ageing_get_marks (self, &n);
	_lrg_ageing_get_look (self, &look);
	if (condition != NULL)
		read_condition (condition, kinds, width, height, &seen);
	/* its colour by how much of it is gone */
	top = log (MAX (look.loss * 4.0, 1e-3) / THINNEST);
	for (i = 0; i < SHADES; i++)
		_lrg_ageing_get_shade (self, i == 0 ? 0.0 : THINNEST * exp (top * i / (SHADES - 1)), shades[i]);
	run = g_new0 (gfloat, width);
	stays = exp (-step / RUNS);

	for (y = 0; y < height; y++)
		for (x = 0; x < width; x++)
		{
			const guint   at = y * width + x;
			const gdouble u = x * step, v = y * step;
			const gdouble coat_here = uneven (u, v, seed);
			/* and by where water stays, in patches of a hand and more: there it is through first */
			const gdouble rust_here = 0.6 * uneven (u, v, seed + 101) + 0.8 * uneven (0.25 * u, 0.25 * v, seed + 102);
			gdouble       since = -1.0;                /* the dose it was bared at */
			gdouble       loss = 0.0, covered = 0.0;
			gdouble       crust, stain, from, relief;
			gfloat       *out = &out_colors[3 * at];

			if (seen.loss != NULL)
			{
				/* a spot of it is larger than a grain: that much is made up */
				loss = seen.loss[at] * exp (0.38 * rust_here - 0.072);
				covered = ageing_ramp (seen.covered[at] + 0.10 * ageing_within (coat_here, -2.0, 2.0), 0.35, 0.65);
			}
			else if (look.n_coats == 0)
				since = 0.0;
			else
			{
				if (look.worn > 0.0)
				{
					since = dose_when (marks, n, FALSE, look.coat * MAX (1.0 + look.spread * coat_here, 0.0));
					/* the ones under the outermost: so much of it is through by now */
					if (since >= 0.0 && look.n_coats > 1 && 0.5 * erfc (coat_here / G_SQRT2) > look.worn)
						since = -1.0;
				}
				if (scratches != NULL && look.scratched)
				{
					const gdouble off = scratches[at] - 0.5 * look.scratch_width;
					gdouble       crept = -1.0;

					if (off <= 0.0)
						crept = look.scratch_dose;
					else if (n > 0)
						/* here faster and there slower, in blisters */
						crept = dose_when (marks, n, TRUE, off * exp (0.45 * uneven (u * 0.6, v * 0.6, seed + 202)));
					if (crept >= 0.0 && (since < 0.0 || crept < since))
						since = crept;
				}
				covered = since < 0.0 ? 1.0 : 0.0;
			}
			if (seen.loss == NULL && since >= 0.0 && look.dose > 0.0)
				loss = look.loss * pow (ageing_within (1.0 - since / look.dose, 0.0, 1.0), look.slowing) * exp (0.38 * rust_here - 0.072);
			if (look.thickness < loss)
				loss = look.thickness;

			/* what is there */
			from = loss <= THINNEST ? loss / THINNEST : ageing_within (log (loss / THINNEST) / top * (SHADES - 1), 1.0, SHADES - 1.001);
			i = (guint) from;
			crust = 1.0 - exp (-loss / 4e-6);
			for (c = 0; c < 3; c++)
			{
				gdouble value = shades[i][c] + (shades[MIN (i + 1, SHADES - 1)][c] - shades[i][c]) * (from - i);

				/* rust is no paint: lighter and darker by the grain */
				value *= 1.0 + 0.16 * crust * ageing_within (0.5 * rust_here + 0.5 * coat_here, -2.0, 2.0);
				out[c] = (gfloat) (value * (1.0 - covered) + look.color[c] * (1.0 + 0.012 * ageing_within (coat_here, -2.0, 2.0)) * covered);
			}

			/* what ran down from above, in threads, and what stays of it here */
			{
				const gint sway = lattice ((gint) (u * 400.0), (gint) (v * 60.0), seed + 7) < 0.22 ? (lattice ((gint) (u * 90.0), (gint) (v * 25.0), seed + 8) < 0.5 ? -1 : 1) : 0;
				const gint source = CLAMP ((gint) x + sway, 0, (gint) width - 1);

				run[x] = (gfloat) (0.86 * run[x] + 0.14 * run[source]);
			}
			run[x] = (gfloat) (run[x] * stays);
			stain = 1.0 - exp (-run[x] * (0.10 + 2.6 * pow (cloud (u * 190.0, v * 2.5, seed + 9), 2.5) + 0.4 * cloud (u * 25.0, v * 1.5, seed + 10)) / TINTS);
			if (seen.stain != NULL)
				/* 7850 kg/m3 of iron, 1.59 of rust for each */
				stain = 1.0 - exp (-seen.stain[at] * (0.5 + cloud (u * 190.0, v * 2.5, seed + 9)) / (TINTS * 7850.0 * 1.59));
			stain *= 0.75 * (1.0 - 0.8 * crust * (1.0 - covered));
			for (c = 0; c < 3; c++)
				out[c] = (gfloat) ageing_within (out[c] * (1.0 - stain) + look.stain[c] * stain, 0.0, 1.0);
			run[x] += (gfloat) (loss * look.washes * STAYS * step / 1e-3);

			/* rusted through */
			relief = look.thickness > 0.0 && loss >= look.thickness && covered < 0.5 ? NAN : covered > 0.5 ? look.coat_left + (seen.loss != NULL ? loss * look.swells : 0.0) : loss * (look.swells - 1.0);
			if (out_relief != NULL)
				out_relief[at] = (gfloat) relief;
			if (out_crust != NULL)
				out_crust[at] = (gfloat) MAX (crust * (1.0 - covered), 0.6 * stain);
		}
}
