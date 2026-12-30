/* lrg-cabin.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCabin: one room of well stirred air, the skin of what is in it, and the mass behind
 * that.  Warmth, water and carbon dioxide each have one equation for the air whose flows
 * are those of the end of the step, so that wide open windows cannot make it swing; what
 * the skin, the carpet and the coil give or take is then counted from the same numbers,
 * so nothing is lost.  Water is counted for each kilogram of air, which stays the same
 * when that air is warmed.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-cabin.h"
#include "lrg-humid-air-private.h"

#define STATE_VERSION 1u

/* Somebody who sits and drives: 75 W of warmth that one feels and 45 g of water an hour
 * (ASHRAE Handbook, Fundamentals, chapter 9, 1.2 met), 0.0052 l/s of carbon dioxide
 * (ASHRAE 62.1). */
#define PERSON_WATTS  75.0
#define PERSON_WATER  (0.045 / 3600.0)
#define PERSON_CARBON (0.0052e-3 * 1.83)

/* kg of carbon dioxide in a kg of air for each part in a million, and outside in 2024 */
#define CARBON        (44.01e-6 / 28.96)
#define CARBON_OUT    (425.0 * CARBON)

/* W/(m2 K) from air to seats and dashboard: in still air, and more with the fan; a guess
 * after free convection in a room */
#define FILM          5.0
#define FILM_BLOWN    6.0
/* W/(m2 K) between the air and its own flat pane, with what it radiates */
#define PANE_FILM     8.0
/* J/(m2 K): 5 mm of 2500 kg/m3 and 800 J/(kg K) */
#define PANE_MASS     10000.0
/* kg/m2 of water that a pane holds before it runs down; a guess */
#define PANE_HOLDS    0.06

/* The coil is held a little above freezing; 85 % of the air touches it, as in common
 * evaporators of cars.  Below 2 °C outside a switch keeps the compressor off. */
#define COIL          276.15
#define COIL_TOUCH    0.85
#define COIL_LEAST    275.15
/* kg that stay on its fins, and how much of what it can take the air takes from them */
#define COIL_HOLDS    0.25
#define COIL_GIVES    0.3
/* W that a compressor needs without any work to do; a guess */
#define IDLE_WATTS    150.0

/* m3/s that driving presses through open vents, for each m/s; a guess that gives a compact
 * car some 20 changes of its air an hour on a highway */
#define RAM           0.0005

/* m/s through an open window: of itself, and for each m/s of wind past it.  With Ott,
 * Klepeis and Switzer (2008): 6.5 changes an hour through one open window of a car that
 * stands, 8 to 16 times those of a closed one while driving with a gap of 7.6 cm. */
#define WINDOW_STILL  0.014
#define WINDOW_WIND   0.05
/* what comes in at one side and goes out at another; a guess */
#define WINDOW_CROSS  2.0

/* m2 of carpet, W/(m2 K) over it, and kg that wet all of it */
#define CARPET        1.5
#define CARPET_FILM   6.0
#define CARPET_SOAKED 0.2

/* walls lose this much more for each m/s; a guess */
#define WALLS_WIND    0.03

struct _LrgCabin
{
	GObject        parent_instance;
	LrgCabinSpec   spec;
	guint          people;
	gdouble        faults[LRG_CABIN_FAULT_LAST];
	gdouble        air;          /* K */
	gdouble        trim;         /* K */
	gdouble        body;         /* K */
	gdouble        pane;         /* K, its own flat one */
	gdouble        carbon;       /* kg for a kg of air */
	LrgCabinWater  water;
	LrgCabinOutput did;
};

static void lrg_cabin_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCabin, lrg_cabin, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_cabin_stateful_init))

G_DEFINE_QUARK (lrg-cabin-error-quark, lrg_cabin_error)

