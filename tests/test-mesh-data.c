/* test-mesh-data.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgMeshData and LrgMeshSurface.
 *
 * Headless: storage and its edge cases (empty meshes, own arrays passed
 * back in, defaults), polygon faces next to triangles, submeshes and
 * slots, layers, append, normals and creases, tangents, winding, weld,
 * validation and repair with NaN, chunking of a mesh of over 65535
 * vertices, raylib / LrgUvMesh / BVH conversion, sampling statistics,
 * closest points against brute force, rays.
 *
 * GPU (only on the isolated X display, build-aux/xrun.sh): a mesh of over
 * 65535 vertices through GrlModel and back, and through
 * LrgMeshRendererComponent to pixels.  LRG_TEST_MESH_SHOT=FILE.png keeps
 * the picture.
 */

#include <gio/gio.h>
#include <glib.h>
#include <libregnum.h>
#include <raylib.h>
#include <math.h>
#include <string.h>

#define GPU_W (480)
#define GPU_H (320)

static gboolean gpu_ready = FALSE;

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static const gfloat square_positions[12] = {
	0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f
};
static const guint32 square_indices[6] = { 0, 1, 2, 0, 2, 3 };

/* A unit square facing +Z. */
static LrgMeshData *
new_square (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new_from_triangles (square_positions, 12, square_indices, 6, NULL);

	g_assert_nonnull (mesh);
	return mesh;
}

/* A cube of 8 shared corners from -1 to 1, facing outward. */
static LrgMeshData *
new_cube (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	gint         i;

	for (i = 0; i < 8; i++)
		lrg_mesh_data_add_vertex (mesh, (i & 1) ? 1.0f : -1.0f, (i & 2) ? 1.0f : -1.0f,
		                          (i & 4) ? 1.0f : -1.0f);
	lrg_mesh_data_add_quad (mesh, 4, 5, 7, 6);   /* +z */
	lrg_mesh_data_add_quad (mesh, 1, 0, 2, 3);   /* -z */
	lrg_mesh_data_add_quad (mesh, 5, 1, 3, 7);   /* +x */
	lrg_mesh_data_add_quad (mesh, 0, 4, 6, 2);   /* -x */
	lrg_mesh_data_add_quad (mesh, 6, 7, 3, 2);   /* +y */
	lrg_mesh_data_add_quad (mesh, 0, 1, 5, 4);   /* -y */
	return mesh;
}

/* A sphere of (rings + 1) x (segments + 1) vertices with uvs and exact
 * normals, facing outward. */
static LrgMeshData *
new_sphere (guint  rings,
            guint  segments,
            gfloat radius)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        r;
	guint        s;

	lrg_mesh_data_reserve (mesh, (rings + 1) * (segments + 1), rings * segments * 2);
	for (r = 0; r <= rings; r++)
	{
		for (s = 0; s <= segments; s++)
		{
			gdouble theta = G_PI * r / rings;
			gdouble phi = 2.0 * G_PI * (s % segments) / segments;
			gfloat  n[3];
			gfloat  uv[2];
			guint   v;

			n[0] = (gfloat) (sin (theta) * sin (phi));
			n[1] = (gfloat) cos (theta);
			n[2] = (gfloat) (sin (theta) * cos (phi));
			if (r == rings)
				n[0] = n[2] = 0.0f;
			uv[0] = (gfloat) s / segments;
			uv[1] = (gfloat) r / rings;
			v = lrg_mesh_data_add_vertex (mesh, n[0] * radius, n[1] * radius, n[2] * radius);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v, n);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
		}
	}
	for (r = 0; r < rings; r++)
	{
		for (s = 0; s < segments; s++)
		{
			guint a = r * (segments + 1) + s;
			guint b = a + segments + 1;

			if (r + 1 < rings)
				lrg_mesh_data_add_triangle (mesh, a, b, b + 1);
			if (r > 0)
				lrg_mesh_data_add_triangle (mesh, a, b + 1, a + 1);
		}
	}
	return mesh;
}

static void
assert_near3 (const gfloat *a,
              gfloat        x,
              gfloat        y,
              gfloat        z,
              gfloat        epsilon)
{
	/* <=, so that 0 asks for equality */
	g_assert_cmpfloat (fabsf (a[0] - x), <=, epsilon);
	g_assert_cmpfloat (fabsf (a[1] - y), <=, epsilon);
	g_assert_cmpfloat (fabsf (a[2] - z), <=, epsilon);
}

static void
assert_valid (const LrgMeshData *mesh)
{
	g_autoptr(GError) error = NULL;

	lrg_mesh_data_validate (mesh, &error);
	g_assert_no_error (error);
}

/* ==========================================================================
 * Packed meshes, by hand
 * ========================================================================== */

static void
put_number (GByteArray *out,
            guint32     value)
{
	value = GUINT32_TO_LE (value);
	g_byte_array_append (out, (const guint8 *) &value, 4);
}

static void
put_name (GByteArray  *out,
          const gchar *name)
{
	put_number (out, (guint32) strlen (name));
	g_byte_array_append (out, (const guint8 *) name, (guint) strlen (name));
}

/* An array of @n zeros of 4 bytes, packed as tightly as zlib can. */
static void
put_zeros (GByteArray  *out,
           guint        kind,
           const gchar *name,
           guint        n_components,
           guint        n)
{
	g_autoptr(GConverter)    zlib = G_CONVERTER (g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 9));
	g_autoptr(GOutputStream) memory = g_memory_output_stream_new_resizable ();
	g_autoptr(GOutputStream) stream = g_converter_output_stream_new (memory, zlib);
	g_autofree guint8       *zeros = g_new0 (guint8, (gsize) n * 4);
	GMemoryOutputStream     *packed = G_MEMORY_OUTPUT_STREAM (memory);

	g_assert_true (g_output_stream_write_all (stream, zeros, (gsize) n * 4, NULL, NULL, NULL));
	g_assert_true (g_output_stream_close (stream, NULL, NULL));
	put_number (out, kind);
	put_name (out, name);
	put_number (out, n_components);
	put_number (out, 4);
	put_number (out, 0);
	put_number (out, n);
	put_number (out, (guint32) g_memory_output_stream_get_data_size (packed));
	g_byte_array_append (out, (const guint8 *) g_memory_output_stream_get_data (packed),
	                     (guint) g_memory_output_stream_get_data_size (packed));
}

/* A small file cannot unpack to any amount: 3 vertices, one triangle, and
 * lists of numbers nobody asked for. */
static void
test_bytes_budget (void)
{
	guint pass;

	for (pass = 0; pass < 2; pass++)
	{
		GByteArray             *out = g_byte_array_new ();
		g_autoptr(GBytes)       bytes = NULL;
		g_autoptr(LrgMeshData)  mesh = NULL;
		g_autoptr(GError)       error = NULL;

		g_byte_array_append (out, (const guint8 *) "LRGMESH1", 8);
		put_number (out, 0);
		put_number (out, 3);
		put_number (out, 1);
		put_number (out, 0);
		put_number (out, 0);
		put_number (out, 0);      /* submeshes */
		put_number (out, 0);      /* slots */
		put_number (out, 3);
		put_zeros (out, 0, "0", 3, 9);
		put_zeros (out, 2, "", 3, 3);
		put_zeros (out, 3, "extra", 1, pass == 0 ? 100 : 4 * 1024 * 1024);
		bytes = g_byte_array_free_to_bytes (out);
		g_assert_cmpuint (g_bytes_get_size (bytes), <, 20000);
		mesh = lrg_mesh_data_new_from_bytes (bytes, &error);
		if (pass == 0)
		{
			g_assert_no_error (error);
			g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 1);
			continue;
		}
		g_assert_null (mesh);
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_assert_nonnull (strstr (error->message, "unpack"));
	}
}

/* What the writer makes can be read, however well it could be packed. */
static void
test_bytes_constant_layers (void)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData) back = NULL;
	g_autoptr(GBytes)      bytes = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  i;

	for (i = 0; i < 20000; i++)
		lrg_mesh_data_add_vertex (mesh, (gfloat) i, 0.0f, 0.0f);
	lrg_mesh_data_add_triangle (mesh, 0, 1, 2);
	for (i = 0; i < 80; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("layer %u", i);

		g_assert_true (lrg_mesh_data_add_layer (mesh, name, 4, 1.0f));
	}
	bytes = lrg_mesh_data_to_bytes (mesh);
	back = lrg_mesh_data_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_layers (back), ==, 80);
	g_assert_cmpfloat (lrg_mesh_data_get_layer (back, "layer 79", NULL, NULL)[79999], ==, 1.0f);
}

/* Slots without a name survive packing: a submesh in one that does not exist
 * is read past the end by whoever looks its material up. */
static void
test_bytes_unnamed_slots (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	g_autoptr(LrgMeshData) back = NULL;
	g_autoptr(LrgMeshData) sum = lrg_mesh_data_new ();
	g_autoptr(GBytes)      bytes = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  slot = 0;

	lrg_mesh_data_begin_submesh (mesh, "far", 500);
	lrg_mesh_data_add_triangle (mesh, 0, 1, 2);
	lrg_mesh_data_set_material_slot_name (mesh, 3, "three");
	bytes = lrg_mesh_data_to_bytes (mesh);
	back = lrg_mesh_data_new_from_bytes (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (back), ==, 501);
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (back, 3), ==, "three");
	lrg_mesh_data_append (sum, back, NULL);
	g_assert_true (lrg_mesh_data_get_submesh (sum, 1, NULL, &slot, NULL, NULL));
	g_assert_cmpuint (slot, ==, 500);
}

/* Appending the same unnamed slots again finds the same places, and two of
 * them never fall together. */
static void
test_append_unnamed_slots (void)
{
	g_autoptr(LrgMeshData) sum = new_square ();
	g_autoptr(LrgMeshData) part = new_square ();
	guint                  slots[2] = { 0, 0 };
	guint                  i;

	lrg_mesh_data_set_material_slot_name (sum, 0, "wood");
	lrg_mesh_data_begin_submesh (part, "second", 1);
	lrg_mesh_data_add_triangle (part, 0, 1, 2);
	for (i = 0; i < 5; i++)
		lrg_mesh_data_append (sum, part, NULL);
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (sum), ==, 3);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (sum), ==, 11);
	for (i = 0; i < 5; i++)
	{
		lrg_mesh_data_get_submesh (sum, 1 + i * 2, NULL, &slots[0], NULL, NULL);
		lrg_mesh_data_get_submesh (sum, 2 + i * 2, NULL, &slots[1], NULL, NULL);
		g_assert_cmpuint (slots[0], ==, 2);
		g_assert_cmpuint (slots[1], ==, 1);
	}
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (sum, 0), ==, "wood");
}

/* ==========================================================================
 * Storage
 * ========================================================================== */

