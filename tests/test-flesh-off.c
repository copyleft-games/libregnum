/* test-flesh-off.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Flesh changes nothing until somebody asks for it: people fall as they did before there was
 * any (the sums are those of test-living-off.c, from 10dd5490), also with a flesh3d beside
 * them, and those who live stumble, fall and get up to the same bit.
 */

#include "lrg-living-scene.h"

static const gchar ragdolls_before[] = "c16397e4dafbb74a9770b6ea2334b2f4e11c5daa80a168c2eda38cf1c5e36360";
static const gchar person_before[] = "78e7e5bdb1ae249d8c24b0b6d861f26c2a360af1bcac7d1908287d55cfa5cf8d";


static void
is_as_before (gchar       *now,
              const gchar *before)
{
#ifdef __x86_64__
	g_assert_cmpstr (now, ==, before);
#else
	(void) before;
	g_test_skip ("the sums are those of x86-64: other processors have other last digits in the oldest parts");
#endif
	g_free (now);
}

static void
add_flesh (LrgWorld3D  *world,
           LrgEntity3D *entity)
{
	g_autoptr(LrgFleshComponent) flesh = lrg_flesh_component_new ();

	(void) world;
	lrg_entity3d_add_component (entity, LRG_COMPONENT (flesh));
}

static void
test_before (void)
{
	is_as_before (living_sum_ragdolls (), ragdolls_before);
	is_as_before (living_sum_person (NULL), person_before);
}

static void
test_switched_off (void)
{
	is_as_before (living_sum_person (add_flesh), person_before);
}

/* somebody who lives and is knocked over: everything of their body and of what they are drawn
 * with, step by step */
static gchar *
sum_living (gboolean flesh)
{
	gchar                         *dir = living_write_person ();
	g_autofree gchar              *path = g_build_filename (dir, "p.person.yaml", NULL);
	g_autoptr(LrgDynamicsWorld)    physics = lrg_dynamics_world_new ();
	g_autoptr(LrgWorld3D)          world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new ();
	g_autoptr(LrgPersonComponent)  person = lrg_person_component_new (path);
	g_autoptr(LrgLivingComponent)  living = lrg_living_component_new ();
	const gfloat                   gravity[3] = { 0.0f, -9.81f, 0.0f }, push[3] = { 260.0f, 0.0f, 40.0f };
	GChecksum                     *sum = g_checksum_new (G_CHECKSUM_SHA256);
	gchar                         *text;
	guint                          i, k;

	lrg_dynamics_world_set_gravity (physics, gravity, NULL);
	living_ground (physics);
	lrg_world3d_set_physics (world, physics);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (living));
	if (flesh)
		add_flesh (world, entity);
	lrg_world3d_add_entity (world, entity);
	for (i = 0; i < 400; i++)
	{
		LrgLivingBody *body;

		if (i == 20)
			g_assert_true (lrg_living_component_push (living, "chest", push, NULL));
		lrg_world3d_step (world, 1.0f / 60.0f);
		body = lrg_living_component_get_body (living);
		if (body != NULL)
			living_sum_bodies (sum, physics, lrg_living_body_get_ragdoll (body));
		for (k = 0; k < 2; k++)
		{
			gfloat p[3] = { 0.0f, 0.0f, 0.0f };

			(void) lrg_person_component_get_bone_position (person, k == 0 ? "head" : "foot.L", p);
			g_checksum_update (sum, (const guchar *) p, sizeof p);
		}
	}
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	living_remove_person (dir);
	return text;
}

static void
test_living (void)
{
	g_autofree gchar *bare = NULL, *off = NULL, *on = NULL;

	lrg_substance_parts_set (lrg_substance_parts_get_default (), "living", LRG_SUBSTANCE_SWITCH_ON);
	bare = sum_living (FALSE);
	off = sum_living (TRUE);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "flesh", LRG_SUBSTANCE_SWITCH_ON);
	on = sum_living (TRUE);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "flesh", LRG_SUBSTANCE_SWITCH_UNSAID);
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "living", LRG_SUBSTANCE_SWITCH_UNSAID);
	g_assert_cmpstr (off, ==, bare);
	/* and the test would see it */
	g_assert_cmpstr (on, !=, bare);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/flesh-off/before", test_before);
	g_test_add_func ("/flesh-off/switched-off", test_switched_off);
	g_test_add_func ("/flesh-off/living", test_living);
	return g_test_run ();
}
