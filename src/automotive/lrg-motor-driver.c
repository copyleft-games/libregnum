/* lrg-motor-driver.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody who drives.
 *
 * Steering is pure pursuit (Coulter, "Implementation of the pure pursuit path tracking
 * algorithm", CMU-RI-TR-92-01, 1992): the circle that leads from here to a point of the line
 * some way ahead.  It starts in the direction the car goes, not in the one it points to, so a
 * car that slides is steered against its slide.  What the car turns less than it was asked to
 * is learned and added, since no driver knows how much a car understeers.
 *
 * Backing up with a trailer: the trailer is to follow a circle, for which it has to be folded
 * by a certain angle; the vehicle steers so that it folds by that.  With v the speed, L and M
 * the wheelbases of vehicle and trailer, h how far the coupling is behind the last axles, and
 * g how far the vehicle points to the right of the trailer:
 *
 *   M trailer' = v sin g - h vehicle' cos g,   vehicle' = v tan(steer) / L
 *
 * Nothing here is random and nothing is learned that is not in the state, so two machines
 * drive alike.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../physics/lrg-contact-solver.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-motor-driver.h"

#define STATE_VERSION 1u
#define GRAVITY    9.80665
#define LOOK_TIME  0.55         /* s that it looks ahead for the wheel */
#define REACTS     0.20         /* s that it looks ahead for the pedals */
#define USEFUL     0.17         /* rad at which front tires pull most, about */
#define BIG        1e6

/* a slide: found by hand with examples/corner-drift.c on dry asphalt */
#define SLIDE_ANGLE  0.52       /* rad that the car points into the bend */
#define SLIDE_PULL   7.8        /* m/s2 that it takes the bend with */
#define SLIDE_TIGHT  45.0       /* m: a wider bend is driven with grip */
#define SLIDE_PULLS  0.70       /* s of the hand brake in one bend at most */

struct _LrgMotorDriver
{
	GObject             parent_instance;
	LrgMotorDriverSpec  spec;
	LrgDriveLine       *line;
	LrgMotorVehicle    *trailer;
	gdouble             hitch;
	gdouble             pin;
	LrgMotorDriverJob   job;

	/* what it remembers */
	LrgMotorDriverState state;
	gdouble             distance;   /* less than 0: it has to look for its place */
	gdouble             right;
	gdouble             goal;
	guint               laps;
	gboolean            short_of;    /* of the beginning of a round: to cross it is none yet */
	gdouble             fold;
	gdouble             gap;
	gdouble             ahead_speed;
	gdouble             learned;    /* 1/m more than asked for */
	gdouble             pushes;     /* of the throttle, what the hill and the air take; less than 0: of the brake */
	gdouble             steer;
	gdouble             pulled;     /* s of the hand brake */
	gdouble             stands;     /* s without getting on */
	gdouble             frees;      /* s left of rocking */
	guint               tried;
	gdouble             grips;      /* s since a wheel spun */
	gboolean            locked;
};

/* what somebody sees and feels of a vehicle; the right of a direction (x, z) is (-z, x) */
typedef struct
{
	gdouble at[2];                  /* x and z of its origin */
	gdouble centre[2];              /* of its balance point */
	gdouble way[2];                 /* where it points */
	gdouble ahead;                  /* m/s */
	gdouble aside;                  /* m/s to the right */
	gdouble turning;                /* rad/s to the right */
	gdouble light;                  /* 1/kg */
	gdouble spins;                  /* how much faster than the ground a driven wheel turns, 0.1: a tenth */
} Look;

/* what it has under it */
typedef struct
{
	gdouble rear;                   /* m, the middle of the axles that do not steer */
	gdouble front;                  /* m, of those that do */
	gdouble base;                   /* m between the two */
	gdouble most_steer;             /* rad */
	gdouble brakes;                 /* N with the pedal down */
} Car;

static void lrg_motor_driver_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_QUARK (lrg-motor-driver-error-quark, lrg_motor_driver_error)
G_DEFINE_FINAL_TYPE_WITH_CODE (LrgMotorDriver, lrg_motor_driver, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_motor_driver_stateful_init))

GType
lrg_motor_driver_job_get_type (void)
{
	static gsize            type = 0;
	static const GEnumValue values[] = {
		{ LRG_MOTOR_DRIVER_JOB_REST, "LRG_MOTOR_DRIVER_JOB_REST", "rest" },
		{ LRG_MOTOR_DRIVER_JOB_FOLLOW, "LRG_MOTOR_DRIVER_JOB_FOLLOW", "follow" },
		{ LRG_MOTOR_DRIVER_JOB_DRIFT, "LRG_MOTOR_DRIVER_JOB_DRIFT", "drift" },
		{ LRG_MOTOR_DRIVER_JOB_REVERSE, "LRG_MOTOR_DRIVER_JOB_REVERSE", "reverse" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type))
		g_once_init_leave (&type, g_enum_register_static ("LrgMotorDriverJob", values));
	return (GType) type;
}

GType
lrg_motor_driver_state_get_type (void)
{
	static gsize            type = 0;
	static const GEnumValue values[] = {
		{ LRG_MOTOR_DRIVER_STATE_RESTS, "LRG_MOTOR_DRIVER_STATE_RESTS", "rests" },
		{ LRG_MOTOR_DRIVER_STATE_DRIVES, "LRG_MOTOR_DRIVER_STATE_DRIVES", "drives" },
		{ LRG_MOTOR_DRIVER_STATE_WAITS, "LRG_MOTOR_DRIVER_STATE_WAITS", "waits" },
		{ LRG_MOTOR_DRIVER_STATE_FREES, "LRG_MOTOR_DRIVER_STATE_FREES", "frees" },
		{ LRG_MOTOR_DRIVER_STATE_SHUNTS, "LRG_MOTOR_DRIVER_STATE_SHUNTS", "shunts" },
		{ LRG_MOTOR_DRIVER_STATE_ARRIVED, "LRG_MOTOR_DRIVER_STATE_ARRIVED", "arrived" },
		{ LRG_MOTOR_DRIVER_STATE_STUCK, "LRG_MOTOR_DRIVER_STATE_STUCK", "stuck" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type))
		g_once_init_leave (&type, g_enum_register_static ("LrgMotorDriverState", values));
	return (GType) type;
}

