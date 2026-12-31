/* lrg-air-gas.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGas.
 *
 * Each room and tank is a volume V with masses m_i and an internal energy U.
 * Its temperature follows from U, its pressure from the ideal gas.  In a step
 *
 *   dm_i = sum of (what flows in - out),   dU = sum of (enthalpy in - out) + Q
 *
 * where the flows are those at the pressures of the end of the step: they are
 * found by Newton's method on the pressures of all rooms at once, because a doorway evens
 * out two rooms in a tenth of a millisecond.  What flows has the mixture and
 * the enthalpy of the room it leaves.  A flow is taken from one side and given
 * to the other as the same number, so mass and energy are kept to rounding
 * whatever Newton's method has left over.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../flame/lrg-burn.h"
#include "lrg-air-gas-private.h"

#define GAS_CONSTANT  8314.462618            /* J/(kmol K) */
#define OUTSIDE       (-1)
#define SMOOTH        0.01                   /* Pa, below which flow is linear */
#define CRITICAL      0.01                   /* of the pressure: where density changes count */
#define CLOSE         1e-8                   /* of the pressure of a room, a thousandth of a pascal: what is left
                                              * over comes in the next step */
#define MOST_OUT      0.25                   /* of the air of a room in one step */
#define N_NODES       7                      /* of a wall */
#define WALL_STEP     0.1                    /* s between looks at the walls; while hot smoke shines on
                                              * them each step has one, or the air would be pumped */
#define MOST_STEPS    1000.0                 /* of a tenth of a second or more in one call */
#define MOST_PARTS    200u                   /* of those in which much air leaves a room, in one call */
#define HOTTEST       20000.0                /* K: beyond it nothing here means anything */
#define DENSEST       1000.0                 /* kg/m3 that can be put into a room */
#define LEAST_AIR     1e-9                   /* of a room that liquid fills up to the ceiling */

typedef struct
{
	gdouble molar;       /* kg/kmol; 0: no gas */
	gdouble cv;          /* J/(kg K) at 0 K of the line through the values of 300 and 2000 K */
	gdouble slope;       /* J/(kg K2) */
	gdouble heat;        /* J/kg of burning, lower value */
	gdouble oxygen;      /* kg of it for a kg */
	gdouble carbon_dioxide;
	gdouble water;
	gdouble lower;       /* limits in air, share of the volume */
	gdouble upper;
	gdouble flame;       /* m/s, laminar */
} Species;

/* Heat capacities: NIST Chemistry WebBook, at 300 K and 2000 K (methane and
 * propane: 300 K and 1000 K).  Limits and flame speeds: Zabetakis, Bureau of
 * Mines Bulletin 627 (1965); chlorine is an oxidiser here only by name. */
#define LINE(cp300, molar, slope) ((cp300) - GAS_CONSTANT / (molar) - 300.0 * (slope))
static const Species species_table[LRG_AIR_N_SPECIES] = {
	{ 28.154, LINE (1031.0, 28.154, 0.150), 0.150, 0, 0, 0, 0, 0, 0, 0 },
	{ 31.998, LINE (918.0, 31.998, 0.155), 0.155, 0, 0, 0, 0, 0, 0, 0 },
	{ 44.010, LINE (846.0, 44.010, 0.309), 0.309, 0, 0, 0, 0, 0, 0, 0 },
	{ 18.015, LINE (1864.0, 18.015, 0.569), 0.569, 0, 0, 0, 0, 0, 0, 0 },
	{ 28.010, LINE (1040.0, 28.010, 0.155), 0.155, 10.10e6, 0.5712, 1.5712, 0.0, 0.125, 0.74, 0.40 },
	{ 16.043, LINE (2226.0, 16.043, 3.0), 3.0, 50.01e6, 3.9890, 2.7432, 2.2459, 0.050, 0.15, 0.40 },
	{ 44.097, LINE (1680.0, 44.097, 3.0), 3.0, 46.35e6, 3.6281, 2.9940, 1.6341, 0.021, 0.095, 0.43 },
	/* its sulphur dioxide is counted as carbon dioxide */
	{ 34.080, LINE (1003.0, 34.080, 0.35), 0.35, 15.20e6, 1.4084, 1.8798, 0.5286, 0.040, 0.44, 0.40 },
	{ 70.906, LINE (479.0, 70.906, 0.03), 0.03, 0, 0, 0, 0, 0, 0, 0 },
	{ 4.0026, LINE (5193.0, 4.0026, 0.0), 0.0, 0, 0, 0, 0, 0, 0, 0 },
	{ 0.0, 750.0, 0.3, 0, 0, 0, 0, 0, 0, 0 },
	{ 0.0, 700.0, 0.0, 0, 0, 0, 0, 0, 0, 0 },
	/* what evaporates of petrol first: 66 kg/kmol (EPA AP-42, table 7.1-2); it burns
	 * as isooctane */
	{ 66.0, LINE (1680.0, 66.0, 2.9), 2.9, 43.7e6, 3.5026, 3.0823, 1.4203, 0.014, 0.076, 0.40 },
	{ 46.069, LINE (1430.0, 46.069, 2.3), 2.3, 26.8e6, 2.0837, 1.9106, 1.1731, 0.033, 0.19, 0.42 }
};

/* What came into a zone that no flow brought, for LrgAirLayers: each thing by
 * itself with its height, for a fire on the floor and a cold plate under the
 * ceiling are not something lukewarm half way up. */
typedef struct
{
	AirGiven one[AIR_MOST_GIVEN];
	guint    n;
	gdouble  to_walls;            /* J/K: h A dt of the walls, and that times their temperature */
	gdouble  to_walls_moment;
	gdouble  to_walls_heat;       /* J that they took */
} Given;

typedef struct
{
	guint    room;                /* 0: a tank */
	guint    tank;                /* its id */
	gdouble  volume;              /* of its air */
	gdouble  liquid;              /* m3 of the room that are full of liquid */
	gboolean fresh;               /* its air is not yet that of a room with liquid in it */
	gdouble  height;              /* of the middle */
	gdouble  mass[LRG_AIR_N_SPECIES];
	gdouble  energy;
	gdouble  flame;               /* radius of a burning ball, < 0: none */
	/* follow from these */
	gdouble  total;
	gdouble  pressure;
	gdouble  temperature;
	gdouble  density;
	gdouble  gamma;
	gdouble  enthalpy;            /* J/kg */
	gdouble  push;                /* what a kg does to the pressure where it goes: cp T */
	gdouble  leaving;             /* kg in this step */
	Given    given;
} Zone;

typedef enum
{
	LINK_OPENING,
	LINK_CRACK,
	LINK_TANK,
	LINK_FAN
} LinkKind;

typedef struct
{
	LinkKind kind;
	gint     a;                   /* zones or OUTSIDE */
	gint     b;
	guint    source;              /* number of the opening or wall, id of a fan or tank */
	gdouble  area;
	gdouble  low;                 /* heights */
	gdouble  high;
	gdouble  up;                  /* 1: b is above a, -1: below, 0: beside */
	gdouble  wind;                /* Pa on the side that is outside */
	gfloat   center[3];
	gfloat   normal[3];
	gdouble  flow;                /* of fans, m3/s */
	gdouble  stop;                /* Pa */
	gdouble  wet[2];              /* height of the liquid on the sides of a and b */
	gdouble  weight;              /* of it, Pa/m; 0 when both are dry */
	/* of the last step */
	gdouble  ab;                  /* kg/s */
	gdouble  ba;
	gdouble  share;               /* of the height that goes from a to b */
	gdouble  drop[2];             /* Pa at low and high */
	gdouble  moved;               /* kg from a to b in all parts of the last call */
	gdouble  moved_heat;          /* and J of enthalpy with it */
} Link;

typedef struct
{
	guint   key[4];               /* rooms and materials of the LrgAirWall */
	gint    a;                    /* zones, OUTSIDE, or G_MININT for nothing */
	gint    b;
	gdouble area;
	gdouble tilt;                 /* normal[1] */
	gdouble node[N_NODES];        /* K */
	gdouble film[2];              /* kg/m2 of water on its sides */
	gdouble capacity[N_NODES];    /* J/(m2 K) */
	gdouble conduct[N_NODES - 1]; /* W/(m2 K) */
} Slab;

typedef enum
{
	THING_SOURCE,
	THING_FAN,
	THING_TANK
} ThingKind;

typedef struct
{
	guint         id;
	ThingKind     kind;
	gfloat        at[3];
	gfloat        to[3];
	LrgAirSpecies species;
	gdouble       rate;            /* kg/s; m3/s of a fan */
	gdouble       temperature;     /* K; Pa of a fan */
	gdouble       watts;
	gdouble       hole;
	gint          zone;            /* a tank's own, where a source is */
	gboolean      told;            /* that there is no air where it is */
	gdouble       grille;          /* m2 of a fan, 0: not known */
	gfloat        middle[3];       /* of that */
	gfloat        ahead[3];        /* where it blows there */
} Thing;

struct _LrgAirGas
{
	GObject             parent_instance;

	LrgAirSnapshot     *snap;
	LrgAirSample        outside;
	Zone                air;           /* the air outside, for one m3 */
	GArray             *zones;         /* those of rooms first */
	GArray             *index;         /* gint: the zone of a room's number, or OUTSIDE */
	GArray             *links;
	GArray             *slabs;
	GArray             *things;
	guint               next_id;
	gdouble             lost_mass[LRG_AIR_N_SPECIES];
	gdouble             lost_energy;
	gdouble             burnt_mass[LRG_AIR_N_SPECIES];     /* what fire made less what it took */
	gdouble             burnt_heat;
	gdouble             wall_time;
	gdouble             stepped;       /* s of the last call */
	gdouble             opening;       /* coefficient of openings */
	gdouble             gravity;
	gboolean            heat_walls;
	gboolean            radiation;
	LrgAirPressureFunc  wind;
	gpointer            wind_data;
	GDestroyNotify      wind_destroy;
	gboolean            wind_new;      /* ask about all openings */
	guint               turn;
	guint               parts;         /* that are left of MOST_PARTS */

	/* for the solver, one number a zone */
	GArray             *work;
	AirLookFunc     look;          /* LrgAirLayers knows its air by height */
	gpointer        look_data;
};

G_DEFINE_FINAL_TYPE (LrgAirGas, lrg_air_gas, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_DISCHARGE,
	PROP_GRAVITY,
	PROP_WALL_HEAT,
	PROP_RADIATION,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * Air
 * ========================================================================== */

GType
lrg_air_species_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_NITROGEN, "LRG_AIR_NITROGEN", "nitrogen" },
			{ LRG_AIR_OXYGEN, "LRG_AIR_OXYGEN", "oxygen" },
			{ LRG_AIR_CARBON_DIOXIDE, "LRG_AIR_CARBON_DIOXIDE", "carbon-dioxide" },
			{ LRG_AIR_WATER_VAPOUR, "LRG_AIR_WATER_VAPOUR", "water-vapour" },
			{ LRG_AIR_CARBON_MONOXIDE, "LRG_AIR_CARBON_MONOXIDE", "carbon-monoxide" },
			{ LRG_AIR_METHANE, "LRG_AIR_METHANE", "methane" },
			{ LRG_AIR_PROPANE, "LRG_AIR_PROPANE", "propane" },
			{ LRG_AIR_HYDROGEN_SULPHIDE, "LRG_AIR_HYDROGEN_SULPHIDE", "hydrogen-sulphide" },
			{ LRG_AIR_CHLORINE, "LRG_AIR_CHLORINE", "chlorine" },
			{ LRG_AIR_HELIUM, "LRG_AIR_HELIUM", "helium" },
			{ LRG_AIR_SOOT, "LRG_AIR_SOOT", "soot" },
			{ LRG_AIR_TRACER, "LRG_AIR_TRACER", "tracer" },
			{ LRG_AIR_PETROL_VAPOUR, "LRG_AIR_PETROL_VAPOUR", "petrol-vapour" },
			{ LRG_AIR_ETHANOL_VAPOUR, "LRG_AIR_ETHANOL_VAPOUR", "ethanol-vapour" },
			{ 0, NULL, NULL }
		};
		GType fresh = g_enum_register_static (g_intern_static_string ("LrgAirSpecies"), values);

		g_once_init_leave (&type, fresh);
	}
	return type;
}

G_DEFINE_BOXED_TYPE (LrgAirSample, lrg_air_sample, lrg_air_sample_copy, lrg_air_sample_free)

LrgAirSample *
lrg_air_sample_copy (const LrgAirSample *sample)
{
	return g_memdup2 (sample, sizeof *sample);
}

void
lrg_air_sample_free (LrgAirSample *sample)
{
	g_free (sample);
}

void
_lrg_air_heat_capacity (const gfloat *content,
                        gdouble       temperature,
                        gdouble      *out_r,
                        gdouble      *out_cv)
{
	guint i;

	*out_r = *out_cv = 0.0;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		const Species *s = &species_table[i];

		if (s->molar > 0.0)
			*out_r += content[i] * GAS_CONSTANT / s->molar;
		*out_cv += content[i] * (s->cv + s->slope * temperature);
	}
}

void
lrg_air_sample_init_standard (LrgAirSample *sample,
                              gdouble       pressure,
                              gdouble       temperature,
                              gdouble       humidity)
{
	const gdouble celsius = temperature - 273.15;
	gdouble       kmol;
	gdouble       wet;
	guint         i;

	g_return_if_fail (sample != NULL);
	memset (sample, 0, sizeof *sample);
	g_return_if_fail (temperature > 0.0 && pressure >= 0.0 && isfinite (temperature) && isfinite (pressure));

	sample->pressure = pressure;
	sample->temperature = (gfloat) temperature;
	kmol = pressure / (GAS_CONSTANT * temperature);
	/* Magnus' formula, the coefficients of Alduchov and Eskridge 1996.  It has a
	 * pole at 30 K, and long before that there is no vapour */
	wet = pressure > 0.0 && celsius > -200.0 && humidity > 0.0
	      ? CLAMP (humidity, 0.0, 1.0) * 610.94 * exp (17.625 * celsius / (celsius + 243.04)) / pressure : 0.0;
	wet = CLAMP (wet, 0.0, 1.0);
	sample->content[LRG_AIR_WATER_VAPOUR] = (gfloat) (kmol * wet * 18.015);
	sample->content[LRG_AIR_OXYGEN] = (gfloat) (kmol * (1.0 - wet) * 0.20946 * 31.998);
	sample->content[LRG_AIR_CARBON_DIOXIDE] = (gfloat) (kmol * (1.0 - wet) * 0.00042 * 44.010);
	sample->content[LRG_AIR_NITROGEN] = (gfloat) (kmol * (1.0 - wet) * 0.79012 * 28.154);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		sample->density += sample->content[i];
}

gdouble
lrg_air_sample_get_fraction (const LrgAirSample *sample,
                             LrgAirSpecies       species)
{
	gdouble sum = 0.0;
	guint   i;

	g_return_val_if_fail (sample != NULL && (guint) species < LRG_AIR_N_SPECIES, 0.0);

	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		if (species_table[i].molar > 0.0)
			sum += sample->content[i] / species_table[i].molar;
	return sum > 0.0 && species_table[species].molar > 0.0
	       ? sample->content[species] / species_table[species].molar / sum : 0.0;
}

