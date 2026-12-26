/* test-substance-heap.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Loose stuff: sand, soil and snow in heaps.
 */

#include <libregnum.h>
#include <math.h>
#include <stdio.h>

#include "lrg-physics-check.h"

#define DEG (G_PI / 180.0)

static LrgHeap *
heap_of (const gchar *name,
         guint        n,
         gdouble      cell,
         gdouble      wetness)
{
	g_autoptr(LrgStuff) stuff = lrg_stuff_find (name);
	LrgHeap            *heap;

	g_assert_nonnull (stuff);
	heap = lrg_heap_new (stuff, n, n, cell);
	lrg_heap_set_state (heap, 293.15, wetness);
	return heap;
}

static void
rest (LrgHeap *heap)
{
	guint i;

	for (i = 0; i < 2000 && lrg_heap_step (heap, 0.1); i++)
		;
	g_assert_cmpuint (i, <, 2000);
}

/* the slope between a fifth and four fifths of the way down, along x or askew */
static gdouble
slope_of (LrgHeap *heap,
          gdouble  way)
{
	const gdouble top = lrg_heap_get_height (heap, 0.0, 0.0);
	gdouble       r[2] = { 0.0, 0.0 };
	gdouble       at;

	for (at = 0.0; at < 10.0; at += 0.001)
	{
		const gdouble h = lrg_heap_get_height (heap, at * cos (way), at * sin (way));

		if (r[0] == 0.0 && h < 0.8 * top)
			r[0] = at;
		if (r[1] == 0.0 && h < 0.2 * top)
		{
			r[1] = at;
			break;
		}
	}
	return atan2 (0.6 * top, r[1] - r[0]);
}

/* Dry sand poured on a spot is a cone with its angle of rest, and no grain is lost. */
static void
test_cone (void)
{
	g_autoptr(LrgHeap) sand = heap_of ("sand", 81, 0.05, 0.0);
	const gdouble      angle = 35.0 * DEG;
	gdouble            high;
	gdouble            steep;
	gdouble            lost;
	guint              i;

	g_assert_cmpfloat_with_epsilon (lrg_heap_get_angle (sand), angle, 1e-9);
	for (i = 0; i < 200; i++)
	{
		g_assert_cmpfloat_with_epsilon (lrg_heap_pour (sand, 0.0, 0.0, 0.08, 5.0), 5.0, 1e-9);
		lrg_heap_step (sand, 0.05);
	}
	rest (sand);
	steep = 0.5 * (slope_of (sand, 0.0) + slope_of (sand, 0.4));
	high = lrg_heap_get_height (sand, 0.0, 0.0);
	/* m = rho pi h3 / (3 tan2) */
	physics_check ("loose", "a tonne of dry sand poured on a spot stands", "a cone of 35 degrees: (3 m tan2 / (pi rho))^1/3", "m", cbrt (3.0 * 1000.0 * tan (angle) * tan (angle) / (G_PI * 1555.0)), high, 0.04);
	physics_check ("loose", "and is steep", "engineeringtoolbox.com, dumping angles, dry sand: 35", "degrees", 35.0, steep / DEG, 2.5);
	physics_check ("loose", "what it weighs", "what was poured", "kg", 1000.0, lrg_heap_get_mass (sand, &lost) + lost, 1e-6);
	g_assert_cmpfloat (lost, ==, 0.0);
	/* at rest it does nothing any more */
	{
		const guint before = lrg_heap_get_revision (sand);

		g_assert_false (lrg_heap_step (sand, 10.0));
		g_assert_cmpuint (lrg_heap_get_revision (sand), ==, before);
	}
	/* the same whatever the steps are */
	{
		g_autoptr(LrgHeap) coarse = heap_of ("sand", 81, 0.05, 0.0);

		for (i = 0; i < 20; i++)
		{
			lrg_heap_pour (coarse, 0.0, 0.0, 0.08, 50.0);
			lrg_heap_step (coarse, 0.5);
		}
		rest (coarse);
		g_assert_cmpfloat_with_epsilon (lrg_heap_get_height (coarse, 0.0, 0.0), high, 0.03);
	}
	/* a shovel takes it from the foot, and more comes down */
	high = lrg_heap_get_height (sand, 0.0, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_heap_pour (sand, 0.4, 0.0, 0.25, -40.0), -40.0, 1e-9);
	rest (sand);
	g_assert_cmpfloat (lrg_heap_get_height (sand, 0.0, 0.0), <, high);
	g_assert_cmpfloat_with_epsilon (lrg_heap_get_mass (sand, NULL), 960.0, 1e-6);
}

