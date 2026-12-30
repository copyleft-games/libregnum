/* lrg-crash-test.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A crash hall.  The vehicle stands on its wheels for half a second, a cable pulls it at its
 * speed until just before the blow, and then nobody does anything any more.  It always goes
 * along +X; a car that is hit on another side is turned instead.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-crash-test.h"
#include "lrg-car-crumple-private.h"
#include "lrg-crumple.h"
#include "lrg-motor-vehicle-component.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-physics-shape.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-world3d.h"

#define STEP     (1.0f / LRG_CRASH_TEST_RATE)
#define STANDS   (0.5f)       /* s, until it stands on its wheels */
#define ROOM     (1.0f)       /* m before the obstacle, where it stands */
#define LETS_GO  (0.10f)      /* m before it, where the cable does */
#define SMOOTH   (0.004f)     /* s that a reading is taken over */
#define COUNTS   (1.5f)       /* g from which on it is a crash */
#define DONE     (0.95)       /* of the change of its speed: then it is over */
#define GRAVITY  (9.81)
/* a car around its axles: what sticks out before and behind them, beside its tires, and from
 * where to where it is high; guesses for a body of a passenger car */
#define OVERHANG (0.75)
#define BESIDE   (0.08)
#define LOW      (0.30)
#define HIGH     (1.10)

struct _LrgCrashTest
{
	GObject             parent_instance;
	LrgMotorVehicleDef *def;
	LrgCrashTestResult  result;
	GArray             *curve;      /* gfloat */
	GPtrArray          *broken;     /* names, and NULL at the end */
	GArray             *amounts;    /* gdouble */
};

G_DEFINE_TYPE (LrgCrashTest, lrg_crash_test, G_TYPE_OBJECT)

G_DEFINE_QUARK (lrg-crash-test-error-quark, lrg_crash_test_error)

/* What is in the hall. */
typedef struct
{
	LrgWorld3D               *world;
	LrgDynamicsWorld         *physics;
	LrgMotorVehicleComponent *cars[2];
	guint                     bodies[2];
	guint                     n_cars;
} Hall;

GType
lrg_crash_obstacle_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CRASH_OBSTACLE_WALL, "LRG_CRASH_OBSTACLE_WALL", "wall" },
			{ LRG_CRASH_OBSTACLE_BLOCK, "LRG_CRASH_OBSTACLE_BLOCK", "block" },
			{ LRG_CRASH_OBSTACLE_VEHICLE, "LRG_CRASH_OBSTACLE_VEHICLE", "vehicle" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCrashObstacle", values));
	}
	return type;
}

GType
lrg_crash_side_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_CRASH_SIDE_FRONT, "LRG_CRASH_SIDE_FRONT", "front" },
			{ LRG_CRASH_SIDE_REAR, "LRG_CRASH_SIDE_REAR", "rear" },
			{ LRG_CRASH_SIDE_LEFT, "LRG_CRASH_SIDE_LEFT", "left" },
			{ LRG_CRASH_SIDE_RIGHT, "LRG_CRASH_SIDE_RIGHT", "right" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgCrashSide", values));
	}
	return type;
}

void
lrg_crash_test_setup_init (LrgCrashTestSetup *setup)
{
	g_return_if_fail (setup != NULL);

	memset (setup, 0, sizeof *setup);
	setup->speed = 56.0 / 3.6;
	setup->overlap = 1.0;
	setup->mass = 1500.0;
	setup->yields = TRUE;
	setup->belted = TRUE;
	setup->seconds = 0.8;
}

/* ==========================================================================
 * The hall
 * ========================================================================== */

static gboolean
is_within (gdouble  value,
           gdouble  low,
           gdouble  high,
           const gchar *what,
           GError **error)
{
	/* written so that what is no number is wrong as well */
	if (value >= low && value <= high)
		return TRUE;
	g_set_error (error, LRG_CRASH_TEST_ERROR, LRG_CRASH_TEST_ERROR_SETUP, "%s is %g, and has to be %g to %g", what, value, low, high);
	return FALSE;
}

