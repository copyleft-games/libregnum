/* test-sculpt.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSculpt beyond the first seven brushes (those are in
 * test-modelling.c): all brushes, dynamic detail, strokes by hand, replay,
 * masks, face sets, presets, saving, and what broken input does.
 *
 * With -m perf: times at 100000 and 1000000 vertices.
 */

#include <math.h>
#include <glib/gstdio.h>
#include <string.h>

#include <libregnum.h>

#include "../src/modelling/lrg-mesh-sculpt-private.h"

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* A closed ball of about 10 * 4^levels + 2 vertices with a uv seam when
 * @seam. */
static LrgMeshData *
new_ball (guint    rows,
          gboolean seam)
{
	LrgMeshData        *mesh = lrg_mesh_data_new ();
	guint               columns = rows * 2;
	guint               stride = seam ? columns + 1 : columns;
	guint               x;
	guint               y;

	for (y = 0; y <= rows; y++)
		for (x = 0; x < stride; x++)
		{
			gdouble a = 2.0 * G_PI * (x % columns) / columns;
			gdouble b = G_PI * y / rows;
			gdouble r = y == 0 || y == rows ? 0.0 : sin (b);
			guint   v;

			if (!seam && (y == 0 || y == rows) && x > 0)
				continue;
			v = lrg_mesh_data_add_vertex (mesh, (gfloat) (r * cos (a)),
			                              y == 0 ? 1.0f : y == rows ? -1.0f : (gfloat) cos (b),
			                              (gfloat) (r * sin (a)));
			if (seam)
			{
				gfloat uv[2] = { (gfloat) x / (gfloat) columns, (gfloat) y / (gfloat) rows };

				lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
			}
		}
	for (y = 0; y < rows; y++)
		for (x = 0; x < columns; x++)
		{
			guint a;
			guint b;
			guint c;
			guint d;

			if (seam)
			{
				a = y * stride + x;
				b = a + 1;
				c = a + stride;
				d = c + 1;
			}
			else
			{
				/* one vertex at each pole */
				a = y == 0 ? 0 : 1 + (y - 1) * columns + x;
				b = y == 0 ? 0 : 1 + (y - 1) * columns + (x + 1) % columns;
				c = y == rows - 1 ? 1 + (rows - 1) * columns : 1 + y * columns + x;
				d = y == rows - 1 ? c : 1 + y * columns + (x + 1) % columns;
			}
			if (y > 0)
				lrg_mesh_data_add_triangle (mesh, a, b, c);
			if (y < rows - 1)
				lrg_mesh_data_add_triangle (mesh, b, d, c);
		}
	lrg_mesh_data_remove_unused_vertices (mesh);
	return mesh;
}

static void
assert_sound (LrgMeshSculpt *sculpt)
{
	g_autoptr(GError) error = NULL;

	_lrg_mesh_sculpt_check (sculpt, &error);
	g_assert_no_error (error);
}

static int
compare_keys (const void *a,
              const void *b)
{
	guint64 x = *(const guint64 *) a;
	guint64 y = *(const guint64 *) b;

	return x < y ? -1 : x > y;
}

/* Every edge has one triangle on each side (or at most, when @open). */
static void
assert_manifold (LrgMeshSculpt *sculpt,
                 gboolean       open)
{
	const LrgSculptCore *core = sculpt->core;
	gsize                n = core->mesh->n_indices;
	g_autofree guint64  *keys = g_new (guint64, n);
	gsize                i;
	guint                n_open = 0;

	for (i = 0; i < n; i++)
	{
		guint64 a = core->point[core->mesh->indices[i]];
		guint64 b = core->point[core->mesh->indices[i % 3 == 2 ? i - 2 : i + 1]];

		g_assert_cmpuint (a, !=, b);
		keys[i] = (a << 32) | b;
	}
	qsort (keys, n, sizeof (guint64), compare_keys);
	for (i = 0; i < n; i++)
	{
		guint64 back = (keys[i] << 32) | (keys[i] >> 32);

		/* the same way round twice is never right */
		g_assert_true (i == 0 || keys[i] != keys[i - 1]);
		n_open += bsearch (&back, keys, n, sizeof (guint64), compare_keys) == NULL;
	}
	g_assert_true (open || n_open == 0);
}

static void
assert_same_values (gconstpointer a,
                    gsize         n_a,
                    gconstpointer b,
                    gsize         n_b)
{
	g_assert_cmpuint (n_a, ==, n_b);
	g_assert_true (n_a == 0 || memcmp (a, b, n_a) == 0);
}

/* The same to the last bit, in everything. */
static void
assert_same (const LrgMeshData *a,
             const LrgMeshData *b)
{
	gsize n;
	gsize m;
	guint i;

	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (a), ==, lrg_mesh_data_get_n_vertices (b));
	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		gsize stride;

		stride = i == LRG_MESH_ATTRIBUTE_UV || i == LRG_MESH_ATTRIBUTE_UV2 || i == LRG_MESH_ATTRIBUTE_JOINTS ? 8
		       : i == LRG_MESH_ATTRIBUTE_POSITION || i == LRG_MESH_ATTRIBUTE_NORMAL ? 12 : 16;
		g_assert_true ((a->attrs[i] == NULL) == (b->attrs[i] == NULL));
		if (a->attrs[i] != NULL && memcmp (a->attrs[i], b->attrs[i], stride * a->n_vertices) != 0)
		{
			const guint32 *x = (const guint32 *) a->attrs[i];
			const guint32 *y = (const guint32 *) b->attrs[i];
			gsize          at = 0;

			while (x[at] == y[at])
				at++;
			g_error ("attribute %u of vertex %u of %u, number %u: %08x and %08x (%.9g and %.9g)", i, (guint) (at * 4 / stride),
			         a->n_vertices, (guint) (at % (stride / 4)), x[at], y[at],
			         ((const gfloat *) a->attrs[i])[at], ((const gfloat *) b->attrs[i])[at]);
		}
	}
	for (i = 0; i < lrg_mesh_data_get_n_layers (a); i++)
	{
		const gchar  *name = lrg_mesh_data_get_layer_name (a, i);
		const gfloat *x = lrg_mesh_data_get_layer (a, name, NULL, &n);
		const gfloat *y = lrg_mesh_data_get_layer (b, name, NULL, &m);

		assert_same_values (x, n * 4, y, m * 4);
	}
	{
		const guint32 *x = lrg_mesh_data_get_indices (a, &n);
		const guint32 *y = lrg_mesh_data_get_indices (b, &m);

		assert_same_values (x, n * 4, y, m * 4);
	}
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (a), ==, lrg_mesh_data_get_n_submeshes (b));
	for (i = 0; i < lrg_mesh_data_get_n_submeshes (a); i++)
	{
		gsize first[2];
		gsize count[2];

		lrg_mesh_data_get_submesh (a, i, NULL, NULL, &first[0], &count[0]);
		lrg_mesh_data_get_submesh (b, i, NULL, NULL, &first[1], &count[1]);
		g_assert_cmpuint (first[0], ==, first[1]);
		g_assert_cmpuint (count[0], ==, count[1]);
	}
}

static void
random_point (GRand  *rand,
              gfloat *out)
{
	gdouble p[3];
	gdouble length;
	gint    k;

	do
	{
		for (k = 0; k < 3; k++)
			p[k] = g_rand_double_range (rand, -1.0, 1.0);
		length = sqrt (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
	} while (length < 0.1);
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) (p[k] / length);
}

/* ==========================================================================
 * Brushes
 * ========================================================================== */

/* Every brush, on several sides, with undo and redo to the bit. */
static void
test_all_brushes (void)
{
	g_autoptr(LrgMeshData) ball = new_ball (32, TRUE);
	gint                   brush;

	for (brush = 0; brush < LRG_SCULPT_N_BRUSHES; brush++)
	{
		g_autoptr(LrgMeshSculpt)     sculpt = lrg_mesh_sculpt_new (ball, NULL);
		g_autoptr(LrgSculptSettings) settings = lrg_sculpt_settings_new_for_brush ((LrgSculptBrush) brush);
		g_autoptr(LrgMeshData)       start = NULL;
		g_autoptr(LrgMeshData)       after = NULL;
		const gfloat                 line[9] = { 0.6f, 0.75f, 0.2f, 0.75f, 0.6f, 0.2f, 0.9f, 0.45f, 0.25f };
		gboolean                     moved;

		start = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));
		g_object_set (settings, "radius", 0.4f, "symmetry", 1, NULL);
		lrg_mesh_sculpt_set_settings (sculpt, settings);
		g_assert_cmpuint (lrg_mesh_sculpt_stroke (sculpt, line, 9), >, 0);
		assert_sound (sculpt);
		after = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));
		moved = memcmp (lrg_mesh_data_get_positions (start, NULL), lrg_mesh_data_get_positions (after, NULL),
		                12 * start->n_vertices) != 0;
		g_assert_true (moved == (brush != LRG_SCULPT_BRUSH_MASK && brush != LRG_SCULPT_BRUSH_PAINT &&
		                         brush != LRG_SCULPT_BRUSH_FACE_SET));
		if (brush == LRG_SCULPT_BRUSH_FACE_SET)
			g_assert_nonnull (lrg_mesh_sculpt_get_face_sets (sculpt, NULL));
		if (brush == LRG_SCULPT_BRUSH_PAINT)
			lrg_mesh_data_fill_color (start, 1, 1, 1, 1);
		if (brush == LRG_SCULPT_BRUSH_MASK)
			lrg_mesh_data_add_layer (start, LRG_MESH_SCULPT_MASK_LAYER, 1, 0.0f);

		g_assert_true (lrg_mesh_sculpt_undo (sculpt));
		assert_same (lrg_mesh_sculpt_get_mesh (sculpt), start);
		g_assert_true (lrg_mesh_sculpt_redo (sculpt));
		assert_same (lrg_mesh_sculpt_get_mesh (sculpt), after);
		assert_sound (sculpt);
	}
}

static gfloat
highest (LrgMeshSculpt *sculpt)
{
	gfloat min[3];
	gfloat max[3];

	lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
	return max[1];
}

