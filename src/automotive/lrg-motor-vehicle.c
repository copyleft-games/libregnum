/* lrg-motor-vehicle.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorVehicle: a body of the physics on wheels.
 *
 * The body is one of an LrgDynamicsWorld.  Wheels and axles are not: they weigh a
 * hundredth of a truck, which its solver would not bear.  They are states in here.
 *
 * Springs and tires are too stiff for steps of 1/60 s (docs/epics/wheels-and-ground.org
 * has the numbers), so before each step of the world the vehicle goes through it by
 * itself in steps of about 1/480 s, with a copy of its body (Body): ground, tires,
 * suspension, engine, gearbox, shafts, body.  What all of that did to the body, but not
 * gravity, goes to the world as one force and one torque for its step.  The ground is
 * felt with rays once for a step of the world, and is a plane under each wheel in between.
 *
 * What holds what:
 * - A wheel hangs on the body along the body's up.  What the ground pushes it with that
 *   way goes through the springs; all else goes to the body at once.
 * - The mass of the body is that of all of the vehicle.  So the springs do not hold the
 *   wheels up, and what wheels weigh is given to the body where they are (step_body()).
 * - Whatever turns a wheel turns the body the other way.  A wheelie comes from that, and
 *   the leaning of a car whose engine is revved.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-car-system-private.h"
#include "lrg-footing-private.h"
#include "lrg-motor-vehicle.h"
#include "lrg-vehicle-setup-private.h"
#include "lrg-vehicle-net-private.h"
#include "../core/lrg-detmath-private.h"
#include "../ground/lrg-ground-wheel.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"

#define STATE_VERSION 1u
/* m and rad: more is no wheel of this vehicle any more */
#define MOST_BENT    2.0
#define MOST_TWISTED 0.8

/* s: the longest step that springs and tires of a truck bear with room to spare */
#define SOIL_LEAN (0.01)       /* m that a wheel moves until soil holds against it; a guess */
#define SOIL_STILL (2.0)       /* s/m, the same by speed: it damps */
#define INNER (1.0 / 480.0)

/* kg/m3 of air at 15 C at the sea */
#define AIR 1.225

/* kg/l at 15 C: EN 228 petrol 0.720 to 0.775, EN 590 diesel 0.820 to 0.845 */
#define PETROL 0.745
#define DIESEL 0.832

/* m that the axis a wheel is steered about meets the ground ahead of it; common cars have
 * 10 to 40 mm */
#define TRAIL 0.02

/* The middle of an axle on the ground: N/m that it is hard with, how much of a swing it
 * swallows, what steel rubs with on rock and in soil, and m that it moves until that holds.
 * All are guesses; the soil itself is that of the ground */
#define HOUSING_HARD   2.0e6
#define HOUSING_SWALLOWS 1.5e4
#define HOUSING_ROCK   0.5
#define HOUSING_SOIL   0.8
#define HOUSING_LEAN   0.01

#define SIDES 2
#define FEELERS_ALONG 5
#define FEELERS_ACROSS 2

/* the ground under a wheel for one step of the world */
typedef struct
{
	gboolean       near;           /* there is some within reach */
	gdouble        point[3];       /* of the plane, moving with the ground */
	gdouble        normal[3];
	gdouble        moves[3];       /* m/s of the ground there */
	guint          body;
	guint          material;
	LrgMotorGround what;
	LrgGroundWheel in;             /* in soil: where it is, */
	LrgGroundFooting stands;       /* and how it stands; load 0: not in soil */
	gdouble        push[3];        /* N s that the ground has from it in this step */
} Under;

typedef struct
{
	LrgTire      *tire;
	guint         shaft;
	guint         brake;           /* its link with the housing, 0 without one */
	gdouble       inertia;
	gdouble       holds;           /* N m that brake and hand brake have together */
	gdouble       share;
	gdouble       ahead;           /* m/s of the hub along the ground, 0 in the air */
	gdouble       angle;           /* rad to the right, as steered */
	gdouble       push;            /* N along the body's up */
	gdouble       flat[2];         /* N ahead and to the right, in the plane of the body */
	LrgTireOutput did;
	Under         under;
	LrgGroundTrack track;          /* what it remembers of soil */
	gdouble       leans;           /* m that it is pushed against soil, -SOIL_LEAN to that */
	gdouble       bent[5];         /* m that its mount has moved ahead, up and right; rad of camber and toe */
	gdouble       slid[2];         /* m that its tread went over soil in this step */
	LrgMotorWheel now;
} Wheel;

/* what is in the middle of an axle, and the ground under it for one step of the world */
typedef struct
{
	gboolean        near;
	gdouble         point[3];
	gdouble         normal[3];
	gdouble         moves[3];
	guint           body;
	LrgGroundSoil   soil;
	gboolean        in_soil;
	gdouble         leans[2];      /* m ahead and to the right that it is pushed against what holds it */
	gdouble         push[3];       /* N s that the ground has from it in this step */
	gdouble         load;          /* N */
} Housing;

typedef struct
{
	LrgSuspension      *suspension;
	LrgSuspensionOutput did;
	Housing             housing;
	Wheel               wheels[SIDES];
	gdouble             twins;     /* tires on a side */
	gdouble             mass;      /* kg of one wheel with what travels with it */
	guint               pinion;    /* the shaft that comes to it, 0: not driven */
	guint               lock;      /* the clutch between its wheels, 0 without one */
	gboolean            locked;
	gdouble             twist;     /* N m of its shaft at a solid axle */
	gdouble             lining;    /* of its brakes, 1 as made; said for each step */
	gdouble             rubbed;    /* J of both brakes since they were forgotten */
} Axle;

/* the body as the vehicle goes through a step */
typedef struct
{
	gdouble place[3];              /* of its balance point */
	gdouble turn[4];
	gdouble speed[3];
	gdouble spin[3];
	gdouble axes[3][3];            /* ahead, up, right in the world */
	gdouble centre[3];             /* the balance point in the frame of the shape */
	gdouble light;                 /* 1 / kg */
	gdouble slack[9];              /* the inverse of its inertia in the world */
	gdouble gravity[3];
	gdouble force[3];              /* of the step that is worked out */
	gdouble torque[3];
	gdouble faster[3];             /* m/s2 and rad/s2 of the one before */
	gdouble turns_faster[3];
	gdouble held[3];               /* m/s2 and rad/s2 that others give it, see feel_others() */
	gdouble turned[3];
} Body;

/* What others did to the body, for a vehicle that is asked to count it */
typedef struct
{
	gboolean on;
	gboolean knows;                /* whether speed and spin below are those of the step before */
	gdouble  speed[3];             /* that the body would have now if there were nobody else */
	gdouble  spin[3];
	gdouble  last[2][3];           /* m/s2 of the last step and of the one before, */
	gdouble  turns[2][3];          /* and rad/s2 */
} Others;

struct _LrgMotorVehicle
{
	GObject             parent_instance;
	LrgMotorVehicleSpec spec;
	LrgDynamicsWorld   *world;
	guint               body;
	gulong              before;

	LrgCombustion      *engine;
	LrgGearbox         *gearbox;
	LrgDriveTrain      *train;
	LrgDriveAids       *aids;
	guint               crank, input, output;
	guint               clutch, gear, pawl;
	guint               range;                             /* the link of the transfer case, 0 without one */
	guint               joints[LRG_MOTOR_VEHICLE_AXLES];   /* clutches between axles */
	guint               joint_ends[LRG_MOTOR_VEHICLE_AXLES][2];
	guint               n_joints;
	guint               lengthwise[2 * LRG_MOTOR_VEHICLE_AXLES + 4];   /* shafts that turn as the crank does */
	guint               n_lengthwise;
	gboolean            centre_locked;
	gboolean            low;

	Axle                axles[LRG_MOTOR_VEHICLE_AXLES];
	guint               n_axles;
	gdouble             turns_about;   /* m ahead of the origin: axles that do not steer */

	LrgMotorControls    controls;
	gdouble             steer;         /* where the rack is, -1 to 1 */
	gdouble             helped;        /* what the aids add to where the driver steers */
	gdouble             fuel;
	gdouble             charge;        /* of the battery that drives it, 0 without one */
	gdouble             turns, pulls;  /* rad/s and N m of the crank, or of the rotor of an electric one */
	gdouble             motor_pulls, motor_takes;   /* N m, and W of its battery */
	gboolean            uses_fuel;
	gboolean            stepped;          /* since somebody asked; not saved */
	gdouble             starter_strength; /* said for each step by who knows of a battery */
	gdouble             accessories[LRG_MOTOR_ACCESSORY_LAST]; /* N m at the crank, said for each step too */
	gdouble             clutch_strength;  /* and by who knows of its lining */
	gdouble             clutch_work;      /* J, as well */
	gdouble             battery_load;     /* W, and by who takes from the drive battery besides its motors */
	gdouble             faster[3], turns_faster[3];
	gdouble             wind[3];
	Others              others;

	guint               along, across;
	guint32             layers;
	LrgMotorGroundFunc  ground;
	gpointer            ground_data;
	GDestroyNotify      ground_destroy;

	LrgCombustionOutput engine_did;
	LrgGearboxOutput    gearbox_did;
	LrgDriveAidsOutput  aided;
	LrgMotorReading     reading;
};

G_STATIC_ASSERT (LRG_DRIVE_AIDS_WHEELS >= 2 * LRG_MOTOR_VEHICLE_AXLES);

static void lrg_motor_vehicle_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMotorVehicle, lrg_motor_vehicle, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_motor_vehicle_stateful_init))

G_DEFINE_QUARK (lrg-motor-vehicle-error-quark, lrg_motor_vehicle_error)

GType
lrg_motor_split_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_MOTOR_SPLIT_OPEN, "LRG_MOTOR_SPLIT_OPEN", "open" },
			{ LRG_MOTOR_SPLIT_LIMITED, "LRG_MOTOR_SPLIT_LIMITED", "limited" },
			{ LRG_MOTOR_SPLIT_LOCKED, "LRG_MOTOR_SPLIT_LOCKED", "locked" },
			{ LRG_MOTOR_SPLIT_COUPLING, "LRG_MOTOR_SPLIT_COUPLING", "coupling" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgMotorSplit", values));
	}
	return type;
}

GType
lrg_motor_accessory_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_MOTOR_ACCESSORY_ALTERNATOR, "LRG_MOTOR_ACCESSORY_ALTERNATOR", "alternator" },
			{ LRG_MOTOR_ACCESSORY_FAN, "LRG_MOTOR_ACCESSORY_FAN", "fan" },
			{ LRG_MOTOR_ACCESSORY_COOLER, "LRG_MOTOR_ACCESSORY_COOLER", "cooler" },
			{ LRG_MOTOR_ACCESSORY_AIR, "LRG_MOTOR_ACCESSORY_AIR", "air" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgMotorAccessory", values));
	}
	return type;
}

GType
lrg_motor_power_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_MOTOR_POWER_COMBUSTION, "LRG_MOTOR_POWER_COMBUSTION", "combustion" },
			{ LRG_MOTOR_POWER_ELECTRIC, "LRG_MOTOR_POWER_ELECTRIC", "electric" },
			{ LRG_MOTOR_POWER_HYBRID, "LRG_MOTOR_POWER_HYBRID", "hybrid" },
			{ LRG_MOTOR_POWER_NONE, "LRG_MOTOR_POWER_NONE", "none" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgMotorPower", values));
	}
	return type;
}

/* =================================================================== * Small sums
 * ========================================================================== */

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
	const gdouble x = a[1] * b[2] - a[2] * b[1];
	const gdouble y = a[2] * b[0] - a[0] * b[2];

	out[2] = a[0] * b[1] - a[1] * b[0];
	out[0] = x;
	out[1] = y;
}

static void
add (gdouble       *to,
     const gdouble *what,
     gdouble        times)
{
	to[0] += what[0] * times;
	to[1] += what[1] * times;
	to[2] += what[2] * times;
}

/* FALSE, and @v as it is, when it has no direction */
static gboolean
make_unit (gdouble *v)
{
	const gdouble size = sqrt (dot (v, v));

	if (!(size > 1e-9))
		return FALSE;
	v[0] /= size;
	v[1] /= size;
	v[2] /= size;
	return TRUE;
}

static void
find_axes (Body *body)
{
	const gdouble x = body->turn[0], y = body->turn[1], z = body->turn[2], w = body->turn[3];

	body->axes[0][0] = 1.0 - 2.0 * (y * y + z * z);
	body->axes[0][1] = 2.0 * (x * y + w * z);
	body->axes[0][2] = 2.0 * (x * z - w * y);
	body->axes[1][0] = 2.0 * (x * y - w * z);
	body->axes[1][1] = 1.0 - 2.0 * (x * x + z * z);
	body->axes[1][2] = 2.0 * (y * z + w * x);
	body->axes[2][0] = 2.0 * (x * z + w * y);
	body->axes[2][1] = 2.0 * (y * z - w * x);
	body->axes[2][2] = 1.0 - 2.0 * (x * x + y * y);
}

/* From the balance point to a point in the frame of the shape. */
static void
find_arm (const Body *body,
          gdouble     ahead,
          gdouble     up,
          gdouble     right,
          gdouble    *arm)
{
	arm[0] = arm[1] = arm[2] = 0.0;
	add (arm, body->axes[0], ahead - body->centre[0]);
	add (arm, body->axes[1], up - body->centre[1]);
	add (arm, body->axes[2], right - body->centre[2]);
}

static void
find_speed (const Body    *body,
            const gdouble *arm,
            gdouble       *speed)
{
	cross (body->spin, arm, speed);
	add (speed, body->speed, 1.0);
}

static void
push_body (Body          *body,
           const gdouble *arm,
           const gdouble *force)
{
	gdouble torque[3];

	add (body->force, force, 1.0);
	cross (arm, force, torque);
	add (body->torque, torque, 1.0);
}

/* what is asked for by numbers that are none, or beyond the end of a pedal */
static gdouble
tame (gdouble value,
      gdouble least,
      gdouble most)
{
	return isfinite (value) ? CLAMP (value, least, most) : CLAMP (0.0, least, most);
}

/* =================================================================== * What it is
 * ========================================================================== */

void
lrg_motor_vehicle_spec_init (LrgMotorVehicleSpec *spec)
{
	guint i;

	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	spec->n_axles = 2;
	for (i = 0; i < 2; i++)
	{
		LrgMotorAxleSpec *axle = &spec->axles[i];

		axle->along = i == 0 ? 1.3 : -1.3;
		(void) lrg_suspension_spec_init (&axle->suspension, LRG_SUSPENSION_KIND_INDEPENDENT, 3000.0, 1.3);
		axle->suspension.track = 1.5;
		lrg_tire_spec_init (&axle->tire);
		axle->ratio = 4.1;
		axle->roll_centre = i == 0 ? 0.05 : 0.12;
	}
	spec->axles[0].driven = TRUE;
	spec->axles[0].steer = 0.61;
	spec->axles[0].brake = 2200.0;
	spec->axles[1].brake = 1000.0;
	spec->axles[1].hand_brake = 1200.0;
	lrg_combustion_spec_init (&spec->engine, LRG_COMBUSTION_KIND_PETROL);
	lrg_gearbox_spec_init (&spec->gearbox, LRG_GEARBOX_KIND_MANUAL);
	lrg_gearbox_spec_fit (&spec->gearbox, &spec->engine);
	spec->transverse = TRUE;
	spec->centre.kind = LRG_MOTOR_SPLIT_OPEN;
	spec->steer_time = 0.8;
	spec->ackermann = 0.6;
	spec->drag_area = 0.65;
	spec->lift_front = 0.04;
	spec->lift_rear = 0.10;
	spec->tank = 50.0;
	(void) lrg_motor_vehicle_spec_fit (spec, 1300.0, 0.26, 1.3, NULL);
}

/* The springs of one axle, for the N that one side of it bears */
static gboolean
fit_axle (const LrgMotorAxleSpec  *axle,
          guint                    i,
          gdouble                  bears,
          gdouble                  mass,
          gdouble                  ahead,
          gdouble                  hertz,
          LrgSuspensionSpec       *fit,
          GError                 **error)
{
	const gdouble load = bears - axle->suspension.wheel_mass * 9.80665;

	if (!(load > 0.0))
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_BALANCE,
		             "A vehicle of %.0f kg with its balance point %.2f m ahead does not stand on axle %u", mass, ahead, i);
		return FALSE;
	}
	*fit = axle->suspension;
	if (hertz > 0.0)
	{
		LrgSuspensionSpec by;

		if (!lrg_suspension_spec_init (&by, fit->kind, load, hertz))
		{
			g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "There are no springs for %.0f N on axle %u", load, i);
			return FALSE;
		}
		fit->rate = by.rate;
		fit->bump = by.bump;
		fit->rebound = by.rebound;
		fit->anti_roll = by.anti_roll;
	}
	fit->load = load;
	return TRUE;
}

