/* lrg-vehicle-bench.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A flat road without an end, and a driver who does the same each time.  Each test has a
 * world and a vehicle of its own, stands for a second first, and is a function that says what
 * the pedals and the wheel do for one step; work () goes from one to the next.
 *
 * The bend is ISO 4138 at a constant speed: the wheel is turned slowly further, and the
 * tires say when it is enough.  The sudden turn is ISO 7401, to the angle that has led to
 * 0.4 g in the bend.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "lrg-drive-aids.h"
#include "lrg-gearbox.h"
#include "lrg-motor-vehicle.h"
#include "lrg-vehicle-bench.h"

#define STEP       (1.0 / LRG_VEHICLE_BENCH_RATE)
#define GRAVITY    (9.81)
#define DEGREES    (180.0 / G_PI)
#define STANDS     (60)       /* steps with the brake on before anything */
#define QUARTER    (402.336)  /* m */
#define PATIENCE   (240.0)    /* s that it may take to a speed, or to the top */
#define SETTLES    (240)      /* steps in which it has to gain ... */
#define GAINS      (0.05)     /* m/s, or it is as fast as it gets */
#define STEADY     (300)      /* steps on a speed before it is measured there */
#define CRUISES    (900)      /* steps that are measured */
#define TURNS_IN   (0.8)      /* degrees/s at the front wheels: slow enough that all follows */
#define HOLDS      (30)       /* steps over which the g of a bend is taken */
#define SIDEWAYS   (0.35)     /* rad: it has spun, or is about to */
#define STEP_G     (0.4)
#define STEP_TIME  (240)      /* steps that a sudden turn is watched for */
#define PULLS      (48)       /* points of a gear */

typedef enum
{
	RUN_SPRINT,
	RUN_BRAKES,
	RUN_SKID_PAD,
	RUN_STEP_STEER,
	RUN_CRUISE,
	N_RUNS
} Run;

struct _LrgVehicleBench
{
	GObject               parent_instance;
	LrgMotorVehicleDef   *def;
	LrgMotorVehicleSpec   spec;
	LrgVehicleBenchSetup  setup;
	LrgVehicleBenchResult result;
	GArray               *points[N_RUNS];                 /* LrgVehicleBenchPoint */
	GArray               *pulls[LRG_GEARBOX_FORWARD];     /* LrgVehicleBenchPull */

	/* the run that is on */
	gboolean              busy;
	Run                   run;
	LrgDynamicsWorld     *world;
	LrgMotorVehicle      *car;
	guint                 body;
	guint                 step;       /* of the run, the standing left out */
	guint                 stood;
	guint                 since;      /* step at which its second part began, 0: not yet */
	gdouble               way;
	gdouble               asked;      /* throttle that a steady speed takes */
	gdouble               from;       /* a number that the run remembers */
	gdouble               nose;       /* rad up, */
	gdouble               rises;      /* and rad/s that it goes there */
	gdouble               lean;       /* cosine of how far it leans */
	gdouble               sideways;   /* rad that it goes beside its nose */
	gdouble               turning;    /* rad/s to the right */
	gdouble               steer_at_g; /* of all the wheel, 0: not known */
	GArray               *turns;      /* gdouble, rad/s after the wheel was turned */
	gdouble               used[2];    /* l and J when it began to be measured */
};

G_DEFINE_FINAL_TYPE (LrgVehicleBench, lrg_vehicle_bench, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-vehicle-bench-error-quark, lrg_vehicle_bench_error)

GType
lrg_vehicle_bench_tests_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GFlagsValue values[] = {
			{ LRG_VEHICLE_BENCH_SPRINT, "LRG_VEHICLE_BENCH_SPRINT", "sprint" },
			{ LRG_VEHICLE_BENCH_TOP_SPEED, "LRG_VEHICLE_BENCH_TOP_SPEED", "top-speed" },
			{ LRG_VEHICLE_BENCH_BRAKES, "LRG_VEHICLE_BENCH_BRAKES", "brakes" },
			{ LRG_VEHICLE_BENCH_SKID_PAD, "LRG_VEHICLE_BENCH_SKID_PAD", "skid-pad" },
			{ LRG_VEHICLE_BENCH_STEP_STEER, "LRG_VEHICLE_BENCH_STEP_STEER", "step-steer" },
			{ LRG_VEHICLE_BENCH_CRUISE, "LRG_VEHICLE_BENCH_CRUISE", "cruise" },
			{ LRG_VEHICLE_BENCH_ALL, "LRG_VEHICLE_BENCH_ALL", "all" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_flags_register_static ("LrgVehicleBenchTests", values));
	}
	return type;
}

