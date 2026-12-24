/* test-groom.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for the groom module: LrgScatter, LrgInstanceSet, LrgGroomShape,
 * LrgFeather, LrgGroom and its layers, LrgGroomCoat, LrgGroomComponent.
 *
 * Headless: even spacing, density, exclusion and determinism of placement;
 * feathers in every detail (winding, bounds, texture); strands (length,
 * comb, trims, locks, curls, collision); coverage of fur and feather coats
 * by rays; rows and mirrored rows; poses and skins; `.rgroom` round trips
 * and errors; wind.
 *
 * GPU (only on the isolated X display, build-aux/xrun.sh): a furry ball, a
 * head of hair and a feathered body with wings and a tail, in every
 * detail, and the component in the wind.  LRG_TEST_GROOM_SHOTS=DIR keeps
 * the pictures.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define GPU_W (480)
#define GPU_H (400)

static gboolean gpu_ready = FALSE;

/* ==========================================================================
 * Bodies
 * ========================================================================== */

typedef void (*ShapeFunc) (gfloat *p);

/* A closed ball of radius 1, moved by @shape, facing outward. */
static LrgMeshData *
new_ball (guint     rings,
          guint     segments,
          ShapeFunc shape)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r;
	guint        s;

	for (r = 0; r <= rings; r++)
		for (s = 0; s < segments; s++)
		{
			gfloat a = (gfloat) G_PI * (gfloat) r / (gfloat) rings;
			gfloat b = 2.0f * (gfloat) G_PI * (gfloat) s / (gfloat) segments;
			gfloat p[3];

			p[0] = sinf (a) * sinf (b);
			p[1] = cosf (a);
			p[2] = sinf (a) * cosf (b);
			if (shape != NULL)
				shape (p);
			lrg_mesh_data_add_vertex (mesh, p[0], p[1], p[2]);
		}
	for (r = 0; r < rings; r++)
		for (s = 0; s < segments; s++)
		{
			guint a = r * segments + s;
			guint b = r * segments + (s + 1) % segments;

			if (r > 0)
				lrg_mesh_data_add_triangle (mesh, a, b + segments, b);
			if (r + 1 < rings)
				lrg_mesh_data_add_triangle (mesh, a, a + segments, b + segments);
		}
	lrg_mesh_data_weld (mesh, 1e-5f, 1e-4f);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (mesh), >, 0.0);
	return mesh;
}

/* A flat square of side 2 in XZ, facing +Y. */
static LrgMeshData *
new_ground (guint n)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        x;
	guint        z;

	for (z = 0; z <= n; z++)
		for (x = 0; x <= n; x++)
			lrg_mesh_data_add_vertex (mesh, 2.0f * (gfloat) x / (gfloat) n - 1.0f, 0.0f,
			                          2.0f * (gfloat) z / (gfloat) n - 1.0f);
	for (z = 0; z < n; z++)
		for (x = 0; x < n; x++)
		{
			guint a = z * (n + 1) + x;

			lrg_mesh_data_add_quad (mesh, a, a + n + 1, a + n + 2, a + 1);
		}
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static void
head_shape (gfloat *p)
{
	gfloat y = p[1];
	gfloat front = MAX (p[2], 0.0f);

	p[0] *= 0.78f;
	p[1] *= 1.02f;
	p[2] *= 0.92f;
	if (y < 0.0f)
	{
		p[0] *= 1.0f + 0.32f * y;
		p[2] *= 1.0f + 0.15f * y;
		p[2] += -0.10f * y * front;
	}
}

static void
bird_shape (gfloat *p)
{
	gfloat z = p[2];

	p[0] *= 0.62f;
	p[1] *= 0.58f;
	p[2] *= 1.25f;
	if (z < -0.3f)
	{
		gfloat t = (-0.3f - z) / 0.7f;

		p[0] *= 1.0f - 0.45f * t;
		p[1] = p[1] * (1.0f - 0.5f * t) + 0.18f * t;
	}
	if (z > 0.2f)
	{
		gfloat t = (z - 0.2f) / 0.8f;

		t = t * t * (3.0f - 2.0f * t);
		p[0] *= 1.0f - 0.25f * t;
		p[1] = 0.5f * t + p[1] * (1.0f - 0.05f * t);
	}
}