/* ==== how somebody drives ==== */

void
lrg_motor_driver_spec_init (LrgMotorDriverSpec *spec)
{
	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	spec->aside = 3.0;
	spec->faster = 2.5;
	spec->slower = 3.5;
	spec->most = 25.0;
	spec->backward = 1.5;
	spec->gap = 4.0;
	spec->headway = 1.2;
	spec->locks = TRUE;
	spec->tries = 6u;
}

gboolean
lrg_motor_driver_spec_check (const LrgMotorDriverSpec  *spec,
                             GError                   **error)
{
	const struct { const gchar *name; gdouble is, least, most; } parts[] = {
		{ "aside", spec != NULL ? spec->aside : 0.0, 0.1, 100.0 },
		{ "faster", spec != NULL ? spec->faster : 0.0, 0.1, 100.0 },
		{ "slower", spec != NULL ? spec->slower : 0.0, 0.1, 100.0 },
		{ "most", spec != NULL ? spec->most : 0.0, 0.1, 200.0 },
		{ "backward", spec != NULL ? spec->backward : 0.0, 0.1, 10.0 },
		{ "gap", spec != NULL ? spec->gap : 0.0, 0.0, 1000.0 },
		{ "headway", spec != NULL ? spec->headway : 0.0, 0.0, 60.0 }
	};
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
		if (!(parts[i].is >= parts[i].least && parts[i].is <= parts[i].most))
		{
			g_set_error (error, LRG_MOTOR_DRIVER_ERROR, LRG_MOTOR_DRIVER_ERROR_SPEC, "%s is %g: it has to be from %g to %g",
			             parts[i].name, parts[i].is, parts[i].least, parts[i].most);
			return FALSE;
		}
	return TRUE;
}

LrgMotorDriver *
lrg_motor_driver_new (const LrgMotorDriverSpec  *spec,
                      GError                   **error)
{
	LrgMotorDriver *self;

	g_return_val_if_fail (spec != NULL, NULL);

	if (!lrg_motor_driver_spec_check (spec, error))
		return NULL;
	self = (LrgMotorDriver *) g_object_new (LRG_TYPE_MOTOR_DRIVER, NULL);
	self->spec = *spec;
	return self;
}