/* ==========================================================================
 * The driver
 * ========================================================================== */

/* the nose, the lean and the way it goes, out of the body */
static void
look (LrgVehicleBench *self)
{
	gfloat  turn[4], goes[3], spins[3];
	gdouble x, y, z, w, ahead, aside, nose;

	(void) lrg_dynamics_world_get_orientation (self->world, self->body, turn, NULL);
	(void) lrg_dynamics_world_get_linear_velocity (self->world, self->body, goes, NULL);
	(void) lrg_dynamics_world_get_angular_velocity (self->world, self->body, spins, NULL);
	x = (gdouble) turn[0], y = (gdouble) turn[1], z = (gdouble) turn[2], w = (gdouble) turn[3];
	nose = lrg_det_asin (CLAMP (2.0 * (x * y + w * z), -1.0, 1.0));
	self->rises = (nose - self->nose) / STEP;
	self->nose = nose;
	self->lean = 1.0 - 2.0 * (x * x + z * z);
	/* where its nose points, on the ground, and how fast it goes along and beside that */
	ahead = (1.0 - 2.0 * (y * y + z * z)) * (gdouble) goes[0] + 2.0 * (x * z - w * y) * (gdouble) goes[2];
	aside = (1.0 - 2.0 * (y * y + z * z)) * (gdouble) goes[2] - 2.0 * (x * z - w * y) * (gdouble) goes[0];
	self->sideways = fabs (ahead) + fabs (aside) > 1.0 ? lrg_det_atan2 (aside, fabs (ahead)) : 0.0;
	self->turning = -(gdouble) spins[1];
}

/* All of the pedal; less when its nose comes up, or soon will, as with a drag car on its
 * rear wheels.  Where to hold it, about 11 degrees, is a guess. */
static gdouble
full (LrgVehicleBench *self)
{
	return CLAMP (1.0 - (self->nose + 0.3 * self->rises - 0.2) * 5.0, 0.0, 1.0);
}

/* The pedal of somebody who keeps to @speed. */
static gdouble
keep (LrgVehicleBench *self,
      gdouble          speed,
      gdouble          is)
{
	/* only near it: else it would have asked for all by the time that it is there */
	if (fabs (speed - is) < 2.0)
		self->asked = CLAMP (self->asked + 0.10 * (speed - is) * STEP, 0.0, 1.0);
	return CLAMP (self->asked + 0.25 * (speed - is), 0.0, full (self));
}


static const LrgVehicleBenchPoint *
get_point (LrgVehicleBench *self,
           guint            i)
{
	return &g_array_index (self->points[self->run], LrgVehicleBenchPoint, i);
}

/* Whether it has gained nothing for some seconds. */
static gboolean
is_at_top (LrgVehicleBench *self)
{
	const guint n = self->points[self->run]->len;

	return n > SETTLES && fabs (get_point (self, n - 1)->speed - get_point (self, n - 1 - SETTLES)->speed) < GAINS;
}

/* s, by the point before, when what @is passed @mark */
static gdouble
pass (LrgVehicleBench *self,
      gdouble          was,
      gdouble          is,
      gdouble          mark)
{
	return (self->step - (is > was ? (is - mark) / (is - was) : 0.0)) * STEP;
}

/* ==========================================================================
 * The tests: each looks at the step that was done, @now, and says how the next one is
 * driven; FALSE: that was all
 * ========================================================================== */

static gboolean
sprint (LrgVehicleBench            *self,
        const LrgVehicleBenchPoint *now,
        LrgMotorControls           *controls)
{
	LrgVehicleBenchResult      *result = &self->result;
	const LrgVehicleBenchPoint *was = self->step > 1 ? get_point (self, self->step - 2) : now;
	const gboolean              at_top = is_at_top (self) || self->step * STEP > PATIENCE;

	controls->throttle = full (self);
	if (result->sprint <= 0.0 && now->speed >= self->setup.speed)
		result->sprint = pass (self, was->speed, now->speed, self->setup.speed);
	if (result->quarter <= 0.0 && now->way >= QUARTER)
	{
		result->quarter = pass (self, was->way, now->way, QUARTER);
		result->quarter_speed = now->speed;
	}
	if ((self->setup.tests & LRG_VEHICLE_BENCH_TOP_SPEED) == 0)
	{
		if (result->sprint <= 0.0 && !at_top)
			return TRUE;
		if (result->quarter <= 0.0)
			return TRUE;
	}
	else if (!at_top || result->quarter <= 0.0)
		return self->step * STEP <= 2.0 * PATIENCE;
	else
	{
		result->top_speed = now->speed;
		result->done |= LRG_VEHICLE_BENCH_TOP_SPEED;
	}
	if ((self->setup.tests & LRG_VEHICLE_BENCH_SPRINT) == 0)
		result->sprint = result->quarter = result->quarter_speed = 0.0;
	else if (result->sprint > 0.0)
		result->done |= LRG_VEHICLE_BENCH_SPRINT;
	else
		result->quarter = result->quarter_speed = 0.0;
	return FALSE;
}