static gfloat
distance3 (const gfloat *a,
           const gfloat *b)
{
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static LrgGroomCoat *
grow (LrgGroom          *groom,
      const LrgMeshData *skin)
{
	g_autoptr(GError) error = NULL;
	LrgGroomCoat     *coat = lrg_groom_grow (groom, skin, &error);

	g_assert_no_error (error);
	g_assert_nonnull (coat);
	return coat;
}

static LrgGroomCoat *
grow_layer (LrgGroomLayer     *layer,
            const LrgMeshData *skin)
{
	g_autoptr(LrgGroom) groom = lrg_groom_new ("test");

	lrg_groom_add_layer (groom, layer);
	return grow (groom, skin);
}

/* every vertex normal is on the front side of its triangle */
static gdouble
wrong_side (const LrgMeshData *mesh)
{
	const gfloat  *pos = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat  *nrm = lrg_mesh_data_get_normals (mesh, NULL);
	gsize          n = 0;
	const guint32 *idx = lrg_mesh_data_get_indices (mesh, &n);
	guint          wrong = 0;
	gsize          t;

	for (t = 0; t + 2 < n; t += 3)
	{
		const gfloat *a = pos + (gsize) idx[t] * 3;
		const gfloat *b = pos + (gsize) idx[t + 1] * 3;
		const gfloat *c = pos + (gsize) idx[t + 2] * 3;
		gfloat        u[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gfloat        v[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		gfloat        f[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
		gfloat        sum = 0.0f;
		guint         k;

		for (k = 0; k < 3; k++)
			sum += f[0] * nrm[idx[t + k] * 3] + f[1] * nrm[idx[t + k] * 3 + 1] + f[2] * nrm[idx[t + k] * 3 + 2];
		if (sum < 0.0f)
			wrong++;
	}
	return n > 0 ? (gdouble) wrong / (n / 3) : 0.0;
}

/* ==========================================================================
 * Scatter
 * ========================================================================== */

static void
test_scatter_spacing (void)
{
	g_autoptr(LrgMeshData)    ground = new_ground (20);
	g_autoptr(LrgMeshSurface) surface = lrg_mesh_surface_new (ground, NULL, NULL);
	g_autoptr(LrgScatter)     scatter = lrg_scatter_new ();
	g_autoptr(LrgInstanceSet) set = NULL;
	const gfloat             *m;
	guint                     prefix[3] = { 100, 500, 2000 };
	guint                     n;
	guint                     p;
	guint                     i;
	guint                     j;

	g_object_set (scatter, "count", 2000, "seed", 4, NULL);
	set = lrg_scatter_generate (scatter, surface, NULL);
	n = lrg_instance_set_get_count (set);
	g_assert_cmpuint (n, ==, 2000);
	g_assert_cmpuint (lrg_instance_set_get_n_prototypes (set), ==, 0);
	m = lrg_instance_set_get_matrices (set, NULL);

	/* blue noise, and so is every beginning of the list: random points
	 * would come much closer than half of the densest packing's distance */
	for (p = 0; p < 3; p++)
	{
		gfloat packed = sqrtf (4.0f / (gfloat) prefix[p]) * 1.07f;
		gfloat least = G_MAXFLOAT;

		for (i = 0; i < prefix[p]; i++)
			for (j = 0; j < i; j++)
				least = MIN (least, distance3 (m + i * 16 + 12, m + j * 16 + 12));
		g_test_message ("%u: nearest %.4f of %.4f", prefix[p], least, packed);
		g_assert_cmpfloat (least, >, 0.55f * packed);
	}
}

static void
test_scatter_density (void)
{
	g_autoptr(LrgMeshData)    ground = new_ground (20);
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(LrgScatter)     scatter = lrg_scatter_new ();
	g_autoptr(LrgGroomShape)  hole = lrg_groom_shape_new_sphere (0.5f, 0.0f, 0.5f, 0.3f);
	g_autoptr(LrgInstanceSet) set = NULL;
	g_autoptr(LrgInstanceSet) again = NULL;
	g_autoptr(LrgInstanceSet) other = NULL;
	g_autoptr(GError)         error = NULL;
	gfloat                   *layer;
	const gfloat             *m;
	guint                     left = 0;
	guint                     right = 0;
	guint                     i;
	gsize                     a = 0;
	gsize                     b = 0;

	/* four times as dense on the right */
	g_assert_true (lrg_mesh_data_add_layer (ground, "density", 1, 0.25f));
	layer = lrg_mesh_data_edit_layer (ground, "density");
	for (i = 0; i < lrg_mesh_data_get_n_vertices (ground); i++)
		if (lrg_mesh_data_get_positions (ground, NULL)[i * 3] > 0.0f)
			layer[i] = 1.0f;
	surface = lrg_mesh_surface_new (ground, NULL, NULL);
	g_object_set (scatter, "density", 1000.0f, "density-layer", "density", "seed", 9, NULL);
	lrg_scatter_add_exclusion (scatter, hole);
	set = lrg_scatter_generate (scatter, surface, &error);
	g_assert_no_error (error);
	m = lrg_instance_set_get_matrices (set, &a);
	for (i = 0; i < lrg_instance_set_get_count (set); i++)
	{
		const gfloat *p = m + i * 16 + 12;

		if (p[0] < -0.05f)
			left++;
		if (p[0] > 0.05f)
			right++;
		g_assert_cmpfloat (lrg_groom_shape_get_distance (hole, p), >=, 0.0f);
	}
	g_test_message ("left %u, right %u", left, right);
	g_assert_cmpfloat (left, >, 475 * 0.85);
	g_assert_cmpfloat (left, <, 475 * 1.15);
	g_assert_cmpfloat (right, >, (1900 - 283) * 0.85);
	g_assert_cmpfloat (right, <, (1900 - 283) * 1.15);

	/* the same settings give the same bytes, another seed does not */
	again = lrg_scatter_generate (scatter, surface, NULL);
	lrg_instance_set_get_matrices (again, &b);
	g_assert_cmpmem (m, a * sizeof (gfloat), lrg_instance_set_get_matrices (again, NULL), b * sizeof (gfloat));
	g_object_set (scatter, "seed", 10, NULL);
	other = lrg_scatter_generate (scatter, surface, NULL);
	g_assert_cmpfloat (distance3 (m + 12, lrg_instance_set_get_matrices (other, NULL) + 12), >, 1e-4f);

	g_object_set (scatter, "mask-layer", "nothing", NULL);
	g_assert_null (lrg_scatter_generate (scatter, surface, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
}

/* a count is exact, and as even, where shapes leave little room */
static void
test_scatter_count (void)
{
	const gfloat              middle[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              rooms[3] = { 0.1f, 0.02f, 0.0f };   /* free part of the ground */
	g_autoptr(LrgMeshData)    ground = new_ground (20);
	g_autoptr(LrgMeshSurface) surface = lrg_mesh_surface_new (ground, NULL, NULL);
	guint                     r;

	for (r = 0; r < G_N_ELEMENTS (rooms); r++)
	{
		const gfloat              size[3] = { 2.0f - 2.0f * rooms[r] + (r == 2 ? 1.0f : 0.0f), 1.0f, 3.0f };
		g_autoptr(LrgScatter)     scatter = lrg_scatter_new ();
		g_autoptr(LrgGroomShape)  hole = lrg_groom_shape_new_box (middle, size);
		g_autoptr(LrgInstanceSet) set = NULL;
		const gfloat             *m;
		gfloat                    packed = sqrtf (4.0f * rooms[r] / 1000.0f) * 1.07f;
		gfloat                    least = G_MAXFLOAT;
		guint                     i;
		guint                     j;

		g_object_set (scatter, "count", 1000, NULL);
		lrg_scatter_add_exclusion (scatter, hole);
		set = lrg_scatter_generate (scatter, surface, NULL);
		if (r == 2)
		{
			g_assert_cmpuint (lrg_instance_set_get_count (set), ==, 0);
			continue;
		}
		g_assert_cmpuint (lrg_instance_set_get_count (set), ==, 1000);
		m = lrg_instance_set_get_matrices (set, NULL);
		for (i = 0; i < 1000; i++)
			for (j = 0; j < i; j++)
				least = MIN (least, distance3 (m + i * 16 + 12, m + j * 16 + 12));
		g_test_message ("%.2f free: nearest %.4f of %.4f", rooms[r], least, packed);
		g_assert_cmpfloat (least, >, 0.55f * packed);
	}
}

static void
toward_x (const gfloat *position,
          const gfloat *normal,
          gfloat       *x,
          gfloat       *y,
          gfloat       *z,
          gpointer      user_data)
{
	*x = 1.0f;
	*y = 0.0f;
	*z = 0.0f;
}

static void
count_destroy (gpointer data)
{
	(*(guint *) data)++;
}

static void
test_scatter_orientation (void)
{
	g_autoptr(LrgMeshData)    ball = new_ball (24, 48, NULL);
	g_autoptr(LrgMeshData)    spike = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)    merged = NULL;
	g_autoptr(LrgMeshSurface) surface = lrg_mesh_surface_new (ball, NULL, NULL);
	g_autoptr(LrgInstanceSet) set = NULL;
	g_autoptr(LrgGroomShape)  magnet = lrg_groom_shape_new_sphere (0.0f, 5.0f, 0.0f, 0.1f);
	LrgScatter               *scatter = lrg_scatter_new ();
	const gfloat             *m;
	const gfloat             *c;
	gfloat                    v[3];
	guint                     destroyed = 0;
	guint                     kinds[2] = { 0, 0 };
	guint                     i;
	gfloat                    lo = G_MAXFLOAT;
	gfloat                    hi = 0.0f;

	lrg_mesh_data_add_vertex (spike, -0.1f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (spike, 0.1f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (spike, 0.0f, 1.0f, 0.0f);
	lrg_mesh_data_add_triangle (spike, 0, 1, 2);
	g_assert_cmpuint (lrg_scatter_add_prototype (scatter, spike, 3.0f), ==, 0);
	g_assert_cmpuint (lrg_scatter_add_prototype (scatter, spike, 1.0f), ==, 1);
	g_object_set (scatter, "count", 400, "turn-random", 0.0f, "scale-min", 0.5f, "scale-max", 1.5f,
	              "color-random", 0.5f, NULL);
	g_assert_true (lrg_scatter_set_vector (scatter, "color", 0.5f, 0.25f, 1.0f));
	g_assert_true (lrg_scatter_get_vector (scatter, "color", v));
	g_assert_cmpfloat (v[1], ==, 0.25f);
	g_assert_false (lrg_scatter_set_vector (scatter, "density", 1.0f, 1.0f, 1.0f));
	lrg_scatter_set_field_func (scatter, toward_x, &destroyed, count_destroy);
	set = lrg_scatter_generate (scatter, surface, NULL);
	m = lrg_instance_set_get_matrices (set, NULL);
	c = lrg_instance_set_get_colors (set, NULL);
	for (i = 0; i < 400; i++, m += 16, c += 4)
	{
		gfloat scale = sqrtf (m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);

		/* up is outward, front is as far to +x as the surface lets it */
		g_assert_cmpfloat ((m[4] * m[12] + m[5] * m[13] + m[6] * m[14]) / scale, >, 0.98f);
		if (fabsf (m[12]) < 0.9f)
			g_assert_cmpfloat (m[8], >, 0.0f);
		g_assert_cmpfloat (fabsf (m[4] * m[8] + m[5] * m[9] + m[6] * m[10]), <, 1e-3f);
		lo = MIN (lo, scale);
		hi = MAX (hi, scale);
		g_assert_cmpfloat (fabsf (c[1] / c[0] - 0.5f), <, 1e-4f);
		kinds[lrg_instance_set_get_prototype_index (set, i)]++;
	}
	g_assert_cmpfloat (lo, <, 0.6f);
	g_assert_cmpfloat (hi, >, 1.4f);
	g_assert_cmpuint (kinds[0], >, 2 * kinds[1]);
	g_assert_cmpuint (kinds[1], >, 50);

	merged = lrg_instance_set_to_mesh (set);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (merged), ==, 400);
	g_assert_true (lrg_mesh_data_validate (merged, NULL));

	/* an attractor turns the fronts */
	g_object_set (magnet, "falloff", 100.0f, NULL);
	lrg_scatter_set_field_func (scatter, NULL, NULL, NULL);
	g_assert_cmpuint (destroyed, ==, 1);
	lrg_scatter_set_vector (scatter, "direction", 0.0f, 0.0f, 0.0f);
	lrg_scatter_add_attractor (scatter, magnet);
	g_clear_object (&set);
	set = lrg_scatter_generate (scatter, surface, NULL);
	m = lrg_instance_set_get_matrices (set, NULL);
	for (i = 0; i < 400; i++, m += 16)
		if (fabsf (m[13]) < 0.9f)
			g_assert_cmpfloat (m[9], >, 0.0f);
	g_object_unref (scatter);
}

static void
test_shapes (void)
{
	const gfloat             a[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat             b[3] = { 0.0f, 2.0f, 0.0f };
	const gfloat             size[3] = { 2.0f, 2.0f, 2.0f };
	const gfloat             p[3] = { 3.0f, 1.0f, 0.0f };
	const gfloat             up[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(LrgGroomShape) ball = lrg_groom_shape_new_sphere (0.0f, 1.0f, 0.0f, 1.0f);
	g_autoptr(LrgGroomShape) rod = lrg_groom_shape_new_capsule (a, b, 0.5f);
	g_autoptr(LrgGroomShape) box = lrg_groom_shape_new_box (a, size);
	g_autoptr(LrgGroomShape) half = lrg_groom_shape_new_plane (a, up);
	gfloat                   v[3];

	g_assert_cmpfloat_with_epsilon (lrg_groom_shape_get_distance (ball, p), 2.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (lrg_groom_shape_get_distance (rod, p), 2.5f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (lrg_groom_shape_get_distance (box, p), 2.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (lrg_groom_shape_get_distance (box, a), -1.0f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (lrg_groom_shape_get_distance (half, p), -1.0f, 1e-5f);
	g_assert_true (lrg_groom_shape_get_vector (rod, "end", v));
	g_assert_cmpfloat (v[1], ==, 2.0f);
	g_assert_false (lrg_groom_shape_set_vector (rod, "radius", 1.0f, 1.0f, 1.0f));

	/* no rounding makes a box vanish: a thin one becomes a thin rod */
	{
		g_autoptr(LrgGroomShape) thin = (LrgGroomShape *) g_object_new (LRG_TYPE_GROOM_SHAPE, "kind", LRG_GROOM_SHAPE_BOX, NULL);
		const gfloat             end[3] = { 0.49f, 0.0f, 0.0f };
		const gfloat             above[3] = { 0.0f, 0.5f, 0.0f };

		lrg_groom_shape_set_vector (thin, "size", 1.0f, 0.05f, 0.05f);
		g_assert_cmpfloat_with_epsilon (lrg_groom_shape_get_distance (thin, a), -0.025f, 1e-5f);
		g_assert_cmpfloat (lrg_groom_shape_get_distance (thin, end), <, 0.0f);
		g_assert_cmpfloat_with_epsilon (lrg_groom_shape_get_distance (thin, above), 0.475f, 1e-5f);
	}
}

/* ==========================================================================
 * Feathers
 * ========================================================================== */

static void
test_feather (void)
{
	guint preset;

	for (preset = LRG_FEATHER_PRESET_CONTOUR; preset <= LRG_FEATHER_PRESET_TAIL; preset++)
	{
		g_autoptr(LrgFeather)  feather = lrg_feather_new_preset ((LrgFeatherPreset) preset);
		g_autoptr(LrgFeather)  copy = lrg_feather_copy (feather);
		g_autoptr(GrlImage)    image = lrg_feather_bake_texture (feather, 3, 128, 64);
		guint                  barbs = 0;
		guint                  segments = 0;
		guint                  detail;

		g_object_get (feather, "barbs", &barbs, "barb-segments", &segments, NULL);
		for (detail = LRG_GROOM_DETAIL_FULL; detail <= LRG_GROOM_DETAIL_SIMPLE; detail++)
		{
			g_autoptr(LrgMeshData) mesh = lrg_feather_build (feather, 3, (LrgGroomDetail) detail);
			g_autoptr(LrgMeshData) same = lrg_feather_build (copy, 3, (LrgGroomDetail) detail);
			g_autoptr(LrgMeshData) other = lrg_feather_build (feather, 4, (LrgGroomDetail) detail);
			gsize                  n = 0;
			const gfloat          *uv = lrg_mesh_data_get_uvs (mesh, &n);
			gfloat                 lo[3];
			gfloat                 hi[3];
			gsize                  i;

			g_assert_true (lrg_mesh_data_validate (mesh, NULL));
			g_assert_true (lrg_mesh_data_get_bounds (mesh, lo, hi));
			g_assert_cmpfloat (lo[1], >, -0.1f);
			g_assert_cmpfloat (hi[1], >, 0.85f);
			g_assert_cmpfloat (hi[1], <, 1.4f);
			g_assert_cmpfloat (hi[0], >, 0.03f);
			g_assert_cmpfloat (-lo[0], >, 0.05f);
			g_assert_cmpfloat (wrong_side (mesh), ==, 0.0);
			for (i = 0; i < n; i++)
			{
				g_assert_cmpfloat (uv[i], >, -0.001f);
				g_assert_cmpfloat (uv[i], <, 1.001f);
			}
			g_assert_cmpmem (lrg_mesh_data_get_positions (mesh, NULL), lrg_mesh_data_get_n_vertices (mesh) * 12,
			                 lrg_mesh_data_get_positions (same, NULL), lrg_mesh_data_get_n_vertices (same) * 12);
			if (detail == LRG_GROOM_DETAIL_FULL)
			{
				g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, barbs * segments * 4 + 12 * 4 * 2);
				g_assert_cmpfloat (memcmp (lrg_mesh_data_get_positions (mesh, NULL),
				                           lrg_mesh_data_get_positions (other, NULL),
				                           lrg_mesh_data_get_n_vertices (mesh) * 12), !=, 0);
			}
			else
				g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), <=, 40);
		}

		/* the texture has a vane and clear corners */
		{
			const guint8 *px = grl_image_get_pixels (image, NULL);
			guint         solid = 0;
			gint          i;

			g_assert_cmpint (grl_image_get_width (image), ==, 128);
			g_assert_cmpint (grl_image_get_height (image), ==, 64);
			for (i = 0; i < 128 * 64; i++)
				solid += px[i * 4 + 3] > 128;
			g_test_message ("preset %u: %.0f%% covered", preset, solid / 81.92);
			g_assert_cmpuint (solid, >, 128 * 64 / (preset == LRG_FEATHER_PRESET_DOWN ? 16 : 8));
			g_assert_cmpuint (px[3], <, 32);
			g_assert_cmpuint (px[(128 * 64 - 1) * 4 + 3], <, 32);
			/* what is clear is coloured like the feather, not black */
			g_assert_cmpuint (px[0], >, 60);
		}
	}
}

static void
test_feather_settings (void)
{
	g_autoptr(LrgFeather)  feather = lrg_feather_new ();
	g_autoptr(LrgMeshData) even = lrg_feather_build (feather, 1, LRG_GROOM_DETAIL_SIMPLE);
	g_autoptr(LrgMeshData) lopsided = NULL;
	gfloat                 lo[3];
	gfloat                 hi[3];
	gfloat                 v[3];

	lrg_mesh_data_get_bounds (even, lo, hi);
	g_assert_cmpfloat (hi[0] / -lo[0], >, 0.7f);
	g_object_set (feather, "asymmetry", 0.7f, NULL);
	lopsided = lrg_feather_build (feather, 1, LRG_GROOM_DETAIL_SIMPLE);
	lrg_mesh_data_get_bounds (lopsided, lo, hi);
	g_assert_cmpfloat (hi[0] / -lo[0], <, 0.55f);

	g_assert_true (lrg_feather_set_vector (feather, "tip-color", 1.0f, 0.5f, 0.25f));
	g_assert_true (lrg_feather_get_vector (feather, "tip-color", v));
	g_assert_cmpfloat (v[2], ==, 0.25f);
	g_assert_false (lrg_feather_get_vector (feather, "barbs", v));
	g_object_set (feather, "tip-color", "0.1 0.2, 0.3", NULL);
	lrg_feather_get_vector (feather, "tip-color", v);
	g_assert_cmpfloat (v[2], ==, 0.3f);
}

/* ==========================================================================
 * Hair and fur
 * ========================================================================== */

/* the share of the skin a ray along its normal reaches */
static gdouble
bare_share (const LrgMeshData *skin,
            const LrgMeshData *coat,
            gfloat             height)
{
	g_autoptr(LrgMeshSurface) body = lrg_mesh_surface_new (skin, NULL, NULL);
	g_autoptr(LrgMeshSurface) over = lrg_mesh_surface_new (coat, NULL, NULL);
	g_autofree LrgMeshPoint  *points = NULL;
	guint                     n = 0;
	guint                     bare = 0;
	guint                     i;
	guint                     k;

	points = lrg_mesh_surface_sample_points (body, 4000, 77, &n);
	for (i = 0; i < n; i++)
	{
		gfloat origin[3];
		gfloat direction[3];

		for (k = 0; k < 3; k++)
		{
			origin[k] = points[i].position[k] + points[i].normal[k] * height;
			direction[k] = -points[i].normal[k];
		}
		bare += !lrg_mesh_surface_ray_cast (over, origin, direction, height, NULL);
	}
	return (gdouble) bare / n;
}

static void
test_fur (void)
{
	g_autoptr(LrgMeshData)   skin = new_ball (32, 64, NULL);
	g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("fur", LRG_GROOM_KIND_FUR);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgGroomCoat)  again = NULL;
	guint                    n;
	guint                    i;
	guint                    detail;
	gsize                    n_floats = 0;

	/* the coat of a body half the size: a quarter of the strands */
	lrg_groom_layer_scale (layer, 2.0f);
	coat = grow_layer (layer, skin);
	again = grow_layer (layer, skin);
	n = lrg_groom_coat_get_n_strands (coat, 0);
	g_assert_cmpuint (lrg_groom_coat_get_n_layers (coat), ==, 1);
	g_assert_cmpstr (lrg_groom_coat_get_layer_name (coat, 0), ==, "fur");
	g_assert_cmpint (lrg_groom_coat_get_layer_kind (coat, 0), ==, LRG_GROOM_KIND_FUR);
	g_assert_cmpfloat (n, >, 9000 * G_PI * 0.95);
	g_assert_cmpfloat (n, <, 9000 * G_PI * 1.05);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (again, 0), ==, n);
	for (i = 0; i < n; i += 7)
	{
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n_floats);
		guint         j;

		g_assert_cmpuint (n_floats, ==, 18);
		/* the root is in the skin, the rest outside, leaning down */
		g_assert_cmpfloat (sqrtf (p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), <, 0.999f);
		for (j = 1; j < 6; j++)
			g_assert_cmpfloat (sqrtf (p[j * 3] * p[j * 3] + p[j * 3 + 1] * p[j * 3 + 1] + p[j * 3 + 2] * p[j * 3 + 2]), >,
			                   0.999f);
		if (fabsf (p[1]) < 0.7f)
			g_assert_cmpfloat (p[16], <, p[1]);
		/* threads do not change the result */
		g_assert_cmpmem (p, n_floats * sizeof (gfloat), lrg_groom_coat_get_strand (again, 0, i, NULL),
		                 n_floats * sizeof (gfloat));
	}
	g_assert_null (lrg_groom_coat_get_strand (coat, 0, n, NULL));

	/* no bald patches */
	for (detail = LRG_GROOM_DETAIL_FULL; detail <= LRG_GROOM_DETAIL_SIMPLE; detail++)
	{
		g_autoptr(LrgMeshData) mesh = lrg_groom_coat_to_mesh (coat, (LrgGroomDetail) detail);
		gdouble                bare = bare_share (skin, mesh, 0.5f);

		g_test_message ("detail %u: %u triangles, %.1f%% bare", detail, lrg_mesh_data_get_n_triangles (mesh),
		                bare * 100.0);
		g_assert_true (lrg_mesh_data_validate (mesh, NULL));
		g_assert_cmpfloat (bare, <, 0.07);
		g_assert_cmpint (lrg_mesh_data_find_submesh (mesh, "fur"), ==, 0);
		g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (mesh, 0), ==, "fur");
		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), <, detail == LRG_GROOM_DETAIL_FULL ? 1000000 : 100000);
	}
	g_assert_null (lrg_groom_coat_layer_to_instances (coat, 0, LRG_GROOM_DETAIL_FULL));

	/* gaps show the coat's colour */
	{
		g_autoptr(LrgMeshData) tinted = lrg_mesh_data_copy (skin);
		g_autoptr(LrgMeshData) small = new_ball (4, 8, NULL);
		gfloat                 root[3];

		g_assert_true (lrg_groom_coat_tint_skin (coat, tinted));
		lrg_groom_layer_get_vector (layer, "root-color", root);
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_colors (tinted, NULL)[0], root[0] * 0.8f, 1e-4f);
		g_assert_false (lrg_groom_coat_tint_skin (coat, small));
	}
}

static LrgGroomLayer *
plain_hair (void)
{
	LrgGroomLayer *layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);

	g_object_set (layer, "density", 0.0f, "count", 400, "length", 1.0f, "length-random", 0.0f, "lift", 90.0f,
	              "lift-random", 0.0f, "comb", 0.0f, "comb-random", 0.0f, "gravity", 0.0f, "clump", 0.0f,
	              "frizz", 0.0f, "root-depth", 0.0f, "segments", 16, "soften", 0.0f, NULL);
	return layer;
}

static gfloat
strand_length (const gfloat *p,
               gsize         n_floats)
{
	gfloat l = 0.0f;
	gsize  i;

	for (i = 3; i < n_floats; i += 3)
		l += distance3 (p + i, p + i - 3);
	return l;
}

static void
test_hair_styling (void)
{
	g_autoptr(LrgMeshData) ground = new_ground (12);
	gsize                  n = 0;
	guint                  i;

	/* straight up at first */
	{
		g_autoptr(LrgGroomLayer) layer = plain_hair ();
		g_autoptr(LrgGroomCoat)  coat = grow_layer (layer, ground);
		g_autoptr(LrgMeshData)   cards = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_CARD);

		g_assert_cmpfloat (wrong_side (cards), ==, 0.0);
		g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, 400);
		for (i = 0; i < 400; i++)
		{
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n);

			g_assert_cmpfloat_with_epsilon (p[n - 2], 1.0f, 1e-3f);
			g_assert_cmpfloat_with_epsilon (p[n - 3], p[0], 1e-3f);
		}
	}
	/* combed towards +x, never through the ground */
	{
		g_autoptr(LrgGroomLayer) layer = plain_hair ();
		g_autoptr(LrgGroomCoat)  coat = NULL;

		g_object_set (layer, "comb", 1.0f, "gravity", 3.0f, "skin-offset", 0.02f, NULL);
		lrg_groom_layer_set_vector (layer, "comb-direction", 1.0f, 0.0f, 0.0f);
		coat = grow_layer (layer, ground);
		for (i = 0; i < 400; i++)
		{
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n);

			/* further on they hang over the edge */
			if (p[0] > -0.1f)
				continue;
			g_assert_cmpfloat (p[n - 3] - p[0], >, 0.7f);
			g_assert_cmpfloat (fabsf (p[n - 1] - p[2]), <, 0.05f);
			g_assert_cmpfloat (p[n - 2], >, 0.015f);
			g_assert_cmpfloat (strand_length (p, n), >, 0.9f);
			g_assert_cmpfloat (strand_length (p, n), <, 1.1f);
		}
	}
	/* a painted field, with the base direction where it is not painted */
	{
		g_autoptr(LrgGroomLayer) layer = plain_hair ();
		g_autoptr(LrgGroomCoat)  coat = NULL;
		g_autoptr(LrgMeshData)   painted = lrg_mesh_data_copy (ground);
		gfloat                  *comb;

		lrg_mesh_data_add_layer (painted, "comb", 3, 0.0f);
		comb = lrg_mesh_data_edit_layer (painted, "comb");
		for (i = 0; i < lrg_mesh_data_get_n_vertices (painted); i++)
			comb[i * 3 + 2] = lrg_mesh_data_get_positions (painted, NULL)[i * 3] > 0.0f ? 1.0f : 0.0f;
		g_object_set (layer, "comb", 1.0f, "comb-layer", "comb", "children", 0, NULL);
		lrg_groom_layer_set_vector (layer, "comb-direction", -1.0f, 0.0f, 0.0f);
		coat = grow_layer (layer, painted);
		for (i = 0; i < 400; i++)
		{
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n);

			if (p[0] > 0.3f)
				g_assert_cmpfloat (p[n - 1] - p[2], >, 0.5f);
			if (p[0] < -0.3f)
				g_assert_cmpfloat (p[n - 3] - p[0], <, -0.5f);
		}
	}
	/* cut at a plane; roots beyond it are gone */
	{
		const gfloat             at[3] = { 0.0f, 0.4f, 0.0f };
		const gfloat             up[3] = { 0.0f, 1.0f, 0.0f };
		g_autoptr(LrgGroomLayer) layer = plain_hair ();
		g_autoptr(LrgGroomShape) lid = lrg_groom_shape_new_plane (at, up);
		g_autoptr(LrgGroomShape) side = lrg_groom_shape_new_sphere (1.0f, 0.0f, 0.0f, 0.5f);
		g_autoptr(LrgGroomCoat)  coat = NULL;

		lrg_groom_layer_add_trim (layer, lid);
		lrg_groom_layer_add_trim (layer, side);
		coat = grow_layer (layer, ground);
		g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), <, 390);
		g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), >, 300);
		for (i = 0; i < lrg_groom_coat_get_n_strands (coat, 0); i++)
		{
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n);

			g_assert_cmpfloat (lrg_groom_shape_get_distance (side, p), >, 0.0f);
			g_assert_cmpfloat_with_epsilon (p[n - 2], 0.4f, 1e-3f);
		}
	}
	/* locks: tips come together, roots do not move */
	{
		g_autoptr(LrgGroomLayer) layer = plain_hair ();
		g_autoptr(LrgGroomCoat)  loose = grow_layer (layer, ground);
		g_autoptr(LrgGroomCoat)  coat = NULL;
		gfloat                   root = 0.0f;
		gfloat                   tip = 0.0f;
		guint                    j;

		g_object_set (layer, "clump", 0.95f, "clump-size", 0.4f, NULL);
		coat = grow_layer (layer, ground);
		for (i = 0; i < 400; i++)
		{
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n);
			gfloat        near_root = G_MAXFLOAT;
			gfloat        near_tip = G_MAXFLOAT;

			g_assert_cmpfloat (distance3 (p, lrg_groom_coat_get_strand (loose, 0, i, NULL)), <, 1e-5f);
			for (j = 0; j < 400; j++)
				if (j != i)
				{
					const gfloat *q = lrg_groom_coat_get_strand (coat, 0, j, NULL);

					near_root = MIN (near_root, distance3 (p, q));
					near_tip = MIN (near_tip, distance3 (p + n - 3, q + n - 3));
				}
			root += near_root / 400;
			tip += near_tip / 400;
		}
		g_test_message ("neighbours: roots %.4f, tips %.4f", root, tip);
		g_assert_cmpfloat (tip, <, 0.2f * root);
	}
	/* curls stand off by their radius */
	{
		g_autoptr(LrgGroomLayer) layer = plain_hair ();
		g_autoptr(LrgGroomCoat)  coat = NULL;

		g_object_set (layer, "curl-radius", 0.1f, "curl-turns", 2.0f, "curl-random", 1.0f, NULL);
		coat = grow_layer (layer, ground);
		for (i = 0; i < 400; i++)
		{
			const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n);
			guint         j;

			for (j = 6; j <= 16; j++)
				g_assert_cmpfloat_with_epsilon (hypotf (p[j * 3] - p[0], p[j * 3 + 2] - p[2]), 0.1f, 2e-3f);
		}
	}
}

