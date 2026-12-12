/* test-voxel-formats.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * MagicaVoxel .vox and Qubicle .qb: round trips through the writers,
 * hand-built files that exercise what the writers never produce (no
 * scene graph, rotations, hidden nodes, left-handed and BGRA .qb,
 * uncompressed data, visibility masks, many colours), and truncation
 * and corruption fuzzing that must fail cleanly.
 */

#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

/* ==========================================================================
 * Byte builders
 * ========================================================================== */

static void
put32 (GByteArray *b,
       guint32     v)
{
	guint8 x[4];

	x[0] = (guint8) (v & 0xff);
	x[1] = (guint8) ((v >> 8) & 0xff);
	x[2] = (guint8) ((v >> 16) & 0xff);
	x[3] = (guint8) (v >> 24);
	g_byte_array_append (b, x, 4);
}

static void
put_str (GByteArray  *b,
         const gchar *s)
{
	put32 (b, (guint32) strlen (s));
	g_byte_array_append (b, (const guint8 *) s, (guint) strlen (s));
}

/* chunk:
 * Appends a chunk without children. */
static void
chunk (GByteArray  *b,
       const gchar *id,
       GByteArray  *content)
{
	g_byte_array_append (b, (const guint8 *) id, 4);
	put32 (b, content->len);
	put32 (b, 0);
	g_byte_array_append (b, content->data, content->len);
}

/* vox_file:
 * Wraps @children in "VOX " 150 + MAIN. */
static GBytes *
vox_file (GByteArray *children)
{
	GByteArray *b = g_byte_array_new ();

	g_byte_array_append (b, (const guint8 *) "VOX ", 4);
	put32 (b, 150);
	g_byte_array_append (b, (const guint8 *) "MAIN", 4);
	put32 (b, 0);
	put32 (b, children->len);
	g_byte_array_append (b, children->data, children->len);
	return g_byte_array_free_to_bytes (b);
}

/* add_model:
 * SIZE + XYZI with @n voxels given as x, y, z, colour quads. */
static void
add_model (GByteArray   *out,
           guint         sx,
           guint         sy,
           guint         sz,
           const guint8 *voxels,
           guint         n)
{
	g_autoptr(GByteArray) c = g_byte_array_new ();

	put32 (c, sx);
	put32 (c, sy);
	put32 (c, sz);
	chunk (out, "SIZE", c);
	g_byte_array_set_size (c, 0);
	put32 (c, n);
	g_byte_array_append (c, voxels, n * 4);
	chunk (out, "XYZI", c);
}

/* add_trn:
 * An nTRN node with optional name, hidden flag, translation and rotation. */
static void
add_trn (GByteArray  *out,
         gint32       id,
         gint32       child,
         const gchar *name,
         gboolean     hidden,
         const gchar *t,
         const gchar *r)
{
	g_autoptr(GByteArray) c = g_byte_array_new ();
	guint n = 0;

	put32 (c, (guint32) id);
	n = (name != NULL) + (hidden ? 1 : 0);
	put32 (c, n);
	if (name != NULL)
	{
		put_str (c, "_name");
		put_str (c, name);
	}
	if (hidden)
	{
		put_str (c, "_hidden");
		put_str (c, "1");
	}
	put32 (c, (guint32) child);
	put32 (c, (guint32) -1);
	put32 (c, 0);
	put32 (c, 1);
	put32 (c, (t != NULL) + (r != NULL));
	if (t != NULL)
	{
		put_str (c, "_t");
		put_str (c, t);
	}
	if (r != NULL)
	{
		put_str (c, "_r");
		put_str (c, r);
	}
	chunk (out, "nTRN", c);
}

static void
add_grp (GByteArray   *out,
         gint32        id,
         const gint32 *children,
         guint         n)
{
	g_autoptr(GByteArray) c = g_byte_array_new ();
	guint i;

	put32 (c, (guint32) id);
	put32 (c, 0);
	put32 (c, n);
	for (i = 0; i < n; i++)
		put32 (c, (guint32) children[i]);
	chunk (out, "nGRP", c);
}