/* m from the speed itself, although the pedal goes down a little later: by its square */
static gboolean
brake (LrgVehicleBench            *self,
       const LrgVehicleBenchPoint *now,
       LrgMotorControls           *controls)
{
	if (self->since == 0)
	{
		controls->throttle = full (self);
		if (now->speed < self->setup.speed)
			return !is_at_top (self) && self->step * STEP < PATIENCE;
		self->since = self->step;
	}
	controls->throttle = 0.0;
	controls->brake = 1.0;
	if (now->speed > 0.05 && self->step - self->since < 60 * LRG_VEHICLE_BENCH_RATE)
		return TRUE;
	{
		const LrgVehicleBenchPoint *began = get_point (self, self->since - 1);
		const gdouble               by = self->setup.speed / began->speed;

		self->result.brakes = (now->way - began->way) * by * by;
		self->result.done |= LRG_VEHICLE_BENCH_BRAKES;
	}
	return FALSE;
}

/* How much the wheels of an axle slip aside, by the load on them, in degrees. */
static gdouble
get_slip (LrgVehicleBench *self,
          guint            axle)
{
	LrgMotorWheel wheel;
	gdouble       sum = 0.0, load = 0.0;
	guint         k;

	for (k = 0; k < 2; k++)
	{
		(void) lrg_motor_vehicle_get_wheel (self->car, axle, k, &wheel);
		sum += fabs (wheel.slip_angle) * wheel.load;
		load += wheel.load;
	}
	return load > 0.0 ? sum / load * DEGREES : 0.0;
}

/* The line through what the front wheels need more than the bend itself asks for, from 0.1 g
 * to half of what it holds. */
static gdouble
find_balance (LrgVehicleBench *self)
{
	const gdouble base = self->spec.axles[0].along - self->spec.axles[self->spec.n_axles - 1].along;
	gdouble       n = 0.0, x = 0.0, y = 0.0, xx = 0.0, xy = 0.0;
	guint         i;

	for (i = self->since; i < self->points[RUN_SKID_PAD]->len; i++)
	{
		const LrgVehicleBenchPoint *point = get_point (self, i);
		gdouble                     more;

		if (point->aside < 0.1 || point->aside > 0.5 * self->result.grip)
			continue;
		more = point->steer - base * point->aside * GRAVITY / (point->speed * point->speed) * DEGREES;
		n += 1.0;
		x += point->aside;
		y += more;
		xx += point->aside * point->aside;
		xy += point->aside * more;
	}
	return n > 2.0 && n * xx - x * x > 1e-12 ? (n * xy - x * y) / (n * xx - x * x) : 0.0;
}

static gboolean
skid_pad (LrgVehicleBench            *self,
          const LrgVehicleBenchPoint *now,
          LrgMotorControls           *controls)
{
	const gdouble lock = self->spec.axles[0].steer * DEGREES;
	gdouble       held = 0.0;
	guint         i;

	controls->throttle = keep (self, self->setup.turn_speed, now->speed);
	if (self->since == 0)
	{
		if (self->step * STEP > PATIENCE || lock <= 0.0)
			return FALSE;
		/* the steps that it has been at that speed, in from */
		self->from = fabs (now->speed - self->setup.turn_speed) < 0.3 ? self->from + 1.0 : 0.0;
		if (is_at_top (self) && now->speed < 0.97 * self->setup.turn_speed)
			return FALSE;
		if (self->from < 120.0)
			return TRUE;
		self->since = self->step;
		self->from = self->step;
	}
	controls->steer = MIN ((self->step - self->since) * STEP * TURNS_IN / lock, 1.0);
	if (self->since + HOLDS < self->step)
	{
		for (i = 0; i < HOLDS; i++)
			held += get_point (self, self->step - 1 - i)->aside / HOLDS;
		if (self->steer_at_g <= 0.0 && held >= STEP_G)
			self->steer_at_g = controls->steer;
		if (held > self->result.grip)
		{
			self->result.grip = held;
			self->result.limit = get_slip (self, 0) - get_slip (self, self->spec.n_axles - 1);
			self->from = self->step;
		}
	}
	if (self->lean < 0.7)
		self->result.tips = TRUE;
	/* over when it spins or falls over, or has not got better for 3 s, or all of the wheel
	 * is used up */
	if (!self->result.tips && fabs (self->sideways) < SIDEWAYS && controls->steer < 1.0 && self->step - self->from < 3.0 * LRG_VEHICLE_BENCH_RATE)
		return TRUE;
	self->result.balance = find_balance (self);
	self->result.done |= LRG_VEHICLE_BENCH_SKID_PAD;
	return FALSE;
}

