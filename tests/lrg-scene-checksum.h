/* lrg-scene-checksum.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every bit of scenes in which bodies are stacked, slide, roll, bounce, hang, fall
 * asleep and float, and of a vehicle that drives.  It uses only what there was at
 * b6a09a1d, before weight, so that the same file builds against that library: that is
 * where the sums in test-weight-off.c are from.
 */

#pragma once

#include <libregnum.h>
#include <string.h>

typedef void (*SceneExtra) (LrgWorld3D  *world,
                            LrgEntity3D *entity,
                            guint        index);

static void
scene_add (GChecksum    *sum,
           const gfloat *numbers,
           guint         n)
{
	g_checksum_update (sum, (const guchar *) numbers, (gssize) (n * sizeof *numbers));
}

/* bodies as code makes them: 160 of them in a heap, on a slope, in water and on hinges */
static gchar *
scene_bodies (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgBuoyancy)      sea = lrg_buoyancy_new (world);
	g_autoptr(LrgLiquid)        water = lrg_liquid_new_preset ("water");
	const gfloat                low[3] = { 20, -10, -20 }, high[3] = { 60, 0, 20 };
	g_autoptr(LrgLiquidBasin)   basin = lrg_liquid_basin_new (water, low, high);
	g_autoptr(GRand)            rand = g_rand_new_with_seed (11);
	g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_box (15.0f, 0.5f, 15.0f);
	LrgPhysicsShape            *shapes[4];
	const gfloat                gravity[3] = { 0, -9.81f, 0 }, under[3] = { 0, -0.5f, 0 };
	const gfloat                slope[4] = { 0, 0, 0.1736f, 0.9848f }, beside[3] = { -30, 0, 0 };
	guint                       ids[160], id, i, n;
	GChecksum                  *sum = g_checksum_new (G_CHECKSUM_SHA256);
	gchar                      *text;

	shapes[0] = lrg_physics_shape_new_box (0.3f, 0.2f, 0.4f);
	shapes[1] = lrg_physics_shape_new_sphere (0.25f);
	shapes[2] = lrg_physics_shape_new_capsule (0.15f, 0.3f);
	shapes[3] = lrg_physics_shape_new_cylinder (0.2f, 0.2f);
	lrg_dynamics_world_set_gravity (world, gravity, NULL);
	lrg_buoyancy_add_field (sea, LRG_LIQUID_FIELD (basin));
	lrg_dynamics_world_add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, under, NULL, &id, NULL);
	lrg_dynamics_world_add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, beside, slope, &id, NULL);
	for (i = 0; i < 160; i++)
	{
		const guint  place = i % 3;
		const gfloat x = place == 0 ? 0.0f : place == 1 ? -30.0f : 40.0f;
		const gfloat p[3] = { x + (gfloat) g_rand_double_range (rand, -3, 3), (place == 1 ? 3.0f : 0.5f) + (gfloat) i * 0.12f, (gfloat) g_rand_double_range (rand, -3, 3) };
		const gfloat q[4] = { 0.1f, 0.2f, 0.3f, 0.927f };

		lrg_dynamics_world_add_body (world, shapes[i % 4], LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) (3 + i % 40), p, q, &ids[i], NULL);
		lrg_dynamics_world_set_body_material (world, ids[i], 0.2f + (gfloat) (i % 5) * 0.15f, (gfloat) (i % 4) * 0.25f, NULL);
		if (i % 7 == 0)
			lrg_dynamics_world_set_ccd (world, ids[i], TRUE, NULL);
		if (i % 11 == 0)
		{
			const gfloat          axis[3] = { 0, 0, 1 };
			g_autoptr(LrgJoint)   hinge = lrg_joint_new_hinge (world, ids[i], LRG_DYNAMICS_WORLD_BODY, p, axis, NULL);

			lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (hinge), NULL, NULL);
		}
	}
	for (n = 0; n < 900; n++)
	{
		/* steps of all lengths */
		lrg_dynamics_world_step (world, n % 50 == 0 ? 0.05f : n % 9 == 0 ? 0.004f : 1.0f / 60.0f, NULL, NULL);
		for (i = 0; i < 160; i++)
		{
			gfloat v[13] = { 0 };

			lrg_dynamics_world_get_position (world, ids[i], v, NULL);
			lrg_dynamics_world_get_orientation (world, ids[i], v + 3, NULL);
			lrg_dynamics_world_get_linear_velocity (world, ids[i], v + 7, NULL);
			lrg_dynamics_world_get_angular_velocity (world, ids[i], v + 10, NULL);
			scene_add (sum, v, 13);
		}
	}
	for (i = 0; i < 4; i++)
		g_object_unref (shapes[i]);
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	return text;
}

