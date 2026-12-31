/* test-projectile.c - bullets from files, and cartridges and guns that are loaded with them
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define HEAD "diameter: 0.01\nlength: 0.02\n"

/* Each that is shipped is whole, weighs what its parts do, and is made of what there is. */
static void
test_shipped (void)
{
	g_auto(GStrv) names = lrg_projectile_list ();
	g_auto(GStrv) rounds = lrg_cartridge_list ();
	guint         i;

	g_assert_true (g_strv_contains ((const gchar *const *) names, "45-fmj-230"));
	g_assert_true (g_strv_contains ((const gchar *const *) names, "45-jhp-230"));
	g_assert_true (g_strv_contains ((const gchar *const *) rounds, "45-acp-jhp"));
	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(GError)        error = NULL;
		g_autoptr(LrgProjectile) one = lrg_projectile_find (names[i], &error);
		LrgTrajectoryBody        body;
		LrgProjectilePart        part;
		gdouble                  sum = 0.0;
		guint                    k;

		g_assert_no_error (error);
		g_assert_nonnull (lrg_projectile_get_name (one));
		lrg_projectile_get_body (one, &body);
		for (k = 0; lrg_projectile_get_part (one, k, &part); k++)
		{
			sum += part.mass;
			if (part.piece == LRG_PROJECTILE_PIECE_HOLLOW)
			{
				g_assert_null (part.material);
				continue;
			}
			g_assert_nonnull (lrg_substance_library_get (lrg_substance_library_get_default (), part.material, &error));
			g_assert_no_error (error);
		}
		g_assert_cmpuint (k, >, 0);
		g_assert_cmpfloat_with_epsilon (sum, body.mass, 0.03 * body.mass);
	}
	for (i = 0; rounds[i] != NULL; i++)
	{
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgCartridge) one = lrg_cartridge_find (rounds[i], &error);
		LrgCartridgeSpec        spec;
		LrgTrajectoryBody       body;
		LrgInteriorSetup        setup;
		LrgInteriorShot         shot;

		g_assert_no_error (error);
		g_assert_nonnull (lrg_cartridge_get_projectile (one));
		lrg_projectile_get_body (lrg_cartridge_get_projectile (one), &body);
		lrg_cartridge_get_spec (one, &spec);
		g_assert_cmpfloat_with_epsilon (spec.bullet_mass, body.mass, 1e-9);
		lrg_interior_setup_init (&setup, spec.barrel);
		lrg_interior_fire (one, &setup, &shot);
		g_assert_cmpfloat_with_epsilon (shot.speed, spec.speed, 0.01 * spec.speed);
	}
}