gdouble
lrg_air_sample_get_speed_of_sound (const LrgAirSample *sample)
{
	gdouble r;
	gdouble cv;

	g_return_val_if_fail (sample != NULL, 0.0);

	if (sample->density <= 0.0f)
		return 0.0;
	_lrg_air_heat_capacity (sample->content, sample->temperature, &r, &cv);
	return cv > 0.0 ? sqrt ((1.0 + r / cv) * r / sample->density * sample->temperature) : 0.0;
}

gdouble
lrg_air_sample_get_flammability (const LrgAirSample *sample,
                                 gboolean           *out_too_rich)
{
	gdouble fuel = 0.0;
	gdouble lower = 0.0;
	gdouble upper = 0.0;
	gdouble oxygen;
	gdouble inert;
	guint   i;

	g_return_val_if_fail (sample != NULL, 0.0);

	if (out_too_rich != NULL)
		*out_too_rich = FALSE;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		if (species_table[i].lower > 0.0)
		{
			gdouble x = lrg_air_sample_get_fraction (sample, i);

			fuel += x;
			lower += x / species_table[i].lower;
			upper += x / species_table[i].upper;
		}
	if (fuel <= 0.0)
		return 0.0;
	oxygen = lrg_air_sample_get_fraction (sample, LRG_AIR_OXYGEN);
	/* what is not fuel and not the nitrogen that belongs to the oxygen; the
	 * mixture burns as long as that leaves 12 % of oxygen (Zabetakis) */
	inert = oxygen / MAX (1.0 - fuel, 1e-6);
	if (inert < 0.12)
	{
		if (out_too_rich != NULL)
			*out_too_rich = upper > 1.0;
		return 0.0;
	}
	if (out_too_rich != NULL)
		*out_too_rich = upper > 1.0;
	return lower;
}

/* Numbers that a room can be filled with. */
static gboolean
is_air (const LrgAirSample *air)
{
	gboolean any = FALSE;
	guint    i;

	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		if (!(air->content[i] >= 0.0f) || !isfinite (air->content[i]))
			return FALSE;
		any = any || air->content[i] > 0.0f;
	}
	return !any || (air->temperature > 0.0f && isfinite (air->temperature));
}

/* What follows from masses and energy. */
static void
settle (Zone *zone)
{
	gdouble r = 0.0;
	gdouble a = 0.0;
	gdouble b = 0.0;
	gdouble cv;
	guint   i;

	zone->total = 0.0;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		const Species *s = &species_table[i];

		zone->total += zone->mass[i];
		a += zone->mass[i] * s->cv;
		b += zone->mass[i] * s->slope;
		if (s->molar > 0.0)
			r += zone->mass[i] * GAS_CONSTANT / s->molar;
	}
	if (zone->total < 1e-9 * zone->volume || zone->energy <= 0.0)
	{
		/* as good as empty */
		zone->temperature = 2.725;
		zone->pressure = 0.0;
		zone->density = zone->total / zone->volume;
		zone->gamma = 1.4;
		zone->enthalpy = zone->push = 0.0;
		return;
	}
	zone->temperature = b > 0.0 ? 2.0 * zone->energy / (a + sqrt (a * a + 2.0 * b * zone->energy)) : zone->energy / a;
	cv = a + b * zone->temperature;
	zone->density = zone->total / zone->volume;
	if (r < 1e-6 * cv)
	{
		/* only soot is left: that presses on nothing */
		zone->pressure = 0.0;
		zone->gamma = 1.4;
		zone->enthalpy = zone->energy / zone->total;
		zone->push = 0.0;
		return;
	}
	zone->pressure = r * zone->temperature / zone->volume;
	zone->gamma = 1.0 + r / cv;
	zone->enthalpy = (zone->energy + zone->pressure * zone->volume) / zone->total;
	/* as heat capacities grow with the temperature this is not the enthalpy */
	zone->push = zone->gamma / (zone->gamma - 1.0) * r * zone->temperature / zone->total;
}

/* Energy of a kg at a temperature. */
static gdouble
energy_of (guint   species,
           gdouble temperature)
{
	const Species *s = &species_table[species];

	return s->cv * temperature + 0.5 * s->slope * temperature * temperature;
}

static gdouble
enthalpy_of (guint   species,
             gdouble temperature)
{
	const Species *s = &species_table[species];

	return energy_of (species, temperature) + (s->molar > 0.0 ? GAS_CONSTANT / s->molar * temperature : 0.0);
}

/* What a zone holds, to see afterwards what something did to it. */
typedef struct
{
	gdouble mass[LRG_AIR_N_SPECIES];
	gdouble energy;
} ZoneSum;

static void
zone_sum (const Zone *zone,
          ZoneSum    *out)
{
	memcpy (out->mass, zone->mass, sizeof out->mass);
	out->energy = zone->energy;
}

/* Notes what came into a zone from somewhere else than a flow, for the layers
 * (_lrg_air_gas_take_given()).  @height is where that was, or a number that is
 * none when nobody knows.
 *
 * What is of one kind and came in at one height is one entry.  There is always
 * room for the first of each kind; when the rest is full, an entry goes to the
 * nearest one of its kind. */
static void
note_given (Zone          *zone,
            const ZoneSum *before,
            gdouble        height)
{
	Given        *given = &zone->given;
	AirGiven      fresh;
	AirGiven     *best = NULL;
	const gdouble energy = zone->energy - before->energy;
	gdouble       more = 0.0;
	gdouble       less = 0.0;
	gdouble       most = 0.0;
	gdouble       nearest = G_MAXDOUBLE;
	guint         kinds = 0;
	guint         i;
	guint         s;

	memset (&fresh, 0, sizeof fresh);
	fresh.placed = isfinite (height);
	fresh.height = fresh.placed ? height : 0.0;
	fresh.energy = energy;
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		fresh.mass[s] = zone->mass[s] - before->mass[s];
		if (fresh.mass[s] > 0.0)
			more += fresh.mass[s];
		else
			less -= fresh.mass[s];
		if (fabs (fresh.mass[s]) > most)
		{
			most = fabs (fresh.mass[s]);
			fresh.species = s;
		}
	}
	if (more > 0.0 && less > 0.0)
		fresh.kind = AIR_GIVEN_BURNT;
	else if (more > 0.0)
		fresh.kind = AIR_GIVEN_GAS;
	else if (less > 0.0)
		fresh.kind = AIR_GIVEN_TAKEN;
	else if (energy != 0.0)
		fresh.kind = energy > 0.0 ? AIR_GIVEN_HEAT : AIR_GIVEN_COLD;
	else
		return;
	for (i = 0; i < given->n; i++)
	{
		const AirGiven *known = &given->one[i];
		gdouble         apart;

		kinds |= 1u << (2u * known->kind + (known->placed ? 1u : 0u));
		if (known->kind != fresh.kind || known->placed != fresh.placed)
			continue;
		apart = fabs (known->height - fresh.height) + (known->species != fresh.species ? 100.0 : 0.0);
		if (apart < nearest)
		{
			nearest = apart;
			best = &given->one[i];
		}
	}
	if (best == NULL || (nearest > 0.05 && AIR_MOST_GIVEN - given->n > 2u * AIR_GIVEN_N_KINDS - (guint) __builtin_popcount (kinds)))
	{
		given->one[given->n++] = fresh;
		return;
	}
	/* the height of the two is that of the greater part of them */
	{
		gdouble old = fabs (best->energy);
		gdouble now = fabs (energy);

		if (more + less > 0.0)
		{
			old = 0.0;
			for (s = 0; s < LRG_AIR_N_SPECIES; s++)
				old += fabs (best->mass[s]);
			now = more + less;
		}
		best->height += (fresh.height - best->height) * now / MAX (old + now, G_MINDOUBLE);
	}
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		best->mass[s] += fresh.mass[s];
	best->energy += energy;
}

/* Puts @mass kg of @species with @energy joules into a zone, as far as it holds
 * them.  @height: where it comes in, or a number that is none.  Returns the kg
 * that came in. */
/* Fire has changed @zone since @before. */
static void
note_burnt (LrgAirGas     *self,
            const Zone    *zone,
            const ZoneSum *before)
{
	guint s;

	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		self->burnt_mass[s] += zone->mass[s] - before->mass[s];
	self->burnt_heat += zone->energy - before->energy;
}

static gdouble
put (Zone   *zone,
     guint   species,
     gdouble mass,
     gdouble energy,
     gdouble height)
{
	ZoneSum before;
	gdouble a = 0.0;
	gdouble b = 0.0;
	guint   i;

	zone_sum (zone, &before);
	if (mass > 0.0 && zone->total + mass > DENSEST * zone->volume)
	{
		const gdouble some = MAX (DENSEST * zone->volume - zone->total, 0.0);

		energy *= some / mass;
		mass = some;
	}
	zone->mass[species] = MAX (zone->mass[species] + mass, 0.0);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		a += zone->mass[i] * species_table[i].cv;
		b += zone->mass[i] * species_table[i].slope;
	}
	/* a zone that something else made hotter stays so */
	zone->energy = CLAMP (zone->energy + energy, 0.0, MAX (zone->energy, HOTTEST * (a + 0.5 * b * HOTTEST)));
	settle (zone);
	note_given (zone, &before, height);
	return mass;
}

/* Heat for a zone, or cold: that not below 50 K. */
static void
warm (Zone    *zone,
      gdouble  joules,
      gdouble  height)
{
	joules = MAX (joules, MIN (0.0, zone->energy * (50.0 / MAX (zone->temperature, 50.0) - 1.0)));
	(void) put (zone, LRG_AIR_NITROGEN, 0.0, joules, height);
}

/* What burning a kg of @species adds to the energy of a zone: the heat, and
 * the difference of the parts at the 298 K it was measured at. */
static gdouble
heat_of (guint species)
{
	const Species *s = &species_table[species];

	return s->heat + s->carbon_dioxide * energy_of (LRG_AIR_CARBON_DIOXIDE, 298.15)
	       + (1.0 + s->oxygen - s->carbon_dioxide) * energy_of (LRG_AIR_WATER_VAPOUR, 298.15)
	       - s->oxygen * energy_of (LRG_AIR_OXYGEN, 298.15) - energy_of (species, 298.15);
}

static void
fill_zone (Zone               *zone,
           const LrgAirSample *air)
{
	guint i;

	zone->energy = 0.0;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		zone->mass[i] = air->content[i] * zone->volume;
		zone->energy += zone->mass[i] * energy_of (i, air->temperature);
	}
	zone->flame = -1.0;
	settle (zone);
}

/* Air whose pressure is that at 0 m, as it is at the height of the zone. */
static void
fill_level (Zone               *zone,
            const LrgAirSample *air,
            gdouble             gravity)
{
	LrgAirSample there = *air;
	gdouble      scale = air->pressure > 0.0 ? MAX (1.0 - air->density * gravity * zone->height / air->pressure, 0.0) : 1.0;
	guint        i;

	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		there.content[i] = (gfloat) (air->content[i] * scale);
	fill_zone (zone, &there);
}

static void
read_zone (const Zone   *zone,
           LrgAirSample *out)
{
	guint i;

	memset (out, 0, sizeof *out);
	out->pressure = zone->pressure;
	out->temperature = (gfloat) zone->temperature;
	out->density = (gfloat) zone->density;
	out->room = zone->room;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		out->content[i] = (gfloat) (zone->mass[i] / zone->volume);
}

/* ==========================================================================
 * The place
 * ========================================================================== */

static Zone *
zone_at (LrgAirGas *self,
         gint       number)
{
	return number < 0 ? &self->air : &g_array_index (self->zones, Zone, number);
}

static gint
zone_of_room (LrgAirGas *self,
              guint      room)
{
	return room != 0 && room < self->index->len ? g_array_index (self->index, gint, room) : OUTSIDE;
}

static Thing *
find_thing (LrgAirGas *self,
            guint      id)
{
	guint i;

	for (i = 0; i < self->things->len; i++)
		if (g_array_index (self->things, Thing, i).id == id)
			return &g_array_index (self->things, Thing, i);
	return NULL;
}

/* The number of the room at @point.  What stands on a floor or hangs on a wall
 * often has its middle in a solid cell: then it is that of the air beside it,
 * above first; and at the end of a duct that of the first air along @way.  0
 * beyond the grid and where there is only wall, which is told in @out_solid. */
static guint
room_near (LrgAirGas    *self,
           const gfloat *point,
           const gfloat *way,
           gboolean     *out_solid)
{
	static const gint8 beside[6][3] = { { 0, 1, 0 }, { 1, 0, 0 }, { -1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, -1, 0 } };
	const gfloat       h = self->snap != NULL ? lrg_air_snapshot_get_cell_size (self->snap, 0) : 1.0f;
	gfloat             origin[3];
	guint              n[3];
	guint              room;
	guint              far;
	guint              i;
	guint              k;

	*out_solid = FALSE;
	if (self->snap == NULL)
		return 0;
	room = lrg_air_snapshot_get_room_at (self->snap, point);
	if (room != 0)
		return room;
	lrg_air_snapshot_get_origin (self->snap, origin);
	lrg_air_snapshot_get_n_cells (self->snap, 0, n);
	for (k = 0; k < 3; k++)
		if (!(point[k] >= origin[k] && point[k] < origin[k] + h * (gfloat) n[k]))
			return 0;
	/* a duct may end in a thick wall, a thing is no further in than its size */
	for (far = 1; far <= (way != NULL ? 8u : 3u); far++)
		for (i = 0; i < (way != NULL ? 1u : 6u); i++)
		{
			gfloat at[3];

			for (k = 0; k < 3; k++)
				at[k] = point[k] + h * (gfloat) far * (way != NULL ? way[k] : (gfloat) beside[i][k]);
			room = lrg_air_snapshot_get_room_at (self->snap, at);
			if (room != 0)
				return room;
		}
	*out_solid = TRUE;
	return 0;
}

static gint
zone_near (LrgAirGas    *self,
           Thing        *thing,
           const gfloat *point,
           const gfloat *way)
{
	gboolean solid;
	guint    room = room_near (self, point, way, &solid);

	if (solid && !thing->told)
	{
		thing->told = TRUE;
		g_warning ("LrgAirGas: %s %u at (%.2f, %.2f, %.2f) is in something solid, with no air near it",
		           thing->kind == THING_TANK ? "tank" : thing->kind == THING_FAN ? "fan" : "source", thing->id,
		           (gdouble) point[0], (gdouble) point[1], (gdouble) point[2]);
	}
	return zone_of_room (self, room);
}

