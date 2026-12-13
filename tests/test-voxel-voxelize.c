/* test-voxel-voxelize.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelizer: exact counts for aligned boxes (solid and shell), thin
 * walls, colour from vertex colours, base colours and textures, interior
 * colouring, palette quantisation, determinism and argument errors.
 */

#include <string.h>
#include <libregnum.h>

/* box_mesh:
 * A closed box from @lo to @hi, 12 triangles wound counter-clockwise
 * seen from outside. Fills 8 positions and 36 indices. */
static void
box_mesh (const gfloat *lo,
          const gfloat *hi,
          gfloat       *pos,
          guint32      *idx)
{
	static const guint32 tris[36] = {
		0, 2, 1, 0, 3, 2,   /* -z */
		4, 5, 6, 4, 6, 7,   /* +z */
		0, 1, 5, 0, 5, 4,   /* -y */
		3, 7, 6, 3, 6, 2,   /* +y */
		0, 4, 7, 0, 7, 3,   /* -x */
		1, 2, 6, 1, 6, 5    /* +x */
	};
	guint i;

	for (i = 0; i < 8; i++)
	{
		pos[i * 3] = (i & 1) ^ ((i >> 1) & 1) ? hi[0] : lo[0];
		pos[i * 3 + 1] = (i & 2) ? hi[1] : lo[1];
		pos[i * 3 + 2] = (i & 4) ? hi[2] : lo[2];
	}
	memcpy (idx, tris, sizeof tris);
}

/* winding_is_outward:
 * Sanity check of box_mesh: every triangle's normal points away from the
 * centre. */
static void
assert_outward (const gfloat  *pos,
                const guint32 *idx)
{
	guint t;

	for (t = 0; t < 12; t++)
	{
		const gfloat *a = pos + idx[t * 3] * 3;
		const gfloat *b = pos + idx[t * 3 + 1] * 3;
		const gfloat *c = pos + idx[t * 3 + 2] * 3;
		gfloat e0[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gfloat e1[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		gfloat n[3] = { e0[1] * e1[2] - e0[2] * e1[1], e0[2] * e1[0] - e0[0] * e1[2], e0[0] * e1[1] - e0[1] * e1[0] };
		gfloat ctr[3];
		guint  k;

		for (k = 0; k < 3; k++)
			ctr[k] = (a[k] + b[k] + c[k]) / 3.0f - (pos[k] + pos[6 * 3 + k]) / 2.0f;
		g_assert_cmpfloat (n[0] * ctr[0] + n[1] * ctr[1] + n[2] * ctr[2], >, 0.0f);
	}
}

static void
test_voxelize_box_exact (void)
{
	g_autoptr(LrgVoxelizer)  vz = lrg_voxelizer_new ();
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autoptr(GError)        error = NULL;
	gfloat  lo[3] = { 0.0f, 0.0f, 0.0f };
	gfloat  hi[3] = { 1.0f, 1.0f, 1.0f };
	gfloat  pos[24];
	guint32 idx[36];
	gint    mn[3];
	gint    mx[3];

	/* a unit box at voxel size 1/4: exactly 4 x 4 x 4 voxels */
	box_mesh (lo, hi, pos, idx);
	assert_outward (pos, idx);
	lrg_voxelizer_set_voxel_size (vz, 0.25f);
	g_assert_true (lrg_voxelizer_add_triangles (vz, pos, 8, idx, 36, NULL, NULL, NULL, NULL, &error));
	g_assert_cmpuint (lrg_voxelizer_get_triangle_count (vz), ==, 12);
	m = lrg_voxelizer_voxelize (vz, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 64);
	g_assert_true (lrg_voxel_model_get_bounds (m, 0, mn, mx));
	g_assert_cmpint (mn[0], ==, 0);
	g_assert_cmpint (mx[0], ==, 4);
	g_assert_cmpint (mx[1], ==, 4);
	g_assert_cmpfloat (lrg_voxel_model_get_voxel_size (m), ==, 0.25f);
	g_assert_cmpstr (lrg_voxel_model_get_part_name (m, 0), ==, "voxelized");

	/* without filling: the shell, 4^3 - 2^3 */
	g_clear_object (&m);
	lrg_voxelizer_set_fill_interior (vz, FALSE);
	g_assert_false (lrg_voxelizer_get_fill_interior (vz));
	m = lrg_voxelizer_voxelize (vz, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 56);
}

static void
test_voxelize_offset_box (void)
{
	g_autoptr(LrgVoxelizer)  vz = lrg_voxelizer_new ();
	g_autoptr(LrgVoxelModel) m = NULL;
	gfloat  lo[3] = { -1.0f, 2.0f, -3.0f };
	gfloat  hi[3] = { 0.5f, 2.5f, -2.0f };
	gfloat  pos[24];
	guint32 idx[36];
	gint    mn[3];
	gint    mx[3];

	/* negative, unaligned origin: 3 x 1 x 2 voxels at size 1/2 */
	box_mesh (lo, hi, pos, idx);
	lrg_voxelizer_set_voxel_size (vz, 0.5f);
	lrg_voxelizer_add_triangles (vz, pos, 8, idx, 36, NULL, NULL, NULL, NULL, NULL);
	m = lrg_voxelizer_voxelize (vz, NULL);
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 6);
	lrg_voxel_model_get_bounds (m, 0, mn, mx);
	g_assert_cmpint (mn[0], ==, -2);
	g_assert_cmpint (mn[1], ==, 4);
	g_assert_cmpint (mn[2], ==, -6);
	g_assert_cmpint (mx[0], ==, 1);
}

static void
test_voxelize_thin_wall (void)
{
	g_autoptr(LrgVoxelizer)  vz = lrg_voxelizer_new ();
	g_autoptr(LrgVoxelModel) m = NULL;
	/* a 4 x 4 quad at z = 1.5 (mid-cell) and one at z = 3 (on a boundary) */
	static const gfloat quad[] = {
		0.0f, 0.0f, 1.5f, 4.0f, 0.0f, 1.5f, 4.0f, 4.0f, 1.5f, 0.0f, 4.0f, 1.5f,
		0.0f, 0.0f, 3.0f, 4.0f, 0.0f, 3.0f, 4.0f, 4.0f, 3.0f, 0.0f, 4.0f, 3.0f
	};
	static const guint32 idx[] = { 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7 };

	lrg_voxelizer_set_voxel_size (vz, 1.0f);
	lrg_voxelizer_add_triangles (vz, quad, 8, idx, 12, NULL, NULL, NULL, NULL, NULL);
	m = lrg_voxelizer_voxelize (vz, NULL);
	/* open surfaces have no inside: one layer each, 16 + 16 */
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 32);
}

