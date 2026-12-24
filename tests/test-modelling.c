/* test-modelling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for src/modelling/: distance fields to meshes, shape graphs and
 * their YAML, mesh distance fields, lathe / extrude / sweep / loft,
 * smoothing, subdivision, displacement, remesh, booleans and sculpting.
 *
 * Everything runs without a display.  Shapes are checked against known
 * volumes and distances, and every solid must be closed, face outward and
 * have normals that agree with its triangles.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ==========================================================================
 * Checks
 * ========================================================================== */

static int
compare_keys (const void *a,
              const void *b)
{
	guint64 x = *(const guint64 *) a;
	guint64 y = *(const guint64 *) b;

	return x < y ? -1 : x > y;
}

/* Edges, found through positions, that do not have one triangle running
 * each way (@open), and those with more than two triangles (@crowded). */
static void
count_edges (const LrgMeshData *mesh,
             guint             *open,
             guint             *crowded)
{
	g_autoptr(LrgMeshData) copy = lrg_mesh_data_copy (mesh);
	g_autofree guint64    *keys = NULL;
	const guint32         *indices;
	gsize                  n;
	gsize                  i;
	gsize                  end;

	/* only positions, so that welding joins every seam */
	lrg_mesh_data_remove_attribute (copy, LRG_MESH_ATTRIBUTE_NORMAL);
	lrg_mesh_data_remove_attribute (copy, LRG_MESH_ATTRIBUTE_UV);
	lrg_mesh_data_remove_attribute (copy, LRG_MESH_ATTRIBUTE_COLOR);
	while (lrg_mesh_data_get_n_layers (copy) > 0)
	{
		g_autofree gchar *name = g_strdup (lrg_mesh_data_get_layer_name (copy, 0));

		lrg_mesh_data_remove_layer (copy, name);
	}
	lrg_mesh_data_weld (copy, 0.0f, 0.0f);
	indices = lrg_mesh_data_get_indices (copy, &n);
	keys = g_new (guint64, n);
	for (i = 0; i < n; i++)
	{
		guint32 a = indices[i];
		guint32 b = indices[i % 3 == 2 ? i - 2 : i + 1];

		/* lowest bit: the direction */
		keys[i] = a < b ? ((guint64) a << 33) | ((guint64) b << 1) : ((guint64) b << 33) | ((guint64) a << 1) | 1;
	}
	qsort (keys, n, sizeof (guint64), compare_keys);
	*open = *crowded = 0;
	for (i = 0; i < n; i = end)
	{
		gint balance = 0;

		for (end = i; end < n && keys[end] >> 1 == keys[i] >> 1; end++)
			balance += keys[end] & 1 ? 1 : -1;
		if (balance != 0)
			(*open)++;
		if (end - i > 2)
			(*crowded)++;
	}
}

/* The lowest agreement between a triangle and its vertex normals. */
static gdouble
normal_agreement (const LrgMeshData *mesh)
{
	const gfloat  *p = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat  *n = lrg_mesh_data_get_normals (mesh, NULL);
	gsize          count;
	const guint32 *t = lrg_mesh_data_get_indices (mesh, &count);
	gdouble        least = 1.0;
	gsize          i;

	g_assert_nonnull (n);
	for (i = 0; i < count; i += 3)
	{
		const gfloat *a = p + t[i] * 3;
		const gfloat *b = p + t[i + 1] * 3;
		const gfloat *c = p + t[i + 2] * 3;
		gdouble       e[3];
		gdouble       f[3];
		gdouble       x[3];
		gdouble       length;
		gint          k;

		for (k = 0; k < 3; k++)
		{
			e[k] = (gdouble) b[k] - a[k];
			f[k] = (gdouble) c[k] - a[k];
		}
		x[0] = e[1] * f[2] - e[2] * f[1];
		x[1] = e[2] * f[0] - e[0] * f[2];
		x[2] = e[0] * f[1] - e[1] * f[0];
		length = sqrt (x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
		if (length < 1e-12)
			continue;
		for (k = 0; k < 3; k++)
		{
			const gfloat *v = n + t[i + (gsize) k] * 3;

			g_assert_cmpfloat_with_epsilon (v[0] * v[0] + v[1] * v[1] + v[2] * v[2], 1.0, 1e-3);
			least = MIN (least, (x[0] * v[0] + x[1] * v[1] + x[2] * v[2]) / length);
		}
	}
	return least;
}

static void
assert_solid (const LrgMeshData *mesh,
              gdouble            volume,
              gdouble            tolerance)
{
	g_autoptr(GError) error = NULL;
	guint             open;
	guint             crowded;

	g_assert_true (lrg_mesh_data_validate (mesh, &error));
	g_assert_no_error (error);
	count_edges (mesh, &open, &crowded);
	g_assert_cmpuint (open, ==, 0);
	g_assert_cmpuint (crowded, ==, 0);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (mesh), volume, tolerance + 1e-9);
}

/* Seen from the front, u runs right and v down: nothing is mirrored. */
static void
assert_uvs_readable (const LrgMeshData *mesh)
{
	const gfloat  *uv = lrg_mesh_data_get_uvs (mesh, NULL);
	gsize          count;
	const guint32 *t = lrg_mesh_data_get_indices (mesh, &count);
	gsize          i;

	g_assert_nonnull (uv);
	for (i = 0; i < count; i += 3)
	{
		const gfloat *a = uv + t[i] * 2;
		const gfloat *b = uv + t[i + 1] * 2;
		const gfloat *c = uv + t[i + 2] * 2;

		g_assert_cmpfloat ((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]), <=, 1e-6);
	}
}

static void
assert_bounds (const LrgMeshData *mesh,
               gfloat             x0,
               gfloat             y0,
               gfloat             z0,
               gfloat             x1,
               gfloat             y1,
               gfloat             z1,
               gfloat             tolerance)
{
	gfloat min[3];
	gfloat max[3];

	g_assert_true (lrg_mesh_data_get_bounds (mesh, min, max));
	g_assert_cmpfloat_with_epsilon (min[0], x0, tolerance);
	g_assert_cmpfloat_with_epsilon (min[1], y0, tolerance);
	g_assert_cmpfloat_with_epsilon (min[2], z0, tolerance);
	g_assert_cmpfloat_with_epsilon (max[0], x1, tolerance);
	g_assert_cmpfloat_with_epsilon (max[1], y1, tolerance);
	g_assert_cmpfloat_with_epsilon (max[2], z1, tolerance);
}

static void
assert_same_mesh (const LrgMeshData *a,
                  const LrgMeshData *b)
{
	gsize          na;
	gsize          nb;
	const gfloat  *pa = lrg_mesh_data_get_positions (a, &na);
	const gfloat  *pb = lrg_mesh_data_get_positions (b, &nb);
	const guint32 *ia;
	const guint32 *ib;

	g_assert_cmpmem (pa, na * sizeof (gfloat), pb, nb * sizeof (gfloat));
	pa = lrg_mesh_data_get_normals (a, &na);
	pb = lrg_mesh_data_get_normals (b, &nb);
	g_assert_cmpmem (pa, na * sizeof (gfloat), pb, nb * sizeof (gfloat));
	ia = lrg_mesh_data_get_indices (a, &na);
	ib = lrg_mesh_data_get_indices (b, &nb);
	g_assert_cmpmem (ia, na * sizeof (guint32), ib, nb * sizeof (guint32));
}

/* An extruded rectangle: a box with hard edges. */
static LrgMeshData *
new_box (gfloat x,
         gfloat y,
         gfloat z)
{
	g_autoptr(LrgMeshProfile) profile = lrg_mesh_profile_new_rectangle (x, y, 0.0f, 1);
	g_autoptr(GError)         error = NULL;
	LrgMeshData              *mesh = lrg_mesh_data_new_extrude (profile, z, 0.0f, 1, &error);

	g_assert_no_error (error);
	return mesh;
}

static LrgMeshData *
new_ball (gfloat radius,
          guint  resolution)
{
	g_autoptr(LrgSdfShape) shape = lrg_sdf_shape_new (LRG_SDF_SHAPE_SPHERE);
	g_autoptr(GError)      error = NULL;
	LrgMeshData           *mesh;

	g_assert_true (lrg_sdf_shape_set_param (shape, "radius", radius));
	mesh = lrg_sdf_shape_to_mesh (shape, resolution, &error);
	g_assert_no_error (error);
	return mesh;
}

