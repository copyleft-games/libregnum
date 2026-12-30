/* lrg-gauge.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A gauge is seen, never felt: nothing of it goes into the simulation, so the needle may
 * go by the time of the pictures and by any maths there is.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../paint/lrg-paint-font.h"
#include "lrg-gauge.h"

#define DEGREES (180.0 / G_PI)

/* The colours of a style. */
typedef struct
{
	GrlColor face;
	GrlColor rim;
	GrlColor marks;
	GrlColor needle;
	GrlColor hub;
	GrlColor red;
	GrlColor fill;      /* of a ring or a bar */
	GrlColor empty;
	gfloat   number;    /* height of a number, of the radius */
	gfloat   stroke;    /* a large mark, of the radius */
	gfloat   needle_width;
	gboolean ring;      /* fills with light as the needle goes */
	gboolean needled;
	gboolean own_light; /* a screen, or marks that shine by day too */
} Look;

static const Look looks[] = {
	/* classic */
	{ { 14, 15, 17, 255 }, { 150, 154, 160, 255 }, { 236, 236, 230, 255 }, { 255, 96, 24, 255 }, { 34, 35, 38, 255 }, { 222, 40, 32, 255 },
	  { 236, 236, 230, 255 }, { 44, 46, 50, 255 }, 0.175f, 0.024f, 0.036f, FALSE, TRUE, FALSE },
	/* modern */
	{ { 10, 12, 16, 255 }, { 40, 44, 52, 255 }, { 206, 214, 226, 255 }, { 255, 255, 255, 255 }, { 20, 23, 30, 255 }, { 255, 66, 66, 255 },
	  { 64, 156, 255, 255 }, { 34, 40, 50, 255 }, 0.145f, 0.014f, 0.022f, TRUE, TRUE, TRUE },
	/* digital */
	{ { 5, 9, 10, 255 }, { 26, 32, 34, 255 }, { 96, 232, 214, 255 }, { 96, 232, 214, 255 }, { 5, 9, 10, 255 }, { 255, 84, 60, 255 },
	  { 96, 232, 214, 255 }, { 16, 38, 38, 255 }, 0.12f, 0.016f, 0.02f, TRUE, FALSE, TRUE },
	/* rally */
	{ { 8, 8, 9, 255 }, { 60, 60, 62, 255 }, { 255, 212, 30, 255 }, { 240, 34, 28, 255 }, { 28, 28, 30, 255 }, { 240, 34, 28, 255 },
	  { 255, 212, 30, 255 }, { 42, 38, 18, 255 }, 0.215f, 0.034f, 0.055f, FALSE, TRUE, FALSE },
	/* truck */
	{ { 232, 231, 222, 255 }, { 196, 200, 206, 255 }, { 22, 22, 24, 255 }, { 200, 26, 22, 255 }, { 26, 26, 28, 255 }, { 206, 30, 26, 255 },
	  { 24, 96, 60, 255 }, { 196, 194, 184, 255 }, 0.18f, 0.026f, 0.04f, FALSE, TRUE, FALSE }
};

struct _LrgGauge
{
	GObject      parent_instance;
	LrgGaugeSpec spec;
	gdouble      goal;      /* as shown */
	gdouble      at;
	gdouble      speed;     /* of the needle, in its unit a second */
	gdouble      light;
	gdouble      painted;   /* what the last picture had */
	gboolean     fresh;     /* nobody has looked since it was changed otherwise */
};

G_DEFINE_QUARK (lrg-gauge-error-quark, lrg_gauge_error)
G_DEFINE_FINAL_TYPE (LrgGauge, lrg_gauge, G_TYPE_OBJECT)

GType
lrg_gauge_shows_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GAUGE_SHOWS_VALUE, "LRG_GAUGE_SHOWS_VALUE", "value" },
			{ LRG_GAUGE_SHOWS_SPEED, "LRG_GAUGE_SHOWS_SPEED", "speed" },
			{ LRG_GAUGE_SHOWS_RPM, "LRG_GAUGE_SHOWS_RPM", "rpm" },
			{ LRG_GAUGE_SHOWS_FUEL, "LRG_GAUGE_SHOWS_FUEL", "fuel" },
			{ LRG_GAUGE_SHOWS_COOLANT, "LRG_GAUGE_SHOWS_COOLANT", "coolant" },
			{ LRG_GAUGE_SHOWS_OIL_PRESSURE, "LRG_GAUGE_SHOWS_OIL_PRESSURE", "oil-pressure" },
			{ LRG_GAUGE_SHOWS_OIL_TEMPERATURE, "LRG_GAUGE_SHOWS_OIL_TEMPERATURE", "oil-temperature" },
			{ LRG_GAUGE_SHOWS_VOLTS, "LRG_GAUGE_SHOWS_VOLTS", "volts" },
			{ LRG_GAUGE_SHOWS_AMPS, "LRG_GAUGE_SHOWS_AMPS", "amps" },
			{ LRG_GAUGE_SHOWS_BOOST, "LRG_GAUGE_SHOWS_BOOST", "boost" },
			{ LRG_GAUGE_SHOWS_TIRE_PRESSURE, "LRG_GAUGE_SHOWS_TIRE_PRESSURE", "tire-pressure" },
			{ LRG_GAUGE_SHOWS_BRAKE_PRESSURE, "LRG_GAUGE_SHOWS_BRAKE_PRESSURE", "brake-pressure" },
			{ LRG_GAUGE_SHOWS_BRAKE_AIR, "LRG_GAUGE_SHOWS_BRAKE_AIR", "brake-air" },
			{ LRG_GAUGE_SHOWS_BRAKE_HEAT, "LRG_GAUGE_SHOWS_BRAKE_HEAT", "brake-heat" },
			{ LRG_GAUGE_SHOWS_GEAR, "LRG_GAUGE_SHOWS_GEAR", "gear" },
			{ LRG_GAUGE_SHOWS_PITCH, "LRG_GAUGE_SHOWS_PITCH", "pitch" },
			{ LRG_GAUGE_SHOWS_ROLL, "LRG_GAUGE_SHOWS_ROLL", "roll" },
			{ LRG_GAUGE_SHOWS_POWER, "LRG_GAUGE_SHOWS_POWER", "power" },
			{ LRG_GAUGE_SHOWS_HYDRAULICS, "LRG_GAUGE_SHOWS_HYDRAULICS", "hydraulics" },
			{ LRG_GAUGE_SHOWS_CABIN_TEMPERATURE, "LRG_GAUGE_SHOWS_CABIN_TEMPERATURE", "cabin-temperature" },
			{ LRG_GAUGE_SHOWS_OUTSIDE_TEMPERATURE, "LRG_GAUGE_SHOWS_OUTSIDE_TEMPERATURE", "outside-temperature" },
			{ LRG_GAUGE_SHOWS_ODOMETER, "LRG_GAUGE_SHOWS_ODOMETER", "odometer" },
			{ LRG_GAUGE_SHOWS_WARNINGS, "LRG_GAUGE_SHOWS_WARNINGS", "warnings" },
			{ LRG_GAUGE_SHOWS_LAMPS, "LRG_GAUGE_SHOWS_LAMPS", "lamps" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgGaugeShows"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_gauge_style_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GAUGE_STYLE_CLASSIC, "LRG_GAUGE_STYLE_CLASSIC", "classic" },
			{ LRG_GAUGE_STYLE_MODERN, "LRG_GAUGE_STYLE_MODERN", "modern" },
			{ LRG_GAUGE_STYLE_DIGITAL, "LRG_GAUGE_STYLE_DIGITAL", "digital" },
			{ LRG_GAUGE_STYLE_RALLY, "LRG_GAUGE_STYLE_RALLY", "rally" },
			{ LRG_GAUGE_STYLE_TRUCK, "LRG_GAUGE_STYLE_TRUCK", "truck" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgGaugeStyle"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

GType
lrg_gauge_shape_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_GAUGE_SHAPE_ROUND, "LRG_GAUGE_SHAPE_ROUND", "round" },
			{ LRG_GAUGE_SHAPE_BAR, "LRG_GAUGE_SHAPE_BAR", "bar" },
			{ LRG_GAUGE_SHAPE_NUMBER, "LRG_GAUGE_SHAPE_NUMBER", "number" },
			{ LRG_GAUGE_SHAPE_ICONS, "LRG_GAUGE_SHAPE_ICONS", "icons" },
			{ 0, NULL, NULL }
		};
		GType made = g_enum_register_static (g_intern_static_string ("LrgGaugeShape"), values);

		g_once_init_leave (&type, made);
	}
	return type;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

