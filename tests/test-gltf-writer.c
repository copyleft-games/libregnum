/* test-gltf-writer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgGltfWriter, the glTF short cuts and the OBJ writer.
 *
 * Files are read back with the engine's own readers: LrgGltfGeometry
 * (geometry, colours, materials, images, posing), LrgGltfAnimation
 * (skeleton, weights, clips, morph targets; it validates through cgltf)
 * and, with a window, raylib's model loader (GLB and OBJ).
 */

#include "test-mesh-shapes.h"
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <raylib.h>

static gboolean gpu_ready = FALSE;
static gchar   *work_dir = NULL;

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static gchar *
work_path (const gchar *name)
{
	return g_build_filename (work_dir, name, NULL);
}

/* The JSON of a GLB. */
static JsonNode *
glb_json (GBytes *glb)
{
	gsize          size = 0;
	const guint8  *data = g_bytes_get_data (glb, &size);
	guint32        header[5];
	g_autoptr(GError) error = NULL;
	JsonNode      *node;
	g_autoptr(JsonParser) parser = json_parser_new ();

	g_assert_cmpuint (size, >, 20);
	memcpy (header, data, sizeof header);
	g_assert_cmpuint (GUINT32_FROM_LE (header[0]), ==, 0x46546C67u);
	g_assert_cmpuint (GUINT32_FROM_LE (header[1]), ==, 2);
	g_assert_cmpuint (GUINT32_FROM_LE (header[2]), ==, size);
	g_assert_cmpuint (GUINT32_FROM_LE (header[3]) % 4, ==, 0);
	json_parser_load_from_data (parser, (const gchar *) data + 20, GUINT32_FROM_LE (header[3]), &error);
	g_assert_no_error (error);
	node = json_node_copy (json_parser_get_root (parser));
	return node;
}

/* Two joined quads in two submeshes, with every attribute. */
static LrgMeshData *
new_flag (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;

	for (i = 0; i < 6; i++)
	{
		const gfloat uv[2] = { (i % 3) * 0.5f, 1.0f - i / 3 };
		const gfloat uv2[2] = { 0.25f, i * 0.1f };
		const gfloat color[4] = { i * 0.2f, 0.5f, 1.0f - i * 0.2f, i == 5 ? 0.25f : 1.0f };

		lrg_mesh_data_add_vertex (mesh, (gfloat) (i % 3), (gfloat) (i / 3), 0.25f);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, i, uv);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV2, i, uv2);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, i, color);
	}
	lrg_mesh_data_begin_submesh (mesh, "left part", 0);
	lrg_mesh_data_add_quad (mesh, 0, 1, 4, 3);
	lrg_mesh_data_begin_submesh (mesh, "right", 1);
	lrg_mesh_data_add_quad (mesh, 1, 2, 5, 4);
	lrg_mesh_data_set_material_slot_name (mesh, 0, "cloth");
	lrg_mesh_data_set_material_slot_name (mesh, 1, "gold");
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	g_assert_true (lrg_mesh_data_compute_tangents (mesh, NULL));
	return mesh;
}

/* Positions of every triangle corner, to compare meshes whose vertices are
 * numbered differently. */
static void
assert_same_corners (const LrgMeshData *a,
                     const LrgMeshData *b,
                     LrgMeshAttribute   attribute,
                     guint              components,
                     gfloat             tolerance)
{
	guint t;
	guint k;
	guint c;

	g_assert_cmpuint (lrg_mesh_data_get_n_triangles (a), ==, lrg_mesh_data_get_n_triangles (b));
	for (t = 0; t < lrg_mesh_data_get_n_triangles (a); t++)
		for (k = 0; k < 3; k++)
		{
			gfloat va[4];
			gfloat vb[4];

			g_assert_true (lrg_mesh_data_interpolate (a, attribute, t, k == 1, k == 2, va));
			g_assert_true (lrg_mesh_data_interpolate (b, attribute, t, k == 1, k == 2, vb));
			for (c = 0; c < components; c++)
				g_assert_cmpfloat (fabsf (va[c] - vb[c]), <=, tolerance);
		}
}

static GrlImage *
new_checker (guint8 r,
             guint8 g,
             guint8 b)
{
	GrlColor one = { r, g, b, 255 };
	GrlColor two = { 20, 20, 20, 255 };

	return grl_image_new_checked (16, 16, 4, 4, &one, &two);
}

/* ==========================================================================
 * Geometry
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgGltfWriter) writer = lrg_gltf_writer_new ();
	guint                    max_vertices;
	gboolean                 layers;
	gboolean                 nearest;

	g_assert_cmpuint (lrg_gltf_writer_get_max_vertices (writer), ==, 65535);
	g_assert_false (lrg_gltf_writer_get_export_layers (writer));
	g_assert_false (lrg_gltf_writer_get_nearest_filter (writer));
	lrg_gltf_writer_set_max_vertices (writer, 0);
	lrg_gltf_writer_set_export_layers (writer, TRUE);
	lrg_gltf_writer_set_nearest_filter (writer, TRUE);
	g_object_get (writer, "max-vertices", &max_vertices, "export-layers", &layers, "nearest-filter", &nearest,
	              NULL);
	g_assert_cmpuint (max_vertices, ==, 0);
	g_assert_true (layers);
	g_assert_true (nearest);
}

static void
test_geometry (void)
{
	g_autoptr(LrgGltfWriter)   writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)     mesh = new_flag ();
	g_autoptr(LrgMeshData)     back = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GBytes)          glb = NULL;
	g_autoptr(JsonNode)        json = NULL;
	g_autoptr(GError)          error = NULL;
	JsonObject                *attributes;
	const gfloat               wetness[6] = { 0.0f, 0.1f, 0.2f, 0.3f, 0.4f, 0.5f };
	const gchar               *name;
	guint                      slot;

	lrg_mesh_data_set_layer (mesh, "wet-ness", 1, wetness, 6);
	lrg_gltf_writer_set_export_layers (writer, TRUE);
	g_assert_cmpuint (lrg_gltf_writer_add_mesh (writer, "flag", mesh, NULL), ==, 0);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);

	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_geometry_get_primitive_count (geometry), ==, 2);
	g_assert_cmpuint (lrg_gltf_geometry_get_skipped_count (geometry), ==, 0);
	g_assert_cmpstr (lrg_gltf_geometry_get_primitive_node_name (geometry, 0), ==, "flag");
	g_assert_cmpstr (lrg_gltf_geometry_get_material_name (geometry, 0), ==, "cloth");
	g_assert_cmpstr (lrg_gltf_geometry_get_material_name (geometry, 1), ==, "gold");

	back = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
	g_assert_no_error (error);
	assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_POSITION, 3, 0.0f);
	assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_NORMAL, 3, 1e-6f);
	assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_UV, 2, 0.0f);
	/* the reader rounds to bytes; linear stays linear */
	assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_COLOR, 4, 0.0025f);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (back), ==, 2);
	lrg_mesh_data_get_submesh (back, 1, &name, &slot, NULL, NULL);
	g_assert_cmpuint (slot, ==, 1);
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (back, 1), ==, "gold");

	/* what that reader does not know */
	json = glb_json (glb);
	attributes = json_object_get_object_member (
		json_array_get_object_element (
			json_object_get_array_member (
				json_array_get_object_element (
					json_object_get_array_member (json_node_get_object (json), "meshes"), 0), "primitives"), 0),
		"attributes");
	g_assert_true (json_object_has_member (attributes, "TANGENT"));
	g_assert_true (json_object_has_member (attributes, "TEXCOORD_1"));
	g_assert_true (json_object_has_member (attributes, "_WET_NESS"));
	g_assert_false (json_object_has_member (attributes, "JOINTS_0"));
}

/* A mesh of more than 65535 vertices, in chunks and in one piece. */
static void
test_large (void)
{
	g_autoptr(LrgMeshData) mesh = shape_sphere (300, 300, 2.0f);
	guint                  pass;

	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), >, 65535);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgGltfWriter)   writer = lrg_gltf_writer_new ();
		g_autoptr(LrgGltfGeometry) geometry = NULL;
		g_autoptr(LrgMeshData)     back = NULL;
		g_autoptr(GBytes)          glb = NULL;
		g_autoptr(GError)          error = NULL;
		guint                      i;

		if (pass == 1)
			lrg_gltf_writer_set_max_vertices (writer, 0);
		lrg_gltf_writer_add_mesh (writer, NULL, mesh, NULL);
		glb = lrg_gltf_writer_to_glb (writer, &error);
		g_assert_no_error (error);
		geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_gltf_geometry_get_primitive_count (geometry), ==, pass == 0 ? 2 : 1);
		for (i = 0; i < lrg_gltf_geometry_get_primitive_count (geometry); i++)
		{
			guint n = 0;

			lrg_gltf_geometry_get_positions (geometry, i, &n);
			if (pass == 0)
				g_assert_cmpuint (n, <=, 65535);
		}
		back = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
		g_assert_no_error (error);
		assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_POSITION, 3, 0.0f);
	}
}

static void
test_placement (void)
{
	g_autoptr(LrgGltfWriter)   writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)     mesh = new_flag ();
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GBytes)          glb = NULL;
	g_autoptr(GError)          error = NULL;
	const gfloat               location[3] = { 1.0f, 2.0f, 3.0f };
	const gfloat               rotation[3] = { 0.3f, 0.5f, -0.2f };
	const gfloat               scale[3] = { 2.0f, 1.0f, 0.5f };
	const gfloat               shear[16] = { 1, 0, 0, 0, 0.5f, 1, 0, 0, 0, 0, 1, 0, 4, 0, 0, 1 };
	gfloat                     matrix[16];
	guint                      which;

	lrg_math3d_compose (location, rotation, scale, matrix);
	lrg_gltf_writer_add_mesh (writer, "flag", mesh, matrix);
	lrg_gltf_writer_add_instance (writer, 0, "leaning", shear);
	lrg_gltf_writer_add_instance (writer, 0, NULL, NULL);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_geometry_get_primitive_count (geometry), ==, 6);
	g_assert_cmpstr (lrg_gltf_geometry_get_primitive_node_name (geometry, 2), ==, "leaning");
	g_assert_cmpstr (lrg_gltf_geometry_get_primitive_node_name (geometry, 4), ==, "flag_2");
	for (which = 0; which < 2; which++)
	{
		const gfloat *p = lrg_gltf_geometry_get_positions (geometry, which * 2, NULL);
		const gfloat *q = lrg_mesh_data_get_positions (mesh, NULL);
		gfloat        expected[3];
		guint         c;

		/* the third vertex of the first quad is vertex 4 of the mesh */
		lrg_math3d_transform_point (which == 0 ? matrix : shear, q + 4 * 3, expected);
		for (c = 0; c < 3; c++)
			g_assert_cmpfloat (fabsf (p[2 * 3 + c] - expected[c]), <, 1e-4f);
	}
}

