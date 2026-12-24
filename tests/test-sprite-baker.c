/* test-sprite-baker.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgSpriteBaker, headless: directions and their names, which
 * side each direction shows, framing and pivot, light bands, palettes,
 * lines, motion in whole pixels, every kind of source, the normal and
 * emissive sheets, errors, determinism over threads, saving.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include <math.h>
#include <raylib.h>
#include <string.h>

#include "lrg-test-glb.h"

/* ==========================================================================
 * Models
 * ========================================================================== */

/* a box from @low to @high, a colour (display) per side: +X -X +Y -Y +Z -Z */
static void
add_box (LrgMeshData  *mesh,
         const gfloat *low,
         const gfloat *high,
         const gfloat (*colors)[3])
{
	gint side;

	for (side = 0; side < 6; side++)
	{
		gint   axis = side / 2;
		gint   a = (axis + 1) % 3;
		gint   b = (axis + 2) % 3;
		guint  v[4];
		gfloat color[4];
		gfloat normal[3] = { 0.0f, 0.0f, 0.0f };
		gint   k;

		normal[axis] = side % 2 == 0 ? 1.0f : -1.0f;
		memcpy (color, colors[side], 3 * sizeof (gfloat));
		color[3] = 1.0f;
		lrg_mesh_data_color_from_srgb (color, color);
		for (k = 0; k < 4; k++)
		{
			gfloat p[3];

			p[axis] = side % 2 == 0 ? high[axis] : low[axis];
			p[a] = (k == 1 || k == 2) ? high[a] : low[a];
			p[b] = k >= 2 ? high[b] : low[b];
			v[k] = lrg_mesh_data_add_vertex (mesh, p[0], p[1], p[2]);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v[k], normal);
			lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, v[k], color);
		}
		if (side % 2 == 0)
			lrg_mesh_data_add_quad (mesh, v[0], v[1], v[2], v[3]);
		else
			lrg_mesh_data_add_quad (mesh, v[3], v[2], v[1], v[0]);
	}
}

static const gfloat rainbow[6][3] = {
	{ 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 1.0f, 1.0f },
	{ 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 0.0f }
};

static const gfloat grey[6][3] = {
	{ 0.6f, 0.6f, 0.6f }, { 0.6f, 0.6f, 0.6f }, { 0.6f, 0.6f, 0.6f },
	{ 0.6f, 0.6f, 0.6f }, { 0.6f, 0.6f, 0.6f }, { 0.6f, 0.6f, 0.6f }
};

/* one unit wide, standing on the ground, a colour per side */
static LrgMeshData *
rainbow_box (void)
{
	static const gfloat low[3] = { -0.5f, 0.0f, -0.5f };
	static const gfloat high[3] = { 0.5f, 1.0f, 0.5f };
	LrgMeshData        *mesh = lrg_mesh_data_new ();

	add_box (mesh, low, high, rainbow);
	return mesh;
}

/* a baker that adds nothing to the model's colours */
static LrgSpriteBaker *
plain_baker (void)
{
	LrgSpriteBaker *baker = lrg_sprite_baker_new ();

	g_object_set (baker, "bands", 1u, "palette-size", 0u, "outline", LRG_PIXEL_OUTLINE_NONE, "depth-edges", 0.0f,
	              "frame-width", 32u, "frame-height", 32u, "view", LRG_SPRITE_BAKER_VIEW_SIDE, "threads", 2u,
	              "snap-details", FALSE, NULL);
	return baker;
}

/* a pixel of a frame of the last bake */
static const guint8 *
frame_pixel (GrlImage       *image,
             LrgSpriteSheet *sheet,
             guint           frame,
             gint            x,
             gint            y)
{
	LrgAtlasRegion *region = lrg_sprite_sheet_get_frame (sheet, frame);

	g_assert_nonnull (region);
	g_assert_cmpint (x, <, lrg_atlas_region_get_width (region));
	g_assert_cmpint (y, <, lrg_atlas_region_get_height (region));
	x += lrg_atlas_region_get_x (region);
	y += lrg_atlas_region_get_y (region);
	return grl_image_get_pixels (image, NULL) + ((gsize) y * (gsize) grl_image_get_width (image) + (gsize) x) * 4;
}

static void
assert_near (const guint8 *p,
             gint          r,
             gint          g,
             gint          b)
{
	g_assert_cmpint (p[3], ==, 255);
	g_assert_cmpint (ABS (p[0] - r), <=, 3);
	g_assert_cmpint (ABS (p[1] - g), <=, 3);
	g_assert_cmpint (ABS (p[2] - b), <=, 3);
}

/* lowest and highest filled pixel of a frame, FALSE when it is empty */
static gboolean
frame_extent (GrlImage       *image,
              LrgSpriteSheet *sheet,
              guint           frame,
              gint           *x0,
              gint           *y0,
              gint           *x1,
              gint           *y1)
{
	LrgAtlasRegion *region = lrg_sprite_sheet_get_frame (sheet, frame);
	gint            w = lrg_atlas_region_get_width (region);
	gint            h = lrg_atlas_region_get_height (region);
	gint            x;
	gint            y;

	*x0 = w;
	*y0 = h;
	*x1 = *y1 = -1;
	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++)
		{
			if (frame_pixel (image, sheet, frame, x, y)[3] == 0)
				continue;
			*x0 = MIN (*x0, x);
			*y0 = MIN (*y0, y);
			*x1 = MAX (*x1, x);
			*y1 = MAX (*y1, y);
		}
	}
	return *x1 >= 0;
}

static guint
count_colors (GrlImage *image)
{
	g_autoptr(GHashTable) seen = g_hash_table_new (NULL, NULL);
	const guint8         *p = grl_image_get_pixels (image, NULL);
	gint                  n = grl_image_get_width (image) * grl_image_get_height (image);
	gint                  i;

	for (i = 0; i < n; i++, p += 4)
		if (p[3] > 0)
			g_hash_table_add (seen, GUINT_TO_POINTER (((guint) p[0] << 16) | ((guint) p[1] << 8) | p[2]));
	return g_hash_table_size (seen);
}

/* ==========================================================================
 * Directions and framing
 * ========================================================================== */

static void
assert_name (LrgSpriteBaker *baker,
             guint           direction,
             const gchar    *expected)
{
	g_autofree gchar *name = lrg_sprite_baker_get_direction_name (baker, direction);

	g_assert_cmpstr (name, ==, expected);
}

static void
test_directions (void)
{
	static const gchar *const    eight[8] = { "s", "se", "e", "ne", "n", "nw", "w", "sw" };
	static const gfloat          close[3] = { 40.0f, 40.2f, -90.0f };
	g_autoptr(LrgSpriteBaker)    baker = lrg_sprite_baker_new ();
	LrgSpriteBakerView           view;
	gfloat                       pitch;
	guint                        i;

	g_assert_cmpuint (lrg_sprite_baker_get_n_directions (baker), ==, 8);
	for (i = 0; i < 8; i++)
		assert_name (baker, i, eight[i]);
	lrg_sprite_baker_set_directions (baker, 16);
	assert_name (baker, 1, "sse");
	assert_name (baker, 15, "ssw");
	lrg_sprite_baker_set_directions (baker, 5);
	assert_name (baker, 1, "072");
	lrg_sprite_baker_set_directions (baker, 4);
	assert_name (baker, 1, "e");

	/* along the tile axes */
	g_object_set (baker, "view", LRG_SPRITE_BAKER_VIEW_ISOMETRIC, NULL);
	g_object_get (baker, "pitch", &pitch, NULL);
	g_assert_cmpfloat (pitch, ==, 30.0f);
	assert_name (baker, 0, "se");
	assert_name (baker, 3, "sw");
	g_object_set (baker, "pitch", 55.0f, NULL);
	g_object_get (baker, "view", &view, NULL);
	g_assert_cmpint (view, ==, LRG_SPRITE_BAKER_VIEW_CUSTOM);
	assert_name (baker, 0, "s");

	lrg_sprite_baker_set_direction_angles (baker, close, 3);
	g_assert_cmpfloat (lrg_sprite_baker_get_direction_angle (baker, 2), ==, 270.0f);
	assert_name (baker, 0, "040");
	assert_name (baker, 1, "040-1");
	assert_name (baker, 2, "w");
}

/* which side of a box each direction shows, and where the box is */
static void
test_sides (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) top = NULL;
	g_autoptr(GError)         error = NULL;
	GrlImage                 *image;
	gint                      width;
	gint                      height;
	gint                      pivot_x;
	gint                      pivot_y;
	gint                      x0;
	gint                      y0;
	gint                      x1;
	gint                      y1;
	guint                     i;

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 4);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	g_assert_nonnull (sheet);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 4);
	image = lrg_sprite_baker_get_image (baker);

	/* the front is +Z; turned to the east its front is on the right, so the
	 * viewer sees its right-hand side, -X */
	assert_near (frame_pixel (image, sheet, 0, 16, 20), 0, 0, 255);
	assert_near (frame_pixel (image, sheet, 1, 16, 20), 0, 255, 0);
	assert_near (frame_pixel (image, sheet, 2, 16, 20), 255, 255, 0);
	assert_near (frame_pixel (image, sheet, 3, 16, 20), 255, 0, 0);

	g_assert_cmpfloat (lrg_sprite_baker_get_layout (baker, &width, &height, &pivot_x, &pivot_y), >, 0.0f);
	g_assert_cmpint (width, ==, 32);
	g_assert_cmpint (height, ==, 32);
	g_assert_cmpint (pivot_x, ==, 16);
	for (i = 0; i < 4; i++)
	{
		LrgAtlasRegion *region = lrg_sprite_sheet_get_frame (sheet, i);

		g_assert_cmpfloat (lrg_atlas_region_get_pivot_x (region), ==, (gfloat) pivot_x);
		g_assert_cmpfloat (lrg_atlas_region_get_pivot_y (region), ==, (gfloat) pivot_y);
		g_assert_true (frame_extent (image, sheet, i, &x0, &y0, &x1, &y1));
		/* on both sides of the pivot alike, standing on it, inside the margin */
		g_assert_cmpint (pivot_x - x0, ==, x1 + 1 - pivot_x);
		g_assert_cmpint (y1 + 1, ==, pivot_y);
		g_assert_cmpint (x0, >=, 1);
		g_assert_cmpint (y0, >=, 1);
		g_assert_cmpint (y1, <=, 30);
	}
	g_assert_true (lrg_sprite_sheet_has_animation (sheet, "pose-s"));
	g_assert_true (lrg_sprite_sheet_has_animation (sheet, "pose-w"));

	/* from above only the top shows */
	g_object_set (baker, "view", LRG_SPRITE_BAKER_VIEW_TOP_DOWN, NULL);
	top = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	assert_near (frame_pixel (lrg_sprite_baker_get_image (baker), top, 1, 16, 16), 255, 255, 255);

	/* a model that looks along -Z */
	g_clear_object (&top);
	g_object_set (baker, "view", LRG_SPRITE_BAKER_VIEW_SIDE, "front", 180.0f, NULL);
	top = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	assert_near (frame_pixel (lrg_sprite_baker_get_image (baker), top, 0, 16, 20), 255, 255, 0);
}