static void
add_shp (GByteArray *out,
         gint32      id,
         guint32     model)
{
	g_autoptr(GByteArray) c = g_byte_array_new ();

	put32 (c, (guint32) id);
	put32 (c, 0);
	put32 (c, 1);
	put32 (c, model);
	put32 (c, 0);
	chunk (out, "nSHP", c);
}

/* fuzz:
 * Every truncation and a sweep of single-byte corruptions must either
 * load or fail with an error, never crash (sanitizer runs check reads). */
static void
fuzz (GBytes  *good,
      gboolean vox)
{
	gsize         len;
	const guint8 *data = g_bytes_get_data (good, &len);
	gsize         cut;
	gsize         i;
	gsize         step = MAX ((gsize) 1, len / 1500);

	/* long files are sampled: every byte near the start, then a stride */
	for (cut = 0; cut < len; cut += (cut < 512) ? 1 : step)
	{
		g_autoptr(GBytes)        b = g_bytes_new (data, cut);
		g_autoptr(GError)        error = NULL;
		g_autoptr(LrgVoxelModel) m = vox ? lrg_voxel_model_new_from_vox (b, &error)
		                                 : lrg_voxel_model_new_from_qb (b, &error);

		g_assert_true ((m == NULL) == (error != NULL));
	}
	for (i = 0; i < len; i += (i < 512) ? 1 : step)
	{
		g_autofree guint8       *copy = g_memdup2 (data, len);
		g_autoptr(GBytes)        b = NULL;
		g_autoptr(GError)        error = NULL;
		g_autoptr(LrgVoxelModel) m = NULL;

		copy[i] ^= (i % 3 == 0) ? 0xff : 0x80;
		b = g_bytes_new (copy, len);
		m = vox ? lrg_voxel_model_new_from_vox (b, &error) : lrg_voxel_model_new_from_qb (b, &error);
		g_assert_true ((m == NULL) == (error != NULL));
	}
}

/* figure:
 * A rigged-looking model: torso, head (child) with two frames, an arm
 * with a bone name and pivot, metal and glass palette entries. */
static LrgVoxelModel *
figure (void)
{
	LrgVoxelModel *m = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume) torso = lrg_voxel_volume_new (4, 6, 3);
	g_autoptr(LrgVoxelVolume) head = lrg_voxel_volume_new (3, 3, 3);
	g_autoptr(LrgVoxelVolume) head2 = lrg_voxel_volume_new (3, 3, 3);
	g_autoptr(LrgVoxelVolume) arm = lrg_voxel_volume_new (1, 5, 1);

	lrg_voxel_volume_fill (torso, 12);
	lrg_voxel_volume_set (torso, 0, 0, 0, 13);
	lrg_voxel_volume_set (torso, 3, 5, 2, 14);
	lrg_voxel_volume_fill (head, 40);
	lrg_voxel_volume_set (head, 1, 1, 0, 0);
	lrg_voxel_volume_fill (head2, 41);
	lrg_voxel_volume_fill (arm, 60);
	lrg_voxel_model_add_part (m, "torso", torso, -2, 3, -1);
	lrg_voxel_model_add_part (m, "head", head, -1, 9, -1);
	lrg_voxel_model_add_part_frame (m, 1, head2);
	lrg_voxel_model_add_part (m, "arm", arm, 2, 4, 0);
	lrg_voxel_model_set_part_parent (m, 1, 0);
	lrg_voxel_model_set_part_parent (m, 2, 0);
	lrg_voxel_model_set_part_bone (m, 2, "upper_arm.l");
	lrg_voxel_model_set_part_pivot (m, 2, 2.5f, 8.0f, 0.5f);
	lrg_voxel_palette_set_color (lrg_voxel_model_get_palette (m), 12, 200, 10, 20, 255);
	lrg_voxel_palette_set_material (lrg_voxel_model_get_palette (m), 60, LRG_VOXEL_MATERIAL_METAL, 0.3f, 0.9f, 0.0f);
	lrg_voxel_palette_set_material (lrg_voxel_model_get_palette (m), 40, LRG_VOXEL_MATERIAL_GLASS, 0.1f, 0.0f, 0.0f);
	return m;
}