/* ==========================================================================
 * Materials
 * ========================================================================== */

static void
test_materials (void)
{
	g_autoptr(LrgGltfWriter)   writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)     mesh = new_flag ();
	g_autoptr(LrgMaterial)     cloth = lrg_material_new ();
	g_autoptr(LrgMaterial)     gold = lrg_material_new ();
	g_autoptr(GrlImage)        albedo = new_checker (200, 30, 30);
	g_autoptr(GrlImage)        orm = new_checker (255, 128, 0);
	g_autoptr(GrlImage)        gloss = new_checker (255, 0, 0);
	g_autoptr(GrlImage)        decoded = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GBytes)          glb = NULL;
	g_autoptr(JsonNode)        json = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *normal_path = work_path ("bumps.png");
	g_autofree gchar          *file = NULL;
	JsonObject                *root;
	JsonObject                *object;
	gsize                      file_size = 0;
	gfloat                     rgba[4];
	gfloat                     cutoff = 0.0f;
	gfloat                     metallic = -1.0f;
	gfloat                     roughness = -1.0f;
	gfloat                     value = 0.0f;
	gint                       image;
	guint                      i;

	{
		g_autoptr(GrlImage) bumps = new_checker (128, 128, 255);

		g_assert_true (grl_image_export (bumps, normal_path));
	}
	lrg_material_set_name (cloth, "red cloth");
	lrg_material_set_base_color (cloth, 0.5f, 0.25f, 1.0f, 0.75f);
	lrg_material_set_metallic (cloth, 0.25f);
	lrg_material_set_roughness (cloth, 0.8f);
	lrg_material_set_occlusion_strength (cloth, 0.6f);
	lrg_material_set_normal_scale (cloth, 1.5f);
	lrg_material_set_texture_ref (cloth, LRG_MATERIAL_SLOT_NORMAL, normal_path);
	lrg_material_set_blend_mode (cloth, LRG_MATERIAL_BLEND_CUTOUT);
	lrg_material_set_alpha_cutoff (cloth, 0.3f);
	lrg_material_set_double_sided (cloth, TRUE);
	lrg_gltf_writer_set_material_image (writer, cloth, LRG_MATERIAL_SLOT_ALBEDO, albedo);
	lrg_gltf_writer_set_material_image (writer, cloth, LRG_MATERIAL_SLOT_ORM, orm);

	lrg_material_set_name (gold, "gold");
	lrg_material_set_shading_model (gold, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_blend_mode (gold, LRG_MATERIAL_BLEND_ADDITIVE);
	lrg_material_set_emission_color (gold, 1.0f, 0.5f, 0.0f);
	lrg_material_set_emission_strength (gold, 2.0f);
	/* the same picture as the other material: stored once */
	lrg_gltf_writer_set_material_image (writer, gold, LRG_MATERIAL_SLOT_ALBEDO, albedo);
	lrg_gltf_writer_set_material_image (writer, gold, LRG_MATERIAL_SLOT_METALLIC_GLOSS, gloss);

	lrg_gltf_writer_add_mesh (writer, "flag", mesh, NULL);
	lrg_gltf_writer_set_material (writer, 0, 0, cloth);
	lrg_gltf_writer_set_material (writer, 0, 1, gold);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);

	g_assert_cmpuint (lrg_gltf_geometry_get_material_count (geometry), ==, 2);
	g_assert_cmpstr (lrg_gltf_geometry_get_material_name (geometry, 0), ==, "red cloth");
	g_assert_true (lrg_gltf_geometry_get_material_color (geometry, 0, rgba));
	g_assert_cmpfloat (fabsf (rgba[0] - powf (0.5f, 2.2f)), <, 1e-5f);
	g_assert_cmpfloat (fabsf (rgba[1] - powf (0.25f, 2.2f)), <, 1e-5f);
	g_assert_cmpfloat (fabsf (rgba[3] - 0.75f), <, 1e-6f);
	g_assert_cmpint (lrg_gltf_geometry_get_material_alpha_mode (geometry, 0, &cutoff), ==,
	                 LRG_GLTF_ALPHA_MODE_MASK);
	g_assert_cmpfloat (fabsf (cutoff - 0.3f), <, 1e-6f);
	g_assert_true (lrg_gltf_geometry_get_material_double_sided (geometry, 0));
	g_assert_cmpint (lrg_gltf_geometry_get_material_alpha_mode (geometry, 1, NULL), ==,
	                 LRG_GLTF_ALPHA_MODE_BLEND);
	g_assert_cmpint (lrg_gltf_geometry_get_material_image (geometry, 0), ==,
	                 lrg_gltf_geometry_get_material_image (geometry, 1));
	image = lrg_gltf_geometry_get_material_metallic_image (geometry, 0, &metallic, &roughness);
	g_assert_cmpint (image, >=, 0);
	g_assert_cmpfloat (fabsf (metallic - 0.25f), <, 1e-6f);
	g_assert_cmpfloat (fabsf (roughness - 0.8f), <, 1e-6f);
	g_assert_cmpint (lrg_gltf_geometry_get_material_occlusion_image (geometry, 0, &value), ==, image);
	g_assert_cmpfloat (fabsf (value - 0.6f), <, 1e-6f);

	/* four images: albedo, normal, orm, and the converted gloss map */
	g_assert_cmpuint (lrg_gltf_geometry_get_image_count (geometry), ==, 4);
	image = lrg_gltf_geometry_get_material_image (geometry, 0);
	decoded = lrg_gltf_geometry_load_image (geometry, (guint) image, &error);
	g_assert_no_error (error);
	for (i = 0; i < 256; i++)
	{
		g_autoptr(GrlColor) was = grl_image_get_pixel (albedo, i % 16, i / 16);
		g_autoptr(GrlColor) is = grl_image_get_pixel (decoded, i % 16, i / 16);

		g_assert_cmpmem (was, 4, is, 4);
	}

	/* a file goes in untouched */
	image = lrg_gltf_geometry_get_material_normal_image (geometry, 0, &value);
	g_assert_cmpfloat (value, ==, 1.5f);
	{
		g_autoptr(GBytes)  bytes = NULL;
		const gchar       *mime = NULL;

		bytes = lrg_gltf_geometry_get_image_data (geometry, (guint) image, &mime, &error);
		g_assert_no_error (error);
		g_assert_cmpstr (mime, ==, "image/png");
		g_assert_true (g_file_get_contents (normal_path, &file, &file_size, NULL));
		g_assert_cmpmem (file, file_size, g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes));
	}

	/* smoothness in alpha became roughness in green, metal moved to blue */
	image = lrg_gltf_geometry_get_material_metallic_image (geometry, 1, &metallic, &roughness);
	g_assert_cmpfloat (metallic, ==, 1.0f);
	g_assert_cmpfloat (roughness, ==, 1.0f);
	{
		g_autoptr(GrlImage) converted = lrg_gltf_geometry_load_image (geometry, (guint) image, &error);
		g_autoptr(GrlColor) c = NULL;

		g_assert_no_error (error);
		c = grl_image_get_pixel (converted, 0, 0);
		g_assert_cmpuint (c->g, ==, 0);
		g_assert_cmpuint (c->b, ==, 255);
	}

	/* extensions are declared */
	json = glb_json (glb);
	root = json_node_get_object (json);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (root, "extensionsUsed")), ==, 2);
	object = json_array_get_object_element (json_object_get_array_member (root, "materials"), 1);
	g_assert_cmpstr (json_object_get_string_member (json_object_get_object_member (object, "extras"),
	                                                "blendMode"), ==, "additive");
	object = json_object_get_object_member (object, "extensions");
	g_assert_true (json_object_has_member (object, "KHR_materials_unlit"));
	object = json_object_get_object_member (object, "KHR_materials_emissive_strength");
	g_assert_cmpfloat (fabs (json_object_get_double_member (object, "emissiveStrength") - pow (2.0, 2.2)), <,
	                   1e-4);
}

/* .gltf with its files, in a directory with a name that needs escaping. */
static void
test_separate_files (void)
{
	g_autoptr(LrgGltfWriter)   writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)     mesh = new_flag ();
	g_autoptr(LrgMeshData)     back = NULL;
	g_autoptr(LrgMaterial)     cloth = lrg_material_new ();
	g_autoptr(GrlImage)        albedo = new_checker (10, 200, 30);
	g_autoptr(GrlImage)        decoded = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(LrgGltfAnimation) checked = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *path = work_path ("my flag #1.gltf");
	g_autofree gchar          *bin = work_path ("my flag #1.bin");
	g_autofree gchar          *png = work_path ("my flag #1_0.png");

	lrg_gltf_writer_add_mesh (writer, "flag", mesh, NULL);
	lrg_gltf_writer_set_material_image (writer, cloth, LRG_MATERIAL_SLOT_ALBEDO, albedo);
	lrg_gltf_writer_set_material (writer, 0, 0, cloth);
	g_assert_true (lrg_gltf_writer_save (writer, path, &error));
	g_assert_no_error (error);
	g_assert_true (g_file_test (bin, G_FILE_TEST_EXISTS));
	g_assert_true (g_file_test (png, G_FILE_TEST_EXISTS));
	geometry = lrg_gltf_geometry_new_from_file (path, &error);
	g_assert_no_error (error);
	back = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
	g_assert_no_error (error);
	assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_POSITION, 3, 0.0f);
	decoded = lrg_gltf_geometry_load_image (geometry, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (decoded), ==, 16);
	/* cgltf's validator agrees */
	checked = lrg_gltf_animation_new_from_file (path, &error);
	g_assert_no_error (error);

	g_assert_false (lrg_gltf_writer_save (writer, "flag.fbx", &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
}

/* An entity with what it and its children draw: a mesh with slot materials,
 * a built-in shape, a coat of feathers, and things that must stay out. */
static guint
count_files (void)
{
	g_autoptr(GDir) directory = g_dir_open (work_dir, 0, NULL);
	guint           n = 0;

	while (g_dir_read_name (directory) != NULL)
		n++;
	return n;
}

static void
assert_content (const gchar *name,
                const gchar *content)
{
	g_autofree gchar *path = work_path (name);
	g_autofree gchar *data = NULL;

	g_assert_true (g_file_get_contents (path, &data, NULL, NULL));
	g_assert_cmpstr (data, ==, content);
}

static LrgMaterial *
new_textured (const gchar *path)
{
	LrgMaterial *material = lrg_material_new ();

	lrg_material_set_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO, path);
	return material;
}

