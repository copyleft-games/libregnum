/* lrg-living-scene.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A small person whose bones are those of examples/photoreal-game, and every bit of how
 * ragdolls and people whose strength goes fell before there were living bodies.  The
 * sums use only what there was at 10dd5490, so that the same file builds against that
 * library: that is where the sums in test-living-off.c are from.
 */

#pragma once

#include <glib/gstdio.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

static const gchar living_body_text[] =
	"version: 1\n"
	"shape:\n"
	"  type: union\n"
	"  smooth: 0.03\n"
	"  children:\n"
	"  - {type: capsule, from: [0, 0.96, 0], to: [0, 1.4, 0], radius: 0.12}\n"
	"  - {type: ellipsoid, radii: [0.09, 0.12, 0.08], location: [0, 1.62, 0]}\n"
	"  - {type: capsule, from: [0, 0.88, 0.09], to: [0, 0.05, 0.09], radius: 0.06}\n"
	"  - {type: capsule, from: [0, 0.88, -0.09], to: [0, 0.05, -0.09], radius: 0.06}\n";

/* a folder with somebody in it; remove with living_remove_person () */
G_GNUC_UNUSED static gchar *
living_write_person (void)
{
	g_autofree gchar *rig = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", "person.rig.yaml", NULL);
	g_autofree gchar *bones = NULL;
	gchar            *dir = g_dir_make_tmp ("living-XXXXXX", NULL);
	guint             i;

	g_assert_true (g_file_get_contents (rig, &bones, NULL, NULL));
	{
		const struct { const gchar *name, *text; } files[] = {
			{ "p.rig.yaml", bones }, { "body.shape.yaml", living_body_text },
			{ "body.mesh.yaml", "shape: body.shape.yaml\ncell-size: 0.04\n" },
			{ "p.person.yaml", "version: 1\nname: P\nrig: p.rig.yaml\nparts:\n- {name: body, mesh: body.mesh.yaml}\n" }
		};

		for (i = 0; i < G_N_ELEMENTS (files); i++)
		{
			g_autofree gchar *path = g_build_filename (dir, files[i].name, NULL);

			g_assert_true (g_file_set_contents (path, files[i].text, -1, NULL));
		}
	}
	return dir;
}

G_GNUC_UNUSED static void
living_remove_person (gchar *dir)
{
	static const gchar *const names[] = { "p.rig.yaml", "body.shape.yaml", "body.mesh.yaml", "p.person.yaml" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autofree gchar *path = g_build_filename (dir, names[i], NULL);

		g_unlink (path);
	}
	g_rmdir (dir);
	g_free (dir);
}

G_GNUC_UNUSED static guint
living_ground (LrgDynamicsWorld *world)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (40.0f, 0.5f, 40.0f);
	const gfloat               under[3] = { 0.0f, -0.5f, 0.0f };
	guint                      id = 0;

	g_assert_true (lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_STATIC, 0.0f, under, NULL, &id, NULL));
	return id;
}

static void
living_sum_bodies (GChecksum        *sum,
                   LrgDynamicsWorld *world,
                   LrgRagdoll       *ragdoll)
{
	guint i;

	for (i = 0; ragdoll != NULL && i < lrg_ragdoll_get_part_count (ragdoll); i++)
	{
		const guint body = lrg_ragdoll_get_body (ragdoll, i);
		gfloat      n[13];

		lrg_dynamics_world_get_position (world, body, n, NULL);
		lrg_dynamics_world_get_orientation (world, body, n + 3, NULL);
		lrg_dynamics_world_get_linear_velocity (world, body, n + 7, NULL);
		lrg_dynamics_world_get_angular_velocity (world, body, n + 10, NULL);
		g_checksum_update (sum, (const guchar *) n, sizeof n);
	}
}