void
lrg_gauge_spec_init (LrgGaugeSpec  *spec,
                     LrgGaugeShows  shows,
                     LrgGaugeStyle  style)
{
	/* scale, offset, least, most, red below, red above, major, minor, digits, unit */
	static const struct
	{
		gdouble      scale, least, most, red_below, red_above, major;
		guint        minor, digits;
		const gchar *unit;
	} usual[] = {
		{ 1.0, 0.0, 100.0, -1e9, 1e9, 20.0, 4, 0, "" },
		{ 3.6, 0.0, 220.0, -1e9, 1e9, 20.0, 4, 0, "km/h" },
		{ 0.001, 0.0, 7.0, -1e9, 6.2, 1.0, 5, 0, "x1000/min" },
		{ 1.0, 0.0, 1.0, 0.1, 1e9, 0.5, 4, 0, "FUEL" },
		{ 1.0, 50.0, 130.0, -1e9, 115.0, 40.0, 4, 0, "\302\260C" },
		{ 0.01, 0.0, 8.0, 0.8, 1e9, 2.0, 4, 0, "OIL bar" },
		{ 1.0, 40.0, 160.0, -1e9, 140.0, 40.0, 4, 0, "OIL \302\260C" },
		{ 1.0, 10.0, 16.0, 11.5, 15.2, 2.0, 4, 0, "VOLT" },
		{ 1.0, -60.0, 60.0, -1e9, 1e9, 30.0, 3, 0, "AMP" },
		{ 0.01, 0.0, 2.0, -1e9, 1e9, 0.5, 5, 1, "bar" },
		{ 0.01, 0.0, 4.0, 1.7, 1e9, 1.0, 5, 0, "TIRE bar" },
		{ 0.01, 0.0, 120.0, -1e9, 1e9, 40.0, 4, 0, "BRAKE bar" },
		{ 0.01, 0.0, 12.0, 5.0, 1e9, 4.0, 4, 0, "AIR bar" },
		{ 1.0, 0.0, 800.0, -1e9, 600.0, 200.0, 4, 0, "DISC \302\260C" },
		{ 1.0, -1.0, 10.0, -1e9, 1e9, 1.0, 1, 0, "" },
		{ 1.0, -40.0, 40.0, -30.0, 30.0, 20.0, 4, 0, "PITCH \302\260" },
		{ 1.0, -40.0, 40.0, -30.0, 30.0, 20.0, 4, 0, "ROLL \302\260" },
		{ 1.0, -50.0, 150.0, -1e9, 1e9, 50.0, 5, 0, "kW" },
		{ 0.01, 0.0, 400.0, -1e9, 1e9, 100.0, 4, 0, "HYDR bar" },
		{ 1.0, -10.0, 50.0, -1e9, 1e9, 20.0, 4, 0, "\302\260C" },
		{ 1.0, -40.0, 50.0, -1e9, 1e9, 30.0, 3, 0, "\302\260C" },
		{ 0.001, 0.0, 999999.0, -1e9, 1e9, 999999.0, 1, 0, "km" },
		{ 1.0, 0.0, 1023.0, -1e9, 1e9, 1023.0, 1, 0, "" },
		{ 1.0, 0.0, 15.0, -1e9, 1e9, 15.0, 1, 0, "" }
	};

	g_return_if_fail (spec != NULL);
	g_return_if_fail ((guint) shows < G_N_ELEMENTS (usual));
	g_return_if_fail ((guint) style < G_N_ELEMENTS (looks));

	memset (spec, 0, sizeof *spec);
	spec->shows = shows;
	spec->style = style;
	spec->scale = usual[shows].scale;
	spec->least = usual[shows].least;
	spec->most = usual[shows].most;
	spec->red_below = usual[shows].red_below;
	spec->red_above = usual[shows].red_above;
	spec->major = usual[shows].major;
	spec->minor = usual[shows].minor;
	spec->digits = usual[shows].digits;
	g_strlcpy (spec->unit, usual[shows].unit, sizeof spec->unit);
	spec->start = -135.0;
	spec->sweep = 270.0;
	spec->lag = 0.15;
	switch (shows)
	{
	case LRG_GAUGE_SHOWS_GEAR:
	case LRG_GAUGE_SHOWS_ODOMETER:
		spec->shape = LRG_GAUGE_SHAPE_NUMBER;
		spec->lag = 0.0;
		break;
	case LRG_GAUGE_SHOWS_WARNINGS:
	case LRG_GAUGE_SHOWS_LAMPS:
		spec->shape = LRG_GAUGE_SHAPE_ICONS;
		spec->lag = 0.0;
		break;
	case LRG_GAUGE_SHOWS_FUEL:
		g_strlcpy (spec->ends[0], "E", sizeof spec->ends[0]);
		g_strlcpy (spec->ends[1], "F", sizeof spec->ends[1]);
		/* a float in a tank swims */
		spec->lag = 2.0;
		spec->start = -60.0;
		spec->sweep = 120.0;
		break;
	case LRG_GAUGE_SHOWS_COOLANT:
		g_strlcpy (spec->ends[0], "C", sizeof spec->ends[0]);
		g_strlcpy (spec->ends[1], "H", sizeof spec->ends[1]);
		spec->lag = 1.0;
		spec->start = -60.0;
		spec->sweep = 120.0;
		break;
	case LRG_GAUGE_SHOWS_OIL_TEMPERATURE:
	case LRG_GAUGE_SHOWS_VOLTS:
	case LRG_GAUGE_SHOWS_AMPS:
	case LRG_GAUGE_SHOWS_OIL_PRESSURE:
		spec->lag = 0.4;
		break;
	default:
		break;
	}
}