static void
test_scale (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;
	gint                      width;
	gint                      height;
	gint                      x0;
	gint                      y0;
	gint                      x1;
	gint                      y1;

	/* a frame made to measure: 20 pixels of box, a pixel of margin and the
	 * half pixel frames may move */
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	g_object_set (baker, "pixels-per-unit", 20.0f, "frame-width", 0u, "frame-height", 0u, NULL);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_sprite_baker_get_layout (baker, &width, &height, NULL, NULL), ==, 20.0f);
	g_assert_cmpint (width, ==, 24);
	g_assert_cmpint (height, ==, 24);
	g_assert_true (frame_extent (lrg_sprite_baker_get_image (baker), sheet, 0, &x0, &y0, &x1, &y1));
	g_assert_cmpint (x1 + 1 - x0, ==, 20);
	g_assert_cmpint (y1 + 1 - y0, ==, 20);
	g_assert_true (lrg_sprite_sheet_has_animation (sheet, "pose"));

	g_clear_object (&sheet);
	g_object_set (baker, "frame-width", 16u, "frame-height", 16u, NULL);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_null (sheet);
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE);
	g_assert_null (lrg_sprite_baker_get_image (baker));
}

/* ==========================================================================
 * Look
 * ========================================================================== */

static LrgMeshData *
ball (gfloat radius)
{
	gfloat                 params[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgUvMesh)   mesh = NULL;
	LrgMeshData           *data;

	params[0] = radius;
	mesh = lrg_uv_mesh_new_primitive (LRG_PRIMITIVE_UV_SPHERE, params);
	data = lrg_mesh_data_new_from_uv_mesh (mesh);
	lrg_mesh_data_fill_color (data, 0.25f, 0.25f, 0.25f, 1.0f);
	return data;
}

static void
test_bands (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = ball (1.0f);
	guint                     bands;

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_set_light_direction (baker, 0.0f, 1.0f, 0.3f);
	for (bands = 1; bands <= 5; bands++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		GrlImage                 *image;
		gint                      x0;
		gint                      y0;
		gint                      x1;
		gint                      y1;

		g_object_set (baker, "bands", bands, NULL);
		sheet = lrg_sprite_baker_bake (baker, "ball", NULL, &error);
		g_assert_no_error (error);
		image = lrg_sprite_baker_get_image (baker);
		/* no colours between the bands */
		g_assert_cmpuint (count_colors (image), ==, bands);
		g_assert_true (frame_extent (image, sheet, 0, &x0, &y0, &x1, &y1));
		if (bands > 1)
			g_assert_cmpint (frame_pixel (image, sheet, 0, 16, y0 + 2)[1], >,
			                 frame_pixel (image, sheet, 0, 16, y1 - 1)[1]);
	}
}

static void
test_dither (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = ball (1.0f);
	g_autoptr(LrgSpriteSheet) clean = NULL;
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;
	g_autoptr(GrlImage)       first = NULL;
	gsize                     size;

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	g_object_set (baker, "bands", 3u, NULL);
	clean = lrg_sprite_baker_bake (baker, "ball", NULL, &error);
	g_assert_no_error (error);
	first = g_object_ref (lrg_sprite_baker_get_image (baker));
	g_object_set (baker, "dither", 1.0f, NULL);
	sheet = lrg_sprite_baker_bake (baker, "ball", NULL, &error);
	g_assert_no_error (error);
	/* the same colours in another pattern */
	g_assert_cmpuint (count_colors (lrg_sprite_baker_get_image (baker)), ==, 3);
	size = (gsize) grl_image_get_width (first) * (gsize) grl_image_get_height (first) * 4;
	g_assert_cmpint (memcmp (grl_image_get_pixels (first, NULL),
	                         grl_image_get_pixels (lrg_sprite_baker_get_image (baker), NULL), size), !=, 0);
}

/* a texture of thin stripes: every pixel is one of its colours, never a mix */
static void
test_representative_color (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GrlImage)       texture = NULL;
	g_autoptr(GError)         error = NULL;
	GrlImage                 *image;
	guint8                    rgba[32 * 4];
	guint                     i;
	gint                      x;

	for (i = 0; i < 32; i++)
	{
		rgba[i * 4] = i % 2 == 0 ? 255 : 0;
		rgba[i * 4 + 1] = 0;
		rgba[i * 4 + 2] = i % 2 == 0 ? 0 : 255;
		rgba[i * 4 + 3] = 255;
	}
	texture = grl_image_new_from_pixels (32, 1, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, rgba);
	for (i = 0; i < 4; i++)
	{
		gfloat uv[2];
		guint  v;

		uv[0] = (i == 1 || i == 2) ? 1.0f : 0.0f;
		uv[1] = i >= 2 ? 0.0f : 1.0f;
		v = lrg_mesh_data_add_vertex (mesh, uv[0] - 0.5f, 1.0f - uv[1], 0.0f);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
	}
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_slot_image (baker, 0, texture);
	lrg_sprite_baker_set_directions (baker, 1);
	/* 23 pixels for 32 stripes */
	g_object_set (baker, "pixels-per-unit", 23.0f, NULL);
	sheet = lrg_sprite_baker_bake (baker, "stripes", NULL, &error);
	g_assert_no_error (error);
	image = lrg_sprite_baker_get_image (baker);
	g_assert_cmpuint (count_colors (image), ==, 2);
	for (x = 6; x < 26; x++)
	{
		const guint8 *p = frame_pixel (image, sheet, 0, x, 20);

		g_assert_true ((p[0] == 255 && p[2] == 0) || (p[0] == 0 && p[2] == 255));
	}
}

static void
test_outline (void)
{
	static const GrlColor     red = { 200, 10, 20, 255 };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	static const gfloat       low[3] = { -0.5f, 0.0f, -0.5f };
	static const gfloat       high[3] = { 0.5f, 1.0f, 0.5f };
	static const gfloat       front_low[3] = { -0.2f, 0.3f, 1.0f };
	static const gfloat       front_high[3] = { 0.2f, 0.6f, 1.1f };
	gint                      kind;
	gint                      size[3];

	/* a small box floating in front of a large one */
	add_box (mesh, low, high, grey);
	lrg_mesh_data_begin_submesh (mesh, "front", 0);
	add_box (mesh, front_low, front_high, grey);
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_set_pivot (baker, 0.0f, 0.0f, 0.0f);
	g_object_set (baker, "pixels-per-unit", 20.0f, "outline-color", &red, "outline-tint", 0.0f, NULL);
	for (kind = LRG_PIXEL_OUTLINE_NONE; kind <= LRG_PIXEL_OUTLINE_INNER; kind++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		GrlImage                 *image;
		gint                      x0;
		gint                      y0;
		gint                      x1;
		gint                      y1;

		g_object_set (baker, "outline", kind, NULL);
		sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
		g_assert_no_error (error);
		image = lrg_sprite_baker_get_image (baker);
		g_assert_true (frame_extent (image, sheet, 0, &x0, &y0, &x1, &y1));
		size[kind] = x1 + 1 - x0;
		assert_near (frame_pixel (image, sheet, 0, 16, y0 + 3), 153, 153, 153);
		if (kind == LRG_PIXEL_OUTLINE_NONE)
			g_assert_cmpuint (count_colors (image), ==, 1);
		else
		{
			assert_near (frame_pixel (image, sheet, 0, 16, y0), red.r, red.g, red.b);
			assert_near (frame_pixel (image, sheet, 0, x0, y0 + 8), red.r, red.g, red.b);
			assert_near (frame_pixel (image, sheet, 0, 16, y1), red.r, red.g, red.b);
		}
	}
	g_assert_cmpint (size[0], ==, 20);
	g_assert_cmpint (size[1], ==, 22);
	g_assert_cmpint (size[2], ==, 20);

	/* the same line inside: from depth, and from the submeshes */
	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		GrlImage                 *image;
		gint                      pivot_y;

		g_object_set (baker, "outline", LRG_PIXEL_OUTLINE_NONE, "depth-edges", kind == 0 ? 0.1f : 0.0f,
		              "object-edges", kind == 1, NULL);
		sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
		g_assert_no_error (error);
		image = lrg_sprite_baker_get_image (baker);
		lrg_sprite_baker_get_layout (baker, NULL, NULL, NULL, &pivot_y);
		g_assert_cmpuint (count_colors (image), ==, 2);
		/* the front box is 8 pixels wide; the line is on what is behind it */
		assert_near (frame_pixel (image, sheet, 0, 12, pivot_y - 9), 153, 153, 153);
		assert_near (frame_pixel (image, sheet, 0, 11, pivot_y - 9), red.r, red.g, red.b);
		assert_near (frame_pixel (image, sheet, 0, 20, pivot_y - 9), red.r, red.g, red.b);
		assert_near (frame_pixel (image, sheet, 0, 22, pivot_y - 9), 153, 153, 153);
	}

	/* creases: a cube from above, a line where the top meets the front */
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;

		g_object_set (baker, "object-edges", FALSE, "normal-edges", 60.0f, "pitch", 45.0f, "pixels-per-unit", 0.0f, NULL);
		sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (count_colors (lrg_sprite_baker_get_image (baker)), ==, 2);
	}
}

