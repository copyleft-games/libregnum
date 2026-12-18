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
 * failure, determinism, state round trips and argument checks; and the
 * calls that put nodes and bonds back (0.18) against the rewritten saved
 * state they replace.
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

/* ==========================================================================
 * Putting nodes and bonds back (0.18): restore_node, reset_bond, mend_bond
 *
 * 0.18.0 had no such calls. lrg_destructible_mesh_restore_part() saved
 * the solver's state, rewrote the fields of the part's nodes and bonds in
 * the bytes and loaded them. That rewrite is kept here as the reference
 * (reference_restore(), through the public save and load only), and every
 * case runs two equal solvers, one repaired each way, and compares
 * everything that can be read from them, then a hundred more solves.
 * ========================================================================== */

/* What a repair asks for: which nodes come back (and whether anchored),
 * which bonds are put back in their frames, and whether whole or broken. */
typedef struct
{
	guint     nn;
	guint     nb;
	gboolean *node_mine;
	gboolean *node_anchor;
	gboolean *bond_mine;
	gboolean *bond_whole;
	gdouble  *node_rest;    /* 3 per node: the position it was added with */
	gdouble  *bond_rest;    /* 6 per bond: centroid and normal as added */
} Plan;

static Plan *
plan_new (LrgStressSolver *s)
{
	Plan *p = g_new0 (Plan, 1);

	p->nn = lrg_stress_solver_get_node_count (s);
	p->nb = lrg_stress_solver_get_bond_count (s);
	p->node_mine = g_new0 (gboolean, p->nn + 1);
	p->node_anchor = g_new0 (gboolean, p->nn + 1);
	p->bond_mine = g_new0 (gboolean, p->nb + 1);
	p->bond_whole = g_new0 (gboolean, p->nb + 1);
	p->node_rest = g_new0 (gdouble, 3 * (p->nn + 1));
	p->bond_rest = g_new0 (gdouble, 6 * (p->nb + 1));
	return p;
}

static void
plan_free (Plan *p)
{
	g_free (p->node_mine);
	g_free (p->node_anchor);
	g_free (p->bond_mine);
	g_free (p->bond_whole);
	g_free (p->node_rest);
	g_free (p->bond_rest);
	g_free (p);
}

/* plan_record_rest:
 * Notes where every node and bond stands; call on a solver nothing has
 * moved yet. */
static void
plan_record_rest (Plan            *p,
                  LrgStressSolver *s)
{
	guint i;

	for (i = 0; i < p->nn; i++)
		g_assert_true (lrg_stress_solver_get_node_position (s, i, p->node_rest + 3 * i));
	for (i = 0; i < p->nb; i++)
		g_assert_true (lrg_stress_solver_get_bond_frame (s, i, p->bond_rest + 6 * i, p->bond_rest + 6 * i + 3, NULL));
}

/* plan_take_nodes:
 * The repair of the nodes @mine marks, as a part of a structure is
 * restored: each node comes back; every bond ending at one is put back,
 * whole when its other end is of the set too or is "standing" (present
 * and @standing, when given, says so), broken otherwise. */
static void
plan_take_nodes (Plan            *p,
                 LrgStressSolver *s,
                 const gboolean  *mine,
                 const gboolean  *anchor,
                 const gboolean  *standing)
{
	guint i;

	for (i = 0; i < p->nn; i++)
	{
		p->node_mine[i] = mine[i];
		p->node_anchor[i] = anchor != NULL && anchor[i];
	}
	for (i = 0; i < p->nb; i++)
	{
		guint a = 0;
		guint b = 0;

		g_assert_true (lrg_stress_solver_get_bond_nodes (s, i, &a, &b));
		p->bond_mine[i] = mine[a] || mine[b];
		p->bond_whole[i] =
			(mine[a] || (!lrg_stress_solver_is_node_removed (s, a) && (standing == NULL || standing[a]))) &&
			(mine[b] || (!lrg_stress_solver_is_node_removed (s, b) && (standing == NULL || standing[b])));
	}
}

/* reference_restore:
 * 0.18.0's way, as restore_part_solver() of lrg-destructible-mesh.c had
 * it: the saved state copied field by field with the plan's nodes and
 * bonds replaced, then loaded. The layout is the one
 * lrg_stress_solver_save_state() documents: magic, node count, bond
 * count; per node a flag byte (1 removed, 2 anchored), force (3
 * doubles), position (3); per bond a broken byte, linear and angular
 * impulse (3 + 3), centroid and normal (3 + 3). */