static gboolean
step_steer (LrgVehicleBench            *self,
            const LrgVehicleBenchPoint *now,
            LrgMotorControls           *controls)
{
	const gdouble  rate = LRG_VEHICLE_BENCH_RATE;
	const gdouble *turns;
	gdouble        settled = 0.0, most = 0.0;
	guint          i, n;

	/* one that slid before 0.4 g has nothing to follow */
	if (self->steer_at_g <= 0.0)
		return FALSE;
	controls->throttle = keep (self, self->setup.turn_speed, now->speed);
	if (self->since == 0)
	{
		if (self->step * STEP > PATIENCE)
			return FALSE;
		self->from = fabs (now->speed - self->setup.turn_speed) < 0.3 ? self->from + 1.0 : 0.0;
		if (self->from < 120.0)
			return TRUE;
		self->since = self->step;
		g_array_set_size (self->turns, 0);
	}
	else
		g_array_append_val (self->turns, self->turning);
	controls->steer = self->steer_at_g;
	if (self->step - self->since < STEP_TIME)
		return TRUE;
	n = self->turns->len;
	turns = (const gdouble *) (gconstpointer) self->turns->data;
	for (i = n - 60; i < n; i++)
		settled += turns[i] / 60.0;
	for (i = 0; i < n; i++)
		most = MAX (most, turns[i]);
	for (i = 1; i < n && turns[i] < 0.9 * settled; i++)
		;
	if (settled > 0.0 && i < n)
	{
		self->result.response = (i + 1 - (turns[i] - 0.9 * settled) / MAX (turns[i] - turns[i - 1], 1e-9)) / rate;
		self->result.overshoot = MAX (100.0 * (most / settled - 1.0), 0.0);
		self->result.done |= LRG_VEHICLE_BENCH_STEP_STEER;
	}
	return FALSE;
}

static gboolean
cruise (LrgVehicleBench            *self,
        const LrgVehicleBenchPoint *now,
        LrgMotorControls           *controls)
{
	LrgMotorReading reading;
	gdouble         way;

	controls->throttle = keep (self, self->setup.cruise_speed, now->speed);
	lrg_motor_vehicle_read (self->car, &reading);
	if (self->since == 0)
	{
		self->from = fabs (now->speed - self->setup.cruise_speed) < 0.3 ? self->from + 1.0 : 0.0;
		if (self->step * STEP > PATIENCE || (is_at_top (self) && now->speed < self->setup.cruise_speed - 0.3))
			return FALSE;
		if (self->from < STEADY)
			return TRUE;
		self->since = self->step;
		self->used[0] = reading.fuel;
		self->used[1] = 0.0;
		return TRUE;
	}
	self->used[1] += reading.battery_power * STEP;
	if (self->step - self->since < CRUISES)
		return TRUE;
	way = now->way - get_point (self, self->since - 1)->way;
	self->result.fuel = (self->used[0] - reading.fuel) / way * 1e5;
	self->result.energy = self->used[1] / way * 1e5 / 3.6e6;
	self->result.done |= LRG_VEHICLE_BENCH_CRUISE;
	return FALSE;
}

static const struct
{
	LrgVehicleBenchTests tests;
	gboolean           (*drive) (LrgVehicleBench            *self,
	                             const LrgVehicleBenchPoint *now,
	                             LrgMotorControls           *controls);
} runs[N_RUNS] = {
	{ LRG_VEHICLE_BENCH_SPRINT | LRG_VEHICLE_BENCH_TOP_SPEED, sprint },
	{ LRG_VEHICLE_BENCH_BRAKES, brake },
	{ LRG_VEHICLE_BENCH_SKID_PAD | LRG_VEHICLE_BENCH_STEP_STEER, skid_pad },
	{ LRG_VEHICLE_BENCH_STEP_STEER, step_steer },
	{ LRG_VEHICLE_BENCH_CRUISE, cruise }
};

