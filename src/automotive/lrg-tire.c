/* lrg-tire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A brush model with one bristle.  What touches the road is bent against the rim by
 * z metres, along and across.  Slip bends it further, rolling carries bent tread out of
 * the contact at the back and straight tread in at the front, and past a certain bend
 * all of it slides:
 *
 *     dz/dt = s - |V| z / L          s: slip speed, V: rolling speed, L: relaxation length
 *     F = friction * load * (3 r - 3 r^2 + r^3)     r: z by the bend at which it slides
 *
 * The second line is the brush model with a parabolic pressure (H. B. Pacejka, Tire and
 * Vehicle Dynamics, chapter 3).  Rolling steadily z / L is the slip, whatever L is.
 * Standing, z is a spring that keeps what it has: a car stays on its hill.
 *
 * Where the bend is too much it is taken back the way that the force points, so that what
 * slides on and on has its force against its slip, in both directions together.
 *
 * Pacejka's book, Rhyne's paper, SAE J2452 and the tests by MIRA are cited as they are
 * quoted elsewhere; arXiv 2305.18422 was read.  Numbers with a source have it beside them.  The others are guesses, and say so.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-tire.h"
#include "lrg-vehicle-setup-private.h"

#define STATE_VERSION 1
#define GRAVITY       9.81

/* Half the length that carries shear, by the half chord that the undeformed circle would
 * have in the ground.  Guess: 115 mm for 205/55R16 at 4 kN. */
#define CHORD_SHARE   0.556
/* Pneumatic trail of a small slip by that half length.  A parabolic pressure has 1/3;
 * Pacejka's chapter 3 says that real tires have about 0.5. */
#define TRAIL_SHARE   0.5
/* m of rubber below the grooves that shear with the tread.  Fitted to the cornering
 * stiffness by tread depth of Singh and Sivaramakrishnan, "Extended Pacejka Tire Model for Enhanced Vehicle
 * Stability Control", arXiv 2305.18422, figures 12 and 13. */
#define UNDER_TREAD   0.004
/* Part of the sideways stiffness of the carcass that is left without air.  Guess. */
#define FLAT_SHARE    0.15
/* Grip lost far from the nominal pressure, at twice of it 1/2 of this.  Guess: the same
 * paper finds that pressure hardly matters to it within 20 %. */
#define PRESSURE_LOSS 0.15
/* Dry grip won by a bald tire: the same paper, table 3, has 10 % for 60 % less depth. */
#define BALD_GAIN     (0.10 / 0.60)
/* Wet grip lost by a bald one, by the square of the depth that is gone.  Guess: gives
 * the 37 % longer way to stop with 1.6 mm that is told of tests by MIRA (2003). */
#define BALD_WET_LOSS 0.42
/* Slip speed in m/s, by the slip of the peak, at which half of the fall to sliding is
 * there when nothing rolls.  Guess: some 2 m/s. */
#define FALL_STILL    20.0
/* Damping of the bend, of what is critical for the mass its load stands for.  Guess. */
#define BEND_DAMPING  0.1
/* A wheel that rolls to a halt is wound up by this many m, and damped so (s/m).  Guess:
 * a car rocks once and stands. */
#define ROLL_WIND     0.02
#define ROLL_STILL    22.0
/* Stiffness of a tire on its rim, by its own at nominal pressure, and the part of the
 * sidewall that is squeezed until then.  Guesses. */
#define RIM_STIFFNESS 8.0
#define RIM_AT        0.8
/* Rolling resistance by pressure and load: exponents as in the form of SAE J2452,
 * pressure^-0.4 and load^0.85, of the size that is common for car tires. */
#define ROLL_BY_PRESSURE (-0.4)
#define ROLL_BY_LOAD     0.15
/* Heat: rubber holds about 1900 J/(kg K).  The rest are guesses: 0.3 of the mass is
 * tread, half of the heat goes into it, air takes 6 + 4 v W/(m2 K), the road 1000. */
#define TREAD_MASS       0.3
#define TREAD_HEAT       1900.0
#define HEAT_SHARE       0.5
#define AIR_STILL        6.0
#define AIR_BY_SPEED     4.0
#define ROAD_CONDUCTS    1000.0
/* Grip outside the window: 1 - 0.3 (off / 40 K)^2, not less than half.  Guess. */
#define COLD_LOSS        0.3
#define COLD_RANGE       40.0
/* Part of the tread that is rubber and not groove.  Guess. */
#define RUBBER_SHARE     0.7
#define MOST_PRESSURE    2000.0
/* Water: a tire floats from 6.35 km/h sqrt (kPa) on (Horne and Dreher, "Phenomena of Pneumatic
 * Tire Hydroplaning", NASA TN D-2056, 1963), the lift goes by the square of the speed, and
 * water drags by 1/2 rho 0.7 A v^2 (the same).  That it takes water which the grooves do not
 * swallow is theirs too; how much they do is a guess, by the depth of the tread. */
#define FLOATS_FROM      (6.35 / 3.6)
#define WATER_DRAG       (0.5 * 1000.0 * 0.7)
#define GROOVES_TAKE     0.3
#define WATER_FULL       0.002      /* m above that and the rest of the tread: all of the lift */
/* Chains, by the friction without them: twice on ice of 0.09, 1.6 times on snow of 0.22, from
 * the ways to stop from 20 mph that are told of the tests of the National Safety Council, written
 * from memory.  On dry asphalt a fifth less: a guess. */
#define CHAINS_MOST      2.2
#define CHAINS_FALL      2.6
#define CHAINS_LEAST     0.8
#define CHAINS_SNOW      (CHAINS_MOST * CHAINS_MOST / (4.0 * CHAINS_FALL))

struct _LrgTire
{
	GObject     parent_instance;

	LrgTireSpec spec;
	gdouble     pressure;
	gdouble     depth;
	gdouble     temperature;
	gboolean    wears;
	gboolean    warms;
	gboolean    chained;       /* snow chains */
	gdouble     bend[2];       /* m, along and across: +: pulls the hub to + */
	gdouble     wound;         /* m that it rolled since it was unwound, within ROLL_WIND */

