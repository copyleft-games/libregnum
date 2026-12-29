/* test-soft-off.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Springs, rods and soft bodies change nothing until somebody asks for them: cloth,
 * ropes, straps, sections and bodies give the sums they gave at 10dd5490, before
 * src/soft/.  "test-soft-off --print" prints them.
 */

#include "lrg-scene-checksum.h"

/* what the library of 10dd5490 gives, built from this file with the same compiler */
static const gchar between_before[] = "1aeb2bb58ce87080641d96ce9984c989ab2e793b955ec4633f652c43edf44dad";
static const gchar cloth_before[] = "9dc4251751973dbf8412d775a040d9bda77628f0421bc6ae8390d8b616475847";
static const gchar rope_before[] = "2fefaeae438cabd65c2d2085e3c703baa64dbf4d942c47a8b2ebbdefa5194e2f";
static const gchar strap_before[] = "2ef38e354b092a1ffdfb97f8e8bdf0921dff081b2652e46544e2595647bf4812";
static const gchar section_before[] = "dbe9377f9b0310b3cb58e0707065572598a6fc849638ee69dff6e2030f9da108";
static const gchar bodies_before[] = "6a42af36fa5a00f32441f2b4d30ba30e8ff30c5a1f8c5ff4a31891045273fabf";
static const gchar level_before[] = "9695f8028104fa3f4d4dd778c65a549867a75735f3b92dc90ef66b5477162f63";

static gchar *
finish (GChecksum *sum)
{
	gchar *text = g_strdup (g_checksum_get_string (sum));

	g_checksum_free (sum);
	return text;
}

/* two cloths fall on a body that turns and on a crate, one held by two corners in the wind */
static gchar *
sum_cloth (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_box (5.0f, 0.5f, 5.0f);
	g_autoptr(LrgPhysicsShape)  crate = lrg_physics_shape_new_box (0.3f, 0.3f, 0.3f);
	const gfloat                gravity[3] = { 0, -9.81f, 0 }, under[3] = { 0, -0.5f, 0 }, at[3] = { 0.1f, 0.5f, 0.05f };
	const gfloat                wind[3] = { 3.0f, 0, 1.0f };
	LrgCloth                   *cloth[2];
	GChecksum                  *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                       id, i, k, n;

	lrg_dynamics_world_set_gravity (world, gravity, NULL);
	lrg_dynamics_world_add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, under, NULL, &id, NULL);
	lrg_dynamics_world_add_body (world, crate, LRG_DYNAMICS_BODY_DYNAMIC, 20, at, NULL, &id, NULL);
	for (k = 0; k < 2; k++)
	{
		const gfloat origin[3] = { -0.5f, 1.0f + 0.2f * (gfloat) k, -0.5f }, u[3] = { 1.0f / 15.0f, 0, 0 }, v[3] = { 0, 0, 1.0f / 15.0f };

		cloth[k] = lrg_cloth_new ();
		g_assert_true (lrg_cloth_set_grid (cloth[k], 16, 16, origin, u, v, NULL));
		g_object_set (cloth[k], "bend-mode", k == 0 ? LRG_CLOTH_BEND_DISTANCE : LRG_CLOTH_BEND_DIHEDRAL, "self-collision", k == 1, NULL);
		lrg_cloth_set_dynamics_world (cloth[k], world, G_MAXUINT32);
	}
	lrg_cloth_pin (cloth[1], 0);
	lrg_cloth_pin (cloth[1], 15);
	lrg_cloth_set_wind (cloth[1], wind);
	for (i = 0; i < 90; i++)
	{
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		for (k = 0; k < 2; k++)
		{
			lrg_cloth_step (cloth[k], 1.0f / 60.0f);
			scene_add (sum, lrg_cloth_get_positions (cloth[k], &n), 3 * 256);
			scene_add (sum, lrg_cloth_get_velocities (cloth[k], &n), 3 * 256);
		}
	}
	g_object_unref (cloth[0]);
	g_object_unref (cloth[1]);
	return finish (sum);
}

/* sheets between two things: a ball on a sheet over a box, and two balls given to the cloth */
static gchar *
sum_between (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (0.3f, 0.2f, 0.3f);
	g_autoptr(LrgPhysicsShape)  ball = lrg_physics_shape_new_sphere (0.12f);
	const gfloat                gravity[3] = { 0, -9.81f, 0 }, below[3] = { 0, -0.2f, 0 }, above[3] = { 0.02f, 0.4f, 0.01f };
	const gfloat                left[3] = { -0.14f, -0.2f, 0 }, right[3] = { 0.14f, -0.2f, 0 };
	LrgCloth                   *cloth[2];
	GChecksum                  *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                       id, i, k, n;

	lrg_dynamics_world_set_gravity (world, gravity, NULL);
	lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_STATIC, 0, below, NULL, &id, NULL);
	lrg_dynamics_world_add_body (world, ball, LRG_DYNAMICS_BODY_DYNAMIC, 4, above, NULL, &id, NULL);
	for (k = 0; k < 2; k++)
	{
		const gfloat origin[3] = { -0.5f, 0.05f, -0.5f }, u[3] = { 1.0f / 23.0f, 0, 0 }, v[3] = { 0, 0, 1.0f / 23.0f };

		cloth[k] = lrg_cloth_new ();
		g_assert_true (lrg_cloth_set_grid (cloth[k], 24, 24, origin, u, v, NULL));
	}
	lrg_cloth_set_dynamics_world (cloth[0], world, G_MAXUINT32);
	lrg_cloth_add_sphere (cloth[1], left, 0.15f);
	lrg_cloth_add_sphere (cloth[1], right, 0.15f);
	for (i = 0; i < 90; i++)
	{
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		for (k = 0; k < 2; k++)
		{
			lrg_cloth_step (cloth[k], 1.0f / 60.0f);
			scene_add (sum, lrg_cloth_get_positions (cloth[k], &n), 3 * 576);
			scene_add (sum, lrg_cloth_get_velocities (cloth[k], &n), 3 * 576);
		}
	}
	g_object_unref (cloth[0]);
	g_object_unref (cloth[1]);
	return finish (sum);
}