/* What the new brushes promise. */
static void
test_brush_effects (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (64, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	LrgSculptSettings       *settings = lrg_mesh_sculpt_get_settings (sculpt);
	const gfloat             top[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat             up[3] = { 0.0f, 0.5f, 0.0f };
	const gfloat             aside[3] = { 0.2f, 0.2f, 0.0f };
	gdouble                  volume = lrg_mesh_data_get_volume (ball);
	gfloat                   first;
	guint                    i;

	/* a layer has one height, however often one goes over it */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_LAYER, "radius", 0.4f, "strength", 1.0f, "height", 0.07f,
	              "falloff", LRG_SCULPT_FALLOFF_CONSTANT, NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	for (i = 0; i < 5; i++)
		lrg_mesh_sculpt_apply (sculpt, top, NULL);
	lrg_mesh_sculpt_end_stroke (sculpt);
	g_assert_cmpfloat_with_epsilon (highest (sculpt), 1.07f, 1e-4);
	lrg_mesh_sculpt_undo (sculpt);

	/* clay adds and never takes away; with a negative strength the reverse */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_CLAY, "falloff", LRG_SCULPT_FALLOFF_SMOOTH, NULL);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (lrg_mesh_sculpt_get_mesh (sculpt)), >, volume);
	lrg_mesh_sculpt_undo (sculpt);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_CLAY_STRIPS, "strength", -1.0f, NULL);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (lrg_mesh_sculpt_get_mesh (sculpt)), <, volume);
	lrg_mesh_sculpt_undo (sculpt);

	/* scrape only takes off, fill only adds */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_SCRAPE, "strength", 1.0f, NULL);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (lrg_mesh_sculpt_get_mesh (sculpt)), <, volume);
	g_assert_cmpfloat (highest (sculpt), <, 0.995f);
	lrg_mesh_sculpt_undo (sculpt);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_FILL, NULL);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (lrg_mesh_sculpt_get_mesh (sculpt)), >, volume);
	lrg_mesh_sculpt_undo (sculpt);

	/* the middle of an elastic grab follows the hand, and more than the
	 * radius comes along */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_ELASTIC_GRAB, "radius", 0.3f, NULL);
	i = lrg_mesh_sculpt_apply (sculpt, top, up);
	g_assert_cmpfloat_with_epsilon (highest (sculpt), 1.5f, 0.01);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_GRAB, NULL);
	lrg_mesh_sculpt_undo (sculpt);
	g_assert_cmpuint (lrg_mesh_sculpt_apply (sculpt, top, up), <, i / 2);
	lrg_mesh_sculpt_undo (sculpt);

	/* a thumb stays on the surface, a twist keeps every distance to the
	 * axis */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_THUMB, NULL);
	lrg_mesh_sculpt_apply (sculpt, top, aside);
	g_assert_cmpfloat (highest (sculpt), <, 1.02f);
	lrg_mesh_sculpt_undo (sculpt);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_TWIST, NULL);
	{
		const gfloat *p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL);
		const gfloat *q = lrg_mesh_data_get_positions (ball, NULL);

		g_assert_cmpuint (lrg_mesh_sculpt_apply (sculpt, top, NULL), >, 10);
		for (i = 0; i < ball->n_vertices; i++)
		{
			g_assert_cmpfloat_with_epsilon (hypotf (p[i * 3], p[i * 3 + 2]), hypotf (q[i * 3], q[i * 3 + 2]), 1e-3);
			g_assert_cmpfloat_with_epsilon (p[i * 3 + 1], q[i * 3 + 1], 1e-3);
		}
	}
	lrg_mesh_sculpt_undo (sculpt);

	/* smoothing shrinks a ball, surface smoothing far less */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_SMOOTH, "radius", 5.0f, "falloff", LRG_SCULPT_FALLOFF_CONSTANT,
	              NULL);
	for (i = 0; i < 10; i++)
		lrg_mesh_sculpt_apply (sculpt, top, NULL);
	first = (gfloat) (volume - lrg_mesh_data_get_volume (lrg_mesh_sculpt_get_mesh (sculpt)));
	for (i = 0; i < 10; i++)
		lrg_mesh_sculpt_undo (sculpt);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_SURFACE_SMOOTH, NULL);
	for (i = 0; i < 10; i++)
		lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpfloat (fabs (volume - lrg_mesh_data_get_volume (lrg_mesh_sculpt_get_mesh (sculpt))), <, first * 0.3);
	assert_sound (sculpt);
}

/* Eight arms around an axis, all the same. */
static void
test_radial (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (32, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	const gfloat             side[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat             out[3] = { 0.5f, 0.1f, 0.0f };
	guint                    i;
	guint                    far = 0;
	const gfloat            *p;

	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "radial-count", 8, "radius", 0.2f, "strength", 1.0f,
	              "brush", LRG_SCULPT_BRUSH_GRAB, NULL);
	lrg_mesh_sculpt_apply (sculpt, side, out);
	p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL);
	for (i = 0; i < ball->n_vertices; i++)
		if (hypotf (p[i * 3], p[i * 3 + 2]) > 1.49f)
		{
			g_assert_cmpfloat_with_epsilon (p[i * 3 + 1], 0.1f, 1e-3);
			far++;
		}
	g_assert_cmpuint (far, ==, 8);
}

/* A picture cuts the brush in two, and turns with the stroke. */
static void
test_alpha (void)
{
	g_autoptr(LrgMeshData)       ball = new_ball (64, FALSE);
	g_autoptr(LrgMeshSculpt)     sculpt = lrg_mesh_sculpt_new (ball, NULL);
	LrgSculptSettings           *settings = lrg_mesh_sculpt_get_settings (sculpt);
	g_autoptr(LrgSculptSettings) copy = NULL;
	const gfloat                 front[3] = { 0.0f, 0.0f, 1.0f };
	guint8                       picture[64 * 64];
	const gfloat                *p;
	guint                        i;
	guint                        width;
	gsize                        n;

	/* white on the upper half */
	for (i = 0; i < sizeof picture; i++)
		picture[i] = i < sizeof picture / 2 ? 255 : 0;
	g_assert_true (lrg_sculpt_settings_set_alpha (settings, picture, sizeof picture, 64));
	g_assert_false (lrg_sculpt_settings_set_alpha (settings, picture, sizeof picture, 63));
	g_assert_false (lrg_sculpt_settings_set_alpha (settings, picture, sizeof picture, 0));
	copy = lrg_sculpt_settings_copy (settings);
	g_assert_cmpmem (lrg_sculpt_settings_get_alpha (copy, &n, &width), n, picture, sizeof picture);
	g_assert_cmpuint (width, ==, 64);
	g_object_set (settings, "radius", 0.5f, "strength", 1.0f, NULL);
	g_assert_cmpuint (lrg_mesh_sculpt_apply (sculpt, front, NULL), >, 20);
	p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL);
	for (i = 0; i < ball->n_vertices; i++)
	{
		gfloat r = sqrtf (p[i * 3] * p[i * 3] + p[i * 3 + 1] * p[i * 3 + 1] + p[i * 3 + 2] * p[i * 3 + 2]);

		if (p[i * 3 + 1] < -0.02f)
			g_assert_cmpfloat_with_epsilon (r, 1.0f, 1e-3);
		if (p[i * 3 + 1] > 0.05f && p[i * 3 + 1] < 0.2f && fabsf (p[i * 3]) < 0.1f && p[i * 3 + 2] > 0.0f)
			g_assert_cmpfloat (r, >, 1.01f);
	}
}

/* ==========================================================================
 * Strokes by hand
 * ========================================================================== */

static void
test_stroke_to (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (48, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	LrgSculptSettings       *settings = lrg_mesh_sculpt_get_settings (sculpt);
	g_autoptr(LrgMeshData)   coarse = NULL;
	guint                    n = 0;
	guint                    i;

	/* the way from A to B gives the same dabs in one move or in twenty */
	g_object_set (settings, "radius", 0.2f, NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { -0.5f, 0.8f, 0.0f }, 1.0f);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0.5f, 0.8f, 0.0f }, 1.0f);
	lrg_mesh_sculpt_end_stroke (sculpt);
	/* at the very end or just before it */
	g_assert_cmpuint (lrg_sculpt_stroke_get_n_dabs (lrg_mesh_sculpt_get_last_stroke (sculpt)), >=, 20);
	g_assert_cmpuint (lrg_sculpt_stroke_get_n_dabs (lrg_mesh_sculpt_get_last_stroke (sculpt)), <=, 21);
	coarse = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));
	lrg_mesh_sculpt_undo (sculpt);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	for (i = 0; i <= 20; i++)
		n += lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { -0.5f + (gfloat) i / 20.0f, 0.8f, 0.0f }, 1.0f);
	lrg_mesh_sculpt_end_stroke (sculpt);
	g_assert_cmpuint (n, >=, 20);
	g_assert_cmpuint (n, <=, 21);
	for (i = 0; i < ball->n_vertices * 3; i++)
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_positions (coarse, NULL)[i],
		                                lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL)[i], 0.012);
	lrg_mesh_sculpt_undo (sculpt);

	/* no pressure, no effect; half of it, half the height, or more by the
	 * curve */
	lrg_mesh_sculpt_begin_stroke (sculpt);
	g_assert_cmpuint (lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 1, 0 }, 0.0f), ==, 0);
	lrg_mesh_sculpt_end_stroke (sculpt);
	g_assert_null (lrg_mesh_sculpt_get_last_stroke (sculpt));
	g_object_set (settings, "strength", 1.0f, NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 1, 0 }, 0.5f);
	lrg_mesh_sculpt_end_stroke (sculpt);
	g_assert_cmpfloat_with_epsilon (highest (sculpt), 1.01f, 1e-3);
	lrg_mesh_sculpt_undo (sculpt);
	g_object_set (settings, "pressure-curve", "0, 1, 1", NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 1, 0 }, 0.5f);
	lrg_mesh_sculpt_end_stroke (sculpt);
	g_assert_cmpfloat_with_epsilon (highest (sculpt), 1.02f, 1e-3);
	lrg_mesh_sculpt_undo (sculpt);

	/* small movements inside the string do nothing */
	g_object_set (settings, "stabilizer", 1.0f, NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 1, 0 }, 1.0f);
	g_assert_cmpuint (lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0.15f, 1, 0 }, 1.0f), ==, 0);
	g_assert_cmpuint (lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0.5f, 0.9f, 0 }, 1.0f), >, 0);
	lrg_mesh_sculpt_end_stroke (sculpt);
	lrg_mesh_sculpt_undo (sculpt);
	g_object_set (settings, "stabilizer", 0.0f, NULL);

	/* a grab goes back where it came from with the hand */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_GRAB, "radius", 0.4f, NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 1, 0 }, 1.0f);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 2, 0 }, 1.0f);
	g_assert_cmpfloat_with_epsilon (highest (sculpt), 2.0f, 1e-3);
	lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 1, 0 }, 1.0f);
	lrg_mesh_sculpt_end_stroke (sculpt);
	for (i = 0; i < ball->n_vertices * 3; i++)
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_positions (ball, NULL)[i],
		                                lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL)[i], 1e-5);

	/* a quarter turn of the hand is a quarter turn of the middle */
	{
		LrgMeshPoint  point;
		const gfloat *p;
		guint         best = 0;

		g_object_set (settings, "brush", LRG_SCULPT_BRUSH_TWIST, "falloff", LRG_SCULPT_FALLOFF_CONSTANT, NULL);
		p = lrg_mesh_data_get_positions (ball, NULL);
		for (i = 0; i < ball->n_vertices; i++)
			if (fabsf (p[i * 3 + 2]) < 1e-3f && p[i * 3] > 0.1f && p[i * 3] < 0.16f && p[i * 3 + 1] > 0.0f)
				best = i;
		lrg_mesh_sculpt_begin_stroke (sculpt);
		lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0, 1, 0 }, 1.0f);
		for (i = 0; i <= 30; i++)
			lrg_mesh_sculpt_stroke_to (sculpt, (const gfloat[3]) { 0.3f * cosf ((gfloat) i * (gfloat) G_PI / 60.0f), 1,
			                                                       -0.3f * sinf ((gfloat) i * (gfloat) G_PI / 60.0f) }, 1.0f);
		lrg_mesh_sculpt_end_stroke (sculpt);
		p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL) + best * 3;
		g_assert_cmpfloat_with_epsilon (p[0], 0.0f, 0.01);
		g_assert_cmpfloat (p[2], <, -0.09f);
		g_assert_true (lrg_mesh_sculpt_ray_cast (sculpt, (const gfloat[3]) { 0, 5, 0 }, (const gfloat[3]) { 0, -1, 0 },
		                                         &point));
	}
	assert_sound (sculpt);
}

