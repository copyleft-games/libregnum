/* test-groom-motion.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hair that swings: at rest it is as it was grown, to the bit; it hangs, swings as a
 * chain does, keeps its length, stays out of the head, bends with the wind, is heavy and
 * soft when it is wet, drifts under water, and can be cut.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "../src/groom/lrg-groom-motion-private.h"

#include "lrg-physics-check.h"

/* a ball of 10 cm for a head */
static LrgMeshData *
new_head (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r, s;

	for (r = 0; r <= 24; r++)
		for (s = 0; s < 40; s++)
		{
			const gfloat a = (gfloat) G_PI * (gfloat) r / 24.0f, b = 2.0f * (gfloat) G_PI * (gfloat) s / 40.0f;

			lrg_mesh_data_add_vertex (mesh, 0.1f * sinf (a) * sinf (b), 0.1f * cosf (a), 0.1f * sinf (a) * cosf (b));
		}
	for (r = 0; r < 24; r++)
		for (s = 0; s < 40; s++)
		{
			const guint a = r * 40 + s, b = r * 40 + (s + 1) % 40;

			if (r > 0)
				lrg_mesh_data_add_triangle (mesh, a, b + 40, b);
			if (r + 1 < 24)
				lrg_mesh_data_add_triangle (mesh, a, a + 40, b + 40);
		}
	lrg_mesh_data_weld (mesh, 1e-6f, 1e-4f);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static LrgGroomCoat *
new_hair (LrgMeshData *head,
          gfloat       length,
          guint        count)
{
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("head");
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomShape) top = lrg_groom_shape_new_sphere (0.0f, 0.10f, 0.0f, 0.10f);
	g_autoptr(GError)        error = NULL;
	LrgGroomCoat            *coat;

	g_object_set (layer, "count", count, "length", length, "length-random", 0.1f, "width", 0.0002f, "segments", 16, "lift", 50.0f, "comb", 0.8f, "gravity", 1.5f,
	              "clump", 0.2f, "clump-size", 0.015f, "frizz", 0.0005f, "skin-offset", 0.002f, "root-depth", 0.001f, NULL);
	lrg_groom_layer_add_area (layer, top);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, head, &error);
	g_assert_no_error (error);
	return coat;
}

static void
at (gfloat *m,
    gfloat  x,
    gfloat  turn)
{
	lrg_math3d_identity (m);
	m[0] = m[10] = cosf (turn);
	m[2] = -sinf (turn);
	m[8] = sinf (turn);
	m[12] = x;
}

static gdouble
lag (LrgGroomMotion *motion)
{
	LrgGroomMotionReport r;

	lrg_groom_motion_get_report (motion, &r);
	return r.lag;
}

/* the mean of what the tips do in one direction */
static gdouble
tips (LrgGroomMotion *motion,
      guint           axis)
{
	guint         n, m, i;
	const gfloat *d = lrg_groom_motion_get_shifts (motion, &n, &m);
	gdouble       sum = 0.0;

	for (i = 0; i < n; i++)
		sum += d[((i + 1) * m - 1) * 4 + axis];
	return sum / n;
}