/* A cut in damp sand stands, one in dry sand does not. */
static void
test_cut (void)
{
	static const gdouble wet[] = { 0.0, 0.1, 0.27 };
	gdouble              step[3];
	guint                w;

	for (w = 0; w < 3; w++)
	{
		g_autoptr(LrgHeap) sand = heap_of ("sand", 41, 0.05, wet[w]);
		guint              i;
		guint              j;

		lrg_heap_set_walls (sand, TRUE);
		lrg_heap_fill (sand, 0.3);
		rest (sand);
		g_assert_cmpfloat_with_epsilon (lrg_heap_get_height (sand, 0.7, 0.3), 0.3, 1e-9);
		/* a trench along z, 0.4 m wide */
		for (j = 0; j < 41; j++)
			for (i = 0; i < 8; i++)
				lrg_heap_pour (sand, (i - 3.5) * 0.05, (j - 20.0) * 0.05, 0.01, -1e6);
		rest (sand);
		step[w] = lrg_heap_get_height (sand, 0.25, 0.0) - lrg_heap_get_height (sand, 0.15, 0.0);
	}
	g_test_message ("over a decimetre at the cut: %.3f m dry, %.3f m damp, %.3f m full of water", step[0], step[1], step[2]);
	g_assert_cmpfloat (step[0], <, 0.09);
	g_assert_cmpfloat (step[1], >, 0.29);
	g_assert_cmpfloat (step[2], <, 0.10);
	{
		g_autoptr(LrgHeap) damp = heap_of ("sand", 4, 0.05, 0.1);

		/* Rankine: 4 c / (rho g) tan (45 + phi / 2), 1 kPa and 40 degrees */
		physics_check ("loose", "a cut in damp sand stands", "Rankine: 4 c / (rho g) tan (45 + phi/2)", "m", 4000.0 / (1555.0 * 9.80665) * tan (65.0 * DEG), lrg_heap_get_steepest (damp), 1e-6);
	}
}

