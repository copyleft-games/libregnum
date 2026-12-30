/* lrg-lubrication.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLubrication: a pump moves as much oil as the crank turns it, and that has to go
 * through bearings that are narrow: so the pressure goes by speed and thickness, until a
 * valve opens.  How thick it is goes by its warmth alone.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-lubrication.h"

#define STATE_VERSION 1u
#define PARTS         ((guint) LRG_LUBRICATION_PART_LAST)
#define KELVIN        273.15
#define LN10          2.302585092994046
#define MOST_STEP     0.25

/* kg/l and J/(kg K) of motor oil when it is warm (Engineering ToolBox) */
#define DENSITY       0.82
#define HEAT          2130.0
/* J/K of the sheet around it, for each l; a guess */
#define SUMP          300.0
/* s until the pressure is there; thick oil takes longer.  A guess */
#define LAG           0.3
/* mm2/s from which on a pump gets no more of it: SAE J300 lets a W grade have 60000 mPa s
 * where it must still be pumped */
#define STIFF         70000.0
/* of the oil that is there: where the pump begins to suck air, and where only that */
#define SUCKS         0.35
#define EMPTY         0.15
/* of the oil that goes away from the pump by one g; a guess: sumps have baffles */
#define SURGES        0.30
/* kPa for each 1000 rpm that bearings want: 10 psi, an old rule of builders of engines.  They
 * live with half of it */
#define WANTS         69.0
/* s that they live at 3000 rpm without any; a guess after engines that ran dry on a stand */
#define DRY           120.0
/* kPa where the lamp goes on: switches are printed with 20 to 50 */
#define LAMP          40.0
/* m2 of a hole at condition 0, m of oil above it when full */
#define HOLE          30e-6
#define DEEP          0.12

typedef struct
{
	gsize        offset;
	gdouble      least;
	gdouble      most;
	const gchar *name;
} Field;

#define FIELD(name, least, most) { G_STRUCT_OFFSET (LrgLubricationSpec, name), least, most, #name }

static const Field fields[] = {
	FIELD (volume, 0.2, 500.0),
	FIELD (low, 0.0, 200.0),
	FIELD (viscosity_40, 4.0, 5000.0),
	FIELD (viscosity_100, 2.0, 1000.0),
	FIELD (idle_rpm, 50.0, 1e4),
	FIELD (idle_pressure, 0.0, 2000.0),
	FIELD (relief, 10.0, 3000.0),
	FIELD (friction_share, 0.0, 1.0),
	FIELD (coolant_conductance, 0.0, 1e6),
	FIELD (loss, 0.0, 1e5),
	FIELD (consumption, 0.0, 0.1),
	FIELD (life, 1e3, 1e12),
	{ G_STRUCT_OFFSET (LrgLubricationSpec, sump_place[0]), -100.0, 100.0, "sump_place" },
	{ G_STRUCT_OFFSET (LrgLubricationSpec, sump_place[1]), -100.0, 100.0, "sump_place" },
	{ G_STRUCT_OFFSET (LrgLubricationSpec, sump_place[2]), -100.0, 100.0, "sump_place" }
};

/* What data sheets of common oils of each grade have, rounded; brands differ by a tenth. */
static const struct
{
	const gchar *grade;
	gdouble      at_40;
	gdouble      at_100;
} grades[] = {
	{ "0W-20", 44.9, 8.6 },
	{ "5W-30", 61.7, 11.0 },
	{ "5W-40", 84.0, 14.0 },
	{ "10W-40", 96.0, 14.4 },
	{ "15W-40", 118.0, 15.6 },
	{ "20W-50", 172.0, 18.9 }
};

typedef struct
{
	gdouble temperature;
	gdouble litres;
	gdouble quality;
	gdouble pressure;
	gdouble holes[2];
	gdouble condition[LRG_LUBRICATION_PART_LAST];
} Now;

struct _LrgLubrication
{
	GObject              parent_instance;
	LrgLubricationSpec   spec;
	Now                  now;
	LrgLubricationOutput last;
};

static void lrg_lubrication_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgLubrication, lrg_lubrication, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_lubrication_stateful_init))

G_DEFINE_QUARK (lrg-lubrication-error-quark, lrg_lubrication_error)

