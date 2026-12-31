/* test-projectile.c - bullets from files, and cartridges and guns that are loaded with them
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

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

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/projectile/shipped", test_shipped);
	g_test_add_func ("/projectile/file", test_file);
	g_test_add_func ("/projectile/loaded", test_loaded);
	return g_test_run ();
}