/* many shapes of every sort, read by every thread at once */
static void
test_threads (void)
{
	g_autoptr(LrgMeshData)   ground = new_ground (8);
	g_autoptr(LrgGroomLayer) layer = plain_hair ();
	g_autoptr(LrgGroomCoat)  first = NULL;
	gsize                    n = 0;
	guint                    i;

	for (i = 0; i < 8; i++)
	{
		gfloat                   x = (gfloat) i * 0.25f - 0.9f;
		g_autoptr(LrgGroomShape) cut = lrg_groom_shape_new_sphere (x, 0.6f, 0.0f, 0.2f);
		g_autoptr(LrgGroomShape) pull = lrg_groom_shape_new_sphere (x, 0.0f, 0.5f, 0.05f);
		g_autoptr(LrgGroomShape) hole = lrg_groom_shape_new_sphere (x, 0.0f, -0.5f, 0.05f);

		g_object_set (pull, "falloff", 0.4f, NULL);
		lrg_groom_layer_add_trim (layer, cut);
		lrg_groom_layer_add_attractor (layer, pull);
		lrg_groom_layer_add_exclusion (layer, hole);
	}
	g_object_set (layer, "count", 6000, "comb", 0.6f, "children", 4, NULL);
	first = grow_layer (layer, ground);
	for (i = 0; i < 20; i++)
	{
		g_autoptr(LrgGroomCoat) again = grow_layer (layer, ground);
		guint                   last = lrg_groom_coat_get_n_strands (first, 0) - 1;

		g_assert_cmpuint (lrg_groom_coat_get_n_strands (again, 0), ==, last + 1);
		g_assert_cmpmem (lrg_groom_coat_get_strand (first, 0, last, &n), 17 * 12,
		                 lrg_groom_coat_get_strand (again, 0, last, NULL), n * sizeof (gfloat));
	}
}

/* the number of places the tips gather in */
static guint
count_locks (LrgGroomCoat *coat)
{
	guint n = lrg_groom_coat_get_n_strands (coat, 0);
	guint locks = 0;
	guint i;
	guint j;

	for (i = 0; i < n; i++)
	{
		gsize         f = 0;
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &f);

		for (j = 0; j < i; j++)
			if (distance3 (p + f - 3, lrg_groom_coat_get_strand (coat, 0, j, NULL) + f - 3) < 0.01f)
				break;
		locks += j == i;
	}
	return locks;
}

/* locks keep their distance on a small region too, by count as by density */
static void
test_hair_region_locks (void)
{
	g_autoptr(LrgMeshData)   ground = new_ground (20);
	g_autoptr(LrgGroomLayer) layer = plain_hair ();
	g_autoptr(LrgGroomCoat)  by_count = NULL;
	g_autoptr(LrgGroomCoat)  by_density = NULL;
	guint                    a;
	guint                    b;
	guint                    i;

	lrg_mesh_data_add_layer (ground, "strip", 1, 0.0f);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (ground); i++)
		lrg_mesh_data_edit_layer (ground, "strip")[i] = lrg_mesh_data_get_positions (ground, NULL)[i * 3] > 0.75f;
	g_object_set (layer, "mask-layer", "strip", "clump", 1.0f, "clump-size", 0.3f, "children", 0, "count", 1000, NULL);
	by_count = grow_layer (layer, ground);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (by_count, 0), ==, 1000);
	g_object_set (layer, "count", 0, "density", 2000.0f, NULL);
	by_density = grow_layer (layer, ground);
	a = count_locks (by_count);
	b = count_locks (by_density);
	g_test_message ("%u locks by count, %u by density", a, b);
	g_assert_cmpuint (a, <=, b + 2);
	g_assert_cmpuint (b, <=, a + 2);
}

