/* test-voxel-model.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelModel: parts, frames, hierarchy, bone layers, bounds,
 * flattening, meshing and the .rvoxel format (round trip and every
 * rejection path).
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* make_box:
 * A size^3 volume filled with @id. */
static LrgVoxelVolume *
make_box (guint   sx,
          guint   sy,
          guint   sz,
          guint16 id)
{
	LrgVoxelVolume *v = lrg_voxel_volume_new (sx, sy, sz);

	lrg_voxel_volume_fill (v, id);
	return v;
}

/* make_figure:
 * A three-part figure: torso, head (child of torso), arm (child of torso)
 * with a bone layer, a second frame on the head and a custom palette. */
static LrgVoxelModel *
make_figure (void)
{
	LrgVoxelModel *m = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume) torso = make_box (4, 6, 2, 10);
	g_autoptr(LrgVoxelVolume) head = make_box (4, 4, 4, 20);
	g_autoptr(LrgVoxelVolume) head2 = make_box (4, 4, 4, 21);
	g_autoptr(LrgVoxelVolume) arm = make_box (1, 5, 1, 30);
	gint h;
	gint a;

	lrg_voxel_model_set_name (m, "figure");
	lrg_voxel_model_set_voxel_size (m, 0.125f);
	g_assert_cmpint (lrg_voxel_model_add_part (m, "torso", torso, 0, 4, 0), ==, 0);
	h = lrg_voxel_model_add_part (m, "head", head, 0, 10, -1);
	a = lrg_voxel_model_add_part (m, "arm", arm, 4, 5, 0);
	g_assert_true (lrg_voxel_model_set_part_parent (m, (guint) h, 0));
	g_assert_true (lrg_voxel_model_set_part_parent (m, (guint) a, 0));
	g_assert_cmpint (lrg_voxel_model_add_part_frame (m, (guint) h, head2), ==, 1);
	lrg_voxel_model_set_part_bone (m, (guint) a, "upper_arm.r");
	lrg_voxel_model_set_part_pivot (m, (guint) a, 4.5f, 10.0f, 0.5f);
	g_assert_true (lrg_voxel_model_set_voxel_bone (m, (guint) a, 0, 0, 0, 3));
	lrg_voxel_palette_set_color (lrg_voxel_model_get_palette (m), 10, 1, 2, 3, 255);
	lrg_voxel_palette_set_material (lrg_voxel_model_get_palette (m), 30, LRG_VOXEL_MATERIAL_METAL, 0.25f, 0.75f, 0.0f);
	lrg_voxel_palette_set_material (lrg_voxel_model_get_palette (m), 21, LRG_VOXEL_MATERIAL_EMIT, 1.0f, 0.0f, 0.5f);
	return m;
}

/* ==========================================================================
 * Parts
 * ========================================================================== */