/* A save replaces what the save before it made, and nothing else. */
static void
test_keeps_other_files (void)
{
	g_autoptr(LrgGltfWriter) writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)   mesh = new_flag ();
	g_autoptr(LrgMaterial)   inside = NULL;
	g_autoptr(LrgMaterial)   made = lrg_material_new ();
	g_autoptr(GrlImage)      source = new_checker (200, 10, 10);
	g_autoptr(GrlImage)      image = new_checker (10, 200, 10);
	g_autoptr(GError)        error = NULL;
	g_autofree gchar        *path = work_path ("keep.gltf");
	g_autofree gchar        *theirs_bin = work_path ("keep.bin");
	g_autofree gchar        *theirs_png = work_path ("keep_1.png");
	g_autofree gchar        *source_path = work_path ("keep_0.png");
	g_autofree gchar        *ours_bin = work_path ("keep_1.bin");
	g_autofree gchar        *before = NULL;
	g_autofree gchar        *after = NULL;
	g_autofree gchar        *json = NULL;
	gsize                    n_before = 0;
	gsize                    n_after = 0;
	guint                    n_files;
	guint                    i;

	/* the source has the very name the writer would choose for image 0 */
	g_assert_true (grl_image_export (source, source_path));
	g_assert_true (g_file_get_contents (source_path, &before, &n_before, NULL));
	g_assert_true (g_file_set_contents (theirs_bin, "their bin", -1, NULL));
	g_assert_true (g_file_set_contents (theirs_png, "their png", -1, NULL));

	inside = new_textured (source_path);
	lrg_gltf_writer_add_mesh (writer, "flag", mesh, NULL);
	lrg_gltf_writer_set_material (writer, 0, 0, inside);
	lrg_gltf_writer_set_material (writer, 0, 1, made);
	lrg_gltf_writer_set_material_image (writer, made, LRG_MATERIAL_SLOT_ALBEDO, image);
	n_files = count_files ();
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgGltfGeometry) geometry = NULL;
		const gfloat               move[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1 };

		/* other content the last time, in the same files */
		if (i == 2)
		{
			lrg_mesh_data_transform (mesh, move);
			lrg_gltf_writer_add_mesh (writer, "more", mesh, NULL);
		}
		g_assert_true (lrg_gltf_writer_save (writer, path, &error));
		g_assert_no_error (error);
		/* the .gltf, a .bin and one image; the source stays where it is */
		g_assert_cmpuint (count_files (), ==, n_files + 3);
		geometry = lrg_gltf_geometry_new_from_file (path, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_gltf_geometry_get_image_count (geometry), ==, 2);
	}
	assert_content ("keep.bin", "their bin");
	assert_content ("keep_1.png", "their png");
	g_assert_true (g_file_get_contents (source_path, &after, &n_after, NULL));
	g_assert_cmpmem (before, n_before, after, n_after);
	g_assert_true (g_file_get_contents (path, &json, NULL, NULL));
	g_assert_nonnull (strstr (json, "\"keep_0.png\""));

	/* a file of ours that somebody changed is theirs now */
	g_assert_true (g_file_set_contents (ours_bin, "edited", -1, NULL));
	g_assert_true (lrg_gltf_writer_save (writer, path, &error));
	g_assert_no_error (error);
	assert_content ("keep_1.bin", "edited");
}

static void
test_entity (void)
{
	g_autoptr(LrgGltfWriter)            writer = lrg_gltf_writer_new ();
	g_autoptr(LrgEntity3D)              root = lrg_entity3d_new_with_name ("bird");
	g_autoptr(LrgEntity3D)              box = lrg_entity3d_new_with_name ("box");
	g_autoptr(LrgEntity3D)              hidden = lrg_entity3d_new_with_name ("hidden");
	g_autoptr(LrgEntity3D)              empty = lrg_entity3d_new_with_name ("empty");
	g_autoptr(LrgMeshData)              flag = new_flag ();
	g_autoptr(LrgMeshData)              back = NULL;
	g_autoptr(LrgMeshRendererComponent) flag_view = lrg_mesh_renderer_component_new_mesh_data (flag);
	g_autoptr(LrgMeshRendererComponent) box_view = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgMeshRendererComponent) hidden_view = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgMaterial)              cloth = lrg_material_new ();
	g_autoptr(LrgMaterial)              gold = lrg_material_new ();
	g_autoptr(LrgGroom)                 groom = lrg_groom_new ("coat");
	g_autoptr(LrgGroomLayer)            layer = lrg_groom_layer_new ("plumes", LRG_GROOM_KIND_FEATHERS);
	g_autoptr(LrgGroomCoat)             coat = NULL;
	g_autoptr(LrgGroomComponent)        plumes = NULL;
	g_autoptr(LrgGltfGeometry)          geometry = NULL;
	g_autoptr(GBytes)                   glb = NULL;
	g_autoptr(GrlImage)                 card = NULL;
	g_autoptr(GError)                   error = NULL;
	gfloat                              min[3];
	gfloat                              max[3];
	guint                               first;
	gfloat                              color[4];
	JsonNode                           *json;
	JsonArray                          *nodes;

	lrg_material_set_name (cloth, "cloth");
	lrg_material_set_name (gold, "gold");
	lrg_mesh_renderer_component_set_material (flag_view, G_OBJECT (cloth));
	lrg_mesh_renderer_component_set_slot_material (flag_view, 1, gold);
	lrg_entity3d_add_component (root, LRG_COMPONENT (flag_view));
	g_object_set (layer, "count", 5u, "length", 0.3f, NULL);
	lrg_groom_add_layer (groom, layer);
	coat = lrg_groom_grow (groom, flag, &error);
	g_assert_no_error (error);
	plumes = lrg_groom_component_new (coat);
	lrg_entity3d_add_component (root, LRG_COMPONENT (plumes));

	/* where the entity itself stands must not matter */
	lrg_entity3d_set_position_xyz (root, 50.0f, 0.0f, 0.0f);
	lrg_entity3d_set_position_xyz (box, 0.0f, 10.0f, 0.0f);
	g_object_set (box_view, "color-r", 1.0f, "color-g", 0.0f, "color-b", 0.0f, NULL);
	lrg_entity3d_add_component (box, LRG_COMPONENT (box_view));
	lrg_entity3d_add_child (root, box);
	lrg_entity3d_add_component (hidden, LRG_COMPONENT (hidden_view));
	lrg_entity3d_set_visible (hidden, FALSE);
	lrg_entity3d_add_child (root, hidden);

	g_assert_cmpuint (lrg_gltf_writer_add_entity (writer, empty, LRG_GROOM_DETAIL_CARD), ==, 0);
	g_assert_cmpuint (lrg_gltf_writer_add_entity (writer, root, LRG_GROOM_DETAIL_CARD), ==, 3);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);

	json = glb_json (glb);
	nodes = json_object_get_array_member (json_node_get_object (json), "nodes");
	g_assert_cmpuint (json_array_get_length (nodes), ==, 3);
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (nodes, 0), "name"), ==, "bird");
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (nodes, 1), "name"), ==, "plumes");
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (nodes, 2), "name"), ==, "box");
	json_node_unref (json);

	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_gltf_geometry_get_material_name (geometry, 0), ==, "cloth");
	g_assert_cmpstr (lrg_gltf_geometry_get_material_name (geometry, 1), ==, "gold");
	g_assert_cmpstr (lrg_gltf_geometry_get_material_name (geometry, 2), ==, "plumes");
	lrg_gltf_geometry_get_material_color (geometry, 3, color);
	g_assert_cmpfloat_with_epsilon (color[0], 1.0f, 0.01f);
	g_assert_cmpfloat_with_epsilon (color[1], 0.0f, 0.01f);
	/* the cards' texture is there without a window, and has holes */
	card = lrg_gltf_geometry_load_image (geometry, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (card), ==, 512);

	back = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
	g_assert_no_error (error);
	first = lrg_mesh_data_get_n_triangles (back);
	g_assert_cmpuint (first, >, lrg_mesh_data_get_n_triangles (flag) + 12);
	g_assert_true (lrg_mesh_data_get_bounds (back, min, max));
	g_assert_cmpfloat (max[0], <, 5.0f);
	g_assert_cmpfloat_with_epsilon (max[1], 10.5f, 0.001f);
}