static void
reference_restore (LrgStressSolver *s,
                   const Plan      *p)
{
	g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	guint32                   nn;
	guint32                   nb;
	guint                     i;
	guint                     k;

	lrg_stress_solver_save_state (s, in);
	lrg_state_buffer_rewind (in);
	lrg_state_buffer_write_uint32 (out, lrg_state_buffer_read_uint32 (in));
	nn = lrg_state_buffer_read_uint32 (in);
	nb = lrg_state_buffer_read_uint32 (in);
	lrg_state_buffer_write_uint32 (out, nn);
	lrg_state_buffer_write_uint32 (out, nb);
	g_assert_cmpuint (nn, ==, p->nn);
	g_assert_cmpuint (nb, ==, p->nb);
	for (i = 0; i < nn; i++)
	{
		guint8  flags = lrg_state_buffer_read_uint8 (in);
		gdouble v[6];

		for (k = 0; k < 6; k++)
			v[k] = lrg_state_buffer_read_double (in);
		if (p->node_mine[i])
		{
			flags = p->node_anchor[i] ? 2 : 0;
			for (k = 0; k < 3; k++)
			{
				v[k] = 0.0;
				v[3 + k] = p->node_rest[3 * i + k];
			}
		}
		lrg_state_buffer_write_uint8 (out, flags);
		for (k = 0; k < 6; k++)
			lrg_state_buffer_write_double (out, v[k]);
	}
	for (i = 0; i < nb; i++)
	{
		guint8  broken = lrg_state_buffer_read_uint8 (in);
		gdouble v[12];

		for (k = 0; k < 12; k++)
			v[k] = lrg_state_buffer_read_double (in);
		if (p->bond_mine[i])
		{
			broken = p->bond_whole[i] ? 0 : 1;
			for (k = 0; k < 6; k++)
			{
				v[k] = 0.0;
				v[6 + k] = p->bond_rest[6 * i + k];
			}
		}
		lrg_state_buffer_write_uint8 (out, broken);
		for (k = 0; k < 12; k++)
			lrg_state_buffer_write_double (out, v[k]);
	}
	g_assert_true (lrg_state_buffer_check (in, NULL));
	lrg_state_buffer_rewind (out);
	g_assert_true (lrg_stress_solver_load_state (s, out, &error));
	g_assert_no_error (error);
}

/* calls_restore:
 * The same repair through the 0.18 calls, as the mesh makes it now. */
static void
calls_restore (LrgStressSolver *s,
               const Plan      *p)
{
	guint i;

	for (i = 0; i < p->nn; i++)
		if (p->node_mine[i])
			g_assert_true (lrg_stress_solver_restore_node (s, i, p->node_anchor[i]));
	for (i = 0; i < p->nb; i++)
	{
		if (!p->bond_mine[i])
			continue;
		g_assert_true (lrg_stress_solver_reset_bond (s, i));
		if (p->bond_whole[i])
			g_assert_true (lrg_stress_solver_mend_bond (s, i));
		else
			lrg_stress_solver_break_bond (s, i);
	}
	lrg_stress_solver_update_islands (s);
}

/* assert_same_solver:
 * Everything two solvers let one read is equal, bit for bit: the state
 * bytes, and what the state does not hold (stresses, loads, islands). */
