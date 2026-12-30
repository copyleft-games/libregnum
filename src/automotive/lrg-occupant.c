/* lrg-occupant.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOccupant: five masses in the frame of the car.  Pelvis and chest are joined by a spine,
 * the head stands on a neck at its end, the hands hang on arms.  The car pushes nobody: it
 * gets slower, they go on, and what they meet slows them: belt, airbag, knee bolster, wheel,
 * glass.  Everything that yields does it by one law (crush()), which only ever takes energy.
 *
 * At rest all forces are in balance by construction (find_rest()): so nothing has to settle,
 * and somebody asleep is as they would be after any time.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-occupant.h"
#include "lrg-occupant-private.h"

#define STATE_VERSION 1u
#define G             9.81
#define ATMOSPHERE    101325.0

/* s; short enough for the stiffest spring on the lightest mass */
#define PACE     0.00025
/* steps of PACE in 15 ms and in 3 ms */
#define HIC_LONG 60
#define CLIP     12

/* of the mass of the person: the parts of a Hybrid III 50th percentile dummy (49 CFR 572
 * subpart E), with the belly shared out and the thighs at the pelvis.  Lower legs and feet
 * stand on the floor and are left out */
#define SHARE_PELVIS 0.45
#define SHARE_CHEST  0.34
#define SHARE_HEAD   0.060
#define SHARE_HAND   0.029

/* m along the back from the hips: the middle of the chest, the beginning of the neck; and
 * the middle of the head from there.  Of the same dummy, rounded */
#define SPINE        0.30
#define NECK_AT      0.46
#define NECK         0.19
#define CHEST_DEEP   0.115
#define HEAD_RADIUS  0.10
#define HAND_RADIUS  0.13     /* from its middle to the tips of the fingers */

/* N/m and N s/m along spine and neck; guesses, stiff enough to stretch by about 1 cm */
#define SPINE_K 250e3
#define SPINE_C 1500.0
#define NECK_K  120e3
#define NECK_C  350.0
/* N m/rad of bending forward at the hips and to the side (more than the 90 that let somebody
 * fall over), where the belly meets the thighs, and there; guesses */
#define HIP_K      30.0
#define HIP_SIDE   160.0
#define HIP_C      15.0
#define HIP_STOP   1.25
#define HIP_STOP_K 500.0
/* the neck: 88 N m near 70 degrees forward and 47 near 80 back, as the corridors of the neck
 * of that dummy have it (49 CFR 572.33) */
#define FLEX_K        45.0
#define FLEX_STOP     1.05
#define EXTEND_K      30.0
#define EXTEND_STOP   1.20
#define NECK_STOP_K   300.0
#define NECK_BEND_C   3.5
/* arms: they pull when they are straight; guesses */
#define ARM_K    15e3
#define ARM_C    60.0
#define ARM_LONG 0.62
#define SHOULDER 0.17
/* N that a hand holds the wheel with; a strong grip is about 500 */
#define GRIP     400.0
#define GRIP_K   15e3
#define GRIP_C   100.0

/* the seat; guesses after common foam and frames */
#define CUSHION_K 45e3
#define CUSHION_C 1200.0
#define CUSHION_DEEP 0.09
#define CUSHION_FLOOR 250e3
#define BACK_C    600.0
#define RUBS      0.35
#define THIGH_K   4e3
#define THIGH_C   60.0
#define THIGH_AT  0.10
#define HEADREST_GAP 0.06

/* m/s with which a pretensioner pulls, and the most that it takes in: 0.1 m in 8 ms */
#define PULLS     12.0
#define PULLS_MOST 0.10

/* the airbag: what a hole lets through of what it could, kg/m3 of its hot gas; m2 of chest
 * and head that it presses on.  Gas that cools has a half of its volume left (from about
 * 600 K), and the cloth lets out more: guesses */
#define ORIFICE   0.7
#define GAS       0.6
#define BAG_CHEST 0.095
#define BAG_HEAD  0.045
#define BAG_SAGS  1.2
#define BAG_LEFT  0.30

/* the sensor: what it adds up is the part of the braking above 4 g, and it fires at 2 m/s of
 * that.  Guesses set by when real ones fire: always above 25 km/h into a wall (manuals), half
 * of them at a change of speed of 20 km/h (BASt F143), never at 13 */
#define SENSOR_FROM (4.0 * G)
#define SENSOR_AT   2.0

/* m/s2 beyond standing that wake it, that keep it awake; J and s of calm until it sleeps */
#define WAKES     (3.0 * G)
#define STIRS     (1.0 * G)
#define CALM      2.0
#define CALM_TIME 0.4
#define LONGEST   6.0
/* m that they sit elsewhere to be thrown */
#define THROWN    0.05

/* chest: N/m and N s/m of the ribs of the dummy, so that a pendulum of 23.4 kg at 6.7 m/s
 * makes 63 to 73 mm of it with 5.2 to 5.9 kN (49 CFR 572.34) */
#define RIBS_K 75e3
#define RIBS_C 500.0
#define RIBS_MOST 0.10
/* How much of a force the breastbone feels when it comes from a belt or a bag and not from a
 * hub.  That a belt does 1.46 times as much as a wide load is measured (Kent, Lessley,
 * Sherwood 2004); how much it is, is set so that 4 kN in the belt and a bag give the 19 to
 * 25 mm that dummies have in tests at 56 km/h. */
#define RIBS_BELT 0.21
#define RIBS_BAG  0.145

enum { PELVIS, CHEST, HEAD, HAND_LEFT, HAND_RIGHT, NODES };
enum { BY_BELT, BY_BAG, BY_PADDING, BY_SEAT, BY_BODY, TAKERS };
/* m that nobody goes in a step */
#define JUMP 0.02
/* m/s; never met in a crash, but a damaged save may hold anything */
#define FASTEST 250.0

enum { AT_REST, MOVES, DONE };

/* What stays bent. */
enum
{
	SET_SHOULDER,
	SET_LAP,
	SET_BACK_CHEST,
	SET_BACK_PELVIS,
	SET_HEADREST,
	SET_WHEEL_CHEST,
	SET_WHEEL_HEAD,
	SET_DASH_CHEST,
	SET_DASH_HEAD,
	SET_GLASS_CHEST,
	SET_GLASS_HEAD,
	SET_KNEES,
	SET_ROOF,
	SET_DOOR_PELVIS,
	SET_DOOR_CHEST,
	SET_DOOR_HEAD,
	SET_CONSOLE,
	SETS
};

/* Something that yields: N/m until N, that for m, then N/m of what is behind it; and N/m
 * with which it goes back. */
typedef struct
{
	gdouble k;
	gdouble limit;
	gdouble stroke;
	gdouble behind;
	gdouble back;
} Pad;

/* A steering column gives way below the 11.1 kN that FMVSS 203 allows, a dashboard so that a
 * head has no more than 80 g for 3 ms (FMVSS 201).  The rest are guesses: a windscreen
 * cracks and then bags, a door, a roof lining and a console are sheet behind foam. */
static const Pad pad_back = { 40e3, 7000.0, 0.25, 100e3, 100e3 };
static const Pad pad_headrest = { 40e3, 3000.0, 0.08, 100e3, 120e3 };
static const Pad pad_wheel_chest = { 100e3, 6000.0, 0.15, 150e3, 250e3 };
static const Pad pad_wheel_head = { 60e3, 3000.0, 0.10, 100e3, 180e3 };
static const Pad pad_dash = { 90e3, 3700.0, 0.20, 50e3, 200e3 };
static const Pad pad_dash_chest = { 100e3, 7000.0, 0.10, 250e3, 300e3 };
static const Pad pad_glass = { 120e3, 2500.0, 0.22, 60e3, 180e3 };
static const Pad pad_knees = { 70e3, 15000.0, 0.25, 150e3, 250e3 };
static const Pad pad_side = { 80e3, 5000.0, 0.08, 200e3, 250e3 };

/* Only numbers, so that it is saved as an array. */
typedef struct
{
	gdouble at[NODES][3];
	gdouble speed[NODES][3];
	gdouble set[SETS];
	gdouble deep[SETS];             /* m that each was pressed in the last time */
	gdouble drawn;                  /* m that the pretensioner took in */
	gdouble gas;                    /* J: pressure times volume in the bag */
	gdouble bag_age;
	gdouble sensor;                 /* m/s */
	gdouble owed;                   /* s not yet worked out */
	gdouble awake;                  /* s */
	gdouble calm;                   /* s */
	gdouble ribs;                   /* m */
	gdouble head_g[HIC_LONG];       /* the newest at @newest */
	gdouble chest_g[CLIP];
	gdouble taken[TAKERS];
	gdouble given;
	gdouble shoulder_belt;
	gdouble lap_belt;
	gdouble pressure;
	gdouble worst[8];               /* LrgOccupantLoads */
} Now;