static void
test_errors (void)
{
	g_autoptr(LrgGltfWriter) writer = lrg_gltf_writer_new ();
	g_autoptr(LrgGltfWriter) second = lrg_gltf_writer_new ();
	g_autoptr(LrgGltfWriter) third = lrg_gltf_writer_new ();
	g_autoptr(LrgGltfWriter) fourth = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)   empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)   mesh = new_flag ();
	g_autoptr(LrgMeshData)   broken = new_flag ();
	g_autoptr(LrgMaterial)   material = lrg_material_new ();
	g_autoptr(GError)        error = NULL;
	const gfloat             bad[2] = { NAN, 0.0f };

	g_assert_null (lrg_gltf_writer_to_glb (writer, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	lrg_gltf_writer_add_mesh (writer, NULL, empty, NULL);
	g_assert_null (lrg_gltf_writer_to_glb (writer, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);

	lrg_mesh_data_set_vertex (broken, LRG_MESH_ATTRIBUTE_UV, 2, bad);
	lrg_gltf_writer_add_mesh (second, NULL, broken, NULL);
	g_assert_null (lrg_gltf_writer_to_glb (second, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	lrg_material_set_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO, "/nowhere/at-all.png");
	lrg_gltf_writer_add_mesh (third, NULL, mesh, NULL);
	lrg_gltf_writer_set_material (third, 0, 1, material);
	g_assert_null (lrg_gltf_writer_to_glb (third, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_clear_error (&error);

	/* a skeleton, but no weights; then weights on a joint too many */
	{
		g_autoptr(LrgSkeleton) skeleton = lrg_skeleton_new ();
		g_autoptr(LrgBone)     bone = lrg_bone_new ("only", 0);
		const guint16          joints[4] = { 1, 0, 0, 0 };
		const gfloat           weights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };

		lrg_skeleton_add_bone (skeleton, bone);
		lrg_gltf_writer_add_mesh (fourth, NULL, mesh, NULL);
		lrg_gltf_writer_add_skeleton (fourth, skeleton);
		lrg_gltf_writer_set_mesh_skeleton (fourth, 0, 0);
		g_assert_null (lrg_gltf_writer_to_glb (fourth, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
		g_clear_error (&error);
		lrg_mesh_data_set_vertex_skin (mesh, 3, joints, weights);
		lrg_gltf_writer_set_mesh_skeleton (fourth, lrg_gltf_writer_add_mesh (fourth, NULL, mesh, NULL), 0);
		lrg_gltf_writer_set_mesh_skeleton (fourth, 0, -1);
		g_assert_null (lrg_gltf_writer_to_glb (fourth, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	}
}

/* ==========================================================================
 * Skeletons, clips, morph targets
 * ========================================================================== */

#define TOWER_BONES (4)

/* A chain of bones straight up; the second is turned in its bind pose. */
static LrgSkeleton *
new_tower_skeleton (void)
{
	LrgSkeleton *skeleton = lrg_skeleton_new ();
	guint        i;

	lrg_skeleton_set_name (skeleton, "tower");
	for (i = 0; i < TOWER_BONES; i++)
	{
		g_autofree gchar  *name = g_strdup_printf ("floor %u", i);
		g_autoptr(LrgBone) bone = lrg_bone_new (name, (gint) i);
		LrgBonePose        pose;

		lrg_bone_pose_set_identity (&pose);
		lrg_bone_pose_set_position (&pose, 0.0f, i == 0 ? 0.0f : 1.0f, 0.0f);
		if (i == 1)
			lrg_bone_pose_set_rotation (&pose, 0.0f, sinf (0.4f), 0.0f, cosf (0.4f));
		lrg_bone_set_bind_pose (bone, &pose);
		lrg_bone_set_local_pose (bone, &pose);
		lrg_bone_set_parent_index (bone, (gint) i - 1);
		lrg_skeleton_add_bone (skeleton, bone);
	}
	return skeleton;
}

/* A square tube around it, blended between floors. */
static LrgMeshData *
new_tower (void)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        ring;
	guint        k;

	for (ring = 0; ring <= 12; ring++)
		for (k = 0; k < 4; k++)
		{
			gfloat  y = ring * TOWER_BONES / 12.0f;
			guint   v = lrg_mesh_data_add_vertex (mesh, k == 0 || k == 3 ? -0.3f : 0.3f, y,
			                                      k < 2 ? 0.3f : -0.3f);
			guint   low = (guint) CLAMP (floorf (y - 0.5f), 0.0f, TOWER_BONES - 1.0f);
			gfloat  t = CLAMP (y - 0.5f - low, 0.0f, 1.0f);
			guint16 joints[4] = { 0, 0, 0, 0 };
			gfloat  weights[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

			joints[0] = (guint16) low;
			joints[1] = (guint16) MIN (low + 1, TOWER_BONES - 1);
			weights[0] = 1.0f - t;
			weights[1] = t;
			lrg_mesh_data_set_vertex_skin (mesh, v, joints, weights);
		}
	for (ring = 0; ring < 12; ring++)
		for (k = 0; k < 4; k++)
			lrg_mesh_data_add_quad (mesh, ring * 4 + k, ring * 4 + (k + 1) % 4,
			                        ring * 4 + 4 + (k + 1) % 4, ring * 4 + 4 + k);
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	return mesh;
}

static void
assert_pose_near (const LrgBonePose *a,
                  const LrgBonePose *b,
                  gfloat             tolerance)
{
	gfloat dot = a->rotation_x * b->rotation_x + a->rotation_y * b->rotation_y +
	             a->rotation_z * b->rotation_z + a->rotation_w * b->rotation_w;

	g_assert_cmpfloat (fabsf (a->position_x - b->position_x), <, tolerance);
	g_assert_cmpfloat (fabsf (a->position_y - b->position_y), <, tolerance);
	g_assert_cmpfloat (fabsf (a->position_z - b->position_z), <, tolerance);
	g_assert_cmpfloat (fabsf (a->scale_x - b->scale_x), <, tolerance);
	g_assert_cmpfloat (fabsf (a->scale_y - b->scale_y), <, tolerance);
	g_assert_cmpfloat (fabsf (a->scale_z - b->scale_z), <, tolerance);
	g_assert_cmpfloat (fabsf (dot), >, 1.0f - tolerance);
}

/* A clip of whole poses with curved movement, longer than its last key. */
static LrgAnimationClip *
new_pose_clip (void)
{
	LrgAnimationClip *clip = lrg_animation_clip_new ("sway");
	guint             track = lrg_animation_clip_add_track (clip, "floor 1");
	guint             i;

	for (i = 0; i < 3; i++)
	{
		LrgAnimationKeyframe *key = lrg_animation_keyframe_new (i * 0.5f);

		lrg_bone_pose_set_position (&key->pose, i * 0.2f, 1.0f, 0.0f);
		lrg_bone_pose_set_rotation (&key->pose, 0.0f, 0.0f, sinf (i * 0.3f), cosf (i * 0.3f));
		key->in_tangent_x = 0.7f;
		key->out_tangent_x = -0.3f;
		key->out_tangent_sy = 0.5f;
		lrg_animation_clip_add_keyframe (clip, track, key);
		lrg_animation_keyframe_free (key);
	}
	lrg_animation_clip_add_track (clip, "nobody");
	lrg_animation_clip_set_duration (clip, 1.75f);
	return clip;
}

/* A clip of channels of every interpolation. */
static LrgAnimationClip *
new_channel_clip (void)
{
	LrgAnimationClip *clip = lrg_animation_clip_new ("twist");
	const gfloat      times[3] = { 0.0f, 0.4f, 1.0f };
	const gfloat      turns[12] = { 0, 0, 0, 1, 0.6f, 0, 0, 0.8f, 0, 0.6f, 0, 0.8f };
	const gfloat      moves[27] = {
		0, 0, 0, 0, 1, 0, 1, 0, 0, 2, 0, 0, 0.5f, 1, 0, 2, 0, 0, 0, 0, 0, 0, 1.5f, 0, 0, 0, 0
	};
	const gfloat      scales[6] = { 1, 1, 1, 2, 2, 2 };
	LrgBonePose       base;
	guint             track;

	track = lrg_animation_clip_add_track (clip, "floor 2");
	lrg_bone_pose_set_identity (&base);
	lrg_bone_pose_set_position (&base, 0.0f, 1.25f, 0.0f);
	lrg_animation_clip_set_track_base_pose (clip, track, &base);
	g_assert_true (lrg_animation_clip_set_track_channel (clip, track, LRG_ANIMATION_CHANNEL_ROTATION,
	                                                     LRG_ANIMATION_INTERPOLATION_LINEAR, 3, times, turns,
	                                                     NULL));
	track = lrg_animation_clip_add_track (clip, "floor 3");
	g_assert_true (lrg_animation_clip_set_track_channel (clip, track, LRG_ANIMATION_CHANNEL_TRANSLATION,
	                                                     LRG_ANIMATION_INTERPOLATION_CUBIC_SPLINE, 3, times,
	                                                     moves, NULL));
	g_assert_true (lrg_animation_clip_set_track_channel (clip, track, LRG_ANIMATION_CHANNEL_SCALE,
	                                                     LRG_ANIMATION_INTERPOLATION_STEP, 2, times, scales,
	                                                     NULL));
	return clip;
}

static void
test_skin_and_clips (void)
{
	g_autoptr(LrgGltfWriter)    writer = lrg_gltf_writer_new ();
	g_autoptr(LrgSkeleton)      skeleton = new_tower_skeleton ();
	g_autoptr(LrgSkeleton)      read = NULL;
	g_autoptr(LrgMeshData)      mesh = new_tower ();
	g_autoptr(LrgAnimationClip) sway = new_pose_clip ();
	g_autoptr(LrgAnimationClip) twist = new_channel_clip ();
	g_autoptr(LrgGltfAnimation) file = NULL;
	g_autoptr(LrgGltfGeometry)  geometry = NULL;
	g_autoptr(LrgSkinnedMesh)   skinned = NULL;
	g_autoptr(LrgGltfInfo)      info = NULL;
	g_autoptr(GBytes)           glb = NULL;
	g_autoptr(GError)           error = NULL;
	const guint8               *bones = NULL;
	const gfloat               *weights;
	guint                       n;
	guint                       i;
	guint                       c;

	lrg_gltf_writer_add_mesh (writer, "tube", mesh, NULL);
	g_assert_cmpuint (lrg_gltf_writer_add_skeleton (writer, skeleton), ==, 0);
	lrg_gltf_writer_set_mesh_skeleton (writer, 0, 0);
	lrg_gltf_writer_add_clip (writer, sway, 0);
	lrg_gltf_writer_add_clip (writer, twist, 0);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_writer_get_n_skipped_tracks (writer), ==, 1);

	file = lrg_gltf_animation_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	info = lrg_gltf_info_new_from_bytes (glb, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_info_get_joint_count (info), ==, TOWER_BONES);

	/* the skeleton: names, parents, bind pose, inverse bind matrices */
	g_assert_cmpuint (lrg_gltf_animation_get_skin_count (file), ==, 1);
	g_assert_cmpstr (lrg_gltf_animation_get_skin_name (file, 0), ==, "tower");
	read = lrg_gltf_animation_create_skeleton (file, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_skeleton_get_bone_count (read), ==, TOWER_BONES);
	lrg_skeleton_compute_inverse_bind_matrices (skeleton);
	for (i = 0; i < TOWER_BONES; i++)
	{
		LrgBone *was = lrg_skeleton_get_bone (skeleton, (gint) i);
		LrgBone *is = lrg_skeleton_get_bone (read, (gint) i);

		g_assert_cmpstr (lrg_bone_get_name (is), ==, lrg_bone_get_name (was));
		g_assert_cmpint (lrg_bone_get_parent_index (is), ==, lrg_bone_get_parent_index (was));
		assert_pose_near (lrg_bone_get_bind_pose (is), lrg_bone_get_bind_pose (was), 1e-5f);
		for (c = 0; c < 16; c++)
			g_assert_cmpfloat (fabsf (lrg_skeleton_get_inverse_bind_matrix (read, (gint) i)[c] -
			                          lrg_skeleton_get_inverse_bind_matrix (skeleton, (gint) i)[c]), <, 1e-5f);
	}

	/* the weights */
	skinned = lrg_gltf_animation_create_skinned_mesh (file, 0, &error);
	g_assert_no_error (error);
	n = lrg_skinned_mesh_get_vertex_count (skinned);
	g_assert_cmpuint (n, ==, lrg_mesh_data_get_n_vertices (mesh));
	weights = lrg_skinned_mesh_get_weights (skinned, &bones);
	for (i = 0; i < n; i++)
	{
		const guint16 *joints = NULL;
		const gfloat  *own;
		guint          v;
		gfloat         full[TOWER_BONES] = { 0.0f };
		gfloat         expected[TOWER_BONES] = { 0.0f };

		/* vertices come in the order the triangles use them */
		for (v = 0; v < n; v++)
			if (memcmp (lrg_mesh_data_get_positions (mesh, NULL) + v * 3,
			            lrg_skinned_mesh_get_bind_positions (skinned) + i * 3, 12) == 0)
				break;
		g_assert_cmpuint (v, <, n);
		joints = lrg_mesh_data_get_joints (mesh, NULL) + v * 4;
		own = lrg_mesh_data_get_weights (mesh, NULL) + v * 4;
		for (c = 0; c < 4; c++)
		{
			full[bones[i * 4 + c]] += weights[i * 4 + c];
			expected[joints[c]] += own[c];
		}
		for (c = 0; c < TOWER_BONES; c++)
			g_assert_cmpfloat (fabsf (full[c] - expected[c]), <, 1e-5f);
	}

	/* the clips, compared where it matters: sampled */
	g_assert_cmpuint (lrg_gltf_animation_get_clip_count (file), ==, 2);
	for (i = 0; i < 2; i++)
	{
		LrgAnimationClip           *was = i == 0 ? sway : twist;
		g_autoptr(LrgAnimationClip) is = lrg_gltf_animation_create_clip (file, i, &error);
		guint                       t;

		g_assert_no_error (error);
		g_assert_cmpstr (lrg_animation_clip_get_name (is), ==, lrg_animation_clip_get_name (was));
		g_assert_cmpfloat (fabsf (lrg_animation_clip_get_duration (is) - lrg_animation_clip_get_duration (was)),
		                   <, 1e-5f);
		for (t = 0; t < lrg_animation_clip_get_track_count (was); t++)
		{
			const gchar *name = lrg_animation_clip_get_track_bone_name (was, t);
			gint         track = lrg_animation_clip_find_track (is, name);
			LrgBonePose  still;
			gboolean     has_base;
			guint        k;

			if (strcmp (name, "nobody") == 0)
			{
				g_assert_cmpint (track, <, 0);
				continue;
			}
			g_assert_cmpint (track, >=, 0);
			has_base = lrg_animation_clip_get_track_base_pose (was, t, &still);
			for (k = 0; k < 40; k++)
			{
				gfloat      time = k / 40.0f * lrg_animation_clip_get_duration (was);
				LrgBonePose a;
				LrgBonePose b;

				lrg_animation_clip_sample_track (was, t, time, &a);
				lrg_animation_clip_sample_track (is, (guint) track, time, &b);
				if (i == 1 && !has_base)
				{
					/* no base pose: the file rests in the bone's */
					a.rotation_x = b.rotation_x;
					a.rotation_y = b.rotation_y;
					a.rotation_z = b.rotation_z;
					a.rotation_w = b.rotation_w;
				}
				assert_pose_near (&a, &b, 2e-3f);
			}
		}
	}

	/* and the picture: the reader's posed vertices are ours */
	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	{
		g_autoptr(LrgMeshData) posed = NULL;
		g_autoptr(LrgMeshData) rest = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
		g_autofree gfloat     *p = g_new (gfloat, n * 3);
		LrgBonePose            pose;
		const gfloat          *ours;

		g_assert_no_error (error);
		lrg_animation_clip_sample_track (sway, 0, 0.8f, &pose);
		lrg_bone_set_local_pose (lrg_skeleton_get_bone (skeleton, 1), &pose);
		posed = lrg_mesh_data_new_posed (mesh, skeleton, &error);
		g_assert_no_error (error);
		lrg_gltf_geometry_pose (geometry, 0, 0.8, FALSE);
		g_assert_true (lrg_gltf_geometry_get_posed (geometry, 0, p, NULL));
		ours = lrg_mesh_data_get_positions (posed, NULL);
		for (i = 0; i < lrg_mesh_data_get_n_triangles (mesh) * 3; i++)
		{
			guint32 a = lrg_mesh_data_get_indices (mesh, NULL)[i];
			guint32 b = lrg_mesh_data_get_indices (rest, NULL)[i];

			for (c = 0; c < 3; c++)
				g_assert_cmpfloat (fabsf (ours[a * 3 + c] - p[b * 3 + c]), <, 2e-3f);
		}
	}
}

static void
test_morph_targets (void)
{
	g_autoptr(LrgGltfWriter)    writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)      mesh = shape_sphere (6, 8, 1.0f);
	g_autoptr(LrgMeshData)      other = new_flag ();
	g_autoptr(LrgMorphTargets)  targets = NULL;
	g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new ("blink");
	g_autoptr(LrgAnimationClip) read = NULL;
	g_autoptr(LrgGltfAnimation) file = NULL;
	g_autoptr(LrgSkinnedMesh)   morphed = NULL;
	g_autoptr(GBytes)           glb = NULL;
	g_autoptr(GError)           error = NULL;
	LrgMorphTargets            *back;
	guint                       n = lrg_mesh_data_get_n_vertices (mesh);
	g_autofree gfloat          *up = g_new0 (gfloat, n * 3);
	g_autofree gfloat          *turn = g_new0 (gfloat, n * 3);
	const gfloat                times[2] = { 0.0f, 1.0f };
	const gfloat                values[4] = { 0.0f, 1.0f, 1.0f, 0.5f };
	const gfloat               *times_out = NULL;
	const gfloat               *values_out = NULL;
	guint                       n_keys = 0;
	gfloat                      sampled[2];
	guint                       i;

	for (i = 0; i < n; i++)
	{
		up[i * 3 + 1] = i * 0.01f;
		turn[i * 3] = 0.1f;
	}
	targets = lrg_morph_targets_new (n);
	lrg_morph_targets_add_target (targets, NULL, "up", up, NULL, 0.25f);
	lrg_morph_targets_add_target (targets, NULL, "side", turn, turn, 0.0f);
	g_assert_cmpint (lrg_animation_clip_add_weights_channel (clip, "ball", 2,
	                                                         LRG_ANIMATION_INTERPOLATION_LINEAR, 2, times,
	                                                         values, &error), ==, 0);
	g_assert_no_error (error);
	g_assert_false (lrg_animation_clip_get_weights_channel_keys (clip, 1, NULL, NULL, NULL, NULL));
	g_assert_true (lrg_animation_clip_get_weights_channel_keys (clip, 0, NULL, &n_keys, &times_out, &values_out));
	g_assert_cmpuint (n_keys, ==, 2);
	g_assert_cmpmem (times_out, 8, times, 8);
	g_assert_cmpmem (values_out, 16, values, 16);

	/* chunks small enough that the targets have to be split as well */
	lrg_gltf_writer_set_max_vertices (writer, 24);
	lrg_gltf_writer_add_mesh (writer, "ball", mesh, NULL);
	lrg_gltf_writer_add_mesh (writer, "flag", other, NULL);
	g_assert_true (lrg_gltf_writer_set_mesh_morph_targets (writer, 0, targets));
	g_assert_false (lrg_gltf_writer_set_mesh_morph_targets (writer, 1, targets));
	lrg_gltf_writer_add_clip (writer, clip, -1);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_writer_get_n_skipped_tracks (writer), ==, 0);

	file = lrg_gltf_animation_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	morphed = lrg_gltf_animation_create_mesh (file, 0, &error);
	g_assert_no_error (error);
	back = lrg_skinned_mesh_get_morph_targets (morphed);
	g_assert_nonnull (back);
	g_assert_cmpuint (lrg_morph_targets_get_target_count (back), ==, 2);
	g_assert_cmpstr (lrg_morph_targets_get_target_name (back, 1), ==, "side");
	g_assert_cmpfloat (lrg_morph_targets_get_default_weight (back, 0), ==, 0.25f);
	for (i = 0; i < lrg_skinned_mesh_get_vertex_count (morphed); i++)
	{
		const gfloat *p = lrg_skinned_mesh_get_bind_positions (morphed) + i * 3;
		gfloat        delta = lrg_morph_targets_get_position_deltas (back, 0)[i * 3 + 1];
		guint         v = (guint) (delta * 100.0f + 0.5f);

		g_assert_cmpuint (v, <, n);
		g_assert_cmpmem (p, 12, lrg_mesh_data_get_positions (mesh, NULL) + v * 3, 12);
	}
	read = lrg_gltf_animation_create_clip (file, 0, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_animation_clip_sample_weights (read, 0, 0.5f, sampled));
	g_assert_cmpfloat (fabsf (sampled[0] - 0.5f), <, 1e-5f);
	g_assert_cmpfloat (fabsf (sampled[1] - 0.75f), <, 1e-5f);
}

/* An automatic rig through a file and back. */
static void
test_rigged (void)
{
	static const ShapeCone cones[] = {
		{ { 0.0f, 0.0f, -0.2f }, { 0.0f, 0.0f, 0.2f }, 0.15f, 0.16f },
		{ { 0.0f, 0.1f, 0.25f }, { 0.0f, 0.35f, 0.3f }, 0.07f, 0.09f }
	};
	g_autoptr(LrgGltfWriter)    writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)      mesh = shape_body (cones, 2, 0.02f, 0.05f);
	g_autoptr(LrgAutoRig)       rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIRD);
	g_autoptr(LrgSkeleton)      skeleton = NULL;
	g_autoptr(LrgSkeleton)      read = NULL;
	g_autoptr(LrgGltfAnimation) file = NULL;
	g_autoptr(GError)           error = NULL;
	g_autofree gchar           *path = work_path ("bird.glb");

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	lrg_gltf_writer_add_mesh (writer, "bird", mesh, NULL);
	lrg_gltf_writer_add_skeleton (writer, skeleton);
	lrg_gltf_writer_set_mesh_skeleton (writer, 0, 0);
	g_assert_true (lrg_gltf_writer_save (writer, path, &error));
	g_assert_no_error (error);
	file = lrg_gltf_animation_new_from_file (path, &error);
	g_assert_no_error (error);
	read = lrg_gltf_animation_create_skeleton (file, 0, &error);
	g_assert_no_error (error);
	g_assert_nonnull (lrg_skeleton_get_bone_by_name (read, "wing_lower.L"));
}

/* ==========================================================================
 * OBJ
 * ========================================================================== */

/* JSON has no NaN: such a file must not be written, whatever holds one. */
static void
test_not_finite (void)
{
	guint kind;

	for (kind = 0; kind < 4; kind++)
	{
		g_autoptr(LrgGltfWriter) writer = lrg_gltf_writer_new ();
		g_autoptr(LrgMeshData)   mesh = kind == 2 ? new_tower () : new_flag ();
		g_autoptr(LrgSkeleton)   skeleton = new_tower_skeleton ();
		g_autoptr(GError)        error = NULL;
		gfloat                   matrix[16];

		lrg_math3d_identity (matrix);
		if (kind == 0)
			matrix[12] = NAN;
		lrg_gltf_writer_add_mesh (writer, "it", mesh, matrix);
		if (kind == 1)
		{
			g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new ("bad");
			const gfloat                times[2] = { 0.0f, 1.0f };
			const gfloat                moves[6] = { 0, 0, 0, 0, INFINITY, 0 };
			guint                       track = lrg_animation_clip_add_track (clip, "it");

			g_assert_true (lrg_animation_clip_set_track_channel (clip, track, LRG_ANIMATION_CHANNEL_TRANSLATION,
			                                                     LRG_ANIMATION_INTERPOLATION_LINEAR, 2, times,
			                                                     moves, NULL));
			lrg_gltf_writer_add_clip (writer, clip, -1);
		}
		if (kind == 2)
		{
			LrgBone     *bone = lrg_skeleton_get_bone (skeleton, 1);
			LrgBonePose  pose = *lrg_bone_get_bind_pose (bone);

			pose.position_y = NAN;
			lrg_bone_set_bind_pose (bone, &pose);
			lrg_gltf_writer_add_skeleton (writer, skeleton);
		}
		if (kind == 3)
		{
			g_autoptr(GBytes) glb = lrg_gltf_writer_to_glb (writer, &error);

			g_assert_no_error (error);
			g_assert_nonnull (glb);
			continue;
		}
		g_assert_null (lrg_gltf_writer_to_glb (writer, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	}
}

/* glTF forbids animating a node that has a matrix. */
static void
test_sheared_not_animated (void)
{
	g_autoptr(LrgGltfWriter)    writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)      mesh = new_flag ();
	g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new ("slide");
	g_autoptr(LrgGltfAnimation) file = NULL;
	g_autoptr(GBytes)           glb = NULL;
	g_autoptr(GError)           error = NULL;
	const gfloat                shear[16] = { 1, 0, 0, 0, 0.5f, 1, 0, 0, 0, 0, 1, 0, 4, 0, 0, 1 };
	const gfloat                times[2] = { 0.0f, 1.0f };
	const gfloat                moves[6] = { 0, 0, 0, 1, 0, 0 };
	const gchar *const          names[2] = { "straight", "leaning" };
	guint                       i;

	lrg_gltf_writer_add_mesh (writer, "straight", mesh, NULL);
	lrg_gltf_writer_add_instance (writer, 0, "leaning", shear);
	for (i = 0; i < 2; i++)
	{
		guint track = lrg_animation_clip_add_track (clip, names[i]);

		g_assert_true (lrg_animation_clip_set_track_channel (clip, track, LRG_ANIMATION_CHANNEL_TRANSLATION,
		                                                     LRG_ANIMATION_INTERPOLATION_LINEAR, 2, times, moves,
		                                                     NULL));
	}
	lrg_gltf_writer_add_clip (writer, clip, -1);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_writer_get_n_skipped_tracks (writer), ==, 1);
	file = lrg_gltf_animation_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
}

static void
assert_corner (const LrgMeshData *mesh,
               guint              vertex,
               gfloat             x,
               gfloat             y,
               gfloat             z)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL) + vertex * 3;

	g_assert_cmpfloat (fabsf (p[0] - x) + fabsf (p[1] - y) + fabsf (p[2] - z), <, 1e-4f);
}

/* glTF demands that a node's matrix is a move, a turn and a scale. */
static void
test_sheared (void)
{
	g_autoptr(LrgGltfWriter)   writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)     mesh = new_flag ();
	g_autoptr(LrgMeshData)     expected = new_flag ();
	g_autoptr(LrgMeshData)     back = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GBytes)          glb = NULL;
	g_autoptr(JsonNode)        json = NULL;
	g_autoptr(GError)          error = NULL;
	const gfloat               shear[16] = { 1, 0, 0, 0, 0.5f, 1, 0, 0, 0, 0, 1, 0, 4, 0, 0, 1 };
	JsonArray                 *nodes;
	guint                      i;

	lrg_gltf_writer_add_mesh (writer, "leaning", mesh, shear);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	json = glb_json (glb);
	nodes = json_object_get_array_member (json_node_get_object (json), "nodes");
	for (i = 0; i < json_array_get_length (nodes); i++)
		g_assert_false (json_object_has_member (json_array_get_object_element (nodes, i), "matrix"));
	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	back = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
	g_assert_no_error (error);
	lrg_mesh_data_transform (expected, shear);
	assert_same_corners (expected, back, LRG_MESH_ATTRIBUTE_POSITION, 3, 1e-5f);
	assert_same_corners (expected, back, LRG_MESH_ATTRIBUTE_NORMAL, 3, 1e-5f);
}