gboolean
lrg_gauge_spec_check (const LrgGaugeSpec  *spec,
                      GError             **error)
{
	const gchar *wrong = NULL;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if ((guint) spec->shows > LRG_GAUGE_SHOWS_LAMPS || (guint) spec->style > LRG_GAUGE_STYLE_TRUCK || (guint) spec->shape > LRG_GAUGE_SHAPE_ICONS)
		wrong = "shows, style and shape are of their kinds";
	else if (!isfinite (spec->scale) || spec->scale == 0.0 || !isfinite (spec->offset))
		wrong = "the scale is a number other than 0";
	else if (!isfinite (spec->least) || !isfinite (spec->most) || !(spec->most > spec->least))
		wrong = "most is more than least";
	else if (isnan (spec->red_below) || isnan (spec->red_above))
		wrong = "red begins at a number";
	else if (!(spec->major > 0.0) || (spec->most - spec->least) / spec->major > 60.0)
		wrong = "a scale has at most 60 numbers";
	else if (spec->minor < 1 || spec->minor > 20)
		wrong = "1 to 20 small steps are between two numbers";
	else if (!(fabs (spec->start) <= 360.0) || !(fabs (spec->sweep) >= 10.0 && fabs (spec->sweep) <= 360.0))
		wrong = "a dial goes 10 to 360 degrees round";
	else if (spec->digits > 3)
		wrong = "at most 3 digits come after the point";
	else if (!(spec->lag >= 0.0 && spec->lag <= 60.0))
		wrong = "a needle takes 0 to 60 s";
	else if (memchr (spec->unit, 0, sizeof spec->unit) == NULL || memchr (spec->ends[0], 0, sizeof spec->ends[0]) == NULL ||
	         memchr (spec->ends[1], 0, sizeof spec->ends[1]) == NULL)
		wrong = "a word is too long";
	else if (spec->shape == LRG_GAUGE_SHAPE_ICONS && spec->shows != LRG_GAUGE_SHOWS_WARNINGS && spec->shows != LRG_GAUGE_SHOWS_LAMPS && spec->shows != LRG_GAUGE_SHOWS_VALUE)
		wrong = "only warnings and lamps have pictures";
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_GAUGE_ERROR, LRG_GAUGE_ERROR_SPEC, "No gauge is like that: %s", wrong);
	return FALSE;
}

gdouble
lrg_gauge_find_value (LrgGaugeShows        shows,
                      const LrgCarReading *reading)
{
	gdouble least = 0.0;
	guint   i, bits = 0;

	g_return_val_if_fail (reading != NULL, 0.0);

	switch (shows)
	{
	case LRG_GAUGE_SHOWS_SPEED:
		return fabs (reading->motor.dial_speed);
	case LRG_GAUGE_SHOWS_RPM:
		return reading->motor.rpm;
	case LRG_GAUGE_SHOWS_FUEL:
		return reading->fuel;
	case LRG_GAUGE_SHOWS_COOLANT:
		return reading->coolant;
	case LRG_GAUGE_SHOWS_OIL_PRESSURE:
		return reading->oil_pressure;
	case LRG_GAUGE_SHOWS_OIL_TEMPERATURE:
		return reading->oil_temperature;
	case LRG_GAUGE_SHOWS_VOLTS:
		return reading->volts;
	case LRG_GAUGE_SHOWS_AMPS:
		return reading->amps;
	case LRG_GAUGE_SHOWS_BOOST:
		return reading->boost;
	case LRG_GAUGE_SHOWS_TIRE_PRESSURE:
		/* 0 is a wheel that there is not, or one without air */
		for (i = 0; i < reading->n_tires && i < G_N_ELEMENTS (reading->tire_pressure); i++)
			least = i == 0 ? reading->tire_pressure[i] : MIN (least, reading->tire_pressure[i]);
		return least;
	case LRG_GAUGE_SHOWS_BRAKE_PRESSURE:
		return reading->brake_pressure[0];
	case LRG_GAUGE_SHOWS_BRAKE_AIR:
		return reading->brake_air;
	case LRG_GAUGE_SHOWS_BRAKE_HEAT:
		return reading->brake_heat;
	case LRG_GAUGE_SHOWS_GEAR:
		return reading->motor.gear;
	case LRG_GAUGE_SHOWS_PITCH:
		return reading->pitch;
	case LRG_GAUGE_SHOWS_ROLL:
		return reading->roll;
	case LRG_GAUGE_SHOWS_POWER:
		return reading->motor.battery_power * 0.001;
	case LRG_GAUGE_SHOWS_HYDRAULICS:
		return reading->hydraulics;
	case LRG_GAUGE_SHOWS_CABIN_TEMPERATURE:
		return reading->cabin_temperature;
	case LRG_GAUGE_SHOWS_OUTSIDE_TEMPERATURE:
		return reading->outside_temperature;
	case LRG_GAUGE_SHOWS_ODOMETER:
		return reading->odometer;
	case LRG_GAUGE_SHOWS_WARNINGS:
		return reading->warnings;
	case LRG_GAUGE_SHOWS_LAMPS:
		bits |= reading->lit[LRG_CAR_LOAD_LEFT] > 0.05 ? 1u : 0u;
		bits |= reading->lit[LRG_CAR_LOAD_RIGHT] > 0.05 ? 2u : 0u;
		bits |= reading->lit[LRG_CAR_LOAD_HIGH] > 0.05 ? 4u : 0u;
		bits |= reading->lit[LRG_CAR_LOAD_LOW] > 0.05 ? 8u : 0u;
		return bits;
	case LRG_GAUGE_SHOWS_VALUE:
	default:
		return 0.0;
	}
}

/* ==========================================================================
 * The needle
 * ========================================================================== */

static void
lrg_gauge_class_init (LrgGaugeClass *klass)
{
	(void) klass;
}

static void
lrg_gauge_init (LrgGauge *self)
{
	self->light = 1.0;
	self->fresh = TRUE;
}

LrgGauge *
lrg_gauge_new (const LrgGaugeSpec  *spec,
               GError             **error)
{
	LrgGauge *self;

	g_return_val_if_fail (spec != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!lrg_gauge_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_GAUGE, NULL);
	self->spec = *spec;
	self->goal = self->at = spec->shape == LRG_GAUGE_SHAPE_ROUND || spec->shape == LRG_GAUGE_SHAPE_BAR ? spec->least : 0.0;
	return self;
}

