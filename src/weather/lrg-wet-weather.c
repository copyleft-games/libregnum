/* lrg-wet-weather.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The numbers of the weather, by a table: every property is a float but
 * the switches.  What draws them is in lrg-wet-weather-draw.c.
 */

#include "config.h"

#include <math.h>

#ifndef LIBREGNUM_COMPILATION
#define LIBREGNUM_COMPILATION
#endif
#include "weather/lrg-wet-weather.h"
#include "weather/lrg-wet-weather-private.h"

typedef struct
{
	const gchar *name;
	gfloat       min;
	gfloat       max;
	gfloat       def;
} Info;

/* in the order of LrgWetValue */
static const Info infos[LRG_WET_N_VALUES] = {
	{ "rain", 0.0f, 1.0f, 0.0f },
	{ "wetness", 0.0f, 1.0f, 0.0f },
	{ "puddles", 0.0f, 1.0f, 0.0f },
	{ "wind-x", -100.0f, 100.0f, 0.0f },
	{ "wind-z", -100.0f, 100.0f, 0.0f },
	{ "drop-speed", 0.5f, 100.0f, 9.0f },
	{ "drop-width", 0.0001f, 1.0f, 0.0022f },
	{ "exposure-time", 0.0f, 1.0f, 0.025f },
	{ "drops", 0.0f, 200000.0f, 16000.0f },
	{ "area", 4.0f, 1000.0f, 28.0f },
	{ "splashes", 0.0f, 100000.0f, 5000.0f },
	{ "puddle-size", 0.1f, 1000.0f, 2.5f },
	{ "soak-time", 0.1f, 100000.0f, 25.0f },
	{ "fill-time", 0.1f, 100000.0f, 240.0f },
	{ "dry-time", 0.1f, 100000.0f, 300.0f },
};

struct _LrgWetWeather
{
	GObject  parent_instance;

	gfloat   values[LRG_WET_N_VALUES];
	gboolean automatic;
	gdouble  time;
};

G_DEFINE_FINAL_TYPE (LrgWetWeather, lrg_wet_weather, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_AUTOMATIC,
	PROP_VALUE,   /* PROP_VALUE + LrgWetValue */
	N_PROPS = PROP_VALUE + LRG_WET_N_VALUES
};

static GParamSpec *properties[N_PROPS];

static void
set_value (LrgWetWeather *self,
           LrgWetValue    which,
           gfloat         v)
{
	if (!isfinite (v))
		return;
	v = CLAMP (v, infos[which].min, infos[which].max);
	if (self->values[which] == v)
		return;
	self->values[which] = v;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_VALUE + which]);
}