/* An animation may name a node and property once. */
static void
test_repeated_weights (void)
{
	g_autoptr(LrgGltfWriter)    writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)      mesh = new_flag ();
	g_autoptr(LrgMorphTargets)  targets = lrg_morph_targets_new (6);
	g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new ("twice");
	g_autoptr(GBytes)           glb = NULL;
	g_autoptr(JsonNode)         json = NULL;
	g_autoptr(GError)           error = NULL;
	const gfloat                up[18] = { 0.0f, 1.0f };
	const gfloat                times[2] = { 0.0f, 1.0f };
	const gfloat                values[2] = { 0.0f, 1.0f };
	JsonObject                 *animation;
	guint                       i;

	lrg_morph_targets_add_target (targets, NULL, "up", up, NULL, 0.0f);
	for (i = 0; i < 2; i++)
		lrg_animation_clip_add_weights_channel (clip, "flag", 1, LRG_ANIMATION_INTERPOLATION_LINEAR, 2, times,
		                                        values, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_animation_clip_get_weights_channel_count (clip), ==, 2);
	lrg_gltf_writer_add_mesh (writer, "flag", mesh, NULL);
	g_assert_true (lrg_gltf_writer_set_mesh_morph_targets (writer, 0, targets));
	lrg_gltf_writer_add_clip (writer, clip, -1);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	json = glb_json (glb);
	animation = json_array_get_object_element (
		json_object_get_array_member (json_node_get_object (json), "animations"), 0);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (animation, "channels")), ==, 1);
	g_assert_cmpuint (lrg_gltf_writer_get_n_skipped_tracks (writer), ==, 1);
}