static void
test_palette (void)
{
	static const guint8       given[] = { 10, 10, 10, 250, 60, 60, 60, 60, 250, 60, 250, 60 };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) again = NULL;
	g_autoptr(LrgPalette)     colors = lrg_palette_new ("given");
	g_autoptr(LrgPalette)     bad = lrg_palette_new (NULL);
	g_autoptr(LrgPalette)     used = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     c;

	/* a see-through entry and the transparent index are not colours */
	for (c = 0; c < 6; c++)
	{
		GrlColor color = { 255, 0, 255, 255 };

		if (c < 4)
		{
			color.r = given[c * 3];
			color.g = given[c * 3 + 1];
			color.b = given[c * 3 + 2];
		}
		else if (c == 4)
			color.a = 0;
		lrg_palette_add_color (colors, &color, NULL);
	}
	lrg_palette_set_transparent_index (colors, 5);

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	g_object_set (baker, "view", LRG_SPRITE_BAKER_VIEW_THREE_QUARTER, "bands", 4u, "palette-size", 6u, "outline",
	              LRG_PIXEL_OUTLINE_OUTER, NULL);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	used = lrg_sprite_baker_get_palette (baker);
	g_assert_cmpuint (lrg_palette_get_n_colors (used), <=, 6);
	g_assert_cmpuint (lrg_palette_get_n_colors (used), >=, 4);
	g_assert_cmpuint (count_colors (lrg_sprite_baker_get_image (baker)), <=, 6);
	g_assert_cmpuint (count_colors (lrg_sprite_baker_get_image (baker)), >=, 4);

	g_assert_false (lrg_sprite_baker_set_palette (baker, bad, &error));
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_PALETTE);
	g_clear_error (&error);
	g_assert_true (lrg_sprite_baker_set_palette (baker, colors, &error));
	again = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	{
		GrlImage     *image = lrg_sprite_baker_get_image (baker);
		const guint8 *p = grl_image_get_pixels (image, NULL);
		gint          n = grl_image_get_width (image) * grl_image_get_height (image);
		gint          i;

		for (i = 0; i < n; i++, p += 4)
		{
			guint k;

			if (p[3] == 0)
				continue;
			for (k = 0; k < 4; k++)
				if (memcmp (p, given + k * 3, 3) == 0)
					break;
			g_assert_cmpuint (k, <, 4);
		}
	}
}

/* ==========================================================================
 * Motion
 * ========================================================================== */

/* the box moved: "bob" up and down by fractions, "march" ahead, "fall" once */
static LrgMeshData *
moving_box (const gchar *clip,
            gdouble      time,
            gpointer     user_data)
{
	LrgMeshData *mesh = rainbow_box ();
	gfloat       matrix[16];

	if (user_data != NULL)
		(*(guint *) user_data)++;
	lrg_math3d_identity (matrix);
	if (strcmp (clip, "bob") == 0)
		matrix[13] = 0.15f * (gfloat) sin (time * 2.0 * G_PI);
	else if (strcmp (clip, "march") == 0)
		matrix[14] = 3.0f * (gfloat) time;
	else if (strcmp (clip, "fall") == 0)
		matrix[13] = -2.0f * (gfloat) time;
	lrg_mesh_data_transform (mesh, matrix);
	return mesh;
}

/* the frame's pixels moved so that its lowest left one is at the origin */
static GBytes *
trimmed (GrlImage       *image,
         LrgSpriteSheet *sheet,
         guint           frame)
{
	GByteArray *out = g_byte_array_new ();
	gint        x0;
	gint        y0;
	gint        x1;
	gint        y1;
	gint        x;
	gint        y;

	g_assert_true (frame_extent (image, sheet, frame, &x0, &y0, &x1, &y1));
	for (y = y0; y <= y1; y++)
		for (x = x0; x <= x1; x++)
			g_byte_array_append (out, frame_pixel (image, sheet, frame, x, y), 4);
	return g_byte_array_free_to_bytes (out);
}

static void
test_motion (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) loose = NULL;
	g_autoptr(GBytes)         first = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     calls = 0;
	guint                     differ = 0;
	gint                      top = -1;
	guint                     i;

	lrg_sprite_baker_set_pose_func (baker, moving_box, &calls, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	/* a height that never fits the grid */
	g_object_set (baker, "pitch", 33.0f, "pixels-per-unit", 13.7f, "frame-width", 40u, "frame-height", 40u, NULL);
	g_assert_true (lrg_sprite_baker_add_clip (baker, "bob", NULL, 8, 8.0f, TRUE));
	g_assert_false (lrg_sprite_baker_add_clip (baker, "bob", NULL, 8, 8.0f, TRUE));
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (calls, >, 8);
	g_assert_cmpuint (lrg_sprite_sheet_get_animation_frame_count (sheet, "bob"), ==, 8);
	g_assert_cmpfloat_with_epsilon (lrg_sprite_sheet_get_animation_duration (sheet, "bob"), 1.0f, 0.001f);

	/* the same picture in every frame, on other rows */
	first = trimmed (lrg_sprite_baker_get_image (baker), sheet, 0);
	for (i = 1; i < 8; i++)
	{
		g_autoptr(GBytes) other = trimmed (lrg_sprite_baker_get_image (baker), sheet, i);
		gint              x0;
		gint              y0;
		gint              x1;
		gint              y1;

		g_assert_true (g_bytes_equal (first, other));
		frame_extent (lrg_sprite_baker_get_image (baker), sheet, i, &x0, &y0, &x1, &y1);
		if (top >= 0 && y0 != top)
			differ++;
		top = y0;
	}
	g_assert_cmpuint (differ, >, 2);

	/* which is what the lock is for */
	g_object_set (baker, "pixel-lock", FALSE, NULL);
	loose = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	differ = 0;
	g_clear_pointer (&first, g_bytes_unref);
	first = trimmed (lrg_sprite_baker_get_image (baker), loose, 0);
	for (i = 1; i < 8; i++)
	{
		g_autoptr(GBytes) other = trimmed (lrg_sprite_baker_get_image (baker), loose, i);

		if (!g_bytes_equal (first, other))
			differ++;
	}
	g_assert_cmpuint (differ, >, 0);
}

static void
test_in_place (void)
{
	static const gfloat       east = 90.0f;
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) falling = NULL;
	g_autoptr(GError)         error = NULL;
	gint                      a[4];
	gint                      b[4];
	guint                     i;

	lrg_sprite_baker_set_pose_func (baker, moving_box, NULL, NULL);
	lrg_sprite_baker_set_direction_angles (baker, &east, 1);
	lrg_sprite_baker_add_clip (baker, "march", NULL, 6, 6.0f, TRUE);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	frame_extent (lrg_sprite_baker_get_image (baker), sheet, 0, &a[0], &a[1], &a[2], &a[3]);
	for (i = 1; i < 6; i++)
	{
		frame_extent (lrg_sprite_baker_get_image (baker), sheet, i, &b[0], &b[1], &b[2], &b[3]);
		g_assert_cmpmem (a, sizeof a, b, sizeof b);
	}

	/* a clip that plays once keeps where it goes */
	lrg_sprite_baker_clear_clips (baker);
	lrg_sprite_baker_add_clip (baker, "fall", NULL, 3, 3.0f, FALSE);
	falling = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	frame_extent (lrg_sprite_baker_get_image (baker), falling, 0, &a[0], &a[1], &a[2], &a[3]);
	frame_extent (lrg_sprite_baker_get_image (baker), falling, 2, &b[0], &b[1], &b[2], &b[3]);
	g_assert_cmpint (b[1] - a[1], >, 10);
}

/* a wall with a small part that slides over it by parts of a pixel */
static LrgMeshData *
sliding_eye (const gchar *clip,
             gdouble      time,
             gpointer     user_data)
{
	static const gfloat low[3] = { -0.5f, 0.0f, -0.5f };
	static const gfloat high[3] = { 0.5f, 1.0f, 0.5f };
	LrgMeshData        *mesh = lrg_mesh_data_new ();
	gfloat              eye_low[3] = { 0.0f, 0.5f, 0.5f };
	gfloat              eye_high[3] = { 0.1f, 0.6f, 0.55f };

	/* 20 pixels per unit: up to two pixels */
	eye_low[0] += 0.1f * (gfloat) time;
	eye_high[0] += 0.1f * (gfloat) time;
	add_box (mesh, low, high, rainbow);
	lrg_mesh_data_begin_submesh (mesh, "eye", 1);
	add_box (mesh, eye_low, eye_high, grey);
	return mesh;
}

static void
test_snap_details (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	gint                      pass;

	lrg_sprite_baker_set_pose_func (baker, sliding_eye, NULL, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_add_clip (baker, "slide", NULL, 9, 9.0f, FALSE);
	g_object_set (baker, "pixels-per-unit", 20.0f, "pixel-lock", FALSE, NULL);
	/* the eye wants most of a pixel, so that halves are lost */
	lrg_sprite_baker_set_slot_priority (baker, 1, 0.6f);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		guint                     wrong = 0;
		guint                     i;

		g_object_set (baker, "snap-details", pass == 1, NULL);
		sheet = lrg_sprite_baker_bake (baker, "eye", NULL, &error);
		g_assert_no_error (error);
		for (i = 0; i < 9; i++)
		{
			guint n = 0;
			gint  x;
			gint  y;

			for (y = 0; y < 32; y++)
			{
				for (x = 0; x < 32; x++)
				{
					const guint8 *p = frame_pixel (lrg_sprite_baker_get_image (baker), sheet, i, x, y);

					if (p[3] > 0 && p[0] > 100)
						n++;
				}
			}
			if (n != 4)
				wrong++;
		}
		if (pass == 0)
			g_assert_cmpuint (wrong, >, 0);
		else
			g_assert_cmpuint (wrong, ==, 0);
	}
}

/* a wall that leans just far enough into the shade in its third frame */
static LrgMeshData *
leaning_wall (const gchar *clip,
              gdouble      time,
              gpointer     user_data)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	gfloat       normal[3] = { 0.0f, -0.05f, 1.0f };
	guint        i;

	if (time > 0.3 && time < 0.4)
		normal[1] = -0.11f;
	lrg_mesh_data_add_vertex (mesh, -0.5f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (mesh, 0.5f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (mesh, 0.5f, 1.0f, 0.0f);
	lrg_mesh_data_add_vertex (mesh, -0.5f, 1.0f, 0.0f);
	for (i = 0; i < 4; i++)
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, i, normal);
	lrg_mesh_data_fill_color (mesh, 0.3f, 0.3f, 0.3f, 1.0f);
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	return mesh;
}