/* The air of @room of the new place @snap, from what was there before. */
static void
inherit (LrgAirGas        *self,
         LrgAirSnapshot   *snap,
         const LrgAirRoom *room,
         GArray           *before,        /* Zone */
         const GArray     *index,         /* of them */
         Zone             *out)
{
	g_autofree gdouble *weight = g_new0 (gdouble, before->len + 1u);
	const gfloat        edge = lrg_air_snapshot_get_cell_size (snap, 1);
	gfloat              origin[3];
	gint                lo[3];
	gint                hi[3];
	gint                c[3];
	gint                step = 1;
	gdouble             sum = 0.0;
	guint               i;
	guint               k;
	guint               s;

	lrg_air_snapshot_get_origin (snap, origin);
	for (k = 0; k < 3; k++)
	{
		lo[k] = (gint) floorf ((room->min[k] - origin[k]) / edge + 0.5f);
		hi[k] = (gint) floorf ((room->max[k] - origin[k]) / edge + 0.5f);
	}
	while ((gsize) ((hi[0] - lo[0]) / step + 1) * (gsize) ((hi[1] - lo[1]) / step + 1)
	       * (gsize) ((hi[2] - lo[2]) / step + 1) > 20000u)
		step++;
	/* a narrow room can lie between the cells that are looked at */
	for (; sum <= 0.0 && step > 0; step = step > 1 ? 1 : 0)
		for (c[2] = lo[2]; c[2] < hi[2]; c[2] += step)
			for (c[1] = lo[1]; c[1] < hi[1]; c[1] += step)
				for (c[0] = lo[0]; c[0] < hi[0]; c[0] += step)
				{
					LrgAirCell now;
					LrgAirCell then;

					if (!lrg_air_snapshot_get_cell (snap, 1, c[0], c[1], c[2], &now) || now.room != room->id
					    || !lrg_air_snapshot_get_cell (self->snap, 1, c[0], c[1], c[2], &then) || then.room == 0)
						continue;
					i = before->len;
					if (then.room < index->len && g_array_index (index, gint, then.room) != OUTSIDE)
						i = (guint) g_array_index (index, gint, then.room);
					weight[i] += now.volume;
					sum += now.volume;
				}
	if (sum <= 0.0)
	{
		fill_zone (out, &self->outside);
		return;
	}
	memset (out->mass, 0, sizeof out->mass);
	out->energy = 0.0;
	for (i = 0; i <= before->len; i++)
	{
		const Zone *from = i < before->len ? &g_array_index (before, Zone, i) : &self->air;
		gdouble     part = weight[i] / sum * out->volume / from->volume;

		if (part <= 0.0)
			continue;
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			out->mass[s] += part * from->mass[s];
		out->energy += part * from->energy;
	}
	settle (out);
}

static guint
slab_hash (gconstpointer key)
{
	const guint *k = key;

	return ((k[0] * 0x9e3779b1u) ^ k[1]) * 0x85ebca6bu ^ (k[2] << 8 | k[3]);
}

static gboolean
slab_equal (gconstpointer a,
            gconstpointer b)
{
	return memcmp (a, b, 4 * sizeof (guint)) == 0;
}

static void
make_slab (LrgAirGas        *self,
           const LrgAirWall *wall,
           GHashTable       *before)      /* Slab, by key */
{
	LrgAirMaterial *material[2];
	Slab            slab;
	gdouble         thick = MAX (wall->thickness, 0.002f);
	gdouble         width[N_NODES];
	gdouble         sum = 0.0;
	gfloat          conduct[2] = { 1.0f, 1.0f };
	gfloat          density[2] = { 1000.0f, 1000.0f };
	gfloat          heat[2] = { 1000.0f, 1000.0f };
	guint           i;

	memset (&slab, 0, sizeof slab);
	slab.key[0] = wall->room_a;
	slab.key[1] = wall->room_b;
	slab.key[2] = wall->material_a;
	slab.key[3] = wall->material_b;
	slab.area = wall->area;
	slab.tilt = wall->normal[1];
	slab.a = zone_of_room (self, wall->room_a);
	slab.b = wall->room_b == 0 ? G_MININT : zone_of_room (self, wall->room_b);
	if (slab.a == OUTSIDE && slab.b < 0)
		return;
	material[0] = lrg_air_snapshot_get_material (self->snap, wall->material_a);
	material[1] = lrg_air_snapshot_get_material (self->snap, wall->material_b);
	for (i = 0; i < 2; i++)
		if (material[i] != NULL)
			lrg_air_material_get_thermal (material[i], &conduct[i], &density[i], &heat[i]);
	if (material[1] == NULL)
	{
		conduct[1] = conduct[0];
		density[1] = density[0];
		heat[1] = heat[0];
	}
	/* thin at the surfaces, where heat arrives */
	for (i = 0; i < N_NODES; i++)
	{
		width[i] = wall->room_b == 0 ? pow (2.0, i) : pow (3.0, MIN (i, N_NODES - 1u - i));
		sum += width[i];
	}
	for (i = 0; i < N_NODES; i++)
	{
		guint side = 2u * i + 1u > N_NODES ? 1u : 0u;

		width[i] *= thick / sum;
		slab.capacity[i] = width[i] * density[side] * heat[side];
	}
	for (i = 0; i + 1u < N_NODES; i++)
	{
		guint here = 2u * i + 1u > N_NODES ? 1u : 0u;
		guint next = 2u * i + 3u > N_NODES ? 1u : 0u;

		slab.conduct[i] = 1.0 / (0.5 * width[i] / conduct[here] + 0.5 * width[i + 1u] / conduct[next]);
	}
	for (i = 0; i < N_NODES; i++)
	{
		gdouble a = zone_at (self, slab.a)->temperature;
		gdouble b = slab.b == G_MININT ? a : zone_at (self, slab.b)->temperature;

		slab.node[i] = a + (b - a) * (i + 0.5) / N_NODES;
	}
	{
		const Slab *old = g_hash_table_lookup (before, slab.key);

		if (old != NULL)
		{
			memcpy (slab.node, old->node, sizeof slab.node);
			memcpy (slab.film, old->film, sizeof slab.film);
		}
	}
	g_array_append_val (self->slabs, slab);
}

/* Which zones things are in, and the ways of tanks and fans. */
static void
place_things (LrgAirGas *self)
{
	guint i;

	for (i = self->links->len; i > 0; i--)
	{
		LinkKind kind = g_array_index (self->links, Link, i - 1u).kind;

		if (kind == LINK_TANK || kind == LINK_FAN)
			g_array_remove_index (self->links, i - 1u);
	}
	for (i = 0; i < self->things->len; i++)
	{
		Thing *thing = &g_array_index (self->things, Thing, i);
		Link   link;
		guint  k;

		memset (&link, 0, sizeof link);
		link.source = thing->id;
		link.low = link.high = thing->at[1];
		memcpy (link.center, thing->at, sizeof link.center);
		link.normal[1] = 1.0f;
		switch (thing->kind)
		{
		case THING_TANK:
		{
			guint z;

			for (z = 0; z < self->zones->len; z++)
				if (g_array_index (self->zones, Zone, z).tank == thing->id)
					thing->zone = (gint) z;
			link.kind = LINK_TANK;
			link.a = thing->zone;
			link.b = zone_near (self, thing, thing->at, NULL);
			link.area = thing->hole;
			break;
		}
		case THING_FAN:
		{
			gfloat way[3] = { thing->to[0] - thing->at[0], thing->to[1] - thing->at[1], thing->to[2] - thing->at[2] };
			gfloat length = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
			gfloat back[3];

			link.kind = LINK_FAN;
			for (k = 0; length > 0.0f && k < 3; k++)
				link.normal[k] = way[k] / length;
			/* what ends in a wall goes on through it */
			for (k = 0; k < 3; k++)
				back[k] = -link.normal[k];
			link.a = zone_near (self, thing, thing->at, length > 0.0f ? back : NULL);
			link.b = zone_near (self, thing, thing->to, length > 0.0f ? link.normal : NULL);
			link.high = thing->to[1];
			link.flow = thing->rate;
			link.stop = thing->temperature;
			/* a grille with 5 m/s */
			link.area = MAX (thing->rate / 5.0, 1e-4);
			if (thing->grille > 0.0)
			{
				link.area = thing->grille;
				memcpy (link.center, thing->middle, sizeof link.center);
				memcpy (link.normal, thing->ahead, sizeof link.normal);
			}
			break;
		}
		case THING_SOURCE:
		default:
			thing->zone = zone_near (self, thing, thing->at, NULL);
			continue;
		}
		if (link.a != link.b)
			g_array_append_val (self->links, link);
	}
	self->wind_new = TRUE;
}

void
lrg_air_gas_set_snapshot (LrgAirGas      *self,
                          LrgAirSnapshot *snapshot)
{
	g_autoptr(GArray)     zones = NULL;
	g_autoptr(GArray)     index = NULL;
	g_autoptr(GArray)     slabs = NULL;
	g_autoptr(GHashTable) known = g_hash_table_new (slab_hash, slab_equal);
	gdouble               had[LRG_AIR_N_SPECIES];
	gdouble               has[LRG_AIR_N_SPECIES];
	gdouble               energy;
	gdouble               now;
	guint                 i;
	guint                 k;

	g_return_if_fail (LRG_IS_AIR_GAS (self));
	if (snapshot == self->snap)
		return;

	lrg_air_gas_get_total (self, had, &energy);
	zones = self->zones;
	index = self->index;
	slabs = self->slabs;
	for (i = 0; i < slabs->len; i++)
		g_hash_table_add (known, &g_array_index (slabs, Slab, i));
	self->index = g_array_new (FALSE, TRUE, sizeof (gint));
	self->zones = g_array_new (FALSE, TRUE, sizeof (Zone));
	self->slabs = g_array_new (FALSE, TRUE, sizeof (Slab));
	g_array_set_size (self->links, 0);
	for (i = 0; snapshot != NULL && i < lrg_air_snapshot_get_n_rooms (snapshot); i++)
	{
		const LrgAirRoom *room = lrg_air_snapshot_get_room (snapshot, i);
		const Zone       *old = NULL;
		Zone              zone;

		if (room->outside || room->volume <= 0.0f)
			continue;
		if (room->id < index->len && g_array_index (index, gint, room->id) != OUTSIDE)
			old = &g_array_index (zones, Zone, g_array_index (index, gint, room->id));
		memset (&zone, 0, sizeof zone);
		if (old != NULL)
			zone = *old;
		zone.room = room->id;
		if (old == NULL || self->snap == NULL || fabs (old->volume + old->liquid - room->volume) >= 0.02 * room->volume)
		{
			/* another room: how much liquid is in it is not known yet */
			zone.liquid = 0.0;
			zone.fresh = TRUE;
		}
		zone.volume = MAX (room->volume - zone.liquid, LEAST_AIR * room->volume);
		zone.height = 0.5 * (room->min[1] + room->max[1]);
		if (old == NULL)
			zone.flame = -1.0;
		if (self->snap == NULL)
			fill_level (&zone, &self->outside, self->gravity);
		else if (old != NULL && fabs (old->volume + old->liquid - room->volume) < 0.02 * room->volume)
		{
			/* a door in its frame: the cells of the grid are no pistons */
			gdouble scale = zone.volume / old->volume;

			for (k = 0; k < LRG_AIR_N_SPECIES; k++)
				zone.mass[k] *= scale;
			zone.energy *= scale;
			settle (&zone);
		}
		else
			inherit (self, snapshot, room, zones, index, &zone);
		while (self->index->len <= room->id)
		{
			const gint none = OUTSIDE;

			g_array_append_val (self->index, none);
		}
		g_array_index (self->index, gint, room->id) = (gint) self->zones->len;
		g_array_append_val (self->zones, zone);
	}
	for (i = 0; i < zones->len; i++)
		if (g_array_index (zones, Zone, i).room == 0)
			g_array_append_val (self->zones, g_array_index (zones, Zone, i));
	/* rooms that open to the outside lose their air to it, and where a wall was
	 * there is air now: the balance is kept with the outside */
	if (self->snap != NULL)
	{
		lrg_air_gas_get_total (self, has, &now);
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			self->lost_mass[k] += had[k] - has[k];
		self->lost_energy += energy - now;
	}
	if (snapshot != NULL)
		lrg_air_snapshot_ref (snapshot);
	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	self->snap = snapshot;

	for (i = 0; snapshot != NULL && i < lrg_air_snapshot_get_n_openings (snapshot); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snapshot, i);
		Link                 link;

		memset (&link, 0, sizeof link);
		link.a = zone_of_room (self, o->room_a);
		link.b = zone_of_room (self, o->room_b);
		if (link.a == link.b || o->area <= 0.0f)
			continue;
		link.kind = LINK_OPENING;
		link.source = i;
		link.area = o->area;
		link.low = o->min[1];
		link.high = o->max[1];
		link.up = o->normal[1] > 0.7f ? 1.0 : o->normal[1] < -0.7f ? -1.0 : 0.0;
		memcpy (link.center, o->center, sizeof link.center);
		memcpy (link.normal, o->normal, sizeof link.normal);
		g_array_append_val (self->links, link);
	}
	for (i = 0; snapshot != NULL && i < lrg_air_snapshot_get_n_walls (snapshot); i++)
	{
		const LrgAirWall *wall = lrg_air_snapshot_get_wall (snapshot, i);
		Link              link;

		if (wall->room_a == wall->room_b)
			continue;
		make_slab (self, wall, known);
		if (wall->leakage <= 0.0f || wall->room_b == 0)
			continue;
		memset (&link, 0, sizeof link);
		link.a = zone_of_room (self, wall->room_a);
		link.b = zone_of_room (self, wall->room_b);
		if (link.a == link.b)
			continue;
		link.kind = LINK_CRACK;
		link.source = i;
		link.area = wall->leakage;
		link.low = wall->min[1];
		link.high = wall->max[1];
		link.up = wall->normal[1] > 0.7f ? 1.0 : wall->normal[1] < -0.7f ? -1.0 : 0.0;
		memcpy (link.center, wall->center, sizeof link.center);
		memcpy (link.normal, wall->normal, sizeof link.normal);
		g_array_append_val (self->links, link);
	}
	place_things (self);
}

/* ==========================================================================
 * Flow
 * ========================================================================== */

/* The flow through a square metre with coefficient 1, from @p with @density to
 * @p - @drop: isentropic, and no more than at the speed of sound. */
static gdouble
squeeze (gdouble p,
         gdouble density,
         gdouble gamma,
         gdouble drop)
{
	gdouble ratio = p > 0.0 ? MAX (1.0 - drop / p, 0.0) : 1.0;
	gdouble choked = pow (2.0 / (gamma + 1.0), gamma / (gamma - 1.0));

	if (p <= 0.0)
		return 0.0;
	ratio = MAX (ratio, choked);
	return sqrt (2.0 * gamma / (gamma - 1.0) * p * density * (pow (ratio, 2.0 / gamma) - pow (ratio, (gamma + 1.0) / gamma)));
}

/* The integrals of sqrt (drop) and of its derivative over the part of the
 * height where @sign x drop is above 0; drop goes from @d0 to @d1. */
static void
integrate_head (gdouble  d0,
                gdouble  d1,
                gdouble  height,
                gdouble *out_flow,
                gdouble *out_slope)
{
	gdouble hi = MAX (MAX (d0, d1), 0.0);
	gdouble lo = MAX (MIN (d0, d1), 0.0);
	gdouble steep = fabs (d1 - d0) / height;

	*out_flow = 2.0 / 3.0 * (hi * sqrt (hi) - lo * sqrt (lo)) / steep;
	*out_slope = (sqrt (hi) - sqrt (lo)) / steep;
}

/* An opening that liquid stands before.  Air gets to it only where its own side is
 * dry, and out of it on the other side only against the liquid that covers it there:
 * then it bubbles up through that. */
static void
flooded_flow (LrgAirGas  *self,
              Link       *link,
              gdouble     pa,
              gdouble     pb,
              gdouble     c,
              gdouble    *out_slope_ab,
              gdouble    *out_slope_ba)
{
	const gdouble tall = link->high - link->low;
	guint         way;

	link->share = 0.0;
	for (way = 0; way < 2; way++)
	{
		const Zone   *from = zone_at (self, way == 0 ? link->a : link->b);
		const Zone   *to = zone_at (self, way == 0 ? link->b : link->a);
		const gdouble p = (way == 0 ? pa : pb) - self->gravity * from->density * (link->high - from->height);
		const gdouble q = (way == 0 ? pb : pa) - self->gravity * to->density * (link->high - to->height)
		                  + link->weight * MAX (link->wet[1u - way] - link->high, 0.0);
		const gdouble dry = tall > 1e-3 ? CLAMP ((link->high - link->wet[way]) / tall, 0.0, 1.0)
		                                : (link->wet[way] < link->high ? 1.0 : 0.0);
		const gdouble drop = p - q;
		gdouble       flow;
		gdouble       slope;

		if (drop <= 0.0 || dry <= 0.0 || p <= 0.0)
			continue;
		flow = c * link->area * dry * squeeze (p, from->density, from->gamma, drop) * sqrt (drop / (drop + SMOOTH));
		slope = MAX (flow / drop, 0.0);
		if (way == 0)
		{
			link->ab = flow;
			link->share = 1.0;
			*out_slope_ab = slope;
		}
		else
		{
			link->ba = flow;
			*out_slope_ba = slope;
		}
	}
}

