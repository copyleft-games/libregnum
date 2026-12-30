/* lrg-cooling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCooling: three masses that are each as warm as one number says: the metal of the
 * engine, the coolant around it, and the coolant in the radiator.  The pump moves heat
 * between the last two as far as the thermostat is open.  What flows between them in a step
 * goes by their temperatures at its end, which is one system of three lines: so it holds
 * for steps of any length.
 *
 * What the radiator gives to the air follows from its effectiveness (crossflow, both sides
 * unmixed), so that neither more air nor more coolant helps without end.
 *
 * Air is shut in above the coolant.  It is pressed when that gets warm and swells, the
 * vapour of the water adds to it, and the cap lets go of what is above its pressure.
 * Where the vapour alone would lift the cap, it boils.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-cooling.h"

#define STATE_VERSION 1u
#define PARTS         ((guint) LRG_COOLING_PART_LAST)
#define KELVIN        273.15
#define AIR           101325.0
#define MOST_STEP     0.25

/* Glycol: kg/l at 20 °C, and what a litre of coolant swells by for each kelvin: from
 * 1079 kg/m3 at 20 °C to 1042 at 80 °C for one half (Engineering ToolBox, after ASHRAE) */
#define GLYCOL        1.113
#define SWELLS        5.9e-4
/* J/kg of water that boils at some 120 °C (steam tables) */
#define LATENT        2.2e6
/* kg of coolant that are thrown out with each kg of steam; a guess */
#define THROWN        1.0
/* of the resistance of a radiator that is on the side of the air at its rated point; louvred
 * fins and flat tubes have 0.7 to 0.8 of it there */
#define AIR_SIDE      0.75
/* how both sides grow with speed: Chang and Wang 1997 for louvred fins (j by Re^-0.49),
 * Dittus and Boelter for the tubes */
#define AIR_POWER     0.51
#define WATER_POWER   0.8
/* s that the wax of a thermostat lags behind; a guess in the range of what is printed */
#define WAX           10.0
/* what goes past a thermostat that is shut: the hole that lets air out of it */
#define PASSES        0.01
/* s at 40 K above its limit that a gasket or a cylinder lasts; a guess */
#define SUFFERS       60.0
/* m2 of the hole in a radiator or a hose that is at 0 */
#define HOLE          20e-6
/* l/s that a gasket which is gone lets into the cylinders; a guess */
#define BURNS         0.02
/* share of glycol above which ice is a slush that breaks nothing, and how much less of it is
 * enough for that than for not freezing: Dow, "Engineering and Operating Guide for DOWTHERM" */
#define SLUSH         0.314
#define SLUSH_SHARE   0.68

typedef struct
{
	gsize        offset;
	gdouble      least;
	gdouble      most;
	const gchar *name;
} Field;

#define FIELD(name, least, most) { G_STRUCT_OFFSET (LrgCoolingSpec, name), least, most, #name }

static const Field fields[] = {
	FIELD (block_heat, 1e2, 1e9),
	FIELD (volume, 0.5, 500.0),
	FIELD (radiator_share, 0.05, 0.95),
	FIELD (tank, 0.0, 200.0),
	FIELD (antifreeze, 0.0, 0.7),
	FIELD (pump_flow, 0.0, 200.0),
	FIELD (full_rpm, 100.0, 1e5),
	FIELD (opens, -50.0, 200.0),
	FIELD (full_open, -49.0, 250.0),
	FIELD (radiator_area, 0.0, 100.0),
	FIELD (radiator_conductance, 0.0, 1e7),
	FIELD (ram, 0.0, 1.0),
	FIELD (fan_speed, 0.0, 50.0),
	FIELD (fan_on, -50.0, 250.0),
	FIELD (fan_off, -50.0, 250.0),
	FIELD (cap_pressure, 0.0, 500.0),
	FIELD (block_conductance, 0.0, 1e7),
	FIELD (loss, 0.0, 1e5),
	FIELD (hot, 0.0, 300.0),
	FIELD (gasket_limit, 0.0, 500.0),
	FIELD (block_limit, 1.0, 1000.0),
	{ G_STRUCT_OFFSET (LrgCoolingSpec, radiator_place[0]), -100.0, 100.0, "radiator_place" },
	{ G_STRUCT_OFFSET (LrgCoolingSpec, radiator_place[1]), -100.0, 100.0, "radiator_place" },
	{ G_STRUCT_OFFSET (LrgCoolingSpec, radiator_place[2]), -100.0, 100.0, "radiator_place" },
	{ G_STRUCT_OFFSET (LrgCoolingSpec, engine_place[0]), -100.0, 100.0, "engine_place" },
	{ G_STRUCT_OFFSET (LrgCoolingSpec, engine_place[1]), -100.0, 100.0, "engine_place" },
	{ G_STRUCT_OFFSET (LrgCoolingSpec, engine_place[2]), -100.0, 100.0, "engine_place" }
};

typedef struct
{
	gdouble  block;          /* °C */
	gdouble  coolant;
	gdouble  radiator;
	gdouble  water;          /* l at 20 °C */
	gdouble  glycol;
	gdouble  air;            /* kPa l/K that are shut in with it */
	gdouble  thermostat;
	gdouble  holes[2];       /* m2: radiator and hose */
	gdouble  condition[LRG_COOLING_PART_LAST];
	gboolean fans;
	gboolean stuck;
} Now;

struct _LrgCooling
{
	GObject          parent_instance;
	LrgCoolingSpec   spec;
	Now              now;
	LrgCoolingOutput last;
};

static void lrg_cooling_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCooling, lrg_cooling, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_cooling_stateful_init))

G_DEFINE_QUARK (lrg-cooling-error-quark, lrg_cooling_error)