/* ==========================================================================
 * Detail
 * ========================================================================== */

/* A ball with everything a mesh can carry: seams, colours, skin, layers,
 * three submeshes. */
static LrgMeshData *
new_loaded_ball (guint rows)
{
	LrgMeshData        *mesh = new_ball (rows, TRUE);
	guint               n = lrg_mesh_data_get_n_vertices (mesh);
	const gfloat       *p = lrg_mesh_data_get_positions (mesh, NULL);
	g_autofree guint32 *parts = g_new (guint32, lrg_mesh_data_get_n_triangles (mesh));
	g_autofree gfloat  *heights = g_new (gfloat, n);
	guint               i;

	for (i = 0; i < n; i++)
	{
		gfloat  t = p[i * 3 + 1] * 0.5f + 0.5f;
		gfloat  color[4] = { t, 1.0f - t, 0.25f, 1.0f };
		guint16 joints[4] = { 0, 1, 0, 0 };
		gfloat  weights[4] = { t, 1.0f - t, 0.0f, 0.0f };

		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, i, color);
		lrg_mesh_data_set_vertex_skin (mesh, i, joints, weights);
		heights[i] = p[i * 3 + 1];
	}
	lrg_mesh_data_set_layer (mesh, "height", 1, heights, n);
	for (i = 0; i < lrg_mesh_data_get_n_triangles (mesh); i++)
	{
		gfloat y = p[lrg_mesh_data_get_indices (mesh, NULL)[i * 3] * 3 + 1];

		parts[i] = y > 0.5f ? 0 : y > -0.2f ? 1 : 2;
	}
	lrg_mesh_data_begin_submesh (mesh, "middle", 1);
	lrg_mesh_data_begin_submesh (mesh, "foot", 2);
	g_assert_true (lrg_mesh_data_assign_submeshes (mesh, parts, lrg_mesh_data_get_n_triangles (mesh)));
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 3);
	return mesh;
}

/* New vertices get what lies between their neighbours. */
static void
test_detail_attributes (void)
{
	g_autoptr(LrgMeshData)   ball = new_loaded_ball (12);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshData)   start = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));
	const LrgMeshData       *mesh = lrg_mesh_sculpt_get_mesh (sculpt);
	const gfloat            *height;
	const gfloat            *p;
	const gfloat            *uv;
	guint                    n;
	guint                    i;

	g_assert_cmpuint (lrg_mesh_sculpt_refine (sculpt, 0.05f, LRG_SCULPT_DETAIL_BOTH), >, 1000);
	assert_sound (sculpt);
	assert_manifold (sculpt, FALSE);
	n = lrg_mesh_data_get_n_vertices (mesh);
	g_assert_cmpuint (n, >, 4000);
	/* cutting changes nothing about the shape, colour or skin; joining a
	 * little */
	height = lrg_mesh_data_get_layer (mesh, "height", NULL, NULL);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	uv = lrg_mesh_data_get_uvs (mesh, NULL);
	for (i = 0; i < n; i++)
	{
		const gfloat *w = lrg_mesh_data_get_weights (mesh, NULL) + i * 4;
		gfloat        t = p[i * 3 + 1] * 0.5f + 0.5f;

		g_assert_cmpfloat_with_epsilon (height[i], p[i * 3 + 1], 1e-5);
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_colors (mesh, NULL)[i * 4], t, 1e-5);
		g_assert_cmpfloat_with_epsilon (w[0] + w[1] + w[2] + w[3], 1.0f, 1e-5);
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_joints (mesh, NULL)[i * 4] == 0 ? w[0] : w[1], t, 1e-5);
	}
	/* no triangle runs across the seam from u = 0 to u = 1 */
	for (i = 0; i < lrg_mesh_data_get_n_triangles (mesh); i++)
	{
		const guint32 *v = lrg_mesh_data_get_indices (mesh, NULL) + i * 3;

		g_assert_cmpfloat (fabsf (uv[v[0] * 2] - uv[v[1] * 2]), <, 0.2f);
		g_assert_cmpfloat (fabsf (uv[v[1] * 2] - uv[v[2] * 2]), <, 0.2f);
	}
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 3);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (mesh), lrg_mesh_data_get_volume (start), 0.02);

	/* and coarse again */
	g_assert_cmpuint (lrg_mesh_sculpt_refine (sculpt, 0.3f, LRG_SCULPT_DETAIL_COARSEN), >, 1000);
	assert_sound (sculpt);
	assert_manifold (sculpt, FALSE);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), <, n / 5);
	lrg_mesh_sculpt_undo (sculpt);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, n);
	lrg_mesh_sculpt_undo (sculpt);
	assert_same (mesh, start);
	assert_sound (sculpt);
}

/* Thousands of random dabs of all brushes with changing detail: the mesh
 * stays closed, and undo and redo give every state back to the bit. */
static void
test_detail_random (void)
{
	g_autoptr(LrgMeshData)   ball = new_loaded_ball (16);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSculpt) other = NULL;
	g_autoptr(LrgMeshData)   after = NULL;
	g_autoptr(GRand)         rand = g_rand_new_with_seed (5);
	LrgSculptSettings       *settings = lrg_mesh_sculpt_get_settings (sculpt);
	guint                    n_dabs = 0;
	guint                    i;

	other = lrg_mesh_sculpt_new (ball, NULL);
	lrg_mesh_sculpt_set_n_threads (other, 1);
	for (i = 0; i < 600; i++)
	{
		gfloat points[9];
		guint  k;

		for (k = 0; k < 3; k++)
			random_point (rand, points + k * 3);
		/* a line within reach */
		for (k = 3; k < 9; k++)
			points[k] = points[k % 3] + 0.3f * points[k];
		g_object_set (settings, "brush", g_rand_int_range (rand, 0, LRG_SCULPT_N_BRUSHES),
		              "radius", (gfloat) g_rand_double_range (rand, 0.1, 0.4),
		              "strength", (gfloat) g_rand_double_range (rand, -1.0, 1.0),
		              "falloff", g_rand_int_range (rand, 0, 5),
		              "symmetry", g_rand_int_range (rand, 0, 4) == 0 ? 1 : 0,
		              "detail", (gfloat) g_rand_double_range (rand, 0.03, 0.12),
		              "detail-mode", g_rand_int_range (rand, 0, 3),
		              "auto-smooth", i % 3 == 0 ? 0.3f : 0.0f,
		              "front-only", g_rand_boolean (rand),
		              "one-set", i % 7 == 0,
		              "face-set", (guint) g_rand_int_range (rand, 0, 4),
		              "max-vertices", 20000, NULL);
		lrg_mesh_sculpt_stroke (sculpt, points, 9);
		if (lrg_mesh_sculpt_get_last_stroke (sculpt) != NULL)
		{
			g_autoptr(GBytes)          bytes = lrg_sculpt_stroke_to_bytes (lrg_mesh_sculpt_get_last_stroke (sculpt));
			g_autoptr(LrgSculptStroke) stroke = lrg_sculpt_stroke_new_from_bytes (bytes, NULL);

			g_assert_nonnull (stroke);
			n_dabs += lrg_sculpt_stroke_get_n_dabs (stroke);
			g_assert_true (lrg_mesh_sculpt_apply_stroke (other, stroke));
			g_assert_cmpuint (lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (sculpt)), ==,
			                  lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (other)));
		}
		/* steps back on one side only: the other never knew */
		if (i % 11 == 3)
		{
			for (k = 0; k < 3; k++)
				g_assert_true (lrg_mesh_sculpt_undo (sculpt));
			for (k = 0; k < 3; k++)
				g_assert_true (lrg_mesh_sculpt_redo (sculpt));
		}
		if (i % 50 == 49)
		{
			assert_sound (sculpt);
			assert_sound (other);
			assert_manifold (sculpt, FALSE);
			assert_same (lrg_mesh_sculpt_get_mesh (sculpt), lrg_mesh_sculpt_get_mesh (other));
		}
	}
	g_assert_cmpuint (n_dabs, >, 4000);
	g_test_message ("%u dabs, %u vertices", n_dabs, lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (sculpt)));

	/* as far back as it goes, and forward again */
	after = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));
	for (i = 0; lrg_mesh_sculpt_undo (sculpt); i++)
		if (i % 16 == 0)
			assert_sound (sculpt);
	g_assert_cmpuint (i, >, 100);
	assert_sound (sculpt);
	while (lrg_mesh_sculpt_redo (sculpt))
		;
	assert_sound (sculpt);
	assert_same (lrg_mesh_sculpt_get_mesh (sculpt), after);
}

