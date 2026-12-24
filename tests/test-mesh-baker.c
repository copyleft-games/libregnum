/* test-mesh-baker.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgMeshBaker.  Headless.  Each map is compared with what the
 * shape says it must be: normals of a known relief, occlusion beside a
 * wall, the curvature of a ball, colours and heights of flat pieces.
 */

#include "test-mesh-shapes.h"

/* A flat square, 0 .. 1 in x and z, facing up; z grows with v. */
static LrgMeshData *
new_floor (guint    n,
           gboolean relief,
           gfloat   lift)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        x;
	guint        z;

	for (z = 0; z <= n; z++)
		for (x = 0; x <= n; x++)
		{
			gfloat uv[2] = { (gfloat) x / n, (gfloat) z / n };
			gfloat h = relief ? 0.02f * sinf (uv[0] * 12.0f) * cosf (uv[1] * 9.0f) : 0.0f;
			guint  v = lrg_mesh_data_add_vertex (mesh, uv[0], h + lift, uv[1]);

			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
			if (relief)
			{
				gfloat normal[3] = { -0.24f * cosf (uv[0] * 12.0f) * cosf (uv[1] * 9.0f), 1.0f,
				                     0.18f * sinf (uv[0] * 12.0f) * sinf (uv[1] * 9.0f) };

				shape_normalize (normal);
				lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v, normal);
			}
		}
	for (z = 0; z < n; z++)
		for (x = 0; x < n; x++)
			lrg_mesh_data_add_quad (mesh, z * (n + 1) + x, (z + 1) * (n + 1) + x, (z + 1) * (n + 1) + x + 1,
			                        z * (n + 1) + x + 1);
	return mesh;
}

static void
pixel (GrlImage *image,
       gint      x,
       gint      y,
       gint     *out)
{
	g_autoptr(GrlColor) c = grl_image_get_pixel (image, x, y);

	out[0] = c->r;
	out[1] = c->g;
	out[2] = c->b;
	out[3] = c->a;
}