static void
test_stabilize (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	gint                      pass;

	lrg_sprite_baker_set_pose_func (baker, leaning_wall, NULL, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_set_light_direction (baker, 0.0f, 1.0f, 0.0f);
	lrg_sprite_baker_add_clip (baker, "lean", NULL, 6, 6.0f, TRUE);
	g_object_set (baker, "bands", 3u, NULL);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;

		g_object_set (baker, "stabilize", pass == 1, NULL);
		sheet = lrg_sprite_baker_bake (baker, "wall", NULL, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (count_colors (lrg_sprite_baker_get_image (baker)), ==, pass == 0 ? 2 : 1);
	}
}

/* ==========================================================================
 * Sources
 * ========================================================================== */

/* an arm on a two-bone skeleton that a clip turns sideways */
static void
test_skeleton (void)
{
	static const gfloat         low[3] = { -0.1f, 0.0f, -0.1f };
	static const gfloat         high[3] = { 0.1f, 1.0f, 0.1f };
	static const gfloat         one[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	static const guint16        joint[4] = { 1, 0, 0, 0 };
	g_autoptr(LrgSpriteBaker)   baker = plain_baker ();
	g_autoptr(LrgMeshData)      mesh = lrg_mesh_data_new ();
	g_autoptr(LrgSkeleton)      skeleton = lrg_skeleton_new ();
	g_autoptr(LrgBone)          root = lrg_bone_new ("root", 0);
	g_autoptr(LrgBone)          arm = lrg_bone_new ("arm", 1);
	g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new ("turn");
	g_autoptr(LrgSpriteSheet)   sheet = NULL;
	g_autoptr(GError)           error = NULL;
	LrgBonePose                *pose = lrg_bone_pose_new ();
	LrgAnimationKeyframe       *key;
	guint                       track;
	guint                       i;
	gint                        a[4];
	gint                        b[4];

	add_box (mesh, low, high, grey);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		lrg_mesh_data_set_vertex_skin (mesh, i, joint, one);
	lrg_bone_set_parent_index (arm, 0);
	lrg_skeleton_add_bone (skeleton, root);
	lrg_skeleton_add_bone (skeleton, arm);

	lrg_animation_clip_set_duration (clip, 1.0f);
	lrg_animation_clip_set_loop_mode (clip, LRG_ANIMATION_LOOP_NONE);
	track = lrg_animation_clip_add_track (clip, "arm");
	key = lrg_animation_keyframe_new_with_pose (0.0f, pose);
	lrg_animation_clip_add_keyframe (clip, track, key);
	lrg_animation_keyframe_free (key);
	lrg_bone_pose_set_rotation (pose, 0.0f, 0.0f, sinf (-(gfloat) G_PI / 4.0f), cosf ((gfloat) G_PI / 4.0f));
	key = lrg_animation_keyframe_new_with_pose (1.0f, pose);
	lrg_animation_clip_add_keyframe (clip, track, key);
	lrg_animation_keyframe_free (key);
	lrg_bone_pose_free (pose);

	lrg_sprite_baker_set_directions (baker, 1);
	g_object_set (baker, "frame-width", 48u, "frame-height", 48u, "pixel-lock", FALSE, NULL);
	g_assert_true (lrg_sprite_baker_add_animation_clip (baker, NULL, clip, 3, 0.0f));

	/* the clip needs bones */
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	sheet = lrg_sprite_baker_bake (baker, "arm", NULL, &error);
	g_assert_null (sheet);
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_CLIP);
	g_clear_error (&error);

	lrg_sprite_baker_set_mesh_data (baker, mesh, skeleton);
	sheet = lrg_sprite_baker_bake (baker, "arm", NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_sprite_sheet_has_animation (sheet, "turn"));
	/* upright, then lying to the right */
	frame_extent (lrg_sprite_baker_get_image (baker), sheet, 0, &a[0], &a[1], &a[2], &a[3]);
	frame_extent (lrg_sprite_baker_get_image (baker), sheet, 2, &b[0], &b[1], &b[2], &b[3]);
	g_assert_cmpint (a[3] - a[1], >, 3 * (a[2] - a[0]));
	g_assert_cmpint (b[2] - b[0], >, 3 * (b[3] - b[1]));
	g_assert_cmpint (b[2], >, 40);
}

static void
test_voxels (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgVoxelModel)  model = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume) low = lrg_voxel_volume_new (4, 4, 4);
	g_autoptr(LrgVoxelVolume) high = lrg_voxel_volume_new (4, 4, 4);
	g_autoptr(LrgVoxelVolume) lit = lrg_voxel_volume_new (4, 4, 4);
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) rigged = NULL;
	g_autoptr(LrgSkeleton)    skeleton = NULL;
	g_autoptr(GError)         error = NULL;
	g_auto(GStrv)             clips = NULL;
	LrgVoxelPalette          *palette = lrg_voxel_model_get_palette (model);
	GrlImage                 *image;
	gint                      part;
	gint                      pivot_y;
	gint                      row;

	lrg_voxel_palette_set_color (palette, 1, 200, 40, 30, 255);
	lrg_voxel_palette_set_color (palette, 2, 40, 60, 220, 255);
	lrg_voxel_palette_set_color (palette, 3, 250, 200, 40, 255);
	lrg_voxel_palette_set_material (palette, 3, LRG_VOXEL_MATERIAL_EMIT, 1.0f, 0.0f, 1.0f);
	lrg_voxel_volume_fill (low, 1);
	lrg_voxel_volume_fill (high, 2);
	lrg_voxel_volume_fill (lit, 2);
	lrg_voxel_volume_fill_box (lit, 0, 2, 3, 3, 3, 3, 3);
	lrg_voxel_model_add_part (model, "low", low, -2, 0, -2);
	part = lrg_voxel_model_add_part (model, "high", high, -2, 4, -2);
	g_assert_cmpint (lrg_voxel_model_add_part_frame (model, (guint) part, lit), ==, 1);

	lrg_sprite_baker_set_voxel_model (baker, model, NULL);
	clips = lrg_sprite_baker_get_source_clips (baker);
	g_assert_cmpuint (g_strv_length (clips), ==, 1);
	g_assert_cmpstr (clips[0], ==, "frames");
	lrg_sprite_baker_set_directions (baker, 1);
	/* 3 pixels per voxel */
	g_object_set (baker, "pixels-per-unit", 3.0f / lrg_voxel_model_get_voxel_size (model), "emissive-map", TRUE,
	              NULL);
	lrg_sprite_baker_add_clip (baker, "burn", "frames", 0, 0.0f, TRUE);
	sheet = lrg_sprite_baker_bake (baker, "voxels", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 2);
	image = lrg_sprite_baker_get_image (baker);
	lrg_sprite_baker_get_layout (baker, NULL, NULL, NULL, &pivot_y);
	assert_near (frame_pixel (image, sheet, 0, 16, pivot_y - 3), 200, 40, 30);
	assert_near (frame_pixel (image, sheet, 0, 16, pivot_y - 22), 40, 60, 220);
	assert_near (frame_pixel (image, sheet, 1, 16, pivot_y - 14), 40, 60, 220);
	/* the glow: brighter in the colours, alone in the other sheet */
	g_assert_cmpint (frame_pixel (image, sheet, 1, 16, pivot_y - 22)[0], >=, 250);
	image = lrg_sprite_baker_get_emissive_image (baker);
	g_assert_nonnull (image);
	g_assert_null (lrg_sprite_baker_get_normal_image (baker));
	g_assert_cmpint (frame_pixel (image, sheet, 0, 16, pivot_y - 22)[3], ==, 0);
	assert_near (frame_pixel (image, sheet, 1, 16, pivot_y - 22), 250, 200, 40);
	g_assert_cmpint (frame_pixel (image, sheet, 1, 16, pivot_y - 14)[3], ==, 0);

	/* the parts as bones stay where they are at rest */
	skeleton = lrg_voxel_rig_build_skeleton (model);
	lrg_sprite_baker_clear_clips (baker);
	lrg_sprite_baker_set_voxel_model (baker, model, skeleton);
	rigged = lrg_sprite_baker_bake (baker, "voxels", NULL, &error);
	g_assert_no_error (error);
	image = lrg_sprite_baker_get_image (baker);
	for (row = 2; row < 24; row += 5)
	{
		if (row <= 12)
			assert_near (frame_pixel (image, rigged, 0, 16, pivot_y - row), 200, 40, 30);
		else
			assert_near (frame_pixel (image, rigged, 0, 16, pivot_y - row), 40, 60, 220);
	}
}

static void
test_entity (void)
{
	g_autoptr(LrgSpriteBaker)           baker = plain_baker ();
	g_autoptr(LrgEntity3D)              parent = lrg_entity3d_new_with_name ("parent");
	g_autoptr(LrgEntity3D)              child = lrg_entity3d_new_with_name ("child");
	g_autoptr(LrgEntity3D)              hidden = lrg_entity3d_new_with_name ("hidden");
	g_autoptr(LrgMeshRendererComponent) base = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgMeshRendererComponent) top = NULL;
	g_autoptr(LrgMeshRendererComponent) unseen = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	g_autoptr(LrgMaterial)              material = lrg_material_new ();
	g_autoptr(LrgMeshData)              mesh = lrg_mesh_data_new ();
	g_autoptr(LrgSpriteSheet)           sheet = NULL;
	g_autoptr(GError)                   error = NULL;
	static const gfloat                 white[6][3] = {
		{ 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f },
		{ 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }
	};
	static const gfloat                 low[3] = { -0.25f, 0.0f, -0.25f };
	static const gfloat                 high[3] = { 0.25f, 0.5f, 0.25f };
	GrlImage                           *image;
	gint                                pivot_y;

	/* far from the world's origin, which must not matter */
	lrg_entity3d_set_position_xyz (parent, 100.0f, 7.0f, -30.0f);
	lrg_mesh_renderer_component_set_color (base, 0.2f, 0.7f, 0.3f, 1.0f);
	g_assert_true (lrg_entity3d_add_component (parent, LRG_COMPONENT (base)));
	add_box (mesh, low, high, white);
	top = lrg_mesh_renderer_component_new_mesh_data (mesh);
	lrg_material_set_base_color (material, 0.8f, 0.3f, 0.1f, 1.0f);
	lrg_mesh_renderer_component_set_material (top, G_OBJECT (material));
	g_assert_true (lrg_entity3d_add_component (child, LRG_COMPONENT (top)));
	lrg_entity3d_set_position_xyz (child, 0.0f, 0.5f, 0.0f);
	lrg_entity3d_set_visible (hidden, FALSE);
	g_assert_true (lrg_entity3d_add_component (hidden, LRG_COMPONENT (unseen)));
	lrg_entity3d_set_position_xyz (hidden, 5.0f, 0.0f, 0.0f);
	lrg_entity3d_add_child (parent, child);
	lrg_entity3d_add_child (parent, hidden);

	g_assert_cmpuint (lrg_sprite_baker_set_entity (baker, parent), ==, 2);
	lrg_sprite_baker_set_directions (baker, 1);
	sheet = lrg_sprite_baker_bake (baker, "entity", NULL, &error);
	g_assert_no_error (error);
	image = lrg_sprite_baker_get_image (baker);
	lrg_sprite_baker_get_layout (baker, NULL, NULL, NULL, &pivot_y);
	assert_near (frame_pixel (image, sheet, 0, 16, pivot_y - 3), 51, 179, 77);
	assert_near (frame_pixel (image, sheet, 0, 16, 5), 204, 77, 26);
	/* the child is half as wide */
	g_assert_cmpint (frame_pixel (image, sheet, 0, 8, 5)[3], ==, 0);
	g_assert_cmpint (frame_pixel (image, sheet, 0, 8, pivot_y - 3)[3], ==, 255);
}

