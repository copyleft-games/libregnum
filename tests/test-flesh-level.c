/* test-flesh-level.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * flesh3d in a level: from a file, with people who live and fall, on a mattress, over a save,
 * from Lua, and the same on any number of threads.
 */

#include "lrg-living-scene.h"
#include <raylib.h>

#define STEP (1.0f / 60.0f)

static const gchar level_text[] =
	"type: level\n"
	"name: t\n"
	"materials: {living: on, flesh: {factor: 1, tensed: 3, near: 5}, soft: on}\n"
	"nodes:\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n"
	"  - name: Sam\n"
	"    transform: {location: [0, 0, 0]}\n"
	/* the capsule that somebody walks about in is no thing that presses them */
	"    physics: {body: kinematic, shapes: [{kind: capsule, radius: 0.2, half_height: 0.7, offset: [0, 0.9, 0]}]}\n"
	"    components:\n"
	"%s"
	"%s";

static LrgWorld3D *
open_level (const gchar *dir,
            gboolean     turned,
            const gchar *more)
{
	g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = NULL;
	g_autofree gchar             *text = NULL;
	LrgWorld3D                   *world = lrg_world3d_new ();
	const gchar *const            those = turned ? "      - {type: flesh3d, props: {female: 0}}\n      - {type: living3d, props: {female: 0}}\n      - {type: person3d, props: {person-path: p.person.yaml, wait: true}}\n"
	                                             : "      - {type: person3d, props: {person-path: p.person.yaml, wait: true}}\n      - {type: living3d, props: {female: 0}}\n      - {type: flesh3d, props: {female: 0}}\n";

	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	text = g_strdup_printf (level_text, those, more);
	G_GNUC_END_IGNORE_DEPRECATIONS
	level = lrg_level_serializer_load_from_data (reader, text, -1, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	return world;
}

static gpointer
part_of (LrgWorld3D *world,
         GType       type)
{
	LrgEntity3D *sam = lrg_world3d_find_by_name (world, "Sam");

	g_assert_nonnull (sam);
	return lrg_entity3d_get_component (sam, type);
}

/* knocked over; everything that is flesh, step by step */
static gchar *
sum_fall (const gchar *dir,
          gboolean     turned,
          guint        threads,
          gdouble     *out_pressed)
{
	g_autoptr(LrgWorld3D) world = open_level (dir, turned, "");
	LrgLivingComponent   *living = part_of (world, LRG_TYPE_LIVING_COMPONENT);
	LrgFleshComponent    *flesh = part_of (world, LRG_TYPE_FLESH_COMPONENT);
	const gfloat          push[3] = { 260.0f, 0.0f, 40.0f };
	g_autoptr(GChecksum)  sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                 i;

	lrg_soft_world_set_threads (lrg_soft_world_get_for_level (world), threads);
	*out_pressed = 0.0;
	for (i = 0; i < 240; i++)
	{
		g_autoptr(GBytes) bytes = NULL;
		gfloat            pressed;

		if (i == 20)
			g_assert_true (lrg_living_component_push (living, "chest", push, NULL));
		lrg_world3d_step (world, STEP);
		if (i < 25)
			continue;
		g_assert_nonnull (lrg_flesh_component_get_flesh (flesh));
		g_object_get (flesh, "pressed", &pressed, NULL);
		*out_pressed = MAX (*out_pressed, pressed);
		bytes = lrg_flesh_component_save (flesh);
		g_checksum_update (sum, g_bytes_get_data (bytes, NULL), (gssize) g_bytes_get_size (bytes));
	}
	return g_strdup (g_checksum_get_string (sum));
}

static void
test_falls (void)
{
	gchar            *dir = living_write_person ();
	g_autofree gchar *one = NULL, *turned = NULL, *threads = NULL;
	gdouble           pressed;

	one = sum_fall (dir, FALSE, 1, &pressed);
	g_assert_cmpfloat (pressed, >, 0.1);
	turned = sum_fall (dir, TRUE, 1, &pressed);
	g_assert_cmpstr (one, ==, turned);
	threads = sum_fall (dir, FALSE, 8, &pressed);
	g_assert_cmpstr (one, ==, threads);
	living_remove_person (dir);
}

/* Whatever way they are knocked over, on a floor with a crate in the way: nobody is shot away
 * by their own flesh. */
static void
test_all_ways (void)
{
	gchar  *dir = living_write_person ();
	gdouble fastest = 0.0, last = 0.0;
	guint   way, i, k;

	for (way = 0; way < 10; way++)
	{
		g_autoptr(LrgWorld3D) world = open_level (dir, FALSE,
		                                          "  - name: Crate\n"
		                                          "    transform: {location: [0.9, 0.2, 0]}\n"
		                                          "    physics: {body: dynamic, mass: 15, shapes: [{kind: box, half_extents: [0.2, 0.2, 0.3]}]}\n");
		LrgLivingComponent   *living = part_of (world, LRG_TYPE_LIVING_COMPONENT);
		const gfloat          turn = (gfloat) way * 0.628f, much = 90.0f + 25.0f * (gfloat) (way % 4);
		const gfloat          push[3] = { much * cosf (turn), way % 3 == 0 ? 60.0f : 0.0f, much * sinf (turn) };

		if (way % 2 == 0)
			g_object_set (living, "rises", FALSE, NULL);
		for (i = 0; i < 300; i++)
		{
			LrgLivingBody *body;

			if (i == 5)
				g_assert_true (lrg_living_component_push (living, way % 5 == 0 ? "head" : "chest", push, NULL));
			if (i == 40 && way % 2 == 0)
				g_object_set (part_of (world, LRG_TYPE_PERSON_COMPONENT), "strength", 0.0f, NULL);
			lrg_world3d_step (world, STEP);
			body = lrg_living_component_get_body (living);
			last = 0.0;
			for (k = 0; body != NULL && k < lrg_ragdoll_get_part_count (lrg_living_body_get_ragdoll (body)); k++)
			{
				gfloat v[3];

				lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (world), lrg_ragdoll_get_body (lrg_living_body_get_ragdoll (body), k), v, NULL);
				last = MAX (last, sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
			}
			if (i > 8)
				fastest = MAX (fastest, last);
		}
		if (way % 2 == 0)
			g_assert_cmpfloat (last, <, 0.5);
	}
	g_test_message ("knocked over ten ways: no part of them faster than %.1f m/s", fastest);
	g_assert_cmpfloat (fastest, <, 25.0);
	living_remove_person (dir);
}

/* settings of the level get to the flesh, a switch takes it away and gives it back */
static void
test_switch (void)
{
	gchar                *dir = living_write_person ();
	g_autoptr(LrgWorld3D) world = open_level (dir, FALSE, "");
	LrgFleshComponent    *flesh = part_of (world, LRG_TYPE_FLESH_COMPONENT);
	const gfloat          push[3] = { 0.0f, 2.0f, 0.0f }, belly[3] = { 0.10f, 1.10f, 0.0f }, away[3] = { 3.0f, 1.0f, 0.0f };
	guint                 i;

	for (i = 0; i < 5; i++)
		lrg_world3d_step (world, STEP);
	g_assert_nonnull (lrg_flesh_component_get_flesh (flesh));
	g_assert_cmpfloat (lrg_flesh_get_setting (lrg_flesh_component_get_flesh (flesh), "tensed"), ==, 3.0);
	{
		gfloat at[3];

		g_assert_true (lrg_flesh_get_pad_position (lrg_flesh_component_get_flesh (flesh), 0, at));
		g_assert_false (lrg_flesh_get_pad_position (lrg_flesh_component_get_flesh (flesh), 100000, at));
	}
	g_assert_true (lrg_flesh_component_hit (flesh, belly, push));
	g_assert_false (lrg_flesh_component_hit (flesh, away, push));
	lrg_component_set_enabled (LRG_COMPONENT (flesh), FALSE);
	lrg_world3d_step (world, STEP);
	g_assert_null (lrg_flesh_component_get_flesh (flesh));
	lrg_component_set_enabled (LRG_COMPONENT (flesh), TRUE);
	for (i = 0; i < 3; i++)
		lrg_world3d_step (world, STEP);
	g_assert_nonnull (lrg_flesh_component_get_flesh (flesh));
	/* another build is another flesh */
	{
		const gdouble before = lrg_flesh_get_mass (lrg_flesh_component_get_flesh (flesh));

		g_object_set (flesh, "build-mass", 120.0f, NULL);
		lrg_world3d_step (world, STEP);
		g_assert_cmpfloat (lrg_flesh_get_mass (lrg_flesh_component_get_flesh (flesh)), >, 1.15 * before);
	}
	living_remove_person (dir);
}

/* A save in the middle of a fall, into another level. */
static void
test_save (void)
{
	gchar                    *dir = living_write_person ();
	g_autoptr(LrgWorld3D)     world = open_level (dir, FALSE, ""), other = open_level (dir, FALSE, "");
	LrgFleshComponent        *flesh = part_of (world, LRG_TYPE_FLESH_COMPONENT), *there = part_of (other, LRG_TYPE_FLESH_COMPONENT);
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save (), in = NULL;
	g_autoptr(GBytes)         a = NULL, b = NULL, wrong = g_bytes_new_static ("flesh", 5);
	g_autoptr(GError)         error = NULL;
	const gfloat              push[3] = { 260.0f, 0.0f, 40.0f };
	g_autofree gchar         *text = NULL;
	guint                     i;

	for (i = 0; i < 90; i++)
	{
		if (i == 5)
			g_assert_true (lrg_living_component_push (part_of (world, LRG_TYPE_LIVING_COMPONENT), "chest", push, NULL));
		lrg_world3d_step (world, STEP);
	}
	g_assert_nonnull (lrg_saveable_get_save_id (LRG_SAVEABLE (flesh)));
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (flesh), out, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	/* before there is a body: it waits for that */
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (there), in, &error));
	g_assert_no_error (error);
	a = lrg_flesh_component_save (flesh);
	b = lrg_flesh_component_save (there);
	g_assert_true (g_bytes_equal (a, b));
	for (i = 0; i < 5; i++)
		lrg_world3d_step (other, STEP);
	g_assert_nonnull (lrg_flesh_component_get_flesh (there));
	g_assert_true (lrg_flesh_component_load (there, a, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_flesh_component_load (there, wrong, &error));
	g_assert_nonnull (error);
	living_remove_person (dir);
}