#define NUMBERS (sizeof (Now) / sizeof (gdouble))
#define LOADS   (sizeof (LrgOccupantLoads) / sizeof (gdouble))

G_STATIC_ASSERT (sizeof (LrgOccupantLoads) == 8 * sizeof (gdouble));

/* How they sit, worked out from the spec. */
typedef struct
{
	gdouble at[NODES][3];
	gdouble mass[NODES];
	gdouble up[3];                  /* along the back */
	gdouble ahead[3];               /* out of the back of the seat */
	gdouble turn[2];                /* cosine and sine from the back to the neck */
	gdouble spine_carries;          /* N */
	gdouble neck_carries;           /* N */
	gdouble hip_holds;              /* N m about z */
	gdouble neck_holds;
	gdouble back_carries;           /* N */
	gdouble cushion[3];             /* the way it pushes */
	gdouble cushion_carries;        /* N */
	gdouble shoulder_long;          /* m of belt */
	gdouble lap_long;
	gdouble arm_long;
	gdouble out;                    /* -1 or 1: where the door is */
	gdouble bag_axis[3];            /* the way it comes out */
	gdouble wheel_axis[3];
} Rest;

struct _LrgOccupant
{
	GObject         parent_instance;
	LrgOccupantSpec spec;
	Rest            rest;
	Now             now;
	guint           phase;
	guint           newest;
	gboolean        belted;
	gboolean        wants_belt;
	gboolean        fired;
	gboolean        thrown;
	gboolean        holds[2];
};

typedef struct
{
	gsize        offset;
	gdouble      least;
	gdouble      most;
	const gchar *name;
} Field;

#define FIELD(name, least, most)     { G_STRUCT_OFFSET (LrgOccupantSpec, name), least, most, #name }
#define PLACE(name)                  { G_STRUCT_OFFSET (LrgOccupantSpec, name[0]), -100.0, 100.0, #name }, \
                                     { G_STRUCT_OFFSET (LrgOccupantSpec, name[1]), -100.0, 100.0, #name }
#define PLACE3(name)                 PLACE (name), { G_STRUCT_OFFSET (LrgOccupantSpec, name[2]), -100.0, 100.0, #name }

static const Field fields[] = {
	FIELD (mass, 30.0, 200.0),
	PLACE3 (hip),
	FIELD (recline, 0.0, 0.9),
	PLACE3 (belt_upper),
	PLACE3 (belt_outer),
	PLACE3 (belt_buckle),
	FIELD (slack, 0.0, 0.3),
	FIELD (pretension, 0.0, 5000.0),
	FIELD (limit, 0.0, 20000.0),
	PLACE3 (wheel),
	FIELD (column, -0.2, 1.4),
	FIELD (wheel_radius, 0.05, 0.4),
	PLACE (dash),
	FIELD (knee_gap, 0.0, 1.0),
	PLACE (screen),
	FIELD (screen_tilt, 0.1, 1.571),
	FIELD (roof, -100.0, 100.0),
	FIELD (door_gap, 0.0, 2.0),
	PLACE3 (bag_at),
	FIELD (bag_rise, -1.571, 1.571),
	FIELD (bag_volume, 0.0, 0.4),
	FIELD (bag_depth, 0.05, 0.8),
	FIELD (bag_radius, 0.05, 0.6),
	FIELD (bag_time, 0.005, 0.2),
	FIELD (bag_pressure, 0.0, 200e3),
	FIELD (bag_vent, 0.0, 0.05)
};

static void lrg_occupant_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgOccupant, lrg_occupant, G_TYPE_OBJECT, G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_occupant_stateful_init))

G_DEFINE_QUARK (lrg-occupant-error-quark, lrg_occupant_error)

GType
lrg_occupant_seat_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_OCCUPANT_SEAT_DRIVER, "LRG_OCCUPANT_SEAT_DRIVER", "driver" },
			{ LRG_OCCUPANT_SEAT_PASSENGER, "LRG_OCCUPANT_SEAT_PASSENGER", "passenger" },
			{ LRG_OCCUPANT_SEAT_LAST, "LRG_OCCUPANT_SEAT_LAST", "last" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgOccupantSeat", values));
	}
	return type;
}

/* ==== vectors ==== */