static void
test_gltf (void)
{
	static const gchar *const names[] = { "Slide" };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-sprite-baker-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "model.glb", NULL);
	g_auto(GStrv)             clips = NULL;
	gint                      extent[4];

	test_glb_write_skinned_triangle (path, names, 1);
	g_assert_true (lrg_sprite_baker_set_model_file (baker, path, &error));
	g_assert_no_error (error);
	clips = lrg_sprite_baker_get_source_clips (baker);
	g_assert_cmpuint (g_strv_length (clips), ==, 1);
	g_assert_cmpstr (clips[0], ==, "Slide");

	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_add_clip (baker, "go", "Slide", 4, 0.0f, FALSE);
	sheet = lrg_sprite_baker_bake (baker, "triangle", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 4);
	g_assert_true (frame_extent (lrg_sprite_baker_get_image (baker), sheet, 3, &extent[0], &extent[1], &extent[2],
	                             &extent[3]));

	lrg_sprite_baker_add_clip (baker, "missing", NULL, 4, 0.0f, FALSE);
	g_clear_object (&sheet);
	sheet = lrg_sprite_baker_bake (baker, "triangle", NULL, &error);
	g_assert_null (sheet);
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_CLIP);
	g_clear_error (&error);

	g_assert_false (lrg_sprite_baker_set_model_file (baker, "/nowhere/model.stl", &error));
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SOURCE);
	g_clear_error (&error);
	g_assert_false (lrg_sprite_baker_set_model_file (baker, "/nowhere/model.glb", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	/* the same file on an entity, beside a voxel model */
	{
		g_autoptr(LrgEntity3D)              entity = lrg_entity3d_new_with_name ("hero");
		g_autoptr(LrgSkinnedModelComponent) skinned = lrg_skinned_model_component_new_with_model (path, NULL);
		g_autoptr(LrgVoxelModelComponent)   voxels = lrg_voxel_model_component_new ();
		g_autoptr(LrgVoxelModel)            model = lrg_voxel_model_new ();
		g_autoptr(LrgVoxelVolume)           volume = lrg_voxel_volume_new (2, 2, 2);
		g_auto(GStrv)                       names_found = NULL;
		gint                                other[4];

		lrg_voxel_volume_fill (volume, 1);
		lrg_voxel_model_add_part (model, "stone", volume, 0, 0, 0);
		lrg_voxel_model_component_set_model (voxels, model);
		g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (skinned)));
		g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (voxels)));
		g_assert_cmpuint (lrg_sprite_baker_set_entity (baker, entity), ==, 2);
		names_found = lrg_sprite_baker_get_source_clips (baker);
		g_assert_cmpstr (names_found[0], ==, "Slide");
		lrg_sprite_baker_clear_clips (baker);
		lrg_sprite_baker_add_clip (baker, "go", "Slide", 4, 0.0f, FALSE);
		g_object_set (baker, "pixel-lock", FALSE, NULL);
		g_clear_object (&sheet);
		sheet = lrg_sprite_baker_bake (baker, "hero", NULL, &error);
		g_assert_no_error (error);
		/* the triangle rises, the stone stays on the ground */
		frame_extent (lrg_sprite_baker_get_image (baker), sheet, 0, &extent[0], &extent[1], &extent[2], &extent[3]);
		frame_extent (lrg_sprite_baker_get_image (baker), sheet, 3, &other[0], &other[1], &other[2], &other[3]);
		g_assert_cmpint (extent[1] - other[1], >, 8);
		g_assert_cmpint (extent[3], ==, other[3]);
	}
	g_unlink (path);
	g_rmdir (dir);
}

/* a model on the GPU: its material's colour and texture come back */
static void
test_model (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(GError)         error = NULL;
	static const gfloat       white[6][3] = {
		{ 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f },
		{ 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }, { 1.0f, 1.0f, 1.0f }
	};
	static const gfloat       low[3] = { -0.5f, 0.0f, -0.5f };
	static const gfloat       high[3] = { 0.5f, 1.0f, 0.5f };
	gint                      pass;

	/* never on a developer's session, only on the display of xrun.sh */
	if (g_getenv ("DISPLAY") == NULL || g_getenv ("WAYLAND_DISPLAY") != NULL)
	{
		g_test_skip ("no isolated display (build-aux/xrun.sh)");
		return;
	}
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-sprite-baker");
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	add_box (mesh, low, high, white);
	lrg_sprite_baker_set_directions (baker, 1);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(GrlModel)       model = lrg_mesh_data_to_model (mesh, &error);
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		Model                    *handle;
		Texture2D                 texture = { 0 };

		g_assert_no_error (error);
		handle = (Model *) grl_model_get_handle (model);
		handle->materials[0].maps[MATERIAL_MAP_ALBEDO].color = (Color) { 200, 100, 255, 255 };
		if (pass == 1)
		{
			Image image = GenImageColor (4, 4, (Color) { 255, 0, 255, 255 });

			texture = LoadTextureFromImage (image);
			UnloadImage (image);
			handle->materials[0].maps[MATERIAL_MAP_ALBEDO].texture = texture;
		}
		g_assert_true (lrg_sprite_baker_set_model (baker, model, &error));
		g_assert_no_error (error);
		sheet = lrg_sprite_baker_bake (baker, "model", NULL, &error);
		g_assert_no_error (error);
		assert_near (frame_pixel (lrg_sprite_baker_get_image (baker), sheet, 0, 16, 20), 200, pass == 0 ? 100 : 0, 255);
		if (pass == 1)
		{
			handle->materials[0].maps[MATERIAL_MAP_ALBEDO].texture = (Texture2D) { 0 };
			UnloadTexture (texture);
		}
	}
	CloseWindow ();
}

/* a detail smaller than a pixel wins where its slot has priority */
static void
test_priority (void)
{
	static const gfloat       low[3] = { -0.5f, 0.0f, -0.5f };
	static const gfloat       high[3] = { 0.5f, 1.0f, 0.5f };
	static const gfloat       eye_low[3] = { 0.005f, 0.505f, 0.5f };
	static const gfloat       eye_high[3] = { 0.03f, 0.53f, 0.52f };
	static const gfloat       black[6][3] = { { 0.0f } };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	gint                      pass;

	add_box (mesh, low, high, grey);
	lrg_mesh_data_begin_submesh (mesh, "eye", 1);
	add_box (mesh, eye_low, eye_high, black);
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	g_object_set (baker, "pixels-per-unit", 20.0f, NULL);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;

		if (pass == 1)
			lrg_sprite_baker_set_slot_priority (baker, 1, 8.0f);
		sheet = lrg_sprite_baker_bake (baker, "eye", NULL, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (count_colors (lrg_sprite_baker_get_image (baker)), ==, pass == 0 ? 1 : 2);
	}
}

/* ==========================================================================
 * Sheets, errors, files
 * ========================================================================== */

static void
test_normals (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = ball (1.0f);
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;
	GrlImage                 *normals;
	const guint8             *p;
	gint                      x0;
	gint                      y0;
	gint                      x1;
	gint                      y1;
	gint                      cx;
	gint                      cy;

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 3);
	g_object_set (baker, "normal-map", TRUE, "view", LRG_SPRITE_BAKER_VIEW_THREE_QUARTER, NULL);
	sheet = lrg_sprite_baker_bake (baker, "ball", NULL, &error);
	g_assert_no_error (error);
	normals = lrg_sprite_baker_get_normal_image (baker);
	g_assert_nonnull (normals);
	g_assert_cmpint (grl_image_get_width (normals), ==, grl_image_get_width (lrg_sprite_baker_get_image (baker)));
	g_assert_true (frame_extent (normals, sheet, 1, &x0, &y0, &x1, &y1));
	cx = (x0 + x1) / 2;
	cy = (y0 + y1) / 2;
	/* to the viewer in the middle, right and up at the sides, whatever the view */
	p = frame_pixel (normals, sheet, 1, cx, cy);
	g_assert_cmpint (ABS (p[0] - 128), <, 20);
	g_assert_cmpint (ABS (p[1] - 128), <, 20);
	g_assert_cmpint (p[2], >, 245);
	g_assert_cmpint (frame_pixel (normals, sheet, 1, x1, cy)[0], >, 220);
	g_assert_cmpint (frame_pixel (normals, sheet, 1, x0, cy)[0], <, 36);
	g_assert_cmpint (frame_pixel (normals, sheet, 1, cx, y0)[1], >, 220);
	g_assert_cmpint (frame_pixel (normals, sheet, 1, 0, 0)[3], ==, 0);
}

/* a lid over the box's front keeps the light away */
static void
test_shadows (void)
{
	static const gfloat       low[3] = { -0.5f, 0.0f, -0.5f };
	static const gfloat       high[3] = { 0.5f, 1.0f, 0.5f };
	static const gfloat       lid_low[3] = { -0.7f, 1.0f, -0.5f };
	static const gfloat       lid_high[3] = { 0.7f, 1.1f, 1.5f };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	gint                      level[2];
	gint                      pass;

	add_box (mesh, low, high, grey);
	add_box (mesh, lid_low, lid_high, grey);
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_set_pivot (baker, 0.0f, 0.0f, 0.0f);
	lrg_sprite_baker_set_light_direction (baker, 0.0f, 1.0f, 0.6f);
	g_object_set (baker, "bands", 2u, NULL);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		gint                      pivot_y;

		g_object_set (baker, "shadows", pass == 1, NULL);
		sheet = lrg_sprite_baker_bake (baker, "lid", NULL, &error);
		g_assert_no_error (error);
		lrg_sprite_baker_get_layout (baker, NULL, NULL, NULL, &pivot_y);
		level[pass] = frame_pixel (lrg_sprite_baker_get_image (baker), sheet, 0, 16, pivot_y - 14)[1];
	}
	g_assert_cmpint (level[1], <, level[0] - 20);
}