/* An open sheet keeps its border, its corners and its face sets. */
static void
test_detail_border (void)
{
	g_autoptr(LrgMeshData)   sheet = lrg_mesh_data_new ();
	g_autoptr(LrgMeshSculpt) sculpt = NULL;
	g_autoptr(GRand)         rand = g_rand_new_with_seed (9);
	LrgSculptSettings       *settings;
	gfloat                   min[3];
	gfloat                   max[3];
	guint                    x;
	guint                    y;
	guint                    i;

	for (y = 0; y <= 20; y++)
		for (x = 0; x <= 20; x++)
			lrg_mesh_data_add_vertex (sheet, (gfloat) x / 20.0f, 0.0f, (gfloat) y / 20.0f);
	for (y = 0; y < 20; y++)
		for (x = 0; x < 20; x++)
			lrg_mesh_data_add_quad (sheet, y * 21 + x, (y + 1) * 21 + x, (y + 1) * 21 + x + 1, y * 21 + x + 1);
	sculpt = lrg_mesh_sculpt_new (sheet, NULL);
	settings = lrg_mesh_sculpt_get_settings (sculpt);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_FACE_SET, "radius", 0.3f, NULL);
	lrg_mesh_sculpt_apply (sculpt, (const gfloat[3]) { 0.5f, 0, 0.5f }, NULL);
	for (i = 0; i < 6; i++)
	{
		g_assert_cmpuint (lrg_mesh_sculpt_refine (sculpt, i % 2 == 0 ? 0.02f : 0.2f, LRG_SCULPT_DETAIL_BOTH), >, 100);
		assert_sound (sculpt);
		assert_manifold (sculpt, TRUE);
		/* still the same square */
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (lrg_mesh_sculpt_get_mesh (sculpt)), 1.0, 1e-4);
		lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
		g_assert_cmpfloat (min[0], ==, 0.0f);
		g_assert_cmpfloat (max[0], ==, 1.0f);
	}
	/* the set is still about a disc of 0.3 */
	{
		const guint32 *sets = lrg_mesh_sculpt_get_face_sets (sculpt, NULL);
		const gfloat  *p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL);
		gdouble        area = 0.0;

		for (i = 0; i < lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (sculpt)); i++)
		{
			const guint32 *v = lrg_mesh_data_get_indices (lrg_mesh_sculpt_get_mesh (sculpt), NULL) + i * 3;

			if (sets[i] == 1)
				area += 0.5 * fabs ((p[v[1] * 3] - p[v[0] * 3]) * (p[v[2] * 3 + 2] - p[v[0] * 3 + 2]) -
				                    (p[v[2] * 3] - p[v[0] * 3]) * (p[v[1] * 3 + 2] - p[v[0] * 3 + 2]));
		}
		g_assert_cmpfloat_with_epsilon (area, G_PI * 0.09, 0.03);
	}
	for (i = 0; i < 100; i++)
	{
		const gfloat at[3] = { (gfloat) g_rand_double (rand), 0.0f, (gfloat) g_rand_double (rand) };

		g_object_set (settings, "brush", LRG_SCULPT_BRUSH_DRAW, "radius", 0.15f, "detail", 0.04f, NULL);
		lrg_mesh_sculpt_apply (sculpt, at, NULL);
	}
	assert_sound (sculpt);
	assert_manifold (sculpt, TRUE);
}

/* A horn pulled out of a coarse ball gets the triangles it needs, and the
 * limit holds. */
static void
test_detail_hook (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (12, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	LrgSculptSettings       *settings = lrg_mesh_sculpt_get_settings (sculpt);
	const LrgMeshData       *mesh = lrg_mesh_sculpt_get_mesh (sculpt);
	const gfloat             horn[9] = { 0, 1, 0, 0.3f, 1.6f, 0, 1.0f, 2.0f, 0 };
	const gfloat            *p;
	guint                    high = 0;
	guint                    i;

	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_SNAKE_HOOK, "radius", 0.3f, "strength", 1.0f, "detail", 0.05f,
	              NULL);
	lrg_mesh_sculpt_stroke (sculpt, horn, 9);
	assert_sound (sculpt);
	assert_manifold (sculpt, FALSE);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		high += p[i * 3 + 1] > 1.4f;
	g_assert_cmpuint (high, >, 40);
	g_assert_cmpfloat (highest (sculpt), >, 1.8f);

	/* the smallest detail on everything stops at the limit */
	g_object_set (settings, "detail", 1e-6f, "max-vertices", 5000, "brush", LRG_SCULPT_BRUSH_DRAW, "radius", 3.0f, NULL);
	lrg_mesh_sculpt_apply (sculpt, horn, NULL);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), <=, 5100);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >=, 5000);
	assert_sound (sculpt);
	assert_manifold (sculpt, FALSE);
}

/* ==========================================================================
 * Undo, masks, sets, saving
 * ========================================================================== */

