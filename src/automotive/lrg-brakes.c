/* lrg-brakes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBrakes: what is between a foot and the brakes of the wheels.
 *
 * Fluid is an LrgHydraulics: for each circuit a tank, a master cylinder and a line at the
 * pedal, and from there a line to each wheel.  The two pistons of a tandem cylinder stand
 * one behind the other without a mass of their own, so the same force is on both, whether
 * by the fluid between them or because one has come to the other: a circuit that is lost
 * costs way of the pedal and not force.
 *
 * Air is simpler: pressures of two tanks and of a chamber at each wheel, each followed with
 * the end of its step, so that no length of a step shakes them.
 *
 * What this module knows and the hydraulics do not is where air comes from: through a hole
 * when the pedal comes back, out of an empty tank, and out of fluid that boils.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-hole-private.h"
#include "lrg-brakes.h"
#include "../machine/lrg-hydraulics.h"
#include "../replay/lrg-sim-stateful.h"

#define STATE_VERSION 1u

#define WHEELS (2 * LRG_BRAKES_AXLES)
#define LINES  LRG_BRAKES_LINES

#define QUARTER_PI 0.78539816339744830962
#define AIR        101325.0     /* Pa: the standard atmosphere, ISO 2533 */
#define ROOM       293.15       /* K of the air in the lines of a truck */
#define ZERO       273.15

/* the brake of a front wheel of a car of 1200 kg, that others are measured by */
#define CAR_BRAKE  2200.0
#define CAR_ALL    6400.0       /* N m of all four of it */

/* m3: 1 m of pipe of 3 mm to the two halves, and pipe, hose and caliper of a wheel: guesses */
#define CIRCUIT_VOLUME 1.5e-5
#define WHEEL_VOLUME   5e-5
/* m3 that a caliper of CAR_BRAKE takes up until it holds with all its force.  Limpert
 * (Brake Design and Safety, chapter 5) counts 1 to 3 cm3 for calipers, seals and hoses. */
#define TAKES_UP       1.5e-6
/* m2 of the valves of the ABS in the way to a wheel, and of the seal of a piston that lets
 * fluid past when the pedal comes back: guesses */
#define WAY_AREA       2.5e-6
#define SEAL_AREA      1e-5
/* N/m that bring a piston back; a guess */
#define RETURN_SPRING  2000.0
/* m2 of the surface of each half of a reservoir; a guess */
#define TANK_AREA      2.5e-3
/* share of each half below the wall between them; a guess */
#define WALL           0.5
/* share of the reservoir from which down its float tells; a guess */
#define LOW            0.4

/* s: how fast a booster follows a foot, and lets go; how fast an engine empties it: guesses */
#define BOOSTER_LAG    0.05
#define BOOSTER_GOES   0.02
#define BOOSTER_EMPTY  2.0
/* How much of its vacuum a booster loses each time it gives all of its force: a guess that
 * makes two to three good stops with the engine off, as handbooks for drivers say. */
#define BOOSTER_USES   0.35

/* seconds for which the fluid is still followed after the pedal came up */
#define SETTLES        2.0

/* m3 of vapour for each K that the fluid is over its boiling point and each second, and
 * the most that a caliper of CAR_BRAKE has: guesses */
#define BOILS          1e-7
#define MOST_VAPOUR    8e-6

/* Iron, J/(kg K): 450 at 0 degrees, 640 at 500 (Limpert, table of grey iron) */
#define IRON_HEAT      450.0
#define IRON_MORE      0.38
/* share of the work that goes into the disc and not into the pads (Limpert: 0.9 to 0.99) */
#define INTO_DISC      0.95
/* the other way out: W/m2K of still air, and what a rusty face shines away with */
#define STILL          8.0
#define EMISSIVITY     0.55
#define STEFAN         5.670374e-8
/* how much of the wind gets to a disc behind a rim and a shield, against one that stands
 * free as in Limpert's laws; a guess */
#define BEHIND_RIM     0.6
/* how much more face the channels of a vented disc have; a guess from 1.5 to 3 */
#define VENTED         2.2
/* J/K of the caliper and what is in it of CAR_BRAKE, W/K from the disc through the pads
 * into it, and W/K out of it at rest and for each m/s: guesses that keep it near 100 °C in
 * the mountains, as measured in cars */
#define CALIPER_HEAT   3000.0
#define CALIPER_IN     2.0
#define CALIPER_OUT    2.0
#define CALIPER_WIND   0.3

/* s until a chamber has 63 % of its pressure: FMVSS 121 S5.3.3 wants 60 psi of 100 after
 * 0.45 s at the most, and S5.3.4 5 psi of 95 left after 0.55 s */
#define CHAMBER_FILLS  0.30
#define CHAMBER_EMPTY  0.18
/* Pa: the lamp comes on at 60 psi (FMVSS 121 S5.1.5); springs begin to hold there and hold
 * with all they have at 25 psi (commercial driver's manuals: 20 to 45 psi) */
#define AIR_LAMP       413685.0
#define SPRING_BEGINS  413685.0
#define SPRING_HOLDS   172369.0

#define MOST_HOLE      1e-4     /* m2 */
#define MOST_AIR       1e-3     /* m3 */
#define MOST_WATTS     1e8
#define COLDEST        (-60.0)
#define HOTTEST        1500.0

/* All of the state that is numbers and not in the hydraulics; nothing but gdouble, so that
 * it can be saved as a list. */
typedef struct
{
	gdouble pedal;
	gdouble lever;
	gdouble outside;
	gdouble vacuum;           /* 0 to 1 */
	gdouble boost;            /* N at the rod */
	gdouble water;            /* % */
	gdouble quiet;            /* s that nothing has pressed */
	gdouble hole[LINES];      /* m2 */
	gdouble air[LINES];       /* m3 without pressure */
	gdouble vapour[LINES];    /* m3 */
	gdouble leaked[LINES];    /* kg that the hydraulics have counted */
	gdouble lost[LINES];      /* l/s */
	gdouble able[WHEELS];     /* of the pressure of the best wheel */
	gdouble best;             /* 0 to 1 */
	gdouble disc[WHEELS];     /* °C */
	gdouble caliper[WHEELS];
	gdouble watts[WHEELS];    /* that go into each brake */
	gdouble chamber[WHEELS];  /* Pa */
	gdouble tank[2];
	gdouble springs;          /* Pa that hold them back */
} Numbers;

#define N_NUMBERS (sizeof (Numbers) / sizeof (gdouble))

typedef struct
{
	guint tank[2];
	guint wall;
	guint line[LINES];
	guint master[2];
} Net;

struct _LrgBrakes
{
	GObject         parent_instance;
	LrgBrakesSpec   spec;
	LrgBrakesParts  parts;
	LrgBrakesFluid  fluid;    /* that is in it now */
	LrgHydraulics  *net;      /* or NULL: air, or no lines */
	Net             id;
	Numbers         is;
	gboolean        pumping;  /* the compressor */
	LrgBrakesOutput now;
};

static void lrg_brakes_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgBrakes, lrg_brakes, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_brakes_stateful_init))

G_DEFINE_QUARK (lrg-brakes-error-quark, lrg_brakes_error)

/* ==========================================================================
 * Names
 * ========================================================================== */

GType
lrg_brakes_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BRAKES_KIND_FLUID, "LRG_BRAKES_KIND_FLUID", "fluid" },
			{ LRG_BRAKES_KIND_AIR, "LRG_BRAKES_KIND_AIR", "air" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBrakesKind", values));
	}
	return type;
}