static gboolean
check (const LrgCrashTestSetup  *setup,
       GError                  **error)
{
	static const gchar *const sizes[3] = { "half[0]", "half[1]", "half[2]" };
	static const gchar *const places[3] = { "middle[0]", "middle[1]", "middle[2]" };
	gboolean                  own = FALSE;
	guint                     i;

	for (i = 0; i < 3; i++)
		own = own || setup->half[i] != 0.0;
	for (i = 0; own && i < 3; i++)
		if (!is_within (setup->half[i], 0.1, 20.0, sizes[i], error) || !is_within (setup->middle[i], -10.0, 10.0, places[i], error))
			return FALSE;
	return is_within (setup->speed, 2.5, 60.0, "speed", error) && is_within (setup->overlap, 0.1, 1.0, "overlap", error) &&
	       is_within (setup->mass, 10.0, 100000.0, "mass", error) && is_within (setup->seconds, 0.1, 5.0, "seconds", error) &&
	       is_within ((gdouble) (gint) setup->side, 0.0, LRG_CRASH_SIDE_RIGHT, "side", error) &&
	       is_within ((gdouble) (gint) setup->obstacle, 0.0, LRG_CRASH_OBSTACLE_VEHICLE, "obstacle", error);
}

static void
measure (LrgMotorVehicleDef      *def,
         const LrgCrashTestSetup *setup,
         gdouble                 *half,
         gdouble                 *middle)
{
	LrgMotorVehicleSpec spec;
	gdouble             ahead, behind, wide = 0.0;
	guint               i;

	if (setup->half[0] != 0.0)
	{
		memcpy (half, setup->half, 3 * sizeof (gdouble));
		memcpy (middle, setup->middle, 3 * sizeof (gdouble));
		return;
	}
	lrg_motor_vehicle_def_get_spec (def, &spec);
	ahead = behind = spec.axles[0].along;
	for (i = 0; i < spec.n_axles; i++)
	{
		ahead = MAX (ahead, spec.axles[i].along);
		behind = MIN (behind, spec.axles[i].along);
		wide = MAX (wide, spec.axles[i].suspension.track);
	}
	half[0] = 0.5 * (ahead - behind) + OVERHANG;
	half[1] = 0.5 * (HIGH - LOW);
	half[2] = 0.5 * wide + BESIDE;
	middle[0] = 0.5 * (ahead + behind);
	middle[1] = 0.5 * (HIGH + LOW);
	middle[2] = 0.0;
}

/* Returns: (transfer none): the world has it */
static LrgEntity3D *
add_box (LrgWorld3D          *world,
         LrgDynamicsBodyKind  kind,
         gdouble              mass,
         const gdouble       *half,
         const gdouble       *middle)
{
	g_autoptr(LrgEntity3D)  entity = lrg_entity3d_new ();
	g_autoptr(LrgComponent) body = g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, "body-kind", kind, "mass", (gfloat) mass, NULL);
	g_autoptr(LrgComponent) shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX,
	                                              "half-extent-x", (gfloat) half[0], "half-extent-y", (gfloat) half[1], "half-extent-z", (gfloat) half[2],
	                                              "offset-x", (gfloat) middle[0], "offset-y", (gfloat) middle[1], "offset-z", (gfloat) middle[2], NULL);

	lrg_entity3d_add_component (entity, body);
	lrg_entity3d_add_component (entity, shape);
	lrg_world3d_add_entity (world, entity);
	return entity;
}

static void
on_broke (LrgMotorVehicleComponent *car,
          const gchar              *name,
          LrgCrashTest             *self)
{
	guint i;

	for (i = 0; i + 1 < self->broken->len; i++)
		if (g_str_equal (g_ptr_array_index (self->broken, i), name))
			return;
	g_ptr_array_insert (self->broken, (gint) self->broken->len - 1, g_strdup (name));
}

/* A vehicle at @at, turned by @turn about the vertical. */
static void
add_vehicle (Hall                    *hall,
             LrgMotorVehicleDef      *def,
             const gdouble           *half,
             const gdouble           *middle,
             gdouble                  x,
             gdouble                  z,
             gdouble                  turn,
             const LrgCrashTestSetup *setup)
{
	LrgEntity3D            *entity = add_box (hall->world, LRG_DYNAMICS_BODY_DYNAMIC, 1000.0, half, middle);
	g_autoptr(LrgComponent) parts = g_object_new (LRG_TYPE_SUBSTANCE_PARTS_COMPONENT, "parts", setup->yields ? "crumple, occupants" : "crumple: off, occupants", NULL);
	g_autoptr(LrgComponent) car = g_object_new (LRG_TYPE_MOTOR_VEHICLE_COMPONENT, "systems", LRG_VEHICLE_PRESET_SIMPLE,
	                                              "people", "driver, passenger", "unbelted", setup->belted ? "none" : "driver, passenger", NULL);
	const gfloat            at[3] = { (gfloat) x, 0.0f, (gfloat) z };
	const gfloat            turned[4] = { 0.0f, (gfloat) sin (0.5 * turn), 0.0f, (gfloat) cos (0.5 * turn) };

	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_rotation (entity, turned);
	lrg_entity3d_add_component (entity, parts);
	lrg_entity3d_add_component (entity, car);
	lrg_motor_vehicle_component_set_def (LRG_MOTOR_VEHICLE_COMPONENT (car), def);
	g_object_set (car, "brake", 1.0f, NULL);
	hall->cars[hall->n_cars++] = LRG_MOTOR_VEHICLE_COMPONENT (car);
}

