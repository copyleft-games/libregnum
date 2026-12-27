/* lrg-warm-body.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The way out for heat is a row of resistances: flesh, coat, and the air at its outside,
 * where the wind takes it, the sun gives it, and water dries.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-warm-body.h"

#define ICE        273.15
#define KLEIBER    3.39        /* W by kg^0.75 (Kleiber 1961: 70 kcal a day) */
#define MEEH       0.10        /* m2 by kg^(2/3), as for most mammals */
#define FLESH      0.10        /* m2 K/W of skin and flesh whose vessels are shut (Blaxter 1989: 0.05 to 0.15) */
#define RADIATES   5.0         /* W/(m2 K), black at some 10 °C */
#define STILL      3.5         /* W/(m2 K) of air that is not blown */
#define BLOWN      8.3         /* W/(m2 K) by (m/s)^0.6 (Mitchell 1974, for people) */
#define IN_WATER   150.0       /* W/(m2 K), of a body that is not swimming fast */
#define THROUGH    0.06        /* s/m, a guess: how wind gets into fur */
#define SOAKED     0.15        /* how much a wet coat still keeps: fitted to the wet coat of the cattle table */
#define DARK       0.7         /* of the sun, that a brown coat takes */
#define FACING     0.25        /* of the skin that the sun sees, as of a ball */
#define HOLDS      1.0         /* kg of water by m2 in a coat that is all wet, a guess */
#define BREATH     0.15        /* of what it burns goes with its breath and through its skin */
#define FLESH_HEAT 3470.0      /* J/(kg K) (Burton 1935) */
#define VAPOUR     2.43e6      /* J/kg */
#define AIR_HEAT   1210.0      /* J/(m3 K) */
#define GAS        461.5       /* J/(kg K) of water vapour */
#define SOON       1200.0      /* s, in which it wants to be itself again */
#define LONGEST    60.0        /* s of one step */

void
lrg_warm_body_init (LrgWarmBody *self,
                    gdouble      mass)
{
	g_return_if_fail (self != NULL);
	g_return_if_fail (mass > 0.0 && mass <= 1e6);

	self->mass = mass;
	self->normal = ICE + 38.5;
	self->burns = 1.2;
	self->shivers = 5.0;
	self->coat = 0.02;
	self->conductivity = 0.05;
	self->pants = 2.5;
}

void
lrg_warmth_init (LrgWarmth         *self,
                 const LrgWarmBody *body)
{
	g_return_if_fail (self != NULL);
	g_return_if_fail (body != NULL);

	memset (self, 0, sizeof *self);
	self->core = body->normal;
	self->skin = body->normal;
	self->effort = 1.0;
}

gdouble
lrg_warm_body_get_resting (const LrgWarmBody *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return KLEIBER * lrg_det_pow (self->mass, 0.75) * self->burns;
}

gdouble
lrg_warm_body_get_surface (const LrgWarmBody *self)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return MEEH * lrg_det_pow (self->mass, 2.0 / 3.0);
}

/* Water in air that has all it can hold, kg/m3 (Magnus, Alduchov and Eskridge 1996). */
static gdouble
full_of_water (gdouble kelvin)
{
	const gdouble c = CLAMP (kelvin - ICE, -80.0, 80.0);

	return 610.94 * lrg_det_exp (17.625 * c / (c + 243.04)) / (GAS * (c + ICE));
}

/* What the coat and the air outside it leave through: @out_in in m2 K/W, @out_h in
 * W/(m2 K), and that part of it which carries vapour too. */
static void
find_way_out (const LrgWarmBody   *self,
              const LrgConditions *there,
              gdouble              wet,
              gdouble             *out_in,
              gdouble             *out_h,
              gdouble             *out_blown)
{
	const gdouble speed = sqrt (there->wind[0] * there->wind[0] + there->wind[1] * there->wind[1] + there->wind[2] * there->wind[2]);
	const gdouble blown = MAX (STILL, speed > 0.0 ? BLOWN * lrg_det_pow (speed, 0.6) : 0.0);
	const gdouble under = CLAMP (there->water, 0.0, 1.0);
	const gdouble dry = 1.0 - MAX (CLAMP (wet, 0.0, 1.0), under) * (1.0 - SOAKED);
	gdouble       coat = self->coat / self->conductivity * dry / (1.0 + THROUGH * speed);

	*out_in = FLESH + MAX (coat, 0.0);
	*out_h = (blown + RADIATES) * (1.0 - under) + IN_WATER * under;
	*out_blown = blown * (1.0 - under);
}