GType
lrg_lubrication_part_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_LUBRICATION_PART_SUMP, "LRG_LUBRICATION_PART_SUMP", "sump" },
			{ LRG_LUBRICATION_PART_FILTER, "LRG_LUBRICATION_PART_FILTER", "filter" },
			{ LRG_LUBRICATION_PART_PUMP, "LRG_LUBRICATION_PART_PUMP", "pump" },
			{ LRG_LUBRICATION_PART_BEARINGS, "LRG_LUBRICATION_PART_BEARINGS", "bearings" },
			{ LRG_LUBRICATION_PART_LAST, "LRG_LUBRICATION_PART_LAST", "last" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgLubricationPart", values));
	}
	return type;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

static const gchar *
find_wrong (const LrgLubricationSpec *spec)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
	{
		const gdouble value = G_STRUCT_MEMBER (gdouble, spec, fields[i].offset);

		if (!(value >= fields[i].least && value <= fields[i].most))
			return fields[i].name;
	}
	/* no oil gets thicker by warmth */
	if (!(spec->viscosity_40 >= 1.2 * spec->viscosity_100))
		return "viscosity_40";
	if (!(spec->low <= 0.8 * spec->volume))
		return "low";
	return NULL;
}

gboolean
lrg_lubrication_spec_check (const LrgLubricationSpec  *spec,
                            GError                   **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong != NULL)
		g_set_error (error, LRG_LUBRICATION_ERROR, LRG_LUBRICATION_ERROR_VALUE, "There is no lubrication with such a %s", wrong);
	return wrong == NULL;
}

gboolean
lrg_lubrication_spec_set_grade (LrgLubricationSpec *spec,
                                const gchar        *grade)
{
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (grade != NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (grades); i++)
		if (g_ascii_strcasecmp (grades[i].grade, grade) == 0)
		{
			spec->viscosity_40 = grades[i].at_40;
			spec->viscosity_100 = grades[i].at_100;
			return TRUE;
		}
	return FALSE;
}

void
lrg_lubrication_spec_init (LrgLubricationSpec      *spec,
                           const LrgCombustionSpec *engine)
{
	LrgCombustionSpec usual;
	gboolean          truck;

	g_return_if_fail (spec != NULL);

	if (engine == NULL)
	{
		lrg_combustion_spec_init (&usual, LRG_COMBUSTION_KIND_PETROL);
		engine = &usual;
	}
	memset (spec, 0, sizeof *spec);
	truck = engine->displacement > 6.0 && engine->kind == LRG_COMBUSTION_KIND_DIESEL;
	/* 4.2 l for 2.0, 33 for 12 */
	spec->volume = CLAMP ((truck ? 2.75 : 2.1) * engine->displacement, 0.2, 500.0);
	/* a litre in a car between the marks */
	spec->low = 0.24 * spec->volume;
	(void) lrg_lubrication_spec_set_grade (spec, truck ? "15W-40" : "5W-30");
	spec->idle_rpm = CLAMP (engine->idle_rpm, 50.0, 1e4);
	spec->idle_pressure = 100.0;
	spec->relief = 450.0;
	/* pistons give the most of theirs to the walls; bearings and valves to the oil.  A guess */
	spec->friction_share = 0.4;
	spec->coolant_conductance = 75.0 * engine->displacement;
	spec->loss = 4.0 * lrg_det_pow (engine->displacement, 0.67);
	/* some 0.05 l in 1000 km */
	spec->consumption = 0.0007;
	/* 15000 km with 2200 turns at a mean of 60 km/h; trucks four times as far with slower ones */
	spec->life = truck ? 1.0e8 : 3.3e7;
	spec->sump_place[0] = 1.3;
	spec->sump_place[1] = 0.18;
}