	/* all from here on follows from what is above */
	gdouble     radius;
	gdouble     stiffness;     /* N/m, vertical */
	gdouble     rim_stiffness;
	gdouble     rim_at;        /* m */
	gdouble     new_brush;     /* N by slip and by m of deflection, across, when new */
	gdouble     brush;         /* the same now */
	gdouble     yaw_give;      /* rad by N m of the belt, at its pressure */
	gdouble     hold[2];       /* N/m that it is bent with */
	gdouble     pressure_grip;
	gdouble     roll;          /* rolling resistance by load at its pressure */
	gdouble     worn;          /* 0 new .. 1 bald */
};

/* What a load makes of it. */
typedef struct
{
	gdouble load;
	gdouble deflection;
	gdouble half;              /* m, half the length that carries shear */
	gdouble stiff[2];          /* N by slip */
	gdouble friction[2];
} Contact;

static void lrg_tire_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTire, lrg_tire, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_tire_stateful_init))

G_DEFINE_QUARK (lrg-tire-error-quark, lrg_tire_error)

/* ==========================================================================
 * What it is
 * ========================================================================== */

typedef struct
{
	const gchar *name;
	gsize        at;
	gdouble      least;
	gdouble      most;
} Field;

#define FIELD(name, least, most) { #name, G_STRUCT_OFFSET (LrgTireSpec, name), least, most }

/* All fields, in the order of the struct, which is also that of a saved state. */
static const Field fields[] = {
	FIELD (width, 0.02, 2.0),
	FIELD (sidewall, 0.01, 1.5),
	FIELD (rim_radius, 0.02, 2.0),
	FIELD (tread_width, 0.01, 2.0),
	FIELD (mass, 0.1, 10000.0),
	FIELD (inertia, 1e-4, 1e5),
	FIELD (nominal_load, 50.0, 2e6),
	FIELD (nominal_pressure, 5.0, MOST_PRESSURE),
	FIELD (air_stiffness, 1.0, 1e6),
	FIELD (carcass_stiffness, 100.0, 1e8),
	FIELD (damping, 0.0, 1e6),
	FIELD (tread_stiffness, 1e4, 1e8),
	FIELD (along_share, 0.1, 2.0),
	FIELD (yaw_stiffness, 1.0, 1e9),
	FIELD (friction, 0.01, 5.0),
	FIELD (friction_across, 0.1, 2.0),
	FIELD (load_sensitivity, 0.0, 0.5),
	FIELD (slide_friction, 0.1, 1.0),
	FIELD (slide_slip, 0.05, 10.0),
	FIELD (camber_gain, 0.0, 1.0),
	FIELD (rolling_resistance, 0.0, 0.5),
	FIELD (relaxation_along, 0.005, 10.0),
	FIELD (relaxation_across, 0.005, 10.0),
	FIELD (tread_depth, 0.0005, 0.2),
	FIELD (wear_rate, 0.0, 1e-6),
	FIELD (cold, -100.0, 500.0),
	FIELD (hot, -100.0, 500.0)
};

G_STATIC_ASSERT (G_N_ELEMENTS (fields) * sizeof (gdouble) == sizeof (LrgTireSpec));

static gdouble
get_field (const LrgTireSpec *spec,
           guint              i)
{
	return *(const gdouble *) G_STRUCT_MEMBER_P (spec, fields[i].at);
}

static gboolean
is_from (gdouble value,
         gdouble least,
         gdouble most)
{
	return isfinite (value) && value >= least && value <= most;
}

gboolean
lrg_tire_spec_check (const LrgTireSpec  *spec,
                     GError            **error)
{
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		if (!is_from (get_field (spec, i), fields[i].least, fields[i].most))
		{
			g_set_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_VALUE, "A tire cannot have a %s of %g; it is from %g to %g",
			             fields[i].name, get_field (spec, i), fields[i].least, fields[i].most);
			return FALSE;
		}
	if (spec->tread_width > spec->width)
	{
		g_set_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_VALUE, "The tread_width of a tire, %g m, cannot be more than its width, %g m",
		             spec->tread_width, spec->width);
		return FALSE;
	}
	if (spec->hot <= spec->cold)
	{
		g_set_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_VALUE, "The rubber of a tire cannot be too hot at %g C and too cold below %g C",
		             spec->hot, spec->cold);
		return FALSE;
	}
	return TRUE;
}

typedef enum
{
	KIND_CAR,
	KIND_LIGHT_TRUCK,
	KIND_FLOTATION,
	KIND_TRUCK
} Kind;

/* What common tires of a kind have.  Pressures are usual ones; friction, slide friction
 * and rolling resistance are of the size that is told of such tires, and guesses. */
static const struct
{
	gdouble pressure;
	gdouble friction;
	gdouble slide;
	gdouble roll;
	gdouble depth;
} kinds[] = {
	{ 220.0, 1.00, 0.78, 0.010, 0.008 },
	{ 350.0, 0.90, 0.78, 0.012, 0.012 },
	{ 240.0, 0.85, 0.80, 0.015, 0.013 },
	{ 700.0, 0.80, 0.75, 0.006, 0.015 }
};

/* All of a spec from its size in m.  What is known of 205/55R16 is carried over to other
 * sizes. */
