/* test-vehicle-rollback.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Cars on ground that gives in a rollback session: what a driver does as an input, the
 * bodies of a world as a state, and three players over a bad network.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* the first eight actions are the buttons of the harness, a driver has those after them */
#define FIRST 8u

static void feel (guint32 held, LrgInputSnapshot *input);

#define ROLLBACK_FEEL(held, input) feel ((held), (input))
#include "net-rollback.h"

static const gchar car[] =
	"name: Test car\n"
	"mass: 1200\n"
	"center: [0.0, 0.5, 0]\n"
	"gearbox: {kind: automatic}\n"
	"axles:\n"
	"  - {along: 1.3, driven: true, steer: 0.6}\n"
	"  - {along: -1.3, driven: true, hand_brake: 900}\n";

#define CAR(name, x, z, turned) \
	"  - name: " name "\n" \
	"    transform: {location: [" x ", 0, " z "], rotation: [0, " turned ", 0]}\n" \
	"    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.9}}\n" \
	"      - {type: motor-vehicle3d}\n"

#define BOX(name, x, y, z) \
	"  - name: " name "\n" \
	"    transform: {location: [" x ", " y ", " z "]}\n" \
	"    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 60}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.4, half-extent-y: 0.4, half-extent-z: 0.4}}\n"

/* three cars that look at each other from 6 m, boxes between them, mud in the middle */
static const gchar level[] =
	"type: level\n"
	"name: arena\n"
	"nodes:\n"
	"  - name: Field\n"
	"    components:\n"
	"      - {type: ground3d, props: {size-x: 60, size-z: 60, soil: loam, depth: 0.4}}\n"
	"  - name: Bed\n"
	"    components:\n"
	"      - {type: ground-patch3d, props: {soil: mud, depth: 0.3, size-x: 6, size-z: 6, blend: 1}}\n"
	CAR ("Car 0", "-6", "0", "0")
	CAR ("Car 1", "6", "1", "180")
	CAR ("Car 2", "0", "7", "90")
	BOX ("Box 0", "-1", "0.45", "0.2")
	BOX ("Box 1", "-1", "1.28", "0.2")
	BOX ("Box 2", "1.5", "0.45", "0.5");

typedef struct
{
	LrgWorld3D               *world;
	LrgGroundComponent       *field;
	LrgMotorVehicleComponent *cars[ROLLBACK_PLAYERS];
	LrgDynamicsState         *bodies;
} Arena;

static LrgVehiclePreset preset = LRG_VEHICLE_PRESET_STANDARD;

/* Buttons as pedals of a kind that has steps between: 0.37 of the throttle is no float. */
static void
input_of (guint32        held,
          LrgMotorInput *out)
{
	lrg_motor_input_init (out);
	out->controls.throttle = ((held & 1u) != 0 ? 0.6 : 0.0) + ((held & 2u) != 0 ? 0.37 : 0.0);
	out->controls.brake = (held & 4u) != 0 ? 0.71 : 0.0;
	out->controls.steer = ((held & 8u) != 0 ? -0.83 : 0.0) + ((held & 16u) != 0 ? 0.55 : 0.0);
	out->controls.hand_brake = (held & 32u) != 0 ? 1.0 : 0.0;
	if ((held & 64u) != 0)
		out->mode = LRG_GEARBOX_MODE_REVERSE;
	out->horn = (held & 128u) != 0;
	out->lights = (held & 128u) != 0 ? LRG_CAR_LIGHTS_LOW : LRG_CAR_LIGHTS_OFF;
}

static void
feel (guint32           held,
      LrgInputSnapshot *input)
{
	LrgMotorInput is;
	guint         i;

	input_of (held, &is);
	for (i = 0; i < FIRST; i++)
		lrg_input_snapshot_set_down (input, i, (held >> i & 1u) != 0);
	lrg_motor_input_to_snapshot (&is, input, FIRST);
}

