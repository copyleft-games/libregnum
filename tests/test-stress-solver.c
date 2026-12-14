/* test-stress-solver.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStressSolver against closed-form statics: a cantilever's shear and
 * bending moment at every bond (a statically determinate structure, so
 * the converged impulses must equal the textbook values), the tip load
 * at which it breaks, a slab that falls when its pillar goes, progressive
 * failure, determinism, state round trips and argument checks.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define G_ACC (9.81)

/* cantilever:
 * @n nodes of @mass kg spaced @h m along +X, node 0 anchored, bonds of
 * @area between neighbours with the given strengths. */
static LrgStressSolver *
cantilever (guint   n,
            gdouble h,
            gdouble mass,
            gdouble area,
            gdouble strength)
{
	LrgStressSolver *s = lrg_stress_solver_new ();
	guint            i;

	for (i = 0; i < n; i++)
	{
		gdouble p[3] = { i * h, 0.0, 0.0 };

		g_assert_cmpuint (lrg_stress_solver_add_node (s, p, mass, mass * h * h / 6.0, i == 0), ==, i);
	}
	for (i = 1; i < n; i++)
	{
		gdouble c[3] = { (i - 0.5) * h, 0.0, 0.0 };
		gdouble nrm[3] = { 1.0, 0.0, 0.0 };

		g_assert_cmpuint (lrg_stress_solver_add_bond (s, i - 1, i, c, nrm, area, strength, strength, strength), ==, i - 1);
	}
	return s;
}

/* The converged bond forces equal the shear (weight beyond the bond)
 * and the moment (sum of m g x beyond the bond) within 2 %. */
static void
test_cantilever_statics (void)
{
	g_autoptr(LrgStressSolver) s = cantilever (6, 1.0, 10.0, 0.01, 1.0e12);
	guint                      i;
	guint                      k;

	g_object_set (s, "iterations", 4000, NULL);
	lrg_stress_solver_solve (s);
	for (i = 0; i < 5; i++)
	{
		gdouble f[3];
		gdouble m[3];
		gdouble shear = 0.0;
		gdouble moment = 0.0;

		for (k = i + 1; k < 6; k++)
		{
			shear += 10.0 * G_ACC;
			moment += 10.0 * G_ACC * (k - (i + 0.5));
		}
		g_assert_true (lrg_stress_solver_get_bond_force (s, i, f, m));
		/* the outer node is pushed up through the bond, and turned
		 * counter-clockwise (+Z) */
		g_assert_cmpfloat (fabs (f[1] - shear), <=, 0.02 * shear);
		g_assert_cmpfloat (fabs (m[2] - moment), <=, 0.02 * moment);
		g_assert_cmpfloat (fabs (f[0]) + fabs (f[2]), <, 0.02 * shear);
	}
}

/* The kern: a block on a face of area A (side 1 m) whose weight W acts
 * at an offset e from the face's middle sees axial compression W / A and
 * bending 6 W e / A^1.5. The stretched fibre is in tension only once
 * the resultant leaves the middle sixth: tension = W (6 e - 1), the
 * squeezed fibre W (6 e + 1). */
static void
test_kern (void)
{
	const gdouble offsets[2] = { 0.1, 0.3 };
	guint         i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgStressSolver) s = lrg_stress_solver_new ();
		const gdouble              e = offsets[i];
		const gdouble              base[3] = { 0.0, -0.5, 0.0 };
		gdouble                    top[3] = { e, 0.5, 0.0 };
		const gdouble              c[3] = { 0.0, 0.0, 0.0 };
		const gdouble              n[3] = { 0.0, 1.0, 0.0 };
		const gdouble              w = 100.0 * G_ACC;
		gdouble                    tension;
		gdouble                    compression;
		gdouble                    shear;

		lrg_stress_solver_add_node (s, base, 100.0, 10.0, TRUE);
		lrg_stress_solver_add_node (s, top, 100.0, 10.0, FALSE);
		lrg_stress_solver_add_bond (s, 0, 1, c, n, 1.0, 1.0e9, 1.0e9, 1.0e9);
		g_object_set (s, "iterations", 400, NULL);
		lrg_stress_solver_solve (s);
		g_assert_true (lrg_stress_solver_get_bond_stress (s, 0, &tension, &compression, &shear));
		g_assert_cmpfloat (fabs (compression - w * (6.0 * e + 1.0)), <=, 0.02 * w);
		g_assert_cmpfloat (fabs (tension - MAX (0.0, w * (6.0 * e - 1.0))), <=, 0.02 * w);
	}
}