/* same_voxels:
 * Whether two models flatten to the same voxels at the same place. */
static void
assert_same_voxels (LrgVoxelModel *a,
                    LrgVoxelModel *b,
                    guint          frame)
{
	g_autoptr(LrgVoxelVolume) fa = NULL;
	g_autoptr(LrgVoxelVolume) fb = NULL;
	gint oa[3];
	gint ob[3];

	fa = lrg_voxel_model_flatten (a, frame, oa);
	fb = lrg_voxel_model_flatten (b, frame, ob);
	g_assert_nonnull (fa);
	g_assert_nonnull (fb);
	g_assert_cmpmem (oa, sizeof oa, ob, sizeof ob);
	g_assert_true (lrg_voxel_volume_equal (fa, fb));
}

/* ==========================================================================
 * .vox
 * ========================================================================== */

static void
test_vox_round_trip (void)
{
	g_autoptr(LrgVoxelModel) m = figure ();
	g_autoptr(LrgVoxelModel) back = NULL;
	g_autoptr(GBytes)        bytes = NULL;
	g_autoptr(GError)        error = NULL;
	LrgVoxelMaterialKind     kind;
	gfloat rough;
	gfloat metal;
	gfloat piv[3];
	guint8 c[4];

	bytes = lrg_voxel_model_to_vox (m, &error);
	g_assert_no_error (error);
	back = lrg_voxel_model_new_from_vox (bytes, &error);
	g_assert_no_error (error);

	g_assert_cmpuint (lrg_voxel_model_get_part_count (back), ==, 3);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (back, 0), ==, "torso");
	g_assert_cmpstr (lrg_voxel_model_get_part_name (back, 2), ==, "arm");
	g_assert_cmpstr (lrg_voxel_model_get_part_bone (back, 2), ==, "upper_arm.l");
	g_assert_cmpint (lrg_voxel_model_get_part_parent (back, 1), ==, 0);
	g_assert_cmpint (lrg_voxel_model_get_part_parent (back, 0), ==, -1);
	lrg_voxel_model_get_part_pivot (back, 2, piv);
	g_assert_cmpfloat (piv[1], ==, 8.0f);
	g_assert_cmpuint (lrg_voxel_model_get_part_frame_count (back, 1), ==, 2);

	/* voxels land where they were, every frame */
	assert_same_voxels (m, back, 0);
	assert_same_voxels (m, back, 1);

	/* palette and materials */
	lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (back), 12, c);
	g_assert_cmpuint (c[0], ==, 200);
	g_assert_cmpuint (c[2], ==, 20);
	lrg_voxel_palette_get_material (lrg_voxel_model_get_palette (back), 60, &kind, &rough, &metal, NULL);
	g_assert_cmpint (kind, ==, LRG_VOXEL_MATERIAL_METAL);
	g_assert_cmpfloat_with_epsilon (metal, 0.9f, 1e-6);
	g_assert_cmpfloat_with_epsilon (rough, 0.3f, 1e-6);
	lrg_voxel_palette_get_material (lrg_voxel_model_get_palette (back), 40, &kind, NULL, NULL, NULL);
	g_assert_cmpint (kind, ==, LRG_VOXEL_MATERIAL_GLASS);

	/* writing the result again gives identical bytes (stable writer) */
	{
		g_autoptr(GBytes) again = lrg_voxel_model_to_vox (back, &error);

		g_assert_no_error (error);
		/* parts were trimmed to their voxels on read, so compare a
		 * second round instead of the first */
		{
			g_autoptr(LrgVoxelModel) third = lrg_voxel_model_new_from_vox (again, &error);
			g_autoptr(GBytes)        again2 = lrg_voxel_model_to_vox (third, &error);

			g_assert_true (g_bytes_equal (again, again2));
		}
	}
}

