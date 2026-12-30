/* lrg-car-wear.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarWear: what rubs loses by the work it does (Archard), what turns by its turns.  Each
 * part has how much of either it lasts, and how much of it is left, 1 to 0.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-car-wear.h"

#define STATE_VERSION 1u
/* those that are there once: pads and discs come after them, by axle */
#define SINGLE        ((guint) LRG_CAR_WEAR_PART_PADS)
#define PARTS         (LRG_CAR_WEAR_PART_PADS + 2 * LRG_CAR_WEAR_AXLES)
#define MOST_STEP     0.25

/* rpm above which water that cannot be pressed bends a rod: at idle it only stops; a guess */
#define BENDS         1500.0
/* s that an engine under water takes to fill when it stands, that a starter takes to pump it
 * out again, and that it takes to dry by itself; guesses */
#define SEEPS         60.0
#define PUMPS         15.0
#define DRIES         3600.0
/* share of water in it above which it does not start */
#define DROWNED       0.1
/* °C from which on the lining of a clutch gives way, and where little is left: organic ones are
 * printed with 250 to 300 */
#define CLUTCH_HOT    250.0
#define CLUTCH_BURNT  450.0
/* s in which a clutch loses two thirds of its warmth; a guess */
#define CLUTCH_COOLS  240.0
/* °C from which on pads wear faster */
#define PADS_HOT      300.0
/* m2 of a hole at condition 0, m of fuel above it when full */
#define HOLE          20e-6
#define DEEP          0.20

typedef struct
{
	gsize        offset;
	gdouble      least;
	gdouble      most;
	const gchar *name;
} Field;

#define FIELD(name, least, most) { G_STRUCT_OFFSET (LrgCarWearSpec, name), least, most, #name }

static const Field fields[] = {
	FIELD (speed, 0.0, 1e6),
	FIELD (engine, 1e3, 1e15),
	FIELD (plugs, 1e3, 1e15),
	FIELD (belt, 1e3, 1e15),
	FIELD (clutch, 1e3, 1e15),
	FIELD (clutch_heat, 1.0, 1e7),
	FIELD (pads, 1e3, 1e15),
	FIELD (discs, 1e3, 1e15),
	FIELD (tank, 0.0, 1e5),
	FIELD (intake, -10.0, 100.0),
	FIELD (intake_along, -100.0, 100.0),
	{ G_STRUCT_OFFSET (LrgCarWearSpec, tank_place[0]), -100.0, 100.0, "tank_place" },
	{ G_STRUCT_OFFSET (LrgCarWearSpec, tank_place[1]), -100.0, 100.0, "tank_place" },
	{ G_STRUCT_OFFSET (LrgCarWearSpec, tank_place[2]), -100.0, 100.0, "tank_place" }
};

typedef struct
{
	gdouble  left[PARTS];
	gdouble  hot;         /* °C of the clutch */
	gdouble  water;       /* 0 to 1 in the engine */
	gdouble  hole;        /* m2 in the tank */
	gdouble  leaks;       /* l/s, in the last step */
	gboolean bent;
} Now;

struct _LrgCarWear
{
	GObject        parent_instance;
	LrgCarWearSpec spec;
	Now            now;
};

static void lrg_car_wear_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCarWear, lrg_car_wear, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_car_wear_stateful_init))

G_DEFINE_QUARK (lrg-car-wear-error-quark, lrg_car_wear_error)

GType
lrg_car_wear_part_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CAR_WEAR_PART_ENGINE, "LRG_CAR_WEAR_PART_ENGINE", "engine" },
			{ LRG_CAR_WEAR_PART_PLUGS, "LRG_CAR_WEAR_PART_PLUGS", "plugs" },
			{ LRG_CAR_WEAR_PART_BELT, "LRG_CAR_WEAR_PART_BELT", "belt" },
			{ LRG_CAR_WEAR_PART_CLUTCH, "LRG_CAR_WEAR_PART_CLUTCH", "clutch" },
			{ LRG_CAR_WEAR_PART_TANK, "LRG_CAR_WEAR_PART_TANK", "tank" },
			{ LRG_CAR_WEAR_PART_PADS, "LRG_CAR_WEAR_PART_PADS", "pads" },
			{ LRG_CAR_WEAR_PART_DISCS, "LRG_CAR_WEAR_PART_DISCS", "discs" },
			{ LRG_CAR_WEAR_PART_LAST, "LRG_CAR_WEAR_PART_LAST", "last" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCarWearPart", values));
	}
	return type;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