static gpointer
arena_make (LrgSimulation *simulation,
            guint64        seed)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	Arena                        *self = g_new0 (Arena, 1);
	guint                         i;

	g_assert_no_error (error);
	self->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (self->world);
	g_assert_true (lrg_level_instantiate_3d (from, self->world, NULL, &error));
	g_assert_no_error (error);
	def = lrg_motor_vehicle_def_new_from_data (car, -1, NULL, &error);
	g_assert_no_error (error);
	self->field = (LrgGroundComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (self->world, "Field"), LRG_TYPE_GROUND_COMPONENT);
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Car %u", i);

		self->cars[i] = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (self->world, name), LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
		lrg_motor_vehicle_component_set_def (self->cars[i], def);
		g_object_set (self->cars[i], "systems", preset, NULL);
	}
	/* cars get their bodies, and the ground its own, with the first step */
	lrg_world3d_step (self->world, 1.0f / 60.0f);
	self->bodies = lrg_dynamics_state_new (lrg_world3d_get_physics (self->world));
	if (simulation == NULL)
		return self;
	lrg_simulation_add_object (simulation, G_OBJECT (self->field));
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
		lrg_simulation_add_object (simulation, G_OBJECT (self->cars[i]));
	lrg_simulation_add_object (simulation, G_OBJECT (self->bodies));
	return self;
}

static void
arena_tick (gpointer       game,
            LrgSimulation *simulation,
            gdouble        step)
{
	Arena *self = (Arena *) game;
	guint  i;

	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		LrgMotorInput is;

		lrg_motor_input_from_snapshot (&is, lrg_simulation_get_input (simulation, i), FIRST);
		lrg_motor_input_apply (&is, self->cars[i]);
	}
	lrg_world3d_step (self->world, (gfloat) step);
}

static void
arena_clear (gpointer game)
{
	Arena *self = (Arena *) game;

	g_clear_object (&self->bodies);
	g_clear_object (&self->world);
	g_free (self);
}

/* ---------------------------------------------------------------- the input ---- */