static void
test_rest (void)
{
	g_autoptr(LrgMeshData)    head = new_head ();
	g_autoptr(LrgGroomCoat)   coat = new_hair (head, 0.25f, 3000);
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgGroomMotion) motion = lrg_groom_motion_new (coat, 0, 120, "human-hair", &error);
	LrgGroomMotionReport      r;
	gfloat                    m[16], sum;
	guint8                    guides[4];
	gfloat                    weights[4];
	guint                     i, k;

	g_assert_no_error (error);
	g_assert_true (lrg_groom_motion_get_coat (motion) == coat);
	lrg_groom_motion_set_owner (motion, NULL);
	lrg_groom_motion_set_skin (motion, head);
	at (m, 3.0f, 0.7f);
	for (i = 0; i < 120; i++)
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
	lrg_groom_motion_get_report (motion, &r);
	g_test_message ("%u guides of %u nodes for %u strands: tips %.2f mm from where they rest, %.3f %% longer, %.2f mm inside, a step %.2f ms",
	                r.guides, r.nodes, r.strands, 1000.0 * r.lag, 100.0 * r.stretch, 1000.0 * r.inside, r.milliseconds);
	g_assert_cmpuint (r.guides, ==, 120);
	g_assert_cmpuint (r.strands, ==, 3000);
	g_assert_cmpfloat (r.lag, <, 0.01);
	g_assert_cmpfloat (r.stretch, <, 0.002);
	g_assert_cmpfloat (r.inside, <, 0.004);
	for (i = 0; i < 3000; i++)
	{
		lrg_groom_motion_get_guides (motion, i, guides, weights);
		for (k = 0, sum = 0.0f; k < 4; k++)
		{
			g_assert_cmpuint (guides[k], <, 120);
			g_assert_cmpfloat (weights[k], >=, 0.0);
			sum += weights[k];
		}
		g_assert_cmpfloat_with_epsilon (sum, 1.0f, 1e-4);
		/* a guide follows itself */
		if (i < 120)
			g_assert_cmpuint (guides[0], ==, i);
	}
	g_assert_null (lrg_groom_motion_new (coat, 7, 10, "human-hair", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_null (lrg_groom_motion_new (coat, 0, 10, "no-such-stuff", &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
}

/* the head turns to the side and stops: hair comes after, swings, comes to rest */
static void
test_turn (void)
{
	g_autoptr(LrgMeshData)     head = new_head ();
	g_autoptr(LrgGroomCoat)    coat = new_hair (head, 0.25f, 3000);
	g_autoptr(LrgGroomMotion)  motion = lrg_groom_motion_new (coat, 0, 120, "human-hair", NULL);
	g_autoptr(LrgPhysicsShape) shoulders = lrg_physics_shape_new_capsule (0.06f, 0.15f);
	LrgGroomMotionReport       r;
	gfloat                     m[16], where[16];
	gdouble                    most = 0.0, stretch = 0.0, inside = 0.0, before;
	guint                      i, number, d;

	lrg_groom_motion_set_skin (motion, head);
	at (m, 0.0f, 0.0f);
	lrg_math3d_identity (where);
	where[13] = -0.45f;
	number = lrg_groom_motion_add_collider (motion, shoulders, where);
	g_assert_true (lrg_groom_motion_move_collider (motion, number, where));
	g_assert_false (lrg_groom_motion_move_collider (motion, 99, where));
	for (i = 0; i < 30; i++)
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
	before = lag (motion);
	for (i = 0; i < 60; i++)
	{
		/* 70 degrees in a quarter of a second, and back */
		at (m, 0.0f, 1.2f * (gfloat) sin (0.5 * G_PI * MIN (i / 15.0, 1.0)));
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
		lrg_groom_motion_get_report (motion, &r);
		most = MAX (most, r.lag);
		stretch = MAX (stretch, r.stretch);
		inside = MAX (inside, r.inside);
	}
	g_test_message ("a turn: tips up to %.0f mm behind, %.2f %% longer, %.1f mm inside", 1000.0 * most, 100.0 * stretch, 1000.0 * inside);
	g_assert_cmpfloat (most, >, 0.03);
	g_assert_cmpfloat (stretch, <, 0.01);
	g_assert_cmpfloat (inside, <, 0.012);
	for (i = 0; i < 180; i++)
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
	most = lag (motion);
	for (i = 0; i < 60; i++)
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
	/* it is still again; hair that stood out from the head lies down when it is shaken */
	g_test_message ("then tips are %.1f mm from where they were, and went %.2f mm in the last second", 1000.0 * (lag (motion) - before), 1000.0 * fabs (lag (motion) - most));
	g_assert_cmpfloat (fabs (lag (motion) - most), <, 0.004);
	g_assert_cmpfloat (lag (motion), <, before + 0.09);
	/* the strands go along, out of the head, in every detail */
	at (m, 0.0f, 0.0f);
	for (i = 0; i < 12; i++)
	{
		at (m, 0.0f, 1.2f - 0.1f * (gfloat) i);
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
	}
	for (d = 0; d < 3; d++)
	{
		g_autoptr(LrgMeshData) still = lrg_groom_coat_layer_to_mesh (coat, 0, (LrgGroomDetail) d);
		g_autoptr(LrgMeshData) moved = lrg_groom_coat_layer_to_mesh (coat, 0, (LrgGroomDetail) d);
		const gfloat          *p, *q;
		gdouble                far_ = 0.0;
		guint                  deep = 0, n = lrg_mesh_data_get_n_vertices (still);

		g_assert_true (lrg_groom_motion_move_mesh (motion, moved, (LrgGroomDetail) d, 0.0f));
		g_assert_cmpmem (lrg_mesh_data_get_positions (still, NULL), n * 12, lrg_mesh_data_get_positions (moved, NULL), n * 12);
		g_assert_true (lrg_groom_motion_move_mesh (motion, moved, (LrgGroomDetail) d, 1.0f));
		p = lrg_mesh_data_get_positions (still, NULL);
		q = lrg_mesh_data_get_positions (moved, NULL);
		for (i = 0; i < n; i++)
		{
			const gdouble x = q[i * 3] - p[i * 3], y = q[i * 3 + 1] - p[i * 3 + 1], z = q[i * 3 + 2] - p[i * 3 + 2];

			far_ = MAX (far_, sqrt (x * x + y * y + z * z));
			deep += sqrtf (q[i * 3] * q[i * 3] + q[i * 3 + 1] * q[i * 3 + 1] + q[i * 3 + 2] * q[i * 3 + 2]) < 0.094f;
		}
		g_assert_cmpfloat (far_, >, 0.02);
		g_assert_cmpfloat (far_, <, 0.5);
		g_assert_cmpfloat ((gdouble) deep, <, 0.02 * n);
		g_assert_false (lrg_groom_motion_move_mesh (motion, head, (LrgGroomDetail) d, 1.0f));
	}
}

/* The slowest swing of a beam of hair that hangs from a clamp: bending and weight against
 * what moves, for sums of (x / L)^2 to ^8 (Ritz), by inverse iteration.  Hz */
static gdouble
hanging_beam (gdouble length)
{
	enum { N = 7, STEPS = 400 };
	const gdouble r = 35e-6, line = 1320.0 * G_PI * r * r, bends = 4e9 * 0.25 * G_PI * r * r * r * r;
	gdouble       k[N][N] = { { 0.0 } }, m[N][N] = { { 0.0 } }, v[N], w = 0.0;
	guint         i, j, l, s, turn;

	for (s = 0; s < STEPS; s++)
	{
		const gdouble x = (s + 0.5) / STEPS, d = length / STEPS;

		for (i = 0; i < N; i++)
			for (j = 0; j < N; j++)
			{
				const gdouble a = i + 2, b = j + 2;

				k[i][j] += d * (bends * a * (a - 1) * b * (b - 1) * pow (x, a + b - 4) / pow (length, 4) + line * 9.81 * (1.0 - x) * a * b * pow (x, a + b - 2) / length);
				m[i][j] += d * line * pow (x, a + b);
			}
	}
	for (i = 0; i < N; i++)
		v[i] = i == 0;
	for (turn = 0; turn < 30; turn++)
	{
		gdouble a[N][N + 1], top = 0.0, under = 0.0;

		for (i = 0; i < N; i++)
		{
			a[i][N] = 0.0;
			for (j = 0; j < N; j++)
			{
				a[i][j] = k[i][j];
				a[i][N] += m[i][j] * v[j];
			}
		}
		for (i = 0; i < N; i++)
			for (j = i + 1; j < N; j++)
			{
				const gdouble f = a[j][i] / a[i][i];

				for (l = i; l <= N; l++)
					a[j][l] -= f * a[i][l];
			}
		for (i = N; i-- > 0;)
		{
			for (j = i + 1; j < N; j++)
				a[i][N] -= a[i][j] * a[j][N];
			a[i][N] /= a[i][i];
		}
		for (i = 0; i < N; i++)
			v[i] = a[i][N];
		for (i = 0; i < N; i++)
			for (j = 0; j < N; j++)
			{
				top += v[i] * k[i][j] * v[j];
				under += v[i] * m[i][j] * v[j];
			}
		w = sqrt (top / under);
		for (i = 0; i < N; i++)
			v[i] /= sqrt (under);
	}
	return w / (2.0 * G_PI);
}

/* one hair that hangs, without air */
static void
test_swing (void)
{
	g_autoptr(LrgMeshData)   head = lrg_mesh_data_new ();
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("one");
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgGroomMotion) motion = NULL;
	g_autoptr(LrgEntity3D)   thing = lrg_entity3d_new ();
	gfloat                   m[16];
	gdouble                  last = 0.0, crossed[8], length;
	guint                    i, n = 0;

	/* a ceiling */
	for (i = 0; i < 4; i++)
		lrg_mesh_data_add_vertex (head, i == 1 || i == 2 ? 0.01f : -0.01f, 0.0f, i < 2 ? -0.01f : 0.01f);
	lrg_mesh_data_add_quad (head, 0, 1, 2, 3);
	lrg_mesh_data_compute_normals (head, 180.0f);
	if (lrg_mesh_data_get_normals (head, NULL)[1] > 0.0f)
		lrg_mesh_data_flip (head);
	g_object_set (layer, "count", 1, "length", 0.3f, "length-random", 0.0f, "lift", 90.0f, "lift-random", 0.0f, "comb", 0.0f, "clump", 0.0f, "frizz", 0.0f, "gravity", 0.0f,
	              "children", 0, "segments", 13, "root-depth", 0.0f, "collide", FALSE, NULL);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, head, NULL);
	g_assert_nonnull (coat);
	{
		gsize         n_floats;
		const gfloat *line = lrg_groom_coat_get_strand (coat, 0, 0, &n_floats);

		g_assert_cmpfloat (line[n_floats - 2], <, -0.29);
	}
	motion = lrg_groom_motion_new (coat, 0, 1, "human-hair", NULL);
	g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "wind-reaches", "0", NULL));
	g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "rubs", "0", NULL));
	g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "pressed", "0", NULL));
	g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "substeps", "16", NULL));
	/* it is alone: no hair beside it holds up its root */
	g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "roots-hold", "0", NULL));
	lrg_groom_motion_set_owner (motion, G_OBJECT (thing));
	length = lrg_soft_rods_get_length (lrg_groom_motion_get_rods (motion), 0);
	at (m, 0.0f, 0.0f);
	lrg_groom_motion_step (motion, m, 1.0 / 240.0);
	/* a push to the side that fits the slowest swing: the ceiling goes a little */
	for (i = 0; i < 40; i++)
	{
		at (m, 0.02f * (gfloat) sin (0.5 * G_PI * i / 40.0), 0.0f);
		lrg_groom_motion_step (motion, m, 1.0 / 240.0);
	}
	for (i = 0; i < 240; i++)
		lrg_groom_motion_step (motion, m, 1.0 / 240.0);
	for (i = 0; i < 4000 && n < 7; i++)
	{
		gdouble x;

		lrg_groom_motion_step (motion, m, 1.0 / 240.0);
		/* the slowest swing is where all of it goes one way: quicker ones cancel out */
		{
			guint         one, nodes, k;
			const gfloat *d = lrg_groom_motion_get_shifts (motion, &one, &nodes);

			for (k = 0, x = 0.0; k < nodes; k++)
				x += d[k * 4] * k * k;
		}
		if (last < 0.0 && x >= 0.0)
			crossed[n++] = (i - x / (x - last)) / 240.0;
		last = x;
	}
	g_assert_cmpuint (n, ==, 7);
	physics_check ("coats", "A hair of 30 cm, clamped in the skin, swings a second", "a hanging beam with its own weight (Ritz, 7 powers): 4 GPa, 70 um", "Hz",
	               hanging_beam (length), 6.0 / (crossed[6] - crossed[0]), 0.05 * hanging_beam (length));
}

