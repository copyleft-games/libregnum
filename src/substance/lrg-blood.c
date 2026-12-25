/* lrg-blood.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How blood falls, lands, looks and fades.  What lies on a floor is in
 * lrg-blood-floor.c.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-blood.h"
#include "lrg-wound-private.h"
#include "lrg-wound-settings-private.h"

/* of a drop of the room's temperature: LrgLiquid "blood" */
#define DENSITY   (1060.0)
#define VISCOSITY (0.0058)
#define TENSION   (0.0568)

/* ==========================================================================
 * Falling and landing
 * ========================================================================== */

gdouble
lrg_blood_get_drop_volume (gdouble radius)
{
	if (!(radius > 0.0) || !isfinite (radius))
		return 0.0;
	return 0.6 * 2.0 * G_PI * MIN (radius, 0.01) * TENSION / (DENSITY * 9.81);
}

/* MacDonell and Bialousz 1971, table 1: m3 and m/s */
static gdouble
fastest_fall (gdouble volume)
{
	static const gdouble seen[4][2] = { { 0.000613e-6, 2.29 }, { 0.001195e-6, 3.32 }, { 0.00502e-6, 4.69 }, { 0.0506e-6, 7.65 } };
	const gdouble        x = log (CLAMP (volume, 1e-15, 1e-6));
	guint                i;

	/* below them by Stokes and Schiller: v goes about with the diameter */
	if (volume <= seen[0][0])
		return seen[0][1] * cbrt (MAX (volume, 0.0) / seen[0][0]);
	for (i = 1; i < 3 && volume > seen[i][0]; i++)
		;
	return seen[i - 1][1] + (seen[i][1] - seen[i - 1][1]) * (x - log (seen[i - 1][0])) / (log (seen[i][0]) - log (seen[i - 1][0]));
}

gdouble
lrg_blood_get_fall_speed (gdouble volume,
                          gdouble height)
{
	gdouble most;

	if (!(volume > 0.0) || !(height > 0.0))
		return 0.0;
	most = fastest_fall (volume);
	return most * sqrt (-expm1 (-2.0 * 9.81 * height / (most * most)));
}

void
lrg_blood_get_stain (gdouble  volume,
                     gdouble  speed,
                     gdouble  angle,
                     gdouble *width,
                     gdouble *length)
{
	gdouble wide = 0.0;
	gdouble sine = 1.0;

	if (volume > 0.0 && isfinite (volume))
	{
		const gdouble d = cbrt (6.0 * volume / G_PI);

		sine = isfinite (angle) ? CLAMP (sin (angle), 0.05, 1.0) : 1.0;
		speed = isfinite (speed) ? MIN (fabs (speed), 1000.0) * sine : 0.0;
		{
			const gdouble we = DENSITY * speed * speed * d / TENSION;
			const gdouble re = DENSITY * speed * d / VISCOSITY;

			/* 3 (1 - cos a) with an angle of 90 degrees while it spreads */
			wide = d * sqrt ((we + 12.0) / (3.0 + (re > 0.0 ? 4.0 * we / sqrt (re) : 0.0)));
		}
	}
	if (width != NULL)
		*width = wide;
	if (length != NULL)
		*length = wide / sine;
}

/* ==========================================================================
 * How it looks
 * ========================================================================== */

gdouble
lrg_blood_get_fade (LrgWoundSettings *settings,
                    gdouble           age)
{
	const gdouble share = _lrg_wound_settings_k (settings, WOUND_K_FADE_SHARE);

	if (!(age > 0.0))
		return 0.0;
	return 1.0 - share * exp (-_lrg_wound_settings_k (settings, WOUND_K_FADE_FAST) * age)
	       - (1.0 - share) * exp (-_lrg_wound_settings_k (settings, WOUND_K_FADE_SLOW) * age);
}

void
_lrg_blood_look_init (LrgBloodLook     *look,
                      LrgWoundSettings *settings)
{
	look->painted = _lrg_wound_settings_paint (settings, look->paint);
	look->dusty = _lrg_wound_settings_dusty (settings);
}