void
lrg_gauge_get_spec (LrgGauge     *self,
                    LrgGaugeSpec *out)
{
	g_return_if_fail (LRG_IS_GAUGE (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

void
lrg_gauge_set_value (LrgGauge *self,
                     gdouble   value)
{
	g_return_if_fail (LRG_IS_GAUGE (self));

	if (!isfinite (value))
		return;
	value = value * self->spec.scale + self->spec.offset;
	/* a needle stands at its pin a little beyond the end */
	if (self->spec.shape == LRG_GAUGE_SHAPE_ROUND || self->spec.shape == LRG_GAUGE_SHAPE_BAR)
	{
		const gdouble pin = 0.015 * (self->spec.most - self->spec.least);

		value = CLAMP (value, self->spec.least - pin, self->spec.most + pin);
	}
	self->goal = value;
}

gdouble
lrg_gauge_get_shown (LrgGauge *self)
{
	g_return_val_if_fail (LRG_IS_GAUGE (self), 0.0);

	return self->at;
}

gdouble
lrg_gauge_get_angle (LrgGauge *self)
{
	g_return_val_if_fail (LRG_IS_GAUGE (self), 0.0);

	return self->spec.start + self->spec.sweep * (self->at - self->spec.least) / (self->spec.most - self->spec.least);
}

void
lrg_gauge_set_light (LrgGauge *self,
                     gdouble   light)
{
	g_return_if_fail (LRG_IS_GAUGE (self));

	light = light >= 0.0 ? MIN (light, 1.0) : 0.0;
	if (fabs (light - self->light) < 0.01 && (light > 0.0 || self->light == 0.0))
		return;
	self->light = light;
	self->fresh = TRUE;
}

gboolean
lrg_gauge_step (LrgGauge *self,
                gdouble   seconds)
{
	const gdouble span = self->spec.most - self->spec.least;
	gdouble       least;

	g_return_val_if_fail (LRG_IS_GAUGE (self), FALSE);

	if (self->spec.lag <= 0.0)
		self->at = self->goal;
	else if (seconds > 0.0)
	{
		/* A spring with a damper that just does not swing, worked out exactly, so that
		 * neither a slow nor a fast picture makes it shake.  It has 98 % of the way behind
		 * it after about 5.8 / w. */
		const gdouble w = 5.8 / self->spec.lag;
		const gdouble t = MIN (seconds, 10.0);
		const gdouble off = self->at - self->goal;
		const gdouble b = self->speed + w * off;
		const gdouble left = exp (-w * t);

		self->at = self->goal + (off + b * t) * left;
		self->speed = (b - w * (off + b * t)) * left;
	}
	/* less than a third of a degree is not seen; of numbers only the digits are */
	if (self->spec.shape == LRG_GAUGE_SHAPE_ROUND || self->spec.shape == LRG_GAUGE_SHAPE_BAR)
		least = span / 900.0;
	else
		least = 0.5 * pow (10.0, -(gdouble) self->spec.digits);
	if (!self->fresh && fabs (self->at - self->painted) < least)
		return FALSE;
	self->fresh = FALSE;
	self->painted = self->at;
	return TRUE;
}

void
lrg_gauge_jump (LrgGauge *self)
{
	g_return_if_fail (LRG_IS_GAUGE (self));

	self->at = self->goal;
	self->speed = 0.0;
	self->fresh = TRUE;
}

/* ==========================================================================
 * The picture
 * ========================================================================== */

/* @color as the lamps of the gauge light it: marks are seen by day, a screen is not. */
static GrlColor
light_up (LrgGauge       *self,
          const GrlColor *color,
          gfloat          least)
{
	const gfloat by = least + (1.0f - least) * (gfloat) self->light;
	GrlColor     out = *color;

	out.r = (guint8) ((gfloat) color->r * by);
	out.g = (guint8) ((gfloat) color->g * by);
	out.b = (guint8) ((gfloat) color->b * by);
	return out;
}

static void
turn (gdouble  degrees,
      gfloat   radius,
      gfloat  *x,
      gfloat  *y)
{
	const gdouble angle = degrees / DEGREES;

	*x = radius * (gfloat) sin (angle);
	*y = -radius * (gfloat) cos (angle);
}

static void
draw_ray (LrgPaintList   *list,
          gfloat          x,
          gfloat          y,
          gdouble         degrees,
          gfloat          from,
          gfloat          to,
          gfloat          thick,
          const GrlColor *color)
{
	gfloat ax, ay, bx, by;

	turn (degrees, from, &ax, &ay);
	turn (degrees, to, &bx, &by);
	lrg_paint_list_line (list, x + ax, y + ay, x + bx, y + by, thick, color);
}

static void
draw_arc (LrgPaintList   *list,
          gfloat          x,
          gfloat          y,
          gfloat          radius,
          gdouble         from,
          gdouble         to,
          gfloat          thick,
          const GrlColor *color)
{
	const guint n = MAX (1, (guint) ceil (fabs (to - from) / 4.0));
	guint       i;
	gfloat      ax, ay, bx, by;

	if (from == to)
		return;
	turn (from, radius, &ax, &ay);
	for (i = 1; i <= n; i++)
	{
		turn (from + (to - from) * i / n, radius, &bx, &by);
		lrg_paint_list_line (list, x + ax, y + ay, x + bx, y + by, thick, color);
		ax = bx;
		ay = by;
	}
}

/* @text with its middle at @x, @y */
static void
draw_text (LrgPaintList   *list,
           const gchar    *text,
           gfloat          x,
           gfloat          y,
           gfloat          size,
           const GrlColor *color)
{
	LrgPaintFont     *font = lrg_paint_font_get_system_default ();
	LrgPaintTextStyle style;
	gfloat            width = 0.0f, height = 0.0f;

	if (*text == '\0')
		return;
	if (font == NULL)
	{
		lrg_paint_measure_text (NULL, text, size, 0.0f, &width, &height);
		lrg_paint_list_text (list, NULL, text, x - 0.5f * width, y - 0.5f * height, size, 0.0f, color);
		return;
	}
	lrg_paint_text_style_init (&style, color);
	/* strong as those of a dial are */
	style.outline_width = 0.035f * size;
	style.outline_color = *color;
	lrg_paint_font_measure_text (font, text, -1, size, 0.0f, LRG_TEXT_DIRECTION_LTR, &width, &height);
	lrg_paint_font_draw_text (font, list, text, -1, x - 0.5f * width, y - 0.5f * height, size, &style);
}

/* A number as a screen of seven strokes shows it, its middle at @x, @y. */
static void
draw_strokes (LrgPaintList   *list,
              const gchar    *text,
              gfloat          x,
              gfloat          y,
              gfloat          size,
              const GrlColor *lit,
              const GrlColor *dark)
{
	/* top, upper right, lower right, bottom, lower left, upper left, middle */
	static const guint8 strokes[] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
	const gfloat        w = 0.5f * size, gap = 0.22f * size, thick = 0.12f * size, h = 0.5f * size;
	gfloat              wide = 0.0f, at;
	const gchar        *c;
	guint               i;

	for (c = text; *c != '\0'; c++)
		wide += *c == '.' ? gap : w + gap;
	at = x - 0.5f * (wide - gap);
	for (c = text; *c != '\0'; c++)
	{
		guint bits = 0;

		if (*c == '.')
		{
			lrg_paint_list_circle (list, at - 0.5f * gap, y + h, 0.6f * thick, lit);
			at += gap;
			continue;
		}
		if (g_ascii_isdigit (*c))
			bits = strokes[*c - '0'];
		else if (*c == '-')
			bits = 0x40;
		else if (*c == 'r')
			bits = 0x50;
		else if (*c == 'n')
			bits = 0x54;
		for (i = 0; i < 7; i++)
		{
			const gfloat    e = 0.75f * thick;
			const gfloat    left = at, right = at + w, up = y - h, down = y + h;
			const GrlColor *color = (bits & (1u << i)) != 0 ? lit : dark;

			switch (i)
			{
			case 0:
				lrg_paint_list_line (list, left + e, up, right - e, up, thick, color);
				break;
			case 1:
				lrg_paint_list_line (list, right, up + e, right, y - e, thick, color);
				break;
			case 2:
				lrg_paint_list_line (list, right, y + e, right, down - e, thick, color);
				break;
			case 3:
				lrg_paint_list_line (list, left + e, down, right - e, down, thick, color);
				break;
			case 4:
				lrg_paint_list_line (list, left, y + e, left, down - e, thick, color);
				break;
			case 5:
				lrg_paint_list_line (list, left, up + e, left, y - e, thick, color);
				break;
			default:
				lrg_paint_list_line (list, left + e, y, right - e, y, thick, color);
				break;
			}
		}
		at += w + gap;
	}
}

static gboolean
is_red (const LrgGaugeSpec *spec,
        gdouble             value)
{
	return value <= spec->red_below || value >= spec->red_above;
}

/* what a number of it reads as */
static void
write_number (const LrgGaugeSpec *spec,
              gdouble             value,
              guint               digits,
              gchar              *out,
              gsize               size)
{
	gchar form[8];

	if (spec->shows == LRG_GAUGE_SHOWS_GEAR && value < 0.5)
	{
		g_strlcpy (out, value < -0.5 ? "R" : "N", size);
		return;
	}
	g_snprintf (form, sizeof form, "%%.%uf", digits);
	/* no -0 */
	if (fabs (value) < 0.5 * pow (10.0, -(gdouble) digits))
		value = 0.0;
	(void) g_ascii_formatd (out, (gint) size, form, value);
}

static void
paint_round (LrgGauge     *self,
             LrgPaintList *list,
             gfloat        x,
             gfloat        y,
             gfloat        r)
{
	const LrgGaugeSpec *spec = &self->spec;
	const Look         *look = &looks[spec->style];
	const gdouble       span = spec->most - spec->least;
	const gdouble       angle = lrg_gauge_get_angle (self);
	const gfloat        dim = look->own_light ? 0.10f : 0.55f;
	const GrlColor      marks = light_up (self, &look->marks, dim);
	const GrlColor      red = light_up (self, &look->red, dim);
	const GrlColor      needle = light_up (self, &look->needle, dim);
	const GrlColor      fill = light_up (self, is_red (spec, self->at) ? &look->red : &look->fill, dim);
	const gboolean      small = fabs (spec->sweep) < 200.0;
	const gfloat        ring = 0.93f * r;
	gfloat              number = look->number * r * (small ? 1.5f : 1.0f);
	gchar               text[32];
	guint               n, i, k, skip = 1;

	/* the rim, as of turned metal, and the face in it */
	{
		LrgPaintGradient shine;
		GrlColor         dark = look->rim;

		dark.r /= 3;
		dark.g /= 3;
		dark.b /= 3;
		lrg_paint_gradient_init_linear (&shine, &look->rim, &dark, 60.0f);
		lrg_paint_list_circle (list, x, y, r, &dark);
		draw_arc (list, x, y, 0.985f * r, -120.0, 60.0, 0.022f * r, &look->rim);
	}
	lrg_paint_list_circle (list, x, y, 0.965f * r, &look->face);

	/* red ends, under the marks */
	if (spec->red_above < spec->most)
		draw_arc (list, x, y, 0.90f * r, spec->start + spec->sweep * (MAX (spec->red_above, spec->least) - spec->least) / span, spec->start + spec->sweep,
		          0.05f * r, &red);
	if (spec->red_below > spec->least)
		draw_arc (list, x, y, 0.90f * r, spec->start, spec->start + spec->sweep * (MIN (spec->red_below, spec->most) - spec->least) / span, 0.05f * r, &red);
	if (look->ring)
	{
		const gdouble to = spec->start + spec->sweep * CLAMP ((self->at - spec->least) / span, 0.0, 1.0);

		if (spec->style == LRG_GAUGE_STYLE_DIGITAL)
		{
			/* blocks */
			const guint blocks = small ? 16 : 40;

			for (i = 0; i < blocks; i++)
			{
				const gdouble at = spec->start + spec->sweep * (i + 0.5) / blocks;
				const gdouble value = spec->least + span * (i + 0.5) / blocks;
				const Look   *of = look;
				/* the low red end is only red while the value is in it */
				const gboolean alarm = value >= spec->red_above || (value <= spec->red_below && is_red (spec, self->at));
				GrlColor       color = light_up (self, value > self->at ? &of->empty : alarm ? &of->red : &of->fill, dim);

				draw_ray (list, x, y, at, 0.78f * r, 0.90f * r, (gfloat) (fabs (spec->sweep) / blocks / DEGREES) * 0.62f * r, &color);
			}
		}
		else
		{
			draw_arc (list, x, y, ring, spec->start, spec->start + spec->sweep, 0.022f * r, &look->empty);
			draw_arc (list, x, y, ring, spec->start, to, 0.034f * r, &fill);
		}
	}

	/* strokes and numbers; those that would touch become smaller, or every other one goes */
	n = (guint) floor (span / spec->major + 1e-6);
	if (spec->ends[0][0] == '\0' || spec->ends[1][0] == '\0')
	{
		const gfloat room = (gfloat) (fabs (spec->sweep) / DEGREES * spec->major / span) * r * (small ? 0.60f : 0.72f - 0.62f * look->number);
		gfloat       widest = 0.0f;

		for (i = 0; i <= n; i++)
		{
			gfloat wide = 0.0f;

			write_number (spec, spec->least + i * spec->major, spec->digits, text, sizeof text);
			lrg_paint_measure_text (NULL, text, number, 0.0f, &wide, NULL);
			widest = MAX (widest, 1.25f * wide);
		}
		if (widest > room && room < 0.72f * widest)
			skip = 2;
		if (widest > room * (gfloat) skip)
			number *= room * (gfloat) skip / widest;
	}
	for (i = 0; i <= n; i++)
	{
		const gdouble value = spec->least + i * spec->major;
		const gdouble at = spec->start + spec->sweep * (value - spec->least) / span;
		const gchar  *word = NULL;
		gfloat        tx, ty;

		if (spec->style != LRG_GAUGE_STYLE_DIGITAL)
		{
			draw_ray (list, x, y, at, 0.76f * r, 0.895f * r, look->stroke * r * (small ? 1.6f : 1.0f), is_red (spec, value) ? &red : &marks);
			for (k = 1; k < spec->minor; k++)
			{
				const gdouble part = value + spec->major * k / spec->minor;

				if (part > spec->most + 1e-9 * span)
					break;
				draw_ray (list, x, y, spec->start + spec->sweep * (part - spec->least) / span, 0.84f * r, 0.895f * r, 0.5f * look->stroke * r * (small ? 1.6f : 1.0f),
				          is_red (spec, part) ? &red : &marks);
			}
		}
		if (i % skip != 0)
			continue;
		/* a full circle ends where it began */
		if (i == n && fabs (spec->sweep) >= 359.0)
			break;
		if (i == 0 && spec->ends[0][0] != '\0')
			word = spec->ends[0];
		else if (i == n && spec->ends[1][0] != '\0')
			word = spec->ends[1];
		else if (spec->ends[0][0] != '\0' && spec->ends[1][0] != '\0')
			continue;
		else
		{
			write_number (spec, value, spec->digits, text, sizeof text);
			word = text;
		}
		if (spec->style == LRG_GAUGE_STYLE_DIGITAL && !small)
		{
			/* a few are enough beside a large number */
			if (n > 8 && i % 2 == 1)
				continue;
			turn (at, 0.655f * r, &tx, &ty);
			draw_text (list, word, x + tx, y + ty, 0.8f * number, &marks);
			continue;
		}
		turn (at, r * (small ? 0.60f : 0.76f - 0.62f * look->number - 0.045f), &tx, &ty);
		draw_text (list, word, x + tx, y + ty, number, is_red (spec, value) ? &red : &marks);
	}

	/* the word, and on a screen the number itself */
	if (spec->style == LRG_GAUGE_STYLE_DIGITAL && !small)
	{
		const GrlColor lit = light_up (self, is_red (spec, self->at) ? &look->red : &look->marks, dim);
		const GrlColor dark = light_up (self, &look->empty, 0.3f);

		write_number (spec, self->at, MAX (spec->digits, span < 20.0 ? 1 : 0), text, sizeof text);
		draw_strokes (list, text, x, y, 0.36f * r, &lit, &dark);
		draw_text (list, spec->unit, x, y + 0.42f * r, 0.13f * r, &marks);
	}
	else
		draw_text (list, spec->unit, x, y + (small ? 0.50f : 0.44f) * r, (small ? 0.19f : 0.115f) * r, &marks);

	if (look->needled)
	{
		const gfloat w = look->needle_width * r * (small ? 1.5f : 1.0f), from = small ? 0.0f : -0.16f * r, to = 0.84f * r;
		GrlColor     shadow = { 0, 0, 0, 90 };
		gfloat       ax, ay, bx, by, sx, sy;

		/* thick at the hub, thin at its point, over its shadow */
		turn (angle, to, &ax, &ay);
		turn (angle, from, &bx, &by);
		turn (angle + 90.0, w, &sx, &sy);
		lrg_paint_list_triangle (list, x + ax + 0.02f * r, y + ay + 0.03f * r, x + bx - sx + 0.02f * r, y + by - sy + 0.03f * r, x + bx + sx + 0.02f * r,
		                         y + by + sy + 0.03f * r, &shadow);
		lrg_paint_list_triangle (list, x + ax, y + ay, x + bx - sx, y + by - sy, x + bx + sx, y + by + sy, &needle);
		draw_ray (list, x, y, angle, from, to, 0.6f * w, &needle);
		lrg_paint_list_circle (list, x, y, (small ? 0.13f : 0.105f) * r, &look->hub);
		lrg_paint_list_circle (list, x, y, 0.035f * r, &look->rim);
	}
}

static void
paint_bar (LrgGauge     *self,
           LrgPaintList *list,
           gfloat        x,
           gfloat        y,
           gfloat        width,
           gfloat        height)
{
	const LrgGaugeSpec *spec = &self->spec;
	const Look         *look = &looks[spec->style];
	const gfloat        dim = look->own_light ? 0.10f : 0.55f;
	const GrlColor      marks = light_up (self, &look->marks, dim);
	const GrlColor      red = light_up (self, &look->red, dim);
	const GrlColor      fill = light_up (self, is_red (spec, self->at) ? &look->red : &look->fill, dim);
	const gdouble       span = spec->most - spec->least;
	const gfloat        pad = 0.10f * height;
	const gfloat        top = y + 0.46f * height, thick = 0.36f * height;
	const gfloat        left = x + pad + 0.05f * height, wide = width - 2.0f * pad - 0.1f * height;
	const gfloat        part = (gfloat) CLAMP ((self->at - spec->least) / span, 0.0, 1.0);
	const gfloat        size = 0.27f * height;
	gchar               text[32];
	gfloat              text_wide;

	lrg_paint_list_rect (list, x, y, width, height, 0.14f * height, &look->face);
	lrg_paint_list_rect (list, left, top, wide, thick, 0.2f * thick, &look->empty);
	if (spec->style == LRG_GAUGE_STYLE_DIGITAL)
	{
		const guint blocks = CLAMP ((guint) (wide / (0.45f * thick)), 4, 60);
		guint       i;

		for (i = 0; i < blocks; i++)
			if (((gfloat) i + 0.5f) / (gfloat) blocks <= part)
				lrg_paint_list_rect (list, left + wide * (gfloat) i / (gfloat) blocks + 1.0f, top + 1.0f, wide / (gfloat) blocks - 2.0f, thick - 2.0f, 1.0f, &fill);
	}
	else if (part > 0.0f)
		lrg_paint_list_rect (list, left, top, MAX (wide * part, 0.4f * thick), thick, 0.2f * thick, &fill);
	if (spec->red_above < spec->most)
		lrg_paint_list_rect (list, left + wide * (gfloat) ((MAX (spec->red_above, spec->least) - spec->least) / span), top + thick + 0.03f * height,
		                     wide * (gfloat) ((spec->most - MAX (spec->red_above, spec->least)) / span), 0.05f * height, 0.0f, &red);
	if (spec->red_below > spec->least)
		lrg_paint_list_rect (list, left, top + thick + 0.03f * height, wide * (gfloat) ((MIN (spec->red_below, spec->most) - spec->least) / span), 0.05f * height, 0.0f,
		                     &red);
	lrg_paint_measure_text (NULL, spec->unit, size, 0.0f, &text_wide, NULL);
	draw_text (list, spec->unit, left + 0.5f * text_wide, y + 0.25f * height, size, &marks);
	write_number (spec, spec->shows == LRG_GAUGE_SHOWS_FUEL ? 100.0 * self->at : self->at, MAX (spec->digits, span < 20.0 && spec->shows != LRG_GAUGE_SHOWS_FUEL ? 1 : 0),
	              text, sizeof text);
	if (spec->shows == LRG_GAUGE_SHOWS_FUEL)
		g_strlcat (text, " %", sizeof text);
	lrg_paint_measure_text (NULL, text, size, 0.0f, &text_wide, NULL);
	draw_text (list, text, left + wide - 0.5f * text_wide, y + 0.25f * height, size, &marks);
}

static void
paint_number (LrgGauge     *self,
              LrgPaintList *list,
              gfloat        x,
              gfloat        y,
              gfloat        width,
              gfloat        height)
{
	const LrgGaugeSpec *spec = &self->spec;
	const Look         *look = &looks[spec->style];
	const gfloat        dim = look->own_light ? 0.10f : 0.55f;
	const GrlColor      marks = light_up (self, &look->marks, dim);
	const GrlColor      lit = light_up (self, is_red (spec, self->at) ? &look->red : &look->marks, dim);
	const GrlColor      dark = light_up (self, &look->empty, 0.3f);
	const gboolean      word = spec->unit[0] != '\0';
	const gfloat        middle = y + (word ? 0.42f : 0.5f) * height;
	gchar               text[32];

	lrg_paint_list_rect (list, x, y, width, height, 0.12f * MIN (width, height), &look->face);
	write_number (spec, self->at, spec->digits, text, sizeof text);
	if (spec->style == LRG_GAUGE_STYLE_DIGITAL)
	{
		gfloat size = (word ? 0.48f : 0.62f) * height;

		if (g_str_equal (text, "R") || g_str_equal (text, "N"))
			text[0] = g_ascii_tolower (text[0]);
		size = MIN (size, width / (0.75f * (gfloat) strlen (text) + 0.3f));
		draw_strokes (list, text, x + 0.5f * width, middle, size, &lit, &dark);
	}
	else
	{
		gfloat size = (word ? 0.62f : 0.82f) * height, wide = 0.0f;

		lrg_paint_measure_text (NULL, text, size, 0.0f, &wide, NULL);
		if (wide > 0.9f * width)
			size *= 0.9f * width / wide;
		draw_text (list, text, x + 0.5f * width, middle, size, &lit);
	}
	if (word)
		draw_text (list, spec->unit, x + 0.5f * width, y + 0.84f * height, 0.2f * height, &marks);
}

/* -- lamps; each in a box from -1 to 1 -- */

typedef struct
{
	LrgPaintList *list;
	gfloat        x, y, r;
	GrlColor      color;
} Icon;

static void
ink (const Icon *icon,
     gfloat      ax,
     gfloat      ay,
     gfloat      bx,
     gfloat      by)
{
	lrg_paint_list_line (icon->list, icon->x + ax * icon->r, icon->y + ay * icon->r, icon->x + bx * icon->r, icon->y + by * icon->r, 0.13f * icon->r, &icon->color);
}

static void
ink_box (const Icon *icon,
         gfloat      ax,
         gfloat      ay,
         gfloat      bx,
         gfloat      by)
{
	ink (icon, ax, ay, bx, ay);
	ink (icon, bx, ay, bx, by);
	ink (icon, bx, by, ax, by);
	ink (icon, ax, by, ax, ay);
}

static void
ink_arc (const Icon *icon,
         gfloat      x,
         gfloat      y,
         gfloat      r,
         gdouble     from,
         gdouble     to)
{
	draw_arc (icon->list, icon->x + x * icon->r, icon->y + y * icon->r, r * icon->r, from, to, 0.13f * icon->r, &icon->color);
}

static void
draw_arrow (const Icon *icon,
            gfloat      way)
{
	const gfloat x = icon->x, y = icon->y, r = icon->r;

	lrg_paint_list_triangle (icon->list, x + way * 0.9f * r, y, x, y - 0.75f * r, x, y + 0.75f * r, &icon->color);
	lrg_paint_list_rect (icon->list, x - (way > 0.0f ? 0.8f : -0.0f) * r, y - 0.32f * r, 0.8f * r, 0.64f * r, 0.0f, &icon->color);
}

static void
draw_beam (const Icon *icon,
           gfloat      falls)
{
	guint i;

	/* a lamp and its rays, level or down */
	ink_arc (icon, 0.15f, 0.0f, 0.62f, 0.0, 180.0);
	ink (icon, 0.15f, -0.62f, 0.15f, 0.62f);
	for (i = 0; i < 4; i++)
	{
		const gfloat y = -0.54f + 0.36f * (gfloat) i;

		ink (icon, -0.05f, y, -0.85f, y + falls);
	}
}

static void
draw_warning (const Icon *icon,
              guint       which)
{
	switch (which)
	{
	case LRG_CAR_WARNING_BATTERY:
		ink_box (icon, -0.8f, -0.4f, 0.8f, 0.55f);
		ink (icon, -0.5f, -0.55f, -0.3f, -0.55f);
		ink (icon, 0.3f, -0.55f, 0.5f, -0.55f);
		ink (icon, -0.55f, 0.08f, -0.2f, 0.08f);
		ink (icon, 0.2f, 0.08f, 0.55f, 0.08f);
		ink (icon, 0.375f, -0.1f, 0.375f, 0.26f);
		break;
	case LRG_CAR_WARNING_OIL:
		/* a can with a drop at its spout */
		ink (icon, -0.55f, 0.35f, 0.25f, 0.35f);
		ink (icon, -0.55f, 0.35f, -0.55f, -0.15f);
		ink (icon, -0.55f, -0.15f, 0.1f, -0.15f);
		ink (icon, 0.1f, -0.15f, 0.72f, -0.35f);
		ink (icon, 0.25f, 0.35f, 0.72f, -0.35f);
		ink (icon, -0.4f, -0.35f, -0.05f, -0.35f);
		ink (icon, -0.22f, -0.35f, -0.22f, -0.15f);
		ink (icon, -0.55f, 0.0f, -0.88f, -0.2f);
		lrg_paint_list_circle (icon->list, icon->x + 0.84f * icon->r, icon->y + 0.05f * icon->r, 0.12f * icon->r, &icon->color);
		break;
	case LRG_CAR_WARNING_COOLANT:
		ink (icon, 0.0f, -0.8f, 0.0f, 0.15f);
		ink (icon, 0.0f, -0.65f, 0.35f, -0.65f);
		ink (icon, 0.0f, -0.35f, 0.35f, -0.35f);
		lrg_paint_list_circle (icon->list, icon->x, icon->y + 0.22f * icon->r, 0.2f * icon->r, &icon->color);
		ink_arc (icon, -0.55f, 0.52f, 0.25f, -60.0, 60.0);
		ink_arc (icon, 0.55f, 0.52f, 0.25f, -60.0, 60.0);
		ink_arc (icon, -0.3f, 0.85f, 0.25f, -60.0, 60.0);
		ink_arc (icon, 0.3f, 0.85f, 0.25f, -60.0, 60.0);
		break;
	case LRG_CAR_WARNING_BRAKES:
	case LRG_CAR_WARNING_AIDS:
		ink_arc (icon, 0.0f, 0.0f, 0.58f, 0.0, 360.0);
		ink_arc (icon, 0.0f, 0.0f, 0.88f, 50.0, 130.0);
		ink_arc (icon, 0.0f, 0.0f, 0.88f, 230.0, 310.0);
		if (which == LRG_CAR_WARNING_BRAKES)
		{
			ink (icon, 0.0f, -0.32f, 0.0f, 0.1f);
			lrg_paint_list_circle (icon->list, icon->x, icon->y + 0.32f * icon->r, 0.09f * icon->r, &icon->color);
		}
		else
			draw_text (icon->list, "ABS", icon->x, icon->y, 0.5f * icon->r, &icon->color);
		break;
	case LRG_CAR_WARNING_TIRES:
		ink_arc (icon, 0.0f, 0.0f, 0.72f, -130.0, 130.0);
		ink (icon, -0.6f, 0.7f, 0.6f, 0.7f);
		ink (icon, -0.56f, 0.46f, -0.44f, 0.7f);
		ink (icon, 0.56f, 0.46f, 0.44f, 0.7f);
		ink (icon, 0.0f, -0.38f, 0.0f, 0.12f);
		lrg_paint_list_circle (icon->list, icon->x, icon->y + 0.36f * icon->r, 0.09f * icon->r, &icon->color);
		break;
	case LRG_CAR_WARNING_FUEL:
		ink_box (icon, -0.6f, -0.7f, 0.2f, 0.7f);
		ink (icon, -0.6f, -0.1f, 0.2f, -0.1f);
		ink (icon, -0.75f, 0.7f, 0.35f, 0.7f);
		ink (icon, 0.2f, 0.05f, 0.45f, 0.05f);
		ink (icon, 0.45f, 0.05f, 0.45f, 0.45f);
		ink (icon, 0.45f, 0.45f, 0.72f, 0.45f);
		ink (icon, 0.72f, 0.45f, 0.72f, -0.3f);
		ink (icon, 0.72f, -0.3f, 0.45f, -0.6f);
		break;
	case LRG_CAR_WARNING_ENGINE:
		ink (icon, -0.5f, -0.35f, 0.35f, -0.35f);
		ink (icon, 0.35f, -0.35f, 0.55f, -0.1f);
		ink (icon, 0.55f, -0.1f, 0.55f, 0.5f);
		ink (icon, 0.55f, 0.5f, -0.25f, 0.5f);
		ink (icon, -0.25f, 0.5f, -0.5f, 0.25f);
		ink (icon, -0.5f, 0.25f, -0.5f, -0.35f);
		ink (icon, -0.3f, -0.62f, 0.2f, -0.62f);
		ink (icon, -0.05f, -0.62f, -0.05f, -0.35f);
		ink (icon, -0.8f, -0.25f, -0.8f, 0.3f);
		ink (icon, -0.8f, 0.03f, -0.5f, 0.03f);
		ink (icon, 0.8f, -0.05f, 0.8f, 0.45f);
		ink (icon, 0.55f, 0.2f, 0.8f, 0.2f);
		break;
	case LRG_CAR_WARNING_BELT:
		/* somebody with a strap across */
		lrg_paint_list_circle (icon->list, icon->x, icon->y - 0.58f * icon->r, 0.2f * icon->r, &icon->color);
		ink (icon, -0.42f, -0.2f, 0.42f, -0.2f);
		ink (icon, -0.42f, -0.2f, -0.42f, 0.42f);
		ink (icon, 0.42f, -0.2f, 0.42f, 0.42f);
		ink (icon, -0.42f, 0.42f, 0.42f, 0.42f);
		ink (icon, 0.42f, -0.2f, -0.42f, 0.42f);
		ink (icon, -0.6f, 0.75f, 0.6f, 0.75f);
		break;
	case LRG_CAR_WARNING_AIR:
	default:
		draw_text (icon->list, "AIR", icon->x, icon->y - 0.15f * icon->r, 0.75f * icon->r, &icon->color);
		ink (icon, -0.6f, 0.5f, 0.6f, 0.5f);
		break;
	}
}

static void
paint_icons (LrgGauge     *self,
             LrgPaintList *list,
             gfloat        x,
             gfloat        y,
             gfloat        width,
             gfloat        height)
{
	static const GrlColor red = { 255, 46, 40, 255 }, amber = { 255, 172, 24, 255 }, green = { 60, 230, 90, 255 }, blue = { 70, 130, 255, 255 };
	const gboolean        lamps = self->spec.shows == LRG_GAUGE_SHOWS_LAMPS;
	const guint           n = lamps ? 4 : 10, bits = (guint) MAX (self->at + 0.5, 0.0);
	/* in one row, or in as many as it takes */
	guint                 rows = 1, i;
	gfloat                box = 0.0f, best = 0.0f;
	Icon                  icon;

	for (i = 1; i <= n; i++)
	{
		const gfloat size = MIN (height / (gfloat) i, width / (gfloat) ((n + i - 1) / i));

		if (size > best)
		{
			best = size;
			rows = i;
		}
	}
	box = best;
	icon.list = list;
	icon.r = 0.38f * box;
	for (i = 0; i < n; i++)
	{
		const guint     across = (n + rows - 1) / rows;
		const gboolean  on = (bits & (1u << i)) != 0;
		const GrlColor *of = lamps ? (i < 2 ? &green : i == 2 ? &blue : &green) : i < 4 || i >= 8 ? &red : &amber;

		icon.x = x + 0.5f * width + ((gfloat) (i % across) - 0.5f * (gfloat) (across - 1)) * box;
		icon.y = y + 0.5f * height + ((gfloat) (i / across) - 0.5f * (gfloat) (rows - 1)) * box;
		icon.color = *of;
		if (!on)
		{
			/* a dark lamp is just seen */
			icon.color.r = icon.color.g = icon.color.b = 46;
			icon.color.a = 130;
		}
		if (!lamps)
			draw_warning (&icon, 1u << i);
		else if (i < 2)
			draw_arrow (&icon, i == 0 ? -1.0f : 1.0f);
		else
			draw_beam (&icon, i == 2 ? 0.0f : 0.3f);
	}
}

void
lrg_gauge_paint (LrgGauge     *self,
                 LrgPaintList *list,
                 gfloat        x,
                 gfloat        y,
                 gfloat        width,
                 gfloat        height)
{
	g_return_if_fail (LRG_IS_GAUGE (self));
	g_return_if_fail (list != NULL);

	if (!(width >= 1.0f) || !(height >= 1.0f))
		return;
	switch (self->spec.shape)
	{
	case LRG_GAUGE_SHAPE_ROUND:
		paint_round (self, list, x + 0.5f * width, y + 0.5f * height, 0.5f * MIN (width, height));
		break;
	case LRG_GAUGE_SHAPE_BAR:
		paint_bar (self, list, x, y, width, height);
		break;
	case LRG_GAUGE_SHAPE_NUMBER:
		paint_number (self, list, x, y, width, height);
		break;
	case LRG_GAUGE_SHAPE_ICONS:
	default:
		paint_icons (self, list, x, y, width, height);
		break;
	}
}