/* More sweeps never move the root bond further from the answer. */
static void
test_convergence (void)
{
	gdouble prev = G_MAXDOUBLE;
	guint   it;

	for (it = 16; it <= 4096; it *= 4)
	{
		g_autoptr(LrgStressSolver) s = cantilever (8, 0.5, 5.0, 0.01, 1.0e12);
		gdouble                    f[3];
		gdouble                    err;

		g_object_set (s, "iterations", it, NULL);
		lrg_stress_solver_solve (s);
		lrg_stress_solver_get_bond_force (s, 0, f, NULL);
		err = fabs (f[1] - 7.0 * 5.0 * G_ACC);
		g_assert_cmpfloat (err, <=, prev + 1e-9);
		prev = err;
	}
	g_assert_cmpfloat (prev, <, 0.01 * 7.0 * 5.0 * G_ACC);
}

/* Warm starting: repeated solves of few sweeps reach what one long solve
 * reaches. */
static void
test_warm_start (void)
{
	g_autoptr(LrgStressSolver) s = cantilever (6, 1.0, 10.0, 0.01, 1.0e12);
	gdouble                    f[3];
	guint                      i;

	g_object_set (s, "iterations", 64, NULL);
	for (i = 0; i < 100; i++)
		lrg_stress_solver_solve (s);
	lrg_stress_solver_get_bond_force (s, 0, f, NULL);
	g_assert_cmpfloat (fabs (f[1] - 5.0 * 10.0 * G_ACC), <=, 0.01 * 5.0 * 10.0 * G_ACC);
}

/* The tip load that breaks a two-node cantilever: the root bond's
 * bending stress 6 M / A^1.5 (plus the shear on the shear side) reaches
 * the strength. Below it holds, above it breaks (2 %). */
static void
test_cantilever_break_load (void)
{
	const gdouble area = 0.04;
	const gdouble h = 1.0;
	const gdouble strength = 1.0e6;
	gdouble       lever = h * 0.5;
	gdouble       critical;
	gint          side;

	/* tension = 6 P lever / A^1.5 with gravity off */
	critical = strength * area * sqrt (area) / (6.0 * lever);
	for (side = -1; side <= 1; side += 2)
	{
		g_autoptr(LrgStressSolver) s = cantilever (2, h, 1.0, area, strength);
		const gdouble              zero[3] = { 0.0, 0.0, 0.0 };
		gdouble                    f[3] = { 0.0, 0.0, 0.0 };
		guint                      broke;

		/* tension and shear strengths: shear (P / A) stays far below */
		lrg_stress_solver_set_gravity (s, zero);
		g_object_set (s, "iterations", 2000, NULL);
		f[1] = -critical * (side < 0 ? 0.98 : 1.02);
		lrg_stress_solver_set_node_force (s, 1, f);
		lrg_stress_solver_solve (s);
		broke = lrg_stress_solver_break_overloaded (s, NULL);
		g_assert_cmpuint (broke, ==, side < 0 ? 0u : 1u);
		g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (s), ==, side < 0 ? 1u : 0u);
	}
}

/* A slab on two pillars: removing a pillar leaves the slab supported by
 * the other; removing both lets it fall. */