GType
lrg_cabin_fault_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CABIN_FAULT_HEATER, "LRG_CABIN_FAULT_HEATER", "heater" },
			{ LRG_CABIN_FAULT_COOLER, "LRG_CABIN_FAULT_COOLER", "cooler" },
			{ LRG_CABIN_FAULT_FILTER, "LRG_CABIN_FAULT_FILTER", "filter" },
			{ LRG_CABIN_FAULT_SEALS, "LRG_CABIN_FAULT_SEALS", "seals" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCabinFault", values));
	}
	return type;
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

gboolean
lrg_cabin_spec_init (LrgCabinSpec *spec,
                     gdouble       volume)
{
	gdouble size;

	g_return_val_if_fail (spec != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	if (!(volume >= 0.2 && volume <= 200.0))
		return FALSE;
	/* areas go with the size of its sides; the numbers are of a compact car of 3 m3 */
	size = lrg_det_cbrt (volume / 3.0);
	size *= size;
	spec->volume = volume;
	spec->people = 1;
	spec->trim_area = 12.0 * size;
	spec->trim = 40000.0 * size;
	spec->body = 110000.0 * volume / 3.0;
	spec->link = 45.0 * size;
	spec->walls = 22.0 * size;
	spec->glass = 2.8 * size;
	spec->glass_sun = 1.1 * size;
	/* 310 m3 an hour */
	spec->blower = 0.086 * size;
	spec->heater = 6500.0 * size;
	spec->cooler = 5000.0 * size;
	spec->cooler_rpm = 1800.0;
	spec->cooler_gain = 2.2;
	spec->leaks = 0.5;
	spec->leaks_speed = 0.25;
	spec->window = 0.35;
	return TRUE;
}

#define NUMBERS 16

static const struct
{
	const gchar *name;
	gsize        at;
	gdouble      least;
	gdouble      most;
} fields[NUMBERS] = {
	{ "volume", G_STRUCT_OFFSET (LrgCabinSpec, volume), 0.2, 200.0 },
	{ "trim_area", G_STRUCT_OFFSET (LrgCabinSpec, trim_area), 0.1, 1e4 },
	{ "trim", G_STRUCT_OFFSET (LrgCabinSpec, trim), 1000.0, 1e8 },
	{ "body", G_STRUCT_OFFSET (LrgCabinSpec, body), 1000.0, 1e9 },
	{ "link", G_STRUCT_OFFSET (LrgCabinSpec, link), 0.0, 1e5 },
	{ "walls", G_STRUCT_OFFSET (LrgCabinSpec, walls), 0.0, 1e5 },
	{ "glass", G_STRUCT_OFFSET (LrgCabinSpec, glass), 0.0, 500.0 },
	{ "glass_sun", G_STRUCT_OFFSET (LrgCabinSpec, glass_sun), 0.0, 500.0 },
	{ "blower", G_STRUCT_OFFSET (LrgCabinSpec, blower), 0.0, 10.0 },
	{ "heater", G_STRUCT_OFFSET (LrgCabinSpec, heater), 0.0, 1e6 },
	{ "cooler", G_STRUCT_OFFSET (LrgCabinSpec, cooler), 0.0, 1e6 },
	{ "cooler_rpm", G_STRUCT_OFFSET (LrgCabinSpec, cooler_rpm), 1.0, 1e5 },
	{ "cooler_gain", G_STRUCT_OFFSET (LrgCabinSpec, cooler_gain), 0.1, 20.0 },
	{ "leaks", G_STRUCT_OFFSET (LrgCabinSpec, leaks), 0.0, 1000.0 },
	{ "leaks_speed", G_STRUCT_OFFSET (LrgCabinSpec, leaks_speed), 0.0, 100.0 },
	{ "window", G_STRUCT_OFFSET (LrgCabinSpec, window), 0.0, 10.0 }
};

static gdouble *
number_of (LrgCabinSpec *spec,
           guint         i)
{
	return (gdouble *) (gpointer) ((guint8 *) spec + fields[i].at);
}

static const gchar *
find_wrong (const LrgCabinSpec *spec)
{
	LrgCabinSpec copy = *spec;
	guint        i;

	for (i = 0; i < NUMBERS; i++)
	{
		const gdouble value = *number_of (&copy, i);

		if (!(value >= fields[i].least && value <= fields[i].most))
			return fields[i].name;
	}
	return spec->people > 100 ? "people" : NULL;
}

gboolean
lrg_cabin_spec_check (const LrgCabinSpec  *spec,
                      GError             **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_CABIN_ERROR, LRG_CABIN_ERROR_VALUE, "There is no cabin with such a \"%s\"", wrong);
	return FALSE;
}