gboolean
lrg_motor_vehicle_spec_fit_towed (LrgMotorVehicleSpec  *spec,
                                  gdouble               mass,
                                  gdouble               ahead,
                                  gdouble               hitch,
                                  gdouble               hertz,
                                  GError              **error)
{
	LrgSuspensionSpec fits[LRG_MOTOR_VEHICLE_AXLES];
	gdouble           middle = 0.0, bears;
	guint             i;

	g_return_val_if_fail (spec != NULL, FALSE);

	if (!(mass > 0.0 && mass <= 1e6) || !isfinite (ahead) || !isfinite (hitch) || !(hertz >= 0.0 && hertz <= 20.0) || spec->n_axles < 1 || spec->n_axles > LRG_MOTOR_VEHICLE_AXLES)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "A trailer cannot be fitted to such numbers");
		return FALSE;
	}
	for (i = 0; i < spec->n_axles; i++)
		middle += spec->axles[i].along / spec->n_axles;
	/* a beam on the hitch and on the middle of its axles, which share alike */
	if (!(hitch > middle + 0.1) || !(ahead < hitch))
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_BALANCE,
		             "A trailer has its hitch ahead of its axles and of its load: %.2f m, %.2f m and %.2f m", hitch, middle, ahead);
		return FALSE;
	}
	bears = 0.5 * mass * 9.80665 * (hitch - ahead) / (hitch - middle) / spec->n_axles;
	for (i = 0; i < spec->n_axles; i++)
		if (!fit_axle (&spec->axles[i], i, bears, mass, ahead, hertz, &fits[i], error))
			return FALSE;
	for (i = 0; i < spec->n_axles; i++)
		spec->axles[i].suspension = fits[i];
	return TRUE;
}

gboolean
lrg_motor_vehicle_spec_fit (LrgMotorVehicleSpec  *spec,
                            gdouble               mass,
                            gdouble               ahead,
                            gdouble               hertz,
                            GError              **error)
{
	LrgSuspensionSpec fits[LRG_MOTOR_VEHICLE_AXLES];
	const gdouble     g = 9.80665;
	gdouble           n = 0.0, x = 0.0, xx = 0.0, weight, moment, level, tilt, det;
	guint             i;

	g_return_val_if_fail (spec != NULL, FALSE);

	if (!(mass > 0.0 && mass <= 1e6) || !isfinite (ahead) || !(hertz >= 0.0 && hertz <= 20.0) || spec->n_axles < 1 || spec->n_axles > LRG_MOTOR_VEHICLE_AXLES)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "A vehicle cannot be fitted to such numbers");
		return FALSE;
	}

	/* what axles bear is on a line: a body that is stiff on springs that are alike */
	weight = mass * g;
	moment = weight * ahead;
	for (i = 0; i < spec->n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &spec->axles[i];

		n += 1.0;
		x += axle->along;
		xx += axle->along * axle->along;
	}
	det = n * xx - x * x;
	level = det > 1e-9 ? (weight * xx - moment * x) / det : weight / n;
	tilt = det > 1e-9 ? (n * moment - x * weight) / det : 0.0;
	for (i = 0; i < spec->n_axles; i++)
		if (!fit_axle (&spec->axles[i], i, 0.5 * (level + tilt * spec->axles[i].along), mass, ahead, hertz, &fits[i], error))
			return FALSE;
	for (i = 0; i < spec->n_axles; i++)
		spec->axles[i].suspension = fits[i];
	return TRUE;
}

/* An electric motor with its battery, by itself or beside an engine. */
static gboolean
has_motor (const LrgMotorVehicleSpec *spec)
{
	return spec->power == LRG_MOTOR_POWER_ELECTRIC || spec->power == LRG_MOTOR_POWER_HYBRID;
}

static gboolean
is_between (gdouble value,
            gdouble least,
            gdouble most)
{
	return value >= least && value <= most;
}

static gboolean
is_sharing_sane (const LrgMotorSharing *sharing,
                 gboolean               between_axles)
{
	return (guint) sharing->kind <= (guint) (between_axles ? LRG_MOTOR_SPLIT_COUPLING : LRG_MOTOR_SPLIT_LOCKED) &&
	       is_between (sharing->most, 0.0, 1e7) && is_between (sharing->preload, 0.0, 1e7) && is_between (sharing->bias, 0.0, 1.0);
}

/* NULL, or the name of the number of @axle that cannot be */
static const gchar *
find_wrong_axle (const LrgMotorAxleSpec *axle)
{
	if (!is_between (axle->along, -50.0, 50.0))
		return "along";
	if (!is_between (axle->height, 0.0, 10.0))
		return "height";
	if (!is_between (axle->pressure, 0.0, 2000.0))
		return "pressure";
	if (!is_between (axle->twin, 0.0, 2.0))
		return "twin";
	if (!is_between (axle->wheel_inertia, 0.0, 1e5))
		return "wheel_inertia";
	if (!is_between (axle->steer, -1.4, 1.4))
		return "steer";
	if (!is_between (axle->brake, 0.0, 1e6))
		return "brake";
	if (!is_between (axle->hand_brake, 0.0, 1e6))
		return "hand_brake";
	if (axle->driven && !is_between (axle->ratio, 0.05, 200.0))
		return "ratio";
	if (!is_sharing_sane (&axle->sharing, FALSE))
		return "sharing";
	if (!is_between (axle->roll_centre, -1.0, 3.0))
		return "roll_centre";
	if (!is_between (axle->housing, 0.0, 1.0))
		return "housing";
	return NULL;
}

gboolean
lrg_motor_vehicle_spec_check (const LrgMotorVehicleSpec  *spec,
                              GError                    **error)
{
	const gchar *wrong = NULL;
	guint        i;

	g_return_val_if_fail (spec != NULL, FALSE);

	if (spec->n_axles < 1 || spec->n_axles > LRG_MOTOR_VEHICLE_AXLES)
		wrong = "n_axles";
	else if (!is_sharing_sane (&spec->centre, TRUE))
		wrong = "centre";
	else if (spec->low_ratio != 0.0 && !is_between (spec->low_ratio, 1.0, 20.0))
		wrong = "low_ratio";
	else if (!is_between (spec->shaft_inertia, 0.0, 100.0))
		wrong = "shaft_inertia";
	else if (!is_between (spec->steer_time, 0.0, 60.0))
		wrong = "steer_time";
	else if (!is_between (spec->ackermann, 0.0, 1.0))
		wrong = "ackermann";
	else if (!is_between (spec->drag_area, 0.0, 100.0))
		wrong = "drag_area";
	else if (!is_between (spec->lift_front, -100.0, 100.0))
		wrong = "lift_front";
	else if (!is_between (spec->lift_rear, -100.0, 100.0))
		wrong = "lift_rear";
	else if (!is_between (spec->tank, 0.0, 1e5))
		wrong = "tank";
	if (wrong != NULL)
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "There is no vehicle with such a \"%s\"", wrong);
		return FALSE;
	}
	for (i = 0; i < spec->n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &spec->axles[i];

		wrong = find_wrong_axle (axle);
		if (wrong == NULL && i > 0 && axle->along > spec->axles[i - 1].along)
			wrong = "along";
		if (wrong != NULL)
		{
			g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "There is no vehicle with such a \"%s\" of axle %u", wrong, i);
			return FALSE;
		}
		if (!lrg_suspension_spec_check (&axle->suspension, error) || !lrg_tire_spec_check (&axle->tire, error))
		{
			g_prefix_error (error, "Axle %u: ", i);
			return FALSE;
		}
	}
	if (!lrg_combustion_spec_check (&spec->engine, error) || !lrg_gearbox_spec_check (&spec->gearbox, error))
		return FALSE;
	if (spec->power == LRG_MOTOR_POWER_COMBUSTION || spec->power == LRG_MOTOR_POWER_NONE)
		return TRUE;
	/* a motor needs no clutch, and an engine cannot do without */
	if (spec->power > LRG_MOTOR_POWER_HYBRID || (spec->power == LRG_MOTOR_POWER_ELECTRIC) != (spec->gearbox.kind == LRG_GEARBOX_KIND_SINGLE))
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE, "An electric vehicle has a gearbox of the kind single, and a hybrid any other");
		return FALSE;
	}
	return lrg_traction_spec_check (&spec->motor, error);
}

/* =================================================================== * Its shafts
 * ========================================================================== */

static guint
add_shaft (LrgMotorVehicle *self,
           gdouble          inertia)
{
	LrgDriveShaft shaft;

	memset (&shaft, 0, sizeof shaft);
	shaft.inertia = inertia;
	return lrg_drive_train_add_shaft (self->train, &shaft, NULL);
}

static guint
add_link (LrgMotorVehicle  *self,
          LrgDriveLinkKind  kind,
          guint             a,
          guint             b,
          guint             c,
          gdouble           ratio,
          gdouble           most,
          gdouble           engaged)
{
	LrgDriveLink link;

	memset (&link, 0, sizeof link);
	link.kind = kind;
	link.a = a;
	link.b = b;
	link.c = c;
	link.ratio = ratio;
	link.most = most;
	link.engaged = engaged;
	/* shafts have a loss of a hundredth or two at their teeth */
	link.efficiency = kind == LRG_DRIVE_LINK_DIFFERENTIAL ? 0.97 : 1.0;
	return lrg_drive_train_add_link (self->train, &link, NULL);
}

/* The clutch between two sides of a differential, or 0 when it is an open one. */
static guint
add_lock (LrgMotorVehicle       *self,
          const LrgMotorSharing *sharing,
          guint                  one,
          guint                  other)
{
	if (sharing->kind == LRG_MOTOR_SPLIT_OPEN)
		return 0;
	return add_link (self, LRG_DRIVE_LINK_CLUTCH, one, other, 0, 1.0, sharing->kind == LRG_MOTOR_SPLIT_LOCKED ? 0.0 : sharing->most, 1.0);
}

/* Shafts from @from to the driven axles @first up to @last: they are halved until one is
 * left, so three axles are the first against the other two, and four are two and two. */
static void
join_axles (LrgMotorVehicle *self,
            const guint     *driven,
            guint            n,
            guint            from)
{
	const gdouble inertia = self->spec.shaft_inertia > 0.0 ? self->spec.shaft_inertia : 0.02;
	const guint   half = n / 2;
	guint         front, rear;

	if (n == 1)
	{
		Axle                   *axle = &self->axles[driven[0]];
		const LrgMotorAxleSpec *spec = &self->spec.axles[driven[0]];

		axle->pinion = from;
		(void) add_link (self, LRG_DRIVE_LINK_DIFFERENTIAL, from, axle->wheels[0].shaft, axle->wheels[1].shaft, 1.0 / spec->ratio, 0.0, 1.0);
		axle->lock = add_lock (self, &spec->sharing, axle->wheels[0].shaft, axle->wheels[1].shaft);
		axle->locked = spec->sharing.kind == LRG_MOTOR_SPLIT_LOCKED;
		return;
	}
	front = add_shaft (self, inertia);
	self->lengthwise[self->n_lengthwise++] = front;
	if (self->spec.centre.kind == LRG_MOTOR_SPLIT_COUPLING)
	{
		rear = from;
		self->joints[self->n_joints] = add_link (self, LRG_DRIVE_LINK_CLUTCH, from, front, 0, 1.0, self->spec.centre.most, 0.0);
	}
	else
	{
		rear = add_shaft (self, inertia);
		self->lengthwise[self->n_lengthwise++] = rear;
		(void) add_link (self, LRG_DRIVE_LINK_DIFFERENTIAL, from, front, rear, 1.0, 0.0, 1.0);
		self->joints[self->n_joints] = add_lock (self, &self->spec.centre, front, rear);
	}
	self->joint_ends[self->n_joints][0] = front;
	self->joint_ends[self->n_joints][1] = rear;
	self->n_joints++;
	join_axles (self, driven, half, front);
	join_axles (self, driven + half, n - half, rear);
}

static gdouble
find_wheel_inertia (const LrgMotorAxleSpec *axle)
{
	const gdouble rim = axle->tire.rim_radius;
	const gdouble tires = axle->twin > 0.0 ? 2.0 : 1.0;

	/* a rim of 16 inch by 205 mm has about 8.5 kg, most of it far out; a guess for others */
	return tires * axle->tire.inertia + (axle->wheel_inertia > 0.0 ? axle->wheel_inertia : tires * 1000.0 * rim * rim * axle->tire.width * 0.8 * rim * rim + 0.05);
}

static void
build_train (LrgMotorVehicle *self)
{
	LrgDriveLink links[2];
	guint        driven[LRG_MOTOR_VEHICLE_AXLES];
	guint        i, k, n = 0, goes_on;

	self->train = lrg_drive_train_new ();
	self->aids = lrg_drive_aids_new ();
	self->crank = add_shaft (self, self->spec.power == LRG_MOTOR_POWER_ELECTRIC ? self->spec.motor.inertia : self->spec.engine.inertia);
	self->input = add_shaft (self, self->spec.power == LRG_MOTOR_POWER_HYBRID ? 0.01 + self->spec.motor.inertia : 0.01);
	self->output = add_shaft (self, self->spec.shaft_inertia > 0.0 ? self->spec.shaft_inertia : 0.02);
	self->lengthwise[0] = self->crank;
	self->lengthwise[1] = self->input;
	self->lengthwise[2] = self->output;
	self->n_lengthwise = 3;
	lrg_gearbox_spec_get_links (&self->spec.gearbox, self->crank, self->input, self->output, &links[0], &links[1]);
	self->clutch = lrg_drive_train_add_link (self->train, &links[0], NULL);
	self->gear = lrg_drive_train_add_link (self->train, &links[1], NULL);
	self->pawl = add_link (self, LRG_DRIVE_LINK_CLUTCH, self->output, LRG_DRIVE_TRAIN_HOUSING, 0, 1.0, 0.0, 0.0);
	goes_on = self->output;
	if (self->spec.low_ratio > 1.0)
	{
		goes_on = add_shaft (self, self->spec.shaft_inertia > 0.0 ? self->spec.shaft_inertia : 0.02);
		self->lengthwise[self->n_lengthwise++] = goes_on;
		self->range = add_link (self, LRG_DRIVE_LINK_GEAR, self->output, goes_on, 0, 1.0, 0.0, 1.0);
	}
	for (i = 0; i < self->n_axles; i++)
	{
		const LrgMotorAxleSpec *spec = &self->spec.axles[i];

		for (k = 0; k < SIDES; k++)
		{
			Wheel *wheel = &self->axles[i].wheels[k];

			wheel->inertia = find_wheel_inertia (spec);
			wheel->shaft = add_shaft (self, wheel->inertia);
			wheel->holds = spec->brake + spec->hand_brake;
			if (wheel->holds > 0.0)
				wheel->brake = add_link (self, LRG_DRIVE_LINK_CLUTCH, wheel->shaft, LRG_DRIVE_TRAIN_HOUSING, 0, 1.0, wheel->holds, 0.0);
		}
		if (spec->driven)
			driven[n++] = i;
	}
	if (n > 0)
		join_axles (self, driven, n, goes_on);
}

/* =================================================================== * Object
 * ========================================================================== */

static void
lrg_motor_vehicle_dispose (GObject *object)
{
	LrgMotorVehicle *self = LRG_MOTOR_VEHICLE (object);
	guint            i, k;

	lrg_motor_vehicle_detach (self);
	lrg_motor_vehicle_set_ground_func (self, NULL, NULL, NULL);
	for (i = 0; i < LRG_MOTOR_VEHICLE_AXLES; i++)
	{
		g_clear_object (&self->axles[i].suspension);
		for (k = 0; k < SIDES; k++)
			g_clear_object (&self->axles[i].wheels[k].tire);
	}
	g_clear_object (&self->engine);
	g_clear_object (&self->gearbox);
	g_clear_object (&self->train);
	g_clear_object (&self->aids);
	G_OBJECT_CLASS (lrg_motor_vehicle_parent_class)->dispose (object);
}

static void
lrg_motor_vehicle_class_init (LrgMotorVehicleClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_motor_vehicle_dispose;
}

static void
lrg_motor_vehicle_init (LrgMotorVehicle *self)
{
	self->starter_strength = self->clutch_strength = 1.0;
	self->body = G_MAXUINT;
	self->along = FEELERS_ALONG;
	self->across = 1;
	self->layers = 0xffffffffu;
	self->controls.ignition = TRUE;
}