static void
test_vox_no_scene_graph (void)
{
	g_autoptr(GByteArray)    children = g_byte_array_new ();
	g_autoptr(GBytes)        file = NULL;
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autoptr(LrgVoxelVolume) flat = NULL;
	/* .vox (x, y, z) with z up: one voxel on the floor, one above it */
	static const guint8 voxels[] = { 0, 0, 0, 5, 0, 0, 1, 6, 1, 1, 0, 7 };
	gint off[3];

	add_model (children, 2, 2, 2, voxels, 3);
	file = vox_file (children);
	m = lrg_voxel_model_new_from_vox (file, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_get_part_count (m), ==, 1);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (m, 0), ==, "shape-0");
	flat = lrg_voxel_model_flatten (m, 0, off);
	g_assert_cmpuint (lrg_voxel_volume_count_non_air (flat), ==, 3);
	/* Z-up to Y-up: the stacked voxel is above (y + 1), and .vox +y
	 * (away) becomes -z */
	g_assert_cmpint (off[1], ==, 0);
	g_assert_cmpuint (lrg_voxel_volume_get (flat, 0, 0, 1), ==, 5);
	g_assert_cmpuint (lrg_voxel_volume_get (flat, 0, 1, 1), ==, 6);
	g_assert_cmpuint (lrg_voxel_volume_get (flat, 1, 0, 0), ==, 7);
	g_assert_cmpint (off[2], ==, -2);
	fuzz (file, TRUE);
}

static void
test_vox_scene_rotation_hidden (void)
{
	g_autoptr(GByteArray)    c = g_byte_array_new ();
	g_autoptr(GBytes)        file = NULL;
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autoptr(LrgVoxelVolume) flat = NULL;
	/* a 3 x 1 x 1 bar along .vox x */
	static const guint8 bar[] = { 0, 0, 0, 1, 1, 0, 0, 2, 2, 0, 0, 3 };
	static const gint32 kids[] = { 2, 4 };
	gint mn[3];
	gint mx[3];

	add_model (c, 3, 1, 1, bar, 3);
	add_trn (c, 0, 1, NULL, FALSE, NULL, NULL);
	add_grp (c, 1, kids, 2);
	/* rotation byte 1: row 0 takes column 1, row 1 column 0, row 2 column 2
	 * (a quarter turn about z): the bar now runs along .vox y */
	add_trn (c, 2, 3, "rotated", FALSE, "10 0 0", "1");
	add_shp (c, 3, 0);
	add_trn (c, 4, 5, "invisible", TRUE, NULL, NULL);
	add_shp (c, 5, 0);
	file = vox_file (c);
	m = lrg_voxel_model_new_from_vox (file, &error);
	g_assert_no_error (error);
	/* the hidden node is skipped */
	g_assert_cmpuint (lrg_voxel_model_get_part_count (m), ==, 1);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (m, 0), ==, "rotated");
	g_assert_true (lrg_voxel_model_get_bounds (m, 0, mn, mx));
	/* .vox y becomes libregnum -z: the bar runs along z, at x = 10 */
	g_assert_cmpint (mx[0] - mn[0], ==, 1);
	g_assert_cmpint (mx[1] - mn[1], ==, 1);
	g_assert_cmpint (mx[2] - mn[2], ==, 3);
	g_assert_cmpint (mn[0], ==, 10);
	flat = lrg_voxel_model_flatten (m, 0, NULL);
	g_assert_cmpuint (lrg_voxel_volume_count_non_air (flat), ==, 3);
	fuzz (file, TRUE);
}