static void
fill (LrgTireSpec *spec,
      gdouble      width,
      gdouble      sidewall,
      gdouble      rim_radius,
      Kind         kind)
{
	const gdouble across = 2.0 * (rim_radius + sidewall);
	/* against 205/55R16, whose width by diameter is this many m2 */
	const gdouble area = width * across / (0.205 * 0.6319);
	const gdouble by_pressure = kinds[kind].pressure / kinds[KIND_CAR].pressure;
	gdouble       root;

	memset (spec, 0, sizeof *spec);
	spec->width = width;
	spec->sidewall = sidewall;
	spec->rim_radius = rim_radius;
	/* T. B. Rhyne, "Development of a Vertical Stiffness Relationship for Belted Radial
	 * Tires", Tire Science and Technology 33(3), 2005:
	 *     tread width = (1.03 - 0.004 aspect) section width
	 *     kg/mm = 0.00028 kPa sqrt (tread width mm * diameter mm) + 3.45 */
	spec->tread_width = CLAMP (1.03 - 0.4 * sidewall / width, 0.4, 1.0) * width;
	root = sqrt (spec->tread_width * across) * 1000.0;
	spec->air_stiffness = 0.00028 * root * 9806.65;
	spec->carcass_stiffness = 3.45 * 9806.65;
	/* guess: as load ratings go, by size and pressure; 4 kN for a middling car */
	spec->nominal_load = 4000.0 * area * by_pressure;
	spec->nominal_pressure = kinds[kind].pressure;
	/* guess: 9 kg, more with size and with the plies that pressure needs; most of it is
	 * near the tread */
	spec->mass = 9.0 * area * (across / 0.6319) * lrg_det_pow (by_pressure, 0.4);
	spec->inertia = 0.8 * spec->mass * 0.25 * across * across;
	/* guess: about 0.5 ms of its stiffness, little beside a shock absorber */
	spec->damping = 5e-4 * (spec->air_stiffness * spec->nominal_pressure + spec->carcass_stiffness);
	/* tread rubber has a shear modulus of 1 to 2 MPa; this and the next two are fitted to
	 * the figures 12 and 13 of arXiv 2305.18422 */
	spec->tread_stiffness = 1.6e6;
	spec->along_share = 0.75;
	spec->yaw_stiffness = 4200.0 * area * by_pressure * across / 0.6319;
	spec->friction = kinds[kind].friction;
	spec->friction_across = 0.95;
	/* arXiv 2305.18422, figure 15: 1.27 at a third of the load, 1.16 at all of it, 1.05 at
	 * five thirds */
	spec->load_sensitivity = 0.14;
	spec->slide_friction = kinds[kind].slide;
	spec->slide_slip = 0.4;                   /* guess */
	spec->camber_gain = 0.05;                 /* guess: about its load by radian */
	spec->rolling_resistance = kinds[kind].roll;
	spec->relaxation_along = 0.3 * across / 0.6319;     /* guess: about a radius */
	spec->relaxation_across = 0.5 * across / 0.6319;    /* guess: a radius and a half */
	spec->tread_depth = kinds[kind].depth;
	/* guess: wears out in some 40000 km of driving like most do */
	spec->wear_rate = 2e-11;
	spec->cold = 5.0;                         /* guess, as is the next */
	spec->hot = 100.0;
}

void
lrg_tire_spec_init (LrgTireSpec *spec)
{
	g_return_if_fail (spec != NULL);

	fill (spec, 0.205, 0.205 * 55.0 / 100.0, 16.0 * 0.0127, KIND_CAR);
}

/* A number without a sign, digits with one point at most; moves @at past it. */
static gboolean
scan (const gchar **at,
      gdouble      *out)
{
	const gchar *p = *at;
	gdouble      value = 0.0;
	gdouble      part = 1.0;
	guint        digits = 0;

	for (; g_ascii_isdigit (*p) && digits < 6; p++, digits++)
		value = 10.0 * value + (*p - '0');
	if (digits == 0)
		return FALSE;
	if (*p == '.')
	{
		p++;
		if (!g_ascii_isdigit (*p))
			return FALSE;
		for (; g_ascii_isdigit (*p) && digits < 9; p++, digits++)
		{
			value = 10.0 * value + (*p - '0');
			part *= 10.0;
		}
	}
	if (g_ascii_isdigit (*p))
		return FALSE;
	*at = p;
	*out = value / part;
	return TRUE;
}

/* What is between the width and the rim: R, ZR, B, D or a dash. */
static gboolean
scan_build (const gchar **at)
{
	const gchar *p = *at;

	if (g_ascii_toupper (*p) == 'Z')
		p++;
	if (*p == '\0' || strchr ("RBD-", g_ascii_toupper (*p)) == NULL || (p != *at && g_ascii_toupper (*p) != 'R'))
		return FALSE;
	*at = p + 1;
	return TRUE;
}

gboolean
lrg_tire_spec_parse (const gchar  *size,
                     LrgTireSpec  *spec,
                     GError      **error)
{
	const gchar *p = size;
	LrgTireSpec  read;
	gdouble      first;
	gdouble      second;
	gdouble      rim;
	gdouble      width;
	gdouble      sidewall;
	Kind         kind = KIND_CAR;
	gboolean     light = FALSE;

	g_return_val_if_fail (size != NULL, FALSE);
	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	while (g_ascii_isspace (*p))
		p++;
	if (g_ascii_strncasecmp (p, "LT", 2) == 0)
	{
		light = TRUE;
		p += 2;
	}
	else if (g_ascii_toupper (*p) == 'P')
		p++;
	if (!scan (&p, &first))
		goto refused;
	if (*p == '/')
	{
		/* mm wide, and the sidewall in percent of that */
		p++;
		if (!scan (&p, &second) || !scan_build (&p) || !scan (&p, &rim))
			goto refused;
		width = first / 1000.0;
		sidewall = width * second / 100.0;
	}
	else if (g_ascii_toupper (*p) == 'X')
	{
		/* inches high, inches wide */
		p++;
		if (!scan (&p, &second) || !scan_build (&p) || !scan (&p, &rim))
			goto refused;
		width = second * 0.0254;
		sidewall = (first - rim) * 0.0127;
		kind = KIND_FLOTATION;
	}
	else
	{
		/* inches wide and nothing of its height: 11R22.5 is 1.05 m high */
		if (first >= 20.0 || !scan_build (&p) || !scan (&p, &rim))
			goto refused;
		width = first * 0.0254;
		sidewall = 0.857 * width;
	}
	if (g_ascii_strncasecmp (p, "LT", 2) == 0)
	{
		light = TRUE;
		p += 2;
	}
	else if (g_ascii_toupper (*p) == 'C')
	{
		light = TRUE;
		p++;
	}
	if (*p != '\0' && !g_ascii_isspace (*p))
		goto refused;
	/* rims of heavy trucks end in a half inch */
	if (rim >= 17.0 && rim - floor (rim) == 0.5)
		kind = KIND_TRUCK;
	else if (light && kind == KIND_CAR)
		kind = KIND_LIGHT_TRUCK;
	/* only sizes that somebody could mean: of a toy up to a mining truck */
	if (!is_from (width, 0.05, 1.6) || !is_from (rim, 3.0, 70.0) || !is_from (sidewall / width, 0.15, 1.3))
		goto refused;
	fill (&read, width, sidewall, rim * 0.0127, kind);
	if (!lrg_tire_spec_check (&read, NULL))
		goto refused;
	*spec = read;
	return TRUE;

refused:
	g_set_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_SIZE, "\"%s\" is not a size of a tire, as 205/55R16, LT265/70R17 or 35x12.5R17", size);
	return FALSE;
}