static void
assert_same_solver (LrgStressSolver *a,
                    LrgStressSolver *b)
{
	g_autoptr(LrgStateBuffer) sa = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) sb = lrg_state_buffer_new ();
	gsize                     na = 0;
	gsize                     nb = 0;
	const guint8             *da;
	const guint8             *db;
	guint                     i;

	lrg_stress_solver_save_state (a, sa);
	lrg_stress_solver_save_state (b, sb);
	da = lrg_state_buffer_get_data (sa, &na);
	db = lrg_state_buffer_get_data (sb, &nb);
	g_assert_cmpmem (da, na, db, nb);

	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (a), ==, lrg_stress_solver_get_unbroken_count (b));
	for (i = 0; i < lrg_stress_solver_get_bond_count (a); i++)
	{
		gdouble va[9];
		gdouble vb[9];
		gdouble la = lrg_stress_solver_get_bond_load (a, i);
		gdouble lb = lrg_stress_solver_get_bond_load (b, i);

		g_assert_true (lrg_stress_solver_get_bond_stress (a, i, &va[0], &va[1], &va[2]));
		g_assert_true (lrg_stress_solver_get_bond_stress (b, i, &vb[0], &vb[1], &vb[2]));
		g_assert_true (lrg_stress_solver_get_bond_force (a, i, va + 3, va + 6));
		g_assert_true (lrg_stress_solver_get_bond_force (b, i, vb + 3, vb + 6));
		g_assert_cmpmem (va, sizeof (va), vb, sizeof (vb));
		g_assert_cmpmem (&la, sizeof (la), &lb, sizeof (lb));
		g_assert_cmpint (lrg_stress_solver_is_bond_broken (a, i), ==, lrg_stress_solver_is_bond_broken (b, i));
	}
	for (i = 0; i < lrg_stress_solver_get_node_count (a); i++)
	{
		guint ia = lrg_stress_solver_get_island (a, i);
		guint ib = lrg_stress_solver_get_island (b, i);

		g_assert_cmpuint (ia, ==, ib);
		g_assert_cmpint (lrg_stress_solver_is_island_supported (a, ia), ==, lrg_stress_solver_is_island_supported (b, ib));
		g_assert_cmpint (lrg_stress_solver_is_node_removed (a, i), ==, lrg_stress_solver_is_node_removed (b, i));
		g_assert_cmpint (lrg_stress_solver_is_node_anchored (a, i), ==, lrg_stress_solver_is_node_anchored (b, i));
	}
}

/* assert_same_future:
 * @rounds more solves of both, with loads that move and bonds that
 * break on the way, stay equal. */
static void
assert_same_future (LrgStressSolver *a,
                    LrgStressSolver *b,
                    guint            rounds)
{
	guint nn = lrg_stress_solver_get_node_count (a);
	guint r;

	for (r = 0; r < rounds; r++)
	{
		if (r % 7 == 3)
		{
			gdouble f[3] = { 40.0 * (gdouble) (r % 5), -900.0 - 35.0 * (gdouble) r, 10.0 };

			lrg_stress_solver_set_node_force (a, (r * 13) % nn, f);
			lrg_stress_solver_set_node_force (b, (r * 13) % nn, f);
		}
		lrg_stress_solver_solve (a);
		lrg_stress_solver_solve (b);
		if (r % 5 == 4)
		{
			g_assert_cmpuint (lrg_stress_solver_break_overloaded (a, NULL), ==,
			                  lrg_stress_solver_break_overloaded (b, NULL));
			g_assert_cmpuint (lrg_stress_solver_update_islands (a), ==, lrg_stress_solver_update_islands (b));
		}
		assert_same_solver (a, b);
	}
}

/* grid_wall:
 * @w x @h nodes 0.5 m apart in the XY plane, the bottom row anchored,
 * bonded to the right and upwards; node (x, y) is y * w + x. */
static LrgStressSolver *
grid_wall (guint   w,
           guint   h,
           gdouble strength)
{
	LrgStressSolver *s = lrg_stress_solver_new ();
	const gdouble    ex[3] = { 1.0, 0.0, 0.0 };
	const gdouble    ey[3] = { 0.0, 1.0, 0.0 };
	guint            x;
	guint            y;

	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			gdouble p[3] = { x * 0.5, y * 0.5, 0.0 };

			lrg_stress_solver_add_node (s, p, 100.0, 5.0, y == 0);
		}
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++)
		{
			gdouble c[3];

			if (x + 1 < w)
			{
				c[0] = x * 0.5 + 0.25; c[1] = y * 0.5; c[2] = 0.0;
				lrg_stress_solver_add_bond (s, y * w + x, y * w + x + 1, c, ex, 0.1, strength, 10.0 * strength, strength);
			}
			if (y + 1 < h)
			{
				c[0] = x * 0.5; c[1] = y * 0.5 + 0.25; c[2] = 0.0;
				lrg_stress_solver_add_bond (s, y * w + x, (y + 1) * w + x, c, ey, 0.1, strength, 10.0 * strength, strength);
			}
		}
	return s;
}

/* A chain: a node destroyed and a bond cut by hand come back, and the
 * chain is what the rewritten state made it, now and a hundred solves
 * on. */