static void
test_model_parts (void)
{
	g_autoptr(LrgVoxelModel) m = make_figure ();
	gint   off[3];
	gfloat piv[3];

	g_assert_cmpuint (lrg_voxel_model_get_part_count (m), ==, 3);
	g_assert_cmpint (lrg_voxel_model_find_part (m, "head"), ==, 1);
	g_assert_cmpint (lrg_voxel_model_find_part (m, "tail"), ==, -1);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (m, 2), ==, "arm");
	g_assert_null (lrg_voxel_model_get_part_name (m, 3));
	g_assert_cmpstr (lrg_voxel_model_get_part_bone (m, 2), ==, "upper_arm.r");
	g_assert_null (lrg_voxel_model_get_part_bone (m, 0));

	/* offsets and default pivots (volume centre) */
	g_assert_true (lrg_voxel_model_get_part_offset (m, 1, off));
	g_assert_cmpint (off[0], ==, 0);
	g_assert_cmpint (off[1], ==, 10);
	g_assert_cmpint (off[2], ==, -1);
	g_assert_true (lrg_voxel_model_get_part_pivot (m, 1, piv));
	g_assert_cmpfloat (piv[0], ==, 2.0f);
	g_assert_cmpfloat (piv[1], ==, 12.0f);
	g_assert_cmpfloat (piv[2], ==, 1.0f);
	g_assert_false (lrg_voxel_model_get_part_offset (m, 9, off));

	/* frames: past the last repeats the last */
	g_assert_cmpuint (lrg_voxel_model_get_part_frame_count (m, 1), ==, 2);
	g_assert_cmpuint (lrg_voxel_model_get_part_frame_count (m, 0), ==, 1);
	g_assert_cmpuint (lrg_voxel_model_get_frame_count (m), ==, 2);
	g_assert_cmpuint (lrg_voxel_volume_get (lrg_voxel_model_get_part_volume (m, 1, 1), 0, 0, 0), ==, 21);
	g_assert_cmpuint (lrg_voxel_volume_get (lrg_voxel_model_get_part_volume (m, 1, 7), 0, 0, 0), ==, 21);
	g_assert_cmpuint (lrg_voxel_volume_get (lrg_voxel_model_get_part_volume (m, 0, 7), 0, 0, 0), ==, 10);

	/* hierarchy: cycles and missing parents are refused */
	g_assert_cmpint (lrg_voxel_model_get_part_parent (m, 1), ==, 0);
	g_assert_false (lrg_voxel_model_set_part_parent (m, 0, 1));
	g_assert_false (lrg_voxel_model_set_part_parent (m, 0, 0));
	g_assert_false (lrg_voxel_model_set_part_parent (m, 0, 7));
	g_assert_true (lrg_voxel_model_set_part_parent (m, 0, -1));
}

static void
test_model_remove_part (void)
{
	g_autoptr(LrgVoxelModel) m = make_figure ();

	/* removing the torso makes its children roots and shifts indices */
	g_assert_true (lrg_voxel_model_remove_part (m, 0));
	g_assert_cmpuint (lrg_voxel_model_get_part_count (m), ==, 2);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (m, 0), ==, "head");
	g_assert_cmpint (lrg_voxel_model_get_part_parent (m, 0), ==, -1);
	g_assert_cmpint (lrg_voxel_model_get_part_parent (m, 1), ==, -1);
	g_assert_true (lrg_voxel_model_set_part_parent (m, 1, 0));
	/* removing an earlier part renumbers later parents */
	{
		g_autoptr(LrgVoxelVolume) extra = make_box (1, 1, 1, 5);

		lrg_voxel_model_add_part (m, "extra", extra, 9, 9, 9);
		g_assert_true (lrg_voxel_model_set_part_parent (m, 2, 1));
		g_assert_true (lrg_voxel_model_remove_part (m, 0));
		g_assert_cmpint (lrg_voxel_model_get_part_parent (m, 1), ==, 0);
	}
	g_assert_false (lrg_voxel_model_remove_part (m, 5));
}

static void
test_model_bone_layer (void)
{
	g_autoptr(LrgVoxelModel)  m = make_figure ();
	g_autoptr(LrgVoxelVolume) bigger = make_box (2, 5, 1, 30);
	const guint8 *layer;
	gsize len;
	guint8 bad[3] = { 0, 0, 0 };

	layer = lrg_voxel_model_get_part_bone_layer (m, 2, &len);
	g_assert_nonnull (layer);
	g_assert_cmpuint (len, ==, 5);
	g_assert_cmpuint (layer[0], ==, 3);
	g_assert_cmpuint (layer[1], ==, LRG_VOXEL_MODEL_NO_BONE);
	g_assert_null (lrg_voxel_model_get_part_bone_layer (m, 0, &len));
	g_assert_cmpuint (len, ==, 0);
	g_assert_false (lrg_voxel_model_set_part_bone_layer (m, 2, bad, 3));
	g_assert_false (lrg_voxel_model_set_voxel_bone (m, 2, 0, 9, 0, 1));
	/* a new frame-0 size drops the layer */
	g_assert_true (lrg_voxel_model_set_part_volume (m, 2, 0, bigger));
	g_assert_null (lrg_voxel_model_get_part_bone_layer (m, 2, NULL));
	g_assert_false (lrg_voxel_model_set_part_volume (m, 2, 4, bigger));
}