/* Walther: log log (v + 0.7) = A - B log T (ASTM D341, above 2 mm2/s) */
gdouble
lrg_lubrication_spec_get_viscosity (const LrgLubricationSpec *spec,
                                    gdouble                   temperature)
{
	gdouble at_40, at_100, slope, is;

	g_return_val_if_fail (spec != NULL, 0.0);

	temperature = isfinite (temperature) ? CLAMP (temperature, -60.0, 400.0) : 20.0;
	at_40 = lrg_det_log10 (lrg_det_log10 (MAX (spec->viscosity_40, 2.0) + 0.7));
	at_100 = lrg_det_log10 (lrg_det_log10 (MAX (spec->viscosity_100, 1.9) + 0.7));
	slope = (at_40 - at_100) / lrg_det_log10 (373.15 / 313.15);
	is = lrg_det_exp (LN10 * (at_40 - slope * lrg_det_log10 ((temperature + KELVIN) / 313.15)));
	return CLAMP (is < 6.0 ? lrg_det_exp (LN10 * is) - 0.7 : 1e6, 0.2, 1e6);
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_lubrication_class_init (LrgLubricationClass *klass)
{
	(void) klass;
}

static void
lrg_lubrication_init (LrgLubrication *self)
{
	guint i;

	for (i = 0; i < PARTS; i++)
		self->now.condition[i] = 1.0;
	self->now.quality = 1.0;
	self->last.strength = self->last.grinds = 1.0;
}

static void
rest (LrgLubrication *self)
{
	self->last.temperature = self->now.temperature;
	self->last.level = self->now.litres / self->spec.volume;
	self->last.quality = self->now.quality;
	self->last.pressure = self->now.pressure;
	self->last.viscosity = lrg_lubrication_spec_get_viscosity (&self->spec, self->now.temperature);
}

LrgLubrication *
lrg_lubrication_new (const LrgLubricationSpec  *spec,
                     gdouble                    temperature,
                     GError                   **error)
{
	LrgLubrication *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_lubrication_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_LUBRICATION, NULL);
	self->spec = *spec;
	self->now.litres = spec->volume;
	self->now.temperature = isfinite (temperature) ? CLAMP (temperature, -60.0, 200.0) : 20.0;
	rest (self);
	return self;
}