GType
lrg_brakes_split_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BRAKES_SPLIT_AXLES, "LRG_BRAKES_SPLIT_AXLES", "axles" },
			{ LRG_BRAKES_SPLIT_DIAGONAL, "LRG_BRAKES_SPLIT_DIAGONAL", "diagonal" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBrakesSplit", values));
	}
	return type;
}

GType
lrg_brakes_pads_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BRAKES_PADS_ROAD, "LRG_BRAKES_PADS_ROAD", "road" },
			{ LRG_BRAKES_PADS_SPORT, "LRG_BRAKES_PADS_SPORT", "sport" },
			{ LRG_BRAKES_PADS_RACE, "LRG_BRAKES_PADS_RACE", "race" },
			{ LRG_BRAKES_PADS_TRUCK, "LRG_BRAKES_PADS_TRUCK", "truck" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBrakesPads", values));
	}
	return type;
}

GType
lrg_brakes_fluid_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_BRAKES_FLUID_DOT_3, "LRG_BRAKES_FLUID_DOT_3", "dot-3" },
			{ LRG_BRAKES_FLUID_DOT_4, "LRG_BRAKES_FLUID_DOT_4", "dot-4" },
			{ LRG_BRAKES_FLUID_DOT_5_1, "LRG_BRAKES_FLUID_DOT_5_1", "dot-5-1" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgBrakesFluid", values));
	}
	return type;
}

GType
lrg_brakes_parts_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_BRAKES_PART_LINES, "LRG_BRAKES_PART_LINES", "lines" },
			{ LRG_BRAKES_PART_HEAT, "LRG_BRAKES_PART_HEAT", "heat" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_flags_register_static ("LrgBrakesParts", values));
	}
	return type;
}

/* ==========================================================================
 * Laws
 * ========================================================================== */

/* Friction by the heat of the disc for every hundred degrees from 0 on, 1 at 100.  The
 * letters of SAE J866 only say that a road pad stays in its class up to 316 °C; that it
 * falls from 300 on, and that racing pads are weak when cold, is in all curves that makers
 * print.  The numbers here are read off such curves and rounded: a guess for any one pad. */
static const gdouble holds[][9] = {
	{ 0.95, 1.00, 1.02, 0.95, 0.78, 0.60, 0.45, 0.35, 0.30 },
	{ 0.85, 1.00, 1.05, 1.05, 1.00, 0.90, 0.70, 0.50, 0.40 },
	{ 0.60, 0.75, 0.90, 1.00, 1.03, 1.00, 0.95, 0.80, 0.60 },
	{ 1.00, 1.00, 0.93, 0.78, 0.60, 0.45, 0.35, 0.30, 0.25 }
};

gdouble
lrg_brakes_get_friction (LrgBrakesPads pads,
                         gdouble       celsius)
{
	const guint row = (guint) pads < G_N_ELEMENTS (holds) ? (guint) pads : 0;
	const gdouble at = isfinite (celsius) ? CLAMP (celsius / 100.0, 0.0, 8.0) : 1.0;
	const guint   i = MIN ((guint) at, 7);

	return holds[row][i] + (at - (gdouble) i) * (holds[row][i + 1] - holds[row][i]);
}

/* FMVSS 116 S5.1.1 and S5.1.2: dry, and wet, which is with about 3.7 % of water.  Between
 * them it falls fast at first: the shape is a guess after curves of makers. */
gdouble
lrg_brakes_get_boiling_point (LrgBrakesFluid fluid,
                              gdouble        water)
{
	static const gdouble dry[] = { 205.0, 230.0, 260.0 };
	static const gdouble wet[] = { 140.0, 155.0, 180.0 };
	const guint          i = (guint) fluid < G_N_ELEMENTS (dry) ? (guint) fluid : 1;
	const gdouble        w = isfinite (water) ? CLAMP (water, 0.0, 10.0) : 0.0;
	const gdouble        falls = 1.0 - lrg_det_exp (-3.7 / 3.0);

	return MAX (dry[i] - (dry[i] - wet[i]) * (1.0 - lrg_det_exp (-w / 3.0)) / falls, 110.0);
}

gdouble
lrg_brakes_get_glow (gdouble celsius)
{
	return isfinite (celsius) ? CLAMP ((celsius - 525.0) / 375.0, 0.0, 1.0) : 0.0;
}

/* W/K from a disc to the air at @speed: Limpert's laws for a disc in the wind, from the
 * numbers of air at some 100 degrees; and what it shines away. */
static gdouble
get_cooling (const LrgBrakesSpec *spec,
             guint                axle,
             gdouble              speed,
             gdouble              disc,
             gdouble              outside)
{
	const gdouble conducts = 0.0314;    /* W/(m K) */
	const gdouble thin = 2.3e-5;        /* m2/s */
	const gdouble across = 2.0 * spec->disc_radius[axle];
	const gdouble reynolds = speed * across / thin;
	/* two rings from 0.6 of the radius to the rim */
	const gdouble face = 2.0 * 4.0 * QUARTER_PI * 0.64 * spec->disc_radius[axle] * spec->disc_radius[axle];
	const gdouble hot = disc + ZERO;
	const gdouble cold = outside + ZERO;
	gdouble       wind = 0.0;

	if (reynolds > 2.4e5)
		wind = 0.04 * conducts / across * lrg_det_pow (reynolds, 0.8);
	else if (reynolds > 1.0)
		wind = 0.70 * conducts / across * lrg_det_pow (reynolds, 0.55);
	return face * ((spec->vented[axle] ? VENTED : 1.0) * (STILL + BEHIND_RIM * wind) + EMISSIVITY * STEFAN * (hot * hot + cold * cold) * (hot + cold));
}

/* ==========================================================================
 * What they are
 * ========================================================================== */

static gboolean
is_from (gdouble x,
         gdouble least,
         gdouble most)
{
	return x >= least && x <= most;
}

static gdouble
get_all_torque (const LrgBrakesSpec *spec)
{
	gdouble all = 0.0;
	guint   i;

	for (i = 0; i < spec->n_axles; i++)
		all += 2.0 * spec->torque[i];
	return all;
}