static void
test_voxelize_colours (void)
{
	g_autoptr(LrgVoxelizer)  vz = lrg_voxelizer_new ();
	g_autoptr(LrgVoxelModel) m = NULL;
	gfloat  lo[3] = { 0.0f, 0.0f, 0.0f };
	gfloat  hi[3] = { 4.0f, 4.0f, 4.0f };
	gfloat  pos[24];
	guint32 idx[36];
	guint8  red[8 * 4];
	guint8  base[4] = { 255, 255, 255, 255 };
	LrgVoxelVolume *v;
	guint8  c[4];
	guint   i;

	/* every vertex red, base colour halves green and keeps red */
	for (i = 0; i < 8; i++)
	{
		red[i * 4] = 255;
		red[i * 4 + 1] = 0;
		red[i * 4 + 2] = 0;
		red[i * 4 + 3] = 255;
	}
	base[0] = 128;
	box_mesh (lo, hi, pos, idx);
	lrg_voxelizer_set_voxel_size (vz, 1.0f);
	lrg_voxelizer_add_triangles (vz, pos, 8, idx, 36, red, NULL, NULL, base, NULL);
	m = lrg_voxelizer_voxelize (vz, NULL);
	v = lrg_voxel_model_get_part_volume (m, 0, 0);
	/* one colour: one palette entry, used by the surface and the inside */
	lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (m), lrg_voxel_volume_get (v, 0, 0, 0), c);
	g_assert_cmpuint (c[0], ==, 128);
	g_assert_cmpuint (c[1], ==, 0);
	g_assert_cmpuint (lrg_voxel_volume_get (v, 1, 1, 1), ==, lrg_voxel_volume_get (v, 0, 0, 0));
	g_assert_cmpuint (lrg_voxel_volume_get (v, 1, 1, 1), ==, 1);
}

static void
test_voxelize_texture (void)
{
	g_autoptr(LrgVoxelizer)  vz = lrg_voxelizer_new ();
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autoptr(GrlColor)      left = grl_color_new (255, 0, 0, 255);
	g_autoptr(GrlImage)      img = grl_image_new_color (2, 1, left);
	g_autoptr(GrlColor)      blue = grl_color_new (0, 0, 255, 255);
	/* an 8 x 1 strip quad, u from 0 to 1 across x: left half red, right blue */
	static const gfloat quad[] = { 0.0f, 0.0f, 0.5f, 8.0f, 0.0f, 0.5f, 8.0f, 1.0f, 0.5f, 0.0f, 1.0f, 0.5f };
	static const gfloat uv[] = { 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
	static const guint32 idx[] = { 0, 1, 2, 0, 2, 3 };
	LrgVoxelVolume *v;
	guint8 c[4];

	grl_image_draw_pixel (img, 1, 0, blue);
	lrg_voxelizer_set_voxel_size (vz, 1.0f);
	g_assert_true (lrg_voxelizer_add_triangles (vz, quad, 4, idx, 6, NULL, uv, img, NULL, NULL));
	m = lrg_voxelizer_voxelize (vz, NULL);
	v = lrg_voxel_model_get_part_volume (m, 0, 0);
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 8);
	lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (m), lrg_voxel_volume_get (v, 1, 0, 0), c);
	g_assert_cmpuint (c[0], ==, 255);
	g_assert_cmpuint (c[2], ==, 0);
	lrg_voxel_palette_get_color (lrg_voxel_model_get_palette (m), lrg_voxel_volume_get (v, 6, 0, 0), c);
	g_assert_cmpuint (c[0], ==, 0);
	g_assert_cmpuint (c[2], ==, 255);
}