static void
test_file (void)
{
	static const struct { const gchar *text; const gchar *says; } wrong[] = {
		{ HEAD, "/mass" },
		{ "mass: 0.01\n", "/diameter" },
		{ HEAD "mass: 0.01\nwight: 3\n", "/wight" },
		{ HEAD "mass: 5\n", "/mass" },
		{ HEAD "curve: g9\n", "/curve" },
		{ HEAD "parts: 4\n", "/parts" },
		{ HEAD "parts: [{part: shell, material: lead, mass: 0.01}]\n", "/parts/0/part" },
		{ HEAD "parts: [{material: lead, mass: 0.01}]\n", "/parts/0" },
		{ HEAD "parts: [{part: core, mass: 0.01}]\n", "/parts/0" },
		{ HEAD "parts: [{part: core, material: lead}]\n", "/parts/0" },
		{ HEAD "parts: [{part: core, material: lead, mass: 0.01, colour: 1}]\n", "/parts/0/colour" },
		{ HEAD "mass: 0.01\nparts: [{part: hollow, width: 0.004}]\n", "/parts/0" },
		{ HEAD "mass: 0.01\nparts: [{part: hollow, material: lead, width: 0.004, length: 0.004}]\n", "/parts/0" },
		{ HEAD "mass: 0.02\nparts: [{part: core, material: lead, mass: 0.01}]\n", "/mass" },
		{ HEAD "parts: [{part: core, material: lead, mass: 0.01, width: 0.02}]\n", "/parts/0" },
		{ "a: [", "x.projectile.yaml" },
		{ "- 1\n", "x.projectile.yaml" }
	};
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgProjectile) one = NULL;
	LrgTrajectoryBody        body;
	LrgProjectilePart        part;
	guint                    i;

	one = lrg_projectile_new_from_data (HEAD "name: Mine\ncurve: g7\nparts:\n  - {part: penetrator, material: hard-steel, mass: 0.004, width: 0.006, length: 0.01}\n"
	                                         "  - {part: tip, material: nylon, mass: 0.001}\n", -1, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_projectile_get_name (one), ==, "Mine");
	lrg_projectile_get_body (one, &body);
	g_assert_cmpfloat_with_epsilon (body.mass, 0.005, 1e-8);
	g_assert_cmpint (body.curve, ==, LRG_DRAG_CURVE_G7);
	g_assert_true (lrg_projectile_get_part (one, 0, &part));
	g_assert_cmpint (part.piece, ==, LRG_PROJECTILE_PIECE_PENETRATOR);
	g_assert_cmpstr (part.material, ==, "hard-steel");
	g_assert_cmpfloat_with_epsilon (part.length, 0.01, 1e-8);
	g_assert_false (lrg_projectile_get_part (one, 2, &part));
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) told = NULL;

		g_assert_null (lrg_projectile_new_from_data (wrong[i].text, -1, "x.projectile.yaml", &told));
		g_assert_error (told, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
		g_test_message ("%s", told->message);
		g_assert_nonnull (strstr (told->message, "x.projectile.yaml"));
		g_assert_nonnull (strstr (told->message, wrong[i].says));
	}
	g_assert_null (lrg_projectile_find ("no-such", &error));
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
	g_clear_error (&error);
	g_assert_null (lrg_projectile_new_from_file ("/no/such.projectile.yaml", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_null (lrg_cartridge_find ("no-such", &error));
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
	g_clear_error (&error);
	g_assert_null (lrg_cartridge_new_from_data ("projectile: no-such\n", -1, "y.cartridge.yaml", &error));
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
	g_assert_nonnull (strstr (error->message, "/projectile"));
}

/* the middle of the nose of the bullet of @name, m along -Z from the head of the case */
static gdouble
find_nose (const gchar *name)
{
	g_autoptr(LrgCartridge) round = lrg_cartridge_find (name, NULL);
	g_autoptr(LrgMeshData)  mesh = lrg_cartridge_make_mesh (round, LRG_CARTRIDGE_PIECE_BULLET);
	const gfloat           *at;
	gdouble                 far = 0.0;
	gsize                   i, n;

	g_assert_nonnull (mesh);
	at = lrg_mesh_data_get_positions (mesh, &n);
	for (i = 0; 3u * i < n; i++)
		if (hypot ((gdouble) at[3u * i], (gdouble) at[3u * i + 1u]) < 1e-5)
			far = MAX (far, -(gdouble) at[3u * i + 2u]);
	return far;
}

/* The same gun with other cartridges: another bullet, all else as it was. */
static void
test_loaded (void)
{
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgFirearm)   gun = lrg_firearm_find ("pistol-1911", &error);
	g_autoptr(LrgCartridge) hollow = lrg_cartridge_find ("45-acp-jhp", NULL);
	g_autoptr(LrgCartridge) small = lrg_cartridge_find ("9x19", NULL);
	g_autoptr(LrgFirearm)   other = NULL;
	g_autoptr(LrgFirearm)   none = NULL;
	LrgTrajectoryBody       body;
	LrgBarrelSpec           a, b;
	LrgFirearmPart          p, q;
	guint                   i;

	g_assert_no_error (error);
	other = lrg_firearm_with_cartridge (gun, hollow, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_firearm_get_cartridge (other) == hollow);
	g_assert_cmpstr (lrg_firearm_get_name (other), ==, lrg_firearm_get_name (gun));
	g_assert_cmpstr (lrg_firearm_get_sound (other), ==, lrg_firearm_get_sound (gun));
	lrg_firearm_get_bullet (other, &body);
	g_assert_cmpfloat_with_epsilon (body.coefficient, 0.188, 1e-6);
	lrg_firearm_get_barrel (gun, &a);
	lrg_firearm_get_barrel (other, &b);
	g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
	for (i = 0; lrg_firearm_get_part (gun, i, &p); i++)
	{
		g_assert_true (lrg_firearm_get_part (other, i, &q));
		g_assert_cmpstr (p.node, ==, q.node);
		g_assert_true (p.node != q.node);
	}
	g_assert_false (lrg_firearm_get_part (other, i, &q));
	/* the hole is there to be seen */
	g_assert_cmpfloat (find_nose ("45-acp-fmj") - find_nose ("45-acp-jhp"), >, 0.004);

	none = lrg_firearm_with_cartridge (gun, small, &error);
	g_assert_null (none);
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
	g_assert_cmpuint (LRG_TYPE_PROJECTILE_PIECE, !=, G_TYPE_INVALID);
}