static void
test_input (void)
{
	g_autoptr(GRand)            random = g_rand_new_with_seed (17);
	g_autoptr(LrgInputSnapshot) snapshot = lrg_input_snapshot_new ();
	g_autoptr(LrgMotorInput)    copy = NULL;
	LrgMotorInput               is, got;
	guint8                      data[LRG_MOTOR_INPUT_SIZE], again[LRG_MOTOR_INPUT_SIZE];
	guint                       i, k, refused = 0;

	lrg_motor_input_init (&is);
	g_assert_true (is.controls.ignition);
	g_assert_cmpint (is.mode, ==, LRG_GEARBOX_MODE_DRIVE);
	lrg_motor_input_pack (&is, data);
	/* nothing pressed, ignition, lever at 3 */
	{
		const guint8 by_hand[LRG_MOTOR_INPUT_SIZE] = { 0, 0, 0, 0, 0, 0, 0, 0x01, 0x0c };

		g_assert_cmpmem (data, sizeof data, by_hand, sizeof by_hand);
	}
	is.controls.throttle = 0.5;
	is.controls.steer = -1.0;
	is.gear = 4;
	is.indicator = -1;
	is.wipers = 3;
	is.lights = LRG_CAR_LIGHTS_HIGH;
	lrg_motor_input_pack (&is, data);
	{
		/* 0.5 x 255 = 127.5 -> 128; -32767 = 0x8001; 1 + 3 << 4 + 1 << 6 + 3 << 8 + 3 << 10 = 0x0f71 */
		const guint8 by_hand[LRG_MOTOR_INPUT_SIZE] = { 128, 0, 0, 0, 0x01, 0x80, 4, 0x71, 0x0f };

		g_assert_cmpmem (data, sizeof data, by_hand, sizeof by_hand);
	}
	/* no numbers, and too much of everything */
	is.controls.throttle = NAN;
	is.controls.brake = 7.0;
	is.controls.clutch = -INFINITY;
	is.controls.steer = NAN;
	is.gear = 1000;
	is.wipers = 9;
	is.mode = LRG_GEARBOX_MODE_REVERSE;
	lrg_motor_input_round (&is);
	g_assert_cmpfloat (is.controls.throttle, ==, 0.0);
	g_assert_cmpfloat (is.controls.brake, ==, 1.0);
	g_assert_cmpfloat (is.controls.clutch, ==, 0.0);
	g_assert_cmpfloat (is.controls.steer, ==, 0.0);
	g_assert_cmpint (is.gear, ==, 0);
	g_assert_cmpuint (is.wipers, ==, 3);

	/* any input comes back as it was rounded, by both ways */
	for (i = 0; i < 2000; i++)
	{
		lrg_motor_input_init (&is);
		is.controls.throttle = g_rand_double (random);
		is.controls.brake = g_rand_double (random);
		is.controls.clutch = g_rand_double (random);
		is.controls.hand_brake = g_rand_double (random);
		is.controls.steer = g_rand_double_range (random, -1.0, 1.0);
		is.controls.ignition = g_rand_boolean (random);
		is.controls.starter = g_rand_boolean (random);
		is.mode = (LrgGearboxMode) g_rand_int_range (random, 0, 5);
		is.gear = is.mode == LRG_GEARBOX_MODE_REVERSE ? -g_rand_int_range (random, 0, LRG_GEARBOX_REVERSE + 1)
		        : is.mode >= LRG_GEARBOX_MODE_DRIVE ? g_rand_int_range (random, 0, LRG_GEARBOX_FORWARD + 1) : 0;
		is.lights = (LrgCarLights) g_rand_int_range (random, 0, 4);
		is.indicator = g_rand_int_range (random, -1, 2);
		is.hazard = g_rand_boolean (random);
		is.horn = g_rand_boolean (random);
		is.wipers = (guint) g_rand_int_range (random, 0, 4);
		g_clear_pointer (&copy, lrg_motor_input_free);
		copy = lrg_motor_input_copy (&is);
		lrg_motor_input_round (&is);
		g_assert_true (lrg_motor_input_equal (&is, copy));
		g_assert_cmpfloat_with_epsilon (is.controls.throttle, copy->controls.throttle, 0.5 / 255.0 + 1e-12);
		g_assert_cmpfloat_with_epsilon (is.controls.steer, copy->controls.steer, 0.5 / 32767.0 + 1e-12);
		lrg_motor_input_pack (copy, data);
		memset (&got, 0xff, sizeof got);
		g_assert_true (lrg_motor_input_unpack (&got, data));
		lrg_motor_input_pack (&got, again);
		g_assert_cmpmem (data, sizeof data, again, sizeof again);
		g_assert_cmpfloat (got.controls.steer, ==, is.controls.steer);
		lrg_motor_input_to_snapshot (copy, snapshot, 40);
		lrg_motor_input_from_snapshot (&got, snapshot, 40);
		g_assert_cmpfloat (got.controls.throttle, ==, is.controls.throttle);
		g_assert_cmpfloat (got.controls.steer, ==, is.controls.steer);
		g_assert_true (lrg_motor_input_equal (&got, &is));
	}
	is.gear = 0;
	is.horn = !is.horn;
	g_assert_false (lrg_motor_input_equal (&got, &is));

	/* any bytes: refused without a change, or what comes out packs to them again */
	for (i = 0; i < 20000; i++)
	{
		for (k = 0; k < sizeof data; k++)
			data[k] = (guint8) g_rand_int (random);
		data[8] &= 0x1f;
		data[6] = (guint8) g_rand_int_range (random, -6, 21);
		memset (&got, 0x5a, sizeof got);
		if (lrg_motor_input_unpack (&got, data))
		{
			lrg_motor_input_pack (&got, again);
			g_assert_cmpmem (data, sizeof data, again, sizeof again);
			continue;
		}
		refused++;
		for (k = 0; k < sizeof got; k++)
			g_assert_cmpuint (((const guint8 *) &got)[k], ==, 0x5a);
	}
	g_assert_cmpuint (refused, >, 1000);
	g_assert_cmpuint (refused, <, 19000);

	/* one who has gone, and one who lies */
	lrg_input_snapshot_clear (snapshot);
	lrg_motor_input_from_snapshot (&got, snapshot, 0);
	g_assert_false (got.controls.ignition);
	g_assert_cmpint (got.mode, ==, LRG_GEARBOX_MODE_NEUTRAL);
	lrg_input_snapshot_set_down_mask (snapshot, G_MAXUINT64);
	lrg_input_snapshot_set_axis (snapshot, 0, NAN);
	lrg_input_snapshot_set_axis (snapshot, 1, 1e30f);
	lrg_input_snapshot_set_axis (snapshot, 4, -INFINITY);
	lrg_motor_input_from_snapshot (&got, snapshot, 0);
	g_assert_cmpfloat (got.controls.throttle, ==, 0.0);
	g_assert_cmpfloat (got.controls.brake, ==, 1.0);
	g_assert_cmpfloat (got.controls.steer, ==, -1.0);
	g_assert_cmpint (got.mode, ==, LRG_GEARBOX_MODE_NEUTRAL);
	g_assert_cmpint (got.gear, ==, 0);
}