static gdouble
dot (const gdouble *a,
     const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
cross (const gdouble *a,
       const gdouble *b,
       gdouble       *out)
{
	const gdouble x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

/* From @a to @b as a direction; returns how far. */
static gdouble
aim (const gdouble *a,
     const gdouble *b,
     gdouble       *out)
{
	const gdouble d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const gdouble size = sqrt (dot (d, d));
	guint         k;

	for (k = 0; k < 3; k++)
		out[k] = size > 1e-9 ? d[k] / size : (k == 1 ? 1.0 : 0.0);
	return size;
}

/* ==== what is usual ==== */

void
lrg_occupant_spec_init (LrgOccupantSpec *spec,
                        LrgOccupantSeat  seat,
                        const gdouble   *hip)
{
	const gboolean driver = seat != LRG_OCCUPANT_SEAT_PASSENGER;
	const gdouble  usual[3] = { -0.10, 0.50, driver ? -0.36 : 0.36 };
	gdouble        out;

	g_return_if_fail (spec != NULL);

	if (hip == NULL)
		hip = usual;
	out = hip[2] < 0.0 ? -1.0 : 1.0;
	memset (spec, 0, sizeof *spec);
	/* the 50th percentile man of crash tests */
	spec->mass = 78.0;
	memcpy (spec->hip, hip, sizeof spec->hip);
	/* 25 degrees, the usual angle of the torso in tests */
	spec->recline = 0.436;
	spec->belt_upper[0] = hip[0] - 0.36;
	spec->belt_upper[1] = hip[1] + 0.62;
	spec->belt_upper[2] = hip[2] + 0.22 * out;
	spec->belt_outer[0] = hip[0] - 0.14;
	spec->belt_outer[1] = hip[1] - 0.17;
	/* beside the cushions of the seat */
	spec->belt_outer[2] = hip[2] + 0.295 * out;
	spec->belt_buckle[0] = hip[0] - 0.10;
	spec->belt_buckle[1] = hip[1] - 0.09;
	spec->belt_buckle[2] = hip[2] - 0.285 * out;
	spec->slack = 0.025;
	spec->pretension = 1800.0;
	spec->limit = 4000.0;
	spec->has_wheel = driver;
	/* between a hatchback and a sports car: data/vehicles */
	spec->wheel[0] = hip[0] + 0.485;
	spec->wheel[1] = hip[1] + 0.365;
	spec->wheel[2] = hip[2];
	spec->column = 0.40;
	spec->wheel_radius = 0.18;
	spec->dash[0] = hip[0] + 0.71;
	spec->dash[1] = hip[1] + 0.45;
	spec->knee_gap = 0.11;
	spec->screen[0] = hip[0] + 1.12;
	spec->screen[1] = hip[1] + 0.48;
	spec->screen_tilt = 0.50;
	spec->roof = hip[1] + 0.90;
	spec->door_gap = 0.16;
	/* it comes out of the hub, or out of the dashboard */
	spec->bag_at[0] = driver ? spec->wheel[0] : spec->dash[0];
	spec->bag_at[1] = driver ? spec->wheel[1] : spec->dash[1];
	spec->bag_at[2] = hip[2];
	spec->bag_rise = driver ? spec->column : 0.10;
	/* 60 and 120 l: common sizes of American bags */
	spec->bag_volume = driver ? 0.060 : 0.120;
	spec->bag_depth = driver ? 0.33 : 0.55;
	spec->bag_radius = driver ? 0.33 : 0.36;
	spec->bag_time = driver ? 0.030 : 0.040;
	spec->bag_pressure = driver ? 25e3 : 18e3;
	spec->bag_vent = driver ? 0.0028 : 0.0065;
}

static const gchar *
find_wrong (const LrgOccupantSpec *spec)
{
	const gdouble *places[] = { spec->belt_upper, spec->belt_outer, spec->belt_buckle };
	const gchar   *names[] = { "belt_upper", "belt_outer", "belt_buckle" };
	guint          i, k;

	for (i = 0; i < G_N_ELEMENTS (fields); i++)
	{
		const gdouble value = G_STRUCT_MEMBER (gdouble, spec, fields[i].offset);

		if (!(value >= fields[i].least && value <= fields[i].most))
			return fields[i].name;
	}
	/* a belt from the other end of the car holds nobody */
	for (i = 0; i < G_N_ELEMENTS (places); i++)
		for (k = 0; k < 3; k++)
			if (!(fabs (places[i][k] - spec->hip[k]) <= 2.0))
				return names[i];
	/* what is before them has to be before them */
	if (spec->has_wheel && !(spec->wheel[0] - spec->hip[0] >= 0.1 && spec->wheel[0] - spec->hip[0] <= 2.0 && fabs (spec->wheel[1] - spec->hip[1]) <= 2.0 &&
	                         fabs (spec->wheel[2] - spec->hip[2]) <= 0.5))
		return "wheel";
	if (!(fabs (spec->bag_at[0] - spec->hip[0]) <= 2.0 && fabs (spec->bag_at[1] - spec->hip[1]) <= 2.0 && fabs (spec->bag_at[2] - spec->hip[2]) <= 1.0))
		return "bag_at";
	if (!(spec->dash[0] - spec->hip[0] >= 0.2))
		return "dash";
	if (!(spec->screen[0] - spec->hip[0] >= 0.2))
		return "screen";
	if (!(spec->roof - spec->hip[1] >= 0.75))
		return "roof";
	return NULL;
}

/* How long the belt is over the chest: from the ring behind the shoulder to the buckle. */
static gdouble
measure_shoulder (const LrgOccupantSpec *spec,
                  const gdouble         *front,
                  gdouble               *pull)
{
	gdouble       a[3], b[3];
	const gdouble size = aim (front, spec->belt_upper, a) + aim (front, spec->belt_buckle, b);
	guint         k;

	for (k = 0; k < 3; k++)
		pull[k] = a[k] + b[k];
	return size;
}

static gdouble
measure_lap (const LrgOccupantSpec *spec,
             const gdouble         *pelvis,
             gdouble               *pull)
{
	const gdouble front[3] = { pelvis[0] + 0.12, pelvis[1] + 0.05, pelvis[2] };
	gdouble       a[3], b[3];
	const gdouble size = aim (front, spec->belt_outer, a) + aim (front, spec->belt_buckle, b);
	guint         k;

	for (k = 0; k < 3; k++)
		pull[k] = a[k] + b[k];
	return size;
}

/* How they sit, and what every joint has to carry for that: the head by the neck, the neck
 * and the chest by the spine and the back of the seat, all of it by the cushion.  What is
 * left for the cushion points a little back: so it is tilted, as seats are. */
static void
find_rest (const LrgOccupantSpec *spec,
           Rest                  *rest)
{
	const gdouble weight = spec->mass * G, ratio = NECK_AT / SPINE;
	const gdouble lean[2] = { lrg_det_sin (spec->recline), lrg_det_cos (spec->recline) };
	/* the middle of the head is a little before the neck */
	const gdouble neck[3] = { 0.104528463267653, 0.994521895368273, 0.0 };
	const gdouble up[3] = { 0.0, 1.0, 0.0 };
	gdouble       front[3], pull[3], chest[3], pelvis[3], needs[3], turn[3], size;
	guint         i, k;

	memset (rest, 0, sizeof *rest);
	rest->mass[PELVIS] = SHARE_PELVIS * spec->mass;
	rest->mass[CHEST] = SHARE_CHEST * spec->mass;
	rest->mass[HEAD] = SHARE_HEAD * spec->mass;
	rest->mass[HAND_LEFT] = rest->mass[HAND_RIGHT] = SHARE_HAND * spec->mass;
	rest->up[0] = -lean[0];
	rest->up[1] = lean[1];
	rest->ahead[0] = lean[1];
	rest->ahead[1] = lean[0];
	rest->out = spec->hip[2] < 0.0 ? -1.0 : 1.0;
	rest->turn[0] = dot (rest->up, neck);
	cross (rest->up, neck, turn);
	rest->turn[1] = turn[2];

	for (k = 0; k < 3; k++)
	{
		rest->at[PELVIS][k] = spec->hip[k];
		rest->at[CHEST][k] = spec->hip[k] + SPINE * rest->up[k];
		rest->at[HEAD][k] = spec->hip[k] + NECK_AT * rest->up[k] + NECK * neck[k];
	}
	for (i = 0; i < 2; i++)
	{
		const gdouble side = i == 0 ? -1.0 : 1.0;
		gdouble      *hand = rest->at[HAND_LEFT + i];

		if (spec->has_wheel)
		{
			memcpy (hand, spec->wheel, 3 * sizeof (gdouble));
			hand[2] += side * spec->wheel_radius;
		}
		else
		{
			hand[0] = spec->hip[0] + 0.27;
			hand[1] = spec->hip[1] + THIGH_AT;
			hand[2] = spec->hip[2] + side * 0.12;
		}
	}
	rest->arm_long = ARM_LONG;
	for (i = 0; i < 2; i++)
	{
		gdouble shoulder[3], way[3], far_off;

		for (k = 0; k < 3; k++)
			shoulder[k] = spec->hip[k] + NECK_AT * rest->up[k];
		shoulder[2] += (i == 0 ? -1.0 : 1.0) * SHOULDER;
		far_off = aim (shoulder, rest->at[HAND_LEFT + i], way);
		rest->arm_long = MAX (rest->arm_long, 1.02 * far_off);
	}

	/* the head: along the neck, and what is left as a moment */
	rest->neck_carries = SHARE_HEAD * weight * neck[1];
	rest->neck_holds = SHARE_HEAD * weight * NECK * neck[0];
	/* what it does to the ends of the spine, and what the chest needs besides */
	for (k = 0; k < 3; k++)
	{
		const gdouble bends = (k == 0 ? -rest->up[1] : (k == 1 ? rest->up[0] : 0.0)) * -rest->neck_holds / SPINE;

		chest[k] = -ratio * SHARE_HEAD * weight * up[k] + bends;
		pelvis[k] = (ratio - 1.0) * SHARE_HEAD * weight * up[k] - bends;
		needs[k] = SHARE_CHEST * weight * up[k] - chest[k];
	}
	rest->spine_carries = dot (needs, rest->up);
	rest->back_carries = MAX (0.0, dot (needs, rest->ahead));
	/* who sits upright has to hold it by themselves */
	rest->hip_holds = -SPINE * MIN (0.0, dot (needs, rest->ahead));
	for (k = 0; k < 3; k++)
	{
		pelvis[k] -= rest->spine_carries * rest->up[k] - rest->hip_holds / SPINE * rest->ahead[k];
		if (!spec->has_wheel)
			pelvis[k] -= 2.0 * SHARE_HAND * weight * up[k];
		needs[k] = SHARE_PELVIS * weight * up[k] - pelvis[k];
	}
	size = sqrt (dot (needs, needs));
	rest->cushion_carries = size;
	for (k = 0; k < 3; k++)
		rest->cushion[k] = needs[k] / size;

	for (k = 0; k < 3; k++)
		front[k] = rest->at[CHEST][k] + CHEST_DEEP * rest->ahead[k];
	rest->shoulder_long = measure_shoulder (spec, front, pull) + spec->slack;
	rest->lap_long = measure_lap (spec, rest->at[PELVIS], pull) + 0.5 * spec->slack;

	rest->bag_axis[0] = -lrg_det_cos (spec->bag_rise);
	rest->bag_axis[1] = lrg_det_sin (spec->bag_rise);
	rest->wheel_axis[0] = -lrg_det_cos (spec->column);
	rest->wheel_axis[1] = lrg_det_sin (spec->column);
}

/* ==== forces ==== */

typedef struct
{
	gdouble by[TAKERS][NODES][3];
} Forces;

static void
push (Forces        *f,
      guint          by,
      guint          node,
      const gdouble *way,
      gdouble        force)
{
	guint k;

	for (k = 0; k < 3; k++)
		f->by[by][node][k] += force * way[k];
}

/* At the beginning of the neck, which is on the line from pelvis to chest and beyond. */
static void
push_neck (Forces        *f,
           guint          by,
           const gdouble *way,
           gdouble        force)
{
	push (f, by, CHEST, way, force * NECK_AT / SPINE);
	push (f, by, PELVIS, way, force * (1.0 - NECK_AT / SPINE));
}

/* The one law of everything that yields: up to @x it is loaded along a curve, and what it
 * was pushed in too far it stays so. */
static gdouble
crush (LrgOccupant *self,
       const Pad   *pad,
       guint        which,
       gdouble      x)
{
	gdouble *set = &self->now.set[which], *deep = &self->now.deep[which];
	gdouble  most, force;

	if (x <= 0.0)
	{
		*deep = 0.0;
		return 0.0;
	}
	/* who comes at it from its edge begins where they are: nothing was pressed yet */
	if (*deep <= 0.0 && x > JUMP)
		*set = MAX (*set, x);
	*deep = x;
	most = MIN (pad->k * x, pad->limit) + pad->behind * MAX (0.0, x - pad->stroke);
	force = pad->back * (x - *set);
	if (force > most)
	{
		*set = x - most / pad->back;
		force = most;
	}
	return MAX (0.0, force);
}

/* The moment that turns @is towards @to: by @k, and by much more beyond @stop.  @out is
 * along the axis; returns the angle, less than 0 when @is is behind @to. */
static void
turn_back (const gdouble *is,
           const gdouble *to,
           const gdouble *ways,         /* k and stop forward, k and stop back */
           gdouble        behind,
           gdouble       *out)
{
	gdouble  size, angle, moment;
	guint    k, way;

	cross (is, to, out);
	size = sqrt (dot (out, out));
	if (size < 1e-9)
	{
		out[0] = out[1] = out[2] = 0.0;
		return;
	}
	angle = lrg_det_atan2 (size, dot (is, to));
	way = out[2] >= 0.0 ? 0 : 2;
	moment = ways[way] * angle + behind * MAX (0.0, angle - ways[way + 1]);
	for (k = 0; k < 3; k++)
		out[k] *= moment / size;
}

static void
push_bag (LrgOccupant   *self,
          Forces        *f,
          const gdouble *front,
          gdouble       *chest_by_bag)
{
	const LrgOccupantSpec *spec = &self->spec;
	const Rest            *rest = &self->rest;
	Now                   *now = &self->now;
	const gdouble         *points[2] = { front, now->at[HEAD] };
	const gdouble          areas[2] = { BAG_CHEST, BAG_HEAD }, radii[2] = { 0.0, HEAD_RADIUS };
	gdouble                room = spec->bag_volume, area[2], full, stands;
	guint                  i, k;

	now->pressure = 0.0;
	*chest_by_bag = 0.0;
	if (!self->fired || spec->bag_volume <= 0.0)
		return;

	/* what stands where the bag wants to be takes room from it */
	for (i = 0; i < 2; i++)
	{
		gdouble d[3], along, aside, deep, meets;

		for (k = 0; k < 3; k++)
			d[k] = points[i][k] - spec->bag_at[k];
		along = dot (d, rest->bag_axis);
		aside = sqrt (MAX (0.0, dot (d, d) - along * along));
		deep = CLAMP (spec->bag_depth + radii[i] - along, 0.0, spec->bag_depth);
		meets = CLAMP ((spec->bag_radius + 0.05 - aside) / 0.12, 0.0, 1.0);
		/* a round cushion is met with a small spot first */
		area[i] = areas[i] * meets * MIN (1.0, deep / 0.06);
		room -= areas[i] * meets * (deep < 0.06 ? deep * deep / 0.12 : deep - 0.03);
	}
	room = MAX (room, 0.15 * spec->bag_volume);

	/* gas comes for bag_time, and leaves by the holes while there is pressure */
	full = (ATMOSPHERE + spec->bag_pressure) * spec->bag_volume;
	if (now->bag_age < spec->bag_time)
		now->gas += full * PACE / spec->bag_time;
	now->pressure = MAX (0.0, now->gas / room - ATMOSPHERE);
	if (now->pressure > 0.0)
		now->gas -= (ATMOSPHERE + now->pressure) * ORIFICE * spec->bag_vent * sqrt (2.0 * now->pressure / GAS) * PACE;
	else if (now->bag_age > spec->bag_time)
		now->gas += (BAG_LEFT * ATMOSPHERE * spec->bag_volume - now->gas) * PACE / BAG_SAGS;
	now->gas = MAX (0.0, now->gas);
	now->bag_age += PACE;

	push (f, BY_BAG, CHEST, rest->bag_axis, now->pressure * area[0]);
	push (f, BY_BAG, HEAD, rest->bag_axis, now->pressure * area[1]);
	*chest_by_bag = now->pressure * area[0];

	/* hands that hold nothing are pushed aside */
	stands = _lrg_occupant_find_fill (now->gas, spec->bag_volume, now->bag_age < spec->bag_time) * spec->bag_depth;
	for (i = 0; i < 2; i++)
	{
		gdouble d[3], along, aside;

		if (self->holds[i] || now->pressure <= 0.0)
			continue;
		for (k = 0; k < 3; k++)
			d[k] = now->at[HAND_LEFT + i][k] - spec->bag_at[k];
		along = dot (d, rest->bag_axis);
		for (k = 0; k < 3; k++)
			d[k] -= along * rest->bag_axis[k];
		aside = sqrt (dot (d, d));
		if (along > 0.0 && along < stands && aside < spec->bag_radius && aside > 1e-3)
			push (f, BY_BAG, HAND_LEFT + i, d, 0.004 * now->pressure / aside);
	}
}

/* A pad with a flat face: @into is how far it was pushed in, @way where it pushes. */
static gdouble
press (LrgOccupant   *self,
       Forces        *f,
       const Pad     *pad,
       guint          set,
       guint          by,
       guint          node,
       const gdouble *way,
       gdouble        into)
{
	const gdouble force = crush (self, pad, set, into);

	push (f, by, node, way, force);
	return force;
}

/* The dashboard has a face and a top: it pushes out by the shorter way. */
static gdouble
press_dash (LrgOccupant   *self,
            Forces        *f,
            const Pad     *pad,
            guint          set,
            guint          node,
            const gdouble *point,
            gdouble        radius)
{
	static const gdouble back[3] = { -1.0, 0.0, 0.0 }, up[3] = { 0.0, 1.0, 0.0 };
	const gdouble        x = point[0] + radius - self->spec.dash[0], y = self->spec.dash[1] - (point[1] - radius);

	return press (self, f, pad, set, BY_PADDING, node, x <= y ? back : up, MIN (x, y));
}

static gdouble
press_glass (LrgOccupant   *self,
             Forces        *f,
             guint          set,
             guint          node,
             const gdouble *point,
             gdouble        radius)
{
	const LrgOccupantSpec *spec = &self->spec;
	const gdouble          way[3] = { -lrg_det_sin (spec->screen_tilt), -lrg_det_cos (spec->screen_tilt), 0.0 };
	const gdouble          into = radius - ((point[0] - spec->screen[0]) * way[0] + (point[1] - spec->screen[1]) * way[1]);

	/* below its edge is the dashboard */
	return press (self, f, &pad_glass, set, BY_PADDING, node, way, point[1] < spec->dash[1] - 0.05 ? 0.0 : into);
}

/* The steering wheel is a disc: @point meets its face when it is over it. */
static gdouble
press_wheel (LrgOccupant   *self,
             Forces        *f,
             const Pad     *pad,
             guint          set,
             guint          node,
             const gdouble *point,
             gdouble        radius)
{
	const Rest *rest = &self->rest;
	gdouble     d[3], along, aside;
	guint       k;

	if (!self->spec.has_wheel)
		return 0.0;
	for (k = 0; k < 3; k++)
		d[k] = point[k] - self->spec.wheel[k];
	along = dot (d, rest->wheel_axis);
	aside = sqrt (MAX (0.0, dot (d, d) - along * along));
	return press (self, f, pad, set, BY_PADDING, node, rest->wheel_axis, aside < self->spec.wheel_radius + 0.06 ? radius - along : 0.0);
}

static void
push_belt (LrgOccupant   *self,
           Forces        *f,
           const gdouble *front)
{
	const LrgOccupantSpec *spec = &self->spec;
	Now                   *now = &self->now;
	/* webbing stretches by 8 to 14 % at 11 kN; with the reel and the soft parts of the body
	 * that is about this for 2.4 and 1 m of it.  A guess, as is that half of it stays */
	Pad                    shoulder = { 45e3, 1e9, 1e9, 0.0, 110e3 };
	const Pad              lap = { 60e3, 1e9, 1e9, 0.0, 140e3 };
	gdouble                pull[3], size;

	now->shoulder_belt = 0.0;
	now->lap_belt = 0.0;
	if (!self->belted)
		return;
	if (spec->limit > 0.0)
		shoulder.limit = spec->limit;
	size = measure_shoulder (spec, front, pull);
	now->shoulder_belt = crush (self, &shoulder, SET_SHOULDER, size - self->rest.shoulder_long + now->drawn);
	push (f, BY_BELT, CHEST, pull, now->shoulder_belt);
	size = measure_lap (spec, now->at[PELVIS], pull);
	now->lap_belt = crush (self, &lap, SET_LAP, size - self->rest.lap_long + 0.5 * now->drawn);
	push (f, BY_BELT, PELVIS, pull, now->lap_belt);

	if (self->fired && now->drawn < PULLS_MOST && now->bag_age < 0.02 && MAX (now->shoulder_belt, now->lap_belt) < spec->pretension)
		now->drawn = MIN (PULLS_MOST, now->drawn + PULLS * PACE);
}

/* It rubs, but nothing rubs where all is at rest.  @away: straight away from what it lies on. */
static void
rub (Forces        *f,
     guint          node,
     const gdouble *speed,
     const gdouble *away,
     gdouble        force)
{
	gdouble slides[3], size;
	guint   k;

	for (k = 0; k < 3; k++)
		slides[k] = speed[k] - dot (speed, away) * away[k];
	size = sqrt (dot (slides, slides));
	push (f, BY_SEAT, node, slides, -RUBS * force / (size + 0.05));
}

static void
push_seat (LrgOccupant *self,
           Forces      *f)
{
	const Rest    *rest = &self->rest;
	Now           *now = &self->now;
	const gdouble *speed = now->speed[PELVIS];
	gdouble        d[3], into, force, back;
	guint          i, k;

	for (k = 0; k < 3; k++)
		d[k] = now->at[PELVIS][k] - rest->at[PELVIS][k];
	/* the cushion, and its frame below */
	into = -dot (d, rest->cushion);
	force = MAX (0.0, rest->cushion_carries + CUSHION_K * into + CUSHION_FLOOR * MAX (0.0, into - CUSHION_DEEP) - CUSHION_C * dot (speed, rest->cushion));
	push (f, BY_SEAT, PELVIS, rest->cushion, force);
	rub (f, PELVIS, speed, rest->cushion, force);

	/* the back */
	back = -dot (d, rest->ahead);
	rub (f, PELVIS, speed, rest->ahead, press (self, f, &pad_back, SET_BACK_PELVIS, BY_SEAT, PELVIS, rest->ahead, back));
	for (k = 0; k < 3; k++)
		d[k] = now->at[CHEST][k] - rest->at[CHEST][k];
	into = -dot (d, rest->ahead);
	force = into > 0.0 ? rest->back_carries + crush (self, &pad_back, SET_BACK_CHEST, into) - BACK_C * dot (now->speed[CHEST], rest->ahead)
	                   : rest->back_carries + pad_back.k * into;
	push (f, BY_SEAT, CHEST, rest->ahead, MAX (0.0, force));
	/* else who is hit from behind slides up along it until the head is at the roof */
	rub (f, CHEST, now->speed[CHEST], rest->ahead, MAX (0.0, force));
	for (k = 0; k < 3; k++)
		d[k] = now->at[HEAD][k] - rest->at[HEAD][k];
	(void) press (self, f, &pad_headrest, SET_HEADREST, BY_SEAT, HEAD, rest->ahead, -dot (d, rest->ahead) - HEADREST_GAP);

	/* hands lie on the thighs */
	for (i = HAND_LEFT; i <= HAND_RIGHT; i++)
	{
		static const gdouble up[3] = { 0.0, 1.0, 0.0 };
		const gdouble        reach = now->at[i][0] - now->at[PELVIS][0];

		into = now->at[PELVIS][1] + THIGH_AT - now->at[i][1];
		if (into < 0.0 || reach < -0.1 || reach > 0.5)
			continue;
		for (k = 0; k < 3; k++)
			d[k] = now->speed[i][k] - speed[k];
		force = (self->spec.has_wheel ? 0.0 : rest->mass[i] * G) + THIGH_K * into;
		push (f, BY_BODY, i, up, force);
		push (f, BY_BODY, PELVIS, up, -force);
		push (f, BY_BODY, i, d, -THIGH_C);
		push (f, BY_BODY, PELVIS, d, THIGH_C);
	}
}

/* Spine, neck and arms. */
static void
push_body (LrgOccupant *self,
           Forces      *f)
{
	static const gdouble hips[4] = { HIP_K, HIP_STOP, HIP_K, HIP_STOP };
	static const gdouble bends[4] = { FLEX_K, FLEX_STOP, EXTEND_K, EXTEND_STOP };
	const Rest          *rest = &self->rest;
	Now                 *now = &self->now;
	const gdouble        ratio = NECK_AT / SPINE;
	gdouble              up[3], neck_up[3], neck[3], neck_speed[3], d[3], moment[3], other[3], turns[3], spin[3], to[3], size, force;
	guint                i, k;

	/* the spine: along it, and about the hips */
	size = aim (now->at[PELVIS], now->at[CHEST], up);
	for (k = 0; k < 3; k++)
		d[k] = now->speed[CHEST][k] - now->speed[PELVIS][k];
	force = SPINE_K * (size - SPINE) + SPINE_C * dot (d, up) - rest->spine_carries;
	push (f, BY_BODY, CHEST, up, -force);
	push (f, BY_BODY, PELVIS, up, force);
	cross (up, d, turns);
	turn_back (up, rest->up, hips, HIP_STOP_K, moment);
	moment[0] *= HIP_SIDE / HIP_K;
	moment[1] *= HIP_SIDE / HIP_K;
	for (k = 0; k < 3; k++)
	{
		turns[k] /= SPINE;
		moment[k] -= HIP_C * turns[k];
	}
	moment[2] -= rest->hip_holds;
	cross (moment, up, other);
	push (f, BY_BODY, CHEST, other, 1.0 / SPINE);
	push (f, BY_BODY, PELVIS, other, -1.0 / SPINE);

	/* the neck */
	for (k = 0; k < 3; k++)
	{
		neck[k] = ratio * now->at[CHEST][k] + (1.0 - ratio) * now->at[PELVIS][k];
		neck_speed[k] = ratio * now->speed[CHEST][k] + (1.0 - ratio) * now->speed[PELVIS][k];
		d[k] = now->speed[HEAD][k] - neck_speed[k];
	}
	size = aim (neck, now->at[HEAD], neck_up);
	force = NECK_K * (size - NECK) + NECK_C * dot (d, neck_up) - rest->neck_carries;
	push (f, BY_BODY, HEAD, neck_up, -force);
	push_neck (f, BY_BODY, neck_up, force);
	now->worst[4] = MAX (now->worst[4], force);
	now->worst[5] = MAX (now->worst[5], -force);
	to[0] = rest->turn[0] * up[0] - rest->turn[1] * up[1];
	to[1] = rest->turn[1] * up[0] + rest->turn[0] * up[1];
	to[2] = up[2];
	cross (neck_up, d, spin);
	turn_back (neck_up, to, bends, NECK_STOP_K, moment);
	for (k = 0; k < 3; k++)
		moment[k] -= NECK_BEND_C * (spin[k] / NECK - turns[k]);
	moment[2] += rest->neck_holds;
	cross (moment, neck_up, other);
	push (f, BY_BODY, HEAD, other, 1.0 / NECK);
	push_neck (f, BY_BODY, other, -1.0 / NECK);
	cross (moment, up, other);
	push (f, BY_BODY, CHEST, other, -1.0 / SPINE);
	push (f, BY_BODY, PELVIS, other, 1.0 / SPINE);

	/* arms, and the hands on the wheel until they are torn off */
	for (i = 0; i < 2; i++)
	{
		const guint hand = HAND_LEFT + i;
		gdouble     shoulder[3] = { neck[0], neck[1], neck[2] + (i == 0 ? -SHOULDER : SHOULDER) };
		gdouble     way[3], pulls;

		size = aim (shoulder, now->at[hand], way);
		for (k = 0; k < 3; k++)
			d[k] = now->speed[hand][k] - neck_speed[k];
		pulls = size > rest->arm_long ? MAX (0.0, ARM_K * (size - rest->arm_long) + ARM_C * dot (d, way)) : 0.0;
		push (f, BY_BODY, hand, way, -pulls);
		push_neck (f, BY_BODY, way, pulls);
		/* muscles and joints */
		if (!self->holds[i])
		{
			push (f, BY_BODY, hand, d, -0.15 * ARM_C);
			push_neck (f, BY_BODY, d, 0.15 * ARM_C);
			continue;
		}
		for (k = 0; k < 3; k++)
			d[k] = GRIP_K * (rest->at[hand][k] - now->at[hand][k]) - GRIP_C * now->speed[hand][k];
		d[1] += rest->mass[hand] * G;
		if (dot (d, d) > GRIP * GRIP)
			self->holds[i] = FALSE;
		else
			push (f, BY_PADDING, hand, d, 1.0);
	}
}

/* Hands stop at the dashboard and at the glass. */
static void
push_hands (LrgOccupant *self,
            Forces      *f)
{
	const LrgOccupantSpec *spec = &self->spec;
	const gdouble          glass[3] = { -lrg_det_sin (spec->screen_tilt), -lrg_det_cos (spec->screen_tilt), 0.0 };
	guint                  i;

	for (i = HAND_LEFT; i <= HAND_RIGHT; i++)
	{
		static const gdouble back[3] = { -1.0, 0.0, 0.0 }, up[3] = { 0.0, 1.0, 0.0 };
		const gdouble       *at = self->now.at[i], *speed = self->now.speed[i];
		const gdouble        x = at[0] + HAND_RADIUS - spec->dash[0], y = spec->dash[1] - (at[1] - HAND_RADIUS);
		const gdouble        z = HAND_RADIUS - ((at[0] - spec->screen[0]) * glass[0] + (at[1] - spec->screen[1]) * glass[1]);

		if (x > 0.0 && y > 0.0)
		{
			const gdouble *way = x <= y ? back : up;

			push (f, BY_PADDING, i, way, MAX (0.0, 15e3 * MIN (x, y) - 150.0 * dot (speed, way)));
		}
		if (z > 0.0 && y < 0.05)
			push (f, BY_PADDING, i, glass, MAX (0.0, 15e3 * z - 150.0 * dot (speed, glass)));
	}
}

/* ==== measuring ==== */

/* The worst HIC of all times that end now: a^2.5 has only a square root in it. */
static void
measure (LrgOccupant   *self,
         const gdouble *g)
{
	Now    *now = &self->now;
	gdouble sum = 0.0, least_head = G_MAXDOUBLE, least_chest = G_MAXDOUBLE;
	guint   i;

	self->newest = (self->newest + 1) % HIC_LONG;
	now->head_g[self->newest] = g[HEAD];
	now->chest_g[self->newest % CLIP] = g[CHEST];
	for (i = 0; i < HIC_LONG; i++)
	{
		const gdouble value = now->head_g[(self->newest + HIC_LONG - i) % HIC_LONG];
		gdouble       mean;

		sum += value;
		mean = sum / (i + 1.0);
		now->worst[0] = MAX (now->worst[0], (i + 1.0) * PACE * mean * mean * sqrt (mean));
		if (i < CLIP)
		{
			least_head = MIN (least_head, value);
			least_chest = MIN (least_chest, now->chest_g[i]);
		}
	}
	now->worst[1] = MAX (now->worst[1], least_head);
	now->worst[2] = MAX (now->worst[2], least_chest);
	now->worst[7] = MAX (now->worst[7], now->shoulder_belt);
}

gdouble
lrg_head_injury_criterion (const gdouble *g,
                           guint          n,
                           gdouble        step,
                           gdouble        window)
{
	gdouble worst = 0.0;
	guint   longest, i, k;

	g_return_val_if_fail (g != NULL || n == 0, 0.0);
	g_return_val_if_fail (step > 0.0 && window > 0.0, 0.0);

	/* 60 steps of 0.25 ms are 15 ms, whatever is lost in dividing */
	longest = (guint) MIN (floor (window / step + 1e-6), (gdouble) n);
	for (i = 0; i < n; i++)
	{
		gdouble sum = 0.0;

		for (k = 0; k < longest && k <= i; k++)
		{
			gdouble mean;

			sum += g[i - k];
			mean = sum / (k + 1.0);
			if (mean > 0.0)
				worst = MAX (worst, (k + 1.0) * step * mean * mean * sqrt (mean));
		}
	}
	return worst;
}

/* The normal distribution (Abramowitz and Stegun 7.1.26, good to 1.5e-7). */
static gdouble
find_normal (gdouble x)
{
	const gdouble z = fabs (x) / 1.4142135623730951, t = 1.0 / (1.0 + 0.3275911 * z);
	const gdouble rest = 0.5 * t * (0.254829592 + t * (-0.284496736 + t * (1.421413741 + t * (-1.453152027 + t * 1.061405429)))) * lrg_det_exp (-z * z);

	return x > 0.0 ? 1.0 - rest : rest;
}

static gdouble
find_logistic (gdouble x)
{
	return 1.0 / (1.0 + lrg_det_exp (CLAMP (x, -500.0, 500.0)));
}

/* The curves of the crash tests of NHTSA (73 FR 40016, 2008); that of the chest is of
 * Laituri and others (2003). */
void
lrg_occupant_loads_get_risks (const LrgOccupantLoads *loads,
                              LrgOccupantRisks       *out)
{
	g_return_if_fail (loads != NULL);
	g_return_if_fail (out != NULL);

	out->head = loads->hic15 > 0.0 ? find_normal ((lrg_det_log (loads->hic15) - 7.45231) / 0.73998) : 0.0;
	out->neck = find_logistic (10.9745 - 2.375e-3 * MAX (loads->neck_tension, loads->neck_compression));
	out->chest = find_logistic (10.5456 - (loads->deflection > 0.0 ? 1.568 * lrg_det_pow (1000.0 * loads->deflection, 0.4612) : 0.0));
	out->femur = find_logistic (5.795 - 0.5196e-3 * MAX (0.0, loads->femur));
	out->any = 1.0 - (1.0 - out->head) * (1.0 - out->neck) * (1.0 - out->chest) * (1.0 - out->femur);
}

/* ==== time ==== */

gdouble
_lrg_occupant_find_fill (gdouble  gas,
                           gdouble  volume,
                           gboolean unfolds)
{
	const gdouble share = volume > 0.0 ? CLAMP (gas / (ATMOSPHERE * volume), 0.0, 1.0) : 0.0;

	/* a cushion grows in all three directions; empty cloth is as wide as before */
	return unfolds ? lrg_det_cbrt (share) : share;
}

/* Sits as at first; what was measured and the bag stay. */
static void
sit (LrgOccupant *self)
{
	Now  *now = &self->now;
	guint i;

	memcpy (now->at, self->rest.at, sizeof now->at);
	memset (now->speed, 0, sizeof now->speed);
	memset (now->set, 0, sizeof now->set);
	memset (now->deep, 0, sizeof now->deep);
	now->owed = now->awake = now->calm = now->sensor = now->ribs = 0.0;
	now->shoulder_belt = now->lap_belt = 0.0;
	for (i = 0; i < HIC_LONG; i++)
		now->head_g[i] = 1.0;
	for (i = 0; i < CLIP; i++)
		now->chest_g[i] = 1.0;
	self->newest = 0;
	self->holds[0] = self->holds[1] = self->spec.has_wheel;
	self->thrown = FALSE;
	self->belted = self->wants_belt;
	self->phase = AT_REST;
}

static gdouble
get_moving (LrgOccupant *self)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < NODES; i++)
		sum += 0.5 * self->rest.mass[i] * dot (self->now.speed[i], self->now.speed[i]);
	return sum;
}