static void
note_thread (const gfloat *position,
             const gfloat *normal,
             gfloat       *x,
             gfloat       *y,
             gfloat       *z,
             gpointer      user_data)
{
	if (g_thread_self () != user_data)
		g_error ("called on another thread");
	*x = 1.0f;
	*y = *z = 0.0f;
}

/* a comb function stays on the thread that grows, for scripts */
static void
test_field_func (void)
{
	g_autoptr(LrgMeshData)   ground = new_ground (8);
	g_autoptr(LrgGroomLayer) layer = plain_hair ();
	g_autoptr(LrgGroomLayer) feathers = lrg_groom_layer_new ("f", LRG_GROOM_KIND_FEATHERS);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgGroomCoat)  plumage = NULL;
	gsize                    n = 0;
	const gfloat            *p;

	g_object_set (layer, "count", 5000, "comb", 1.0f, NULL);
	lrg_groom_layer_set_field_func (layer, note_thread, g_thread_self (), NULL);
	coat = grow_layer (layer, ground);
	p = lrg_groom_coat_get_strand (coat, 0, 0, &n);
	g_assert_cmpfloat (p[n - 3] - p[0], >, 0.5f);
	lrg_groom_layer_set_field_func (feathers, note_thread, g_thread_self (), NULL);
	plumage = grow_layer (feathers, ground);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (plumage, 0), >, 100);
}

static void
test_hair_guides (void)
{
	g_autoptr(LrgMeshData)   ground = new_ground (8);
	g_autoptr(LrgGroomLayer) layer = plain_hair ();
	const gfloat             left[9] = { -0.8f, 0.3f, 0.0f, -0.8f, 0.8f, 0.0f, -1.3f, 0.8f, 0.0f };
	const gfloat             right[9] = { 0.8f, 0.0f, 0.0f, 0.8f, 0.5f, 0.0f, 1.3f, 0.5f, 0.0f };
	const gfloat             bad[6] = { 0.0f, 0.0f, 0.0f, 0.0f, NAN, 0.0f };
	g_autoptr(LrgGroomGuide) a = lrg_groom_guide_new (left, 9);
	g_autoptr(LrgGroomGuide) b = lrg_groom_guide_new (right, 9);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	gsize                    n = 0;
	guint                    i;

	g_assert_null (lrg_groom_guide_new (left, 3));
	g_assert_null (lrg_groom_guide_new (bad, 6));
	g_assert_cmpfloat (lrg_groom_guide_get_points (a, &n)[1], ==, 0.3f);
	g_assert_cmpuint (n, ==, 9);
	lrg_groom_layer_add_guide (layer, a);
	lrg_groom_layer_add_guide (layer, b);
	coat = grow_layer (layer, ground);
	for (i = 0; i < lrg_groom_coat_get_n_strands (coat, 0); i++)
	{
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &n);

		/* both guides rise 0.5 and then turn 0.5 to their own side */
		if (p[0] > 0.7f)
			g_assert_cmpfloat (p[n - 3] - p[0], >, 0.2f);
		if (p[0] < -0.7f)
			g_assert_cmpfloat (p[n - 3] - p[0], <, -0.2f);
		g_assert_cmpfloat (strand_length (p, n), <, 1.05f);
	}
}

/* ==========================================================================
 * Feather coats
 * ========================================================================== */

static LrgGroom *
bird_groom (void)
{
	LrgGroom                *groom = lrg_groom_new ("bird");
	g_autoptr(LrgGroomLayer) body = lrg_groom_layer_new ("body", LRG_GROOM_KIND_FEATHERS);
	guint                    k;

	lrg_groom_layer_set_vector (body, "comb-direction", 0.0f, -0.15f, -1.0f);
	g_object_set (body, "length-layer", "length", NULL);
	lrg_feather_set_vector (lrg_groom_layer_get_feather (body), "base-color", 0.45f, 0.38f, 0.3f);
	lrg_feather_set_vector (lrg_groom_layer_get_feather (body), "middle-color", 0.35f, 0.2f, 0.1f);
	lrg_feather_set_vector (lrg_groom_layer_get_feather (body), "tip-color", 0.5f, 0.3f, 0.14f);
	lrg_feather_set_vector (lrg_groom_layer_get_feather (body), "shaft-color", 0.42f, 0.26f, 0.13f);
	lrg_groom_add_layer (groom, body);
	for (k = 0; k < 3; k++)
	{
		static const gchar *const     names[3] = { "primaries", "coverts", "tail" };
		static const LrgFeatherPreset presets[3] = { LRG_FEATHER_PRESET_FLIGHT, LRG_FEATHER_PRESET_COVERT,
			                                         LRG_FEATHER_PRESET_TAIL };
		g_autoptr(LrgGroomLayer)      layer = lrg_groom_layer_new (names[k], LRG_GROOM_KIND_FEATHERS);
		g_autoptr(LrgFeather)         feather = lrg_feather_new_preset (presets[k]);
		guint                         n_rows = k == 1 ? 3 : 1;
		guint                         j;

		lrg_feather_set_vector (feather, "base-color", 0.3f, 0.22f, 0.15f);
		lrg_feather_set_vector (feather, "middle-color", 0.12f, 0.08f, 0.05f);
		lrg_feather_set_vector (feather, "tip-color", 0.05f, 0.035f, 0.025f);
		lrg_feather_set_vector (feather, "shaft-color", 0.2f, 0.14f, 0.09f);
		lrg_groom_layer_set_feather (layer, feather);
		for (j = 0; j < n_rows; j++)
		{
			g_autoptr(LrgFeatherRow) row = lrg_feather_row_new (k == 0 ? 16 : k == 1 ? 18 : 13);
			gfloat                   up = (gfloat) j;

			if (k == 2)
			{
				lrg_feather_row_set_vector (row, "start", -0.13f, 0.2f, -1.08f);
				lrg_feather_row_set_vector (row, "end", 0.13f, 0.2f, -1.08f);
				lrg_feather_row_set_vector (row, "direction-start", -0.6f, 0.1f, -1.0f);
				lrg_feather_row_set_vector (row, "direction-end", 0.6f, 0.1f, -1.0f);
				g_object_set (row, "length-start", 0.8f, "length-middle", 0.95f, "length-end", 0.8f, NULL);
				lrg_groom_layer_add_row (layer, row);
				continue;
			}
			if (k == 0)
			{
				lrg_feather_row_set_vector (row, "start", 0.55f, 0.28f, 0.35f);
				lrg_feather_row_set_vector (row, "end", 1.75f, 0.42f, 0.15f);
				lrg_feather_row_set_vector (row, "direction-start", 0.05f, 0.0f, -1.0f);
				lrg_feather_row_set_vector (row, "direction-end", 1.0f, 0.08f, -0.35f);
				g_object_set (row, "length-start", 0.75f, "length-middle", 0.95f, "length-end", 1.15f, "bend", 10.0f,
				              "snap", FALSE, "roll", -8.0f, NULL);
			}
			else
			{
				lrg_feather_row_set_vector (row, "start", 0.50f, 0.32f + 0.012f * up, 0.32f + 0.06f * up);
				lrg_feather_row_set_vector (row, "end", 1.72f, 0.45f + 0.012f * up, 0.16f + 0.05f * up);
				lrg_feather_row_set_vector (row, "direction-start", 0.05f, 0.0f, -1.0f);
				lrg_feather_row_set_vector (row, "direction-end", 0.8f, 0.05f, -0.6f);
				g_object_set (row, "length-start", 0.5f - 0.12f * up, "length-end", 0.5f - 0.12f * up, "bend", 6.0f,
				              "snap", FALSE, "roll", -6.0f, "width", 1.1f, NULL);
			}
			{
				g_autoptr(LrgFeatherRow) other = lrg_feather_row_mirrored (row, 0);

				lrg_groom_layer_add_row (layer, row);
				lrg_groom_layer_add_row (layer, other);
			}
		}
		lrg_groom_add_layer (groom, layer);
	}
	return groom;
}

static LrgMeshData *
bird_body (void)
{
	LrgMeshData *skin = new_ball (56, 96, bird_shape);
	gfloat      *length;
	guint        i;

	lrg_mesh_data_fill_color (skin, 0.4f, 0.3f, 0.2f, 1.0f);
	lrg_mesh_data_add_layer (skin, "length", 1, 1.0f);
	length = lrg_mesh_data_edit_layer (skin, "length");
	for (i = 0; i < lrg_mesh_data_get_n_vertices (skin); i++)
		length[i] = 1.0f - 0.65f * CLAMP ((lrg_mesh_data_get_positions (skin, NULL)[i * 3 + 2] - 0.3f) / 0.7f, 0.0f, 1.0f);
	return skin;
}

static void
test_feather_coat (void)
{
	g_autoptr(LrgMeshData)    skin = bird_body ();
	g_autoptr(LrgGroom)       groom = bird_groom ();
	g_autoptr(LrgGroomCoat)   coat = grow (groom, skin);
	g_autoptr(LrgMeshSurface) body = lrg_mesh_surface_new (skin, NULL, NULL);
	g_autoptr(LrgMeshData)    plumage = lrg_groom_coat_layer_to_mesh (coat, 0, LRG_GROOM_DETAIL_SIMPLE);
	g_autoptr(LrgMeshSurface) over = lrg_mesh_surface_new (plumage, NULL, NULL);
	guint                     n = lrg_groom_coat_get_n_strands (coat, 0);
	guint                     open_roots = 0;
	guint                     inside = 0;
	guint                     detail;
	guint                     i;
	guint                     k;
	gsize                     f = 0;

	g_assert_cmpuint (lrg_groom_coat_get_n_layers (coat), ==, 4);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 1), ==, 32);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 2), ==, 108);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 3), ==, 13);

	for (i = 0; i < n; i++)
	{
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, &f);
		LrgMeshPoint  at;
		LrgMeshPoint  hit;
		gfloat        origin[3];
		gfloat        direction[3];
		guint         j;

		/* shafts stay outside, close to the skin */
		for (j = 3; j < f; j += 3)
		{
			g_assert_true (lrg_mesh_surface_closest_point (body, p + j, G_MAXFLOAT, &at));
			inside += at.backface;
			g_assert_cmpfloat (at.distance, <, 0.12f);
		}
		/* a root is under another feather, seen from outside */
		g_assert_true (lrg_mesh_surface_closest_point (body, p, G_MAXFLOAT, &at));
		for (k = 0; k < 3; k++)
		{
			origin[k] = at.position[k] + at.normal[k] * 0.3f;
			direction[k] = -at.normal[k];
		}
		if (!lrg_mesh_surface_ray_cast (over, origin, direction, 0.3f, &hit) || hit.distance > 0.298f)
			open_roots++;
	}
	g_test_message ("%u feathers, %u open roots, %u points inside", n, open_roots, inside);
	g_assert_cmpuint (inside, ==, 0);
	/* also where the comb field begins, at the front of the head */
	g_assert_cmpuint (open_roots, <=, n / 1000);

	for (detail = LRG_GROOM_DETAIL_FULL; detail <= LRG_GROOM_DETAIL_SIMPLE; detail++)
	{
		g_autoptr(LrgMeshData) mesh = lrg_groom_coat_to_mesh (coat, (LrgGroomDetail) detail);
		g_autoptr(LrgMeshData) layer = lrg_groom_coat_layer_to_mesh (coat, 0, (LrgGroomDetail) detail);
		gdouble                bare = bare_share (skin, layer, 0.3f);

		g_test_message ("detail %u: %u triangles, %.2f%% bare", detail, lrg_mesh_data_get_n_triangles (mesh), bare * 100);
		g_assert_true (lrg_mesh_data_validate (mesh, NULL));
		g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 4);
		g_assert_cmpint (lrg_mesh_data_find_material_slot (mesh, "tail"), ==, 3);
		g_assert_cmpfloat (bare, <, detail == LRG_GROOM_DETAIL_FULL ? 0.025 : 0.005);
		/* mirrored feathers keep their front */
		g_assert_cmpfloat (wrong_side (mesh), <, 0.01);
	}

	/* the instanced form places the same feathers */
	{
		g_autoptr(LrgInstanceSet) set = lrg_groom_coat_layer_to_instances (coat, 1, LRG_GROOM_DETAIL_SIMPLE);
		g_autoptr(LrgMeshData)    from_set = lrg_instance_set_to_mesh (set);
		g_autoptr(LrgMeshData)    mesh = lrg_groom_coat_layer_to_mesh (coat, 1, LRG_GROOM_DETAIL_SIMPLE);
		gfloat                    lo[2][3];
		gfloat                    hi[2][3];

		g_assert_cmpuint (lrg_instance_set_get_count (set), ==, 32);
		g_assert_nonnull (lrg_instance_set_get_prototype (set, 0));
		g_assert_null (lrg_instance_set_get_prototype (set, 6));
		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (from_set), ==, lrg_mesh_data_get_n_triangles (mesh));
		g_assert_cmpfloat (wrong_side (from_set), <, 0.02);
		lrg_mesh_data_get_bounds (from_set, lo[0], hi[0]);
		lrg_mesh_data_get_bounds (mesh, lo[1], hi[1]);
		g_assert_cmpfloat (distance3 (lo[0], lo[1]), <, 0.12f);
		g_assert_cmpfloat (distance3 (hi[0], hi[1]), <, 0.12f);
	}

	/* the other wing is the first one mirrored */
	{
		const gfloat *p = lrg_groom_coat_get_strand (coat, 1, 0, &f);
		const gfloat *q = lrg_groom_coat_get_strand (coat, 1, 16, NULL);

		g_assert_cmpfloat_with_epsilon (p[0], -q[0], 0.05f);
		g_assert_cmpfloat_with_epsilon (p[f - 1], q[f - 1], 0.1f);
	}
}