/* m that @bullet gets into gelatine at @speed */
static gdouble
into_gelatine (LrgProjectile *bullet,
               gdouble        speed)
{
	g_autoptr(LrgGelatin) block = lrg_gelatin_new (0.3, 0.3, 1.5);
	static const gdouble  from[3] = { 0.0, 0.0, 0.75 }, way[3] = { 0.0, 0.0, -1.0 };
	LrgGelatinTrack       track;
	LrgLoad               load;
	gdouble               yaw = 0.02;

	lrg_projectile_make_load (bullet, speed, &load);
	g_assert_cmpint (lrg_gelatin_shoot (block, NULL, from, way, 0.0, &load, &yaw), ==, 0);
	g_assert_true (lrg_gelatin_get_track (block, 0, &track));
	return track.depth;
}

/* m/s that are left of @start after @distance m */
static gdouble
after (LrgProjectile *bullet,
       gdouble        start,
       gdouble        distance)
{
	LrgTrajectoryBody body;
	LrgTrajectoryAir  air;
	LrgTrajectory     now;
	const gdouble     from[3] = { 0.0, 0.0, 0.0 }, velocity[3] = { 0.0, 0.0, -start };

	lrg_projectile_get_body (bullet, &body);
	lrg_trajectory_air_init (&air);
	lrg_trajectory_init (&now, &body, from, velocity, 0.3);
	while (-now.position[2] < distance)
		(void) lrg_trajectory_step (&now, &body, &air, 0.001);
	return -now.velocity[2];
}

/* Weight in grains: read, asked for, and changed. */
static void
test_grains (void)
{
	static const struct { const gchar *text; const gchar *says; } wrong[] = {
		{ HEAD "grains: 124\nmass: 0.008\n", "/mass" }, { HEAD "mass: 0.008\ngrains: 124\n", "/grains" }, { HEAD "grains: 0\n", "/grains" }, { HEAD "grains: heavy\n", "/grains" },
		{ HEAD "parts: [{part: core, material: lead, mass: 0.01, grains: 100}]\n", "/parts/0/grains" }
	};
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgProjectile) one = lrg_projectile_new_from_data (HEAD "length: 0.015\ncoefficient: 0.15\nparts:\n  - {part: core, material: lead, grains: 90}\n"
	                                                              "  - {part: penetrator, material: hard-steel, grains: 34}\n", -1, NULL, &error);
	g_autoptr(LrgProjectile) heavy = NULL;
	LrgTrajectoryBody        body, more;
	LrgProjectilePart        part;
	guint                    i;

	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_projectile_get_grains (one), 124.0, 1e-4);
	lrg_projectile_get_body (one, &body);
	g_assert_cmpfloat_with_epsilon (body.mass, 0.008035, 1e-6);
	heavy = lrg_projectile_with_grains (one, 147.0, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_projectile_get_grains (heavy), 147.0, 1e-4);
	lrg_projectile_get_body (heavy, &more);
	g_assert_cmpfloat (more.diameter, ==, body.diameter);
	g_assert_cmpfloat_with_epsilon (more.length, body.length * 147.0 / 124.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (more.coefficient, body.coefficient * 147.0 / 124.0, 1e-6);
	g_assert_true (lrg_projectile_get_part (heavy, 0, &part));
	g_assert_cmpfloat_with_epsilon (part.mass / LRG_GRAIN, 113.0, 1e-3);
	/* the core of steel is the same one */
	g_assert_true (lrg_projectile_get_part (heavy, 1, &part));
	g_assert_cmpfloat_with_epsilon (part.mass / LRG_GRAIN, 34.0, 1e-3);
	g_assert_null (lrg_projectile_with_grains (one, 20.0, &error));
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
	g_clear_error (&error);
	g_assert_null (lrg_projectile_with_grains (one, NAN, &error));
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) told = NULL;

		g_assert_null (lrg_projectile_new_from_data (wrong[i].text, -1, "x.projectile.yaml", &told));
		g_assert_error (told, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
		if (strstr (told->message, wrong[i].says) == NULL)
			g_error ("%s", told->message);
	}
}