/* ==========================================================================
 * Tests
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgMeshData)  floor_mesh = new_floor (1, FALSE, 0.0f);
	g_autoptr(LrgMeshData)  empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshBaker) baker = NULL;
	g_autoptr(GError)       error = NULL;
	guint                   width;
	guint                   height;
	guint                   factor;
	guint                   padding;
	gfloat                  distance;
	gboolean                flip;

	g_assert_null (lrg_mesh_baker_new (empty, NULL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	g_assert_null (lrg_mesh_baker_new (floor_mesh, empty, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	baker = lrg_mesh_baker_new (floor_mesh, NULL, &error);
	g_assert_no_error (error);
	lrg_mesh_data_remove_attribute (floor_mesh, LRG_MESH_ATTRIBUTE_UV);
	g_assert_null (lrg_mesh_baker_new (floor_mesh, NULL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);

	lrg_mesh_baker_get_size (baker, &width, &height);
	g_assert_cmpuint (width, ==, 1024);
	g_assert_cmpuint (height, ==, 1024);
	g_assert_cmpfloat (fabsf (lrg_mesh_baker_get_ray_distance (baker) - 0.05f * sqrtf (2.0f)), <, 1e-5f);
	lrg_mesh_baker_set_size (baker, 32, 16);
	lrg_mesh_baker_set_supersampling (baker, 9);
	lrg_mesh_baker_set_padding (baker, 2);
	lrg_mesh_baker_set_ray_distance (baker, 0.5f);
	lrg_mesh_baker_set_flip_green (baker, TRUE);
	lrg_mesh_baker_get_size (baker, &width, &height);
	g_assert_cmpuint (width * height, ==, 512);
	g_object_get (baker, "supersampling", &factor, "padding", &padding, "ray-distance", &distance,
	              "flip-green", &flip, NULL);
	g_assert_cmpuint (factor, ==, 4);
	g_assert_cmpuint (factor, ==, lrg_mesh_baker_get_supersampling (baker));
	g_assert_cmpuint (padding, ==, lrg_mesh_baker_get_padding (baker));
	g_assert_cmpfloat (distance, ==, 0.5f);
	g_assert_true (flip);
	g_assert_true (lrg_mesh_baker_get_flip_green (baker));
}

/* A relief onto two triangles. */
static void
test_normal (void)
{
	g_autoptr(LrgMeshData)  low = new_floor (1, FALSE, 0.0f);
	g_autoptr(LrgMeshData)  high = new_floor (160, TRUE, 0.0f);
	g_autoptr(LrgMeshBaker) baker = NULL;
	g_autoptr(GrlImage)     map = NULL;
	g_autoptr(GrlImage)     flipped = NULL;
	g_autoptr(GError)       error = NULL;
	const gfloat            above[3] = { 0.3f, 1.0f, 0.8f };
	gint                    x;
	gint                    y;

	baker = lrg_mesh_baker_new (low, high, &error);
	g_assert_no_error (error);
	lrg_mesh_baker_set_size (baker, 128, 128);
	map = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_NORMAL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_mesh_baker_get_miss_ratio (baker), ==, 0.0);
	lrg_mesh_baker_set_flip_green (baker, TRUE);
	flipped = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_NORMAL, &error);
	g_assert_no_error (error);
	for (y = 0; y < 128; y++)
		for (x = 0; x < 128; x++)
		{
			gfloat u = (x + 0.5f) / 128.0f;
			gfloat v = (y + 0.5f) / 128.0f;
			gfloat n[3] = { -0.24f * cosf (u * 12.0f) * cosf (v * 9.0f), 1.0f,
			                0.18f * sinf (u * 12.0f) * sinf (v * 9.0f) };
			gint   c[4];
			gint   f[4];

			shape_normalize (n);
			pixel (map, x, y, c);
			pixel (flipped, x, y, f);
			/* u is +x; the top of the image is -z; the surface looks up */
			g_assert_cmpint (ABS (c[0] - (gint) (127.5f + 127.5f * n[0])), <=, 2);
			g_assert_cmpint (ABS (c[1] - (gint) (127.5f - 127.5f * n[2])), <=, 2);
			g_assert_cmpint (ABS (c[2] - (gint) (127.5f + 127.5f * n[1])), <=, 2);
			g_assert_cmpint (ABS (c[1] + f[1] - 255), <=, 1);
			g_assert_cmpint (c[3], ==, 255);
		}
	lrg_mesh_data_compute_normals (low, 180.0f);
	lrg_mesh_data_compute_tangents (low, NULL);
	shape_picture (low, above, NULL, map, NULL, 0, "bake-relief-low");
	shape_picture (high, above, NULL, NULL, NULL, 0, "bake-relief-high");
	shape_save_image (map, "bake-relief-map");
}

/*
 * A coarse body with the normals of a fine one: at every point the map,
 * applied the way a renderer does, gives the fine surface's normal.
 */