static const gchar *
find_wrong (const LrgCarWearSpec *spec)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
	{
		const gdouble value = G_STRUCT_MEMBER (gdouble, spec, fields[i].offset);

		if (!(value >= fields[i].least && value <= fields[i].most))
			return fields[i].name;
	}
	return NULL;
}

gboolean
lrg_car_wear_spec_check (const LrgCarWearSpec  *spec,
                         GError               **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong != NULL)
		g_set_error (error, LRG_CAR_WEAR_ERROR, LRG_CAR_WEAR_ERROR_VALUE, "Nothing wears with such a %s", wrong);
	return wrong == NULL;
}

void
lrg_car_wear_spec_init (LrgCarWearSpec          *spec,
                        const LrgCombustionSpec *engine,
                        gdouble                  mass)
{
	LrgCombustionSpec usual;
	gdouble           heavy;
	gboolean          truck;

	g_return_if_fail (spec != NULL);

	if (engine == NULL)
	{
		lrg_combustion_spec_init (&usual, LRG_COMBUSTION_KIND_PETROL);
		engine = &usual;
	}
	memset (spec, 0, sizeof *spec);
	heavy = isfinite (mass) ? CLAMP (mass, 10.0, 1e6) / 1300.0 : 1.0;
	truck = engine->displacement > 6.0 && engine->kind == LRG_COMBUSTION_KIND_DIESEL;
	spec->diesel = engine->kind == LRG_COMBUSTION_KIND_DIESEL;
	spec->speed = 1.0;
	/* 2200 turns a minute at a mean of 60 km/h are 2200 for each kilometre: 300000 km, or a
	 * million for a truck */
	spec->engine = truck ? 1.6e9 : 6.6e8;
	spec->plugs = spec->diesel ? 4.4e8 : 1.3e8;
	spec->belt = 2.2e8;
	/* a start takes the kinetic energy at some 15 km/h and as much again: 20 kJ for 1300 kg; 150000
	 * of them */
	spec->clutch = 3.0e9 * heavy;
	/* cover and one side of the flywheel, 8 kg of cast iron */
	spec->clutch_heat = 4000.0 * lrg_det_pow (heavy, 0.8);
	/* a stop from 50 km/h in each kilometre is 125 kJ for 1300 kg, two thirds of it in front:
	 * 4.2 GJ in 50000 km */
	spec->pads = 4.2e9 * heavy;
	spec->discs = 2.0 * spec->pads;
	spec->tank = 50.0 * lrg_det_pow (heavy, 0.6);
	/* most cars are said to go through half a metre of water and not deeper */
	spec->intake = truck ? 1.6 : 0.65;
	spec->intake_along = 1.6;
	spec->tank_place[0] = -0.9;
	spec->tank_place[1] = 0.25;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_car_wear_class_init (LrgCarWearClass *klass)
{
	(void) klass;
}

static void
lrg_car_wear_init (LrgCarWear *self)
{
	guint i;

	for (i = 0; i < PARTS; i++)
		self->now.left[i] = 1.0;
	self->now.hot = 20.0;
}

LrgCarWear *
lrg_car_wear_new (const LrgCarWearSpec  *spec,
                  GError               **error)
{
	LrgCarWear *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_car_wear_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_CAR_WEAR, NULL);
	self->spec = *spec;
	self->spec.diesel = spec->diesel != FALSE;
	return self;
}