static void
test_threads (void)
{
	g_autoptr(GrlImage) first = NULL;
	guint               threads;

	for (threads = 1; threads <= 4; threads += 3)
	{
		g_autoptr(LrgSpriteBaker) baker = lrg_sprite_baker_new ();
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		GrlImage                 *image;

		lrg_sprite_baker_set_pose_func (baker, moving_box, NULL, NULL);
		lrg_sprite_baker_add_clip (baker, "bob", NULL, 6, 6.0f, TRUE);
		lrg_sprite_baker_add_clip (baker, "march", NULL, 4, 6.0f, TRUE);
		g_object_set (baker, "threads", threads, NULL);
		sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 80);
		image = lrg_sprite_baker_get_image (baker);
		if (first == NULL)
			first = g_object_ref (image);
		else
			g_assert_cmpmem (grl_image_get_pixels (first, NULL),
			                 (gsize) grl_image_get_width (first) * (gsize) grl_image_get_height (first) * 4,
			                 grl_image_get_pixels (image, NULL),
			                 (gsize) grl_image_get_width (image) * (gsize) grl_image_get_height (image) * 4);
	}
}

static void
on_progress (LrgSpriteBaker *baker,
             gdouble         fraction,
             gpointer        user_data)
{
	gdouble *last = user_data;

	g_assert_cmpfloat (fraction, >, *last);
	g_assert_cmpfloat (fraction, <=, 1.0);
	*last = fraction;
}

static void
test_errors (void)
{
	g_autoptr(LrgSpriteBaker) baker = lrg_sprite_baker_new ();
	g_autoptr(LrgMeshData)    empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GCancellable)   cancellable = g_cancellable_new ();
	g_autoptr(GError)         error = NULL;
	gdouble                   progress = 0.0;

	g_assert_null (lrg_sprite_baker_bake (baker, "none", NULL, &error));
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_EMPTY);
	g_clear_error (&error);
	lrg_sprite_baker_set_mesh_data (baker, empty, NULL);
	g_assert_null (lrg_sprite_baker_bake (baker, "empty", NULL, &error));
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_EMPTY);
	g_clear_error (&error);

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	g_object_set (baker, "frame-width", 4u, NULL);
	g_assert_null (lrg_sprite_baker_bake (baker, "tiny", NULL, &error));
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE);
	g_clear_error (&error);
	g_object_set (baker, "frame-width", 0u, "frame-height", 0u, NULL);
	g_assert_null (lrg_sprite_baker_bake (baker, "unknown", NULL, &error));
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE);
	g_clear_error (&error);

	g_object_set (baker, "frame-width", 32u, "frame-height", 32u, NULL);
	g_signal_connect (baker, "progress", G_CALLBACK (on_progress), &progress);
	sheet = lrg_sprite_baker_bake (baker, "fine", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (progress, ==, 1.0);
	g_cancellable_cancel (cancellable);
	g_assert_null (lrg_sprite_baker_bake (baker, "cancelled", cancellable, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
}

static void
test_save (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) loaded = NULL;
	g_autoptr(LrgSpriteSheet) plain = NULL;
	g_autoptr(GrlImage)       image = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-sprite-baker-XXXXXX", NULL);
	g_autofree gchar         *png = g_build_filename (dir, "box.png", NULL);
	g_autofree gchar         *normal = g_build_filename (dir, "box-normal.png", NULL);
	g_autofree gchar         *emissive = g_build_filename (dir, "box-emissive.png", NULL);
	g_autofree gchar         *rsprite = g_build_filename (dir, "box.rsprite", NULL);
	g_autofree gchar         *yaml = g_build_filename (dir, "box.yaml", NULL);
	LrgSpriteAnimation       *clip;
	gint                      pivot_y;

	lrg_sprite_baker_set_pose_func (baker, moving_box, NULL, NULL);
	lrg_sprite_baker_set_directions (baker, 2);
	lrg_sprite_baker_add_clip (baker, "bob", NULL, 4, 8.0f, TRUE);
	lrg_sprite_baker_add_clip (baker, "fall", NULL, 4, 8.0f, FALSE);
	g_object_set (baker, "normal-map", TRUE, "emissive-map", TRUE, NULL);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	lrg_sprite_baker_get_layout (baker, NULL, NULL, NULL, &pivot_y);
	g_assert_true (lrg_sprite_baker_save (baker, sheet, png, rsprite, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_sprite_baker_save (baker, sheet, png, yaml, &error));
	g_assert_no_error (error);
	g_assert_true (g_file_test (normal, G_FILE_TEST_IS_REGULAR));
	g_assert_true (g_file_test (emissive, G_FILE_TEST_IS_REGULAR));

	loaded = lrg_sprite_sheet_new_from_rsprite_file (rsprite, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (loaded), ==, 16);
	g_assert_cmpuint (lrg_sprite_sheet_get_n_clips (loaded), ==, 4);
	g_assert_cmpfloat (lrg_atlas_region_get_pivot_y (lrg_sprite_sheet_get_frame (loaded, 9)), ==, (gfloat) pivot_y);
	clip = lrg_sprite_sheet_get_clip (loaded, "fall-n");
	g_assert_nonnull (clip);
	g_assert_cmpuint (lrg_sprite_animation_get_frame (clip, 0, NULL), ==, 12);
	g_assert_cmpint (lrg_sprite_animation_get_loop_mode (clip), ==, LRG_SPRITE_LOOP_ONCE);

	plain = lrg_sprite_sheet_new_from_file (yaml, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_sprite_sheet_has_animation (plain, "bob-s"));
	g_assert_cmpstr (lrg_sprite_sheet_get_texture_path (plain), ==, "box.png");
	image = grl_image_new_from_file (png);
	g_assert_cmpint (grl_image_get_width (image), ==, 4 * 33 + 1);
	g_assert_cmpint (grl_image_get_height (image), ==, 4 * 33 + 1);

	g_unlink (png);
	g_unlink (normal);
	g_unlink (emissive);
	g_unlink (rsprite);
	g_unlink (yaml);
	g_rmdir (dir);
}

/* ==========================================================================
 * Limits and hostile input
 * ========================================================================== */

/* every direction the baker allows, with a name of its own */
static void
test_many_directions (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GHashTable)     names = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GError)         error = NULL;
	gfloat                    same[LRG_SPRITE_BAKER_MAX_DIRECTIONS] = { 0.0f };
	guint                     pass;
	guint                     i;

	for (pass = 0; pass < 2; pass++)
	{
		g_hash_table_remove_all (names);
		if (pass == 0)
			lrg_sprite_baker_set_directions (baker, LRG_SPRITE_BAKER_MAX_DIRECTIONS);
		else
			lrg_sprite_baker_set_direction_angles (baker, same, LRG_SPRITE_BAKER_MAX_DIRECTIONS);
		for (i = 0; i < LRG_SPRITE_BAKER_MAX_DIRECTIONS; i++)
			g_assert_true (g_hash_table_add (names, lrg_sprite_baker_get_direction_name (baker, i)));
	}
	lrg_sprite_baker_set_directions (baker, LRG_SPRITE_BAKER_MAX_DIRECTIONS);
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, LRG_SPRITE_BAKER_MAX_DIRECTIONS);
}

/* an odd width has one column more on the right: nothing may be cut off left */
static void
test_odd_width (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	guint                     width;

	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	/* the box is 20 pixels wide */
	g_object_set (baker, "pixels-per-unit", 20.0f, "margin", 0u, "pixel-lock", FALSE, NULL);
	for (width = 18; width <= 22; width++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		gint                      x0;
		gint                      y0;
		gint                      x1;
		gint                      y1;

		g_object_set (baker, "frame-width", width, NULL);
		sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
		if (width < 20)
		{
			g_assert_null (sheet);
			g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE);
			continue;
		}
		g_assert_no_error (error);
		g_assert_true (frame_extent (lrg_sprite_baker_get_image (baker), sheet, 0, &x0, &y0, &x1, &y1));
		g_assert_cmpint (x1 + 1 - x0, ==, 20);
	}
}

/* flipbook frames that happen to have as many vertices are not one body
 * that moved */
static void
test_flipbook_lock (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgVoxelModel)  model = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume) column = lrg_voxel_volume_new (4, 4, 4);
	g_autoptr(LrgVoxelVolume) row = lrg_voxel_volume_new (4, 4, 4);
	g_autoptr(GBytes)         first = NULL;
	gint                      part;
	gint                      pass;

	lrg_voxel_volume_fill_box (column, 0, 0, 0, 0, 3, 0, 1);
	lrg_voxel_volume_fill_box (row, 0, 1, 0, 3, 1, 0, 1);
	part = lrg_voxel_model_add_part (model, "part", column, 0, 0, 0);
	lrg_voxel_model_add_part_frame (model, (guint) part, row);
	lrg_sprite_baker_set_voxel_model (baker, model, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_set_pivot (baker, 0.0f, 0.0f, 0.0f);
	lrg_sprite_baker_add_clip (baker, "burn", "frames", 0, 0.0f, TRUE);
	/* pixels that do not divide a voxel evenly */
	g_object_set (baker, "pixels-per-unit", 2.7f / lrg_voxel_model_get_voxel_size (model), "in-place", TRUE, NULL);
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;

		g_object_set (baker, "pixel-lock", pass == 1, NULL);
		sheet = lrg_sprite_baker_bake (baker, "voxels", NULL, &error);
		g_assert_no_error (error);
		if (pass == 0)
			first = trimmed (lrg_sprite_baker_get_image (baker), sheet, 1);
		else
		{
			g_autoptr(GBytes) second = trimmed (lrg_sprite_baker_get_image (baker), sheet, 1);

			g_assert_true (g_bytes_equal (first, second));
		}
	}
}