/* Somebody limp on a mattress: they lie on it with their flesh, it bears them, nobody is
 * thrown about and nobody falls through. */
static void
test_mattress (void)
{
	gchar                *dir = living_write_person ();
	g_autoptr(LrgWorld3D) world = open_level (dir, FALSE,
	                                          "  - name: Bed\n"
	                                          "    transform: {location: [0.9, 0.12, 0]}\n"
	                                          "    components:\n"
	                                          "    - {type: mesh-renderer, props: {}}\n"
	                                          "    - {type: cushion3d, props: {shape: box, size-x: 2.0, size-y: 0.2, size-z: 1.0, filling: seat-foam, sounds: false}}\n");
	LrgPersonComponent   *person = part_of (world, LRG_TYPE_PERSON_COMPONENT);
	LrgFleshComponent    *flesh = part_of (world, LRG_TYPE_FLESH_COMPONENT);
	LrgLivingComponent   *living = part_of (world, LRG_TYPE_LIVING_COMPONENT);
	const gfloat          push[3] = { 70.0f, 0.0f, 0.0f };
	gfloat                hips[3], before[3], pressed;
	guint                 i, k;
	gdouble               fastest = 0.0, slowest = 0.0;

	g_object_set (living, "rises", FALSE, NULL);
	for (i = 0; i < 660; i++)
	{
		if (i == 5)
			g_assert_true (lrg_living_component_push (living, "chest", push, NULL));
		if (i == 20)
			g_object_set (person, "strength", 0.0f, NULL);
		if (i > 6)
			lrg_person_component_get_bone_position (person, "hips", before);
		lrg_world3d_step (world, STEP);
		if (i > 6)
		{
			gdouble v = 0.0;

			lrg_person_component_get_bone_position (person, "hips", hips);
			for (k = 0; k < 3; k++)
				v += (hips[k] - before[k]) * (hips[k] - before[k]);
			v = sqrt (v) / STEP;
			fastest = MAX (fastest, v);
			if (i >= 600)
				slowest = MAX (slowest, v);
		}
	}
	g_object_get (flesh, "pressed", &pressed, NULL);
	g_test_message ("on a mattress: hips at %.2f %.2f %.2f, %.0f %% pressed, at most %.1f m/s, in the end %.3f", hips[0], hips[1], hips[2], 100.0 * pressed, fastest, slowest);
	g_assert_cmpfloat (hips[1], >, 0.05f);
	g_assert_cmpfloat (hips[1], <, 0.6f);
	g_assert_cmpfloat (fastest, <, 8.0);
	g_assert_cmpfloat (slowest, <, 0.1);
	living_remove_person (dir);
}