/* A foot: what bears it, how deep it goes, and that the print stays. */
static void
test_foot (void)
{
	g_autoptr(LrgHeap) sand = heap_of ("sand", 101, 0.02, 0.0);
	g_autoptr(LrgHeap) damp = heap_of ("sand", 101, 0.02, 0.1);
	g_autoptr(LrgHeap) snow = heap_of ("fresh-snow", 101, 0.02, 0.0);
	g_autoptr(LrgHeap) packed = heap_of ("packed-snow", 101, 0.02, 0.0);
	const gdouble      kp = pow (tan (62.5 * DEG), 2.0);
	const gdouble      nq = exp (G_PI * tan (35.0 * DEG)) * kp;
	const gdouble      ng = (nq - 1.0) * tan (1.4 * 35.0 * DEG);
	const gdouble      by_hand = 1555.0 * 9.80665 * 0.5 * 0.1 * ng * (1.0 + 0.1 * kp / 3.0);
	gdouble            deep[5];
	gdouble            before;
	gdouble            mass;

	physics_check ("loose", "dry sand bears a foot of 10 x 30 cm with", "Terzaghi's sum, factors of Reissner (1924) and Meyerhof (1963)", "kPa", by_hand / 1e3, lrg_heap_get_bearing (sand, 0.15, 0.05, 0.0) / 1e3, 1e-6);
	g_assert_cmpfloat_with_epsilon (nq, 33.3, 0.05);        /* the table for 35 degrees */
	g_assert_cmpfloat_with_epsilon (ng, 37.15, 0.1);
	lrg_heap_fill (sand, 0.5);
	lrg_heap_fill (damp, 0.5);
	lrg_heap_fill (snow, 0.5);
	lrg_heap_fill (packed, 0.5);
	mass = lrg_heap_get_mass (sand, NULL);
	/* 70 kg on one foot; somebody who runs; the same in snow */
	deep[0] = lrg_heap_press (sand, 0.0, 0.0, 0.15, 0.05, 0.3, 700.0);
	deep[1] = lrg_heap_press (sand, 0.0, 0.5, 0.15, 0.05, 0.0, 2500.0);
	deep[2] = lrg_heap_press (damp, 0.0, 0.0, 0.15, 0.05, 0.0, 2500.0);
	deep[3] = lrg_heap_press (snow, 0.0, 0.0, 0.15, 0.05, 0.0, 700.0);
	deep[4] = lrg_heap_press (packed, 0.0, 0.0, 0.15, 0.05, 0.0, 700.0);
	g_test_message ("a foot sinks %.1f mm into dry sand, %.1f when running, %.1f into damp sand, %.1f into new snow, %.1f into packed", 1e3 * deep[0], 1e3 * deep[1], 1e3 * deep[2],
	                1e3 * deep[3], 1e3 * deep[4]);
	g_assert_cmpfloat (deep[0], <, 0.01);
	g_assert_cmpfloat (deep[1], >, 0.01);
	g_assert_cmpfloat (deep[1], <, 0.1);
	g_assert_cmpfloat (deep[2], <, deep[1]);
	g_assert_cmpfloat (deep[3], >, 0.10);
	g_assert_cmpfloat (deep[3], <, 0.45);
	g_assert_cmpfloat (deep[4], <, 0.01);
	/* what went under it stands round it, and nothing is lost */
	g_assert_cmpfloat (lrg_heap_get_height (sand, 0.0, 0.60), >, 0.501);
	g_assert_cmpfloat_with_epsilon (lrg_heap_get_mass (sand, NULL), mass, 1e-6 * mass);
	/* snow is squeezed, and heavier there */
	{
		gdouble there;
		gdouble beside;
		const gdouble h = lrg_heap_get_column (snow, 50, 50, &there);

		lrg_heap_get_column (snow, 20, 20, &beside);
		g_assert_cmpfloat (there / h, >, 1.3 * beside / 0.5);
		g_assert_cmpfloat (there / h, <=, 0.64 * 917.0 + 1.0);
	}
	/* the same foot again finds firm ground, and the print is there after a while */
	g_assert_cmpfloat (lrg_heap_press (snow, 0.0, 0.0, 0.15, 0.05, 0.0, 690.0), <, 1e-3);
	before = lrg_heap_get_height (snow, 0.0, 0.0);
	rest (snow);
	g_assert_cmpfloat_with_epsilon (lrg_heap_get_height (snow, 0.0, 0.0), before, 0.01);
	/* a snowshoe carries */
	g_assert_cmpfloat (lrg_heap_press (snow, 0.6, 0.6, 0.35, 0.12, 0.0, 700.0), <, 0.6 * deep[3]);
	/* what falls digs in the deeper the more it brings */
	{
		const gdouble light = lrg_heap_strike (sand, 0.6, -0.6, 0.05, 0.05, 0.0, 10.0);
		const gdouble heavy = lrg_heap_strike (sand, -0.6, -0.6, 0.05, 0.05, 0.0, 200.0);

		g_test_message ("10 J go %.1f mm into sand, 200 J %.1f", 1e3 * light, 1e3 * heavy);
		g_assert_cmpfloat (heavy, >, 1.5 * light);
		g_assert_cmpfloat (heavy, <, 0.3);
	}
	g_assert_cmpfloat_with_epsilon (lrg_heap_get_mass (sand, NULL), mass, 1e-6 * mass);
}