static void
test_undo_limit (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (64, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	const gfloat             top[3] = { 0, 1, 0 };
	guint                    changed;
	guint64                  revision = lrg_mesh_sculpt_get_revision (sculpt);
	guint                    i;

	lrg_mesh_sculpt_set_radius (sculpt, 0.3f);
	changed = lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpuint (lrg_mesh_sculpt_get_revision (sculpt), >, revision);
	/* what changed and little more, not the mesh */
	g_assert_cmpuint (lrg_mesh_sculpt_get_undo_size (sculpt), >=, changed * 16);
	g_assert_cmpuint (lrg_mesh_sculpt_get_undo_size (sculpt), <, changed * 16 + 1000);
	for (i = 0; i < 50; i++)
		lrg_mesh_sculpt_apply (sculpt, top, NULL);
	lrg_mesh_sculpt_set_undo_limit (sculpt, 10 * (changed * 20 + 1000));
	g_assert_cmpuint (lrg_mesh_sculpt_get_undo_size (sculpt), <=, 10 * (changed * 20 + 1000));
	for (i = 0; lrg_mesh_sculpt_undo (sculpt); i++)
		;
	g_assert_cmpuint (i, >=, 8);
	g_assert_cmpuint (i, <=, 20);
	lrg_mesh_sculpt_set_undo_limit (sculpt, 0);
	g_assert_false (lrg_mesh_sculpt_redo (sculpt));
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpuint (lrg_mesh_sculpt_get_undo_size (sculpt), ==, 0);
	g_assert_false (lrg_mesh_sculpt_undo (sculpt));
}

static gdouble
mask_sum (LrgMeshSculpt *sculpt)
{
	gsize         n = 0;
	const gfloat *mask = lrg_mesh_data_get_layer (lrg_mesh_sculpt_get_mesh (sculpt), LRG_MESH_SCULPT_MASK_LAYER, NULL,
	                                              &n);
	gdouble       sum = 0.0;
	gsize         i;

	for (i = 0; i < n; i++)
		sum += mask[i];
	return sum;
}

static void
test_masks_and_sets (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (48, TRUE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	LrgSculptSettings       *settings = lrg_mesh_sculpt_get_settings (sculpt);
	g_autoptr(LrgMeshData)   shell = NULL;
	g_autoptr(LrgMeshSculpt) piece = NULL;
	g_autoptr(GError)        error = NULL;
	const gfloat             side[3] = { 1, 0, 0 };
	gdouble                  sum;
	guint                    n;
	gsize                    n_triangles;

	g_assert_null (lrg_mesh_sculpt_extract_mask (sculpt, 0.1f, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);

	/* over the seam */
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_MASK, "radius", 0.5f, "strength", 1.0f,
	              "falloff", LRG_SCULPT_FALLOFF_CONSTANT, NULL);
	lrg_mesh_sculpt_apply (sculpt, side, NULL);
	sum = mask_sum (sculpt);
	g_assert_cmpfloat (sum, >, 50.0);
	lrg_mesh_sculpt_grow_mask (sculpt, 2);
	g_assert_cmpfloat (mask_sum (sculpt), >, sum * 1.2);
	lrg_mesh_sculpt_grow_mask (sculpt, -2);
	g_assert_cmpfloat_with_epsilon (mask_sum (sculpt), sum, sum * 0.15);
	lrg_mesh_sculpt_blur_mask (sculpt, 3);
	g_assert_cmpfloat_with_epsilon (mask_sum (sculpt), sum, sum * 0.25);
	lrg_mesh_sculpt_undo (sculpt);
	lrg_mesh_sculpt_undo (sculpt);
	lrg_mesh_sculpt_undo (sculpt);
	g_assert_cmpfloat (mask_sum (sculpt), ==, sum);
	lrg_mesh_sculpt_invert_mask (sculpt);
	g_assert_cmpfloat_with_epsilon (mask_sum (sculpt), lrg_mesh_data_get_n_vertices (ball) - sum, 1e-3);
	lrg_mesh_sculpt_invert_mask (sculpt);

	/* a closed plate on the ball */
	shell = lrg_mesh_sculpt_extract_mask (sculpt, 0.1f, &error);
	g_assert_no_error (error);
	piece = lrg_mesh_sculpt_new (shell, &error);
	g_assert_no_error (error);
	assert_manifold (piece, FALSE);
	{
		gfloat min[3];
		gfloat max[3];

		lrg_mesh_data_get_bounds (shell, min, max);
		g_assert_cmpfloat_with_epsilon (max[0], 1.1f, 1e-3);
		g_assert_cmpfloat (min[0], >, 0.8f);
		g_assert_cmpfloat (lrg_mesh_data_get_volume (shell), >, 0.05);
	}

	/* sets from the mask, back to a mask, and a brush that stays on one */
	n = lrg_mesh_sculpt_face_set_from_mask (sculpt, 7);
	g_assert_cmpuint (n, >, 100);
	g_assert_cmpuint (lrg_mesh_sculpt_face_set_from_mask (sculpt, 7), ==, 0);
	g_assert_nonnull (lrg_mesh_sculpt_get_face_sets (sculpt, &n_triangles));
	g_assert_cmpuint (n_triangles, ==, lrg_mesh_data_get_n_triangles (ball));
	lrg_mesh_sculpt_clear_mask (sculpt);
	lrg_mesh_sculpt_mask_face_set (sculpt, 7, 1.0f);
	g_assert_cmpfloat_with_epsilon (mask_sum (sculpt), sum, 8.0);
	lrg_mesh_sculpt_clear_mask (sculpt);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_INFLATE, "one-set", TRUE, "radius", 1.5f, NULL);
	n = lrg_mesh_sculpt_apply (sculpt, side, NULL);
	g_assert_cmpuint (n, >, 20);
	g_assert_cmpuint (n, <, (guint) sum);
	assert_sound (sculpt);
}

/* A file of this test's own in the temporary folder: another run of the
 * tests, or another user's, has its own. */
static gchar *
temp_file (const gchar *tmpl)
{
	g_autoptr(GError) error = NULL;
	gchar            *path = NULL;
	gint              fd = g_file_open_tmp (tmpl, &path, &error);

	g_assert_no_error (error);
	g_close (fd, NULL);
	return path;
}

static void
test_save (void)
{
	g_autoptr(LrgMeshData)   ball = new_loaded_ball (100);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSculpt) loaded = NULL;
	g_autoptr(GBytes)        small = NULL;
	g_autoptr(GBytes)        whole = NULL;
	g_autoptr(GBytes)        wrong = NULL;
	g_autoptr(GError)        error = NULL;
	g_autoptr(GRand)         rand = g_rand_new_with_seed (3);
	LrgSculptSettings       *settings = lrg_mesh_sculpt_get_settings (sculpt);
	const gfloat             top[3] = { 0, 1, 0 };
	guint                    i;

	/* a dent: a few kilobytes, whatever the mesh */
	g_object_set (settings, "radius", 0.15f, "strength", -1.0f, NULL);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	small = lrg_mesh_sculpt_save (sculpt, ball);
	g_test_message ("a dent in %u vertices: %" G_GSIZE_FORMAT " bytes", lrg_mesh_data_get_n_vertices (ball),
	                g_bytes_get_size (small));
	g_assert_cmpuint (g_bytes_get_size (small), <, 12000);
	loaded = lrg_mesh_sculpt_new_from_bytes (small, ball, &error);
	g_assert_no_error (error);
	assert_same (lrg_mesh_sculpt_get_mesh (sculpt), lrg_mesh_sculpt_get_mesh (loaded));
	g_clear_object (&loaded);
	g_assert_null (lrg_mesh_sculpt_new_from_bytes (small, NULL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_clear_error (&error);

	/* everything after detail, sets and colours, and strokes go on alike */
	g_object_set (settings, "detail", 0.02f, "strength", 1.0f, "face-set", 3, "color-g", 0.0f, NULL);
	for (i = 0; i < 40; i++)
	{
		gfloat at[3];

		random_point (rand, at);
		g_object_set (settings, "brush", (gint[4]) { 0, LRG_SCULPT_BRUSH_FACE_SET, LRG_SCULPT_BRUSH_PAINT,
		                                             LRG_SCULPT_BRUSH_CREASE }[i % 4], NULL);
		lrg_mesh_sculpt_apply (sculpt, at, NULL);
	}
	whole = lrg_mesh_sculpt_save (sculpt, NULL);
	loaded = lrg_mesh_sculpt_new_from_bytes (whole, NULL, &error);
	g_assert_no_error (error);
	assert_sound (loaded);
	assert_same (lrg_mesh_sculpt_get_mesh (sculpt), lrg_mesh_sculpt_get_mesh (loaded));
	for (i = 0; i < 20; i++)
	{
		gfloat at[3];

		random_point (rand, at);
		g_object_set (settings, "brush", i, NULL);
		if (i == LRG_SCULPT_BRUSH_GRAB || i == LRG_SCULPT_BRUSH_ELASTIC_GRAB || i == LRG_SCULPT_BRUSH_SNAKE_HOOK ||
		    i == LRG_SCULPT_BRUSH_THUMB)
			continue;
		lrg_mesh_sculpt_apply (sculpt, at, NULL);
		if (lrg_mesh_sculpt_get_last_stroke (sculpt) != NULL)
			lrg_mesh_sculpt_apply_stroke (loaded, lrg_mesh_sculpt_get_last_stroke (sculpt));
	}
	assert_same (lrg_mesh_sculpt_get_mesh (sculpt), lrg_mesh_sculpt_get_mesh (loaded));
	assert_same_values (lrg_mesh_sculpt_get_face_sets (sculpt, NULL), 4 * sculpt->core->mesh->n_indices / 3,
	                    lrg_mesh_sculpt_get_face_sets (loaded, NULL), 4 * loaded->core->mesh->n_indices / 3);

	/* a plain mesh file */
	{
		g_autofree gchar      *path = temp_file ("lrg-test-sculpt-XXXXXX.rmesh");
		g_autoptr(LrgMeshData) again = NULL;

		{
			g_autoptr(GBytes)      packed = lrg_mesh_data_to_bytes (ball);
			g_autoptr(LrgMeshData) unpacked = lrg_mesh_data_new_from_bytes (packed, &error);

			g_assert_no_error (error);
			g_assert_cmpuint (lrg_mesh_data_get_n_triangles (unpacked), ==, lrg_mesh_data_get_n_triangles (ball));
		}
		g_assert_true (lrg_mesh_data_save_to_file (ball, path, &error));
		again = lrg_mesh_data_new_from_file (path, &error);
		g_assert_no_error (error);
		assert_same (ball, again);
		g_remove (path);
		g_assert_null (lrg_mesh_data_new_from_file (path, &error));
		g_assert_nonnull (error);
	}
}

/* ==========================================================================
 * Presets
 * ========================================================================== */

static void
test_settings (void)
{
	static const gchar *const bad[] = {
		"radius: big", "radius: -1", "strength: 2", "brush: hammer", "falloff: 3x", "symmetry: x+q",
		"pressure-curve: \"0, 2\"", "pressure-curve: \"0\"", "pressure-curve: \"0,,1\"", "unknown: 1", "- a", "spacing: 0",
		"radial-count: 0", "radial-count: 1000", "detail: .nan", "color-r: 1e99", "front-only: maybe", "{", NULL
	};
	g_autoptr(LrgSculptSettings) settings = lrg_sculpt_settings_new_for_brush (LRG_SCULPT_BRUSH_CLAY_STRIPS);
	g_autoptr(LrgSculptSettings) again = NULL;
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *text = NULL;
	g_autofree gchar            *second = NULL;
	g_autofree gchar            *directory = g_dir_make_tmp ("lrg-sculpt-XXXXXX", NULL);
	g_autofree gchar            *preset = g_build_filename (directory, "bark.yaml", NULL);
	g_autofree gchar            *picture = g_build_filename (directory, "bark.png", NULL);
	guint                        i;
	guint                        width;

	g_object_set (settings, "name", "Bark: \"rough\"", "radius", 0.125f, "symmetry", 5, "front-only", TRUE,
	              "pressure-curve", "0, 0.25, 1", "detail", 0.01f, "detail-mode", LRG_SCULPT_DETAIL_REFINE,
	              "alpha", "bark.png", "radial-count", 6, NULL);
	text = lrg_sculpt_settings_save_to_data (settings, NULL, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (text, "clay-strips"));
	again = lrg_sculpt_settings_new_from_data (text, -1, &error);
	g_assert_no_error (error);
	second = lrg_sculpt_settings_save_to_data (again, NULL, &error);
	g_assert_cmpstr (text, ==, second);
	g_assert_cmpfloat (again->curve[1], ==, 0.25f);
	g_assert_cmpuint (again->symmetry, ==, 5);

	for (i = 0; bad[i] != NULL; i++)
	{
		g_assert_null (lrg_sculpt_settings_new_from_data (bad[i], -1, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_clear_error (&error);
	}

	/* the picture next to the file */
	g_assert_true (lrg_sculpt_settings_save_to_file (settings, preset, &error));
	g_assert_null (lrg_sculpt_settings_new_from_file (preset, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	{
		g_autoptr(GrlColor) grey = grl_color_new (128, 128, 128, 255);
		g_autoptr(GrlImage) image = grl_image_new_color (16, 8, grey);

		g_assert_true (grl_image_export (image, picture));
	}
	g_clear_object (&again);
	again = lrg_sculpt_settings_new_from_file (preset, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sculpt_settings_get_alpha (again, NULL, &width)[5], ==, 128);
	g_assert_cmpuint (width, ==, 16);
	/* and by name, for a brush that has none yet */
	g_clear_object (&again);
	again = lrg_sculpt_settings_new ();
	g_assert_true (lrg_sculpt_settings_load_alpha (again, directory, &error));
	g_assert_null (lrg_sculpt_settings_get_alpha (again, NULL, NULL));
	g_object_set (again, "alpha", "bark.png", NULL);
	g_assert_true (lrg_sculpt_settings_load_alpha (again, directory, &error));
	g_assert_no_error (error);
	g_assert_nonnull (lrg_sculpt_settings_get_alpha (again, NULL, &width));
	g_assert_cmpuint (width, ==, 16);
	g_remove (preset);
	g_remove (picture);
	g_rmdir (directory);
}

/* A full mask stops every brush; the box of a stroke holds its dabs. */
static void
test_fill_and_bounds (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (24, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	const gfloat             top[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                   min[3];
	gfloat                   max[3];

	lrg_mesh_sculpt_set_radius (sculpt, 0.25f);
	lrg_mesh_sculpt_fill_mask (sculpt, 1.0f);
	lrg_mesh_sculpt_stroke (sculpt, top, 3);
	g_assert_cmpfloat (lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL)[1], ==, 1.0f);
	lrg_mesh_sculpt_fill_mask (sculpt, 0.0f);
	lrg_mesh_sculpt_stroke (sculpt, top, 3);
	g_assert_cmpfloat (lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL)[1], >, 1.0f);
	g_assert_nonnull (lrg_mesh_sculpt_get_last_stroke (sculpt));
	g_assert_true (lrg_sculpt_stroke_get_bounds (lrg_mesh_sculpt_get_last_stroke (sculpt), min, max));
	g_assert_cmpfloat_with_epsilon (min[1], 0.75f, 0.01f);
	g_assert_cmpfloat_with_epsilon (max[0], 0.25f, 0.01f);
	/* the mask comes back with undo, and stops them again */
	g_assert_true (lrg_mesh_sculpt_undo (sculpt));
	g_assert_true (lrg_mesh_sculpt_undo (sculpt));
	lrg_mesh_sculpt_stroke (sculpt, top, 3);
	g_assert_cmpfloat (lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), NULL)[1], ==, 1.0f);
	assert_sound (sculpt);
}

/* ==========================================================================
 * Hostile input
 * ========================================================================== */

static void
test_broken_bytes (void)
{
	g_autoptr(LrgMeshData)   ball = new_loaded_ball (6);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(GBytes)        mesh_bytes = NULL;
	g_autoptr(GBytes)        stroke_bytes = NULL;
	g_autoptr(GRand)         rand = g_rand_new_with_seed (11);
	const gfloat             top[3] = { 0, 1, 0 };
	guint                    read = 0;
	guint                    i;

	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_FACE_SET);
	lrg_mesh_sculpt_set_radius (sculpt, 0.8f);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "pressure-curve", "0, 1", NULL);
	mesh_bytes = lrg_mesh_sculpt_save (sculpt, NULL);
	stroke_bytes = lrg_sculpt_stroke_to_bytes (lrg_mesh_sculpt_get_last_stroke (sculpt));
	for (i = 0; i < 20000; i++)
	{
		GBytes            *from = i % 2 == 0 ? mesh_bytes : stroke_bytes;
		gsize              n = g_bytes_get_size (from);
		g_autofree guint8 *data = (guint8 *) g_memdup2 (g_bytes_get_data (from, NULL), n);
		g_autoptr(GBytes)  bytes = NULL;
		guint              k;

		for (k = (guint) g_rand_int_range (rand, 1, 4); k > 0; k--)
			data[g_rand_int_range (rand, 0, i % 4 < 2 ? (gint) MIN (n, 200) : (gint) n)] =
				(guint8) g_rand_int_range (rand, 0, 256);
		bytes = g_bytes_new (data, i % 5 == 0 ? (gsize) g_rand_int_range (rand, 0, (gint) n) : n);
		if (i % 2 == 0)
		{
			g_autoptr(LrgMeshSculpt) loaded = lrg_mesh_sculpt_new_from_bytes (bytes, NULL, NULL);

			if (loaded != NULL)
			{
				assert_sound (loaded);
				read++;
			}
		}
		else
		{
			g_autoptr(LrgSculptStroke) stroke = lrg_sculpt_stroke_new_from_bytes (bytes, NULL);

			if (stroke != NULL)
			{
				lrg_mesh_sculpt_apply_stroke (sculpt, stroke);
				read++;
			}
		}
	}
	g_test_message ("%u of 20000 could be read", read);
	assert_sound (sculpt);
}

/* Meshes nobody should make: triangles without area, twice the same one,
 * three at an edge, one long needle, loose vertices, huge coordinates. */
static void
test_degenerate (void)
{
	g_autoptr(LrgMeshData)   mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)   empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshSculpt) sculpt = NULL;
	g_autoptr(GError)        error = NULL;
	g_autoptr(GRand)         rand = g_rand_new_with_seed (13);
	LrgSculptSettings       *settings;
	guint                    i;

	g_assert_null (lrg_mesh_sculpt_new (empty, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	for (i = 0; i < 40; i++)
		lrg_mesh_data_add_vertex (mesh, (gfloat) (i % 7) * 0.3f, (gfloat) (i % 5) * 0.2f, (gfloat) (i % 3) * 0.1f);
	lrg_mesh_data_add_vertex (mesh, 1e5f, 0, 0);
	lrg_mesh_data_add_vertex (mesh, -0.0f, 0.0f, -0.0f);
	for (i = 0; i < 300; i++)
	{
		guint a = (guint) g_rand_int_range (rand, 0, 38);

		lrg_mesh_data_add_triangle (mesh, a, (guint) g_rand_int_range (rand, 0, 42), i % 9 == 0 ? a : a + 1);
	}
	sculpt = lrg_mesh_sculpt_new (mesh, &error);
	g_assert_no_error (error);
	assert_sound (sculpt);
	settings = lrg_mesh_sculpt_get_settings (sculpt);
	for (i = 0; i < 300; i++)
	{
		gfloat at[6];
		guint  k;

		for (k = 0; k < 6; k++)
			at[k] = (gfloat) g_rand_double_range (rand, -1.0, 2.0);
		g_object_set (settings, "brush", (gint) (i % LRG_SCULPT_N_BRUSHES), "radius", 0.5f, "strength", 1.0f,
		              "detail", i % 2 == 0 ? 0.1f : 0.0f, "max-vertices", 3000, NULL);
		lrg_mesh_sculpt_apply (sculpt, at, at + 3);
		if (i % 20 == 0)
			assert_sound (sculpt);
	}
	/* rays from everywhere, also along an axis and with no direction */
	for (i = 0; i < 100; i++)
	{
		LrgMeshPoint point;
		gfloat       from[3] = { 0, 0, 0 };
		gfloat       to[3] = { i % 3 == 0, i % 3 == 1, i % 5 == 1 };

		lrg_mesh_sculpt_ray_cast (sculpt, from, to, &point);
	}
	while (lrg_mesh_sculpt_undo (sculpt))
		;
	assert_sound (sculpt);
}

/* The tree of leaves finds what looking at every triangle finds. */
static void
test_ray (void)
{
	g_autoptr(LrgMeshData)    ball = new_ball (80, FALSE);
	g_autoptr(LrgMeshSculpt)  sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GRand)          rand = g_rand_new_with_seed (21);
	guint                     i;

	lrg_mesh_sculpt_set_radius (sculpt, 0.4f);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "detail", 0.03f, NULL);
	for (i = 0; i < 40; i++)
	{
		gfloat at[3];

		random_point (rand, at);
		lrg_mesh_sculpt_apply (sculpt, at, NULL);
	}
	surface = lrg_mesh_surface_new (lrg_mesh_sculpt_get_mesh (sculpt), NULL, NULL);
	for (i = 0; i < 2000; i++)
	{
		gfloat       from[3];
		gfloat       to[3];
		LrgMeshPoint a;
		LrgMeshPoint b;
		gint         k;

		random_point (rand, from);
		random_point (rand, to);
		for (k = 0; k < 3; k++)
		{
			from[k] *= 3.0f;
			to[k] = to[k] * 0.7f - from[k];
		}
		g_assert_true (lrg_mesh_sculpt_ray_cast (sculpt, from, to, &a));
		g_assert_true (lrg_mesh_surface_ray_cast (surface, from, to, G_MAXFLOAT, &b));
		g_assert_cmpfloat_with_epsilon (a.distance, b.distance, 1e-4);
	}
}