/* ragdolls of the bones of a person, limp and driven to a pose */
G_GNUC_UNUSED static gchar *
living_sum_ragdolls (void)
{
	g_autofree gchar            *path = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "photoreal-game", "people", "person.rig.yaml", NULL);
	g_autoptr(LrgRig)            rig = lrg_rig_new_from_file (path, NULL);
	g_autoptr(LrgDynamicsWorld)  world = lrg_dynamics_world_new ();
	g_autoptr(LrgSkeleton)       skeleton = lrg_rig_create_skeleton (rig);
	g_autoptr(LrgSkeleton)       other = lrg_rig_create_skeleton (rig);
	g_autoptr(LrgPhysicsAsset)   asset = lrg_physics_asset_new_from_skeleton (skeleton, 75.0f, 0.2f);
	g_autoptr(LrgRagdoll)        limp = lrg_ragdoll_new (asset, skeleton, NULL);
	g_autoptr(LrgRagdoll)        driven = lrg_ragdoll_new (asset, other, NULL);
	const gfloat                 gravity[3] = { 0.0f, -9.81f, 0.0f }, fast[3] = { 1.0f, 0.0f, 0.3f };
	GChecksum                   *sum = g_checksum_new (G_CHECKSUM_SHA256);
	LrgBonePose                  away;
	gchar                       *text;
	guint                        i;

	lrg_dynamics_world_set_gravity (world, gravity, NULL);
	living_ground (world);
	lrg_bone_pose_set_identity (&away);
	away.position_z = 4.0f;
	lrg_ragdoll_set_root_transform (driven, &away);
	lrg_ragdoll_set_mode (driven, LRG_RAGDOLL_POWERED);
	g_assert_true (lrg_ragdoll_add_to_world (limp, world, NULL));
	g_assert_true (lrg_ragdoll_add_to_world (driven, world, NULL));
	lrg_ragdoll_set_linear_velocity (limp, fast);
	lrg_ragdoll_set_linear_velocity (driven, fast);
	for (i = 0; i < 400; i++)
	{
		lrg_ragdoll_drive_to_pose (driven, other);
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		living_sum_bodies (sum, world, limp);
		living_sum_bodies (sum, world, driven);
	}
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	return text;
}

/* somebody who stands, whose strength goes, and who has it back; @extra, nullable, does
 * something to the entity before */
G_GNUC_UNUSED static gchar *
living_sum_person (void (*extra) (LrgWorld3D *world, LrgEntity3D *entity))
{
	gchar                         *dir = living_write_person ();
	g_autofree gchar              *path = g_build_filename (dir, "p.person.yaml", NULL);
	g_autoptr(LrgDynamicsWorld)    physics = lrg_dynamics_world_new ();
	g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new ();
	g_autoptr(LrgPersonComponent)  person = lrg_person_component_new (path);
	const gfloat                   gravity[3] = { 0.0f, -9.81f, 0.0f };
	static const gchar *const      names[] = { "hips", "chest", "head", "hand.L", "hand.R", "foot.L", "foot.R" };
	GChecksum                     *sum = g_checksum_new (G_CHECKSUM_SHA256);
	gchar                         *text;
	guint                          i;
	guint                          k;

	lrg_dynamics_world_set_gravity (physics, gravity, NULL);
	living_ground (physics);
	lrg_world3d_set_physics (world, physics);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	if (extra != NULL)
		extra (world, entity);
	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < 500; i++)
	{
		const gfloat strength = i < 60 ? 1.0f : i < 400 ? MAX (0.0f, 1.0f - (gfloat) (i - 60) / 120.0f) : 1.0f;

		if (i < 60)
			lrg_entity3d_set_position_xyz (entity, (gfloat) i * 0.01f, 0.0f, 0.0f);
		g_object_set (person, "strength", strength, NULL);
		lrg_world3d_step (world, 1.0f / 60.0f);
		for (k = 0; k < G_N_ELEMENTS (names); k++)
		{
			gfloat p[3] = { 0.0f, 0.0f, 0.0f };

			g_assert_true (lrg_person_component_get_bone_position (person, names[k], p));
			g_checksum_update (sum, (const guchar *) p, sizeof p);
		}
		living_sum_bodies (sum, physics, lrg_person_component_get_ragdoll (person));
	}
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	living_remove_person (dir);
	return text;
}