static void
test_voxelize_quantise (void)
{
	g_autoptr(LrgVoxelizer)  vz = lrg_voxelizer_new ();
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autoptr(GArray)        pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)        col = g_array_new (FALSE, FALSE, sizeof (guint8));
	guint i;

	/* 400 separate small flat triangles of 400 colours, each in its own cell */
	for (i = 0; i < 400; i++)
	{
		gfloat x = (gfloat) (i % 20) * 2.0f;
		gfloat y = (gfloat) (i / 20) * 2.0f;
		gfloat t[9] = { x + 0.2f, y + 0.2f, 0.5f, x + 0.8f, y + 0.2f, 0.5f, x + 0.5f, y + 0.8f, 0.5f };
		guint  k;

		g_array_append_vals (pos, t, 9);
		for (k = 0; k < 3; k++)
		{
			guint8 c[4] = { (guint8) (i * 37), (guint8) (i * 11), (guint8) (i * 3), 255 };

			g_array_append_vals (col, c, 4);
		}
	}
	lrg_voxelizer_set_voxel_size (vz, 1.0f);
	lrg_voxelizer_add_triangles (vz, (gfloat *) pos->data, 1200, NULL, 0, (guint8 *) col->data, NULL, NULL, NULL,
	                             NULL);
	m = lrg_voxelizer_voxelize (vz, NULL);
	g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 400);
	/* every voxel holds one of the 255 entries */
	{
		gsize          n;
		const guint16 *ids = lrg_voxel_volume_get_data (lrg_voxel_model_get_part_volume (m, 0, 0), &n);
		gsize          k;

		for (k = 0; k < n; k++)
			g_assert_cmpuint (ids[k], <=, 255);
	}
	/* and the same input gives the same model */
	{
		g_autoptr(LrgVoxelModel) again = lrg_voxelizer_voxelize (vz, NULL);

		g_assert_cmpuint (lrg_voxel_model_checksum (again), ==, lrg_voxel_model_checksum (m));
	}
}

static void
test_voxelize_errors (void)
{
	g_autoptr(LrgVoxelizer)  vz = lrg_voxelizer_new ();
	g_autoptr(LrgVoxelModel) m = NULL;
	g_autoptr(GError)        error = NULL;
	static const gfloat tri[] = { 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	static const gfloat nan_tri[] = { 0.0f, 0.0f, 0.0f, NAN, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
	static const guint32 bad_idx[] = { 0, 1, 5 };

	m = lrg_voxelizer_voxelize (vz, &error);
	g_assert_null (m);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);

	g_assert_false (lrg_voxelizer_add_triangles (vz, tri, 3, bad_idx, 3, NULL, NULL, NULL, NULL, &error));
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_false (lrg_voxelizer_add_triangles (vz, nan_tri, 3, NULL, 0, NULL, NULL, NULL, NULL, &error));
	g_clear_error (&error);
	g_assert_false (lrg_voxelizer_add_triangles (vz, tri, 2, NULL, 0, NULL, NULL, NULL, NULL, &error));
	g_clear_error (&error);
	g_assert_cmpuint (lrg_voxelizer_get_triangle_count (vz), ==, 0);

	/* too wide for the edge limit */
	lrg_voxelizer_set_voxel_size (vz, 0.25f);
	lrg_voxelizer_add_triangles (vz, tri, 3, NULL, 0, NULL, NULL, NULL, NULL, NULL);
	m = lrg_voxelizer_voxelize (vz, &error);
	g_assert_null (m);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	lrg_voxelizer_set_max_edge (vz, 1024);
	m = lrg_voxelizer_voxelize (vz, &error);
	g_assert_no_error (error);
	g_assert_nonnull (m);
	lrg_voxelizer_clear (vz);
	g_assert_cmpuint (lrg_voxelizer_get_triangle_count (vz), ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/voxelize/box-exact", test_voxelize_box_exact);
	g_test_add_func ("/voxel/voxelize/offset-box", test_voxelize_offset_box);
	g_test_add_func ("/voxel/voxelize/thin-wall", test_voxelize_thin_wall);
	g_test_add_func ("/voxel/voxelize/colours", test_voxelize_colours);
	g_test_add_func ("/voxel/voxelize/texture", test_voxelize_texture);
	g_test_add_func ("/voxel/voxelize/quantise", test_voxelize_quantise);
	g_test_add_func ("/voxel/voxelize/errors", test_voxelize_errors);

	return g_test_run ();
}