LrgMotorVehicle *
lrg_motor_vehicle_new (const LrgMotorVehicleSpec  *spec,
                       GError                    **error)
{
	g_autoptr(LrgMotorVehicle) self = NULL;
	gdouble                    still = 0.0;
	guint                      i, k, n_still = 0;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_motor_vehicle_spec_check (spec, error))
		return NULL;
	self = g_object_new (LRG_TYPE_MOTOR_VEHICLE, NULL);
	self->spec = *spec;
	self->n_axles = spec->n_axles;
	self->fuel = spec->tank;
	self->charge = has_motor (spec) ? 1.0 : 0.0;
	self->centre_locked = spec->centre.kind == LRG_MOTOR_SPLIT_LOCKED;
	self->engine = lrg_combustion_new (&spec->engine, error);
	if (self->engine == NULL)
		return NULL;
	self->gearbox = lrg_gearbox_new (&spec->gearbox, error);
	if (self->gearbox == NULL)
		return NULL;
	for (i = 0; i < self->n_axles; i++)
	{
		LrgMotorAxleSpec *with = &self->spec.axles[i];
		Axle             *axle = &self->axles[i];

		axle->twins = with->twin > 0.0 ? 2.0 : 1.0;
		axle->lining = 1.0;
		axle->mass = with->suspension.wheel_mass;
		axle->suspension = lrg_suspension_new (&with->suspension, error);
		if (axle->suspension == NULL)
			return NULL;
		for (k = 0; k < SIDES; k++)
		{
			axle->wheels[k].share = 1.0;
			axle->wheels[k].tire = lrg_tire_new (&with->tire, error);
			if (axle->wheels[k].tire == NULL)
				return NULL;
			if (with->pressure > 0.0)
				(void) lrg_tire_set_pressure (axle->wheels[k].tire, with->pressure);
		}
		if (with->height <= 0.0)
			with->height = lrg_tire_get_radius (axle->wheels[0].tire) -
			               lrg_tire_get_deflection (axle->wheels[0].tire, (with->suspension.load + axle->mass * 9.80665) / axle->twins);
		if (with->steer == 0.0)
		{
			still += with->along;
			n_still++;
		}
	}
	if (n_still > 0)
		self->turns_about = still / n_still;
	else
		for (i = 0; i < self->n_axles; i++)
			self->turns_about += self->spec.axles[i].along / self->n_axles;
	build_train (self);
	lrg_motor_vehicle_settle (self);
	return g_steal_pointer (&self);
}

void
lrg_motor_vehicle_get_spec (LrgMotorVehicle     *self,
                            LrgMotorVehicleSpec *out)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

/* =================================================================== * Ground
 * ========================================================================== */

/* What one ray found, as the wheel feels it: how deep the tire is in it, and which way
 * it is pushed.  Ground that goes on flat under the hub is a plane; an edge is a point. */
static gdouble
feel_hit (const LrgRayHit *hit,
          const gdouble   *hub,
          gdouble          radius,
          gdouble         *way,
          gboolean        *face)
{
	const gdouble normal[3] = { hit->normal[0], hit->normal[1], hit->normal[2] };
	gdouble       from[3], aside[3], far;

	from[0] = hub[0] - hit->point[0];
	from[1] = hub[1] - hit->point[1];
	from[2] = hub[2] - hit->point[2];
	far = dot (from, normal);
	aside[0] = from[0] - far * normal[0];
	aside[1] = from[1] - far * normal[1];
	aside[2] = from[2] - far * normal[2];
	*face = dot (aside, aside) <= 0.0625 * radius * radius;
	if (*face)
	{
		memcpy (way, normal, sizeof normal);
		return radius - far;
	}
	far = sqrt (dot (from, from));
	if (!make_unit (from))
		memcpy (from, normal, sizeof normal);
	memcpy (way, from, sizeof from);
	return radius - far;
}

/* Feels the ground under a wheel: rays along the body's down at places along the tire and
 * over its width.  Each line over the width gives how deep it is; the wheel stands on
 * their mean. */
typedef struct
{
	LrgTire *tire;
	gdouble  twins;
} Pair;

/* One or two tires for the ground, as one that is as wide as both */
static void
give_way (gdouble   deflection,
          gdouble  *load,
          gdouble  *length,
          gdouble  *width,
          gpointer  user_data)
{
	const Pair *pair = user_data;

	*load = lrg_tire_get_load (pair->tire, deflection, 0.0);
	lrg_tire_get_footprint (pair->tire, *load, length, width, NULL);
	*load *= pair->twins;
	*width *= pair->twins;
}

/* Puts a wheel into soil: where tire and ground bear each other is the plane that it stands
 * on for this step. */
static void
feel_soil (Wheel         *wheel,
           const gdouble *hub,
           const gdouble *ahead,
           gdouble        radius,
           gdouble        twins)
{
	Under        *under = &wheel->under;
	const gdouble size = sqrt (ahead[0] * ahead[0] + ahead[2] * ahead[2]);
	Pair          pair = { wheel->tire, twins };

	if (!(size > 0.2))
		return;
	memcpy (under->in.hub, hub, sizeof under->in.hub);
	under->in.ahead[0] = ahead[0] / size;
	under->in.ahead[1] = ahead[2] / size;
	under->in.radius = radius;
	under->in.lug = lrg_tire_get_tread_depth (wheel->tire);
	under->in.way = wheel->track.on ? (hub[0] - wheel->track.x) * under->in.ahead[0] + (hub[2] - wheel->track.z) * under->in.ahead[1] : 0.0;
	if (!lrg_ground_feel_wheel (under->what.soil, &under->in, give_way, &pair, &under->stands))
		under->stands.load = 0.0;
	/* also in the air: it may come down in this step */
	memcpy (under->normal, under->stands.normal, sizeof under->normal);
	memcpy (under->point, hub, sizeof under->point);
	add (under->point, under->normal, under->stands.deflection - radius);
}

static void
feel_ground (LrgMotorVehicle *self,
             const Body      *body,
             const gdouble   *hub,
             const gdouble   *ahead,
             const gdouble   *aside,
             gdouble          radius,
             gdouble          width,
             gdouble          reach,
             gdouble          twins,
             Wheel           *wheel)
{
	static const gdouble places[FEELERS_ALONG] = { 0.0, 0.7, -0.7, 0.35, -0.35 };
	Under               *under = &wheel->under;
	const gdouble       *up = body->axes[1];
	gfloat               down[3];
	gdouble              deep = 0.0, all[3] = { 0.0, 0.0, 0.0 }, weight = 0.0, best = -G_MAXDOUBLE;
	gdouble              nearest[3] = { 0.0, 1.0, 0.0 };
	LrgRayHit            at = { 0 };
	guint                i, k, m;

	under->near = FALSE;
	under->stands.load = 0.0;
	under->what.soil = NULL;
	under->body = G_MAXUINT;
	memset (under->push, 0, sizeof under->push);
	for (k = 0; k < 3; k++)
		down[k] = (gfloat) -up[k];
	for (i = 0; i < self->across; i++)
	{
		const gdouble over = self->across == 1 ? 0.0 : (i == 0 ? -0.3 : 0.3) * width;
		gdouble       line = -G_MAXDOUBLE, flat = -G_MAXDOUBLE;
		gdouble       ways[FEELERS_ALONG][3], depths[FEELERS_ALONG], points[FEELERS_ALONG][3];
		gboolean      faces[FEELERS_ALONG];
		guint         flattest = 0;

		for (k = 0; k < self->along; k++)
		{
			gdouble   start[3], way[3], in;
			gfloat    from[3];
			LrgRayHit hit;

			depths[k] = 0.0;
			memcpy (start, hub, sizeof start);
			add (start, ahead, places[k] * radius);
			add (start, aside, over);
			add (start, up, 0.8 * radius);
			for (m = 0; m < 3; m++)
				from[m] = (gfloat) start[m];
			if (!lrg_dynamics_world_raycast (self->world, from, down, (gfloat) (1.8 * radius + reach), self->layers, self->body, &hit))
				continue;
			/* that place is within a wall */
			if (!(hit.fraction > 0.0f))
				continue;
			in = feel_hit (&hit, hub, radius, way, &faces[k]);
			/* the side of a wall is no ground */
			if (!isfinite (in) || dot (way, up) < 0.05)
				continue;
			line = MAX (line, in);
			if (in > best)
			{
				best = in;
				at = hit;
				memcpy (nearest, way, sizeof way);
			}
			depths[k] = in;
			memcpy (ways[k], way, sizeof way);
			for (m = 0; m < 3; m++)
				points[k][m] = hit.point[m];
			if (faces[k] && in > flat)
			{
				flat = in;
				flattest = k;
			}
		}
		for (k = 0; k < self->along; k++)
		{
			gdouble counts = depths[k];

			if (!(depths[k] > 0.0))
				continue;
			/* what looks like an edge may be more of the face under the hub: it counts by as
			 * much as it stands out of that, or a car that nods would stand on a slope */
			if (!faces[k] && flat > -radius)
			{
				gdouble from[3];

				memcpy (from, hub, sizeof from);
				add (from, points[k], -1.0);
				add (from, ways[flattest], radius - flat - dot (from, ways[flattest]));
				counts -= MAX (radius - sqrt (dot (from, from)), 0.0);
				if (!(counts > 0.0))
					continue;
			}
			add (all, ways[k], depths[k] * counts);
			weight += depths[k] * counts;
		}
		deep += line > -radius ? line : -radius;
	}
	if (!(best > -radius))
		return;
	deep /= self->across;
	/* over a gap with one side, it stands with half of itself */
	if (weight <= 0.0 || !make_unit (all))
		memcpy (all, nearest, sizeof all);
	under->near = TRUE;
	under->body = at.body;
	under->material = at.material;
	memcpy (under->normal, all, sizeof all);
	memcpy (under->point, hub, sizeof under->point);
	add (under->point, all, deep - radius);

	/* what it stands on may move: a ferry, a trailer, another car */
	memset (under->moves, 0, sizeof under->moves);
	{
		LrgSolverBody other;

		if (at.body != G_MAXUINT && lrg_dynamics_world_get_solver_body (self->world, at.body, &other, NULL))
		{
			gdouble arm[3], turns[3];

			for (m = 0; m < 3; m++)
			{
				arm[m] = under->point[m] - other.position[m];
				turns[m] = other.angular_velocity[m];
			}
			cross (turns, arm, under->moves);
			for (m = 0; m < 3; m++)
				under->moves[m] += other.linear_velocity[m];
		}
	}
	under->what.friction = 1.0;
	under->what.slide_friction = 0.0;
	under->what.wetness = 0.0;
	under->what.water = 0.0;
	under->what.firm = 0.0;
	under->what.soil = NULL;
	if (self->ground != NULL)
		self->ground (self, &at, &under->what, self->ground_data);
	under->what.friction = tame (under->what.friction, 0.0, 10.0);
	under->what.slide_friction = tame (under->what.slide_friction, 0.0, 1.0);
	under->what.wetness = tame (under->what.wetness, 0.0, 1.0);
	under->what.water = tame (under->what.water, 0.0, 10.0);
	under->what.firm = tame (under->what.firm, 0.0, 1.0);
	if (LRG_IS_GROUND (under->what.soil))
		feel_soil (wheel, hub, ahead, radius, twins);
	else
		under->what.soil = NULL;
}

/* =================================================================== * The underside of an axle
 * ========================================================================== */

/* where the middle of an axle is, from the balance point; that of an independent one is
 * bolted to the body */
static void
find_housing (LrgMotorVehicle *self,
              const Body      *body,
              guint            i,
              gdouble         *arm)
{
	const LrgMotorAxleSpec *spec = &self->spec.axles[i];
	const Axle             *axle = &self->axles[i];
	const gboolean          solid = spec->suspension.kind == LRG_SUSPENSION_KIND_SOLID;

	find_arm (body, spec->along, spec->height + (solid ? 0.5 * (axle->did.height[0] + axle->did.height[1]) : 0.0), 0.0, arm);
}

static void
feel_housing (LrgMotorVehicle *self,
              const Body      *body,
              guint            i,
              gdouble          dt)
{
	Housing       *housing = &self->axles[i].housing;
	const gdouble  radius = self->spec.axles[i].housing;
	LrgMotorGround what;
	LrgSolverBody  other;
	LrgRayHit      hit;
	gdouble        arm[3];
	gfloat         from[3], down[3];
	guint          m;

	housing->near = housing->in_soil = FALSE;
	memset (housing->push, 0, sizeof housing->push);
	memset (housing->moves, 0, sizeof housing->moves);
	find_housing (self, body, i, arm);
	for (m = 0; m < 3; m++)
	{
		from[m] = (gfloat) (body->place[m] + arm[m] + body->axes[1][m] * radius);
		down[m] = (gfloat) -body->axes[1][m];
	}
	if (!lrg_dynamics_world_raycast (self->world, from, down, (gfloat) (2.0 * radius + 0.05 + dt * sqrt (dot (body->speed, body->speed))), self->layers, self->body, &hit) ||
	    !(hit.fraction > 0.0f))
		return;
	housing->near = TRUE;
	housing->body = hit.body;
	for (m = 0; m < 3; m++)
	{
		housing->point[m] = hit.point[m];
		housing->normal[m] = hit.normal[m];
	}
	if (hit.body != G_MAXUINT && lrg_dynamics_world_get_solver_body (self->world, hit.body, &other, NULL))
	{
		gdouble turns[3];

		for (m = 0; m < 3; m++)
		{
			arm[m] = housing->point[m] - other.position[m];
			turns[m] = other.angular_velocity[m];
		}
		cross (turns, arm, housing->moves);
		for (m = 0; m < 3; m++)
			housing->moves[m] += other.linear_velocity[m];
	}
	if (self->ground == NULL)
		return;
	memset (&what, 0, sizeof what);
	what.friction = 1.0;
	self->ground (self, &hit, &what, self->ground_data);
	if (LRG_IS_GROUND (what.soil))
	{
		guint soil = 0, k;

		/* that of its wheels: nothing but a wheel is told which lies where */
		for (k = 0; k < SIDES; k++)
			if (self->axles[i].wheels[k].under.stands.load > 0.0)
				soil = self->axles[i].wheels[k].under.stands.soil;
		housing->in_soil = lrg_ground_get_soil (what.soil, soil, &housing->soil);
	}
}

/* It is a ball as thick as the housing.  Rock holds it like a stiff spring; soil gives until
 * as much of the ball is in it as it takes to bear the load, after Bekker as under a tire
 * (docs/modules/ground), and then has to be ploughed. */
static void
step_housing (LrgMotorVehicle *self,
              Body            *body,
              guint            i,
              gdouble          seconds)
{
	Axle          *axle = &self->axles[i];
	Housing       *housing = &axle->housing;
	const gdouble  radius = self->spec.axles[i].housing;
	const gboolean solid = self->spec.axles[i].suspension.kind == LRG_SUSPENSION_KIND_SOLID;
	gdouble        arm[3], goes[3], from[3], force[3] = { 0.0, 0.0, 0.0 }, ahead[3], aside[3], deep, sinks, load, most, rubs, size;
	guint          k, m;

	housing->load = 0.0;
	if (!housing->near)
		return;
	find_housing (self, body, i, arm);
	for (m = 0; m < 3; m++)
		from[m] = body->place[m] + arm[m] - housing->point[m];
	deep = radius - dot (from, housing->normal);
	if (!(deep > 0.0) || deep > 3.0 * radius)
	{
		housing->leans[0] = housing->leans[1] = 0.0;
		return;
	}
	find_speed (body, arm, goes);
	if (solid)
		add (goes, body->axes[1], 0.5 * (axle->did.speed[0] + axle->did.speed[1]));
	add (goes, housing->moves, -1.0);
	sinks = -dot (goes, housing->normal);
	load = MAX (HOUSING_HARD * deep + HOUSING_SWALLOWS * sinks, 0.0);
	rubs = HOUSING_ROCK;
	if (housing->in_soil)
	{
		const gdouble in = MIN (deep, radius);
		/* Pa of a plate as wide as the ball, on the circle that it cuts out of the ground */
		const gdouble bears = (housing->soil.k_c / (2.0 * radius) + housing->soil.k_phi) * lrg_det_pow (in, housing->soil.n);

		most = bears * G_PI * in * (2.0 * radius - in);
		/* it does not spring back out of soil */
		load = MIN (load, sinks > -0.02 ? most : most * MAX (1.0 + (sinks + 0.02) / 0.1, 0.0));
		rubs = HOUSING_SOIL;
	}
	housing->load = load;
	if (!(load > 0.0))
		return;

	cross (housing->normal, body->axes[2], ahead);
	if (!make_unit (ahead))
		return;
	cross (ahead, housing->normal, aside);
	housing->leans[0] += seconds * dot (goes, ahead);
	housing->leans[1] += seconds * dot (goes, aside);
	size = sqrt (housing->leans[0] * housing->leans[0] + housing->leans[1] * housing->leans[1]);
	if (size > HOUSING_LEAN)
	{
		housing->leans[0] *= HOUSING_LEAN / size;
		housing->leans[1] *= HOUSING_LEAN / size;
	}
	add (force, housing->normal, load);
	{
		/* at rest it only holds; the part by speed damps, and together they are not more */
		gdouble holds[2];

		holds[0] = housing->leans[0] / HOUSING_LEAN + SOIL_STILL * dot (goes, ahead);
		holds[1] = housing->leans[1] / HOUSING_LEAN + SOIL_STILL * dot (goes, aside);
		size = MAX (sqrt (holds[0] * holds[0] + holds[1] * holds[1]), 1.0);
		add (force, ahead, -rubs * load * holds[0] / size);
		add (force, aside, -rubs * load * holds[1] / size);
	}
	add (housing->push, force, -seconds);
	if (!solid)
	{
		push_body (body, arm, force);
		return;
	}
	/* an axle that is lifted in its middle lifts both wheels, and its springs the body */
	for (k = 0; k < SIDES; k++)
	{
		axle->wheels[k].push += 0.5 * dot (force, body->axes[1]);
		axle->wheels[k].flat[0] += 0.5 * dot (force, body->axes[0]);
		axle->wheels[k].flat[1] += 0.5 * dot (force, body->axes[2]);
	}
}