static void
test_normal_body (void)
{
	static const ShapeCone cones[] = {
		{ { 0.0f, 0.2f, -0.18f }, { 0.0f, 0.2f, 0.15f }, 0.17f, 0.19f },
		{ { 0.0f, 0.3f, 0.24f }, { 0.0f, 0.57f, 0.28f }, 0.09f, 0.1f },
		{ { 0.0f, 0.54f, 0.38f }, { 0.0f, 0.53f, 0.48f }, 0.045f, 0.03f },
		{ { 0.1f, 0.25f, 0.05f }, { 0.12f, 0.28f, -0.2f }, 0.1f, 0.04f },
		{ { -0.1f, 0.25f, 0.05f }, { -0.12f, 0.28f, -0.2f }, 0.1f, 0.04f }
	};
	g_autoptr(LrgMeshData)    high = shape_body (cones, 5, 0.012f, 0.02f);
	g_autoptr(LrgMeshData)    low = shape_body (cones, 5, 0.06f, 0.02f);
	g_autoptr(LrgUvUnwrap)    unwrap = lrg_uv_unwrap_new ();
	g_autoptr(LrgMeshBaker)   baker = NULL;
	g_autoptr(LrgMeshSurface) coarse = NULL;
	g_autoptr(LrgMeshSurface) fine = NULL;
	g_autoptr(GrlImage)       map = NULL;
	g_autoptr(GrlImage)       occlusion = NULL;
	g_autoptr(GrlImage)       curvature = NULL;
	g_autoptr(GError)         error = NULL;
	const gfloat              view[3] = { 1.0f, 0.5f, 0.6f };
	LrgMeshPoint             *points;
	guint                     n = 0;
	guint                     i;
	guint                     n_good = 0;
	gdouble                   with_map = 0.0;
	gdouble                   without = 0.0;

	lrg_mesh_data_compute_normals (low, 180.0f);
	lrg_uv_unwrap_set_resolution (unwrap, 512);
	lrg_uv_unwrap_set_padding (unwrap, 6);
	g_assert_true (lrg_mesh_data_unwrap (low, unwrap, LRG_MESH_ATTRIBUTE_UV, &error));
	g_assert_true (lrg_mesh_data_compute_tangents (low, &error));
	g_assert_no_error (error);
	baker = lrg_mesh_baker_new (low, high, &error);
	g_assert_no_error (error);
	lrg_mesh_baker_set_size (baker, 512, 512);
	lrg_mesh_baker_set_supersampling (baker, 2);
	map = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_NORMAL, &error);
	g_assert_no_error (error);
	g_test_message ("miss ratio %.4f", lrg_mesh_baker_get_miss_ratio (baker));
	g_assert_cmpfloat (lrg_mesh_baker_get_miss_ratio (baker), <, 0.005);
	lrg_mesh_baker_set_occlusion (baker, 48, 0.0f);
	occlusion = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_OCCLUSION, &error);
	g_assert_no_error (error);
	curvature = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_CURVATURE, &error);
	g_assert_no_error (error);
	shape_picture (high, view, NULL, NULL, NULL, 0, "bake-body-high");
	shape_picture (low, view, NULL, NULL, NULL, 0, "bake-body-low");
	shape_picture (low, view, NULL, map, NULL, 0, "bake-body-low-mapped");
	shape_picture (low, view, occlusion, NULL, NULL, 0, "bake-body-occlusion");
	shape_picture (low, view, curvature, NULL, NULL, 0, "bake-body-curvature");
	shape_save_image (map, "bake-body-map");

	coarse = lrg_mesh_surface_new (low, NULL, NULL);
	fine = lrg_mesh_surface_new (high, NULL, NULL);
	points = lrg_mesh_surface_sample_points (coarse, 4000, 5, &n);
	for (i = 0; i < n; i++)
	{
		const LrgMeshPoint *p = &points[i];
		LrgMeshPoint        q;
		gfloat              uv[4];
		gfloat              t[4];
		gfloat              b[3];
		gfloat              m[3];
		gfloat              bent[3];
		gint                c[4];
		guint               k;

		lrg_mesh_data_interpolate (low, LRG_MESH_ATTRIBUTE_UV, p->triangle, p->u, p->v, uv);
		lrg_mesh_data_interpolate (low, LRG_MESH_ATTRIBUTE_TANGENT, p->triangle, p->u, p->v, t);
		pixel (map, (gint) CLAMP (uv[0] * 512.0f, 0.0f, 511.0f), (gint) CLAMP (uv[1] * 512.0f, 0.0f, 511.0f), c);
		b[0] = (p->normal[1] * t[2] - p->normal[2] * t[1]) * t[3];
		b[1] = (p->normal[2] * t[0] - p->normal[0] * t[2]) * t[3];
		b[2] = (p->normal[0] * t[1] - p->normal[1] * t[0]) * t[3];
		for (k = 0; k < 3; k++)
			m[k] = c[k] / 127.5f - 1.0f;
		for (k = 0; k < 3; k++)
			bent[k] = t[k] * m[0] + b[k] * m[1] + p->normal[k] * m[2];
		shape_normalize (bent);
		g_assert_true (lrg_mesh_surface_closest_point (fine, p->position, G_MAXFLOAT, &q));
		with_map += bent[0] * q.normal[0] + bent[1] * q.normal[1] + bent[2] * q.normal[2];
		without += p->normal[0] * q.normal[0] + p->normal[1] * q.normal[1] + p->normal[2] * q.normal[2];
		if (bent[0] * q.normal[0] + bent[1] * q.normal[1] + bent[2] * q.normal[2] > 0.97f)
			n_good++;
	}
	g_free (points);
	g_test_message ("mean cosine with map %.4f, without %.4f, good %.3f", with_map / n, without / n,
	                (gdouble) n_good / n);
	g_assert_cmpfloat (with_map / n, >, 0.99);
	g_assert_cmpfloat (1.0 - with_map / n, <, 0.5 * (1.0 - without / n));
	g_assert_cmpfloat ((gdouble) n_good / n, >, 0.95);
}