/* Limp people who are let fall on a mattress, with their flesh between bone and cushion and
 * without: with it they sink in deeper, and no energy comes from anywhere. */
static void
test_mattress_flesh (void)
{
	gchar   *dir = living_write_person ();
	gdouble  lowest[2] = { 0.0, 0.0 };
	guint    way, k, i, j;

	for (way = 0; way < 3; way++)
		for (k = 0; k < 2; k++)
		{
			static const gfloat           turns[3] = { 1.5708f, -1.5708f, 1.05f };
			g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
			g_autoptr(GError)             error = NULL;
			g_autoptr(LrgLevel)           level = NULL;
			g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
			g_autofree gchar             *text = NULL;
			LrgDynamicsWorld             *physics;
			LrgLivingComponent           *living;
			gdouble                       begun = 0.0, most = -G_MAXDOUBLE, low = G_MAXDOUBLE;

			text = g_strdup_printf ("type: level\nname: t\nmaterials: {living: on, flesh: {factor: 1, cushions: %u}, soft: on}\nnodes:\n"
			                        "  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n"
			                        "  - name: Bed\n    transform: {location: [0, 0.11, 0]}\n    components:\n    - {type: mesh-renderer, props: {}}\n"
			                        "    - {type: cushion3d, props: {shape: box, size-x: 2.1, size-y: 0.2, size-z: 1.0, filling: seat-foam, sounds: false}}\n"
			                        "  - name: Sam\n    transform: {location: [%g, 0.55, 0], rotation: [0, 0, %g]}\n    components:\n"
			                        "    - {type: person3d, props: {person-path: p.person.yaml, wait: true}}\n    - {type: living3d, props: {female: 0, always: true, rises: false}}\n"
			                        "    - {type: flesh3d, props: {female: 0}}\n", k, turns[way] > 0.0f ? 0.95 : -0.95, (gdouble) turns[way]);
			level = lrg_level_serializer_load_from_data (reader, text, -1, &error);
			g_assert_no_error (error);
			g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
			physics = lrg_world3d_ensure_physics (world);
			living = part_of (world, LRG_TYPE_LIVING_COMPONENT);
			g_object_set (part_of (world, LRG_TYPE_PERSON_COMPONENT), "strength", 0.0f, NULL);
			for (i = 0; i < 150; i++)
			{
				LrgLivingBody *body;
				gdouble        energy = 0.0, high = 0.0, mass = 0.0;

				lrg_world3d_step (world, STEP);
				body = lrg_living_component_get_body (living);
				for (j = 0; body != NULL && j < lrg_ragdoll_get_part_count (lrg_living_body_get_ragdoll (body)); j++)
				{
					const guint   id = lrg_ragdoll_get_body (lrg_living_body_get_ragdoll (body), j);
					const gdouble m = lrg_dynamics_world_get_mass (physics, id);
					gfloat        p[3], v[3];

					lrg_dynamics_world_get_position (physics, id, p, NULL);
					lrg_dynamics_world_get_linear_velocity (physics, id, v, NULL);
					energy += m * (0.5 * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) + 9.81 * p[1]);
					high += m * p[1];
					mass += m;
				}
				if (body == NULL)
					continue;
				if (begun <= 0.0)
					begun = energy;
				else
					most = MAX (most, energy - begun);
				low = MIN (low, high / mass);
			}
			g_test_message ("onto a mattress, way %u, %s: lowest %.3f m, energy at most %+.1f J beside the first step", way, k == 1 ? "flesh" : "bones", low, most);
			g_assert_cmpfloat (most, <, 1.0);
			lowest[k] += low;
			if (k == 1 && way == 0)
			{
				gdouble moves = 0.0;

				/* and comes to rest: the springs of flesh were tightened by nobody, and whoever lay still
				 * trembled on for good */
				for (i = 0; i < 120; i++)
				{
					LrgRagdoll *parts = lrg_living_body_get_ragdoll (lrg_living_component_get_body (living));
					gdouble     square = 0.0, mass = 0.0;

					lrg_world3d_step (world, STEP);
					for (j = 0; j < lrg_ragdoll_get_part_count (parts); j++)
					{
						const gdouble m = lrg_dynamics_world_get_mass (physics, lrg_ragdoll_get_body (parts, j));
						gfloat        v[3];

						lrg_dynamics_world_get_linear_velocity (physics, lrg_ragdoll_get_body (parts, j), v, NULL);
						square += m * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
						mass += m;
					}
					if (i >= 60)
						moves += sqrt (square / mass) / 60.0;
				}
				g_test_message ("four seconds after the fall the body moves with %.4f m/s", moves);
				g_assert_cmpfloat (moves, <, 0.005);
			}
		}
	g_assert_cmpfloat (lowest[1], <, lowest[0] - 0.01);
	living_remove_person (dir);
}