/* The nose of the first vehicle, or what it hits with, comes from -X and meets the obstacle
 * at X = 0. */
static void
build (Hall                    *hall,
       LrgMotorVehicleDef      *def,
       const LrgCrashTestSetup *setup,
       const gdouble           *half,
       const gdouble           *middle)
{
	static const gdouble turns[4] = { 0.0, G_PI, -0.5 * G_PI, 0.5 * G_PI };
	static const gdouble road[3] = { 500.0, 0.5, 500.0 }, below[3] = { 0.0, -0.5, 0.0 };
	const gboolean       sideways = setup->side >= LRG_CRASH_SIDE_LEFT;
	const gdouble        wide = 2.0 * (sideways ? half[0] : half[2]);
	const gdouble        reach = sideways ? half[2] + (setup->side == LRG_CRASH_SIDE_LEFT ? -middle[2] : middle[2]) : half[0] + (setup->side == LRG_CRASH_SIDE_FRONT ? middle[0] : -middle[0]);
	/* where the middle of its box comes to be across the way */
	const gdouble        across = setup->side == LRG_CRASH_SIDE_FRONT ? middle[2] : setup->side == LRG_CRASH_SIDE_REAR ? -middle[2] : setup->side == LRG_CRASH_SIDE_LEFT ? middle[0] : -middle[0];
	const gdouble        from = setup->from_right ? 1.0 : -1.0;
	const gdouble        shared = setup->overlap * wide;

	lrg_world3d_set_fixed_step (hall->world, STEP);
	lrg_world3d_ensure_physics (hall->world);
	hall->physics = lrg_world3d_get_physics (hall->world);
	(void) add_box (hall->world, LRG_DYNAMICS_BODY_STATIC, 1.0, road, below);
	add_vehicle (hall, def, half, middle, -(reach + (gdouble) ROOM), 0.0, turns[setup->side], setup);
	if (setup->obstacle == LRG_CRASH_OBSTACLE_VEHICLE)
	{
		gdouble z = across + middle[2];

		/* the edges that look at each other share that much */
		if (setup->overlap < 1.0)
			z += from * (0.5 * wide - shared + half[2]);
		add_vehicle (hall, def, half, middle, half[0] + middle[0] + (gdouble) ROOM, z, G_PI, setup);
	}
	else
	{
		/* it goes on by a metre beside the car */
		const gdouble size[3] = { 1.0, 1.0, 0.5 * (shared + (setup->overlap < 1.0 ? 1.0 : 2.0)) };
		const gdouble place[3] = { 1.0, 1.0, setup->overlap < 1.0 ? across + from * (0.5 * wide - shared + size[2]) : across };

		(void) add_box (hall->world, setup->obstacle == LRG_CRASH_OBSTACLE_WALL ? LRG_DYNAMICS_BODY_STATIC : LRG_DYNAMICS_BODY_DYNAMIC, setup->mass, size, place);
	}
}

/* ==========================================================================
 * The test
 * ========================================================================== */

static gboolean
stand (Hall    *hall,
       GError **error)
{
	gfloat up[4], time;
	guint  i;

	for (time = 0.0f; time < STANDS; time += STEP)
		lrg_world3d_step (hall->world, STEP);
	for (i = 0; i < hall->n_cars; i++)
	{
		LrgMotorVehicle  *vehicle = lrg_motor_vehicle_component_get_vehicle (hall->cars[i]);
		LrgDynamicsWorld *physics = NULL;

		hall->bodies[i] = vehicle != NULL ? lrg_motor_vehicle_get_body (vehicle, &physics) : LRG_PHYSICS_NO_BODY;
		/* 1 - 2 (x2 + z2) is how much of its up is up */
		if (hall->bodies[i] == LRG_PHYSICS_NO_BODY || physics != hall->physics ||
		    !lrg_dynamics_world_get_orientation (hall->physics, hall->bodies[i], up, NULL) || 1.0f - 2.0f * (up[0] * up[0] + up[2] * up[2]) < 0.9f)
		{
			g_set_error (error, LRG_CRASH_TEST_ERROR, LRG_CRASH_TEST_ERROR_VEHICLE, "The vehicle does not stand on its wheels");
			return FALSE;
		}
	}
	return TRUE;
}