static void
move_mesh (LrgMeshData *mesh,
           gfloat       x,
           gfloat       y,
           gfloat       z)
{
	gfloat matrix[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

	matrix[12] = x;
	matrix[13] = y;
	matrix[14] = z;
	lrg_mesh_data_transform (mesh, matrix);
}

/* ==========================================================================
 * Mesher
 * ========================================================================== */

static gfloat
sphere_field (const gfloat p[3],
              gpointer     user_data)
{
	return lrg_sdf3_sphere (p, 0.8f);
}

static gfloat
quarter_field (const gfloat p[3],
               gpointer     user_data)
{
	return 0.25f * lrg_sdf3_sphere (p, 0.8f);
}

static gfloat
box_field (const gfloat p[3],
           gpointer     user_data)
{
	const gfloat half[3] = { 0.61f, 0.47f, 0.72f };

	return lrg_sdf3_box (p, half);
}

static gfloat
floor_field (const gfloat p[3],
             gpointer     user_data)
{
	return p[1] - 0.1f;
}

static gfloat
noise_field (const gfloat p[3],
             gpointer     user_data)
{
	return 0.1f * lrg_noise_simplex3 (p[0] * 6.0f, p[1] * 6.0f, p[2] * 6.0f, 7);
}

static gfloat
nan_field (const gfloat p[3],
           gpointer     user_data)
{
	return p[0] > 0.3f ? NAN : lrg_sdf3_sphere (p, 0.8f);
}

static void
test_mesher_sphere (void)
{
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(LrgMeshData)  other = NULL;
	g_autoptr(GError)       error = NULL;
	const gfloat           *p;
	const gfloat           *n;
	guint                   i;

	lrg_sdf_mesher_set_resolution (mesher, 40);
	mesh = lrg_sdf_mesher_build (mesher, sphere_field, NULL, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 4.0 / 3.0 * G_PI * 0.512, 0.01);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.98);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	n = lrg_mesh_data_get_normals (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		gdouble r = sqrt (p[i * 3] * p[i * 3] + p[i * 3 + 1] * p[i * 3 + 1] + p[i * 3 + 2] * p[i * 3 + 2]);
		gdouble d = (p[i * 3] * n[i * 3] + p[i * 3 + 1] * n[i * 3 + 1] + p[i * 3 + 2] * n[i * 3 + 2]) / r;

		g_assert_cmpfloat_with_epsilon (r, 0.8, 1e-5);
		g_assert_cmpfloat (d, >, 0.99999);
	}

	/* threads, skipping space and little memory give the same mesh */
	g_object_set (mesher, "threads", 7, "lipschitz", 1.0f, "max-memory", (guint64) 65536, NULL);
	g_assert_cmpuint (lrg_sdf_mesher_get_threads (mesher), ==, 7);
	g_assert_cmpfloat (lrg_sdf_mesher_get_lipschitz (mesher), ==, 1.0f);
	g_assert_cmpuint (lrg_sdf_mesher_get_max_memory (mesher), ==, 65536);
	other = lrg_sdf_mesher_build (mesher, sphere_field, NULL, &error);
	g_assert_no_error (error);
	assert_same_mesh (mesh, other);

	/* a field that reports a quarter of the distance, cut by the bounds: the cut is a
	 * true distance and must not be skipped */
	lrg_sdf_mesher_set_bounds (mesher, (const gfloat[3]) { -0.3f, -1, -1 }, (const gfloat[3]) { 0.5f, 1, 1 });
	lrg_sdf_mesher_set_lipschitz (mesher, 0.0f);
	g_clear_pointer (&mesh, lrg_mesh_data_free);
	g_clear_pointer (&other, lrg_mesh_data_free);
	mesh = lrg_sdf_mesher_build (mesher, quarter_field, NULL, &error);
	g_assert_no_error (error);
	lrg_sdf_mesher_set_lipschitz (mesher, 0.25f);
	other = lrg_sdf_mesher_build (mesher, quarter_field, NULL, &error);
	g_assert_no_error (error);
	assert_same_mesh (mesh, other);
	lrg_sdf_mesher_set_bounds (mesher, (const gfloat[3]) { -1, -1, -1 }, (const gfloat[3]) { 1, 1, 1 });

	/* not even one layer fits */
	lrg_sdf_mesher_set_lipschitz (mesher, 0.0f);
	lrg_sdf_mesher_set_max_memory (mesher, 1);
	g_assert_cmpuint (lrg_sdf_mesher_get_max_memory (mesher), ==, 65536);
	lrg_sdf_mesher_set_resolution (mesher, 400);
	g_assert_cmpuint (lrg_sdf_mesher_get_resolution (mesher), ==, 400);
	g_assert_null (lrg_sdf_mesher_build (mesher, sphere_field, NULL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
}

static gfloat
turned_box_field (const gfloat p[3],
                  gpointer     user_data)
{
	static const gfloat half[3] = { 0.7f, 0.7f, 0.7f };
	const gfloat        c = 0.8f;
	const gfloat        s = 0.6f;
	gfloat              x = c * p[0] + s * p[1];
	gfloat              y = c * p[1] - s * p[0];
	gfloat              q[3];

	q[0] = c * x + s * p[2];
	q[1] = y;
	q[2] = c * p[2] - s * x;
	return lrg_sdf3_box (q, half);
}

/* Also without sharp edges those of a box must not come out torn: the middle
 * of every triangle side is close to the surface, except where an edge
 * passes through a cell between its sides. */
static void
test_mesher_soft_edges (void)
{
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(GError)       error = NULL;
	const gfloat            cell = 0.05f;
	const guint32          *indices;
	const gfloat           *p;
	gsize                   n;
	gsize                   i;
	guint                   cut = 0;

	lrg_sdf_mesher_set_bounds (mesher, (const gfloat[3]) { -1.4f, -1.4f, -1.4f }, (const gfloat[3]) { 1.4f, 1.4f, 1.4f });
	lrg_sdf_mesher_set_cell_size (mesher, cell);
	mesh = lrg_sdf_mesher_build (mesher, turned_box_field, NULL, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 1.4 * 1.4 * 1.4, 0.003);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, &n);
	for (i = 0; i < n; i++)
	{
		const gfloat *a = p + (gsize) indices[i] * 3;
		const gfloat *b = p + (gsize) indices[i % 3 == 2 ? i - 2 : i + 1] * 3;
		gfloat        middle[3];

		middle[0] = 0.5f * (a[0] + b[0]);
		middle[1] = 0.5f * (a[1] + b[1]);
		middle[2] = 0.5f * (a[2] + b[2]);
		if (fabsf (turned_box_field (middle, NULL)) > 0.1f * cell)
			cut++;
	}
	g_test_message ("%u of %" G_GSIZE_FORMAT " sides cut an edge off", cut, n);
	g_assert_cmpuint (cut, <, 150);
}

static void
test_mesher_bounds (void)
{
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(GError)       error = NULL;
	const gfloat            min[3] = { -1.0f, -0.5f, -0.25f };
	const gfloat            max[3] = { 1.0f, 0.5f, 0.75f };
	gfloat                  lo[3];
	gfloat                  hi[3];
	guint                   open;
	guint                   crowded;

	g_assert_false (lrg_sdf_mesher_set_bounds (mesher, max, min));
	g_assert_true (lrg_sdf_mesher_set_bounds (mesher, min, max));
	lrg_sdf_mesher_get_bounds (mesher, lo, hi);
	g_assert_cmpfloat (lo[2], ==, -0.25f);
	g_assert_cmpfloat (hi[1], ==, 0.5f);
	lrg_sdf_mesher_set_cell_size (mesher, 0.05f);
	g_assert_cmpfloat (lrg_sdf_mesher_get_cell_size (mesher), ==, 0.05f);

	/* half space, cut by the bounds: a slab of 2 x 0.6 x 1 */
	g_assert_true (lrg_sdf_mesher_get_capped (mesher));
	mesh = lrg_sdf_mesher_build (mesher, floor_field, NULL, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 1.2, 0.02);

	/* and open: a sheet facing up */
	lrg_sdf_mesher_set_capped (mesher, FALSE);
	g_clear_pointer (&mesh, lrg_mesh_data_free);
	mesh = lrg_sdf_mesher_build (mesher, floor_field, NULL, &error);
	g_assert_no_error (error);
	count_edges (mesh, &open, &crowded);
	g_assert_cmpuint (open, >, 50);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.999);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_normals (mesh, NULL)[1], 1.0f, 1e-4);
	lrg_mesh_data_get_bounds (mesh, lo, hi);
	g_assert_cmpfloat_with_epsilon (lo[1], 0.1f, 1e-5);
	g_assert_cmpfloat_with_epsilon (hi[1], 0.1f, 1e-5);

	/* nothing there */
	lrg_sdf_mesher_set_bounds (mesher, max, (const gfloat[3]) { 2.0f, 2.0f, 2.0f });
	g_assert_null (lrg_sdf_mesher_build (mesher, sphere_field, NULL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);

	/* a grid beyond any limit */
	lrg_sdf_mesher_set_cell_size (mesher, 1e-7f);
	g_assert_null (lrg_sdf_mesher_build (mesher, sphere_field, NULL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
}

static void
test_mesher_sharp (void)
{
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)  soft = NULL;
	g_autoptr(LrgMeshData)  sharp = NULL;
	g_autoptr(GError)       error = NULL;
	const gdouble           volume = 8.0 * 0.61 * 0.47 * 0.72;
	const gfloat           *n;
	guint                   i;

	lrg_sdf_mesher_set_resolution (mesher, 24);
	soft = lrg_sdf_mesher_build (mesher, box_field, NULL, &error);
	g_assert_no_error (error);
	assert_solid (soft, volume, 0.03);

	lrg_sdf_mesher_set_sharp (mesher, TRUE);
	lrg_sdf_mesher_set_crease_angle (mesher, 40.0f);
	g_assert_true (lrg_sdf_mesher_get_sharp (mesher));
	g_assert_cmpfloat (lrg_sdf_mesher_get_crease_angle (mesher), ==, 40.0f);
	sharp = lrg_sdf_mesher_build (mesher, box_field, NULL, &error);
	g_assert_no_error (error);
	assert_solid (sharp, volume, 1e-3);
	assert_bounds (sharp, -0.61f, -0.47f, -0.72f, 0.61f, 0.47f, 0.72f, 1e-3f);
	/* every normal is one of the six sides */
	n = lrg_mesh_data_get_normals (sharp, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (sharp); i++)
		g_assert_cmpfloat (MAX (fabsf (n[i * 3]), MAX (fabsf (n[i * 3 + 1]), fabsf (n[i * 3 + 2]))), >, 0.999f);
	g_assert_cmpfloat (normal_agreement (sharp), >, 0.999);
}

/* A field with every kind of cell, and one with values that are not
 * numbers. */
static void
test_mesher_hard_fields (void)
{
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(GError)       error = NULL;
	guint                   open;
	guint                   crowded;

	lrg_sdf_mesher_set_resolution (mesher, 14);
	mesh = lrg_sdf_mesher_build (mesher, noise_field, NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_data_validate (mesh, &error));
	count_edges (mesh, &open, &crowded);
	g_test_message ("coarse noise: %u triangles, %u open, %u crowded edges, agreement %.3f",
	                lrg_mesh_data_get_n_triangles (mesh), open, crowded, normal_agreement (mesh));
	g_assert_cmpuint (open, ==, 0);
	/* two ambiguous cells side by side may share an edge four ways */
	g_assert_cmpuint (crowded, <=, lrg_mesh_data_get_n_triangles (mesh) / 200);

	g_clear_pointer (&mesh, lrg_mesh_data_free);
	mesh = lrg_sdf_mesher_build (mesher, nan_field, NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_data_validate (mesh, &error));
	count_edges (mesh, &open, &crowded);
	g_assert_cmpuint (open, ==, 0);
}

static guint
striped (const gfloat *point,
         const gfloat *normal,
         gfloat       *color,
         gpointer      user_data)
{
	g_atomic_int_inc ((gint *) user_data);
	g_assert_cmpfloat (color[1], ==, 1.0f);
	color[0] = point[1] > 0.0f ? 0.75f : 0.25f;
	return point[1] > 0.0f ? 3 : 1;
}

static void
note_freed (gpointer data)
{
	*(gint *) data = -1;
}

static void
test_mesher_material (void)
{
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)  mesh = NULL;
	g_autoptr(GError)       error = NULL;
	const gfloat           *colors;
	const gfloat           *positions;
	const guint32          *indices;
	gint                    calls = 0;
	guint                   slot;
	gsize                   first;
	gsize                   count;
	gsize                   i;

	lrg_sdf_mesher_set_threads (mesher, 4);
	lrg_sdf_mesher_set_material_func (mesher, striped, &calls, note_freed);
	mesh = lrg_sdf_mesher_build (mesher, sphere_field, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpint (calls, ==, (gint) lrg_mesh_data_get_n_vertices (mesh));
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 2);
	lrg_mesh_data_get_submesh (mesh, 1, NULL, &slot, &first, &count);
	g_assert_cmpuint (slot, ==, 3);
	g_assert_cmpuint (count, >, 1000);
	colors = lrg_mesh_data_get_colors (mesh, NULL);
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, NULL);
	for (i = first; i < first + count; i++)
		g_assert_cmpfloat (positions[indices[i] * 3 + 1], >, -0.05f);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		g_assert_cmpfloat (colors[i * 4], ==, positions[i * 3 + 1] > 0.0f ? 0.75f : 0.25f);
	lrg_sdf_mesher_set_material_func (mesher, NULL, NULL, NULL);
	g_assert_cmpint (calls, ==, -1);
}

/* More vertices than one GPU mesh can hold. */
static void
test_mesher_large (void)
{
	g_autoptr(LrgMeshData) mesh = new_ball (1.0f, 180);
	g_autoptr(GPtrArray)   chunks = NULL;

	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >, 65535);
	assert_solid (mesh, 4.0 / 3.0 * G_PI, 0.002);
	chunks = lrg_mesh_data_split_chunks (mesh, LRG_MESH_DATA_MAX_CHUNK_VERTICES);
	g_assert_cmpuint (chunks->len, >=, 2);
}

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static LrgSdfShape *
shape_of (const gchar *yaml)
{
	g_autofree gchar  *text = g_strdup_printf ("version: 1\nshape: %s\n", yaml);
	g_autoptr(GError)  error = NULL;
	LrgSdfShape       *shape = lrg_sdf_shape_new_from_data (text, -1, &error);

	g_assert_no_error (error);
	g_assert_nonnull (shape);
	return shape;
}

static gfloat
distance_at (LrgSdfShape *shape,
             gfloat       x,
             gfloat       y,
             gfloat       z)
{
	gfloat p[3];

	p[0] = x;
	p[1] = y;
	p[2] = z;
	return lrg_sdf_shape_distance (shape, p);
}

static void
test_shape_primitives (void)
{
	static const struct
	{
		const gchar *yaml;
		gfloat       point[3];
		gfloat       distance;
		gdouble      volume;     /* 0: not checked */
	} cases[] = {
		{ "{ type: sphere, radius: 0.5 }", { 0, 2, 0 }, 1.5f, 0.5236 },
		{ "{ type: ellipsoid, radii: [1, 0.5, 0.75] }", { 0, 1, 0 }, 0.5f, 1.5708 },
		{ "{ type: box, size: [2, 1, 1] }", { 2, 0, 0 }, 1.0f, 2.0 },
		{ "{ type: box, size: [2, 1, 1], round: 0.2 }", { 0, -1, 0 }, 0.5f, 0.0 },
		{ "{ type: capsule, from: [-1, 0, 0], to: [1, 0, 0], radius: 0.25 }", { 2, 0, 0 }, 0.75f, 0.4581 },
		{ "{ type: round-cone, from: [0, 0, 0], to: [0, 0, 1], radius: 0.4, radius2: 0.2 }", { 0, 0, 2 }, 0.8f, 0.0 },
		{ "{ type: cylinder, radius: 0.5, height: 2 }", { 0, 2, 0 }, 1.0f, 1.5708 },
		{ "{ type: cylinder, radius: 0.5, height: 2, round: 0.1 }", { 1.5f, 0, 0 }, 1.0f, 0.0 },
		{ "{ type: cone, radius: 1, radius2: 0, height: 2 }", { 0, -3, 0 }, 2.0f, 2.0944 },
		{ "{ type: cone, radius: 0.5, radius2: 1, height: 1 }", { 0, 1, 0 }, 0.5f, 1.8326 },
		{ "{ type: torus, radius: 1, radius2: 0.25 }", { 0, 0, 0 }, 0.75f, 1.2337 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgSdfShape)  shape = shape_of (cases[i].yaml);
		g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
		g_autoptr(LrgMeshData)  mesh = NULL;
		g_autoptr(GError)       error = NULL;

		g_test_message ("%s", cases[i].yaml);
		g_assert_cmpfloat_with_epsilon (lrg_sdf_shape_distance (shape, cases[i].point), cases[i].distance, 1e-4);
		lrg_sdf_mesher_set_sharp (mesher, TRUE);
		lrg_sdf_mesher_set_threads (mesher, 0);
		mesh = lrg_sdf_mesher_build_shape (mesher, shape, &error);
		g_assert_no_error (error);
		assert_solid (mesh, cases[i].volume > 0.0 ? cases[i].volume : lrg_mesh_data_get_volume (mesh),
		              0.01 * cases[i].volume);
	}
}

/* Compares a mesh made with the shape's own bounds and with skipping to
 * one of a much larger box in which every point is evaluated. */
static gfloat
shape_field (const gfloat p[3],
             gpointer     user_data)
{
	return lrg_sdf_shape_distance ((LrgSdfShape *) user_data, p);
}