/* The speed that follows from a weight, beside what makers print; none of it is fitted. */
static void
test_speeds (void)
{
	static const struct { const gchar *round; gdouble grains; gdouble speed; } loads[] = {
		{ "9x19-fmj", 115.0, 360.0 }, { "45-acp-fmj", 185.0, 305.0 }, { "45-acp-fmj", 200.0, 290.0 }, { "357-magnum-jsp", 125.0, 442.0 }, { "5-56x45-fmj", 69.0, 870.0 },
		{ "5-56x45-fmj", 77.0, 838.0 }, { "7-62x51-fmj", 168.0, 808.0 }, { "7-62x51-fmj", 175.0, 792.0 }
	};
	g_autoptr(GError) error = NULL;
	guint             i;

	for (i = 0; i < G_N_ELEMENTS (loads); i++)
	{
		g_autoptr(LrgCartridge) round = lrg_cartridge_find (loads[i].round, NULL);
		g_autoptr(LrgCartridge) other = lrg_cartridge_with_bullet (round, loads[i].grains, 0.0, &error);
		LrgCartridgeSpec        a, b;

		g_assert_no_error (error);
		lrg_cartridge_get_spec (round, &a);
		lrg_cartridge_get_spec (other, &b);
		g_assert_cmpfloat (a.pressure, ==, b.pressure);
		g_assert_cmpfloat_with_epsilon (lrg_projectile_get_grains (lrg_cartridge_get_projectile (other)), loads[i].grains, 1e-3);
		g_assert_cmpfloat_with_epsilon (b.bullet_mass / LRG_GRAIN, loads[i].grains, 1e-3);
		physics_check ("cartridge", physics_words ("%s with a bullet of %.0f gr", loads[i].round, loads[i].grains), "makers of ammunition, common loads (quoted); not fitted", "m/s",
		               loads[i].speed, b.speed, 0.08 * loads[i].speed);
	}
	/* said, it is what was said; and nothing changes nothing */
	{
		g_autoptr(LrgCartridge) round = lrg_cartridge_find ("9x19-jhp", NULL);
		g_autoptr(LrgCartridge) slow = lrg_cartridge_with_bullet (round, 147.0, 302.0, &error);
		g_autoptr(LrgCartridge) same = lrg_cartridge_with_bullet (round, 0.0, 0.0, &error);
		g_autoptr(LrgCartridge) file = lrg_cartridge_new_from_data ("like: 9x19\nprojectile: 9mm-jhp-124\nbullet-grains: 147\n", -1, NULL, &error);
		g_autoptr(LrgCartridge) plain = lrg_cartridge_new_from_data ("like: 9x19\nbullet-grains: 147\n", -1, NULL, &error);
		LrgCartridgeSpec        a, b;

		g_assert_no_error (error);
		lrg_cartridge_get_spec (slow, &b);
		g_assert_cmpfloat (b.speed, ==, 302.0);
		lrg_cartridge_get_spec (round, &a);
		lrg_cartridge_get_spec (same, &b);
		g_assert_cmpfloat (a.speed, ==, b.speed);
		lrg_cartridge_get_spec (file, &b);
		g_assert_cmpfloat (b.speed, <, 350.0);
		g_assert_cmpfloat_with_epsilon (lrg_projectile_get_grains (lrg_cartridge_get_projectile (file)), 147.0, 1e-3);
		lrg_cartridge_get_spec (plain, &b);
		g_assert_cmpfloat (b.speed, <, 350.0);
		g_assert_null (lrg_cartridge_with_bullet (round, -1.0, 0.0, &error));
		g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
		g_clear_error (&error);
		g_assert_null (lrg_cartridge_with_bullet (round, 0.0, 9000.0, &error));
		g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC);
		g_clear_error (&error);
		g_assert_null (lrg_cartridge_new_from_data ("bullet-grains: 115\nbullet-mass: 0.008\n", -1, NULL, &error));
		g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_FILE);
		g_clear_error (&error);
	}
}

