/* lrg-outdoors.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sources of what is reckoned here are named beside it; what has none is called a guess.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../substance/lrg-ageing-private.h"
#include "lrg-life-private.h"
#include "lrg-outdoors.h"

#define ICE        273.15
#define HIGH       10.0        /* m, where weather stations measure the wind */
#define ROUGH      0.03        /* m, open farmland (European Wind Atlas, class 1) */
#define ROOF       60.0        /* m in which something above keeps the rain off */
#define ROOM       25.0        /* m to the walls of the largest hall that counts as shut in */
#define DRY        0.45        /* a guess: moisture of the weather without a cloud */
#define GUST       12.0        /* m/s, a guess: what the worst storm adds to the wind */
#define THROUGH    0.15        /* a guess: diffuse light from the side below a roof */
#define DRAUGHT    0.02        /* a guess: of the wind in a closed room */

struct _LrgOutdoors
{
	GObject          parent_instance;

	LrgWorldClock   *clock;
	LrgClimate      *climate;
	LrgWeatherField *weather;
	gdouble          origin[2];
	gdouble          cell;
	gdouble          wind[2];
	gdouble          heaviest;
	LrgLookFunc      look;
	gpointer         user_data;
	GDestroyNotify   destroy;
};

G_DEFINE_BOXED_TYPE (LrgConditions, lrg_conditions, lrg_conditions_copy, lrg_conditions_free)
G_DEFINE_FINAL_TYPE (LrgOutdoors, lrg_outdoors, G_TYPE_OBJECT)

void
lrg_conditions_init (LrgConditions *self)
{
	g_return_if_fail (self != NULL);
	memset (self, 0, sizeof *self);
	self->temperature = ICE + 10.0;
	self->humidity = 0.75;
}

LrgConditions *
lrg_conditions_copy (const LrgConditions *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_conditions_free (LrgConditions *self)
{
	g_free (self);
}

/* ==========================================================================
 * Shelter
 * ========================================================================== */

static gdouble
look (LrgOutdoors   *self,
      const gdouble *from,
      gdouble        x,
      gdouble        y,
      gdouble        z,
      gdouble        far)
{
	const gdouble way[3] = { x, y, z };
	const gdouble found = self->look (from, way, far, self->user_data);

	return found >= 0.0 ? MIN (found, far) : isnan (found) ? far : 0.0;
}

/* How much of the wind is left behind what stands in it.  A dense windbreak of the height
 * H leaves a third up to 5 H behind it and all of it from 20 H on (Heisler and DeWalle
 * 1988, Effects of windbreak structure on wind flow).  Which height it has is felt for at
 * three places above one another. */
static gdouble
find_lee (LrgOutdoors   *self,
          const gdouble *point,
          gdouble        above,
          const gdouble *from)
{
	static const gdouble heights[3] = { 1.0, 3.0, 9.0 };
	gdouble              least = 1.0;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (heights); i++)
	{
		const gdouble tall = heights[i];
		const gdouble at[3] = { point[0], point[1] - above + tall, point[2] };
		gdouble       found;

		if (tall < above)
			continue;
		found = look (self, at, from[0], 0.0, from[1], 20.0 * tall) / tall;
		if (found < 20.0)
			least = MIN (least, found < 5.0 ? 0.35 : 0.35 + 0.65 * (found - 5.0) / 15.0);
	}
	return least;
}

/* How much it is shut in: what of six ways to the side ends at a wall. */
static gdouble
find_walls (LrgOutdoors   *self,
            const gdouble *point)
{
	static const gdouble ways[6][2] = { { 1.0, 0.0 }, { 0.5, 0.8660254037844386 }, { -0.5, 0.8660254037844386 },
	                                    { -1.0, 0.0 }, { -0.5, -0.8660254037844386 }, { 0.5, -0.8660254037844386 } };
	guint                n = 0;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (ways); i++)
		if (look (self, point, ways[i][0], 0.0, ways[i][1], ROOM) < ROOM)
			n++;
	return (gdouble) n / 6.0;
}

/* The storm at a place, and the wind it makes over open land. */
static gdouble
find_storm (LrgOutdoors   *self,
            const gdouble *point,
            gdouble       *out_moist)
{
	const gdouble x = (point[0] - self->origin[0]) / self->cell;
	const gdouble y = (point[2] - self->origin[1]) / self->cell;

	*out_moist = 0.0;
	if (self->weather == NULL)
		return 0.0;
	*out_moist = (gdouble) lrg_weather_field_get_moisture (self->weather, x, y);
	return CLAMP ((gdouble) lrg_weather_field_get_storm (self->weather, x, y), 0.0, 1.0);
}