gboolean
lrg_brakes_spec_init (LrgBrakesSpec *spec,
                      LrgBrakesKind  kind,
                      guint          n_axles,
                      const gdouble *torque)
{
	gdouble all, chambers = 0.0;
	guint   i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (torque != NULL, FALSE);

	memset (spec, 0, sizeof *spec);
	if ((guint) kind > LRG_BRAKES_KIND_AIR || n_axles < 1 || n_axles > LRG_BRAKES_AXLES)
		return FALSE;
	for (i = 0; i < n_axles; i++)
		if (!is_from (torque[i], 0.0, 1e6))
			return FALSE;
	spec->kind = kind;
	spec->split = LRG_BRAKES_SPLIT_AXLES;
	spec->pads = kind == LRG_BRAKES_KIND_AIR ? LRG_BRAKES_PADS_TRUCK : LRG_BRAKES_PADS_ROAD;
	spec->fluid = LRG_BRAKES_FLUID_DOT_4;
	spec->n_axles = n_axles;
	for (i = 0; i < n_axles; i++)
	{
		const gdouble size = MAX (torque[i], 10.0) / CAR_BRAKE;

		spec->torque[i] = torque[i];
		spec->along[i] = n_axles > 1 ? 1.3 - 2.6 * (gdouble) i / (gdouble) (n_axles - 1) : 0.0;
		spec->track[i] = 1.5;
		spec->height[i] = 0.3;
		/* a front disc of a small car has 6 kg and 26 cm; bigger brakes are more of them */
		spec->disc_mass[i] = 6.0 * lrg_det_pow (size, 0.85);
		spec->disc_radius[i] = 0.13 * lrg_det_cbrt (size);
		spec->vented[i] = kind == LRG_BRAKES_KIND_FLUID && i == 0;
		/* chambers of type 24 in front and type 30 behind: 67 and 89 cubic inches
		 * (FMVSS 121, table V) */
		spec->chamber[i] = (i == 0 ? 67.0 : 89.0) * 1.6387064e-5;
		chambers += 2.0 * spec->chamber[i];
	}
	all = MAX (get_all_torque (spec), 100.0);
	spec->force = 500.0;       /* FMVSS 135 allows no more in any of its stops */
	spec->ratio = 3.0;
	spec->pressure = 8e6;
	spec->bore = CLAMP (0.0254 * sqrt (all / CAR_ALL), 0.010, 0.080);
	spec->stroke = 0.018;
	spec->booster = MAX (1.5 * (spec->pressure * QUARTER_PI * spec->bore * spec->bore - spec->force * spec->ratio), 0.0);
	spec->reservoir = CLAMP (2.5e-4 * sqrt (all / CAR_ALL), 5e-5, 2e-3);
	spec->water = 0.0;
	if (kind == LRG_BRAKES_KIND_AIR)
		spec->pressure = 689476.0;      /* 100 psi */
	/* twelve times the chambers (FMVSS 121 S5.1.2.1), in two halves */
	spec->tank = 6.0 * chambers;
	/* from 85 to 100 psi within 25 s (S5.1.1), at 2000 revs */
	spec->compressor = 2.0 * spec->tank * (15.0 / 14.696) / 25.0;
	spec->cut_in = 689476.0;
	spec->cut_out = 861845.0;       /* 125 psi */
	return TRUE;
}

/* What of it cannot be, or NULL. */
static const gchar *
find_wrong (const LrgBrakesSpec *spec)
{
	guint i;

	if ((guint) spec->kind > LRG_BRAKES_KIND_AIR || (guint) spec->split > LRG_BRAKES_SPLIT_DIAGONAL || (guint) spec->pads > LRG_BRAKES_PADS_TRUCK ||
	    (guint) spec->fluid > LRG_BRAKES_FLUID_DOT_5_1)
		return "kind";
	if (spec->n_axles < 1 || spec->n_axles > LRG_BRAKES_AXLES)
		return "number of axles";
	for (i = 0; i < spec->n_axles; i++)
	{
		if (!is_from (spec->torque[i], 0.0, 1e6))
			return "torque";
		if (!is_from (spec->along[i], -100.0, 100.0) || !is_from (spec->track[i], 0.0, 20.0) || !is_from (spec->height[i], -10.0, 10.0))
			return "place";
		if (!is_from (spec->disc_mass[i], 0.01, 5000.0) || !is_from (spec->disc_radius[i], 0.01, 3.0))
			return "disc";
		if (spec->kind == LRG_BRAKES_KIND_AIR && !is_from (spec->chamber[i], 1e-5, 0.1))
			return "chamber";
	}
	if (!is_from (spec->pressure, 1e5, 3e7))
		return "pressure";
	if (spec->kind == LRG_BRAKES_KIND_FLUID)
	{
		if (!is_from (spec->force, 10.0, 5000.0))
			return "force";
		if (!is_from (spec->ratio, 0.5, 20.0))
			return "ratio";
		if (!is_from (spec->bore, 0.005, 0.2))
			return "bore";
		if (!is_from (spec->stroke, 0.002, 0.2))
			return "stroke";
		if (!is_from (spec->booster, 0.0, 1e6))
			return "booster";
		if (!is_from (spec->reservoir, 1e-5, 0.1))
			return "reservoir";
		if (!is_from (spec->water, 0.0, 10.0))
			return "water";
		return NULL;
	}
	if (!is_from (spec->tank, 1e-4, 10.0))
		return "tank";
	if (!is_from (spec->compressor, 0.0, 1.0))
		return "compressor";
	if (!is_from (spec->cut_in, 1e5, 2e6) || !is_from (spec->cut_out, spec->cut_in, 2e6))
		return "governor";
	return NULL;
}

gboolean
lrg_brakes_spec_check (const LrgBrakesSpec  *spec,
                       GError              **error)
{
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, FALSE);

	wrong = find_wrong (spec);
	if (wrong == NULL)
		return TRUE;
	g_set_error (error, LRG_BRAKES_ERROR, LRG_BRAKES_ERROR_VALUE, "There are no brakes with such a %s", wrong);
	return FALSE;
}

/* ==========================================================================
 * The net of lines
 * ========================================================================== */

static guint
get_n_lines (const LrgBrakes *self)
{
	return 2 + 2 * self->spec.n_axles;
}

/* The circuit of a wheel. */
static guint
get_circuit (const LrgBrakesSpec *spec,
             guint                wheel)
{
	if (spec->n_axles == 1)
		return wheel % 2;
	if (spec->split == LRG_BRAKES_SPLIT_DIAGONAL)
		return (wheel / 2 + wheel) % 2;
	return wheel < 2 ? 0 : 1;
}

static gboolean
has_fluid (const LrgBrakes *self)
{
	return self->spec.kind == LRG_BRAKES_KIND_FLUID && (self->parts & LRG_BRAKES_PART_LINES) != 0;
}

static gboolean
has_air (const LrgBrakes *self)
{
	return self->spec.kind == LRG_BRAKES_KIND_AIR && (self->parts & LRG_BRAKES_PART_LINES) != 0;
}

/* m3 that a line has room for with the pedal up and no pressure */
static gdouble
get_room (const LrgBrakes *self,
          guint            line)
{
	return line < 2 ? CIRCUIT_VOLUME + QUARTER_PI * self->spec.bore * self->spec.bore * self->spec.stroke : WHEEL_VOLUME;
}