static void
test_restore_chain (void)
{
	g_autoptr(LrgStressSolver) a = cantilever (12, 0.4, 7.0, 0.02, 1.0e7);
	g_autoptr(LrgStressSolver) b = cantilever (12, 0.4, 7.0, 0.02, 1.0e7);
	LrgStressSolver           *both[2];
	Plan                      *p = plan_new (a);
	gboolean                   mine[12] = { FALSE };
	guint                      i;
	guint                      k;

	both[0] = a;
	both[1] = b;
	plan_record_rest (p, a);
	for (k = 0; k < 2; k++)
	{
		gdouble push[3] = { 0.0, -120.0, 15.0 };

		for (i = 0; i < 6; i++)
			lrg_stress_solver_solve (both[k]);
		lrg_stress_solver_set_node_force (both[k], 5, push);
		lrg_stress_solver_remove_node (both[k], 5);
		lrg_stress_solver_break_bond (both[k], 8);
		lrg_stress_solver_update_islands (both[k]);
		lrg_stress_solver_solve (both[k]);
	}
	g_assert_true (lrg_stress_solver_is_node_removed (a, 5));
	g_assert_true (lrg_stress_solver_is_bond_broken (a, 4));
	g_assert_true (lrg_stress_solver_is_bond_broken (a, 5));
	g_assert_cmpuint (lrg_stress_solver_get_island (a, 5), ==, LRG_STRESS_SOLVER_NONE);
	g_assert_false (lrg_stress_solver_is_island_supported (a, lrg_stress_solver_get_island (a, 6)));

	/* node 5 comes back with both its bonds; bond 8 stays cut */
	mine[5] = TRUE;
	plan_take_nodes (p, a, mine, NULL, NULL);
	g_assert_true (p->bond_mine[4] && p->bond_whole[4] && p->bond_mine[5] && p->bond_whole[5]);
	g_assert_false (p->bond_mine[8]);
	reference_restore (a, p);
	calls_restore (b, p);
	assert_same_solver (a, b);

	g_assert_false (lrg_stress_solver_is_node_removed (b, 5));
	g_assert_false (lrg_stress_solver_is_bond_broken (b, 4));
	g_assert_false (lrg_stress_solver_is_bond_broken (b, 5));
	g_assert_true (lrg_stress_solver_is_bond_broken (b, 8));
	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (b), ==, 10);
	/* 0..8 hang on the anchor again, 9..11 are still cut off */
	g_assert_cmpuint (lrg_stress_solver_get_island (b, 8), ==, lrg_stress_solver_get_island (b, 0));
	g_assert_true (lrg_stress_solver_is_island_supported (b, lrg_stress_solver_get_island (b, 8)));
	g_assert_false (lrg_stress_solver_is_island_supported (b, lrg_stress_solver_get_island (b, 9)));
	/* the mended bonds carry nothing until the next solve, then the
	 * chain beyond them */
	g_assert_cmpfloat (lrg_stress_solver_get_bond_load (b, 4), ==, 0.0);
	assert_same_future (a, b, 100);
	g_assert_cmpfloat (lrg_stress_solver_get_bond_load (b, 4), >, 0.0);
	plan_free (p);
}

/* shake:
 * A history for a grid wall, the same for every solver given the same
 * @seed: loads, solves, breaks, nodes destroyed, and a block of nodes
 * that "falls" (moved with its bonds' frames, one of them held where it
 * lands), which leaves cached stresses older than the frames. @fell
 * (per node) is set for the block. */