static void
test_model_bounds_flatten (void)
{
	g_autoptr(LrgVoxelModel)  m = make_figure ();
	g_autoptr(LrgVoxelVolume) flat = NULL;
	g_autoptr(LrgVoxelModel)  empty = lrg_voxel_model_new ();
	gint mn[3];
	gint mx[3];
	gint off[3];

	g_assert_true (lrg_voxel_model_get_bounds (m, 0, mn, mx));
	g_assert_cmpint (mn[0], ==, 0);
	g_assert_cmpint (mn[1], ==, 4);
	g_assert_cmpint (mn[2], ==, -1);
	g_assert_cmpint (mx[0], ==, 5);
	g_assert_cmpint (mx[1], ==, 14);
	g_assert_cmpint (mx[2], ==, 3);
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 48 + 64 + 5);

	flat = lrg_voxel_model_flatten (m, 1, off);
	g_assert_nonnull (flat);
	g_assert_cmpint (off[1], ==, 4);
	g_assert_cmpint (off[2], ==, -1);
	/* the head's frame 1 colour, at its place in the flattened volume */
	g_assert_cmpuint (lrg_voxel_volume_get (flat, 0, 10 - 4, 0), ==, 21);
	g_assert_cmpuint (lrg_voxel_volume_get (flat, 4, 5 - 4, 1), ==, 30);
	g_assert_cmpuint (lrg_voxel_volume_count_non_air (flat), ==, 117);

	g_assert_false (lrg_voxel_model_get_bounds (empty, 0, mn, mx));
	g_assert_null (lrg_voxel_model_flatten (empty, 0, NULL));
}

