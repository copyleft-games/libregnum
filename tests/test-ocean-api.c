/* test-ocean-api.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The smaller things that the sea, boats and swimmers can be asked and told.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define G 9.80665

static void
test_sea (void)
{
	g_autoptr(LrgSea) sea = lrg_sea_new ();
	g_autoptr(LrgSea) other = lrg_sea_new ();
	gfloat            wind[2];
	gfloat            waves = 0.0f;
	gdouble           variance = 0.0;
	guint             i, n;

	lrg_sea_set_n_waves (sea, 40, 2.0f);
	lrg_sea_set_wind (sea, 6.0f, 8.0f);
	lrg_sea_set_depth (sea, 40.0f);
	lrg_sea_set_level (sea, 3.0f);
	lrg_sea_settle (sea, -1.0f);
	lrg_sea_get_wind (sea, &wind[0], &wind[1]);
	g_assert_cmpfloat_with_epsilon (wind[0], 6.0f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (wind[1], 8.0f, 1e-4f);
	g_assert_cmpfloat (lrg_sea_get_depth (sea), ==, 40.0f);
	g_assert_cmpfloat (lrg_sea_get_level (sea), ==, 3.0f);
	n = lrg_sea_get_n_waves (sea);
	g_assert_cmpuint (n, >=, 40);
	for (i = 0; i < n; i++)
	{
		gfloat way[2], a, length, f;

		g_assert_true (lrg_sea_get_wave (sea, i, way, &a, &length, &f));
		if (a <= 0.0f)
			continue;
		variance += 0.5 * a * a;
		g_assert_cmpfloat_with_epsilon (hypotf (way[0], way[1]), 1.0f, 1e-3f);
		/* each obeys the law of waves of its depth */
		g_assert_cmpfloat_with_epsilon (lrg_sea_wave_number (2.0 * G_PI * f, 40.0) * length / (2.0 * G_PI), 1.0, 0.01);
	}
	g_assert_false (lrg_sea_get_wave (sea, n, NULL, NULL, NULL, NULL));
	/* four times the deviation is the significant height */
	g_assert_cmpfloat_with_epsilon (4.0 * sqrt (variance) / lrg_sea_get_significant_height (sea), 1.0, 0.1);
	/* Cox and Munk 1954: 0.003 + 0.00512 U; Monahan and O'Muircheartaigh 1980 */
	g_assert_cmpfloat_with_epsilon (lrg_sea_get_mean_square_slope (sea, &waves), 0.0542f, 0.004f);
	g_assert_cmpfloat (waves, >, 0.0f);
	g_assert_cmpfloat (waves, <, 0.0542f);
	g_assert_cmpfloat_with_epsilon (lrg_sea_get_whitecaps (sea), 3.84e-6 * pow (10.0, 3.41), 0.003);
	/* another seed, another sea of the same height */
	lrg_sea_set_wind (other, 6.0f, 8.0f);
	lrg_sea_set_seed (other, 77);
	lrg_sea_settle (other, -1.0f);
	g_assert_cmpfloat (fabsf (lrg_sea_get_height (other, 1.0f, 2.0f) - lrg_sea_get_height (sea, 1.0f, 2.0f) + 3.0f), >, 1e-3f);
}

static gfloat
slope (gfloat   x,
       gfloat   z,
       gpointer user_data)
{
	return -4.0f + 0.05f * x;
}

static gboolean
in_cellar (const gfloat *point,
           gpointer      user_data)
{
	return point[0] > 10.0f && point[0] < 12.0f;
}