/* A net that is full, bled and at rest.  The numbers of its parts are always the same. */
static LrgHydraulics *
build (const LrgBrakesSpec *spec,
       Net                 *id)
{
	LrgHydraulics   *net = lrg_hydraulics_new ();
	LrgHydraulicOil  oil;
	guint            i, axle, side;

	memset (id, 0, sizeof *id);
	(void) lrg_hydraulic_oil_init (&oil, LRG_HYDRAULIC_OIL_DOT_4);
	(void) lrg_hydraulics_set_oil (net, &oil);
	for (i = 0; i < 2; i++)
	{
		LrgHydraulicTank tank = { 0 };

		tank.area = TANK_AREA;
		tank.oil = 0.5 * spec->reservoir;
		id->tank[i] = lrg_hydraulics_add_tank (net, &tank, NULL);
	}
	{
		LrgHydraulicValve wall = { 0 };

		wall.kind = LRG_HYDRAULIC_VALVE_ORIFICE;
		wall.from = id->tank[0];
		wall.to = id->tank[1];
		wall.area = 1e-5;
		id->wall = lrg_hydraulics_add_valve (net, &wall, NULL);
	}
	for (i = 0; i < 2; i++)
	{
		LrgHydraulicLine   line = { 0 };
		LrgHydraulicValve  seal = { 0 };
		LrgHydraulicMaster master = { 0 };

		line.volume = CIRCUIT_VOLUME;
		id->line[i] = lrg_hydraulics_add_line (net, &line, NULL);
		seal.kind = LRG_HYDRAULIC_VALVE_CHECK;
		seal.from = id->tank[i];
		seal.to = id->line[i];
		seal.area = SEAL_AREA;
		seal.opens = 2e3;
		seal.band = 1e4;
		(void) lrg_hydraulics_add_valve (net, &seal, NULL);
		master.line = id->line[i];
		master.tank = id->tank[i];
		master.bore = spec->bore;
		master.stroke = spec->stroke;
		master.spring = RETURN_SPRING;
		id->master[i] = lrg_hydraulics_add_master (net, &master, NULL);
	}
	for (axle = 0; axle < spec->n_axles; axle++)
		for (side = 0; side < 2; side++)
		{
			const guint       wheel = 2 * axle + side;
			LrgHydraulicLine  line = { 0 };
			LrgHydraulicValve way = { 0 };

			line.volume = WHEEL_VOLUME;
			line.give = TAKES_UP * spec->torque[axle] / CAR_BRAKE / spec->pressure;
			id->line[2 + wheel] = lrg_hydraulics_add_line (net, &line, NULL);
			way.kind = LRG_HYDRAULIC_VALVE_ORIFICE;
			way.from = id->line[get_circuit (spec, wheel)];
			way.to = id->line[2 + wheel];
			way.area = WAY_AREA;
			(void) lrg_hydraulics_add_valve (net, &way, NULL);
		}
	return net;
}

static gdouble
get_oil (LrgBrakes *self,
         guint      id)
{
	LrgHydraulicReading r = { 0 };

	(void) lrg_hydraulics_read (self->net, id, &r);
	return r.oil;
}

/* Gives the net the air and vapour that a line has now. */
static void
put_air (LrgBrakes *self,
         guint      line)
{
	(void) lrg_hydraulics_set_air (self->net, self->id.line[line], self->is.air[line] + self->is.vapour[line]);
	self->is.quiet = 0.0;
}

/* What is missing in a line is poured in; its air is out. */
static void
fill_line (LrgBrakes *self,
           guint      line)
{
	self->is.air[line] = 0.0;
	self->is.vapour[line] = 0.0;
	put_air (self, line);
	(void) lrg_hydraulics_add_oil (self->net, self->id.line[line], MAX (get_room (self, line) - get_oil (self, self->id.line[line]), 0.0));
}

/* ==========================================================================
 * New and mended
 * ========================================================================== */

/* All that has to do with lines and tanks as new. */
static void
renew_lines (LrgBrakes *self)
{
	Numbers *is = &self->is;
	guint    i;

	memset (is->hole, 0, sizeof is->hole);
	memset (is->air, 0, sizeof is->air);
	memset (is->vapour, 0, sizeof is->vapour);
	memset (is->leaked, 0, sizeof is->leaked);
	memset (is->lost, 0, sizeof is->lost);
	memset (is->chamber, 0, sizeof is->chamber);
	is->vacuum = 1.0;
	is->boost = 0.0;
	is->water = self->spec.water;
	is->quiet = 0.0;
	is->best = 0.0;
	for (i = 0; i < WHEELS; i++)
		is->able[i] = 1.0;
	is->tank[0] = is->tank[1] = is->springs = self->spec.kind == LRG_BRAKES_KIND_AIR ? self->spec.cut_out : 0.0;
	self->fluid = self->spec.fluid;
	self->pumping = FALSE;
	g_clear_object (&self->net);
	if (has_fluid (self))
		self->net = build (&self->spec, &self->id);
}

static void
renew_heat (LrgBrakes *self)
{
	guint i;

	for (i = 0; i < WHEELS; i++)
	{
		self->is.disc[i] = self->is.caliper[i] = self->is.outside;
		self->is.watts[i] = 0.0;
	}
}

/* ==========================================================================
 * What they do, from what they are now
 * ========================================================================== */

static void
tell (LrgBrakes *self)
{
	LrgBrakesOutput *out = &self->now;
	const Numbers   *is = &self->is;
	const guint      wheels = 2 * self->spec.n_axles;
	guint            i;

	memset (out, 0, sizeof *out);
	out->brake = is->best;
	out->hand_brake = is->lever;
	out->travel = is->pedal;
	out->fluid = 1.0;
	out->vacuum = is->vacuum;
	out->hottest = COLDEST;
	for (i = 0; i < WHEELS; i++)
	{
		const gboolean hot = i < wheels && (self->parts & LRG_BRAKES_PART_HEAT) != 0;

		out->heat[i] = hot ? is->disc[i] : is->outside;
		out->glow[i] = lrg_brakes_get_glow (out->heat[i]);
		out->share[i] = i < wheels ? is->able[i] * (hot ? MIN (lrg_brakes_get_friction (self->spec.pads, is->disc[i]), 1.0) : 1.0) : 1.0;
		out->hottest = MAX (out->hottest, out->heat[i]);
	}
	for (i = 0; i < 2; i++)
		out->pressure[i] = is->pedal * self->spec.pressure;
	if (self->net != NULL)
	{
		LrgHydraulicReading r = { 0 };

		out->travel = 0.0;
		for (i = 0; i < 2; i++)
		{
			(void) lrg_hydraulics_read (self->net, self->id.line[i], &r);
			out->pressure[i] = MAX (r.pressure, 0.0);
			(void) lrg_hydraulics_read (self->net, self->id.master[i], &r);
			out->travel += 0.5 * r.length / self->spec.stroke;
		}
		out->travel = CLAMP (out->travel, 0.0, 1.0);
		out->fluid = CLAMP ((get_oil (self, self->id.tank[0]) + get_oil (self, self->id.tank[1])) / self->spec.reservoir, 0.0, 1.0);
		out->low = out->fluid < LOW;
	}
	if (has_air (self))
	{
		for (i = 0; i < 2; i++)
			out->pressure[i] = is->pedal * MIN (is->tank[i], self->spec.pressure);
		out->air = MIN (is->tank[0], is->tank[1]);
		out->low_air = out->air < AIR_LAMP;
		/* the springs, and the lever only lets their air out */
		out->hand_brake = CLAMP ((SPRING_BEGINS - is->springs) / (SPRING_BEGINS - SPRING_HOLDS), 0.0, 1.0);
	}
	{
		const gdouble most = MAX (out->pressure[0], out->pressure[1]);

		out->lost = most > 0.06 * self->spec.pressure && MIN (out->pressure[0], out->pressure[1]) < 0.5 * most;
	}
}

/* ==========================================================================
 * Fluid
 * ========================================================================== */