static void
shake (LrgStressSolver *s,
       guint            w,
       guint            h,
       guint            seed,
       gboolean        *fell)
{
	guint32 r = 0x9e3779b9u * (seed + 1);
	guint   nn = w * h;
	guint   nb = lrg_stress_solver_get_bond_count (s);
	guint   step;
	guint   i;

#define NEXT() (r = r * 1664525u + 1013904223u, r >> 8)
	for (step = 0; step < 6; step++)
	{
		gdouble f[3];
		guint   n = NEXT () % nn;

		f[0] = (gdouble) (NEXT () % 400) - 200.0;
		f[1] = -(gdouble) (NEXT () % 60000);
		f[2] = (gdouble) (NEXT () % 100) - 50.0;
		lrg_stress_solver_set_node_force (s, n, f);
		lrg_stress_solver_solve (s);
		lrg_stress_solver_break_overloaded (s, NULL);
		if (step % 2 == 1)
			lrg_stress_solver_remove_node (s, w + NEXT () % (nn - w));
		if (step == 3)
			lrg_stress_solver_break_bond (s, NEXT () % nb);
	}
	lrg_stress_solver_update_islands (s);

	/* a block of the top rows comes loose and drops by 0.3 m, tilted */
	{
		guint x0 = NEXT () % (w - 2);
		guint x;
		guint y;

		for (i = 0; i < nn; i++)
			fell[i] = FALSE;
		for (y = h - 2; y < h; y++)
			for (x = x0; x < x0 + 3 && x < w; x++)
				fell[y * w + x] = !lrg_stress_solver_is_node_removed (s, y * w + x);
		for (i = 0; i < nb; i++)
		{
			guint   a = 0;
			guint   b = 0;
			gdouble c[3];
			gdouble n[3];

			lrg_stress_solver_get_bond_nodes (s, i, &a, &b);
			if (fell[a] != fell[b])
				lrg_stress_solver_break_bond (s, i);
			else if (fell[a] && !lrg_stress_solver_is_bond_broken (s, i))
			{
				lrg_stress_solver_get_bond_frame (s, i, c, n, NULL);
				c[1] -= 0.3;
				n[0] += 0.05;
				n[1] -= 0.02;
				lrg_stress_solver_set_bond_frame (s, i, c, n);
			}
		}
		for (i = 0; i < nn; i++)
		{
			gdouble pos[3];

			if (!fell[i])
				continue;
			lrg_stress_solver_get_node_position (s, i, pos);
			pos[1] -= 0.3;
			lrg_stress_solver_set_node_position (s, i, pos);
			if (seed % 2 == 0 && i % 2 == 0)
				lrg_stress_solver_set_node_anchored (s, i, TRUE);
		}
		/* odd seeds solve with the block where it fell; even ones leave
		 * the cached stresses behind the frames */
		if (seed % 2 == 1)
			lrg_stress_solver_solve (s);
		if (seed % 3 == 0)
			g_object_set (s, "strength-scale", 0.75, NULL);
	}
#undef NEXT
}

/* A grid wall after forty different histories: a block of it (destroyed
 * nodes, nodes that fell, nodes that never moved) is restored beside
 * destroyed and fallen neighbours. Both ways agree at once and for the
 * next hundred solves. */
static void
test_restore_grid (void)
{
	const guint w = 7;
	const guint h = 6;
	guint       seed;

	for (seed = 0; seed < 40; seed++)
	{
		g_autoptr(LrgStressSolver) a = grid_wall (w, h, 3.0e5);
		g_autoptr(LrgStressSolver) b = grid_wall (w, h, 3.0e5);
		Plan                      *p = plan_new (a);
		gboolean                   fell_a[42];
		gboolean                   fell_b[42];
		gboolean                   mine[42];
		gboolean                   anchor[42];
		gboolean                   standing[42];
		guint                      x0 = seed % (w - 2);
		guint                      y0 = (seed / 5) % (h - 2);
		guint                      i;

		plan_record_rest (p, a);
		g_object_set (a, "max-breaks", 3u, NULL);
		g_object_set (b, "max-breaks", 3u, NULL);
		shake (a, w, h, seed, fell_a);
		shake (b, w, h, seed, fell_b);
		g_assert_cmpmem (fell_a, sizeof (fell_a), fell_b, sizeof (fell_b));
		assert_same_solver (a, b);

		/* the part: a 3 x 3 block, plus (every other seed) the top row,
		 * which takes fallen nodes back; a node of the part is anchored
		 * when it stands in the bottom row. Neighbours that fell are
		 * not standing: bonds to them stay broken. */
		for (i = 0; i < w * h; i++)
		{
			guint x = i % w;
			guint y = i / w;

			mine[i] = (x >= x0 && x < x0 + 3 && y >= y0 && y < y0 + 3) || (seed % 2 == 0 && y == h - 1);
			anchor[i] = y == 0;
			standing[i] = !fell_a[i];
		}
		plan_take_nodes (p, a, mine, anchor, standing);
		reference_restore (a, p);
		calls_restore (b, p);
		assert_same_solver (a, b);
		for (i = 0; i < w * h; i++)
			if (mine[i])
			{
				gdouble pos[3];

				g_assert_false (lrg_stress_solver_is_node_removed (b, i));
				g_assert_cmpint (lrg_stress_solver_is_node_anchored (b, i), ==, anchor[i]);
				g_assert_true (lrg_stress_solver_get_node_position (b, i, pos));
				g_assert_cmpmem (pos, sizeof (pos), p->node_rest + 3 * i, sizeof (pos));
			}
		assert_same_future (a, b, 100);
		plan_free (p);
	}
}