/* Somebody who struggles to get up on a mattress with a pillow: arms press hard into both, and
 * no part of him is ever thrown. */
static void
test_struggles (void)
{
	gchar                *dir = living_write_person ();
	g_autoptr(LrgWorld3D) world = open_level (dir, FALSE,
	                                          "  - name: Bed\n"
	                                          "    transform: {location: [0.9, 0.12, 0]}\n"
	                                          "    components:\n"
	                                          "    - {type: mesh-renderer, props: {}}\n"
	                                          "    - {type: cushion3d, props: {shape: box, size-x: 1.6, size-y: 0.2, size-z: 1.0, layers: \"springs 0.13, seat-foam 0.04, wool-filling\", held: bottom, sounds: false}}\n"
	                                          "  - name: Pillow\n"
	                                          "    transform: {location: [1.3, 0.33, 0]}\n"
	                                          "    components:\n"
	                                          "    - {type: mesh-renderer, props: {}}\n"
	                                          "    - {type: cushion3d, props: {filling: down, mass: 0.6, size-x: 0.45, size-y: 0.17, size-z: 0.7, sounds: false}}\n");
	LrgLivingComponent   *living = part_of (world, LRG_TYPE_LIVING_COMPONENT);
	const gfloat          push[3] = { 95.0f, 0.0f, 0.0f };
	gdouble               fastest = 0.0;
	guint                 i, k;

	for (i = 0; i < 330; i++)
	{
		LrgLivingBody *body;

		if (i == 5)
			g_assert_true (lrg_living_component_push (living, "chest", push, NULL));
		lrg_world3d_step (world, STEP);
		body = lrg_living_component_get_body (living);
		for (k = 0; i > 12 && body != NULL && k < lrg_ragdoll_get_part_count (lrg_living_body_get_ragdoll (body)); k++)
		{
			gfloat v[3];

			lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (world), lrg_ragdoll_get_body (lrg_living_body_get_ragdoll (body), k), v, NULL);
			fastest = MAX (fastest, sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
		}
	}
	g_test_message ("struggling on a mattress with a pillow: no part faster than %.1f m/s", fastest);
	g_assert_cmpfloat (fastest, <, 12.0);
	living_remove_person (dir);
}