static void
pull (Hall  *hall,
      gdouble speed)
{
	guint i;

	for (i = 0; i < hall->n_cars; i++)
	{
		gfloat now[3] = { 0.0f, 0.0f, 0.0f };

		(void) lrg_dynamics_world_get_linear_velocity (hall->physics, hall->bodies[i], now, NULL);
		now[0] = (gfloat) (i == 0 ? speed : -speed);
		now[2] = 0.0f;
		(void) lrg_dynamics_world_set_linear_velocity (hall->physics, hall->bodies[i], now, NULL);
	}
}

/* To the obstacle, by its way and not by a time: something may hold it back a little. */
static gboolean
bring (Hall     *hall,
       gdouble   speed,
       GError  **error)
{
	const gfloat way = ROOM - LETS_GO - (gfloat) speed * STEP;
	gfloat       start[3], at[3], time;

	(void) lrg_dynamics_world_get_position (hall->physics, hall->bodies[0], start, NULL);
	for (time = 0.0f; time < 4.0f * ROOM / (gfloat) speed; time += STEP)
	{
		pull (hall, speed);
		lrg_world3d_step (hall->world, STEP);
		if (lrg_dynamics_world_get_position (hall->physics, hall->bodies[0], at, NULL) && at[0] - start[0] >= way)
			return TRUE;
	}
	g_set_error (error, LRG_CRASH_TEST_ERROR, LRG_CRASH_TEST_ERROR_VEHICLE, "The vehicle is stuck in the road and does not get to what it should hit");
	return FALSE;
}

/* Everything that is told about it. */
static void
sum_up (LrgCrashTest *self,
        Hall         *hall,
        gfloat        speed)
{
	LrgCrumple *frame = lrg_motor_vehicle_component_get_crumple (hall->cars[0]);
	GObject    *breaks = _lrg_motor_vehicle_component_get_frame (hall->cars[0]);
	guint       first = G_MAXUINT, last = 0, i;
	gdouble     sum = 0.0, all = 0.0;

	memset (&self->result, 0, sizeof self->result);
	for (i = 0; i < self->curve->len; i++)
	{
		const gfloat g = g_array_index (self->curve, gfloat, i);

		self->result.hardest = MAX (self->result.hardest, (gdouble) g);
		if (g >= COUNTS)
			first = MIN (first, i);
		all += (gdouble) g;
	}
	if (first != G_MAXUINT)
	{
		/* it leans on what it hit for a while; that is no crash any more */
		for (i = 0; i < self->curve->len && sum < DONE * all; i++)
			sum += (gdouble) g_array_index (self->curve, gfloat, i);
		last = MAX (i, first + 1) - 1;
		for (sum = 0.0, i = first; i <= last; i++)
			sum += (gdouble) g_array_index (self->curve, gfloat, i);
		self->result.lasted = (gdouble) (last - first + 1) / LRG_CRASH_TEST_RATE;
		self->result.mean = sum / (last - first + 1);
	}
	self->result.back = (gdouble) -speed;
	if (frame != NULL)
	{
		LrgCrumpleLedger ledger;

		for (i = 0; i < MIN (lrg_crumple_get_n_zones (frame), 4); i++)
			self->result.crush[i] = lrg_crumple_get_crush (frame, i);
		lrg_crumple_get_ledger (frame, &ledger);
		self->result.bent = ledger.bent;
	}
	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		LrgOccupant      *somebody = lrg_motor_vehicle_component_get_occupant (hall->cars[0], (LrgOccupantSeat) i);
		LrgOccupantRisks  risks;

		if (somebody == NULL)
			continue;
		lrg_occupant_get_loads (somebody, &self->result.people[i]);
		lrg_occupant_loads_get_risks (&self->result.people[i], &risks);
		self->result.risk[i] = risks.any;
	}
	for (i = 0; i + 1 < self->broken->len; i++)
	{
		const gdouble amount = breaks != NULL ? _lrg_car_crumple_get_broken (breaks, g_ptr_array_index (self->broken, i)) : 0.0;

		g_array_append_val (self->amounts, amount);
	}
}