static void
test_model_mesh (void)
{
	g_autoptr(LrgVoxelModel)    m = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume)   a = make_box (2, 2, 2, 7);
	g_autoptr(LrgVoxelVolume)   b = make_box (2, 2, 2, 7);
	g_autoptr(LrgVoxelMeshData) whole = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) part = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) parts = lrg_voxel_mesh_data_new ();
	gfloat mn[3];
	gfloat mx[3];

	/* two touching cubes: whole-model meshing culls the shared faces */
	lrg_voxel_model_set_voxel_size (m, 0.5f);
	lrg_voxel_model_add_part (m, NULL, a, 0, 0, 0);
	lrg_voxel_model_add_part (m, NULL, b, 2, 0, 0);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (m, 1), ==, "part-1");
	lrg_voxel_model_mesh (m, 0, NULL, whole, NULL);
	/* a 4x2x2 box merges into 6 quads */
	g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (whole), ==, 36);
	g_assert_true (lrg_voxel_mesh_data_get_bounds (whole, mn, mx));
	g_assert_cmpfloat_with_epsilon (mx[0], 2.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon (mx[1], 1.0f, 1e-5);

	/* one part meshes at its offset, scaled */
	g_assert_true (lrg_voxel_model_mesh_part (m, 1, 0, NULL, part, NULL));
	g_assert_true (lrg_voxel_mesh_data_get_bounds (part, mn, mx));
	g_assert_cmpfloat_with_epsilon (mn[0], 1.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon (mx[0], 2.0f, 1e-5);
	g_assert_false (lrg_voxel_model_mesh_part (m, 5, 0, NULL, part, NULL));

	/* both parts separately keep the shared faces */
	lrg_voxel_model_mesh_part (m, 0, 0, NULL, parts, NULL);
	lrg_voxel_model_mesh_part (m, 1, 0, NULL, parts, NULL);
	g_assert_cmpuint (lrg_voxel_mesh_data_get_index_count (parts), ==, 72);
}

static void
test_model_registry_cache (void)
{
	g_autoptr(LrgVoxelModel) m = lrg_voxel_model_new ();
	LrgVoxelBlockRegistry *r1;
	LrgVoxelBlockRegistry *r2;
	guint8 c[4];

	r1 = lrg_voxel_model_get_registry (m);
	g_assert_true (lrg_voxel_model_get_registry (m) == r1);
	/* editing the palette in place rebuilds the registry */
	lrg_voxel_palette_set_color (lrg_voxel_model_get_palette (m), 5, 9, 8, 7, 255);
	r2 = lrg_voxel_model_get_registry (m);
	lrg_voxel_block_registry_get_color (r2, 5, c);
	g_assert_cmpuint (c[0], ==, 9);
	g_assert_cmpuint (c[2], ==, 7);
}

static void
test_model_copy (void)
{
	g_autoptr(LrgVoxelModel) m = make_figure ();
	g_autoptr(LrgVoxelModel) c = lrg_voxel_model_copy (m);

	g_assert_cmpuint (lrg_voxel_model_checksum (m), ==, lrg_voxel_model_checksum (c));
	/* deep: editing the copy leaves the original */
	lrg_voxel_volume_set (lrg_voxel_model_get_part_volume (c, 0, 0), 0, 0, 0, 0);
	g_assert_cmpuint (lrg_voxel_model_checksum (m), !=, lrg_voxel_model_checksum (c));
	g_assert_cmpuint (lrg_voxel_volume_get (lrg_voxel_model_get_part_volume (m, 0, 0), 0, 0, 0), ==, 10);
}

/* ==========================================================================
 * .rvoxel
 * ========================================================================== */

static void
test_rvoxel_round_trip (void)
{
	g_autoptr(LrgVoxelModel) m = make_figure ();
	g_autoptr(LrgVoxelModel) back = NULL;
	g_autoptr(LrgVoxelModel) loaded = NULL;
	g_autoptr(GBytes)        body = NULL;
	g_autoptr(GError)        error = NULL;
	g_autofree gchar        *header = NULL;
	g_autofree gchar        *dir = NULL;
	g_autofree gchar        *path = NULL;
	g_autofree gchar        *side = NULL;

	header = lrg_voxel_model_to_rvoxel_data (m, "figure.rvoxel.bin", &body);
	g_assert_nonnull (strstr (header, "rvoxel: 1"));
	back = lrg_voxel_model_new_from_rvoxel_data (header, -1, body, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_checksum (back), ==, lrg_voxel_model_checksum (m));
	g_assert_cmpstr (lrg_voxel_model_get_name (back), ==, "figure");
	g_assert_cmpfloat (lrg_voxel_model_get_voxel_size (back), ==, 0.125f);

	/* through files: header plus sidecar */
	dir = g_dir_make_tmp ("lrg-rvoxel-XXXXXX", &error);
	g_assert_no_error (error);
	path = g_build_filename (dir, "figure.rvoxel", NULL);
	side = g_build_filename (dir, "figure.rvoxel.bin", NULL);
	g_assert_true (lrg_voxel_model_save_to_file (m, path, &error));
	g_assert_no_error (error);
	g_assert_true (g_file_test (side, G_FILE_TEST_EXISTS));
	loaded = lrg_voxel_model_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_checksum (loaded), ==, lrg_voxel_model_checksum (m));
	g_unlink (path);
	g_unlink (side);
	g_rmdir (dir);
}

/* expect_rvoxel_error:
 * Parses @header with @body and checks the error code. */
static void
expect_rvoxel_error (const gchar *header,
                     GBytes      *body,
                     gint         code)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = lrg_voxel_model_new_from_rvoxel_data (header, -1, body, &error);

	g_assert_null (m);
	g_assert_error (error, LRG_VOXEL_ERROR, code);
}