static void
test_regions (void)
{
	g_autoptr(LrgMeshData)   skin = new_ball (24, 48, NULL);
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("two");
	g_autoptr(LrgGroomLayer) a = lrg_groom_layer_new ("a", LRG_GROOM_KIND_FUR);
	g_autoptr(LrgGroomLayer) b = lrg_groom_layer_new ("b", LRG_GROOM_KIND_FUR);
	g_autoptr(LrgGroomLayer) off = lrg_groom_layer_new ("off", LRG_GROOM_KIND_FUR);
	g_autoptr(LrgGroomShape) bald = lrg_groom_shape_new_sphere (1.0f, 0.0f, 0.0f, 0.4f);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(GError)        error = NULL;
	g_autofree guint32      *parts = NULL;
	guint                    n = lrg_mesh_data_get_n_triangles (skin);
	guint                    i;
	gfloat                   density;

	/* the upper half is a submesh, the lower a mask */
	parts = g_new (guint32, n);
	for (i = 0; i < n; i++)
		parts[i] = lrg_mesh_data_get_positions (skin, NULL)[lrg_mesh_data_get_indices (skin, NULL)[i * 3] * 3 + 1] > 0.0f;
	lrg_mesh_data_begin_submesh (skin, "upper", 0);
	g_assert_true (lrg_mesh_data_assign_submeshes (skin, parts, n));
	lrg_mesh_data_add_layer (skin, "lower", 1, 0.0f);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (skin); i++)
		lrg_mesh_data_edit_layer (skin, "lower")[i] = lrg_mesh_data_get_positions (skin, NULL)[i * 3 + 1] < 0.0f;
	g_object_set (a, "density", 500.0f, "submesh", "upper", NULL);
	g_object_set (b, "density", 500.0f, "mask-layer", "lower", NULL);
	g_object_set (off, "enabled", FALSE, NULL);
	lrg_groom_layer_add_exclusion (a, bald);
	lrg_groom_add_layer (groom, a);
	lrg_groom_add_layer (groom, off);
	lrg_groom_add_layer (groom, b);
	coat = grow (groom, skin);
	g_assert_cmpuint (lrg_groom_coat_get_n_layers (coat), ==, 2);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), >, 2000);
	for (i = 0; i < lrg_groom_coat_get_n_strands (coat, 0); i++)
	{
		const gfloat *p = lrg_groom_coat_get_strand (coat, 0, i, NULL);

		g_assert_cmpfloat (p[1], >, -0.15f);
		g_assert_cmpfloat (lrg_groom_shape_get_distance (bald, p), >, -0.01f);
	}
	for (i = 0; i < lrg_groom_coat_get_n_strands (coat, 1); i++)
		g_assert_cmpfloat (lrg_groom_coat_get_strand (coat, 1, i, NULL)[1], <, 0.14f);   /* one ring of the ball */
	g_clear_object (&coat);

	g_object_set (a, "submesh", "nowhere", NULL);
	g_assert_null (lrg_groom_grow (groom, skin, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_assert_nonnull (strstr (error->message, "Layer 'a'"));
	g_assert_nonnull (strstr (error->message, "nowhere"));

	/* twice the size, a quarter of the density */
	lrg_groom_layer_scale (b, 2.0f);
	g_object_get (b, "density", &density, NULL);
	g_assert_cmpfloat (density, ==, 125.0f);
	g_assert_true (lrg_groom_remove_layer (groom, 1));
	g_assert_false (lrg_groom_remove_layer (groom, 2));
	g_assert_cmpuint (lrg_groom_get_n_layers (groom), ==, 2);
	g_assert_true (lrg_groom_get_layer (groom, 1) == b);
}

/* max-count holds for every way of growing, and what cannot fit in memory
 * is an error, not an abort */
static void
test_limits (void)
{
	g_autoptr(LrgMeshData)   skin = new_ball (24, 48, NULL);
	g_autoptr(LrgGroomLayer) feathers = lrg_groom_layer_new ("f", LRG_GROOM_KIND_FEATHERS);
	g_autoptr(LrgGroom)      groom = NULL;
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(GError)        error = NULL;
	guint                    i;

	g_object_set (feathers, "max-count", 200, NULL);
	coat = grow_layer (feathers, skin);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, 200);
	g_clear_object (&coat);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgFeatherRow) row = lrg_feather_row_new (90);

		lrg_groom_layer_add_row (feathers, row);
	}
	coat = grow_layer (feathers, skin);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, 200);
	g_clear_object (&coat);

	groom = lrg_groom_new_from_data ("layers:\n- name: big\n  segments: 256\n  count: 100000000\n  max-count: 100000000\n",
	                                 -1, &error);
	g_assert_no_error (error);
	g_assert_null (lrg_groom_grow (groom, skin, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_test_message ("%s", error->message);
	g_clear_error (&error);

	/* few points, too many strands */
	g_object_set (lrg_groom_get_layer (groom, 0), "segments", 1, NULL);
	g_assert_null (lrg_groom_grow (groom, skin, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);

	/* 20000 vertices 10000 times */
	{
		g_autoptr(LrgInstanceSet) set = lrg_instance_set_new ();
		g_autoptr(LrgMeshData)    dense = lrg_mesh_data_new ();
		g_autoptr(LrgMeshData)    merged = NULL;
		g_autofree gfloat        *zeros = g_new0 (gfloat, 60000);
		const gfloat              m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

		lrg_mesh_data_add_vertices (dense, zeros, 60000);
		lrg_instance_set_add_prototype (set, dense);
		for (i = 0; i < 10000; i++)
			lrg_instance_set_add (set, m, NULL, 0);
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*too many for one mesh*");
		merged = lrg_instance_set_to_mesh (set);
		g_test_assert_expected_messages ();
		g_assert_true (lrg_mesh_data_is_empty (merged));
	}
}

/* layers of a skin that hold nonsense give a coat of numbers all the same */
static void
test_hostile_layers (void)
{
	g_autoptr(LrgMeshData) skin = new_ball (12, 24, NULL);
	guint                  n = lrg_mesh_data_get_n_vertices (skin);
	gfloat                *a;
	gfloat                *b;
	guint                  i;
	guint                  kind;

	lrg_mesh_data_add_layer (skin, "a", 1, 1.0f);
	lrg_mesh_data_add_layer (skin, "b", 3, 1.0f);
	a = lrg_mesh_data_edit_layer (skin, "a");
	b = lrg_mesh_data_edit_layer (skin, "b");
	for (i = 0; i < n; i++)
	{
		const gfloat odd[4] = { NAN, INFINITY, -3.0f, 3e38f };

		if (i % 5 < 4)
			a[i] = b[i * 3 + i % 3] = odd[i % 5];
	}
	for (kind = LRG_GROOM_KIND_HAIR; kind <= LRG_GROOM_KIND_FEATHERS; kind++)
	{
		g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new ("x", (LrgGroomKind) kind);
		g_autoptr(LrgGroomCoat)  coat = NULL;
		g_autoptr(LrgMeshData)   mesh = NULL;
		gsize                    n_floats = 0;
		const gfloat            *v;
		gsize                    k;

		g_object_set (layer, "max-count", 300, "length-layer", "a", "comb-layer", "b", "color-layer", "b",
		              "skin-color", 1.0f, NULL);
		coat = grow_layer (layer, skin);
		g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), >, 0);
		mesh = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_SIMPLE);
		v = lrg_mesh_data_get_positions (mesh, &n_floats);
		for (k = 0; k < n_floats; k++)
			g_assert_true (isfinite (v[k]));
		v = lrg_mesh_data_get_colors (mesh, &n_floats);
		for (k = 0; k < n_floats; k++)
			g_assert_true (isfinite (v[k]));

		/* where nearly every place is nonsense there may be no strand */
		g_object_set (layer, "density-layer", "a", "mask-layer", "a", NULL);
		g_clear_object (&coat);
		coat = grow_layer (layer, skin);
		g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), <=, 300);
	}
}

/* growing leaves the document as it was */
static void
test_grow_keeps_document (void)
{
	g_autoptr(LrgMeshData)  skin = new_ball (16, 32, NULL);
	g_autoptr(LrgGroom)     groom = lrg_groom_new_from_data ("layers:\n- name: a\n  kind: feathers\n  count: 50\n", -1, NULL);
	g_autoptr(LrgGroomCoat) coat = NULL;
	g_autofree gchar       *before = lrg_groom_save_to_data (groom, NULL, NULL);
	g_autofree gchar       *after = NULL;

	coat = grow (groom, skin);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, 50);
	after = lrg_groom_save_to_data (groom, NULL, NULL);
	g_assert_cmpstr (before, ==, after);
}

/* nothing to grow on, and nothing to grow */
static void
test_empty (void)
{
	g_autoptr(LrgMeshData)   nothing = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)   ground = new_ground (2);
	g_autoptr(LrgGroomLayer) hair = lrg_groom_layer_new (NULL, LRG_GROOM_KIND_HAIR);
	g_autoptr(LrgGroomLayer) feathers = lrg_groom_layer_new ("f", LRG_GROOM_KIND_FEATHERS);
	g_autoptr(LrgFeatherRow) row = lrg_feather_row_new (5);
	g_autoptr(LrgGroom)      groom = lrg_groom_new (NULL);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgMeshData)   mesh = NULL;
	guint                    detail;

	lrg_groom_add_layer (groom, hair);
	lrg_groom_add_layer (groom, feathers);
	coat = grow (groom, nothing);
	for (detail = 0; detail < 3; detail++)
	{
		g_autoptr(LrgMeshData) m = lrg_groom_coat_to_mesh (coat, (LrgGroomDetail) detail);

		g_assert_true (lrg_mesh_data_is_empty (m));
	}
	g_clear_object (&coat);
	lrg_groom_layer_add_row (feathers, row);
	coat = grow (groom, nothing);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 1), ==, 0);
	g_clear_object (&coat);

	g_object_set (hair, "density", 0.0f, "length", 0.0f, NULL);
	coat = grow (groom, ground);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, 0);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 1), ==, 5);
	mesh = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_CARD);
	g_assert_cmpint (lrg_mesh_data_find_material_slot (mesh, "f"), ==, 1);
	g_clear_object (&coat);

	/* a length of zero on some of the skin */
	g_object_set (hair, "density", 300.0f, NULL);
	coat = grow (groom, ground);
	g_assert_cmpuint (lrg_groom_coat_get_n_strands (coat, 0), ==, 0);
}

/* ==========================================================================
 * Poses
 * ========================================================================== */

static void
test_pose (void)
{
	g_autoptr(LrgMeshData)   skin = new_ball (24, 48, NULL);
	g_autoptr(LrgMeshData)   turned = NULL;
	g_autoptr(LrgMeshData)   other = new_ground (4);
	g_autoptr(LrgGroom)      groom = lrg_groom_new ("pose");
	g_autoptr(LrgGroomLayer) fur = lrg_groom_layer_new ("fur", LRG_GROOM_KIND_FUR);
	g_autoptr(LrgGroomLayer) feathers = lrg_groom_layer_new ("feathers", LRG_GROOM_KIND_FEATHERS);
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgGroomCoat)  posed = NULL;
	g_autoptr(LrgMeshData)   mesh = NULL;
	g_autoptr(GError)        error = NULL;
	/* a quarter turn around z, then up: x -> y, y -> -x */
	const gfloat             m[16] = { 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 5, 0, 1 };
	guint                    layer;
	guint                    i;
	guint                    n = lrg_mesh_data_get_n_vertices (skin);

	g_object_set (fur, "density", 300.0f, NULL);
	lrg_groom_add_layer (groom, fur);
	lrg_groom_add_layer (groom, feathers);

	/* two bones: the right half and the left half */
	for (i = 0; i < n; i++)
	{
		const guint16 joints[4] = { lrg_mesh_data_get_positions (skin, NULL)[i * 3] > 0.0f ? 7 : 3, 0, 0, 0 };
		const gfloat  weights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };

		lrg_mesh_data_set_vertex_skin (skin, i, joints, weights);
	}
	coat = grow (groom, skin);
	turned = lrg_mesh_data_copy (skin);
	lrg_mesh_data_transform (turned, m);
	posed = lrg_groom_coat_pose (coat, turned, &error);
	g_assert_no_error (error);
	for (layer = 0; layer < 2; layer++)
		for (i = 0; i < lrg_groom_coat_get_n_strands (coat, layer); i++)
		{
			gsize         f = 0;
			const gfloat *p = lrg_groom_coat_get_strand (coat, layer, i, &f);
			const gfloat *q = lrg_groom_coat_get_strand (posed, layer, i, NULL);
			gsize         j;

			for (j = 0; j < f; j += 3)
			{
				g_assert_cmpfloat_with_epsilon (q[j], -p[j + 1], 2e-3f);
				g_assert_cmpfloat_with_epsilon (q[j + 1], p[j] + 5.0f, 2e-3f);
				g_assert_cmpfloat_with_epsilon (q[j + 2], p[j + 2], 2e-3f);
			}
		}
	g_assert_null (lrg_groom_coat_pose (coat, other, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);

	/* and every strand is skinned like its root */
	mesh = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_SIMPLE);
	g_assert_true (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_WEIGHTS));
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		const guint16 *j = lrg_mesh_data_get_joints (mesh, NULL) + i * 4;
		const gfloat  *w = lrg_mesh_data_get_weights (mesh, NULL) + i * 4;
		gfloat         x = lrg_mesh_data_get_positions (mesh, NULL)[i * 3];

		g_assert_cmpfloat_with_epsilon (w[0] + w[1] + w[2] + w[3], 1.0f, 1e-4f);
		if (x > 0.4f)
			g_assert_cmpuint (j[0], ==, 7);
		if (x < -0.4f)
			g_assert_cmpuint (j[0], ==, 3);
	}
}