void
lrg_car_wear_get_spec (LrgCarWear     *self,
                       LrgCarWearSpec *out)
{
	g_return_if_fail (LRG_IS_CAR_WEAR (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

static gdouble
tame (gdouble value,
      gdouble least,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : CLAMP (0.0, least, most);
}

void
lrg_car_wear_set_speed (LrgCarWear *self,
                        gdouble     speed)
{
	g_return_if_fail (LRG_IS_CAR_WEAR (self));

	self->spec.speed = tame (speed, 0.0, 1e6);
}

/* Where @part of @axle is in left[]; PARTS when there is none. */
static guint
find_part (LrgCarWearPart part,
           guint          axle)
{
	if ((guint) part < SINGLE)
		return (guint) part;
	if ((guint) part >= (guint) LRG_CAR_WEAR_PART_LAST || axle >= LRG_CAR_WEAR_AXLES)
		return PARTS;
	return SINGLE + ((guint) part - SINGLE) * LRG_CAR_WEAR_AXLES + axle;
}

static void
take (gdouble *left,
      gdouble  share)
{
	*left = MAX (*left - share, 0.0);
}

/* ==========================================================================
 * Working
 * ========================================================================== */

void
lrg_car_wear_step (LrgCarWear            *self,
                   const LrgCarWearInput *in,
                   gdouble                seconds,
                   LrgCarWearOutput      *out)
{
	const LrgCarWearSpec *spec;
	Now                  *now;
	gdouble               rpm, load, coolant, outside, under, turns, harder;

	g_return_if_fail (LRG_IS_CAR_WEAR (self));
	g_return_if_fail (in != NULL);

	spec = &self->spec;
	now = &self->now;
	seconds = tame (seconds, 0.0, MOST_STEP);
	rpm = tame (in->rpm, 0.0, 1e5);
	load = tame (in->load, 0.0, 1.0);
	coolant = tame (in->coolant, -90.0, 500.0);
	outside = tame (in->outside, -90.0, 90.0);
	under = tame (in->under_water, -100.0, 100.0);
	turns = rpm / 60.0 * seconds * spec->speed;

	/* cylinders: how much more by cold is what fleets see that only start and stop; the rest is
	 * a guess */
	harder = (0.5 + load) * (1.0 + 4.0 * CLAMP ((70.0 - coolant) / 60.0, 0.0, 1.0) + 9.0 * CLAMP ((coolant - 115.0) / 20.0, 0.0, 1.0)) *
	         CLAMP (isfinite (in->grinds) ? in->grinds : 1.0, 1.0, 100.0);
	take (&now->left[LRG_CAR_WEAR_PART_ENGINE], turns * harder / spec->engine);
	take (&now->left[LRG_CAR_WEAR_PART_PLUGS], turns / spec->plugs);
	take (&now->left[LRG_CAR_WEAR_PART_BELT], turns / spec->belt);

	/* the clutch gives its warmth to the housing */
	now->hot += (outside - now->hot) * seconds / (CLUTCH_COOLS + seconds);

	/* water does not let itself be pressed: a stroke of it stops the engine, and one that turns
	 * fast bends a rod by it */
	if (under > 0.0)
	{
		if (rpm > 100.0)
		{
			if (rpm > BENDS && now->water < DROWNED)
				now->bent = TRUE;
			now->water = 1.0;
		}
		else
			now->water = MIN (now->water + seconds / SEEPS, 1.0);
	}
	else if (now->water > 0.0)
		now->water = MAX (now->water - seconds * (rpm > 50.0 ? 1.0 / PUMPS : 1.0 / DRIES), 0.0);

	/* the tank, by the height of what is in it */
	{
		const gdouble fuel = tame (in->fuel, 0.0, 1e5);
		const gdouble hole = now->hole + HOLE * CLAMP (1.0 - 2.0 * now->left[LRG_CAR_WEAR_PART_TANK], 0.0, 1.0);
		const gdouble full = spec->tank > 0.0 ? MIN (fuel / spec->tank, 1.0) : 0.0;

		now->leaks = 0.6 * hole * sqrt (2.0 * 9.80665 * DEEP * full) * 1e3;
		if (seconds > 0.0)
			now->leaks = MIN (now->leaks, fuel / seconds);
	}
	if (out != NULL)
		lrg_car_wear_read (self, out);
}

gboolean
lrg_car_wear_rub (LrgCarWear     *self,
                  LrgCarWearPart  part,
                  guint           axle,
                  gdouble         joules,
                  gdouble         temperature)
{
	Now    *now;
	gdouble hot;

	g_return_val_if_fail (LRG_IS_CAR_WEAR (self), FALSE);

	now = &self->now;
	joules = tame (joules, 0.0, 1e9);
	if (part == LRG_CAR_WEAR_PART_CLUTCH)
	{
		now->hot = MIN (now->hot + joules / self->spec.clutch_heat, 1000.0);
		/* resin that burns goes at once: from ten to a hundred times as fast */
		hot = CLAMP ((now->hot - CLUTCH_HOT) / (CLUTCH_BURNT - CLUTCH_HOT), 0.0, 1.0);
		take (&now->left[part], joules * self->spec.speed * (1.0 + 99.0 * hot) / self->spec.clutch);
		return TRUE;
	}
	if (part != LRG_CAR_WEAR_PART_PADS || axle >= LRG_CAR_WEAR_AXLES)
		return FALSE;
	{
		gdouble *pads = &now->left[find_part (LRG_CAR_WEAR_PART_PADS, axle)];
		gdouble *discs = &now->left[find_part (LRG_CAR_WEAR_PART_DISCS, axle)];

		/* how much faster is a guess in the range of what dynamometers give */
		hot = CLAMP ((tame (temperature, -90.0, 2000.0) - PADS_HOT) / 100.0, 0.0, 4.0);
		take (discs, joules * self->spec.speed * (*pads > 0.0 ? 1.0 : 20.0) / self->spec.discs);
		take (pads, joules * self->spec.speed * (1.0 + hot * hot) / self->spec.pads);
	}
	return TRUE;
}

void
lrg_car_wear_read (LrgCarWear       *self,
                   LrgCarWearOutput *out)
{
	const Now *now;
	gdouble    engine, plugs, clutch;
	guint      i;

	g_return_if_fail (LRG_IS_CAR_WEAR (self));
	g_return_if_fail (out != NULL);

	now = &self->now;
	engine = now->left[LRG_CAR_WEAR_PART_ENGINE];
	plugs = now->left[LRG_CAR_WEAR_PART_PLUGS];
	clutch = now->left[LRG_CAR_WEAR_PART_CLUTCH];
	memset (out, 0, sizeof *out);

	/* it loses little for long and more towards the end, as compression does: a workshop calls
	 * one worn out that has a quarter less.  Guesses */
	out->worn = 1.0 - engine;
	out->misfires = MAX (CLAMP (1.0 - plugs / 0.3, 0.0, 1.0), now->water > 0.0 ? CLAMP (now->water / DROWNED, 0.0, 1.0) : 0.0);
	out->water = now->water;
	out->seized = now->bent;
	out->strength = now->bent || now->water > DROWNED ? 0.0 : (1.0 - 0.35 * lrg_det_square (out->worn)) * (1.0 - 0.35 * out->misfires);
	out->belt = now->left[LRG_CAR_WEAR_PART_BELT] > 0.0 ? 1.0 : 0.0;
	/* it is made to hold a third more than the engine has, so the first third is not noticed */
	out->clutch = 0.15 + 0.85 * CLAMP (clutch / 0.3, 0.0, 1.0);
	out->clutch *= 1.0 - 0.7 * CLAMP ((now->hot - CLUTCH_HOT) / (CLUTCH_BURNT - CLUTCH_HOT), 0.0, 1.0);
	out->clutch_temperature = now->hot;
	for (i = 0; i < LRG_CAR_WEAR_AXLES; i++)
	{
		const gdouble pads = now->left[find_part (LRG_CAR_WEAR_PART_PADS, i)];
		const gdouble discs = now->left[find_part (LRG_CAR_WEAR_PART_DISCS, i)];

		/* pads hold until they are gone: then steel is on iron, with 0.15 to 0.2 for 0.4 */
		out->brakes[i] = (0.4 + 0.6 * CLAMP (pads / 0.05, 0.0, 1.0)) * (0.8 + 0.2 * CLAMP (discs / 0.2, 0.0, 1.0));
		/* 2 of 12 mm are left when it squeals */
		if (pads < 0.17)
			out->warns_brakes = TRUE;
	}
	out->fuel_leak = now->leaks;
	out->warns_engine = out->strength < 0.9;
}

/* ==========================================================================
 * Hands on it
 * ========================================================================== */

void
lrg_car_wear_set_leak (LrgCarWear *self,
                       gdouble     area)
{
	g_return_if_fail (LRG_IS_CAR_WEAR (self));

	self->now.hole = tame (area, 0.0, 1e-2);
}

guint
lrg_car_wear_get_leaks (LrgCarWear *self,
                        LrgCarLeak *out,
                        guint       most)
{
	g_return_val_if_fail (LRG_IS_CAR_WEAR (self), 0);
	g_return_val_if_fail (out != NULL || most == 0, 0);

	if (!(self->now.leaks > 0.0) || most == 0)
		return 0;
	out->name = "wear/tank";
	out->liquid = self->spec.diesel ? "diesel" : "petrol";
	memcpy (out->place, self->spec.tank_place, sizeof out->place);
	out->rate = self->now.leaks;
	return 1;
}

void
lrg_car_wear_dry (LrgCarWear *self)
{
	g_return_if_fail (LRG_IS_CAR_WEAR (self));

	self->now.water = 0.0;
}

void
lrg_car_wear_set_condition (LrgCarWear     *self,
                            LrgCarWearPart  part,
                            guint           axle,
                            gdouble         condition)
{
	const guint at = find_part (part, axle);

	g_return_if_fail (LRG_IS_CAR_WEAR (self));
	g_return_if_fail (at < PARTS);

	self->now.left[at] = tame (condition, 0.0, 1.0);
}

gdouble
lrg_car_wear_get_condition (LrgCarWear     *self,
                            LrgCarWearPart  part,
                            guint           axle)
{
	const guint at = find_part (part, axle);

	g_return_val_if_fail (LRG_IS_CAR_WEAR (self), 0.0);
	g_return_val_if_fail (at < PARTS, 0.0);

	return self->now.left[at];
}

void
lrg_car_wear_repair (LrgCarWear     *self,
                     LrgCarWearPart  part,
                     guint           axle)
{
	guint i;

	g_return_if_fail (LRG_IS_CAR_WEAR (self));
	g_return_if_fail ((guint) part <= (guint) LRG_CAR_WEAR_PART_LAST);

	if (part == LRG_CAR_WEAR_PART_LAST)
	{
		for (i = 0; i < SINGLE; i++)
			lrg_car_wear_repair (self, (LrgCarWearPart) i, 0);
		lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_PADS, LRG_CAR_WEAR_AXLES);
		lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_DISCS, LRG_CAR_WEAR_AXLES);
		return;
	}
	if ((guint) part >= SINGLE && axle >= LRG_CAR_WEAR_AXLES)
	{
		for (i = 0; i < LRG_CAR_WEAR_AXLES; i++)
			self->now.left[find_part (part, i)] = 1.0;
		return;
	}
	i = find_part (part, axle);
	if (i < PARTS)
		self->now.left[i] = 1.0;
	if (part == LRG_CAR_WEAR_PART_ENGINE)
	{
		self->now.bent = FALSE;
		self->now.water = 0.0;
	}
	else if (part == LRG_CAR_WEAR_PART_TANK)
		self->now.hole = self->now.leaks = 0.0;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_car_wear_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "car-wear";
}

static void
lrg_car_wear_save_state (LrgSimStateful *stateful,
                         LrgStateBuffer *buffer)
{
	LrgCarWear *self = LRG_CAR_WEAR (stateful);
	guint       i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (self->spec.diesel ? 1u : 0u) | (self->now.bent ? 2u : 0u));
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		lrg_state_buffer_write_double (buffer, G_STRUCT_MEMBER (gdouble, &self->spec, fields[i].offset));
	for (i = 0; i < PARTS; i++)
		lrg_state_buffer_write_double (buffer, self->now.left[i]);
	lrg_state_buffer_write_double (buffer, self->now.hot);
	lrg_state_buffer_write_double (buffer, self->now.water);
	lrg_state_buffer_write_double (buffer, self->now.hole);
	lrg_state_buffer_write_double (buffer, self->now.leaks);
}