static void
test_saved (void)
{
	g_autoptr(LrgHeap)        a = heap_of ("soil", 33, 0.1, 0.05);
	g_autoptr(LrgHeap)        b = heap_of ("soil", 33, 0.1, 0.05);
	g_autoptr(LrgHeap)        other = heap_of ("soil", 32, 0.1, 0.05);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	guint                     i;

	lrg_heap_pour (a, 0.2, 0.1, 0.4, 800.0);
	lrg_heap_step (a, 0.05);
	lrg_heap_press (a, 0.2, 0.0, 0.2, 0.2, 0.0, 9000.0);
	lrg_heap_save_state (a, buffer);
	g_assert_false (lrg_heap_load_state (other, buffer, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_heap_load_state (b, buffer, &error));
	g_assert_no_error (error);
	rest (a);
	rest (b);
	for (i = 0; i < 33 * 33; i++)
		g_assert_cmpfloat_with_epsilon (lrg_heap_get_column (a, i % 33, i / 33, NULL), lrg_heap_get_column (b, i % 33, i / 33, NULL), 2e-3);
	{
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new ();

		lrg_state_buffer_write_uint32 (cut, 33);
		g_assert_false (lrg_heap_load_state (b, cut, &error));
		g_assert_nonnull (error);
	}
}

/* Under a plate that stands in a dry pit nothing slides in; when it is gone it does. */
static void
test_covered (void)
{
	g_autoptr(LrgHeap) sand = heap_of ("sand", 41, 0.05, 0.02);
	guint              columns;
	guint              rows;
	gdouble            cell;
	gdouble            under;

	lrg_heap_get_size (sand, &columns, &rows, &cell);
	g_assert_cmpuint (columns, ==, 41);
	g_assert_cmpuint (rows, ==, 41);
	g_assert_cmpfloat (cell, ==, 0.05);
	lrg_heap_cover (sand, 0.0, 0.0, 0.2, 0.2, 0.0, 0.02);
	lrg_heap_pour (sand, 0.4, 0.0, 0.1, 300.0);
	rest (sand);
	/* its toe comes as far as the plate and no further */
	under = lrg_heap_get_height (sand, 0.15, 0.0);
	g_assert_cmpfloat (under, <, 0.03);
	g_assert_cmpfloat (lrg_heap_get_height (sand, 0.4, 0.0), >, 0.2);
	lrg_heap_uncover (sand);
	rest (sand);
	g_test_message ("under the plate %.3f m, and %.3f m when it is gone", under, lrg_heap_get_height (sand, 0.15, 0.0));
	g_assert_cmpfloat (lrg_heap_get_height (sand, 0.15, 0.0), >, under + 0.02);
}

/* In a level: a crate falls into a sandpit, sinks in and lies there. */
static void
test_level (void)
{
	guint on;

	for (on = 0; on < 3; on++)
	{
		g_autoptr(LrgWorld3D)        world = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)       pit = lrg_entity3d_new_with_name ("pit");
		g_autoptr(LrgEntity3D)       crate = lrg_entity3d_new_with_name ("crate");
		g_autoptr(LrgHeapComponent)  sand = lrg_heap_component_new ("sand");
		g_autoptr(LrgHeapComponent)  again = lrg_heap_component_new ("sand");
		g_autoptr(LrgRigidBodyComponent) body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
		g_autoptr(LrgColliderComponent3D) box = lrg_collider_component3d_new_box (0.2f, 0.2f, 0.2f);
		g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new ();
		g_autoptr(LrgSaveContext)    out = lrg_save_context_new_for_save ();
		const gfloat                 above[3] = { 0.1f, 1.2f, 0.0f };
		const gfloat                 beside[3] = { 0.9f, 0.4f, 0.9f };
		gfloat                       at[3];
		LrgHeap                     *heap;
		guint                        i;

		lrg_substance_parts_set_text (lrg_substance_parts_get_default (), on == 0 ? "" : on == 1 ? "loose" : "all", NULL);
		lrg_world3d_ensure_physics (world);
		g_object_set (sand, "size-x", 3.0f, "size-z", 3.0f, "cell", 0.05f, "depth", 0.4f, "walls", TRUE, NULL);
		lrg_entity3d_add_component (pit, LRG_COMPONENT (sand));
		lrg_entity3d_add_component (pit, LRG_COMPONENT (mesh));
		lrg_world3d_add_entity (world, pit);
		g_object_set (body, "mass", 300.0f, NULL);
		lrg_entity3d_add_component (crate, LRG_COMPONENT (box));
		lrg_entity3d_add_component (crate, LRG_COMPONENT (body));
		if (on == 2)
		{
			/* with every part there is on: they do not get in each other's way */
			g_autoptr(LrgWeightComponent) weight = lrg_weight_component_new ("concrete");

			lrg_entity3d_add_component (crate, LRG_COMPONENT (weight));
		}
		lrg_entity3d_set_position (crate, above);
		lrg_world3d_add_entity (world, crate);
		for (i = 0; i < 240; i++)
		{
			lrg_world3d_step (world, 1.0f / 60.0f);
			lrg_component_late_update (LRG_COMPONENT (sand), 1.0f / 60.0f);
		}
		lrg_entity3d_get_world_position (crate, at);
		heap = lrg_heap_component_get_heap (sand);
		if (!on)
		{
			/* nothing there: it falls on */
			g_assert_null (heap);
			g_assert_cmpfloat (at[1], <, -10.0);
			g_assert_cmpfloat (lrg_heap_component_pour (sand, above, 0.2, 5.0), ==, 0.0);
			g_assert_cmpfloat (lrg_heap_component_tread (sand, above, 0.0, 0.3, 0.1, 700.0), ==, 0.0);
			continue;
		}
		g_test_message ("a crate of %.0f kg that fell half a metre lies %.3f m deep in sand", lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (body)), 0.6 - at[1]);
		g_assert_cmpfloat (at[1], <, 0.59);
		g_assert_cmpfloat (at[1], >, 0.3);
		g_assert_cmpfloat (lrg_heap_get_height (heap, 0.1, 0.0), <, 0.4);
		/* and stays */
		{
			gfloat then[3];

			for (i = 0; i < 120; i++)
				lrg_world3d_step (world, 1.0f / 60.0f);
			lrg_entity3d_get_world_position (crate, then);
			g_assert_cmpfloat_with_epsilon (then[1], at[1], 0.004);
		}
		g_assert_cmpfloat_with_epsilon (lrg_heap_component_pour (sand, beside, 0.2, 20.0), 20.0, 1e-9);
		g_assert_cmpfloat (lrg_heap_component_tread (sand, beside, 0.5, 0.3, 0.1, 4000.0), >, 0.001);
		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (sand), out, NULL));
		{
			g_autofree gchar         *text = lrg_save_context_to_string (out, NULL);
			g_autoptr(LrgSaveContext) in = lrg_save_context_new_for_load (text, NULL);
			g_autoptr(LrgEntity3D)    other = lrg_entity3d_new_with_name ("other");
			const gfloat              far[3] = { 20.0f, 0.0f, 0.0f };

			g_object_set (again, "size-x", 3.0f, "size-z", 3.0f, "cell", 0.05f, "walls", TRUE, NULL);
			g_assert_true (lrg_saveable_load (LRG_SAVEABLE (again), in, NULL));
			lrg_entity3d_set_position (other, far);
			lrg_entity3d_add_component (other, LRG_COMPONENT (again));
			lrg_world3d_add_entity (world, other);
			lrg_world3d_step (world, 1.0f / 60.0f);
			g_assert_cmpfloat_with_epsilon (lrg_heap_get_mass (lrg_heap_component_get_heap (again), NULL), lrg_heap_get_mass (heap, NULL), 0.05);
		}
	}
}