static gchar *
sum_rope (void)
{
	g_autoptr(LrgRope) rope = lrg_rope_new (24, 6.0f);
	GChecksum         *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint              i, n;

	lrg_rope_set_floor (rope, TRUE, 0.2f);
	for (i = 0; i < 200; i++)
	{
		const gfloat a[3] = { 0, 2.0f, 0 }, b[3] = { 4.0f + 1.5f * sinf ((gfloat) i * 0.05f), 1.5f, 0.3f };
		const gfloat *p;

		lrg_rope_set_anchors (rope, a, b);
		lrg_rope_step (rope, 1.0f / 60.0f);
		p = lrg_rope_get_points (rope, &n);
		scene_add (sum, p, 3 * n);
	}
	return finish (sum);
}

static LrgStuff *
steel (void)
{
	LrgStuff *stuff = lrg_stuff_new ();

	lrg_stuff_set_number (stuff, "density", 7850);
	lrg_stuff_set_number (stuff, "stiffness", 2.1e11);
	lrg_stuff_set_number (stuff, "poisson-ratio", 0.29);
	lrg_stuff_set_number (stuff, "yield-strength", 3e8);
	lrg_stuff_set_number (stuff, "tensile-strength", 4.5e8);
	lrg_stuff_set_number (stuff, "strain-at-break", 0.2);
	lrg_stuff_set_number (stuff, "damping", 0.002);
	return stuff;
}

static gchar *
sum_strap (void)
{
	g_autoptr(LrgStuff) stuff = steel ();
	g_autoptr(LrgStrap) strap = lrg_strap_new (stuff, 2.0, 0.01, 0.01);
	GChecksum          *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint               i, k;

	lrg_strap_set_segments (strap, 24);
	for (i = 0; i < 60; i++)
	{
		const gdouble a[3] = { 0, 0, 0 }, b[3] = { 1.99 + 0.0005 * i, 0.05 * sin (0.3 * i), 0 };

		lrg_strap_set_ends (strap, a, b);
		lrg_strap_step (strap, 1.0 / 60.0);
		if (i == 40)
			lrg_strap_cut (strap, 0.4, 0.9);
		for (k = 0; k < lrg_strap_get_n_points (strap); k++)
		{
			gdouble p[3];

			lrg_strap_get_point (strap, k, p, NULL);
			g_checksum_update (sum, (const guchar *) p, sizeof p);
		}
	}
	return finish (sum);
}

static gchar *
sum_section (void)
{
	g_autoptr(LrgStuff)   stuff = steel ();
	g_autoptr(LrgSection) section = lrg_section_new ();
	GChecksum            *sum = g_checksum_new (G_CHECKSUM_SHA256);
	guint                 i;

	lrg_section_add_layer (section, stuff, 0.01, 0.05, 0.0);
	for (i = 0; i < 40; i++)
	{
		gdouble broken = 0.0;
		gdouble moment = lrg_section_bend (section, 0.02 * i, 100.0 * i, &broken);

		g_checksum_update (sum, (const guchar *) &moment, sizeof moment);
		g_checksum_update (sum, (const guchar *) &broken, sizeof broken);
	}
	return finish (sum);
}

static gchar *
sum_level (void)
{
	return scene_level (NULL);
}

static const struct
{
	const gchar *name;
	const gchar *before;
	gchar       *(*make) (void);
} sums[] = {
	{ "cloth", cloth_before, sum_cloth },
	{ "between", between_before, sum_between },
	{ "rope", rope_before, sum_rope },
	{ "strap", strap_before, sum_strap },
	{ "section", section_before, sum_section },
	{ "bodies", bodies_before, scene_bodies },
	{ "level", level_before, sum_level }
};

static void
test_before (gconstpointer data)
{
	const guint       i = GPOINTER_TO_UINT (data);
	g_autofree gchar *now = sums[i].make ();

#ifdef __x86_64__
	g_assert_cmpstr (now, ==, sums[i].before);
#else
	g_test_skip ("the sums are those of x86-64: other processors have other last digits in the oldest parts");
#endif
}

int
main (int    argc,
      char **argv)
{
	guint i;

	(void) scene_vehicle;
	if (argc > 1 && g_str_equal (argv[1], "--print"))
	{
		for (i = 0; i < G_N_ELEMENTS (sums); i++)
			g_print ("%s %s\n", sums[i].name, sums[i].make ());
		return 0;
	}
	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (sums); i++)
	{
		g_autofree gchar *path = g_strconcat ("/soft-off/", sums[i].name, NULL);

		g_test_add_data_func (path, GUINT_TO_POINTER (i), test_before);
	}
	return g_test_run ();
}