GType
lrg_cooling_fan_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COOLING_FAN_ELECTRIC, "LRG_COOLING_FAN_ELECTRIC", "electric" },
			{ LRG_COOLING_FAN_BELT, "LRG_COOLING_FAN_BELT", "belt" },
			{ LRG_COOLING_FAN_NONE, "LRG_COOLING_FAN_NONE", "none" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCoolingFan", values));
	}
	return type;
}

GType
lrg_cooling_part_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_COOLING_PART_RADIATOR, "LRG_COOLING_PART_RADIATOR", "radiator" },
			{ LRG_COOLING_PART_HOSE, "LRG_COOLING_PART_HOSE", "hose" },
			{ LRG_COOLING_PART_PUMP, "LRG_COOLING_PART_PUMP", "pump" },
			{ LRG_COOLING_PART_THERMOSTAT, "LRG_COOLING_PART_THERMOSTAT", "thermostat" },
			{ LRG_COOLING_PART_FAN, "LRG_COOLING_PART_FAN", "fan" },
			{ LRG_COOLING_PART_CAP, "LRG_COOLING_PART_CAP", "cap" },
			{ LRG_COOLING_PART_GASKET, "LRG_COOLING_PART_GASKET", "gasket" },
			{ LRG_COOLING_PART_BLOCK, "LRG_COOLING_PART_BLOCK", "block" },
			{ LRG_COOLING_PART_LAST, "LRG_COOLING_PART_LAST", "last" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCoolingPart", values));
	}
	return type;
}

/* ==========================================================================
 * Coolant
 * ========================================================================== */

/* By volume, from ASHRAE as the Engineering ToolBox prints it; between them a line. */
static gdouble
look_up (const gdouble *is,
         gdouble        share)
{
	const gdouble tenth = CLAMP (share, 0.0, 1.0) * 10.0;
	const guint   i = MIN ((guint) tenth, 9);

	return is[i] + (is[i + 1] - is[i]) * (tenth - i);
}

gdouble
lrg_cooling_get_freezing_point (gdouble antifreeze)
{
	/* what is not printed for 70 % lies between its neighbours */
	static const gdouble freezes[] = { 0.0, -3.4, -7.9, -13.7, -23.5, -36.8, -52.8, -49.4, -46.0, -30.0, -12.8 };

	return isfinite (antifreeze) ? look_up (freezes, antifreeze) : 0.0;
}

/* K that it boils above water */
static gdouble
get_rise (gdouble antifreeze)
{
	static const gdouble boils[] = { 0.0, 1.1, 2.2, 4.4, 4.4, 7.2, 11.1, 18.0, 27.0, 42.0, 97.0 };

	return look_up (boils, antifreeze);
}

/* Water by Antoine's law, with the numbers of LrgVolatility: within 1.4 % of the steam
 * tables from 0 to 200 °C. */
#define ANTOINE_A 23.212851  /* 10.0813 ln 10 */
#define ANTOINE_B 3833.2055  /* 1664.740 ln 10 */
#define ANTOINE_C 45.1342

gdouble
lrg_cooling_get_boiling_point (gdouble antifreeze,
                               gdouble pressure)
{
	if (!isfinite (antifreeze))
		antifreeze = 0.0;
	pressure = isfinite (pressure) ? CLAMP (pressure, 1e3, 1e7) : AIR;
	return ANTOINE_C + ANTOINE_B / (ANTOINE_A - lrg_det_log (pressure)) - KELVIN + get_rise (antifreeze);
}

/* kPa of the vapour above it */
static gdouble
get_vapour (gdouble rise,
            gdouble temperature)
{
	const gdouble kelvin = CLAMP (temperature - rise + KELVIN, 200.0, 600.0);

	return 1e-3 * lrg_det_exp (ANTOINE_A - ANTOINE_B / (kelvin - ANTOINE_C));
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

static const gchar *
find_wrong (const LrgCoolingSpec *spec)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
	{
		const gdouble value = G_STRUCT_MEMBER (gdouble, spec, fields[i].offset);

		if (!(value >= fields[i].least && value <= fields[i].most))
			return fields[i].name;
	}
	if ((guint) spec->fan > LRG_COOLING_FAN_NONE)
		return "fan";
	if (!(spec->full_open >= spec->opens + 1.0))
		return "full_open";
	if (!(spec->fan_off <= spec->fan_on))
		return "fan_off";
	if (!(spec->block_limit >= spec->gasket_limit + 1.0))
		return "block_limit";
	if (!(spec->tank <= 0.9 * spec->volume))
		return "tank";
	return NULL;
}

gboolean
lrg_cooling_spec_check (const LrgCoolingSpec  *spec,
                        GError               **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong != NULL)
		g_set_error (error, LRG_COOLING_ERROR, LRG_COOLING_ERROR_VALUE, "There is no cooling with such a %s", wrong);
	return wrong == NULL;
}

/* W into its coolant at its most power. */
static gdouble
find_most_heat (const LrgCombustionSpec *engine)
{
	const gdouble by_pressure = engine->displacement / (4.0 * G_PI);
	gdouble       most = 1e3, heat = 1e3;
	guint         i;

	for (i = 0; i < engine->n_points; i++)
	{
		const gdouble speed = engine->curve_rpm[i] * 2.0 * G_PI / 60.0;
		const gdouble thousands = engine->curve_rpm[i] / 1000.0;
		const gdouble power = engine->curve_torque[i] * speed;
		const gdouble rubs = by_pressure * (engine->friction + thousands * (engine->friction_1 + thousands * engine->friction_2)) * speed;
		/* g/kWh are 1/3.6e9 kg/J */
		const gdouble fuel = power * engine->best_consumption * (1.0 + engine->load_rise) / 3.6e9 * engine->heating_value * 1e6;

		if (power <= most)
			continue;
		most = power;
		heat = engine->coolant_share * MAX (fuel - power - rubs, 0.0) + rubs;
	}
	return heat;
}