/* ==========================================================================
 * The road
 * ========================================================================== */

static void
feel_road (LrgMotorVehicle *vehicle,
           const LrgRayHit *hit,
           LrgMotorGround  *ground,
           gpointer         user_data)
{
	const LrgVehicleBench *self = (const LrgVehicleBench *) user_data;

	(void) vehicle;
	(void) hit;
	ground->friction = self->setup.friction;
}

static void
clear_road (LrgVehicleBench *self)
{
	g_clear_object (&self->car);
	g_clear_object (&self->world);
}

/* A vehicle on a road.  Its body is a small box around its balance point: nothing touches it
 * here, so that its mass is all that counts. */
static gboolean
open_road (LrgVehicleBench  *self,
           GError          **error)
{
	const gfloat               up[3] = { 0.0f, 1.0f, 0.0f }, middle[3] = { 0.0f, 0.0f, 0.0f }, straight[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat               down[3] = { 0.0f, (gfloat) -GRAVITY, 0.0f };
	g_autoptr(LrgPhysicsShape) shape = NULL;
	LrgDriveAidsSpec           aids;
	gfloat                     centre[3], corners[24];
	guint                      i, ground;

	clear_road (self);
	self->step = self->stood = self->since = 0;
	self->way = self->asked = self->from = self->nose = self->rises = self->sideways = self->turning = 0.0;
	self->lean = 1.0;
	(void) lrg_motor_vehicle_def_get_mass (self->def, centre, NULL);
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = centre[0] + ((i & 1) != 0 ? 0.5f : -0.5f);
		corners[3 * i + 1] = centre[1] + ((i & 2) != 0 ? 0.3f : -MIN (0.5f * centre[1], 0.3f));
		corners[3 * i + 2] = centre[2] + ((i & 4) != 0 ? 0.3f : -0.3f);
	}
	self->world = lrg_dynamics_world_new ();
	shape = lrg_physics_shape_new_convex_hull (corners, 24, 0, error);
	if (shape == NULL || !lrg_dynamics_world_set_gravity (self->world, down, error) || !lrg_dynamics_world_add_plane (self->world, up, 0.0f, &ground, error) ||
	    !lrg_dynamics_world_add_body (self->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1000.0f, middle, straight, &self->body, error) ||
	    !lrg_motor_vehicle_def_prepare_body (self->def, self->world, self->body, error))
		return FALSE;
	self->car = lrg_motor_vehicle_new (&self->spec, error);
	if (self->car == NULL || !lrg_motor_vehicle_attach (self->car, self->world, self->body, error))
		return FALSE;
	lrg_motor_vehicle_def_get_aids (self->def, &aids);
	if (!lrg_drive_aids_set_spec (lrg_motor_vehicle_get_aids (self->car), &aids, error))
		return FALSE;
	lrg_motor_vehicle_set_ground_func (self->car, feel_road, self, NULL);
	lrg_motor_vehicle_set_uses_fuel (self->car, TRUE);
	lrg_motor_vehicle_start (self->car);
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (self->car), LRG_GEARBOX_MODE_DRIVE);
	return TRUE;
}

static void
write_point (LrgVehicleBench *self)
{
	LrgMotorReading      reading;
	LrgMotorWheel        left, right;
	LrgVehicleBenchPoint point;

	lrg_motor_vehicle_read (self->car, &reading);
	(void) lrg_motor_vehicle_get_wheel (self->car, 0, 0, &left);
	(void) lrg_motor_vehicle_get_wheel (self->car, 0, 1, &right);
	memset (&point, 0, sizeof point);
	self->way += reading.speed * STEP;
	point.time = self->step * STEP;
	point.way = self->way;
	point.speed = reading.speed;
	point.rpm = reading.rpm;
	point.gear = reading.gear;
	point.forward = reading.forward / GRAVITY;
	point.aside = reading.aside / GRAVITY;
	point.steer = 0.5 * (left.steer + right.steer) * DEGREES;
	g_array_append_val (self->points[self->run], point);
}

/* On to the next run that is asked for, FALSE when there is none. */
static gboolean
go_on (LrgVehicleBench *self,
       guint            run)
{
	for (; run < N_RUNS; run++)
		if ((runs[run].tests & self->setup.tests) != 0)
		{
			self->run = (Run) run;
			if (open_road (self, NULL))
				return TRUE;
		}
	clear_road (self);
	return FALSE;
}

