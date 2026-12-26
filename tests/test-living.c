/* test-living.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Living bodies: somebody of the bones of examples/photoreal-game who is pushed, dropped,
 * shot at and knocked over, on nothing but their own feet; and what is measured of people
 * against it.  How far off each may be was written down before the first run.
 */

#include "lrg-living-scene.h"
#include "lrg-physics-check.h"

#define G 9.81

typedef struct
{
	LrgRig           *rig;
	LrgPhysicsAsset  *asset;
	LrgDynamicsWorld *world;
	LrgSkeleton      *skeleton;
	LrgRagdoll       *ragdoll;
	LrgLivingBody    *body;
	guint             floor;
	gdouble           time;
} Man;

typedef struct
{
	gdouble mass;
	gdouble female;
	gdouble friction;
	gdouble slope;        /* rad, up towards +x */
	gdouble high;         /* m over the floor */
	gdouble pitch;        /* rad, turned back */
	gfloat  velocity[3];
} Setup;

static const Setup usual = { 75.0, 0.0, 0.8, 0.0, 0.0, 0.0, { 0.0f, 0.0f, 0.0f } };

static LrgRig *
people_rig (void)
{
	g_autofree gchar *path = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", "person.rig.yaml", NULL);
	g_autoptr(GError) error = NULL;
	LrgRig           *rig = lrg_rig_new_from_file (path, &error);

	g_assert_no_error (error);
	return rig;
}

static void
man_begin (Man         *man,
           const Setup *how)
{
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (60.0f, 0.5f, 60.0f);
	const gfloat               gravity[3] = { 0.0f, (gfloat) -G, 0.0f };
	const gfloat               under[3] = { 0.5f * sinf ((gfloat) how->slope), -0.5f * cosf ((gfloat) how->slope), 0.0f };
	const gfloat               tilt[4] = { 0.0f, 0.0f, sinf (0.5f * (gfloat) how->slope), cosf (0.5f * (gfloat) how->slope) };
	LrgBonePose                root;
	guint                      i;

	memset (man, 0, sizeof *man);
	man->rig = people_rig ();
	man->asset = lrg_physics_asset_new_for_person (man->rig, how->mass, how->female, &error);
	g_assert_no_error (error);
	man->world = lrg_dynamics_world_new ();
	man->skeleton = lrg_rig_create_skeleton (man->rig);
	lrg_dynamics_world_set_gravity (man->world, gravity, NULL);
	lrg_dynamics_world_add_body (man->world, box, LRG_DYNAMICS_BODY_STATIC, 0.0f, under, tilt, &man->floor, NULL);
	lrg_dynamics_world_set_body_material (man->world, man->floor, (gfloat) how->friction, 0.0f, NULL);
	man->ragdoll = lrg_ragdoll_new (man->asset, man->skeleton, &error);
	g_assert_no_error (error);
	lrg_bone_pose_set_identity (&root);
	root.position_y = (gfloat) how->high;
	root.rotation_z = sinf (0.5f * (gfloat) how->pitch);
	root.rotation_w = cosf (0.5f * (gfloat) how->pitch);
	lrg_ragdoll_set_root_transform (man->ragdoll, &root);
	g_assert_true (lrg_ragdoll_add_to_world (man->ragdoll, man->world, &error));
	for (i = 0; i < lrg_ragdoll_get_part_count (man->ragdoll); i++)
		lrg_dynamics_world_set_body_material (man->world, lrg_ragdoll_get_body (man->ragdoll, i), (gfloat) how->friction, 0.0f, NULL);
	lrg_ragdoll_set_linear_velocity (man->ragdoll, how->velocity);
	man->body = lrg_living_body_new (man->ragdoll, &error);
	g_assert_no_error (error);
	g_object_set (man->body, "female", (gfloat) how->female, NULL);
}

static void
man_end (Man *man)
{
	g_clear_object (&man->body);
	g_clear_object (&man->ragdoll);
	g_clear_object (&man->skeleton);
	g_clear_object (&man->world);
	g_clear_object (&man->asset);
	g_clear_object (&man->rig);
}