static void
go_on (LrgOccupant   *self,
       const gdouble *felt)
{
	static const gdouble down[3] = { 0.0, -1.0, 0.0 }, back[3] = { -1.0, 0.0, 0.0 };
	const Rest          *rest = &self->rest;
	Now                 *now = &self->now;
	const gdouble        side = rest->out, door[3] = { 0.0, 0.0, -side }, console[3] = { 0.0, 0.0, side };
	Forces               f;
	gdouble              up[3], front[3], size, g[NODES], by_bag, by_hub, by_knees;
	guint                i, k, t;

	memset (&f, 0, sizeof f);
	(void) aim (now->at[PELVIS], now->at[CHEST], up);
	/* the breast is before the spine, whichever way that leans */
	size = sqrt (up[0] * up[0] + up[1] * up[1]);
	front[0] = now->at[CHEST][0] + (size > 1e-6 ? CHEST_DEEP * up[1] / size : 0.0);
	front[1] = now->at[CHEST][1] - (size > 1e-6 ? CHEST_DEEP * up[0] / size : 0.0);
	front[2] = now->at[CHEST][2];

	/* the sensor, and what it fires */
	now->sensor = MAX (0.0, now->sensor + (-felt[0] - SENSOR_FROM) * PACE);
	if (now->sensor >= SENSOR_AT)
		(void) lrg_occupant_fire_bag (self);

	push_body (self, &f);
	push_seat (self, &f);
	push_belt (self, &f, front);
	push_bag (self, &f, front, &by_bag);
	push_hands (self, &f);
	by_hub = press_wheel (self, &f, &pad_wheel_chest, SET_WHEEL_CHEST, CHEST, front, 0.0);
	(void) press_wheel (self, &f, &pad_wheel_head, SET_WHEEL_HEAD, HEAD, now->at[HEAD], HEAD_RADIUS);
	by_hub += press_dash (self, &f, &pad_dash_chest, SET_DASH_CHEST, CHEST, front, 0.0);
	(void) press_dash (self, &f, &pad_dash, SET_DASH_HEAD, HEAD, now->at[HEAD], HEAD_RADIUS);
	(void) press_glass (self, &f, SET_GLASS_CHEST, CHEST, now->at[CHEST], CHEST_DEEP);
	(void) press_glass (self, &f, SET_GLASS_HEAD, HEAD, now->at[HEAD], HEAD_RADIUS);
	by_knees = press (self, &f, &pad_knees, SET_KNEES, BY_PADDING, PELVIS, back, now->at[PELVIS][0] - rest->at[PELVIS][0] - self->spec.knee_gap);
	(void) press (self, &f, &pad_side, SET_ROOF, BY_PADDING, HEAD, down, now->at[HEAD][1] + HEAD_RADIUS + 0.02 - self->spec.roof);
	(void) press (self, &f, &pad_side, SET_DOOR_PELVIS, BY_PADDING, PELVIS, door, side * (now->at[PELVIS][2] - rest->at[PELVIS][2]) - self->spec.door_gap);
	(void) press (self, &f, &pad_side, SET_DOOR_CHEST, BY_PADDING, CHEST, door, side * (now->at[CHEST][2] - rest->at[CHEST][2]) - self->spec.door_gap);
	/* the glass of the door is a little further away from the head */
	(void) press (self, &f, &pad_side, SET_DOOR_HEAD, BY_PADDING, HEAD, door, side * (now->at[HEAD][2] - rest->at[HEAD][2]) - self->spec.door_gap - 0.06);
	(void) press (self, &f, &pad_side, SET_CONSOLE, BY_PADDING, PELVIS, console, -side * (now->at[PELVIS][2] - rest->at[PELVIS][2]) - 0.06);

	/* The ribs are pushed in by what presses on them; they are too light to matter to the
	 * rest.  How the forces lie decides how much of them the breastbone feels. */
	{
		const gdouble belt = sqrt (dot (f.by[BY_BELT][CHEST], f.by[BY_BELT][CHEST]));

		now->ribs += (RIBS_BELT * belt + RIBS_BAG * by_bag + by_hub - RIBS_K * now->ribs) / RIBS_C * PACE;
		/* and stop at the spine */
		now->ribs = CLAMP (now->ribs, 0.0, RIBS_MOST);
	}
	now->worst[3] = MAX (now->worst[3], now->ribs);
	now->worst[6] = MAX (now->worst[6], 0.5 * by_knees);

	/* What took how much goes by the mean of the speeds before and after: then the sum is
	 * exactly what is missing in the movement. */
	for (i = 0; i < NODES; i++)
	{
		gdouble sum[3] = { 0.0, 0.0, 0.0 }, mean[3];

		for (t = 0; t < TAKERS; t++)
			for (k = 0; k < 3; k++)
				sum[k] += f.by[t][i][k];
		g[i] = sqrt (dot (sum, sum)) / (rest->mass[i] * G);
		for (k = 0; k < 3; k++)
		{
			const gdouble before = now->speed[i][k];

			now->speed[i][k] += (sum[k] / rest->mass[i] - felt[k]) * PACE;
			now->speed[i][k] = CLAMP (now->speed[i][k], -FASTEST, FASTEST);
			mean[k] = 0.5 * (before + now->speed[i][k]);
			now->at[i][k] += now->speed[i][k] * PACE;
		}
		now->given -= rest->mass[i] * dot (felt, mean) * PACE;
		for (t = 0; t < TAKERS; t++)
			now->taken[t] -= dot (f.by[t][i], mean) * PACE;
	}
	measure (self, g);
}

