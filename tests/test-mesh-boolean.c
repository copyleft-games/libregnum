/* test-mesh-boolean.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lrg_mesh_data_boolean_exact(): closed results with the right volume for
 * plain, touching, coplanar, identical, thin and random meshes, results that
 * go in again, and uvs and materials that stay.
 */

#include <math.h>
#include <string.h>

#include <libregnum.h>

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* A box with its own vertices and uvs on every side. */
static LrgMeshData *
new_box (gfloat x0, gfloat y0, gfloat z0, gfloat x1, gfloat y1, gfloat z1)
{
	static const guint8 sides[6][4] = {
		{ 0, 4, 6, 2 }, { 1, 3, 7, 5 }, { 0, 1, 5, 4 }, { 2, 6, 7, 3 }, { 0, 2, 3, 1 }, { 4, 5, 7, 6 }
	};
	static const gfloat uvs[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
	LrgMeshData        *mesh = lrg_mesh_data_new ();
	guint               s;
	guint               c;

	for (s = 0; s < 6; s++)
	{
		guint v[4];

		for (c = 0; c < 4; c++)
		{
			guint corner = sides[s][c];

			v[c] = lrg_mesh_data_add_vertex (mesh, corner & 1 ? x1 : x0, corner & 2 ? y1 : y0, corner & 4 ? z1 : z0);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v[c], uvs[c]);
		}
		lrg_mesh_data_add_quad (mesh, v[0], v[1], v[2], v[3]);
	}
	lrg_mesh_data_compute_normals (mesh, 30.0f);
	return mesh;
}