/* A floor beside a long high wall: the closed part is known. */
static void
test_occlusion (void)
{
	g_autoptr(LrgMeshData)  low = new_floor (1, FALSE, 0.0f);
	g_autoptr(LrgMeshData)  high = new_floor (4, FALSE, 0.0f);
	g_autoptr(LrgMeshBaker) baker = NULL;
	g_autoptr(LrgMeshBaker) alone = NULL;
	g_autoptr(GrlImage)     map = NULL;
	g_autoptr(GrlImage)     near_only = NULL;
	g_autoptr(GrlImage)     one_thread = NULL;
	g_autoptr(GrlImage)     open_map = NULL;
	g_autoptr(GError)       error = NULL;
	guint                   v;
	gsize                   size = 0;
	gint                    x;
	gint                    c[4];

	lrg_mesh_data_add_vertex (high, 0.0f, 0.0f, 100.0f);
	lrg_mesh_data_add_vertex (high, 0.0f, 0.0f, -100.0f);
	lrg_mesh_data_add_vertex (high, 0.0f, 0.5f, -100.0f);
	v = lrg_mesh_data_add_vertex (high, 0.0f, 0.5f, 100.0f);
	lrg_mesh_data_add_quad (high, v - 3, v - 2, v - 1, v);
	lrg_mesh_data_compute_normals (high, 30.0f);
	baker = lrg_mesh_baker_new (low, high, &error);
	g_assert_no_error (error);
	lrg_mesh_baker_set_size (baker, 32, 32);
	lrg_mesh_baker_set_supersampling (baker, 2);
	lrg_mesh_baker_set_occlusion (baker, 256, 0.0f);
	map = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_OCCLUSION, &error);
	g_assert_no_error (error);
	for (x = 1; x < 32; x++)
	{
		/* the wall takes (1 - sin of its rise) / 2 of the light */
		gfloat d = (x + 0.5f) / 32.0f;
		gfloat expected = 1.0f - 0.5f * (1.0f - d / sqrtf (d * d + 0.25f));

		pixel (map, x, 16, c);
		g_assert_cmpfloat (fabsf (c[0] / 255.0f - expected), <, 0.02f);
		g_assert_cmpint (c[0], ==, c[1]);
	}

	/* with a short reach, only next to the wall */
	lrg_mesh_baker_set_occlusion (baker, 64, 0.1f);
	near_only = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_OCCLUSION, &error);
	pixel (near_only, 1, 16, c);
	g_assert_cmpint (c[0], <, 200);
	pixel (near_only, 16, 16, c);
	g_assert_cmpint (c[0], ==, 255);

	/* the same on one thread */
	lrg_mesh_baker_set_n_threads (baker, 1);
	one_thread = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_OCCLUSION, &error);
	g_assert_cmpmem (grl_image_get_pixels (one_thread, &size), 32 * 32 * 4,
	                 grl_image_get_pixels (near_only, NULL), 32 * 32 * 4);

	/* a floor on its own is open everywhere */
	alone = lrg_mesh_baker_new (low, NULL, &error);
	lrg_mesh_baker_set_size (alone, 16, 16);
	open_map = lrg_mesh_baker_bake (alone, LRG_MESH_BAKE_OCCLUSION, &error);
	pixel (open_map, 8, 8, c);
	g_assert_cmpint (c[0], ==, 255);
}