/* A tress of 18 cm in a clamp that turns by 60 degrees at 1.4 Hz, ten times, and stops, as in
 * J. Cosmet. Sci. 69 (2018) 335: how fast it swings then, and how much of a swing is left in
 * the next one to the same side (its logarithm).  @friction: nullable, else the setting. */
static void
swing_tress (const gchar *friction,
             gdouble     *out_pace,
             gdouble     *out_loss,
             gdouble     *out_still)
{
	g_autoptr(LrgMeshData)    plate = lrg_mesh_data_new ();
	g_autoptr(LrgGroom)       groom = lrg_groom_new ("tress");
	g_autoptr(LrgGroomLayer)  layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomCoat)   coat = NULL;
	g_autoptr(LrgGroomMotion) motion = NULL;
	g_autoptr(LrgEntity3D)    thing = lrg_entity3d_new ();
	const guint               driven = (guint) (60.0 * 10.0 / 1.4);
	gdouble                   peaks[60], at_[60], x1 = 0.0, x2 = 0.0;
	guint                     i, j, n = 0;

	for (i = 0; i < 4; i++)
		lrg_mesh_data_add_vertex (plate, i == 1 || i == 2 ? 0.007f : -0.007f, 0.0f, i < 2 ? -0.007f : 0.007f);
	lrg_mesh_data_add_quad (plate, 0, 1, 2, 3);
	lrg_mesh_data_compute_normals (plate, 180.0f);
	if (lrg_mesh_data_get_normals (plate, NULL)[1] > 0.0f)
		lrg_mesh_data_flip (plate);
	g_object_set (layer, "count", 1200, "length", 0.18f, "length-random", 0.0f, "lift", 90.0f, "lift-random", 0.0f, "comb", 0.0f, "clump", 0.0f, "frizz", 0.0f, "gravity", 0.0f,
	              "children", 0, "segments", 12, "root-depth", 0.0f, "collide", FALSE, NULL);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, plate, NULL);
	g_assert_nonnull (coat);
	motion = lrg_groom_motion_new (coat, 0, 60, "human-hair", NULL);
	if (friction != NULL)
		g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "friction", friction, NULL));
	/* cut off and glued, no hair stands beside it that would hold up its root */
	g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "roots-hold", "0", NULL));
	lrg_groom_motion_set_owner (motion, G_OBJECT (thing));
	for (i = 0; i < driven + 900; i++)
	{
		const gdouble t = i / 60.0, a = i < driven ? G_PI / 3.0 * sin (2.0 * G_PI * 1.4 * t) : 0.0;
		gfloat        m[16];
		guint         one, nodes;
		const gfloat *d;
		gdouble       x = 0.0;

		lrg_math3d_identity (m);
		m[0] = m[5] = (gfloat) cos (a);
		m[1] = (gfloat) sin (a);
		m[4] = (gfloat) -sin (a);
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
		d = lrg_groom_motion_get_shifts (motion, &one, &nodes);
		for (j = 0; j < one; j++)
			x += d[((j + 1) * nodes - 1) * 4] / one;
		if (i > driven + 2 && n < G_N_ELEMENTS (peaks) && fabs (x1) > 0.002 && ((x1 > x2 && x1 >= x && x1 > 0.0) || (x1 < x2 && x1 <= x && x1 < 0.0)))
		{
			/* between two steps: the top of a parabola */
			const gdouble bend = x2 - 2.0 * x1 + x;

			at_[n] = t - 1.0 / 60.0 + (fabs (bend) > 1e-12 ? 0.5 * (x2 - x) / bend / 60.0 : 0.0);
			peaks[n++] = x1;
		}
		x2 = x1;
		x1 = x;
	}
	g_assert_cmpuint (n, >=, 4);
	*out_pace = 1.0 / (at_[2] - at_[0]);
	*out_still = at_[n - 1] - driven / 60.0;
	*out_loss = 0.0;
	for (i = 0, j = 0; i + 2 < n && i < 4; i++, j++)
		*out_loss += log (fabs (peaks[i] / peaks[i + 2]));
	*out_loss /= j;
}