static LrgMeshData *
new_ball (gfloat radius,
          gfloat x,
          gfloat y,
          gfloat z,
          guint  cells)
{
	g_autoptr(LrgSdfShape) shape = lrg_sdf_shape_new (LRG_SDF_SHAPE_SPHERE);
	LrgMeshData           *mesh;
	gfloat                 matrix[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

	lrg_sdf_shape_set_param (shape, "radius", radius);
	mesh = lrg_sdf_shape_to_mesh (shape, cells, NULL);
	matrix[12] = x;
	matrix[13] = y;
	matrix[14] = z;
	lrg_mesh_data_transform (mesh, matrix);
	return mesh;
}

static int
compare_bytes (const void *a,
               const void *b)
{
	return memcmp (a, b, 24);
}

/* Every directed edge, by position, has its opposite. */
static void
assert_closed (const LrgMeshData *mesh)
{
	gsize                n;
	const guint32       *indices = lrg_mesh_data_get_indices (mesh, &n);
	const gfloat        *p = lrg_mesh_data_get_positions (mesh, NULL);
	g_autofree gfloat   *there = g_new (gfloat, n * 6);
	g_autofree gfloat   *back = g_new (gfloat, n * 6);
	g_autoptr(GError)    error = NULL;
	gsize                i;
	gint                 k;

	lrg_mesh_data_validate (mesh, &error);
	g_assert_no_error (error);
	for (i = 0; i < n; i++)
	{
		const gfloat *a = p + (gsize) indices[i] * 3;
		const gfloat *b = p + (gsize) indices[i % 3 == 2 ? i - 2 : i + 1] * 3;

		for (k = 0; k < 3; k++)
		{
			there[i * 6 + (gsize) k] = back[i * 6 + 3 + (gsize) k] = a[k] + 0.0f;
			there[i * 6 + 3 + (gsize) k] = back[i * 6 + (gsize) k] = b[k] + 0.0f;
		}
	}
	qsort (there, n, 24, compare_bytes);
	qsort (back, n, 24, compare_bytes);
	g_assert_true (memcmp (there, back, n * 24) == 0);
}

/* The area of triangles that look the other way than their normals: a face
 * that was filled with overlapping triangles. */
static gdouble
turned_area (const LrgMeshData *mesh)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat *n = lrg_mesh_data_get_normals (mesh, NULL);
	gdouble       sum = 0.0;
	guint         i;
	gint          k;

	for (i = 0; i < lrg_mesh_data_get_n_triangles (mesh); i++)
	{
		const guint32 *v = lrg_mesh_data_get_indices (mesh, NULL) + i * 3;
		gdouble        a[3];
		gdouble        b[3];
		gdouble        c[3];

		for (k = 0; k < 3; k++)
		{
			a[k] = p[v[1] * 3 + (guint) k] - p[v[0] * 3 + (guint) k];
			b[k] = p[v[2] * 3 + (guint) k] - p[v[0] * 3 + (guint) k];
		}
		c[0] = a[1] * b[2] - a[2] * b[1];
		c[1] = a[2] * b[0] - a[0] * b[2];
		c[2] = a[0] * b[1] - a[1] * b[0];
		if (c[0] * n[v[0] * 3] + c[1] * n[v[0] * 3 + 1] + c[2] * n[v[0] * 3 + 2] < 0.0)
			sum += 0.5 * sqrt (c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
	}
	return sum;
}

static LrgMeshData *
combine (const LrgMeshData *a,
         const LrgMeshData *b,
         LrgMeshBoolean     operation)
{
	g_autoptr(GError)  error = NULL;
	LrgMeshData       *mesh = lrg_mesh_data_boolean_exact (a, b, operation, &error);

	if (mesh == NULL)
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	else
	{
		assert_closed (mesh);
		g_assert_cmpfloat (turned_area (mesh), <, 1e-4);
	}
	return mesh;
}

static gdouble
volume_of (const LrgMeshData *mesh)
{
	return mesh != NULL ? lrg_mesh_data_get_volume (mesh) : 0.0;
}

/* All three results against each other. */
static void
check_volumes (const LrgMeshData *a,
               const LrgMeshData *b,
               gdouble            overlap,
               gdouble            epsilon)
{
	g_autoptr(LrgMeshData) both = combine (a, b, LRG_MESH_BOOLEAN_UNION);
	g_autoptr(LrgMeshData) left = combine (a, b, LRG_MESH_BOOLEAN_SUBTRACT);
	g_autoptr(LrgMeshData) common = combine (a, b, LRG_MESH_BOOLEAN_INTERSECT);

	if (overlap >= 0.0)
		g_assert_cmpfloat_with_epsilon (volume_of (common), overlap, epsilon);
	g_assert_cmpfloat_with_epsilon (volume_of (both), volume_of (a) + volume_of (b) - volume_of (common), epsilon);
	g_assert_cmpfloat_with_epsilon (volume_of (left), volume_of (a) - volume_of (common), epsilon);
}

/* ==========================================================================
 * Tests
 * ========================================================================== */

static void
test_boxes (void)
{
	g_autoptr(LrgMeshData) box = new_box (0, 0, 0, 1, 1, 1);
	guint                  i;
	static const struct { gfloat at[6]; gdouble overlap; } cases[] = {
		{ { 0.5f, 0.5f, 0.5f, 1.5f, 1.5f, 1.5f }, 0.125 },
		{ { 0.25f, 0.25f, -1, 0.75f, 0.75f, 2 }, 0.25 },       /* a hole right through */
		{ { 0.25f, 0.25f, 0.25f, 0.75f, 0.75f, 0.75f }, 0.125 }, /* a hollow */
		{ { 0, 0, 0, 1, 1, 1 }, 1.0 },                         /* the same */
		{ { 1, 0, 0, 2, 1, 1 }, 0.0 },                         /* a side in common */
		{ { 0.5f, 0, 0, 1.5f, 1, 1 }, 0.5 },                   /* four sides in one plane */
		{ { 0, 0, 0, 0.5f, 0.5f, 0.5f }, 0.125 },              /* a corner */
		{ { 0.25f, 1, 0.25f, 0.75f, 2, 0.75f }, 0.0 },         /* standing on it */
		{ { 1, 1, 0, 2, 2, 1 }, 0.0 },                         /* an edge in common */
		{ { 1, 1, 1, 2, 2, 2 }, 0.0 },                         /* a corner in common */
		{ { 3, 3, 3, 4, 4, 4 }, 0.0 },
		{ { -1, 0.5f, -1, 2, 0.50001f, 2 }, 1e-5 },            /* a sheet of a hundredth of a millimetre */
	};

	g_assert_cmpfloat_with_epsilon (volume_of (box), 1.0, 1e-6);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgMeshData) other = new_box (cases[i].at[0], cases[i].at[1], cases[i].at[2], cases[i].at[3],
		                                        cases[i].at[4], cases[i].at[5]);

		check_volumes (box, other, cases[i].overlap, 2e-6);
		check_volumes (other, box, cases[i].overlap, 2e-6);
	}
	/* joined sides leave no skin: two boxes in a row are a longer box */
	{
		g_autoptr(LrgMeshData) next = new_box (1, 0, 0, 2, 1, 1);
		g_autoptr(LrgMeshData) row = combine (box, next, LRG_MESH_BOOLEAN_UNION);

		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (row), 10.0, 1e-5);
	}
	{
		/* a step on a side: 6 + 4 * 0.25 */
		g_autoptr(LrgMeshData) step = new_box (0.25f, 1, 0.25f, 0.75f, 1.5f, 0.75f);
		g_autoptr(LrgMeshData) out = combine (box, step, LRG_MESH_BOOLEAN_UNION);

		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (out), 7.0, 1e-5);
	}
	{
		/* a groove as deep as the box is wide, level with its sides */
		g_autoptr(LrgMeshData) groove = new_box (0.25f, 0.5f, 0, 0.75f, 1, 1);
		g_autoptr(LrgMeshData) out = combine (box, groove, LRG_MESH_BOOLEAN_SUBTRACT);

		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (out), 6.0 + 1.0 - 0.5, 1e-5);
	}
}