/* =================================================================== * Steering
 * ========================================================================== */

/* Where each wheel points.  With @ackermann all of them turn about one point, on the line
 * through the axles that do not steer. */
static void
steer_wheels (LrgMotorVehicle *self)
{
	guint i, k;

	for (i = 0; i < self->n_axles; i++)
	{
		const LrgMotorAxleSpec *spec = &self->spec.axles[i];
		const gdouble           angle = self->steer * spec->steer;
		const gdouble           far = spec->along - self->turns_about;
		const gdouble           rise = lrg_det_tan (angle);

		for (k = 0; k < SIDES; k++)
		{
			Wheel        *wheel = &self->axles[i].wheels[k];
			const gdouble right = (k == 0 ? -0.5 : 0.5) * spec->suspension.track;
			const gdouble to = far - right * rise;

			wheel->angle = angle;
			/* a point it turns about that is under itself would turn it round */
			if (angle != 0.0 && self->spec.ackermann > 0.0 && far * to > 0.04 * far * far)
				wheel->angle += self->spec.ackermann * (lrg_det_atan (far * rise / to) - angle);
		}
	}
}

/* =================================================================== * Step
 * ========================================================================== */

/* the directions of a wheel */
typedef struct
{
	gdouble axis[3];      /* to the right, as it leans and points */
	gdouble hub[3];       /* in the world */
	gdouble arm[3];       /* from the balance point */
} Place;

static void
find_place (LrgMotorVehicle *self,
            const Body      *body,
            guint            i,
            guint            side,
            Place           *place)
{
	const LrgMotorAxleSpec *spec = &self->spec.axles[i];
	const Axle             *axle = &self->axles[i];
	const gdouble           sign = side == 0 ? -1.0 : 1.0;
	/* both count to the middle: that is to the right of the left wheel */
	const gdouble          *bent = axle->wheels[side].bent;
	const gdouble           points = axle->wheels[side].angle - sign * (axle->did.toe[side] + bent[4]);
	const gdouble           leans = sign * (axle->did.camber[side] + bent[3]);
	guint                   k;

	find_arm (body, spec->along + bent[0], spec->height + axle->did.height[side] + bent[1], sign * 0.5 * spec->suspension.track + bent[2], place->arm);
	for (k = 0; k < 3; k++)
		place->hub[k] = body->place[k] + place->arm[k];
	/* right, turned to where it points, and down as its top leans to the right */
	memset (place->axis, 0, sizeof place->axis);
	add (place->axis, body->axes[2], lrg_det_cos (points));
	add (place->axis, body->axes[0], -lrg_det_sin (points));
	add (place->axis, body->axes[1], -leans);
	(void) make_unit (place->axis);
}

/* The forces of the ground on one wheel. */
static void
step_tire (LrgMotorVehicle *self,
           const Body      *body,
           guint            i,
           guint            side,
           const Place     *place,
           gdouble          spin,
           gdouble          seconds,
           gdouble         *force)
{
	Axle         *axle = &self->axles[i];
	Wheel        *wheel = &axle->wheels[side];
	Under        *under = &wheel->under;
	const gdouble radius = lrg_tire_get_radius (wheel->tire);
	LrgTireInput  in;
	gdouble       ahead[3] = { 0.0 }, aside[3] = { 0.0 }, goes[3] = { 0.0 }, from[3], load = 0.0;

	force[0] = force[1] = force[2] = 0.0;
	lrg_tire_input_init (&in);
	in.spin = spin;
	if (under->near)
	{
		find_speed (body, place->arm, goes);
		add (goes, body->axes[1], axle->did.speed[side]);
		add (goes, under->moves, -1.0);
		memcpy (from, place->hub, sizeof from);
		add (from, under->point, -1.0);
		load = lrg_tire_get_load (wheel->tire, radius - dot (from, under->normal), -dot (goes, under->normal));

		cross (under->normal, place->axis, ahead);
		if (!make_unit (ahead))
			load = 0.0;
	}
	in.load = load;
	wheel->ahead = 0.0;
	if (load > 0.0)
	{
		cross (ahead, under->normal, aside);
		in.vx = wheel->ahead = dot (goes, ahead);
		in.vy = dot (goes, aside);
		in.camber = -dot (place->axis, under->normal);
		in.friction = under->what.friction;
		in.slide_friction = under->what.slide_friction;
		in.wetness = under->what.wetness;
		in.water = under->what.water;
		if (under->stands.load > 0.0 && under->stands.give > 0.0)
		{
			in.friction = MIN (under->stands.shear, 10.0);
			in.ground_give = under->stands.give;
			in.ground_length = under->stands.length;
		}
	}
	(void) lrg_tire_step (wheel->tire, &in, seconds, &wheel->did);
	wheel->now.load = load * axle->twins;
	wheel->now.on_ground = load > 0.0;
	if (load <= 0.0)
		return;
	add (force, under->normal, load * axle->twins);
	add (force, ahead, wheel->did.fx * axle->twins);
	add (force, aside, wheel->did.fy * axle->twins);
	if (under->stands.load > 0.0)
	{
		/* What it presses the ground with costs way.  It pushes against the hub and turns
		 * no wheel; at rest it only holds. */
		const gdouble leans = CLAMP (wheel->leans + seconds * in.vx, -SOIL_LEAN, SOIL_LEAN);
		const gdouble holds = CLAMP (leans / SOIL_LEAN + SOIL_STILL * in.vx, -1.0, 1.0);

		add (force, ahead, -holds * wheel->track.drag);
		wheel->leans = leans;
		wheel->slid[0] += seconds * (in.vx - spin * wheel->did.effective_radius);
		wheel->slid[1] += seconds * in.vy;
	}
}

/* What the aids make of pedals and wheel. */
static void
ask_aids (LrgMotorVehicle *self,
          const Body      *body,
          const gdouble   *spins,
          gdouble          seconds)
{
	LrgDriveAidsInput in;
	guint             i, k;

	memset (&in, 0, sizeof in);
	in.throttle = self->controls.throttle;
	in.brake = self->controls.brake;
	in.steer = self->controls.steer;
	in.speed = dot (body->speed, body->axes[0]);
	in.aside = dot (body->speed, body->axes[2]);
	in.turns = -dot (body->spin, body->axes[1]);
	in.pull = dot (body->faster, body->axes[2]);
	in.rpm = self->turns * 60.0 / (2.0 * G_PI);
	in.wheelbase = self->spec.axles[0].along - self->turns_about;
	in.n_wheels = 2 * self->n_axles;
	for (i = 0; i < self->n_axles; i++)
	{
		in.most_steer = MAX (in.most_steer, self->spec.axles[i].steer);
		for (k = 0; k < SIDES; k++)
		{
			const Wheel *wheel = &self->axles[i].wheels[k];

			in.wheels[2 * i + k].on_ground = wheel->now.on_ground;
			in.wheels[2 * i + k].driven = self->axles[i].pinion != 0;
			in.wheels[2 * i + k].over_ground = wheel->ahead;
			in.wheels[2 * i + k].rolls = spins[2 * i + k] * lrg_tire_get_radius (wheel->tire);
		}
	}
	lrg_drive_aids_step (self->aids, &in, seconds, &self->aided);
	self->helped = self->aided.steer - self->controls.steer;
}

/* What the battery gives or takes. */
static void
use_battery (LrgMotorVehicle         *self,
             const LrgTractionOutput *did,
             gdouble                  seconds)
{
	self->motor_pulls = did->torque;
	self->motor_takes = did->battery_power;
	if (self->uses_fuel)
		self->charge = lrg_traction_spec_use (&self->spec.motor, self->charge, did->battery_power, seconds);
}

/* How much of the pedal its electric motor does: N m it is to brake with; and of the
 * brakes of the driven wheels the share that is left for them.  Nothing of it while an
 * aid works a brake: that has to have it for itself. */
static gdouble
share_brakes (LrgMotorVehicle *self,
              gdouble          speed,
              gdouble         *left)
{
	const LrgTractionSpec *motor = &self->spec.motor;
	gdouble                asked = 0.0, ratio = 0.0, most;
	guint                  i;

	*left = 1.0;
	if (!has_motor (&self->spec) || !(self->controls.brake > 0.0) || self->gearbox_did.gears < 1.0 || !self->controls.ignition)
		return 0.0;
	for (i = 0; i < 2 * self->n_axles; i++)
		if (self->aided.share[i] < 1.0 || self->aided.more[i] > 0.0)
			return 0.0;
	for (i = 0; i < self->n_axles; i++)
	{
		if (self->axles[i].pinion == 0)
			continue;
		ratio = fabs (self->gearbox_did.ratio) * (self->low ? self->spec.low_ratio : 1.0) * self->spec.axles[i].ratio;
		asked += self->controls.brake * self->spec.axles[i].brake * self->axles[i].lining * (self->axles[i].wheels[0].share + self->axles[i].wheels[1].share);
	}
	if (!(asked > 0.0 && ratio > 0.0))
		return 0.0;
	/* as the law of the motor has it, so that both together are what the pedal says */
	most = motor->recover * lrg_traction_spec_get_torque (motor, speed * 60.0 / (2.0 * G_PI));
	{
		LrgTractionInput  in;
		LrgTractionOutput all, coasts;

		memset (&in, 0, sizeof in);
		in.on = TRUE;
		in.speed = speed;
		in.ahead = speed >= 0.0;
		in.throttle = self->controls.throttle;
		in.charge = self->charge;
		lrg_traction_spec_work (motor, &in, &coasts);
		in.brake = MIN (most, asked / ratio);
		lrg_traction_spec_work (motor, &in, &all);
		*left = CLAMP (1.0 - (all.friction - coasts.friction) * ratio / asked, 0.0, 1.0);
		return in.brake;
	}
}

/* An electric motor in the place of the engine. */
static void
run_motor (LrgMotorVehicle *self,
           gdouble          speed,
           gdouble          brake,
           gdouble          seconds)
{
	LrgTractionInput  in;
	LrgTractionOutput did;
	LrgDriveShaft     shaft;

	memset (&in, 0, sizeof in);
	/* out of gear it only turns along */
	in.on = self->controls.ignition && (self->gearbox_did.gears > 0.0 || self->gearbox_did.gear != 0);
	in.speed = speed;
	in.ahead = !self->gearbox_did.backwards;
	in.throttle = self->gearbox_did.throttle * (1.0 - CLAMP (self->aided.cut, 0.0, 1.0));
	in.brake = brake;
	in.charge = self->charge;
	/* one that aids hold back does not brake for that */
	if (self->gearbox_did.throttle > in.throttle)
		in.throttle = MAX (in.throttle, 0.05 * MIN (self->gearbox_did.throttle / 0.05, 1.0));
	lrg_traction_spec_work (&self->spec.motor, &in, &did);
	use_battery (self, &did, seconds);
	if (self->battery_load > 0.0 && self->uses_fuel)
		self->charge = lrg_traction_spec_use (&self->spec.motor, self->charge, self->battery_load, seconds);
	(void) lrg_drive_train_get_shaft (self->train, self->crank, &shaft);
	shaft.friction = 0.0;
	(void) lrg_drive_train_set_shaft (self->train, self->crank, &shaft);
	(void) lrg_traction_output_feed (&did, self->train, self->crank);
	self->turns = fabs (speed);
	self->pulls = did.torque;
}

/* The motor of a hybrid, on the shaft into the gearbox.  It helps with what the pedal
 * asks while its battery is above a third, and below a half it lets the engine fill it
 * when that has little to do.  Both are guesses. */
static void
help_engine (LrgMotorVehicle *self,
             gdouble          speed,
             gdouble          brake,
             gdouble          seconds)
{
	const gdouble     pedal = self->gearbox_did.throttle * (1.0 - CLAMP (MAX (self->aided.cut, self->gearbox_did.cut), 0.0, 1.0));
	LrgTractionInput  in;
	LrgTractionOutput did;

	memset (&in, 0, sizeof in);
	in.on = self->controls.ignition && self->gearbox_did.gears >= 1.0;
	in.speed = speed;
	in.ahead = TRUE;
	in.throttle = pedal * CLAMP ((self->charge - 0.3) / 0.1, 0.0, 1.0);
	in.brake = brake;
	in.charge = self->charge;
	/* a pedal that is down is no coasting, though the battery is too low to help */
	if (self->gearbox_did.throttle > 0.0)
		in.throttle = MAX (in.throttle, 0.05 * MIN (self->gearbox_did.throttle / 0.05, 1.0));
	if (self->uses_fuel && self->engine_did.running && self->gearbox_did.throttle > 0.05 && self->gearbox_did.throttle < 0.7)
		in.brake += 0.2 * lrg_traction_spec_get_torque (&self->spec.motor, speed * 60.0 / (2.0 * G_PI)) * CLAMP ((0.5 - self->charge) / 0.1, 0.0, 1.0);
	lrg_traction_spec_work (&self->spec.motor, &in, &did);
	use_battery (self, &did, seconds);
	(void) lrg_traction_output_feed (&did, self->train, self->input);
}

/* Engine, gearbox, brakes and all shafts. */
/* The engine onto its shaft, with what its belts hold it back by. */
static void
feed_engine (LrgMotorVehicle *self)
{
	LrgCombustionOutput did = self->engine_did;
	guint               i;

	for (i = 0; i < LRG_MOTOR_ACCESSORY_LAST; i++)
		did.friction += self->accessories[i];
	(void) lrg_combustion_output_feed (&did, self->train, self->crank);
}

static void
step_train (LrgMotorVehicle *self,
            const gdouble   *spins,
            gdouble          seconds)
{
	LrgGearboxInput in;
	LrgDriveReading reading;
	LrgDriveShaft   shaft;
	gdouble         crank, recovers, left;
	guint           i, k;

	(void) lrg_drive_train_read (self->train, self->crank, &reading);
	crank = reading.speed;
	memset (&in, 0, sizeof in);
	in.crank_speed = crank;
	(void) lrg_drive_train_read (self->train, self->input, &reading);
	in.input_speed = reading.speed;
	(void) lrg_drive_train_read (self->train, self->output, &reading);
	in.output_speed = reading.speed;
	in.throttle = self->controls.throttle;
	in.brake = self->controls.brake;
	in.clutch = self->controls.clutch;
	lrg_gearbox_step (self->gearbox, &in, seconds, &self->gearbox_did);

	recovers = share_brakes (self, self->spec.power == LRG_MOTOR_POWER_HYBRID ? in.input_speed : crank, &left);
	if (self->spec.power == LRG_MOTOR_POWER_ELECTRIC)
		run_motor (self, crank, recovers, seconds);
	else
	{
		lrg_combustion_set_torque_cut (self->engine, MAX (self->gearbox_did.cut, self->aided.cut));
		lrg_combustion_step (self->engine, self->gearbox_did.throttle, crank, seconds, &self->engine_did);
		if (self->uses_fuel)
		{
			self->fuel -= self->engine_did.fuel_rate * seconds / (self->spec.engine.kind == LRG_COMBUSTION_KIND_DIESEL ? DIESEL : PETROL);
			if (self->fuel <= 0.0)
			{
				self->fuel = 0.0;
				lrg_combustion_set_fuel (self->engine, FALSE);
			}
		}
		feed_engine (self);
		self->turns = self->engine_did.speed;
		self->pulls = self->engine_did.torque;
	}
	(void) lrg_gearbox_output_feed (&self->gearbox_did, self->train, self->crank, self->clutch, self->input, self->gear);
	if (self->clutch_strength < 1.0)
		(void) lrg_drive_train_set_engaged (self->train, self->clutch, self->gearbox_did.clutch * self->clutch_strength);
	if (self->spec.power == LRG_MOTOR_POWER_HYBRID)
		help_engine (self, in.input_speed, recovers, seconds);
	/* a pawl falls into its wheel only when that hardly turns */
	(void) lrg_drive_train_set_engaged (self->train, self->pawl, self->gearbox_did.park && fabs (in.output_speed) < 15.0 ? 1.0 : 0.0);

	for (i = 0; i < self->n_axles; i++)
	{
		const LrgMotorAxleSpec *spec = &self->spec.axles[i];
		Axle                   *axle = &self->axles[i];

		for (k = 0; k < SIDES; k++)
		{
			Wheel *wheel = &axle->wheels[k];

			/* the ground turns it back the more, the faster it turns */
			(void) lrg_drive_train_get_shaft (self->train, wheel->shaft, &shaft);
			shaft.drag = wheel->did.spin_slope * axle->twins;
			shaft.torque = wheel->did.spin_torque * axle->twins + shaft.drag * spins[2 * i + k];
			(void) lrg_drive_train_set_shaft (self->train, wheel->shaft, &shaft);
			if (wheel->brake != 0)
			{
				const gdouble pedal = MIN (self->controls.brake + self->aided.more[2 * i + k], 1.0) * self->aided.share[2 * i + k];
				const gdouble asked = (pedal * wheel->share * spec->brake * (axle->pinion != 0 ? left : 1.0) + self->controls.hand_brake * spec->hand_brake) * axle->lining;

				(void) lrg_drive_train_set_engaged (self->train, wheel->brake, asked / wheel->holds);
				wheel->now.brake = asked;
			}
		}
		if (axle->lock != 0 && spec->sharing.kind == LRG_MOTOR_SPLIT_LIMITED && spec->sharing.most > 0.0)
		{
			(void) lrg_drive_train_read (self->train, axle->pinion, &reading);
			(void) lrg_drive_train_set_engaged (self->train, axle->lock,
			                                    MIN ((spec->sharing.preload + spec->sharing.bias * fabs (axle->twist) * spec->ratio) / spec->sharing.most, 1.0));
		}
	}
	for (i = 0; i < self->n_joints; i++)
	{
		const LrgMotorSharing *centre = &self->spec.centre;
		gdouble                front, rear, holds;

		if (self->joints[i] == 0 || centre->most <= 0.0 || centre->kind == LRG_MOTOR_SPLIT_LOCKED)
			continue;
		(void) lrg_drive_train_read (self->train, self->joint_ends[i][0], &reading);
		front = reading.speed;
		(void) lrg_drive_train_read (self->train, self->joint_ends[i][1], &reading);
		rear = reading.speed;
		if (centre->kind == LRG_MOTOR_SPLIT_COUPLING)
			/* closed ahead of slip by the pedal, and all the way by 5 rad/s of it; a guess */
			holds = 0.03 + 0.4 * self->controls.throttle + MAX (rear - front, 0.0) / 5.0;
		else
			holds = (centre->preload + centre->bias * fabs (self->pulls * self->gearbox_did.ratio)) / centre->most;
		(void) lrg_drive_train_set_engaged (self->train, self->joints[i], MIN (holds, 1.0));
	}
	(void) lrg_drive_train_step (self->train, seconds);

	/* what slipped: only looked at where something can */
	if (self->gearbox_did.clutch > 0.0 && self->spec.gearbox.kind != LRG_GEARBOX_KIND_SINGLE && lrg_drive_train_read (self->train, self->clutch, &reading))
		self->clutch_work += MAX (reading.heat, 0.0) * seconds;
	for (i = 0; i < self->n_axles; i++)
		for (k = 0; k < SIDES; k++)
		{
			const Wheel *wheel = &self->axles[i].wheels[k];

			if (wheel->brake != 0 && wheel->now.brake > 0.0 && lrg_drive_train_read (self->train, wheel->brake, &reading))
				self->axles[i].rubbed += MAX (reading.heat, 0.0) * seconds;
		}
}