/* What is applied to a car is what is taken from it */
static void
test_apply (void)
{
	Arena         *arena = (Arena *) arena_make (NULL, 0);
	LrgCarSwitches switches;
	LrgMotorInput  is, got;
	LrgGearbox    *box = lrg_motor_vehicle_get_gearbox (lrg_motor_vehicle_component_get_vehicle (arena->cars[0]));
	LrgGearboxOutput now;
	guint          i;

	memset (&switches, 0, sizeof switches);
	switches.blower = 0.5;
	lrg_motor_vehicle_component_set_switches (arena->cars[0], &switches);
	lrg_motor_input_init (&is);
	is.controls.throttle = 0.6;
	is.controls.steer = 0.2;
	is.lights = LRG_CAR_LIGHTS_LOW;
	is.indicator = 1;
	is.mode = LRG_GEARBOX_MODE_MANUAL;
	is.gear = 1;
	lrg_motor_input_apply (&is, arena->cars[0]);
	lrg_motor_input_take (&got, arena->cars[0]);
	g_assert_true (lrg_motor_input_equal (&is, &got));
	lrg_motor_vehicle_component_get_switches (arena->cars[0], &switches);
	g_assert_cmpfloat (switches.blower, ==, 0.5);
	for (i = 0; i < 100; i++)
	{
		lrg_motor_input_apply (&is, arena->cars[0]);
		lrg_world3d_step (arena->world, 1.0f / 60.0f);
	}
	/* second gear is asked for in each tick while the paddle is pulled, and shifted to once */
	is.gear = 2;
	for (i = 0; i < 45; i++)
	{
		if (i == 10)
			is.gear = 0;
		lrg_motor_input_apply (&is, arena->cars[0]);
		lrg_world3d_step (arena->world, 1.0f / 60.0f);
		lrg_gearbox_read (box, &now);
		if (now.coming != 2) g_error ("at %u: gear %d coming %d crank %.1f out %.2f", i, now.gear, now.coming, now.crank_speed, now.input_speed);
	}
	g_assert_cmpint (now.gear, ==, 2);
	g_assert_false (now.shifting);
	is.gear = 0;
	is.mode = LRG_GEARBOX_MODE_NEUTRAL;
	lrg_motor_input_apply (&is, arena->cars[0]);
	g_assert_cmpint (lrg_gearbox_get_mode (box), ==, LRG_GEARBOX_MODE_NEUTRAL);
	arena_clear (arena);
}

/* --------------------------------------------------------------- the bodies ---- */

static GBytes *
state_of (gpointer object)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (object), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
put_state (gpointer  object,
           GBytes   *bytes,
           GError  **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (object), buffer, error);
}