static void
test_tress (void)
{
	gdouble pace, loss, still;

	swing_tress (NULL, &pace, &loss, &still);
	physics_check ("coats", "A tress of 18 cm swings a second", "J. Cosmet. Sci. 69 (2018) 335, fig. 6: hair with its colour, 4 g", "Hz", 1.48, pace, 0.08);
	/* the setting rubs was fitted to this one */
	physics_check ("coats", "and loses from swing to swing, as a logarithm", "the same, fig. 7: 1.06 +- 0.1 (one number is fitted to it)", "1", 1.06, loss, 0.15);
	g_test_message ("still after %.1f s", still);
	g_assert_cmpfloat (still, <, 4.0);
	/* it is friction that does that, and not the air or the way it is worked out */
	swing_tress ("0", &pace, &loss, &still);
	g_test_message ("without friction %.2f Hz, %.2f, still after %.1f s", pace, loss, still);
	g_assert_cmpfloat (loss, <, 0.35);
	g_assert_cmpfloat (still, >, 8.0);
}

/* locks take up room: hair that is pushed together goes apart again, and stays where dry
 * friction holds it */
static void
test_room (void)
{
	g_autoptr(LrgMeshData)    head = new_head ();
	g_autoptr(LrgGroomCoat)   coat = new_hair (head, 0.25f, 3000);
	g_autoptr(LrgPhysicsShape) comb = lrg_physics_shape_new_box (0.02f, 0.2f, 0.3f);
	gdouble                   apart[2];
	guint                     k, i, a, b;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomMotion) motion = lrg_groom_motion_new (coat, 0, 120, "human-hair", NULL);
		g_autoptr(LrgEntity3D)    thing = lrg_entity3d_new ();
		gfloat                    m[16], left[16], right[16];
		const gfloat             *p;
		guint                     one = 0, two = 0, n = 0;
		gdouble                   sum = 0.0;

		/* with room for each, and without */
		if (k == 1)
			g_assert_true (lrg_substance_parts_set_setting (lrg_substance_parts_ensure (G_OBJECT (thing)), "strands", "pressed", "0", NULL));
		lrg_groom_motion_set_owner (motion, G_OBJECT (thing));
		lrg_groom_motion_set_skin (motion, head);
		at (m, 0.0f, 0.0f);
		at (left, -0.4f, 0.0f);
		at (right, 0.4f, 0.0f);
		left[13] = right[13] = -0.25f;
		(void) lrg_groom_motion_add_collider (motion, comb, left);
		(void) lrg_groom_motion_add_collider (motion, comb, right);
		for (i = 0; i < 180; i++)
		{
			const gfloat gap = MAX (0.4f - 0.004f * (gfloat) i, 0.026f);

			left[12] = -gap;
			right[12] = gap;
			g_assert_true (lrg_groom_motion_move_collider (motion, 0, left) && lrg_groom_motion_move_collider (motion, 1, right));
			lrg_groom_motion_step (motion, m, 1.0 / 60.0);
		}
		/* how near the next hair is, of all ends that hang between the two */
		p = lrg_soft_thing_get_points (LRG_SOFT_THING (lrg_groom_motion_get_rods (motion)), NULL);
		for (a = 0; a < 120; a++)
		{
			guint   first, many;
			gdouble best = G_MAXDOUBLE;

			g_assert_true (lrg_soft_rods_get_strand (lrg_groom_motion_get_rods (motion), a, &first, &many));
			one = first + many - 1;
			for (b = 0; b < 120; b++)
			{
				gdouble x, y, z;

				if (a == b)
					continue;
				g_assert_true (lrg_soft_rods_get_strand (lrg_groom_motion_get_rods (motion), b, &first, &many));
				two = first + many - 1;
				x = p[3 * one] - p[3 * two];
				y = p[3 * one + 1] - p[3 * two + 1];
				z = p[3 * one + 2] - p[3 * two + 2];
				best = MIN (best, x * x + y * y + z * z);
			}
			sum += sqrt (best);
			n++;
		}
		apart[k] = sum / n;
	}
	g_test_message ("squeezed between two boards ends of hair are %.1f mm apart, %.1f where locks take no room", 1000.0 * apart[0], 1000.0 * apart[1]);
	g_assert_cmpfloat (apart[0], >, 1.05 * apart[1]);
}