/* One step of about 1/480 s. */
static void
step_inner (LrgMotorVehicle *self,
            Body            *body,
            gdouble          seconds)
{
	const gdouble *up = body->axes[1];
	const gdouble  falls = -dot (body->gravity, up);
	Place          places[LRG_MOTOR_VEHICLE_AXLES][SIDES];
	gdouble        spins[2 * LRG_MOTOR_VEHICLE_AXLES];
	gdouble        was[2 * LRG_MOTOR_VEHICLE_AXLES + 4];
	gdouble        heights[LRG_MOTOR_VEHICLE_AXLES][SIDES];
	gdouble        up_turns[3], lengthwise = 0.0;
	LrgDriveReading reading;
	guint          i, k, m;

	memset (body->force, 0, sizeof body->force);
	memset (body->torque, 0, sizeof body->torque);
	cross (body->spin, up, up_turns);

	/* tires on the ground as it is now */
	for (i = 0; i < self->n_axles; i++)
	{
		Axle *axle = &self->axles[i];

		for (k = 0; k < SIDES; k++)
		{
			Wheel  *wheel = &axle->wheels[k];
			gdouble force[3], turned[3];

			heights[i][k] = axle->did.height[k];
			find_place (self, body, i, k, &places[i][k]);
			(void) lrg_drive_train_read (self->train, wheel->shaft, &reading);
			spins[2 * i + k] = reading.speed;
			step_tire (self, body, i, k, &places[i][k], reading.speed, seconds, force);
			wheel->push = dot (force, up);
			wheel->flat[0] = dot (force, body->axes[0]);
			wheel->flat[1] = dot (force, body->axes[2]);
			add (wheel->under.push, force, -seconds);
			for (m = 0; m < 3; m++)
				wheel->now.force[m] = (gfloat) force[m];
			/* a tire turns itself to where it goes, and all of the vehicle with it */
			memset (turned, 0, sizeof turned);
			add (turned, wheel->under.normal, -wheel->did.mz * axle->twins);
			if (wheel->now.on_ground)
				add (body->torque, turned, 1.0);
		}
		if (self->spec.axles[i].housing > 0.0)
			step_housing (self, body, i, seconds);
	}

	/* shafts, and what they do to the wheels */
	for (i = 0; i < self->n_lengthwise; i++)
	{
		(void) lrg_drive_train_read (self->train, self->lengthwise[i], &reading);
		was[i] = reading.speed;
	}
	ask_aids (self, body, spins, seconds);
	step_train (self, spins, seconds);
	for (i = 0; i < self->n_lengthwise; i++)
	{
		LrgDriveShaft shaft;

		(void) lrg_drive_train_get_shaft (self->train, self->lengthwise[i], &shaft);
		lengthwise += shaft.inertia * (shaft.speed - was[i]) / seconds;
	}

	for (i = 0; i < self->n_axles; i++)
	{
		const LrgMotorAxleSpec *spec = &self->spec.axles[i];
		Axle                   *axle = &self->axles[i];
		LrgSuspensionInput      in;
		gdouble                 held, twist = 0.0, driven = 0.0;

		memset (&in, 0, sizeof in);
		for (k = 0; k < SIDES; k++)
		{
			Wheel        *wheel = &axle->wheels[k];
			const gdouble twins = axle->twins;
			gdouble       faster, turns, ahead[3];

			(void) lrg_drive_train_read (self->train, wheel->shaft, &reading);
			faster = reading.speed - spins[2 * i + k];
			/* the tire pulls more by as much as the wheel got faster */
			if (wheel->now.on_ground)
			{
				cross (wheel->under.normal, places[i][k].axis, ahead);
				if (make_unit (ahead))
				{
					const gdouble more = wheel->did.dfx_dspin * faster * twins;

					wheel->push += more * dot (ahead, up);
					wheel->flat[0] += more * dot (ahead, body->axes[0]);
					wheel->flat[1] += more * dot (ahead, body->axes[2]);
					add (wheel->under.push, ahead, -seconds * more);
				}
			}
			/* what shafts and brake turned it with turns the body the other way */
			turns = wheel->inertia * faster / seconds - (wheel->did.spin_torque - wheel->did.spin_slope * faster) * twins;
			add (body->torque, places[i][k].axis, turns);
			driven += turns;
			wheel->now.drive = turns;
			wheel->now.spin = reading.speed;
			wheel->now.turned = reading.turned;
		}

		/* arms hold against leaning at their centre, springs do the rest */
		held = spec->roll_centre * (axle->wheels[0].flat[1] + axle->wheels[1].flat[1]) / spec->suspension.track;
		if (axle->pinion != 0)
		{
			gdouble brakes = 0.0;

			for (k = 0; k < SIDES; k++)
				if (axle->wheels[k].brake != 0)
				{
					LrgDriveReading brake;

					(void) lrg_drive_train_read (self->train, axle->wheels[k].brake, &brake);
					brakes += brake.torque;
				}
			twist = (driven + brakes) / spec->ratio;
			axle->twist = twist;
		}
		for (k = 0; k < SIDES; k++)
		{
			gdouble speed[3];

			find_speed (body, places[i][k].arm, speed);
			in.body_speed[k] = dot (speed, up);
			in.push[k] = axle->wheels[k].push + (k == 0 ? -held : held);
			/* up turns with the body: what goes ahead goes up a little when it nods */
			in.gravity = falls - dot (speed, up_turns);
			if (spec->paired && i + 1 < self->n_axles)
				in.mate[k] = heights[i + 1][k];
			else if (i > 0 && self->spec.axles[i - 1].paired)
				in.mate[k] = heights[i - 1][k];
		}
		in.paired = (spec->paired && i + 1 < self->n_axles) || (i > 0 && self->spec.axles[i - 1].paired);
		/* the shaft of a solid axle turns that; else it is the body that holds the teeth */
		if (spec->suspension.kind == LRG_SUSPENSION_KIND_SOLID && !self->spec.transverse && axle->pinion != 0)
		{
			in.twist = twist;
			add (body->torque, body->axes[0], twist);
		}
		lrg_suspension_step (axle->suspension, &in, seconds, &axle->did);

		for (k = 0; k < SIDES; k++)
		{
			const Wheel  *wheel = &axle->wheels[k];
			const gdouble sign = k == 0 ? -0.5 : 0.5;
			const gdouble radius = wheel->did.loaded_radius;
			gdouble       force[3], arm[3], lifts[3];

			/* the body bears the wheels: its mass is with them */
			cross (body->turns_faster, places[i][k].arm, lifts);
			add (lifts, body->faster, 1.0);
			memset (force, 0, sizeof force);
			add (force, up, axle->did.force[k] + axle->mass * (falls + dot (lifts, up)));
			add (force, body->axes[0], wheel->flat[0]);
			push_body (body, places[i][k].arm, force);

			memset (force, 0, sizeof force);
			add (force, body->axes[2], wheel->flat[1]);
			find_arm (body, spec->along, spec->height + axle->did.height[k] - radius + spec->roll_centre, sign * spec->suspension.track, arm);
			push_body (body, arm, force);
		}
	}

	/* the engine is held by the body too: across it nods, along it leans */
	if (self->spec.transverse)
		add (body->torque, body->axes[2], lengthwise);
	else
		add (body->torque, body->axes[0], lengthwise);

	/* air */
	{
		gdouble wind[3], fast, force[3], arm[3];

		for (m = 0; m < 3; m++)
			wind[m] = self->wind[m] - body->speed[m];
		fast = sqrt (dot (wind, wind));
		if (fast > 0.0)
		{
			const gdouble ahead = dot (wind, body->axes[0]);

			memset (force, 0, sizeof force);
			add (force, wind, 0.5 * AIR * self->spec.drag_area * fast);
			add (body->force, force, 1.0);
			for (i = 0; i < 2; i++)
			{
				const guint axle = i == 0 ? 0 : self->n_axles - 1;

				memset (force, 0, sizeof force);
				add (force, up, 0.5 * AIR * ahead * ahead * (i == 0 ? self->spec.lift_front : self->spec.lift_rear));
				find_arm (body, self->spec.axles[axle].along, self->spec.axles[axle].height, 0.0, arm);
				push_body (body, arm, force);
			}
		}
	}

	/* and the body goes on by it */
	for (m = 0; m < 3; m++)
	{
		body->faster[m] = body->force[m] * body->light + body->gravity[m];
		body->turns_faster[m] = body->slack[3 * m] * body->torque[0] + body->slack[3 * m + 1] * body->torque[1] + body->slack[3 * m + 2] * body->torque[2];
	}
	if (self->others.on)
	{
		add (body->faster, body->held, 1.0);
		add (body->turns_faster, body->turned, 1.0);
	}
	for (m = 0; m < 3; m++)
	{
		body->speed[m] += seconds * body->faster[m];
		body->spin[m] += seconds * body->turns_faster[m];
		body->place[m] += seconds * body->speed[m];
	}
	{
		const gdouble x = body->turn[0], y = body->turn[1], z = body->turn[2], w = body->turn[3], h = 0.5 * seconds;
		const gdouble *s = body->spin;
		gdouble        size;

		body->turn[0] += h * (s[0] * w + s[1] * z - s[2] * y);
		body->turn[1] += h * (s[1] * w + s[2] * x - s[0] * z);
		body->turn[2] += h * (s[2] * w + s[0] * y - s[1] * x);
		body->turn[3] -= h * (s[0] * x + s[1] * y + s[2] * z);
		size = sqrt (body->turn[0] * body->turn[0] + body->turn[1] * body->turn[1] + body->turn[2] * body->turn[2] + body->turn[3] * body->turn[3]);
		for (m = 0; m < 4; m++)
			body->turn[m] /= size;
	}
	find_axes (body);
}

static gboolean
read_body (LrgMotorVehicle *self,
           Body            *body)
{
	LrgSolverBody is;
	gfloat        gravity[3];
	guint         k;

	if (self->world == NULL || !lrg_dynamics_world_get_solver_body (self->world, self->body, &is, NULL) || !(is.inv_mass > 0.0f))
		return FALSE;
	lrg_dyn_world_get_gravity (self->world, gravity);
	for (k = 0; k < 3; k++)
	{
		body->place[k] = is.position[k];
		body->speed[k] = is.linear_velocity[k];
		body->spin[k] = is.angular_velocity[k];
		body->centre[k] = is.com_local[k];
		body->gravity[k] = gravity[k];
		body->faster[k] = self->faster[k];
		body->turns_faster[k] = self->turns_faster[k];
	}
	for (k = 0; k < 4; k++)
		body->turn[k] = is.orientation[k];
	for (k = 0; k < 9; k++)
		body->slack[k] = is.inv_inertia[k];
	body->light = is.inv_mass;
	find_axes (body);
	return TRUE;
}

/* Where wheels are and what there is to know, for whoever draws or listens. */
static void
tell (LrgMotorVehicle *self,
      const Body      *body)
{
	LrgMotorReading *reading = &self->reading;
	LrgDriveReading  crank;
	gdouble          dial = 0.0;
	guint            i, k, m, n = 0;

	reading->wheels_down = 0;
	reading->steer_torque = 0.0;
	for (i = 0; i < self->n_axles; i++)
	{
		const LrgMotorAxleSpec *spec = &self->spec.axles[i];

		for (k = 0; k < SIDES; k++)
		{
			Wheel         *wheel = &self->axles[i].wheels[k];
			LrgMotorWheel *now = &wheel->now;
			Place          place;
			gdouble        axes[3][3], size, q[4];

			find_place (self, body, i, k, &place);
			/* its frame: the axis to the right, up as near as can be, ahead by both */
			memcpy (axes[2], place.axis, sizeof axes[2]);
			cross (body->axes[1], axes[2], axes[0]);
			(void) make_unit (axes[0]);
			cross (axes[2], axes[0], axes[1]);
			/* the largest of the four is safe to divide by */
			{
				const gdouble trace = axes[0][0] + axes[1][1] + axes[2][2];

				if (trace > 0.0)
				{
					size = 0.5 / sqrt (trace + 1.0);
					q[3] = 0.25 / size;
					q[0] = (axes[1][2] - axes[2][1]) * size;
					q[1] = (axes[2][0] - axes[0][2]) * size;
					q[2] = (axes[0][1] - axes[1][0]) * size;
				}
				else
				{
					const guint a = axes[0][0] >= axes[1][1] && axes[0][0] >= axes[2][2] ? 0 : axes[1][1] >= axes[2][2] ? 1 : 2;
					const guint b = (a + 1) % 3, c = (a + 2) % 3;

					size = 0.5 / sqrt (MAX (1.0 + axes[a][a] - axes[b][b] - axes[c][c], 1e-12));
					q[a] = 0.25 / size;
					q[b] = (axes[a][b] + axes[b][a]) * size;
					q[c] = (axes[a][c] + axes[c][a]) * size;
					q[3] = (axes[b][c] - axes[c][b]) * size;
				}
			}
			for (m = 0; m < 4; m++)
				now->orientation[m] = (gfloat) q[m];
			now->height = self->axles[i].did.height[k];
			now->steer = wheel->angle;
			now->ground_body = now->on_ground ? wheel->under.body : G_MAXUINT;
			now->material = wheel->under.material;
			for (m = 0; m < 3; m++)
			{
				now->position[m] = (gfloat) place.hub[m];
				now->normal[m] = (gfloat) wheel->under.normal[m];
				now->contact[m] = (gfloat) (place.hub[m] - wheel->did.loaded_radius * wheel->under.normal[m]);
			}
			now->slip = wheel->did.slip_ratio;
			now->slip_angle = wheel->did.slip_angle;
			now->grip = wheel->did.grip;
			now->slide_speed = wheel->did.slide_speed;
			now->heat = wheel->did.heat * self->axles[i].twins;
			reading->wheels_down += now->on_ground ? 1 : 0;
			if (spec->steer != 0.0)
				reading->steer_torque += (wheel->did.mz - TRAIL * wheel->did.fy) * (spec->steer > 0.0 ? 1.0 : -1.0);
			if (self->axles[i].pinion != 0)
			{
				dial += now->spin * lrg_tire_get_radius (wheel->tire);
				n++;
			}
		}
	}
	reading->speed = dot (body->speed, body->axes[0]);
	reading->dial_speed = n > 0 ? dial / n : reading->speed;
	(void) lrg_drive_train_read (self->train, self->crank, &crank);
	reading->rpm = fabs (crank.speed) * 60.0 / (2.0 * G_PI);
	reading->gear = self->gearbox_did.gear;
	reading->running = self->spec.power == LRG_MOTOR_POWER_ELECTRIC ? self->controls.ignition && self->charge > 0.0 : self->engine_did.running;
	reading->fuel = self->fuel;
	reading->fuel_flow = self->engine_did.fuel_rate;
	reading->engine_torque = self->pulls;
	reading->charge = self->charge;
	reading->motor_torque = self->motor_pulls;
	reading->battery_power = self->motor_takes;
	{
		gdouble felt[3];

		for (m = 0; m < 3; m++)
			felt[m] = body->faster[m];
		reading->forward = dot (felt, body->axes[0]);
		reading->aside = dot (felt, body->axes[2]);
	}
}