/* ==========================================================================
 * What follows from it
 * ========================================================================== */

/* After a change of the tread. */
static void
follow_tread (LrgTire *self)
{
	self->brush = self->new_brush * (self->spec.tread_depth + UNDER_TREAD) / (self->depth + UNDER_TREAD);
	self->worn = 1.0 - self->depth / self->spec.tread_depth;
}

/* After a change of the spec, the pressure or the tread. */
static void
follow (LrgTire *self)
{
	const LrgTireSpec *spec = &self->spec;
	const gdouble      ratio = self->pressure / spec->nominal_pressure;
	const gdouble      firm = FLAT_SHARE + (1.0 - FLAT_SHARE) * ratio;
	const gdouble      nominal = spec->air_stiffness * spec->nominal_pressure + spec->carcass_stiffness;
	const gdouble      sunk = spec->nominal_load / nominal;
	gdouble            new_brush;
	gdouble            across;

	self->radius = spec->rim_radius + spec->sidewall;
	self->stiffness = spec->air_stiffness * self->pressure + spec->carcass_stiffness;
	self->rim_stiffness = RIM_STIFFNESS * nominal;
	self->rim_at = RIM_AT * spec->sidewall;
	/* 2 c a^2 by slip, where a^2 is CHORD_SHARE^2 * 2 R * deflection, and c the shear
	 * modulus by the depth of what shears */
	new_brush = 4.0 * CHORD_SHARE * CHORD_SHARE * self->radius * spec->tread_width * spec->tread_stiffness / (spec->tread_depth + UNDER_TREAD);
	self->new_brush = new_brush;
	self->yaw_give = 1.0 / (spec->yaw_stiffness * firm);
	/* The relaxation length is the stiffness against slip by that of the bend.  The
	 * latter is of the carcass: it goes by pressure and not by load. */
	across = 1.0 / (1.0 / (new_brush * sunk) + TRAIL_SHARE * CHORD_SHARE * sqrt (2.0 * self->radius * sunk) / spec->yaw_stiffness);
	self->hold[0] = spec->along_share * new_brush * sunk / spec->relaxation_along * firm;
	self->hold[1] = across / spec->relaxation_across * firm;
	self->pressure_grip = 1.0 - PRESSURE_LOSS * (ratio - 1.0) * (ratio - 1.0) / (1.0 + (ratio - 1.0) * (ratio - 1.0));
	self->roll = spec->rolling_resistance * lrg_det_pow (MAX (ratio, 0.05), ROLL_BY_PRESSURE);
	follow_tread (self);
}

/* What a ground of @friction holds against steel links. */
static gdouble
chain (gdouble friction)
{
	if (friction < CHAINS_MOST / (2.0 * CHAINS_FALL))
		return friction * (CHAINS_MOST - CHAINS_FALL * friction);
	return MAX (CHAINS_SNOW, CHAINS_LEAST * friction);
}

/* The part of its load that @water bears at @speed. */
static gdouble
find_float (const LrgTire *self,
            gdouble        water,
            gdouble        speed)
{
	const gdouble deep = (water - GROOVES_TAKE * self->depth) / ((1.0 - GROOVES_TAKE) * self->depth + WATER_FULL);

	if (deep <= 0.0)
		return 0.0;
	/* without air the carcass still presses a little */
	return MIN (MIN (deep, 1.0) * speed * speed / (FLOATS_FROM * FLOATS_FROM * MAX (self->pressure, 20.0)), 1.0);
}

static gdouble
get_deflection (const LrgTire *self,
                gdouble        load)
{
	const gdouble soft = self->stiffness * self->rim_at;

	if (load <= soft)
		return load / self->stiffness;
	return self->rim_at + (load - soft) / (self->stiffness + self->rim_stiffness);
}

/* What a @load of more than 0 makes of it, on dry ground or wet. */
static void
touch (const LrgTire *self,
       gdouble        load,
       gdouble        wetness,
       Contact       *out)
{
	const LrgTireSpec *spec = &self->spec;
	const gdouble      dry = 1.0 + BALD_GAIN * self->worn;
	const gdouble      wet = 1.0 - BALD_WET_LOSS * self->worn * self->worn;
	gdouble            brush;
	gdouble            grip;

	out->load = load;
	out->deflection = get_deflection (self, load);
	out->half = CHORD_SHARE * sqrt (2.0 * self->radius * out->deflection);
	brush = self->brush * out->deflection;
	out->stiff[0] = spec->along_share * brush;
	/* a sideways force acts behind the middle and turns the belt out of the slip */
	out->stiff[1] = brush / (1.0 + brush * TRAIL_SHARE * out->half * self->yaw_give);

	grip = spec->friction * self->pressure_grip * (dry + (wet - dry) * wetness);
	grip /= 1.0 + spec->load_sensitivity * (load / spec->nominal_load - 1.0);
	if (self->warms)
	{
		const gdouble off = MAX (spec->cold - self->temperature, self->temperature - spec->hot) / COLD_RANGE;

		if (off > 0.0)
			grip *= MAX (1.0 - COLD_LOSS * off * off, 0.5);
	}
	out->friction[0] = grip;
	out->friction[1] = grip * spec->friction_across;
}

/* ==========================================================================
 * Asking and changing
 * ========================================================================== */