static void
test_wind (void)
{
	g_autoptr(LrgMeshData)   ground = new_ground (4);
	g_autoptr(LrgMeshData)   bare = new_ground (4);
	g_autoptr(LrgGroomLayer) layer = plain_hair ();
	g_autoptr(LrgGroomCoat)  coat = grow_layer (layer, ground);
	g_autoptr(LrgMeshData)   rest = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_FULL);
	g_autoptr(LrgMeshData)   blown = lrg_mesh_data_copy (rest);
	const gfloat             wind[3] = { 1.0f, 0.0f, 0.0f };
	guint                    i;

	g_assert_cmpfloat (wrong_side (rest), ==, 0.0);
	g_assert_true (lrg_groom_sway_mesh (blown, rest, wind, 0.0f, 1.0f));
	for (i = 0; i < lrg_mesh_data_get_n_vertices (rest); i++)
	{
		const gfloat *p = lrg_mesh_data_get_positions (rest, NULL) + i * 3;
		const gfloat *q = lrg_mesh_data_get_positions (blown, NULL) + i * 3;
		gfloat        t = lrg_mesh_data_get_uvs (rest, NULL)[i * 2];

		g_assert_cmpfloat_with_epsilon (q[0] - p[0], t * t / sqrtf (2.0f), 1e-3f);
		g_assert_cmpfloat (q[1], ==, p[1]);
	}
	/* gusts differ from one moment to another, roots never move */
	g_assert_true (lrg_groom_sway_mesh (blown, rest, wind, 1.0f, 1.0f));
	g_assert_cmpfloat (lrg_mesh_data_get_positions (blown, NULL)[0], ==, lrg_mesh_data_get_positions (rest, NULL)[0]);
	/* the component starts its clock again after this many seconds: no jump */
	{
		g_autoptr(LrgMeshData) later = lrg_mesh_data_copy (rest);

		g_assert_true (lrg_groom_sway_mesh (later, rest, wind, 1.0f, 1.0f + 62.8318531f));
		for (i = 0; i < lrg_mesh_data_get_n_vertices (rest) * 3; i++)
			g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_positions (later, NULL)[i],
			                                lrg_mesh_data_get_positions (blown, NULL)[i], 1e-3f);
	}
	g_assert_false (lrg_groom_sway_mesh (bare, NULL, wind, 0.0f, 0.0f));
	g_assert_false (lrg_groom_sway_mesh (blown, bare, wind, 0.0f, 0.0f));
}

static void
test_component (void)
{
	g_autoptr(LrgMeshData)       ground = new_ground (4);
	g_autoptr(LrgGroomLayer)     layer = plain_hair ();
	g_autoptr(LrgGroomCoat)      coat = grow_layer (layer, ground);
	g_autoptr(LrgGroomComponent) component = lrg_groom_component_new (coat);
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new ();
	g_autoptr(LrgMaterial)       material = lrg_material_new ();
	gfloat                       v[3];
	guint                        i;

	g_assert_true (lrg_groom_component_get_coat (component) == coat);
	g_assert_cmpint (lrg_groom_component_select_detail (component, 1.0f), ==, LRG_GROOM_DETAIL_CARD);
	g_assert_cmpint (lrg_groom_component_select_detail (component, 100.0f), ==, LRG_GROOM_DETAIL_SIMPLE);
	g_object_set (component, "best-detail", LRG_GROOM_DETAIL_FULL, NULL);
	g_assert_cmpint (lrg_groom_component_select_detail (component, 1.0f), ==, LRG_GROOM_DETAIL_FULL);
	g_assert_cmpint (lrg_groom_component_select_detail (component, 10.0f), ==, LRG_GROOM_DETAIL_CARD);
	lrg_groom_component_set_layer_material (component, 2, material);
	lrg_groom_component_set_layer_material (component, 2, NULL);

	/* settles on the wind */
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_groom_component_set_wind (component, 0.5f, 0.0f, 0.0f);
	lrg_groom_component_get_wind (component, v);
	g_assert_cmpfloat (v[0], ==, 0.5f);
	for (i = 0; i < 300; i++)
		lrg_component_update (LRG_COMPONENT (component), 1.0f / 60.0f);
	lrg_groom_component_get_sway (component, v);
	g_assert_cmpfloat_with_epsilon (v[0], 0.5f, 1e-3f);

	/* and lags behind a moving body: 4 units a second towards +z */
	lrg_groom_component_set_wind (component, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < 300; i++)
	{
		lrg_entity3d_set_position_xyz (entity, 0.0f, 0.0f, (gfloat) i * 4.0f / 60.0f);
		lrg_component_update (LRG_COMPONENT (component), 1.0f / 60.0f);
	}
	lrg_groom_component_get_sway (component, v);
	g_assert_cmpfloat_with_epsilon (v[2], -0.2f, 5e-3f);
	/* a long frame does not blow up the spring */
	lrg_component_update (LRG_COMPONENT (component), 5.0f);
	lrg_groom_component_get_sway (component, v);
	g_assert_cmpfloat (fabsf (v[2]), <, 1.0f);
}

static void
write_text (const gchar *directory,
            const gchar *name,
            const gchar *text)
{
	g_autofree gchar *path = g_build_filename (directory, name, NULL);

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static void
name_groom (LrgGroomComponent *component,
            const gchar       *directory,
            const gchar       *name)
{
	g_autofree gchar *path = name != NULL ? g_build_filename (directory, name, NULL) : NULL;

	g_object_set (component, "groom-path", path, NULL);
}

static guint
count_strands (LrgGroomComponent *component)
{
	LrgGroomCoat *coat = lrg_groom_component_get_coat (component);

	return coat != NULL ? lrg_groom_coat_get_n_strands (coat, 0) : 0;
}

static gfloat
skin_red (LrgMeshRendererComponent *renderer)
{
	const gfloat *colors = lrg_mesh_data_get_colors (lrg_mesh_renderer_component_get_mesh_data (renderer), NULL);

	return colors != NULL ? colors[0] : -1.0f;
}

/* Another file while the game runs is another coat, and the skin under it is
 * not coloured by the one before. */
static void
test_component_file (void)
{
	g_autofree gchar            *directory = g_dir_make_tmp ("lrg-groom-XXXXXX", NULL);
	g_autoptr(LrgMeshData)       ground = new_ground (4);
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new ();
	g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new_mesh_data (ground);
	g_autoptr(LrgGroomComponent) component = lrg_groom_component_new (NULL);
	g_autoptr(LrgGroomLayer)     layer = plain_hair ();
	g_autoptr(LrgGroomCoat)      own = grow_layer (layer, ground);
	gfloat                       red;
	guint                        i;

	write_text (directory, "few.rgroom", "layers:\n- name: a\n  density: 0\n  count: 100\n  root-color: 1 0 0\n");
	write_text (directory, "many.rgroom", "layers:\n- name: b\n  density: 0\n  count: 300\n  root-color: 0 0 1\n");
	lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
	name_groom (component, directory, "few.rgroom");
	g_object_set (component, "tint-skin", TRUE, NULL);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	g_assert_cmpuint (count_strands (component), ==, 100);
	g_assert_cmpfloat (skin_red (renderer), >, 0.0f);

	/* drawn until the new one is there */
	name_groom (component, directory, "many.rgroom");
	g_assert_cmpuint (count_strands (component), ==, 100);
	lrg_component_update (LRG_COMPONENT (component), 0.02f);
	g_assert_cmpuint (count_strands (component), ==, 300);
	red = skin_red (renderer);
	/* as if it had been the first */
	{
		g_autoptr(LrgEntity3D)    other = lrg_entity3d_new ();
		g_autoptr(LrgMeshRendererComponent) fresh = lrg_mesh_renderer_component_new_mesh_data (ground);
		g_autoptr(LrgGroomComponent) first = lrg_groom_component_new (NULL);

		lrg_entity3d_add_component (other, LRG_COMPONENT (fresh));
		name_groom (first, directory, "many.rgroom");
		g_object_set (first, "tint-skin", TRUE, NULL);
		lrg_entity3d_add_component (other, LRG_COMPONENT (first));
		g_assert_cmpfloat (red, ==, skin_red (fresh));
	}
	/* the tint alone can go and come */
	g_object_set (component, "tint-skin", FALSE, NULL);
	lrg_component_update (LRG_COMPONENT (component), 0.02f);
	g_assert_cmpuint (count_strands (component), ==, 300);
	g_assert_cmpfloat (skin_red (renderer), ==, -1.0f);
	g_object_set (component, "tint-skin", TRUE, NULL);
	lrg_component_update (LRG_COMPONENT (component), 0.02f);
	g_assert_cmpfloat (skin_red (renderer), ==, red);

	/* no file, no coat */
	name_groom (component, directory, NULL);
	g_assert_null (lrg_groom_component_get_coat (component));
	g_assert_cmpfloat (skin_red (renderer), ==, -1.0f);
	/* one set by hand comes first */
	lrg_groom_component_set_coat (component, own);
	name_groom (component, directory, "few.rgroom");
	for (i = 0; i < 2; i++)
		lrg_component_update (LRG_COMPONENT (component), 0.02f);
	g_assert_true (lrg_groom_component_get_coat (component) == own);

	{
		g_autofree gchar *few = g_build_filename (directory, "few.rgroom", NULL);
		g_autofree gchar *many = g_build_filename (directory, "many.rgroom", NULL);

		g_unlink (few);
		g_unlink (many);
		g_rmdir (directory);
	}
}

/* A coat from the asset cache is the one that was put there: the strands on
 * its cards begin where root-spread says. */
static void
test_component_cached (void)
{
	g_autofree gchar            *directory = g_dir_make_tmp ("lrg-groom-XXXXXX", NULL);
	g_autofree gchar            *path = g_build_filename (directory, "soft.rgroom", NULL);
	g_autoptr(LrgMeshData)       ground = new_ground (4);
	GrlImage                    *picture[2] = { NULL, NULL };
	Color                       *colors[2];
	gint                         width;
	gint                         height;
	guint                        k;
	guint                        soft = 0;
	gint                         i;

	write_text (directory, "soft.rgroom", "layers:\n- name: a\n  density: 0\n  count: 100\n  root-spread: 0.7\n");
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgEntity3D)  entity = lrg_entity3d_new ();
		g_autoptr(LrgGroomComponent) component = lrg_groom_component_new (NULL);
		g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new_mesh_data (ground);

		lrg_entity3d_add_component (entity, LRG_COMPONENT (renderer));
		g_object_set (component, "groom-path", path, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
		g_assert_nonnull (lrg_groom_component_get_coat (component));
		picture[k] = lrg_groom_coat_bake_texture (lrg_groom_component_get_coat (component), 0, 128, 64);
	}
	g_assert_cmpint (grl_image_get_width (picture[0]), ==, grl_image_get_width (picture[1]));
	g_assert_cmpint (grl_image_get_height (picture[0]), ==, grl_image_get_height (picture[1]));
	width = grl_image_get_width (picture[0]);
	height = grl_image_get_height (picture[0]);
	for (k = 0; k < 2; k++)
	{
		g_autofree gchar *shot = g_build_filename (directory, "cards.png", NULL);
		Image             image;

		g_assert_true (grl_image_export (picture[k], shot));
		image = LoadImage (shot);
		g_assert_cmpint (image.width, ==, width);
		g_assert_cmpint (image.height, ==, height);
		colors[k] = LoadImageColors (image);
		UnloadImage (image);
		g_unlink (shot);
	}
	for (i = 0; i < width * height; i++)
	{
		g_assert_cmpuint (colors[0][i].a, ==, colors[1][i].a);
		soft += i % width < width / 8 && colors[0][i].a == 0;
	}
	g_assert_cmpuint (soft, >, 100);
	for (k = 0; k < 2; k++)
	{
		UnloadImageColors (colors[k]);
		g_object_unref (picture[k]);
	}
	g_unlink (path);
	g_rmdir (directory);
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static const gchar document[] =
	"type: groom\n"
	"name: fox\n"
	"seed: 12\n"
	"layers:\n"
	"- name: undercoat\n"
	"  kind: fur\n"
	"  density: 12000\n"
	"  comb-direction: 0 -0.5 -1\n"
	"  tip-color: 0.8 0.3 0.1\n"
	"  guides:\n"
	"  - points: 0 0 0, 0 0.1 0, 0 0.2 -0.05\n"
	"  exclude:\n"
	"  - kind: capsule\n"
	"    start: 0 1 0\n"
	"    end: 0 2 0\n"
	"    radius: 0.25\n"
	"- name: tail\n"
	"  kind: feathers\n"
	"  feather:\n"
	"    barbs: 80\n"
	"    tip-color: 0.1 0.1 0.1\n"
	"  rows:\n"
	"  - count: 7\n"
	"    end: 0.5 0 0\n"
	"    snap: false\n";

static void
test_document (void)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgGroom) groom = lrg_groom_new_from_data (document, -1, &error);
	g_autoptr(LrgGroom) bird = bird_groom ();
	g_autoptr(LrgGroom) read = NULL;
	g_autofree gchar   *text = NULL;
	g_autofree gchar   *first = NULL;
	g_autofree gchar   *second = NULL;
	g_autofree gchar   *dir = NULL;
	g_autofree gchar   *path = NULL;
	gfloat              v[3];
	guint               barbs = 0;

	g_assert_no_error (error);
	text = lrg_groom_save_to_data (groom, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (text, ==, document);
	g_assert_true (lrg_groom_layer_get_vector (lrg_groom_get_layer (groom, 0), "comb-direction", v));
	g_assert_cmpfloat (v[1], ==, -0.5f);
	g_object_get (lrg_groom_layer_get_feather (lrg_groom_get_layer (groom, 1)), "barbs", &barbs, NULL);
	g_assert_cmpuint (barbs, ==, 80);

	/* everything the bird needs survives: it grows the same coat */
	dir = g_dir_make_tmp ("lrg-groom-XXXXXX", &error);
	g_assert_no_error (error);
	path = g_build_filename (dir, "bird.rgroom", NULL);
	g_assert_true (lrg_groom_save_to_file (bird, path, &error));
	read = lrg_groom_new_from_file (path, &error);
	g_assert_no_error (error);
	first = lrg_groom_save_to_data (bird, NULL, NULL);
	second = lrg_groom_save_to_data (read, NULL, NULL);
	g_assert_cmpstr (first, ==, second);
	{
		g_autoptr(LrgMeshData)  skin = bird_body ();
		g_autoptr(LrgGroomCoat) a = grow (bird, skin);
		g_autoptr(LrgGroomCoat) b = grow (read, skin);
		g_autoptr(LrgMeshData)  ma = lrg_groom_coat_to_mesh (a, LRG_GROOM_DETAIL_SIMPLE);
		g_autoptr(LrgMeshData)  mb = lrg_groom_coat_to_mesh (b, LRG_GROOM_DETAIL_SIMPLE);

		g_assert_cmpmem (lrg_mesh_data_get_positions (ma, NULL), lrg_mesh_data_get_n_vertices (ma) * 12,
		                 lrg_mesh_data_get_positions (mb, NULL), lrg_mesh_data_get_n_vertices (mb) * 12);
	}
	g_unlink (path);
	g_rmdir (dir);
}