/*
 * What a layer throws back: what is below it, dimmed on the way in and out again, and
 * the dark red of the layer itself.  Eaten by square metre and kilogram: by eye beside
 * photographs of stains on white cloth and tile; the red is let through some ten times
 * as well as the rest, as blood does.  Dry it lets less through; oxidised, no red.
 */
void
_lrg_blood_look_color (const LrgBloodLook *look,
                       gfloat              mass,
                       gfloat              wet,
                       gfloat              fade,
                       const gfloat       *under,
                       gfloat             *color)
{
	static const gfloat fresh[3] = { 10.0f, 60.0f, 52.0f };
	static const gfloat old[3] = { 27.0f, 44.0f, 62.0f };
	static const gfloat deep_fresh[3] = { 0.056f, 0.0036f, 0.0032f };
	static const gfloat deep_old[3] = { 0.030f, 0.0105f, 0.0060f };
	/* what little light a thin layer throws back dark threads between it swallow */
	const gfloat        pale = MIN (0.25f + (under[0] + under[1] + under[2]) / 0.9f, 1.0f);
	const gfloat        back = 1.0f - (1.0f - pale) * expf (-2.0f * mass);
	guint               k;

	/* drying alone darkens: most of what looks like age in the first hour, for what let the
	 * red through is a third as thick then (by eye) */
	fade = CLAMP (fade + 0.60f * (1.0f - wet) * (1.0f - fade), 0.0f, 1.0f);
	for (k = 0; k < 3; k++)
	{
		gfloat eats = fresh[k] + fade * (old[k] - fresh[k]);
		gfloat deep = deep_fresh[k] + fade * (deep_old[k] - deep_fresh[k]);
		gfloat left;

		if (look->painted)
		{
			const gfloat high = MAX (look->paint[0], MAX (look->paint[1], look->paint[2]));

			deep = look->paint[k];
			eats = 60.0f - 50.0f * look->paint[k] / MAX (high, 1e-3f);
		}
		left = expf (-eats * mass);
		color[k] = under[k] * left * (1.0f - 0.25f * wet * (1.0f - left)) + deep * back * (1.0f - left);
	}
}

void
lrg_blood_get_color (LrgWoundSettings *settings,
                     gdouble           mass,
                     gdouble           wet,
                     gdouble           fade,
                     const gfloat     *under,
                     gfloat           *color)
{
	LrgBloodLook look;

	g_return_if_fail (under != NULL && color != NULL);

	_lrg_blood_look_init (&look, settings);
	_lrg_blood_look_color (&look, isfinite (mass) ? (gfloat) CLAMP (mass, 0.0, 1e3) : 0.0f, (gfloat) CLAMP (wet, 0.0, 1.0), (gfloat) CLAMP (fade, 0.0, 1.0),
	                       under, color);
}

/* ==========================================================================
 * The moment of the hit
 * ========================================================================== */

static LrgBloodDrop *
lrg_blood_drop_copy (LrgBloodDrop *self)
{
	return g_memdup2 (self, sizeof *self);
}

G_DEFINE_BOXED_TYPE (LrgBloodDrop, lrg_blood_drop, lrg_blood_drop_copy, g_free)

static void
throw (GArray       *drops,
       GRand        *rand,
       const gfloat *from,
       const gfloat *normal,
       const gfloat *way,
       gdouble       speed,
       gdouble       volume,
       guint         most)
{
	const guint begin = drops->len;
	gdouble     sum = 0.0;

	while (drops->len - begin < most && sum < volume)
	{
		LrgBloodDrop  drop;
		gfloat        w[3];
		gfloat        length = 0.0f;
		/* many small, few large: 0.1 to 2 mm */
		const gdouble d = 1e-3 * CLAMP (0.35 * exp (0.65 * (g_rand_double (rand) + g_rand_double (rand) + g_rand_double (rand) - 1.5) * 2.0), 0.1, 2.0);
		/* the small ones are the fast ones */
		const gdouble v = speed * pow (g_rand_double (rand), 1.6) * CLAMP (0.45e-3 / d, 0.25, 1.0);
		guint         k;

		for (k = 0; k < 3; k++)
		{
			w[k] = 0.6f * way[k] + 0.4f * normal[k] + 0.45f * (gfloat) (g_rand_double (rand) + g_rand_double (rand) - 1.0);
			length += w[k] * w[k];
		}
		length = sqrtf (MAX (length, 1e-9f));
		drop.volume = (gfloat) (G_PI / 6.0 * d * d * d);
		if (sum + drop.volume > volume)
			drop.volume = (gfloat) (volume - sum);
		sum += drop.volume;
		for (k = 0; k < 3; k++)
		{
			drop.velocity[k] = (gfloat) v * w[k] / length;
			drop.position[k] = from[k] + 0.004f * normal[k];
		}
		g_array_append_val (drops, drop);
	}
}