/* ==========================================================================
 * Levels
 * ========================================================================== */

/* Largest distance of the vertices of two meshes with the same numbers. */
static gfloat
farthest (const LrgMeshData *a,
          const LrgMeshData *b)
{
	const gfloat *p = lrg_mesh_data_get_positions (a, NULL);
	const gfloat *q = lrg_mesh_data_get_positions (b, NULL);
	gfloat        most = 0.0f;
	guint         i;

	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (a), ==, lrg_mesh_data_get_n_vertices (b));
	for (i = 0; i < lrg_mesh_data_get_n_vertices (a); i++)
		most = MAX (most, sqrtf ((p[i * 3] - q[i * 3]) * (p[i * 3] - q[i * 3]) +
		                         (p[i * 3 + 1] - q[i * 3 + 1]) * (p[i * 3 + 1] - q[i * 3 + 1]) +
		                         (p[i * 3 + 2] - q[i * 3 + 2]) * (p[i * 3 + 2] - q[i * 3 + 2])));
	return most;
}

static void
test_multires (void)
{
	g_autoptr(LrgMeshData)     ball = new_ball (10, TRUE);
	g_autoptr(LrgMeshMultires) levels = lrg_mesh_multires_new (ball, TRUE, NULL);
	g_autoptr(LrgMeshData)     plain = NULL;
	g_autoptr(LrgMeshData)     warts = NULL;
	g_autoptr(LrgMeshData)     again = NULL;
	g_autoptr(LrgMeshData)     pulled = NULL;
	g_autoptr(LrgMeshBaker)    baker = NULL;
	g_autoptr(GrlImage)        normals = NULL;
	g_autoptr(GrlImage)        heights = NULL;
	g_autoptr(GError)          error = NULL;
	LrgMeshSculpt             *sculpt;
	const gfloat               wart[3] = { 0.0f, 0.95f, 0.0f };
	const gfloat               side[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat               out[3] = { 0.8f, 0.0f, 0.0f };
	guint                      i;

	for (i = 0; i < 3; i++)
		g_assert_true (lrg_mesh_multires_add_level (levels, &error));
	g_assert_cmpuint (lrg_mesh_multires_get_n_levels (levels), ==, 4);
	g_assert_cmpuint (lrg_mesh_multires_get_level (levels), ==, 3);
	plain = lrg_mesh_multires_get_mesh (levels, 3, &error);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (plain), ==, lrg_mesh_data_get_n_triangles (ball) * 64);

	/* small warts on top and at the side, on the finest level */
	sculpt = lrg_mesh_multires_get_sculpt (levels);
	lrg_mesh_sculpt_set_radius (sculpt, 0.12f);
	lrg_mesh_sculpt_set_strength (sculpt, 1.0f);
	for (i = 0; i < 6; i++)
	{
		lrg_mesh_sculpt_apply (sculpt, wart, NULL);
		lrg_mesh_sculpt_apply (sculpt, side, NULL);
	}
	warts = lrg_mesh_multires_get_mesh (levels, 3, &error);
	g_assert_cmpfloat (farthest (plain, warts), >, 0.03f);

	/* down and up without doing anything loses nothing */
	g_assert_true (lrg_mesh_multires_set_level (levels, 0, &error));
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (lrg_mesh_multires_get_sculpt (levels))),
	                  ==, lrg_mesh_data_get_n_triangles (ball));
	g_assert_true (lrg_mesh_multires_set_level (levels, 3, &error));
	again = lrg_mesh_multires_get_mesh (levels, 3, &error);
	g_assert_cmpfloat (farthest (warts, again), <, 1e-5f);

	/* pulling the side out on the coarsest level takes its wart along and
	 * leaves the other where it is */
	g_assert_true (lrg_mesh_multires_set_level (levels, 0, &error));
	sculpt = lrg_mesh_multires_get_sculpt (levels);
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_GRAB);
	lrg_mesh_sculpt_set_radius (sculpt, 0.9f);
	lrg_mesh_sculpt_apply (sculpt, side, out);
	pulled = lrg_mesh_multires_get_mesh (levels, 3, &error);
	g_assert_no_error (error);
	{
		g_autoptr(LrgMeshMultires) other = lrg_mesh_multires_new (ball, TRUE, NULL);
		g_autoptr(LrgMeshData)     bare = NULL;
		gfloat                     high = 0.0f;
		const gfloat              *p;
		const gfloat              *q;

		for (i = 0; i < 3; i++)
			lrg_mesh_multires_add_level (other, NULL);
		lrg_mesh_multires_set_level (other, 0, NULL);
		sculpt = lrg_mesh_multires_get_sculpt (other);
		lrg_mesh_sculpt_set_settings (sculpt, lrg_mesh_sculpt_get_settings (lrg_mesh_multires_get_sculpt (levels)));
		lrg_mesh_sculpt_apply (sculpt, side, out);
		bare = lrg_mesh_multires_get_mesh (other, 3, NULL);
		p = lrg_mesh_data_get_positions (pulled, NULL);
		q = lrg_mesh_data_get_positions (bare, NULL);
		for (i = 0; i < lrg_mesh_data_get_n_vertices (bare); i++)
			if (q[i * 3] > 1.0f)
				high = MAX (high, p[i * 3] - q[i * 3]);
		/* as high as it was made */
		g_assert_cmpfloat_with_epsilon (high, farthest (plain, warts), 0.02);
	}

	/* the difference as textures for the second level */
	baker = lrg_mesh_multires_create_baker (levels, 1, &error);
	g_assert_no_error (error);
	lrg_mesh_baker_set_size (baker, 128, 64);
	normals = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_NORMAL, &error);
	g_assert_no_error (error);
	heights = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_HEIGHT, &error);
	g_assert_no_error (error);
	{
		gsize         n;
		const guint8 *pixels = grl_image_get_pixels (heights, &n);
		guint8        low = 255;
		guint8        high = 0;

		for (i = 0; i < 128 * 64; i++)
		{
			low = MIN (low, pixels[i * (n / (128 * 64))]);
			high = MAX (high, pixels[i * (n / (128 * 64))]);
		}
		g_assert_cmpuint (high - low, >, 15);
	}

	/* what cannot be */
	g_assert_false (lrg_mesh_multires_set_level (levels, 4, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_clear_error (&error);
	sculpt = lrg_mesh_multires_get_sculpt (levels);
	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "brush", LRG_SCULPT_BRUSH_DRAW, "detail", 0.02f, NULL);
	lrg_mesh_sculpt_apply (sculpt, side, NULL);
	g_assert_false (lrg_mesh_multires_set_level (levels, 1, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_assert_cmpuint (lrg_mesh_multires_get_level (levels), ==, 1);
	g_assert_nonnull (lrg_mesh_multires_get_sculpt (levels));
}

/* ==========================================================================
 * Times
 * ========================================================================== */

static void
test_speed (void)
{
	static const guint rows[2] = { 224, 707 };
	guint              i;

	if (!g_test_perf ())
	{
		g_test_skip ("run with -m perf");
		return;
	}
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgMeshData) ball = new_ball (rows[i], FALSE);
		guint                  threads;

		for (threads = 1; threads <= 8; threads *= 8)
		{
			g_autoptr(LrgMeshSculpt) sculpt = NULL;
			LrgSculptSettings       *settings;
			g_autoptr(GTimer)        timer = g_timer_new ();
			gint                     which;

			sculpt = lrg_mesh_sculpt_new (ball, NULL);
			lrg_mesh_sculpt_set_n_threads (sculpt, threads);
			g_print ("# %u vertices, %u threads: start %.0f ms\n", lrg_mesh_data_get_n_vertices (ball), threads,
			         1000.0 * g_timer_elapsed (timer, NULL));
			settings = lrg_mesh_sculpt_get_settings (sculpt);
			for (which = 0; which < 6; which++)
			{
				static const gchar *names[6] = { "draw r 0.05", "draw r 0.2", "smooth r 0.2", "grab r 0.2",
				                                 "clay-strips r 0.2", "draw r 0.05 detail" };
				gdouble             worst = 0.0;
				gdouble             total = 0.0;
				gsize               touched = 0;
				guint               k;

				g_object_set (settings, "brush", (gint[6]) { 0, 0, 2, 5, LRG_SCULPT_BRUSH_CLAY_STRIPS, 0 }[which],
				              "radius", which == 0 || which == 5 ? 0.05f : 0.2f,
				              "detail", which == 5 ? (i == 0 ? 0.01f : 0.003f) : 0.0f, NULL);
				lrg_mesh_sculpt_begin_stroke (sculpt);
				for (k = 0; k < 50; k++)
				{
					gfloat  at[3] = { cosf ((gfloat) k * 0.02f), 0.0f, sinf ((gfloat) k * 0.02f) };
					gfloat  step[3] = { 0.0f, 0.001f, 0.0f };
					gdouble time;

					g_timer_start (timer);
					touched += lrg_mesh_sculpt_apply (sculpt, at, step);
					time = 1000.0 * g_timer_elapsed (timer, NULL);
					worst = MAX (worst, time);
					total += time;
				}
				g_timer_start (timer);
				lrg_mesh_sculpt_end_stroke (sculpt);
				g_print ("#   %-20s %7u points a dab  %6.2f ms, worst %6.2f, end %6.2f", names[which],
				         (guint) (touched / 50), total / 50, worst, 1000.0 * g_timer_elapsed (timer, NULL));
				g_timer_start (timer);
				lrg_mesh_sculpt_undo (sculpt);
				g_print (", undo %6.2f\n", 1000.0 * g_timer_elapsed (timer, NULL));
			}
			g_timer_start (timer);
			for (which = 0; which < 1000; which++)
			{
				LrgMeshPoint point;
				const gfloat from[3] = { 3.0f, (gfloat) which * 0.001f, 0.5f };
				const gfloat to[3] = { -3.0f, -(gfloat) which * 0.001f, -0.4f };

				lrg_mesh_sculpt_ray_cast (sculpt, from, to, &point);
			}
			g_print ("#   ray %.3f ms\n", g_timer_elapsed (timer, NULL));
		}
	}
}