void
lrg_motor_driver_get_spec (LrgMotorDriver     *self,
                           LrgMotorDriverSpec *out)
{
	g_return_if_fail (LRG_IS_MOTOR_DRIVER (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

static void
plan (LrgMotorDriver *self)
{
	if (self->line != NULL)
		lrg_drive_line_plan (self->line, self->spec.aside, self->spec.faster, self->spec.slower, self->spec.most);
}

gboolean
lrg_motor_driver_set_spec (LrgMotorDriver            *self,
                           const LrgMotorDriverSpec  *spec,
                           GError                   **error)
{
	g_return_val_if_fail (LRG_IS_MOTOR_DRIVER (self), FALSE);
	g_return_val_if_fail (spec != NULL, FALSE);

	if (!lrg_motor_driver_spec_check (spec, error))
		return FALSE;
	self->spec = *spec;
	plan (self);
	return TRUE;
}

/* begins anew: whatever it did before is forgotten */
static void
begin (LrgMotorDriver *self)
{
	const gboolean goes = self->line != NULL && self->job != LRG_MOTOR_DRIVER_JOB_REST;

	self->state = goes ? LRG_MOTOR_DRIVER_STATE_DRIVES : LRG_MOTOR_DRIVER_STATE_RESTS;
	self->distance = -1.0;
	self->right = 0.0;
	self->goal = 0.0;
	self->laps = 0;
	self->short_of = FALSE;
	self->learned = 0.0;
	self->pushes = 0.0;
	self->pulled = 0.0;
	self->stands = 0.0;
	self->frees = 0.0;
	self->tried = 0;
}

void
lrg_motor_driver_set_line (LrgMotorDriver *self,
                           LrgDriveLine   *line)
{
	g_return_if_fail (LRG_IS_MOTOR_DRIVER (self));
	g_return_if_fail (line == NULL || LRG_IS_DRIVE_LINE (line));

	line = line != NULL ? lrg_drive_line_copy (line) : NULL;
	g_clear_object (&self->line);
	self->line = line;
	plan (self);
	begin (self);
}

LrgDriveLine *
lrg_motor_driver_get_line (LrgMotorDriver *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_DRIVER (self), NULL);

	return self->line;
}

void
lrg_motor_driver_set_job (LrgMotorDriver    *self,
                          LrgMotorDriverJob  job)
{
	g_return_if_fail (LRG_IS_MOTOR_DRIVER (self));
	g_return_if_fail (job <= LRG_MOTOR_DRIVER_JOB_REVERSE);

	if (job == self->job)
		return;
	self->job = job;
	begin (self);
}

LrgMotorDriverJob
lrg_motor_driver_get_job (LrgMotorDriver *self)
{
	g_return_val_if_fail (LRG_IS_MOTOR_DRIVER (self), LRG_MOTOR_DRIVER_JOB_REST);

	return self->job;
}

void
lrg_motor_driver_set_ahead (LrgMotorDriver *self,
                            gdouble         gap,
                            gdouble         speed)
{
	g_return_if_fail (LRG_IS_MOTOR_DRIVER (self));
	g_return_if_fail (!isnan (gap) && isfinite (speed));

	self->gap = gap < 0.0 ? -1.0 : MIN (gap, BIG);
	self->ahead_speed = gap < 0.0 ? 0.0 : CLAMP (speed, -BIG, BIG);
}

void
lrg_motor_driver_set_trailer (LrgMotorDriver  *self,
                              LrgMotorVehicle *trailer,
                              gdouble          hitch,
                              gdouble          pin)
{
	g_return_if_fail (LRG_IS_MOTOR_DRIVER (self));
	g_return_if_fail (trailer == NULL || LRG_IS_MOTOR_VEHICLE (trailer));
	g_return_if_fail (isfinite (hitch) && isfinite (pin));

	g_set_object (&self->trailer, trailer);
	self->hitch = hitch;
	self->pin = pin;
	if (trailer == NULL)
		self->fold = 0.0;
}

void
lrg_motor_driver_read (LrgMotorDriver        *self,
                       LrgMotorDriverReading *out)
{
	g_return_if_fail (LRG_IS_MOTOR_DRIVER (self));
	g_return_if_fail (out != NULL);

	memset (out, 0, sizeof *out);
	out->state = self->state;
	out->distance = MAX (self->distance, 0.0);
	out->right = self->right;
	out->goal = self->goal;
	out->laps = self->laps;
	out->fold = self->fold;
}

/* ==== looking ==== */

static gboolean
look_at (LrgMotorVehicle *vehicle,
         Look            *look)
{
	LrgDynamicsWorld *world = NULL;
	const guint       body = lrg_motor_vehicle_get_body (vehicle, &world);
	LrgSolverBody     is;
	gdouble           x, y, z, w, ax, az, size, up[3], to[3];

	if (world == NULL || !lrg_dynamics_world_get_solver_body (world, body, &is, NULL) || !(is.inv_mass > 0.0f))
		return FALSE;
	x = (gdouble) is.orientation[0];
	y = (gdouble) is.orientation[1];
	z = (gdouble) is.orientation[2];
	w = (gdouble) is.orientation[3];
	/* its +X, seen from above; one that stands on its nose points nowhere */
	ax = 1.0 - 2.0 * (y * y + z * z);
	az = 2.0 * (x * z - y * w);
	size = sqrt (ax * ax + az * az);
	look->way[0] = size > 1e-6 ? ax / size : 1.0;
	look->way[1] = size > 1e-6 ? az / size : 0.0;
	/* from the balance point back to the origin: turned by the body */
	to[0] = -(gdouble) is.com_local[0];
	to[1] = -(gdouble) is.com_local[1];
	to[2] = -(gdouble) is.com_local[2];
	up[0] = 2.0 * (y * to[2] - z * to[1]);
	up[1] = 2.0 * (z * to[0] - x * to[2]);
	up[2] = 2.0 * (x * to[1] - y * to[0]);
	look->centre[0] = (gdouble) is.position[0];
	look->centre[1] = (gdouble) is.position[2];
	look->at[0] = look->centre[0] + to[0] + w * up[0] + (y * up[2] - z * up[1]);
	look->at[1] = look->centre[1] + to[2] + w * up[2] + (x * up[1] - y * up[0]);
	look->ahead = (gdouble) is.linear_velocity[0] * look->way[0] + (gdouble) is.linear_velocity[2] * look->way[1];
	look->aside = -(gdouble) is.linear_velocity[0] * look->way[1] + (gdouble) is.linear_velocity[2] * look->way[0];
	look->turning = -(gdouble) is.angular_velocity[1];
	look->light = (gdouble) is.inv_mass;
	look->spins = 0.0;
	return TRUE;
}

static void
measure_car (const LrgMotorVehicleSpec *spec,
             Car                       *car)
{
	gdouble rear = 0.0, front = 0.0;
	guint   n_rear = 0, n_front = 0, i;

	memset (car, 0, sizeof *car);
	for (i = 0; i < spec->n_axles; i++)
	{
		const LrgMotorAxleSpec *axle = &spec->axles[i];

		car->brakes += 2.0 * axle->brake / MAX (axle->tire.rim_radius + axle->tire.sidewall, 0.05);
		car->most_steer = MAX (car->most_steer, axle->steer);
		if (axle->steer > 0.0)
		{
			front += axle->along;
			n_front++;
		}
		else if (axle->steer == 0.0)
		{
			rear += axle->along;
			n_rear++;
		}
	}
	if (n_front == 0)
	{
		front = spec->axles[0].along;
		n_front = 1u;
	}
	/* one that steers with all its axles turns about the middle between them */
	if (n_rear == 0)
	{
		rear = 0.5 * (spec->axles[0].along + spec->axles[spec->n_axles - 1u].along);
		n_rear = 1u;
	}
	car->rear = rear / n_rear;
	car->front = front / n_front;
	car->base = MAX (car->front - car->rear, 0.5);
}

/* a circle from @at in the direction @way through a point of the line: 1/m, to the right */
static gdouble
aim (LrgMotorDriver *self,
     const gdouble  *at,
     const gdouble  *way,
     gdouble         further)
{
	LrgDriveLinePoint to;
	gdouble           off[2], square;

	lrg_drive_line_sample (self->line, self->distance + further, &to);
	off[0] = to.position[0] - at[0];
	off[1] = to.position[2] - at[1];
	if (!lrg_drive_line_get_closed (self->line) && self->distance + further > lrg_drive_line_get_length (self->line))
	{
		/* beyond its end it goes straight on */
		const gdouble more = self->distance + further - lrg_drive_line_get_length (self->line);

		off[0] += more * to.way[0];
		off[1] += more * to.way[2];
	}
	square = off[0] * off[0] + off[1] * off[1];
	return square > 1e-6 ? 2.0 * (off[1] * way[0] - off[0] * way[1]) / square : 0.0;
}

/* how the bend in the direction @way and so on comes about at the front wheels, in rad */
static void
turn_wheel (LrgMotorDriver   *self,
            const Car        *car,
            gdouble           angle,
            gdouble           delta,
            LrgMotorControls *controls)
{
	const gdouble goal = car->most_steer > 0.0 ? CLAMP (angle / car->most_steer, -1.0, 1.0) : 0.0;
	/* hands need two thirds of a second from the middle to a stop */
	const gdouble most = 1.5 * delta;

	self->steer += CLAMP (goal - self->steer, -most, most);
	controls->steer = self->steer;
}

/* ==== what a driver does ==== */

/* pedals for a speed: @wants m/s, and m/s2 that the line asks for beside that */
static void
work_pedals (LrgMotorDriver   *self,
             const Look       *look,
             const Car        *car,
             gdouble           is,
             gdouble           wants,
             gdouble           faster,
             gdouble           delta,
             LrgMotorControls *controls)
{
	const gdouble off = wants - is;
	const gdouble brakes = MAX (car->brakes * look->light, 1.0);
	const gdouble pull = CLAMP (faster + 1.2 * off, -1.5 * self->spec.slower - 2.0, self->spec.faster);

	controls->throttle = 0.0;
	controls->brake = 0.0;
	if (wants <= 0.05)
	{
		self->pushes = 0.0;
		/* the last bit against an automatic gearbox that creeps */
		controls->brake = CLAMP (MAX (self->spec.slower, 2.0) / brakes, is < 0.8 ? 0.6 : 0.2, 1.0);
		return;
	}
	/* it rolls the wrong way, on a hill or drawn back by a strap: no gearbox takes a gear
	 * against that, so it is stopped first.  The foot remembers how much was needed. */
	if (is < -0.3)
	{
		controls->brake = CLAMP (-0.8 * is, 0.3, 1.0);
		return;
	}
	/* lifting the foot is enough for a little, when it goes fast */
	if (pull < -MIN (0.05 + 0.25 * wants, 0.8))
	{
		/* what the pedal does not do at first it is pressed more for */
		self->pushes = self->pushes > 0.0 ? MAX (self->pushes - delta, 0.0) : MAX (self->pushes + 0.30 * CLAMP (off, -2.0, 0.0) * delta, -0.6);
		controls->brake = CLAMP (-pull / brakes + MAX (-self->pushes, 0.0), 0.0, 1.0);
		return;
	}
	if (self->pushes < 0.0)
		self->pushes = MIN (self->pushes + 2.0 * delta, 0.0);
	else
		self->pushes = CLAMP (self->pushes + 0.30 * CLAMP (off, -2.0, 2.0) * delta, 0.0, 1.0);
	controls->throttle = CLAMP (0.10 * pull + MAX (self->pushes, 0.0) + 0.03, 0.0, 1.0);
	/* under way a wheel that spins is given less */
	if (is > 4.0 && look->spins > 0.10)
		controls->throttle *= CLAMP (1.0 - 4.0 * (look->spins - 0.10), 0.1, 1.0);
}

/* how fast to go behind somebody */
static gdouble
keep_behind (LrgMotorDriver *self,
             gdouble         is,
             gdouble         goal)
{
	const gdouble free = self->gap - self->spec.gap;
	gdouble       slow = MAX (self->ahead_speed, 0.0);

	if (self->gap < 0.0)
		return goal;
	if (free <= 0.0)
		return MIN (goal, slow > 1.0 ? 0.7 * slow : 0.0);
	/* no faster than can still be braked, and as fast as they are at the distance to keep */
	goal = MIN (goal, sqrt (slow * slow + 2.0 * 0.7 * self->spec.slower * free));
	return MIN (goal, MAX (slow + 0.5 * (free - self->spec.headway * is), 0.0) + 0.0);
}

/* how much the worst of the driven wheels spins */
static void
look_at_wheels (LrgMotorVehicle           *vehicle,
                const LrgMotorVehicleSpec *spec,
                Look                      *look)
{
	guint i, side;

	for (i = 0; i < spec->n_axles; i++)
		for (side = 0; spec->axles[i].driven && side < 2u; side++)
		{
			const gdouble radius = MAX (spec->axles[i].tire.rim_radius + spec->axles[i].tire.sidewall, 0.05);
			LrgMotorWheel wheel;

			if (lrg_motor_vehicle_get_wheel (vehicle, i, side, &wheel))
				look->spins = MAX (look->spins, (fabs (wheel.spin) * radius - fabs (look->ahead)) / MAX (fabs (look->ahead), 2.0));
		}
}

/* locks what can be locked once wheels spin, and lets go when they have gripped for a while */
static void
use_locks (LrgMotorDriver            *self,
           LrgMotorVehicle           *vehicle,
           const LrgMotorVehicleSpec *spec,
           const Look                *look,
           gdouble                    delta)
{
	gboolean wants = self->locked;
	guint    i;

	self->grips = look->spins > 0.5 ? 0.0 : MIN (self->grips + delta, 1000.0);
	if (!self->spec.locks)
		return;
	if (self->grips == 0.0 && fabs (look->ahead) < 5.0)
		wants = TRUE;
	else if (self->grips > 6.0 || fabs (look->ahead) > 9.0)
		wants = FALSE;
	if (wants == self->locked)
		return;
	self->locked = wants;
	for (i = 0; i < spec->n_axles; i++)
		(void) lrg_motor_vehicle_set_locked (vehicle, i, wants);
	(void) lrg_motor_vehicle_set_locked (vehicle, LRG_MOTOR_VEHICLE_CENTRE, wants);
	(void) lrg_motor_vehicle_set_low (vehicle, wants);
}

/* TRUE while it works its way out: then it has the pedals */
static gboolean
work_free (LrgMotorDriver   *self,
           const Look       *look,
           gdouble           delta,
           LrgMotorControls *controls,
           LrgGearboxMode   *mode)
{
	const gboolean asked = fabs (self->goal) > 0.8;

	if (self->frees > 0.0)
	{
		const gboolean back = self->frees > 1.6;

		self->frees = MAX (self->frees - delta, 0.0);
		self->state = LRG_MOTOR_DRIVER_STATE_FREES;
		*mode = back == (self->job != LRG_MOTOR_DRIVER_JOB_REVERSE) ? LRG_GEARBOX_MODE_REVERSE : LRG_GEARBOX_MODE_DRIVE;
		/* a moment on the brake while the lever moves */
		controls->brake = (back && self->frees > 3.4) || (!back && self->frees > 1.2) ? 0.6 : 0.0;
		controls->throttle = controls->brake > 0.0 ? 0.0 : 0.7;
		return TRUE;
	}
	if (self->spec.tries == 0)
		return FALSE;
	if (asked && fabs (look->ahead) < 0.25)
		self->stands += delta;
	else if (fabs (look->ahead) > 1.0)
	{
		self->stands = 0.0;
		/* a while of good going: the next hole is a new one */
		if (self->grips > 3.0)
			self->tried = 0;
	}
	if (self->stands < 4.0)
		return FALSE;
	self->stands = 0.0;
	if (++self->tried > self->spec.tries)
	{
		self->state = LRG_MOTOR_DRIVER_STATE_STUCK;
		return FALSE;
	}
	self->frees = 3.8;
	return FALSE;
}

/* the end of the line, or a round more */
static void
count_way (LrgMotorDriver *self,
           gdouble         before)
{
	const gdouble length = lrg_drive_line_get_length (self->line);

	if (!lrg_drive_line_get_closed (self->line))
		return;
	if (before < 0.0)
	{
		/* it stands before the start line: the first round begins there */
		self->short_of = self->distance > 0.5 * length;
		return;
	}
	if (before > 0.75 * length && self->distance < 0.25 * length)
	{
		if (!self->short_of)
			self->laps++;
		self->short_of = FALSE;
	}
	else if (before < 0.25 * length && self->distance > 0.75 * length)
	{
		if (self->laps > 0)
			self->laps--;
		else
			self->short_of = TRUE;
	}
	if (self->spec.laps > 0 && self->laps >= self->spec.laps)
		self->state = LRG_MOTOR_DRIVER_STATE_ARRIVED;
}

/* TRUE when a slide is on: then it has the wheel and the pedals. As the car sees it that
 * turns to the left; the other way round everything is mirrored. */
static gboolean
drift (LrgMotorDriver   *self,
       const Look       *look,
       const Car        *car,
       gdouble           v,
       gdouble           delta,
       LrgMotorControls *controls)
{
	const gdouble     slides = v > 2.0 ? lrg_det_atan2 (look->aside, MAX (look->ahead, 0.1)) : 0.0;
	LrgDriveLinePoint here, soon, then;
	gdouble           bend, side, slip, out, turning, wish, more, steer, fast;
	gboolean          pull;

	lrg_drive_line_sample (self->line, self->distance, &here);
	lrg_drive_line_sample (self->line, self->distance + 0.30 * v, &soon);
	lrg_drive_line_sample (self->line, self->distance + 0.55 * v, &then);
	bend = fabs (soon.bend) > fabs (here.bend) ? soon.bend : here.bend;
	bend = fabs (then.bend) > fabs (bend) ? then.bend : bend;
	/* it ends when the way ahead is straight */
	if (fabs (bend) < 1.0 / SLIDE_TIGHT || fabs (then.bend) < 0.4 * fabs (bend) || v < 5.0)
	{
		self->pulled = 0.0;
		return FALSE;
	}
	side = bend < 0.0 ? 1.0 : -1.0;
	bend = fabs (bend);
	slip = side * slides;
	out = side * self->right;
	turning = side * look->turning;
	fast = sqrt (SLIDE_PULL / bend);
	wish = SLIDE_ANGLE + CLAMP (out * 0.0215, -0.2, 0.2);
	more = wish - slip;
	steer = -more * 1.12 + slip * 0.98 - (turning + v * bend) * 0.30;
	/* found with a car whose wheels turn 0.6 rad */
	turn_wheel (self, car, side * steer * 0.6, 4.0 * delta, controls);
	controls->throttle = CLAMP (0.63 + more * 0.25 + (fast - v) * 0.86, 0.0, 1.0);
	controls->brake = 0.0;
	pull = slip < 0.17 * SLIDE_ANGLE && self->pulled < SLIDE_PULLS;
	controls->hand_brake = pull ? 1.0 : 0.0;
	if (pull)
		self->pulled += delta;
	self->goal = fast;
	return TRUE;
}

static void
follow (LrgMotorDriver   *self,
        const Look       *look,
        const Car        *car,
        gdouble           delta,
        LrgMotorControls *controls)
{
	const gdouble     v = sqrt (look->ahead * look->ahead + look->aside * look->aside);
	const gdouble     before = self->distance;
	const gdouble     length = lrg_drive_line_get_length (self->line);
	const gboolean    closed = lrg_drive_line_get_closed (self->line);
	LrgDriveLinePoint here, soon, later;
	gdouble           way[2], bend, turns, angle, front, further, goal;

	self->distance = lrg_drive_line_find (self->line, look->centre[0], look->centre[1], self->distance, &self->right);
	count_way (self, before);
	lrg_drive_line_sample (self->line, self->distance, &here);
	if (!closed && length - self->distance < 1.5 && v < 1.2)
		self->state = LRG_MOTOR_DRIVER_STATE_ARRIVED;
	if (self->state == LRG_MOTOR_DRIVER_STATE_ARRIVED)
	{
		self->goal = 0.0;
		work_pedals (self, look, car, look->ahead, 0.0, 0.0, delta, controls);
		return;
	}
	if (self->job == LRG_MOTOR_DRIVER_JOB_DRIFT && look->ahead > 0.0 && drift (self, look, car, v, delta, controls))
		return;

	/* where it goes; what hardly moves goes where it points */
	memcpy (way, look->way, sizeof way);
	if (v > 1.5 && look->ahead > 0.0)
	{
		const gdouble part = MIN ((v - 1.5) / 1.5, 1.0), aside = part * look->aside / look->ahead;
		const gdouble size = sqrt (1.0 + aside * aside);

		way[0] = (look->way[0] - aside * look->way[1]) / size;
		way[1] = (look->way[1] + aside * look->way[0]) / size;
	}
	further = MAX (LOOK_TIME * v, 1.3 * car->base) + 0.5 * fabs (self->right);
	bend = aim (self, look->centre, way, further);
	bend = CLAMP (bend, -1.0 / car->base, 1.0 / car->base);
	turns = v > 2.0 ? look->turning / v : bend;
	if (v > 3.0)
	{
		self->learned += CLAMP (bend - turns, -0.05, 0.05) * 1.2 * delta;
		self->learned = CLAMP (self->learned, -0.4 * fabs (bend) - 0.004, 0.4 * fabs (bend) + 0.004);
	}
	else
		self->learned *= MAX (1.0 - delta, 0.0);
	angle = lrg_det_atan (car->base * (bend + self->learned + 0.35 * CLAMP (bend - turns, -0.2, 0.2)));
	if (v > 4.0 && look->ahead > 0.0)
	{
		/* a rear axle that slides is steered after */
		const gdouble slides = lrg_det_atan2 (look->aside - look->turning * 0.5 * car->base, look->ahead);

		if (fabs (slides) > 0.07)
			angle += slides - copysign (0.07, slides);
		/* front tires that slide do not pull more when they are turned further */
		front = lrg_det_atan2 (look->aside + look->turning * 0.5 * car->base, look->ahead);
		angle = CLAMP (angle, front - USEFUL, front + USEFUL);
	}
	turn_wheel (self, car, angle, delta, controls);

	lrg_drive_line_sample (self->line, self->distance + REACTS * v, &soon);
	lrg_drive_line_sample (self->line, self->distance + REACTS * v + 2.0, &later);
	goal = MIN (soon.speed, here.speed + 2.0);
	/* beside the way it is slow */
	if (fabs (self->right) > 0.5 * here.width + 1.0)
		goal = MIN (goal, MAX (6.0, 0.4 * goal));
	/* an open line ends with a stop; the last bit is rolled */
	if (!closed)
		goal = MAX (goal, MIN (0.7, self->spec.most));
	goal = keep_behind (self, v, goal);
	/* behind somebody who stands it stands too, and goes on when there is room: who creeps up
	 * by the hand's breadth only digs in */
	if (self->gap >= 0.0 && self->ahead_speed < 0.5 && v < 1.0 && goal < (self->state == LRG_MOTOR_DRIVER_STATE_WAITS ? 1.0 : 0.6))
		goal = 0.0;
	self->goal = goal;
	if (goal < 0.3 && self->gap >= 0.0 && v < 1.0)
		self->state = LRG_MOTOR_DRIVER_STATE_WAITS;
	else if (self->state != LRG_MOTOR_DRIVER_STATE_STUCK)
		self->state = LRG_MOTOR_DRIVER_STATE_DRIVES;
	work_pedals (self, look, car, look->ahead, goal, goal < soon.speed ? 0.0 : (later.speed * later.speed - soon.speed * soon.speed) / 4.0, delta, controls);
}

/* rad between two directions, to the right */
static gdouble
angle_between (const gdouble *from,
               const gdouble *to)
{
	return lrg_det_atan2 (from[0] * to[1] - from[1] * to[0], from[0] * to[0] + from[1] * to[1]);
}

static void
reverse (LrgMotorDriver   *self,
         const Look       *look,
         const Car        *car,
         gdouble           delta,
         LrgMotorControls *controls,
         LrgGearboxMode   *mode)
{
	const gdouble     length = lrg_drive_line_get_length (self->line);
	const gdouble     before = self->distance;
	LrgDriveLinePoint here;
	Look              behind;
	Car               rest;
	gdouble           at[2], way[2], bend, angle, goal, further;
	gboolean          tows = FALSE;
	guint             k;

	memset (&rest, 0, sizeof rest);
	if (self->trailer != NULL && look_at (self->trailer, &behind))
	{
		LrgMotorVehicleSpec spec;

		lrg_motor_vehicle_get_spec (self->trailer, &spec);
		measure_car (&spec, &rest);
		/* from the pin to its axles; a trailer has no axle that steers */
		rest.base = MAX (self->pin - rest.rear, 0.5);
		self->fold = angle_between (behind.way, look->way);
		tows = TRUE;
	}
	for (k = 0; k < 2u; k++)
	{
		at[k] = tows ? behind.at[k] + rest.rear * behind.way[k] : look->at[k] + car->rear * look->way[k];
		way[k] = tows ? -behind.way[k] : -look->way[k];
	}
	self->distance = lrg_drive_line_find (self->line, at[0], at[1], self->distance, &self->right);
	count_way (self, before);
	lrg_drive_line_sample (self->line, self->distance, &here);
	if (!lrg_drive_line_get_closed (self->line) && length - self->distance < 0.4)
		self->state = LRG_MOTOR_DRIVER_STATE_ARRIVED;
	if (self->state == LRG_MOTOR_DRIVER_STATE_ARRIVED)
	{
		self->goal = 0.0;
		*mode = fabs (look->ahead) < 0.3 ? LRG_GEARBOX_MODE_NEUTRAL : LRG_GEARBOX_MODE_REVERSE;
		work_pedals (self, look, car, -look->ahead, 0.0, 0.0, delta, controls);
		return;
	}
	/* folded too far, or far beside the way: ahead again, until it is straight */
	if (self->state == LRG_MOTOR_DRIVER_STATE_SHUNTS)
	{
		if ((fabs (self->fold) < 0.10 && fabs (self->right) < 0.8) || self->distance < 0.5)
			self->state = LRG_MOTOR_DRIVER_STATE_DRIVES;
	}
	else if ((tows && fabs (self->fold) > 0.95) || (fabs (self->right) > 2.5 && self->distance > 4.0))
		self->state = LRG_MOTOR_DRIVER_STATE_SHUNTS;
	else if (self->state != LRG_MOTOR_DRIVER_STATE_STUCK)
		self->state = LRG_MOTOR_DRIVER_STATE_DRIVES;

	goal = MIN (self->spec.backward, MAX (here.speed, 0.4));
	if (self->state == LRG_MOTOR_DRIVER_STATE_SHUNTS)
	{
		bend = aim (self, look->centre, look->way, -(4.0 + 2.0 * car->base));
		angle = lrg_det_atan (car->base * bend);
		turn_wheel (self, car, angle, delta, controls);
		self->goal = goal;
		*mode = LRG_GEARBOX_MODE_DRIVE;
		work_pedals (self, look, car, look->ahead, goal, 0.0, delta, controls);
		return;
	}
	further = tows ? 0.8 * rest.base + 2.0 : 1.5 * car->base;
	bend = aim (self, at, way, further);
	if (tows)
	{
		/* behind it bends to the right when it is folded to the left */
		const gdouble s = lrg_det_sin (self->fold), c = lrg_det_cos (self->fold);
		const gdouble wish = CLAMP (-lrg_det_atan (rest.base * bend), -0.65, 0.65);
		const gdouble eager = 0.45;       /* 1/m: a third of the fault is left after 2.5 m */
		const gdouble lever = car->rear - self->hitch;
		const gdouble under = 1.0 / car->base + lever * c / (car->base * rest.base);

		angle = lrg_det_atan ((s / rest.base - eager * (wish - self->fold)) / MAX (under, 0.02));
	}
	else
		angle = -lrg_det_atan (car->base * bend);
	turn_wheel (self, car, angle, delta, controls);
	goal = keep_behind (self, MAX (-look->ahead, 0.0), goal);
	self->goal = -goal;
	*mode = LRG_GEARBOX_MODE_REVERSE;
	work_pedals (self, look, car, -look->ahead, goal, 0.0, delta, controls);
}

gboolean
lrg_motor_driver_step (LrgMotorDriver   *self,
                       LrgMotorVehicle  *vehicle,
                       gdouble           delta,
                       LrgMotorControls *controls,
                       LrgGearboxMode   *mode)
{
	LrgMotorVehicleSpec spec;
	LrgGearboxMode      lever = LRG_GEARBOX_MODE_DRIVE;
	Look                look;
	Car                 car;
	gboolean            there;

	g_return_val_if_fail (LRG_IS_MOTOR_DRIVER (self), FALSE);
	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE (vehicle), FALSE);
	g_return_val_if_fail (controls != NULL, FALSE);
	g_return_val_if_fail (delta > 0.0 && delta <= 1.0, FALSE);

	controls->clutch = 0.0;
	controls->hand_brake = 0.0;
	controls->throttle = 0.0;
	controls->brake = 0.0;
	there = look_at (vehicle, &look);
	if (!there || self->line == NULL || self->state == LRG_MOTOR_DRIVER_STATE_RESTS || self->state == LRG_MOTOR_DRIVER_STATE_STUCK)
	{
		if (self->state != LRG_MOTOR_DRIVER_STATE_STUCK)
			self->state = LRG_MOTOR_DRIVER_STATE_RESTS;
		if (there && self->line != NULL && self->job != LRG_MOTOR_DRIVER_JOB_REST && self->state == LRG_MOTOR_DRIVER_STATE_RESTS)
			self->state = LRG_MOTOR_DRIVER_STATE_DRIVES;
		else
		{
			self->goal = 0.0;
			controls->steer = self->steer;
			controls->brake = 0.6;
			controls->hand_brake = 1.0;
			lever = LRG_GEARBOX_MODE_NEUTRAL;
			if (there && fabs (look.ahead) > 0.5)
			{
				controls->hand_brake = 0.0;
				lever = look.ahead > 0.0 ? LRG_GEARBOX_MODE_DRIVE : LRG_GEARBOX_MODE_REVERSE;
			}
			if (mode != NULL)
				*mode = lever;
			return there;
		}
	}
	lrg_motor_vehicle_get_spec (vehicle, &spec);
	measure_car (&spec, &car);
	look_at_wheels (vehicle, &spec, &look);
	use_locks (self, vehicle, &spec, &look, delta);
	if (self->job == LRG_MOTOR_DRIVER_JOB_REVERSE)
		reverse (self, &look, &car, delta, controls, &lever);
	else
		follow (self, &look, &car, delta, controls);
	if (self->state == LRG_MOTOR_DRIVER_STATE_DRIVES || self->state == LRG_MOTOR_DRIVER_STATE_SHUNTS || self->state == LRG_MOTOR_DRIVER_STATE_FREES)
		(void) work_free (self, &look, delta, controls, &lever);
	/* a truck pushes through its brakes in first gear: out of gear for the last bit */
	if (self->state != LRG_MOTOR_DRIVER_STATE_FREES && fabs (self->goal) < 0.05 && fabs (look.ahead) < 1.2)
		lever = LRG_GEARBOX_MODE_NEUTRAL;
	if ((self->state == LRG_MOTOR_DRIVER_STATE_ARRIVED || self->state == LRG_MOTOR_DRIVER_STATE_WAITS) && fabs (look.ahead) < 0.3)
	{
		/* an automatic would creep */
		controls->brake = MAX (controls->brake, 0.5);
		if (self->state == LRG_MOTOR_DRIVER_STATE_ARRIVED)
		{
			controls->hand_brake = 1.0;
			lever = LRG_GEARBOX_MODE_NEUTRAL;
		}
	}
	if (mode != NULL)
		*mode = lever;
	return TRUE;
}

/* ==== state ==== */

static const gchar *
lrg_motor_driver_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "motor-driver";
}