static void
test_wind (void)
{
	g_autoptr(LrgMeshData)  head = new_head ();
	g_autoptr(LrgGroomCoat) coat = new_hair (head, 0.25f, 2000);
	gsize                   n_p, n_i;
	const gfloat           *p = lrg_mesh_data_get_positions (head, &n_p);
	const guint32          *t = lrg_mesh_data_get_indices (head, &n_i);
	gdouble                 went[4];
	guint                   k, i;

	/* 3 m/s, 8 m/s, 8 m/s on wet hair, and a stream of 0.5 m/s under water */
	for (k = 0; k < 4; k++)
	{
		g_autoptr(LrgGroomMotion) motion = lrg_groom_motion_new (coat, 0, 100, "human-hair", NULL);
		gfloat                    m[16];

		at (m, 0.0f, 0.0f);
		lrg_groom_motion_set_skin (motion, head);
		if (k == 2)
		{
			g_autoptr(LrgConditionSurface) skin = lrg_condition_surface_new_mesh (p, n_p, NULL, t, n_i, 256, NULL);
			g_autoptr(LrgCoatWater)        water = NULL;
			LrgCoatTraits                  traits;

			g_assert_true (lrg_coat_traits_init (&traits, NULL, (gpointer) "human-hair"));
			water = lrg_coat_water_new (skin, &traits);
			(void) lrg_coat_water_splash (water, NULL, 0.0, 0.5, 4.0);
			for (i = 0; i < 300; i++)
				lrg_coat_water_advance (water, 0.1);
			lrg_groom_motion_set_water (motion, water);
		}
		if (k == 3)
		{
			const gfloat flow[3] = { 0.5f, 0.0f, 0.0f };

			lrg_groom_motion_set_bath (motion, 5.0, flow);
		}
		else
			lrg_groom_motion_set_wind (motion, k == 0 ? 3.0f : 8.0f, 0.0f, 0.0f);
		for (i = 0; i < 120; i++)
			lrg_groom_motion_step (motion, m, 1.0 / 60.0);
		went[k] = tips (motion, 0);
	}
	g_test_message ("tips go %.0f mm in 3 m/s, %.0f in 8, %.0f wet in 8, %.0f in a stream of 0.5 m/s", 1000.0 * went[0], 1000.0 * went[1], 1000.0 * went[2], 1000.0 * went[3]);
	g_assert_cmpfloat (went[0], >, 0.01);
	g_assert_cmpfloat (went[1], >, went[0]);
	g_assert_cmpfloat (went[2], <, 0.7 * went[1]);
	g_assert_cmpfloat (went[3], >, went[0]);
}