static void
man_step (Man *man)
{
	lrg_dynamics_world_step (man->world, 1.0f / 60.0f, NULL, NULL);
	man->time += 1.0 / 60.0;
}

static void
man_wait (Man     *man,
          gdouble  seconds)
{
	const gdouble until = man->time + seconds - 1e-6;

	while (man->time < until)
		man_step (man);
}

/* @impulse N s within @seconds, along x and z */
static void
man_push (Man         *man,
          const gchar *bone,
          gdouble      x,
          gdouble      z,
          gdouble      seconds)
{
	const guint  n = (guint) (seconds * 60.0 + 0.5);
	const gfloat one[3] = { (gfloat) (x / n), 0.0f, (gfloat) (z / n) };
	guint        i;

	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_living_body_push (man->body, bone, one, NULL));
		man_step (man);
	}
}

static gdouble
man_height (Man *man)
{
	gfloat at[3];

	lrg_living_body_get_balance (man->body, at, NULL, NULL);
	return at[1];
}

static guint
man_part (Man         *man,
          const gchar *bone)
{
	const gint part = lrg_physics_asset_find_part (man->asset, bone);

	g_assert_cmpint (part, >=, 0);
	return lrg_ragdoll_get_body (man->ragdoll, (guint) part);
}

/* ==========================================================================
 * Against people.  Written down, with how far off each may be, before any of
 * these had been measured here.
 * ========================================================================== */

/* McGreavy et al. 2020, "Unified push recovery fundamentals", ICRA, table II: the largest
 * push at the tail bone, in ms of the body's weight, that was met with the pressure under
 * the feet alone, and with the trunk as well; with steps all of up to 77 ms were met. */
#define PUSH_FEET (52.0)
#define PUSH_TRUNK (59.0)
#define PUSH_ALLOWED (12.0)
#define PUSH_STEPS (77.0)
/* Hasegawa et al. 2021, Front Hum Neurosci 15, 674960, table 2: a step back when the floor
 * is moved unexpectedly: s until the foot leaves the ground, s until it is down again */
#define STEP_BEGINS (0.32)
#define STEP_BEGINS_ALLOWED (0.10)
#define STEP_TAKES (0.20)
#define STEP_TAKES_ALLOWED (0.08)
/* Thelen et al. 1997, J Gerontol 52A(1), M8 (its abstract): the largest lean young men
 * were let go from and caught themselves with one step, degrees */
#define LEAN (32.5)
#define LEAN_ALLOWED (5.0)
/* Drop landings on a hard floor, the second and larger peak, N/kg: Hou et al. 2005, ISBS,
 * p. 191, table 1; and from 1.28 m, weights: McNitt-Gray's recreational athletes as in
 * Niu et al. 2014 (PMC4160626).  A quarter off is allowed. */
#define LAND_30 (26.4)
#define LAND_60 (34.1)
#define LAND_128 (9.1 * G)
/* Karger and Kneubuehl 1996, Int J Legal Med 109, 147, table 1: m/s of 80 kg that a bullet
 * stays in; it is rounded there */
#define SHOT_9MM (0.035)
#define SHOT_9MM_ALLOWED (0.003)
#define SHOT_SLUG (0.15)
#define SHOT_SLUG_ALLOWED (0.012)

/* ==========================================================================
 * Standing and stepping
 * ========================================================================== */

/* Nothing happens: no sway anybody sees, and then nothing at all.  All of the weight is on
 * the feet. */