/* ==========================================================================
 * One stroke, many brushes
 * ========================================================================== */

/* Does the last stroke of @sculpt again on @base, through bytes. */
static void
assert_replays (LrgMeshSculpt     *sculpt,
                const LrgMeshData *base)
{
	g_autoptr(LrgMeshSculpt)   other = lrg_mesh_sculpt_new (base, NULL);
	g_autoptr(LrgSculptStroke) stroke = NULL;
	g_autoptr(GBytes)          bytes = NULL;
	g_autoptr(GError)          error = NULL;

	bytes = lrg_sculpt_stroke_to_bytes (lrg_mesh_sculpt_get_last_stroke (sculpt));
	stroke = lrg_sculpt_stroke_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_sculpt_apply_stroke (other, stroke));
	assert_same (lrg_mesh_sculpt_get_mesh (sculpt), lrg_mesh_sculpt_get_mesh (other));
}

/* A hand that lets go and takes hold again before the stroke ends holds
 * other points: a replay must know. */
static void
test_hold_again (void)
{
	static const gint        brushes[] = { LRG_SCULPT_BRUSH_THUMB, LRG_SCULPT_BRUSH_TWIST, LRG_SCULPT_BRUSH_ELASTIC_GRAB };
	static const gfloat      first[] = { 0.0f, 1.0f, 0.0f, 0.2f, 1.0f, 0.0f, 0.2f, 1.0f, 0.2f };
	static const gfloat      second[] = { 1.0f, 0.0f, 0.0f, 1.0f, 0.2f, 0.0f, 1.0f, 0.2f, 0.2f };
	g_autoptr(LrgMeshData)   ball = new_ball (32, FALSE);
	guint                    i;

	for (i = 0; i < G_N_ELEMENTS (brushes); i++)
	{
		g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);

		g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "brush", brushes[i], "radius", 0.4f, "strength", 1.0f, NULL);
		lrg_mesh_sculpt_begin_stroke (sculpt);
		lrg_mesh_sculpt_stroke (sculpt, first, G_N_ELEMENTS (first));
		lrg_mesh_sculpt_stroke (sculpt, second, G_N_ELEMENTS (second));
		/* and from the same place once more */
		lrg_mesh_sculpt_stroke (sculpt, second, G_N_ELEMENTS (second));
		lrg_mesh_sculpt_end_stroke (sculpt);
		assert_replays (sculpt, ball);
	}
}

/* Two brushes that were never changed are still two brushes. */
static void
test_change_brush (void)
{
	g_autoptr(LrgMeshData)       ball = new_ball (32, FALSE);
	g_autoptr(LrgMeshSculpt)     sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgSculptSettings) draw = lrg_sculpt_settings_new_for_brush (LRG_SCULPT_BRUSH_DRAW);
	g_autoptr(LrgSculptSettings) crease = lrg_sculpt_settings_new_for_brush (LRG_SCULPT_BRUSH_CREASE);
	const gfloat                 top[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                 side[3] = { 1.0f, 0.0f, 0.0f };

	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_set_settings (sculpt, draw);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	lrg_mesh_sculpt_set_settings (sculpt, crease);
	lrg_mesh_sculpt_apply (sculpt, side, NULL);
	lrg_mesh_sculpt_end_stroke (sculpt);
	assert_replays (sculpt, ball);
}

/* Colours that began after vertices were recorded go away with an undo. */
static void
test_paint_after_detail (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (24, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	LrgSculptSettings       *settings = lrg_mesh_sculpt_get_settings (sculpt);
	g_autoptr(LrgMeshData)   painted = NULL;
	const gfloat             top[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat            *colors;
	gsize                    n;
	gsize                    i;

	g_object_set (settings, "radius", 0.4f, "strength", 1.0f, "detail", 0.3f, "color-g", 0.0f, "color-b", 0.0f, NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (sculpt)), <,
	                  lrg_mesh_data_get_n_vertices (ball));
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_PAINT, NULL);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	lrg_mesh_sculpt_end_stroke (sculpt);
	painted = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));

	g_assert_true (lrg_mesh_sculpt_undo (sculpt));
	assert_sound (sculpt);
	colors = (const gfloat *) sculpt->core->mesh->attrs[LRG_MESH_ATTRIBUTE_COLOR];
	n = (gsize) sculpt->core->mesh->n_vertices * 4;
	for (i = 0; i < n; i++)
		g_assert_cmpfloat (colors[i], ==, 1.0f);
	g_assert_true (lrg_mesh_sculpt_redo (sculpt));
	assert_same (lrg_mesh_sculpt_get_mesh (sculpt), painted);
}