static void
test_vox_errors (void)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autoptr(GBytes)        junk = g_bytes_new_static ("NOPE0000", 8);

	m = lrg_voxel_model_new_from_vox (junk, &error);
	g_assert_null (m);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
	g_clear_error (&error);

	/* a shape naming a missing model */
	{
		g_autoptr(GByteArray) c = g_byte_array_new ();
		g_autoptr(GBytes)     f = NULL;

		add_trn (c, 0, 1, NULL, FALSE, NULL, NULL);
		add_shp (c, 1, 7);
		f = vox_file (c);
		m = lrg_voxel_model_new_from_vox (f, &error);
		g_assert_null (m);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* a node that is its own child */
	{
		g_autoptr(GByteArray) c = g_byte_array_new ();
		g_autoptr(GBytes)     f = NULL;

		add_trn (c, 0, 0, NULL, FALSE, NULL, NULL);
		f = vox_file (c);
		m = lrg_voxel_model_new_from_vox (f, &error);
		g_assert_null (m);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* a bad rotation byte */
	{
		g_autoptr(GByteArray) c = g_byte_array_new ();
		g_autoptr(GBytes)     f = NULL;
		static const guint8 one[] = { 0, 0, 0, 1 };

		add_model (c, 1, 1, 1, one, 1);
		add_trn (c, 0, 1, NULL, FALSE, NULL, "3");
		add_shp (c, 1, 0);
		f = vox_file (c);
		m = lrg_voxel_model_new_from_vox (f, &error);
		g_assert_null (m);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* writing what .vox cannot hold */
	{
		g_autoptr(LrgVoxelModel)  big = lrg_voxel_model_new ();
		g_autoptr(LrgVoxelVolume) v = lrg_voxel_volume_new (300, 1, 1);
		g_autoptr(LrgVoxelModel)  wide = lrg_voxel_model_new ();
		g_autoptr(LrgVoxelVolume) w = lrg_voxel_volume_new (1, 1, 1);
		g_autoptr(GBytes)         out = NULL;

		lrg_voxel_model_add_part (big, NULL, v, 0, 0, 0);
		out = lrg_voxel_model_to_vox (big, &error);
		g_assert_null (out);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED);
		g_clear_error (&error);
		lrg_voxel_volume_set (w, 0, 0, 0, 300);
		lrg_voxel_model_add_part (wide, NULL, w, 0, 0, 0);
		out = lrg_voxel_model_to_vox (wide, &error);
		g_assert_null (out);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED);
	}
}

static void
test_vox_fuzz_writer_output (void)
{
	g_autoptr(LrgVoxelModel) m = figure ();
	g_autoptr(GBytes)        bytes = lrg_voxel_model_to_vox (m, NULL);

	fuzz (bytes, TRUE);
}

/* ==========================================================================
 * .qb
 * ========================================================================== */

static void
test_qb_round_trip (void)
{
	g_autoptr(LrgVoxelModel) m = figure ();
	g_autoptr(LrgVoxelModel) back = NULL;
	g_autoptr(GBytes)        bytes = NULL;
	g_autoptr(GError)        error = NULL;
	guint8 c[4];
	gint   off[3];

	bytes = lrg_voxel_model_to_qb (m, &error);
	g_assert_no_error (error);
	back = lrg_voxel_model_new_from_qb (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_get_part_count (back), ==, 3);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (back, 1), ==, "head");
	lrg_voxel_model_get_part_offset (back, 0, off);
	g_assert_cmpint (off[0], ==, -2);
	g_assert_cmpint (off[1], ==, 3);
	g_assert_cmpint (off[2], ==, -1);
	/* palette indices change; colours and places do not */
	{
		LrgVoxelVolume *a = lrg_voxel_model_get_part_volume (m, 0, 0);
		LrgVoxelVolume *b = lrg_voxel_model_get_part_volume (back, 0, 0);
		guint8 ca[4];
		guint8 cb[4];

		lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (m), lrg_voxel_volume_get (a, 3, 5, 2), ca);
		lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (back), lrg_voxel_volume_get (b, 3, 5, 2), cb);
		g_assert_cmpmem (ca, 3, cb, 3);
		lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (back), lrg_voxel_volume_get (b, 1, 1, 1), c);
		g_assert_cmpuint (c[0], ==, 200);
		g_assert_cmpuint (lrg_voxel_volume_get (lrg_voxel_model_get_part_volume (back, 1, 0), 1, 1, 0), ==, 0);
	}
	g_assert_cmpuint (lrg_voxel_model_count_voxels (back, 0), ==, lrg_voxel_model_count_voxels (m, 0));
	fuzz (bytes, FALSE);
}