static void
test_stands (void)
{
	Man      man;
	gboolean asleep = FALSE;
	gfloat   before[3];
	gfloat   after[3];
	gfloat   most = 0.0f;
	guint    i;

	man_begin (&man, &usual);
	g_assert_true (lrg_living_body_get_ragdoll (man.body) == man.ragdoll);
	man_wait (&man, 2.0);
	g_assert_cmpint (lrg_living_body_get_state (man.body), ==, LRG_LIVING_STANDS);
	g_assert_cmpfloat_with_epsilon (lrg_living_body_get_foot_force (man.body, 0) + lrg_living_body_get_foot_force (man.body, 1), 75.0 * G, 40.0);
	g_assert_cmpfloat (lrg_living_body_get_help_used (man.body), ==, 0.0f);
	lrg_living_body_get_balance (man.body, before, NULL, NULL);
	for (i = 0; i < 240 && !asleep; i++)
	{
		gfloat v[3];

		man_step (&man);
		lrg_living_body_get_balance (man.body, after, v, NULL);
		most = MAX (most, sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
		lrg_dynamics_world_get_sleeping (man.world, man_part (&man, "hips"), &asleep, NULL);
	}
	g_test_message ("at rest after %.1f s, %.1f mm/s at most before; the centre of mass %.1f mm on", man.time, 1000.0 * most, 1000.0 * fabsf (after[0] - before[0]));
	g_assert_true (asleep);
	g_assert_cmpfloat (most, <, 0.05f);
	g_assert_cmpuint (lrg_living_body_get_n_steps (man.body), ==, 0);
	g_assert_cmpfloat (man_height (&man), >, 0.9);
	man_end (&man);
}

/* the largest push along (x, z), N s, that is met without a step and, @steps, at all */
static gdouble
largest_push (gdouble  x,
              gdouble  z,
              gboolean steps,
              gdouble  friction)
{
	Setup   setup = usual;
	gdouble low = 5.0;
	gdouble high = 160.0;
	guint   i;

	setup.friction = friction;
	for (i = 0; i < 7; i++)
	{
		const gdouble push = 0.5 * (low + high);
		Man           man;
		gboolean      fine;

		man_begin (&man, &setup);
		man_wait (&man, 0.75);
		man_push (&man, "hips", x * push, z * push, 0.2);
		man_wait (&man, 4.0);
		fine = man_height (&man) > 0.75 && (steps || lrg_living_body_get_n_steps (man.body) == 0);
		man_end (&man);
		if (fine)
			low = push;
		else
			high = push;
	}
	return low;
}

/* A little push gives a sway, more a step, much more several, and too much a fall. */
static void
test_pushes (void)
{
	const gdouble feet = largest_push (1.0, 0.0, FALSE, 0.8);
	const gdouble caught = largest_push (1.0, 0.0, TRUE, 0.8);
	const gdouble back = largest_push (-1.0, 0.0, TRUE, 0.8);
	const gdouble side = largest_push (0.0, 1.0, TRUE, 0.8);
	const gdouble ice = largest_push (1.0, 0.0, TRUE, 0.06);

	g_test_message ("without a step %.0f N s; caught %.0f ahead, %.0f back, %.0f aside; on ice %.0f", feet, caught, back, side, ice);
	g_assert_cmpfloat (caught, >, feet + 3.0);
	g_assert_cmpfloat (ice, <, 0.6 * caught);
	g_assert_cmpfloat (MIN (back, side), >, 25.0);
}

/* The same in every direction, on a slope and with a load on the back: nothing is worse
 * than a stumble. */
static void
test_slope_and_load (void)
{
	Setup setup = usual;
	Man   man;
	guint chest;
	gfloat inertia[9];
	const gfloat behind[3] = { -0.09f, 0.0f, 0.0f };

	setup.slope = 0.14;
	man_begin (&man, &setup);
	man_wait (&man, 1.0);
	man_push (&man, "hips", 20.0, 0.0, 0.2);
	man_wait (&man, 4.0);
	g_assert_cmpint (lrg_living_body_get_state (man.body), <=, LRG_LIVING_STEPS);
	man_end (&man);

	man_begin (&man, &usual);
	chest = man_part (&man, "chest");
	g_assert_true (lrg_dynamics_world_get_inertia (man.world, chest, inertia, NULL));
	inertia[4] += 0.7f;
	inertia[8] += 0.7f;
	g_assert_true (lrg_dynamics_world_change_mass (man.world, chest, LRG_DYNAMICS_MASS_JOINS, 32.0f, behind, inertia, NULL, NULL));
	man_wait (&man, 3.0);
	g_assert_cmpint (lrg_living_body_get_state (man.body), <=, LRG_LIVING_STEPS);
	g_assert_cmpfloat (man_height (&man), >, 0.85);
	man_end (&man);
}

/* On something that starts to move he steps or sways, and rides along. */
static void
test_moving_floor (void)
{
	g_autoptr(LrgPhysicsShape) deck = lrg_physics_shape_new_box (3.0f, 0.1f, 3.0f);
	const gfloat               at[3] = { 0.0f, -0.1f, 0.0f };
	Man                        man;
	guint                      raft;
	guint                      i;
	gfloat                     v[3];

	man_begin (&man, &usual);
	lrg_dynamics_world_remove_body (man.world, man.floor, NULL);
	g_assert_true (lrg_dynamics_world_add_body (man.world, deck, LRG_DYNAMICS_BODY_KINEMATIC, 0.0f, at, NULL, &raft, NULL));
	lrg_dynamics_world_set_body_material (man.world, raft, 0.8f, 0.0f, NULL);
	man_wait (&man, 0.8);
	for (i = 0; i < 300; i++)
	{
		const gfloat to[3] = { 0.6f * MIN ((gfloat) i / 60.0f, 1.0f), 0.0f, 0.0f };

		lrg_dynamics_world_set_linear_velocity (man.world, raft, to, NULL);
		man_step (&man);
	}
	lrg_living_body_get_balance (man.body, NULL, v, NULL);
	g_test_message ("rides at %.2f m/s after %u steps", v[0], lrg_living_body_get_n_steps (man.body));
	g_assert_cmpfloat_with_epsilon (v[0], 0.6f, 0.12f);
	g_assert_cmpfloat (man_height (&man), >, 0.85);
	man_end (&man);
}

/* An ordinary ball does what a push of its momentum does; and all of the momentum is there:
 * what he gets the ball loses, before his feet have a say. */
static void
test_ball (void)
{
	g_autoptr(LrgPhysicsShape) round = lrg_physics_shape_new_sphere (0.11f);
	const gfloat               at[3] = { -1.0f, 1.25f, 0.0f };
	const gfloat               fast[3] = { 5.0f, 0.6f, 0.0f };
	Man                        man;
	guint                      ball;
	gfloat                     before[3];
	gfloat                     v[3];
	gfloat                     w[3];
	guint                      i;

	man_begin (&man, &usual);
	man_wait (&man, 1.0);
	g_assert_true (lrg_dynamics_world_add_body (man.world, round, LRG_DYNAMICS_BODY_DYNAMIC, 5.0f, at, NULL, &ball, NULL));
	lrg_dynamics_world_set_linear_velocity (man.world, ball, fast, NULL);
	lrg_living_body_get_balance (man.body, NULL, before, NULL);
	do
	{
		man_step (&man);
		lrg_dynamics_world_get_linear_velocity (man.world, ball, v, NULL);
	} while (v[0] > 4.9f && man.time < 3.0);
	lrg_living_body_get_balance (man.body, NULL, w, NULL);
	g_test_message ("the ball lost %.1f N s, he has %.1f", 5.0 * (fast[0] - v[0]), 75.0 * (w[0] - before[0]));
	g_assert_cmpfloat_with_epsilon (5.0f * (fast[0] - v[0]), 75.0f * (w[0] - before[0]), 2.5f);
	for (i = 0; i < 240; i++)
		man_step (&man);
	g_assert_cmpfloat (man_height (&man), >, 0.85);
	man_end (&man);
}

/* Two runs of it are the same to the last bit, whatever the frames were. */
static void
test_same (void)
{
	guint  run;
	gfloat end[2][3];

	for (run = 0; run < 2; run++)
	{
		Man   man;
		guint i;

		man_begin (&man, &usual);
		man_wait (&man, 0.5);
		man_push (&man, "chest", 40.0, 25.0, 0.2);
		if (run == 0)
			man_wait (&man, 3.0);
		else
			for (i = 0; i < 90; i++)
				lrg_dynamics_world_step (man.world, 1.0f / 30.0f, NULL, NULL);
		lrg_dynamics_world_get_position (man.world, man_part (&man, "head"), end[run], NULL);
		man_end (&man);
	}
	g_assert_cmpmem (end[0], sizeof end[0], end[1], sizeof end[1]);
}