/* A pile of boxes and a ball on a plane, a wall that a lift pushes */
static LrgDynamicsWorld *
make_pile (guint n)
{
	LrgDynamicsWorld          *world = lrg_dynamics_world_new ();
	const gfloat               up[3] = { 0.0f, 1.0f, 0.0f }, gravity[3] = { 0.0f, -9.81f, 0.0f };
	const gfloat               wall_at[3] = { 0.0f, 0.2f, 0.0f };
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f, 0.3f, 0.4f);
	g_autoptr(LrgPhysicsShape) wall = lrg_physics_shape_new_box (3.0f, 0.2f, 3.0f);
	guint                      i, id;

	lrg_dynamics_world_set_gravity (world, gravity, NULL);
	g_assert_true (lrg_dynamics_world_add_plane (world, up, 0.0f, &id, NULL));
	g_assert_true (lrg_dynamics_world_add_body (world, wall, LRG_DYNAMICS_BODY_STATIC, 0.0f, wall_at, NULL, &id, NULL));
	for (i = 0; i < n; i++)
	{
		const gfloat at[3] = { 0.11f * (gfloat) (i % 5), 0.8f + 0.65f * (gfloat) i, 0.07f * (gfloat) (i % 3) };

		g_assert_true (lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 10.0f + (gfloat) i, at, NULL, &id, NULL));
	}
	return world;
}

static void
test_bodies (void)
{
	g_autoptr(LrgDynamicsWorld) here = make_pile (9), there = make_pile (9), other = make_pile (8);
	g_autoptr(LrgDynamicsState) of_here = lrg_dynamics_state_new (here);
	g_autoptr(LrgDynamicsState) of_there = lrg_dynamics_state_new (there);
	g_autoptr(LrgDynamicsState) of_other = lrg_dynamics_state_new (other);
	g_autoptr(GBytes)           saved = NULL, before = NULL, after = NULL;
	g_autoptr(GRand)            random = g_rand_new_with_seed (5);
	g_autoptr(GError)           error = NULL;
	guint                       i, k, refused = 0;

	g_assert_true (lrg_dynamics_state_get_world (of_here) == here);
	for (i = 0; i < 300; i++)
		lrg_dynamics_world_step (here, 1.0f / 60.0f, NULL, NULL);
	saved = state_of (of_here);
	/* it goes back into itself, and into one that has never seen it; both go on alike */
	for (k = 0; k < 3; k++)
	{
		g_assert_true (put_state (of_there, saved, &error));
		g_assert_no_error (error);
		for (i = 0; i < 300; i++)
		{
			g_autoptr(GBytes) a = state_of (of_here), b = state_of (of_there);

			g_assert_true (g_bytes_equal (a, b));
			lrg_dynamics_world_step (here, 1.0f / 60.0f, NULL, NULL);
			lrg_dynamics_world_step (there, 1.0f / 60.0f, NULL, NULL);
		}
		g_assert_true (put_state (of_here, saved, &error));
	}

	/* damaged bytes and those of another world change nothing */
	g_assert_false (put_state (of_other, saved, &error));
	g_assert_error (error, LRG_DYNAMICS_ERROR, LRG_DYNAMICS_ERROR_STATE);
	g_clear_error (&error);
	before = state_of (of_there);
	for (i = 0; i < 3000; i++)
	{
		gsize               size = 0;
		gconstpointer       data = g_bytes_get_data (saved, &size);
		g_autofree guint8  *bad = (guint8 *) g_memdup2 (data, size);
		g_autoptr(GBytes)   bytes = NULL;

		if (i % 4 == 0)
			size = (gsize) g_rand_int_range (random, 0, (gint) size);
		else
			bad[g_rand_int_range (random, 0, (gint) size)] ^= (guint8) (1 << g_rand_int_range (random, 0, 8));
		bytes = g_bytes_new (bad, size);
		if (put_state (of_there, bytes, NULL))
		{
			/* another number is no damage that one could see */
			g_assert_true (put_state (of_there, before, &error));
			g_assert_no_error (error);
			continue;
		}
		refused++;
		after = state_of (of_there);
		g_assert_true (g_bytes_equal (before, after));
		g_clear_pointer (&after, g_bytes_unref);
	}
	g_assert_cmpuint (refused, >, 700);
}