void
lrg_cooling_spec_init (LrgCoolingSpec          *spec,
                       const LrgCombustionSpec *engine)
{
	LrgCombustionSpec usual;
	gdouble           heat;
	gboolean          truck;

	g_return_if_fail (spec != NULL);

	if (engine == NULL)
	{
		lrg_combustion_spec_init (&usual, LRG_COMBUSTION_KIND_PETROL);
		engine = &usual;
	}
	memset (spec, 0, sizeof *spec);
	heat = find_most_heat (engine);
	truck = engine->displacement > 6.0 && engine->kind == LRG_COMBUSTION_KIND_DIESEL;
	/* 2.0 l: 75 kg of its 120 take part, at some 600 J/(kg K); 12 l: 400 kg.  A guess */
	spec->block_heat = 25e3 * lrg_det_pow (engine->displacement, 0.85);
	spec->volume = CLAMP (3.25 * engine->displacement, 0.5, 500.0);
	spec->radiator_share = 0.4;
	spec->tank = 0.12 * spec->volume;
	spec->antifreeze = 0.5;
	/* 14 K from its way in to its way out with all power */
	spec->pump_flow = MIN (heat / (3700.0 * 14.0), 200.0);
	spec->full_rpm = engine->limit_rpm;
	spec->opens = truck ? 82.0 : 87.0;
	spec->full_open = truck ? 95.0 : 100.0;
	spec->radiator_area = heat / (truck ? 280e3 : 420e3);
	spec->radiator_conductance = heat / 60.0;
	/* the grille, the condenser and the engine behind it leave about a fifth of the speed */
	spec->ram = 0.2;
	spec->fan = truck ? LRG_COOLING_FAN_BELT : LRG_COOLING_FAN_ELECTRIC;
	spec->fan_speed = truck ? 9.0 : 3.0;
	spec->fan_on = truck ? 95.0 : 98.0;
	spec->fan_off = truck ? 90.0 : 93.0;
	spec->cap_pressure = 110.0;
	spec->block_conductance = heat / 30.0;
	/* a hot engine under a bonnet takes some hours to get cold */
	spec->loss = 4.0 * lrg_det_pow (engine->displacement, 0.67);
	spec->hot = 112.0;
	spec->gasket_limit = 150.0;
	spec->block_limit = 220.0;
	spec->diesel = engine->kind == LRG_COMBUSTION_KIND_DIESEL;
	spec->radiator_place[0] = 1.9;
	spec->radiator_place[1] = 0.3;
	spec->engine_place[0] = 1.4;
	spec->engine_place[1] = 0.6;
}

void
lrg_cooling_spec_init_electric (LrgCoolingSpec *spec,
                                gdouble         watts,
                                gdouble         battery)
{
	g_return_if_fail (spec != NULL);

	watts = isfinite (watts) ? CLAMP (watts, 1e3, 1e7) : 1e5;
	battery = isfinite (battery) ? CLAMP (battery, 0.0, 1e5) : 0.0;
	memset (spec, 0, sizeof *spec);
	/* a motor has some 3 kW for each kg; cells take about 1000 J/(kg K) */
	spec->block_heat = watts / 3000.0 * 450.0 + battery * 1000.0;
	spec->volume = CLAMP (4.0 + battery * 0.015, 0.5, 500.0);
	spec->radiator_share = 0.3;
	spec->tank = 0.12 * spec->volume;
	spec->antifreeze = 0.5;
	spec->pump_flow = 0.3 * watts / 1.5e5 + 0.05;
	spec->full_rpm = 1e4;
	spec->electric_pump = TRUE;
	spec->opens = 20.0;
	spec->full_open = 28.0;
	spec->radiator_area = 0.25 * sqrt (watts / 1.5e5);
	/* 6 % of its power are heat, for 15 K */
	spec->radiator_conductance = 0.06 * watts / 15.0;
	spec->ram = 0.2;
	spec->fan = LRG_COOLING_FAN_ELECTRIC;
	spec->fan_speed = 3.0;
	spec->fan_on = 42.0;
	spec->fan_off = 36.0;
	spec->cap_pressure = 40.0;
	spec->block_conductance = spec->radiator_conductance * 4.0;
	spec->loss = 8.0;
	spec->hot = 65.0;
	spec->gasket_limit = 70.0;
	spec->block_limit = 110.0;
	spec->electric = TRUE;
	spec->radiator_place[0] = 1.9;
	spec->radiator_place[1] = 0.3;
	spec->engine_place[0] = 1.4;
	spec->engine_place[1] = 0.5;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_cooling_class_init (LrgCoolingClass *klass)
{
	(void) klass;
}

static void
lrg_cooling_init (LrgCooling *self)
{
	guint i;

	for (i = 0; i < PARTS; i++)
		self->now.condition[i] = 1.0;
}

/* l of air above it when it has swollen as warm as this */
static gdouble
get_room (LrgCooling *self,
          gdouble     temperature)
{
	const Now    *now = &self->now;
	const gdouble litres = now->water + now->glycol;

	/* a tank that is full has as much air as coolant, and a third more in its neck; a guess */
	return MAX (0.05 * self->spec.volume + self->spec.tank + self->spec.volume - litres * (1.0 + SWELLS * (temperature - 20.0)), 0.02 * self->spec.volume);
}

static gdouble
get_share (const Now *now)
{
	const gdouble litres = now->water + now->glycol;

	return litres > 1e-9 ? now->glycol / litres : 0.0;
}

/* What it says while nothing has been worked out yet. */
static void
rest (LrgCooling *self)
{
	const Now *now = &self->now;

	memset (&self->last, 0, sizeof self->last);
	self->last.coolant = now->coolant;
	self->last.block = now->block;
	self->last.radiator = now->radiator;
	self->last.thermostat = now->thermostat;
	self->last.level = (now->water + now->glycol) / self->spec.volume;
	self->last.boiling_point = lrg_cooling_get_boiling_point (get_share (now), AIR + 1e3 * self->spec.cap_pressure);
	self->last.warmth = 1.0;
	self->last.strength = 1.0;
}

LrgCooling *
lrg_cooling_new (const LrgCoolingSpec  *spec,
                 gdouble                temperature,
                 GError               **error)
{
	LrgCooling *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_cooling_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_COOLING, NULL);
	self->spec = *spec;
	self->spec.diesel = spec->diesel != FALSE;
	self->spec.electric = spec->electric != FALSE;
	self->spec.electric_pump = spec->electric_pump != FALSE;
	self->now.glycol = spec->antifreeze * spec->volume;
	self->now.water = spec->volume - self->now.glycol;
	lrg_cooling_set_temperature (self, temperature);
	return self;
}