#define NUMBERS 13u

/* all numbers of the state, in the order they are written, and what they can be */
static void
list_numbers (LrgMotorDriver *self,
              gdouble       **out)
{
	guint n = 0;

	out[n++] = &self->distance;
	out[n++] = &self->right;
	out[n++] = &self->goal;
	out[n++] = &self->fold;
	out[n++] = &self->gap;
	out[n++] = &self->ahead_speed;
	out[n++] = &self->learned;
	out[n++] = &self->pushes;
	out[n++] = &self->steer;
	out[n++] = &self->pulled;
	out[n++] = &self->stands;
	out[n++] = &self->frees;
	out[n++] = &self->grips;
}

static void
lrg_motor_driver_save_state (LrgSimStateful *stateful,
                             LrgStateBuffer *buffer)
{
	LrgMotorDriver *self = LRG_MOTOR_DRIVER (stateful);
	gdouble        *numbers[NUMBERS];
	guint           i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (guint32) self->job | (guint32) self->state << 4 | (self->locked ? 256u : 0u) | (self->short_of ? 512u : 0u));
	lrg_state_buffer_write_uint32 (buffer, self->laps);
	lrg_state_buffer_write_uint32 (buffer, self->tried);
	list_numbers (self, numbers);
	for (i = 0; i < NUMBERS; i++)
		lrg_state_buffer_write_double (buffer, *numbers[i]);
}