gboolean
lrg_vehicle_bench_work (LrgVehicleBench *self,
                        guint            steps)
{
	g_return_val_if_fail (LRG_IS_VEHICLE_BENCH (self), FALSE);

	for (; self->busy && steps > 0; steps--)
	{
		LrgMotorControls controls;
		gboolean         more = TRUE;

		memset (&controls, 0, sizeof controls);
		controls.ignition = TRUE;
		if (self->stood < STANDS)
		{
			self->stood++;
			controls.brake = 1.0;
		}
		else
		{
			LrgVehicleBenchPoint now;

			memset (&now, 0, sizeof now);
			if (self->step > 0)
				now = *get_point (self, self->step - 1);
			more = runs[self->run].drive (self, &now, &controls);
			self->step += more ? 1 : 0;
		}
		if (!more)
		{
			self->busy = go_on (self, (guint) self->run + 1);
			continue;
		}
		lrg_motor_vehicle_set_controls (self->car, &controls);
		(void) lrg_dynamics_world_step (self->world, (gfloat) STEP, NULL, NULL);
		look (self);
		if (self->step > 0)
			write_point (self);
	}
	return self->busy;
}

static gboolean
is_setup_good (const LrgVehicleBenchSetup  *setup,
               GError                     **error)
{
	const struct
	{
		const gchar *name;
		gdouble      value, least, most;
	} rows[] = {
		{ "speed", setup->speed, 3.0, 100.0 },
		{ "turn_speed", setup->turn_speed, 5.0, 60.0 },
		{ "cruise_speed", setup->cruise_speed, 3.0, 80.0 },
		{ "friction", setup->friction, 0.05, 1.5 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
		if (!(rows[i].value >= rows[i].least && rows[i].value <= rows[i].most))
		{
			g_set_error (error, LRG_VEHICLE_BENCH_ERROR, LRG_VEHICLE_BENCH_ERROR_SETUP, "%s is %g, and has to be %g to %g", rows[i].name, rows[i].value,
			             rows[i].least, rows[i].most);
			return FALSE;
		}
	if (setup->tests != 0 && ((guint) setup->tests & ~(guint) LRG_VEHICLE_BENCH_ALL) == 0)
		return TRUE;
	g_set_error (error, LRG_VEHICLE_BENCH_ERROR, LRG_VEHICLE_BENCH_ERROR_SETUP, "There are no such tests: 0x%x", (guint) setup->tests);
	return FALSE;
}

gboolean
lrg_vehicle_bench_begin (LrgVehicleBench             *self,
                         const LrgVehicleBenchSetup  *setup,
                         GError                     **error)
{
	LrgVehicleBenchSetup usual;
	guint                i;

	g_return_val_if_fail (LRG_IS_VEHICLE_BENCH (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	lrg_vehicle_bench_setup_init (&usual);
	if (setup == NULL)
		setup = &usual;
	if (!is_setup_good (setup, error))
		return FALSE;
	if (lrg_vehicle_bench_get_n_gears (self) == 0)
	{
		g_set_error_literal (error, LRG_VEHICLE_BENCH_ERROR, LRG_VEHICLE_BENCH_ERROR_VEHICLE, "This vehicle does not drive by itself");
		return FALSE;
	}
	self->setup = *setup;
	memset (&self->result, 0, sizeof self->result);
	for (i = 0; i < N_RUNS; i++)
		g_array_set_size (self->points[i], 0);
	self->steer_at_g = 0.0;
	self->busy = go_on (self, 0);
	return TRUE;
}

gboolean
lrg_vehicle_bench_run (LrgVehicleBench             *self,
                       const LrgVehicleBenchSetup  *setup,
                       GError                     **error)
{
	if (!lrg_vehicle_bench_begin (self, setup, error))
		return FALSE;
	while (lrg_vehicle_bench_work (self, 1000))
		;
	return TRUE;
}

/* ==========================================================================
 * What came out
 * ========================================================================== */

void
lrg_vehicle_bench_get_result (LrgVehicleBench       *self,
                              LrgVehicleBenchResult *out)
{
	g_return_if_fail (LRG_IS_VEHICLE_BENCH (self));
	g_return_if_fail (out != NULL);

	*out = self->result;
}

const LrgVehicleBenchPoint *
lrg_vehicle_bench_get_points (LrgVehicleBench      *self,
                              LrgVehicleBenchTests  test,
                              guint                *n)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_BENCH (self), NULL);
	g_return_val_if_fail (n != NULL, NULL);

	*n = 0;
	/* from the last, as the sudden turn stands beside the bend too */
	for (i = N_RUNS; i > 0; i--)
		if ((runs[i - 1].tests & test) != 0 && self->points[i - 1]->len > 0)
		{
			*n = self->points[i - 1]->len;
			return (const LrgVehicleBenchPoint *) (gconstpointer) self->points[i - 1]->data;
		}
	return NULL;
}

guint
lrg_vehicle_bench_get_n_gears (LrgVehicleBench *self)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VEHICLE_BENCH (self), 0);

	if (self->spec.power == LRG_MOTOR_POWER_NONE)
		return 0;
	for (i = 0; i < self->spec.n_axles; i++)
		if (self->spec.axles[i].driven)
			return self->spec.gearbox.n_forward;
	return 0;
}