static void
expect_error (const gchar *text,
              const gchar *what)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgGroom) groom = lrg_groom_new_from_data (text, -1, &error);

	g_assert_null (groom);
	g_assert_nonnull (error);
	g_test_message ("%s", error->message);
	g_assert_nonnull (strstr (error->message, what));
}

static void
test_document_errors (void)
{
	expect_error ("layers:\n- name: a\n  hairiness: 3\n", "hairiness");
	expect_error ("layers:\n- name: a\n  kind: scales\n", "scales");
	expect_error ("layers:\n- name: a\n  clump: 7\n", "clump");
	expect_error ("layers:\n- name: a\n  comb-direction: 1 2\n", "/layers/0/comb-direction");
	expect_error ("layers:\n- name: a\n  tip-color: red\n", "/layers/0/tip-color");
	expect_error ("layers:\n- name: a\n  exclude:\n  - start: 1 2 x\n", "/layers/0/exclude/0/start");
	expect_error ("layers:\n- name: a\n  guides:\n  - points: 1 2 3\n", "/layers/0/guides/0/points");
	expect_error ("layers:\n- name: a\n  feather:\n    tip-color: 1\n", "/layers/0/feather/tip-color");
	expect_error ("- 1\n", "mapping");
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_groom_new_from_file ("/nonexistent/x.rgroom", &error));
		g_assert_nonnull (error);
	}
}

/* ==========================================================================
 * GPU
 * ========================================================================== */

static gboolean
gpu_init (void)
{
	/* never open a window on a developer's session: only on the isolated
	 * display of build-aux/xrun.sh, which has no Wayland one */
	if (g_getenv ("DISPLAY") == NULL || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (GPU_W, GPU_H, "test-groom");
	return IsWindowReady ();
}

static Image
shoot (const LrgMeshData *skin,
       LrgGroomCoat      *coat,
       LrgGroomDetail     detail,
       const gfloat      *wind,
       const gfloat      *eye,
       const gfloat      *target,
       const gchar       *name)
{
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgWorld3DRenderer)       renderer = lrg_world3d_renderer_new ();
	g_autoptr(LrgCamera3D)              camera = lrg_camera3d_new ();
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)              sun = lrg_entity3d_new ();
	g_autoptr(LrgMeshRendererComponent) body = lrg_mesh_renderer_component_new_mesh_data (skin);
	g_autoptr(LrgLightComponent)        light = lrg_light_component_new_with_kind (LRG_LIGHT3D_DIRECTIONAL);
	g_autoptr(LrgGroomComponent)        fur = NULL;
	g_autoptr(GrlColor)                 background = grl_color_new (0, 0, 255, 255);
	g_autoptr(GrlColor)                 ambient = grl_color_new (150, 155, 165, 255);
	const gfloat                        turn[3] = { -0.75f, 0.6f, 0.0f };
	const gchar                        *dir = g_getenv ("LRG_TEST_GROOM_SHOTS");
	RenderTexture2D                     screen;
	Image                               image;
	guint                               i;

	lrg_entity3d_add_component (entity, LRG_COMPONENT (body));
	if (coat != NULL)
	{
		fur = lrg_groom_component_new (coat);
		g_object_set (fur, "best-detail", detail, "card-distance", 100.0f, "simple-distance", 100.0f, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (fur));
		if (wind != NULL)
		{
			lrg_groom_component_set_wind (fur, wind[0], wind[1], wind[2]);
			for (i = 0; i < 200; i++)
				lrg_component_update (LRG_COMPONENT (fur), 1.0f / 60.0f);
		}
	}
	lrg_world3d_add_entity (world, entity);
	lrg_light_component_set_intensity (light, 3.0f);
	lrg_entity3d_set_rotation_euler (sun, turn);
	lrg_entity3d_add_component (sun, LRG_COMPONENT (light));
	lrg_world3d_add_entity (world, sun);
	lrg_camera3d_set_position_xyz (camera, eye[0], eye[1], eye[2]);
	lrg_camera3d_set_target_xyz (camera, target[0], target[1], target[2]);
	lrg_camera3d_set_fovy (camera, 32.0f);
	lrg_world3d_renderer_set_background (renderer, background);
	lrg_world3d_renderer_set_ambient (renderer, ambient);
	lrg_world3d_renderer_set_flags (renderer, LRG_WORLD3D_RENDER_FLAG_CLEAR | LRG_WORLD3D_RENDER_FLAG_SHADOWS);
	screen = LoadRenderTexture (GPU_W * 2, GPU_H * 2);
	BeginDrawing ();
	BeginTextureMode (screen);
	lrg_world3d_renderer_render (renderer, world, camera, NULL, GPU_W * 2, GPU_H * 2);
	EndTextureMode ();
	EndDrawing ();
	image = LoadImageFromTexture (screen.texture);
	ImageFlipVertical (&image);
	ImageFormat (&image, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	ImageResize (&image, GPU_W, GPU_H);
	if (dir != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/groom-%s.png", dir, name);

		g_assert_true (ExportImage (image, path));
	}
	UnloadRenderTexture (screen);
	lrg_world3d_renderer_release (renderer);
	return image;
}

/* pixels where there is something in front of the blue background */
static guint
drawn_pixels (Image image,
              gint  x0,
              gint  x1)
{
	const guint8 *px = (const guint8 *) image.data;
	guint         n = 0;
	gint          x;
	gint          y;

	for (y = 0; y < image.height; y++)
		for (x = x0; x < x1; x++)
			n += px[((gsize) y * image.width + x) * 4 + 2] < 200;
	return n;
}

/* pixels as green as the test skins, which no coat is */
static guint
green_pixels (Image image)
{
	const guint8 *px = (const guint8 *) image.data;
	guint         n = 0;
	gint          i;

	for (i = 0; i < image.width * image.height; i++)
		n += px[i * 4 + 1] > 1.5 * px[i * 4] && px[i * 4 + 1] > 1.5 * px[i * 4 + 2];
	return n;
}

static void
test_gpu_fur (void)
{
	static const gchar *const names[3] = { "fur-full", "fur-card", "fur-simple" };
	const gfloat              eye[3] = { 1.3f, 1.2f, 4.6f };
	const gfloat              at[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgMeshData)    skin = NULL;
	g_autoptr(LrgGroomLayer)  layer = NULL;
	g_autoptr(LrgGroomCoat)   coat = NULL;
	Image                     bare;
	guint                     ball;
	guint                     detail;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	skin = new_ball (32, 64, NULL);
	layer = lrg_groom_layer_new ("fur", LRG_GROOM_KIND_FUR);
	coat = grow_layer (layer, skin);

	/* a green skin (not tinted) shows every bald spot */
	lrg_mesh_data_fill_color (skin, 0.0f, 0.8f, 0.0f, 1.0f);
	bare = shoot (skin, NULL, LRG_GROOM_DETAIL_FULL, NULL, eye, at, "skin");
	ball = drawn_pixels (bare, 0, GPU_W);
	g_assert_cmpuint (green_pixels (bare), >, ball * 8 / 10);
	for (detail = 0; detail < 3; detail++)
	{
		Image image = shoot (skin, coat, (LrgGroomDetail) detail, NULL, eye, at, names[detail]);

		g_test_message ("%s: %u of %u pixels, %u green", names[detail], drawn_pixels (image, 0, GPU_W), ball,
		                green_pixels (image));
		g_assert_cmpuint (drawn_pixels (image, 0, GPU_W), >, ball);
		g_assert_cmpuint (green_pixels (image), <, ball / 50);
		UnloadImage (image);
	}
	UnloadImage (bare);
}

static void
test_gpu_hair (void)
{
	const gfloat             eye[3] = { 2.4f, 0.6f, 5.0f };
	const gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat             wind[3] = { 1.2f, 0.3f, -0.4f };
	g_autoptr(LrgMeshData)   skin = NULL;
	g_autoptr(LrgGroomLayer) layer = NULL;
	g_autoptr(LrgGroomCoat)  coat = NULL;
	gfloat                  *mask;
	gfloat                  *comb;
	Image                    rest;
	Image                    image;
	guint                    i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	skin = new_ball (48, 96, head_shape);
	lrg_mesh_data_fill_color (skin, 0.55f, 0.32f, 0.22f, 1.0f);
	lrg_mesh_data_add_layer (skin, "scalp", 1, 0.0f);
	lrg_mesh_data_add_layer (skin, "comb", 3, 0.0f);
	mask = lrg_mesh_data_edit_layer (skin, "scalp");
	comb = lrg_mesh_data_edit_layer (skin, "comb");
	for (i = 0; i < lrg_mesh_data_get_n_vertices (skin); i++)
	{
		const gfloat *p = lrg_mesh_data_get_positions (skin, NULL) + i * 3;
		gfloat        line = p[2] > 0.3f ? 0.38f : p[2] > -0.1f ? 0.38f - (0.3f - p[2]) * 1.6f : -0.26f;

		mask[i] = CLAMP ((p[1] - line) / 0.08f, 0.0f, 1.0f);
		comb[i * 3] = p[0] > 0.12f ? 1.0f : -1.0f;
		comb[i * 3 + 1] = -0.9f;
		comb[i * 3 + 2] = -0.35f;
	}
	layer = lrg_groom_layer_new ("hair", LRG_GROOM_KIND_HAIR);
	g_object_set (layer, "mask-layer", "scalp", "comb-layer", "comb", "density", 4000.0f, "length", 1.1f,
	              "segments", 16, "skin-offset", 0.025f, NULL);
	coat = grow_layer (layer, skin);
	g_assert_true (lrg_groom_coat_tint_skin (coat, skin));
	rest = shoot (skin, coat, LRG_GROOM_DETAIL_FULL, NULL, eye, at, "hair-full");
	image = shoot (skin, coat, LRG_GROOM_DETAIL_CARD, NULL, eye, at, "hair-card");
	UnloadImage (image);
	image = shoot (skin, coat, LRG_GROOM_DETAIL_SIMPLE, NULL, eye, at, "hair-simple");
	UnloadImage (image);

	/* the wind takes it to the right, in both forms */
	image = shoot (skin, coat, LRG_GROOM_DETAIL_FULL, wind, eye, at, "hair-wind");
	g_assert_cmpuint (drawn_pixels (image, GPU_W * 3 / 4, GPU_W), >,
	                  drawn_pixels (rest, GPU_W * 3 / 4, GPU_W) + 2000);
	UnloadImage (image);
	image = shoot (skin, coat, LRG_GROOM_DETAIL_CARD, wind, eye, at, "hair-wind-card");
	g_assert_cmpuint (drawn_pixels (image, GPU_W * 3 / 4, GPU_W), >,
	                  drawn_pixels (rest, GPU_W * 3 / 4, GPU_W) + 2000);
	UnloadImage (image);
	UnloadImage (rest);
}