/* kg/s both ways through @link with pressures @pa and @pb in the middle of its
 * zones, and how they change with pa - pb. */
static void
link_flow (LrgAirGas  *self,
           Link       *link,
           gdouble     pa,
           gdouble     pb,
           gdouble    *out_slope_ab,
           gdouble    *out_slope_ba)
{
	const Zone *a = zone_at (self, link->a);
	const Zone *b = zone_at (self, link->b);
	gdouble     d0;
	gdouble     d1;
	gdouble     mean;
	gdouble     height = link->high - link->low;
	gdouble     c = link->kind == LINK_TANK ? 0.61 : self->opening;
	gdouble     low = link->low;
	gdouble     area = link->area;

	link->ab = link->ba = 0.0;
	*out_slope_ab = *out_slope_ba = 0.0;
	if (link->a == OUTSIDE)
		pa += link->wind;
	if (link->b == OUTSIDE)
		pb += link->wind;
	if (link->kind == LINK_FAN)
	{
		/* at its two ends, less the weight of the air in the duct */
		gdouble against = pb - self->gravity * b->density * (link->high - b->height)
		                  - pa + self->gravity * a->density * (link->low - a->height)
		                  + self->gravity * a->density * (link->high - link->low);
		gdouble push = CLAMP (1.0 - against / link->stop, 0.0, 2.0);

		link->share = 1.0;
		link->ab = a->density * link->flow * push;
		*out_slope_ab = push > 0.0 && push < 2.0 ? a->density * link->flow / link->stop : 0.0;
		return;
	}
	if (link->weight > 0.0)
	{
		const gdouble wet = MAX (link->wet[0], link->wet[1]);

		if (wet >= link->high - 1e-3)
		{
			flooded_flow (self, link, pa, pb, c, out_slope_ab, out_slope_ba);
			return;
		}
		if (wet > low)
		{
			/* what the liquid leaves of it */
			area *= (link->high - wet) / height;
			low = wet;
			height = link->high - low;
		}
	}
	d0 = pa - pb - self->gravity * (a->density * (low - a->height) - b->density * (low - b->height));
	d1 = pa - pb - self->gravity * (a->density * (link->high - a->height) - b->density * (link->high - b->height));
	if (link->kind == LINK_TANK)
		d0 = d1 = pa - pb;
	mean = 0.5 * (d0 + d1);
	link->drop[0] = d0;
	link->drop[1] = d1;
	link->share = mean > 0.0 ? 1.0 : 0.0;
	if (fabs (mean) > CRITICAL * MAX (pa, pb))
	{
		const Zone *from = mean > 0.0 ? a : b;
		gdouble     p = mean > 0.0 ? pa : pb;
		/* the density the zone has when its pressure has gone that way */
		gdouble     density = from->pressure > 0.0 ? from->density * pow (p / from->pressure, 1.0 / from->gamma) : 0.0;
		gdouble     flow = c * area * squeeze (p, density, from->gamma, fabs (mean));

		if (mean > 0.0)
		{
			link->ab = flow;
			*out_slope_ab = MAX (0.5 * flow / mean, p > 0.0 ? 0.8 * flow / p : 0.0);
		}
		else
		{
			link->ba = flow;
			*out_slope_ba = MAX (-0.5 * flow / mean, p > 0.0 ? 0.8 * flow / p : 0.0);
		}
		return;
	}
	if (link->up != 0.0 || height < 1e-3 || fabs (d1 - d0) < 1e-3 * fabs (mean) + 1e-9)
	{
		/* the same all over */
		gdouble     density = mean > 0.0 ? a->density : b->density;
		gdouble     soft = pow (mean * mean + SMOOTH * SMOOTH, 0.25);
		gdouble     k = c * area * sqrt (2.0 * density);
		gdouble     flow = k * mean / soft;
		gdouble     slope = k / soft * (1.0 - 0.5 * mean * mean / (mean * mean + SMOOTH * SMOOTH));
		const Zone *above = link->up > 0.0 ? b : a;
		const Zone *below = link->up > 0.0 ? a : b;

		if (mean > 0.0)
		{
			link->ab = flow;
			*out_slope_ab = slope;
		}
		else
		{
			link->ba = -flow;
			*out_slope_ba = slope;
		}
		/* heavy air over light air changes places: Cooper, NISTIR 89-4052,
		 * with the 0.055 of Epstein 1988 */
		if (link->up != 0.0 && above->density > below->density)
		{
			gdouble middle = 0.5 * (above->density + below->density);
			gdouble across = 2.0 * sqrt (area / G_PI);
			gdouble pull = self->gravity * (above->density - below->density) * pow (across, 5.0);
			gdouble flood = 0.754 * 0.754 * pull / (2.0 * area * area);
			gdouble both = middle * 0.055 * sqrt (pull / middle) * MAX (1.0 - fabs (mean) / MAX (flood, 1e-12), 0.0);

			link->ab += both;
			link->ba += both;
			link->share = link->ab / MAX (link->ab + link->ba, 1e-12);
		}
		return;
	}
	{
		gdouble k = c * area / height;
		gdouble flow;
		gdouble slope;

		integrate_head (d0, d1, height, &flow, &slope);
		link->ab = k * sqrt (2.0 * a->density) * flow;
		*out_slope_ab = k * sqrt (2.0 * a->density) * slope;
		integrate_head (-d0, -d1, height, &flow, &slope);
		link->ba = k * sqrt (2.0 * b->density) * flow;
		*out_slope_ba = k * sqrt (2.0 * b->density) * slope;
		if ((d0 > 0.0) != (d1 > 0.0))
		{
			gdouble at = d0 / (d0 - d1);

			link->share = d0 > 0.0 ? at : 1.0 - at;
		}
	}
}

/* The flows at pressures @p of all zones, and what is left over of the work
 * V dp / (gamma - 1) of each: @rest.  Returns the largest of it against the energy. */
static gdouble
flows_at (LrgAirGas     *self,
          const gdouble *p,
          gdouble        dt,
          gdouble       *rest,
          gdouble       *diagonal,
          gdouble       *coupling)
{
	gdouble worst = 0.0;
	guint   i;

	for (i = 0; i < self->zones->len; i++)
	{
		const Zone *z = &g_array_index (self->zones, Zone, i);

		diagonal[i] = z->volume / (z->gamma - 1.0);
		rest[i] = -diagonal[i] * (p[i] - z->pressure);
	}
	for (i = 0; i < self->links->len; i++)
	{
		Link       *link = &g_array_index (self->links, Link, i);
		const Zone *a = zone_at (self, link->a);
		const Zone *b = zone_at (self, link->b);
		gdouble     slope_ab;
		gdouble     slope_ba;
		gdouble     heat;

		link_flow (self, link, link->a == OUTSIDE ? a->pressure : p[link->a],
		           link->b == OUTSIDE ? b->pressure : p[link->b], &slope_ab, &slope_ba);
		heat = dt * (link->ab * a->push - link->ba * b->push);
		coupling[i] = dt * (slope_ab * a->push + slope_ba * b->push);
		if (link->a != OUTSIDE)
		{
			rest[link->a] -= heat;
			diagonal[link->a] += coupling[i];
		}
		if (link->b != OUTSIDE)
		{
			rest[link->b] += heat;
			diagonal[link->b] += coupling[i];
		}
	}
	for (i = 0; i < self->zones->len; i++)
	{
		const Zone *z = &g_array_index (self->zones, Zone, i);
		/* what was empty is measured by what comes into it */
		gdouble     scale = z->volume / (z->gamma - 1.0) * MAX (MAX (z->pressure, p[i]), 1.0);

		worst = MAX (worst, fabs (rest[i]) / scale);
	}
	return worst;
}

/* Solves (diagonal, -coupling) x = rest by conjugate gradients. */
static void
solve_step (LrgAirGas     *self,
            const gdouble *rest,
            const gdouble *diagonal,
            const gdouble *coupling,
            gdouble       *x,
            gdouble       *r,
            gdouble       *q,
            gdouble       *w)
{
	const guint n = self->zones->len;
	gdouble     rho = 0.0;
	gdouble     first;
	guint       turn;
	guint       i;

	for (i = 0; i < n; i++)
	{
		x[i] = 0.0;
		r[i] = rest[i];
		q[i] = r[i] / diagonal[i];
		rho += r[i] * q[i];
	}
	first = rho;
	for (turn = 0; turn < 4u * n + 20u && rho > 1e-12 * first && rho > 0.0; turn++)
	{
		gdouble alpha = 0.0;
		gdouble next = 0.0;

		for (i = 0; i < n; i++)
			w[i] = diagonal[i] * q[i];
		for (i = 0; i < self->links->len; i++)
		{
			const Link *link = &g_array_index (self->links, Link, i);

			if (link->a == OUTSIDE || link->b == OUTSIDE)
				continue;
			w[link->a] -= coupling[i] * q[link->b];
			w[link->b] -= coupling[i] * q[link->a];
		}
		for (i = 0; i < n; i++)
			alpha += q[i] * w[i];
		if (alpha <= 0.0)
			break;
		alpha = rho / alpha;
		for (i = 0; i < n; i++)
		{
			x[i] += alpha * q[i];
			r[i] -= alpha * w[i];
			next += r[i] * r[i] / diagonal[i];
		}
		for (i = 0; i < n; i++)
			q[i] = r[i] / diagonal[i] + next / rho * q[i];
		rho = next;
	}
}

/* Sources, flames and heat of one step.  They come before the flow. */
static void
apply_things (LrgAirGas *self,
              gdouble    dt)
{
	guint i;

	for (i = 0; i < self->things->len; i++)
	{
		const Thing *thing = &g_array_index (self->things, Thing, i);
		Zone        *z;
		gdouble      in;

		if (thing->kind != THING_SOURCE || thing->zone < 0)
			continue;
		z = zone_at (self, thing->zone);
		in = MAX (thing->rate * dt, -z->mass[thing->species]);
		(void) put (z, thing->species, in, in * enthalpy_of (thing->species, in >= 0.0 ? thing->temperature : z->temperature),
		            (gdouble) thing->at[1]);
		if (thing->watts != 0.0)
			warm (z, thing->watts * dt, (gdouble) thing->at[1]);
	}
	for (i = 0; i < self->zones->len; i++)
	{
		Zone   *z = &g_array_index (self->zones, Zone, i);
		ZoneSum before;
		gdouble radius;
		gdouble part;
		gdouble speed = 0.0;
		gdouble fuel = 0.0;
		guint   s;

		if (z->flame < 0.0)
			continue;
		zone_sum (z, &before);
		/* the ball grows by the speed of the flame against the gas that it
		 * blows up, 7.5 times as large */
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			if (species_table[s].heat > 0.0)
			{
				speed += z->mass[s] * species_table[s].flame;
				fuel += z->mass[s];
			}
		radius = z->flame + (fuel > 0.0 ? 7.5 * speed / fuel : 3.0) * dt;
		/* what the shell between the two takes of what is left */
		part = 4.0 / 3.0 * G_PI * (pow (radius, 3.0) - pow (z->flame, 3.0))
		       / MAX (z->volume - 4.0 / 3.0 * G_PI * pow (z->flame, 3.0), 1e-9);
		part = CLAMP (part, 0.0, 1.0);
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		{
			const Species *kind = &species_table[s];
			gdouble        burnt;

			if (kind->heat <= 0.0 || z->mass[s] <= 0.0)
				continue;
			burnt = MIN (part * z->mass[s], z->mass[LRG_AIR_OXYGEN] / kind->oxygen);
			z->mass[s] -= burnt;
			z->mass[LRG_AIR_OXYGEN] -= burnt * kind->oxygen;
			z->mass[LRG_AIR_CARBON_DIOXIDE] += burnt * kind->carbon_dioxide;
			z->mass[LRG_AIR_WATER_VAPOUR] += burnt * (1.0 + kind->oxygen - kind->carbon_dioxide);
			z->energy += burnt * heat_of (s);
		}
		z->flame = part >= 1.0 || fuel < 1e-9 * z->total ? -1.0 : radius;
		note_burnt (self, z, &before);
		settle (z);
		note_given (z, &before, (gdouble) NAN);
	}
}