/* Calm for a while: they stay as they are, or sit again when they never left their place. */
static void
fall_asleep (LrgOccupant *self)
{
	Now     *now = &self->now;
	gdouble  most = 0.0;
	gboolean spent = self->fired;
	guint    i, k;

	for (i = PELVIS; i <= HEAD; i++)
	{
		gdouble d[3];

		for (k = 0; k < 3; k++)
			d[k] = now->at[i][k] - self->rest.at[i][k];
		most = MAX (most, sqrt (dot (d, d)));
	}
	now->taken[BY_BODY] += get_moving (self);
	memset (now->speed, 0, sizeof now->speed);
	now->shoulder_belt = now->lap_belt = now->pressure = 0.0;
	now->owed = 0.0;
	now->sensor = 0.0;
	if (most <= THROWN && !spent)
	{
		sit (self);
		return;
	}
	self->thrown = TRUE;
	self->phase = DONE;
}

void
lrg_occupant_step (LrgOccupant   *self,
                   const gdouble *felt,
                   gdouble        seconds)
{
	Now    *now;
	gdouble by[3], more;
	guint   k;

	g_return_if_fail (LRG_IS_OCCUPANT (self));
	g_return_if_fail (felt != NULL);
	g_return_if_fail (seconds >= 0.0 && seconds <= 10.0);

	now = &self->now;
	/* 500 g are more than any car is worth */
	for (k = 0; k < 3; k++)
		by[k] = isfinite (felt[k]) ? CLAMP (felt[k], -500.0 * G, 500.0 * G) : (k == 1 ? G : 0.0);
	more = sqrt (by[0] * by[0] + (by[1] - G) * (by[1] - G) + by[2] * by[2]);
	if (self->phase != MOVES)
	{
		if (more <= WAKES)
			return;
		if (self->phase == AT_REST)
			sit (self);
		self->phase = MOVES;
		now->awake = now->calm = now->owed = 0.0;
		now->given = 0.0;
		memset (now->taken, 0, sizeof now->taken);
	}

	now->owed += seconds;
	while (now->owed >= PACE)
	{
		now->owed -= PACE;
		now->awake += PACE;
		go_on (self, by);
		now->calm = more < STIRS && get_moving (self) < CALM ? now->calm + PACE : 0.0;
		/* the bag has to be empty before it is left alone */
		if ((now->calm >= CALM_TIME && (!self->fired || now->bag_age > 4.0 * BAG_SAGS)) || (now->awake >= LONGEST && more < STIRS))
		{
			fall_asleep (self);
			return;
		}
	}
}