const LrgVehicleBenchPull *
lrg_vehicle_bench_get_pulls (LrgVehicleBench *self,
                             guint            gear,
                             guint           *n)
{
	const LrgMotorVehicleSpec *spec;
	gdouble                    final = 1.0, radius = 0.3, from, to;
	guint                      i;

	g_return_val_if_fail (LRG_IS_VEHICLE_BENCH (self), NULL);
	g_return_val_if_fail (n != NULL, NULL);

	*n = 0;
	if (gear < 1 || gear > lrg_vehicle_bench_get_n_gears (self))
		return NULL;
	spec = &self->spec;
	if (self->pulls[gear - 1] != NULL)
	{
		*n = self->pulls[gear - 1]->len;
		return (const LrgVehicleBenchPull *) (gconstpointer) self->pulls[gear - 1]->data;
	}
	for (i = spec->n_axles; i > 0; i--)
		if (spec->axles[i - 1].driven)
		{
			final = spec->axles[i - 1].ratio;
			radius = spec->axles[i - 1].tire.rim_radius + spec->axles[i - 1].tire.sidewall;
		}
	from = spec->power == LRG_MOTOR_POWER_ELECTRIC ? 0.0 : spec->gearbox.idle_rpm;
	to = spec->power == LRG_MOTOR_POWER_ELECTRIC ? spec->motor.limit_rpm : spec->engine.limit_rpm;
	self->pulls[gear - 1] = g_array_sized_new (FALSE, FALSE, sizeof (LrgVehicleBenchPull), PULLS);
	for (i = 0; i < PULLS; i++)
	{
		LrgVehicleBenchPull pull;
		const gdouble       ratio = spec->gearbox.forward[gear - 1] * final;
		gdouble             torque = 0.0;

		memset (&pull, 0, sizeof pull);
		pull.rpm = from + (to - from) * i / (PULLS - 1);
		if (spec->power != LRG_MOTOR_POWER_ELECTRIC)
			torque += lrg_combustion_spec_get_torque (&spec->engine, pull.rpm);
		if (spec->power != LRG_MOTOR_POWER_COMBUSTION)
			torque += lrg_traction_spec_get_torque (&spec->motor, pull.rpm);
		pull.torque = torque * ratio * spec->gearbox.efficiency[gear - 1];
		pull.force = pull.torque / radius;
		pull.speed = pull.rpm * G_PI / 30.0 / ratio * radius;
		pull.power = pull.force * pull.speed;
		g_array_append_val (self->pulls[gear - 1], pull);
	}
	*n = PULLS;
	return (const LrgVehicleBenchPull *) (gconstpointer) self->pulls[gear - 1]->data;
}