static gdouble
find_wind (LrgOutdoors *self,
           gdouble      storm,
           gdouble      above,
           gdouble     *out_way)
{
	const gdouble speed = sqrt (self->wind[0] * self->wind[0] + self->wind[1] * self->wind[1]);

	out_way[0] = speed > 0.0 ? self->wind[0] / speed : 1.0;
	out_way[1] = speed > 0.0 ? self->wind[1] / speed : 0.0;
	/* it grows with the height as the logarithm */
	return (speed + GUST * storm) * lrg_det_log (MAX (above, 2.0 * ROUGH) / ROUGH) / lrg_det_log (HIGH / ROUGH);
}

void
lrg_outdoors_sample_wind (LrgOutdoors   *self,
                          const gdouble *point,
                          gdouble        above,
                          gdouble       *out)
{
	gdouble moist;
	gdouble way[2];
	gdouble speed;

	g_return_if_fail (LRG_IS_OUTDOORS (self));
	g_return_if_fail (point != NULL);
	g_return_if_fail (out != NULL);

	out[0] = out[1] = out[2] = 0.0;
	if (!isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2]))
		return;
	speed = find_wind (self, find_storm (self, point, &moist), above > 0.1 ? MIN (above, 1000.0) : 0.1, way);
	out[0] = way[0] * speed;
	out[2] = way[1] * speed;
}

/* ==========================================================================
 * The question
 * ========================================================================== */

gdouble
_lrg_outdoors_find_open_rain (LrgOutdoors   *self,
                              const gdouble *point)
{
	gdouble       moist;
	const gdouble storm = find_storm (self, point, &moist);

	return self->heaviest * storm * storm;
}

void
lrg_outdoors_sample (LrgOutdoors   *self,
                     const gdouble *point,
                     gdouble        above,
                     LrgConditions *out)
{
	LrgSurroundings now;
	gdouble         storm;
	gdouble         moist;
	gdouble         wind[2];
	gdouble         speed;
	gdouble         clock;

	g_return_if_fail (LRG_IS_OUTDOORS (self));
	g_return_if_fail (point != NULL);
	g_return_if_fail (out != NULL);

	lrg_conditions_init (out);
	if (!isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2]))
		return;
	above = above > 0.1 ? MIN (above, 1000.0) : 0.1;
	storm = find_storm (self, point, &moist);
	out->clouds = MAX (CLAMP ((moist - DRY) / (1.0 - DRY), 0.0, 1.0), storm);

	/* the hour and the season; whatever the calendar, a year is a year */
	clock = lrg_world_clock_get_hours (self->clock) / 24.0;
	_lrg_climate_sample_exactly (self->climate, lrg_world_clock_get_year_share (self->clock), clock, out->clouds, &now);
	out->temperature = now.temperature;
	out->humidity = MAX (now.humidity, 0.95 * storm);
	/* Kasten and Czeplak 1980, Solar and terrestrial radiation dependent on the amount
	 * and type of cloud */
	out->sun = now.sun * (1.0 - 0.75 * lrg_det_pow (out->clouds, 3.4));
	out->rain = self->heaviest * storm * storm;

	speed = find_wind (self, storm, above, wind);
	if (self->look != NULL)
	{
		const gdouble from[2] = { -wind[0], -wind[1] };

		if (look (self, point, 0.0, 1.0, 0.0, ROOF) < ROOF)
		{
			out->cover = 1.0;
			out->indoors = find_walls (self, point);
			/* one way out is a door */
			out->indoors = CLAMP ((out->indoors - 0.5) * 3.0, 0.0, 1.0);
		}
		if (speed > 0.0)
			speed *= find_lee (self, point, above, from);
		speed *= 1.0 + (DRAUGHT - 1.0) * out->indoors;
		out->rain *= 1.0 - out->cover;
		out->sun *= 1.0 + (THROUGH * (1.0 - 0.9 * out->indoors) - 1.0) * out->cover;
		/* walls keep the mean of the day */
		if (out->indoors > 0.0)
		{
			LrgSurroundings mean;

			_lrg_climate_sample_exactly (self->climate, lrg_world_clock_get_year_share (self->clock), 0.375, 0.0, &mean);
			out->temperature += (mean.temperature - out->temperature) * 0.8 * out->indoors;
		}
	}
	out->wind[0] = wind[0] * speed;
	out->wind[2] = wind[1] * speed;
}