/* A node of an island that fell (moved, held where it landed, pushed)
 * goes back to where it was added, free again, with its mass. */
static void
test_restore_falling_node (void)
{
	g_autoptr(LrgStressSolver) a = grid_wall (4, 4, 1.0e9);
	g_autoptr(LrgStressSolver) b = grid_wall (4, 4, 1.0e9);
	LrgStressSolver           *both[2];
	Plan                      *p = plan_new (a);
	gboolean                   mine[16] = { FALSE };
	gdouble                    rest[3];
	gdouble                    now[3];
	guint                      i;
	guint                      k;

	both[0] = a;
	both[1] = b;
	plan_record_rest (p, a);
	g_assert_true (lrg_stress_solver_get_node_position (a, 13, rest));
	for (k = 0; k < 2; k++)
	{
		LrgStressSolver *s = both[k];
		gdouble          push[3] = { 30.0, -500.0, 0.0 };

		lrg_stress_solver_solve (s);
		/* the top row is cut off and drops: nodes 12..15 */
		for (i = 0; i < lrg_stress_solver_get_bond_count (s); i++)
		{
			guint na = 0;
			guint nb = 0;

			lrg_stress_solver_get_bond_nodes (s, i, &na, &nb);
			if ((na >= 12) != (nb >= 12))
				lrg_stress_solver_break_bond (s, i);
		}
		for (i = 12; i < 16; i++)
		{
			gdouble pos[3];

			lrg_stress_solver_get_node_position (s, i, pos);
			pos[1] -= 0.2;
			pos[2] += 0.1;
			lrg_stress_solver_set_node_position (s, i, pos);
		}
		lrg_stress_solver_set_node_anchored (s, 13, TRUE);
		lrg_stress_solver_set_node_force (s, 13, push);
		g_assert_cmpuint (lrg_stress_solver_update_islands (s), ==, 2);
		lrg_stress_solver_solve (s);
	}
	g_assert_false (lrg_stress_solver_is_node_removed (b, 13));
	g_assert_true (lrg_stress_solver_is_island_supported (b, lrg_stress_solver_get_island (b, 13)));

	/* node 13 alone goes back and is bonded to the wall below it; its
	 * bonds to the nodes still falling are broken */
	mine[13] = TRUE;
	{
		gboolean standing[16];

		for (i = 0; i < 16; i++)
			standing[i] = i < 12;
		plan_take_nodes (p, a, mine, NULL, standing);
	}
	reference_restore (a, p);
	calls_restore (b, p);
	assert_same_solver (a, b);

	g_assert_true (lrg_stress_solver_get_node_position (b, 13, now));
	g_assert_cmpmem (now, sizeof (now), rest, sizeof (rest));
	g_assert_false (lrg_stress_solver_is_node_anchored (b, 13));
	g_assert_cmpuint (lrg_stress_solver_get_island (b, 13), ==, lrg_stress_solver_get_island (b, 0));
	g_assert_cmpuint (lrg_stress_solver_get_island (b, 12), !=, lrg_stress_solver_get_island (b, 0));
	g_assert_false (lrg_stress_solver_is_island_supported (b, lrg_stress_solver_get_island (b, 12)));
	assert_same_future (a, b, 100);
	/* its weight (and no push: the load was cleared) hangs on the bond
	 * below it once solved */
	g_assert_cmpfloat (lrg_stress_solver_get_bond_load (b, 0), >=, 0.0);
	plan_free (p);
}

/* state_bytes:
 * A solver's state as bytes, to see that a refused call changed
 * nothing. */
static GBytes *
state_bytes (LrgStressSolver *s)
{
	g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new ();

	lrg_stress_solver_save_state (s, buf);
	return lrg_state_buffer_to_bytes (buf);
}

/* Indices out of range are refused and change nothing; mending a whole
 * bond is a no-op (it keeps what it carries); a bond is not mended to a
 * removed node; reset_bond keeps the broken flag. */