/* Numbers nobody should give; and hours of rain, feet and shovels. */
static void
test_extremes (void)
{
	static const gdouble values[] = { 0.0, -1.0, 1e-300, 1e-6, 1.0, 1e6, 1e300, HUGE_VAL, -HUGE_VAL, NAN };
	g_autoptr(GRand)     rand = g_rand_new_with_seed (5);
	g_autoptr(LrgStuff)  nothing = lrg_stuff_new ();
	guint                i;
	guint                round;

#define PICK values[g_rand_int_range (rand, 0, G_N_ELEMENTS (values))]
	for (round = 0; round < 30; round++)
	{
		g_autoptr(LrgHeap) heap = round % 2 == 0 ? heap_of ("sand", 12, 0.1, 0.0) : lrg_heap_new (nothing, (guint) g_rand_int_range (rand, 0, 20), 9, PICK);
		gdouble            lost;

		lrg_heap_fill (heap, PICK);
		for (i = 0; i < 40; i++)
		{
			lrg_heap_pour (heap, PICK, PICK, PICK, PICK);
			lrg_heap_press (heap, PICK, PICK, PICK, PICK, PICK, PICK);
			lrg_heap_strike (heap, PICK, PICK, PICK, PICK, PICK, PICK);
			lrg_heap_set_state (heap, PICK, PICK);
			lrg_heap_set_scales (heap, PICK, PICK);
			lrg_heap_set_gravity (heap, i % 5 == 0 ? 9.81 : PICK);
			lrg_heap_step (heap, PICK);
			g_assert_true (isfinite (lrg_heap_get_mass (heap, &lost)));
			g_assert_cmpfloat (lrg_heap_get_mass (heap, NULL), >=, 0.0);
			g_assert_true (isfinite (lost));
			g_assert_true (isfinite (lrg_heap_get_height (heap, PICK, PICK)));
			g_assert_true (isfinite (lrg_heap_get_bearing (heap, PICK, PICK, PICK)));
		}
	}
#undef PICK
	{
		g_autoptr(LrgHeap) yard = heap_of ("soil", 40, 0.1, 0.1);
		gdouble            brought = 0.0;
		gdouble            lost;

		for (i = 0; i < 20000; i++)
		{
			const gdouble x = g_rand_double_range (rand, -2.0, 2.0);
			const gdouble z = g_rand_double_range (rand, -2.0, 2.0);

			if (i % 7 == 0)
				lrg_heap_set_state (yard, 293.15, g_rand_double_range (rand, 0.0, 0.4));
			brought += lrg_heap_pour (yard, x, z, 0.3, g_rand_double_range (rand, -40.0, 50.0));
			lrg_heap_press (yard, z, x, 0.15, 0.06, x, g_rand_double_range (rand, 0.0, 4000.0));
			lrg_heap_step (yard, 0.5);
		}
		g_assert_cmpfloat_with_epsilon (lrg_heap_get_mass (yard, &lost) + lost, brought, 1e-6 * (brought + lost));
	}
}