/* Air that comes in where fluid is missing, and that goes out of a hole with it. */
static void
trade_air (LrgBrakes *self,
           guint      line,
           gdouble    seconds)
{
	Numbers            *is = &self->is;
	LrgHydraulicReading r = { 0 };
	const gdouble       hole = is->hole[line];
	gdouble             change = 0.0;

	(void) lrg_hydraulics_read (self->net, self->id.line[line], &r);
	if (r.pressure < -200.0)
	{
		const gboolean empty = line < 2 && get_oil (self, self->id.tank[line]) < 1e-6;
		const gdouble  missing = get_room (self, line) - r.oil - is->air[line] - is->vapour[line];

		if (missing > 1e-10 && (hole > 0.0 || empty))
			/* as the wind that its vacuum makes in the hole; past the seal of an empty
			 * tank as much as there is room for */
			change = empty ? missing : MIN (missing, 0.6 * hole * sqrt (2.0 * -r.pressure / 1.2) * seconds);
	}
	else if (r.pressure > 0.0 && hole > 0.0 && is->air[line] > 0.0)
	{
		const gdouble share = is->air[line] / (is->air[line] + MAX (r.oil, 0.0) + 1e-9);

		change = -MIN (share * lrg_air_hole_get_flow (AIR + r.pressure, AIR, ROOM, hole) / 1.204 * seconds, is->air[line]);
	}
	if (fabs (change) > 1e-12)
	{
		is->air[line] = CLAMP (is->air[line] + change, 0.0, MOST_AIR);
		put_air (self, line);
	}
}

/* Vapour in the calipers whose fluid boils. */
static void
boil (LrgBrakes *self,
      gdouble    seconds)
{
	Numbers      *is = &self->is;
	const gdouble point = lrg_brakes_get_boiling_point (self->fluid, is->water);
	guint         i;

	for (i = 0; i < 2 * self->spec.n_axles; i++)
	{
		const gdouble       before = is->vapour[2 + i];
		LrgHydraulicReading r = { 0 };
		gdouble             over, after;

		if (is->caliper[i] <= point && before <= 0.0)
			continue;
		/* it is the water in it that boils, and that later under pressure: steam tables have
		 * 100 degrees at 1 bar, 180 at 10 and 212 at 20 */
		(void) lrg_hydraulics_read (self->net, self->id.line[2 + i], &r);
		over = is->caliper[i] - point - 35.0 * lrg_det_log (1.0 + MAX (r.pressure, 0.0) / AIR);
		after = CLAMP (before + over * BOILS * seconds, 0.0, MOST_VAPOUR * self->spec.torque[i / 2] / CAR_BRAKE);
		if (after != before)
		{
			is->vapour[2 + i] = after;
			put_air (self, 2 + i);
		}
	}
}

static void
press_fluid (LrgBrakes            *self,
             const LrgBrakesInput *in,
             gdouble               seconds)
{
	const LrgBrakesSpec *spec = &self->spec;
	Numbers             *is = &self->is;
	const gdouble        by_foot = is->pedal * spec->force * spec->ratio;
	const gdouble        needs = MAX (spec->pressure * QUARTER_PI * spec->bore * spec->bore / (spec->force * spec->ratio) - 1.0, 0.0);
	const guint          n = get_n_lines (self);
	const guint          rounds = (guint) CLAMP (ceil (seconds * 60.0 - 1e-6), 1.0, 60.0);
	const gdouble        part = seconds / (gdouble) rounds;
	gdouble              leaked[LINES];
	gboolean             holes = FALSE;
	guint                i, k;

	for (i = 0; i < n; i++)
		holes = holes || is->hole[i] > 0.0;
	if ((self->parts & LRG_BRAKES_PART_HEAT) != 0)
		boil (self, seconds);
	is->quiet = is->pedal > 0.0 || is->boost > 1.0 ? 0.0 : MIN (is->quiet + seconds, 2.0 * SETTLES);
	if (in->running)
		is->vacuum += (1.0 - is->vacuum) * -lrg_det_expm1 (-seconds / BOOSTER_EMPTY);
	memset (is->lost, 0, sizeof is->lost);
	/* a pedal that nobody presses, and nothing that drips */
	if (is->quiet > SETTLES && !holes)
		return;

	memcpy (leaked, is->leaked, sizeof leaked);
	for (k = 0; k < rounds; k++)
	{
		const gdouble wanted = MIN (needs * by_foot, spec->booster * is->vacuum);
		const gdouble next = is->boost + (wanted - is->boost) * -lrg_det_expm1 (-part / (wanted > is->boost ? BOOSTER_LAG : BOOSTER_GOES));
		gdouble       level[2];

		/* each time it pushes further, air of outside comes in behind it: as much of what it
		 * has as its way, however weak it is by now */
		if (next > is->boost && spec->booster * is->vacuum > 1.0)
			is->vacuum *= lrg_det_exp (-BOOSTER_USES * (next - is->boost) / (spec->booster * is->vacuum));
		is->boost = next;
		for (i = 0; i < 2; i++)
		{
			(void) lrg_hydraulics_set_force (self->net, self->id.master[i], by_foot + is->boost);
			level[i] = get_oil (self, self->id.tank[i]);
		}
		/* fluid goes over the wall in the reservoir, and what is below it stays */
		(void) lrg_hydraulics_set_opening (self->net, self->id.wall, MAX (level[0], level[1]) > WALL * 0.5 * spec->reservoir ? 1.0 : 0.0);
		(void) lrg_hydraulics_step (self->net, part);
		for (i = 0; i < n; i++)
			if (is->hole[i] > 0.0 || i < 2)
				trade_air (self, i, part);
	}
	for (i = 0; i < n; i++)
		if (is->hole[i] > 0.0)
		{
			LrgHydraulicReading r = { 0 };
			LrgHydraulicOil     oil;

			lrg_hydraulics_get_oil (self->net, &oil);
			(void) lrg_hydraulics_read (self->net, self->id.line[i], &r);
			is->leaked[i] = r.leaked;
			is->lost[i] = MAX (r.leaked - leaked[i], 0.0) / oil.density * 1e3 / seconds;
		}
}

/* ==========================================================================
 * Air
 * ========================================================================== */

/* @p after @seconds on its way to @to, while a hole lets out what is @lets of it each second.
 * As it is at the end of the step, which never goes past it. */
static gdouble
follow (gdouble p,
        gdouble to,
        gdouble lag,
        gdouble lets,
        gdouble seconds)
{
	return (p + seconds / lag * to) / (1.0 + seconds / lag + seconds * lets);
}

static void
press_air (LrgBrakes            *self,
           const LrgBrakesInput *in,
           gdouble               seconds)
{
	const LrgBrakesSpec *spec = &self->spec;
	Numbers             *is = &self->is;
	guint                i;

	/* the pump fills the one that has less: a valve between them keeps the other one when
	 * a hose of this is torn */
	if (MIN (is->tank[0], is->tank[1]) < spec->cut_in)
		self->pumping = TRUE;
	else if (MIN (is->tank[0], is->tank[1]) >= spec->cut_out)
		self->pumping = FALSE;
	if (self->pumping && in->running)
	{
		const guint lower = is->tank[0] <= is->tank[1] ? 0 : 1;

		is->tank[lower] += spec->compressor * CLAMP (in->rpm / 2000.0, 0.0, 1.3) * AIR / spec->tank * seconds;
	}
	for (i = 0; i < 2 * spec->n_axles; i++)
	{
		const guint   circuit = get_circuit (spec, i);
		const gdouble volume = spec->chamber[i / 2];
		const gdouble wanted = is->pedal * MIN (is->tank[circuit], spec->pressure);
		const gdouble was = is->chamber[i];
		/* 1/s that go out of the chamber through a hole in its line */
		const gdouble lets = 0.684731 * LRG_AIR_HOLE * sqrt (LRG_AIR_GAS * ROOM) * is->hole[2 + i] / volume;

		is->chamber[i] = follow (was, wanted, wanted > was ? CHAMBER_FILLS : CHAMBER_EMPTY, lets, seconds);
		/* what came in, and what went on through the hole, is out of the tank */
		if (wanted > 0.0)
			is->tank[circuit] -= (MAX (is->chamber[i] - was, 0.0) + lets * is->chamber[i] * seconds) * volume / spec->tank;
	}
	for (i = 0; i < 2; i++)
	{
		const gdouble all = is->tank[i] + AIR;

		if (is->hole[i] > 0.0 && is->tank[i] > 0.0)
			is->tank[i] = all * lrg_det_exp (-lrg_air_hole_get_flow (all, AIR, ROOM, is->hole[i]) * LRG_AIR_GAS * ROOM / (all * spec->tank) * seconds) - AIR;
		is->tank[i] = CLAMP (is->tank[i], 0.0, 2e6);
	}
	/* the lever lets the air out that holds the springs back; both tanks feed it */
	{
		const gdouble wanted = (1.0 - is->lever) * MIN (MAX (is->tank[0], is->tank[1]), spec->pressure);

		is->springs = follow (is->springs, wanted, wanted > is->springs ? CHAMBER_FILLS : CHAMBER_EMPTY, 0.0, seconds);
	}
}