static gboolean
lrg_motor_driver_load_state (LrgSimStateful  *stateful,
                             LrgStateBuffer  *buffer,
                             GError         **error)
{
	LrgMotorDriver *self = LRG_MOTOR_DRIVER (stateful);
	const guint32   version = lrg_state_buffer_read_uint32 (buffer);
	const guint32   bits = lrg_state_buffer_read_uint32 (buffer);
	const guint32   laps = lrg_state_buffer_read_uint32 (buffer);
	const guint32   tried = lrg_state_buffer_read_uint32 (buffer);
	gdouble        *numbers[NUMBERS];
	gdouble         is[NUMBERS];
	gboolean        fits;
	guint           i;

	for (i = 0; i < NUMBERS; i++)
		is[i] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	fits = version == STATE_VERSION && bits < 1024u && (bits & 15u) <= LRG_MOTOR_DRIVER_JOB_REVERSE && (bits >> 4 & 15u) <= LRG_MOTOR_DRIVER_STATE_STUCK;
	for (i = 0; i < NUMBERS; i++)
		fits = fits && fabs (is[i]) <= 1e7;
	/* learned, pushes and steer have ends of their own */
	fits = fits && fabs (is[6]) <= 10.0 && fabs (is[7]) <= 1.0 && fabs (is[8]) <= 1.0 && is[9] >= 0.0 && is[10] >= 0.0 && is[11] >= 0.0 && is[12] >= 0.0;
	if (!fits)
	{
		g_set_error_literal (error, LRG_MOTOR_DRIVER_ERROR, LRG_MOTOR_DRIVER_ERROR_STATE, "This is not the state of a driver");
		return FALSE;
	}
	self->job = (LrgMotorDriverJob) (bits & 15u);
	self->state = (LrgMotorDriverState) (bits >> 4 & 15u);
	self->locked = (bits & 256u) != 0;
	self->short_of = (bits & 512u) != 0;
	self->laps = laps;
	self->tried = tried;
	list_numbers (self, numbers);
	for (i = 0; i < NUMBERS; i++)
		*numbers[i] = is[i];
	return TRUE;
}

static void
lrg_motor_driver_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_motor_driver_get_state_id;
	iface->save_state = lrg_motor_driver_save_state;
	iface->load_state = lrg_motor_driver_load_state;
}

static void
lrg_motor_driver_dispose (GObject *object)
{
	LrgMotorDriver *self = LRG_MOTOR_DRIVER (object);

	g_clear_object (&self->line);
	g_clear_object (&self->trailer);
	G_OBJECT_CLASS (lrg_motor_driver_parent_class)->dispose (object);
}

static void
lrg_motor_driver_class_init (LrgMotorDriverClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_motor_driver_dispose;
}

static void
lrg_motor_driver_init (LrgMotorDriver *self)
{
	lrg_motor_driver_spec_init (&self->spec);
	self->gap = -1.0;
	self->distance = -1.0;
}