static void
press_soil (Wheel   *wheel,
            gdouble  seconds)
{
	const Under *under = &wheel->under;
	const gboolean in = under->what.soil != NULL && under->stands.load > 0.0;

	if (under->what.soil != NULL)
		lrg_ground_roll_wheel (under->what.soil, &under->in, in ? &under->stands : NULL, wheel->slid[0] / seconds, wheel->slid[1] / seconds, seconds, &wheel->track);
	else if (wheel->track.on)
		memset (&wheel->track, 0, sizeof wheel->track);
	if (!in)
		wheel->leans = 0.0;
	wheel->now.sunk = in ? MAX (under->stands.sunk, 0.0) : 0.0;
	wheel->now.drag = wheel->track.drag;
	wheel->now.thrown = wheel->track.thrown;
}

/* What a trailer, a cargo or a rope do to the body is worked out by the world after all steps
 * of the vehicle.  In those it would move as if there were none, and its tires would hold
 * against a way that it never goes: a car with a trailer would creep down a hill with its
 * brakes on.  So it takes what it had from others in the step before, which is what its speed
 * has become beside what it was to be.  A blow is over by then: only what both of the last
 * two steps have counts. */
static void
feel_others (LrgMotorVehicle *self,
             Body            *body,
             gdouble          dt)
{
	Others *others = &self->others;
	guint   m;

	memcpy (others->last[1], others->last[0], sizeof others->last[1]);
	memcpy (others->turns[1], others->turns[0], sizeof others->turns[1]);
	for (m = 0; m < 3; m++)
	{
		const gdouble *by = &others->last[0][m], *turns = &others->turns[0][m];

		others->last[0][m] = others->knows ? (body->speed[m] - others->speed[m]) / dt : 0.0;
		others->turns[0][m] = others->knows ? (body->spin[m] - others->spin[m]) / dt : 0.0;
		body->held[m] = *by * others->last[1][m] > 0.0 ? (fabs (*by) < fabs (others->last[1][m]) ? *by : others->last[1][m]) : 0.0;
		body->turned[m] = *turns * others->turns[1][m] > 0.0 ? (fabs (*turns) < fabs (others->turns[1][m]) ? *turns : others->turns[1][m]) : 0.0;
	}
}

/* What the body would be like after this step, when nobody else touched it */
static void
expect_speed (LrgMotorVehicle *self,
              const Body      *body,
              const gdouble   *speed,
              const gdouble   *spin,
              const gdouble   *slack,
              const gdouble   *force,
              const gdouble   *torque,
              gdouble          dt)
{
	Others *others = &self->others;
	guint   m;

	for (m = 0; m < 3; m++)
	{
		others->speed[m] = speed[m] + dt * (body->gravity[m] + body->light * force[m]);
		others->spin[m] = spin[m] + dt * (slack[3 * m] * torque[0] + slack[3 * m + 1] * torque[1] + slack[3 * m + 2] * torque[2]);
	}
	others->knows = TRUE;
}

static void
push_back (LrgDynamicsWorld *world,
           guint             body,
           const gdouble    *by,
           const gdouble    *where)
{
	LrgDynamicsBodyKind kind;
	gfloat              push[3], at[3];
	guint               m;

	if (dot (by, by) <= 0.0 || !lrg_dynamics_world_get_body_kind (world, body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC)
		return;
	for (m = 0; m < 3; m++)
	{
		push[m] = (gfloat) by[m];
		at[m] = (gfloat) where[m];
	}
	(void) lrg_dynamics_world_apply_impulse (world, body, push, at, NULL);
}

static void
before_substep (LrgDynamicsWorld *world,
                gfloat            dt,
                LrgMotorVehicle  *self)
{
	const guint   n = MAX ((guint) ceil (dt / INNER - 1e-6), 1u);
	const gdouble seconds = (gdouble) dt / n;
	gdouble       force[3] = { 0.0, 0.0, 0.0 }, torque[3] = { 0.0, 0.0, 0.0 }, moves, goal;
	gfloat        push[3], turn[3];
	gboolean      sleeps = FALSE;
	Body          body, was;
	guint         i, k, m;

	if (!(dt > 0.0f) || (lrg_dynamics_world_get_sleeping (world, self->body, &sleeps, NULL) && sleeps) || !read_body (self, &body))
	{
		self->others.knows = FALSE;
		return;
	}
	was = body;
	if (self->others.on)
		feel_others (self, &body, dt);

	/* the wheel is turned as fast as arms can */
	moves = self->spec.steer_time > 0.0 ? 2.0 * dt / self->spec.steer_time : 2.0;
	goal = CLAMP (self->controls.steer + self->helped, -1.0, 1.0);
	if (self->steer != goal)
	{
		self->steer += CLAMP (goal - self->steer, -moves, moves);
		steer_wheels (self);
	}

	for (i = 0; i < self->n_axles; i++)
		for (k = 0; k < SIDES; k++)
		{
			const LrgMotorAxleSpec *spec = &self->spec.axles[i];
			Wheel                  *wheel = &self->axles[i].wheels[k];
			gdouble                 ahead[3], aside[3], speed[3];
			Place                   place;

			find_place (self, &body, i, k, &place);
			cross (body.axes[1], place.axis, ahead);
			(void) make_unit (ahead);
			cross (ahead, body.axes[1], aside);
			find_speed (&body, place.arm, speed);
			feel_ground (self, &body, place.hub, ahead, aside, lrg_tire_get_radius (wheel->tire), spec->tire.width + spec->twin,
			             0.1 + dt * sqrt (dot (speed, speed)), self->axles[i].twins, wheel);
			wheel->slid[0] = wheel->slid[1] = 0.0;
			wheel->now.soil = wheel->under.stands.load > 0.0 ? wheel->under.stands.soil : G_MAXUINT;
		}
	for (i = 0; i < self->n_axles; i++)
		if (self->spec.axles[i].housing > 0.0)
			feel_housing (self, &body, i, dt);

	for (i = 0; i < n; i++)
	{
		step_inner (self, &body, seconds);
		for (m = 0; m < 3; m++)
		{
			force[m] += body.force[m] / n;
			torque[m] += body.torque[m] / n;
		}
	}
	for (m = 0; m < 3; m++)
	{
		push[m] = (gfloat) force[m];
		turn[m] = (gfloat) torque[m];
		self->faster[m] = body.faster[m];
		self->turns_faster[m] = body.turns_faster[m];
	}
	lrg_dyn_world_add_quiet_force (world, self->body, push, turn);
	if (self->others.on)
		expect_speed (self, &body, was.speed, was.spin, was.slack, force, torque, dt);

	/* the ground keeps what they did to it */
	for (i = 0; i < self->n_axles; i++)
		for (k = 0; k < SIDES; k++)
			press_soil (&self->axles[i].wheels[k], dt);

	/* what moves under the wheels is pushed back */
	for (i = 0; i < self->n_axles; i++)
	{
		const Housing *housing = &self->axles[i].housing;

		for (k = 0; k < SIDES; k++)
		{
			const Under *under = &self->axles[i].wheels[k].under;

			if (under->near)
				push_back (world, under->body, under->push, under->point);
		}
		if (self->spec.axles[i].housing > 0.0 && housing->near)
			push_back (world, housing->body, housing->push, housing->point);
	}
	tell (self, &body);
	self->stepped = TRUE;
	/* an engine that runs shakes its car awake, and what takes from the battery has to be counted */
	(void) lrg_dynamics_world_set_allow_sleep (world, self->body, !self->engine_did.running && !self->controls.starter && !(self->spec.power == LRG_MOTOR_POWER_ELECTRIC && (self->controls.throttle > 0.0 || (self->battery_load > 0.0 && self->uses_fuel))), NULL);
}

/* =================================================================== * Its place in a world
 * ========================================================================== */

gboolean
lrg_motor_vehicle_attach (LrgMotorVehicle   *self,
                          LrgDynamicsWorld  *world,
                          guint              body,
                          GError           **error)
{
	LrgDynamicsBodyKind kind;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), FALSE);

	if (!lrg_dynamics_world_get_body_kind (world, body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC)
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_BODY, "There is no body %u that moves", body);
		return FALSE;
	}
	lrg_motor_vehicle_detach (self);
	self->world = g_object_ref (world);
	self->body = body;
	self->before = g_signal_connect (world, "pre-substep", G_CALLBACK (before_substep), self);
	/* it has air and tires of its own; what slows any body a little would be 1.4 m/s2 at 100 km/h */
	(void) lrg_dynamics_world_set_damping (world, body, 0.0f, 0.0f, NULL);
	lrg_motor_vehicle_settle (self);
	return TRUE;
}

void
lrg_motor_vehicle_detach (LrgMotorVehicle *self)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	if (self->world == NULL)
		return;
	g_signal_handler_disconnect (self->world, self->before);
	self->before = 0;
	(void) lrg_dynamics_world_set_allow_sleep (self->world, self->body, TRUE, NULL);
	g_clear_object (&self->world);
	self->body = G_MAXUINT;
}

guint
lrg_motor_vehicle_get_body (LrgMotorVehicle   *self,
                            LrgDynamicsWorld **world)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), G_MAXUINT);

	if (world != NULL)
		*world = self->world;
	return self->body;
}

static void
set_speed (LrgMotorVehicle *self,
           guint            shaft,
           gdouble          speed)
{
	LrgDriveShaft is;

	if (!lrg_drive_train_get_shaft (self->train, shaft, &is))
		return;
	is.speed = speed;
	(void) lrg_drive_train_set_shaft (self->train, shaft, &is);
}

void
lrg_motor_vehicle_settle (LrgMotorVehicle *self)
{
	gboolean moves;
	Body     body;
	guint    i, k;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	memset (self->faster, 0, sizeof self->faster);
	memset (self->turns_faster, 0, sizeof self->turns_faster);
	lrg_drive_aids_reset (self->aids);
	self->helped = 0.0;
	self->others.knows = FALSE;
	memset (self->others.last, 0, sizeof self->others.last);
	memset (self->others.turns, 0, sizeof self->others.turns);
	moves = read_body (self, &body);
	for (i = 0; i < self->n_axles; i++)
	{
		const LrgMotorAxleSpec *spec = &self->spec.axles[i];
		Axle                   *axle = &self->axles[i];
		gdouble                 up = 0.0, rolls = 0.0;

		if (moves)
		{
			gdouble arm[3], speed[3];

			find_arm (&body, spec->along, spec->height, 0.0, arm);
			find_speed (&body, arm, speed);
			up = dot (speed, body.axes[1]);
			/* its wheels turn as it goes, or it would lose speed to them */
			rolls = dot (speed, body.axes[0]) / lrg_tire_get_radius (axle->wheels[0].tire);
		}
		memset (&axle->did, 0, sizeof axle->did);
		memset (&axle->housing, 0, sizeof axle->housing);
		lrg_suspension_place (axle->suspension, 0.0, 0.0, up);
		axle->twist = 0.0;
		for (k = 0; k < SIDES; k++)
		{
			lrg_tire_reset (axle->wheels[k].tire);
			memset (&axle->wheels[k].did, 0, sizeof axle->wheels[k].did);
			memset (&axle->wheels[k].track, 0, sizeof axle->wheels[k].track);
			axle->wheels[k].leans = 0.0;
			axle->wheels[k].now.soil = G_MAXUINT;
			axle->wheels[k].now.sunk = axle->wheels[k].now.drag = axle->wheels[k].now.thrown = 0.0;
			axle->did.camber[k] = spec->suspension.camber;
			axle->did.toe[k] = spec->suspension.toe;
			set_speed (self, axle->wheels[k].shaft, rolls);
		}
	}
	for (i = 0; i < self->n_lengthwise; i++)
		if (self->lengthwise[i] != self->crank)
			set_speed (self, self->lengthwise[i], 0.0);
	if (moves)
		tell (self, &body);
}

/* =================================================================== * Driving
 * ========================================================================== */

static void
wake (LrgMotorVehicle *self)
{
	if (self->world != NULL)
		(void) lrg_dynamics_world_wake_body (self->world, self->body, NULL);
}

gboolean
lrg_motor_vehicle_start (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);

	self->controls.ignition = TRUE;
	if (self->spec.power == LRG_MOTOR_POWER_NONE)
		return FALSE;
	lrg_combustion_set_ignition (self->engine, TRUE);
	/* a motor only needs current */
	if (self->spec.power == LRG_MOTOR_POWER_ELECTRIC)
	{
		wake (self);
		return self->charge > 0.0;
	}
	if (!lrg_combustion_start (self->engine))
		return FALSE;
	set_speed (self, self->crank, self->spec.engine.idle_rpm * 2.0 * G_PI / 60.0);
	lrg_combustion_read (self->engine, &self->engine_did);
	wake (self);
	return TRUE;
}

void
lrg_motor_vehicle_set_controls (LrgMotorVehicle        *self,
                                const LrgMotorControls *controls)
{
	LrgMotorControls next;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (controls != NULL);

	memset (&next, 0, sizeof next);
	next.throttle = tame (controls->throttle, 0.0, 1.0);
	next.brake = tame (controls->brake, 0.0, 1.0);
	next.clutch = tame (controls->clutch, 0.0, 1.0);
	next.steer = tame (controls->steer, -1.0, 1.0);
	next.hand_brake = tame (controls->hand_brake, 0.0, 1.0);
	next.ignition = controls->ignition != FALSE;
	next.starter = controls->starter != FALSE;
	if (memcmp (&next, &self->controls, sizeof next) == 0)
		return;
	self->controls = next;
	if (self->spec.power != LRG_MOTOR_POWER_NONE)
	{
		lrg_combustion_set_ignition (self->engine, next.ignition);
		lrg_combustion_set_cranking (self->engine, next.starter ? self->starter_strength : 0.0);
	}
	wake (self);
}

void
lrg_motor_vehicle_get_controls (LrgMotorVehicle  *self,
                                LrgMotorControls *out)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (out != NULL);

	*out = self->controls;
}

gboolean
lrg_motor_vehicle_set_locked (LrgMotorVehicle *self,
                              guint            axle,
                              gboolean         locked)
{
	guint i;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);

	locked = locked != FALSE;
	if (axle == LRG_MOTOR_VEHICLE_CENTRE)
	{
		if (self->spec.centre.kind != LRG_MOTOR_SPLIT_LOCKED || self->n_joints == 0)
			return FALSE;
		for (i = 0; i < self->n_joints; i++)
			(void) lrg_drive_train_set_engaged (self->train, self->joints[i], locked ? 1.0 : 0.0);
		self->centre_locked = locked;
		return TRUE;
	}
	if (axle >= self->n_axles || self->axles[axle].lock == 0 || self->spec.axles[axle].sharing.kind != LRG_MOTOR_SPLIT_LOCKED)
		return FALSE;
	(void) lrg_drive_train_set_engaged (self->train, self->axles[axle].lock, locked ? 1.0 : 0.0);
	self->axles[axle].locked = locked;
	return TRUE;
}

gboolean
lrg_motor_vehicle_get_locked (LrgMotorVehicle *self,
                              guint            axle)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);

	if (axle == LRG_MOTOR_VEHICLE_CENTRE)
		return self->n_joints > 0 && self->centre_locked;
	return axle < self->n_axles && self->axles[axle].lock != 0 && self->axles[axle].locked;
}

gboolean
lrg_motor_vehicle_set_low (LrgMotorVehicle *self,
                           gboolean         low)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);

	if (low && self->spec.low_ratio <= 1.0)
		return FALSE;
	if (self->low != (low != FALSE))
	{
		self->low = low != FALSE;
		(void) lrg_drive_train_set_ratio (self->train, self->range, self->low ? 1.0 / self->spec.low_ratio : 1.0);
		wake (self);
	}
	return TRUE;
}

gboolean
lrg_motor_vehicle_get_low (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);

	return self->low;
}

void
lrg_motor_vehicle_set_starter_strength (LrgMotorVehicle *self,
                                        gdouble          strength)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	strength = tame (strength, 0.0, 1.0);
	if (strength == self->starter_strength)
		return;
	self->starter_strength = strength;
	lrg_combustion_set_cranking (self->engine, self->controls.starter ? strength : 0.0);
}

void
lrg_motor_vehicle_set_accessory_torque (LrgMotorVehicle   *self,
                                        LrgMotorAccessory  accessory,
                                        gdouble            torque)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail ((guint) accessory < LRG_MOTOR_ACCESSORY_LAST);

	self->accessories[accessory] = tame (torque, 0.0, 1000.0);
}

gdouble
lrg_motor_vehicle_get_accessory_torque (LrgMotorVehicle   *self,
                                        LrgMotorAccessory  accessory)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), 0.0);
	g_return_val_if_fail ((guint) accessory < LRG_MOTOR_ACCESSORY_LAST, 0.0);

	return self->accessories[accessory];
}