static void
test_shape_bounds_and_skipping (void)
{
	static const gchar *const cases[] = {
		"{ type: ellipsoid, radii: [1.2, 0.2, 0.5], rotation: [0.4, 0.2, 1.0], location: [0.3, 0.2, 0] }",
		"{ type: union, smooth: 0.4, children: [ { type: sphere, location: [0.7, 0, 0] },"
		"  { type: ellipsoid, radii: [0.3, 1.1, 0.2] }, { type: box, size: [1, 0.3, 2.4] } ] }",
		"{ type: subtract, smooth: 0.1, children: [ { type: box }, { type: sphere, radius: 1.2 },"
		"  { type: cylinder, radius: 0.2, height: 3 } ] }",
		"{ type: intersect, smooth: 0.1, children: [ { type: plane, normal: [1, 1, 0] }, { type: box }, { type: sphere, radius: 1.2 } ] }",
		"{ type: round, distance: 0.2, children: [ { type: box, size: [1, 0.2, 0.5] } ] }",
		"{ type: subtract, children: [ { type: shell, thickness: 0.2, children: [ { type: sphere } ] },"
		"  { type: box, location: [1, 1, 0] } ] }",
		"{ type: mirror, axis: x, offset: 0.2, smooth: 0.3, children: [ { type: capsule, from: [0.4, 0, 0], to: [1, 1, 0], radius: 0.3 } ] }",
		"{ type: twist, axis: y, angle: 1.5, children: [ { type: box, size: [1.2, 2, 0.4], round: 0.05 } ] }",
		"{ type: bend, axis: y, toward: x, angle: 1.0, children: [ { type: box, size: [0.4, 3, 0.6] } ] }",
		"{ type: bend, axis: x, toward: z, angle: -1.6, from: -0.4, to: 0.6, children: [ { type: box, size: [3, 0.4, 0.6] } ] }",
		"{ type: taper, axis: y, from: -1, to: 1, scale_from: 1.3, scale_to: 0.3, children: [ { type: box } ] }",
		"{ type: displace, amplitude: 0.15, frequency: 1.5, octaves: 3, seed: 4, children: [ { type: sphere } ] }",
		"{ type: twist, axis: z, angle: 0.8, scale: [1, 2, 0.7], rotation: [1, 0, 0], children: ["
		"  { type: bend, axis: x, toward: y, angle: 0.7, children: [ { type: box, size: [2.5, 0.4, 0.5] } ] } ] }",
		/* grown from a distance that is only an estimate */
		"{ type: round, distance: 0.15, children: [ { type: sphere, scale: [1, 0.4, 1] } ] }",
		"{ type: round, distance: 0.15, children: [ { type: ellipsoid, radii: [0.9, 0.3, 0.5] } ] }",
		"{ type: round, distance: 0.2, children: [ { type: twist, axis: y, angle: 2, children: ["
		"  { type: box, size: [0.8, 2, 0.4] } ] } ] }",
		"{ type: shell, thickness: 0.2, children: [ { type: bend, axis: y, toward: x, angle: -1, children: ["
		"  { type: box, size: [0.5, 2.4, 0.5] } ] } ] }",
		"{ type: displace, amplitude: 0.2, frequency: 1, children: [ { type: taper, axis: y, scale_to: 0.4, children: ["
		"  { type: cylinder, radius: 0.7 } ] } ] }"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgSdfShape)  shape = shape_of (cases[i]);
		g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
		g_autoptr(LrgMeshData)  own = NULL;
		g_autoptr(LrgMeshData)  full = NULL;
		g_autoptr(GError)       error = NULL;
		gfloat                  min[3];
		gfloat                  max[3];
		gfloat                  lo[3];
		gfloat                  hi[3];
		gint                    k;

		g_test_message ("%s", cases[i]);
		g_assert_true (lrg_sdf_shape_get_bounds (shape, min, max));
		lrg_sdf_mesher_set_cell_size (mesher, 0.04f);
		lrg_sdf_mesher_set_threads (mesher, 0);
		own = lrg_sdf_mesher_build_shape (mesher, shape, &error);
		g_assert_no_error (error);
		lrg_sdf_mesher_set_bounds (mesher, (const gfloat[3]) { -4, -4, -4 }, (const gfloat[3]) { 4, 4, 4 });
		full = lrg_sdf_mesher_build (mesher, shape_field, shape, &error);
		g_assert_no_error (error);
		assert_solid (own, lrg_mesh_data_get_volume (full), 0.012 * lrg_mesh_data_get_volume (full));
		g_assert_cmpfloat (lrg_mesh_data_get_volume (own), >, 0.1);
		lrg_mesh_data_get_bounds (full, lo, hi);
		for (k = 0; k < 3; k++)
		{
			g_assert_cmpfloat (lo[k], >=, min[k] - 1e-3f);
			g_assert_cmpfloat (hi[k], <=, max[k] + 1e-3f);
			/* and the box is not wildly larger */
			g_assert_cmpfloat (max[k] - min[k], <, 3.0f * (hi[k] - lo[k]) + 0.4f);
		}
	}
}

static void
test_shape_deformations (void)
{
	g_autoptr(LrgSdfShape) bar = shape_of ("{ type: bend, axis: y, toward: x, angle: 1.5707963,"
	                                       "  from: 0, to: 1, children: [ { type: capsule, from: [0, -1, 0],"
	                                       "  to: [0, 2, 0], radius: 0.1 } ] }");
	g_autoptr(LrgSdfShape) ring = shape_of ("{ type: bend, axis: y, toward: x, angle: 1, children: ["
	                                        "  { type: capsule, from: [0, -3, 0], to: [0, 3, 0], radius: 0.1 } ] }");
	g_autoptr(LrgSdfShape) twist = shape_of ("{ type: twist, axis: y, angle: 1.5707963, children: ["
	                                         "  { type: box, size: [2, 2, 0.2] } ] }");
	g_autoptr(LrgSdfShape) taper = shape_of ("{ type: taper, axis: y, from: 0, to: 1, scale_to: 0.5, children: ["
	                                         "  { type: box, size: [2, 4, 2] } ] }");
	const gfloat           r = (gfloat) (2.0 / G_PI);

	/* straight, a quarter circle around (r, 0), straight along +x */
	g_assert_cmpfloat_with_epsilon (distance_at (bar, 0, -0.5f, 0), -0.1f, 1e-4);
	g_assert_cmpfloat_with_epsilon (distance_at (bar, r - r * (gfloat) M_SQRT1_2, r * (gfloat) M_SQRT1_2, 0), -0.1f, 1e-3);
	g_assert_cmpfloat_with_epsilon (distance_at (bar, r + 0.5f, r, 0), -0.1f, 1e-3);
	g_assert_cmpfloat_with_epsilon (distance_at (bar, r + 0.5f, r + 0.3f, 0), 0.2f, 1e-3);
	g_assert_cmpfloat (distance_at (bar, r + 2.0f, r, 0), >, 0.5f);
	g_assert_cmpfloat (distance_at (bar, 0, 1.0f, 0), >, 0.1f);
	/* nearly a full circle: the gap is at (2, 0), the near end counts */
	g_assert_cmpfloat (distance_at (ring, 2, 0, 0), >, 0.0f);
	g_assert_cmpfloat (distance_at (ring, 2, 0, 0), <, 0.1f);
	g_assert_cmpfloat_with_epsilon (distance_at (ring, 1, 1, 0), -0.1f, 1e-3);
	/* a quarter turn for each unit: the plate stands along z at the top */
	g_assert_cmpfloat (distance_at (twist, 0.8f, 0, 0), <, 0.0f);
	g_assert_cmpfloat (distance_at (twist, 0, 0.95f, 0.8f), <, 0.0f);
	g_assert_cmpfloat (distance_at (twist, 0.8f, 0.95f, 0), >, 0.0f);
	/* the centre that a bend turns around is far from the bent shape, and so is
	 * a point far out from a twist: no surface may be near there */
	g_assert_cmpfloat (distance_at (ring, 1, 0, 0), >, 0.85f);
	g_assert_cmpfloat (distance_at (ring, 1, 0, 0), <, 0.95f);
	g_assert_cmpfloat (distance_at (ring, 0.9f, 0.05f, 0), >, 0.75f);
	g_assert_cmpfloat (distance_at (twist, 0, 0, 50), >, 48.0f);
	g_assert_cmpfloat (distance_at (twist, 0, 50, 0), >, 48.0f);
	g_assert_cmpfloat (distance_at (taper, 0.9f, 0, 0), <, 0.0f);
	g_assert_cmpfloat (distance_at (taper, 0.9f, 1.5f, 0), >, 0.0f);
	g_assert_cmpfloat (distance_at (taper, 0.45f, 1.5f, 0), <, 0.0f);
}

/* A ball far from the axis of a twist has a box many times its size.
 * The resolution counts along the ball all the same. */
static void
test_shape_loose_bounds (void)
{
	g_autoptr(LrgSdfShape) shape = shape_of ("{ type: twist, axis: y, angle: 0.3, rotation: [0.7, 0.5, 0.3], children: ["
	                                         "  { type: sphere, radius: 0.5, location: [2, 1, 0.5] } ] }");
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GError)      error = NULL;
	gfloat                 min[3];
	gfloat                 max[3];
	gfloat                 lo[3];
	gfloat                 hi[3];

	g_assert_true (lrg_sdf_shape_get_bounds (shape, min, max));
	mesh = lrg_sdf_shape_to_mesh (shape, 32, &error);
	g_assert_no_error (error);
	lrg_mesh_data_get_bounds (mesh, lo, hi);
	/* loose, or this shows nothing */
	g_assert_cmpfloat (max[1] - min[1], >, 3.0f * (hi[1] - lo[1]));
	/* a twist keeps the volume; a ball 32 cells wide has nearly 10000 triangles */
	assert_solid (mesh, 4.0 / 3.0 * G_PI * 0.125, 0.01);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), >, 4000);
}

/* A ball where a bend turns around keeps its size in a smooth union: it is
 * farther from the bent bar than the blend reaches. */
static void
test_shape_bend_centre (void)
{
	g_autoptr(LrgSdfShape) shape = shape_of ("{ type: union, smooth: 0.3, children: [ { type: bend, axis: y,"
	                                         "  toward: x, angle: 1, children: [ { type: capsule, from: [0, -1.2, 0],"
	                                         "  to: [0, 1.2, 0], radius: 0.15 } ] },"
	                                         "  { type: sphere, radius: 0.2, location: [1, 0, 0] } ] }");
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat          *p;
	guint                  n = 0;
	guint                  i;

	mesh = lrg_sdf_shape_to_mesh (shape, 96, &error);
	g_assert_no_error (error);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++, p += 3)
	{
		gfloat r = sqrtf ((p[0] - 1.0f) * (p[0] - 1.0f) + p[1] * p[1] + p[2] * p[2]);

		if (r > 0.5f)
			continue;
		g_assert_cmpfloat_with_epsilon (r, 0.2f, 1e-3);
		n++;
	}
	g_assert_cmpuint (n, >, 100);
}