LrgTire *
lrg_tire_new (const LrgTireSpec  *spec,
              GError            **error)
{
	LrgTire *self;

	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (spec != NULL && !lrg_tire_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_TIRE, NULL);
	if (spec != NULL)
	{
		self->spec = *spec;
		self->pressure = spec->nominal_pressure;
		self->depth = spec->tread_depth;
		follow (self);
	}
	return self;
}

void
lrg_tire_get_spec (LrgTire     *self,
                   LrgTireSpec *out)
{
	g_return_if_fail (LRG_IS_TIRE (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

gdouble
lrg_tire_get_radius (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), 0.0);
	return self->radius;
}

gboolean
lrg_tire_set_pressure (LrgTire *self,
                       gdouble  kpa)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), FALSE);

	if (!is_from (kpa, 0.0, MOST_PRESSURE))
		return FALSE;
	/* asked for in each step, it costs nothing while it stays */
	if (kpa != self->pressure)
	{
		self->pressure = kpa;
		follow (self);
	}
	return TRUE;
}

gdouble
lrg_tire_get_pressure (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), 0.0);
	return self->pressure;
}

gboolean
lrg_tire_set_tread_depth (LrgTire *self,
                          gdouble  depth)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), FALSE);

	if (!is_from (depth, 0.0, self->spec.tread_depth))
		return FALSE;
	self->depth = depth;
	follow_tread (self);
	return TRUE;
}

gdouble
lrg_tire_get_tread_depth (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), 0.0);
	return self->depth;
}

void
lrg_tire_set_chains (LrgTire  *self,
                     gboolean  chains)
{
	g_return_if_fail (LRG_IS_TIRE (self));

	self->chained = chains != FALSE;
}

gboolean
lrg_tire_get_chains (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), FALSE);
	return self->chained;
}

gboolean
lrg_tire_set_temperature (LrgTire *self,
                          gdouble  celsius)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), FALSE);

	if (!is_from (celsius, -100.0, 1000.0))
		return FALSE;
	self->temperature = celsius;
	return TRUE;
}

gdouble
lrg_tire_get_temperature (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), 0.0);
	return self->temperature;
}

void
lrg_tire_set_wears (LrgTire  *self,
                    gboolean  wears)
{
	g_return_if_fail (LRG_IS_TIRE (self));
	self->wears = wears != FALSE;
}

gboolean
lrg_tire_get_wears (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), FALSE);
	return self->wears;
}

void
lrg_tire_set_warms (LrgTire  *self,
                    gboolean  warms)
{
	g_return_if_fail (LRG_IS_TIRE (self));
	self->warms = warms != FALSE;
}

gboolean
lrg_tire_get_warms (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), FALSE);
	return self->warms;
}

gdouble
lrg_tire_get_load (LrgTire *self,
                   gdouble  deflection,
                   gdouble  deflection_speed)
{
	gdouble load;

	g_return_val_if_fail (LRG_IS_TIRE (self), 0.0);

	if (!(deflection > 0.0) || !isfinite (deflection))
		return 0.0;
	load = self->stiffness * deflection;
	if (deflection > self->rim_at)
		load += self->rim_stiffness * (deflection - self->rim_at);
	if (isfinite (deflection_speed))
		load += self->spec.damping * deflection_speed;
	return MAX (load, 0.0);
}

gdouble
lrg_tire_get_deflection (LrgTire *self,
                         gdouble  load)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), 0.0);
	return load > 0.0 && isfinite (load) ? get_deflection (self, load) : 0.0;
}

gdouble
lrg_tire_get_stiffness (LrgTire *self)
{
	g_return_val_if_fail (LRG_IS_TIRE (self), 0.0);
	return self->stiffness;
}

void
lrg_tire_get_footprint (LrgTire *self,
                        gdouble  load,
                        gdouble *length,
                        gdouble *width,
                        gdouble *ground_pressure)
{
	gdouble l = 0.0;
	gdouble w = 0.0;
	gdouble p = 0.0;

	g_return_if_fail (LRG_IS_TIRE (self));

	if (load > 0.0 && isfinite (load))
	{
		const LrgTireSpec *spec = &self->spec;
		const gdouble      deflection = get_deflection (self, load);
		/* the carcass bears as much as this pressure would */
		const gdouble area = load / (1000.0 * (self->pressure + spec->carcass_stiffness / spec->air_stiffness));
		const gdouble chord = 2.0 * sqrt (deflection * (2.0 * self->radius - MIN (deflection, self->radius)));

		/* An oval that grows both ways until it is as wide as the tread, when it is about
		 * a third as long as that (guess), and then only longer.  It cannot be longer than
		 * what a wheel of that radius has within the ground. */
		w = MIN (sqrt (area / 0.35), spec->tread_width);
		l = MIN (area / w, chord);
		p = load / (l * w);
	}
	if (length != NULL)
		*length = l;
	if (width != NULL)
		*width = w;
	if (ground_pressure != NULL)
		*ground_pressure = p;
}

/* touch() for a load from outside; %FALSE for none. */
static gboolean
ask (LrgTire *self,
     gdouble  load,
     gdouble  wetness,
     Contact *out)
{
	if (!(load > 0.0) || !isfinite (load))
		return FALSE;
	touch (self, load, isfinite (wetness) ? CLAMP (wetness, 0.0, 1.0) : 0.0, out);
	return TRUE;
}

void
lrg_tire_get_slip_stiffness (LrgTire *self,
                             gdouble  load,
                             gdouble *along,
                             gdouble *across)
{
	Contact  contact;
	gboolean is;

	g_return_if_fail (LRG_IS_TIRE (self));

	is = ask (self, load, 0.0, &contact);
	if (along != NULL)
		*along = is ? contact.stiff[0] : 0.0;
	if (across != NULL)
		*across = is ? contact.stiff[1] : 0.0;
}

void
lrg_tire_get_friction (LrgTire *self,
                       gdouble  load,
                       gdouble  wetness,
                       gdouble *along,
                       gdouble *across)
{
	Contact  contact;
	gboolean is;

	g_return_if_fail (LRG_IS_TIRE (self));

	is = ask (self, load, wetness, &contact);
	if (along != NULL)
		*along = is ? contact.friction[0] : 0.0;
	if (across != NULL)
		*across = is ? contact.friction[1] : 0.0;
}