static void
test_empty (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)    copy = NULL;
	g_autoptr(LrgBakeBvh)     bvh = NULL;
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GPtrArray)      chunks = NULL;
	g_autoptr(GError)         error = NULL;
	const gfloat              origin[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                    lo[3];
	gfloat                    hi[3];
	LrgMeshPoint              point;
	Mesh                      raw;
	guint                     n;
	gsize                     size;

	g_assert_true (lrg_mesh_data_is_empty (mesh));
	g_assert_null (lrg_mesh_data_get_positions (mesh, &size));
	g_assert_cmpuint (size, ==, 0);
	g_assert_null (lrg_mesh_data_get_indices (mesh, NULL));
	g_assert_null (lrg_mesh_data_get_faces (mesh, &n, NULL));
	g_assert_null (lrg_mesh_data_edit_colors (mesh));
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (mesh), ==, 0);
	g_assert_false (lrg_mesh_data_get_bounds (mesh, lo, hi));
	g_assert_cmpfloat (lrg_mesh_data_get_surface_area (mesh), ==, 0.0);
	assert_valid (mesh);

	/* every operation takes it */
	lrg_mesh_data_compute_normals (mesh, 40.0f);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	g_assert_cmpuint (lrg_mesh_data_weld (mesh, 0.1f, -1.0f), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_clean (mesh), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_orient_outward (mesh), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_orient_to_normals (mesh), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_remove_unused_vertices (mesh), ==, 0);
	lrg_mesh_data_flip (mesh);
	lrg_mesh_data_fill_color (mesh, 1.0f, 0.0f, 0.0f, 1.0f);
	lrg_mesh_data_append (mesh, mesh, NULL);
	copy = lrg_mesh_data_copy (mesh);
	g_assert_true (lrg_mesh_data_is_empty (copy));
	chunks = lrg_mesh_data_split_chunks (mesh, 65535);
	g_assert_cmpuint (chunks->len, ==, 0);

	bvh = lrg_mesh_data_to_bvh (mesh, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_bake_bvh_get_n_triangles (bvh), ==, 0);
	surface = lrg_mesh_surface_new (mesh, NULL, &error);
	g_assert_no_error (error);
	g_assert_false (lrg_mesh_surface_sample (surface, 0.5, 0.5, 0.5, &point));
	g_assert_null (lrg_mesh_surface_sample_points (surface, 10, 1, &n));
	g_assert_cmpuint (n, ==, 0);
	g_assert_false (lrg_mesh_surface_closest_point (surface, origin, G_MAXFLOAT, &point));
	g_assert_false (lrg_mesh_surface_ray_cast (surface, origin, up, G_MAXFLOAT, &point));

	g_assert_false (lrg_mesh_data_to_raylib (mesh, &raw, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	g_assert_null (lrg_mesh_data_to_uv_mesh (mesh, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	g_assert_null (lrg_mesh_data_to_model (mesh, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
}

static void
test_attributes (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	const gfloat           uv[8] = { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f };
	const gfloat           red[4] = { 1.0f, 0.0f, 0.0f, 0.5f };
	const guint16          joints[4] = { 3, 900, 0, 0 };
	const gfloat           weights[4] = { 0.25f, 0.75f, 0.0f, 0.0f };
	const gfloat          *values;
	gsize                  n;
	guint                  v;

	g_assert_false (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_UV));
	g_assert_false (lrg_mesh_data_set_uvs (mesh, uv, 6));
	g_assert_false (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_UV));
	g_assert_true (lrg_mesh_data_set_uvs (mesh, uv, 8));
	values = lrg_mesh_data_get_uvs (mesh, &n);
	g_assert_cmpmem (values, n * sizeof (gfloat), uv, sizeof uv);

	/* one vertex creates the attribute, the others get the default */
	lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, 2, red);
	values = lrg_mesh_data_get_colors (mesh, &n);
	g_assert_cmpuint (n, ==, 16);
	assert_near3 (values, 1.0f, 1.0f, 1.0f, 0.0f);
	assert_near3 (values + 8, 1.0f, 0.0f, 0.0f, 0.0f);
	g_assert_cmpfloat (values[11], ==, 0.5f);

	lrg_mesh_data_set_vertex_skin (mesh, 1, joints, weights);
	g_assert_cmpuint (lrg_mesh_data_get_joints (mesh, NULL)[5], ==, 900);
	g_assert_cmpfloat (lrg_mesh_data_get_weights (mesh, NULL)[0], ==, 1.0f);

	/* new vertices get defaults too */
	v = lrg_mesh_data_add_vertex (mesh, 5.0f, 6.0f, 7.0f);
	g_assert_cmpuint (v, ==, 4);
	assert_near3 (lrg_mesh_data_get_colors (mesh, NULL) + 16, 1.0f, 1.0f, 1.0f, 0.0f);
	g_assert_cmpfloat (lrg_mesh_data_get_weights (mesh, NULL)[16], ==, 1.0f);
	g_assert_cmpfloat (lrg_mesh_data_get_uvs (mesh, NULL)[8], ==, 0.0f);

	/* the mesh's own arrays passed back in */
	values = lrg_mesh_data_get_positions (mesh, &n);
	g_assert_cmpuint (lrg_mesh_data_add_vertices (mesh, values, n), ==, 5);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 10);
	assert_near3 (lrg_mesh_data_get_positions (mesh, NULL) + 27, 5.0f, 6.0f, 7.0f, 0.0f);
	g_assert_true (lrg_mesh_data_add_indices (mesh, lrg_mesh_data_get_indices (mesh, &n), 6));
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 4);
	g_assert_cmpuint (lrg_mesh_data_get_indices (mesh, NULL)[11], ==, 3);
	g_assert_true (lrg_mesh_data_set_indices (mesh, lrg_mesh_data_get_indices (mesh, NULL) + 3, 6));
	g_assert_cmpuint (lrg_mesh_data_get_indices (mesh, NULL)[2], ==, 3);

	/* bad triangles are refused whole */
	{
		const guint32 bad[6] = { 0, 1, 2, 0, 1, 10 };

		g_assert_false (lrg_mesh_data_add_indices (mesh, bad, 6));
		g_assert_false (lrg_mesh_data_set_indices (mesh, bad, 6));
		g_assert_false (lrg_mesh_data_set_indices (mesh, bad, 5));
		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 2);
	}

	/* moving keeps the attributes, another count drops them */
	values = lrg_mesh_data_get_positions (mesh, &n);
	g_assert_true (lrg_mesh_data_set_positions (mesh, values, n));
	g_assert_true (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR));
	g_assert_true (lrg_mesh_data_set_positions (mesh, values + 3, 12));
	assert_near3 (lrg_mesh_data_get_positions (mesh, NULL), 1.0f, 0.0f, 0.0f, 0.0f);
	g_assert_false (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR));
	g_assert_false (lrg_mesh_data_set_positions (mesh, values, 4));

	lrg_mesh_data_edit_normals (mesh);
	g_assert_true (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_NORMAL));
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_NORMAL);
	g_assert_null (lrg_mesh_data_get_normals (mesh, &n));
	g_assert_cmpuint (n, ==, 0);

	lrg_mesh_data_clear (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 0);
	g_assert_true (lrg_mesh_data_is_empty (mesh));
}

