/* lrg-build-scene.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody of any height, weight and build on a floor, and how deep their own limbs are in
 * each other.
 */

#pragma once

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define G 9.81

typedef struct
{
	const gchar *name;
	gdouble      height;
	gdouble      mass;
	gdouble      female;
	gdouble      belly;
	gdouble      hips;
	gdouble      shoulders;
	gdouble      muscle;
	gdouble      load;       /* kg on the shoulders */
	gboolean     old;        /* as it was: a mean body made heavier */
} Build;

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
} Somebody;

static inline LrgRig *
somebody_rig (gdouble height)
{
	g_autofree gchar *path = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", "person.rig.yaml", NULL);
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgRig) rig = lrg_rig_new_from_file (path, &error);

	g_assert_no_error (error);
	return fabs (height - 1.76) < 1e-9 ? g_steal_pointer (&rig) : lrg_rig_new_scaled (rig, height / 1.76);
}

static inline void
somebody_begin (Somebody    *who,
                const Build *how,
                gdouble      friction,
                gdouble      high)
{
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (60.0f, 0.5f, 60.0f);
	const gfloat               gravity[3] = { 0.0f, (gfloat) -G, 0.0f };
	const gfloat               under[3] = { 0.0f, -0.5f, 0.0f };
	LrgBodyBuild               build;
	LrgBonePose                root;
	guint                      i;

	memset (who, 0, sizeof *who);
	who->rig = somebody_rig (how->height);
	g_assert_true (lrg_body_build_init (&build, how->height, how->mass, how->female));
	build.belly = how->belly;
	build.hips = how->hips;
	build.shoulders = how->shoulders;
	build.muscle = how->muscle;
	who->asset = how->old ? lrg_physics_asset_new_for_person (who->rig, how->mass, how->female, &error) : lrg_physics_asset_new_for_build (who->rig, &build, &error);
	g_assert_no_error (error);
	who->world = lrg_dynamics_world_new ();
	who->skeleton = lrg_rig_create_skeleton (who->rig);
	lrg_dynamics_world_set_gravity (who->world, gravity, NULL);
	lrg_dynamics_world_set_keeps_spin (who->world, TRUE);
	lrg_dynamics_world_set_pushes_at_one_place (who->world, TRUE);
	lrg_dynamics_world_add_body (who->world, box, LRG_DYNAMICS_BODY_STATIC, 0.0f, under, NULL, &who->floor, NULL);
	lrg_dynamics_world_set_body_material (who->world, who->floor, (gfloat) friction, 0.0f, NULL);
	who->ragdoll = lrg_ragdoll_new (who->asset, who->skeleton, &error);
	g_assert_no_error (error);
	lrg_bone_pose_set_identity (&root);
	root.position_y = (gfloat) high;
	lrg_ragdoll_set_root_transform (who->ragdoll, &root);
	g_assert_true (lrg_ragdoll_add_to_world (who->ragdoll, who->world, &error));
	for (i = 0; i < lrg_ragdoll_get_part_count (who->ragdoll); i++)
		/* what a world takes for its air, five per cent of the speed each second, is not in the books */
		g_assert_true (lrg_dynamics_world_set_damping (who->world, lrg_ragdoll_get_body (who->ragdoll, i), 0.0f, 0.0f, NULL));
	for (i = 0; i < lrg_ragdoll_get_part_count (who->ragdoll); i++)
		lrg_dynamics_world_set_body_material (who->world, lrg_ragdoll_get_body (who->ragdoll, i), (gfloat) friction, 0.0f, NULL);
	who->body = lrg_living_body_new (who->ragdoll, &error);
	g_assert_no_error (error);
	g_object_set (who->body, "female", (gfloat) how->female, NULL);
	if (!how->old)
		g_object_set (who->body, "body-mass", (gfloat) lrg_body_build_get_muscle_mass (&build), NULL);
	if (how->load > 0.0)
	{
		/* on the shoulders: at the top of the chest */
		const gint   part = lrg_physics_asset_find_part (who->asset, "chest");
		const guint  body = lrg_ragdoll_get_body (who->ragdoll, (guint) part);
		const gfloat own = lrg_physics_asset_get_part (who->asset, (guint) part)->mass, load = (gfloat) how->load, up = (gfloat) (0.20 * how->height / 1.76);
		const gfloat center[3] = { 0.0f, up * load / (own + load), 0.0f };
		const gfloat spread = up * up * own * load / (own + load);
		gfloat       inertia[9] = { 0.0f }, was[3];

		g_assert_true (lrg_dynamics_world_get_inertia (who->world, body, was, NULL));
		inertia[0] = was[0] + spread + 0.03f * load;
		inertia[4] = was[1] + 0.03f * load;
		inertia[8] = was[2] + spread + 0.03f * load;
		g_assert_true (lrg_dynamics_world_change_mass (who->world, body, LRG_DYNAMICS_MASS_JOINS, own + load, center, inertia, NULL, &error));
	}
}