/* The cut faces show what they showed. */
static void
test_attributes (void)
{
	g_autoptr(LrgMeshData) box = new_box (0, 0, 0, 1, 1, 1);
	g_autoptr(LrgMeshData) drill = new_box (0.3f, 0.3f, -1, 0.7f, 0.7f, 2);
	g_autoptr(LrgMeshData) out = NULL;
	const gfloat          *p;
	const gfloat          *n;
	const gfloat          *uv;
	const gfloat          *worn;
	guint                  i;
	guint                  inner = 0;

	lrg_mesh_data_set_submesh (box, 0, "wood", 0);
	lrg_mesh_data_set_material_slot_name (box, 0, "wood");
	lrg_mesh_data_set_submesh (drill, 0, "metal", 0);
	lrg_mesh_data_set_material_slot_name (drill, 0, "metal");
	lrg_mesh_data_add_layer (box, "worn", 1, 0.25f);
	out = combine (box, drill, LRG_MESH_BOOLEAN_SUBTRACT);
	g_assert_cmpfloat_with_epsilon (volume_of (out), 1.0 - 0.16, 1e-6);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (out), ==, 2);
	g_assert_cmpint (lrg_mesh_data_find_material_slot (out, "metal"), ==, 1);
	p = lrg_mesh_data_get_positions (out, NULL);
	n = lrg_mesh_data_get_normals (out, NULL);
	uv = lrg_mesh_data_get_uvs (out, NULL);
	worn = lrg_mesh_data_get_layer (out, "worn", NULL, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_triangles (out); i++)
	{
		const guint32 *v = lrg_mesh_data_get_indices (out, NULL) + i * 3;
		gboolean       metal = lrg_mesh_data_get_triangle_submesh (out, i) == 1;
		guint          k;

		inner += metal;
		for (k = 0; k < 3; k++)
		{
			const gfloat *at = p + v[k] * 3;
			const gfloat *way = n + v[k] * 3;

			if (metal)
			{
				/* the wall of the hole looks into the hole */
				g_assert_cmpfloat (way[0] * (at[0] - 0.5f) + way[1] * (at[1] - 0.5f), <, 0.0f);
				continue;
			}
			g_assert_cmpfloat (worn[v[k]], ==, 0.25f);
			if (way[2] > 0.5f)
			{
				g_assert_cmpfloat_with_epsilon (uv[v[k] * 2], at[1], 1e-5);
				g_assert_cmpfloat_with_epsilon (uv[v[k] * 2 + 1], at[0], 1e-5);
			}
		}
	}
	g_assert_cmpuint (inner, >=, 8);
}

