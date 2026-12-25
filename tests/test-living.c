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