/* ------------------------------------------------------------- over the net ---- */

static void
test_net (gconstpointer data)
{
	static const RollbackGame game = { arena_make, arena_tick, arena_clear, 8 };
	const guint               seeds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 1 : 60;
	const guint               part = GPOINTER_TO_UINT (data);
	guint                     seed;

	preset = LRG_VEHICLE_PRESET_STANDARD;
	for (seed = part; seed < seeds; seed += 6)
		rollback_check (&game, seed, 300);
}

/* A game that is loaded again and again goes on as one that never was: said for each object, so
 * that one can see which it is when something is not kept. */
static void
test_again (void)
{
	static const RollbackGame   game = { arena_make, arena_tick, arena_clear, 8 };
	LrgInputSnapshot           *inputs[ROLLBACK_PLAYERS], *wrongs[ROLLBACK_PLAYERS];
	guint32                     held[ROLLBACK_PLAYERS];
	g_autoptr(GRand)            random = g_rand_new_with_seed (4);
	guint                       round, i, k, n_wrong;

	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		inputs[i] = lrg_input_snapshot_new ();
		wrongs[i] = lrg_input_snapshot_new ();
	}
	for (round = 0; round < 8; round++)
	{
		const gboolean standard = round < 2;
		RollbackPeer *here = g_new0 (RollbackPeer, 1), *there = g_new0 (RollbackPeer, 1);

		preset = standard ? LRG_VEHICLE_PRESET_STANDARD : LRG_VEHICLE_PRESET_FULL;
		memset (held, 0, sizeof held);
		rollback_begin (here, &game, 1);
		rollback_begin (there, &game, 1);
		for (i = 0; i < 400; i++)
		{
			g_autoptr(GBytes) state = lrg_simulation_save_bytes (here->simulation);
			g_autoptr(GError) error = NULL;
			Arena            *a = (Arena *) here->game, *b = (Arena *) there->game;

			for (k = 0; k < ROLLBACK_PLAYERS; k++)
			{
				if (g_rand_int_range (random, 0, 12) == 0)
					held[k] ^= 1u << g_rand_int_range (random, 0, 8);
				feel (held[k], inputs[k]);
				feel (held[k] ^ 1u << g_rand_int_range (random, 0, 8), wrongs[k]);
			}
			/* it went another way before that, as when a guess was wrong */
			for (n_wrong = i % 24 == 0 ? 6 : 0; n_wrong > 0; n_wrong--)
				lrg_simulation_step (there->simulation, wrongs, ROLLBACK_PLAYERS);
			/* what is not kept may show only some ticks later */
			if (i % 8 == 0)
				g_assert_true (lrg_simulation_load_bytes (there->simulation, state, &error));
			g_assert_no_error (error);
			lrg_simulation_step (here->simulation, inputs, ROLLBACK_PLAYERS);
			lrg_simulation_step (there->simulation, inputs, ROLLBACK_PLAYERS);
			for (k = 0; k < 2u + ROLLBACK_PLAYERS; k++)
			{
				g_autoptr(GBytes) one = state_of (k == 0 ? (gpointer) a->field : k == 1 ? (gpointer) a->bodies : (gpointer) a->cars[k - 2u]);
				g_autoptr(GBytes) two = state_of (k == 0 ? (gpointer) b->field : k == 1 ? (gpointer) b->bodies : (gpointer) b->cars[k - 2u]);
				gsize             n = 0, m = 0, at;
				const guint8     *p = (const guint8 *) g_bytes_get_data (one, &n), *q = (const guint8 *) g_bytes_get_data (two, &m);

				for (at = 0; at < MIN (n, m) && p[at] == q[at]; at++)
					;
				if (at < n || n != m)
					g_error ("%s, tick %u: object %u is another from byte %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " on", standard ? "standard" : "full", i, k, at, n);
			}
		}
		rollback_end (here);
		rollback_end (there);
	}
	for (i = 0; i < ROLLBACK_PLAYERS; i++)
	{
		lrg_input_snapshot_free (inputs[i]);
		lrg_input_snapshot_free (wrongs[i]);
	}
	preset = LRG_VEHICLE_PRESET_STANDARD;
}