void
lrg_motor_vehicle_set_battery_load (LrgMotorVehicle *self,
                                    gdouble          watts)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	watts = tame (watts, 0.0, 1e6);
	if (watts > 0.0 && self->battery_load <= 0.0)
		wake (self);
	self->battery_load = watts;
}

void
lrg_motor_vehicle_set_brake_share (LrgMotorVehicle *self,
                                   guint            axle,
                                   guint            side,
                                   gdouble          share)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (axle < self->n_axles && side < SIDES);

	self->axles[axle].wheels[side].share = tame (share, 0.0, 1.0);
}

void
lrg_motor_vehicle_set_brake_lining (LrgMotorVehicle *self,
                                    guint            axle,
                                    gdouble          strength)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (axle < self->n_axles);

	self->axles[axle].lining = tame (strength, 0.0, 1.0);
}

gdouble
lrg_motor_vehicle_get_brake_work (LrgMotorVehicle *self,
                                  guint            axle)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), 0.0);
	g_return_val_if_fail (axle < self->n_axles, 0.0);

	return self->axles[axle].rubbed;
}

void
lrg_motor_vehicle_set_clutch_strength (LrgMotorVehicle *self,
                                       gdouble          strength)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	self->clutch_strength = tame (strength, 0.0, 1.0);
}

gdouble
lrg_motor_vehicle_get_clutch_work (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), 0.0);

	return self->clutch_work;
}

void
lrg_motor_vehicle_forget_work (LrgMotorVehicle *self)
{
	guint i;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	self->clutch_work = 0.0;
	for (i = 0; i < self->n_axles; i++)
		self->axles[i].rubbed = 0.0;
}

void
lrg_motor_vehicle_set_uses_fuel (LrgMotorVehicle *self,
                                 gboolean         uses)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	self->uses_fuel = uses != FALSE;
	if (self->uses_fuel && self->battery_load > 0.0)
		wake (self);
	lrg_combustion_set_fuel (self->engine, !self->uses_fuel || self->fuel > 0.0);
}

gboolean
lrg_motor_vehicle_get_uses_fuel (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);

	return self->uses_fuel;
}

void
lrg_motor_vehicle_set_fuel (LrgMotorVehicle *self,
                            gdouble          litres)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	self->fuel = self->reading.fuel = tame (litres, 0.0, self->spec.tank);
	lrg_combustion_set_fuel (self->engine, !self->uses_fuel || self->fuel > 0.0);
}

void
lrg_motor_vehicle_set_charge (LrgMotorVehicle *self,
                              gdouble          charge)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	if (!has_motor (&self->spec))
		return;
	self->charge = self->reading.charge = tame (charge, 0.0, 1.0);
	wake (self);
}

void
lrg_motor_vehicle_set_ground_func (LrgMotorVehicle    *self,
                                   LrgMotorGroundFunc  func,
                                   gpointer            user_data,
                                   GDestroyNotify      destroy)
{
	GDestroyNotify old_destroy;
	gpointer       old;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	old = self->ground_data;
	old_destroy = self->ground_destroy;
	self->ground = func;
	self->ground_data = user_data;
	self->ground_destroy = destroy;
	if (old_destroy != NULL)
		old_destroy (old);
}

void
lrg_motor_vehicle_set_feelers (LrgMotorVehicle *self,
                               guint            along,
                               guint            across,
                               guint32          layers)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	self->along = along >= 5 ? 5 : along >= 3 ? 3 : 1;
	self->across = CLAMP (across, 1, FEELERS_ACROSS);
	self->layers = layers;
}

void
lrg_motor_vehicle_set_wind (LrgMotorVehicle *self,
                            const gfloat    *wind)
{
	guint k;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	for (k = 0; k < 3; k++)
		self->wind[k] = wind != NULL ? tame (wind[k], -200.0, 200.0) : 0.0;
}

void
lrg_motor_vehicle_bend_wheel (LrgMotorVehicle *self,
                              guint            axle,
                              guint            side,
                              const gdouble   *place,
                              gdouble          camber,
                              gdouble          toe)
{
	gdouble *bent;
	guint    k;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (axle < self->n_axles && side < SIDES);

	bent = self->axles[axle].wheels[side].bent;
	for (k = 0; k < 3; k++)
		bent[k] = place != NULL ? tame (place[k], -MOST_BENT, MOST_BENT) : 0.0;
	bent[3] = tame (camber, -MOST_TWISTED, MOST_TWISTED);
	bent[4] = tame (toe, -MOST_TWISTED, MOST_TWISTED);
}

void
lrg_motor_vehicle_get_bent (LrgMotorVehicle *self,
                            guint            axle,
                            guint            side,
                            gdouble         *place,
                            gdouble         *camber,
                            gdouble         *toe)
{
	const gdouble *bent;

	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (axle < self->n_axles && side < SIDES);

	bent = self->axles[axle].wheels[side].bent;
	if (place != NULL)
		memcpy (place, bent, 3 * sizeof (gdouble));
	if (camber != NULL)
		*camber = bent[3];
	if (toe != NULL)
		*toe = bent[4];
}

/* =================================================================== * Looking at it
 * ========================================================================== */

gboolean
lrg_motor_vehicle_get_wheel (LrgMotorVehicle *self,
                             guint            axle,
                             guint            side,
                             LrgMotorWheel   *out)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (axle >= self->n_axles || side >= SIDES)
		return FALSE;
	*out = self->axles[axle].wheels[side].now;
	return TRUE;
}

gboolean
_lrg_motor_vehicle_get_footing (LrgMotorVehicle *self,
                                guint            axle,
                                guint            side,
                                LrgFooting      *out)
{
	const Wheel *wheel;
	const Under *under;

	if (axle >= self->n_axles || side >= SIDES)
		return FALSE;
	wheel = &self->axles[axle].wheels[side];
	under = &wheel->under;
	if (under->what.soil == NULL || !(under->stands.load > 0.0))
		return FALSE;
	memset (out, 0, sizeof *out);
	out->ground = under->what.soil;
	out->at[0] = under->in.hub[0];
	out->at[1] = under->in.hub[2];
	memcpy (out->ahead, under->in.ahead, sizeof out->ahead);
	out->height = under->stands.height;
	out->length = under->stands.length;
	out->width = under->stands.width;
	out->along = wheel->now.turned * under->in.radius;
	out->goes = wheel->ahead;
	out->slides = wheel->now.spin * under->in.radius - wheel->ahead;
	out->lug = under->in.lug;
	out->radius = under->in.radius;
	out->sunk = wheel->now.sunk;
	out->thrown = wheel->track.thrown;
	out->soil = under->stands.soil;
	return TRUE;
}

gboolean
lrg_motor_vehicle_get_ground (LrgMotorVehicle *self,
                              guint            axle,
                              guint            side,
                              LrgMotorGround  *out)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	out->friction = 1.0;
	out->slide_friction = 0.0;
	out->wetness = 0.0;
	out->firm = 0.0;
	if (axle >= self->n_axles || side >= SIDES || !self->axles[axle].wheels[side].now.on_ground)
		return FALSE;
	*out = self->axles[axle].wheels[side].under.what;
	return TRUE;
}

gdouble
lrg_motor_vehicle_get_air_speed (LrgMotorVehicle *self)
{
	gfloat  speed[3] = { 0.0f, 0.0f, 0.0f };
	gdouble past[3];
	guint   k;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), 0.0);

	if (self->world != NULL && !lrg_dynamics_world_get_linear_velocity (self->world, self->body, speed, NULL))
		memset (speed, 0, sizeof speed);
	for (k = 0; k < 3; k++)
		past[k] = self->wind[k] - (gdouble) speed[k];
	return sqrt (dot (past, past));
}

void
lrg_motor_vehicle_read (LrgMotorVehicle *self,
                        LrgMotorReading *out)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (out != NULL);

	*out = self->reading;
}

void
_lrg_motor_vehicle_put_reading (LrgMotorVehicle       *self,
                                const LrgMotorReading *reading)
{
	self->reading = *reading;
}

gdouble
_lrg_motor_vehicle_get_rack (LrgMotorVehicle *self)
{
	return self->steer;
}

/* Shows what another machine worked out.  The engine runs at the revs that it is told, so that
 * its sound and smoke are those of that throttle, and turns nothing. */
gboolean
_lrg_motor_vehicle_take_stepped (LrgMotorVehicle *self)
{
	const gboolean stepped = self->stepped;

	self->stepped = FALSE;
	return stepped;
}

void
_lrg_motor_vehicle_show (LrgMotorVehicle       *self,
                         LrgDynamicsWorld      *world,
                         guint                  body_id,
                         const LrgVehicleShown *shown,
                         gdouble                seconds)
{
	const gdouble speed = shown->rpm * 2.0 * G_PI / 60.0;
	Body          body;
	guint         i, k, m;

	if (self->world != NULL)
		return;
	memset (&body, 0, sizeof body);
	memcpy (body.place, shown->at, sizeof body.place);
	memcpy (body.turn, shown->turn, sizeof body.turn);
	memcpy (body.speed, shown->speed, sizeof body.speed);
	memcpy (body.spin, shown->spin, sizeof body.spin);
	find_axes (&body);
	self->controls = shown->input.controls;
	self->steer = tame (shown->rack, -1.0, 1.0);
	steer_wheels (self);

	if (self->spec.power != LRG_MOTOR_POWER_NONE && self->spec.power != LRG_MOTOR_POWER_ELECTRIC)
	{
		lrg_combustion_set_ignition (self->engine, shown->running);
		if (shown->running && !lrg_combustion_is_running (self->engine))
			(void) lrg_combustion_start (self->engine);
		lrg_combustion_step (self->engine, self->controls.throttle, speed, seconds, &self->engine_did);
	}
	set_speed (self, self->crank, speed);
	if (self->gearbox != NULL)
	{
		lrg_gearbox_set_mode (self->gearbox, shown->input.mode);
		self->gearbox_did.gear = shown->gear;
	}

	/* the ground is felt here and now: it says what a tire sounds like and what it throws up */
	self->world = world;
	self->body = body_id;
	for (i = 0; i < self->n_axles; i++)
	{
		Axle *axle = &self->axles[i];

		for (k = 0; k < SIDES && 2 * i + k < shown->n_wheels; k++)
			axle->did.height[k] = shown->wheels[2 * i + k].height;
		for (k = 0; k < SIDES && 2 * i + k < shown->n_wheels; k++)
		{
			const LrgVehicleShownWheel *is = &shown->wheels[2 * i + k];
			Wheel                      *wheel = &axle->wheels[k];
			const gdouble               radius = lrg_tire_get_radius (wheel->tire);
			gdouble                     ahead[3], aside[3], from[3], stands = radius;
			Place                       place;

			find_place (self, &body, i, k, &place);
			cross (body.axes[1], place.axis, ahead);
			(void) make_unit (ahead);
			cross (ahead, body.axes[1], aside);
			feel_ground (self, &body, place.hub, ahead, aside, radius, self->spec.axles[i].tire.width + self->spec.axles[i].twin, 0.1, axle->twins, wheel);
			if (is->on_ground && wheel->under.near)
			{
				memcpy (from, place.hub, sizeof from);
				add (from, wheel->under.point, -1.0);
				/* what is seen stands on what is seen, also where the two grounds differ */
				stands = CLAMP (dot (from, wheel->under.normal), 0.7 * radius, radius);
			}
			else
				memcpy (wheel->under.normal, body.axes[1], sizeof wheel->under.normal);
			memset (&wheel->did, 0, sizeof wheel->did);
			wheel->did.loaded_radius = stands;
			wheel->did.slide_speed = is->slides;
			/* what slides rubs with some friction of 0.8 */
			wheel->did.heat = 0.8 * is->load * is->slides / axle->twins;
			wheel->did.grip = is->slides > 0.5 ? 1.0 : 0.0;
			wheel->now.on_ground = is->on_ground && wheel->under.near;
			wheel->now.load = is->load;
			wheel->now.spin = is->spin;
			wheel->now.turned = is->turned;
			wheel->now.thrown = is->thrown;
			wheel->now.soil = wheel->now.on_ground && wheel->under.what.soil != NULL && wheel->under.stands.load > 0.0 ? wheel->under.stands.soil : G_MAXUINT;
			wheel->now.sunk = wheel->now.soil != G_MAXUINT ? MAX (wheel->under.stands.sunk, 0.0) : 0.0;
			for (m = 0; m < 3; m++)
				wheel->now.force[m] = (gfloat) (is->load * wheel->under.normal[m]);
		}
	}
	tell (self, &body);
	self->reading.rpm = shown->rpm;
	self->reading.gear = shown->gear;
	if (self->spec.power != LRG_MOTOR_POWER_ELECTRIC)
		self->reading.running = shown->running;
	self->reading.engine_torque = self->engine_did.torque;
	self->world = NULL;
	self->body = G_MAXUINT;
}

LrgTire *
lrg_motor_vehicle_get_tire (LrgMotorVehicle *self,
                            guint            axle,
                            guint            side)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), NULL);

	return axle < self->n_axles && side < SIDES ? self->axles[axle].wheels[side].tire : NULL;
}

LrgSuspension *
lrg_motor_vehicle_get_suspension (LrgMotorVehicle *self,
                                  guint            axle)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), NULL);

	return axle < self->n_axles ? self->axles[axle].suspension : NULL;
}

gdouble
lrg_motor_vehicle_get_motor_rpm (LrgMotorVehicle *self)
{
	LrgDriveReading shaft;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), 0.0);

	if (!has_motor (&self->spec) ||
	    !lrg_drive_train_read (self->train, self->spec.power == LRG_MOTOR_POWER_ELECTRIC ? self->crank : self->input, &shaft))
		return 0.0;
	return fabs (shaft.speed) * 60.0 / (2.0 * G_PI);
}

LrgCombustion *
lrg_motor_vehicle_get_engine (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), NULL);

	return self->engine;
}

LrgGearbox *
lrg_motor_vehicle_get_gearbox (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), NULL);

	return self->gearbox;
}

LrgDriveAids *
lrg_motor_vehicle_get_aids (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), NULL);

	return self->aids;
}

void
lrg_motor_vehicle_get_aided (LrgMotorVehicle    *self,
                             LrgDriveAidsOutput *aided)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));
	g_return_if_fail (aided != NULL);

	*aided = self->aided;
}

LrgDriveTrain *
lrg_motor_vehicle_get_train (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), NULL);

	return self->train;
}

void
lrg_motor_vehicle_set_feels_others (LrgMotorVehicle *self,
                                    gboolean         feels)
{
	g_return_if_fail (LRG_IS_MOTOR_VEHICLE (self));

	if (self->others.on == (feels != FALSE))
		return;
	memset (&self->others, 0, sizeof self->others);
	self->others.on = feels != FALSE;
}

gboolean
lrg_motor_vehicle_get_feels_others (LrgMotorVehicle *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), FALSE);

	return self->others.on;
}

gdouble
lrg_motor_vehicle_get_housing_load (LrgMotorVehicle *self,
                                    guint            axle)
{
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (self), 0.0);

	return axle < self->n_axles && self->spec.axles[axle].housing > 0.0 ? self->axles[axle].housing.load : 0.0;
}

/* =================================================================== * State
 * ========================================================================== */

static const gchar *
lrg_motor_vehicle_get_state_id (LrgSimStateful *stateful)
{
	return "motor-vehicle";
}

/* Its own numbers, in one order for writing and reading.  What its parts have is with
 * them; what the ground did to a tire is found again in the next step. */
static guint
list_numbers (LrgMotorVehicle *self,
              gdouble        **out)
{
	guint n = 0, i, k;

	out[n++] = &self->controls.throttle;
	out[n++] = &self->controls.brake;
	out[n++] = &self->controls.clutch;
	out[n++] = &self->controls.steer;
	out[n++] = &self->controls.hand_brake;
	out[n++] = &self->steer;
	out[n++] = &self->helped;
	out[n++] = &self->fuel;
	out[n++] = &self->charge;
	out[n++] = &self->turns;
	out[n++] = &self->pulls;
	out[n++] = &self->motor_pulls;
	out[n++] = &self->motor_takes;
	for (k = 0; k < 3; k++)
	{
		out[n++] = &self->faster[k];
		out[n++] = &self->turns_faster[k];
		out[n++] = &self->wind[k];
	}
	for (i = 0; i < self->n_axles; i++)
	{
		Axle *axle = &self->axles[i];

		out[n++] = &axle->twist;
		for (k = 0; k < SIDES; k++)
		{
			out[n++] = &axle->did.height[k];
			out[n++] = &axle->did.speed[k];
			out[n++] = &axle->did.camber[k];
			out[n++] = &axle->did.toe[k];
			out[n++] = &axle->wheels[k].share;
		}
	}
	return n;
}

#define NUMBERS (22 + LRG_MOTOR_VEHICLE_AXLES * 11)

/* What wheels remember of soil: only written while one is in it, so that a vehicle on hard
 * ground keeps its bytes. */