static void
test_rvoxel_errors (void)
{
	g_autoptr(LrgVoxelModel) m = make_figure ();
	g_autoptr(GBytes)        body = NULL;
	g_autofree gchar        *header = lrg_voxel_model_to_rvoxel_data (m, "x.bin", &body);
	gsize len;
	const guint8 *data = g_bytes_get_data (body, &len);
	gsize cut;

	/* YAML problems */
	expect_rvoxel_error ("rvoxel: 2\nparts: []\n", body, LRG_VOXEL_ERROR_VERSION);
	expect_rvoxel_error ("parts: []\n", body, LRG_VOXEL_ERROR_PARSE);
	expect_rvoxel_error ("rvoxel: 1\n", body, LRG_VOXEL_ERROR_PARSE);
	expect_rvoxel_error ("rvoxel: 1\nparts: []\nbogus: 1\n", body, LRG_VOXEL_ERROR_PARSE);
	expect_rvoxel_error ("rvoxel: 1\npalette:\n  - { index: 0 }\nparts: []\n", body, LRG_VOXEL_ERROR_PARSE);
	expect_rvoxel_error ("rvoxel: 1\nvoxel-size: -1\nparts: []\n", body, LRG_VOXEL_ERROR_PARSE);
	expect_rvoxel_error ("rvoxel: [\n", body, LRG_VOXEL_ERROR_PARSE);
	/* the header says 0 parts, the body 3 */
	expect_rvoxel_error ("rvoxel: 1\nparts: []\n", body, LRG_VOXEL_ERROR_CORRUPT);

	/* every truncation of the body fails cleanly */
	for (cut = 0; cut < len; cut += (len > 400) ? 7 : 1)
	{
		g_autoptr(GBytes) part = g_bytes_new (data, cut);

		expect_rvoxel_error (header, part, LRG_VOXEL_ERROR_CORRUPT);
	}
	/* trailing bytes */
	{
		g_autofree guint8 *more = g_malloc (len + 1);
		g_autoptr(GBytes)  extra = NULL;

		memcpy (more, data, len);
		more[len] = 0;
		extra = g_bytes_new (more, len + 1);
		expect_rvoxel_error (header, extra, LRG_VOXEL_ERROR_CORRUPT);
	}
	/* a parent cycle written by hand */
	{
		g_autoptr(LrgVoxelModel) two = lrg_voxel_model_new ();
		g_autoptr(LrgVoxelVolume) v = make_box (1, 1, 1, 1);
		g_autoptr(GBytes) b2 = NULL;
		g_autofree gchar *h2 = NULL;
		gchar *p;

		lrg_voxel_model_add_part (two, "a", v, 0, 0, 0);
		lrg_voxel_model_add_part (two, "b", v, 1, 0, 0);
		lrg_voxel_model_set_part_parent (two, 1, 0);
		h2 = lrg_voxel_model_to_rvoxel_data (two, "x.bin", &b2);
		p = strstr (h2, "parent: -1");
		g_assert_nonnull (p);
		p[8] = ' ';
		p[9] = '1';
		expect_rvoxel_error (h2, b2, LRG_VOXEL_ERROR_PARSE);
	}
}

static void
test_rvoxel_file_errors (void)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-rvoxel-XXXXXX", NULL);
	g_autofree gchar        *path = g_build_filename (dir, "evil.rvoxel", NULL);
	g_autofree gchar        *missing = g_build_filename (dir, "nothing.rvoxel", NULL);
	g_autofree gchar        *other = g_build_filename (dir, "thing.obj", NULL);

	/* the sidecar must sit beside the header */
	g_assert_true (g_file_set_contents (path, "rvoxel: 1\nparts: []\ndata: ../../etc/passwd\n", -1, NULL));
	m = lrg_voxel_model_new_from_file (path, &error);
	g_assert_null (m);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE);
	g_clear_error (&error);

	m = lrg_voxel_model_new_from_file (missing, &error);
	g_assert_null (m);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO);
	g_clear_error (&error);

	m = lrg_voxel_model_new_from_file (other, &error);
	g_assert_null (m);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED);
	g_clear_error (&error);
	{
		g_autoptr(LrgVoxelModel) f = make_figure ();

		g_assert_false (lrg_voxel_model_save_to_file (f, other, &error));
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED);
	}
	g_unlink (path);
	g_rmdir (dir);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/model/parts", test_model_parts);
	g_test_add_func ("/voxel/model/remove-part", test_model_remove_part);
	g_test_add_func ("/voxel/model/bone-layer", test_model_bone_layer);
	g_test_add_func ("/voxel/model/bounds-flatten", test_model_bounds_flatten);
	g_test_add_func ("/voxel/model/mesh", test_model_mesh);
	g_test_add_func ("/voxel/model/registry-cache", test_model_registry_cache);
	g_test_add_func ("/voxel/model/copy", test_model_copy);
	g_test_add_func ("/voxel/model/rvoxel-round-trip", test_rvoxel_round_trip);
	g_test_add_func ("/voxel/model/rvoxel-errors", test_rvoxel_errors);
	g_test_add_func ("/voxel/model/rvoxel-file-errors", test_rvoxel_file_errors);

	return g_test_run ();
}