gdouble
lrg_warm_body_get_loss (const LrgWarmBody   *self,
                        const LrgConditions *there,
                        gdouble              wet,
                        gdouble              core,
                        gdouble             *out_skin,
                        gdouble             *out_dries)
{
	gdouble       in, h, blown;
	gdouble       flow = 0.0;
	gdouble       skin;
	gdouble       dries = 0.0;
	const gdouble sun = DARK * FACING * MAX (there->sun, 0.0);
	guint         i;

	g_return_val_if_fail (self != NULL, 0.0);
	g_return_val_if_fail (there != NULL, 0.0);

	find_way_out (self, there, wet, &in, &h, &blown);
	skin = there->temperature;
	/* what dries cools the outside, and by that dries slower: four rounds halve the
	 * mistake each time */
	for (i = 0; i < 4; i++)
	{
		if (wet > 0.0 && blown > 0.0)
		{
			/* vapour leaves as heat does (Lewis) */
			const gdouble more = full_of_water (skin) - CLAMP (there->humidity, 0.0, 1.0) * full_of_water (there->temperature);
			const gdouble now = CLAMP (wet, 0.0, 1.0) * blown / AIR_HEAT * MAX (more, 0.0);

			dries = i == 0 ? now : 0.5 * (dries + now);
		}
		flow = ((core - there->temperature) + (dries * VAPOUR - sun) / h) / (in + 1.0 / h);
		skin = core - flow * in;
	}
	if (out_skin != NULL)
		*out_skin = skin;
	if (out_dries != NULL)
		*out_dries = dries * lrg_warm_body_get_surface (self);
	return flow * lrg_warm_body_get_surface (self);
}

gdouble
lrg_warm_body_get_critical (const LrgWarmBody   *self,
                            const LrgConditions *there,
                            gdouble              wet)
{
	LrgConditions at;
	gdouble       low = ICE - 200.0;
	gdouble       high;
	gdouble       burns;
	guint         i;

	g_return_val_if_fail (self != NULL, 0.0);
	g_return_val_if_fail (there != NULL, 0.0);

	at = *there;
	burns = lrg_warm_body_get_resting (self) * (1.0 - BREATH);
	/* nothing dries: what it loses goes straight with the degrees */
	if (!(wet > 0.0))
	{
		gdouble in, h, blown;

		find_way_out (self, there, wet, &in, &h, &blown);
		return CLAMP (self->normal - DARK * FACING * MAX (there->sun, 0.0) / h - burns / lrg_warm_body_get_surface (self) * (in + 1.0 / h), low, self->normal + 50.0);
	}
	high = self->normal + 50.0;
	for (i = 0; i < 40; i++)
	{
		at.temperature = 0.5 * (low + high);
		if (lrg_warm_body_get_loss (self, &at, wet, self->normal, NULL, NULL) > burns)
			low = at.temperature;
		else
			high = at.temperature;
	}
	return 0.5 * (low + high);
}

static void
step (const LrgWarmBody   *self,
      LrgWarmth           *warmth,
      const LrgConditions *there,
      gdouble              work,
      gdouble              dt)
{
	const gdouble rest = lrg_warm_body_get_resting (self);
	const gdouble surface = lrg_warm_body_get_surface (self);
	const gdouble holds = self->mass * FLESH_HEAT;
	const gdouble under = CLAMP (there->water, 0.0, 1.0);
	gdouble       burns = rest + MAX (work, 0.0);
	gdouble       breath = BREATH * rest;
	gdouble       dries;
	gdouble       loss;
	gdouble       want;

	loss = lrg_warm_body_get_loss (self, there, warmth->wet, warmth->core, &warmth->skin, &dries);
	/* to stay as it is, and to become itself again soon */
	want = loss + breath + (self->normal - warmth->core) * holds / SOON;
	if (want > burns)
	{
		/* below 30 °C inside nobody shivers any more, and all of life slows down */
		const gdouble able = CLAMP ((warmth->core - (self->normal - 10.0)) / 5.0, 0.0, 1.0);

		burns = MAX (burns, MIN (want, self->shivers * rest * able));
		burns *= CLAMP (0.2 + 0.8 * (warmth->core - (self->normal - 20.0)) / 10.0, 0.2, 1.0);
	}
	else
	{
		/* humid air takes less of what it pants */
		const gdouble takes = 1.0 - CLAMP (there->humidity, 0.0, 1.0) * full_of_water (there->temperature) / full_of_water (self->normal);

		breath += MIN (burns - want, self->pants * rest * MAX (takes, 0.0) * (1.0 - under));
	}
	warmth->core = CLAMP (warmth->core + (burns - loss - breath) * dt / holds, ICE - 80.0, ICE + 80.0);
	warmth->burned += burns * dt;
	warmth->water += breath * dt / VAPOUR;
	warmth->effort = burns / rest;
	/* a coat has the area of the skin; the rain meets half of it at most */
	warmth->wet += (MAX (there->rain, 0.0) * 1000.0 * 0.5 - dries / surface) / HOLDS * dt;
	warmth->wet = MAX (CLAMP (warmth->wet, 0.0, 1.0), under);
}

void
lrg_warm_body_step (const LrgWarmBody   *self,
                    LrgWarmth           *warmth,
                    const LrgConditions *there,
                    gdouble              work,
                    gdouble              dt)
{
	guint n;
	guint i;

	g_return_if_fail (self != NULL);
	g_return_if_fail (warmth != NULL);
	g_return_if_fail (there != NULL);
	g_return_if_fail (dt >= 0.0 && dt <= 1e6 * LONGEST);

	n = (guint) ceil (dt / LONGEST);
	for (i = 0; i < n; i++)
		step (self, warmth, there, work, dt / n);
}