/* ==== object ==== */

gboolean
lrg_occupant_fire_bag (LrgOccupant *self)
{
	g_return_val_if_fail (LRG_IS_OCCUPANT (self), FALSE);

	if (self->fired)
		return FALSE;
	self->fired = TRUE;
	self->now.bag_age = 0.0;
	self->now.gas = 0.0;
	/* in a car that stands somebody has to see it fill */
	if (self->phase != MOVES)
	{
		if (self->phase == AT_REST)
			sit (self);
		self->phase = MOVES;
		self->now.awake = self->now.calm = self->now.owed = 0.0;
		self->now.given = 0.0;
		memset (self->now.taken, 0, sizeof self->now.taken);
	}
	return self->spec.bag_volume > 0.0;
}

void
lrg_occupant_reset (LrgOccupant *self)
{
	g_return_if_fail (LRG_IS_OCCUPANT (self));

	memset (&self->now, 0, sizeof self->now);
	self->fired = FALSE;
	sit (self);
}

void
lrg_occupant_set_belted (LrgOccupant *self,
                         gboolean     belted)
{
	g_return_if_fail (LRG_IS_OCCUPANT (self));

	self->wants_belt = belted != FALSE;
	if (self->phase != MOVES)
		self->belted = self->wants_belt;
}

gboolean
lrg_occupant_get_belted (LrgOccupant *self)
{
	g_return_val_if_fail (LRG_IS_OCCUPANT (self), FALSE);
	return self->belted;
}