/* numbers that are none, and too large ones: no crash, the box still shows */
static void
test_bad_numbers (void)
{
	const gfloat              bad[] = { NAN, INFINITY, -INFINITY, 3e38f };
	const gfloat              strange_angles[2] = { 0.0f, NAN };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	guint                     i;

	lrg_sprite_baker_set_directions (baker, 2);
	g_object_set (baker, "bands", 3u, "shadows", TRUE, "normal-map", TRUE, "emissive-map", TRUE, "normal-edges", 40.0f,
	              NULL);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgMeshData)    mesh = rainbow_box ();
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		gfloat                    value[4];
		gfloat                   *glow;
		guint                     v;

		value[0] = value[1] = value[2] = value[3] = bad[i];
		/* a triangle with no place, corners of the box without sense */
		v = lrg_mesh_data_add_vertex (mesh, i < 3 ? bad[i] : 0.1f, 0.0f, 0.0f);
		lrg_mesh_data_add_triangle (mesh, 0, 1, v);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, 16, value);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, 17, value);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, 18, value);
		lrg_mesh_data_add_layer (mesh, "emission", 3, 0.0f);
		glow = lrg_mesh_data_edit_layer (mesh, "emission");
		glow[19 * 3] = bad[i];
		lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
		sheet = lrg_sprite_baker_bake (baker, "bad", NULL, &error);
		g_assert_no_error (error);
		g_assert_cmpint (frame_pixel (lrg_sprite_baker_get_image (baker), sheet, 0, 16, 20)[3], ==, 255);
	}

	/* a model as large as numbers go, and one far too large for its scale */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autoptr(GError)         error = NULL;
		gfloat                    size = i == 0 ? 3e38f : 1e6f;

		lrg_mesh_data_add_vertex (mesh, -size, 0.0f, 0.0f);
		lrg_mesh_data_add_vertex (mesh, size, 0.0f, 0.0f);
		lrg_mesh_data_add_vertex (mesh, 0.0f, size, 0.0f);
		lrg_mesh_data_add_triangle (mesh, 0, 1, 2);
		lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
		g_object_set (baker, "pixels-per-unit", i == 0 ? 0.0f : 100000.0f, NULL);
		sheet = lrg_sprite_baker_bake (baker, "huge", NULL, &error);
		g_assert_null (sheet);
		g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE);
	}

	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*isfinite*");
	lrg_sprite_baker_set_direction_angles (baker, strange_angles, 2);
	g_test_assert_expected_messages ();
	g_assert_cmpfloat (lrg_sprite_baker_get_direction_angle (baker, 1), ==, 180.0f);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*isfinite*");
	lrg_sprite_baker_set_pivot (baker, 0.0f, NAN, 0.0f);
	g_test_assert_expected_messages ();
}

/* a sheet nobody can hold is refused before the model is posed */
static void
test_too_many_frames (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) large = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     calls = 0;

	lrg_sprite_baker_set_pose_func (baker, moving_box, &calls, NULL);
	lrg_sprite_baker_set_directions (baker, 64);
	lrg_sprite_baker_add_clip (baker, "bob", NULL, 4096, 60.0f, TRUE);
	sheet = lrg_sprite_baker_bake (baker, "long", NULL, &error);
	g_assert_null (sheet);
	g_assert_error (error, LRG_SPRITE_BAKER_ERROR, LRG_SPRITE_BAKER_ERROR_SIZE);
	g_assert_cmpuint (calls, ==, 0);
	g_clear_error (&error);

	/* a long animation is not one row wider than any texture */
	lrg_sprite_baker_clear_clips (baker);
	lrg_sprite_baker_set_directions (baker, 1);
	lrg_sprite_baker_add_clip (baker, "bob", NULL, 300, 60.0f, TRUE);
	large = lrg_sprite_baker_bake (baker, "long", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpint (grl_image_get_width (lrg_sprite_baker_get_image (baker)), <=, 1024);
	g_assert_cmpuint (lrg_sprite_sheet_get_animation_frame_count (large, "bob"), ==, 300);
}

static void
meddle (LrgSpriteBaker *baker,
        gdouble         fraction,
        gpointer        user_data)
{
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	guint                 *times = user_data;

	if ((*times)++ > 0)
		return;
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*the source cannot change*");
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*baking*");
	lrg_sprite_baker_clear_clips (baker);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*baking*");
	lrg_sprite_baker_set_directions (baker, 64);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*baking*");
	g_object_set (baker, "supersample", 8u, NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*baking*");
	g_assert_null (lrg_sprite_baker_bake (baker, "again", NULL, NULL));
	g_test_assert_expected_messages ();
}

/* a handler that changes the baker while it works does no harm */
static void
test_reentrancy (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     times = 0;

	lrg_sprite_baker_set_pose_func (baker, moving_box, NULL, NULL);
	lrg_sprite_baker_set_directions (baker, 2);
	lrg_sprite_baker_add_clip (baker, "bob", NULL, 8, 8.0f, TRUE);
	lrg_sprite_baker_add_clip (baker, "march", NULL, 8, 8.0f, TRUE);
	g_signal_connect (baker, "progress", G_CALLBACK (meddle), &times);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (times, >, 1);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 32);
	/* and it can be changed again afterwards */
	lrg_sprite_baker_clear_clips (baker);
	g_assert_true (lrg_sprite_baker_add_clip (baker, "bob", NULL, 2, 8.0f, TRUE));
}

/* holes from a texture's alpha, with the texture read from a material's file */
static void
test_cutout_material (void)
{
	static const guint8       rgba[8] = { 255, 0, 0, 255, 0, 0, 255, 100 };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMaterial)    material = lrg_material_new ();
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-sprite-baker-XXXXXX", NULL);
	g_autofree gchar         *path = g_build_filename (dir, "leaf.png", NULL);
	guint                     i;
	gint                      pass;

	g_assert_true (lrg_screenshot_write_png (path, rgba, 2, 1, 8, &error));
	g_assert_no_error (error);
	for (i = 0; i < 4; i++)
	{
		gfloat uv[2];
		guint  v;

		uv[0] = (i == 1 || i == 2) ? 1.0f : 0.0f;
		uv[1] = i >= 2 ? 0.0f : 1.0f;
		v = lrg_mesh_data_add_vertex (mesh, uv[0] - 0.5f, 1.0f - uv[1], 0.0f);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
	}
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	lrg_material_set_texture_ref (material, LRG_MATERIAL_SLOT_ALBEDO, path);
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_slot_material (baker, 0, material);
	lrg_sprite_baker_set_directions (baker, 1);
	/* opaque: all of it; cut out at a half: the red half */
	for (pass = 0; pass < 2; pass++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		const guint8             *right;

		lrg_material_set_blend_mode (material, pass == 0 ? LRG_MATERIAL_BLEND_OPAQUE : LRG_MATERIAL_BLEND_CUTOUT);
		lrg_material_set_alpha_cutoff (material, 0.5f);
		sheet = lrg_sprite_baker_bake (baker, "leaf", NULL, &error);
		g_assert_no_error (error);
		assert_near (frame_pixel (lrg_sprite_baker_get_image (baker), sheet, 0, 10, 20), 255, 0, 0);
		right = frame_pixel (lrg_sprite_baker_get_image (baker), sheet, 0, 22, 20);
		if (pass == 0)
			assert_near (right, 0, 0, 255);
		else
			g_assert_cmpint (right[3], ==, 0);
	}
	g_unlink (path);
	g_rmdir (dir);
}

/* the image is named as seen from the sheet's folder */
static void
test_save_elsewhere (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgSpriteSheet) loaded = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-sprite-baker-XXXXXX", NULL);
	g_autofree gchar         *images = g_build_filename (dir, "images", NULL);
	g_autofree gchar         *sheets = g_build_filename (dir, "sheets", NULL);
	g_autofree gchar         *png = g_build_filename (images, "box.png", NULL);
	g_autofree gchar         *rsprite = g_build_filename (sheets, "box.rsprite", NULL);

	g_assert_cmpint (g_mkdir (images, 0755), ==, 0);
	g_assert_cmpint (g_mkdir (sheets, 0755), ==, 0);
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_sprite_baker_save (baker, sheet, png, rsprite, &error));
	g_assert_no_error (error);
	loaded = lrg_sprite_sheet_new_from_rsprite_file (rsprite, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_sprite_sheet_get_texture_path (loaded), ==, "../images/box.png");
	g_unlink (png);
	g_unlink (rsprite);
	g_rmdir (images);
	g_rmdir (sheets);
	g_rmdir (dir);
}

/* a wall two units wide with a texture in hero.png beside the file */
static const gchar hero_gltf[] =
	"{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"mesh\":0}],"
	"\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":2,\"material\":0}]}],"
	"\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}],"
	"\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"hero.png\"}],"
	"\"buffers\":[{\"byteLength\":92,\"uri\":\"data:application/octet-stream;base64,"
	"AACAvwAAAAAAAAAAAACAPwAAAAAAAAAAAACAPwAAAEAAAAAAAACAvwAAAEAAAAAAAAAAAAAAgD8AAIA/"
	"AACAPwAAgD8AAAAAAAAAAAAAAAAAAAEAAgAAAAIAAwA=\"}],"
	"\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},"
	"{\"buffer\":0,\"byteOffset\":48,\"byteLength\":32},{\"buffer\":0,\"byteOffset\":80,\"byteLength\":12}],"
	"\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,\"type\":\"VEC3\",\"min\":[-1,0,0],\"max\":[1,2,0]},"
	"{\"bufferView\":1,\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},"
	"{\"bufferView\":2,\"componentType\":5123,\"count\":6,\"type\":\"SCALAR\"}]}";

static gchar *
contents (const gchar *path)
{
	gchar             *data = NULL;
	gsize              size = 0;
	g_autoptr(GError)  error = NULL;
	gchar             *sum;

	g_file_get_contents (path, &data, &size, &error);
	g_assert_no_error (error);
	sum = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) data, size);
	g_free (data);
	return sum;
}

/* hero.gltf reads hero.png: baked to hero.rsprite, the sheet must go to
 * another file, the same one each time */