/* One step no longer than @dt; returns how long it was. */
static gdouble
advance (LrgAirGas *self,
         gdouble    dt)
{
	const guint n = self->zones->len;
	gdouble    *p;
	gdouble    *rest;
	gdouble    *diagonal;
	gdouble    *x;
	gdouble    *try;
	gdouble    *work;
	gdouble    *coupling;
	gdouble     error;
	guint       turn;
	guint       i;
	guint       s;

	g_array_set_size (self->work, 8u * n + 2u * self->links->len + 8u);
	p = (gdouble *) (gpointer) self->work->data;
	rest = p + n;
	diagonal = rest + n;
	x = diagonal + n;
	try = x + n;
	work = try + n;
	coupling = work + 3u * n;
	for (;;)
	{
		gdouble most = 0.0;

		for (i = 0; i < n; i++)
			p[i] = g_array_index (self->zones, Zone, i).pressure;
		error = flows_at (self, p, dt, rest, diagonal, coupling);
		for (turn = 0; turn < 40u && error > CLOSE; turn++)
		{
			const gdouble had = error;
			gdouble       step = 1.0;
			guint         half;

			solve_step (self, rest, diagonal, coupling, x, work, work + n, work + 2u * n);
			for (half = 0; half < 10u; half++, step *= 0.5)
			{
				gdouble now;

				for (i = 0; i < n; i++)
					try[i] = MAX (p[i] + step * x[i], 0.2 * p[i]);
				now = flows_at (self, try, dt, rest, diagonal, coupling);
				/* near a root the flow goes with sqrt (dp), whose Newton step
				 * is twice as long as it should be: from one side to the
				 * other and back for ever.  So it has to bring something. */
				if (now < (1.0 - 0.3 * step) * error || half == 9u)
				{
					error = now;
					break;
				}
			}
			memcpy (p, try, n * sizeof *p);
			if (half == 9u && error > 0.99 * had)
				break;             /* a corner of a fan, say */
		}
		/* in a shorter step the rooms count for more against what is between
		 * them, and it does get there */
		if (error > 1e-6 && dt > 1e-6 && self->parts > 0)
		{
			self->parts--;
			dt *= 0.25;
			continue;
		}
		for (i = 0; i < n; i++)
			g_array_index (self->zones, Zone, i).leaving = 0.0;
		for (i = 0; i < self->links->len; i++)
		{
			const Link *link = &g_array_index (self->links, Link, i);

			if (link->a != OUTSIDE)
				zone_at (self, link->a)->leaving += link->ab * dt;
			if (link->b != OUTSIDE)
				zone_at (self, link->b)->leaving += link->ba * dt;
		}
		for (i = 0; i < n; i++)
		{
			const Zone *z = &g_array_index (self->zones, Zone, i);

			if (z->total > 0.0 && z->pressure > 1.0)
				most = MAX (most, z->leaving / z->total);
		}
		/* what goes round between large openings and small rooms a thousand times
		 * a second need not be followed for ever: longer steps are stable too */
		if (most <= MOST_OUT || dt < 1e-6 || self->parts == 0)
			break;
		self->parts--;
		dt *= MAX (0.9 * MOST_OUT / most, 0.1);
	}
	/* A room with next to nothing in it gives no more than it has.  One that a storm
	 * goes through in a step too long to follow it gives less, and gets less as well:
	 * only the one or the other would fill it up. */
	for (i = 0; i < n; i++)
	{
		const Zone *z = &g_array_index (self->zones, Zone, i);

		work[i] = z->leaving > 0.6 * z->total ? 0.6 * z->total / z->leaving : 1.0;
	}
	for (i = 0; i < self->links->len; i++)
	{
		Link         *link = &g_array_index (self->links, Link, i);
		const gdouble a = link->a != OUTSIDE ? work[link->a] : 1.0;
		const gdouble b = link->b != OUTSIDE ? work[link->b] : 1.0;
		const gdouble through = MIN (link->a != OUTSIDE && zone_at (self, link->a)->pressure > 1.0 ? a : 1.0,
		                             link->b != OUTSIDE && zone_at (self, link->b)->pressure > 1.0 ? b : 1.0);

		link->ab *= MIN (a, through);
		link->ba *= MIN (b, through);
	}

	/* move it: all of it leaves with what the zones held before */
	{
		g_autofree gdouble *change = g_new0 (gdouble, (n + 1u) * (LRG_AIR_N_SPECIES + 1u));

		for (i = 0; i < self->links->len; i++)
		{
			Link  *link = &g_array_index (self->links, Link, i);
			guint  way;

			link->moved += dt * (link->ab - link->ba);
			link->moved_heat += dt * (link->ab * zone_at (self, link->a)->enthalpy - link->ba * zone_at (self, link->b)->enthalpy);
			for (way = 0; way < 2; way++)
			{
				gint        from = way == 0 ? link->a : link->b;
				gint        to = way == 0 ? link->b : link->a;
				const Zone *z = zone_at (self, from);
				gdouble     kg = dt * (way == 0 ? link->ab : link->ba);
				gdouble    *out = change + (from == OUTSIDE ? n : (guint) from) * (LRG_AIR_N_SPECIES + 1u);
				gdouble    *in = change + (to == OUTSIDE ? n : (guint) to) * (LRG_AIR_N_SPECIES + 1u);

				if (kg <= 0.0 || z->total <= 0.0)
					continue;
				for (s = 0; s < LRG_AIR_N_SPECIES; s++)
				{
					gdouble part = kg * z->mass[s] / z->total;

					out[s] -= part;
					in[s] += part;
				}
				out[LRG_AIR_N_SPECIES] -= kg * z->enthalpy;
				in[LRG_AIR_N_SPECIES] += kg * z->enthalpy;
			}
		}
		for (i = 0; i < n; i++)
		{
			Zone          *z = &g_array_index (self->zones, Zone, i);
			const gdouble *c = change + i * (LRG_AIR_N_SPECIES + 1u);

			for (s = 0; s < LRG_AIR_N_SPECIES; s++)
				z->mass[s] = MAX (z->mass[s] + c[s], 0.0);
			z->energy = MAX (z->energy + c[LRG_AIR_N_SPECIES], 0.0);
			settle (z);
		}
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			self->lost_mass[s] += change[n * (LRG_AIR_N_SPECIES + 1u) + s];
		self->lost_energy += change[n * (LRG_AIR_N_SPECIES + 1u) + LRG_AIR_N_SPECIES];
	}
	return dt;
}

/* W/(m2 K) from still air to a surface: Walton 1983 (TARP).  @up is where the
 * wall lies from the air. */
static gdouble
to_surface (gdouble air,
            gdouble surface,
            gdouble up)
{
	gdouble d = cbrt (fabs (air - surface));

	if (fabs (up) < 0.3)
		return 1.31 * d;
	/* air that a ceiling cools sinks from it and makes way for more, air that a
	 * floor cools stays on it */
	return (air > surface) == (up > 0.0) ? 9.482 * d / (7.283 - fabs (up)) : 1.81 * d / (1.382 + fabs (up));
}

/* W/(m2 K) over a step in which the air of a room does not become colder or warmer than the
 * wall: a film of it under a ceiling takes on its temperature at once. */
static gdouble
no_further (gdouble capacity,       /* of the air, J/K */
            gdouble h,
            gdouble area,
            gdouble dt)
{
	const gdouble share = h * area * dt / MAX (capacity, 1e-30);

	/* in a room with more air than that nothing changes */
	return share < 0.1 ? h : h * (1.0 - exp (0.1 - share) * 0.9) / share;
}

/* W/m2 K that hot smoke in @zone shines on a wall of @surface K, over what it gives by touching
 * it: grey gas as thick as the room is wide (Hottel), against a wall that is black in the
 * infrared, which all but metal are. */
static gdouble
shines_on (const Zone *zone,
           gdouble     surface)
{
	const gdouble t = zone->temperature;

	if (!(zone->volume > 0.0) || !(MAX (t, surface) > 330.0))
		return 0.0;
	return (1.0 - lrg_burn_get_layer_share (0.6 * lrg_det_cbrt (zone->volume), zone->mass[LRG_AIR_SOOT] / zone->volume)) * 5.670e-8 * (t * t + surface * surface) * (t + surface);
}

static void
heat_walls (LrgAirGas *self,
            gdouble    dt)
{
	guint i;
	guint k;

	for (i = 0; i < self->slabs->len; i++)
	{
		Slab   *slab = &g_array_index (self->slabs, Slab, i);
		Zone   *a = zone_at (self, slab->a);
		Zone   *b = slab->b == G_MININT ? NULL : zone_at (self, slab->b);
		gdouble ha = a->pressure > 0.0 ? to_surface (a->temperature, slab->node[0], slab->tilt) * a->density / 1.2 : 0.0;
		gdouble hb = b != NULL && b->pressure > 0.0
		             ? to_surface (b->temperature, slab->node[N_NODES - 1], -slab->tilt) * b->density / 1.2 : 0.0;
		const gdouble holds[2] = { a->energy / MAX (a->temperature, 1.0), b != NULL ? b->energy / MAX (b->temperature, 1.0) : 0.0 };
		gdouble up[N_NODES];
		gdouble t[N_NODES];
		gdouble heat;

		if (self->radiation && slab->a != OUTSIDE && a->pressure > 0.0)
			ha += shines_on (a, slab->node[0]);
		if (self->radiation && b != NULL && slab->b != OUTSIDE && b->pressure > 0.0)
			hb += shines_on (b, slab->node[N_NODES - 1]);
		/* wind keeps outer walls at the air's temperature more or less */
		if (slab->a == OUTSIDE && a->pressure > 0.0)
			ha = MAX (ha, 15.0);
		if (slab->b == OUTSIDE && b->pressure > 0.0)
			hb = MAX (hb, 15.0);
		if (slab->a != OUTSIDE)
			ha = no_further (holds[0], ha, slab->area, dt);
		if (b != NULL && slab->b != OUTSIDE)
			hb = no_further (holds[1], hb, slab->area, dt);
		for (k = 0; k < N_NODES; k++)
		{
			gdouble c = slab->capacity[k] / dt;
			gdouble below = k > 0 ? slab->conduct[k - 1u] : ha;
			gdouble above = k + 1u < N_NODES ? slab->conduct[k] : hb;
			gdouble d = c + below + above;
			gdouble r = c * slab->node[k];

			if (k == 0)
				r += ha * a->temperature;
			if (k + 1u == N_NODES && b != NULL)
				r += hb * b->temperature;
			if (k > 0)
			{
				d -= below * up[k - 1u];
				r += below * t[k - 1u];
			}
			up[k] = above / d;
			t[k] = r / d;
		}
		for (k = N_NODES - 1u; k > 0; k--)
			t[k - 1u] += up[k - 1u] * t[k];
		heat = ha * (a->temperature - t[0]) * slab->area * dt;
		if (slab->a != OUTSIDE)
		{
			heat = MIN (heat, 0.5 * a->energy);
			a->energy -= heat;
			a->given.to_walls_heat += heat;
			a->given.to_walls += ha * slab->area * dt;
			a->given.to_walls_moment += ha * slab->area * dt * t[0];
			self->lost_energy += heat;
			settle (a);
		}
		heat = b != NULL ? hb * (b->temperature - t[N_NODES - 1]) * slab->area * dt : 0.0;
		if (b != NULL && slab->b != OUTSIDE)
		{
			heat = MIN (heat, 0.5 * b->energy);
			b->energy -= heat;
			b->given.to_walls_heat += heat;
			b->given.to_walls += hb * slab->area * dt;
			b->given.to_walls_moment += hb * slab->area * dt * t[N_NODES - 1];
			self->lost_energy += heat;
			settle (b);
		}
		memcpy (slab->node, t, sizeof slab->node);
	}
}

void
lrg_air_gas_step (LrgAirGas *self,
                  gdouble    dt)
{
	gdouble longest;
	guint   stride;
	guint   i;

	g_return_if_fail (LRG_IS_AIR_GAS (self));
	g_return_if_fail (dt >= 0.0 && isfinite (dt));

	dt = MIN (dt, LRG_AIR_GAS_LONGEST_STEP);
	longest = MAX (dt / MOST_STEPS, 0.1);
	self->parts = MOST_PARTS;

	self->stepped = dt;
	for (i = 0; i < self->links->len; i++)
		g_array_index (self->links, Link, i).moved = g_array_index (self->links, Link, i).moved_heat = 0.0;

	/* in a town the wind at an opening is that of up to three steps before */
	stride = self->wind_new ? 1u : CLAMP (self->links->len / 400u, 1u, 4u);
	self->turn++;
	self->wind_new = FALSE;
	for (i = self->turn % stride; self->wind != NULL && i < self->links->len; i += stride)
	{
		Link  *link = &g_array_index (self->links, Link, i);
		gfloat out[3];
		guint  k;

		if (link->a != OUTSIDE && link->b != OUTSIDE)
			continue;
		for (k = 0; k < 3; k++)
			out[k] = link->a == OUTSIDE ? -link->normal[k] : link->normal[k];
		link->wind = self->wind (link->center, out, self->wind_data);
		if (!isfinite (link->wind))
			link->wind = 0.0;
	}
	while (dt > 1e-9)
	{
		gdouble step = MIN (dt, longest);
		gdouble done = 0.0;

		for (i = 0; i < self->zones->len; i++)
			if (g_array_index (self->zones, Zone, i).flame >= 0.0)
				step = MIN (step, 0.005);
		apply_things (self, step);
		while (step - done > 1e-9)
			done += advance (self, step - done);
		self->wall_time += step;
		if (self->heat_walls && self->wall_time >= (self->radiation ? 1e-6 : WALL_STEP - 1e-9))
		{
			heat_walls (self, self->wall_time);
			self->wall_time = 0.0;
		}
		dt -= step;
	}
}

/* ==========================================================================
 * For LrgBond: what passes between air and liquid
 * ========================================================================== */

gboolean
_lrg_air_species_get_burning (guint    species,
                              gdouble *out_oxygen,
                              gdouble *out_carbon_dioxide)
{
	*out_oxygen = species_table[species].oxygen;
	*out_carbon_dioxide = species_table[species].carbon_dioxide;
	return species_table[species].heat > 0.0;
}

LrgAirSnapshot *
_lrg_air_gas_ref_snapshot (LrgAirGas *self)
{
	return self->snap != NULL ? lrg_air_snapshot_ref (self->snap) : NULL;
}

void
_lrg_air_mix (const gdouble *mass,
              gdouble        energy,
              gdouble        volume,
              AirMix        *out)
{
	Zone zone;

	memset (&zone, 0, sizeof zone);
	zone.volume = volume;
	zone.energy = energy;
	memcpy (zone.mass, mass, sizeof zone.mass);
	settle (&zone);
	memcpy (out->mass, zone.mass, sizeof out->mass);
	out->volume = volume;
	out->energy = zone.energy;
	out->total = zone.total;
	out->pressure = zone.pressure;
	out->temperature = zone.temperature;
	out->density = zone.density;
	out->gamma = zone.gamma;
	out->enthalpy = zone.enthalpy;
	out->height = 0.0;
	out->liquid = 0.0;
}

gboolean
_lrg_air_gas_get_mix (LrgAirGas *self,
                      guint      room,
                      AirMix    *out)
{
	const gint  number = zone_of_room (self, room);
	const Zone *z = zone_at (self, number);

	_lrg_air_mix (z->mass, z->energy, z->volume, out);
	out->height = number == OUTSIDE ? 0.0 : z->height;
	out->liquid = number == OUTSIDE ? 0.0 : z->liquid;
	return number != OUTSIDE;
}

gboolean
_lrg_air_gas_exchange (LrgAirGas     *self,
                       guint          room,
                       gdouble        height,
                       const gdouble *mass,
                       gdouble        energy)
{
	const gint number = zone_of_room (self, room);
	Zone      *z = zone_at (self, number);
	ZoneSum    before;
	guint      i;

	if (number == OUTSIDE)
	{
		for (i = 0; mass != NULL && i < LRG_AIR_N_SPECIES; i++)
			self->lost_mass[i] += mass[i];
		self->lost_energy += energy;
		return FALSE;
	}
	zone_sum (z, &before);
	for (i = 0; mass != NULL && i < LRG_AIR_N_SPECIES; i++)
		z->mass[i] = MAX (z->mass[i] + mass[i], 0.0);
	z->energy = MAX (z->energy + energy, 0.0);
	settle (z);
	note_given (z, &before, height);
	return TRUE;
}

gdouble
_lrg_air_gas_look_at (LrgAirGas *self,
                      guint      room,
                      gdouble    height,
                      gdouble    kg,
                      gdouble   *out_mass)
{
	const gint  number = zone_of_room (self, room);
	const Zone *z = zone_at (self, number);
	gdouble     enthalpy;
	guint       i;

	if (number != OUTSIDE && self->look != NULL && isfinite (height) &&
	    self->look (room, height, out_mass, &enthalpy, self->look_data))
	{
		for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		{
			out_mass[i] *= kg;
			/* a thin layer that has not enough of it: the room gives the rest */
			if (out_mass[i] > 0.5 * z->mass[i])
				break;
		}
		if (i == LRG_AIR_N_SPECIES && kg * enthalpy < 0.5 * z->energy)
			return kg * enthalpy;
	}
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		out_mass[i] = z->total > 0.0 ? kg * z->mass[i] / z->total : 0.0;
	return kg * z->enthalpy;
}

gboolean
_lrg_air_gas_get_mix_at (LrgAirGas *self,
                         guint      room,
                         gdouble    height,
                         AirMix    *out)
{
	const gboolean finite = _lrg_air_gas_get_mix (self, room, out);
	gdouble        part[LRG_AIR_N_SPECIES];
	gdouble        enthalpy;
	gdouble        temperature = out->temperature;
	const gdouble  high = out->height;
	const gdouble  liquid = out->liquid;
	gdouble        r;
	guint          i;

	if (!finite || self->look == NULL || !isfinite (height) || !(out->pressure > 0.0)
	    || !self->look (room, height, part, &enthalpy, self->look_data))
		return finite;
	r = _lrg_air_gas_constant (part);
	if (!(r > 0.0))
		return finite;
	for (i = 0; i < 12; i++)
		temperature = _lrg_air_temperature_of (part, MAX (enthalpy - r * temperature, 0.0));
	if (!(temperature > 0.0) || !isfinite (temperature))
		return finite;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		part[i] *= out->pressure * out->volume / (r * temperature);
	_lrg_air_mix (part, _lrg_air_energy_of (part, temperature), out->volume, out);
	out->height = high;
	out->liquid = liquid;
	return TRUE;
}