static void
test_pillars (void)
{
	g_autoptr(LrgStressSolver) s = lrg_stress_solver_new ();
	const gdouble              up[3] = { 0.0, 1.0, 0.0 };
	const gdouble              side[3] = { 1.0, 0.0, 0.0 };
	guint                      pillar[2];
	guint                      slab[3];
	guint                      i;

	for (i = 0; i < 2; i++)
	{
		gdouble p[3] = { i * 4.0, 1.0, 0.0 };

		pillar[i] = lrg_stress_solver_add_node (s, p, 100.0, 50.0, TRUE);
	}
	for (i = 0; i < 3; i++)
	{
		gdouble p[3] = { i * 2.0, 2.5, 0.0 };

		slab[i] = lrg_stress_solver_add_node (s, p, 200.0, 100.0, FALSE);
	}
	for (i = 0; i < 2; i++)
	{
		gdouble c[3] = { i * 4.0, 2.0, 0.0 };
		gdouble c2[3] = { i * 2.0 + 1.0, 2.5, 0.0 };

		lrg_stress_solver_add_bond (s, pillar[i], slab[2 * i], c, up, 0.25, 1e9, 1e9, 1e9);
		lrg_stress_solver_add_bond (s, slab[i], slab[i + 1], c2, side, 0.25, 1e9, 1e9, 1e9);
	}
	g_assert_cmpuint (lrg_stress_solver_update_islands (s), ==, 1);
	g_assert_true (lrg_stress_solver_is_island_supported (s, lrg_stress_solver_get_island (s, slab[1])));

	lrg_stress_solver_remove_node (s, pillar[0]);
	g_assert_true (lrg_stress_solver_is_node_removed (s, pillar[0]));
	g_assert_cmpuint (lrg_stress_solver_get_island (s, pillar[0]), ==, LRG_STRESS_SOLVER_NONE);
	lrg_stress_solver_update_islands (s);
	g_assert_true (lrg_stress_solver_is_island_supported (s, lrg_stress_solver_get_island (s, slab[0])));

	lrg_stress_solver_remove_node (s, pillar[1]);
	g_assert_cmpuint (lrg_stress_solver_update_islands (s), ==, 1);
	g_assert_false (lrg_stress_solver_is_island_supported (s, lrg_stress_solver_get_island (s, slab[0])));
	g_assert_false (lrg_stress_solver_is_island_supported (s, 99));

	/* reset: whole again, and every node and bond back where it was */
	{
		const gdouble moved[3] = { 9.0, 9.0, 9.0 };
		const gdouble down[3] = { 0.0, -1.0, 0.0 };

		lrg_stress_solver_set_node_position (s, slab[1], moved);
		lrg_stress_solver_set_bond_frame (s, 0, moved, down);
	}
	lrg_stress_solver_reset (s);
	{
		gdouble p[3];
		gdouble c[3];
		gdouble n[3];

		lrg_stress_solver_get_node_position (s, slab[1], p);
		g_assert_cmpfloat (p[0], ==, 2.0);
		g_assert_cmpfloat (p[1], ==, 2.5);
		lrg_stress_solver_get_bond_frame (s, 0, c, n, NULL);
		g_assert_cmpfloat (c[1], ==, 2.0);
		g_assert_cmpfloat (n[1], ==, 1.0);
	}
	g_assert_false (lrg_stress_solver_is_node_removed (s, pillar[0]));
	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (s), ==, 4);
	g_assert_true (lrg_stress_solver_is_island_supported (s, lrg_stress_solver_get_island (s, slab[2])));
}

/* With a break limit a long overloaded cantilever fails one bond per
 * solve, the most loaded first (its root), then the next. */