gboolean
lrg_crash_test_run (LrgCrashTest             *self,
                    const LrgCrashTestSetup  *setup,
                    GError                  **error)
{
	gdouble  half[3], middle[3];
	gfloat   before, reads = 0.0f, time, speed[3] = { 0.0f, 0.0f, 0.0f };
	guint    i;
	gboolean stands;
	Hall     hall;

	g_return_val_if_fail (LRG_IS_CRASH_TEST (self), FALSE);
	g_return_val_if_fail (setup != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!check (setup, error))
		return FALSE;
	measure (self->def, setup, half, middle);
	memset (&hall, 0, sizeof hall);
	hall.world = lrg_world3d_new ();
	build (&hall, self->def, setup, half, middle);
	stands = stand (&hall, error);
	for (i = 0; i < hall.n_cars; i++)
		g_object_set (hall.cars[i], "brake", 0.0f, NULL);
	stands = stands && bring (&hall, setup->speed, error);
	if (stands)
	{
		g_array_set_size (self->curve, 0);
		g_array_set_size (self->amounts, 0);
		g_ptr_array_set_size (self->broken, 0);
		g_ptr_array_add (self->broken, NULL);
		g_signal_connect (hall.cars[0], "broke", G_CALLBACK (on_broke), self);
		pull (&hall, setup->speed);
		before = (gfloat) setup->speed;
		for (time = 0.0f; time < (gfloat) setup->seconds; time += STEP)
		{
			lrg_world3d_step (hall.world, STEP);
			(void) lrg_dynamics_world_get_linear_velocity (hall.physics, hall.bodies[0], speed, NULL);
			reads += ((before - speed[0]) / STEP / (gfloat) GRAVITY - reads) * (gfloat) (1.0 - exp ((gdouble) (-STEP / SMOOTH)));
			before = speed[0];
			g_array_append_val (self->curve, reads);
		}
		sum_up (self, &hall, speed[0]);
	}
	g_clear_object (&hall.world);
	return stands;
}

/* ==========================================================================
 * What it tells
 * ========================================================================== */

void
lrg_crash_test_get_result (LrgCrashTest       *self,
                           LrgCrashTestResult *out)
{
	g_return_if_fail (LRG_IS_CRASH_TEST (self));
	g_return_if_fail (out != NULL);

	*out = self->result;
}

const gfloat *
lrg_crash_test_get_curve (LrgCrashTest *self,
                          guint        *n)
{
	g_return_val_if_fail (LRG_IS_CRASH_TEST (self), NULL);
	g_return_val_if_fail (n != NULL, NULL);

	*n = self->curve->len;
	return self->curve->len > 0 ? &g_array_index (self->curve, gfloat, 0) : NULL;
}

const gchar * const *
lrg_crash_test_get_broken (LrgCrashTest *self)
{
	g_return_val_if_fail (LRG_IS_CRASH_TEST (self), NULL);

	return (const gchar * const *) self->broken->pdata;
}

gdouble
lrg_crash_test_get_amount (LrgCrashTest *self,
                           const gchar  *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_CRASH_TEST (self), 0.0);
	g_return_val_if_fail (name != NULL, 0.0);

	for (i = 0; i < self->amounts->len; i++)
		if (g_str_equal (g_ptr_array_index (self->broken, i), name))
			return g_array_index (self->amounts, gdouble, i);
	return 0.0;
}

LrgCrashTest *
lrg_crash_test_new (LrgMotorVehicleDef *def)
{
	LrgCrashTest *self;

	g_return_val_if_fail (LRG_IS_MOTOR_VEHICLE_DEF (def), NULL);

	self = g_object_new (LRG_TYPE_CRASH_TEST, NULL);
	self->def = g_object_ref (def);
	return self;
}

static void
lrg_crash_test_finalize (GObject *object)
{
	LrgCrashTest *self = LRG_CRASH_TEST (object);

	g_clear_object (&self->def);
	g_array_unref (self->curve);
	g_array_unref (self->amounts);
	g_ptr_array_unref (self->broken);
	G_OBJECT_CLASS (lrg_crash_test_parent_class)->finalize (object);
}

static void
lrg_crash_test_class_init (LrgCrashTestClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_crash_test_finalize;
}

static void
lrg_crash_test_init (LrgCrashTest *self)
{
	self->curve = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->amounts = g_array_new (FALSE, FALSE, sizeof (gdouble));
	self->broken = g_ptr_array_new_with_free_func (g_free);
	g_ptr_array_add (self->broken, NULL);
}