/* no heap is as high or as heavy as that, whatever a file says */
static void
test_odd_state (void)
{
	static const gfloat odd[][3] = { { 1600.0f, 1e20f, 0.0f }, { 1e30f, 1.0f, 0.0f }, { 1600.0f, 2e4f, 0.0f } };
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (odd); i++)
	{
		g_autoptr(LrgHeap)        heap = heap_of ("sand", 4, 0.1, 0.0);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(GError)         error = NULL;
		guint                     k;

		lrg_state_buffer_write_uint32 (buffer, 4);
		lrg_state_buffer_write_uint32 (buffer, 4);
		lrg_state_buffer_write_double (buffer, 0.0);
		for (k = 0; k < 16; k++)
		{
			lrg_state_buffer_write_float (buffer, odd[i][0]);
			lrg_state_buffer_write_float (buffer, odd[i][1]);
			lrg_state_buffer_write_float (buffer, odd[i][2]);
		}
		lrg_state_buffer_rewind (buffer);
		g_assert_false (lrg_heap_load_state (heap, buffer, &error));
		g_assert_error (error, LRG_FASTENING_ERROR, LRG_FASTENING_ERROR_INVALID);
		g_assert_cmpfloat (lrg_heap_get_mass (heap, NULL), ==, 0.0);
	}
}