static void
test_new_from_triangles (void)
{
	g_autoptr(LrgMeshData) soup = NULL;
	g_autoptr(GError)      error = NULL;
	const guint32          bad[3] = { 0, 1, 4 };

	soup = lrg_mesh_data_new_from_triangles (square_positions, 9, NULL, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (soup), ==, 1);

	g_assert_null (lrg_mesh_data_new_from_triangles (square_positions, 12, NULL, 0, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_null (lrg_mesh_data_new_from_triangles (square_positions, 12, bad, 3, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_assert_null (lrg_mesh_data_new_from_triangles (square_positions, 12, bad, 3, NULL));
}

static void
test_color_space (void)
{
	const gfloat srgb[4] = { 1.0f, 0.5f, 0.0f, 0.5f };
	gfloat       linear[4];
	gfloat       back[4];

	lrg_mesh_data_color_from_srgb (srgb, linear);
	g_assert_cmpfloat_with_epsilon (linear[0], 1.0f, 1e-6);
	g_assert_cmpfloat_with_epsilon (linear[1], 0.21764f, 1e-4);
	g_assert_cmpfloat (linear[3], ==, 0.5f);
	lrg_mesh_data_color_to_srgb (linear, back);
	g_assert_cmpfloat_with_epsilon (back[1], 0.5f, 1e-5);
}

/* Fans the face list the way the scene code does. */
static void
assert_faces_match_triangles (const LrgMeshData *mesh)
{
	const gint    *faces;
	const guint32 *indices;
	gboolean       reverse = lrg_mesh_data_get_reverse_winding (mesh);
	gsize          n_indices;
	gsize          at = 0;
	guint          n_faces;
	guint          total;
	guint          f;
	guint          pos = 0;

	faces = lrg_mesh_data_get_faces (mesh, &n_faces, &total);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	g_assert_cmpuint (n_faces, ==, lrg_mesh_data_get_n_faces (mesh));
	for (f = 0; f < n_faces; f++)
	{
		gint n = faces[pos];
		gint k;

		for (k = 1; k + 1 < n; k++)
		{
			g_assert_cmpuint (indices[at], ==, (guint) faces[pos + 1]);
			g_assert_cmpuint (indices[at + 1], ==, (guint) faces[pos + 1 + (guint) (reverse ? k + 1 : k)]);
			g_assert_cmpuint (indices[at + 2], ==, (guint) faces[pos + 1 + (guint) (reverse ? k : k + 1)]);
			at += 3;
		}
		pos += (guint) n + 1;
	}
	g_assert_cmpuint (pos, ==, total);
	g_assert_cmpuint (at, ==, n_indices);
}

static void
test_faces (void)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData) copy = NULL;
	const gint             faces[9] = { 4, 0, 1, 2, 3, 3, 0, 2, 1 };
	const gint             broken[6] = { 3, 0, 1, 2, 9, 1 };
	const gfloat           mirror[16] = { -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gint            *out;
	guint                  n;
	guint                  total;

	/* faces before vertices, as a loader may do */
	lrg_mesh_data_set_faces (mesh, faces, 2, 9);
	lrg_mesh_data_set_vertices (mesh, square_positions, 4);
	g_assert_cmpuint (lrg_mesh_data_get_n_faces (mesh), ==, 2);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 3);
	assert_faces_match_triangles (mesh);
	assert_valid (mesh);

	/* the flag turns the triangles, not the stored polygons */
	lrg_mesh_data_set_reverse_winding (mesh, TRUE);
	g_assert_cmpuint (lrg_mesh_data_get_indices (mesh, NULL)[1], ==, 2);
	assert_faces_match_triangles (mesh);
	copy = lrg_mesh_data_copy (mesh);
	assert_faces_match_triangles (copy);

	/* moving and mirroring keep the polygons */
	lrg_mesh_data_transform (mesh, mirror);
	out = lrg_mesh_data_get_faces (mesh, &n, &total);
	g_assert_cmpmem (out, total * sizeof (gint), faces, sizeof faces);
	g_assert_false (lrg_mesh_data_get_reverse_winding (mesh));
	assert_faces_match_triangles (mesh);

	/* a triangle edit makes it a triangle mesh with the same winding */
	lrg_mesh_data_add_triangle (copy, 0, 1, 2);
	g_assert_cmpuint (lrg_mesh_data_get_n_faces (copy), ==, 4);
	g_assert_cmpuint (lrg_mesh_data_get_indices (copy, NULL)[1], ==, 2);
	assert_faces_match_triangles (copy);
	lrg_mesh_data_set_reverse_winding (copy, TRUE);
	g_assert_cmpuint (lrg_mesh_data_get_indices (copy, NULL)[1], ==, 2);
	assert_faces_match_triangles (copy);

	/* a count running past the end stops the fans */
	lrg_mesh_data_set_faces (mesh, broken, 2, 6);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 1);
}

/* ==========================================================================
 * Submeshes and layers
 * ========================================================================== */

static void
test_submeshes (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	g_autoptr(LrgMeshData) part = NULL;
	const guint32          assign[4] = { 1, 0, 2, 1 };
	const guint32          wrong[4] = { 1, 0, 3, 1 };
	const gboolean         remove[4] = { FALSE, TRUE, FALSE, FALSE };
	const gchar           *name;
	guint                  slot;
	gsize                  first;
	gsize                  count;

	/* the implicit one */
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 1);
	g_assert_true (lrg_mesh_data_get_submesh (mesh, 0, &name, &slot, &first, &count));
	g_assert_null (name);
	g_assert_cmpuint (slot, ==, 0);
	g_assert_cmpuint (count, ==, 6);
	g_assert_false (lrg_mesh_data_get_submesh (mesh, 1, NULL, NULL, NULL, NULL));
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (mesh), ==, 1);

	g_assert_cmpuint (lrg_mesh_data_begin_submesh (mesh, "beak", 2), ==, 1);
	lrg_mesh_data_add_triangle (mesh, 0, 1, 3);
	g_assert_cmpuint (lrg_mesh_data_begin_submesh (mesh, "eye", 1), ==, 2);
	lrg_mesh_data_add_triangle (mesh, 1, 2, 3);
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (mesh), ==, 3);
	g_assert_cmpint (lrg_mesh_data_find_submesh (mesh, "eye"), ==, 2);
	g_assert_cmpint (lrg_mesh_data_find_submesh (mesh, "ear"), ==, -1);
	g_assert_cmpuint (lrg_mesh_data_get_triangle_submesh (mesh, 1), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_get_triangle_submesh (mesh, 2), ==, 1);
	g_assert_cmpuint (lrg_mesh_data_get_triangle_submesh (mesh, 3), ==, 2);
	lrg_mesh_data_set_material_slot_name (mesh, 2, "keratin");
	g_assert_cmpint (lrg_mesh_data_find_material_slot (mesh, "keratin"), ==, 2);

	part = lrg_mesh_data_extract_submesh (mesh, 1);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (part), ==, 3);
	g_assert_true (lrg_mesh_data_get_submesh (part, 0, &name, &slot, NULL, NULL));
	g_assert_cmpstr (name, ==, "beak");
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (part, slot), ==, "keratin");
	assert_near3 (lrg_mesh_data_get_positions (part, NULL) + 6, 0.0f, 1.0f, 0.0f, 0.0f);

	/* regrouping is a stable sort */
	g_assert_false (lrg_mesh_data_assign_submeshes (mesh, wrong, 4));
	g_assert_true (lrg_mesh_data_assign_submeshes (mesh, assign, 4));
	{
		const guint32 expect[12] = { 0, 2, 3, 0, 1, 2, 1, 2, 3, 0, 1, 3 };

		g_assert_cmpmem (lrg_mesh_data_get_indices (mesh, NULL), sizeof expect, expect, sizeof expect);
	}

	/* removing shrinks the owner */
	g_assert_cmpuint (lrg_mesh_data_remove_triangles (mesh, remove, 4), ==, 1);
	lrg_mesh_data_get_submesh (mesh, 1, &name, NULL, &first, &count);
	g_assert_cmpstr (name, ==, "beak");
	g_assert_cmpuint (first, ==, 3);
	g_assert_cmpuint (count, ==, 3);
	g_assert_cmpuint (lrg_mesh_data_get_triangle_submesh (mesh, 2), ==, 2);

	lrg_mesh_data_set_submesh (mesh, 0, "body", 7);
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (mesh), ==, 8);
	lrg_mesh_data_clear_submeshes (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 1);
	g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (mesh), ==, 1);
}

static void
test_layers (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	const gfloat           density[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
	gfloat                 out[4];
	const gfloat          *values;
	guint                  n_components;
	gsize                  n;

	g_assert_true (lrg_mesh_data_add_layer (mesh, "comb", 3, 0.5f));
	g_assert_false (lrg_mesh_data_add_layer (mesh, "comb", 2, 0.0f));
	g_assert_false (lrg_mesh_data_set_layer (mesh, "density", 1, density, 3));
	g_assert_true (lrg_mesh_data_set_layer (mesh, "density", 1, density, 4));
	g_assert_cmpuint (lrg_mesh_data_get_n_layers (mesh), ==, 2);
	g_assert_cmpstr (lrg_mesh_data_get_layer_name (mesh, 1), ==, "density");
	g_assert_null (lrg_mesh_data_get_layer (mesh, "none", &n_components, &n));
	g_assert_cmpuint (n_components + n, ==, 0);

	lrg_mesh_data_add_vertex (mesh, 9.0f, 0.0f, 0.0f);
	values = lrg_mesh_data_get_layer (mesh, "comb", &n_components, &n);
	g_assert_cmpuint (n_components, ==, 3);
	g_assert_cmpuint (n, ==, 15);
	g_assert_cmpfloat (values[14], ==, 0.5f);

	g_assert_true (lrg_mesh_data_interpolate_layer (mesh, "density", 0, 0.25f, 0.25f, out));
	g_assert_cmpfloat_with_epsilon (out[0], 0.5f, 1e-6);
	g_assert_cmpfloat (out[1], ==, 0.0f);
	g_assert_false (lrg_mesh_data_interpolate_layer (mesh, "none", 0, 0.25f, 0.25f, out));

	/* replacing a layer with itself */
	values = lrg_mesh_data_get_layer (mesh, "density", NULL, &n);
	g_assert_true (lrg_mesh_data_set_layer (mesh, "density", 1, values, n));
	g_assert_cmpfloat (lrg_mesh_data_edit_layer (mesh, "density")[1], ==, 1.0f);

	g_assert_true (lrg_mesh_data_remove_layer (mesh, "comb"));
	g_assert_false (lrg_mesh_data_remove_layer (mesh, "comb"));
}

static void
test_copy (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	g_autoptr(LrgMeshData) copy = NULL;
	GValue                 value = G_VALUE_INIT;

	lrg_mesh_data_fill_color (mesh, 0.1f, 0.2f, 0.3f, 1.0f);
	lrg_mesh_data_add_layer (mesh, "mask", 1, 0.25f);
	lrg_mesh_data_set_submesh (mesh, 0, "body", 1);
	lrg_mesh_data_set_material_slot_name (mesh, 1, "skin");
	lrg_mesh_data_set_smooth (mesh, TRUE);

	g_value_init (&value, LRG_TYPE_MESH_DATA);
	g_value_set_boxed (&value, mesh);
	copy = g_value_dup_boxed (&value);
	g_value_unset (&value);

	/* deep: the original changes, the copy does not */
	lrg_mesh_data_edit_positions (mesh)[0] = 50.0f;
	lrg_mesh_data_edit_layer (mesh, "mask")[0] = 50.0f;
	lrg_mesh_data_set_submesh (mesh, 0, "other", 0);
	g_assert_cmpfloat (lrg_mesh_data_get_positions (copy, NULL)[0], ==, 0.0f);
	g_assert_cmpfloat (lrg_mesh_data_get_layer (copy, "mask", NULL, NULL)[0], ==, 0.25f);
	assert_near3 (lrg_mesh_data_get_colors (copy, NULL) + 12, 0.1f, 0.2f, 0.3f, 0.0f);
	g_assert_cmpint (lrg_mesh_data_find_submesh (copy, "body"), ==, 0);
	g_assert_cmpint (lrg_mesh_data_find_material_slot (copy, "skin"), ==, 1);
	g_assert_true (lrg_mesh_data_get_smooth (copy));

	/* and it grows on its own */
	lrg_mesh_data_add_vertex (copy, 1.0f, 2.0f, 3.0f);
	g_assert_cmpfloat (lrg_mesh_data_get_layer (copy, "mask", NULL, NULL)[4], ==, 0.25f);
}

static void
test_append (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	g_autoptr(LrgMeshData) other = new_square ();
	g_autoptr(LrgMeshData) sum = lrg_mesh_data_new ();
	const gfloat           move[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 0, 0, 1 };
	const gfloat           mirror[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1 };
	const gchar           *name;
	guint                  slot;
	gsize                  count;

	lrg_mesh_data_set_submesh (mesh, 0, "a", 0);
	lrg_mesh_data_set_material_slot_name (mesh, 0, "felt");
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	lrg_mesh_data_add_layer (mesh, "mask", 1, 0.5f);

	lrg_mesh_data_set_submesh (other, 0, "b", 1);
	lrg_mesh_data_set_material_slot_name (other, 0, "wood");
	lrg_mesh_data_set_material_slot_name (other, 1, "felt");
	lrg_mesh_data_fill_color (other, 0.0f, 0.0f, 1.0f, 1.0f);

	lrg_mesh_data_append (mesh, other, move);
	assert_valid (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 8);
	assert_near3 (lrg_mesh_data_get_positions (mesh, NULL) + 12, 10.0f, 0.0f, 0.0f, 0.0f);
	/* what each side lacked */
	assert_near3 (lrg_mesh_data_get_colors (mesh, NULL), 1.0f, 1.0f, 1.0f, 0.0f);
	assert_near3 (lrg_mesh_data_get_colors (mesh, NULL) + 16, 0.0f, 0.0f, 1.0f, 0.0f);
	assert_near3 (lrg_mesh_data_get_normals (mesh, NULL) + 12, 0.0f, 0.0f, 1.0f, 1e-6f);
	g_assert_cmpfloat (lrg_mesh_data_get_layer (mesh, "mask", NULL, NULL)[7], ==, 0.5f);
	/* slot by name */
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 2);
	lrg_mesh_data_get_submesh (mesh, 1, &name, &slot, NULL, &count);
	g_assert_cmpstr (name, ==, "b");
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (mesh, slot), ==, "felt");
	g_assert_cmpuint (slot, ==, 0);
	g_assert_cmpuint (count, ==, 6);
	/* the source is untouched */
	g_assert_cmpfloat (lrg_mesh_data_get_positions (other, NULL)[0], ==, 0.0f);

	/* the same submesh again continues it; appending to itself works */
	lrg_mesh_data_append (mesh, other, NULL);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 2);
	lrg_mesh_data_append (mesh, mesh, mirror);
	assert_valid (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 24);
	assert_near3 (lrg_mesh_data_get_normals (mesh, NULL) + 36, 0.0f, 0.0f, -1.0f, 1e-6f);
	g_assert_cmpuint (lrg_mesh_data_orient_to_normals (mesh), ==, 0);

	/* into an empty mesh: a faithful copy */
	lrg_mesh_data_append (sum, other, NULL);
	g_assert_cmpint (lrg_mesh_data_find_material_slot (sum, "wood"), ==, 0);
	g_assert_cmpint (lrg_mesh_data_find_material_slot (sum, "felt"), ==, 1);
	g_assert_cmpint (lrg_mesh_data_find_submesh (sum, "b"), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (sum), ==, 1);
}