void
lrg_tire_get_peak_slip (LrgTire *self,
                        gdouble  load,
                        gdouble *along,
                        gdouble *across)
{
	Contact  contact;
	gboolean is;

	g_return_if_fail (LRG_IS_TIRE (self));

	is = ask (self, load, 0.0, &contact);
	if (along != NULL)
		*along = is ? 3.0 * contact.friction[0] * load / contact.stiff[0] : 0.0;
	if (across != NULL)
		*across = is ? 3.0 * contact.friction[1] * load / contact.stiff[1] : 0.0;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

void
lrg_tire_input_init (LrgTireInput *input)
{
	g_return_if_fail (input != NULL);

	memset (input, 0, sizeof *input);
	input->friction = 1.0;
	input->air_temperature = 20.0;
	input->ground_temperature = 20.0;
}

/* @value within its limits; 0 and *@good FALSE for what is no number. */
static gdouble
take (gdouble   value,
      gdouble   least,
      gdouble   most,
      gboolean *good)
{
	if (!isfinite (value))
	{
		*good = FALSE;
		return CLAMP (0.0, least, most);
	}
	return CLAMP (value, least, most);
}

/* Takes back what @bend, by the bend at which all slides, is longer than 1: by l times
 * the force that there is after it.  So each part becomes itself by 1 + l @hold, with the
 * l for which the length is 1. */
static void
slide_back (gdouble       bend[2],
            const gdouble hold[2])
{
	const gdouble most = MAX (hold[0], hold[1]);
	const gdouble a = hold[0] / most;
	const gdouble b = hold[1] / most;
	/* exact when both are as stiff, else too little, from where Newton's way does not
	 * overshoot */
	gdouble l = lrg_det_hypot (bend[0], bend[1]) - 1.0;
	gdouble x = bend[0];
	gdouble y = bend[1];
	gdouble length;
	guint   i;

	for (i = 0; i < 12; i++)
	{
		const gdouble over_x = 1.0 / (1.0 + l * a);
		const gdouble over_y = 1.0 / (1.0 + l * b);
		gdouble       off;

		x = bend[0] * over_x;
		y = bend[1] * over_y;
		off = x * x + y * y - 1.0;
		if (off < 1e-12)
			break;
		l += off / (2.0 * (x * x * a * over_x + y * y * b * over_y));
	}
	/* and what is left of the 1e-12 */
	length = lrg_det_hypot (x, y);
	bend[0] = x / length;
	bend[1] = y / length;
}

/* Warms and cools: towards what air and road take, in one implicit step. */
static void
warm (LrgTire            *self,
      const LrgTireInput *in,
      gdouble             load,
      gdouble             speed,
      gdouble             heat,
      gdouble             dt)
{
	const LrgTireSpec *spec = &self->spec;
	const gdouble      by = dt / (TREAD_MASS * TREAD_HEAT * spec->mass);
	const gdouble      air = (AIR_STILL + AIR_BY_SPEED * speed) * 2.0 * G_PI * self->radius * spec->tread_width;
	gboolean           good = TRUE;
	const gdouble      air_is = take (in->air_temperature, -100.0, 1000.0, &good);
	const gdouble      ground_is = take (in->ground_temperature, -100.0, 1000.0, &good);
	gdouble            road = 0.0;

	if (load > 0.0)
	{
		gdouble length;
		gdouble width;

		lrg_tire_get_footprint (self, load, &length, &width, NULL);
		road = ROAD_CONDUCTS * length * width;
	}
	self->temperature = (self->temperature + by * (HEAT_SHARE * heat + air * air_is + road * ground_is)) / (1.0 + by * (air + road));
	self->temperature = CLAMP (self->temperature, -100.0, 1000.0);
}

gboolean
lrg_tire_step (LrgTire            *self,
               const LrgTireInput *in,
               gdouble             dt,
               LrgTireOutput      *out)
{
	const LrgTireSpec *spec;
	Contact            contact;
	gboolean           good = TRUE;
	gdouble            load;
	gdouble            vx;
	gdouble            vy;
	gdouble            spin;
	gdouble            camber;
	gdouble            friction;
	gdouble            slide;
	gdouble            wetness;
	gdouble            radius;
	gdouble            rolls;
	gdouble            past;
	gdouble            slip[2];
	gdouble            limit[2];
	gdouble            most[2];
	gdouble            keep[2];
	gdouble            bend[2];
	gdouble            rate[2];
	gdouble            force[2];
	gdouble            grip;
	gdouble            shape;
	gdouble            left;
	gdouble            damping;
	gdouble            used;
	gdouble            slides = 0.0;
	gdouble            give;
	gdouble            length;
	gdouble            water;
	gdouble            wound;
	gdouble            turn;
	gdouble            roll;
	gdouble            rub;
	gdouble            lost;
	guint              i;

	g_return_val_if_fail (LRG_IS_TIRE (self), FALSE);
	g_return_val_if_fail (in != NULL, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	spec = &self->spec;
	memset (out, 0, sizeof *out);
	dt = take (dt, 0.0, 1.0, &good);
	load = take (in->load, 0.0, 1e8, &good);
	vx = take (in->vx, -1e4, 1e4, &good);
	vy = take (in->vy, -1e4, 1e4, &good);
	spin = take (in->spin, -1e6, 1e6, &good);
	camber = take (in->camber, -1.0, 1.0, &good);
	friction = take (in->friction, 0.0, 10.0, &good);
	slide = take (in->slide_friction, 0.0, 1.0, &good);
	wetness = take (in->wetness, 0.0, 1.0, &good);
	give = take (in->ground_give, 0.0, 10.0, &good);
	length = take (in->ground_length, 0.0, 100.0, &good);
	water = take (in->water, 0.0, 10.0, &good);
	if (self->chained)
		friction = chain (friction);
	if (give > 0.0)
		slide = 1.0;
	else if (slide == 0.0)
		slide = spec->slide_friction;

	out->effective_radius = out->loaded_radius = self->radius;
	if (load < 1e-3)
	{
		/* in the air: it springs straight at once */
		if (dt > 0.0)
		{
			self->bend[0] = self->bend[1] = self->wound = 0.0;
			if (self->warms)
				warm (self, in, 0.0, fabs (vx), 0.0, dt);
		}
		return good;
	}
	touch (self, load, wetness, &contact);
	/* The belt is not much shorter than when it is round, so a radial tire rolls farther
	 * than its height says: Pacejka's chapter 1 has about a third of the deflection. */
	radius = self->radius - contact.deflection / 3.0;
	out->effective_radius = radius;
	out->loaded_radius = self->radius - MIN (contact.deflection, self->radius);
	rolls = fabs (spin * radius);
	slip[0] = spin * radius - vx;
	slip[1] = spec->camber_gain * camber * rolls - vy;

	/* Past the slip of the peak friction falls to that of sliding, by slip and by speed.
	 * It goes by what the wheel does and not by the bend: nothing to swing. */
	for (i = 0; i < 2; i++)
	{
		if (give > 0.0)
		{
			/* Soil under the tread is a second spring behind it.  Janosi and Hanamoto:
			 * it holds 1 - K / (s L) (1 - exp (-s L / K)) of its most at slip s, which
			 * begins as s L / (2 K). */
			const gdouble soil = friction * load * MAX (length, 2.0 * contact.half) / (2.0 * give);

			contact.friction[i] = friction;
			contact.stiff[i] = contact.stiff[i] * soil / MAX (contact.stiff[i] + soil, 1e-9);
		}
		else
			contact.friction[i] *= friction;
		most[i] = contact.friction[i] * load;
		limit[i] = 3.0 * most[i] / contact.stiff[i];
	}
	if (water > 0.0 && give <= 0.0)
	{
		out->floats = find_float (self, water, fabs (vx));
		for (i = 0; i < 2; i++)
		{
			most[i] *= 1.0 - out->floats;
			limit[i] *= 1.0 - out->floats;
		}
	}
	if (most[0] < 1e-6 || most[1] < 1e-6)
	{
		limit[0] = limit[1] = most[0] = most[1] = 0.0;
		past = 0.0;
	}
	else
		past = lrg_det_hypot (slip[0] / limit[0], slip[1] / limit[1]) - rolls;
	if (past > 0.0)
	{
		const gdouble fall = MAX (spec->slide_slip / limit[0] - 1.0, 0.5);
		const gdouble less = 1.0 - (1.0 - slide) * past / (past + fall * rolls + FALL_STILL);

		for (i = 0; i < 2; i++)
			most[i] *= less;
	}

	if (give > 0.0 && rolls > 1e-6)
	{
		/* Soil comes to its most far more slowly than bristles do.  By what the wheel
		 * does, again, and not by the bend. */
		const gdouble by = lrg_det_hypot (slip[0], slip[1]) * MAX (length, 2.0 * contact.half) / (rolls * give);

		if (by > 1e-3)
		{
			const gdouble soil = by < 60.0 ? 1.0 + lrg_det_expm1 (-by) / by : 1.0 - 1.0 / by;
			const gdouble left_of = 1.0 - MIN (by / 6.0, 1.0);
			const gdouble less = MIN (soil / (1.0 - left_of * left_of * left_of), 1.0);

			for (i = 0; i < 2; i++)
				most[i] *= less;
		}
	}

	/* the bend after the step, by that at which all slides */
	for (i = 0; i < 2; i++)
	{
		limit[i] = 3.0 * most[i] / self->hold[i];
		keep[i] = 1.0 / (1.0 + dt * rolls * self->hold[i] / contact.stiff[i]);
		bend[i] = limit[i] > 0.0 ? (self->bend[i] + dt * slip[i]) * keep[i] / limit[i] : 0.0;
	}
	grip = lrg_det_hypot (bend[0], bend[1]);
	if (grip > 1.0)
	{
		gdouble before[2];

		before[0] = bend[0];
		before[1] = bend[1];
		slide_back (bend, self->hold);
		if (dt > 0.0)
			slides = lrg_det_hypot ((before[0] - bend[0]) * limit[0], (before[1] - bend[1]) * limit[1]) / dt;
		grip = 1.0;
	}
	left = 1.0 - grip;
	shape = 3.0 - 3.0 * grip + grip * grip;       /* force by bend */

	/* The force of the bend, and rubber that damps while it is bent.  Both together never
	 * more than friction holds. */
	damping = 2.0 * BEND_DAMPING * sqrt (load / GRAVITY);
	rub = lost = 0.0;
	for (i = 0; i < 2; i++)
	{
		const gdouble now = bend[i] * limit[i];
		const gdouble spring = most[i] * bend[i] * shape;
		gdouble       damps;

		rate[i] = dt > 0.0 ? (now - self->bend[i]) / dt : 0.0;
		rub += spring * (slip[i] - rate[i]);
		damps = CLAMP (damping * sqrt (self->hold[i]) * rate[i], -most[i], most[i]);
		lost += damps * rate[i];
		force[i] = spring + damps;
		if (dt > 0.0)
			self->bend[i] = now;
	}
	rub = dt > 0.0 ? MAX (rub, 0.0) : 0.0;
	used = most[0] > 0.0 ? lrg_det_hypot (force[0] / most[0], force[1] / most[1]) : 0.0;
	if (used > 1.0)
	{
		force[0] /= used;
		force[1] /= used;
	}
	out->fx = force[0];
	out->fy = force[1];
	out->grip = MIN (used, 1.0);
	out->slide_speed = slides;
	/* what faster spin adds: to the bend in this step, and to its speed */
	if (used < 1.0 && grip < 1.0 && dt > 0.0)
		out->dfx_dspin = (self->hold[0] * left * left * dt + damping * sqrt (self->hold[0])) * keep[0] * radius;
	/* the trail of the brush model, which is gone when all slides */
	out->mz = -force[1] * TRAIL_SHARE * contact.half * left * left * left / (1.0 - grip + grip * grip / 3.0);

	/* Rolling resistance winds up first, like a spring that is damped, and holds a wheel
	 * that has come to rest. */
	roll = self->roll * load / (1.0 + ROLL_BY_LOAD * (load / spec->nominal_load - 1.0));
	roll *= 1.0 + MIN (rolls * rolls / 6400.0, 4.0);          /* guess: 17 % more at 120 km/h */
	wound = CLAMP (self->wound + dt * spin * radius, -ROLL_WIND, ROLL_WIND);
	turn = wound / ROLL_WIND + ROLL_STILL * spin * radius;
	if (fabs (turn) < 1.0)
		out->spin_slope = roll * radius * radius * (dt / ROLL_WIND + ROLL_STILL);
	out->roll_torque = -roll * radius * CLAMP (turn, -1.0, 1.0);
	if (dt > 0.0)
		self->wound = wound;

	out->spin_torque = out->roll_torque - out->fx * radius;
	out->spin_slope += out->dfx_dspin * radius;
	/* it pushes water out of the way, which holds the hub back and turns nothing */
	if (water > 0.0 && give <= 0.0)
		out->fx -= WATER_DRAG * spec->tread_width * MIN (water, self->radius) * (1.0 - 0.5 * out->floats) * vx * fabs (vx);
	out->slip_ratio = (spin * radius - vx) / MAX (fabs (vx), 0.5);
	out->slip_angle = lrg_det_atan2 (vy, MAX (fabs (vx), 0.5));
	/* what goes in, less what the bend keeps */
	out->heat = rub + lost + MAX (-out->roll_torque * spin, 0.0);

	if (dt > 0.0 && self->wears && rub > 0.0 && self->depth > 0.0)
	{
		self->depth -= dt * rub * spec->wear_rate / (2.0 * G_PI * self->radius * spec->tread_width * RUBBER_SHARE);
		self->depth = MAX (self->depth, 0.0);
		follow_tread (self);
	}
	if (dt > 0.0 && self->warms)
		warm (self, in, load, fabs (vx), out->heat, dt);
	return good;
}

void
lrg_tire_reset (LrgTire *self)
{
	g_return_if_fail (LRG_IS_TIRE (self));

	self->bend[0] = self->bend[1] = self->wound = 0.0;
}

/* ==========================================================================
 * State
 * ========================================================================== */

static const gchar *
lrg_tire_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "tire";
}

static void
lrg_tire_save_state (LrgSimStateful *stateful,
                     LrgStateBuffer *buffer)
{
	LrgTire *self = LRG_TIRE (stateful);
	guint    i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint8 (buffer, (guint8) ((self->wears ? 1 : 0) | (self->warms ? 2 : 0) | (self->chained ? 4 : 0)));
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		lrg_state_buffer_write_double (buffer, get_field (&self->spec, i));
	lrg_state_buffer_write_double (buffer, self->pressure);
	lrg_state_buffer_write_double (buffer, self->depth);
	lrg_state_buffer_write_double (buffer, self->temperature);
	lrg_state_buffer_write_double (buffer, self->bend[0]);
	lrg_state_buffer_write_double (buffer, self->bend[1]);
	lrg_state_buffer_write_double (buffer, self->wound);
}

static gboolean
lrg_tire_load_state (LrgSimStateful  *stateful,
                     LrgStateBuffer  *buffer,
                     GError         **error)
{
	LrgTire      *self = LRG_TIRE (stateful);
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const guint8  flags = lrg_state_buffer_read_uint8 (buffer);
	LrgTireSpec   spec;
	gdouble       pressure;
	gdouble       depth;
	gdouble       temperature;
	gdouble       bend[2];
	gdouble       wound;
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		*(gdouble *) G_STRUCT_MEMBER_P (&spec, fields[i].at) = lrg_state_buffer_read_double (buffer);
	pressure = lrg_state_buffer_read_double (buffer);
	depth = lrg_state_buffer_read_double (buffer);
	temperature = lrg_state_buffer_read_double (buffer);
	bend[0] = lrg_state_buffer_read_double (buffer);
	bend[1] = lrg_state_buffer_read_double (buffer);
	wound = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || flags > 7 || !lrg_tire_spec_check (&spec, NULL) || !is_from (pressure, 0.0, MOST_PRESSURE) ||
	    !is_from (depth, 0.0, spec.tread_depth) || !is_from (temperature, -100.0, 1000.0) || !is_from (bend[0], -1e6, 1e6) ||
	    !is_from (bend[1], -1e6, 1e6) || !is_from (wound, -ROLL_WIND, ROLL_WIND))
	{
		g_set_error (error, LRG_TIRE_ERROR, LRG_TIRE_ERROR_STATE, "The state of a tire is damaged, or of version %u and not %u", version, STATE_VERSION);
		return FALSE;
	}
	self->spec = spec;
	self->pressure = pressure;
	self->depth = depth;
	self->temperature = temperature;
	self->wears = (flags & 1) != 0;
	self->warms = (flags & 2) != 0;
	self->chained = (flags & 4) != 0;
	self->bend[0] = bend[0];
	self->bend[1] = bend[1];
	self->wound = wound;
	follow (self);
	return TRUE;
}

static void
lrg_tire_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_tire_get_state_id;
	iface->save_state = lrg_tire_save_state;
	iface->load_state = lrg_tire_load_state;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_tire_class_init (LrgTireClass *klass)
{
	(void) klass;
}

static void
lrg_tire_init (LrgTire *self)
{
	lrg_tire_spec_init (&self->spec);
	self->pressure = self->spec.nominal_pressure;
	self->depth = self->spec.tread_depth;
	self->temperature = 20.0;
	follow (self);
}

/* ==========================================================================
 * Another setup
 * ========================================================================== */

void
_lrg_tire_take_over (LrgTire *self,
                     LrgTire *was,
                     gboolean refill)
{
	if (!refill)
		self->pressure = was->pressure;
	self->depth = MIN (was->depth, self->spec.tread_depth);
	self->temperature = was->temperature;
	self->wears = was->wears;
	self->warms = was->warms;
	self->bend[0] = was->bend[0];
	self->bend[1] = was->bend[1];
	self->wound = was->wound;
	follow (self);
}