static const struct
{
	LrgVehicleBenchRow is;
	gsize              at;
	gdouble            unit;
} numbers[] = {
	{ { "sprint", "To speed", "s", -1, LRG_VEHICLE_BENCH_SPRINT }, G_STRUCT_OFFSET (LrgVehicleBenchResult, sprint), 1.0 },
	{ { "quarter", "Quarter mile", "s", -1, LRG_VEHICLE_BENCH_SPRINT }, G_STRUCT_OFFSET (LrgVehicleBenchResult, quarter), 1.0 },
	{ { "quarter-speed", "At its end", "km/h", 1, LRG_VEHICLE_BENCH_SPRINT }, G_STRUCT_OFFSET (LrgVehicleBenchResult, quarter_speed), 3.6 },
	{ { "top-speed", "Top speed", "km/h", 1, LRG_VEHICLE_BENCH_TOP_SPEED }, G_STRUCT_OFFSET (LrgVehicleBenchResult, top_speed), 3.6 },
	{ { "brakes", "Stops in", "m", -1, LRG_VEHICLE_BENCH_BRAKES }, G_STRUCT_OFFSET (LrgVehicleBenchResult, brakes), 1.0 },
	{ { "grip", "Skid pad", "g", 1, LRG_VEHICLE_BENCH_SKID_PAD }, G_STRUCT_OFFSET (LrgVehicleBenchResult, grip), 1.0 },
	{ { "balance", "Understeer", "\302\260/g", 0, LRG_VEHICLE_BENCH_SKID_PAD }, G_STRUCT_OFFSET (LrgVehicleBenchResult, balance), 1.0 },
	{ { "limit", "Front slips more", "\302\260", 0, LRG_VEHICLE_BENCH_SKID_PAD }, G_STRUCT_OFFSET (LrgVehicleBenchResult, limit), 1.0 },
	{ { "response", "Turns in after", "s", -1, LRG_VEHICLE_BENCH_STEP_STEER }, G_STRUCT_OFFSET (LrgVehicleBenchResult, response), 1.0 },
	{ { "overshoot", "Overshoots", "%", -1, LRG_VEHICLE_BENCH_STEP_STEER }, G_STRUCT_OFFSET (LrgVehicleBenchResult, overshoot), 1.0 },
	{ { "fuel", "Burns", "l/100 km", -1, LRG_VEHICLE_BENCH_CRUISE }, G_STRUCT_OFFSET (LrgVehicleBenchResult, fuel), 1.0 },
	{ { "energy", "Takes", "kWh/100 km", -1, LRG_VEHICLE_BENCH_CRUISE }, G_STRUCT_OFFSET (LrgVehicleBenchResult, energy), 1.0 }
};

gboolean
lrg_vehicle_bench_describe (guint               i,
                            LrgVehicleBenchRow *out)
{
	g_return_val_if_fail (out != NULL, FALSE);

	if (i >= G_N_ELEMENTS (numbers))
		return FALSE;
	*out = numbers[i].is;
	return TRUE;
}

gboolean
lrg_vehicle_bench_result_get (const LrgVehicleBenchResult *result,
                              guint                        i,
                              gdouble                     *out)
{
	g_return_val_if_fail (result != NULL, FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	*out = 0.0;
	if (i >= G_N_ELEMENTS (numbers) || ((guint) result->done & (guint) numbers[i].is.test) == 0)
		return FALSE;
	*out = G_STRUCT_MEMBER (gdouble, result, numbers[i].at) * numbers[i].unit;
	return TRUE;
}

/* ==========================================================================
 * The class
 * ========================================================================== */

void
lrg_vehicle_bench_setup_init (LrgVehicleBenchSetup *setup)
{
	g_return_if_fail (setup != NULL);

	memset (setup, 0, sizeof *setup);
	setup->tests = LRG_VEHICLE_BENCH_ALL;
	setup->speed = 100.0 / 3.6;
	setup->turn_speed = 80.0 / 3.6;
	setup->cruise_speed = 100.0 / 3.6;
	setup->friction = 1.0;
}

LrgVehicleBench *
lrg_vehicle_bench_new (LrgMotorVehicleDef *def)
{
	LrgVehicleBench *self;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (def), NULL);

	self = g_object_new (LRG_TYPE_VEHICLE_BENCH, NULL);
	self->def = g_object_ref (def);
	lrg_motor_vehicle_def_get_spec (def, &self->spec);
	return self;
}

static void
lrg_vehicle_bench_finalize (GObject *object)
{
	LrgVehicleBench *self = LRG_VEHICLE_BENCH (object);
	guint            i;

	clear_road (self);
	g_clear_object (&self->def);
	for (i = 0; i < N_RUNS; i++)
		g_array_unref (self->points[i]);
	g_array_unref (self->turns);
	for (i = 0; i < LRG_GEARBOX_FORWARD; i++)
		g_clear_pointer (&self->pulls[i], g_array_unref);
	G_OBJECT_CLASS (lrg_vehicle_bench_parent_class)->finalize (object);
}

static void
lrg_vehicle_bench_class_init (LrgVehicleBenchClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_vehicle_bench_finalize;
}

static void
lrg_vehicle_bench_init (LrgVehicleBench *self)
{
	guint i;

	self->turns = g_array_new (FALSE, FALSE, sizeof (gdouble));
	for (i = 0; i < N_RUNS; i++)
		self->points[i] = g_array_new (FALSE, FALSE, sizeof (LrgVehicleBenchPoint));
}