static void
test_progressive (void)
{
	g_autoptr(LrgStressSolver) s = cantilever (10, 0.5, 50.0, 0.01, 2.0e5);
	g_autoptr(GArray)          broken = g_array_new (FALSE, FALSE, sizeof (guint));
	guint                      i;
	gdouble                    max_load = 0.0;
	guint                      most = 0;

	g_object_set (s, "iterations", 2000, "max-breaks", 1u, NULL);
	lrg_stress_solver_solve (s);
	for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
	{
		if (lrg_stress_solver_get_bond_load (s, i) > max_load)
		{
			max_load = lrg_stress_solver_get_bond_load (s, i);
			most = i;
		}
	}
	g_assert_cmpfloat (max_load, >, 1.0);
	g_assert_cmpuint (most, ==, 0);
	g_assert_cmpuint (lrg_stress_solver_break_overloaded (s, broken), ==, 1);
	g_assert_cmpuint (g_array_index (broken, guint, 0), ==, 0);
	g_assert_true (lrg_stress_solver_is_bond_broken (s, 0));
	g_assert_cmpfloat (lrg_stress_solver_get_bond_load (s, 0), ==, 0.0);
	/* everything beyond the root is loose now */
	lrg_stress_solver_update_islands (s);
	g_assert_false (lrg_stress_solver_is_island_supported (s, lrg_stress_solver_get_island (s, 1)));
}

/* Two solvers fed the same input agree to the last bit, and a saved
 * state restores the exact next solve. */
static void
test_determinism_and_state (void)
{
	g_autoptr(LrgStressSolver) a = cantilever (12, 0.4, 7.0, 0.02, 1.0e5);
	g_autoptr(LrgStressSolver) b = cantilever (12, 0.4, 7.0, 0.02, 1.0e5);
	g_autoptr(LrgStateBuffer)  buf = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)  back = NULL;
	gdouble                    fa[3];
	gdouble                    fb[3];
	gdouble                    push[3] = { 0.0, -300.0, 50.0 };
	guint                      i;

	for (i = 0; i < 5; i++)
	{
		lrg_stress_solver_solve (a);
		lrg_stress_solver_solve (b);
	}
	for (i = 0; i < lrg_stress_solver_get_bond_count (a); i++)
	{
		lrg_stress_solver_get_bond_force (a, i, fa, NULL);
		lrg_stress_solver_get_bond_force (b, i, fb, NULL);
		g_assert_cmpmem (fa, sizeof (fa), fb, sizeof (fb));
	}

	/* save, change, load: the next solve is the one we would have had */
	lrg_stress_solver_set_node_force (a, 7, push);
	lrg_stress_solver_save_state (a, buf);
	lrg_stress_solver_solve (a);
	lrg_stress_solver_get_bond_force (a, 3, fa, NULL);
	lrg_stress_solver_break_bond (b, 2);
	lrg_stress_solver_remove_node (b, 9);
	back = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), lrg_state_buffer_get_size (buf));
	g_assert_true (lrg_stress_solver_load_state (b, back, NULL));
	g_assert_false (lrg_stress_solver_is_bond_broken (b, 2));
	g_assert_false (lrg_stress_solver_is_node_removed (b, 9));
	lrg_stress_solver_solve (b);
	lrg_stress_solver_get_bond_force (b, 3, fb, NULL);
	g_assert_cmpmem (fa, sizeof (fa), fb, sizeof (fb));
	lrg_stress_solver_clear_forces (a);
}

/* A state of another graph, or a cut-off one, fails and changes
 * nothing. */
static void
test_bad_state (void)
{
	g_autoptr(LrgStressSolver) a = cantilever (4, 1.0, 1.0, 0.01, 1e6);
	g_autoptr(LrgStressSolver) b = cantilever (5, 1.0, 1.0, 0.01, 1e6);
	g_autoptr(LrgStateBuffer)  buf = lrg_state_buffer_new ();
	gsize                      size;
	gsize                      cut;

	lrg_stress_solver_break_bond (a, 1);
	lrg_stress_solver_save_state (a, buf);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL),
		                                                               lrg_state_buffer_get_size (buf));
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_stress_solver_load_state (b, in, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (b), ==, 4);
	}
	size = lrg_state_buffer_get_size (buf);
	for (cut = 0; cut < size; cut += 7)
	{
		g_autoptr(LrgStressSolver) c = cantilever (4, 1.0, 1.0, 0.01, 1e6);
		g_autoptr(LrgStateBuffer)  in = lrg_state_buffer_new_from_data (lrg_state_buffer_get_data (buf, NULL), cut);
		g_autoptr(GError)          error = NULL;

		g_assert_false (lrg_stress_solver_load_state (c, in, &error));
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_CORRUPT);
		g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (c), ==, 3);
	}
}