void
lrg_lubrication_get_spec (LrgLubrication     *self,
                          LrgLubricationSpec *out)
{
	g_return_if_fail (LRG_IS_LUBRICATION (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

/* ==========================================================================
 * Working
 * ========================================================================== */

static gdouble
tame (gdouble value,
      gdouble least,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : CLAMP (0.0, least, most);
}

static gdouble
get_hole (const Now *now,
          guint      which)
{
	return now->holes[which] + HOLE * CLAMP (1.0 - 2.0 * now->condition[which == 0 ? LRG_LUBRICATION_PART_SUMP : LRG_LUBRICATION_PART_FILTER], 0.0, 1.0);
}

/* m3/s through a sharp hole by a pressure in m2/s2; thick oil creeps */
static gdouble
run_out (gdouble hole,
         gdouble push,
         gdouble viscosity)
{
	const gdouble speed = sqrt (2.0 * MAX (push, 0.0));
	const gdouble by_viscosity = speed * sqrt (4.0 * hole / G_PI) / (viscosity * 1e-6);

	/* 0.6 where it is turbulent, and falling with Reynolds' number below some 30 */
	return hole > 0.0 && speed > 0.0 ? 0.6 * hole * speed * by_viscosity / (by_viscosity + 30.0) : 0.0;
}

/* kPa that the pump would have in the end */
static gdouble
find_pressure (LrgLubrication *self,
               gdouble         rpm,
               gdouble         viscosity,
               gdouble         aside)
{
	const LrgLubricationSpec *spec = &self->spec;
	const Now                *now = &self->now;
	const gdouble             there = now->litres / spec->volume - SURGES * aside / 9.80665;
	const gdouble             sucks = CLAMP ((there - EMPTY) / (SUCKS - EMPTY), 0.0, 1.0) / (1.0 + viscosity / STIFF);
	/* bearings that are worn are wider and let more through */
	const gdouble             narrow = 0.3 + 0.7 * now->condition[LRG_LUBRICATION_PART_BEARINGS];
	const gdouble             made = spec->idle_pressure * rpm / spec->idle_rpm * viscosity / spec->viscosity_100 * narrow;

	return MIN (made, spec->relief) * sucks * now->condition[LRG_LUBRICATION_PART_PUMP];
}

void
lrg_lubrication_settle (LrgLubrication *self,
                        gdouble         rpm)
{
	g_return_if_fail (LRG_IS_LUBRICATION (self));

	rest (self);
	self->now.pressure = find_pressure (self, tame (rpm, 0.0, 1e5), self->last.viscosity, 0.0);
	self->last.pressure = self->now.pressure;
	self->last.warns = self->last.pressure < LAMP;
}

void
lrg_lubrication_step (LrgLubrication            *self,
                      const LrgLubricationInput *in,
                      gdouble                    seconds,
                      LrgLubricationOutput      *out)
{
	const LrgLubricationSpec *spec;
	Now                      *now;
	LrgLubricationOutput      is;
	gdouble                   friction, rpm, coolant, outside, air_speed, fuel, worn, aside;
	gdouble                   mass, warms, coupled, loses, lacks = 0.0;

	g_return_if_fail (LRG_IS_LUBRICATION (self));
	g_return_if_fail (in != NULL);

	spec = &self->spec;
	now = &self->now;
	seconds = tame (seconds, 0.0, MOST_STEP);
	if (!(seconds > 0.0))
	{
		if (out != NULL)
			*out = self->last;
		return;
	}
	friction = tame (in->friction, 0.0, 1e8);
	rpm = tame (in->rpm, 0.0, 1e5);
	coolant = tame (in->coolant, -90.0, 500.0);
	outside = tame (in->outside, -90.0, 90.0);
	air_speed = fabs (tame (in->air_speed, -300.0, 300.0));
	fuel = tame (in->fuel, 0.0, 10.0);
	worn = tame (in->worn, 0.0, 1.0);
	aside = fabs (tame (in->aside, -100.0, 100.0));
	memset (&is, 0, sizeof is);

	/* warmth, by what it is at the end of the step */
	mass = now->litres * DENSITY;
	warms = (mass * HEAT + spec->volume * SUMP) / seconds;
	/* oil that stands touches less of the engine */
	coupled = spec->coolant_conductance * (rpm > 100.0 ? 1.0 : 0.15);
	loses = spec->loss * (1.0 + 0.15 * air_speed);
	now->temperature = CLAMP ((warms * now->temperature + spec->friction_share * friction + coupled * coolant + loses * outside) / (warms + coupled + loses), -100.0, 500.0);
	/* what is old gets thicker, by up to a third */
	is.viscosity = lrg_lubrication_spec_get_viscosity (spec, now->temperature) * (1.0 + 0.33 * (1.0 - now->quality));

	now->pressure += (find_pressure (self, rpm, is.viscosity, aside) - now->pressure) * seconds / (LAG * (1.0 + is.viscosity / 1000.0) + seconds);

	/* what runs out, and what is burned */
	if (now->litres > 0.0)
	{
		const gdouble deep = 9.80665 * DEEP * now->litres / spec->volume;
		const gdouble down = run_out (get_hole (now, 0), deep, is.viscosity);
		const gdouble by_pressure = run_out (get_hole (now, 1), now->pressure / DENSITY, is.viscosity);

		is.leaks = MIN ((down + by_pressure) * 1e3, now->litres / seconds);
		now->litres = MAX (now->litres - is.leaks * seconds, 0.0);
		/* a worn engine takes a litre in 500 km and more */
		is.burns = MIN (spec->consumption * fuel * (1.0 + 40.0 * worn * worn), now->litres * DENSITY / seconds);
		now->litres = MAX (now->litres - is.burns / DENSITY * seconds, 0.0);
	}
	now->quality = MAX (now->quality - rpm / 60.0 * seconds / spec->life, 0.0);

	/* the film in bearings goes by the pressure, and they rub by speed: so an engine that idles
	 * dry lives much longer than one that is driven */
	if (rpm > 100.0)
	{
		lacks = CLAMP (1.0 - now->pressure / (0.5 * WANTS * rpm / 1000.0), 0.0, 1.0);
		now->condition[LRG_LUBRICATION_PART_BEARINGS] =
			MAX (now->condition[LRG_LUBRICATION_PART_BEARINGS] - lacks * lrg_det_square (rpm / 3000.0) * seconds / DRY, 0.0);
	}
	is.grinds = 1.0 + 2.0 * (1.0 - now->quality) + 20.0 * lacks;
	is.temperature = now->temperature;
	is.pressure = now->pressure;
	is.level = now->litres / spec->volume;
	is.quality = now->quality;
	is.seized = now->condition[LRG_LUBRICATION_PART_BEARINGS] <= 0.0;
	/* they rub more and more before they are gone; how much is a guess */
	is.strength = is.seized ? 0.0 : 1.0 - 0.5 * CLAMP (1.0 - 2.0 * now->condition[LRG_LUBRICATION_PART_BEARINGS], 0.0, 1.0);
	is.warns = is.pressure < LAMP;
	self->last = is;
	if (out != NULL)
		*out = is;
}

void
lrg_lubrication_read (LrgLubrication       *self,
                      LrgLubricationOutput *out)
{
	g_return_if_fail (LRG_IS_LUBRICATION (self));
	g_return_if_fail (out != NULL);

	*out = self->last;
}

/* ==========================================================================
 * Hands on it
 * ========================================================================== */

gdouble
lrg_lubrication_fill (LrgLubrication *self,
                      gdouble         litres)
{
	Now *now;

	g_return_val_if_fail (LRG_IS_LUBRICATION (self), 0.0);

	now = &self->now;
	litres = tame (litres, -now->litres, MAX (1.1 * self->spec.volume - now->litres, 0.0));
	if (litres > 0.0)
		now->quality = (now->quality * now->litres + litres) / (now->litres + litres);
	now->litres = MAX (now->litres + litres, 0.0);
	self->last.level = now->litres / self->spec.volume;
	self->last.quality = now->quality;
	return litres;
}

void
lrg_lubrication_change (LrgLubrication *self)
{
	g_return_if_fail (LRG_IS_LUBRICATION (self));

	self->now.litres = self->spec.volume;
	self->now.quality = 1.0;
	lrg_lubrication_repair (self, LRG_LUBRICATION_PART_FILTER);
	self->last.level = 1.0;
	self->last.quality = 1.0;
}

void
lrg_lubrication_set_quality (LrgLubrication *self,
                             gdouble         quality)
{
	g_return_if_fail (LRG_IS_LUBRICATION (self));

	self->now.quality = tame (quality, 0.0, 1.0);
	self->last.quality = self->now.quality;
}

gboolean
lrg_lubrication_set_leak (LrgLubrication     *self,
                          LrgLubricationPart  part,
                          gdouble             area)
{
	g_return_val_if_fail (LRG_IS_LUBRICATION (self), FALSE);

	if (part != LRG_LUBRICATION_PART_SUMP && part != LRG_LUBRICATION_PART_FILTER)
		return FALSE;
	self->now.holes[part == LRG_LUBRICATION_PART_SUMP ? 0 : 1] = tame (area, 0.0, 1e-2);
	return TRUE;
}

guint
lrg_lubrication_get_leaks (LrgLubrication *self,
                           LrgCarLeak     *out,
                           guint           most)
{
	gdouble runs[2], all;
	guint   i, n = 0;

	g_return_val_if_fail (LRG_IS_LUBRICATION (self), 0);
	g_return_val_if_fail (out != NULL || most == 0, 0);

	runs[0] = run_out (get_hole (&self->now, 0), 9.80665 * DEEP * self->last.level, MAX (self->last.viscosity, 0.2));
	runs[1] = run_out (get_hole (&self->now, 1), self->last.pressure / DENSITY, MAX (self->last.viscosity, 0.2));
	all = runs[0] + runs[1];
	if (!(self->last.leaks > 0.0 && all > 0.0))
		return 0;
	for (i = 0; i < 2 && n < most; i++)
		if (runs[i] > 0.0)
		{
			out[n].name = i == 0 ? "oil/sump" : "oil/filter";
			out[n].liquid = "engine-oil";
			memcpy (out[n].place, self->spec.sump_place, sizeof out[n].place);
			/* the filter is at the side of the block, above the sump */
			if (i == 1)
				out[n].place[1] += 0.15;
			out[n++].rate = self->last.leaks * runs[i] / all;
		}
	return n;
}

void
lrg_lubrication_set_condition (LrgLubrication     *self,
                               LrgLubricationPart  part,
                               gdouble             condition)
{
	g_return_if_fail (LRG_IS_LUBRICATION (self));
	g_return_if_fail ((guint) part < PARTS);

	self->now.condition[part] = tame (condition, 0.0, 1.0);
}

gdouble
lrg_lubrication_get_condition (LrgLubrication     *self,
                               LrgLubricationPart  part)
{
	g_return_val_if_fail (LRG_IS_LUBRICATION (self), 0.0);
	g_return_val_if_fail ((guint) part < PARTS, 0.0);

	return self->now.condition[part];
}

void
lrg_lubrication_repair (LrgLubrication     *self,
                        LrgLubricationPart  part)
{
	guint i;

	g_return_if_fail (LRG_IS_LUBRICATION (self));
	g_return_if_fail ((guint) part <= PARTS);

	for (i = 0; i < PARTS; i++)
	{
		if (part != LRG_LUBRICATION_PART_LAST && i != (guint) part)
			continue;
		self->now.condition[i] = 1.0;
		if (i == LRG_LUBRICATION_PART_SUMP)
			self->now.holes[0] = 0.0;
		else if (i == LRG_LUBRICATION_PART_FILTER)
			self->now.holes[1] = 0.0;
	}
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_lubrication_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "lubrication";
}

#define NUMBERS  (6 + LRG_LUBRICATION_PART_LAST)
#define READINGS 9

static guint
list_now (Now      *now,
          gdouble **out)
{
	guint n = 0, i;

	out[n++] = &now->temperature;
	out[n++] = &now->litres;
	out[n++] = &now->quality;
	out[n++] = &now->pressure;
	out[n++] = &now->holes[0];
	out[n++] = &now->holes[1];
	for (i = 0; i < PARTS; i++)
		out[n++] = &now->condition[i];
	return n;
}

static guint
list_last (LrgLubricationOutput *is,
           gdouble             **out)
{
	guint n = 0;

	out[n++] = &is->temperature;
	out[n++] = &is->viscosity;
	out[n++] = &is->pressure;
	out[n++] = &is->level;
	out[n++] = &is->quality;
	out[n++] = &is->leaks;
	out[n++] = &is->burns;
	out[n++] = &is->grinds;
	out[n++] = &is->strength;
	return n;
}

static void
lrg_lubrication_save_state (LrgSimStateful *stateful,
                            LrgStateBuffer *buffer)
{
	LrgLubrication *self = LRG_LUBRICATION (stateful);
	gdouble        *numbers[NUMBERS], *readings[READINGS];
	guint           i, n;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (self->last.seized ? 1u : 0u) | (self->last.warns ? 2u : 0u));
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		lrg_state_buffer_write_double (buffer, G_STRUCT_MEMBER (gdouble, &self->spec, fields[i].offset));
	n = list_now (&self->now, numbers);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	n = list_last (&self->last, readings);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *readings[i]);
}

static gboolean
is_sane (const LrgLubricationSpec   *spec,
         const Now                  *now,
         const LrgLubricationOutput *last)
{
	guint i;

	if (find_wrong (spec) != NULL)
		return FALSE;
	if (!(now->temperature >= -100.0 && now->temperature <= 500.0 && now->litres >= 0.0 && now->litres <= 1.1001 * spec->volume && now->quality >= 0.0 &&
	      now->quality <= 1.0 && now->pressure >= 0.0 && now->pressure <= 3001.0))
		return FALSE;
	for (i = 0; i < 2; i++)
		if (!(now->holes[i] >= 0.0 && now->holes[i] <= 1e-2))
			return FALSE;
	for (i = 0; i < PARTS; i++)
		if (!(now->condition[i] >= 0.0 && now->condition[i] <= 1.0))
			return FALSE;
	return last->strength >= 0.0 && last->strength <= 1.0 && last->grinds >= 1.0 && last->grinds <= 100.0 && last->pressure >= 0.0 && last->leaks >= 0.0 &&
	       last->burns >= 0.0 && last->viscosity >= 0.0 && last->level >= 0.0;
}

static gboolean
lrg_lubrication_load_state (LrgSimStateful  *stateful,
                            LrgStateBuffer  *buffer,
                            GError         **error)
{
	LrgLubrication      *self = LRG_LUBRICATION (stateful);
	const guint32        version = lrg_state_buffer_read_uint32 (buffer);
	const guint32        bits = lrg_state_buffer_read_uint32 (buffer);
	LrgLubricationSpec   spec;
	LrgLubricationOutput last;
	Now                  now;
	gdouble             *numbers[NUMBERS], *readings[READINGS];
	gboolean             sane = TRUE;
	guint                i, n;

	memset (&spec, 0, sizeof spec);
	memset (&last, 0, sizeof last);
	memset (&now, 0, sizeof now);
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		G_STRUCT_MEMBER (gdouble, &spec, fields[i].offset) = lrg_state_buffer_read_double (buffer);
	n = list_now (&now, numbers);
	for (i = 0; i < n; i++)
		*numbers[i] = lrg_state_buffer_read_double (buffer);
	n = list_last (&last, readings);
	for (i = 0; i < n; i++)
	{
		*readings[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && fabs (*readings[i]) <= 1e9;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	last.seized = (bits & 1u) != 0;
	last.warns = (bits & 2u) != 0;
	if (version != STATE_VERSION || !sane || bits > 3u || !is_sane (&spec, &now, &last))
	{
		g_set_error (error, LRG_LUBRICATION_ERROR, LRG_LUBRICATION_ERROR_STATE, "The state of a lubrication is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->now = now;
	self->last = last;
	return TRUE;
}

static void
lrg_lubrication_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_lubrication_get_state_id;
	iface->save_state = lrg_lubrication_save_state;
	iface->load_state = lrg_lubrication_load_state;
}