void
lrg_cabin_input_init (LrgCabinInput *input)
{
	g_return_if_fail (input != NULL);

	memset (input, 0, sizeof *input);
	input->temperature = 283.15;
	input->humidity = 0.75;
	input->pressure = 101325.0;
	input->coolant = 283.15;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_cabin_class_init (LrgCabinClass *klass)
{
}

static void
lrg_cabin_init (LrgCabin *self)
{
}

static gdouble
sane (gdouble value,
      gdouble least,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : least;
}

/* The part of the output that does not need a step. */
static void
tell_air (LrgCabin *self)
{
	LrgCabinOutput *did = &self->did;

	did->temperature = self->air;
	did->vapour = self->water.air / self->spec.volume;
	did->humidity = MIN (did->vapour / _lrg_humid_over_water (self->air), 1.0);
	did->carbon_dioxide = self->carbon / CARBON;
	did->trim = self->trim;
}

LrgCabin *
lrg_cabin_new (const LrgCabinSpec  *spec,
               gdouble              temperature,
               gdouble              humidity,
               GError             **error)
{
	LrgCabin *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_cabin_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_CABIN, NULL);
	self->spec = *spec;
	self->people = spec->people;
	self->air = self->trim = self->body = self->pane = sane (temperature, 200.0, 400.0);
	self->carbon = CARBON_OUT;
	self->water.air = sane (humidity, 0.0, 1.0) * _lrg_humid_over_water (self->air) * spec->volume;
	/* it was there: the sum of what came in begins with it */
	self->water.came = self->water.air;
	tell_air (self);
	self->did.vent_temperature = self->air;
	self->did.vent_vapour = self->did.vapour;
	return self;
}