/* Names that differ only in what glTF cannot write stay apart. */
static void
test_layer_names (void)
{
	g_autoptr(LrgGltfWriter) writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)   mesh = new_flag ();
	g_autoptr(GBytes)        glb = NULL;
	g_autoptr(JsonNode)      json = NULL;
	g_autoptr(GError)        error = NULL;
	JsonObject              *object;
	JsonArray               *primitives;
	const gchar *const       names[4] = { "wet", "wet_2", "Wet", "WET" };
	guint                    n_custom = 0;
	guint                    i;
	g_autoptr(GList)         members = NULL;
	GList                   *l;

	for (i = 0; i < 4; i++)
		g_assert_true (lrg_mesh_data_add_layer (mesh, names[i], 1, (gfloat) i));
	lrg_gltf_writer_set_export_layers (writer, TRUE);
	lrg_gltf_writer_add_mesh (writer, "flag", mesh, NULL);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	json = glb_json (glb);
	object = json_array_get_object_element (
		json_object_get_array_member (json_node_get_object (json), "meshes"), 0);
	primitives = json_object_get_array_member (object, "primitives");
	object = json_object_get_object_member (json_array_get_object_element (primitives, 0), "attributes");
	members = json_object_get_members (object);
	for (l = members; l != NULL; l = l->next)
		if (((const gchar *) l->data)[0] == '_')
			n_custom++;
	g_assert_cmpuint (n_custom, ==, 4);
}

/* A primitive without a material is not in the first material's slot. */
static void
test_without_material (void)
{
	static const gchar text[] =
		"{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
		"\"nodes\":[{\"mesh\":0}],\"materials\":[{\"name\":\"gold\"}],"
		"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0},"
		"{\"attributes\":{\"POSITION\":0}}]}],"
		"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\","
		"\"min\":[0,0,0],\"max\":[1,1,0]}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
		"\"buffers\":[{\"byteLength\":36,\"uri\":\"%s\"}]}";
	const gfloat               corners[9] = { 0, 0, 0, 1, 0, 0, 0, 1, 0 };
	g_autoptr(LrgMeshData)     mesh = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *path = work_path ("plain.gltf");
	g_autofree gchar          *bin = work_path ("plain.bin");
	g_autofree gchar          *json = g_strdup_printf (text, "plain.bin");
	guint                      slot = 0;

	g_assert_true (g_file_set_contents (bin, (const gchar *) corners, sizeof corners, NULL));
	g_assert_true (g_file_set_contents (path, json, -1, NULL));
	geometry = lrg_gltf_geometry_new_from_file (path, &error);
	g_assert_no_error (error);
	mesh = lrg_mesh_data_new_from_gltf_geometry (geometry, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_mesh_data_get_n_submeshes (mesh), ==, 2);
	g_assert_true (lrg_mesh_data_get_submesh (mesh, 0, NULL, &slot, NULL, NULL));
	g_assert_cmpstr (lrg_mesh_data_get_material_slot_name (mesh, slot), ==, "gold");
	g_assert_true (lrg_mesh_data_get_submesh (mesh, 1, NULL, &slot, NULL, NULL));
	g_assert_cmpuint (slot, ==, 1);
	g_assert_null (lrg_mesh_data_get_material_slot_name (mesh, slot));
}