static void
test_open (void)
{
	g_autoptr(LrgMeshData) box = new_box (0, 0, 0, 1, 1, 1);
	g_autoptr(LrgMeshData) open = new_box (0, 0, 0, 1, 1, 1);
	g_autoptr(LrgMeshData) empty = lrg_mesh_data_new ();
	g_autoptr(GError)      error = NULL;
	gboolean               remove[12] = { TRUE };

	lrg_mesh_data_remove_triangles (open, remove, 12);
	g_assert_null (lrg_mesh_data_boolean_exact (box, open, LRG_MESH_BOOLEAN_UNION, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_null (lrg_mesh_data_boolean_exact (empty, box, LRG_MESH_BOOLEAN_UNION, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
}

/* Balls cut by balls and boxes, results used again, places on a grid so
 * that vertices, edges and sides meet exactly all the time. */
static void
test_random (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (17);
	guint            round;

	for (round = 0; round < 60; round++)
	{
		g_autoptr(LrgMeshData) mesh = round % 2 == 0 ? new_box (0, 0, 0, 1, 1, 1) : new_ball (0.6f, 0.5f, 0.5f, 0.5f, 12);
		guint                  step;

		for (step = 0; step < 8; step++)
		{
			g_autoptr(LrgMeshData) other = NULL;
			g_autoptr(LrgMeshData) next = NULL;
			gfloat                 at[3];
			gfloat                 size = 0.125f * (gfloat) g_rand_int_range (rand, 1, 5);
			guint                  k;

			for (k = 0; k < 3; k++)
				at[k] = 0.125f * (gfloat) g_rand_int_range (rand, -1, 9);
			other = g_rand_int_range (rand, 0, 3) == 0 ? new_ball (size, at[0], at[1], at[2], 10)
			                                           : new_box (at[0], at[1], at[2], at[0] + size, at[1] + 0.25f,
			                                                      at[2] + size);
			check_volumes (mesh, other, -1.0, 1e-5);
			next = combine (mesh, other, (LrgMeshBoolean) (step % 3 == 2 ? 0 : 1));
			if (next == NULL)
				break;
			lrg_mesh_data_free (mesh);
			mesh = g_steal_pointer (&next);
		}
	}
}

/* Large meshes. */
static void
test_large (void)
{
	const guint            cells = g_test_perf () ? 230 : 60;
	g_autoptr(LrgMeshData) a = new_ball (1.0f, 0, 0, 0, cells);
	g_autoptr(LrgMeshData) b = new_ball (0.8f, 0.7f, 0.1f, 0.05f, cells);
	g_autoptr(LrgMeshData) out = NULL;
	g_autoptr(GTimer)      timer = g_timer_new ();
	const gdouble          d = sqrt (0.7 * 0.7 + 0.1 * 0.1 + 0.05 * 0.05);
	const gdouble          lens = G_PI * pow (1.8 - d, 2) * (d * d + 2 * d * 1.8 - 3 * 0.2 * 0.2) / (12 * d);

	g_timer_start (timer);
	out = combine (a, b, LRG_MESH_BOOLEAN_SUBTRACT);
	g_test_message ("%u and %u triangles in %.2f s", lrg_mesh_data_get_n_triangles (a),
	                lrg_mesh_data_get_n_triangles (b), g_timer_elapsed (timer, NULL));
	g_assert_cmpfloat_with_epsilon (volume_of (out), 4.0 / 3.0 * G_PI - lens, 0.03);
}

/* ==========================================================================
 * Even triangles
 * ========================================================================== */

/* A face with many holes: each is joined to the outline by the nearest cut
 * that nothing blocks. */
static void
test_many_holes (void)
{
	const guint            n = 9;
	g_autoptr(LrgMeshData) plate = new_box (0, 0, 0, 1, 1, 0.1f);
	g_autoptr(LrgMeshData) pegs = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData) out = NULL;
	guint                  i;

	for (i = 0; i < n * n; i++)
	{
		/* not in straight rows */
		gfloat                 x = 0.05f + 0.1f * (i % n) + 0.003f * (i / n);
		gfloat                 y = 0.05f + 0.1f * (i / n) + 0.002f * (i % n);
		g_autoptr(LrgMeshData) peg = new_box (x, y, -1.0f, x + 0.06f, y + 0.05f, 1.0f);

		lrg_mesh_data_append (pegs, peg, NULL);
	}
	out = combine (plate, pegs, LRG_MESH_BOOLEAN_SUBTRACT);
	assert_closed (out);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (out), 0.1 - n * n * 0.06 * 0.05 * 0.1, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (out),
	                                2.4 + n * n * (0.22 * 0.1 - 2.0 * 0.06 * 0.05), 1e-4);
}

/* How far edges are from one length: standard deviation over mean, of the
 * whole mesh. */
static gdouble
unevenness (const LrgMeshData *mesh,
            gdouble           *out_mean)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL);
	gsize         n;
	const guint32 *indices = lrg_mesh_data_get_indices (mesh, &n);
	gdouble       sum = 0.0;
	gdouble       squares = 0.0;
	gsize         i;

	for (i = 0; i < n; i++)
	{
		const gfloat *a = p + (gsize) indices[i] * 3;
		const gfloat *b = p + (gsize) indices[i % 3 == 2 ? i - 2 : i + 1] * 3;
		gdouble       d2 = (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);

		sum += sqrt (d2);
		squares += d2;
	}
	*out_mean = sum / (gdouble) n;
	return sqrt (MAX (squares / (gdouble) n - *out_mean * *out_mean, 0.0)) / *out_mean;
}