void
_lrg_air_gas_set_look (LrgAirGas   *self,
                       AirLookFunc  func,
                       gpointer     data)
{
	self->look = func;
	self->look_data = data;
}

void
_lrg_air_gas_drop_look (LrgAirGas *self,
                        gpointer   data)
{
	/* somebody else may have come after @data */
	if (self->look_data != data)
		return;
	self->look = NULL;
	self->look_data = NULL;
}

gdouble
_lrg_air_gas_set_liquid (LrgAirGas *self,
                         guint      room,
                         gdouble    volume)
{
	const gint    number = zone_of_room (self, room);
	Zone         *z = zone_at (self, number);
	const gdouble whole = z->volume + z->liquid;
	ZoneSum       sum;
	gboolean      fresh;
	gdouble       before;
	gdouble       had;
	guint         i;

	if (number == OUTSIDE)
		return 0.0;
	zone_sum (z, &sum);
	fresh = z->fresh;
	z->fresh = FALSE;
	if (fabs (volume - z->liquid) < 1e-12 * whole)
		return 0.0;
	/* the air is what the liquid leaves; it takes up the work that is done on it */
	before = z->volume;
	z->liquid = MAX (volume, 0.0);
	z->volume = MAX (whole - z->liquid, LEAST_AIR * whole);
	z->liquid = whole - z->volume;
	had = z->energy;
	if (fresh)
	{
		/* it was filled as if it were dry */
		const gdouble less = 1.0 - z->volume / before;

		for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		{
			self->lost_mass[i] += less * z->mass[i];
			z->mass[i] -= less * z->mass[i];
		}
		self->lost_energy += less * z->energy;
		z->energy -= less * z->energy;
		settle (z);
		note_given (z, &sum, (gdouble) NAN);
		return 0.0;
	}
	if (z->pressure > 0.0)
		z->energy = MIN (z->energy * pow (before / z->volume, z->gamma - 1.0), MAX (z->energy, z->total * energy_of (0, HOTTEST)));
	settle (z);
	note_given (z, &sum, (gdouble) NAN);
	return z->energy - had;
}

void
_lrg_air_gas_flood (LrgAirGas    *self,
                    AirFloodFunc  func,
                    gpointer      data)
{
	guint i;

	for (i = 0; i < self->links->len; i++)
	{
		Link *link = &g_array_index (self->links, Link, i);

		link->weight = 0.0;
		if (func != NULL && (link->kind == LINK_OPENING || link->kind == LINK_CRACK))
			link->weight = func (link->center, link->normal, link->low, link->high, link->wet, data);
	}
}

void
_lrg_air_gas_visit_walls (LrgAirGas   *self,
                          AirWallFunc  func,
                          gpointer     data)
{
	guint i;
	guint side;

	for (i = 0; i < self->slabs->len; i++)
	{
		Slab *slab = &g_array_index (self->slabs, Slab, i);

		for (side = 0; side < 2; side++)
		{
			const gint zone = side == 0 ? slab->a : slab->b;
			AirWall    wall;
			gdouble    heat;

			if (zone < 0)
				continue;
			wall.room = zone_at (self, zone)->room;
			wall.area = slab->area;
			wall.up = side == 0 ? slab->tilt : -slab->tilt;
			wall.material = slab->key[2u + side];
			wall.temperature = slab->node[side == 0 ? 0 : N_NODES - 1];
			wall.capacity = slab->capacity[side == 0 ? 0 : N_NODES - 1];
			wall.film = slab->film[side];
			heat = func (&wall, data);
			slab->film[side] = wall.film;
			slab->node[side == 0 ? 0 : N_NODES - 1] += heat / (wall.capacity * wall.area);
			/* walls belong to the balance as what has left the air */
			self->lost_energy += heat;
		}
	}
}

/* ==========================================================================
 * Reading
 * ========================================================================== */

gboolean
lrg_air_gas_get_flow (LrgAirGas *self,
                      guint      opening,
                      gdouble   *out_a_to_b,
                      gdouble   *out_b_to_a)
{
	guint i;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self), FALSE);

	if (out_a_to_b != NULL)
		*out_a_to_b = 0.0;
	if (out_b_to_a != NULL)
		*out_b_to_a = 0.0;
	if (self->snap == NULL || opening >= lrg_air_snapshot_get_n_openings (self->snap))
		return FALSE;
	for (i = 0; i < self->links->len; i++)
	{
		const Link *link = &g_array_index (self->links, Link, i);

		if (link->kind != LINK_OPENING || link->source != opening)
			continue;
		if (out_a_to_b != NULL)
			*out_a_to_b = link->ab;
		if (out_b_to_a != NULL)
			*out_b_to_a = link->ba;
	}
	return TRUE;
}

gboolean
lrg_air_gas_get_room (LrgAirGas    *self,
                      guint         room,
                      LrgAirSample *out_air)
{
	const LrgAirRoom *r;
	gint              zone;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && out_air != NULL, FALSE);

	zone = zone_of_room (self, room);
	read_zone (zone_at (self, zone), out_air);
	if (zone != OUTSIDE)
		return TRUE;
	r = self->snap != NULL ? lrg_air_snapshot_find_room (self->snap, room) : NULL;
	out_air->room = room;
	out_air->outside = TRUE;
	return r != NULL;
}

gboolean
lrg_air_gas_get_tank (LrgAirGas    *self,
                      guint         tank,
                      LrgAirSample *out_air,
                      gdouble      *out_rate)
{
	const Thing *thing;
	guint        i;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && out_air != NULL, FALSE);

	thing = find_thing (self, tank);
	if (out_rate != NULL)
		*out_rate = 0.0;
	if (thing == NULL || thing->kind != THING_TANK)
	{
		memset (out_air, 0, sizeof *out_air);
		return FALSE;
	}
	read_zone (zone_at (self, thing->zone), out_air);
	for (i = 0; out_rate != NULL && i < self->links->len; i++)
	{
		const Link *link = &g_array_index (self->links, Link, i);

		if (link->kind == LINK_TANK && link->source == tank)
			*out_rate = link->ab - link->ba;
	}
	return TRUE;
}

void
lrg_air_gas_get_total (LrgAirGas *self,
                       gdouble   *out_mass,
                       gdouble   *out_energy)
{
	guint i;
	guint s;

	g_return_if_fail (LRG_IS_AIR_GAS (self));

	if (out_mass != NULL)
		memcpy (out_mass, self->lost_mass, sizeof self->lost_mass);
	if (out_energy != NULL)
		*out_energy = self->lost_energy;
	for (i = 0; i < self->zones->len; i++)
	{
		const Zone *z = &g_array_index (self->zones, Zone, i);

		for (s = 0; out_mass != NULL && s < LRG_AIR_N_SPECIES; s++)
			out_mass[s] += z->mass[s];
		if (out_energy != NULL)
			*out_energy += z->energy;
	}
}

/* ==========================================================================
 * The picture for other threads
 * ========================================================================== */

static void
add_streams (LrgAirGas *self,
             GArray    *streams)
{
	guint i;
	guint k;

	for (i = 0; i < self->links->len; i++)
	{
		const Link *link = &g_array_index (self->links, Link, i);
		guint       way;

		if (link->kind == LINK_CRACK)
			continue;
		for (way = 0; way < 2; way++)
		{
			const Zone *from = zone_at (self, way == 0 ? link->a : link->b);
			const Zone *to = zone_at (self, way == 0 ? link->b : link->a);
			gdouble     kg = way == 0 ? link->ab : link->ba;
			gdouble     share = way == 0 ? link->share : 1.0 - link->share;
			gdouble     height = link->kind == LINK_FAN ? 0.0 : link->high - link->low;
			AirStream   s;

			if (kg <= 0.0 || from->density <= 0.0)
				continue;
			share = CLAMP (share, 0.02, 1.0);
			s.from = from->room;
			s.to = to->room;
			s.area = (gfloat) (link->area * share);
			s.flow = (gfloat) (kg / from->density);
			/* through the narrowest place behind the edge */
			s.speed = s.flow / (s.area * (link->kind == LINK_FAN ? 1.0f : (gfloat) self->opening));
			s.speed = MIN (s.speed, 340.0f);
			for (k = 0; k < 3; k++)
			{
				s.center[k] = link->center[k];
				s.normal[k] = way == 0 ? link->normal[k] : -link->normal[k];
			}
			/* the part above or below the height where nothing flows */
			if (share < 1.0 && link->up == 0.0 && height > 0.0)
			{
				gboolean below = way == 0 ? link->drop[0] > link->drop[1] : link->drop[0] < link->drop[1];

				s.center[1] = (gfloat) (below ? link->low + 0.5 * share * height : link->high - 0.5 * share * height);
			}
			g_array_append_val (streams, s);
		}
	}
}

AirGasState *
_lrg_air_gas_state_new (LrgAirGas *self)
{
	AirGasState      *state = g_new0 (AirGasState, 1);
	g_autoptr(GArray) streams = g_array_new (FALSE, FALSE, sizeof (AirStream));
	guint             pass;
	guint             i;

	state->outside = self->outside;
	state->gravity = (gfloat) self->gravity;
	if (self->snap == NULL)
		return state;
	state->snap = lrg_air_snapshot_ref (self->snap);
	state->n_rooms = lrg_air_snapshot_get_n_rooms (self->snap);
	state->rooms = g_new0 (LrgAirSample, state->n_rooms + 1u);
	state->height = g_new0 (gfloat, state->n_rooms + 1u);
	state->first = g_new0 (guint, state->n_rooms + 2u);
	for (i = 0; i < state->n_rooms; i++)
		state->n_index = MAX (state->n_index, lrg_air_snapshot_get_room (self->snap, i)->id + 1u);
	state->index = g_new0 (guint, state->n_index + 1u);
	for (i = 0; i < state->n_rooms; i++)
	{
		state->rooms[i] = self->outside;
		state->rooms[i].room = lrg_air_snapshot_get_room (self->snap, i)->id;
		state->index[state->rooms[i].room] = i + 1u;
	}
	for (i = 0; i < self->zones->len; i++)
	{
		const Zone *z = &g_array_index (self->zones, Zone, i);

		if (z->room == 0 || z->room >= state->n_index || state->index[z->room] == 0)
			continue;
		read_zone (z, &state->rooms[state->index[z->room] - 1u]);
		state->height[state->index[z->room] - 1u] = (gfloat) z->height;
	}
	add_streams (self, streams);
	state->n_streams = streams->len;
	state->by_room = g_new0 (guint, 2u * streams->len + 1u);
	/* count, then fill: rooms by index */
	for (pass = 0; pass < 2; pass++)
	{
		for (i = 0; i < streams->len; i++)
		{
			const AirStream *s = &g_array_index (streams, AirStream, i);
			guint            side;

			for (side = 0; side < 2; side++)
			{
				guint room = side == 0 ? s->from : s->to;
				guint at = room < state->n_index ? state->index[room] : 0;

				if (at == 0)
					continue;
				at--;
				if (pass == 0)
					state->first[at + 1u]++;
				else
					state->by_room[state->first[at]++] = i;
			}
		}
		if (pass == 0)
			for (i = 0; i < state->n_rooms; i++)
				state->first[i + 1u] += state->first[i];
	}
	/* the second pass moved each start to the next one's */
	memmove (state->first + 1, state->first, state->n_rooms * sizeof *state->first);
	state->first[0] = 0;
	state->streams = (AirStream *) (gpointer) g_array_free (g_steal_pointer (&streams), FALSE);
	return state;
}

void
_lrg_air_gas_state_free (AirGasState *self)
{
	if (self == NULL)
		return;
	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	g_free (self->rooms);
	g_free (self->index);
	g_free (self->height);
	g_free (self->first);
	g_free (self->by_room);
	g_free (self->streams);
	g_free (self);
}

/* What a stream does at @point of the room it comes into or leaves. */
static void
add_stream (const AirStream *s,
            guint            room,
            const gfloat    *point,
            gfloat          *velocity)
{
	gfloat way[3];
	gfloat along = 0.0f;
	gfloat far = 0.0f;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		way[k] = point[k] - s->center[k];
		along += way[k] * s->normal[k];
		far += way[k] * way[k];
	}
	if (s->from == room)
	{
		/* drawn from the half space in front of the opening */
		gfloat speed = s->flow / (2.0f * (gfloat) G_PI * (far + s->area / (2.0f * (gfloat) G_PI)));
		gfloat length = sqrtf (far);
		gfloat near = MIN (length / MAX (0.5f * sqrtf (s->area), 1e-3f), 1.0f);

		/* right at it straight through */
		for (k = 0; k < 3; k++)
			velocity[k] += speed * (length > 1e-4f ? -near * way[k] / length : 0.0f) + speed * (1.0f - near) * s->normal[k];
	}
	else if (along > 0.0f)
	{
		/* a round free jet (Pope, Turbulent Flows, 5.1): the core of it ends
		 * after 6.8 sqrt (area), then the speed falls with the distance and
		 * the width grows by 0.113 of it */
		gfloat side = sqrtf (MAX (far - along * along, 0.0f));
		gfloat core = 6.84f * sqrtf (s->area);
		gfloat radius = sqrtf (s->area / (gfloat) G_PI);
		gfloat flat = along < core ? radius * (1.0f - along / core) : 0.0f;
		gfloat width = 0.113f * along + 0.02f;
		gfloat r = MAX (side - flat, 0.0f) / width;
		gfloat speed;

		if (r > 3.0f)
			return;
		speed = s->speed * (along < core ? 1.0f : core / along) * expf (-r * r);
		for (k = 0; k < 3; k++)
			velocity[k] += speed * s->normal[k];
	}
}

gboolean
_lrg_air_gas_state_sample (const AirGasState *self,
                           const gfloat      *point,
                           LrgAirSample      *out)
{
	guint room;
	guint at;
	guint i;

	*out = self->outside;
	out->outside = TRUE;
	out->room = 0;
	at = G_MAXUINT;
	if (self->snap != NULL)
	{
		gfloat origin[3];
		guint  n[3];
		gfloat h = lrg_air_snapshot_get_cell_size (self->snap, 0);
		guint  k;

		room = lrg_air_snapshot_get_room_at (self->snap, point);
		if (room == 0)
		{
			/* in a wall, or beyond the grid */
			lrg_air_snapshot_get_origin (self->snap, origin);
			lrg_air_snapshot_get_n_cells (self->snap, 0, n);
			for (k = 0; k < 3; k++)
				if (point[k] < origin[k] || point[k] >= origin[k] + h * (gfloat) n[k])
					break;
			if (k == 3)
				return FALSE;
		}
		if (room != 0 && room < self->n_index && self->index[room] != 0)
			at = self->index[room] - 1u;
	}
	if (at != G_MAXUINT)
	{
		*out = self->rooms[at];
		for (i = self->first[at]; !out->outside && i < self->first[at + 1u]; i++)
			add_stream (&self->streams[self->by_room[i]], out->room, point, out->velocity);
	}
	/* heavier further down */
	if (out->pressure > 0.0)
		out->pressure = MAX (out->pressure - out->density * self->gravity
		                     * (point[1] - (at != G_MAXUINT ? self->height[at] : 0.0f)), 0.0);
	return TRUE;
}