/* What a game checks and sets before it does a stranger's stroke. */
static void
test_strangers_stroke (void)
{
	g_autoptr(LrgMeshData)       ball = new_ball (12, FALSE);
	g_autoptr(LrgMeshSculpt)     theirs = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSculpt)     ours = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgSculptStroke)   stroke = NULL;
	g_autoptr(LrgSculptSettings) brush = NULL;
	LrgSculptSettings           *settings = lrg_mesh_sculpt_get_settings (theirs);
	const gfloat                 top[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                 up[3] = { 0.0f, 0.5f, 0.0f };
	gfloat                       min[3];
	gfloat                       max[3];
	guint                        count = 0;

	g_object_set (settings, "radius", 0.2f, "detail", 0.004f, "radial-count", 3, NULL);
	lrg_mesh_sculpt_begin_stroke (theirs);
	lrg_mesh_sculpt_apply (theirs, top, NULL);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_ELASTIC_GRAB, NULL);
	lrg_mesh_sculpt_apply (theirs, top, up);
	lrg_mesh_sculpt_end_stroke (theirs);
	stroke = g_object_ref (lrg_mesh_sculpt_get_last_stroke (theirs));

	g_assert_cmpuint (lrg_sculpt_stroke_get_n_brushes (stroke), ==, 2);
	g_assert_null (lrg_sculpt_stroke_get_brush (stroke, 2));
	brush = lrg_sculpt_stroke_get_brush (stroke, 0);
	g_object_get (brush, "radial-count", &count, NULL);
	g_assert_cmpuint (count, ==, 3);
	/* elastic grab reaches farther than its radius */
	g_assert_true (lrg_sculpt_stroke_get_bounds (stroke, min, max));
	g_assert_cmpfloat_with_epsilon (min[0], -0.6f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (max[1], 2.1f, 1e-5f);

	lrg_mesh_sculpt_set_max_vertices (ours, 1000);
	lrg_mesh_sculpt_apply_stroke (ours, stroke);
	assert_sound (ours);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (theirs)), >, 5000);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (ours)), <=, 1001);
}

/* What is written can be read, however often the brush changed on the way. */
static void
test_long_stroke (void)
{
	enum { CHANGES = 5000 };
	g_autoptr(LrgMeshData)     ball = new_ball (12, FALSE);
	g_autoptr(LrgMeshSculpt)   theirs = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSculpt)   ours = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgSculptStroke) stroke = NULL;
	g_autoptr(GBytes)          bytes = NULL;
	g_autoptr(GError)          error = NULL;
	LrgSculptSettings         *settings = lrg_mesh_sculpt_get_settings (theirs);
	guint                      i;

	lrg_mesh_sculpt_begin_stroke (theirs);
	for (i = 0; i < CHANGES; i++)
	{
		const gfloat a = (gfloat) i * 0.01f;
		const gfloat at[3] = { sinf (a), cosf (a), 0.0f };

		g_object_set (settings, "radius", 0.1f + (gfloat) (i % 7) * 0.01f, "strength", 0.1f, NULL);
		lrg_mesh_sculpt_apply (theirs, at, NULL);
	}
	lrg_mesh_sculpt_end_stroke (theirs);
	g_assert_cmpuint (lrg_sculpt_stroke_get_n_brushes (lrg_mesh_sculpt_get_last_stroke (theirs)), ==, CHANGES);
	bytes = lrg_sculpt_stroke_to_bytes (lrg_mesh_sculpt_get_last_stroke (theirs));
	stroke = lrg_sculpt_stroke_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sculpt_stroke_get_n_brushes (stroke), ==, CHANGES);
	lrg_mesh_sculpt_apply_stroke (ours, stroke);
	g_assert_cmpmem (lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (theirs), NULL),
	                 (gsize) lrg_mesh_data_get_n_vertices (ball) * 12,
	                 lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (ours), NULL),
	                 (gsize) lrg_mesh_data_get_n_vertices (ball) * 12);
}

/* A difference is only read with the mesh it was taken from, uvs and all. */
static void
test_other_base (void)
{
	g_autoptr(LrgMeshData)   ball = new_loaded_ball (12);
	g_autoptr(LrgMeshData)   other = lrg_mesh_data_copy (ball);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSculpt) loaded = NULL;
	g_autoptr(GBytes)        bytes = NULL;
	g_autoptr(GError)        error = NULL;
	const gfloat             top[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat             uv[2] = { 0.123f, 0.456f };

	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	bytes = lrg_mesh_sculpt_save (sculpt, ball);
	loaded = lrg_mesh_sculpt_new_from_bytes (bytes, other, &error);
	g_assert_no_error (error);
	g_assert_nonnull (loaded);
	lrg_mesh_data_set_vertex (other, LRG_MESH_ATTRIBUTE_UV, 5, uv);
	g_assert_null (lrg_mesh_sculpt_new_from_bytes (bytes, other, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
}

/* The parts the GPU gets have 16 bit indices, also in the middle of a
 * stroke that adds a great many triangles to one of them. */
static void
test_leaves_in_stroke (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (12, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSculpt) fresh = NULL;
	const gfloat             top[3] = { 0.0f, 1.0f, 0.0f };
	guint                    i;

	g_object_set (lrg_mesh_sculpt_get_settings (sculpt), "radius", 0.6f, "detail", 0.004f, NULL);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (sculpt)), >, 100000);
	for (i = 0; i < sculpt->core->leaves->len; i++)
		g_assert_cmpuint (((const ScLeaf *) g_ptr_array_index (sculpt->core->leaves, i))->tris.n, <=, 21845);
	assert_sound (sculpt);
	lrg_mesh_sculpt_end_stroke (sculpt);
	assert_sound (sculpt);
	g_assert_true (lrg_mesh_sculpt_undo (sculpt));
	assert_sound (sculpt);
	fresh = lrg_mesh_sculpt_new (ball, NULL);
	assert_same (lrg_mesh_sculpt_get_mesh (sculpt), lrg_mesh_sculpt_get_mesh (fresh));
}

/* A cancelled stroke leaves the shape, the steps before it and those that can
 * be done again as they were. */
static void
test_cancel (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (32, FALSE);
	g_autoptr(LrgMeshSculpt) sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autofree gfloat       *flat = NULL;
	g_autofree gfloat       *up = NULL;
	const gfloat             top[3] = { 0, 1, 0 };
	const gfloat             side[3] = { 1, 0, 0 };
	const gfloat            *p;
	guint64                  revision;
	gsize                    n = 0;
	gsize                    m = 0;
	guint                    i;

	lrg_mesh_sculpt_set_radius (sculpt, 0.4f);
	p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), &n);
	flat = g_memdup2 (p, n * sizeof (gfloat));
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), &n);
	up = g_memdup2 (p, n * sizeof (gfloat));
	g_assert_true (lrg_mesh_sculpt_undo (sculpt));

	for (i = 0; i < 2; i++)
	{
		revision = lrg_mesh_sculpt_get_revision (sculpt);
		lrg_mesh_sculpt_begin_stroke (sculpt);
		/* the second one touches nothing */
		if (i == 0)
			g_assert_cmpuint (lrg_mesh_sculpt_apply (sculpt, side, NULL), >, 0);
		lrg_mesh_sculpt_cancel_stroke (sculpt);
		if (i == 0)
			g_assert_cmpuint (lrg_mesh_sculpt_get_revision (sculpt), >, revision);
		p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), &m);
		g_assert_cmpmem (p, m * sizeof (gfloat), flat, n * sizeof (gfloat));
	}
	g_assert_null (lrg_mesh_sculpt_get_last_stroke (sculpt));
	g_assert_false (lrg_mesh_sculpt_undo (sculpt));
	g_assert_true (lrg_mesh_sculpt_redo (sculpt));
	p = lrg_mesh_data_get_positions (lrg_mesh_sculpt_get_mesh (sculpt), &m);
	g_assert_cmpmem (p, m * sizeof (gfloat), up, n * sizeof (gfloat));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/sculpt/brushes", test_all_brushes);
	g_test_add_func ("/sculpt/effects", test_brush_effects);
	g_test_add_func ("/sculpt/radial", test_radial);
	g_test_add_func ("/sculpt/alpha", test_alpha);
	g_test_add_func ("/sculpt/stroke-to", test_stroke_to);
	g_test_add_func ("/sculpt/detail/attributes", test_detail_attributes);
	g_test_add_func ("/sculpt/detail/random", test_detail_random);
	g_test_add_func ("/sculpt/detail/border", test_detail_border);
	g_test_add_func ("/sculpt/detail/hook", test_detail_hook);
	g_test_add_func ("/sculpt/undo-limit", test_undo_limit);
	g_test_add_func ("/sculpt/cancel", test_cancel);
	g_test_add_func ("/sculpt/masks-and-sets", test_masks_and_sets);
	g_test_add_func ("/sculpt/save", test_save);
	g_test_add_func ("/sculpt/settings", test_settings);
	g_test_add_func ("/sculpt/fill-and-bounds", test_fill_and_bounds);
	g_test_add_func ("/sculpt/broken-bytes", test_broken_bytes);
	g_test_add_func ("/sculpt/degenerate", test_degenerate);
	g_test_add_func ("/sculpt/ray", test_ray);
	g_test_add_func ("/sculpt/multires", test_multires);
	g_test_add_func ("/sculpt/hold-again", test_hold_again);
	g_test_add_func ("/sculpt/change-brush", test_change_brush);
	g_test_add_func ("/sculpt/paint-after-detail", test_paint_after_detail);
	g_test_add_func ("/sculpt/strangers-stroke", test_strangers_stroke);
	g_test_add_func ("/sculpt/long-stroke", test_long_stroke);
	g_test_add_func ("/sculpt/other-base", test_other_base);
	g_test_add_func ("/sculpt/leaves-in-stroke", test_leaves_in_stroke);
	g_test_add_func ("/sculpt/speed", test_speed);

	return g_test_run ();
}