static void
blow (const gfloat *points,
      gfloat       *velocities,
      guint         n_floats,
      gpointer      data)
{
	guint i;

	for (i = 0; i < n_floats; i += 3)
		velocities[i + 2] = 6.0f;
	*(guint *) data += 1;
}

static void
test_more (void)
{
	g_autoptr(LrgMeshData)    head = new_head ();
	g_autoptr(LrgGroomCoat)   coat = new_hair (head, 0.2f, 1000);
	g_autoptr(LrgGroomMotion) one = lrg_groom_motion_new (coat, 0, 60, "human-hair", NULL);
	g_autoptr(LrgGroomMotion) two = lrg_groom_motion_new (coat, 0, 60, "human-hair", NULL);
	LrgSoftRods              *rods;
	gfloat                    m[16];
	guint                     i, n, k, asked = 0, many = 0;
	const gfloat             *a, *b;

	for (i = 0; i < 40; i++)
	{
		at (m, 0.3f * sinf ((gfloat) i * 0.1f), 0.0f);
		lrg_groom_motion_step (one, m, 1.0 / 60.0);
		lrg_groom_motion_step (two, m, 1.0 / 60.0);
	}
	a = lrg_groom_motion_get_shifts (one, &n, &k);
	b = lrg_groom_motion_get_shifts (two, &n, &k);
	g_assert_cmpmem (a, n * k * 16, b, n * k * 16);

	/* a jump is none */
	at (m, 500.0f, 0.0f);
	lrg_groom_motion_step (one, m, 1.0 / 60.0);
	g_assert_cmpfloat (lag (one), <, 0.2);
	for (i = 0; i < 180; i++)
		lrg_groom_motion_step (one, m, 1.0 / 60.0);
	g_assert_cmpfloat (lag (one), <, 0.03);

	lrg_groom_motion_set_wind_func (one, blow, &asked, NULL);
	for (i = 0; i < 60; i++)
		lrg_groom_motion_step (one, m, 1.0 / 60.0);
	g_assert_cmpuint (asked, >, 0);
	g_assert_cmpfloat (tips (one, 2), >, 0.005);
	lrg_groom_motion_set_wind_func (one, NULL, NULL, NULL);

	/* scissors */
	rods = lrg_groom_motion_get_rods (one);
	g_assert_cmpuint (lrg_soft_rods_cut (rods, 3, 0.05), !=, LRG_SOFT_NO_STRAND);
	for (i = 0; i < 30; i++)
		lrg_groom_motion_step (one, m, 1.0 / 60.0);
	g_assert_true (lrg_soft_rods_get_strand (rods, 3, NULL, &many));
	g_assert_cmpfloat (lrg_soft_rods_get_length (rods, 3), <, 0.051);
	a = lrg_groom_motion_get_shifts (one, &n, &k);
	for (i = 0; i < n * k * 4; i++)
		g_assert_true (isfinite (a[i]));
	/* laid anew, with another skin, it does not grow back */
	many = _lrg_groom_motion_get_solve (one)->many[3];
	g_assert_cmpuint (many, <, k);
	lrg_groom_motion_set_skin (one, head);
	lrg_groom_motion_step (one, m, 1.0 / 60.0);
	g_assert_cmpuint (_lrg_groom_motion_get_solve (one)->many[3], ==, many);
	g_assert_cmpuint (_lrg_groom_motion_get_solve (one)->many[4], ==, k);
	/* a component swings what it is given */
	{
		g_autoptr(LrgGroomComponent) fur = lrg_groom_component_new (coat);

		g_assert_null (lrg_groom_component_get_motion (fur));
		lrg_groom_component_set_motion (fur, one);
		g_assert_true (lrg_groom_component_get_motion (fur) == one);
		lrg_groom_component_set_motion (fur, NULL);
		g_assert_null (lrg_groom_component_get_motion (fur));
	}
	/* nonsense */
	lrg_groom_motion_step (one, m, NAN);
	lrg_groom_motion_step (one, m, -1.0);
	m[3] = NAN;
	lrg_groom_motion_step (one, m, 0.01);
	lrg_groom_motion_set_bath (one, NAN, NULL);
	g_assert_false (lrg_substance_part_is_on (NULL, "strands"));
}