static void
test_keeps_texture (void)
{
	static const gchar *const files[] = {
		"hero.gltf", "hero.png", "hero.rsprite", "hero-sheet.png", "hero-sheet-2.png", "hero-sheet-2-normal.png",
		"hero-sheet-normal.png"
	};
	const GrlColor            red = { 255, 0, 0, 255 };
	const GrlColor            green = { 0, 255, 0, 255 };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(GrlImage)       texture = grl_image_new_color (8, 8, &red);
	g_autoptr(GrlImage)       other = grl_image_new_color (4, 4, &green);
	g_autoptr(LrgSpriteSheet) loaded = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-sprite-baker-XXXXXX", NULL);
	g_autofree gchar         *model = g_build_filename (dir, files[0], NULL);
	g_autofree gchar         *png = g_build_filename (dir, files[1], NULL);
	g_autofree gchar         *rsprite = g_build_filename (dir, files[2], NULL);
	g_autofree gchar         *sheet_png = g_build_filename (dir, files[3], NULL);
	g_autofree gchar         *second_png = g_build_filename (dir, files[4], NULL);
	g_autofree gchar         *normal = g_build_filename (dir, files[6], NULL);
	g_autofree gchar         *before = NULL;
	g_autofree gchar         *foreign = NULL;
	guint                     round;
	guint                     i;

	g_assert_true (g_file_set_contents (model, hero_gltf, -1, NULL));
	g_assert_true (grl_image_export (texture, png));
	before = contents (png);
	lrg_sprite_baker_set_directions (baker, 1);
	for (round = 0; round < 3; round++)
	{
		g_autoptr(LrgSpriteSheet) sheet = NULL;
		g_autofree gchar         *after = NULL;
		const guint8             *p;

		g_assert_true (lrg_sprite_baker_set_model_file (baker, model, &error));
		g_assert_no_error (error);
		sheet = lrg_sprite_baker_bake (baker, "hero", NULL, &error);
		g_assert_no_error (error);
		g_assert_null (lrg_sprite_baker_get_warnings (baker)[0]);
		p = frame_pixel (lrg_sprite_baker_get_image (baker), sheet, 0, 16, 16);
		g_assert_cmpint (p[0], >, p[1] + 60);

		/* asked for by name it is refused, with nothing written */
		g_assert_false (lrg_sprite_baker_save (baker, sheet, png, rsprite, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS);
		g_clear_error (&error);
		g_assert_null (lrg_sprite_baker_get_image_path (baker));

		g_assert_true (lrg_sprite_baker_save (baker, sheet, NULL, rsprite, &error));
		g_assert_no_error (error);
		g_assert_cmpstr (lrg_sprite_baker_get_image_path (baker), ==, sheet_png);
		after = contents (png);
		g_assert_cmpstr (after, ==, before);
		g_assert_false (g_file_test (second_png, G_FILE_TEST_EXISTS));
	}
	loaded = lrg_sprite_sheet_new_from_rsprite_file (rsprite, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_sprite_sheet_get_texture_path (loaded), ==, "hero-sheet.png");

	/* somebody's hero-sheet-normal.png is in the way of the normals */
	g_assert_true (grl_image_export (other, normal));
	foreign = contents (normal);
	g_object_set (baker, "normal-map", TRUE, NULL);
	{
		g_autoptr(LrgSpriteSheet) sheet = lrg_sprite_baker_bake (baker, "hero", NULL, &error);
		g_autofree gchar         *after = NULL;

		g_assert_no_error (error);
		g_assert_false (lrg_sprite_baker_save (baker, sheet, sheet_png, rsprite, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS);
		g_clear_error (&error);
		g_assert_true (lrg_sprite_baker_save (baker, sheet, NULL, rsprite, &error));
		g_assert_no_error (error);
		g_assert_cmpstr (lrg_sprite_baker_get_image_path (baker), ==, second_png);
		g_assert_nonnull (lrg_sprite_baker_get_normal_image_path (baker));
		g_assert_null (lrg_sprite_baker_get_emissive_image_path (baker));
		after = contents (normal);
		g_assert_cmpstr (after, ==, foreign);
	}

	for (i = 0; i < G_N_ELEMENTS (files); i++)
	{
		g_autofree gchar *path = g_build_filename (dir, files[i], NULL);

		g_unlink (path);
	}
	g_assert_cmpint (g_rmdir (dir), ==, 0);
}

/* a texture that is not there does not go unnoticed */
static void
test_missing_texture (void)
{
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(LrgMeshData)    mesh = rainbow_box ();
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *dir = g_dir_make_tmp ("lrg-sprite-baker-XXXXXX", NULL);
	g_autofree gchar         *model = g_build_filename (dir, "hero.gltf", NULL);
	const gchar *const       *warnings;

	g_assert_true (g_file_set_contents (model, hero_gltf, -1, NULL));
	g_assert_true (lrg_sprite_baker_set_model_file (baker, model, &error));
	g_assert_no_error (error);
	g_assert_null (lrg_sprite_baker_get_warnings (baker)[0]);
	g_test_expect_message ("Libregnum-Atlas", G_LOG_LEVEL_WARNING, "*texture*hero.png*");
	sheet = lrg_sprite_baker_bake (baker, "hero", NULL, &error);
	g_test_assert_expected_messages ();
	g_assert_no_error (error);
	g_assert_nonnull (sheet);
	warnings = lrg_sprite_baker_get_warnings (baker);
	g_assert_cmpuint (g_strv_length ((gchar **) warnings), ==, 1);
	g_assert_nonnull (strstr (warnings[0], "hero.png"));

	/* a model that has all it needs says nothing */
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	g_clear_object (&sheet);
	sheet = lrg_sprite_baker_bake (baker, "box", NULL, &error);
	g_assert_no_error (error);
	g_assert_null (lrg_sprite_baker_get_warnings (baker)[0]);
	g_unlink (model);
	g_rmdir (dir);
}

/* A speck between three equal pixels goes, on whichever side the fourth,
 * different one lies. */
static void
test_clean_colors (void)
{
	static const gint         sides[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	g_autoptr(LrgSpriteBaker) baker = plain_baker ();
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	g_autoptr(GError)         error = NULL;
	const guint8             *px;
	const guint8             *plain = NULL;
	gsize                     size = 0;
	gsize                     i;
	gint                      x;
	gint                      y;

	for (y = 0; y < 5; y++)
		for (x = 0; x < 20; x++)
		{
			gint   cx = x / 5 * 5 + 2;
			gint   side = x / 5;
			gfloat level = 0.5f;
			gfloat color[4];
			guint  v[4];
			gint   k;

			if (x == cx && y == 2)
				level = 0.53f;
			else if (x == cx + sides[side][0] && y == 2 + sides[side][1])
				level = 0.47f;
			color[0] = color[1] = color[2] = level;
			color[3] = 1.0f;
			lrg_mesh_data_color_from_srgb (color, color);
			for (k = 0; k < 4; k++)
			{
				static const gfloat normal[3] = { 0.0f, 0.0f, 1.0f };

				v[k] = lrg_mesh_data_add_vertex (mesh, (gfloat) (x + (k == 1 || k == 2)), (gfloat) (y + (k >= 2)), 0.0f);
				lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_NORMAL, v[k], normal);
				lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, v[k], color);
			}
			lrg_mesh_data_add_quad (mesh, v[0], v[1], v[2], v[3]);
		}
	lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
	lrg_sprite_baker_set_directions (baker, 1);
	g_object_set (baker, "pixels-per-unit", 1.0f, NULL);
	sheet = lrg_sprite_baker_bake (baker, "wall", NULL, &error);
	g_assert_no_error (error);
	px = grl_image_get_pixels (lrg_sprite_baker_get_image (baker), &size);
	for (i = 0; i < size; i += 4)
	{
		if (px[i + 3] == 0)
			continue;
		if (plain == NULL)
			plain = px + i;
		g_assert_cmpmem (px + i, 4, plain, 4);
	}
	g_assert_nonnull (plain);
}

typedef struct
{
	GCancellable *cancellable;
	gdouble       at;
	gdouble       last;
} Stopper;

static void
stop_at (LrgSpriteBaker *baker,
         gdouble         fraction,
         gpointer        user_data)
{
	Stopper *stopper = user_data;

	stopper->last = fraction;
	if (fraction >= stopper->at)
		g_cancellable_cancel (stopper->cancellable);
}

/* it stops wherever it is, not only while it draws */
static void
test_cancel (void)
{
	static const gdouble moments[] = { 0.0, 0.05, 0.3, 0.7, 0.85 };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (moments); i++)
	{
		g_autoptr(LrgSpriteBaker) baker = plain_baker ();
		g_autoptr(LrgMeshData)    mesh = rainbow_box ();
		g_autoptr(GCancellable)   cancellable = g_cancellable_new ();
		g_autoptr(GError)         error = NULL;
		Stopper                   stopper = { cancellable, moments[i], 0.0 };

		lrg_sprite_baker_set_mesh_data (baker, mesh, NULL);
		lrg_sprite_baker_set_directions (baker, 8);
		lrg_sprite_baker_add_clip (baker, "bob", NULL, 6, 6.0f, TRUE);
		lrg_sprite_baker_set_pose_func (baker, moving_box, NULL, NULL);
		g_object_set (baker, "bands", 3u, "palette-size", 8u, NULL);
		g_signal_connect (baker, "progress", G_CALLBACK (stop_at), &stopper);
		g_assert_null (lrg_sprite_baker_bake (baker, "box", cancellable, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
		g_assert_null (lrg_sprite_baker_get_image (baker));
		g_assert_cmpfloat (stopper.last, <, 1.0);
		/* it says so soon */
		g_assert_cmpfloat (stopper.last, <=, moments[i] + 0.25);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/sprite-baker/directions", test_directions);
	g_test_add_func ("/sprite-baker/sides", test_sides);
	g_test_add_func ("/sprite-baker/scale", test_scale);
	g_test_add_func ("/sprite-baker/bands", test_bands);
	g_test_add_func ("/sprite-baker/dither", test_dither);
	g_test_add_func ("/sprite-baker/representative-color", test_representative_color);
	g_test_add_func ("/sprite-baker/outline", test_outline);
	g_test_add_func ("/sprite-baker/palette", test_palette);
	g_test_add_func ("/sprite-baker/motion", test_motion);
	g_test_add_func ("/sprite-baker/in-place", test_in_place);
	g_test_add_func ("/sprite-baker/snap-details", test_snap_details);
	g_test_add_func ("/sprite-baker/stabilize", test_stabilize);
	g_test_add_func ("/sprite-baker/skeleton", test_skeleton);
	g_test_add_func ("/sprite-baker/voxels", test_voxels);
	g_test_add_func ("/sprite-baker/entity", test_entity);
	g_test_add_func ("/sprite-baker/gltf", test_gltf);
	g_test_add_func ("/sprite-baker/model", test_model);
	g_test_add_func ("/sprite-baker/priority", test_priority);
	g_test_add_func ("/sprite-baker/normals", test_normals);
	g_test_add_func ("/sprite-baker/shadows", test_shadows);
	g_test_add_func ("/sprite-baker/threads", test_threads);
	g_test_add_func ("/sprite-baker/errors", test_errors);
	g_test_add_func ("/sprite-baker/save", test_save);
	g_test_add_func ("/sprite-baker/many-directions", test_many_directions);
	g_test_add_func ("/sprite-baker/odd-width", test_odd_width);
	g_test_add_func ("/sprite-baker/flipbook-lock", test_flipbook_lock);
	g_test_add_func ("/sprite-baker/bad-numbers", test_bad_numbers);
	g_test_add_func ("/sprite-baker/too-many-frames", test_too_many_frames);
	g_test_add_func ("/sprite-baker/reentrancy", test_reentrancy);
	g_test_add_func ("/sprite-baker/cutout-material", test_cutout_material);
	g_test_add_func ("/sprite-baker/save-elsewhere", test_save_elsewhere);
	g_test_add_func ("/sprite-baker/keeps-texture", test_keeps_texture);
	g_test_add_func ("/sprite-baker/missing-texture", test_missing_texture);
	g_test_add_func ("/sprite-baker/clean-colors", test_clean_colors);
	g_test_add_func ("/sprite-baker/cancel", test_cancel);
	return g_test_run ();
}