/* ==========================================================================
 * Heat
 * ========================================================================== */

static void
warm (LrgBrakes            *self,
      const LrgBrakesInput *in,
      gdouble               seconds)
{
	const LrgBrakesSpec *spec = &self->spec;
	Numbers             *is = &self->is;
	const gdouble        speed = isfinite (in->speed) ? MIN (fabs (in->speed), 200.0) : 0.0;
	guint                i;

	for (i = 0; i < 2 * spec->n_axles; i++)
	{
		const guint   axle = i / 2;
		const gdouble size = MAX (spec->torque[axle], 10.0) / CAR_BRAKE;
		const gdouble watts = INTO_DISC * is->watts[i];
		const gdouble holds_heat = spec->disc_mass[axle] * CLAMP (IRON_HEAT + IRON_MORE * is->disc[i], 400.0, 900.0);
		const gdouble goes = get_cooling (spec, axle, speed, is->disc[i], is->outside);
		const gdouble through = CALIPER_IN * size;
		const gdouble leaves = (CALIPER_OUT + CALIPER_WIND * speed) * size;
		const gdouble caliper = CALIPER_HEAT * size;

		/* each with the end of its own step */
		is->disc[i] = (is->disc[i] * holds_heat + seconds * (watts + goes * is->outside + through * is->caliper[i])) / (holds_heat + seconds * (goes + through));
		is->caliper[i] = (is->caliper[i] * caliper + seconds * (through * is->disc[i] + leaves * is->outside)) / (caliper + seconds * (through + leaves));
		is->disc[i] = CLAMP (is->disc[i], COLDEST, HOTTEST);
		is->caliper[i] = CLAMP (is->caliper[i], COLDEST, HOTTEST);
	}
}

/* ==========================================================================
 * The step
 * ========================================================================== */

gboolean
lrg_brakes_set_wheel (LrgBrakes *self,
                      guint      axle,
                      guint      side,
                      gdouble    torque,
                      gdouble    spin)
{
	const gdouble watts = fabs (torque * spin);

	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (axle >= self->spec.n_axles || side > 1)
		return FALSE;
	if ((self->parts & LRG_BRAKES_PART_HEAT) != 0)
		self->is.watts[2 * axle + side] = isfinite (watts) ? MIN (watts, MOST_WATTS) : 0.0;
	return TRUE;
}

void
lrg_brakes_step (LrgBrakes            *self,
                 const LrgBrakesInput *in,
                 gdouble               seconds,
                 LrgBrakesOutput      *out)
{
	Numbers      *is;
	const guint   wheels = LRG_IS_BRAKES (self) ? 2 * self->spec.n_axles : 0;
	gdouble       ratio[WHEELS];
	gdouble       best = 0.0;
	guint         i;

	g_return_if_fail (LRG_IS_BRAKES (self));
	g_return_if_fail (in != NULL);
	g_return_if_fail (out != NULL);

	is = &self->is;
	if (!(seconds > 0.0) || !isfinite (seconds))
	{
		*out = self->now;
		return;
	}
	seconds = MIN (seconds, 1.0);
	is->pedal = isfinite (in->brake) ? CLAMP (in->brake, 0.0, 1.0) : 0.0;
	is->lever = isfinite (in->hand_brake) ? CLAMP (in->hand_brake, 0.0, 1.0) : 0.0;
	is->outside = isfinite (in->outside) ? CLAMP (in->outside, COLDEST, 80.0) : 0.0;
	if ((self->parts & LRG_BRAKES_PART_HEAT) != 0)
		warm (self, in, seconds);
	if (self->net != NULL)
		press_fluid (self, in, seconds);
	else if (has_air (self))
		press_air (self, in, seconds);

	for (i = 0; i < wheels; i++)
	{
		ratio[i] = is->pedal;
		if (self->net != NULL)
		{
			LrgHydraulicReading r = { 0 };

			(void) lrg_hydraulics_read (self->net, self->id.line[2 + i], &r);
			ratio[i] = r.pressure / self->spec.pressure;
		}
		else if (has_air (self))
			ratio[i] = is->chamber[i] / self->spec.pressure;
		ratio[i] = CLAMP (ratio[i], 0.0, 1.0);
		best = MAX (best, ratio[i]);
	}
	/* pads do not touch below some hundredth of the pressure: a guess */
	is->best = best > 0.01 ? best : 0.0;
	if (best > 0.03)
		for (i = 0; i < wheels; i++)
			is->able[i] = ratio[i] / best;
	tell (self);
	*out = self->now;
}

void
lrg_brakes_read (LrgBrakes       *self,
                 LrgBrakesOutput *out)
{
	g_return_if_fail (LRG_IS_BRAKES (self));
	g_return_if_fail (out != NULL);

	*out = self->now;
}

/* ==========================================================================
 * Lines
 * ========================================================================== */

gchar *
lrg_brakes_get_line_name (LrgBrakes *self,
                          guint      line)
{
	const gchar *side;
	guint        axle;

	g_return_val_if_fail (LRG_IS_BRAKES (self), NULL);

	if (line >= get_n_lines (self))
		return NULL;
	if (line < 2)
		return g_strdup_printf ("circuit-%u", line + 1);
	axle = (line - 2) / 2;
	side = line % 2 == 0 ? "left" : "right";
	if (axle == 0)
		return g_strdup_printf ("front-%s", side);
	if (axle == self->spec.n_axles - 1)
		return g_strdup_printf ("rear-%s", side);
	return g_strdup_printf ("axle-%u-%s", axle + 1, side);
}

gint
lrg_brakes_find_line (LrgBrakes   *self,
                      const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_BRAKES (self), -1);

	for (i = 0; i < get_n_lines (self); i++)
	{
		g_autofree gchar *is = lrg_brakes_get_line_name (self, i);

		if (g_strcmp0 (is, name) == 0)
			return (gint) i;
	}
	return -1;
}