/* People pushed onto a mattress of coarse cells that is held at its underside, with a gap to the
 * bedstead, against it, and heavy ones on finer cells: nobody is thrown out of it. */
static void
test_coarse (void)
{
	static const gdouble gaps[4] = { 0.04, 0.025, 0.0, 0.025 }, cells[4] = { 0.24, 0.24, 0.24, 0.2 }, masses[4] = { 68.0, 68.0, 68.0, 110.0 };
	gchar               *dir = living_write_person ();
	gdouble              worst = 0.0;
	guint                n, j, i, k, thrown = 0;

	for (n = 0; n < 4; n++)
		for (j = 0; j < 3; j++)
		{
			const gdouble                 half = 0.14 - 0.5 * gaps[n];
			g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
			g_autoptr(LrgLevel)           level = NULL;
			g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
			g_autoptr(GError)             error = NULL;
			g_autofree gchar             *text = NULL;
			LrgLivingComponent           *living;
			gfloat                        push[3] = { (gfloat) (-95.0 * (0.85 + 0.1 * j)), 0.0f, (gfloat) (4.0 * j - 6.0) };
			gdouble                       fastest = 0.0;

			text = g_strdup_printf ("type: level\nname: t\nmaterials: {flesh: on, living: on, soft: on}\nnodes:\n"
			                        "  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n"
			                        "    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.5, 20]}]}\n"
			                        "  - name: Bedstead\n    transform: {location: [-0.95, %g, 0]}\n"
			                        "    physics: {body: static, shapes: [{kind: box, half_extents: [0.62, %g, 0.97]}]}\n"
			                        "  - name: Mattress\n    transform: {location: [-0.95, 0.38, 0]}\n    components:\n"
			                        "    - {type: mesh-renderer, props: {}}\n"
			                        "    - {type: cushion3d, props: {shape: box, layers: \"springs 0.14, seat-foam 0.04, wool-filling\", size-x: 1.2, size-y: 0.2, size-z: 1.9, held: bottom, cell: %g, sounds: false}}\n"
			                        "  - name: Sam\n    components:\n"
			                        "      - {type: person3d, props: {person-path: p.person.yaml, body-mass: %g, wait: true}}\n"
			                        "      - {type: living3d, props: {female: 0.5, rises: false}}\n"
			                        "      - {type: flesh3d, props: {female: 0.5}}\n",
			                        half, half, cells[n], masses[n]);
			level = lrg_level_serializer_load_from_data (reader, text, -1, &error);
			g_assert_no_error (error);
			g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, dir, &error));
			lrg_world3d_ensure_physics (world);
			living = part_of (world, LRG_TYPE_LIVING_COMPONENT);
			for (i = 0; i < 240; i++)
			{
				LrgLivingBody *body;

				if (i == 5)
					g_assert_true (lrg_living_component_push (living, "chest", push, NULL));
				lrg_world3d_step (world, STEP);
				body = lrg_living_component_get_body (living);
				for (k = 0; i > 12 && body != NULL && k < lrg_ragdoll_get_part_count (lrg_living_body_get_ragdoll (body)); k++)
				{
					gfloat v[3];

					lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (world), lrg_ragdoll_get_body (lrg_living_body_get_ragdoll (body), k), v, NULL);
					fastest = MAX (fastest, sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
				}
			}
			g_test_message ("cells of %.2f m, %.1f cm over the bedstead, %.0f kg: no part faster than %.1f m/s", cells[n], 100.0 * gaps[n], masses[n], fastest);
			thrown += fastest > 12.0;
			worst = MAX (worst, fastest);
		}
	g_test_message ("%u of 12 thrown, the fastest %.1f m/s", thrown, worst);
	g_assert_cmpuint (thrown, ==, 0);
	living_remove_person (dir);
}