static inline void
somebody_end (Somebody *who)
{
	g_clear_object (&who->body);
	g_clear_object (&who->ragdoll);
	g_clear_object (&who->skeleton);
	g_clear_object (&who->world);
	g_clear_object (&who->asset);
	g_clear_object (&who->rig);
}

static inline void
somebody_step (Somebody *who)
{
	lrg_dynamics_world_step (who->world, 1.0f / 60.0f, NULL, NULL);
	who->time += 1.0 / 60.0;
}

static inline void
somebody_wait (Somebody *who,
               gdouble   seconds)
{
	const gdouble until = who->time + seconds - 1e-6;

	while (who->time < until)
		somebody_step (who);
}

/* m over the floor */
static inline gdouble
somebody_high (Somebody *who)
{
	gfloat at[3];

	lrg_living_body_get_balance (who->body, at, NULL, NULL);
	return at[1];
}

/* --- limbs in each other --- */

/* m that a point is outside of the core of a part (the line of a capsule, or the box), and
 * the radius round that */
static inline gdouble
somebody_outside (Somebody     *who,
                  guint         part,
                  const gfloat *point,
                  gdouble      *radius)
{
	const guint                body = lrg_ragdoll_get_body (who->ragdoll, part);
	const LrgPhysicsAssetPart *shape = lrg_physics_asset_get_part (who->asset, part);
	gfloat                     m[16];
	gdouble                    at[3], out = 0.0, in = -G_MAXDOUBLE;
	guint                      k;

	g_assert_true (lrg_dynamics_world_get_transform (who->world, body, m, NULL));
	for (k = 0; k < 3; k++)
		at[k] = (point[0] - m[12]) * m[4 * k] + (point[1] - m[13]) * m[4 * k + 1] + (point[2] - m[14]) * m[4 * k + 2];
	*radius = shape->shape == LRG_PHYSICS_ASSET_SHAPE_BOX ? 0.0 : shape->radius;
	for (k = 0; k < 3; k++)
	{
		const gdouble half = shape->shape == LRG_PHYSICS_ASSET_SHAPE_BOX ? shape->half_extents[k] : shape->shape == LRG_PHYSICS_ASSET_SHAPE_CAPSULE && k == 1 ? shape->half_height : 0.0;
		const gdouble by = fabs (at[k]) - half;

		out += by > 0.0 ? by * by : 0.0;
		in = MAX (in, by);
	}
	return out > 0.0 ? sqrt (out) : shape->shape == LRG_PHYSICS_ASSET_SHAPE_BOX ? in : 0.0;
}

/* m that part @a is in part @b: along the line of @a, of which the first @skip stays out */
static inline gdouble
somebody_depth (Somebody *who,
                guint     a,
                guint     b,
                gdouble   skip)
{
	const LrgPhysicsAssetPart *shape = lrg_physics_asset_get_part (who->asset, a);
	const guint                body = lrg_ragdoll_get_body (who->ragdoll, a);
	const gboolean             box = shape->shape == LRG_PHYSICS_ASSET_SHAPE_BOX;
	gfloat                     m[16];
	gdouble                    deepest = -G_MAXDOUBLE;
	guint                      i, k;

	g_assert_true (lrg_dynamics_world_get_transform (who->world, body, m, NULL));
	for (i = 0; i <= 24; i++)
	{
		/* the axis of a limb points to its far end; of a foot along the sole */
		const gdouble s = skip + (1.0 - skip) * i / 24.0;
		const guint   axis = box ? 0u : 1u;
		const gdouble thick = box ? MIN (shape->half_extents[1], shape->half_extents[2]) : shape->radius;
		const gdouble along = (2.0 * s - 1.0) * (box ? shape->half_extents[0] - thick : shape->half_height);
		gfloat        point[3];
		gdouble       radius, out;

		for (k = 0; k < 3; k++)
			point[k] = (gfloat) (m[12 + k] + along * m[4 * axis + k]);
		out = somebody_outside (who, b, point, &radius);
		deepest = MAX (deepest, thick + radius - out);
	}
	return deepest;
}