/* A spline needs two keys in glTF: a single one is written as a step. */
static void
test_single_key (void)
{
	g_autoptr(LrgGltfWriter)    writer = lrg_gltf_writer_new ();
	g_autoptr(LrgMeshData)      mesh = new_flag ();
	g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new ("still");
	g_autoptr(LrgAnimationClip) read = NULL;
	g_autoptr(LrgGltfAnimation) file = NULL;
	g_autoptr(JsonNode)         json = NULL;
	g_autoptr(GBytes)           glb = NULL;
	g_autoptr(GError)           error = NULL;
	const gfloat                time = 0.0f;
	const gfloat                move[9] = { 9, 9, 9, 1, 2, 3, 9, 9, 9 };
	LrgAnimationKeyframe       *key;
	LrgBonePose                 pose;
	JsonObject                 *root;
	JsonArray                  *samplers;
	guint                       i;

	/* a channel for one node, a whole pose for the other */
	lrg_gltf_writer_add_mesh (writer, "channel", mesh, NULL);
	lrg_gltf_writer_add_instance (writer, 0, "pose", NULL);
	lrg_animation_clip_add_track (clip, "channel");
	g_assert_true (lrg_animation_clip_set_track_channel (clip, 0, LRG_ANIMATION_CHANNEL_TRANSLATION,
	                                                     LRG_ANIMATION_INTERPOLATION_CUBIC_SPLINE, 1, &time,
	                                                     move, &error));
	g_assert_no_error (error);
	lrg_bone_pose_set_identity (&pose);
	lrg_bone_pose_set_position (&pose, 4.0f, 5.0f, 6.0f);
	key = lrg_animation_keyframe_new_with_pose (0.0f, &pose);
	lrg_animation_clip_add_track (clip, "pose");
	lrg_animation_clip_add_keyframe (clip, 1, key);
	lrg_animation_keyframe_free (key);
	lrg_gltf_writer_add_clip (writer, clip, -1);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);

	json = glb_json (glb);
	root = json_node_get_object (json);
	samplers = json_object_get_array_member (
		json_array_get_object_element (json_object_get_array_member (root, "animations"), 0), "samplers");
	g_assert_cmpuint (json_array_get_length (samplers), >=, 4);
	for (i = 0; i < json_array_get_length (samplers); i++)
	{
		JsonObject *sampler = json_array_get_object_element (samplers, i);
		JsonObject *output = json_array_get_object_element (
			json_object_get_array_member (root, "accessors"),
			(guint) json_object_get_int_member (sampler, "output"));

		g_assert_cmpstr (json_object_get_string_member (sampler, "interpolation"), !=, "CUBICSPLINE");
		g_assert_cmpint (json_object_get_int_member (output, "count"), ==, 1);
	}

	file = lrg_gltf_animation_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	read = lrg_gltf_animation_create_clip (file, 0, &error);
	g_assert_no_error (error);
	for (i = 0; i < 2; i++)
	{
		lrg_animation_clip_sample_track (read, i, 0.0f, &pose);
		g_assert_cmpfloat (pose.position_x, ==, i == 0 ? 1.0f : 4.0f);
		g_assert_cmpfloat (pose.position_y, ==, i == 0 ? 2.0f : 5.0f);
		g_assert_cmpfloat (pose.position_z, ==, i == 0 ? 3.0f : 6.0f);
		g_assert_cmpfloat (pose.scale_x, ==, 1.0f);
	}
}

/* Slots whose made-up name is one another slot already has. */
static void
test_obj_names (void)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	g_autoptr(GError)      error = NULL;
	g_autoptr(GHashTable)  seen = g_hash_table_new (g_str_hash, g_str_equal);
	g_autofree gchar      *path = work_path ("names.obj");
	g_autofree gchar      *mtl_path = work_path ("names.mtl");
	g_autofree gchar      *mtl = NULL;
	g_auto(GStrv)          lines = NULL;
	const gchar *const     names[4] = { "a_2", "a", "a", "a" };
	guint                  i;

	for (i = 0; i < 4; i++)
	{
		lrg_mesh_data_begin_submesh (mesh, NULL, i);
		lrg_mesh_data_set_material_slot_name (mesh, i, names[i]);
		lrg_mesh_data_add_vertex (mesh, 0.0f, 0.0f, i);
		lrg_mesh_data_add_vertex (mesh, 1.0f, 0.0f, i);
		lrg_mesh_data_add_vertex (mesh, 0.0f, 1.0f, i);
		lrg_mesh_data_add_triangle (mesh, i * 3, i * 3 + 1, i * 3 + 2);
	}
	g_assert_true (lrg_mesh_data_save_obj (mesh, path, NULL, 0, &error));
	g_assert_no_error (error);
	g_assert_true (g_file_get_contents (mtl_path, &mtl, NULL, NULL));
	lines = g_strsplit (mtl, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		if (g_str_has_prefix (lines[i], "newmtl "))
			g_assert_true (g_hash_table_add (seen, lines[i]));
	g_assert_cmpuint (g_hash_table_size (seen), ==, 4);
}

static void
test_obj (void)
{
	g_autoptr(LrgMeshData) mesh = new_flag ();
	g_autoptr(LrgMeshData) empty = lrg_mesh_data_new ();
	g_autoptr(LrgMaterial) cloth = lrg_material_new ();
	g_autoptr(GrlImage)    picture = new_checker (0, 0, 255);
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *path = work_path ("flag.obj");
	g_autofree gchar      *mtl_path = work_path ("flag.mtl");
	g_autofree gchar      *copy_path = work_path ("flag_0_albedo.png");
	g_autofree gchar      *source = work_path ("source picture.png");
	g_autofree gchar      *obj = NULL;
	g_autofree gchar      *mtl = NULL;
	g_auto(GStrv)          lines = NULL;
	LrgMaterial           *materials[2] = { NULL, NULL };
	guint                  n_v = 0;
	guint                  n_vt = 0;
	guint                  n_f = 0;
	guint                  i;

	g_assert_true (grl_image_export (picture, source));
	lrg_material_set_name (cloth, "red cloth");
	lrg_material_set_base_color (cloth, 0.5f, 0.25f, 1.0f, 1.0f);
	lrg_material_set_texture_ref (cloth, LRG_MATERIAL_SLOT_ALBEDO, source);
	materials[0] = cloth;
	g_assert_true (lrg_mesh_data_save_obj (mesh, path, materials, 2, &error));
	g_assert_no_error (error);
	g_assert_true (g_file_get_contents (path, &obj, NULL, NULL));
	g_assert_true (g_file_get_contents (mtl_path, &mtl, NULL, NULL));
	g_assert_true (g_file_test (copy_path, G_FILE_TEST_EXISTS));

	lines = g_strsplit (obj, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		if (g_str_has_prefix (lines[i], "v "))
		{
			g_auto(GStrv) words = g_strsplit (lines[i], " ", -1);
			const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL) + n_v * 3;

			g_assert_cmpuint (g_strv_length (words), ==, 7);
			g_assert_cmpfloat ((gfloat) g_ascii_strtod (words[1], NULL), ==, p[0]);
			g_assert_cmpfloat ((gfloat) g_ascii_strtod (words[2], NULL), ==, p[1]);
			g_assert_cmpfloat ((gfloat) g_ascii_strtod (words[3], NULL), ==, p[2]);
			n_v++;
		}
		else if (g_str_has_prefix (lines[i], "vt "))
		{
			g_auto(GStrv) words = g_strsplit (lines[i], " ", -1);

			g_assert_cmpfloat ((gfloat) g_ascii_strtod (words[2], NULL), ==,
			                   1.0f - lrg_mesh_data_get_uvs (mesh, NULL)[n_vt * 2 + 1]);
			n_vt++;
		}
		else if (g_str_has_prefix (lines[i], "f "))
			n_f++;
	}
	g_assert_cmpuint (n_v, ==, 6);
	g_assert_cmpuint (n_vt, ==, 6);
	g_assert_cmpuint (n_f, ==, 4);
	g_assert_nonnull (strstr (obj, "g left_part\nusemtl red_cloth\nf 1/1/1 2/2/2 5/5/5\n"));
	g_assert_nonnull (strstr (obj, "usemtl gold\n"));
	g_assert_nonnull (strstr (mtl, "newmtl red_cloth\nKa 0 0 0\nKd 0.5 0.25 1\n"));
	g_assert_nonnull (strstr (mtl, "map_Kd flag_0_albedo.png\n"));

	g_assert_false (lrg_mesh_data_save_obj (empty, path, NULL, 0, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
}

/* ==========================================================================
 * raylib's loader
 * ========================================================================== */

static void
write_obj (const gchar *name,
           const gchar *faces)
{
	g_autofree gchar *path = work_path (name);
	g_autofree gchar *text = g_strconcat ("v 0 0 0\nv 1 0 0\nv 0 1 0\nv 1 1 0\nvt 0 0\nvt 1 0\nvt 0 1\n"
	                                      "vn 0 0 1\n", faces, NULL);

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

/* An index left out is no index: not the one of the next corner. */
static void
test_obj_reading (void)
{
	static const gchar *const good[4] = {
		"f 1// 2// 3//\n", "f 1/ 2/ 3/\n", "f 1 2 3 # 4\n", "s 1 # smooth\nf 1//1 2//1 3//1 #4\n"
	};
	g_autofree gchar *path = work_path ("read.obj");
	guint             i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgMeshData) mesh = NULL;
		g_autoptr(GError)      error = NULL;
		const gfloat          *uvs;
		guint                  k;

		write_obj ("read.obj", good[i]);
		mesh = lrg_mesh_data_new_from_obj (path, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (mesh), ==, 1);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (mesh), ==, 3);
		uvs = lrg_mesh_data_get_uvs (mesh, NULL);
		for (k = 0; uvs != NULL && k < 6; k++)
			g_assert_cmpfloat (uvs[k], ==, 0.0f);
		assert_corner (mesh, lrg_mesh_data_get_indices (mesh, NULL)[1], 1.0f, 0.0f, 0.0f);
	}
}