static void
lrg_wet_weather_get_property (GObject    *object,
                              guint       id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgWetWeather *self = LRG_WET_WEATHER (object);

	if (id == PROP_AUTOMATIC)
		g_value_set_boolean (value, self->automatic);
	else if (id >= PROP_VALUE && id < N_PROPS)
		g_value_set_float (value, self->values[id - PROP_VALUE]);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_wet_weather_set_property (GObject      *object,
                              guint         id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgWetWeather *self = LRG_WET_WEATHER (object);

	if (id == PROP_AUTOMATIC)
	{
		if (self->automatic == g_value_get_boolean (value))
			return;
		self->automatic = g_value_get_boolean (value);
		g_object_notify_by_pspec (object, pspec);
	}
	else if (id >= PROP_VALUE && id < N_PROPS)
		set_value (self, (LrgWetValue) (id - PROP_VALUE), g_value_get_float (value));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_wet_weather_class_init (LrgWetWeatherClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = (GParamFlags) (G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	guint             i;

	object_class->get_property = lrg_wet_weather_get_property;
	object_class->set_property = lrg_wet_weather_set_property;

	/**
	 * LrgWetWeather:automatic:
	 *
	 * Whether #LrgWetWeather:wetness and #LrgWetWeather:puddles follow the rain
	 * while time goes on.
	 *
	 * Since: 0.34
	 */
	properties[PROP_AUTOMATIC] = g_param_spec_boolean ("automatic", NULL, "Get wet and dry by itself", FALSE, rw);

	/**
	 * LrgWetWeather:rain:
	 *
	 * How hard it rains: the share of the drops, splashes and ripples there are.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:wetness:
	 *
	 * How wet surfaces in the open are.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:puddles:
	 *
	 * How full the puddles are on materials that have them
	 * (#LrgMaterial:puddles).
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:wind-x:
	 *
	 * How fast the wind carries the drops along X, in units per second.  Walls
	 * that face the wind get wet, those behind stay dry.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:wind-z:
	 *
	 * The same along Z.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:drop-speed:
	 *
	 * How fast drops fall, in units per second.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:drop-width:
	 *
	 * The width of a falling drop.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:exposure-time:
	 *
	 * How long, in seconds, the eye sees a drop as one streak.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:drops:
	 *
	 * Drops in the air around the camera at full rain.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:area:
	 *
	 * The side of the square around the camera it rains in.  Roofs count as
	 * shelter in one half again as large.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:splashes:
	 *
	 * Splashes there are at a time at full rain.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:puddle-size:
	 *
	 * The usual distance between two puddles.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:soak-time:
	 *
	 * With #LrgWetWeather:automatic: seconds of full rain until all is wet.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:fill-time:
	 *
	 * With #LrgWetWeather:automatic: seconds of full rain until puddles are full.
	 *
	 * Since: 0.34
	 */
	/**
	 * LrgWetWeather:dry-time:
	 *
	 * With #LrgWetWeather:automatic: seconds without rain until all is dry.
	 *
	 * Since: 0.34
	 */
	for (i = 0; i < LRG_WET_N_VALUES; i++)
		properties[PROP_VALUE + i] = g_param_spec_float (infos[i].name, NULL, NULL, infos[i].min, infos[i].max,
		                                                 infos[i].def, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_wet_weather_init (LrgWetWeather *self)
{
	guint i;

	for (i = 0; i < LRG_WET_N_VALUES; i++)
		self->values[i] = infos[i].def;
}

LrgWetWeather *
lrg_wet_weather_new (void)
{
	return (LrgWetWeather *) g_object_new (LRG_TYPE_WET_WEATHER, NULL);
}

gfloat
_lrg_wet_weather_get (LrgWetWeather *self,
                      LrgWetValue    which)
{
	return self->values[which];
}

#define ACCESSORS(name, NAME) \
	gfloat \
	lrg_wet_weather_get_##name (LrgWetWeather *self) \
	{ \
		g_return_val_if_fail (LRG_IS_WET_WEATHER (self), 0.0f); \
		return self->values[LRG_WET_##NAME]; \
	} \
	void \
	lrg_wet_weather_set_##name (LrgWetWeather *self, \
	                            gfloat         name) \
	{ \
		g_return_if_fail (LRG_IS_WET_WEATHER (self)); \
		set_value (self, LRG_WET_##NAME, name); \
	}

ACCESSORS (rain, RAIN)
ACCESSORS (wetness, WETNESS)
ACCESSORS (puddles, PUDDLES)

void
lrg_wet_weather_get_direction (LrgWetWeather *self,
                               gfloat        *out)
{
	gfloat x, y, z, n;

	g_return_if_fail (LRG_IS_WET_WEATHER (self));
	g_return_if_fail (out != NULL);

	x = self->values[LRG_WET_WIND_X];
	y = -self->values[LRG_WET_DROP_SPEED];
	z = self->values[LRG_WET_WIND_Z];
	n = sqrtf (x * x + y * y + z * z);
	out[0] = x / n;
	out[1] = y / n;
	out[2] = z / n;
}

gdouble
lrg_wet_weather_get_time (LrgWetWeather *self)
{
	g_return_val_if_fail (LRG_IS_WET_WEATHER (self), 0.0);
	return self->time;
}

void
lrg_wet_weather_advance (LrgWetWeather *self,
                         gfloat         delta)
{
	const gfloat *v;
	gfloat        rain;

	g_return_if_fail (LRG_IS_WET_WEATHER (self));

	if (!(delta > 0.0f) || !isfinite (delta))
		return;
	self->time += (gdouble) delta;
	if (!self->automatic)
		return;
	v = self->values;
	rain = v[LRG_WET_RAIN];
	if (rain > 0.0f)
	{
		/* less rain takes longer; a drizzle never fills a puddle to the brim */
		set_value (self, LRG_WET_WETNESS, v[LRG_WET_WETNESS] + delta * rain / v[LRG_WET_SOAK_TIME]);
		if (v[LRG_WET_PUDDLES] < MIN (rain * 1.5f, 1.0f))
			set_value (self, LRG_WET_PUDDLES, v[LRG_WET_PUDDLES] + delta * rain / v[LRG_WET_FILL_TIME]);
	}
	else
	{
		/* the ground stays damp while there are puddles on it */
		set_value (self, LRG_WET_PUDDLES, v[LRG_WET_PUDDLES] - delta / v[LRG_WET_DRY_TIME]);
		set_value (self, LRG_WET_WETNESS, MAX (v[LRG_WET_WETNESS] - delta / v[LRG_WET_DRY_TIME],
		                                       MIN (v[LRG_WET_PUDDLES], v[LRG_WET_WETNESS])));
	}
}