static void
test_gpu_bird (void)
{
	static const gchar *const names[3] = { "bird-full", "bird-card", "bird-simple" };
	static const gchar *const fronts[3] = { "front-full", "front-card", "front-simple" };
	const gfloat              eye[3] = { 2.6f, 3.6f, -5.0f };
	const gfloat              at[3] = { 0.0f, 0.05f, -0.35f };
	const gfloat              before[3] = { 0.5f, 1.6f, 4.2f };
	const gfloat              face[3] = { 0.0f, 0.4f, 1.0f };
	g_autoptr(LrgMeshData)    skin = NULL;
	g_autoptr(LrgGroom)       groom = NULL;
	g_autoptr(LrgGroomCoat)   coat = NULL;
	Image                     bare;
	guint                     body;
	guint                     detail;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	skin = bird_body ();
	groom = bird_groom ();
	coat = grow (groom, skin);
	lrg_mesh_data_fill_color (skin, 0.0f, 0.8f, 0.0f, 1.0f);
	bare = shoot (skin, NULL, LRG_GROOM_DETAIL_FULL, NULL, eye, at, "bird-skin");
	body = drawn_pixels (bare, 0, GPU_W);
	for (detail = 0; detail < 3; detail++)
	{
		Image image = shoot (skin, coat, (LrgGroomDetail) detail, NULL, eye, at, names[detail]);

		g_test_message ("%s: %u of %u pixels, %u green", names[detail], drawn_pixels (image, 0, GPU_W), body,
		                green_pixels (image));
		/* wings and tail as large as the body, and no skin */
		g_assert_cmpuint (drawn_pixels (image, 0, GPU_W), >, body * 3 / 2);
		g_assert_cmpuint (green_pixels (image), <, body / 200);
		UnloadImage (image);

		/* from the front, where the comb field begins */
		image = shoot (skin, coat, (LrgGroomDetail) detail, NULL, before, face, fronts[detail]);
		g_test_message ("%s: %u green", fronts[detail], green_pixels (image));
		g_assert_cmpuint (green_pixels (image), <, body / 200);
		UnloadImage (image);
	}
	UnloadImage (bare);
}

/* Two sheets of cards, the upper one first in the list: the background must
 * not show through its soft edges where the lower one is behind them. */
static void
test_gpu_card_edges (void)
{
	const gfloat             eye[3] = { 0.0f, 2.2f, 0.01f };
	const gfloat             at[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgMeshData)   speck = NULL;
	g_autoptr(LrgGroom)      groom = NULL;
	g_autoptr(LrgGroomCoat)  coat = NULL;
	g_autoptr(LrgMeshData)   ground = NULL;
	Image                    image;
	const guint8            *px;
	guint                    seen = 0;
	guint                    mixed = 0;
	guint                    k;
	gint                     x;
	gint                     y;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	ground = new_ground (8);
	groom = lrg_groom_new ("sheets");
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgGroomLayer) layer = lrg_groom_layer_new (k == 0 ? "upper" : "lower", LRG_GROOM_KIND_FEATHERS);
		g_autoptr(LrgFeather)    feather = lrg_feather_new_preset (LRG_FEATHER_PRESET_TAIL);
		g_autoptr(LrgFeatherRow) row = lrg_feather_row_new (k == 0 ? 5 : 25);
		gfloat                   height = k == 0 ? 0.3f : 0.1f;

		/* one colour, so any blue is the background */
		lrg_feather_set_vector (feather, "base-color", 0.5f, 0.1f, 0.0f);
		lrg_feather_set_vector (feather, "middle-color", 0.5f, 0.1f, 0.0f);
		lrg_feather_set_vector (feather, "tip-color", 0.5f, 0.1f, 0.0f);
		lrg_feather_set_vector (feather, "shaft-color", 0.5f, 0.1f, 0.0f);
		g_object_set (feather, "splits", 0.0f, "downy", 0.0f, NULL);
		lrg_groom_layer_set_feather (layer, feather);
		lrg_feather_row_set_vector (row, "start", -0.6f, height, 0.9f);
		lrg_feather_row_set_vector (row, "end", 0.6f, height, 0.9f);
		g_object_set (row, "length-start", 1.8f, "length-end", 1.8f, "snap", FALSE, "jitter", 0.0f, "roll", 0.0f,
		              "stack", k == 0 ? 0.001f : 0.004f, NULL);
		lrg_groom_layer_add_row (layer, row);
		lrg_groom_add_layer (groom, layer);
	}
	coat = grow (groom, ground);
	/* no skin in the picture, only the feathers */
	speck = lrg_mesh_data_new ();
	lrg_mesh_data_add_vertex (speck, 50.0f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (speck, 50.0f, 0.0f, 0.1f);
	lrg_mesh_data_add_vertex (speck, 50.1f, 0.0f, 0.0f);
	lrg_mesh_data_add_triangle (speck, 0, 1, 2);
	image = shoot (speck, coat, LRG_GROOM_DETAIL_CARD, NULL, eye, at, "card-edges");
	px = (const guint8 *) image.data;
	for (y = GPU_H * 2 / 5; y < GPU_H * 3 / 5; y++)
		for (x = GPU_W * 2 / 5; x < GPU_W * 3 / 5; x++)
		{
			const guint8 *p = px + ((gsize) y * image.width + x) * 4;

			seen += p[0] > 40;
			mixed += p[2] > 60;
		}
	g_test_message ("%u pixels of feathers, %u with background", seen, mixed);
	g_assert_cmpuint (seen, >, GPU_W * GPU_H / 25 * 9 / 10);
	g_assert_cmpuint (mixed, <, seen / 200);
	UnloadImage (image);
}

/* Far away fewer strands are drawn: the share follows the distance. */
static void
test_gpu_thin (void)
{
	const gfloat                 half[16] = { 0.1f, 0, 0, 0, 0, 0.1f, 0, 0, 0, 0, 0.1f, 0, 0, 0, 0, 1 };
	const gfloat                 away[4] = { 2.0f, 10.0f, 20.0f, 500.0f };
	gfloat                       share[4];
	g_autoptr(LrgWorld3D)        world = NULL;
	g_autoptr(LrgEntity3D)       entity = NULL;
	g_autoptr(LrgRenderList)     list = NULL;
	g_autoptr(LrgCamera3D)       camera = NULL;
	g_autoptr(LrgMeshData)       patch = NULL;
	g_autoptr(LrgGroomLayer)     layer = NULL;
	g_autoptr(LrgGroomCoat)      coat = NULL;
	g_autoptr(LrgGroomComponent) component = NULL;
	guint                        i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	patch = new_ground (4);
	lrg_mesh_data_transform (patch, half);
	layer = plain_hair ();
	coat = grow_layer (layer, patch);
	component = lrg_groom_component_new (coat);
	g_object_set (component, "thin-distance", 10.0f, "card-distance", 1000.0f, "simple-distance", 1000.0f, NULL);
	entity = lrg_entity3d_new ();
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	world = lrg_world3d_new ();
	lrg_world3d_add_entity (world, entity);
	lrg_world3d_set_frustum_culling (world, FALSE);
	camera = lrg_camera3d_new ();
	list = lrg_render_list_new ();
	for (i = 0; i < 4; i++)
	{
		lrg_camera3d_set_position_xyz (camera, 0.0f, away[i], 0.0f);
		lrg_world3d_collect_render (world, LRG_CAMERA (camera), list);
		g_assert_cmpuint (lrg_render_list_get_n_items (list, LRG_RENDER_CATEGORY_CUTOUT), ==, 1);
		share[i] = lrg_render_list_get_item (list, LRG_RENDER_CATEGORY_CUTOUT, 0)->params[3];
	}
	g_assert_cmpfloat (share[0], ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (share[2], 0.5f, 0.05f);
	g_assert_cmpfloat (share[3], ==, 0.125f);
}

/* long hair on a small patch: what is culled is where the wind takes it */
static void
test_gpu_sway_bounds (void)
{
	const gfloat                 gale[3] = { 6.0f, 0.0f, 0.0f };
	const gfloat                 half[16] = { 0.1f, 0, 0, 0, 0, 0.1f, 0, 0, 0, 0, 0.1f, 0, 0, 0, 0, 1 };
	g_autoptr(LrgWorld3D)        world = NULL;
	g_autoptr(LrgEntity3D)       entity = NULL;
	g_autoptr(LrgRenderList)     list = NULL;
	g_autoptr(LrgMeshData)       patch = NULL;
	g_autoptr(LrgGroomLayer)     layer = NULL;
	g_autoptr(LrgGroomCoat)      coat = NULL;
	g_autoptr(LrgMeshData)       blown = NULL;
	g_autoptr(LrgGroomComponent) component = NULL;
	gfloat                       lo[3];
	gfloat                       hi[3];
	guint                        i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	patch = new_ground (4);
	lrg_mesh_data_transform (patch, half);
	layer = plain_hair ();
	coat = grow_layer (layer, patch);
	component = lrg_groom_component_new (coat);
	g_object_set (component, "gusts", 0.0f, NULL);
	entity = lrg_entity3d_new ();
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	world = lrg_world3d_new ();
	lrg_world3d_add_entity (world, entity);
	lrg_groom_component_set_wind (component, gale[0], gale[1], gale[2]);
	for (i = 0; i < 300; i++)
		lrg_component_update (LRG_COMPONENT (component), 1.0f / 60.0f);
	list = lrg_render_list_new ();
	lrg_world3d_collect_render (world, NULL, list);
	g_assert_cmpuint (lrg_render_list_get_total_items (list), ==, 1);

	blown = lrg_groom_coat_to_mesh (coat, LRG_GROOM_DETAIL_CARD);
	g_assert_true (lrg_groom_sway_mesh (blown, NULL, gale, 0.0f, 0.0f));
	g_assert_true (lrg_mesh_data_get_bounds (blown, lo, hi));
	g_assert_cmpfloat (hi[0], >, 0.9f);
	g_assert_cmpfloat (lrg_render_list_get_item (list, LRG_RENDER_CATEGORY_CUTOUT, 0)->bounds.max.x, >=, hi[0]);
	g_assert_cmpfloat (lrg_render_list_get_item (list, LRG_RENDER_CATEGORY_CUTOUT, 0)->bounds.min.x, <=, lo[0]);
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *own = g_dir_make_tmp ("test-groom-cache-XXXXXX", NULL);
	gint              result;

	/* never the user's */
	g_setenv ("LRG_ASSET_CACHE", own, TRUE);
	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();

	g_test_add_func ("/groom/scatter/spacing", test_scatter_spacing);
	g_test_add_func ("/groom/scatter/density", test_scatter_density);
	g_test_add_func ("/groom/scatter/count", test_scatter_count);
	g_test_add_func ("/groom/scatter/orientation", test_scatter_orientation);
	g_test_add_func ("/groom/shapes", test_shapes);
	g_test_add_func ("/groom/feather/build", test_feather);
	g_test_add_func ("/groom/feather/settings", test_feather_settings);
	g_test_add_func ("/groom/fur", test_fur);
	g_test_add_func ("/groom/hair/styling", test_hair_styling);
	g_test_add_func ("/groom/hair/guides", test_hair_guides);
	g_test_add_func ("/groom/hair/threads", test_threads);
	g_test_add_func ("/groom/hair/region-locks", test_hair_region_locks);
	g_test_add_func ("/groom/field-func", test_field_func);
	g_test_add_func ("/groom/feather/coat", test_feather_coat);
	g_test_add_func ("/groom/regions", test_regions);
	g_test_add_func ("/groom/limits", test_limits);
	g_test_add_func ("/groom/hostile-layers", test_hostile_layers);
	g_test_add_func ("/groom/empty", test_empty);
	g_test_add_func ("/groom/pose", test_pose);
	g_test_add_func ("/groom/wind", test_wind);
	g_test_add_func ("/groom/component", test_component);
	g_test_add_func ("/groom/component/file", test_component_file);
	g_test_add_func ("/groom/component/cached", test_component_cached);
	g_test_add_func ("/groom/document/round-trip", test_document);
	g_test_add_func ("/groom/document/errors", test_document_errors);
	g_test_add_func ("/groom/document/grow", test_grow_keeps_document);
	g_test_add_func ("/groom/gpu/fur", test_gpu_fur);
	g_test_add_func ("/groom/gpu/hair", test_gpu_hair);
	g_test_add_func ("/groom/gpu/bird", test_gpu_bird);
	g_test_add_func ("/groom/gpu/card-edges", test_gpu_card_edges);
	g_test_add_func ("/groom/gpu/thin", test_gpu_thin);
	g_test_add_func ("/groom/gpu/sway-bounds", test_gpu_sway_bounds);

	result = g_test_run ();
	lrg_asset_cache_trim (lrg_asset_cache_get_default (), 0);
	if (gpu_ready)
		CloseWindow ();
	return result;
}