/* What weight, kind and speed do on the way and at its end. */
static void
test_heavy_and_light (void)
{
	g_autoptr(LrgProjectile) light = lrg_projectile_find ("9mm-fmj-115", NULL);
	g_autoptr(LrgProjectile) heavy = NULL;
	g_autoptr(LrgProjectile) hollow = lrg_projectile_find ("9mm-jhp-147", NULL);
	g_autoptr(LrgProjectile) near = lrg_projectile_find ("7-62-fmj-147", NULL);
	g_autoptr(LrgProjectile) far = lrg_projectile_find ("7-62-otm-175", NULL);
	LrgLoad                  a, b;

	heavy = lrg_projectile_with_grains (light, 147.0, NULL);
	/* at one speed the heavier one goes deeper; at one weight the faster one does, or opens wider */
	g_test_message ("9 mm at 330 m/s: 115 gr %.0f cm, 147 gr %.0f cm, 147 gr hollow %.0f cm", 1e2 * into_gelatine (light, 330.0), 1e2 * into_gelatine (heavy, 330.0),
	                1e2 * into_gelatine (hollow, 330.0));
	g_assert_cmpfloat (into_gelatine (heavy, 330.0), >, 1.1 * into_gelatine (light, 330.0));
	g_assert_cmpfloat (into_gelatine (light, 400.0), >, into_gelatine (light, 300.0));
	g_assert_cmpfloat (into_gelatine (hollow, 330.0), <, 0.8 * into_gelatine (heavy, 330.0));
	/* the lighter .308 starts faster and is overtaken */
	g_test_message (".308 at 800 m: 147 gr %.0f m/s, 175 gr %.0f m/s", after (near, 853.0, 800.0), after (far, 792.0, 800.0));
	g_assert_cmpfloat (after (near, 853.0, 50.0), >, after (far, 792.0, 50.0));
	g_assert_cmpfloat (after (near, 853.0, 800.0), <, after (far, 792.0, 800.0));
	/* and a vest is pushed in deeper by more momentum */
	lrg_projectile_make_load (light, 330.0, &a);
	lrg_projectile_make_load (heavy, 330.0, &b);
	g_assert_cmpfloat (lrg_load_get_energy (&b), >, 1.25 * lrg_load_get_energy (&a));
	g_assert_cmpfloat (lrg_load_get_backface (&b, 5.6), >, lrg_load_get_backface (&a, 5.6));
}

/* A gun in a level that is told what to shoot. */
static void
test_told (void)
{
	static const struct { gfloat grains, speed; } told[] = { { 0.0f, 0.0f }, { 147.0f, 0.0f }, { 115.0f, 400.0f }, { 1.0f, 0.0f } };
	gdouble speeds[G_N_ELEMENTS (told)];
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (told); i++)
	{
		g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D) entity = lrg_entity3d_new_with_name ("Gun");
		LrgFirearmComponent   *gun = lrg_firearm_component_new ("pistol-9mm");
		LrgInteriorShot        shot;
		guint                  t;

		g_object_set (gun, "cartridge", "9x19-fmj", "bullet-grains", (gdouble) told[i].grains, "bullet-speed", (gdouble) told[i].speed, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (gun));
		{
			g_autoptr(LrgEntity3D)  muzzle = lrg_entity3d_new_with_name ("Muzzle");
			g_autoptr(LrgComponent) air = g_object_new (LRG_TYPE_AIR_GUN_COMPONENT, NULL);

			lrg_entity3d_add_component (muzzle, air);
			lrg_entity3d_add_child (entity, muzzle);
		}
		lrg_world3d_add_entity (world, entity);
		if (i == 3u)
			/* no such bullet: told of, and its own one is shot */
			g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*firearm3d*1*");
		for (t = 0; t < 30u; t++)
		{
			lrg_firearm_component_set_trigger (gun, t > 5u);
			lrg_world3d_step (world, 1.0f / 60.0f);
		}
		g_test_assert_expected_messages ();
		g_assert_true (lrg_action_get_shot (lrg_firearm_component_get_action (gun), &shot));
		speeds[i] = shot.speed;
		{
			LrgCartridgeSpec spec;
			gfloat           grains, fast;

			lrg_cartridge_get_spec (lrg_firearm_get_cartridge (lrg_firearm_component_get_firearm (gun)), &spec);
			g_assert_cmpfloat_with_epsilon (spec.bullet_mass / LRG_GRAIN, i == 1u ? 147.0 : i == 2u ? 115.0 : 123.0, 1.0);
			g_object_get (gun, "bullet-grains", &grains, "bullet-speed", &fast, NULL);
			g_assert_cmpfloat (grains, ==, told[i].grains);
			g_assert_cmpfloat (fast, ==, told[i].speed);
		}
		g_object_unref (gun);
	}
	g_assert_cmpfloat (speeds[1], <, speeds[0] - 15.0);
	g_assert_cmpfloat (speeds[2], >, speeds[0] + 20.0);
	g_assert_cmpfloat_with_epsilon (speeds[3], speeds[0], 8.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/projectile/shipped", test_shipped);
	g_test_add_func ("/projectile/file", test_file);
	g_test_add_func ("/projectile/loaded", test_loaded);
	g_test_add_func ("/projectile/grains", test_grains);
	g_test_add_func ("/projectile/speeds", test_speeds);
	g_test_add_func ("/projectile/weights", test_heavy_and_light);
	g_test_add_func ("/projectile/told", test_told);
	return g_test_run ();
}