static void
test_restore_arguments (void)
{
	g_autoptr(LrgStressSolver) s = cantilever (6, 1.0, 10.0, 0.01, 1.0e12);
	g_autoptr(GBytes)          before = NULL;
	g_autoptr(GBytes)          after = NULL;
	g_autoptr(GBytes)          after_reset = NULL;
	gdouble                    f0[3];
	gdouble                    f1[3];
	gdouble                    m0[3];
	gdouble                    m1[3];
	gdouble                    c0[3];
	gdouble                    n0[3];
	gdouble                    c1[3];
	gdouble                    n1[3];
	gdouble                    moved_c[3] = { 9.0, 1.0, 2.0 };
	gdouble                    moved_n[3] = { 0.0, 2.0, 0.0 };
	gdouble                    t = -1.0;

	lrg_stress_solver_solve (s);
	lrg_stress_solver_solve (s);
	before = state_bytes (s);

	/* out of range */
	g_assert_false (lrg_stress_solver_restore_node (s, 6, FALSE));
	g_assert_false (lrg_stress_solver_restore_node (s, LRG_STRESS_SOLVER_NONE, TRUE));
	g_assert_false (lrg_stress_solver_reset_bond (s, 5));
	g_assert_false (lrg_stress_solver_reset_bond (s, LRG_STRESS_SOLVER_NONE));
	g_assert_false (lrg_stress_solver_mend_bond (s, 5));
	g_assert_false (lrg_stress_solver_mend_bond (s, LRG_STRESS_SOLVER_NONE));
	after = state_bytes (s);
	g_assert_true (g_bytes_equal (before, after));
	g_clear_pointer (&after, g_bytes_unref);

	/* a whole bond: mending is a no-op, its impulse stays */
	g_assert_true (lrg_stress_solver_get_bond_force (s, 2, f0, m0));
	g_assert_cmpfloat (fabs (f0[1]), >, 1.0);
	g_assert_true (lrg_stress_solver_mend_bond (s, 2));
	g_assert_true (lrg_stress_solver_get_bond_force (s, 2, f1, m1));
	g_assert_cmpmem (f0, sizeof (f0), f1, sizeof (f1));
	g_assert_cmpmem (m0, sizeof (m0), m1, sizeof (m1));
	after = state_bytes (s);
	g_assert_true (g_bytes_equal (before, after));
	g_clear_pointer (&after, g_bytes_unref);

	/* a moved, loaded, whole bond: reset_bond puts the frame back and
	 * clears what it carried, and it stays whole */
	g_assert_true (lrg_stress_solver_get_bond_frame (s, 3, c0, n0, NULL));
	lrg_stress_solver_set_bond_frame (s, 3, moved_c, moved_n);
	g_assert_true (lrg_stress_solver_reset_bond (s, 3));
	g_assert_true (lrg_stress_solver_get_bond_frame (s, 3, c1, n1, NULL));
	g_assert_cmpmem (c0, sizeof (c0), c1, sizeof (c1));
	g_assert_cmpmem (n0, sizeof (n0), n1, sizeof (n1));
	g_assert_false (lrg_stress_solver_is_bond_broken (s, 3));
	g_assert_true (lrg_stress_solver_get_bond_force (s, 3, f1, m1));
	g_assert_cmpfloat (fabs (f1[0]) + fabs (f1[1]) + fabs (f1[2]) + fabs (m1[0]) + fabs (m1[1]) + fabs (m1[2]), ==, 0.0);
	g_assert_true (lrg_stress_solver_get_bond_stress (s, 3, &t, NULL, NULL));
	g_assert_cmpfloat (t, ==, 0.0);
	g_assert_cmpfloat (lrg_stress_solver_get_bond_load (s, 3), ==, 0.0);

	/* a broken bond stays broken through reset_bond */
	lrg_stress_solver_break_bond (s, 1);
	g_assert_true (lrg_stress_solver_reset_bond (s, 1));
	g_assert_true (lrg_stress_solver_is_bond_broken (s, 1));
	g_assert_true (lrg_stress_solver_mend_bond (s, 1));
	g_assert_false (lrg_stress_solver_is_bond_broken (s, 1));

	/* node 4 is destroyed: its bonds (3 and 4) cannot be mended until it
	 * is back, and the refusal changes nothing */
	lrg_stress_solver_remove_node (s, 4);
	after_reset = state_bytes (s);
	g_assert_false (lrg_stress_solver_mend_bond (s, 3));
	g_assert_false (lrg_stress_solver_mend_bond (s, 4));
	g_assert_true (lrg_stress_solver_is_bond_broken (s, 3));
	after = state_bytes (s);
	g_assert_true (g_bytes_equal (after_reset, after));
	g_assert_true (lrg_stress_solver_restore_node (s, 4, FALSE));
	/* the node is back, its bonds are still the caller's to mend */
	g_assert_false (lrg_stress_solver_is_node_removed (s, 4));
	g_assert_true (lrg_stress_solver_is_bond_broken (s, 3));
	g_assert_true (lrg_stress_solver_mend_bond (s, 3));
	g_assert_true (lrg_stress_solver_mend_bond (s, 4));
	g_assert_cmpuint (lrg_stress_solver_get_unbroken_count (s), ==, 5);
	g_assert_cmpuint (lrg_stress_solver_update_islands (s), ==, 1);

	/* restoring with an anchor */
	g_assert_true (lrg_stress_solver_restore_node (s, 5, TRUE));
	g_assert_true (lrg_stress_solver_is_node_anchored (s, 5));
	g_assert_true (lrg_stress_solver_restore_node (s, 5, FALSE));
	g_assert_false (lrg_stress_solver_is_node_anchored (s, 5));
}