/* ==========================================================================
 * Geometry
 * ========================================================================== */

static void
test_measure (void)
{
	g_autoptr(LrgMeshData) cube = new_cube ();
	const gfloat           far_away[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1000, 0, 0, 1 };
	gfloat                 lo[3];
	gfloat                 hi[3];

	g_assert_true (lrg_mesh_data_get_bounds (cube, lo, hi));
	assert_near3 (lo, -1.0f, -1.0f, -1.0f, 0.0f);
	assert_near3 (hi, 1.0f, 1.0f, 1.0f, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (cube), 24.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (cube), 8.0, 1e-9);
	lrg_mesh_data_transform (cube, far_away);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (cube), 8.0, 1e-9);
	lrg_mesh_data_flip (cube);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (cube), -8.0, 1e-9);
}

static void
test_normals (void)
{
	g_autoptr(LrgMeshData) cube = new_cube ();
	g_autoptr(LrgMeshData) smooth = new_cube ();
	g_autoptr(LrgMeshData) sphere = new_sphere (24, 48, 2.0f);
	const gfloat          *normals;
	const gfloat          *positions;
	const guint32         *indices;
	const gfloat           third = 0.57735027f;
	guint                  i;

	/* smooth: corners, whatever the diagonals do */
	lrg_mesh_data_compute_normals (smooth, 180.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (smooth), ==, 8);
	assert_near3 (lrg_mesh_data_get_normals (smooth, NULL), -third, -third, -third, 1e-5f);

	/* creased: 6 flat faces of 4 vertices, coplanar triangles share */
	lrg_mesh_data_add_layer (cube, "id", 1, 0.0f);
	for (i = 0; i < 8; i++)
		lrg_mesh_data_edit_layer (cube, "id")[i] = (gfloat) i;
	lrg_mesh_data_compute_normals (cube, 60.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (cube), ==, 24);
	assert_valid (cube);
	normals = lrg_mesh_data_get_normals (cube, NULL);
	positions = lrg_mesh_data_get_positions (cube, NULL);
	indices = lrg_mesh_data_get_indices (cube, NULL);
	assert_near3 (normals + indices[0] * 3, 0.0f, 0.0f, 1.0f, 1e-6f);
	assert_near3 (normals + indices[35] * 3, 0.0f, -1.0f, 0.0f, 1e-6f);
	for (i = 0; i < 24; i++)
	{
		guint corner = (guint) lrg_mesh_data_get_layer (cube, "id", NULL, NULL)[i];

		/* splits carry their attributes */
		g_assert_cmpfloat (positions[i * 3], ==, (corner & 1) ? 1.0f : -1.0f);
		g_assert_cmpfloat (positions[i * 3 + 2], ==, (corner & 4) ? 1.0f : -1.0f);
	}
	g_assert_cmpuint (lrg_mesh_data_orient_to_normals (cube), ==, 0);
	/* and smoothing again looks through the splits */
	lrg_mesh_data_compute_normals (cube, 180.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (cube), ==, 24);
	assert_near3 (lrg_mesh_data_get_normals (cube, NULL), -third, -third, -third, 1e-5f);

	/* a sphere: close to the exact normals, also across the uv seam and
	 * at the poles, with and without a crease angle */
	for (i = 0; i < 2; i++)
	{
		guint v;

		lrg_mesh_data_compute_normals (sphere, i == 0 ? 180.0f : 50.0f);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (sphere), ==, 25 * 49);
		normals = lrg_mesh_data_get_normals (sphere, NULL);
		positions = lrg_mesh_data_get_positions (sphere, NULL);
		for (v = 0; v < 25 * 49; v++)
		{
			gfloat dot = (normals[v * 3] * positions[v * 3] + normals[v * 3 + 1] * positions[v * 3 + 1] +
			              normals[v * 3 + 2] * positions[v * 3 + 2]) / 2.0f;

			/* the last vertex of a pole row is in no triangle */
			if (v == 48 || v >= 24 * 49)
				continue;
			g_assert_cmpfloat (dot, >, 0.999f);
		}
	}
}

/* Two leaves back to back at the same place must not cancel out. */
static void
test_normals_two_sided (void)
{
	g_autoptr(LrgMeshData) leaf = new_square ();
	g_autoptr(LrgMeshData) back = new_square ();
	const gfloat           angles[2] = { 180.0f, 60.0f };
	guint                  i;

	lrg_mesh_data_flip (back);
	lrg_mesh_data_append (leaf, back, NULL);
	for (i = 0; i < 2; i++)
	{
		lrg_mesh_data_compute_normals (leaf, angles[i]);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (leaf), ==, 8);
		assert_near3 (lrg_mesh_data_get_normals (leaf, NULL), 0.0f, 0.0f, 1.0f, 1e-6f);
		assert_near3 (lrg_mesh_data_get_normals (leaf, NULL) + 12, 0.0f, 0.0f, -1.0f, 1e-6f);
	}
}

static void
test_transform (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	const gfloat           uv[8] = { 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f };
	const gfloat           slope[3] = { 0.70710678f, 0.0f, 0.70710678f };
	/* x scaled by 2: a 45 degree normal leans toward z */
	const gfloat           stretch[16] = { 2, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 5, 1 };
	const gfloat           mirror[16] = { -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gfloat          *tangents;
	g_autoptr(GError)      error = NULL;

	lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, 0, slope);
	lrg_mesh_data_transform (mesh, stretch);
	assert_near3 (lrg_mesh_data_get_normals (mesh, NULL), 0.4472136f, 0.0f, 0.8944272f, 1e-5f);
	assert_near3 (lrg_mesh_data_get_positions (mesh, NULL) + 3, 2.0f, 0.0f, 5.0f, 0.0f);

	lrg_mesh_data_compute_normals (mesh, 180.0f);
	lrg_mesh_data_set_uvs (mesh, uv, 8);
	lrg_mesh_data_compute_tangents (mesh, &error);
	g_assert_no_error (error);
	lrg_mesh_data_transform (mesh, mirror);
	assert_near3 (lrg_mesh_data_get_normals (mesh, NULL), 0.0f, 0.0f, 1.0f, 1e-6f);
	g_assert_cmpuint (lrg_mesh_data_orient_to_normals (mesh), ==, 0);
	tangents = lrg_mesh_data_get_tangents (mesh, NULL);
	assert_near3 (tangents, -1.0f, 0.0f, 0.0f, 1e-6f);
	g_assert_cmpfloat (tangents[3], ==, -1.0f);

	/* the transformed tangents are what computing them again gives */
	lrg_mesh_data_compute_tangents (mesh, &error);
	tangents = lrg_mesh_data_get_tangents (mesh, NULL);
	assert_near3 (tangents, -1.0f, 0.0f, 0.0f, 1e-6f);
	g_assert_cmpfloat (tangents[3], ==, -1.0f);
}

static void
test_tangents (void)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData) sphere = new_sphere (12, 24, 1.0f);
	g_autoptr(GError)      error = NULL;
	/* two quads side by side, the right one's uvs mirrored in u */
	const gfloat           positions[18] = {
		0, 0, 0, 1, 0, 0, 2, 0, 0, 0, 1, 0, 1, 1, 0, 2, 1, 0
	};
	const gfloat           uv[12] = { 0, 1, 1, 1, 0, 1, 0, 0, 1, 0, 0, 0 };
	const gfloat          *tangents;
	const gfloat          *normals;
	const guint32         *indices;
	guint                  i;

	lrg_mesh_data_set_positions (mesh, positions, 18);
	lrg_mesh_data_add_quad (mesh, 0, 1, 4, 3);
	lrg_mesh_data_add_quad (mesh, 1, 2, 5, 4);
	g_assert_false (lrg_mesh_data_compute_tangents (mesh, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_clear_error (&error);

	lrg_mesh_data_set_uvs (mesh, uv, 12);
	g_assert_true (lrg_mesh_data_compute_tangents (mesh, &error));
	g_assert_no_error (error);
	/* the two shared vertices were split */
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 8);
	assert_valid (mesh);
	tangents = lrg_mesh_data_get_tangents (mesh, NULL);
	indices = lrg_mesh_data_get_indices (mesh, NULL);
	for (i = 0; i < 12; i++)
	{
		const gfloat *t = tangents + indices[i] * 4;

		/* the image is upright in both, so w follows the mirroring */
		assert_near3 (t, i < 6 ? 1.0f : -1.0f, 0.0f, 0.0f, 1e-6f);
		g_assert_cmpfloat (t[3], ==, i < 6 ? 1.0f : -1.0f);
	}

	/* on a sphere: unit, perpendicular, one handedness */
	g_assert_true (lrg_mesh_data_compute_tangents (sphere, &error));
	tangents = lrg_mesh_data_get_tangents (sphere, NULL);
	normals = lrg_mesh_data_get_normals (sphere, NULL);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (sphere), ==, 13 * 25);
	for (i = 0; i < 13 * 25; i++)
	{
		const gfloat *t = tangents + i * 4;
		const gfloat *n = normals + i * 3;

		g_assert_cmpfloat_with_epsilon (t[0] * t[0] + t[1] * t[1] + t[2] * t[2], 1.0f, 1e-4);
		g_assert_cmpfloat_with_epsilon (t[0] * n[0] + t[1] * n[1] + t[2] * n[2], 0.0f, 1e-4);
		g_assert_cmpfloat (t[3], ==, 1.0f);
	}
}