/* a mane and feathers: other shapes, the same rods */
static void
test_kinds (void)
{
	g_autoptr(LrgMeshData)    head = new_head ();
	g_autoptr(LrgGroom)       groom = lrg_groom_new ("animal");
	g_autoptr(LrgGroomLayer)  mane = lrg_groom_layer_new ("mane", LRG_GROOM_KIND_FUR), feathers = lrg_groom_layer_new ("feathers", LRG_GROOM_KIND_FEATHERS);
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgGroomCoat)   coat = NULL;
	gdouble                   went[2];
	guint                     i, k;

	g_object_set (mane, "count", 1500, "length", 0.12f, "width", 0.0003f, "segments", 10, "lift", 60.0f, NULL);
	g_object_set (feathers, "count", 300, "length", 0.08f, "segments", 8, "lift", 25.0f, NULL);
	lrg_groom_add_layer (groom, mane);
	lrg_groom_add_layer (groom, feathers);
	coat = lrg_groom_grow (groom, head, &error);
	g_assert_no_error (error);
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomMotion) motion = lrg_groom_motion_new (coat, k, 60, k == 0 ? "dog-coat" : "duck-feathers", &error);
		g_autoptr(LrgMeshData)    mesh = lrg_groom_coat_layer_to_mesh (coat, k, LRG_GROOM_DETAIL_SIMPLE);
		LrgGroomMotionReport      r;
		gfloat                    m[16];

		g_assert_no_error (error);
		lrg_groom_motion_set_skin (motion, head);
		at (m, 0.0f, 0.0f);
		for (i = 0; i < 30; i++)
			lrg_groom_motion_step (motion, m, 1.0 / 60.0);
		g_assert_cmpfloat (lag (motion), <, 0.005);
		lrg_groom_motion_set_wind (motion, 0.0f, 0.0f, 15.0f);
		for (i = 0; i < 90; i++)
			lrg_groom_motion_step (motion, m, 1.0 / 60.0);
		went[k] = tips (motion, 2);
		lrg_groom_motion_get_report (motion, &r);
		/* what is pressed against the skin gives way in its length and not into the skin */
		g_assert_cmpfloat (r.stretch, <, 0.02);
		g_assert_true (lrg_groom_motion_move_mesh (motion, mesh, LRG_GROOM_DETAIL_SIMPLE, 1.0f));
		lrg_groom_motion_set_wind (motion, 0.0f, 0.0f, 0.0f);
		for (i = 0; i < 240; i++)
			lrg_groom_motion_step (motion, m, 1.0 / 60.0);
		g_test_message ("%s: tips go %.2f mm in 15 m/s and are %.2f mm away when it is over", k == 0 ? "a mane" : "feathers", 1000.0 * went[k], 1000.0 * lag (motion));
		/* hair that was blown about lies a little otherwise, as friction leaves it */
		g_assert_cmpfloat (lag (motion), <, 0.03);
	}
	g_assert_cmpfloat (went[0], >, 0.003);
	/* they ruffle, and are stiffer than hair */
	g_assert_cmpfloat (went[1], >, 0.0);
	g_assert_cmpfloat (went[1], <, went[0]);
}