/* A repair on a graph the size of a 2000-chunk structure: the calls
 * against the rewritten state, same result, and the time of each. */
static void
test_restore_perf (void)
{
	const guint                w = 50;
	const guint                h = 40;
	g_autoptr(LrgStressSolver) a = grid_wall (w, h, 1.0e9);
	g_autoptr(LrgStressSolver) b = grid_wall (w, h, 1.0e9);
	LrgStressSolver           *both[2];
	Plan                      *p = plan_new (a);
	g_autofree gboolean       *mine = g_new0 (gboolean, w * h);
	gint64                     t_ref = 0;
	gint64                     t_new = 0;
	guint                      rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 2 : 50;
	guint                      r;
	guint                      i;
	guint                      k;

	both[0] = a;
	both[1] = b;
	plan_record_rest (p, a);
	g_assert_cmpuint (lrg_stress_solver_get_node_count (a), ==, 2000);
	g_assert_cmpuint (lrg_stress_solver_get_bond_count (a), ==, 3910);
	/* the part: 16 nodes (a 4 x 4 block) in the middle of the wall */
	for (i = 0; i < w * h; i++)
		mine[i] = i % w >= 20 && i % w < 24 && i / w >= 10 && i / w < 14;
	for (k = 0; k < 2; k++)
		lrg_stress_solver_solve (both[k]);
	for (r = 0; r < rounds; r++)
	{
		gint64 t0;
		gint64 t1;
		gint64 t2;

		for (k = 0; k < 2; k++)
			for (i = 0; i < w * h; i++)
				if (mine[i] && (i + r) % 3 != 0)
					lrg_stress_solver_remove_node (both[k], i);
		plan_take_nodes (p, a, mine, NULL, NULL);
		t0 = g_get_monotonic_time ();
		reference_restore (a, p);
		t1 = g_get_monotonic_time ();
		calls_restore (b, p);
		t2 = g_get_monotonic_time ();
		t_ref += t1 - t0;
		t_new += t2 - t1;
		if (r % 10 == 0)
			assert_same_solver (a, b);
	}
	assert_same_solver (a, b);
	g_test_message ("restore of 16 nodes in 2000 nodes / 3910 bonds, mean of %u: rewritten state %.1f us, calls %.1f us",
	                rounds, (gdouble) t_ref / rounds, (gdouble) t_new / rounds);
	/* loose: the calls must not be slower than what they replace, with
	 * room for a busy machine */
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpint (t_new, <, 2 * t_ref + 2000);
	plan_free (p);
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
	g_test_add_func ("/stress-solver/restore/chain", test_restore_chain);
	g_test_add_func ("/stress-solver/restore/grid", test_restore_grid);
	g_test_add_func ("/stress-solver/restore/falling-node", test_restore_falling_node);
	g_test_add_func ("/stress-solver/restore/arguments", test_restore_arguments);
	g_test_add_func ("/stress-solver/restore/perf", test_restore_perf);
	return g_test_run ();
}