void
lrg_occupant_get_spec (LrgOccupant     *self,
                       LrgOccupantSpec *out)
{
	g_return_if_fail (LRG_IS_OCCUPANT (self));
	g_return_if_fail (out != NULL);
	*out = self->spec;
}

static void
read_places (const gdouble       (*at)[3],
             LrgOccupantReading  *out)
{
	guint k;

	memset (out, 0, sizeof *out);
	memcpy (out->pelvis, at[PELVIS], sizeof out->pelvis);
	memcpy (out->chest, at[CHEST], sizeof out->chest);
	memcpy (out->head, at[HEAD], sizeof out->head);
	memcpy (out->hands, at[HAND_LEFT], 3 * sizeof (gdouble));
	memcpy (out->hands + 3, at[HAND_RIGHT], 3 * sizeof (gdouble));
	for (k = 0; k < 3; k++)
		out->neck[k] = at[PELVIS][k] + NECK_AT / SPINE * (at[CHEST][k] - at[PELVIS][k]);
}

void
_lrg_occupant_read_rest (LrgOccupant        *self,
                         LrgOccupantReading *out)
{
	read_places ((const gdouble (*)[3]) self->rest.at, out);
	out->holds[0] = out->holds[1] = self->spec.has_wheel;
}

void
lrg_occupant_read (LrgOccupant        *self,
                   LrgOccupantReading *out)
{
	const Now *now;

	g_return_if_fail (LRG_IS_OCCUPANT (self));
	g_return_if_fail (out != NULL);

	now = &self->now;
	read_places ((const gdouble (*)[3]) now->at, out);
	out->holds[0] = self->holds[0];
	out->holds[1] = self->holds[1];
	out->moves = self->phase == MOVES;
	out->thrown = self->thrown;
	out->shoulder_belt = now->shoulder_belt;
	out->lap_belt = now->lap_belt;
	out->belt_out = now->set[SET_SHOULDER];
	out->bag_fired = self->fired && self->spec.bag_volume > 0.0;
	out->bag_age = now->bag_age;
	out->bag_fill = _lrg_occupant_find_fill (now->gas, self->spec.bag_volume, now->bag_age < self->spec.bag_time);
	out->bag_pressure = now->pressure;
}