static void
test_color (void)
{
	g_autoptr(LrgMeshData)  low = new_floor (1, FALSE, 0.0f);
	g_autoptr(LrgMeshData)  high = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)  piece = new_floor (4, FALSE, 0.01f);
	g_autoptr(LrgMeshBaker) baker = NULL;
	g_autoptr(GrlImage)     map = NULL;
	g_autoptr(GrlImage)     texture = NULL;
	g_autoptr(GError)       error = NULL;
	GrlColor                one = { 255, 255, 255, 255 };
	GrlColor                two = { 0, 0, 0, 255 };
	const gfloat            half[16] = { 0.5f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gfloat            right[16] = { 0.4f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.5f, 0, 0, 1 };
	const gfloat            shown[4] = { 0.8f, 0.4f, 0.2f, 1.0f };
	gfloat                  linear[4];
	gint                    c[4];

	/* left: vertex colours.  Right: a checkered material, 0.1 short */
	lrg_mesh_data_begin_submesh (high, "left", 0);
	lrg_mesh_data_append (high, piece, half);
	lrg_mesh_data_begin_submesh (high, "right", 1);
	lrg_mesh_data_append (high, piece, right);
	lrg_mesh_data_color_from_srgb (shown, linear);
	{
		gfloat *colors = lrg_mesh_data_edit_colors (high);

		memcpy (colors, linear, sizeof linear);
		for (c[0] = 0; c[0] < 25; c[0]++)
			memcpy (colors + c[0] * 4, linear, sizeof linear);
	}
	baker = lrg_mesh_baker_new (low, high, &error);
	g_assert_no_error (error);
	lrg_mesh_baker_set_size (baker, 100, 100);
	lrg_mesh_baker_set_padding (baker, 0);
	texture = grl_image_new_checked (64, 64, 32, 32, &one, &two);
	lrg_mesh_baker_set_slot_image (baker, 1, texture);
	lrg_mesh_baker_set_slot_color (baker, 1, 0.0f, 0.5f, 1.0f, 1.0f);
	map = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_COLOR, &error);
	g_assert_no_error (error);
	pixel (map, 25, 50, c);
	g_assert_cmpint (ABS (c[0] - 204), <=, 1);
	g_assert_cmpint (ABS (c[1] - 102), <=, 1);
	g_assert_cmpint (ABS (c[2] - 51), <=, 1);
	pixel (map, 60, 20, c);
	g_assert_cmpint (c[0], ==, 0);
	g_assert_cmpint (ABS (c[1] - 128), <=, 1);
	g_assert_cmpint (c[2], ==, 255);
	pixel (map, 80, 20, c);
	g_assert_cmpint (c[2], ==, 0);
	g_assert_cmpint (c[3], ==, 255);

	/* nothing there: transparent, and counted */
	pixel (map, 98, 50, c);
	g_assert_cmpint (c[3], ==, 0);
	g_assert_cmpfloat (lrg_mesh_baker_get_miss_ratio (baker), >, 0.0);
	g_assert_cmpfloat (lrg_mesh_baker_get_miss_ratio (baker), <, 0.12);
}