static void
test_ocean (void)
{
	g_autoptr(LrgOcean) ocean = lrg_ocean_new (NULL);
	LrgLiquidSample     s;
	LrgLiquidFloater    raft;
	const gfloat        wet[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat        dry[3] = { 11.0f, -1.0f, 0.0f };
	gfloat              flow[3], force[3], torque[3];
	gfloat              fresh;
	guint               i;

	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_liquid (ocean)->density, 1025.0f, 5.0f);
	lrg_ocean_set_patch (ocean, 64, 0.5f);
	lrg_ocean_set_surf (ocean, 32, 1.0f);
	lrg_ocean_set_ground (ocean, slope, NULL, NULL);
	lrg_ocean_set_dry_func (ocean, in_cellar, NULL, NULL);
	g_assert_cmpfloat (lrg_sea_patch_get_cell_size (lrg_ocean_get_patch (ocean)), ==, 0.5f);
	g_assert_cmpuint (lrg_surf_get_n_cells (lrg_ocean_get_surf (ocean)), ==, 32);
	g_assert_cmpfloat (lrg_surf_get_cell_size (lrg_ocean_get_surf (ocean)), ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_ground (ocean, 20.0f, 5.0f), -3.0f, 1e-3f);

	/* both squares lie around the place */
	lrg_ocean_move_to (ocean, 40.0, -20.0);
	lrg_ocean_advance (ocean, 1.0 / 60.0);
	{
		gdouble x, z;

		lrg_sea_patch_get_corner (lrg_ocean_get_patch (ocean), &x, &z);
		g_assert_cmpfloat (fabs (x + 16.0 - 40.0), <, 6.0);
		g_assert_cmpfloat (fabs (z + 16.0 + 20.0), <, 6.0);
		lrg_surf_get_corner (lrg_ocean_get_surf (ocean), &x, &z);
		g_assert_cmpfloat (fabs (x + 16.0 - 40.0), <, 6.0);
		g_assert_cmpfloat (fabs (z + 16.0 + 20.0), <, 6.0);
	}
	lrg_ocean_move_to (ocean, 0.0, 0.0);

	/* wet, and kept out */
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (ocean), wet, &s));
	g_assert_false (lrg_liquid_field_sample (LRG_LIQUID_FIELD (ocean), dry, &s));
	g_assert_true (lrg_liquid_field_sample_for (LRG_LIQUID_FIELD (ocean), 7, wet, &s));
	g_assert_cmpfloat_with_epsilon (s.surface, 0.0f, 0.01f);
	lrg_ocean_set_dry_func (ocean, NULL, NULL, NULL);
	g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (ocean), dry, &s));

	/* the tide: high now, low after half of it, and its stream turns */
	lrg_ocean_set_level (ocean, 1.0f);
	lrg_ocean_set_tide (ocean, 2.0f, 60.0f, 0.0f);
	lrg_ocean_set_current (ocean, 0.3f, 0.0f, 0.0f, 0.5f);
	lrg_ocean_advance (ocean, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_ocean_get_level (ocean), 2.0f, 0.02f);
	{
		const gdouble from = lrg_ocean_get_time (ocean);
		gfloat        least = 0.0f, most = 0.0f;

		for (i = 0; i < 30 * 30; i++)
		{
			lrg_ocean_advance (ocean, 1.0 / 30.0);
			lrg_ocean_get_current (ocean, flow);
			g_assert_cmpfloat_with_epsilon (flow[0], 0.3f, 1e-3f);
			least = MIN (least, flow[1]);
			most = MAX (most, flow[1]);
		}
		g_assert_cmpfloat_with_epsilon (lrg_ocean_get_time (ocean) - from, 30.0, 1e-3);
		g_assert_cmpfloat_with_epsilon (lrg_ocean_get_level (ocean), 0.0f, 0.02f);
		/* it goes out all of the time from high to low */
		g_assert_cmpfloat_with_epsilon (least, -0.5f, 0.01f);
		g_assert_cmpfloat (most, <, 0.05f);
	}

	/* foam is there, and gets less by itself */
	lrg_ocean_set_tide (ocean, 0.0f, 0.0f, 0.0f);
	lrg_ocean_set_current (ocean, 0.0f, 0.0f, 0.0f, 0.0f);
	lrg_ocean_set_level (ocean, 0.0f);
	lrg_ocean_advance (ocean, 0.01);
	lrg_ocean_add_foam (ocean, 3.0f, 2.0f, 2.0f, 0.9f);
	lrg_ocean_add_foam (ocean, NAN, 2.0f, INFINITY, NAN);
	fresh = lrg_ocean_get_foam (ocean, 3.0f, 2.0f);
	g_assert_cmpfloat (fresh, >, 0.5f);
	g_assert_cmpfloat (lrg_ocean_get_foam (ocean, -20.0f, 2.0f), <, 0.05f);
	for (i = 0; i < 300; i++)
		lrg_ocean_advance (ocean, 1.0 / 30.0);
	g_assert_cmpfloat (lrg_ocean_get_foam (ocean, 3.0f, 2.0f), <, fresh);
	g_assert_cmpfloat (lrg_ocean_get_foam (ocean, 3.0f, 2.0f), >=, 0.0f);

	/* what is pressed into the water makes a wave */
	memset (&raft, 0, sizeof raft);
	raft.half[0] = 2.0f;
	raft.half[1] = 1.0f;
	raft.volume = raft.next_volume = 1.0f;
	raft.waterplane = 8.0f;
	g_assert_true (lrg_liquid_field_hold (LRG_LIQUID_FIELD (ocean), 7, &raft, force, torque));
	for (i = 0; i < 20; i++)
	{
		lrg_liquid_field_hold (LRG_LIQUID_FIELD (ocean), 7, &raft, force, torque);
		lrg_ocean_advance (ocean, 1.0 / 60.0);
	}
	g_assert_cmpfloat (lrg_sea_patch_get_energy (lrg_ocean_get_patch (ocean)), >, 1.0);
	g_assert_true (isfinite (force[1]));
}