/* qb_header:
 * Starts a .qb file. */
static void
qb_header (GByteArray *b,
           guint32     format,
           guint32     zaxis,
           guint32     compressed,
           guint32     mask,
           guint32     n)
{
	put32 (b, 0x00000101u);
	put32 (b, format);
	put32 (b, zaxis);
	put32 (b, compressed);
	put32 (b, mask);
	put32 (b, n);
}

static void
qb_matrix_header (GByteArray  *b,
                  const gchar *name,
                  guint32      sx,
                  guint32      sy,
                  guint32      sz,
                  gint32       px,
                  gint32       py,
                  gint32       pz)
{
	guint8 l = (guint8) strlen (name);

	g_byte_array_append (b, &l, 1);
	g_byte_array_append (b, (const guint8 *) name, l);
	put32 (b, sx);
	put32 (b, sy);
	put32 (b, sz);
	put32 (b, (guint32) px);
	put32 (b, (guint32) py);
	put32 (b, (guint32) pz);
}

static void
test_qb_left_handed_bgra (void)
{
	g_autoptr(GByteArray)    b = g_byte_array_new ();
	g_autoptr(GBytes)        file = NULL;
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = NULL;
	LrgVoxelVolume *v;
	guint8 c[4];
	gint   off[3];

	/* uncompressed, BGRA, left-handed, visibility mask: a 1 x 1 x 2 column
	 * along z; z = 0 is blue (BGRA 0xff0000 + mask 3), z = 1 empty */
	qb_header (b, 1, 0, 0, 1, 1);
	qb_matrix_header (b, "col", 1, 1, 2, 4, 5, 6);
	put32 (b, 0x030000ffu);     /* B = 0xff, G = 0, R = 0, mask 3 */
	put32 (b, 0x00000000u);
	file = g_byte_array_free_to_bytes (g_steal_pointer (&b));
	m = lrg_voxel_model_new_from_qb (file, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_get_part_count (m), ==, 1);
	v = lrg_voxel_model_get_part_volume (m, 0, 0);
	/* left-handed: z mirrors, so the voxel moves to the far cell */
	g_assert_cmpuint (lrg_voxel_volume_get (v, 0, 0, 0), ==, 0);
	g_assert_cmpuint (lrg_voxel_volume_get (v, 0, 0, 1), !=, 0);
	lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (m), lrg_voxel_volume_get (v, 0, 0, 1), c);
	g_assert_cmpuint (c[0], ==, 0);
	g_assert_cmpuint (c[2], ==, 255);
	g_assert_cmpuint (c[3], ==, 255);   /* a mask is not an opacity */
	lrg_voxel_model_get_part_offset (m, 0, off);
	g_assert_cmpint (off[0], ==, 4);
	g_assert_cmpint (off[2], ==, -6 - 2);
	fuzz (file, FALSE);
}

static void
test_qb_many_colours (void)
{
	g_autoptr(GByteArray)    b = g_byte_array_new ();
	g_autoptr(GBytes)        file = NULL;
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = NULL;
	guint32 i;

	/* 600 voxels of 600 different colours: 255 entries, every voxel set */
	qb_header (b, 0, 1, 0, 0, 1);
	qb_matrix_header (b, "rainbow", 600, 1, 1, 0, 0, 0);
	for (i = 0; i < 600; i++)
		put32 (b, (i * 7919u) % 0xffffffu | 0xff000000u);
	file = g_byte_array_free_to_bytes (g_steal_pointer (&b));
	m = lrg_voxel_model_new_from_qb (file, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 600);
}