/* the share of what is drawn that is in the head, of what lies beyond the roots */
static gdouble
share_inside (const LrgMeshData *mesh)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL), *uv = lrg_mesh_data_get_uvs (mesh, NULL);
	const gsize   n = lrg_mesh_data_get_n_vertices (mesh);
	gsize         i, all = 0, in = 0;

	for (i = 0; i < n; i++)
	{
		if (uv[i * 2] < 0.2f)
			continue;
		all++;
		in += sqrtf (p[i * 3] * p[i * 3] + p[i * 3 + 1] * p[i * 3 + 1] + p[i * 3 + 2] * p[i * 3 + 2]) < 0.099f;
	}
	return (gdouble) in / (gdouble) MAX (all, 1);
}

/* long hair lies on the head and not in it, dry and wet, at rest and in the wind */
static void
test_outside (void)
{
	g_autoptr(LrgMeshData)         head = new_head ();
	g_autoptr(LrgGroomCoat)        coat = new_hair (head, 0.25f, 2000);
	g_autoptr(LrgGroomMotion)      motion = lrg_groom_motion_new (coat, 0, 120, "human-hair", NULL);
	g_autoptr(LrgConditionSurface) skin = NULL;
	g_autoptr(LrgCoatWater)        water = NULL;
	const gfloat                   top[3] = { 0.0f, 0.1f, 0.0f };
	LrgCoatTraits                  traits;
	gsize                          n, k;
	const gfloat                  *p = lrg_mesh_data_get_positions (head, &n);
	const guint32                 *t = lrg_mesh_data_get_indices (head, &k);
	gfloat                         m[16];
	guint                          wet, windy, i;

	skin = lrg_condition_surface_new_mesh (p, n, NULL, t, k, 512, NULL);
	g_assert_true (lrg_coat_traits_init (&traits, NULL, (gpointer) "human-hair"));
	water = lrg_coat_water_new (skin, &traits);
	lrg_groom_motion_set_skin (motion, head);
	at (m, 0.0f, 0.0f);
	for (wet = 0; wet < 2; wet++)
	{
		if (wet == 1)
		{
			for (i = 0; i < 30; i++)
			{
				(void) lrg_coat_water_splash (water, top, 0.25, 0.02, 2.0);
				lrg_coat_water_advance (water, 1.0 / 30.0);
			}
			lrg_groom_motion_set_water (motion, water);
		}
		for (windy = 0; windy < 2; windy++)
		{
			g_autoptr(LrgMeshData) mesh = NULL;
			gdouble                share;

			lrg_groom_motion_set_wind (motion, windy == 1 ? 8.0f : 0.0f, 0.0f, 0.0f);
			for (i = 0; i < 180; i++)
				lrg_groom_motion_step (motion, m, 1.0 / 60.0);
			mesh = wet == 1 ? lrg_groom_coat_layer_to_wet_mesh (coat, 0, LRG_GROOM_DETAIL_FULL, water) : lrg_groom_coat_layer_to_mesh (coat, 0, LRG_GROOM_DETAIL_FULL);
			if (windy == 0)
				g_assert_cmpfloat (share_inside (mesh), <, 0.01);
			g_assert_true (lrg_groom_motion_move_mesh (motion, mesh, LRG_GROOM_DETAIL_FULL, 1.0f));
			share = share_inside (mesh);
			g_test_message ("%s, %s: %.2f %% of the hair is in the head", wet == 1 ? "wet" : "dry", windy == 1 ? "8 m/s" : "still", 100.0 * share);
			g_assert_cmpfloat (share, <, 0.02);
		}
	}
	/* the wind is over: it comes back */
	lrg_groom_motion_set_water (motion, NULL);
	lrg_groom_motion_set_wind (motion, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < 300; i++)
		lrg_groom_motion_step (motion, m, 1.0 / 60.0);
	g_test_message ("still again: tips %.1f mm from where they rest", 1000.0 * lag (motion));
	g_assert_cmpfloat (lag (motion), <, 0.045);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/groom-motion/rest", test_rest);
	g_test_add_func ("/groom-motion/turn", test_turn);
	g_test_add_func ("/groom-motion/swing", test_swing);
	g_test_add_func ("/groom-motion/tress", test_tress);
	g_test_add_func ("/groom-motion/room", test_room);
	g_test_add_func ("/groom-motion/wind", test_wind);
	g_test_add_func ("/groom-motion/more", test_more);
	g_test_add_func ("/groom-motion/kinds", test_kinds);
	g_test_add_func ("/groom-motion/outside", test_outside);
	return g_test_run ();
}