static void
test_deck (void)
{
	const gfloat            min[3] = { -2.0f, 0.0f, -1.0f };
	const gfloat            max[3] = { 2.0f, 0.5f, 1.0f };
	const gfloat            none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat                  m[16] = { 1.0f, 0, 0, 0, 0, 1.0f, 0, 0, 0, 0, 1.0f, 0, 0, 0, 0, 1.0f };
	const gfloat            tilt = 0.05f;
	g_autoptr(LrgDeckWater) deck = lrg_deck_water_new (min, max);
	gfloat                  p[3];
	guint                   i;

	g_assert_cmpfloat (lrg_deck_water_get_level (deck, 0.0f, 0.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_deck_water_get_inflow (deck, p), ==, 0.0f);
	g_assert_cmpfloat (lrg_deck_water_get_kept_out (deck, p), ==, 0.0);
	/* 0.8 m3 on 8 m2, and flat in the world though the boat leans */
	lrg_deck_water_add (deck, 0.8);
	m[0] = m[5] = cosf (tilt);
	m[1] = sinf (tilt);
	m[4] = -sinf (tilt);
	for (i = 0; i < 60 * 30; i++)
		lrg_deck_water_advance (deck, m, none, none, (gfloat) G, NULL, NULL, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (lrg_deck_water_get_volume (deck), 0.8, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_deck_water_get_level (deck, 0.0f, 0.0f), 0.1f, 0.01f);
	g_assert_cmpfloat_with_epsilon (lrg_deck_water_get_level (deck, -1.0f, 0.0f) - lrg_deck_water_get_level (deck, 1.0f, 0.0f),
	                                2.0f * tanf (tilt), 0.015f);
}

static void
test_dive (void)
{
	g_autoptr(LrgDecompression) careful = lrg_decompression_new ();
	g_autoptr(LrgDecompression) limit = lrg_decompression_new ();
	gdouble                     nitrogen = 0.0, helium = 0.0;

	lrg_decompression_set_safety (careful, 0.7f);
	lrg_decompression_set_safety (limit, 1.0f);
	g_assert_cmpfloat (lrg_decompression_get_time_left (careful, 4e5, 0.21, 0.0, 101325.0), <,
	                   lrg_decompression_get_time_left (limit, 4e5, 0.21, 0.0, 101325.0));
	lrg_decompression_set_tissue (limit, 0, 3e5, 1e4);
	g_assert_true (lrg_decompression_get_tissue (limit, 0, &nitrogen, &helium));
	g_assert_cmpfloat_with_epsilon (nitrogen, 3e5, 1.0);
	g_assert_cmpfloat_with_epsilon (helium, 1e4, 1.0);
	lrg_decompression_set_tissue (limit, 999, 3e5, 1e4);
	lrg_decompression_set_tissue (limit, 1, NAN, INFINITY);
	g_assert_true (lrg_decompression_get_tissue (limit, 1, &nitrogen, &helium));
	g_assert_true (isfinite (nitrogen) && isfinite (helium));
}

/* Metres in 20 s at the surface. */
static gfloat
swim (gboolean fins)
{
	g_autoptr(LrgSwimmer) who = lrg_swimmer_new (75.0f, 1.78f, 0.15f);
	const gfloat          along[3] = { 1.0f, 0.0f, 0.0f };
	LrgLiquidSample       water;
	LrgSwimmerState       s;
	gfloat                p[3] = { 0.0f, -0.2f, 0.0f };
	gfloat                v[3] = { 0.0f, 0.0f, 0.0f };
	guint                 i, k;

	memset (&water, 0, sizeof water);
	water.floor = -50.0f;
	water.density = 1025.0f;
	water.viscosity = 1e-3f;
	g_assert_cmpfloat_with_epsilon (lrg_swimmer_get_height (who), 1.78f, 1e-4f);
	lrg_swimmer_set_fins (who, fins);
	lrg_swimmer_steer (who, along, 0.5f, FALSE);
	for (i = 0; i < 1200; i++)
	{
		gfloat f[3];

		lrg_swimmer_advance (who, &water, p, v, (gfloat) G, 1.0f / 60.0f, f);
		f[1] -= lrg_swimmer_get_mass (who) * (gfloat) G;
		for (k = 0; k < 3; k++)
		{
			v[k] += f[k] / lrg_swimmer_get_mass (who) / 60.0f;
			p[k] += v[k] / 60.0f;
		}
	}
	/* down until it is dark, and all well again */
	p[1] = -30.0f;
	lrg_swimmer_steer (who, along, 1.0f, TRUE);
	for (i = 0; i < 60 * 400; i++)
	{
		gfloat f[3];

		lrg_swimmer_advance (who, &water, p, v, (gfloat) G, 1.0f / 60.0f, f);
	}
	lrg_swimmer_get_state (who, &s);
	g_assert_false (s.conscious);
	g_assert_nonnull (lrg_swimmer_get_decompression (who));
	lrg_swimmer_recover (who);
	lrg_swimmer_get_state (who, &s);
	g_assert_true (s.conscious);
	return p[0];
}

static void
test_swimmer (void)
{
	const gfloat bare = swim (FALSE);
	const gfloat finned = swim (TRUE);

	g_assert_cmpfloat (bare, >, 10.0f);
	g_assert_cmpfloat (finned, >, 1.05f * bare);
}

/* In a level: a part's mass, a push at the mast, where the eyes are. */
static void
test_components (void)
{
	g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)           sea = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)           hull = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)           person = lrg_entity3d_new ();
	g_autoptr(LrgOceanComponent)     ocean = lrg_ocean_component_new ();
	g_autoptr(LrgRaftComponent)      raft = lrg_raft_component_new ();
	g_autoptr(LrgRaftPartComponent)  part = lrg_raft_part_component_new ("foam", 3.0f, 0.4f, 2.0f);
	g_autoptr(LrgSwimmerComponent)   man = lrg_swimmer_component_new ();
	const gfloat                     focus[3] = { 5.0f, 0.0f, 0.0f };
	const gfloat                     mast[3] = { 0.0f, 0.5f, 0.0f };
	const gfloat                     wind[3] = { 200.0f, 0.0f, 0.0f };
	const gfloat                     nothing[3] = { NAN, 0.0f, INFINITY };
	gfloat                           p[3], eyes[3];
	guint                            i;

	lrg_world3d_ensure_physics (world);
	g_object_set (ocean, "wind-speed", 0.0f, "swell-height", 0.0f, "ground", FALSE, NULL);
	g_object_set (part, "density", 100.0f, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_raft_part_component_get_mass (part), 240.0f, 0.5f);
	lrg_entity3d_add_component (sea, LRG_COMPONENT (ocean));
	lrg_world3d_add_entity (world, sea);
	lrg_entity3d_add_component (hull, LRG_COMPONENT (raft));
	lrg_entity3d_add_component (hull, LRG_COMPONENT (part));
	lrg_world3d_add_entity (world, hull);
	lrg_entity3d_add_component (person, LRG_COMPONENT (man));
	lrg_entity3d_set_position_xyz (person, 6.0f, -1.5f, 0.0f);
	lrg_world3d_add_entity (world, person);
	lrg_ocean_component_set_focus (ocean, focus);
	lrg_ocean_component_set_focus (ocean, nothing);
	for (i = 0; i < 180; i++)
	{
		lrg_raft_component_push (raft, mast, wind);
		lrg_world3d_step (world, 1.0f / 60.0f);
	}
	lrg_raft_component_push (raft, nothing, nothing);
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_entity3d_get_world_position (hull, p);
	/* at most as far as without any water */
	g_assert_cmpfloat (p[0], >, 0.5f);
	g_assert_cmpfloat (p[0], <, 0.5f * 200.0f / 240.0f * 9.2f);
	g_assert_cmpfloat (fabsf (p[1]), <, 0.4f);
	g_assert_nonnull (lrg_ocean_component_get_buoyancy (ocean));
	g_assert_nonnull (lrg_ocean_component_get_surface (ocean));
	g_assert_cmpuint (lrg_swimmer_component_get_body_id (man), !=, 0);
	lrg_swimmer_component_get_eyes (man, eyes);
	lrg_entity3d_get_world_position (person, p);
	g_assert_cmpfloat (eyes[1] - p[1], >, 1.0f);
	g_assert_cmpfloat (eyes[1] - p[1], <, 1.9f);
	lrg_ocean_component_set_focus (ocean, NULL);
	lrg_world3d_step (world, 1.0f / 60.0f);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/api/sea", test_sea);
	g_test_add_func ("/ocean/api/ocean", test_ocean);
	g_test_add_func ("/ocean/api/deck", test_deck);
	g_test_add_func ("/ocean/api/dive", test_dive);
	g_test_add_func ("/ocean/api/swimmer", test_swimmer);
	g_test_add_func ("/ocean/api/components", test_components);
	return g_test_run ();
}