void
lrg_cabin_get_spec (LrgCabin     *self,
                    LrgCabinSpec *out)
{
	g_return_if_fail (LRG_IS_CABIN (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

gboolean
lrg_cabin_set_spec (LrgCabin            *self,
                    const LrgCabinSpec  *spec,
                    GError             **error)
{
	gdouble grows;

	g_return_val_if_fail (LRG_IS_CABIN (self), FALSE);
	g_return_val_if_fail (spec != NULL, FALSE);

	if (!lrg_cabin_spec_check (spec, error))
		return FALSE;
	/* a larger room begins with more of the same air */
	grows = self->water.air * (spec->volume / self->spec.volume - 1.0);
	self->water.air += grows;
	if (grows > 0.0)
		self->water.came += grows;
	else
		self->water.went -= grows;
	self->spec = *spec;
	tell_air (self);
	return TRUE;
}

/* ==========================================================================
 * Step
 * ========================================================================== */

/* What the blower brings: from where, how cold and dry the coil and how warm the heater
 * core make it. */
typedef struct
{
	gdouble flow;         /* kg/s */
	gdouble temperature;
	gdouble moisture;     /* kg of water for a kg of air */
	gdouble drops;        /* kg/s that the coil takes out; less than 0: gives */
} Stream;

static void
make_stream (LrgCabin            *self,
             const LrgCabinInput *in,
             gdouble              density,
             gdouble              moisture,
             gdouble              outside,
             gdouble              seconds,
             Stream              *out)
{
	const LrgCabinSpec *spec = &self->spec;
	const gdouble       clear = 1.0 - 0.7 * self->faults[LRG_CABIN_FAULT_FILTER];
	const gdouble       full = spec->blower * density;
	gdouble             flow = in->blower * full * clear, room;
	LrgCabinOutput     *did = &self->did;

	did->heater_watts = did->cooler_watts = did->compressor_watts = 0.0;
	if (!in->recirculate)
		flow += RAM * in->speed * density * (1.0 - in->blower) * clear;
	out->flow = flow;
	out->temperature = in->recirculate ? self->air : in->temperature;
	out->moisture = in->recirculate ? moisture : outside;
	out->drops = 0.0;
	if (flow < 1e-6)
		return;

	room = spec->cooler * MIN (in->rpm / spec->cooler_rpm, 1.0) * (1.0 - self->faults[LRG_CABIN_FAULT_COOLER]);
	if (in->cooler && in->rpm > 0.0 && in->temperature > COIL_LEAST)
	{
		/* as if some of the air passed by and the rest left as cold and as damp as the coil;
		 * when that is more than the compressor can, less of both */
		const gdouble colder = COIL_TOUCH * MAX (out->temperature - COIL, 0.0);
		const gdouble drier = COIL_TOUCH * MAX (out->moisture - _lrg_humid_over_water (COIL) / _lrg_humid_density (COIL, in->pressure), 0.0);
		const gdouble asks = flow * (HUMID_AIR_HEAT * colder + HUMID_LATENT * drier);
		const gdouble gets = asks > room ? room / asks : 1.0;

		out->temperature -= gets * colder;
		out->moisture -= gets * drier;
		out->drops = flow * gets * drier;
		did->cooler_watts = gets * asks;
		if (spec->cooler > 0.0)
			did->compressor_watts = did->cooler_watts / spec->cooler_gain + IDLE_WATTS * MIN (room / spec->cooler, 1.0);
	}
	else if (self->water.coil > 0.0)
	{
		/* it dries again, and cools the air by that: why panes fog when it is switched off */
		const gdouble holds = _lrg_humid_over_water (out->temperature) / _lrg_humid_density (out->temperature, in->pressure);
		gdouble       gives = COIL_GIVES * MAX (holds - out->moisture, 0.0) * MIN (self->water.coil / (0.2 * COIL_HOLDS), 1.0);

		/* no colder than half way to where it would be saturated: the coil warms the air */
		gives = MIN (gives, self->water.coil / (flow * seconds));
		out->moisture += gives;
		out->temperature -= 0.5 * gives * HUMID_LATENT / HUMID_AIR_HEAT;
		out->drops = -flow * gives;
	}
	if (in->warmth > 0.0 && in->coolant > out->temperature && spec->heater > 0.0 && full > 0.0)
	{
		/* a heat exchanger by its number of transfer units; those fall a little less than
		 * the flow grows */
		const gdouble share = MIN (spec->heater / (100.0 * HUMID_AIR_HEAT * spec->blower * 1.2), 0.95);
		const gdouble fan = CLAMP (flow / full, 0.02, 2.0);
		const gdouble units = -lrg_det_log (1.0 - share) * lrg_det_pow (fan, -0.4);
		const gdouble gets = in->warmth * (1.0 - lrg_det_exp (-units)) * (1.0 - self->faults[LRG_CABIN_FAULT_HEATER]);
		const gdouble warmer = gets * (in->coolant - out->temperature);

		out->temperature += warmer;
		did->heater_watts = flow * HUMID_AIR_HEAT * warmer;
	}
}

/* m3/s of outside air through windows and gaps */
static gdouble
find_draught (LrgCabin            *self,
              const LrgCabinInput *in)
{
	const LrgCabinSpec *spec = &self->spec;
	const gdouble       torn = 1.0 + 9.0 * self->faults[LRG_CABIN_FAULT_SEALS];
	gdouble             open = 0.0, through = 0.0, draught;
	guint               i;

	for (i = 0; i < LRG_CABIN_WINDOWS; i++)
	{
		const gdouble area = in->windows[i] * spec->window;

		/* what fits through the others too blows right through */
		through += MIN (open, area);
		open += area;
	}
	draught = spec->volume * (spec->leaks + spec->leaks_speed * in->speed) / 3600.0 * torn;
	return draught + (open + (WINDOW_CROSS - 1.0) * through) * (WINDOW_STILL + WINDOW_WIND * in->speed);
}

void
lrg_cabin_step (LrgCabin            *self,
                const LrgCabinInput *input,
                gdouble              seconds,
                LrgCabinOutput      *out)
{
	const LrgCabinSpec *spec;
	LrgCabinWater      *water;
	LrgCabinInput       in;
	Stream              stream;
	gdouble             density, mass, moisture, outside, leaks, draught;
	gdouble             film, holds, gives, warm, trim, body, pane_film, wind;
	gdouble             carpet, carpet_wants, pane = 0.0, pane_wants = 0.0, flows, wet, dry, amount;
	guint               i;

	g_return_if_fail (LRG_IS_CABIN (self));
	g_return_if_fail (input != NULL);

	seconds = sane (seconds, 0.0, 1.0);
	spec = &self->spec;
	water = &self->water;
	in = *input;
	in.temperature = sane (in.temperature, 200.0, 350.0);
	in.humidity = sane (in.humidity, 0.0, 1.0);
	in.pressure = sane (in.pressure, 10000.0, 1e6);
	in.speed = sane (in.speed, 0.0, 150.0);
	in.sun = sane (in.sun, 0.0, 2000.0);
	in.coolant = sane (in.coolant, 200.0, 420.0);
	in.blower = sane (in.blower, 0.0, 1.5);
	in.warmth = sane (in.warmth, 0.0, 1.0);
	in.screen = sane (in.screen, 0.0, 1.0);
	in.rpm = sane (in.rpm, 0.0, 1e5);
	for (i = 0; i < LRG_CABIN_WINDOWS; i++)
		in.windows[i] = sane (in.windows[i], 0.0, 1.0);
	if (seconds <= 0.0)
	{
		if (out != NULL)
			*out = self->did;
		return;
	}

	density = _lrg_humid_density (self->air, in.pressure);
	mass = spec->volume * density;
	moisture = water->air / mass;
	outside = in.humidity * _lrg_humid_over_water (in.temperature) / _lrg_humid_density (in.temperature, in.pressure);
	make_stream (self, &in, density, moisture, outside, seconds, &stream);
	draught = find_draught (self, &in);
	leaks = draught * density;

	/* warmth of the air */
	film = (FILM + FILM_BLOWN * in.blower) * spec->trim_area;
	pane_film = in.panes ? 0.0 : PANE_FILM * spec->glass;
	holds = mass * HUMID_AIR_HEAT / seconds;
	gives = holds + film + pane_film + (stream.flow + leaks) * HUMID_AIR_HEAT;
	warm = (holds * self->air + film * self->trim + pane_film * self->pane +
	        (stream.flow * stream.temperature + leaks * in.temperature) * HUMID_AIR_HEAT + self->people * PERSON_WATTS) / gives;

	/* the skin, which the sun warms, and what is behind it */
	trim = self->trim + seconds / spec->trim * (film * (warm - self->trim) + spec->link * (self->body - self->trim) + spec->glass_sun * in.sun);
	body = self->body + seconds / spec->body * (spec->link * (self->trim - self->body) - spec->walls * (1.0 + WALLS_WIND * in.speed) * (self->body - in.temperature));

	/* water: what the air holds at the end of the step, then who gave and took it */
	carpet = CARPET * _lrg_humid_transfer (CARPET_FILM, density) * MIN (water->carpet / CARPET_SOAKED, 1.0);
	carpet_wants = _lrg_humid_over_water (self->trim);
	if (!in.panes && spec->glass > 0.0)
	{
		pane = spec->glass * _lrg_humid_transfer (PANE_FILM - 4.0, density);
		pane_wants = self->pane < HUMID_ZERO ? _lrg_humid_over_ice (self->pane) : _lrg_humid_over_water (self->pane);
		if (water->pane <= 0.0 && water->air / spec->volume < pane_wants)
			pane = 0.0;
	}
	/* a dry carpet takes nothing up */
	if (carpet_wants < water->air / spec->volume)
		carpet = 0.0;
	flows = stream.flow + leaks;
	wet = (water->air / seconds + stream.flow * stream.moisture + leaks * outside + self->people * PERSON_WATER + carpet * carpet_wants + pane * pane_wants) /
	      (1.0 / seconds + flows / mass + (carpet + pane) / spec->volume);
	dry = wet / mass;
	{
		const gdouble breathed = seconds * self->people * PERSON_WATER;
		const gdouble came = seconds * (stream.flow * (in.recirculate ? dry : outside) + leaks * outside);
		const gdouble went = seconds * flows * dry;
		const gdouble dropped = seconds * stream.drops;
		const gdouble from_carpet = CLAMP (seconds * carpet * (carpet_wants - wet / spec->volume), 0.0, water->carpet);
		const gdouble on_pane = MAX (seconds * pane * (wet / spec->volume - pane_wants), -water->pane);
		gdouble       left;

		/* air that only goes round neither came nor went */
		water->breathed += breathed;
		water->came += in.recirculate ? came - seconds * stream.flow * dry : came;
		water->went += in.recirculate ? went - seconds * stream.flow * dry : went;
		water->carpet -= from_carpet;
		water->pane += on_pane;
		left = water->air + breathed + came - went - dropped + from_carpet - on_pane;
		water->coil += dropped;
		if (left < 0.0)
		{
			/* more than there was cannot have gone */
			water->went += left;
			left = 0.0;
		}
		water->air = left;
	}
	/* mist settles on seats and floor */
	amount = water->air - _lrg_humid_over_water (warm) * spec->volume;
	if (amount > 0.0)
	{
		water->air -= amount;
		water->carpet += amount;
	}
	if (water->coil > COIL_HOLDS)
	{
		water->drained += water->coil - COIL_HOLDS;
		water->coil = COIL_HOLDS;
	}
	water->coil = MAX (water->coil, 0.0);
	if (water->pane > PANE_HOLDS * spec->glass)
	{
		water->drained += water->pane - PANE_HOLDS * spec->glass;
		water->pane = PANE_HOLDS * spec->glass;
	}

	/* its flat pane, for which only the wind counts */
	if (!in.panes)
	{
		wind = 6.0 + 4.0 * MIN (in.speed, 25.0);
		self->pane = (PANE_MASS / seconds * self->pane + PANE_FILM * warm + wind * in.temperature) / (PANE_MASS / seconds + PANE_FILM + wind);
	}
	else
		self->pane = warm;

	/* what people breathe out */
	self->carbon = (mass * self->carbon / seconds + leaks * CARBON_OUT + self->people * PERSON_CARBON + (in.recirculate ? 0.0 : stream.flow * CARBON_OUT)) /
	               (mass / seconds + leaks + (in.recirculate ? 0.0 : stream.flow));

	self->air = CLAMP (warm, 150.0, 500.0);
	self->trim = CLAMP (trim, 150.0, 500.0);
	self->body = CLAMP (body, 150.0, 500.0);
	tell_air (self);
	self->did.vent_temperature = stream.temperature;
	self->did.vent_vapour = stream.moisture * _lrg_humid_density (stream.temperature, in.pressure);
	self->did.vent_flow = stream.flow;
	self->did.screen_flow = stream.flow * in.screen;
	self->did.fresh = draught + (in.recirculate ? 0.0 : stream.flow / density);
	if (out != NULL)
		*out = self->did;
}

void
lrg_cabin_read (LrgCabin       *self,
                LrgCabinOutput *out)
{
	g_return_if_fail (LRG_IS_CABIN (self));
	g_return_if_fail (out != NULL);

	*out = self->did;
}

gdouble
lrg_cabin_exchange (LrgCabin *self,
                    gdouble   joules,
                    gdouble   water)
{
	const gdouble holds = 1.2 * HUMID_AIR_HEAT;

	g_return_val_if_fail (LRG_IS_CABIN (self), 0.0);

	joules = isfinite (joules) ? CLAMP (joules, -1e6, 1e6) : 0.0;
	water = isfinite (water) ? CLAMP (water, -10.0, 10.0) : 0.0;
	water = MIN (water, self->water.air);
	self->air = CLAMP (self->air - joules / (holds * self->spec.volume), 150.0, 500.0);
	self->water.air -= water;
	self->water.panes += water;
	tell_air (self);
	return water;
}

/* ==========================================================================
 * What is in it, and what is broken
 * ========================================================================== */

void
lrg_cabin_add_water (LrgCabin *self,
                     gdouble   water)
{
	g_return_if_fail (LRG_IS_CABIN (self));

	water = MIN (sane (water, 0.0, 1000.0), 1000.0 - self->water.carpet);
	if (!(water > 0.0))
		return;
	self->water.carpet += water;
	self->water.spilled += water;
}

void
lrg_cabin_get_water (LrgCabin      *self,
                     LrgCabinWater *out)
{
	g_return_if_fail (LRG_IS_CABIN (self));
	g_return_if_fail (out != NULL);

	*out = self->water;
}

void
lrg_cabin_set_people (LrgCabin *self,
                      guint     people)
{
	g_return_if_fail (LRG_IS_CABIN (self));

	self->people = MIN (people, 100);
}

guint
lrg_cabin_get_people (LrgCabin *self)
{
	g_return_val_if_fail (LRG_IS_CABIN (self), 0);

	return self->people;
}

void
lrg_cabin_set_fault (LrgCabin      *self,
                     LrgCabinFault  fault,
                     gdouble        amount)
{
	g_return_if_fail (LRG_IS_CABIN (self));
	g_return_if_fail ((guint) fault < LRG_CABIN_FAULT_LAST);

	self->faults[fault] = sane (amount, 0.0, 1.0);
}

gdouble
lrg_cabin_get_fault (LrgCabin      *self,
                     LrgCabinFault  fault)
{
	g_return_val_if_fail (LRG_IS_CABIN (self), 0.0);
	g_return_val_if_fail ((guint) fault < LRG_CABIN_FAULT_LAST, 0.0);

	return self->faults[fault];
}

void
lrg_cabin_repair (LrgCabin *self)
{
	g_return_if_fail (LRG_IS_CABIN (self));

	memset (self->faults, 0, sizeof self->faults);
}

gdouble
lrg_cabin_get_dew_point (gdouble temperature,
                         gdouble humidity)
{
	gdouble low = 173.15, high, wants;
	guint   i;

	temperature = sane (temperature, 200.0, 400.0);
	humidity = sane (humidity, 0.0, 1.0);
	/* cooled air shrinks and holds its water closer together: by the pressure of vapour */
	wants = humidity * _lrg_humid_over_water (temperature) * temperature;
	high = temperature;
	for (i = 0; i < 50; i++)
	{
		const gdouble middle = 0.5 * (low + high);

		if (_lrg_humid_over_water (middle) * middle < wants)
			low = middle;
		else
			high = middle;
	}
	return 0.5 * (low + high);
}

/* ==========================================================================
 * State
 * ========================================================================== */

/* all that changes besides the specification */
#define STATES (LRG_CABIN_FAULT_LAST + 5 + 10 + 13)

static void
list_state (LrgCabin  *self,
            gdouble  **out)
{
	LrgCabinOutput *did = &self->did;
	LrgCabinWater  *water = &self->water;
	guint           n = 0, i;

	out[n++] = &self->air;
	out[n++] = &self->trim;
	out[n++] = &self->body;
	out[n++] = &self->pane;
	out[n++] = &self->carbon;
	for (i = 0; i < LRG_CABIN_FAULT_LAST; i++)
		out[n++] = &self->faults[i];
	out[n++] = &water->air;
	out[n++] = &water->carpet;
	out[n++] = &water->coil;
	out[n++] = &water->pane;
	out[n++] = &water->breathed;
	out[n++] = &water->spilled;
	out[n++] = &water->came;
	out[n++] = &water->went;
	out[n++] = &water->drained;
	out[n++] = &water->panes;
	out[n++] = &did->temperature;
	out[n++] = &did->humidity;
	out[n++] = &did->vapour;
	out[n++] = &did->carbon_dioxide;
	out[n++] = &did->trim;
	out[n++] = &did->vent_temperature;
	out[n++] = &did->vent_vapour;
	out[n++] = &did->vent_flow;
	out[n++] = &did->screen_flow;
	out[n++] = &did->fresh;
	out[n++] = &did->heater_watts;
	out[n++] = &did->cooler_watts;
	out[n++] = &did->compressor_watts;
	g_assert (n == STATES);
}

static const gchar *
lrg_cabin_get_state_id (LrgSimStateful *stateful)
{
	return "cabin";
}

static void
lrg_cabin_save_state (LrgSimStateful *stateful,
                      LrgStateBuffer *buffer)
{
	LrgCabin *self = LRG_CABIN (stateful);
	gdouble  *is[STATES];
	guint     i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->spec.people);
	lrg_state_buffer_write_uint32 (buffer, self->people);
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *number_of (&self->spec, i));
	list_state (self, is);
	for (i = 0; i < STATES; i++)
		lrg_state_buffer_write_double (buffer, *is[i]);
}

static gboolean
lrg_cabin_load_state (LrgSimStateful  *stateful,
                      LrgStateBuffer  *buffer,
                      GError         **error)
{
	LrgCabin          *self = LRG_CABIN (stateful);
	g_autoptr(LrgCabin) next = g_object_new (LRG_TYPE_CABIN, NULL);
	const guint32      version = lrg_state_buffer_read_uint32 (buffer);
	gdouble           *is[STATES], *mine[STATES];
	gboolean           good;
	guint              i;

	next->spec.people = lrg_state_buffer_read_uint32 (buffer);
	next->people = lrg_state_buffer_read_uint32 (buffer);
	for (i = 0; i < NUMBERS; i++)
		*number_of (&next->spec, i) = lrg_state_buffer_read_double (buffer);
	list_state (next, is);
	for (i = 0; i < STATES; i++)
		*is[i] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	good = version == STATE_VERSION && find_wrong (&next->spec) == NULL && next->people <= 100;
	for (i = 0; i < 4; i++)
		good = good && *is[i] >= 150.0 && *is[i] <= 500.0;
	good = good && next->carbon >= 0.0 && next->carbon <= 100.0;
	for (i = 0; i < LRG_CABIN_FAULT_LAST; i++)
		good = good && next->faults[i] >= 0.0 && next->faults[i] <= 1.0;
	/* what is there is no less than nothing; the sums and the last output only have to be
	 * numbers */
	for (i = 5 + LRG_CABIN_FAULT_LAST; i < STATES; i++)
		good = good && *is[i] >= (i < 5 + LRG_CABIN_FAULT_LAST + 4 ? 0.0 : -1e9) && *is[i] <= 1e9;
	if (!good)
	{
		g_set_error (error, LRG_CABIN_ERROR, LRG_CABIN_ERROR_STATE, "The state of a cabin is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->spec = next->spec;
	self->people = next->people;
	list_state (self, mine);
	for (i = 0; i < STATES; i++)
		*mine[i] = *is[i];
	return TRUE;
}

static void
lrg_cabin_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_cabin_get_state_id;
	iface->save_state = lrg_cabin_save_state;
	iface->load_state = lrg_cabin_load_state;
}