/* a vehicle that starts, turns, brakes and starts again */
static gchar *
scene_vehicle (void)
{
	g_autoptr(LrgVehicle) car = lrg_vehicle_new ();
	GChecksum            *sum = g_checksum_new (G_CHECKSUM_SHA256);
	gchar                *text;
	guint                 n;

	lrg_vehicle_set_mass (car, 1430.0f);
	for (n = 0; n < 1200; n++)
	{
		gfloat v[5] = { 0 };

		lrg_vehicle_set_throttle (car, n % 400 < 250 ? 0.8f : 0.0f);
		lrg_vehicle_set_brake (car, n % 400 > 300 ? 0.6f : 0.0f);
		lrg_vehicle_set_handbrake (car, n % 400 > 380);
		lrg_vehicle_set_steering (car, (gfloat) ((gint) (n % 200) - 100) / 100.0f);
		lrg_vehicle_update (car, n % 30 == 0 ? 0.05f : 1.0f / 60.0f);
		lrg_vehicle_get_position (car, v, v + 1, v + 2);
		v[3] = lrg_vehicle_get_speed (car);
		v[4] = lrg_vehicle_get_heading (car);
		scene_add (sum, v, 5);
	}
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	return text;
}

/* things of a level, as components make them; @extra may add something to each */
static gchar *
scene_level (SceneExtra extra)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *things[40];
	GChecksum            *sum = g_checksum_new (G_CHECKSUM_SHA256);
	gchar                *text;
	guint                 i, n;

	lrg_world3d_ensure_physics (world);
	for (i = 0; i < 40; i++)
	{
		LrgEntity3D                      *entity = lrg_entity3d_new ();
		g_autoptr(LrgColliderComponent3D) shape = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", i == 0 ? LRG_COLLIDER3D_BOX : i % 3 == 0 ? LRG_COLLIDER3D_SPHERE : i % 3 == 1 ? LRG_COLLIDER3D_BOX : LRG_COLLIDER3D_CYLINDER,
		                                                        "half-extent-x", i == 0 ? 20.0f : 0.3f, "half-extent-y", i == 0 ? 0.5f : 0.25f, "half-extent-z", i == 0 ? 20.0f : 0.2f,
		                                                        "radius", 0.25f, "half-height", 0.3f, NULL);
		g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (i == 0 ? LRG_DYNAMICS_BODY_STATIC : LRG_DYNAMICS_BODY_DYNAMIC);
		const gfloat                      p[3] = { i == 0 ? 0.0f : (gfloat) (i % 5) * 0.4f, i == 0 ? -0.5f : 0.3f + (gfloat) i * 0.35f, (gfloat) (i % 3) * 0.3f };

		if (i % 4 == 1)
			lrg_rigid_body_component_set_mass (body, 12.0f);
		lrg_rigid_body_component_set_restitution (body, (gfloat) (i % 3) * 0.3f);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (shape));
		lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
		if (extra != NULL)
			extra (world, entity, i);
		lrg_entity3d_set_position (entity, p);
		lrg_world3d_add_entity (world, entity);
		things[i] = entity;
	}
	for (n = 0; n < 600; n++)
	{
		if (n == 200)
		{
			const gfloat kick[3] = { 4.0f, 2.0f, 0.0f };

			for (i = 1; i < 40; i += 3)
				lrg_rigid_body_component_set_linear_velocity (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (things[i], LRG_TYPE_RIGID_BODY_COMPONENT)), kick);
		}
		lrg_world3d_step (world, n % 40 == 0 ? 0.04f : 1.0f / 60.0f);
		for (i = 0; i < 40; i++)
		{
			gfloat v[7];

			lrg_entity3d_get_world_position (things[i], v);
			lrg_entity3d_get_world_rotation (things[i], v + 3);
			scene_add (sum, v, 7);
		}
	}
	for (i = 0; i < 40; i++)
		g_object_unref (things[i]);
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	return text;
}