gboolean
lrg_brakes_get_line_place (LrgBrakes *self,
                           guint      line,
                           gdouble   *out)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (line >= get_n_lines (self))
		return FALSE;
	if (line < 2)
	{
		/* under the feet of the driver, one beside the other */
		out[0] = self->spec.along[0] - 0.6;
		out[1] = self->spec.height[0];
		out[2] = -0.35 + 0.1 * (gdouble) line;
		return TRUE;
	}
	out[0] = self->spec.along[(line - 2) / 2];
	out[1] = self->spec.height[(line - 2) / 2];
	/* where the hose is, on the inner side of the wheel */
	out[2] = (line % 2 == 0 ? -0.4 : 0.4) * self->spec.track[(line - 2) / 2];
	return TRUE;
}

gboolean
lrg_brakes_set_leak (LrgBrakes *self,
                     guint      line,
                     gdouble    area)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (line >= get_n_lines (self) || !is_from (area * 1e-6, 0.0, MOST_HOLE) || (self->parts & LRG_BRAKES_PART_LINES) == 0)
		return FALSE;
	self->is.hole[line] = area * 1e-6;
	self->is.quiet = 0.0;
	if (area == 0.0)
		self->is.lost[line] = 0.0;
	if (self->net != NULL)
		(void) lrg_hydraulics_set_leak (self->net, self->id.line[line], area * 1e-6);
	return TRUE;
}

gdouble
lrg_brakes_get_leak (LrgBrakes *self,
                     guint      line)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), 0.0);

	return line < get_n_lines (self) ? self->is.hole[line] * 1e6 : 0.0;
}

gdouble
lrg_brakes_get_lost (LrgBrakes *self,
                     guint      line)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), 0.0);

	return line < get_n_lines (self) ? self->is.lost[line] : 0.0;
}

gboolean
lrg_brakes_set_air (LrgBrakes *self,
                    guint      line,
                    gdouble    air)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (line >= get_n_lines (self) || self->net == NULL || !is_from (air * 1e-6, 0.0, MOST_AIR))
		return FALSE;
	/* it is where fluid was */
	self->is.air[line] = MIN (air * 1e-6, get_room (self, line));
	(void) lrg_hydraulics_add_oil (self->net, self->id.line[line],
	                               MIN (get_room (self, line) - self->is.air[line] - get_oil (self, self->id.line[line]), 0.0));
	put_air (self, line);
	return TRUE;
}

gdouble
lrg_brakes_get_air (LrgBrakes *self,
                    guint      line)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), 0.0);

	return line < get_n_lines (self) ? (self->is.air[line] + self->is.vapour[line]) * 1e6 : 0.0;
}

gboolean
lrg_brakes_bleed (LrgBrakes *self,
                  gint       line)
{
	guint i;

	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (self->net == NULL || line < -1 || line >= (gint) get_n_lines (self))
		return FALSE;
	for (i = 0; i < get_n_lines (self); i++)
		if (line < 0 || (guint) line == i)
			fill_line (self, i);
	tell (self);
	return TRUE;
}

gdouble
lrg_brakes_refill (LrgBrakes *self,
                   gdouble    litres)
{
	const gdouble half = LRG_IS_BRAKES (self) ? 0.5 * self->spec.reservoir : 0.0;
	gdouble       left, went = 0.0, all = 0.0;
	guint         i;

	g_return_val_if_fail (LRG_IS_BRAKES (self), 0.0);

	if (self->net == NULL || !is_from (litres, 0.0, 1e6))
		return 0.0;
	left = litres * 1e-3;
	for (i = 0; i < 2; i++)
	{
		const gdouble in = CLAMP (half - get_oil (self, self->id.tank[i]), 0.0, left);

		went += lrg_hydraulics_add_oil (self->net, self->id.tank[i], in);
		left -= in;
	}
	for (i = 0; i < 2; i++)
		all += get_oil (self, self->id.tank[i]);
	for (i = 0; i < get_n_lines (self); i++)
		all += get_oil (self, self->id.line[i]);
	if (all > 0.0)
		self->is.water *= CLAMP (1.0 - went / all, 0.0, 1.0);
	self->is.quiet = 0.0;
	tell (self);
	return went * 1e3;
}

gboolean
lrg_brakes_change_fluid (LrgBrakes      *self,
                         LrgBrakesFluid  fluid,
                         gdouble         water)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (self->net == NULL || (guint) fluid > LRG_BRAKES_FLUID_DOT_5_1 || !is_from (water, 0.0, 10.0))
		return FALSE;
	self->fluid = fluid;
	self->is.water = water;
	return TRUE;
}

gdouble
lrg_brakes_get_water (LrgBrakes *self)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), 0.0);

	return self->is.water;
}

gboolean
lrg_brakes_replace_line (LrgBrakes *self,
                         guint      line)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (line >= get_n_lines (self))
		return FALSE;
	(void) lrg_brakes_set_leak (self, line, 0.0);
	if (self->net != NULL)
		fill_line (self, line);
	if (line >= 2)
		self->is.disc[line - 2] = self->is.caliper[line - 2] = self->is.outside;
	tell (self);
	return TRUE;
}

void
lrg_brakes_repair (LrgBrakes *self)
{
	g_return_if_fail (LRG_IS_BRAKES (self));

	renew_lines (self);
	renew_heat (self);
	tell (self);
}

gboolean
lrg_brakes_set_heat (LrgBrakes *self,
                     guint      axle,
                     guint      side,
                     gdouble    celsius)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (axle >= self->spec.n_axles || side > 1 || !is_from (celsius, COLDEST, HOTTEST) || (self->parts & LRG_BRAKES_PART_HEAT) == 0)
		return FALSE;
	self->is.disc[2 * axle + side] = celsius;
	tell (self);
	return TRUE;
}

gdouble
lrg_brakes_get_fluid_heat (LrgBrakes *self,
                           guint      axle,
                           guint      side)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), 0.0);

	return axle < self->spec.n_axles && side < 2 ? self->is.caliper[2 * axle + side] : 0.0;
}

gboolean
lrg_brakes_set_tank (LrgBrakes *self,
                     guint      circuit,
                     gdouble    pressure)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), FALSE);

	if (!has_air (self) || circuit > 1 || !is_from (pressure, 0.0, 2e6))
		return FALSE;
	self->is.tank[circuit] = pressure;
	tell (self);
	return TRUE;
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

static const gchar *
lrg_brakes_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "brakes";
}

static void
lrg_brakes_save_state (LrgSimStateful *stateful,
                       LrgStateBuffer *buffer)
{
	LrgBrakes     *self = LRG_BRAKES (stateful);
	const gdouble *numbers = (const gdouble *) &self->is;
	guint          i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.kind);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->spec.n_axles);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->parts);
	lrg_state_buffer_write_uint8 (buffer, (guint8) self->fluid);
	lrg_state_buffer_write_boolean (buffer, self->pumping);
	for (i = 0; i < N_NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, numbers[i]);
	lrg_state_buffer_write_boolean (buffer, self->net != NULL);
	if (self->net != NULL)
	{
		g_autoptr(LrgStateBuffer) own = lrg_state_buffer_new ();
		const guint8             *data;
		gsize                     size;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->net), own);
		data = lrg_state_buffer_get_data (own, &size);
		lrg_state_buffer_write_data (buffer, data, size);
	}
}

static gboolean
are_from (const gdouble *list,
          guint          n,
          gdouble        least,
          gdouble        most)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!is_from (list[i], least, most))
			return FALSE;
	return TRUE;
}