static void
test_orient (void)
{
	g_autoptr(LrgMeshData) mesh = new_sphere (16, 32, 1.0f);
	g_autoptr(LrgMeshData) second = NULL;
	g_autoptr(LrgMeshData) sheet = new_square ();
	const gfloat           move[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1 };
	g_autofree guint32    *indices = NULL;
	gdouble                volume = lrg_mesh_data_get_volume (mesh);
	guint                  n_reversed = 0;
	guint                  i;
	gsize                  n;

	/* scramble a third of the triangles; a second, wholly inverted part */
	indices = g_memdup2 (lrg_mesh_data_get_indices (mesh, &n), lrg_mesh_data_get_n_triangles (mesh) * 12);
	for (i = 0; i < n / 3; i += 3)
	{
		guint32 tmp = indices[i * 3];

		indices[i * 3] = indices[i * 3 + 1];
		indices[i * 3 + 1] = tmp;
		n_reversed++;
	}
	second = lrg_mesh_data_copy (mesh);
	lrg_mesh_data_set_indices (mesh, indices, n);

	/* by normals */
	{
		g_autoptr(LrgMeshData) by_normals = lrg_mesh_data_copy (mesh);

		g_assert_cmpuint (lrg_mesh_data_orient_to_normals (by_normals), ==, n_reversed);
		g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (by_normals), volume, 1e-6);
		g_assert_cmpuint (lrg_mesh_data_orient_to_normals (by_normals), ==, 0);
	}

	/* by topology: the uv seam does not cut the part open */
	lrg_mesh_data_flip (second);
	lrg_mesh_data_append (mesh, second, move);
	g_assert_cmpuint (lrg_mesh_data_orient_outward (mesh), ==, n_reversed + n / 3);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_volume (mesh), 2.0 * volume, 1e-5);
	g_assert_cmpuint (lrg_mesh_data_orient_outward (mesh), ==, 0);

	/* an open sheet keeps the side it had */
	g_assert_cmpuint (lrg_mesh_data_orient_outward (sheet), ==, 0);
}

static void
test_weld (void)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData) other = NULL;
	g_autoptr(LrgMeshData) sphere = new_sphere (16, 32, 1.0f);
	const gfloat           red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
	const gfloat           nudge[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.0005f, 0, 0, 1 };
	g_autoptr(LrgMeshData) square = new_square ();

	/* six corners of two triangles */
	other = lrg_mesh_data_copy (square);
	lrg_mesh_data_append (mesh, square, NULL);
	lrg_mesh_data_append (mesh, other, nudge);
	other = (lrg_mesh_data_free (g_steal_pointer (&other)), lrg_mesh_data_copy (mesh));
	g_assert_cmpuint (lrg_mesh_data_weld (mesh, 0.0f, 0.0f), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_weld (mesh, 0.001f, 0.0f), ==, 4);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 4);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 4);
	assert_valid (mesh);

	/* attributes that differ keep vertices apart, unless ignored */
	lrg_mesh_data_set_vertex (other, LRG_MESH_ATTRIBUTE_COLOR, 0, red);
	g_assert_cmpuint (lrg_mesh_data_weld (other, 0.001f, 0.1f), ==, 3);
	g_assert_cmpuint (lrg_mesh_data_weld (other, 0.001f, -1.0f), ==, 1);

	/* welding everything leaves no triangles */
	g_assert_cmpuint (lrg_mesh_data_weld (mesh, 10.0f, -1.0f), ==, 3);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 0);

	/* a uv sphere closes: 15 rings of 32 and two poles */
	lrg_mesh_data_remove_attribute (sphere, LRG_MESH_ATTRIBUTE_UV);
	lrg_mesh_data_weld (sphere, 1e-5f, -1.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (sphere), ==, 15 * 32 + 2);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (sphere), ==, 30 * 32);
}