/* Saved before the level had made it, it is as deep as at first when that is loaded,
 * whatever sank into it or was poured on it since. */
static void
test_anew (void)
{
	g_autoptr(LrgWorld3D)             world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)            pit = lrg_entity3d_new_with_name ("pit");
	g_autoptr(LrgEntity3D)            crate = lrg_entity3d_new_with_name ("crate");
	g_autoptr(LrgHeapComponent)       sand = lrg_heap_component_new ("sand");
	g_autoptr(LrgRigidBodyComponent)  body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);
	g_autoptr(LrgColliderComponent3D) box = lrg_collider_component3d_new_box (0.2f, 0.2f, 0.2f);
	g_autoptr(LrgSaveContext)         out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext)         in = NULL;
	g_autofree gchar                 *said = NULL;
	const gfloat                      above[3] = { 0.0f, 0.62f, 0.0f };
	gdouble                           first;
	guint                             i;

	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "loose", NULL);
	lrg_world3d_ensure_physics (world);
	g_object_set (sand, "size-x", 2.0f, "size-z", 2.0f, "cell", 0.05f, "depth", 0.4f, "walls", TRUE, NULL);
	g_object_set (body, "mass", 5000.0f, NULL);
	lrg_entity3d_add_component (pit, LRG_COMPONENT (sand));
	lrg_world3d_add_entity (world, pit);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (sand), out, NULL));
	said = lrg_save_context_to_string (out, NULL);
	in = lrg_save_context_new_for_load (said, NULL);
	lrg_world3d_step (world, 1.0f / 60.0f);
	first = lrg_heap_get_mass (lrg_heap_component_get_heap (sand), NULL);
	lrg_entity3d_add_component (crate, LRG_COMPONENT (box));
	lrg_entity3d_add_component (crate, LRG_COMPONENT (body));
	lrg_entity3d_set_position (crate, above);
	lrg_world3d_add_entity (world, crate);
	for (i = 0; i < 180; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpfloat (lrg_heap_get_height (lrg_heap_component_get_heap (sand), 0.0, 0.0), <, 0.399);
	g_assert_cmpfloat_with_epsilon (lrg_heap_pour (lrg_heap_component_get_heap (sand), 0.8, 0.8, 0.1, 50.0), 50.0, 1e-9);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (sand), in, NULL));
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_nonnull (lrg_heap_component_get_heap (sand));
	g_assert_cmpfloat_with_epsilon (lrg_heap_get_mass (lrg_heap_component_get_heap (sand), NULL), first, 1e-6 * first);
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/substance/heap/cone", test_cone);
	g_test_add_func ("/substance/heap/cut", test_cut);
	g_test_add_func ("/substance/heap/foot", test_foot);
	g_test_add_func ("/substance/heap/saved", test_saved);
	g_test_add_func ("/substance/heap/level", test_level);
	g_test_add_func ("/substance/heap/odd-state", test_odd_state);
	g_test_add_func ("/substance/heap/anew", test_anew);
	g_test_add_func ("/substance/heap/covered", test_covered);
	g_test_add_func ("/substance/heap/extremes", test_extremes);
	return g_test_run ();
}