/* Somebody the animation has, who is seen: their flesh is worked out for that and for nothing
 * else, the mesh goes with it, and nothing of the capsule they walk about in presses them. */
static void
test_seen (void)
{
	gchar                    *dir;
	g_autoptr(GrlWindow)      window = NULL;
	g_autoptr(LrgWorld3D)     world = NULL;
	g_autoptr(LrgCamera3D)    camera = NULL;
	g_autoptr(LrgRenderList)  list = NULL;
	LrgFleshComponent        *flesh;
	LrgSkinnedModelComponent *drawn;
	LrgEntity3D              *sam;
	const Mesh               *mesh;
	g_autofree gfloat        *rest = NULL, *made = NULL;
	gfloat                    pressed, push[3] = { 0.0f, 6.0f, 0.0f }, at[3];
	guint                     i, k, moved = 0;

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return;
	}
	window = grl_window_new (64, 64, "flesh");
	if (window == NULL || !IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	dir = living_write_person ();
	world = open_level (dir, FALSE, "");
	camera = lrg_camera3d_new ();
	list = lrg_render_list_new ();
	lrg_camera3d_set_position_xyz (camera, 3.0f, 1.2f, 0.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 1.0f, 0.0f);
	flesh = part_of (world, LRG_TYPE_FLESH_COMPONENT);
	sam = lrg_world3d_find_by_name (world, "Sam");
	for (i = 0; i < 12; i++)
	{
		/* first as people are without it */
		if (i == 0 || i == 6)
			lrg_component_set_enabled (LRG_COMPONENT (flesh), i == 6);
		lrg_world3d_step (world, STEP);
		lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
		if (i == 5)
		{
			drawn = LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (sam, LRG_TYPE_SKINNED_MODEL_COMPONENT));
			mesh = &((const Model *) grl_model_get_handle (lrg_skinned_model_component_get_model (drawn)))->meshes[0];
			made = g_memdup2 (mesh->vertices, 3 * (gsize) mesh->vertexCount * sizeof (gfloat));
		}
	}
	g_assert_nonnull (lrg_flesh_component_get_flesh (flesh));
	drawn = LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (sam, LRG_TYPE_SKINNED_MODEL_COMPONENT));
	mesh = &((const Model *) grl_model_get_handle (lrg_skinned_model_component_get_model (drawn)))->meshes[0];
	rest = g_memdup2 (mesh->vertices, 3 * (gsize) mesh->vertexCount * sizeof (gfloat));
	g_object_get (flesh, "pressed", &pressed, NULL);
	g_assert_cmpfloat (pressed, ==, 0.0f);
	g_assert_true (lrg_flesh_get_pad_position (lrg_flesh_component_get_flesh (flesh), 13, at));
	g_assert_true (lrg_flesh_component_hit (flesh, at, push));
	lrg_world3d_step (world, STEP);
	lrg_world3d_step (world, STEP);
	lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
	for (i = 0; i < (guint) mesh->vertexCount; i++)
		for (k = 0; k < 3; k++)
			if (fabsf (mesh->vertices[3 * i + k] - rest[3 * i + k]) > 1e-4f)
			{
				moved++;
				break;
			}
	g_test_message ("%u of %d places moved", moved, mesh->vertexCount);
	g_assert_cmpuint (moved, >, 10);
	g_assert_cmpuint (moved, <, (guint) mesh->vertexCount);
	/* switched off it is as it was made */
	lrg_component_set_enabled (LRG_COMPONENT (flesh), FALSE);
	lrg_world3d_step (world, STEP);
	g_assert_cmpmem (made, 3 * (gsize) mesh->vertexCount * sizeof (gfloat), mesh->vertices, 3 * (gsize) mesh->vertexCount * sizeof (gfloat));
	living_remove_person (dir);
}