static void
test_not_finite (void)
{
	g_autoptr(LrgMeshData)    mesh = new_square ();
	g_autoptr(LrgMeshData)    bad_faces = new_square ();
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GError)         error = NULL;
	const gfloat              behind[3] = { 0.8f, 0.2f, -2.0f };
	const gfloat              forward[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat              nan_point[3] = { NAN, 0.0f, 0.0f };
	const gint                wild[4] = { 3, 0, 1, -7 };
	gfloat                    lo[3];
	gfloat                    hi[3];
	LrgMeshPoint              point;
	const gfloat             *normals;
	guint                     v;
	guint                     i;

	/* a triangle to NaN, one to infinity, one degenerate */
	v = lrg_mesh_data_add_vertex (mesh, NAN, 0.0f, 0.0f);
	lrg_mesh_data_add_triangle (mesh, v, 0, 1);
	v = lrg_mesh_data_add_vertex (mesh, 0.0f, INFINITY, 0.0f);
	lrg_mesh_data_add_triangle (mesh, 0, 1, v);
	lrg_mesh_data_add_triangle (mesh, 0, 1, 1);
	lrg_mesh_data_set_uvs (mesh, NULL, 0);
	lrg_mesh_data_edit_uvs (mesh)[3] = NAN;
	lrg_mesh_data_edit_colors (mesh)[5] = -INFINITY;
	lrg_mesh_data_add_layer (mesh, "mask", 1, 0.5f);
	lrg_mesh_data_edit_layer (mesh, "mask")[2] = NAN;
	g_assert_false (lrg_mesh_data_validate (mesh, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_assert_nonnull (strstr (error->message, "position"));
	g_clear_error (&error);

	/* measurements and queries skip what is broken */
	g_assert_true (lrg_mesh_data_get_bounds (mesh, lo, hi));
	assert_near3 (hi, 1.0f, 1.0f, 0.0f, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (mesh), 1.0, 1e-9);
	g_assert_cmpuint (lrg_mesh_data_weld (mesh, 0.01f, -1.0f), ==, 0);
	surface = lrg_mesh_surface_new (mesh, "mask", &error);
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_surface_ray_cast (surface, behind, forward, G_MAXFLOAT, &point));
	g_assert_cmpuint (point.triangle, ==, 0);
	g_assert_true (point.backface);
	g_assert_true (lrg_mesh_surface_closest_point (surface, behind, G_MAXFLOAT, &point));
	assert_near3 (point.position, 0.8f, 0.2f, 0.0f, 1e-6f);
	g_assert_false (lrg_mesh_surface_closest_point (surface, nan_point, G_MAXFLOAT, &point));
	g_assert_false (lrg_mesh_surface_ray_cast (surface, nan_point, forward, G_MAXFLOAT, &point));
	for (i = 0; i <= 20; i++)
	{
		g_assert_true (lrg_mesh_surface_sample (surface, i / 20.0, 0.3, 0.6, &point));
		g_assert_cmpuint (point.triangle, <, 2);
	}

	/* normals stay finite */
	lrg_mesh_data_compute_normals (mesh, 30.0f);
	normals = lrg_mesh_data_get_normals (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh) * 3; i++)
		g_assert_true (isfinite (normals[i]));
	assert_near3 (normals, 0.0f, 0.0f, 1.0f, 1e-6f);

	g_assert_cmpuint (lrg_mesh_data_clean (mesh), ==, 3);
	assert_valid (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 4);
	g_assert_cmpfloat (lrg_mesh_data_get_colors (mesh, NULL)[5], ==, 1.0f);
	g_assert_cmpfloat (lrg_mesh_data_get_layer (mesh, "mask", NULL, NULL)[2], ==, 0.5f);
	g_assert_cmpfloat (lrg_mesh_data_get_uvs (mesh, NULL)[3], ==, 0.0f);

	/* indices out of range: refused with an error, repaired by clean() */
	lrg_mesh_data_set_faces (bad_faces, wild, 1, 4);
	g_assert_false (lrg_mesh_data_validate (bad_faces, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_null (lrg_mesh_data_to_bvh (bad_faces, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_assert_null (lrg_mesh_surface_new (bad_faces, NULL, NULL));
	g_assert_cmpfloat (lrg_mesh_data_get_surface_area (bad_faces), ==, 0.0);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*uses vertex*");
	lrg_mesh_data_compute_normals (bad_faces, 60.0f);
	g_test_assert_expected_messages ();
	g_assert_cmpuint (lrg_mesh_data_clean (bad_faces), ==, 1);
	assert_valid (bad_faces);
}

/* ==========================================================================
 * Conversion
 * ========================================================================== */

/* A skinned, painted grid of @n x @n vertices in two submeshes. */
static LrgMeshData *
new_big (guint n)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        x;
	guint        y;

	lrg_mesh_data_reserve (mesh, n * n, (n - 1) * (n - 1) * 2);
	for (y = 0; y < n; y++)
	{
		for (x = 0; x < n; x++)
		{
			gfloat  fx = (gfloat) x / (gfloat) (n - 1);
			gfloat  fy = (gfloat) y / (gfloat) (n - 1);
			gfloat  uv[2] = { fx, 1.0f - fy };
			gfloat  color[4] = { fx, fy, 0.25f, 1.0f };
			guint16 joints[4] = { (guint16) (x % 200), (guint16) (y % 200), 0, 0 };
			gfloat  weights[4] = { 0.75f, 0.25f, 0.0f, 0.0f };
			guint   v = lrg_mesh_data_add_vertex (mesh, fx * 4.0f - 2.0f, fy * 4.0f - 2.0f,
			                                      0.4f * sinf (fx * 9.0f) * cosf (fy * 9.0f));

			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, v, color);
			lrg_mesh_data_set_vertex_skin (mesh, v, joints, weights);
		}
	}
	lrg_mesh_data_begin_submesh (mesh, "lower", 1);
	for (y = 0; y + 1 < n; y++)
	{
		if (y == n / 2)
			lrg_mesh_data_begin_submesh (mesh, "upper", 0);
		for (x = 0; x + 1 < n; x++)
			lrg_mesh_data_add_quad (mesh, y * n + x, y * n + x + 1, (y + 1) * n + x + 1, (y + 1) * n + x);
	}
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

/* Every triangle corner of @a and @b has the same attributes. */
static void
assert_same_corners (const LrgMeshData *a,
                     const LrgMeshData *b,
                     gsize              first,
                     gfloat             color_epsilon)
{
	const guint32 *ia = lrg_mesh_data_get_indices (a, NULL) + first;
	const guint32 *ib;
	gsize          n;
	gsize          i;
	gint           k;

	ib = lrg_mesh_data_get_indices (b, &n);
	for (i = 0; i < n; i++)
	{
		gsize va = ia[i];
		gsize vb = ib[i];

		g_assert_true (memcmp (lrg_mesh_data_get_positions (a, NULL) + va * 3,
		                       lrg_mesh_data_get_positions (b, NULL) + vb * 3, 12) == 0);
		g_assert_true (memcmp (lrg_mesh_data_get_normals (a, NULL) + va * 3,
		                       lrg_mesh_data_get_normals (b, NULL) + vb * 3, 12) == 0);
		g_assert_true (memcmp (lrg_mesh_data_get_uvs (a, NULL) + va * 2,
		                       lrg_mesh_data_get_uvs (b, NULL) + vb * 2, 8) == 0);
		g_assert_true (memcmp (lrg_mesh_data_get_joints (a, NULL) + va * 4,
		                       lrg_mesh_data_get_joints (b, NULL) + vb * 4, 8) == 0);
		g_assert_true (memcmp (lrg_mesh_data_get_weights (a, NULL) + va * 4,
		                       lrg_mesh_data_get_weights (b, NULL) + vb * 4, 16) == 0);
		for (k = 0; k < 4; k++)
			g_assert_cmpfloat (fabsf (lrg_mesh_data_get_colors (a, NULL)[va * 4 + (gsize) k] -
			                          lrg_mesh_data_get_colors (b, NULL)[vb * 4 + (gsize) k]),
			                   <=, color_epsilon);
	}
}

static void
test_chunks (void)
{
	g_autoptr(LrgMeshData) mesh = new_big (400);
	g_autoptr(GPtrArray)   chunks = NULL;
	g_autoptr(GError)      error = NULL;
	gsize                  total = 0;
	gsize                  first = 0;
	Mesh                   raw;
	guint                  i;

	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 160000);
	lrg_mesh_data_add_layer (mesh, "mask", 1, 0.5f);
	g_assert_false (lrg_mesh_data_to_raylib (mesh, &raw, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_clear_error (&error);

	chunks = lrg_mesh_data_split_chunks (mesh, LRG_MESH_DATA_MAX_CHUNK_VERTICES);
	g_assert_cmpuint (chunks->len, ==, 4);
	for (i = 0; i < chunks->len; i++)
	{
		const LrgMeshData     *chunk = g_ptr_array_index (chunks, i);
		g_autoptr(LrgMeshData) back = NULL;
		const gchar           *name;
		guint                  slot;

		assert_valid (chunk);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (chunk), <=, 65535);
		g_assert_cmpuint (lrg_mesh_data_get_n_layers (chunk), ==, 1);
		g_assert_true (lrg_mesh_data_get_submesh (chunk, 0, &name, &slot, NULL, NULL));
		g_assert_cmpstr (name, ==, i < 2 ? "lower" : "upper");
		g_assert_cmpuint (slot, ==, i < 2 ? 1 : 0);
		assert_same_corners (mesh, chunk, first, 0.0f);

		/* through raylib and back; 8-bit colours are within half a step
		 * on display, up to 0.0045 linear at white */
		g_assert_true (lrg_mesh_data_to_raylib (chunk, &raw, &error));
		g_assert_no_error (error);
		g_assert_cmpint (raw.boneCount, ==, 200);
		back = lrg_mesh_data_new_from_raylib (&raw, &error);
		g_assert_no_error (error);
		UnloadMesh (raw);
		assert_same_corners (chunk, back, 0, 0.0045f);
		first += (gsize) lrg_mesh_data_get_n_triangles (chunk) * 3;
		total += lrg_mesh_data_get_n_triangles (chunk);
	}
	g_assert_cmpuint (total, ==, lrg_mesh_data_get_n_triangles (mesh));

	/* the smallest chunks: single triangles */
	{
		g_autoptr(LrgMeshData) square = new_square ();
		g_autoptr(GPtrArray)   single = lrg_mesh_data_split_chunks (square, 3);

		g_assert_cmpuint (single->len, ==, 2);
	}
}

static void
test_raylib_limits (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	g_autoptr(GError)      error = NULL;
	const guint16          joints[4] = { 256, 0, 0, 0 };
	const gfloat           weights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	const gfloat           odd[4] = { NAN, 7.0f, -3.0f, 1.0f };
	Mesh                   raw;

	/* colours out of range are clamped */
	lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, 0, odd);
	g_assert_true (lrg_mesh_data_to_raylib (mesh, &raw, &error));
	g_assert_null (raw.normals);
	g_assert_cmpuint (raw.colors[0], ==, 0);
	g_assert_cmpuint (raw.colors[1], ==, 255);
	g_assert_cmpuint (raw.colors[2], ==, 0);
	UnloadMesh (raw);

	lrg_mesh_data_set_vertex_skin (mesh, 0, joints, weights);
	g_assert_false (lrg_mesh_data_to_raylib (mesh, &raw, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_clear_error (&error);

	memset (&raw, 0, sizeof raw);
	g_assert_null (lrg_mesh_data_new_from_raylib (&raw, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
}

static void
test_uv_mesh (void)
{
	g_autoptr(LrgUvMesh)   torus = lrg_uv_mesh_new_primitive (LRG_PRIMITIVE_TORUS, NULL);
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_uv_mesh (torus);
	g_autoptr(LrgUvMesh)   back = NULL;
	g_autoptr(LrgMeshData) before = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat          *uv2;
	gsize                  n;
	gsize                  m;
	gsize                  i;

	g_assert_cmpuint (lrg_mesh_data_orient_to_normals (mesh), ==, 0);
	g_assert_cmpuint (lrg_mesh_data_orient_outward (mesh), ==, 0);
	g_assert_cmpfloat (lrg_mesh_data_get_volume (mesh), >, 0.0);
	back = lrg_mesh_data_to_uv_mesh (mesh, &error);
	g_assert_no_error (error);
	g_assert_cmpmem (lrg_uv_mesh_get_uvs (torus, &n), n * 4, lrg_uv_mesh_get_uvs (back, &m), m * 4);
	g_assert_cmpmem (lrg_uv_mesh_get_indices (torus, &n), n * 4, lrg_uv_mesh_get_indices (back, &m), m * 4);

	/* unwrapping keeps what an LrgUvMesh cannot hold */
	lrg_mesh_data_set_submesh (mesh, 0, "ring", 3);
	lrg_mesh_data_add_layer (mesh, "x", 1, 0.0f);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		lrg_mesh_data_edit_layer (mesh, "x")[i] = lrg_mesh_data_get_positions (mesh, NULL)[i * 3];
	before = lrg_mesh_data_copy (mesh);
	g_assert_true (lrg_mesh_data_unwrap (mesh, NULL, LRG_MESH_ATTRIBUTE_UV2, &error));
	g_assert_no_error (error);
	assert_valid (mesh);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >, lrg_mesh_data_get_n_vertices (before));
	g_assert_cmpint (lrg_mesh_data_find_submesh (mesh, "ring"), ==, 0);
	uv2 = lrg_mesh_data_get_uv2 (mesh, &n);
	g_assert_nonnull (uv2);
	for (i = 0; i < n; i++)
		g_assert_true (uv2[i] >= 0.0f && uv2[i] <= 1.0f);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		g_assert_cmpfloat (lrg_mesh_data_get_layer (mesh, "x", NULL, NULL)[i], ==,
		                   lrg_mesh_data_get_positions (mesh, NULL)[i * 3]);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_data_get_surface_area (mesh),
	                                lrg_mesh_data_get_surface_area (before), 1e-9);
}

/* ==========================================================================
 * Surface queries
 * ========================================================================== */

static void
test_interpolate (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	const guint16          j0[4] = { 1, 2, 3, 4 };
	const guint16          j1[4] = { 5, 1, 0, 0 };
	const gfloat           w0[4] = { 0.4f, 0.3f, 0.2f, 0.1f };
	const gfloat           w1[4] = { 0.9f, 0.1f, 0.0f, 0.0f };
	guint16                joints[4];
	gfloat                 weights[4];
	gfloat                 out[4];

	g_assert_true (lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_POSITION, 0, 0.5f, 0.25f, out));
	assert_near3 (out, 0.75f, 0.25f, 0.0f, 1e-6f);
	g_assert_false (lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_UV, 0, 0.5f, 0.25f, out));
	g_assert_false (lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_POSITION, 2, 0.5f, 0.25f, out));

	g_assert_false (lrg_mesh_data_interpolate_skin (mesh, 0, 0.5f, 0.0f, joints, weights));
	g_assert_cmpfloat (weights[0], ==, 1.0f);
	lrg_mesh_data_set_vertex_skin (mesh, 0, j0, w0);
	lrg_mesh_data_set_vertex_skin (mesh, 1, j1, w1);
	/* halfway: 5: .45, 1: .25, 2: .15, 3: .1, 4: .05 dropped */
	g_assert_true (lrg_mesh_data_interpolate_skin (mesh, 0, 0.5f, 0.0f, joints, weights));
	g_assert_cmpuint (joints[0], ==, 5);
	g_assert_cmpuint (joints[1], ==, 1);
	g_assert_cmpuint (joints[2], ==, 2);
	g_assert_cmpuint (joints[3], ==, 3);
	g_assert_cmpfloat_with_epsilon (weights[1], 0.25f / 0.95f, 1e-5);
	g_assert_cmpfloat_with_epsilon (weights[0] + weights[1] + weights[2] + weights[3], 1.0f, 1e-5);
}

static void
test_sampling (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshSurface) even = NULL;
	g_autoptr(LrgMeshSurface) weighted = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree LrgMeshPoint  *points = NULL;
	g_autofree LrgMeshPoint  *again = NULL;
	const gfloat              density[4] = { 0.0f, 3.0f, 3.0f, 0.0f };
	const guint               n = 40000;
	guint                     strips[4] = { 0, 0, 0, 0 };
	LrgMeshPoint              point;
	guint                     got;
	guint                     i;

	/* a 4 x 1 sheet, density 0 at x = 0 rising to 3 at x = 4 */
	lrg_mesh_data_add_vertex (mesh, 0.0f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (mesh, 4.0f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (mesh, 4.0f, 1.0f, 0.0f);
	lrg_mesh_data_add_vertex (mesh, 0.0f, 1.0f, 0.0f);
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	lrg_mesh_data_set_layer (mesh, "density", 1, density, 4);

	even = lrg_mesh_surface_new (mesh, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_surface_get_area (even), 4.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_surface_get_weight (even), 4.0, 1e-9);
	points = lrg_mesh_surface_sample_points (even, n, 7, &got);
	g_assert_cmpuint (got, ==, n);
	for (i = 0; i < n; i++)
	{
		g_assert_true (points[i].position[0] >= 0.0f && points[i].position[0] <= 4.0f);
		g_assert_true (points[i].position[1] >= 0.0f && points[i].position[1] <= 1.0f);
		assert_near3 (points[i].normal, 0.0f, 0.0f, 1.0f, 1e-6f);
		strips[MIN ((guint) points[i].position[0], 3)]++;
	}
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat_with_epsilon ((gdouble) strips[i] / n, 0.25, 0.01);
	again = lrg_mesh_surface_sample_points (even, n, 7, &got);
	g_assert_cmpmem (points, n * sizeof (LrgMeshPoint), again, n * sizeof (LrgMeshPoint));
	g_clear_pointer (&points, g_free);

	/* linear density: strips hold 1, 3, 5 and 7 sixteenths */
	weighted = lrg_mesh_surface_new (mesh, "density", &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_mesh_surface_get_weight (weighted), 6.0, 1e-9);
	points = lrg_mesh_surface_sample_points (weighted, n, 7, &got);
	memset (strips, 0, sizeof strips);
	for (i = 0; i < n; i++)
		strips[MIN ((guint) points[i].position[0], 3)]++;
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat_with_epsilon ((gdouble) strips[i] / n, (2.0 * i + 1.0) / 16.0, 0.01);

	/* the ends of the range are points too */
	g_assert_true (lrg_mesh_surface_sample (even, 0.0, 0.0, 0.0, &point));
	g_assert_true (lrg_mesh_surface_sample (even, 1.0, 1.0, 1.0, &point));
	g_assert_true (lrg_mesh_surface_sample (weighted, 1.0, 1.0, 1.0, &point));

	/* no density, no points; no layer, no surface */
	lrg_mesh_data_add_layer (mesh, "bald", 1, -1.0f);
	g_clear_object (&weighted);
	weighted = lrg_mesh_surface_new (mesh, "bald", &error);
	g_assert_no_error (error);
	g_assert_false (lrg_mesh_surface_sample (weighted, 0.5, 0.5, 0.5, &point));
	g_assert_null (lrg_mesh_surface_new (mesh, "none", &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
}

/* Distance to a triangle by brute force over a fine grid of points. */
static void
test_closest_point (void)
{
	g_autoptr(LrgMeshData)    sphere = new_sphere (12, 24, 1.0f);
	g_autoptr(LrgMeshSurface) surface = lrg_mesh_surface_new (sphere, NULL, NULL);
	g_autoptr(LrgMeshData)    square = new_square ();
	g_autoptr(LrgMeshSurface) flat = lrg_mesh_surface_new (square, NULL, NULL);
	g_autoptr(GRand)          rand = g_rand_new_with_seed (3);
	/* query, answer: face, edges and corners of the unit square */
	const gfloat              cases[7][6] = {
		{ 0.3f, 0.4f, 2.0f, 0.3f, 0.4f, 0.0f },
		{ 0.7f, 0.2f, -1.0f, 0.7f, 0.2f, 0.0f },
		{ 0.5f, -3.0f, 0.0f, 0.5f, 0.0f, 0.0f },
		{ 4.0f, 0.5f, 1.0f, 1.0f, 0.5f, 0.0f },
		{ -2.0f, -2.0f, 1.0f, 0.0f, 0.0f, 0.0f },
		{ 3.0f, 3.0f, 0.0f, 1.0f, 1.0f, 0.0f },
		{ -1.0f, 5.0f, 0.0f, 0.0f, 1.0f, 0.0f }
	};
	LrgMeshPoint              point;
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_assert_true (lrg_mesh_surface_closest_point (flat, cases[i], G_MAXFLOAT, &point));
		assert_near3 (point.position, cases[i][3], cases[i][4], cases[i][5], 1e-6f);
	}
	g_assert_true (lrg_mesh_surface_closest_point (flat, cases[0], 2.0f, &point));
	g_assert_cmpfloat (point.distance, ==, 2.0f);
	g_assert_false (point.backface);
	g_assert_false (lrg_mesh_surface_closest_point (flat, cases[0], 1.9f, NULL));
	g_assert_true (lrg_mesh_surface_closest_point (flat, cases[1], G_MAXFLOAT, &point));
	g_assert_true (point.backface);

	/* against every triangle on its own */
	for (i = 0; i < 200; i++)
	{
		gfloat  p[3];
		gfloat  best = G_MAXFLOAT;
		guint   t;
		gint    k;

		for (k = 0; k < 3; k++)
			p[k] = (gfloat) g_rand_double_range (rand, -2.0, 2.0);
		for (t = 0; t < lrg_mesh_data_get_n_triangles (sphere); t++)
		{
			g_autoptr(LrgBakeBvh) one = lrg_bake_bvh_new ();
			LrgBakeHit            hit;

			lrg_bake_bvh_build (one, lrg_mesh_data_get_positions (sphere, NULL),
			                    (gsize) lrg_mesh_data_get_n_vertices (sphere) * 3,
			                    lrg_mesh_data_get_indices (sphere, NULL) + t * 3, 3);
			if (lrg_bake_bvh_closest_point (one, p, G_MAXFLOAT, &hit))
				best = MIN (best, hit.t);
		}
		g_assert_true (lrg_mesh_surface_closest_point (surface, p, G_MAXFLOAT, &point));
		g_assert_cmpfloat_with_epsilon (point.distance, best, 1e-6);
		g_assert_cmpfloat_with_epsilon (point.distance,
		                                sqrtf ((p[0] - point.position[0]) * (p[0] - point.position[0]) +
		                                       (p[1] - point.position[1]) * (p[1] - point.position[1]) +
		                                       (p[2] - point.position[2]) * (p[2] - point.position[2])), 1e-5);
	}
}

static void
test_ray_cast (void)
{
	g_autoptr(LrgMeshData)    sphere = new_sphere (32, 64, 1.0f);
	g_autoptr(LrgMeshSurface) surface = lrg_mesh_surface_new (sphere, NULL, NULL);
	const gfloat              origin[3] = { 0.1f, 0.2f, 5.0f };
	const gfloat              center[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              forward[3] = { 0.0f, 0.0f, -2.0f };
	LrgMeshPoint              point;
	LrgMeshPoint              same;

	g_assert_true (lrg_mesh_surface_ray_cast (surface, origin, forward, G_MAXFLOAT, &point));
	assert_near3 (point.position, 0.1f, 0.2f, 0.975f, 5e-3f);
	assert_near3 (point.normal, 0.1f, 0.2f, 0.975f, 5e-3f);
	g_assert_cmpfloat_with_epsilon (point.distance, (5.0f - point.position[2]) / 2.0f, 1e-4);
	g_assert_false (point.backface);
	lrg_mesh_surface_get_point (surface, point.triangle, point.u, point.v, &same);
	assert_near3 (same.position, point.position[0], point.position[1], point.position[2], 0.0f);

	g_assert_false (lrg_mesh_surface_ray_cast (surface, origin, forward, 1.5f, &point));
	g_assert_true (lrg_mesh_surface_ray_cast (surface, center, forward, G_MAXFLOAT, &point));
	g_assert_true (point.backface);

	/* a snapshot: editing the mesh later does not matter */
	lrg_mesh_data_clear (sphere);
	g_assert_true (lrg_mesh_surface_ray_cast (surface, origin, forward, G_MAXFLOAT, &point));
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (lrg_mesh_surface_get_mesh (surface)), ==, 33 * 65);
	g_assert_cmpuint (lrg_bake_bvh_get_n_triangles (lrg_mesh_surface_get_bvh (surface)), ==, 62 * 64);
}

/* ==========================================================================
 * Showing it
 * ========================================================================== */

static void
test_component (void)
{
	g_autoptr(LrgMeshData)              cube = new_cube ();
	g_autoptr(LrgMeshRendererComponent) component = NULL;
	g_autoptr(LrgMaterial)              material = lrg_material_new ();
	LrgBoundingBox3D                    box;

	component = lrg_mesh_renderer_component_new_mesh_data (cube);
	/* known without a window */
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (component, &box));
	g_assert_cmpfloat (box.min.y, ==, -1.0f);
	g_assert_cmpfloat (box.max.x, ==, 1.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (lrg_mesh_renderer_component_get_mesh_data (component)),
	                  ==, 12);
	g_assert_null (lrg_mesh_renderer_component_get_model (component));

	/* an asset does not displace it; NULL goes back to the primitive */
	lrg_mesh_renderer_component_set_mesh_asset (component, "x.glb");
	g_assert_nonnull (lrg_mesh_renderer_component_get_mesh_data (component));
	lrg_mesh_renderer_component_set_mesh_asset (component, NULL);
	lrg_mesh_renderer_component_set_mesh_data (component, NULL);
	g_assert_null (lrg_mesh_renderer_component_get_mesh_data (component));
	g_assert_true (lrg_mesh_renderer_component_get_local_bounds (component, &box));
	g_assert_cmpfloat (box.max.x, ==, 0.5f);

	lrg_mesh_renderer_component_set_slot_material (component, 2, material);
	g_assert_true (lrg_mesh_renderer_component_get_slot_material (component, 2) == material);
	g_assert_null (lrg_mesh_renderer_component_get_slot_material (component, 0));
	lrg_mesh_renderer_component_set_slot_material (component, 2, NULL);
	g_assert_null (lrg_mesh_renderer_component_get_slot_material (component, 2));
}

/* Bakers and colliders reach the geometry without a window, instead of
 * mistaking the component for its default cube. */
static void
test_component_consumers (void)
{
	g_autoptr(LrgMeshData)              cube = new_cube ();
	g_autoptr(LrgMeshRendererComponent) component = NULL;
	g_autoptr(LrgColliderComponent3D)   collider = lrg_collider_component3d_new (LRG_COLLIDER3D_MESH);
	g_autoptr(LrgPhysicsShape)          shape = NULL;
	g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new ();
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgLightmapBaker)         baker = lrg_lightmap_baker_new ();
	g_autoptr(LrgNavBake)               nav = lrg_nav_bake_new ();
	g_autoptr(LrgNavPolyMesh)           navmesh = lrg_nav_poly_mesh_new ();
	g_autoptr(GError)                   error = NULL;
	const gfloat                        stretch[16] = { 5, 0, 0, 0, 0, 1, 0, 0, 0, 0, 5, 0, 0, 0, 0, 1 };
	LrgUvMesh                          *baked;
	gfloat                              lo[3];
	gfloat                              hi[3];
	const gfloat                       *positions;
	gsize                               n;
	gsize                               i;

	/* a slab of 10 x 2 x 10 */
	lrg_mesh_data_transform (cube, stretch);
	component = lrg_mesh_renderer_component_new_mesh_data (cube);
	lrg_mesh_renderer_component_set_static_lighting (component, TRUE);
	lrg_entity3d_set_guid (entity, "guid-slab");
	lrg_entity3d_set_static (entity, TRUE);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (collider));
	lrg_world3d_add_entity (world, entity);

	shape = lrg_collider_component3d_build_shape (collider, NULL);
	g_assert_nonnull (shape);
	lrg_physics_shape_get_local_bounds (shape, lo, hi);
	g_assert_cmpfloat_with_epsilon (hi[0], 5.0f, 0.01);
	g_assert_cmpfloat_with_epsilon (hi[1], 1.0f, 0.01);

	g_object_set (lrg_lightmap_baker_get_settings (baker), "samples", 4, "texels-per-unit", 1.0f,
	              "auto-probe-volume", FALSE, NULL);
	g_assert_cmpuint (lrg_lightmap_baker_add_world (baker, world), ==, 1);
	g_assert_true (lrg_lightmap_baker_bake (baker, NULL, &error));
	g_assert_no_error (error);
	baked = lrg_lightmap_baker_get_object_mesh (baker, "guid-slab");
	g_assert_nonnull (baked);
	positions = lrg_uv_mesh_get_positions (baked, &n);
	g_assert_cmpuint (n, ==, 24 * 3);
	for (i = 0; i < n; i += 3)
		g_assert_cmpfloat (fabsf (positions[i]), ==, 5.0f);

	/* navigation: a ball, whose triangle count is not a cube's */
	{
		g_autoptr(LrgWorld3D)               other = lrg_world3d_new ();
		g_autoptr(LrgEntity3D)              holder = lrg_entity3d_new ();
		g_autoptr(LrgMeshData)              ball = new_sphere (8, 16, 1.0f);
		g_autoptr(LrgMeshRendererComponent) renderer = lrg_mesh_renderer_component_new_mesh_data (ball);

		lrg_entity3d_set_static (holder, TRUE);
		lrg_entity3d_add_component (holder, LRG_COMPONENT (renderer));
		lrg_world3d_add_entity (other, holder);
		g_assert_cmpuint (lrg_nav_bake_collect_world (nav, other, navmesh), ==, 7 * 16 * 2);
	}
}