/* Invalid nodes and bonds are refused; accessors on bad indices are
 * safe. */
static void
test_arguments (void)
{
	g_autoptr(LrgStressSolver) s = lrg_stress_solver_new ();
	const gdouble              p[3] = { 0.0, 0.0, 0.0 };
	const gdouble              q[3] = { 1.0, 0.0, 0.0 };
	const gdouble              bad[3] = { NAN, 0.0, 0.0 };
	const gdouble              zero[3] = { 0.0, 0.0, 0.0 };
	gdouble                    g[3];
	gdouble                    out[3];
	gdouble                    area;
	guint                      a;
	guint                      b;

	g_assert_cmpuint (lrg_stress_solver_add_node (s, bad, 1.0, 1.0, FALSE), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpuint (lrg_stress_solver_add_node (s, p, 0.0, 1.0, FALSE), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpuint (lrg_stress_solver_add_node (s, p, 1.0, -1.0, FALSE), ==, LRG_STRESS_SOLVER_NONE);
	a = lrg_stress_solver_add_node (s, p, 1.0, 1.0, TRUE);
	b = lrg_stress_solver_add_node (s, q, 1.0, 1.0, FALSE);
	g_assert_cmpuint (lrg_stress_solver_get_node_count (s), ==, 2);
	g_assert_true (lrg_stress_solver_is_node_anchored (s, a));
	g_assert_false (lrg_stress_solver_is_node_anchored (s, 7));
	g_assert_cmpuint (lrg_stress_solver_add_bond (s, a, a, p, q, 1.0, 1, 1, 1), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpuint (lrg_stress_solver_add_bond (s, a, 9, p, q, 1.0, 1, 1, 1), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpuint (lrg_stress_solver_add_bond (s, a, b, p, q, 0.0, 1, 1, 1), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_cmpuint (lrg_stress_solver_add_bond (s, a, b, p, q, 1.0, 0, 1, 1), ==, LRG_STRESS_SOLVER_NONE);
	/* a zero normal uses the direction between the nodes */
	g_assert_cmpuint (lrg_stress_solver_add_bond (s, a, b, p, zero, 1.0, 1, 1, 1), ==, 0);
	g_assert_true (lrg_stress_solver_get_bond_frame (s, 0, out, g, &area));
	g_assert_cmpfloat (g[0], ==, 1.0);
	g_assert_cmpfloat (area, ==, 1.0);
	g_assert_false (lrg_stress_solver_get_bond_frame (s, 5, NULL, NULL, NULL));
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), ==, 1);
	g_assert_true (lrg_stress_solver_get_bond_nodes (s, 0, &a, &b));
	g_assert_false (lrg_stress_solver_get_bond_nodes (s, 3, NULL, NULL));
	g_assert_true (lrg_stress_solver_is_bond_broken (s, 3));
	g_assert_false (lrg_stress_solver_get_bond_force (s, 3, NULL, NULL));
	g_assert_false (lrg_stress_solver_get_bond_stress (s, 3, NULL, NULL, NULL));
	g_assert_true (lrg_stress_solver_get_bond_stress (s, 0, out, out + 1, out + 2));
	g_assert_cmpfloat (lrg_stress_solver_get_bond_load (s, 9), ==, 0.0);
	g_assert_false (lrg_stress_solver_get_node_position (s, 9, out));
	g_assert_true (lrg_stress_solver_is_node_removed (s, 9));

	/* moving nodes and bonds */
	lrg_stress_solver_set_node_position (s, b, p);
	g_assert_true (lrg_stress_solver_get_node_position (s, b, out));
	g_assert_cmpfloat (out[0], ==, 0.0);
	lrg_stress_solver_set_bond_frame (s, 0, q, q);
	lrg_stress_solver_get_bond_frame (s, 0, out, NULL, NULL);
	g_assert_cmpfloat (out[0], ==, 1.0);
	lrg_stress_solver_set_node_anchored (s, b, TRUE);
	g_assert_true (lrg_stress_solver_is_node_anchored (s, b));

	lrg_stress_solver_get_gravity (s, g);
	g_assert_cmpfloat (g[1], ==, -9.81);
	lrg_stress_solver_set_gravity (s, bad);
	lrg_stress_solver_get_gravity (s, g);
	g_assert_cmpfloat (g[1], ==, -9.81);

	lrg_stress_solver_clear (s);
	g_assert_cmpuint (lrg_stress_solver_get_node_count (s), ==, 0);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), ==, 0);
	lrg_stress_solver_solve (s);
	g_assert_cmpuint (lrg_stress_solver_update_islands (s), ==, 0);
}

/* A bigger graph (a 20 x 20 grid wall, 760 bonds) solves fast. */
static void
test_perf (void)
{
	g_autoptr(LrgStressSolver) s = lrg_stress_solver_new ();
	const gdouble              ex[3] = { 1.0, 0.0, 0.0 };
	const gdouble              ey[3] = { 0.0, 1.0, 0.0 };
	gint64                     t0;
	gint64                     t1;
	guint                      x;
	guint                      y;

	for (y = 0; y < 20; y++)
		for (x = 0; x < 20; x++)
		{
			gdouble p[3] = { x * 0.5, y * 0.5, 0.0 };

			lrg_stress_solver_add_node (s, p, 100.0, 5.0, y == 0);
		}
	for (y = 0; y < 20; y++)
		for (x = 0; x < 20; x++)
		{
			gdouble c[3];

			if (x + 1 < 20)
			{
				c[0] = x * 0.5 + 0.25; c[1] = y * 0.5; c[2] = 0.0;
				lrg_stress_solver_add_bond (s, y * 20 + x, y * 20 + x + 1, c, ex, 0.1, 1e6, 1e7, 1e6);
			}
			if (y + 1 < 20)
			{
				c[0] = x * 0.5; c[1] = y * 0.5 + 0.25; c[2] = 0.0;
				lrg_stress_solver_add_bond (s, y * 20 + x, (y + 1) * 20 + x, c, ey, 0.1, 1e6, 1e7, 1e6);
			}
		}
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (s), ==, 760);
	t0 = g_get_monotonic_time ();
	lrg_stress_solver_solve (s);
	t1 = g_get_monotonic_time ();
	g_test_message ("760 bonds x 32 sweeps: %.3f ms", (t1 - t0) / 1000.0);
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpint (t1 - t0, <, 50000);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/stress-solver/cantilever-statics", test_cantilever_statics);
	g_test_add_func ("/stress-solver/kern", test_kern);
	g_test_add_func ("/stress-solver/convergence", test_convergence);
	g_test_add_func ("/stress-solver/warm-start", test_warm_start);
	g_test_add_func ("/stress-solver/cantilever-break-load", test_cantilever_break_load);
	g_test_add_func ("/stress-solver/pillars", test_pillars);
	g_test_add_func ("/stress-solver/progressive", test_progressive);
	g_test_add_func ("/stress-solver/determinism-and-state", test_determinism_and_state);
	g_test_add_func ("/stress-solver/bad-state", test_bad_state);
	g_test_add_func ("/stress-solver/arguments", test_arguments);
	g_test_add_func ("/stress-solver/perf", test_perf);
	return g_test_run ();
}