GArray *
lrg_blood_make_spatter (LrgWoundSettings    *settings,
                        const LrgWoundTrack *track,
                        const gfloat        *normal_in,
                        const gfloat        *normal_out,
                        guint32              seed,
                        guint                most)
{
	GArray       *drops = g_array_new (FALSE, FALSE, sizeof (LrgBloodDrop));
	GRand        *rand;
	gdouble       volume;
	gdouble       hard;
	gfloat        way[3];
	gfloat        length = 0.0f;
	guint         k;

	g_return_val_if_fail (track != NULL && normal_in != NULL && normal_out != NULL, drops);

	if (track->outcome == LRG_WOUND_OUTCOME_STOPPED || track->outcome == LRG_WOUND_OUTCOME_BRUISE || !(track->energy_body > 0.0))
		return drops;
	for (k = 0; k < 3; k++)
	{
		way[k] = track->exit[k] - track->entry[k];
		length += way[k] * way[k];
	}
	length = sqrtf (length);
	for (k = 0; k < 3; k++)
		way[k] = length > 1e-4f ? way[k] / length : -normal_in[k];
	rand = g_rand_new_with_seed (seed);
	volume = _lrg_wound_settings_k (settings, WOUND_K_SPATTER_VOLUME) * track->energy_body / 100.0;
	/* a bullet that is nearly spent throws nothing far */
	hard = CLAMP (track->speed_skin / 350.0, 0.0, 1.0);
	if (track->hole_out > 0.0)
		throw (drops, rand, track->exit, normal_out, way, _lrg_wound_settings_k (settings, WOUND_K_FORWARD_SPEED) * CLAMP (track->speed_out / 300.0, 0.1, 1.0),
		       volume * MIN (G_PI * track->hole_out * track->hole_out / 1e-4, 4.0), most * 3 / 4);
	for (k = 0; k < 3; k++)
		way[k] = -way[k];
	throw (drops, rand, track->entry, normal_in, way, _lrg_wound_settings_k (settings, WOUND_K_BACK_SPEED) * hard,
	       0.25 * volume * MIN (G_PI * track->hole_in * track->hole_in / 1e-4, 1.0), most / 4);
	g_rand_free (rand);
	return drops;
}

void
lrg_blood_drop_advance (LrgBloodDrop *self,
                        const gfloat *gravity,
                        gdouble       dt)
{
	static const gfloat down[3] = { 0.0f, -9.81f, 0.0f };
	gdouble             most;
	guint               steps;
	guint               i;
	guint               k;

	g_return_if_fail (self != NULL);

	if (!(dt > 0.0) || !isfinite (dt))
		return;
	if (gravity == NULL)
		gravity = down;
	dt = MIN (dt, 10.0);
	steps = (guint) CLAMP (ceil (dt / 0.004), 1.0, 200.0);
	dt /= steps;
	most = MAX (fastest_fall (self->volume), 0.05);
	for (i = 0; i < steps; i++)
	{
		const gdouble v = sqrt ((gdouble) self->velocity[0] * self->velocity[0] + (gdouble) self->velocity[1] * self->velocity[1]
		                        + (gdouble) self->velocity[2] * self->velocity[2]);
		/* drag with the square: at the fastest fall it is the weight */
		const gfloat  keep = (gfloat) (1.0 / (1.0 + 9.81 * v / (most * most) * dt));

		for (k = 0; k < 3; k++)
		{
			self->velocity[k] = (self->velocity[k] + gravity[k] * (gfloat) dt) * keep;
			self->position[k] += self->velocity[k] * (gfloat) dt;
		}
	}
}