static gboolean
gpu_init (void)
{
	/* never open a window on a developer's session: only on the isolated
	 * display of build-aux/xrun.sh, which has no Wayland one */
	if (g_getenv ("DISPLAY") == NULL || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (GPU_W, GPU_H, "test-mesh-data");
	return IsWindowReady ();
}

static void
test_no_gpu (void)
{
	g_autoptr(LrgMeshData) mesh = new_square ();
	g_autoptr(GError)      error = NULL;

	if (gpu_ready)
	{
		g_test_skip ("there is a window");
		return;
	}
	g_assert_null (lrg_mesh_data_to_model (mesh, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_NO_GPU);
}

static void
test_gpu_model (void)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(LrgMeshData) back = NULL;
	g_autoptr(GrlModel)    model = NULL;
	g_autoptr(GrlModel)    flat = NULL;
	g_autoptr(LrgMeshData) cube = NULL;
	g_autoptr(GError)      error = NULL;
	const Model           *raw;
	gfloat                 lo[3];
	gfloat                 hi[3];
	guint                  slot;
	gint                   i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	mesh = new_big (400);
	model = lrg_mesh_data_to_model (mesh, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_model_get_mesh_count (model), ==, 4);
	g_assert_cmpint (grl_model_get_material_count (model), ==, 2);
	raw = (const Model *) grl_model_get_handle (model);
	for (i = 0; i < 4; i++)
	{
		g_assert_cmpuint (raw->meshes[i].vaoId, !=, 0);
		g_assert_nonnull (raw->meshes[i].colors);
		g_assert_nonnull (raw->meshes[i].boneWeights);
		g_assert_cmpint (raw->meshMaterial[i], ==, i < 2 ? 1 : 0);
	}

	back = lrg_mesh_data_new_from_model (model, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (back), ==, 4);
	lrg_mesh_data_get_submesh (back, 0, NULL, &slot, NULL, NULL);
	g_assert_cmpuint (slot, ==, 1);
	assert_same_corners (mesh, back, 0, 0.0045f);
	/* the chunks join again */
	lrg_mesh_data_weld (back, 0.0f, 0.0f);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (back), ==, 160000);

	/* missing normals: flat unless smooth; a model transform is applied */
	cube = new_cube ();
	flat = lrg_mesh_data_to_model (cube, &error);
	g_assert_no_error (error);
	g_assert_cmpint (((const Model *) grl_model_get_handle (flat))->meshes[0].vertexCount, ==, 24);
	((Model *) grl_model_get_handle (flat))->transform.m13 = 7.0f;
	g_clear_pointer (&back, lrg_mesh_data_free);
	back = lrg_mesh_data_new_from_model (flat, &error);
	g_assert_true (lrg_mesh_data_get_bounds (back, lo, hi));
	g_assert_cmpfloat (lo[1], ==, 6.0f);
}