gboolean
lrg_air_gas_get_velocity (LrgAirGas    *self,
                          const gfloat *point,
                          gfloat       *out)
{
	AirGasState *state;
	LrgAirSample sample;
	gboolean     there;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && point != NULL && out != NULL, FALSE);

	state = _lrg_air_gas_state_new (self);
	there = _lrg_air_gas_state_sample (state, point, &sample) && !sample.outside;
	memset (out, 0, 3 * sizeof *out);
	if (there)
		memcpy (out, sample.velocity, sizeof sample.velocity);
	_lrg_air_gas_state_free (state);
	return there;
}

/* ==========================================================================
 * Changing it
 * ========================================================================== */

void
lrg_air_gas_set_outside (LrgAirGas          *self,
                         const LrgAirSample *air)
{
	g_return_if_fail (LRG_IS_AIR_GAS (self) && air != NULL);
	g_return_if_fail (air->pressure >= 0.0 && isfinite (air->pressure) && (air->pressure <= 0.0 || is_air (air)));

	self->outside = *air;
	self->outside.outside = TRUE;
	self->outside.room = 0;
	memset (self->outside.velocity, 0, sizeof self->outside.velocity);
	memset (&self->air, 0, sizeof self->air);
	self->air.volume = 1.0;
	if (air->pressure > 0.0)
		fill_zone (&self->air, air);
	else
		settle (&self->air);
	self->outside.pressure = self->air.pressure;
}

void
lrg_air_gas_get_outside (LrgAirGas    *self,
                         LrgAirSample *out_air)
{
	g_return_if_fail (LRG_IS_AIR_GAS (self) && out_air != NULL);
	*out_air = self->outside;
}

void
lrg_air_gas_set_wind_func (LrgAirGas          *self,
                           LrgAirPressureFunc  func,
                           gpointer            user_data,
                           GDestroyNotify      destroy)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_GAS (self));

	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	self->wind = func;
	self->wind_data = user_data;
	self->wind_destroy = destroy;
	for (i = 0; i < self->links->len; i++)
		g_array_index (self->links, Link, i).wind = 0.0;
	self->wind_new = TRUE;
}

gboolean
lrg_air_gas_fill (LrgAirGas          *self,
                  guint               room,
                  const LrgAirSample *air)
{
	gboolean any = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && air != NULL && is_air (air), FALSE);

	for (i = 0; i < self->zones->len; i++)
	{
		Zone *z = &g_array_index (self->zones, Zone, i);

		if (z->room != 0 && (room == 0 || z->room == room))
		{
			if (room == 0)
				fill_level (z, air, self->gravity);
			else
				fill_zone (z, air);
			any = TRUE;
		}
	}
	for (i = 0; i < self->slabs->len; i++)
	{
		Slab *slab = &g_array_index (self->slabs, Slab, i);
		guint k;

		/* the walls of a place that is set up are as warm as its air */
		if (room == 0 || slab->key[0] == room || slab->key[1] == room)
			for (k = 0; k < N_NODES; k++)
			{
				gdouble a = zone_at (self, slab->a)->temperature;
				gdouble b = slab->b == G_MININT ? a : zone_at (self, slab->b)->temperature;

				slab->node[k] = a + (b - a) * (k + 0.5) / N_NODES;
			}
	}
	return any;
}

void
_lrg_air_gas_put_air (LrgAirGas          *self,
                      guint               room,
                      const LrgAirSample *air)
{
	const gint number = zone_of_room (self, room);

	if (number != OUTSIDE && is_air (air))
		fill_zone (zone_at (self, number), air);
}

/* One side of a wall in a text: the number of its room in a list, "out", or "-"
 * where there is nothing; NULL for a room that is not in the list. */
static gchar *
name_side (LrgAirGas   *self,
           guint        room,
           const guint *rooms,
           guint        n_rooms)
{
	guint i;

	if (room == 0)
		return g_strdup ("-");
	if (zone_of_room (self, room) == OUTSIDE)
		return g_strdup ("out");
	for (i = 0; i < n_rooms; i++)
		if (rooms[i] == room)
			return g_strdup_printf ("%u", i);
	return NULL;
}

/* One to a line, whatever a game calls it. */
static gchar *
name_material (LrgAirGas *self,
               guint      number)
{
	LrgAirMaterial *material = lrg_air_snapshot_get_material (self->snap, number);
	const gchar    *name = material != NULL ? lrg_air_material_get_name (material) : NULL;

	return g_strescape (name != NULL ? name : "", NULL);
}

/* What a wall is called in a text, seen from its side @first: rooms and materials
 * have other numbers on another run, but the rooms are the same places and the
 * materials have names. */
static gchar *
name_slab (LrgAirGas   *self,
           const Slab  *slab,
           guint        first,
           const guint *rooms,
           guint        n_rooms)
{
	const guint       other = 1u - first;
	g_autofree gchar *near = name_side (self, slab->key[first], rooms, n_rooms);
	g_autofree gchar *far = name_side (self, slab->key[other], rooms, n_rooms);
	g_autofree gchar *near_of = name_material (self, slab->key[2u + first]);
	g_autofree gchar *far_of = name_material (self, slab->key[2u + other]);

	return near != NULL && far != NULL ? g_strdup_printf ("%s %s %s|%s", near, far, near_of, far_of) : NULL;
}

gchar *
_lrg_air_gas_walls_to_text (LrgAirGas   *self,
                            const guint *rooms,
                            guint        n_rooms)
{
	GString *text = g_string_new (NULL);
	gchar    one[G_ASCII_DTOSTR_BUF_SIZE];
	guint    i;
	guint    k;

	for (i = 0; i < self->slabs->len; i++)
	{
		const Slab       *slab = &g_array_index (self->slabs, Slab, i);
		g_autofree gchar *name = name_slab (self, slab, 0, rooms, n_rooms);

		if (name == NULL)
			continue;
		for (k = 0; k < 2; k++)
			g_string_append_printf (text, "%s ", g_ascii_formatd (one, sizeof one, "%.9g", slab->film[k]));
		for (k = 0; k < N_NODES; k++)
			g_string_append_printf (text, "%s ", g_ascii_formatd (one, sizeof one, "%.9g", slab->node[k]));
		g_string_append_printf (text, "%s\n", name);
	}
	return g_string_free (text, FALSE);
}

void
_lrg_air_gas_walls_from_text (LrgAirGas   *self,
                              const guint *rooms,
                              guint        n_rooms,
                              const gchar *text)
{
	g_autoptr(GHashTable) known = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, g_free);     /* gdouble[], by name */
	g_auto(GStrv)         lines = g_strsplit (text, "\n", -1);
	guint                 i;
	guint                 k;
	guint                 first;

	for (i = 0; lines[i] != NULL; i++)
	{
		g_autofree gdouble *v = g_new (gdouble, 2u + N_NODES);
		gchar              *at = lines[i];
		gboolean            good = TRUE;

		for (k = 0; k < 2u + N_NODES && good; k++)
		{
			gchar *end = NULL;

			v[k] = g_ascii_strtod (at, &end);
			/* a file may be damaged; a room takes 20000 K at most, a film 1000 kg */
			good = end != at && *end == ' ' && (k < 2 ? v[k] >= 0.0 && v[k] <= 1e3 : v[k] >= 1.0 && v[k] <= 2e4);
			at = end + 1;
		}
		if (good)
			g_hash_table_insert (known, at, g_steal_pointer (&v));
	}
	for (i = 0; i < self->slabs->len && g_hash_table_size (known) > 0; i++)
	{
		Slab *slab = &g_array_index (self->slabs, Slab, i);

		/* the smaller number is on side 0, and that may be the other room now */
		for (first = 0; first < 2; first++)
		{
			g_autofree gchar *name = name_slab (self, slab, first, rooms, n_rooms);
			const gdouble    *v = name != NULL ? g_hash_table_lookup (known, name) : NULL;

			if (v == NULL)
				continue;
			for (k = 0; k < 2; k++)
				slab->film[k] = v[first == 0 ? k : 1u - k];
			for (k = 0; k < N_NODES; k++)
				slab->node[k] = v[2u + (first == 0 ? k : N_NODES - 1u - k)];
			break;
		}
	}
}

gdouble
lrg_air_gas_release (LrgAirGas     *self,
                     guint          room,
                     LrgAirSpecies  species,
                     gdouble        mass,
                     gdouble        temperature)
{
	gint  number;
	Zone *z;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && (guint) species < LRG_AIR_N_SPECIES, 0.0);
	g_return_val_if_fail (isfinite (mass) && (mass <= 0.0 || (temperature > 0.0 && isfinite (temperature))), 0.0);

	number = zone_of_room (self, room);
	if (number == OUTSIDE)
		return 0.0;
	z = zone_at (self, number);
	if (mass < 0.0)
	{
		mass = MAX (mass, -z->mass[species]);
		temperature = z->temperature;
	}
	return put (z, species, mass, mass * energy_of (species, MIN (temperature, HOTTEST)), (gdouble) NAN);
}

void
lrg_air_gas_heat (LrgAirGas *self,
                  guint      room,
                  gdouble    joules)
{
	gint  number;
	Zone *z;

	g_return_if_fail (LRG_IS_AIR_GAS (self) && isfinite (joules));

	number = zone_of_room (self, room);
	if (number == OUTSIDE)
		return;
	z = zone_at (self, number);
	warm (z, joules, (gdouble) NAN);
}

gdouble
lrg_air_gas_burn (LrgAirGas *self,
                  guint      room,
                  gdouble    joules,
                  gdouble    soot)
{
	ZoneSum burnt_before;
	gint    number;
	Zone   *z;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && isfinite (joules) && isfinite (soot), 0.0);

	number = zone_of_room (self, room);
	if (number == OUTSIDE)
		return joules;             /* there is enough outside */
	z = zone_at (self, number);
	zone_sum (z, &burnt_before);
	joules = _lrg_air_burn_solid (z->mass, &z->energy, joules, soot, _lrg_air_gas_get_least (self, z->temperature));
	note_burnt (self, z, &burnt_before);
	settle (z);
	note_given (z, &burnt_before, (gdouble) NAN);
	return joules;
}

gboolean
lrg_air_gas_ignite (LrgAirGas *self,
                    guint      room)
{
	LrgAirSample air;
	gboolean     rich;
	gint         number;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self), FALSE);

	number = zone_of_room (self, room);
	if (number == OUTSIDE)
		return FALSE;
	read_zone (zone_at (self, number), &air);
	if (lrg_air_sample_get_flammability (&air, &rich) < 1.0 || rich)
		return FALSE;
	if (zone_at (self, number)->flame < 0.0)
		zone_at (self, number)->flame = 0.0;
	return TRUE;
}

static guint
add_thing (LrgAirGas *self,
           Thing     *thing)
{
	thing->id = ++self->next_id;
	g_array_append_val (self->things, *thing);
	place_things (self);
	return thing->id;
}

guint
lrg_air_gas_add_source (LrgAirGas     *self,
                        const gfloat  *point,
                        LrgAirSpecies  species,
                        gdouble        rate,
                        gdouble        temperature,
                        gdouble        watts)
{
	Thing thing;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && point != NULL && (guint) species < LRG_AIR_N_SPECIES, 0);
	g_return_val_if_fail (isfinite (rate) && isfinite (watts) && (rate <= 0.0 || (temperature > 0.0 && isfinite (temperature))), 0);

	memset (&thing, 0, sizeof thing);
	thing.kind = THING_SOURCE;
	memcpy (thing.at, point, sizeof thing.at);
	thing.species = species;
	thing.rate = rate;
	thing.temperature = MIN (temperature, HOTTEST);
	thing.watts = watts;
	return add_thing (self, &thing);
}

guint
lrg_air_gas_add_fan (LrgAirGas    *self,
                     const gfloat *from,
                     const gfloat *to,
                     gdouble       flow,
                     gdouble       pressure)
{
	Thing thing;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && from != NULL && to != NULL && flow >= 0.0 && pressure > 0.0, 0);
	g_return_val_if_fail (isfinite (flow) && isfinite (pressure), 0);

	memset (&thing, 0, sizeof thing);
	thing.kind = THING_FAN;
	memcpy (thing.at, from, sizeof thing.at);
	memcpy (thing.to, to, sizeof thing.to);
	thing.rate = flow;
	thing.temperature = pressure;
	return add_thing (self, &thing);
}

void
_lrg_air_gas_set_grille (LrgAirGas    *self,
                         guint         fan,
                         const gfloat *middle,
                         const gfloat *ahead,
                         gdouble       area)
{
	Thing *thing = find_thing (self, fan);

	if (thing == NULL || thing->kind != THING_FAN)
		return;
	thing->grille = area;
	memcpy (thing->middle, middle, sizeof thing->middle);
	memcpy (thing->ahead, ahead, sizeof thing->ahead);
	place_things (self);
}

guint
lrg_air_gas_add_tank (LrgAirGas          *self,
                      const gfloat       *point,
                      gdouble             volume,
                      const LrgAirSample *air)
{
	Thing thing;
	Zone  zone;

	g_return_val_if_fail (LRG_IS_AIR_GAS (self) && point != NULL && volume > 0.0 && air != NULL, 0);
	g_return_val_if_fail (isfinite (volume) && is_air (air), 0);

	memset (&thing, 0, sizeof thing);
	thing.kind = THING_TANK;
	memcpy (thing.at, point, sizeof thing.at);
	memset (&zone, 0, sizeof zone);
	zone.tank = self->next_id + 1u;
	zone.volume = volume;
	zone.height = point[1];
	fill_zone (&zone, air);
	g_array_append_val (self->zones, zone);
	return add_thing (self, &thing);
}

void
lrg_air_gas_set_hole (LrgAirGas *self,
                      guint      tank,
                      gdouble    area)
{
	Thing *thing;

	g_return_if_fail (LRG_IS_AIR_GAS (self) && area >= 0.0 && isfinite (area));

	thing = find_thing (self, tank);
	if (thing == NULL || thing->kind != THING_TANK)
		return;
	thing->hole = area;
	place_things (self);
}

void
lrg_air_gas_remove (LrgAirGas *self,
                    guint      id)
{
	guint i;

	g_return_if_fail (LRG_IS_AIR_GAS (self));

	for (i = self->things->len; i > 0; i--)
		if (g_array_index (self->things, Thing, i - 1u).id == id)
			g_array_remove_index (self->things, i - 1u);
	for (i = self->zones->len; i > 0; i--)
		if (g_array_index (self->zones, Zone, i - 1u).room == 0 && g_array_index (self->zones, Zone, i - 1u).tank == id)
			g_array_remove_index (self->zones, i - 1u);
	place_things (self);
}

/* ==========================================================================
 * What LrgAirLayers reads and writes
 * ========================================================================== */

gdouble
_lrg_air_species_molar (guint species)
{
	return species < LRG_AIR_N_SPECIES ? species_table[species].molar : 0.0;
}

gdouble
_lrg_air_species_energy (guint   species,
                         gdouble temperature)
{
	return species < LRG_AIR_N_SPECIES ? energy_of (species, temperature) : 0.0;
}

gdouble
_lrg_air_species_enthalpy (guint   species,
                           gdouble temperature)
{
	return species < LRG_AIR_N_SPECIES ? enthalpy_of (species, temperature) : 0.0;
}