/* the same with everything that a car can have */
static void
test_net_full (void)
{
	static const RollbackGame game = { arena_make, arena_tick, arena_clear, 8 };
	const guint               seeds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 1 : 6;
	guint                     seed;

	preset = LRG_VEHICLE_PRESET_FULL;
	for (seed = 0; seed < seeds; seed++)
		rollback_check (&game, 100 + seed, 300);
	preset = LRG_VEHICLE_PRESET_STANDARD;
}

/* What it costs; only printed. */
static void
test_cost (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgSimulation)  simulation = lrg_simulation_new (1);
		g_autoptr(LrgInputSnapshot) input = lrg_input_snapshot_new ();
		LrgInputSnapshot         *inputs[ROLLBACK_PLAYERS];
		g_autoptr(GTimer)         timer = g_timer_new ();
		g_autoptr(GBytes)         ground = NULL, one = NULL, bodies = NULL, all = NULL;
		gdouble                   stepped, saved, loaded;
		RollbackPeer             *peer;
		Arena                    *arena;
		guint                     i;

		preset = k == 0 ? LRG_VEHICLE_PRESET_STANDARD : LRG_VEHICLE_PRESET_FULL;
		{
			static const RollbackGame game = { arena_make, arena_tick, arena_clear, 8 };

			peer = g_new0 (RollbackPeer, 1);
			rollback_begin (peer, &game, 1);
		}
		feel (1u | 2u | 8u, input);
		for (i = 0; i < ROLLBACK_PLAYERS; i++)
			inputs[i] = input;
		g_timer_start (timer);
		for (i = 0; i < 300; i++)
			lrg_simulation_step (peer->simulation, inputs, ROLLBACK_PLAYERS);
		stepped = g_timer_elapsed (timer, NULL) / 300.0;
		g_timer_start (timer);
		for (i = 0; i < 50; i++)
		{
			g_clear_pointer (&all, g_bytes_unref);
			all = lrg_simulation_save_bytes (peer->simulation);
		}
		saved = g_timer_elapsed (timer, NULL) / 50.0;
		g_timer_start (timer);
		for (i = 0; i < 50; i++)
			g_assert_true (lrg_simulation_load_bytes (peer->simulation, all, NULL));
		loaded = g_timer_elapsed (timer, NULL) / 50.0;
		arena = (Arena *) peer->game;
		ground = state_of (arena->field);
		one = state_of (arena->cars[0]);
		bodies = state_of (arena->bodies);
		g_test_message ("%s: a step %.2f ms, saving %.3f ms, loading %.3f ms; %.1f kB: ground of %u tiles %.1f, a car %.1f, bodies %.1f",
		                k == 0 ? "standard" : "full", 1e3 * stepped, 1e3 * saved, 1e3 * loaded, g_bytes_get_size (all) / 1e3,
		                lrg_ground_get_n_tiles (lrg_ground_component_get_ground (arena->field)),
		                g_bytes_get_size (ground) / 1e3, g_bytes_get_size (one) / 1e3, g_bytes_get_size (bodies) / 1e3);
		rollback_end (peer);
	}
	preset = LRG_VEHICLE_PRESET_STANDARD;
}

int
main (int   argc,
      char *argv[])
{
	guint i;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/vehicle-rollback/input", test_input);
	g_test_add_func ("/vehicle-rollback/apply", test_apply);
	g_test_add_func ("/vehicle-rollback/bodies", test_bodies);
	g_test_add_func ("/vehicle-rollback/again", test_again);
	for (i = 0; i < 6; i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/vehicle-rollback/net/%u", i);

		g_test_add_data_func (path, GUINT_TO_POINTER (i), test_net);
	}
	g_test_add_func ("/vehicle-rollback/net-full", test_net_full);
	g_test_add_func ("/vehicle-rollback/cost", test_cost);
	return g_test_run ();
}