/* What is drawn changes nothing of what is worked out: somebody is knocked onto a bed with a blanket,
 * once with nobody looking and once with a picture after most steps, from near and from far.  All of
 * their bodies, the mattress and the blanket are the same to the bit.  Each run has a process of its
 * own, for people of one process blink at different times, and cloth lies on lids as well. */
#define LOOK_STEPS (360u)

static void
look_or_not (gconstpointer data)
{
	static const gchar *const bed = "  - name: Bed\n"
	                                "    transform: {location: [0.9, 0.12, 0]}\n"
	                                "    components:\n"
	                                "    - {type: mesh-renderer, props: {}}\n"
	                                "    - {type: cushion3d, props: {shape: box, size-x: 1.6, size-y: 0.2, size-z: 1.0, layers: \"springs 0.13, seat-foam 0.04, wool-filling\", held: bottom, sounds: false}}\n"
	                                "  - name: Blanket\n"
	                                "    transform: {location: [0.9, 0.30, 0]}\n"
	                                "    components:\n"
	                                "    - {type: mesh-renderer, props: {}}\n"
	                                "    - {type: cloth3d, props: {}}\n";
	const gboolean           looks = GPOINTER_TO_INT (data);
	const gfloat             push[3] = { 70.0f, 0.0f, 8.0f };
	gchar                   *dir;
	g_autoptr(GrlWindow)     window = NULL;
	g_autoptr(LrgWorld3D)    world = NULL;
	g_autoptr(LrgCamera3D)   camera = NULL;
	g_autoptr(LrgRenderList) list = NULL;
	g_autoptr(GString)       told = g_string_new (NULL);
	g_autoptr(GError)        error = NULL;
	LrgLivingComponent      *living;
	guint                    i, k, n;

	if (!g_test_subprocess ())
		return;
	window = grl_window_new (64, 64, "flesh");
	dir = living_write_person ();
	camera = lrg_camera3d_new ();
	list = lrg_render_list_new ();
	lrg_camera3d_set_target_xyz (camera, 0.0f, 1.0f, 0.0f);
	world = open_level (dir, FALSE, bed);
	living = part_of (world, LRG_TYPE_LIVING_COMPONENT);
	for (i = 0; i < LOOK_STEPS; i++)
	{
		g_autoptr(GChecksum) sum = g_checksum_new (G_CHECKSUM_SHA256);
		LrgLivingBody       *body;
		const gfloat        *p;

		if (i == 60)
			g_assert_true (lrg_living_component_push (living, "chest", push, NULL));
		lrg_world3d_step (world, STEP);
		if (looks && i % 90 < 70)
		{
			lrg_camera3d_set_position_xyz (camera, i % 50 < 40 ? 3.0f : 40.0f, 1.2f, 0.0f);
			lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
		}
		body = lrg_living_component_get_body (living);
		for (k = 0; body != NULL && k < lrg_ragdoll_get_part_count (lrg_living_body_get_ragdoll (body)); k++)
		{
			const guint id = lrg_ragdoll_get_body (lrg_living_body_get_ragdoll (body), k);
			gfloat      state[6];

			g_assert_true (lrg_dynamics_world_get_position (lrg_world3d_get_physics (world), id, state, NULL));
			g_assert_true (lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (world), id, state + 3, NULL));
			g_checksum_update (sum, (const guchar *) state, sizeof state);
		}
		p = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_cushion_component_get_body ((LrgCushionComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Bed"), LRG_TYPE_CUSHION_COMPONENT))), &n);
		g_checksum_update (sum, (const guchar *) p, n * sizeof (gfloat));
		p = lrg_cloth_get_positions (lrg_cloth_component_get_cloth ((LrgClothComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Blanket"), LRG_TYPE_CLOTH_COMPONENT)), &n);
		g_checksum_update (sum, (const guchar *) p, n * sizeof (gfloat));
		g_string_append_printf (told, "%s%s\n", g_checksum_get_string (sum), body != NULL ? " physics" : "");
	}
	g_assert_true (g_file_set_contents (g_getenv ("LRG_TEST_LOOKED_AT"), told->str, -1, &error));
	living_remove_person (dir);
}

static void
test_looked_at (void)
{
	g_autofree gchar *file = NULL;
	gchar           **told[2];
	g_autoptr(GError) error = NULL;
	GrlWindow        *window;
	guint             i, taken = 0;

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return;
	}
	window = grl_window_new (64, 64, "flesh");
	if (window == NULL || !IsWindowReady ())
	{
		g_clear_object (&window);
		g_test_skip ("no window");
		return;
	}
	g_clear_object (&window);
	{
		const gint handle = g_file_open_tmp ("looked-at-XXXXXX", &file, &error);

		g_assert_no_error (error);
		(void) g_close (handle, NULL);
	}
	g_setenv ("LRG_TEST_LOOKED_AT", file, TRUE);
	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *text = NULL;

		g_test_trap_subprocess (i == 0 ? "/flesh-level/looked-at/subprocess/no" : "/flesh-level/looked-at/subprocess/yes", 0, G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed ();
		g_assert_true (g_file_get_contents (file, &text, NULL, &error));
		told[i] = g_strsplit (text, "\n", -1);
	}
	g_unsetenv ("LRG_TEST_LOOKED_AT");
	(void) g_remove (file);
	g_assert_cmpuint (g_strv_length (told[0]), >=, LOOK_STEPS);
	g_assert_cmpuint (g_strv_length (told[1]), >=, LOOK_STEPS);
	for (i = 0; i < LOOK_STEPS; i++)
	{
		if (g_strcmp0 (told[0][i], told[1][i]) != 0)
			g_error ("drawing changed what was worked out, from step %u on", i);
		taken += g_str_has_suffix (told[0][i], " physics");
	}
	g_test_message ("%u steps, of which physics had them for %u: the same to the bit, drawn or not", LOOK_STEPS, taken);
	g_assert_cmpuint (taken, >, 200);
	g_strfreev (told[0]);
	g_strfreev (told[1]);
}

static void
test_lua (void)
{
	g_autoptr(LrgScriptingLua)   lua = lrg_scripting_lua_new ();
	g_autoptr(LrgFleshComponent) flesh = lrg_flesh_component_new ();
	g_autoptr(GError)            error = NULL;
	g_auto(GValue)               value = G_VALUE_INIT, done = G_VALUE_INIT;
	guint                        i;

	g_value_init (&value, G_TYPE_OBJECT);
	g_value_set_object (&value, flesh);
	g_assert_true (lrg_scripting_set_global (LRG_SCRIPTING (lua), "flesh", &value, &error));
	g_assert_no_error (error);
	lrg_scripting_load_file (LRG_SCRIPTING (lua), "fixtures/flesh.lua", &error);
	g_assert_no_error (error);
	lrg_scripting_lua_register_update_hook (lua, "flesh_update");
	for (i = 0; i < 3; i++)
		lrg_scripting_lua_update (lua, STEP);
	g_assert_true (lrg_scripting_load_string (LRG_SCRIPTING (lua), "report", "flesh_report()", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_scripting_get_global (LRG_SCRIPTING (lua), "flesh_done", &done, &error));
	g_assert_cmpfloat (G_VALUE_HOLDS_DOUBLE (&done) ? g_value_get_double (&done) : (gdouble) g_value_get_int64 (&done), ==, 3.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/flesh-level/falls", test_falls);
	g_test_add_func ("/flesh-level/all-ways", test_all_ways);
	g_test_add_func ("/flesh-level/switch", test_switch);
	g_test_add_func ("/flesh-level/save", test_save);
	g_test_add_func ("/flesh-level/mattress", test_mattress);
	g_test_add_func ("/flesh-level/mattress-flesh", test_mattress_flesh);
	g_test_add_func ("/flesh-level/struggles", test_struggles);
	g_test_add_func ("/flesh-level/coarse", test_coarse);
	g_test_add_func ("/flesh-level/seen", test_seen);
	g_test_add_func ("/flesh-level/looked-at", test_looked_at);
	g_test_add_data_func ("/flesh-level/looked-at/subprocess/no", GINT_TO_POINTER (FALSE), look_or_not);
	g_test_add_data_func ("/flesh-level/looked-at/subprocess/yes", GINT_TO_POINTER (TRUE), look_or_not);
	g_test_add_func ("/flesh-level/lua", test_lua);
	return g_test_run ();
}