/* Mean RGB (0 .. 255) of a rectangle. */
static void
mean_color (Image    image,
            gint     x,
            gint     y,
            gint     width,
            gint     height,
            gdouble *out)
{
	gint i;

	out[0] = out[1] = out[2] = 0.0;
	for (i = 0; i < width * height; i++)
	{
		Color c = GetImageColor (image, x + i % width, y + i / width);

		out[0] += (gdouble) c.r / (width * height);
		out[1] += (gdouble) c.g / (width * height);
		out[2] += (gdouble) c.b / (width * height);
	}
}

static void
test_gpu_component (void)
{
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	g_autoptr(LrgMeshData)        mesh = NULL;
	g_autoptr(LrgMeshData)        ball = NULL;
	g_autoptr(LrgMaterial)        blue = NULL;
	g_autoptr(LrgMeshRendererComponent) component = NULL;
	g_autoptr(LrgEntity3D)        entity = NULL;
	RenderTexture2D               target;
	Image                         image;
	gdouble                       left[3];
	gdouble                       right[3];
	gdouble                       top[3];
	gdouble                       bottom[3];
	gdouble                       middle[3];
	const gchar                  *shot = g_getenv ("LRG_TEST_MESH_SHOT");
	const gfloat                  blue_color[4] = { 0.1f, 0.2f, 1.0f, 1.0f };
	const gfloat                  place[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0.8f, 1 };

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	/* the painted sheet, all of it in slots 0 and 1, and a ball in slot 2 */
	mesh = new_big (300);
	ball = new_sphere (24, 48, 0.7f);
	lrg_mesh_data_set_submesh (ball, 0, "ball", 2);
	lrg_mesh_data_append (mesh, ball, place);

	world = lrg_world3d_new ();
	entity = lrg_entity3d_new ();
	component = lrg_mesh_renderer_component_new_mesh_data (mesh);
	blue = lrg_material_new ();
	lrg_material_set_base_color (blue, blue_color[0], blue_color[1], blue_color[2], blue_color[3]);
	lrg_mesh_renderer_component_set_slot_material (component, 2, blue);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (component));
	lrg_world3d_add_entity (world, entity);

	camera = lrg_camera3d_new ();
	lrg_camera3d_set_position_xyz (camera, 0.0f, 0.0f, 6.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	renderer = lrg_world3d_renderer_new ();
	lrg_world3d_renderer_set_flags (renderer, LRG_WORLD3D_RENDER_FLAG_CLEAR);

	target = LoadRenderTexture (GPU_W, GPU_H);
	BeginDrawing ();
	BeginTextureMode (target);
	lrg_world3d_renderer_render (renderer, world, camera, NULL, GPU_W, GPU_H);
	EndTextureMode ();
	EndDrawing ();
	image = LoadImageFromTexture (target.texture);
	ImageFlipVertical (&image);
	if (shot != NULL)
		g_assert_true (ExportImage (image, shot));

	/* x paints red and y green, over folds of light and shade; the ball is
	 * blue in front of the middle */
	mean_color (image, 125, 60, 50, 210, left);
	mean_color (image, 305, 60, 50, 210, right);
	mean_color (image, 125, 50, 230, 50, top);
	mean_color (image, 125, 220, 230, 50, bottom);
	mean_color (image, 225, 145, 30, 30, middle);
	g_test_message ("red %.0f to %.0f, green %.0f to %.0f, ball %.0f,%.0f,%.0f", left[0], right[0],
	                bottom[1], top[1], middle[0], middle[1], middle[2]);
	g_assert_cmpfloat (right[0], >, left[0] * 1.5);
	g_assert_cmpfloat (top[1], >, bottom[1] * 1.5);
	g_assert_cmpfloat (middle[2], >, middle[0] * 3.0);

	UnloadImage (image);
	UnloadRenderTexture (target);
	lrg_world3d_renderer_release (renderer);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();

	g_test_add_func ("/mesh-data/empty", test_empty);
	g_test_add_func ("/mesh-data/attributes", test_attributes);
	g_test_add_func ("/mesh-data/new-from-triangles", test_new_from_triangles);
	g_test_add_func ("/mesh-data/color-space", test_color_space);
	g_test_add_func ("/mesh-data/faces", test_faces);
	g_test_add_func ("/mesh-data/submeshes", test_submeshes);
	g_test_add_func ("/mesh-data/layers", test_layers);
	g_test_add_func ("/mesh-data/copy", test_copy);
	g_test_add_func ("/mesh-data/append", test_append);
	g_test_add_func ("/mesh-data/append-unnamed-slots", test_append_unnamed_slots);
	g_test_add_func ("/mesh-data/bytes/unnamed-slots", test_bytes_unnamed_slots);
	g_test_add_func ("/mesh-data/bytes/budget", test_bytes_budget);
	g_test_add_func ("/mesh-data/bytes/constant-layers", test_bytes_constant_layers);
	g_test_add_func ("/mesh-data/measure", test_measure);
	g_test_add_func ("/mesh-data/normals", test_normals);
	g_test_add_func ("/mesh-data/normals-two-sided", test_normals_two_sided);
	g_test_add_func ("/mesh-data/transform", test_transform);
	g_test_add_func ("/mesh-data/tangents", test_tangents);
	g_test_add_func ("/mesh-data/orient", test_orient);
	g_test_add_func ("/mesh-data/weld", test_weld);
	g_test_add_func ("/mesh-data/not-finite", test_not_finite);
	g_test_add_func ("/mesh-data/chunks", test_chunks);
	g_test_add_func ("/mesh-data/raylib-limits", test_raylib_limits);
	g_test_add_func ("/mesh-data/uv-mesh", test_uv_mesh);
	g_test_add_func ("/mesh-data/interpolate", test_interpolate);
	g_test_add_func ("/mesh-surface/sampling", test_sampling);
	g_test_add_func ("/mesh-surface/closest-point", test_closest_point);
	g_test_add_func ("/mesh-surface/ray-cast", test_ray_cast);
	g_test_add_func ("/mesh-data/component", test_component);
	g_test_add_func ("/mesh-data/component-consumers", test_component_consumers);
	g_test_add_func ("/mesh-data/no-gpu", test_no_gpu);
	g_test_add_func ("/mesh-data/gpu/model", test_gpu_model);
	g_test_add_func ("/mesh-data/gpu/component", test_gpu_component);

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