static gboolean
is_sane (const Numbers *is)
{
	return are_from (&is->pedal, 2, 0.0, 1.0) && is_from (is->outside, COLDEST, 80.0) && is_from (is->vacuum, 0.0, 1.0) && is_from (is->boost, 0.0, 1e6) &&
	       is_from (is->water, 0.0, 10.0) && is_from (is->quiet, 0.0, 2.0 * SETTLES) && are_from (is->hole, LINES, 0.0, MOST_HOLE) &&
	       are_from (is->air, LINES, 0.0, MOST_AIR) && are_from (is->vapour, LINES, 0.0, MOST_AIR) && are_from (is->leaked, LINES, 0.0, 1e9) &&
	       are_from (is->lost, LINES, 0.0, 1e6) && are_from (is->able, WHEELS, 0.0, 1.0) && is_from (is->best, 0.0, 1.0) &&
	       are_from (is->disc, WHEELS, COLDEST, HOTTEST) && are_from (is->caliper, WHEELS, COLDEST, HOTTEST) && are_from (is->watts, WHEELS, 0.0, MOST_WATTS) && are_from (is->chamber, WHEELS, 0.0, 2e6) &&
	       are_from (is->tank, 2, 0.0, 2e6) && is_from (is->springs, 0.0, 2e6);
}

/* Whether a net that was read has the parts of ours: what build () gives is found by its
 * numbers. */
static gboolean
is_ours (LrgBrakes     *self,
         LrgHydraulics *net,
         const Numbers *is)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		LrgHydraulicReading r;

		if (!lrg_hydraulics_read (net, self->id.tank[i], &r) || lrg_hydraulics_set_air (net, self->id.tank[i], 0.0) ||
		    !lrg_hydraulics_set_force (net, self->id.master[i], 0.0) || !lrg_hydraulics_read (net, self->id.master[i], &r))
			return FALSE;
	}
	if (!lrg_hydraulics_set_opening (net, self->id.wall, 1.0) || lrg_hydraulics_set_wear (net, self->id.wall, 0.0))
		return FALSE;
	for (i = 0; i < get_n_lines (self); i++)
	{
		LrgHydraulicReading r;

		/* only what this module says has air and holes */
		if (!lrg_hydraulics_read (net, self->id.line[i], &r) || !lrg_hydraulics_set_leak (net, self->id.line[i], is->hole[i]))
			return FALSE;
	}
	return TRUE;
}

static gboolean
lrg_brakes_load_state (LrgSimStateful  *stateful,
                       LrgStateBuffer  *buffer,
                       GError         **error)
{
	LrgBrakes                *self = LRG_BRAKES (stateful);
	const guint32             version = lrg_state_buffer_read_uint32 (buffer);
	const guint               kind = lrg_state_buffer_read_uint8 (buffer);
	const guint               axles = lrg_state_buffer_read_uint8 (buffer);
	const guint               parts = lrg_state_buffer_read_uint8 (buffer);
	const guint               fluid = lrg_state_buffer_read_uint8 (buffer);
	const gboolean            pumping = lrg_state_buffer_read_boolean (buffer);
	g_autoptr(LrgHydraulics)  net = NULL;
	g_autoptr(LrgHydraulics)  probe = NULL;
	Numbers                   is;
	gdouble                  *numbers = (gdouble *) &is;
	gboolean                  sane;
	guint                     i;

	for (i = 0; i < N_NUMBERS; i++)
		numbers[i] = lrg_state_buffer_read_double (buffer);
	if (lrg_state_buffer_read_boolean (buffer))
	{
		g_autoptr(GBytes)         data = lrg_state_buffer_read_data (buffer);
		g_autoptr(LrgStateBuffer) own = NULL;

		if (!lrg_state_buffer_check (buffer, error))
			return FALSE;
		own = lrg_state_buffer_new_from_bytes (data);
		net = lrg_hydraulics_new ();
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (net), own, error))
			return FALSE;
		/* another one to try things on */
		lrg_state_buffer_rewind (own);
		probe = lrg_hydraulics_new ();
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (probe), own, error))
			return FALSE;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION && kind == (guint) self->spec.kind && axles == self->spec.n_axles && parts <= 3 && fluid <= LRG_BRAKES_FLUID_DOT_5_1 &&
	       is_sane (&is) && (net != NULL) == (kind == LRG_BRAKES_KIND_FLUID && (parts & LRG_BRAKES_PART_LINES) != 0);
	if (sane && net != NULL && self->net != NULL)
		sane = is_ours (self, probe, &is);
	if (!sane)
	{
		g_set_error (error, LRG_BRAKES_ERROR, LRG_BRAKES_ERROR_STATE, "The state of brakes is damaged, of others, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->is = is;
	self->fluid = (LrgBrakesFluid) fluid;
	self->pumping = pumping;
	/* what is not worked out here and was there, or the other way round, is as new */
	if (((guint) self->parts & LRG_BRAKES_PART_LINES) != (parts & LRG_BRAKES_PART_LINES))
		renew_lines (self);
	else if (net != NULL)
		(void) g_set_object (&self->net, net);
	if (((guint) self->parts & LRG_BRAKES_PART_HEAT) != (parts & LRG_BRAKES_PART_HEAT))
		renew_heat (self);
	tell (self);
	return TRUE;
}

static void
lrg_brakes_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_brakes_get_state_id;
	iface->save_state = lrg_brakes_save_state;
	iface->load_state = lrg_brakes_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_brakes_finalize (GObject *object)
{
	LrgBrakes *self = LRG_BRAKES (object);

	g_clear_object (&self->net);
	G_OBJECT_CLASS (lrg_brakes_parent_class)->finalize (object);
}

static void
lrg_brakes_class_init (LrgBrakesClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_brakes_finalize;
}

static void
lrg_brakes_init (LrgBrakes *self)
{
	static const gdouble car[] = { 2200.0, 1000.0 };

	(void) lrg_brakes_spec_init (&self->spec, LRG_BRAKES_KIND_FLUID, 2, car);
	self->parts = LRG_BRAKES_PART_LINES | LRG_BRAKES_PART_HEAT;
	self->is.outside = 20.0;
}

LrgBrakes *
lrg_brakes_new (const LrgBrakesSpec  *spec,
                GError              **error)
{
	LrgBrakes *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_brakes_spec_check (spec, error))
		return NULL;
	self = (LrgBrakes *) g_object_new (LRG_TYPE_BRAKES, NULL);
	self->spec = *spec;
	lrg_brakes_repair (self);
	return self;
}

void
lrg_brakes_get_spec (LrgBrakes     *self,
                     LrgBrakesSpec *out)
{
	g_return_if_fail (LRG_IS_BRAKES (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

void
lrg_brakes_set_parts (LrgBrakes      *self,
                      LrgBrakesParts  parts)
{
	LrgBrakesParts was;

	g_return_if_fail (LRG_IS_BRAKES (self));

	was = self->parts;
	self->parts = parts & (LRG_BRAKES_PART_LINES | LRG_BRAKES_PART_HEAT);
	if (((was ^ self->parts) & LRG_BRAKES_PART_LINES) != 0)
		renew_lines (self);
	if (((was ^ self->parts) & LRG_BRAKES_PART_HEAT) != 0)
		renew_heat (self);
	tell (self);
}

LrgBrakesParts
lrg_brakes_get_parts (LrgBrakes *self)
{
	g_return_val_if_fail (LRG_IS_BRAKES (self), (LrgBrakesParts) 0);

	return self->parts;
}