static guint
list_tracks (LrgMotorVehicle *self,
             gdouble        **out)
{
	guint n = 0, i, k;

	for (i = 0; i < self->n_axles; i++)
		for (k = 0; k < SIDES; k++)
		{
			Wheel *wheel = &self->axles[i].wheels[k];

			out[n++] = &wheel->track.x;
			out[n++] = &wheel->track.z;
			out[n++] = &wheel->track.work;
			out[n++] = &wheel->track.drag;
			out[n++] = &wheel->leans;
		}
	return n;
}

#define TRACKS (LRG_MOTOR_VEHICLE_AXLES * SIDES * 5)

/* Mounts that are bent: only written while one is. */
static gboolean
is_bent (LrgMotorVehicle *self)
{
	guint i, k, m;

	for (i = 0; i < self->n_axles; i++)
		for (k = 0; k < SIDES; k++)
			for (m = 0; m < 5; m++)
				if (self->axles[i].wheels[k].bent[m] != 0.0)
					return TRUE;
	return FALSE;
}

/* What it knows of others: only written while it is to feel them. */
static guint
list_others (LrgMotorVehicle *self,
             gdouble        **out)
{
	guint n = 0, m;

	for (m = 0; m < 3; m++)
	{
		out[n++] = &self->others.speed[m];
		out[n++] = &self->others.spin[m];
		out[n++] = &self->others.last[0][m];
		out[n++] = &self->others.last[1][m];
		out[n++] = &self->others.turns[0][m];
		out[n++] = &self->others.turns[1][m];
	}
	return n;
}

#define OTHERS 18

/* Axles whose middle lies on something: only written while one does. */
static gboolean
is_hung_up (LrgMotorVehicle *self)
{
	guint i;

	for (i = 0; i < self->n_axles; i++)
		if (self->axles[i].housing.leans[0] != 0.0 || self->axles[i].housing.leans[1] != 0.0)
			return TRUE;
	return FALSE;
}

static guint32
get_tracks (LrgMotorVehicle *self)
{
	guint32 bits = 0;
	guint   i, k;

	for (i = 0; i < self->n_axles; i++)
		for (k = 0; k < SIDES; k++)
			bits |= self->axles[i].wheels[k].track.on ? 1u << (SIDES * i + k) : 0u;
	return bits;
}

/* switches as bits */
static guint32
get_switches (LrgMotorVehicle *self)
{
	guint32 bits = 0;
	guint   i;

	bits |= self->controls.ignition ? 1u : 0u;
	bits |= self->controls.starter ? 2u : 0u;
	bits |= self->centre_locked ? 4u : 0u;
	bits |= self->low ? 8u : 0u;
	bits |= self->uses_fuel ? 16u : 0u;
	for (i = 0; i < self->n_axles; i++)
		bits |= self->axles[i].locked ? 256u << i : 0u;
	bits |= get_tracks (self) != 0 ? 32u : 0u;
	bits |= is_bent (self) ? 64u : 0u;
	bits |= self->others.on ? 1u << 16 : 0u;
	bits |= self->others.on && self->others.knows ? 1u << 17 : 0u;
	bits |= is_hung_up (self) ? 1u << 18 : 0u;
	return bits;
}

/* The parts of a vehicle that keep their own state, in one order. */
static guint
list_parts (LrgMotorVehicle *self,
            LrgSimStateful **out)
{
	guint n = 0, i, k;

	out[n++] = LRG_SIM_STATEFUL (self->engine);
	out[n++] = LRG_SIM_STATEFUL (self->gearbox);
	out[n++] = LRG_SIM_STATEFUL (self->train);
	out[n++] = LRG_SIM_STATEFUL (self->aids);
	for (i = 0; i < self->n_axles; i++)
	{
		out[n++] = LRG_SIM_STATEFUL (self->axles[i].suspension);
		for (k = 0; k < SIDES; k++)
			out[n++] = LRG_SIM_STATEFUL (self->axles[i].wheels[k].tire);
	}
	return n;
}

#define PARTS (4 + LRG_MOTOR_VEHICLE_AXLES * 3)

static void
lrg_motor_vehicle_save_state (LrgSimStateful *stateful,
                              LrgStateBuffer *buffer)
{
	LrgMotorVehicle *self = LRG_MOTOR_VEHICLE (stateful);
	LrgSimStateful  *parts[PARTS];
	gdouble         *numbers[NUMBERS];
	guint            i, n;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, self->n_axles);
	lrg_state_buffer_write_uint32 (buffer, get_switches (self));
	n = list_numbers (self, numbers);
	for (i = 0; i < n; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
	if (get_tracks (self) != 0)
	{
		gdouble *tracks[TRACKS];

		lrg_state_buffer_write_uint32 (buffer, get_tracks (self));
		n = list_tracks (self, tracks);
		for (i = 0; i < n; i++)
			lrg_state_buffer_write_double (buffer, *tracks[i]);
	}
	if (is_bent (self))
		for (i = 0; i < self->n_axles * SIDES * 5; i++)
			lrg_state_buffer_write_double (buffer, self->axles[i / (SIDES * 5)].wheels[i / 5 % SIDES].bent[i % 5]);
	if (self->others.on)
	{
		gdouble *others[OTHERS];

		n = list_others (self, others);
		for (i = 0; i < n; i++)
			lrg_state_buffer_write_double (buffer, *others[i]);
	}
	if (is_hung_up (self))
		for (i = 0; i < self->n_axles * 2; i++)
			lrg_state_buffer_write_double (buffer, self->axles[i / 2].housing.leans[i % 2]);
	n = list_parts (self, parts);
	for (i = 0; i < n; i++)
		lrg_sim_stateful_save_state (parts[i], buffer);
}

/* All of it, or nothing: the parts are read into a second vehicle first. */
static gboolean
lrg_motor_vehicle_load_state (LrgSimStateful  *stateful,
                              LrgStateBuffer  *buffer,
                              GError         **error)
{
	LrgMotorVehicle           *self = LRG_MOTOR_VEHICLE (stateful);
	const guint32              version = lrg_state_buffer_read_uint32 (buffer);
	const guint32              n_axles = lrg_state_buffer_read_uint32 (buffer);
	const guint32              bits = lrg_state_buffer_read_uint32 (buffer);
	g_autoptr(LrgMotorVehicle) next = NULL;
	LrgSimStateful            *parts[PARTS];
	gdouble                   *numbers[NUMBERS], *mine[NUMBERS], *tracks[TRACKS];
	gboolean                   sane;
	guint                      i, k, n;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || n_axles != self->n_axles)
	{
		g_set_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE,
		             "The state is not of this vehicle: version %u and %u axles, not %u and %u", version, n_axles, STATE_VERSION, self->n_axles);
		return FALSE;
	}
	next = lrg_motor_vehicle_new (&self->spec, error);
	if (next == NULL)
		return FALSE;
	n = list_numbers (next, numbers);
	for (i = 0, sane = TRUE; i < n; i++)
	{
		*numbers[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && fabs (*numbers[i]) <= 1e12;
	}
	if ((bits & 32u) != 0)
	{
		const guint32 on = lrg_state_buffer_read_uint32 (buffer);

		n = list_tracks (next, tracks);
		for (i = 0; i < n; i++)
		{
			*tracks[i] = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (*tracks[i]) <= 1e12;
		}
		sane = sane && on != 0 && on >> (SIDES * n_axles) == 0;
		for (i = 0; i < n_axles; i++)
			for (k = 0; k < SIDES; k++)
				next->axles[i].wheels[k].track.on = (on >> (SIDES * i + k) & 1u) != 0;
	}
	if ((bits & 64u) != 0)
		for (i = 0; i < n_axles * SIDES * 5; i++)
		{
			gdouble *bent = &next->axles[i / (SIDES * 5)].wheels[i / 5 % SIDES].bent[i % 5];

			*bent = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (*bent) <= (i % 5 < 3 ? MOST_BENT : MOST_TWISTED);
		}
	if ((bits & 1u << 16) != 0)
	{
		gdouble *others[OTHERS];

		n = list_others (next, others);
		for (i = 0; i < n; i++)
		{
			*others[i] = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (*others[i]) <= 1e6;
		}
		next->others.on = TRUE;
		next->others.knows = (bits & 1u << 17) != 0;
	}
	else
		sane = sane && (bits & 1u << 17) == 0;
	if ((bits & 1u << 18) != 0)
		for (i = 0; i < n_axles * 2; i++)
		{
			gdouble *leans = &next->axles[i / 2].housing.leans[i % 2];

			*leans = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (*leans) <= 2.0 * HOUSING_LEAN && (*leans == 0.0 || self->spec.axles[i / 2].housing > 0.0);
		}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = sane && is_between (next->controls.throttle, 0.0, 1.0) && is_between (next->controls.brake, 0.0, 1.0) &&
	       is_between (next->controls.clutch, 0.0, 1.0) && is_between (next->controls.steer, -1.0, 1.0) &&
	       is_between (next->controls.hand_brake, 0.0, 1.0) && is_between (next->steer, -1.0, 1.0) && is_between (next->helped, -2.0, 2.0) && is_between (next->fuel, 0.0, self->spec.tank) && is_between (next->charge, 0.0, 1.0);
	for (i = 0; i < n_axles; i++)
		for (k = 0; k < SIDES; k++)
			sane = sane && is_between (next->axles[i].wheels[k].share, 0.0, 1.0) && fabs (next->axles[i].did.height[k]) <= 10.0;
	if (!sane || (bits & ~(127u | 7u << 16 | (((1u << n_axles) - 1u) << 8))) != 0)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "The state of a vehicle is damaged");
		return FALSE;
	}
	n = list_parts (next, parts);
	for (i = 0; i < n; i++)
		if (!lrg_sim_stateful_load_state (parts[i], buffer, error))
			return FALSE;

	/* it is good: take it over */
	n = list_numbers (self, mine);
	for (i = 0; i < n; i++)
		*mine[i] = *numbers[i];
	for (i = 0; i < n_axles; i++)
		for (k = 0; k < SIDES; k++)
		{
			self->axles[i].wheels[k].track = next->axles[i].wheels[k].track;
			self->axles[i].wheels[k].leans = next->axles[i].wheels[k].leans;
			memcpy (self->axles[i].wheels[k].bent, next->axles[i].wheels[k].bent, sizeof self->axles[i].wheels[k].bent);
		}
	for (i = 0; i < n_axles; i++)
		memcpy (self->axles[i].housing.leans, next->axles[i].housing.leans, sizeof self->axles[i].housing.leans);
	self->others = next->others;
	self->controls.ignition = (bits & 1u) != 0;
	self->controls.starter = (bits & 2u) != 0;
	self->centre_locked = (bits & 4u) != 0;
	self->low = (bits & 8u) != 0;
	self->uses_fuel = (bits & 16u) != 0;
	for (i = 0; i < n_axles; i++)
		self->axles[i].locked = (bits & (256u << i)) != 0;
	/* into the parts that are there: others may hold them */
	{
		g_autoptr(LrgStateBuffer) copy = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) again = NULL;
		g_autoptr(GBytes)         bytes = NULL;

		n = list_parts (next, parts);
		for (i = 0; i < n; i++)
			lrg_sim_stateful_save_state (parts[i], copy);
		bytes = g_bytes_new (lrg_state_buffer_get_data (copy, NULL), lrg_state_buffer_get_size (copy));
		again = lrg_state_buffer_new_from_bytes (bytes);
		n = list_parts (self, parts);
		for (i = 0; i < n; i++)
			if (!lrg_sim_stateful_load_state (parts[i], again, error))
				return FALSE;
	}
	lrg_combustion_read (self->engine, &self->engine_did);
	lrg_gearbox_read (self->gearbox, &self->gearbox_did);
	self->stepped = FALSE;
	steer_wheels (self);
	{
		Body body;

		if (read_body (self, &body))
			tell (self, &body);
	}
	return TRUE;
}

static void
lrg_motor_vehicle_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_motor_vehicle_get_state_id;
	iface->save_state = lrg_motor_vehicle_save_state;
	iface->load_state = lrg_motor_vehicle_load_state;
}

/* =================================================================== * Another setup
 * ========================================================================== */

static gdouble
get_speed (LrgMotorVehicle *self,
           guint            shaft)
{
	LrgDriveShaft is;

	return lrg_drive_train_get_shaft (self->train, shaft, &is) ? is.speed : 0.0;
}

/* Turns of the output shaft for one of the first driven wheel. */
static gdouble
get_final (const LrgMotorVehicle *self)
{
	guint i;

	for (i = 0; i < self->n_axles; i++)
		if (self->spec.axles[i].driven)
			return self->spec.axles[i].ratio;
	return 1.0;
}

gboolean
_lrg_motor_vehicle_take_over (LrgMotorVehicle  *self,
                              LrgMotorVehicle  *was,
                              GError          **error)
{
	const LrgMotorVehicleSpec *old = &was->spec, *spec = &self->spec;
	gdouble                   *mine[NUMBERS], *theirs[NUMBERS], *other[OTHERS], *others[OTHERS];
	gdouble                    faster, before, now;
	gboolean                   same = self->n_axles == was->n_axles && spec->power == old->power && spec->gearbox.kind == old->gearbox.kind &&
	                                  spec->gearbox.n_forward == old->gearbox.n_forward && spec->gearbox.n_reverse == old->gearbox.n_reverse;
	guint                      i, k, n;

	for (i = 0; same && i < self->n_axles; i++)
		same = spec->axles[i].driven == old->axles[i].driven && spec->axles[i].suspension.kind == old->axles[i].suspension.kind;
	if (!same)
	{
		g_set_error_literal (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE, "This is another vehicle, and not another setup of the same");
		return FALSE;
	}
	n = list_numbers (self, mine);
	(void) list_numbers (was, theirs);
	for (i = 0; i < n; i++)
		*mine[i] = *theirs[i];
	self->fuel = MIN (self->fuel, spec->tank);
	n = list_others (self, other);
	(void) list_others (was, others);
	for (i = 0; i < n; i++)
		*other[i] = *others[i];
	self->others.on = was->others.on;
	self->others.knows = was->others.knows;
	self->controls = was->controls;
	self->uses_fuel = was->uses_fuel;
	self->starter_strength = was->starter_strength;
	self->clutch_strength = was->clutch_strength;
	self->battery_load = was->battery_load;
	memcpy (self->accessories, was->accessories, sizeof self->accessories);
	self->along = was->along;
	self->across = was->across;
	self->layers = was->layers;

	_lrg_combustion_take_over (self->engine, was->engine);
	_lrg_gearbox_take_over (self->gearbox, was->gearbox);
	_lrg_drive_aids_take_over (self->aids, was->aids);
	for (i = 0; i < self->n_axles; i++)
	{
		Axle *axle = &self->axles[i], *last = &was->axles[i];

		_lrg_suspension_take_over (axle->suspension, last->suspension);
		axle->lining = last->lining;
		memcpy (axle->housing.leans, last->housing.leans, sizeof axle->housing.leans);
		/* locks that somebody let go stay so, if they are still locks */
		if (spec->axles[i].sharing.kind == LRG_MOTOR_SPLIT_LOCKED && old->axles[i].sharing.kind == LRG_MOTOR_SPLIT_LOCKED)
			(void) lrg_motor_vehicle_set_locked (self, i, last->locked);
		for (k = 0; k < SIDES; k++)
		{
			Wheel *wheel = &axle->wheels[k], *had = &last->wheels[k];

			_lrg_tire_take_over (wheel->tire, had->tire, spec->axles[i].pressure != old->axles[i].pressure);
			wheel->track = had->track;
			wheel->leans = had->leans;
			memcpy (wheel->bent, had->bent, sizeof wheel->bent);
			wheel->did = had->did;
			wheel->now = had->now;
			set_speed (self, wheel->shaft, get_speed (was, had->shaft));
		}
	}
	if (spec->centre.kind == LRG_MOTOR_SPLIT_LOCKED && old->centre.kind == LRG_MOTOR_SPLIT_LOCKED)
		(void) lrg_motor_vehicle_set_locked (self, LRG_MOTOR_VEHICLE_CENTRE, was->centre_locked);
	(void) lrg_motor_vehicle_set_low (self, was->low);

	/* The wheels turn as before, so what is ahead of them turns by the new ratios; that gears
	 * meet at once is what a pit stop is for. */
	faster = get_final (self) / get_final (was);
	set_speed (self, self->crank, get_speed (was, was->crank));
	for (i = 2; i < self->n_lengthwise; i++)
		set_speed (self, self->lengthwise[i], faster * get_speed (was, was->lengthwise[MIN (i, was->n_lengthwise - 1)]));
	before = lrg_gearbox_spec_get_ratio (&old->gearbox, was->gearbox_did.gear);
	now = lrg_gearbox_spec_get_ratio (&spec->gearbox, was->gearbox_did.gear);
	set_speed (self, self->input, get_speed (was, was->input) * (before != 0.0 ? faster * now / before : 1.0));
	/* one without a clutch turns with it */
	if (spec->power == LRG_MOTOR_POWER_ELECTRIC)
		set_speed (self, self->crank, get_speed (self, self->input));

	lrg_combustion_read (self->engine, &self->engine_did);
	lrg_gearbox_read (self->gearbox, &self->gearbox_did);
	self->reading = was->reading;
	steer_wheels (self);
	return TRUE;
}