static void
test_shape_graph (void)
{
	g_autoptr(LrgSdfShape) ball = lrg_sdf_shape_new (LRG_SDF_SHAPE_SPHERE);
	g_autoptr(LrgSdfShape) box = lrg_sdf_shape_new (LRG_SDF_SHAPE_BOX);
	g_autoptr(LrgSdfShape) both = lrg_sdf_shape_new_combined (LRG_SDF_SHAPE_SUBTRACT, box, ball, 0.25f);
	g_autoptr(LrgSdfShape) outer = lrg_sdf_shape_new (LRG_SDF_SHAPE_UNION);
	g_autoptr(LrgSdfShape) plane = lrg_sdf_shape_new (LRG_SDF_SHAPE_PLANE);
	g_autoptr(LrgSdfShape) nothing = NULL;
	g_autoptr(GError)      error = NULL;
	g_auto(GStrv)          names = NULL;
	gfloat                 v[3];
	gfloat                 w[3];
	gfloat                 color[4];

	g_assert_cmpint (lrg_sdf_shape_get_shape_type (both), ==, LRG_SDF_SHAPE_SUBTRACT);
	g_assert_cmpfloat (lrg_sdf_shape_get_param (both, "smooth"), ==, 0.25f);
	g_assert_cmpuint (lrg_sdf_shape_get_n_children (both), ==, 2);
	g_assert_true (lrg_sdf_shape_get_child (both, 1) == ball);
	g_assert_null (lrg_sdf_shape_get_child (both, 2));

	names = lrg_sdf_shape_get_param_names (box);
	g_assert_cmpstrv (names, ((const gchar *const[]) { "size", "round", NULL }));
	g_assert_true (lrg_sdf_shape_set_vector (box, "size", 1, 2, 3));
	g_assert_true (lrg_sdf_shape_get_vector (box, "size", v));
	g_assert_cmpfloat (v[2], ==, 3.0f);
	g_assert_false (lrg_sdf_shape_set_vector (box, "size", 1, -2, 3));
	g_assert_false (lrg_sdf_shape_set_param (box, "size", 1));
	g_assert_false (lrg_sdf_shape_set_param (box, "radius", 1));
	g_assert_false (lrg_sdf_shape_get_vector (box, "round", v));
	g_assert_false (lrg_sdf_shape_set_vector (plane, "normal", 0, 0, 0));

	/* no loops, no children of primitives */
	g_assert_true (lrg_sdf_shape_add_child (outer, both));
	g_assert_false (lrg_sdf_shape_add_child (both, outer));
	g_assert_false (lrg_sdf_shape_add_child (outer, outer));
	g_assert_false (lrg_sdf_shape_add_child (ball, box));
	lrg_sdf_shape_set_name (ball, "ball");
	g_assert_cmpstr (lrg_sdf_shape_get_name (ball), ==, "ball");
	g_assert_true (lrg_sdf_shape_find (outer, "ball") == ball);
	g_assert_null (lrg_sdf_shape_find (outer, "cube"));

	/* transform: scale, turn, move */
	lrg_sdf_shape_set_location (box, 5, 0, 0);
	lrg_sdf_shape_set_rotation (box, 0, 0, (gfloat) (G_PI / 2.0));
	g_assert_true (lrg_sdf_shape_set_scale (box, 2, 2, 2));
	g_assert_false (lrg_sdf_shape_set_scale (box, 1, 0, 1));
	lrg_sdf_shape_get_transform (box, v, NULL, w);
	g_assert_cmpfloat (v[0], ==, 5.0f);
	g_assert_cmpfloat (w[1], ==, 2.0f);
	/* 1 x 2 x 3, doubled and lying: 4 along x, 2 along y */
	g_assert_cmpfloat_with_epsilon (distance_at (box, 8, 0, 0), 1.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon (distance_at (box, 5, 3, 0), 2.0f, 1e-4);

	g_assert_false (lrg_sdf_shape_get_color (ball, color));
	lrg_sdf_shape_set_color (ball, 0.5f, 0.25f, 1, 1);
	g_assert_true (lrg_sdf_shape_get_color (ball, color));
	g_assert_cmpfloat (color[1], ==, 0.25f);
	lrg_sdf_shape_unset_color (ball);
	g_assert_false (lrg_sdf_shape_get_color (ball, color));
	g_assert_cmpint (lrg_sdf_shape_get_material_slot (ball), ==, -1);
	lrg_sdf_shape_set_material_slot (ball, 4);
	g_assert_cmpint (lrg_sdf_shape_get_material_slot (ball), ==, 4);

	lrg_sdf_shape_remove_child (outer, 0);
	g_assert_cmpuint (lrg_sdf_shape_get_n_children (outer), ==, 0);
	g_assert_null (lrg_sdf_shape_to_mesh (outer, 16, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);

	/* two boxes that do not meet */
	nothing = shape_of ("{ type: intersect, children: [ { type: box, location: [5, 0, 0] }, { type: box } ] }");
	g_assert_true (lrg_sdf_shape_get_bounds (nothing, v, w));
	g_assert_cmpfloat (w[1] - v[1], ==, 0.0f);
	g_assert_null (lrg_sdf_shape_to_mesh (nothing, 16, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);

	/* no end: the bounds of the mesher count */
	g_assert_false (lrg_sdf_shape_get_bounds (plane, v, w));
	{
		g_autoptr(LrgMeshData) slab = lrg_sdf_shape_to_mesh (plane, 16, &error);

		g_assert_no_error (error);
		assert_solid (slab, 4.0, 0.2);
	}
}

static void
test_shape_material (void)
{
	g_autoptr(LrgSdfShape) shape = shape_of (
		"{ type: union, smooth: 0.3, color: [1, 1, 0], children: ["
		"  { type: sphere, radius: 0.5, location: [-1, 0, 0], color: [1, 0, 0], material_slot: 1 },"
		"  { type: capsule, from: [-1, 0, 0], to: [0.6, 0, 0], radius: 0.2 },"
		"  { type: subtract, material_slot: 2, children: ["
		"    { type: sphere, radius: 0.5, location: [1, 0, 0], color: [0, 0, 1] },"
		"    { type: box, size: [1, 1, 1], location: [1, 0.7, 0], color: [0, 1, 0] } ] } ] }");
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GError)      error = NULL;
	static const struct
	{
		gfloat at[3];
		gfloat color[3];
		guint  slot;
	} spots[] = {
		{ { -1.5f, 0, 0 }, { 1, 0, 0 }, 1 },
		{ { 0, 0.2f, 0 }, { 1, 1, 0 }, 0 },
		{ { 1.5f, -0.05f, 0 }, { 0, 0, 1 }, 2 },
		{ { 1.1f, 0.2f, 0 }, { 0, 1, 0 }, 2 }
	};
	guint i;

	mesh = lrg_sdf_shape_to_mesh (shape, 96, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 3);
	surface = lrg_mesh_surface_new (mesh, NULL, &error);
	for (i = 0; i < G_N_ELEMENTS (spots); i++)
	{
		LrgMeshPoint point;
		gfloat       color[4];
		guint        slot;
		gint         k;

		g_assert_true (lrg_mesh_surface_closest_point (surface, spots[i].at, 1.0f, &point));
		g_assert_cmpfloat (point.distance, <, 0.03f);
		lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_COLOR, point.triangle, point.u, point.v, color);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (color[k], spots[i].color[k], 0.02);
		lrg_mesh_data_get_submesh (mesh, lrg_mesh_data_get_triangle_submesh (mesh, point.triangle), NULL, &slot,
		                           NULL, NULL);
		g_assert_cmpuint (slot, ==, spots[i].slot);
	}
}

static void
test_shape_yaml (void)
{
	const gchar *text =
		"version: 1\n"
		"shape:\n"
		"  type: union\n"
		"  name: bird\n"
		"  smooth: 0.15\n"
		"  color: [0.9, 0.8, 0.2]\n"
		"  children:\n"
		"    - type: ellipsoid\n"
		"      name: body\n"
		"      radii: [0.6, 0.45, 0.9]\n"
		"    - type: bend\n"
		"      axis: y\n"
		"      toward: z\n"
		"      angle: 0.8\n"
		"      location: [0, 0.3, 0.6]\n"
		"      material_slot: 2\n"
		"      children:\n"
		"        - type: capsule\n"
		"          from: [0, 0, 0]\n"
		"          to: [0, 0.8, 0]\n"
		"          radius: 0.15\n"
		"    - { type: displace, amplitude: 0.02, frequency: 9, octaves: 2, seed: 77, scale: 0.4,\n"
		"        location: [0, 1.2, 0.8], children: [ { type: sphere } ] }\n";
	g_autoptr(LrgSdfShape) shape = NULL;
	g_autoptr(LrgSdfShape) again = NULL;
	g_autoptr(LrgSdfShape) file = NULL;
	g_autoptr(LrgMeshData) a = NULL;
	g_autoptr(LrgMeshData) b = NULL;
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *written = NULL;
	g_autofree gchar      *twice = NULL;
	g_autofree gchar      *dir = g_dir_make_tmp ("lrg-shape-XXXXXX", NULL);
	g_autofree gchar      *path = g_build_filename (dir, "bird.yaml", NULL);
	gsize                  length = 0;

	shape = lrg_sdf_shape_new_from_data (text, -1, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_sdf_shape_get_param (lrg_sdf_shape_get_child (shape, 1), "toward"), ==, 2.0f);
	written = lrg_sdf_shape_to_data (shape, &length, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (length, ==, strlen (written));
	again = lrg_sdf_shape_new_from_data (written, (gssize) length, &error);
	g_assert_no_error (error);
	twice = lrg_sdf_shape_to_data (again, NULL, &error);
	g_assert_cmpstr (written, ==, twice);
	a = lrg_sdf_shape_to_mesh (shape, 40, &error);
	g_assert_no_error (error);
	b = lrg_sdf_shape_to_mesh (again, 40, &error);
	g_assert_no_error (error);
	assert_same_mesh (a, b);

	g_assert_true (lrg_sdf_shape_save_to_file (shape, path, &error));
	g_assert_no_error (error);
	file = lrg_sdf_shape_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_nonnull (lrg_sdf_shape_find (file, "body"));
	g_unlink (path);
	g_rmdir (dir);
	g_assert_null (lrg_sdf_shape_new_from_file (path, &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
}

static void
test_shape_yaml_errors (void)
{
	/* a text and what the message must name */
	static const gchar *const cases[][2] = {
		{ "[1, 2", "" },
		{ "3", "/" },
		{ "version: 1", "/shape" },
		{ "version: 9\nshape: { type: sphere }", "/version" },
		{ "shape: { type: sphere }\nextra: 1", "/extra" },
		{ "shape: { radius: 1 }", "/shape/type" },
		{ "shape: { type: cube }", "/shape/type" },
		{ "shape: { type: mesh }", "/shape/type" },
		{ "shape: { type: sphere, radius: -1 }", "/shape/radius" },
		{ "shape: { type: sphere, radius: big }", "/shape/radius" },
		{ "shape: { type: sphere, size: 1 }", "/shape/size" },
		{ "shape: { type: sphere, scale: 0 }", "/shape/scale" },
		{ "shape: { type: sphere, location: [1, 2] }", "/shape/location" },
		{ "shape: { type: box, size: [1, 2, -3] }", "/shape/size" },
		{ "shape: { type: twist, axis: w }", "/shape/axis" },
		{ "shape: { type: displace, octaves: 1.5 }", "/shape/octaves" },
		{ "shape: { type: sphere, children: [] }", "/shape/children" },
		{ "shape: { type: union, children: [ { type: sphere }, { type: 7 } ] }", "/shape/children[1]/type" }
	};
	g_autoptr(GString)     deep = g_string_new ("shape: ");
	g_autoptr(LrgSdfShape) ball = NULL;
	g_autoptr(LrgMeshData) mesh = new_ball (1.0f, 8);
	g_autoptr(GError)      error = NULL;
	guint                  i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GError) local = NULL;

		g_assert_null (lrg_sdf_shape_new_from_data (cases[i][0], -1, &local));
		g_assert_error (local, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_test_message ("%s", local->message);
		g_assert_nonnull (strstr (local->message, cases[i][1]));
	}
	for (i = 0; i < 80; i++)
		g_string_append (deep, "{ type: union, children: [ ");
	g_string_append (deep, "{ type: sphere }");
	for (i = 0; i < 80; i++)
		g_string_append (deep, " ] }");
	g_assert_null (lrg_sdf_shape_new_from_data (deep->str, -1, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	/* a short file that would take 2 to the 40th steps for one distance */
	g_string_assign (deep, "shape: ");
	for (i = 0; i < 40; i++)
		g_string_append (deep, "{ type: mirror, children: [ ");
	g_string_append (deep, "{ type: sphere }");
	for (i = 0; i < 40; i++)
		g_string_append (deep, " ] }");
	g_assert_null (lrg_sdf_shape_new_from_data (deep->str, -1, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	ball = lrg_sdf_shape_new_mesh (mesh, &error);
	g_assert_no_error (error);
	g_assert_null (lrg_sdf_shape_to_data (ball, NULL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	/* and what could not be read is not written: 65 levels, or 17 mirrors */
	for (i = 0; i < 2; i++)
	{
		LrgSdfShape *root = lrg_sdf_shape_new (LRG_SDF_SHAPE_SPHERE);
		guint        level;

		for (level = 0; level < (i == 0 ? 64 : 17); level++)
		{
			LrgSdfShape *parent = lrg_sdf_shape_new (i == 0 ? LRG_SDF_SHAPE_UNION : LRG_SDF_SHAPE_MIRROR);

			g_assert_true (lrg_sdf_shape_add_child (parent, root));
			g_object_unref (root);
			root = parent;
		}
		g_assert_null (lrg_sdf_shape_to_data (root, NULL, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_clear_error (&error);
		g_object_unref (root);
	}
}

static void
test_shape_mesh_and_function (void)
{
	g_autoptr(LrgMeshData) box = new_box (1, 1, 1);
	g_autoptr(LrgSdfShape) cube = NULL;
	g_autoptr(LrgSdfShape) ball = NULL;
	g_autoptr(LrgSdfShape) both = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat           min[3] = { -0.8f, -0.8f, -0.8f };
	const gfloat           max[3] = { 0.8f, 0.8f, 0.8f };
	gint                   freed = 0;
	guint                  i;

	lrg_mesh_data_fill_color (box, 0.2f, 0.4f, 0.6f, 1.0f);
	cube = lrg_sdf_shape_new_mesh (box, &error);
	g_assert_no_error (error);
	ball = lrg_sdf_shape_new_function (sphere_field, &freed, note_freed, min, max);
	lrg_sdf_shape_set_location (ball, 2, 0, 0);
	both = lrg_sdf_shape_new_combined (LRG_SDF_SHAPE_UNION, cube, ball, 0.0f);
	mesh = lrg_sdf_shape_to_mesh (both, 80, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 1.0 + 4.0 / 3.0 * G_PI * 0.512, 0.05);
	/* the ball has no colour: white */
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_colors (mesh, NULL)[i * 4 + 1],
		                                lrg_mesh_data_get_positions (mesh, NULL)[i * 3] < 0.8f ? 0.4f : 1.0f, 1e-4);
	g_clear_object (&both);
	g_clear_object (&ball);
	g_assert_cmpint (freed, ==, -1);
}

/* ==========================================================================
 * Mesh field
 * ========================================================================== */

static void
test_field (void)
{
	g_autoptr(LrgMeshData)  box = new_box (2, 2, 2);
	g_autoptr(LrgMeshData)  hollow = NULL;
	g_autoptr(LrgMeshData)  ball = new_ball (1.0f, 40);
	g_autoptr(LrgMeshData)  holed = lrg_mesh_data_copy (ball);
	g_autoptr(LrgMeshData)  empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)  other = NULL;
	g_autoptr(LrgMeshField) field = NULL;
	g_autoptr(LrgMeshField) round = NULL;
	g_autoptr(LrgMeshField) torn = NULL;
	g_autoptr(LrgMeshField) inverted = NULL;
	g_autoptr(GError)       error = NULL;
	g_autofree gboolean    *remove = NULL;
	guint                   n = lrg_mesh_data_get_n_triangles (ball);
	guint                   wrong = 0;
	guint                   i;

	field = lrg_mesh_field_new (box, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_field_distance (field, (const gfloat[3]) { 0, 0, 0 }), -1.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_field_distance (field, (const gfloat[3]) { 0.9f, 0, 0 }), -0.1f, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_field_distance (field, (const gfloat[3]) { 2, 2, 0 }), (gfloat) G_SQRT2, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_field_winding (field, (const gfloat[3]) { 0.3f, 0.2f, 0 }), 1.0f, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_field_winding (field, (const gfloat[3]) { 3, 0.2f, 0 }), 0.0f, 0.02);
	g_assert_cmpfloat (lrg_mesh_field_func ((const gfloat[3]) { 3, 0, 0 }, field), ==, 2.0f);
	g_assert_nonnull (lrg_mesh_field_get_surface (field));

	/* a ball with a tenth of its triangles missing, all over */
	round = lrg_mesh_field_new (ball, &error);
	remove = g_new0 (gboolean, n);
	for (i = 0; i < n; i += 10)
		remove[i] = TRUE;
	lrg_mesh_data_remove_triangles (holed, remove, n);
	torn = lrg_mesh_field_new (holed, &error);
	g_assert_no_error (error);
	for (i = 0; i < 4000; i++)
	{
		gfloat  p[3];
		gfloat  r;
		gfloat  d;
		gint    k;

		for (k = 0; k < 3; k++)
			p[k] = 1.5f * lrg_noise_value3 ((gfloat) i * 1.7f + 0.3f, (gfloat) k * 9.1f, 0.5f, 3) *
			       (i % 2 == 0 ? 1.0f : 0.7f);
		r = sqrtf (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
		d = lrg_mesh_field_distance (round, p);
		g_assert_cmpfloat_with_epsilon (d, r - 1.0f, 0.004);
		if (fabsf (r - 1.0f) > 0.05f && (lrg_mesh_field_distance (torn, p) < 0.0f) != (r < 1.0f))
			wrong++;
	}
	g_assert_cmpuint (wrong, ==, 0);

	/* turned inside out, and with a cavity */
	lrg_mesh_data_flip (box);
	inverted = lrg_mesh_field_new (box, &error);
	g_assert_cmpfloat (lrg_mesh_field_distance (inverted, (const gfloat[3]) { 0, 0, 0 }), <, 0.0f);
	hollow = new_box (4, 4, 4);
	lrg_mesh_data_append (hollow, box, NULL);
	g_clear_object (&field);
	field = lrg_mesh_field_new (hollow, &error);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_field_distance (field, (const gfloat[3]) { 0, 0, 0 }), 1.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_field_distance (field, (const gfloat[3]) { 1.4f, 0, 0 }), -0.4f, 1e-5);

	/* two parts that overlap: exactly on a side of one inside the other */
	g_clear_object (&field);
	lrg_mesh_data_flip (box);
	other = lrg_mesh_data_copy (box);
	move_mesh (other, 1, 0.5f, 0.5f);
	lrg_mesh_data_append (box, other, NULL);
	field = lrg_mesh_field_new (box, &error);
	g_assert_cmpfloat (lrg_mesh_field_distance (field, (const gfloat[3]) { 1, 0.5f, 0.5f }), <, 0.0f);
	g_assert_cmpfloat (lrg_mesh_field_distance (field, (const gfloat[3]) { 1, 0.5f, 0.5f }), >, -1e-6f);

	g_assert_null (lrg_mesh_field_new (empty, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
}

/* ==========================================================================
 * Profiles
 * ========================================================================== */

static void
test_profile (void)
{
	g_autoptr(LrgMeshProfile) star = lrg_mesh_profile_new_polygon (1.0f, 0.4f, 5);
	g_autoptr(LrgMeshProfile) line = lrg_mesh_profile_new (FALSE);
	g_autoptr(LrgMeshPath)    path = lrg_mesh_path_new (TRUE);
	gfloat                    x;
	gfloat                    y;
	gboolean                  smooth;

	g_assert_true (lrg_mesh_profile_get_closed (star));
	g_assert_cmpuint (lrg_mesh_profile_get_n_points (star), ==, 10);
	g_assert_true (lrg_mesh_profile_get_point (star, 0, &x, &y, &smooth));
	g_assert_cmpfloat_with_epsilon (y, 1.0f, 1e-6);
	g_assert_false (smooth);
	g_assert_false (lrg_mesh_profile_get_point (star, 10, NULL, NULL, NULL));
	g_assert_false (lrg_mesh_profile_get_closed (line));
	lrg_mesh_profile_add_point (line, 1, 2, TRUE);
	lrg_mesh_profile_set_segments (line, 5);
	g_assert_cmpuint (lrg_mesh_profile_get_segments (line), ==, 5);
	g_assert_false (lrg_mesh_profile_add_hole (star, line));
	g_assert_false (lrg_mesh_profile_add_hole (star, star));
	lrg_mesh_path_add_point (path, 0, 0, 0, TRUE);
	lrg_mesh_path_set_segments (path, 3);
	g_assert_cmpuint (lrg_mesh_path_get_segments (path), ==, 3);
	g_assert_cmpuint (lrg_mesh_path_get_n_points (path), ==, 1);
	g_assert_true (lrg_mesh_path_get_closed (path));
}

static void
test_lathe (void)
{
	g_autoptr(LrgMeshProfile) arc = lrg_mesh_profile_new (FALSE);
	g_autoptr(LrgMeshProfile) down = lrg_mesh_profile_new (FALSE);
	g_autoptr(LrgMeshProfile) wall = lrg_mesh_profile_new (FALSE);
	g_autoptr(LrgMeshProfile) ring = lrg_mesh_profile_new (TRUE);
	g_autoptr(LrgMeshProfile) bad = lrg_mesh_profile_new (FALSE);
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autoptr(LrgMeshData)    other = NULL;
	g_autoptr(GError)         error = NULL;
	const gfloat             *p;
	const gfloat             *n;
	const gfloat              turn = (gfloat) (2.0 * G_PI);
	guint                     open;
	guint                     crowded;
	guint                     i;

	/* a cone has one triangle for each step at the tip and in the middle of the
	 * floor, and two for the rest: none without an area */
	{
		g_autoptr(LrgMeshProfile) tip = lrg_mesh_profile_new (FALSE);
		g_autoptr(LrgMeshData)    cone = NULL;

		lrg_mesh_profile_add_point (tip, 0, 0, FALSE);
		lrg_mesh_profile_add_point (tip, 1, 0, FALSE);
		lrg_mesh_profile_add_point (tip, 0, 1, FALSE);
		cone = lrg_mesh_data_new_lathe (tip, 32, 0.0f, turn, FALSE, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (cone), ==, 64);
	}

	/* one point is no outline, not even joined to the axis */
	{
		g_autoptr(LrgMeshProfile) point = lrg_mesh_profile_new (FALSE);

		lrg_mesh_profile_add_point (point, 1, 0, FALSE);
		g_assert_null (lrg_mesh_data_new_lathe (point, 32, 0.0f, turn, TRUE, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
		g_clear_error (&error);
	}

	/* one step for most of a turn would be inside out: it gets three */
	{
		g_autoptr(LrgMeshProfile) square = lrg_mesh_profile_new (TRUE);
		g_autoptr(LrgMeshData)    part = NULL;

		lrg_mesh_profile_add_point (square, 1, 0, FALSE);
		lrg_mesh_profile_add_point (square, 2, 0, FALSE);
		lrg_mesh_profile_add_point (square, 2, 1, FALSE);
		lrg_mesh_profile_add_point (square, 1, 1, FALSE);
		part = lrg_mesh_data_new_lathe (square, 1, 0.0f, -5.0f, TRUE, &error);
		g_assert_no_error (error);
		/* three prisms, each of 5 / 3 radians */
		assert_solid (part, 3.0 * 0.5 * sin (5.0 / 3.0) * 3.0, 1e-4);
	}

	/* more than fits is an error, not a crash */
	{
		g_autoptr(LrgMeshProfile) fine = lrg_mesh_profile_new (FALSE);

		for (i = 0; i < 2000; i++)
			lrg_mesh_profile_add_point (fine, 1, (gfloat) i, FALSE);
		g_assert_null (lrg_mesh_data_new_lathe (fine, G_MAXUINT, 0.0f, turn, FALSE, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
		g_clear_error (&error);
	}

	/* half a circle through smooth points: a ball with round poles */
	for (i = 0; i <= 8; i++)
	{
		gdouble a = G_PI * i / 8.0;

		lrg_mesh_profile_add_point (arc, (gfloat) sin (a), (gfloat) -cos (a), TRUE);
		lrg_mesh_profile_add_point (down, (gfloat) sin (a), (gfloat) cos (a), TRUE);
	}
	mesh = lrg_mesh_data_new_lathe (arc, 64, 0.0f, turn, FALSE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 4.0 / 3.0 * G_PI, 0.02);
	assert_uvs_readable (mesh);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.98);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	n = lrg_mesh_data_get_normals (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		g_assert_cmpfloat (p[i * 3] * n[i * 3] + p[i * 3 + 1] * n[i * 3 + 1] + p[i * 3 + 2] * n[i * 3 + 2], >, 0.995f);
	/* the top of the image is the top of the ball */
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		if (p[i * 3 + 1] > 0.9999f)
			g_assert_cmpfloat (lrg_mesh_data_get_uvs (mesh, NULL)[i * 2 + 1], <, 1e-4f);

	/* drawn from top to bottom */
	other = lrg_mesh_data_new_lathe (down, 64, 0.0f, -turn, FALSE, &error);
	g_assert_no_error (error);
	assert_solid (other, lrg_mesh_data_get_volume (mesh), 1e-4);
	assert_uvs_readable (other);
	g_clear_pointer (&mesh, lrg_mesh_data_free);
	g_clear_pointer (&other, lrg_mesh_data_free);

	/* a pipe wall: open, or with caps a cylinder with hard edges */
	lrg_mesh_profile_add_point (wall, 0.5f, 0, FALSE);
	lrg_mesh_profile_add_point (wall, 0.5f, 2, FALSE);
	mesh = lrg_mesh_data_new_lathe (wall, 128, 0.0f, turn, FALSE, &error);
	g_assert_no_error (error);
	count_edges (mesh, &open, &crowded);
	g_assert_cmpuint (open, ==, 256);
	other = lrg_mesh_data_new_lathe (wall, 128, 0.0f, turn, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (other, G_PI * 0.5, 0.002);
	g_assert_cmpfloat (normal_agreement (other), >, 0.99);
	g_clear_pointer (&mesh, lrg_mesh_data_free);
	g_clear_pointer (&other, lrg_mesh_data_free);

	/* a quarter of it, with sides */
	mesh = lrg_mesh_data_new_lathe (wall, 32, 0.0f, turn / 4.0f, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, G_PI / 8.0, 0.001);
	assert_bounds (mesh, 0, 0, 0, 0.5f, 2, 0.5f, 1e-5f);
	g_assert_cmpint (lrg_mesh_data_find_submesh (mesh, "end"), ==, 2);
	assert_uvs_readable (mesh);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* a ring with a square section, given clockwise */
	lrg_mesh_profile_add_point (ring, 1, 0, FALSE);
	lrg_mesh_profile_add_point (ring, 1, 1, FALSE);
	lrg_mesh_profile_add_point (ring, 2, 1, FALSE);
	lrg_mesh_profile_add_point (ring, 2, 0, FALSE);
	mesh = lrg_mesh_data_new_lathe (ring, 96, 1.0f, turn, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 3.0 * G_PI, 0.02);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.99);

	lrg_mesh_profile_add_point (bad, 1, 0, FALSE);
	g_assert_null (lrg_mesh_data_new_lathe (bad, 8, 0.0f, turn, FALSE, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	lrg_mesh_profile_add_point (bad, -1, 1, FALSE);
	g_assert_null (lrg_mesh_data_new_lathe (bad, 8, 0.0f, turn, FALSE, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
}

/* Outlines of very many points: the triangles still fill them, and one bad
 * line among them is still found. */
static void
test_large_outline (void)
{
	enum { POINTS = 30000 };
	g_autoptr(LrgMeshProfile) round = lrg_mesh_profile_new (TRUE);
	g_autoptr(LrgMeshProfile) comb = lrg_mesh_profile_new (TRUE);
	g_autoptr(LrgMeshProfile) broken = lrg_mesh_profile_new (TRUE);
	g_autoptr(LrgMeshProfile) hole = lrg_mesh_profile_new_circle (0.2f, 64);
	g_autoptr(LrgMeshData)    disc = NULL;
	g_autoptr(LrgMeshData)    teeth = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	for (i = 0; i < POINTS; i++)
	{
		gdouble a = 2.0 * G_PI * i / POINTS;

		lrg_mesh_profile_add_point (round, (gfloat) cos (a), (gfloat) sin (a), FALSE);
		/* one point far down in the last quarter crosses two others */
		lrg_mesh_profile_add_point (broken, (gfloat) cos (a), (gfloat) (i == POINTS * 7 / 8 ? 2.0 : sin (a)), FALSE);
	}
	lrg_mesh_profile_add_hole (round, hole);
	disc = lrg_mesh_data_new_extrude (round, 1.0f, 0.0f, 1, &error);
	g_assert_no_error (error);
	assert_solid (disc, G_PI - G_PI * 0.04, 0.001);
	g_assert_null (lrg_mesh_data_new_extrude (broken, 1.0f, 0.0f, 1, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	/* teeth as high as the whole */
	for (i = 0; i < POINTS / 2; i++)
		lrg_mesh_profile_add_point (comb, (gfloat) i * 0.25f, i % 2 == 0 ? 1.0f : 100.0f, FALSE);
	lrg_mesh_profile_add_point (comb, (gfloat) (POINTS / 2 - 1) * 0.25f, 0.0f, FALSE);
	lrg_mesh_profile_add_point (comb, 0.0f, 0.0f, FALSE);
	teeth = lrg_mesh_data_new_extrude (comb, 1.0f, 0.0f, 1, &error);
	g_assert_no_error (error);
	assert_solid (teeth, (POINTS / 2 - 1) * 0.25 * 50.5, 1.0);
}

static void
test_extrude (void)
{
	g_autoptr(LrgMeshProfile) square = lrg_mesh_profile_new_rectangle (2, 2, 0.0f, 1);
	g_autoptr(LrgMeshProfile) hole = lrg_mesh_profile_new_circle (0.3f, 32);
	g_autoptr(LrgMeshProfile) hole2 = lrg_mesh_profile_new (TRUE);
	g_autoptr(LrgMeshProfile) star = lrg_mesh_profile_new_polygon (1.0f, 0.4f, 5);
	g_autoptr(LrgMeshProfile) soft = lrg_mesh_profile_new_rectangle (2, 1, 0.3f, 6);
	g_autoptr(LrgMeshProfile) crossed = lrg_mesh_profile_new (TRUE);
	g_autoptr(LrgMeshProfile) line = lrg_mesh_profile_new (FALSE);
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autoptr(GError)         error = NULL;
	gdouble                   holes;
	gdouble                   star_area;

	mesh = lrg_mesh_data_new_extrude (square, 0.5f, 0.0f, 1, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 2.0, 1e-5);
	assert_uvs_readable (mesh);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.9999);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 12);
	g_assert_cmpint (lrg_mesh_data_find_submesh (mesh, "start"), ==, 1);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* a flat bevel all round: the frustums have exact volumes */
	mesh = lrg_mesh_data_new_extrude (square, 1.0f, 0.25f, 1, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 4.0 * 0.5 + 2.0 * 0.25 / 3.0 * (4.0 + 2.25 + 3.0), 1e-5);
	assert_bounds (mesh, -1, -1, -0.5f, 1, 1, 0.5f, 1e-6f);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.9999);
	assert_uvs_readable (mesh);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* bevels that meet in the middle of the depth */
	mesh = lrg_mesh_data_new_extrude (square, 0.5f, 10.0f, 4, &error);
	g_assert_no_error (error);
	assert_solid (mesh, lrg_mesh_data_get_volume (mesh), 0.0);
	assert_bounds (mesh, -1, -1, -0.25f, 1, 1, 0.25f, 1e-6f);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* two holes, one of them not round and given the other way round */
	lrg_mesh_profile_add_point (hole2, 0.5f, 0.5f, FALSE);
	lrg_mesh_profile_add_point (hole2, 0.5f, 0.8f, FALSE);
	lrg_mesh_profile_add_point (hole2, 0.8f, 0.8f, FALSE);
	lrg_mesh_profile_add_point (hole2, 0.8f, 0.5f, FALSE);
	g_assert_true (lrg_mesh_profile_add_hole (square, hole));
	g_assert_true (lrg_mesh_profile_add_hole (square, hole2));
	mesh = lrg_mesh_data_new_extrude (square, 1.0f, 0.0f, 1, &error);
	g_assert_no_error (error);
	holes = 0.09 + 16.0 * 0.09 * sin (2.0 * G_PI / 32.0);
	assert_solid (mesh, 4.0 - holes, 1e-4);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.99);
	g_clear_pointer (&mesh, lrg_mesh_data_free);
	mesh = lrg_mesh_data_new_extrude (square, 1.0f, 0.05f, 4, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 4.0 - holes, 0.08);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* a star whose arms are too thin for the bevel asked for */
	star_area = 5.0 * 0.4 * sin (G_PI / 5.0);
	mesh = lrg_mesh_data_new_extrude (star, 1.0f, 0.4f, 3, &error);
	g_assert_no_error (error);
	assert_solid (mesh, star_area * 0.85, star_area * 0.15);
	assert_bounds (mesh, -0.951f, -0.809f, -0.5f, 0.951f, 1.0f, 0.5f, 1e-3f);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	mesh = lrg_mesh_data_new_extrude (soft, 0.5f, 0.1f, 5, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 0.93, 0.06);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.9);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* an open line: a sheet */
	lrg_mesh_profile_add_point (line, 0, 0, FALSE);
	lrg_mesh_profile_add_point (line, 1, 0, FALSE);
	mesh = lrg_mesh_data_new_extrude (line, 2.0f, 0.5f, 1, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 2);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* unequal loops of an eight, so that it has an area */
	lrg_mesh_profile_add_point (crossed, 0, 0, FALSE);
	lrg_mesh_profile_add_point (crossed, 2, 2, FALSE);
	lrg_mesh_profile_add_point (crossed, 2, 0, FALSE);
	lrg_mesh_profile_add_point (crossed, 0, 1, FALSE);
	g_assert_null (lrg_mesh_data_new_extrude (crossed, 1.0f, 0.0f, 1, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	/* a corner that touches the opposite side: a bevel would pull the two
	 * apart, but not where the wall is */
	{
		g_autoptr(LrgMeshProfile) touching = lrg_mesh_profile_new (TRUE);

		lrg_mesh_profile_add_point (touching, 0, 0, FALSE);
		lrg_mesh_profile_add_point (touching, 2, 0, FALSE);
		lrg_mesh_profile_add_point (touching, 2, 1, FALSE);
		lrg_mesh_profile_add_point (touching, 1, 0, FALSE);
		lrg_mesh_profile_add_point (touching, 0, 1, FALSE);
		g_assert_null (lrg_mesh_data_new_extrude (touching, 1.0f, 0.05f, 2, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_clear_error (&error);
	}

	/* a line that comes back to where it started */
	{
		g_autoptr(LrgMeshProfile) ring = lrg_mesh_profile_new (FALSE);

		lrg_mesh_profile_add_point (ring, 0, 0, FALSE);
		lrg_mesh_profile_add_point (ring, 1, 0, FALSE);
		lrg_mesh_profile_add_point (ring, 1, 1, FALSE);
		lrg_mesh_profile_add_point (ring, 0, 0, FALSE);
		mesh = lrg_mesh_data_new_extrude (ring, 1.0f, 0.0f, 1, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_mesh_data_validate (mesh, &error));
		g_assert_no_error (error);
		assert_bounds (mesh, 0, 0, -0.5f, 1, 1, 0.5f, 1e-6f);
	}
}

static void
test_sweep (void)
{
	g_autoptr(LrgMeshProfile) circle = lrg_mesh_profile_new_circle (0.2f, 32);
	g_autoptr(LrgMeshProfile) square = lrg_mesh_profile_new_rectangle (0.2f, 0.2f, 0.0f, 1);
	g_autoptr(LrgMeshPath)    straight = lrg_mesh_path_new (FALSE);
	g_autoptr(LrgMeshPath)    frame = lrg_mesh_path_new (TRUE);
	g_autoptr(LrgMeshPath)    loop = lrg_mesh_path_new (TRUE);
	g_autoptr(LrgMeshPath)    horn = lrg_mesh_path_new (FALSE);
	g_autoptr(LrgMeshPath)    knot = lrg_mesh_path_new (TRUE);
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autoptr(GError)         error = NULL;
	const gdouble             section = 16.0 * 0.04 * sin (2.0 * G_PI / 32.0);
	guint                     i;

	lrg_mesh_path_add_point (straight, 0, 0, 0, FALSE);
	g_assert_null (lrg_mesh_data_new_sweep (circle, straight, TRUE, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	lrg_mesh_path_add_point (straight, 0, 0, 2, FALSE);
	mesh = lrg_mesh_data_new_sweep (circle, straight, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 2.0 * section, 1e-5);
	assert_uvs_readable (mesh);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.99);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* a picture frame: mitres keep the section, so the volume is exact */
	lrg_mesh_path_add_point (frame, -1, -1, 0, FALSE);
	lrg_mesh_path_add_point (frame, 1, -1, 0, FALSE);
	lrg_mesh_path_add_point (frame, 1, 1, 0, FALSE);
	lrg_mesh_path_add_point (frame, -1, 1, 0, FALSE);
	mesh = lrg_mesh_data_new_sweep (square, frame, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 0.04 * 8.0, 1e-5);
	assert_bounds (mesh, -1.1f, -1.1f, -0.1f, 1.1f, 1.1f, 0.1f, 1e-5f);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.999);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* a circle of smooth points: a torus */
	for (i = 0; i < 12; i++)
		lrg_mesh_path_add_point (loop, (gfloat) cos (G_PI * i / 6.0), 0, (gfloat) sin (G_PI * i / 6.0), TRUE);
	mesh = lrg_mesh_data_new_sweep (circle, loop, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 2.0 * G_PI * section, 0.01);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.97);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* a loop in space, with a section that shows a twist at the seam */
	for (i = 0; i < 24; i++)
	{
		gdouble a = 2.0 * G_PI * i / 24.0;

		lrg_mesh_path_add_point (knot, (gfloat) (sin (a) + 2.0 * sin (2.0 * a)),
		                         (gfloat) (cos (a) - 2.0 * cos (2.0 * a)), (gfloat) -sin (3.0 * a), TRUE);
	}
	mesh = lrg_mesh_data_new_sweep (square, knot, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, lrg_mesh_data_get_volume (mesh), 0.0);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.9);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* a horn that ends in a tip, rolling on its way: a cone */
	lrg_mesh_path_add_point_full (horn, 0, 0, 0, FALSE, 1.0f, 0.0f);
	lrg_mesh_path_add_point_full (horn, 0, 3, 0, FALSE, 0.0f, 2.0f);
	mesh = lrg_mesh_data_new_sweep (circle, horn, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, section, 0.004);
	g_assert_cmpint (lrg_mesh_data_find_submesh (mesh, "end"), ==, -1);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.9);
}

static void
test_loft (void)
{
	g_autoptr(LrgMeshProfile) big = lrg_mesh_profile_new_rectangle (2, 2, 0.0f, 1);
	g_autoptr(LrgMeshProfile) small = lrg_mesh_profile_new_rectangle (1, 1, 0.0f, 1);
	g_autoptr(LrgMeshProfile) circle = lrg_mesh_profile_new_circle (0.5f, 30);
	g_autoptr(LrgMeshProfile) line = lrg_mesh_profile_new (FALSE);
	LrgMeshProfile           *sections[3];
	g_autoptr(LrgMeshData)    mesh = NULL;
	g_autoptr(GError)         error = NULL;
	gfloat                    matrices[48];
	gint                      i;

	for (i = 0; i < 3; i++)
		lrg_math3d_identity (matrices + i * 16);
	matrices[16 + 14] = 3.0f;
	matrices[32 + 14] = 5.0f;
	sections[0] = big;
	sections[1] = small;
	sections[2] = circle;
	mesh = lrg_mesh_data_new_loft (sections, 2, matrices, 32, 1, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 3.0 / 3.0 * (4.0 + 1.0 + 2.0), 1e-4);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.999);
	assert_uvs_readable (mesh);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	/* stacked the other way it still faces outward */
	matrices[16 + 14] = -3.0f;
	mesh = lrg_mesh_data_new_loft (sections, 2, matrices, 32, 1, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, 7.0, 1e-4);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.999);
	matrices[16 + 14] = 3.0f;
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	matrices[1] = NAN;
	g_assert_null (lrg_mesh_data_new_loft (sections, 2, matrices, 32, 1, TRUE, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);
	matrices[1] = 0.0f;

	/* square to circle, curved */
	mesh = lrg_mesh_data_new_loft (sections, 3, matrices, 48, 6, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (mesh, lrg_mesh_data_get_volume (mesh), 0.0);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (mesh), >, 5.0);
	g_assert_cmpfloat (normal_agreement (mesh), >, 0.7);
	g_clear_pointer (&mesh, lrg_mesh_data_free);

	sections[1] = line;
	g_assert_null (lrg_mesh_data_new_loft (sections, 2, matrices, 32, 1, TRUE, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
}

/* ==========================================================================
 * Changes
 * ========================================================================== */

static gdouble
roughness (const LrgMeshData *mesh)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL);
	guint         n = lrg_mesh_data_get_n_vertices (mesh);
	gdouble       sum = 0.0;
	gdouble       squares = 0.0;
	guint         i;

	for (i = 0; i < n; i++)
	{
		gdouble r = sqrt (p[i * 3] * p[i * 3] + p[i * 3 + 1] * p[i * 3 + 1] + p[i * 3 + 2] * p[i * 3 + 2]);

		sum += r;
		squares += r * r;
	}
	return sqrt (MAX (squares / n - (sum / n) * (sum / n), 0.0));
}

static gfloat
bumps (const LrgMeshData *mesh,
       guint              vertex,
       const gfloat      *point,
       const gfloat      *normal,
       gpointer           user_data)
{
	g_assert_cmpuint (vertex, <, lrg_mesh_data_get_n_vertices (mesh));
	return (vertex * 2654435761u) & 0x8000u ? 0.02f : -0.02f;
}

static void
test_smooth (void)
{
	g_autoptr(LrgMeshData) rough = new_ball (1.0f, 32);
	g_autoptr(LrgMeshData) taubin = NULL;
	g_autoptr(LrgMeshData) laplace = NULL;
	g_autoptr(LrgMeshData) masked = NULL;
	g_autoptr(GError)      error = NULL;
	gdouble                volume;
	const gfloat          *before;
	const gfloat          *after;
	guint                  i;

	g_assert_true (lrg_mesh_data_displace (rough, bumps, NULL, NULL, &error));
	g_assert_no_error (error);
	volume = lrg_mesh_data_get_volume (rough);
	g_assert_cmpfloat (roughness (rough), >, 0.018);

	taubin = lrg_mesh_data_copy (rough);
	g_assert_true (lrg_mesh_data_smooth_taubin (taubin, 20, 0.5f, 0.53f, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (roughness (taubin), <, 0.006);
	assert_solid (taubin, volume, 0.02 * volume);
	g_assert_cmpfloat (normal_agreement (taubin), >, 0.9);

	laplace = lrg_mesh_data_copy (rough);
	g_assert_true (lrg_mesh_data_smooth_laplacian (laplace, 40, 1.0f, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (roughness (laplace), <, 0.01);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (laplace), <, 0.9 * volume);

	/* only the upper half */
	masked = lrg_mesh_data_copy (rough);
	lrg_mesh_data_add_layer (masked, "top", 1, 0.0f);
	before = lrg_mesh_data_get_positions (rough, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (masked); i++)
		lrg_mesh_data_edit_layer (masked, "top")[i] = before[i * 3 + 1] > 0.0f ? 1.0f : 0.0f;
	g_assert_true (lrg_mesh_data_smooth_laplacian (masked, 3, 0.5f, "top", &error));
	after = lrg_mesh_data_get_positions (masked, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (masked); i++)
		g_assert_true ((memcmp (before + i * 3, after + i * 3, 12) == 0) == (before[i * 3 + 1] <= 0.0f));
	g_assert_false (lrg_mesh_data_smooth_laplacian (masked, 3, 0.5f, "bottom", &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
}

/* Vertices at one position have one normal. */
static void
assert_smooth_normals (const LrgMeshData *mesh)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat *n = lrg_mesh_data_get_normals (mesh, NULL);
	guint         count = lrg_mesh_data_get_n_vertices (mesh);
	guint         pairs = 0;
	guint         i;
	guint         j;

	for (i = 0; i < count; i++)
		for (j = i + 1; j < count; j++)
			if (memcmp (p + i * 3, p + j * 3, 3 * sizeof (gfloat)) == 0)
			{
				g_assert_cmpfloat (n[i * 3] * n[j * 3] + n[i * 3 + 1] * n[j * 3 + 1] +
				                   n[i * 3 + 2] * n[j * 3 + 2], >, 0.999f);
				pairs++;
			}
	g_assert_cmpuint (pairs, >, 0);
}

static void
test_subdivide (void)
{
	g_autoptr(LrgMeshData) ball = new_ball (1.0f, 8);
	g_autoptr(LrgMeshData) box = new_box (2, 2, 2);
	g_autoptr(LrgMeshData) soft = NULL;
	g_autoptr(LrgMeshData) sheet = lrg_mesh_data_new ();
	g_autoptr(GError)      error = NULL;
	guint                  n = lrg_mesh_data_get_n_triangles (ball);
	guint                  slot;
	gsize                  count;
	const gfloat          *uv;
	const gfloat          *p;
	guint                  i;

	lrg_mesh_data_add_layer (ball, "height", 1, 0.0f);
	p = lrg_mesh_data_get_positions (ball, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (ball); i++)
		lrg_mesh_data_edit_layer (ball, "height")[i] = p[i * 3 + 1];
	g_assert_true (lrg_mesh_data_subdivide (ball, 2, TRUE, 180.0f, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (ball), ==, n * 16);
	assert_solid (ball, 3.7, 0.4);
	g_assert_cmpfloat (roughness (ball), <, 0.02);
	g_assert_cmpfloat (normal_agreement (ball), >, 0.95);
	p = lrg_mesh_data_get_positions (ball, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (ball); i++)
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_layer (ball, "height", NULL, NULL)[i], p[i * 3 + 1], 0.15);

	/* more vertices only: the same box, uvs still linear, slots kept */
	lrg_mesh_data_set_submesh (box, 2, "end", 5);
	soft = lrg_mesh_data_copy (box);
	g_assert_true (lrg_mesh_data_subdivide (box, 2, FALSE, 180.0f, &error));
	g_assert_no_error (error);
	assert_solid (box, 8.0, 1e-5);
	g_assert_cmpfloat (normal_agreement (box), >, 0.9999);
	assert_uvs_readable (box);
	lrg_mesh_data_get_submesh (box, 2, NULL, &slot, NULL, &count);
	g_assert_cmpuint (slot, ==, 5);
	g_assert_cmpuint (count, ==, 2 * 16 * 3);
	uv = lrg_mesh_data_get_uvs (box, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (box); i++)
		g_assert_cmpfloat_with_epsilon (uv[i * 2] * 16.0f, roundf (uv[i * 2] * 16.0f), 1e-4);

	/* rounded: creases of 90 degrees hold the box, without them it melts */
	{
		g_autoptr(LrgMeshData) creased = lrg_mesh_data_copy (soft);

		g_assert_true (lrg_mesh_data_subdivide (creased, 2, TRUE, 60.0f, &error));
		/* corners have three sharp edges and stay */
		assert_solid (creased, 8.0, 1e-5);
		g_assert_cmpfloat (normal_agreement (creased), >, 0.9999);
		g_assert_true (lrg_mesh_data_subdivide (soft, 3, TRUE, 180.0f, &error));
		assert_solid (soft, 3.6, 1.2);
		/* and is shaded without edges */
		assert_smooth_normals (soft);
	}

	/* an open sheet stays flat and its border closed in itself */
	lrg_mesh_data_add_vertex (sheet, 0, 0, 0);
	lrg_mesh_data_add_vertex (sheet, 1, 0, 0);
	lrg_mesh_data_add_vertex (sheet, 1, 1, 0);
	lrg_mesh_data_add_vertex (sheet, 0, 1, 0);
	lrg_mesh_data_add_quad (sheet, 0, 1, 2, 3);
	g_assert_true (lrg_mesh_data_subdivide (sheet, 3, TRUE, 180.0f, &error));
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (sheet), ==, 81);
	assert_bounds (sheet, 0.125f, 0.125f, 0, 0.875f, 0.875f, 0, 0.11f);

	g_assert_false (lrg_mesh_data_subdivide (ball, 8, TRUE, 180.0f, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
}

static void
test_displace (void)
{
	g_autoptr(LrgMeshData) box = new_box (2, 2, 2);
	g_autoptr(LrgMeshData) noisy = new_ball (1.0f, 32);
	g_autoptr(LrgMeshData) same = lrg_mesh_data_copy (noisy);
	g_autoptr(GError)      error = NULL;

	/* the doubled vertices of hard edges stay together */
	g_assert_true (lrg_mesh_data_subdivide (box, 3, FALSE, 180.0f, &error));
	g_assert_true (lrg_mesh_data_displace_noise (box, 0.1f, 2.0f, 3, 5, NULL, &error));
	g_assert_no_error (error);
	assert_solid (box, 8.0, 0.8);
	g_assert_cmpfloat (normal_agreement (box), >, 0.6);

	g_assert_true (lrg_mesh_data_displace_noise (noisy, 0.1f, 2.0f, 3, 5, NULL, &error));
	g_assert_true (lrg_mesh_data_displace_noise (same, 0.1f, 2.0f, 3, 5, NULL, &error));
	g_assert_cmpfloat (roughness (noisy), >, 0.02);
	assert_same_mesh (noisy, same);
}

static void
test_remesh (void)
{
	g_autoptr(LrgMeshData) mesh = new_box (1, 1, 1);
	g_autoptr(LrgMeshData) other = new_box (1, 1, 1);
	g_autoptr(LrgMeshData) sharp = NULL;
	g_autoptr(LrgMeshData) soft = NULL;
	g_autoptr(LrgMeshData) plain = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  slot;
	guint                  components;
	const gchar           *name;

	/* two boxes that overlap by half: 1.5 after joining */
	lrg_mesh_data_fill_color (mesh, 1, 0, 0, 1);
	lrg_mesh_data_fill_color (other, 0, 0, 1, 1);
	lrg_mesh_data_add_layer (mesh, "hair", 2, 0.5f);
	lrg_mesh_data_set_submesh (other, 1, "back", 3);
	lrg_mesh_data_set_material_slot_name (other, 3, "felt");
	move_mesh (other, 0.5f, 0, 0);
	lrg_mesh_data_append (mesh, other, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (mesh), 2.0, 1e-4);

	sharp = lrg_mesh_data_remesh (mesh, 0.05f, TRUE, &error);
	g_assert_no_error (error);
	assert_solid (sharp, 1.5, 0.003);
	g_assert_cmpfloat (normal_agreement (sharp), >, 0.95);
	assert_bounds (sharp, -0.5f, -0.5f, -0.5f, 1.0f, 0.5f, 0.5f, 0.003f);
	g_assert_nonnull (lrg_mesh_data_get_layer (sharp, "hair", &components, NULL));
	g_assert_cmpuint (components, ==, 2);
	g_assert_cmpint (lrg_mesh_data_find_submesh (sharp, "back"), >=, 0);
	lrg_mesh_data_get_submesh (sharp, (guint) lrg_mesh_data_find_submesh (sharp, "back"), &name, &slot, NULL, NULL);
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (sharp, slot), ==, "felt");

	soft = lrg_mesh_data_remesh (mesh, 0.0f, FALSE, &error);
	g_assert_no_error (error);
	assert_solid (soft, 1.5, 0.01);

	/* onto a mesh that knows nothing yet */
	plain = new_box (1, 1, 1);
	g_assert_true (lrg_mesh_data_transfer_attributes (plain, mesh, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_mesh_data_get_layer (plain, "hair", NULL, NULL)[0], ==, 0.5f);
	g_assert_true (lrg_mesh_data_has_attribute (plain, LRG_MESH_ATTRIBUTE_COLOR));
}

static void
test_boolean (void)
{
	g_autoptr(LrgMeshData) box = new_box (2, 2, 2);
	g_autoptr(LrgMeshData) rod = new_box (1, 1, 4);
	g_autoptr(LrgMeshData) far = new_box (1, 1, 1);
	g_autoptr(LrgMeshData) result = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat          *colors;
	const gfloat          *p;
	guint                  i;

	lrg_mesh_data_fill_color (box, 1, 0, 0, 1);
	lrg_mesh_data_fill_color (rod, 0, 1, 0, 1);

	result = lrg_mesh_data_boolean (box, rod, LRG_MESH_BOOLEAN_UNION, 0.06f, 0.0f, &error);
	g_assert_no_error (error);
	assert_solid (result, 10.0, 0.02);
	assert_bounds (result, -1, -1, -2, 1, 1, 2, 0.003f);
	g_clear_pointer (&result, lrg_mesh_data_free);

	/* a hole through the middle, with the colour of the tool */
	result = lrg_mesh_data_boolean (box, rod, LRG_MESH_BOOLEAN_SUBTRACT, 0.06f, 0.0f, &error);
	g_assert_no_error (error);
	assert_solid (result, 6.0, 0.02);
	g_assert_cmpfloat (normal_agreement (result), >, 0.95);
	p = lrg_mesh_data_get_positions (result, NULL);
	colors = lrg_mesh_data_get_colors (result, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (result); i++)
		if (fabsf (p[i * 3]) < 0.51f && fabsf (p[i * 3 + 1]) < 0.51f && fabsf (p[i * 3 + 2]) < 0.9f)
			g_assert_cmpfloat (colors[i * 4 + 1], >, 0.99f);
	g_clear_pointer (&result, lrg_mesh_data_free);

	result = lrg_mesh_data_boolean (box, rod, LRG_MESH_BOOLEAN_INTERSECT, 0.0f, 0.0f, &error);
	g_assert_no_error (error);
	assert_solid (result, 2.0, 0.005);
	g_clear_pointer (&result, lrg_mesh_data_free);

	/* a fillet where they meet makes it a little more */
	result = lrg_mesh_data_boolean (box, rod, LRG_MESH_BOOLEAN_UNION, 0.06f, 0.3f, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (result), >, 10.02);
	g_clear_pointer (&result, lrg_mesh_data_free);

	move_mesh (far, 9, 0, 0);
	g_assert_null (lrg_mesh_data_boolean (box, far, LRG_MESH_BOOLEAN_INTERSECT, 0.1f, 0.0f, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
}

/* ==========================================================================
 * Sculpting
 * ========================================================================== */

static gfloat
top_of (LrgMeshSculpt *sculpt)
{
	gfloat min[3];
	gfloat max[3];

	lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
	return max[1];
}

static void
test_sculpt_brushes (void)
{
	g_autoptr(LrgMeshData)   ball = new_ball (1.0f, 40);
	g_autoptr(LrgMeshSculpt) sculpt = NULL;
	g_autoptr(LrgMeshData)   start = NULL;
	g_autoptr(LrgMeshData)   rough = NULL;
	g_autoptr(GError)        error = NULL;
	const gfloat             top[3] = { 0, 1, 0 };
	const gfloat             up[3] = { 0, 0.5f, 0 };
	LrgMeshPoint             point;
	gdouble                  volume;

	sculpt = lrg_mesh_sculpt_new (ball, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_sculpt_get_radius (sculpt), 0.2f, 1e-3);
	start = lrg_mesh_data_copy (lrg_mesh_sculpt_get_mesh (sculpt));
	volume = lrg_mesh_data_get_volume (start);
	lrg_mesh_sculpt_set_radius (sculpt, 0.5f);
	lrg_mesh_sculpt_set_strength (sculpt, 1.0f);
	g_assert_cmpfloat (lrg_mesh_sculpt_get_strength (sculpt), ==, 1.0f);

	/* draw: the centre moves a tenth of the radius */
	g_assert_cmpint (lrg_mesh_sculpt_get_brush (sculpt), ==, LRG_SCULPT_BRUSH_DRAW);
	g_assert_cmpuint (lrg_mesh_sculpt_apply (sculpt, top, NULL), >, 50);
	g_assert_cmpfloat_with_epsilon (top_of (sculpt), 1.05f, 0.002);
	g_assert_cmpfloat (normal_agreement (lrg_mesh_sculpt_get_mesh (sculpt)), >, 0.9);
	assert_solid (lrg_mesh_sculpt_get_mesh (sculpt), volume + 0.01, 0.01);
	g_assert_true (lrg_mesh_sculpt_undo (sculpt));
	assert_same_mesh (lrg_mesh_sculpt_get_mesh (sculpt), start);
	g_assert_true (lrg_mesh_sculpt_redo (sculpt));
	g_assert_cmpfloat_with_epsilon (top_of (sculpt), 1.05f, 0.002);
	g_assert_false (lrg_mesh_sculpt_redo (sculpt));
	g_assert_true (lrg_mesh_sculpt_undo (sculpt));
	g_assert_false (lrg_mesh_sculpt_undo (sculpt));

	/* in reverse */
	lrg_mesh_sculpt_set_strength (sculpt, -1.0f);
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_INFLATE);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (lrg_mesh_sculpt_get_mesh (sculpt)), <, volume - 0.005);
	lrg_mesh_sculpt_undo (sculpt);

	/* grab follows the hand */
	lrg_mesh_sculpt_set_strength (sculpt, 1.0f);
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_GRAB);
	lrg_mesh_sculpt_apply (sculpt, top, up);
	g_assert_cmpfloat_with_epsilon (top_of (sculpt), 1.5f, 0.01);
	g_assert_true (lrg_mesh_sculpt_ray_cast (sculpt, (const gfloat[3]) { 0, 5, 0 }, (const gfloat[3]) { 0, -2, 0 },
	                                         &point));
	g_assert_cmpfloat_with_epsilon (point.position[1], 1.5f, 0.01);
	g_assert_cmpfloat_with_epsilon (point.distance, 1.75f, 0.01);
	g_assert_cmpfloat (point.normal[1], >, 0.9f);
	g_assert_false (lrg_mesh_sculpt_ray_cast (sculpt, (const gfloat[3]) { 3, 5, 0 }, (const gfloat[3]) { 0, -1, 0 },
	                                          &point));
	lrg_mesh_sculpt_undo (sculpt);
	assert_same_mesh (lrg_mesh_sculpt_get_mesh (sculpt), start);

	/* flatten cuts the top off */
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_FLATTEN);
	lrg_mesh_sculpt_set_falloff (sculpt, LRG_SCULPT_FALLOFF_CONSTANT);
	g_assert_cmpint (lrg_mesh_sculpt_get_falloff (sculpt), ==, LRG_SCULPT_FALLOFF_CONSTANT);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_true (lrg_mesh_sculpt_ray_cast (sculpt, (const gfloat[3]) { 0, 5, 0 }, (const gfloat[3]) { 0, -1, 0 },
	                                         &point));
	g_assert_cmpfloat (point.position[1], <, 0.96f);
	g_assert_cmpfloat (point.normal[1], >, 0.999f);
	lrg_mesh_sculpt_undo (sculpt);

	/* a crease is a groove, its sides pulled in */
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_CREASE);
	lrg_mesh_sculpt_set_falloff (sculpt, LRG_SCULPT_FALLOFF_SMOOTH);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_true (lrg_mesh_sculpt_ray_cast (sculpt, (const gfloat[3]) { 0, 5, 0 }, (const gfloat[3]) { 0, -1, 0 },
	                                         &point));
	g_assert_cmpfloat_with_epsilon (point.position[1], 0.95f, 0.01);
	lrg_mesh_sculpt_undo (sculpt);

	/* smooth takes noise away */
	g_clear_object (&sculpt);
	rough = lrg_mesh_data_copy (ball);
	lrg_mesh_data_displace (rough, bumps, NULL, NULL, NULL);
	sculpt = lrg_mesh_sculpt_new (rough, &error);
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_SMOOTH);
	lrg_mesh_sculpt_set_radius (sculpt, 4.0f);
	lrg_mesh_sculpt_set_strength (sculpt, 1.0f);
	lrg_mesh_sculpt_set_falloff (sculpt, LRG_SCULPT_FALLOFF_CONSTANT);
	lrg_mesh_sculpt_apply (sculpt, top, NULL);
	g_assert_cmpfloat (roughness (lrg_mesh_sculpt_get_mesh (sculpt)), <, 0.6 * roughness (rough));
}

static void
test_sculpt_symmetry (void)
{
	g_autoptr(LrgMeshData)    ball = new_ball (1.0f, 32);
	g_autoptr(LrgMeshSculpt)  sculpt = lrg_mesh_sculpt_new (ball, NULL);
	g_autoptr(LrgMeshSurface) surface = NULL;
	const LrgMeshData        *mesh = lrg_mesh_sculpt_get_mesh (sculpt);
	const gfloat              spots[9] = { 0.05f, 0.99f, 0, 0.5f, 0.8f, 0.2f, 0.9f, 0.4f, 0 };
	const gfloat             *p;
	guint                     i;
	gint                      brush;

	lrg_mesh_sculpt_set_symmetry (sculpt, LRG_SCULPT_SYMMETRY_X);
	g_assert_cmpint (lrg_mesh_sculpt_get_symmetry (sculpt), ==, LRG_SCULPT_SYMMETRY_X);
	lrg_mesh_sculpt_set_radius (sculpt, 0.35f);
	for (brush = LRG_SCULPT_BRUSH_DRAW; brush <= LRG_SCULPT_BRUSH_GRAB; brush++)
	{
		lrg_mesh_sculpt_set_brush (sculpt, (LrgSculptBrush) brush);
		/* over the middle line and away from it */
		g_assert_cmpuint (lrg_mesh_sculpt_stroke (sculpt, spots, 9), >=, 10);
	}
	surface = lrg_mesh_surface_new (mesh, NULL, NULL);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		gfloat       q[3];
		LrgMeshPoint point;

		q[0] = -p[i * 3];
		q[1] = p[i * 3 + 1];
		q[2] = p[i * 3 + 2];
		g_assert_true (lrg_mesh_surface_closest_point (surface, q, 1.0f, &point));
		g_assert_cmpfloat (point.distance, <, 2e-3f);
	}
	/* a point at the end of the world: few dabs, and an end */
	lrg_mesh_sculpt_begin_stroke (sculpt);
	g_assert_cmpuint (lrg_mesh_sculpt_stroke (sculpt, (const gfloat[6]) { 0, 9, 0, 1e30f, 9, 0 }, 6), <=, 65540);
	lrg_mesh_sculpt_end_stroke (sculpt);
	/* six strokes, six steps back */
	for (i = 0; i < 6; i++)
		g_assert_true (lrg_mesh_sculpt_undo (sculpt));
	g_assert_false (lrg_mesh_sculpt_undo (sculpt));
	g_assert_cmpmem (p, 12 * lrg_mesh_data_get_n_vertices (mesh), lrg_mesh_data_get_positions (ball, NULL),
	                 12 * lrg_mesh_data_get_n_vertices (ball));
}

static void
test_sculpt_mask (void)
{
	g_autoptr(LrgMeshData)   box = new_box (2, 2, 2);
	g_autoptr(LrgMeshSculpt) sculpt = NULL;
	g_autoptr(GError)        error = NULL;
	const LrgMeshData       *mesh;
	const gfloat             corner[3] = { 1, 1, 1 };
	const gfloat             pull[3] = { 0.3f, 0.3f, 0.3f };
	const gfloat             right[3] = { 1, 0, 0 };
	gfloat                   min[3];
	gfloat                   max[3];

	g_assert_true (lrg_mesh_data_subdivide (box, 4, FALSE, 180.0f, &error));
	sculpt = lrg_mesh_sculpt_new (box, &error);
	g_assert_no_error (error);
	mesh = lrg_mesh_sculpt_get_mesh (sculpt);

	/* protect the corner, then pull at it */
	lrg_mesh_sculpt_set_radius (sculpt, 0.6f);
	lrg_mesh_sculpt_set_strength (sculpt, 1.0f);
	lrg_mesh_sculpt_set_falloff (sculpt, LRG_SCULPT_FALLOFF_CONSTANT);
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_MASK);
	lrg_mesh_sculpt_apply (sculpt, corner, NULL);
	g_assert_nonnull (lrg_mesh_data_get_layer (mesh, LRG_MESH_SCULPT_MASK_LAYER, NULL, NULL));
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_GRAB);
	g_assert_cmpuint (lrg_mesh_sculpt_apply (sculpt, corner, pull), ==, 0);
	assert_solid (mesh, 8.0, 1e-5);

	/* free it: now it moves, and the three sides stay joined */
	lrg_mesh_sculpt_clear_mask (sculpt);
	lrg_mesh_sculpt_set_falloff (sculpt, LRG_SCULPT_FALLOFF_LINEAR);
	lrg_mesh_sculpt_apply (sculpt, corner, pull);
	lrg_mesh_data_get_bounds (mesh, min, max);
	g_assert_cmpfloat_with_epsilon (max[1], 1.3f, 1e-4);
	assert_solid (mesh, 8.05, 0.06);
	lrg_mesh_sculpt_undo (sculpt);
	lrg_mesh_sculpt_undo (sculpt);
	g_assert_cmpuint (lrg_mesh_sculpt_apply (sculpt, corner, pull), ==, 0);
	lrg_mesh_sculpt_clear_mask (sculpt);

	/* a brush larger than the box, on one side of it only */
	lrg_mesh_sculpt_set_front_only (sculpt, TRUE);
	g_assert_true (lrg_mesh_sculpt_get_front_only (sculpt));
	lrg_mesh_sculpt_set_radius (sculpt, 2.5f);
	lrg_mesh_sculpt_set_brush (sculpt, LRG_SCULPT_BRUSH_DRAW);
	lrg_mesh_sculpt_begin_stroke (sculpt);
	lrg_mesh_sculpt_apply (sculpt, right, NULL);
	lrg_mesh_sculpt_apply (sculpt, right, NULL);
	lrg_mesh_sculpt_end_stroke (sculpt);
	lrg_mesh_data_get_bounds (mesh, min, max);
	g_assert_cmpfloat (max[0], >, 1.2f);
	g_assert_cmpfloat (min[0], ==, -1.0f);
	lrg_mesh_sculpt_undo (sculpt);
	assert_bounds (mesh, -1, -1, -1, 1, 1, 1, 1e-6f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/modelling/mesher/sphere", test_mesher_sphere);
	g_test_add_func ("/modelling/mesher/bounds", test_mesher_bounds);
	g_test_add_func ("/modelling/mesher/soft-edges", test_mesher_soft_edges);
	g_test_add_func ("/modelling/mesher/sharp", test_mesher_sharp);
	g_test_add_func ("/modelling/mesher/hard-fields", test_mesher_hard_fields);
	g_test_add_func ("/modelling/mesher/material", test_mesher_material);
	g_test_add_func ("/modelling/mesher/large", test_mesher_large);
	g_test_add_func ("/modelling/shape/primitives", test_shape_primitives);
	g_test_add_func ("/modelling/shape/bounds-and-skipping", test_shape_bounds_and_skipping);
	g_test_add_func ("/modelling/shape/deformations", test_shape_deformations);
	g_test_add_func ("/modelling/shape/bend-centre", test_shape_bend_centre);
	g_test_add_func ("/modelling/shape/loose-bounds", test_shape_loose_bounds);
	g_test_add_func ("/modelling/shape/graph", test_shape_graph);
	g_test_add_func ("/modelling/shape/material", test_shape_material);
	g_test_add_func ("/modelling/shape/yaml", test_shape_yaml);
	g_test_add_func ("/modelling/shape/yaml-errors", test_shape_yaml_errors);
	g_test_add_func ("/modelling/shape/mesh-and-function", test_shape_mesh_and_function);
	g_test_add_func ("/modelling/field", test_field);
	g_test_add_func ("/modelling/profile", test_profile);
	g_test_add_func ("/modelling/lathe", test_lathe);
	g_test_add_func ("/modelling/extrude", test_extrude);
	g_test_add_func ("/modelling/large-outline", test_large_outline);
	g_test_add_func ("/modelling/sweep", test_sweep);
	g_test_add_func ("/modelling/loft", test_loft);
	g_test_add_func ("/modelling/smooth", test_smooth);
	g_test_add_func ("/modelling/subdivide", test_subdivide);
	g_test_add_func ("/modelling/displace", test_displace);
	g_test_add_func ("/modelling/remesh", test_remesh);
	g_test_add_func ("/modelling/boolean", test_boolean);
	g_test_add_func ("/modelling/sculpt/brushes", test_sculpt_brushes);
	g_test_add_func ("/modelling/sculpt/symmetry", test_sculpt_symmetry);
	g_test_add_func ("/modelling/sculpt/mask", test_sculpt_mask);
	return g_test_run ();
}