static gboolean
lrg_car_wear_load_state (LrgSimStateful  *stateful,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	LrgCarWear    *self = LRG_CAR_WEAR (stateful);
	const guint32  version = lrg_state_buffer_read_uint32 (buffer);
	const guint32  bits = lrg_state_buffer_read_uint32 (buffer);
	LrgCarWearSpec spec;
	Now            now;
	gboolean       sane = TRUE;
	guint          i;

	memset (&spec, 0, sizeof spec);
	memset (&now, 0, sizeof now);
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		G_STRUCT_MEMBER (gdouble, &spec, fields[i].offset) = lrg_state_buffer_read_double (buffer);
	for (i = 0; i < PARTS; i++)
	{
		now.left[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && now.left[i] >= 0.0 && now.left[i] <= 1.0;
	}
	now.hot = lrg_state_buffer_read_double (buffer);
	now.water = lrg_state_buffer_read_double (buffer);
	now.hole = lrg_state_buffer_read_double (buffer);
	now.leaks = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	spec.diesel = (bits & 1u) != 0;
	now.bent = (bits & 2u) != 0;
	if (version != STATE_VERSION || bits > 3u || !sane || find_wrong (&spec) != NULL || !(now.hot >= -100.0 && now.hot <= 1000.0) ||
	    !(now.water >= 0.0 && now.water <= 1.0) || !(now.hole >= 0.0 && now.hole <= 1e-2) || !(now.leaks >= 0.0 && now.leaks <= 1e6))
	{
		g_set_error (error, LRG_CAR_WEAR_ERROR, LRG_CAR_WEAR_ERROR_STATE, "The state of what is worn is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->now = now;
	return TRUE;
}

static void
lrg_car_wear_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_car_wear_get_state_id;
	iface->save_state = lrg_car_wear_save_state;
	iface->load_state = lrg_car_wear_load_state;
}