static void
test_even (void)
{
	g_autoptr(LrgMeshData)    box = new_box (0, 0, 0, 1, 1, 1);
	g_autoptr(LrgMeshData)    hole = new_ball (0.35f, 0.5f, 0.5f, 1.0f, 40);
	g_autoptr(LrgMeshData)    part = NULL;
	g_autoptr(LrgMeshData)    even = NULL;
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GError)         error = NULL;
	gdouble                   mean;
	gdouble                   before;
	gdouble                   after;
	guint                     i;

	/* long slivers and small triangles, as booleans leave */
	part = combine (box, hole, LRG_MESH_BOOLEAN_SUBTRACT);
	before = unevenness (part, &mean);
	even = lrg_mesh_data_remesh_even (part, 0.05f, 180.0f, 10, &error);
	g_assert_no_error (error);
	assert_closed (even);
	after = unevenness (even, &mean);
	g_test_message ("unevenness %.3f, then %.3f around %.4f", before, after, mean);
	g_assert_cmpfloat (after, <, 0.25);
	g_assert_cmpfloat (after, <, before * 0.4);
	g_assert_cmpfloat_with_epsilon (mean, 0.05, 0.01);
	/* the same surface: corners, edges and all */
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (even), lrg_mesh_data_get_volume (part), 2e-3);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (even), lrg_mesh_data_get_surface_area (part), 0.02);
	surface = lrg_mesh_surface_new (part, NULL, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (even); i++)
	{
		LrgMeshPoint point;

		g_assert_true (lrg_mesh_surface_closest_point (surface, lrg_mesh_data_get_positions (even, NULL) + i * 3, 1.0f,
		                                               &point));
		g_assert_cmpfloat (point.distance, <, 2e-3f);
	}
	/* uvs still say where a place on the lid is */
	for (i = 0; i < lrg_mesh_data_get_n_vertices (even); i++)
	{
		const gfloat *at = lrg_mesh_data_get_positions (even, NULL) + i * 3;

		/* the side x = 1: u is y, v is z */
		if (at[0] > 1.0f - 1e-6f && lrg_mesh_data_get_normals (even, NULL)[i * 3] > 0.99f)
			g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_uvs (even, NULL)[i * 2] +
			                                lrg_mesh_data_get_uvs (even, NULL)[i * 2 + 1], at[1] + at[2], 1e-3);
	}
	/* a sheet a thousandth thick keeps both its sides */
	{
		g_autoptr(LrgMeshData) sheet = new_box (0, 0, 0, 1, 0.001f, 1);
		g_autoptr(LrgMeshData) out = lrg_mesh_data_remesh_even (sheet, 0.1f, 30.0f, 5, &error);

		g_assert_no_error (error);
		assert_closed (out);
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (out), 0.001, 1e-5);
	}
	g_assert_null (lrg_mesh_data_remesh_even (box, 1e-9f, 180.0f, 1, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_clear_error (&error);
	/* not a mesh of longer edges either */
	g_assert_null (lrg_mesh_data_remesh_even (box, 1e-4f, 180.0f, 1, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
}

/* More triangles than one call of the sculpting core makes. */
static void
test_even_fine (void)
{
	g_autoptr(LrgMeshData) box = new_box (0, 0, 0, 1, 1, 1);
	g_autoptr(LrgMeshData) even = NULL;
	g_autoptr(GError)      error = NULL;
	gdouble                mean;

	if (!g_test_perf ())
	{
		g_test_skip ("run with -m perf");
		return;
	}
	even = lrg_mesh_data_remesh_even (box, 0.0015f, 180.0f, 1, &error);
	g_assert_no_error (error);
	unevenness (even, &mean);
	g_assert_cmpfloat_with_epsilon (mean, 0.0015, 0.0004);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/mesh-boolean/boxes", test_boxes);
	g_test_add_func ("/mesh-boolean/attributes", test_attributes);
	g_test_add_func ("/mesh-boolean/open", test_open);
	g_test_add_func ("/mesh-boolean/random", test_random);
	g_test_add_func ("/mesh-boolean/large", test_large);
	g_test_add_func ("/mesh-boolean/many-holes", test_many_holes);
	g_test_add_func ("/mesh-boolean/even", test_even);
	g_test_add_func ("/mesh-boolean/even-fine", test_even_fine);

	return g_test_run ();
}