static void
test_curvature_and_height (void)
{
	g_autoptr(LrgMeshData)  ball = shape_sphere (48, 96, 0.5f);
	g_autoptr(LrgMeshData)  hollow = shape_sphere (48, 96, 0.5f);
	g_autoptr(LrgMeshData)  low = new_floor (1, FALSE, 0.0f);
	g_autoptr(LrgMeshData)  above = new_floor (2, FALSE, 0.05f);
	g_autoptr(LrgMeshBaker) convex = NULL;
	g_autoptr(LrgMeshBaker) concave = NULL;
	g_autoptr(LrgMeshBaker) plate = NULL;
	g_autoptr(GrlImage)     ridge = NULL;
	g_autoptr(GrlImage)     groove = NULL;
	g_autoptr(GrlImage)     height = NULL;
	g_autoptr(GrlImage)     flat = NULL;
	g_autoptr(GError)       error = NULL;
	gint                    c[4];

	/* a ball of 0.5 against a scale of 0.25: half way to white */
	convex = lrg_mesh_baker_new (ball, NULL, &error);
	lrg_mesh_baker_set_size (convex, 64, 32);
	lrg_mesh_baker_set_curvature_radius (convex, 0.25f);
	ridge = lrg_mesh_baker_bake (convex, LRG_MESH_BAKE_CURVATURE, &error);
	g_assert_no_error (error);
	pixel (ridge, 20, 16, c);
	g_assert_cmpint (ABS (c[0] - 191), <=, 3);
	lrg_mesh_data_flip (hollow);
	concave = lrg_mesh_baker_new (hollow, NULL, &error);
	lrg_mesh_baker_set_size (concave, 64, 32);
	lrg_mesh_baker_set_curvature_radius (concave, 0.25f);
	groove = lrg_mesh_baker_bake (concave, LRG_MESH_BAKE_CURVATURE, &error);
	pixel (groove, 20, 16, c);
	g_assert_cmpint (ABS (c[0] - 64), <=, 3);

	/* a round bar whose mesh is full of slivers: no speckles */
	{
		static const ShapeCone  bar[] = { { { 0.0f, 0.0f, -0.4f }, { 0.0f, 0.0f, 0.4f }, 0.2f, 0.2f } };
		g_autoptr(LrgMeshData)  mesh = shape_body (bar, 1, 0.03f, 0.01f);
		g_autoptr(LrgMeshBaker) baker = NULL;
		g_autoptr(GrlImage)     map = NULL;
		gint                    i;

		g_assert_true (lrg_mesh_data_unwrap (mesh, NULL, LRG_MESH_ATTRIBUTE_UV, &error));
		baker = lrg_mesh_baker_new (mesh, NULL, &error);
		g_assert_no_error (error);
		lrg_mesh_baker_set_size (baker, 128, 128);
		lrg_mesh_baker_set_padding (baker, 0);
		lrg_mesh_baker_set_curvature_radius (baker, 0.1f);
		map = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_CURVATURE, &error);
		for (i = 0; i < 128 * 128; i++)
		{
			pixel (map, i % 128, i / 128, c);
			if (c[0] == 128)
				continue;   /* outside */
			/* from 159, half of 1 / r along the bar, to 191 at the ends */
			g_assert_cmpint (c[0], >, 150);
			g_assert_cmpint (c[0], <, 200);
		}
	}

	/* a plate half the ray distance above */
	plate = lrg_mesh_baker_new (low, above, &error);
	lrg_mesh_baker_set_size (plate, 16, 16);
	lrg_mesh_baker_set_ray_distance (plate, 0.1f);
	height = lrg_mesh_baker_bake (plate, LRG_MESH_BAKE_HEIGHT, &error);
	pixel (height, 8, 8, c);
	g_assert_cmpint (ABS (c[0] - 191), <=, 1);
	flat = lrg_mesh_baker_bake (plate, LRG_MESH_BAKE_CURVATURE, &error);
	pixel (flat, 8, 8, c);
	g_assert_cmpint (c[0], ==, 128);
	/* too far to be found */
	lrg_mesh_baker_set_ray_distance (plate, 0.02f);
	g_clear_object (&height);
	height = lrg_mesh_baker_bake (plate, LRG_MESH_BAKE_HEIGHT, &error);
	pixel (height, 8, 8, c);
	g_assert_cmpint (c[0], ==, 128);
	g_assert_cmpfloat (lrg_mesh_baker_get_miss_ratio (plate), ==, 1.0);
}

/* Asked for too much: an error, not an attempt to get 64 GiB. */
static void
test_limits (void)
{
	g_autoptr(LrgMeshData)  low = new_floor (1, FALSE, 0.0f);
	g_autoptr(LrgMeshBaker) baker = lrg_mesh_baker_new (low, NULL, NULL);
	g_autoptr(LrgMeshBaker) repeating = NULL;
	g_autoptr(GError)       error = NULL;
	gfloat                 *uvs;
	guint                   i;

	lrg_mesh_baker_set_size (baker, 16384, 16384);
	lrg_mesh_baker_set_supersampling (baker, 4);
	g_assert_null (lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_NORMAL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_clear_error (&error);

	/* two triangles that repeat the texture 60 x 60 times */
	uvs = lrg_mesh_data_edit_uvs (low);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (low) * 2; i++)
		uvs[i] *= 60.0f;
	repeating = lrg_mesh_baker_new (low, NULL, &error);
	g_assert_no_error (error);
	lrg_mesh_baker_set_size (repeating, 2048, 2048);
	g_assert_null (lrg_mesh_baker_bake (repeating, LRG_MESH_BAKE_NORMAL, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/mesh-baker/settings", test_settings);
	g_test_add_func ("/mesh-baker/normal/relief", test_normal);
	g_test_add_func ("/mesh-baker/normal/body", test_normal_body);
	g_test_add_func ("/mesh-baker/occlusion", test_occlusion);
	g_test_add_func ("/mesh-baker/color", test_color);
	g_test_add_func ("/mesh-baker/curvature-and-height", test_curvature_and_height);

	g_test_add_func ("/mesh-baker/limits", test_limits);

	return g_test_run ();
}