/* The same rule as for glTF. */
static void
test_obj_keeps_other_files (void)
{
	g_autoptr(LrgMeshData) mesh = new_flag ();
	g_autoptr(LrgMaterial) inside = NULL;
	g_autoptr(LrgMaterial) outside = NULL;
	g_autoptr(GrlImage)    source = new_checker (200, 10, 10);
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *path = work_path ("own.obj");
	g_autofree gchar      *theirs = work_path ("own.mtl");
	g_autofree gchar      *source_path = work_path ("own_1_albedo.png");
	g_autofree gchar      *spaced_path = work_path ("own picture.png");
	g_autofree gchar      *mtl_path = work_path ("own_1.mtl");
	g_autofree gchar      *before = NULL;
	g_autofree gchar      *after = NULL;
	g_autofree gchar      *mtl = NULL;
	g_autofree gchar      *obj = NULL;
	LrgMaterial           *materials[2];
	gsize                  n_before = 0;
	gsize                  n_after = 0;
	guint                  n_files;
	guint                  i;

	g_assert_true (grl_image_export (source, source_path));
	g_assert_true (grl_image_export (source, spaced_path));
	g_assert_true (g_file_get_contents (source_path, &before, &n_before, NULL));
	g_assert_true (g_file_set_contents (theirs, "their mtl", -1, NULL));
	materials[0] = inside = new_textured (source_path);
	materials[1] = outside = new_textured (spaced_path);
	n_files = count_files ();
	for (i = 0; i < 3; i++)
	{
		if (i == 2)
			lrg_material_set_roughness (inside, 0.125f);
		g_assert_true (lrg_mesh_data_save_obj (mesh, path, materials, 2, &error));
		g_assert_no_error (error);
		/* the .obj, a .mtl and a copy of the name MTL cannot write */
		g_assert_cmpuint (count_files (), ==, n_files + 3);
	}
	assert_content ("own.mtl", "their mtl");
	g_assert_true (g_file_get_contents (source_path, &after, &n_after, NULL));
	g_assert_cmpmem (before, n_before, after, n_after);
	g_assert_true (g_file_get_contents (path, &obj, NULL, NULL));
	g_assert_nonnull (strstr (obj, "\nmtllib own_1.mtl\n"));
	g_assert_true (g_file_get_contents (mtl_path, &mtl, NULL, NULL));
	g_assert_nonnull (strstr (mtl, "map_Kd own_1_albedo.png\n"));
	g_assert_nonnull (strstr (mtl, "map_Kd own_1_albedo_1.png\n"));
}

static void
test_gpu_loader (void)
{
	g_autoptr(LrgMeshData)  mesh = new_flag ();
	g_autoptr(GError)       error = NULL;
	g_autofree gchar       *glb = work_path ("short.glb");
	g_autofree gchar       *rigged = work_path ("rigged.glb");
	g_autofree gchar       *obj = work_path ("short.obj");
	guint                   pass;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	g_assert_true (lrg_mesh_data_save_gltf (mesh, glb, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_mesh_data_save_obj (mesh, obj, NULL, 0, &error));
	g_assert_no_error (error);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(GrlModel)    model = grl_model_new_from_file (pass == 0 ? glb : obj, NULL);
		g_autoptr(LrgMeshData) back = NULL;

		g_assert_nonnull (model);
		back = lrg_mesh_data_new_from_model (model, &error);
		g_assert_no_error (error);
		assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_POSITION, 3, 1e-5f);
		assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_NORMAL, 3, 1e-5f);
		assert_same_corners (mesh, back, LRG_MESH_ATTRIBUTE_UV, 2, 1e-5f);
	}

	/* skinned and animated */
	{
		g_autoptr(LrgGltfWriter)    writer = lrg_gltf_writer_new ();
		g_autoptr(LrgSkeleton)      skeleton = new_tower_skeleton ();
		g_autoptr(LrgMeshData)      tower = new_tower ();
		g_autoptr(LrgAnimationClip) twist = new_channel_clip ();
		Model                       model;
		ModelAnimation             *animations;
		int                         n_animations = 0;

		lrg_gltf_writer_add_mesh (writer, "tube", tower, NULL);
		lrg_gltf_writer_add_skeleton (writer, skeleton);
		lrg_gltf_writer_set_mesh_skeleton (writer, 0, 0);
		lrg_gltf_writer_add_clip (writer, twist, 0);
		g_assert_true (lrg_gltf_writer_save (writer, rigged, &error));
		g_assert_no_error (error);
		model = LoadModel (rigged);
		g_assert_cmpint (model.meshCount, ==, 1);
		g_assert_nonnull (model.meshes[0].boneWeights);
		animations = LoadModelAnimations (rigged, &n_animations);
		g_assert_cmpint (n_animations, ==, 1);
		g_assert_true (IsModelAnimationValid (model, animations[0]));
		UnloadModelAnimations (animations, n_animations);
		UnloadModel (model);
	}
}

/* A texture that lives only on the GPU is read back. */
static void
test_gpu_texture (void)
{
	g_autoptr(LrgGltfWriter)   writer = NULL;
	g_autoptr(LrgMeshData)     mesh = NULL;
	g_autoptr(LrgMaterial)     material = NULL;
	g_autoptr(GrlImage)        picture = NULL;
	g_autoptr(GrlImage)        back = NULL;
	g_autoptr(GrlTexture)      texture = NULL;
	g_autoptr(GrlColor)        color = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GBytes)          glb = NULL;
	g_autoptr(GError)          error = NULL;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	writer = lrg_gltf_writer_new ();
	mesh = new_flag ();
	material = lrg_material_new ();
	picture = new_checker (9, 99, 199);
	texture = grl_texture_new_from_image (picture);
	lrg_material_set_texture (material, LRG_MATERIAL_SLOT_ALBEDO, texture);
	lrg_gltf_writer_add_mesh (writer, NULL, mesh, NULL);
	lrg_gltf_writer_set_material (writer, 0, 0, material);
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_geometry_get_image_count (geometry), ==, 1);
	back = lrg_gltf_geometry_load_image (geometry, 0, &error);
	g_assert_no_error (error);
	color = grl_image_get_pixel (back, 0, 0);
	g_assert_cmpuint (color->r, ==, 9);
	g_assert_cmpuint (color->b, ==, 199);
}

/* One texture in several materials is one image in the file. */
static void
test_gpu_shared_texture (void)
{
	g_autoptr(LrgGltfWriter)   writer = NULL;
	g_autoptr(LrgMeshData)     mesh = NULL;
	g_autoptr(GrlImage)        picture = NULL;
	g_autoptr(GrlTexture)      texture = NULL;
	g_autoptr(LrgGltfGeometry) geometry = NULL;
	g_autoptr(GBytes)          glb = NULL;
	g_autoptr(GError)          error = NULL;
	guint                      i;

	if (!gpu_ready)
	{
		g_test_skip ("needs the isolated X display (build-aux/xrun.sh)");
		return;
	}
	writer = lrg_gltf_writer_new ();
	mesh = new_flag ();
	picture = new_checker (9, 99, 199);
	texture = grl_texture_new_from_image (picture);
	lrg_gltf_writer_add_mesh (writer, NULL, mesh, NULL);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgMaterial) material = lrg_material_new ();

		lrg_material_set_texture (material, LRG_MATERIAL_SLOT_ALBEDO, texture);
		lrg_material_set_roughness (material, 0.25f * (i + 1));
		lrg_gltf_writer_set_material (writer, 0, i, material);
	}
	glb = lrg_gltf_writer_to_glb (writer, &error);
	g_assert_no_error (error);
	geometry = lrg_gltf_geometry_new_from_bytes (glb, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gltf_geometry_get_image_count (geometry), ==, 1);
}

static gboolean
gpu_init (void)
{
	/* only on the isolated display of build-aux/xrun.sh */
	if (g_getenv ("DISPLAY") == NULL || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (320, 200, "test-gltf-writer");
	return IsWindowReady ();
}

static void
remove_work_dir (void)
{
	g_autoptr(GDir)  directory = g_dir_open (work_dir, 0, NULL);
	const gchar     *name;

	while (directory != NULL && (name = g_dir_read_name (directory)) != NULL)
	{
		g_autofree gchar *path = work_path (name);

		g_unlink (path);
	}
	g_rmdir (work_dir);
	g_free (work_dir);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	gpu_ready = gpu_init ();
	work_dir = g_dir_make_tmp ("lrg-gltf-writer-XXXXXX", NULL);
	g_assert_nonnull (work_dir);

	g_test_add_func ("/gltf-writer/settings", test_settings);
	g_test_add_func ("/gltf-writer/geometry", test_geometry);
	g_test_add_func ("/gltf-writer/large", test_large);
	g_test_add_func ("/gltf-writer/placement", test_placement);
	g_test_add_func ("/gltf-writer/materials", test_materials);
	g_test_add_func ("/gltf-writer/separate-files", test_separate_files);
	g_test_add_func ("/gltf-writer/keeps-other-files", test_keeps_other_files);
	g_test_add_func ("/gltf-writer/entity", test_entity);
	g_test_add_func ("/gltf-writer/errors", test_errors);
	g_test_add_func ("/gltf-writer/skin-and-clips", test_skin_and_clips);
	g_test_add_func ("/gltf-writer/morph-targets", test_morph_targets);
	g_test_add_func ("/gltf-writer/rigged", test_rigged);
	g_test_add_func ("/gltf-writer/not-finite", test_not_finite);
	g_test_add_func ("/gltf-writer/sheared-not-animated", test_sheared_not_animated);
	g_test_add_func ("/gltf-writer/sheared", test_sheared);
	g_test_add_func ("/gltf-writer/repeated-weights", test_repeated_weights);
	g_test_add_func ("/gltf-writer/layer-names", test_layer_names);
	g_test_add_func ("/gltf-writer/without-material", test_without_material);
	g_test_add_func ("/gltf-writer/single-key", test_single_key);
	g_test_add_func ("/obj-writer/save", test_obj);
	g_test_add_func ("/obj-writer/names", test_obj_names);
	g_test_add_func ("/obj-writer/reading", test_obj_reading);
	g_test_add_func ("/obj-writer/keeps-other-files", test_obj_keeps_other_files);
	g_test_add_func ("/gltf-writer/gpu/loader", test_gpu_loader);
	g_test_add_func ("/gltf-writer/gpu/texture", test_gpu_texture);
	g_test_add_func ("/gltf-writer/gpu/shared-texture", test_gpu_shared_texture);

	result = g_test_run ();
	remove_work_dir ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