void
lrg_occupant_get_loads (LrgOccupant      *self,
                        LrgOccupantLoads *out)
{
	g_return_if_fail (LRG_IS_OCCUPANT (self));
	g_return_if_fail (out != NULL);
	memcpy (out, self->now.worst, sizeof *out);
}

void
lrg_occupant_get_ledger (LrgOccupant       *self,
                         LrgOccupantLedger *out)
{
	const Now *now;

	g_return_if_fail (LRG_IS_OCCUPANT (self));
	g_return_if_fail (out != NULL);

	now = &self->now;
	out->given = now->given;
	out->moving = get_moving (self);
	out->belt = now->taken[BY_BELT];
	out->bag = now->taken[BY_BAG];
	out->padding = now->taken[BY_PADDING];
	out->seat = now->taken[BY_SEAT];
	out->body = now->taken[BY_BODY];
}

/* ==== state ==== */

static const gchar *
lrg_occupant_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "occupant";
}

static void
lrg_occupant_save_state (LrgSimStateful *stateful,
                         LrgStateBuffer *buffer)
{
	LrgOccupant   *self = LRG_OCCUPANT (stateful);
	const gdouble *numbers = (const gdouble *) &self->now;
	guint          i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->phase);
	lrg_state_buffer_write_uint32 (buffer, self->newest);
	lrg_state_buffer_write_uint32 (buffer, (self->belted ? 1u : 0u) | (self->wants_belt ? 2u : 0u) | (self->fired ? 4u : 0u) | (self->thrown ? 8u : 0u) |
	                                           (self->holds[0] ? 16u : 0u) | (self->holds[1] ? 32u : 0u) | (self->spec.has_wheel ? 64u : 0u));
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		lrg_state_buffer_write_double (buffer, G_STRUCT_MEMBER (gdouble, &self->spec, fields[i].offset));
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, numbers[i]);
}

static gboolean
is_sane (const LrgOccupantSpec *spec,
         const Now             *now)
{
	const gdouble *numbers = (const gdouble *) now;
	guint          i, k;

	for (i = 0; i < NUMBERS; i++)
		if (!(fabs (numbers[i]) <= 1e9))
			return FALSE;
	for (i = 0; i < NODES; i++)
		for (k = 0; k < 3; k++)
			if (fabs (now->at[i][k] - spec->hip[k]) > 10.0 || fabs (now->speed[i][k]) > FASTEST)
				return FALSE;
	for (i = 0; i < SETS; i++)
		if (now->set[i] < 0.0 || now->set[i] > 100.0 || now->deep[i] < 0.0 || now->deep[i] > 200.0)
			return FALSE;
	for (i = 0; i < HIC_LONG; i++)
		if (now->head_g[i] < 0.0)
			return FALSE;
	for (i = 0; i < CLIP; i++)
		if (now->chest_g[i] < 0.0)
			return FALSE;
	for (i = 0; i < LOADS; i++)
		if (now->worst[i] < 0.0)
			return FALSE;
	return now->drawn >= 0.0 && now->drawn <= PULLS_MOST && now->gas >= 0.0 && now->gas <= 2e5 && now->bag_age >= 0.0 && now->sensor >= 0.0 && now->owed >= 0.0 &&
	       now->owed < PACE && now->awake >= 0.0 && now->calm >= 0.0 && now->ribs >= 0.0 && now->ribs <= 100.0 && now->shoulder_belt >= 0.0 && now->lap_belt >= 0.0 &&
	       now->pressure >= 0.0;
}

static gboolean
lrg_occupant_load_state (LrgSimStateful  *stateful,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	LrgOccupant    *self = LRG_OCCUPANT (stateful);
	const guint32   version = lrg_state_buffer_read_uint32 (buffer);
	const guint32   phase = lrg_state_buffer_read_uint32 (buffer);
	const guint32   newest = lrg_state_buffer_read_uint32 (buffer);
	const guint32   bits = lrg_state_buffer_read_uint32 (buffer);
	LrgOccupantSpec spec;
	Now             now;
	gdouble        *numbers = (gdouble *) &now;
	guint           i;

	memset (&spec, 0, sizeof spec);
	spec.has_wheel = (bits & 64u) != 0;
	for (i = 0; i < G_N_ELEMENTS (fields); i++)
		G_STRUCT_MEMBER (gdouble, &spec, fields[i].offset) = lrg_state_buffer_read_double (buffer);
	for (i = 0; i < NUMBERS; i++)
		numbers[i] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || phase > DONE || newest >= HIC_LONG || bits >= 128u || find_wrong (&spec) != NULL || !is_sane (&spec, &now))
	{
		g_set_error_literal (error, LRG_OCCUPANT_ERROR, LRG_OCCUPANT_ERROR_STATE, "the state of an occupant is damaged or of another version");
		return FALSE;
	}
	self->spec = spec;
	find_rest (&self->spec, &self->rest);
	self->now = now;
	self->phase = phase;
	self->newest = newest;
	self->belted = (bits & 1u) != 0;
	self->wants_belt = (bits & 2u) != 0;
	self->fired = (bits & 4u) != 0;
	self->thrown = (bits & 8u) != 0;
	self->holds[0] = (bits & 16u) != 0;
	self->holds[1] = (bits & 32u) != 0;
	return TRUE;
}

static void
lrg_occupant_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_occupant_get_state_id;
	iface->save_state = lrg_occupant_save_state;
	iface->load_state = lrg_occupant_load_state;
}

static void
lrg_occupant_class_init (LrgOccupantClass *klass)
{
	(void) klass;
}

static void
lrg_occupant_init (LrgOccupant *self)
{
	self->wants_belt = TRUE;
}

LrgOccupant *
lrg_occupant_new (const LrgOccupantSpec  *spec,
                  GError                **error)
{
	LrgOccupant *self;
	const gchar *wrong;

	g_return_val_if_fail (spec != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	wrong = find_wrong (spec);
	if (wrong != NULL)
	{
		g_set_error (error, LRG_OCCUPANT_ERROR, LRG_OCCUPANT_ERROR_VALUE, "%s of an occupant cannot be that", wrong);
		return NULL;
	}
	self = (LrgOccupant *) g_object_new (LRG_TYPE_OCCUPANT, NULL);
	self->spec = *spec;
	find_rest (&self->spec, &self->rest);
	lrg_occupant_reset (self);
	return self;
}