static void
test_qb_errors (void)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgVoxelModel) m = NULL;

	/* a run longer than its slice */
	{
		g_autoptr(GByteArray) b = g_byte_array_new ();
		g_autoptr(GBytes)     f = NULL;

		qb_header (b, 0, 1, 1, 0, 1);
		qb_matrix_header (b, "x", 2, 2, 1, 0, 0, 0);
		put32 (b, 2);
		put32 (b, 9);
		put32 (b, 0xff0000ffu);
		put32 (b, 6);
		f = g_byte_array_free_to_bytes (g_steal_pointer (&b));
		m = lrg_voxel_model_new_from_qb (f, &error);
		g_assert_null (m);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* a giant matrix with no data must not allocate it */
	{
		g_autoptr(GByteArray) b = g_byte_array_new ();
		g_autoptr(GBytes)     f = NULL;

		qb_header (b, 0, 1, 0, 0, 1);
		qb_matrix_header (b, "x", 2048, 2048, 30, 0, 0, 0);
		f = g_byte_array_free_to_bytes (g_steal_pointer (&b));
		m = lrg_voxel_model_new_from_qb (f, &error);
		g_assert_null (m);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
		g_clear_error (&error);
	}
	/* wrong version */
	{
		g_autoptr(GBytes) f = g_bytes_new_static ("\x02\x02\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
		                                          "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00", 24);

		m = lrg_voxel_model_new_from_qb (f, &error);
		g_assert_null (m);
		g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT);
	}
}

static void
test_formats_files (void)
{
	g_autoptr(LrgVoxelModel) m = figure ();
	g_autoptr(GError)        error = NULL;
	g_autofree gchar        *dir = g_dir_make_tmp ("lrg-voxfmt-XXXXXX", NULL);
	g_autofree gchar        *vox = g_build_filename (dir, "Figure.VOX", NULL);
	g_autofree gchar        *qb = g_build_filename (dir, "figure.qb", NULL);
	g_autoptr(LrgVoxelModel) a = NULL;
	g_autoptr(LrgVoxelModel) b = NULL;

	/* extensions pick the codec, case ignored; the file names the model */
	g_assert_true (lrg_voxel_model_save_to_file (m, vox, &error));
	g_assert_true (lrg_voxel_model_save_to_file (m, qb, &error));
	a = lrg_voxel_model_new_from_file (vox, &error);
	g_assert_no_error (error);
	b = lrg_voxel_model_new_from_file (qb, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_voxel_model_get_name (a), ==, "Figure");
	g_assert_cmpstr (lrg_voxel_model_get_name (b), ==, "figure");
	assert_same_voxels (m, a, 0);
	g_remove (vox);
	g_remove (qb);
	g_rmdir (dir);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/formats/vox-round-trip", test_vox_round_trip);
	g_test_add_func ("/voxel/formats/vox-no-scene-graph", test_vox_no_scene_graph);
	g_test_add_func ("/voxel/formats/vox-rotation-hidden", test_vox_scene_rotation_hidden);
	g_test_add_func ("/voxel/formats/vox-errors", test_vox_errors);
	g_test_add_func ("/voxel/formats/vox-fuzz", test_vox_fuzz_writer_output);
	g_test_add_func ("/voxel/formats/qb-round-trip", test_qb_round_trip);
	g_test_add_func ("/voxel/formats/qb-left-handed-bgra", test_qb_left_handed_bgra);
	g_test_add_func ("/voxel/formats/qb-many-colours", test_qb_many_colours);
	g_test_add_func ("/voxel/formats/qb-errors", test_qb_errors);
	g_test_add_func ("/voxel/formats/files", test_formats_files);

	return g_test_run ();
}