void
lrg_cooling_get_spec (LrgCooling     *self,
                      LrgCoolingSpec *out)
{
	g_return_if_fail (LRG_IS_COOLING (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

void
lrg_cooling_set_temperature (LrgCooling *self,
                             gdouble     temperature)
{
	Now *now;

	g_return_if_fail (LRG_IS_COOLING (self));

	now = &self->now;
	temperature = isfinite (temperature) ? CLAMP (temperature, -60.0, 150.0) : 20.0;
	now->block = now->coolant = now->radiator = temperature;
	if (!now->stuck)
		now->thermostat = CLAMP ((temperature - self->spec.opens) / (self->spec.full_open - self->spec.opens), 0.0, 1.0);
	/* as much air as there was when the cap was put on, at 20 °C */
	now->air = 1e-3 * AIR * get_room (self, 20.0) / (20.0 + KELVIN);
	rest (self);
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

/* m2 of the hole that a part has by its condition and by what was said */
static gdouble
get_hole (const Now *now,
          guint      which)
{
	const gdouble condition = now->condition[which == 0 ? LRG_COOLING_PART_RADIATOR : LRG_COOLING_PART_HOSE];

	return now->holes[which] + HOLE * CLAMP (1.0 - 2.0 * condition, 0.0, 1.0);
}

/* W/K from the coolant that leaves the radiator to the air */
static gdouble
work_radiator (const LrgCoolingSpec *spec,
               gdouble               wet,
               gdouble               flows,     /* W/K that the coolant carries */
               gdouble               full,      /* and at the full flow */
               gdouble               air_speed, /* through it */
               gdouble               density)
{
	const gdouble air = density * 1006.0 * spec->radiator_area * air_speed;
	gdouble       both, least, ratio, units, effect, takes;

	if (!(spec->radiator_conductance * wet > 0.0 && air > 1e-6))
		return 0.0;
	/* what stands in the tubes gives off heat as well, though slowly */
	both = 1.0 / (AIR_SIDE / lrg_det_pow (air_speed / 5.0, AIR_POWER) + (1.0 - AIR_SIDE) / lrg_det_pow (CLAMP (flows / MAX (full, 1e-9), 0.02, 2.0), WATER_POWER));
	both *= spec->radiator_conductance * wet;
	if (flows < 0.02 * air)
		return air * (1.0 - lrg_det_exp (-both / air));
	/* crossflow, both unmixed: Incropera and DeWitt, equation 11.32 */
	least = MIN (air, flows);
	ratio = least / MAX (air, flows);
	units = MAX (both / least, 1e-9);
	effect = 1.0 - lrg_det_exp (lrg_det_pow (units, 0.22) / ratio * (lrg_det_exp (-ratio * lrg_det_pow (units, 0.78)) - 1.0));
	takes = effect * least;
	/* seen from the end where it leaves: that is what one mass can be */
	return MIN (takes / MAX (1.0 - takes / flows, 0.02), 4.0 * both);
}

/* How strong the cold leaves an engine: less torque, more friction, later to catch.  Torque
 * and friction of cold engines are given as 1.2 to 1.5 times the friction at 20 °C and 2 to
 * 2.5 times at -20 °C; with what LRG_COMBUSTION_FACTOR_COLD does it is that.  The numbers
 * of the diesel are guesses. */
static gdouble
get_warmth (const LrgCoolingSpec *spec,
            gdouble               block,
            gdouble               outside)
{
	static const gdouble at[] = { -30.0, -10.0, 20.0, 60.0 };
	static const gdouble petrol[] = { 0.45, 0.65, 0.85, 1.0 };
	static const gdouble diesel[] = { 0.15, 0.45, 0.78, 1.0 };
	const gdouble       *is = spec->diesel ? diesel : petrol;
	gdouble              value;
	guint                i;

	if (spec->electric || block >= 60.0)
		return 1.0;
	if (block <= at[0])
		value = is[0];
	else
	{
		for (i = 1; block > at[i]; i++)
			;
		value = is[i - 1] + (is[i] - is[i - 1]) * (block - at[i - 1]) / (at[i] - at[i - 1]);
	}
	/* wax blocks the filter: winter diesel passes one down to -20 °C (EN 590, class F).  What
	 * an engine that is warm sends back to the tank keeps it flowing */
	if (spec->diesel && block < 30.0)
		value *= CLAMP ((outside + 32.0) / 10.0, 0.0, 1.0);
	return value;
}

static gdouble
suffer (gdouble condition,
        gdouble temperature,
        gdouble limit,
        gdouble seconds)
{
	return temperature > limit ? MAX (condition - (temperature - limit) / 40.0 * seconds / SUFFERS, 0.0) : condition;
}

void
lrg_cooling_step (LrgCooling            *self,
                  const LrgCoolingInput *in,
                  gdouble                seconds,
                  LrgCoolingOutput      *out)
{
	const LrgCoolingSpec *spec;
	Now                  *now;
	LrgCoolingOutput      is;
	gdouble               heat, rpm, belt, power, air_speed, outside, pressure, heater;
	gdouble               share, rise, litres, mass, by_kelvin, level, wet, turns, freezes;
	gdouble               full, flows, through, gives, leaves, loses, blows;
	gdouble               block_heat, coolant_heat, radiator_heat;
	gboolean              coolant_ice, radiator_ice;
	guint                 i;

	g_return_if_fail (LRG_IS_COOLING (self));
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
	heat = tame (in->heat, 0.0, 1e9);
	rpm = tame (in->rpm, 0.0, 1e5);
	belt = tame (in->belt, 0.0, 1.0);
	power = tame (in->fan_power, 0.0, 1.5);
	air_speed = fabs (tame (in->air_speed, -300.0, 300.0));
	outside = tame (in->outside, -90.0, 90.0);
	pressure = in->pressure > 0.0 ? 1e-3 * tame (in->pressure, 1e4, 1e6) : 1e-3 * AIR;
	heater = tame (in->heater, 0.0, 1e6);
	memset (&is, 0, sizeof is);

	/* what there is of it */
	share = get_share (now);
	rise = get_rise (share);
	litres = now->water + now->glycol;
	level = litres / spec->volume;
	mass = now->water + GLYCOL * now->glycol;
	/* 4190 J/(kg K) of water, 3700 of one half at 80 °C */
	by_kelvin = 4190.0 - 980.0 * share;
	/* below the tank the pump draws more and more air, and a third further down only that; a
	 * guess */
	wet = CLAMP (1.0 - (1.0 - spec->tank / spec->volume - level) / 0.35, 0.0, 1.0);
	freezes = lrg_cooling_get_freezing_point (share);
	coolant_ice = litres > 0.0 && now->coolant < freezes;
	radiator_ice = litres > 0.0 && now->radiator < freezes;

	/* pump and thermostat */
	turns = spec->electric_pump ? (in->running || now->coolant > spec->fan_off ? 1.0 : 0.0) : MIN (rpm / spec->full_rpm * belt, 1.2);
	is.flow = coolant_ice ? 0.0 : spec->pump_flow * turns * now->condition[LRG_COOLING_PART_PUMP] * wet;
	if (!now->stuck)
	{
		const gdouble wants = CLAMP ((now->coolant - spec->opens) / (spec->full_open - spec->opens), 0.0, 1.0);

		now->thermostat += (wants - now->thermostat) * seconds / (WAX + seconds);
	}
	full = spec->pump_flow * by_kelvin;
	flows = radiator_ice ? 0.0 : is.flow * by_kelvin * (PASSES + (1.0 - PASSES) * now->thermostat);

	/* the fan and the air that the car drives into */
	if (now->coolant >= spec->fan_on)
		now->fans = TRUE;
	else if (now->coolant <= spec->fan_off)
		now->fans = FALSE;
	is.fan_wanted = spec->fan == LRG_COOLING_FAN_ELECTRIC && now->fans;
	if (spec->fan == LRG_COOLING_FAN_ELECTRIC)
		is.fan = now->fans ? power : 0.0;
	else if (spec->fan == LRG_COOLING_FAN_BELT)
		/* its coupling always drags it along a little */
		is.fan = MIN (rpm / spec->full_rpm * belt, 1.2) * (0.2 + 0.8 * CLAMP ((now->coolant - spec->fan_off) / MAX (spec->fan_on - spec->fan_off, 1.0), 0.0, 1.0));
	is.fan *= now->condition[LRG_COOLING_PART_FAN];
	/* a fan in the wind of the drive adds less and less; warm air rises by itself, but
	 * most of that under a bonnet goes round and comes back; a guess */
	blows = sqrt (lrg_det_square (spec->ram * air_speed) + lrg_det_square (spec->fan_speed * is.fan) + 0.03 * 0.03);
	gives = work_radiator (spec, wet, flows, full, blows, pressure * 1e3 / (287.05 * (outside + KELVIN)));

	/* three masses; what is left of hoses and metal conducts a little */
	through = spec->block_conductance * CLAMP (level / 0.5, 0.0, 1.0) * (0.08 + 0.92 * lrg_det_pow (CLAMP (is.flow / MAX (spec->pump_flow, 1e-9), 1e-6, 1.2), WATER_POWER)) + 1.0;
	leaves = flows + 5.0;
	loses = spec->loss * (1.0 + 0.15 * air_speed);
	block_heat = spec->block_heat / seconds;
	coolant_heat = MAX (mass * (1.0 - spec->radiator_share), 0.05 * spec->volume) * by_kelvin / seconds;
	radiator_heat = MAX (mass * spec->radiator_share, 0.05 * spec->volume) * by_kelvin / seconds;
	is.heater = now->coolant > outside + 1.0 ? MIN (heater, 0.25 * spec->block_conductance * wet * (now->coolant - outside)) : 0.0;
	{
		/* the first and the third line put into the second */
		const gdouble a = block_heat + through + loses;
		const gdouble c = radiator_heat + leaves + gives;
		const gdouble ra = block_heat * now->block + heat + loses * outside;
		const gdouble rc = radiator_heat * now->radiator + gives * outside;
		const gdouble b = coolant_heat + through + leaves - through * through / a - leaves * leaves / c;
		const gdouble rb = coolant_heat * now->coolant - is.heater + through * ra / a + leaves * rc / c;

		now->coolant = CLAMP (rb / b, -100.0, 1500.0);
		now->block = CLAMP ((ra + through * now->coolant) / a, -100.0, 1500.0);
		now->radiator = CLAMP ((rc + leaves * now->coolant) / c, -100.0, 1500.0);
	}
	is.radiator_heat = gives * (now->radiator - outside);

	/* the cap, and boiling */
	{
		const gdouble holds = pressure + spec->cap_pressure * now->condition[LRG_COOLING_PART_CAP];
		const gdouble boils = lrg_cooling_get_boiling_point (share, 1e3 * holds);
		gdouble       room, vapour, gas;

		is.boiling_point = boils;
		if (now->coolant > boils && now->water > 0.0)
		{
			const gdouble steam = MIN ((now->coolant - boils) * coolant_heat * seconds / LATENT, now->water);
			const gdouble left = MAX (litres - steam, 1e-9);
			const gdouble thrown = MIN (THROWN * steam, left) / left;

			is.boils = TRUE;
			is.steam = steam / seconds;
			now->coolant -= steam * LATENT / (coolant_heat * seconds);
			now->water = (now->water - steam) * (1.0 - thrown);
			now->glycol *= 1.0 - thrown;
		}
		room = get_room (self, now->coolant);
		vapour = litres > 0.0 ? get_vapour (rise, now->coolant) : 0.0;
		gas = now->air * (now->coolant + KELVIN) / room;
		if (gas + vapour > holds)
			gas = MAX (holds - vapour, 0.0);
		else if (gas + vapour < pressure - 3.0)
			gas = pressure - 3.0 - vapour;
		now->air = gas * room / (now->coolant + KELVIN);
		is.pressure = MIN (gas + vapour, holds) - pressure;
	}

	/* what runs out: by its pressure and its own height, through a hole with a sharp edge */
	for (i = 0; i < 2; i++)
	{
		const gdouble hole = get_hole (now, i);
		const gdouble here = now->water + now->glycol;
		/* a hose at the engine is above what is lowest */
		const gdouble deep = here / spec->volume - (i == 0 ? 0.02 : 0.35);
		const gdouble push = 2e3 * MAX (is.pressure, 0.0) / 1050.0 + 2.0 * 9.81 * 0.4 * MAX (deep, 0.0);
		gdouble       runs;

		if (!(hole > 0.0 && deep > 0.0) || (i == 0 ? radiator_ice : coolant_ice))
			continue;
		runs = MIN (0.6 * hole * sqrt (push) * 1e3 * CLAMP (deep / 0.05, 0.0, 1.0), here / seconds);
		is.leaks += runs;
		now->water *= 1.0 - runs * seconds / here;
		now->glycol *= 1.0 - runs * seconds / here;
	}
	if (!spec->electric && in->running && now->condition[LRG_COOLING_PART_GASKET] < 0.5)
	{
		const gdouble here = now->water + now->glycol;

		if (here > 1e-6)
		{
			is.burns = MIN (BURNS * (1.0 - 2.0 * now->condition[LRG_COOLING_PART_GASKET]) * wet, here / seconds);
			now->water *= 1.0 - is.burns * seconds / here;
			now->glycol *= 1.0 - is.burns * seconds / here;
		}
	}

	/* what breaks */
	if (!spec->electric)
	{
		now->condition[LRG_COOLING_PART_GASKET] = suffer (now->condition[LRG_COOLING_PART_GASKET], now->block, spec->gasket_limit, seconds);
		now->condition[LRG_COOLING_PART_BLOCK] = suffer (now->condition[LRG_COOLING_PART_BLOCK], now->block, spec->block_limit, seconds);
	}
	if (share < SLUSH && litres > 0.0)
	{
		/* ice takes a twelfth more room: a minute at 5 K below where it is hard breaks things */
		const gdouble hard = lrg_cooling_get_freezing_point (share / SLUSH_SHARE) - 1.0;

		now->condition[LRG_COOLING_PART_RADIATOR] = MAX (now->condition[LRG_COOLING_PART_RADIATOR] - MAX (hard - now->radiator, 0.0) / 5.0 * seconds / 60.0, 0.0);
		now->condition[LRG_COOLING_PART_HOSE] = MAX (now->condition[LRG_COOLING_PART_HOSE] - MAX (hard - now->coolant, 0.0) / 5.0 * seconds / 60.0, 0.0);
	}

	is.coolant = now->coolant;
	is.block = now->block;
	is.radiator = now->radiator;
	is.thermostat = now->thermostat;
	is.level = (now->water + now->glycol) / spec->volume;
	is.frozen = coolant_ice;
	is.warmth = get_warmth (spec, now->block, outside);
	is.seized = !spec->electric && now->condition[LRG_COOLING_PART_BLOCK] <= 0.0;
	if (spec->electric)
		is.strength = CLAMP ((spec->block_limit - now->block) / (spec->block_limit - spec->gasket_limit), 0.0, 1.0);
	else
	{
		/* hot metal warms and thins what is sucked in, and the spark comes later so that it does
		 * not knock; how much is a guess */
		is.strength = 1.0 - 0.6 * CLAMP ((now->block - spec->gasket_limit + 10.0) / (spec->block_limit - spec->gasket_limit + 10.0), 0.0, 1.0);
		is.strength *= 1.0 - 0.4 * CLAMP (1.0 - 2.0 * now->condition[LRG_COOLING_PART_GASKET], 0.0, 1.0);
		if (is.seized)
			is.strength = 0.0;
	}
	is.warns = now->coolant > spec->hot || is.level < 1.0 - spec->tank / spec->volume - 0.05;
	self->last = is;
	if (out != NULL)
		*out = is;
}

void
lrg_cooling_read (LrgCooling       *self,
                  LrgCoolingOutput *out)
{
	g_return_if_fail (LRG_IS_COOLING (self));
	g_return_if_fail (out != NULL);

	*out = self->last;
}

/* ==========================================================================
 * Hands on it
 * ========================================================================== */

gdouble
lrg_cooling_fill (LrgCooling *self,
                  gdouble     litres,
                  gdouble     antifreeze,
                  gdouble     temperature)
{
	Now    *now;
	gdouble here, warm, comes;

	g_return_val_if_fail (LRG_IS_COOLING (self), 0.0);

	now = &self->now;
	here = now->water + now->glycol;
	antifreeze = tame (antifreeze, 0.0, 1.0);
	litres = tame (litres, -here, MAX (self->spec.volume - here, 0.0));
	if (litres <= 0.0)
	{
		const gdouble left = here > 0.0 ? 1.0 + litres / here : 0.0;

		now->water *= left;
		now->glycol *= left;
	}
	else
	{
		now->glycol += antifreeze * litres;
		now->water += (1.0 - antifreeze) * litres;
		/* it goes into the engine; the metal is warmed or cooled by the next steps */
		warm = MAX (here * (1.0 - self->spec.radiator_share), 0.05 * self->spec.volume);
		comes = litres;
		now->coolant = (now->coolant * warm + CLAMP (isfinite (temperature) ? temperature : 20.0, -60.0, 100.0) * comes) / (warm + comes);
	}
	self->last.level = (now->water + now->glycol) / self->spec.volume;
	self->last.coolant = now->coolant;
	return litres;
}

gdouble
lrg_cooling_get_antifreeze (LrgCooling *self)
{
	g_return_val_if_fail (LRG_IS_COOLING (self), 0.0);

	return get_share (&self->now);
}

gboolean
lrg_cooling_set_leak (LrgCooling     *self,
                      LrgCoolingPart  part,
                      gdouble         area)
{
	g_return_val_if_fail (LRG_IS_COOLING (self), FALSE);

	if (part != LRG_COOLING_PART_RADIATOR && part != LRG_COOLING_PART_HOSE)
		return FALSE;
	self->now.holes[part == LRG_COOLING_PART_RADIATOR ? 0 : 1] = tame (area, 0.0, 1e-2);
	return TRUE;
}

guint
lrg_cooling_get_leaks (LrgCooling *self,
                       LrgCarLeak *out,
                       guint       most)
{
	gdouble holes[2], all;
	guint   i, n = 0;

	g_return_val_if_fail (LRG_IS_COOLING (self), 0);
	g_return_val_if_fail (out != NULL || most == 0, 0);

	holes[0] = get_hole (&self->now, 0);
	/* what is above the level does not run */
	holes[1] = self->last.level > 0.35 ? get_hole (&self->now, 1) : 0.0;
	all = holes[0] + holes[1];
	if (!(self->last.leaks > 0.0 && all > 0.0))
		return 0;
	for (i = 0; i < 2 && n < most; i++)
		if (holes[i] > 0.0)
		{
			out[n].name = i == 0 ? "cooling/radiator" : "cooling/hose";
			out[n].liquid = "coolant";
			memcpy (out[n].place, i == 0 ? self->spec.radiator_place : self->spec.engine_place, sizeof out[n].place);
			out[n++].rate = self->last.leaks * holes[i] / all;
		}
	return n;
}

void
lrg_cooling_set_stuck (LrgCooling *self,
                       gdouble     opening)
{
	g_return_if_fail (LRG_IS_COOLING (self));

	self->now.stuck = TRUE;
	self->now.thermostat = tame (opening, 0.0, 1.0);
	self->now.condition[LRG_COOLING_PART_THERMOSTAT] = 0.0;
}

void
lrg_cooling_set_condition (LrgCooling     *self,
                           LrgCoolingPart  part,
                           gdouble         condition)
{
	g_return_if_fail (LRG_IS_COOLING (self));
	g_return_if_fail ((guint) part < PARTS);

	self->now.condition[part] = tame (condition, 0.0, 1.0);
	if (part == LRG_COOLING_PART_THERMOSTAT)
		self->now.stuck = self->now.condition[part] <= 0.0;
}

gdouble
lrg_cooling_get_condition (LrgCooling     *self,
                           LrgCoolingPart  part)
{
	g_return_val_if_fail (LRG_IS_COOLING (self), 0.0);
	g_return_val_if_fail ((guint) part < PARTS, 0.0);

	return self->now.condition[part];
}

void
lrg_cooling_repair (LrgCooling     *self,
                    LrgCoolingPart  part)
{
	guint i;

	g_return_if_fail (LRG_IS_COOLING (self));
	g_return_if_fail ((guint) part <= PARTS);

	for (i = 0; i < PARTS; i++)
	{
		if (part != LRG_COOLING_PART_LAST && i != (guint) part)
			continue;
		self->now.condition[i] = 1.0;
		if (i == LRG_COOLING_PART_RADIATOR)
			self->now.holes[0] = 0.0;
		else if (i == LRG_COOLING_PART_HOSE)
			self->now.holes[1] = 0.0;
		else if (i == LRG_COOLING_PART_THERMOSTAT)
			self->now.stuck = FALSE;
	}
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_cooling_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "cooling";
}

#define NUMBERS (9 + LRG_COOLING_PART_LAST)
#define READINGS 16

/* What changes, in one order for writing and reading. */
static guint
list_now (Now      *now,
          gdouble **out)
{
	guint n = 0, i;

	out[n++] = &now->block;
	out[n++] = &now->coolant;
	out[n++] = &now->radiator;
	out[n++] = &now->water;
	out[n++] = &now->glycol;
	out[n++] = &now->air;
	out[n++] = &now->thermostat;
	out[n++] = &now->holes[0];
	out[n++] = &now->holes[1];
	for (i = 0; i < PARTS; i++)
		out[n++] = &now->condition[i];
	return n;
}

static guint
list_last (LrgCoolingOutput *is,
           gdouble         **out)
{
	guint n = 0;

	out[n++] = &is->coolant;
	out[n++] = &is->block;
	out[n++] = &is->radiator;
	out[n++] = &is->thermostat;
	out[n++] = &is->flow;
	out[n++] = &is->fan;
	out[n++] = &is->radiator_heat;
	out[n++] = &is->level;
	out[n++] = &is->pressure;
	out[n++] = &is->boiling_point;
	out[n++] = &is->steam;
	out[n++] = &is->leaks;
	out[n++] = &is->burns;
	out[n++] = &is->heater;
	out[n++] = &is->warmth;
	out[n++] = &is->strength;
	return n;
}

static void
lrg_cooling_save_state (LrgSimStateful *stateful,
                        LrgStateBuffer *buffer)
{
	LrgCooling             *self = LRG_COOLING (stateful);
	const LrgCoolingSpec   *spec = &self->spec;
	const LrgCoolingOutput *last = &self->last;
	gdouble                *numbers[NUMBERS], *readings[READINGS];
	guint                   i, n;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (guint32) spec->fan | (spec->electric_pump ? 4u : 0u) | (spec->diesel ? 8u : 0u) | (spec->electric ? 16u : 0u) |
	                               (self->now.fans ? 32u : 0u) | (self->now.stuck ? 64u : 0u) | (last->fan_wanted ? 128u : 0u) | (last->boils ? 256u : 0u) |
	                               (last->frozen ? 512u : 0u) | (last->seized ? 1024u : 0u) | (last->warns ? 2048u : 0u));
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		lrg_state_buffer_write_double (buffer, G_STRUCT_MEMBER (gdouble, spec, fields[i].offset));
	n = list_now (&self->now, numbers);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	n = list_last (&self->last, readings);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *readings[i]);
}

static gboolean
is_sane (const LrgCoolingSpec   *spec,
         const Now              *now,
         const LrgCoolingOutput *last)
{
	guint i;

	if (find_wrong (spec) != NULL)
		return FALSE;
	if (!(fabs (now->block) <= 1500.0 && fabs (now->coolant) <= 1500.0 && fabs (now->radiator) <= 1500.0 && now->block >= -100.0 && now->coolant >= -100.0 &&
	      now->radiator >= -100.0 && now->water >= 0.0 && now->glycol >= 0.0 && now->water + now->glycol <= 1.001 * spec->volume && now->air >= 0.0 && now->air <= 1e6 &&
	      now->thermostat >= 0.0 && now->thermostat <= 1.0))
		return FALSE;
	for (i = 0; i < 2; i++)
		if (!(now->holes[i] >= 0.0 && now->holes[i] <= 1e-2))
			return FALSE;
	for (i = 0; i < PARTS; i++)
		if (!(now->condition[i] >= 0.0 && now->condition[i] <= 1.0))
			return FALSE;
	return last->warmth >= 0.0 && last->warmth <= 1.0 && last->strength >= 0.0 && last->strength <= 1.0 && fabs (last->coolant) <= 1500.0 &&
	       last->level >= 0.0 && last->level <= 1.01 && last->leaks >= 0.0 && last->steam >= 0.0 && last->burns >= 0.0 && last->fan >= 0.0 && last->fan <= 2.0;
}

static gboolean
lrg_cooling_load_state (LrgSimStateful  *stateful,
                        LrgStateBuffer  *buffer,
                        GError         **error)
{
	LrgCooling      *self = LRG_COOLING (stateful);
	const guint32    version = lrg_state_buffer_read_uint32 (buffer);
	const guint32    bits = lrg_state_buffer_read_uint32 (buffer);
	LrgCoolingSpec   spec;
	LrgCoolingOutput last;
	Now              now;
	gdouble         *numbers[NUMBERS], *readings[READINGS];
	gboolean         sane = TRUE;
	guint            i, n;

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
		sane = sane && fabs (*readings[i]) <= 1e12;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	spec.fan = (LrgCoolingFan) (bits & 3u);
	spec.electric_pump = (bits & 4u) != 0;
	spec.diesel = (bits & 8u) != 0;
	spec.electric = (bits & 16u) != 0;
	now.fans = (bits & 32u) != 0;
	now.stuck = (bits & 64u) != 0;
	last.fan_wanted = (bits & 128u) != 0;
	last.boils = (bits & 256u) != 0;
	last.frozen = (bits & 512u) != 0;
	last.seized = (bits & 1024u) != 0;
	last.warns = (bits & 2048u) != 0;
	if (version != STATE_VERSION || !sane || bits >= 4096u || !is_sane (&spec, &now, &last))
	{
		g_set_error (error, LRG_COOLING_ERROR, LRG_COOLING_ERROR_STATE, "The state of a cooling is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->now = now;
	self->last = last;
	return TRUE;
}

static void
lrg_cooling_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_cooling_get_state_id;
	iface->save_state = lrg_cooling_save_state;
	iface->load_state = lrg_cooling_load_state;
}