/* ==========================================================================
 * What it is made of
 * ========================================================================== */

LrgWorldClock *
lrg_outdoors_get_clock (LrgOutdoors *self)
{
	g_return_val_if_fail (LRG_IS_OUTDOORS (self), NULL);
	return self->clock;
}

void
lrg_outdoors_set_climate (LrgOutdoors *self,
                          LrgClimate  *climate)
{
	g_return_if_fail (LRG_IS_OUTDOORS (self));
	g_return_if_fail (climate == NULL || LRG_IS_CLIMATE (climate));

	if (climate != NULL)
		g_set_object (&self->climate, climate);
	else
	{
		g_clear_object (&self->climate);
		self->climate = lrg_climate_new (NULL);
	}
}

LrgClimate *
lrg_outdoors_get_climate (LrgOutdoors *self)
{
	g_return_val_if_fail (LRG_IS_OUTDOORS (self), NULL);
	return self->climate;
}

void
lrg_outdoors_set_weather (LrgOutdoors     *self,
                          LrgWeatherField *weather,
                          gdouble          x,
                          gdouble          z,
                          gdouble          cell)
{
	g_return_if_fail (LRG_IS_OUTDOORS (self));
	g_return_if_fail (weather == NULL || LRG_IS_WEATHER_FIELD (weather));
	g_return_if_fail (isfinite (x) && isfinite (z) && isfinite (cell) && cell > 0.0);

	g_set_object (&self->weather, weather);
	self->origin[0] = x;
	self->origin[1] = z;
	self->cell = cell;
}

LrgWeatherField *
lrg_outdoors_get_weather (LrgOutdoors *self)
{
	g_return_val_if_fail (LRG_IS_OUTDOORS (self), NULL);
	return self->weather;
}

void
lrg_outdoors_set_wind (LrgOutdoors *self,
                       gdouble      x,
                       gdouble      z)
{
	g_return_if_fail (LRG_IS_OUTDOORS (self));
	g_return_if_fail (fabs (x) <= 200.0 && fabs (z) <= 200.0);

	self->wind[0] = x;
	self->wind[1] = z;
}

void
lrg_outdoors_get_wind (LrgOutdoors *self,
                       gdouble     *out_x,
                       gdouble     *out_z)
{
	g_return_if_fail (LRG_IS_OUTDOORS (self));

	if (out_x != NULL)
		*out_x = self->wind[0];
	if (out_z != NULL)
		*out_z = self->wind[1];
}

void
lrg_outdoors_set_heaviest_rain (LrgOutdoors *self,
                                gdouble      rain)
{
	g_return_if_fail (LRG_IS_OUTDOORS (self));
	g_return_if_fail (rain >= 0.0 && rain <= 1e-3);
	self->heaviest = rain;
}

gdouble
lrg_outdoors_get_heaviest_rain (LrgOutdoors *self)
{
	g_return_val_if_fail (LRG_IS_OUTDOORS (self), 0.0);
	return self->heaviest;
}

void
lrg_outdoors_set_look (LrgOutdoors    *self,
                       LrgLookFunc     look_func,
                       gpointer        user_data,
                       GDestroyNotify  destroy)
{
	g_return_if_fail (LRG_IS_OUTDOORS (self));

	if (self->destroy != NULL)
		self->destroy (self->user_data);
	self->look = look_func;
	self->user_data = user_data;
	self->destroy = destroy;
}

static void
lrg_outdoors_finalize (GObject *object)
{
	LrgOutdoors *self = LRG_OUTDOORS (object);

	if (self->destroy != NULL)
		self->destroy (self->user_data);
	g_clear_object (&self->clock);
	g_clear_object (&self->climate);
	g_clear_object (&self->weather);
	G_OBJECT_CLASS (lrg_outdoors_parent_class)->finalize (object);
}

static void
lrg_outdoors_class_init (LrgOutdoorsClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_outdoors_finalize;
}

static void
lrg_outdoors_init (LrgOutdoors *self)
{
	self->climate = lrg_climate_new (NULL);
	self->cell = 1.0;
	self->heaviest = 0.050 / 3600.0;
}

LrgOutdoors *
lrg_outdoors_new (LrgWorldClock *clock)
{
	LrgOutdoors *self;

	g_return_val_if_fail (LRG_IS_WORLD_CLOCK (clock), NULL);

	self = g_object_new (LRG_TYPE_OUTDOORS, NULL);
	self->clock = g_object_ref (clock);
	return self;
}