gdouble
_lrg_air_energy_of (const gdouble *mass,
                    gdouble        temperature)
{
	gdouble sum = 0.0;
	guint   s;

	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		sum += mass[s] * energy_of (s, temperature);
	return sum;
}

gdouble
_lrg_air_temperature_of (const gdouble *mass,
                         gdouble        energy)
{
	gdouble a = 0.0;
	gdouble b = 0.0;
	guint   s;

	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		a += mass[s] * species_table[s].cv;
		b += mass[s] * species_table[s].slope;
	}
	if (!(a > 0.0) || !(energy > 0.0))
		return 2.725;
	/* the same line as settle () */
	return b > 0.0 ? 2.0 * energy / (a + sqrt (a * a + 2.0 * b * energy)) : energy / a;
}

/* Burns @share of what can burn in @mass, as far as there is oxygen for it;
 * the heat of it goes into @energy.  Returns the kg that burnt. */
gdouble
_lrg_air_burn_mixture (gdouble *mass,
                       gdouble *energy,
                       gdouble  share)
{
	gdouble burnt = 0.0;
	guint   s;

	share = CLAMP (share, 0.0, 1.0);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		const Species *kind = &species_table[s];
		gdouble        take;

		if (kind->heat <= 0.0 || mass[s] <= 0.0 || kind->oxygen <= 0.0)
			continue;
		take = MIN (share * mass[s], MAX (mass[LRG_AIR_OXYGEN], 0.0) / kind->oxygen);
		if (take <= 0.0)
			continue;
		mass[s] -= take;
		mass[LRG_AIR_OXYGEN] -= take * kind->oxygen;
		mass[LRG_AIR_CARBON_DIOXIDE] += take * kind->carbon_dioxide;
		mass[LRG_AIR_WATER_VAPOUR] += take * (1.0 + kind->oxygen - kind->carbon_dioxide);
		*energy += take * heat_of (s);
		burnt += take;
	}
	return burnt;
}

/* m/s that a flame goes through the mixture of @mass, laminar. */
/* The share of the molecules of @mass that are @species. */
static gdouble
fraction_of (const gdouble *mass,
             guint          species)
{
	gdouble sum = 0.0;
	guint   s;

	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		if (species_table[s].molar > 0.0)
			sum += mass[s] / species_table[s].molar;
	return sum > 0.0 && species_table[species].molar > 0.0 ? mass[species] / species_table[species].molar / sum : 0.0;
}

gdouble
_lrg_air_gas_get_least (LrgAirGas *self,
                        gdouble    temperature)
{
	/* 13 % as a rule (Beyler: 12 to 14).  What is hot already needs less of it to stay hot enough,
	 * and near 900 K gas burns with next to none (SFPE Handbook, flammability limits); on a
	 * straight line between them, a guess. */
	return self->radiation ? 0.13 * (1.0 - 0.9 * CLAMP ((temperature - 450.0) / 450.0, 0.0, 1.0)) : 0.13;
}

gdouble
_lrg_air_burn_solid (gdouble *mass,
                     gdouble *energy,
                     gdouble  joules,
                     gdouble  soot,
                     gdouble  least)
{
	const gdouble share = fraction_of (mass, LRG_AIR_OXYGEN);
	gdouble       kg;
	gdouble       poor;

	soot = CLAMP (soot, 0.0, 1.0);
	if (share <= least || joules <= 0.0)
		return 0.0;
	/* less and less from 17 % down */
	joules *= MIN ((share - least) / 0.04, 1.0);
	kg = MIN (joules / 13.1e6, mass[LRG_AIR_OXYGEN] * (1.0 - least / share));
	joules = kg * 13.1e6;
	poor = CLAMP ((0.19 - share) / 0.06, 0.0, 1.0);
	/* wood, CH1.7O0.74: 1.30 kg of carbon dioxide and 0.45 of water for a kg
	 * of oxygen; the fuel adds the rest of their mass.  With little oxygen up
	 * to a tenth of a kg of carbon monoxide (Pitts, NIST Monograph 179). */
	mass[LRG_AIR_OXYGEN] -= kg;
	mass[LRG_AIR_CARBON_DIOXIDE] += kg * 1.30;
	mass[LRG_AIR_WATER_VAPOUR] += kg * 0.45;
	mass[LRG_AIR_CARBON_MONOXIDE] += kg * 0.1 * poor;
	mass[LRG_AIR_SOOT] += kg * soot;
	/* what the fuel brings comes at 298 K */
	*energy += joules + kg * (1.30 * energy_of (LRG_AIR_CARBON_DIOXIDE, 298.15) + 0.45 * energy_of (LRG_AIR_WATER_VAPOUR, 298.15)
	                          + 0.1 * poor * energy_of (LRG_AIR_CARBON_MONOXIDE, 298.15)
	                          + soot * energy_of (LRG_AIR_SOOT, 298.15)
	                          - energy_of (LRG_AIR_OXYGEN, 298.15));
	return joules;
}

gdouble
_lrg_air_flame_speed (const gdouble *mass)
{
	gdouble speed = 0.0;
	gdouble fuel = 0.0;
	guint   s;

	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		if (species_table[s].heat > 0.0)
		{
			speed += mass[s] * species_table[s].flame;
			fuel += mass[s];
		}
	return fuel > 0.0 ? speed / fuel : 0.0;
}

gdouble
_lrg_air_gas_constant (const gdouble *mass)
{
	gdouble sum = 0.0;
	guint   s;

	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		if (species_table[s].molar > 0.0)
			sum += mass[s] * GAS_CONSTANT / species_table[s].molar;
	return sum;
}

guint
_lrg_air_gas_get_ways (LrgAirGas *self,
                       GArray    *out)
{
	guint i;

	g_array_set_size (out, 0);
	for (i = 0; i < self->links->len; i++)
	{
		const Link *link = &g_array_index (self->links, Link, i);
		AirGasWay   way;
		guint       side;

		memset (&way, 0, sizeof way);
		way.kind = link->kind == LINK_CRACK ? AIR_WAY_CRACK
		           : link->kind == LINK_FAN ? AIR_WAY_FAN
		           : link->kind == LINK_TANK ? AIR_WAY_TANK : AIR_WAY_OPENING;
		for (side = 0; side < 2; side++)
		{
			const Zone *zone = zone_at (self, side == 0 ? link->a : link->b);

			way.room[side] = zone->room;
			way.tank[side] = zone->room == 0 ? zone->tank : 0;
		}
		way.source = link->source;
		way.low = link->low;
		way.high = MAX (link->high, link->low);
		way.end[0] = link->low;
		way.end[1] = link->kind == LINK_FAN ? link->high : link->low;
		way.area = link->area;
		/* not that of the last part: what the layers move has to be what moved here */
		way.net = self->stepped > 0.0 ? link->moved / self->stepped : link->ab - link->ba;
		way.heat = self->stepped > 0.0 ? link->moved_heat / self->stepped : 0.0;
		/* liquid that stands in it leaves less of it; once it is over it, air comes
		 * through only as bubbles, at the height where they come up */
		if (link->weight > 0.0 && (link->kind == LINK_OPENING || link->kind == LINK_CRACK))
		{
			const gdouble wet = MAX (link->wet[0], link->wet[1]);

			if (wet >= link->high - 1e-3)
			{
				way.kind = AIR_WAY_FAN;
				way.low = way.high = way.end[0] = way.end[1] = wet;
			}
			else if (wet > way.low)
			{
				way.area *= (way.high - wet) / (way.high - way.low);
				way.low = wet;
			}
		}
		if (way.room[0] != 0 || way.room[1] != 0)
			g_array_append_val (out, way);
	}
	return out->len;
}

gdouble
_lrg_air_gas_get_discharge (LrgAirGas *self)
{
	return self->opening;
}

gdouble
_lrg_air_gas_get_gravity (LrgAirGas *self)
{
	return self->gravity;
}

gboolean
_lrg_air_gas_get_room_state (LrgAirGas *self,
                             guint      room,
                             gdouble   *out_mass,
                             gdouble   *out_energy,
                             gdouble   *out_volume,
                             gdouble   *out_height)
{
	const Zone *zone;
	gint        number = zone_of_room (self, room);

	if (number == OUTSIDE)
		return FALSE;
	zone = zone_at (self, number);
	memcpy (out_mass, zone->mass, sizeof zone->mass);
	*out_energy = zone->energy;
	*out_volume = zone->volume;
	*out_height = zone->height;
	return TRUE;
}

gdouble
_lrg_air_gas_get_liquid (LrgAirGas *self,
                         guint      room,
                         gdouble   *out_whole)
{
	const gint  number = zone_of_room (self, room);
	const Zone *zone = zone_at (self, number);

	if (number == OUTSIDE)
	{
		*out_whole = 0.0;
		return 0.0;
	}
	*out_whole = zone->volume + zone->liquid;
	return zone->liquid;
}

void
_lrg_air_gas_set_room_state (LrgAirGas     *self,
                             guint          room,
                             const gdouble *mass,
                             gdouble        energy)
{
	gint  number = zone_of_room (self, room);
	Zone *zone;
	guint s;

	if (number == OUTSIDE)
		return;
	zone = zone_at (self, number);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		if (!(mass[s] >= 0.0) || !isfinite (mass[s]))
			return;
		self->lost_mass[s] += zone->mass[s] - mass[s];
		zone->mass[s] = mass[s];
	}
	if (!(energy >= 0.0) || !isfinite (energy))
		return;
	self->lost_energy += zone->energy - energy;
	zone->energy = energy;
	settle (zone);
}

void
_lrg_air_gas_get_burnt (LrgAirGas *self,
                        gdouble   *out_mass,
                        gdouble   *out_heat)
{
	memcpy (out_mass, self->burnt_mass, sizeof self->burnt_mass);
	*out_heat = self->burnt_heat;
}

void
_lrg_air_gas_burnt_in (LrgAirGas     *self,
                       const gdouble *mass,
                       gdouble        energy,
                       const gdouble *now_mass,
                       gdouble        now_energy)
{
	guint s;

	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		self->burnt_mass[s] += now_mass[s] - mass[s];
		self->lost_mass[s] += now_mass[s] - mass[s];
	}
	self->burnt_heat += now_energy - energy;
	self->lost_energy += now_energy - energy;
}

guint
_lrg_air_gas_take_given (LrgAirGas *self,
                         guint      room,
                         AirGiven  *out,
                         gdouble   *out_to_walls,
                         gdouble   *out_wall_temperature,
                         gdouble   *out_wall_heat)
{
	const gint number = zone_of_room (self, room);
	Given     *given;
	guint      n;

	*out_to_walls = 0.0;
	*out_wall_temperature = 0.0;
	*out_wall_heat = 0.0;
	if (number == OUTSIDE)
		return 0;
	given = &zone_at (self, number)->given;
	n = given->n;
	memcpy (out, given->one, n * sizeof *out);
	if (given->to_walls > 0.0)
	{
		*out_to_walls = given->to_walls;
		*out_wall_temperature = given->to_walls_moment / given->to_walls;
		*out_wall_heat = given->to_walls_heat;
	}
	given->n = 0;
	given->to_walls = given->to_walls_moment = given->to_walls_heat = 0.0;
	return n;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_air_gas_finalize (GObject *object)
{
	LrgAirGas *self = LRG_AIR_GAS (object);

	if (self->wind_destroy != NULL)
		self->wind_destroy (self->wind_data);
	g_clear_pointer (&self->snap, lrg_air_snapshot_unref);
	g_array_unref (self->zones);
	g_array_unref (self->index);
	g_array_unref (self->links);
	g_array_unref (self->slabs);
	g_array_unref (self->things);
	g_array_unref (self->work);
	G_OBJECT_CLASS (lrg_air_gas_parent_class)->finalize (object);
}

static void
lrg_air_gas_get_property (GObject    *object,
                          guint       prop_id,
                          GValue     *value,
                          GParamSpec *pspec)
{
	LrgAirGas *self = LRG_AIR_GAS (object);

	switch (prop_id)
	{
	case PROP_DISCHARGE:
		g_value_set_double (value, self->opening);
		break;
	case PROP_GRAVITY:
		g_value_set_double (value, self->gravity);
		break;
	case PROP_WALL_HEAT:
		g_value_set_boolean (value, self->heat_walls);
		break;
	case PROP_RADIATION:
		g_value_set_boolean (value, self->radiation);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_gas_set_property (GObject      *object,
                          guint         prop_id,
                          const GValue *value,
                          GParamSpec   *pspec)
{
	LrgAirGas *self = LRG_AIR_GAS (object);

	switch (prop_id)
	{
	case PROP_DISCHARGE:
		self->opening = g_value_get_double (value);
		break;
	case PROP_GRAVITY:
		self->gravity = g_value_get_double (value);
		break;
	case PROP_WALL_HEAT:
		self->heat_walls = g_value_get_boolean (value);
		break;
	case PROP_RADIATION:
		self->radiation = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_gas_class_init (LrgAirGasClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_gas_finalize;
	object_class->get_property = lrg_air_gas_get_property;
	object_class->set_property = lrg_air_gas_set_property;

	/**
	 * LrgAirGas:discharge:
	 *
	 * How much of the ideal flow goes through an opening: 0.61 for a sharp
	 * edge, up to 0.7 for doors with a thick frame.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DISCHARGE] = g_param_spec_double ("discharge", NULL, "Coefficient of openings", 0.01, 1.0, 0.61, flags);

	/**
	 * LrgAirGas:gravity:
	 *
	 * m/s2, down.  0 in space: no heavy and light air.
	 *
	 * Since: 0.36
	 */
	properties[PROP_GRAVITY] = g_param_spec_double ("gravity", NULL, "m/s2", 0.0, 1000.0, 9.81, flags);

	/**
	 * LrgAirGas:wall-heat:
	 *
	 * Whether walls take heat from the air and give it back.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WALL_HEAT] = g_param_spec_boolean ("wall-heat", NULL, "Heat goes into walls", TRUE, flags);
	/**
	 * LrgAirGas:radiation:
	 *
	 * Whether hot smoke also shines on walls, which is most of what a burning room loses: with
	 * it a room that has flashed over is 900 to 1200 C hot.  An `air-flow3d` sets it while
	 * `flames` is on.
	 *
	 * Since: 0.54
	 */
	properties[PROP_RADIATION] = g_param_spec_boolean ("radiation", NULL, "Hot smoke shines on walls", FALSE, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_gas_init (LrgAirGas *self)
{
	LrgAirSample air;

	self->zones = g_array_new (FALSE, TRUE, sizeof (Zone));
	self->index = g_array_new (FALSE, TRUE, sizeof (gint));
	self->links = g_array_new (FALSE, TRUE, sizeof (Link));
	self->slabs = g_array_new (FALSE, TRUE, sizeof (Slab));
	self->things = g_array_new (FALSE, TRUE, sizeof (Thing));
	self->work = g_array_new (FALSE, TRUE, sizeof (gdouble));
	self->opening = 0.61;
	self->gravity = 9.81;
	self->heat_walls = TRUE;
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.5);
	lrg_air_gas_set_outside (self, &air);
}

LrgAirGas *
lrg_air_gas_new (LrgAirSnapshot *snapshot)
{
	LrgAirGas *self = g_object_new (LRG_TYPE_AIR_GAS, NULL);

	if (snapshot != NULL)
		lrg_air_gas_set_snapshot (self, snapshot);
	return self;
}
