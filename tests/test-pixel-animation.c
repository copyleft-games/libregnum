/* test-pixel-animation.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPixelAnimation (frames, linked cels, tags, slices, onion skin) and the
 * Aseprite reader and writer: round trips, files built by hand from the
 * specification, truncated and hostile input.  No display needed.
 */

#include <libregnum.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

static const GrlColor RED   = { 255, 0, 0, 255 };
static const GrlColor GREEN = { 0, 255, 0, 255 };
static const GrlColor BLUE  = { 0, 0, 255, 255 };

static void
assert_pixel (GrlImage *image, gint x, gint y, guint r, guint g, guint b, guint a)
{
	const guint8 *p = grl_image_get_pixels (image, NULL) + (y * grl_image_get_width (image) + x) * 4;

	g_assert_cmpuint (p[3], ==, a);
	if (a == 0)
		return;
	g_assert_cmpuint (p[0], ==, r);
	g_assert_cmpuint (p[1], ==, g);
	g_assert_cmpuint (p[2], ==, b);
}

static void
dot (LrgPixelAnimation *a, gint x, gint y, const GrlColor *color)
{
	g_autoptr(LrgPixelPainter) p = lrg_pixel_painter_new (lrg_pixel_animation_get_document (a));

	lrg_pixel_painter_set_color (p, color);
	lrg_pixel_painter_draw_line (p, x, y, x, y);
}

static void
test_frames (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 4);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(GrlImage) flat = NULL;

	dot (a, 0, 0, &RED);
	g_assert_cmpint (lrg_pixel_animation_add_frame (a, -1, -1, FALSE), ==, 1);
	g_assert_cmpint (lrg_pixel_animation_add_frame (a, -1, 0, FALSE), ==, 2);
	g_assert_cmpint (lrg_pixel_animation_add_frame (a, -1, 7, FALSE), ==, -1);
	g_assert_cmpuint (lrg_pixel_animation_get_n_frames (a), ==, 3);

	g_assert_true (lrg_pixel_animation_set_current_frame (a, 1));
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 0, 0, 0, 0);
	dot (a, 1, 1, &GREEN);
	g_assert_true (lrg_pixel_animation_set_current_frame (a, 2));
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 255, 0, 0, 255);
	dot (a, 2, 2, &BLUE);
	g_assert_true (lrg_pixel_animation_set_current_frame (a, 0));
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 255, 0, 0, 255);
	assert_pixel (lrg_image_document_flatten (doc), 2, 2, 0, 0, 0, 0);
	flat = lrg_pixel_animation_flatten_frame (a, 1);
	assert_pixel (flat, 1, 1, 0, 255, 0, 255);
	assert_pixel (flat, 0, 0, 0, 0, 0, 0);

	/* every frame has its own undo steps */
	g_assert_true (lrg_image_document_undo (doc));
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 0, 0, 0, 0);
	g_assert_false (lrg_image_document_undo (doc));
	lrg_pixel_animation_set_current_frame (a, 1);
	g_assert_true (lrg_image_document_undo (doc));
	g_assert_true (lrg_image_document_redo (doc));
	assert_pixel (lrg_image_document_flatten (doc), 1, 1, 0, 255, 0, 255);
	lrg_pixel_animation_set_current_frame (a, 0);
	g_assert_true (lrg_image_document_redo (doc));
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 255, 0, 0, 255);

	/* moving and removing keep the shown picture */
	g_assert_true (lrg_pixel_animation_move_frame (a, 0, 2));
	g_assert_cmpuint (lrg_pixel_animation_get_current_frame (a), ==, 2);
	g_assert_true (lrg_pixel_animation_remove_frame (a, 0));
	g_assert_cmpuint (lrg_pixel_animation_get_current_frame (a), ==, 1);
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 255, 0, 0, 255);
	g_assert_true (lrg_pixel_animation_remove_frame (a, 1));
	assert_pixel (lrg_image_document_flatten (doc), 2, 2, 0, 0, 255, 255);
	g_assert_false (lrg_pixel_animation_remove_frame (a, 0));
}

static void
test_layers (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 4);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(GrlImage) flat = NULL;
	guint top;

	/* layers changed on the document keep their cels */
	dot (a, 0, 0, &RED);
	lrg_pixel_animation_add_frame (a, -1, 0, FALSE);
	top = lrg_image_document_add_layer (doc, "Top");
	dot (a, 0, 0, &GREEN);
	lrg_pixel_animation_set_current_frame (a, 1);
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 255, 0, 0, 255);
	g_assert_true (lrg_image_document_move_layer (doc, top, 0));
	lrg_pixel_animation_set_current_frame (a, 0);
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 255, 0, 0, 255);
	g_assert_true (lrg_image_document_remove_layer (doc, 1));
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 0, 255, 0, 255);
	lrg_pixel_animation_set_current_frame (a, 1);
	flat = lrg_pixel_animation_flatten_frame (a, 0);
	assert_pixel (flat, 0, 0, 0, 255, 0, 255);
}

static void
test_cels (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 4);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(GrlImage) patch = grl_image_new_color (3, 2, &RED);
	g_autoptr(GrlImage) cel = NULL;
	g_autoptr(GrlImage) flat = NULL;
	g_autoptr(GrlImage) far = NULL;
	gint x;
	gint y;

	g_assert_cmpint (lrg_pixel_animation_get_cel_link (a, 0, 0), ==, -1);
	dot (a, 1, 2, &RED);
	lrg_pixel_animation_add_frame (a, -1, 0, TRUE);
	lrg_pixel_animation_add_frame (a, -1, 0, TRUE);
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (a, 0, 2), ==, 0);
	/* drawing on a linked cel shows in every frame it is in */
	lrg_pixel_animation_set_current_frame (a, 1);
	dot (a, 3, 3, &GREEN);
	flat = lrg_pixel_animation_flatten_frame (a, 0);
	assert_pixel (flat, 3, 3, 0, 255, 0, 255);
	g_assert_true (lrg_pixel_animation_unlink_cel (a, 0, 1));
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (a, 0, 1), ==, 1);
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (a, 0, 2), ==, 0);
	g_assert_true (lrg_pixel_animation_link_cel (a, 0, 1, 2));
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (a, 0, 1), ==, 0);

	/* margins are cut; what hangs over the edge is kept */
	cel = lrg_pixel_animation_get_cel_image (a, 0, 0, &x, &y);
	g_assert_cmpint (x, ==, 1);
	g_assert_cmpint (y, ==, 2);
	g_assert_cmpint (grl_image_get_width (cel), ==, 3);
	g_assert_cmpint (grl_image_get_height (cel), ==, 2);
	g_assert_true (lrg_pixel_animation_set_cel_image (a, 0, 1, patch, -2, 3));
	assert_pixel (lrg_image_document_flatten (doc), 0, 3, 255, 0, 0, 255);
	dot (a, 3, 0, &BLUE);
	lrg_pixel_animation_set_current_frame (a, 0);
	far = lrg_pixel_animation_get_cel_image (a, 0, 1, &x, &y);
	g_assert_cmpint (x, ==, -2);
	g_assert_cmpint (y, ==, 0);
	g_assert_cmpint (grl_image_get_height (far), ==, 5);
	/* far outside: not shown, not lost */
	g_clear_object (&far);
	lrg_pixel_animation_unlink_cel (a, 0, 1);
	lrg_pixel_animation_set_cel_image (a, 0, 1, patch, -30000, 30000);
	lrg_pixel_animation_set_current_frame (a, 1);
	lrg_pixel_animation_set_current_frame (a, 0);
	far = lrg_pixel_animation_get_cel_image (a, 0, 1, &x, &y);
	g_assert_nonnull (far);
	g_assert_cmpint (x, ==, -30000);

	/* opacity and order */
	{
		guint top = lrg_image_document_add_layer (doc, "Top");
		g_autoptr(GrlImage) blue = grl_image_new_color (4, 4, &BLUE);
		g_autoptr(GrlImage) red = grl_image_new_color (4, 4, &RED);
		g_autoptr(GrlImage) over = NULL;
		g_autoptr(GrlImage) under = NULL;

		lrg_pixel_animation_set_cel_image (a, 0, 0, red, 0, 0);
		lrg_pixel_animation_set_cel_image (a, top, 0, blue, 0, 0);
		lrg_pixel_animation_set_cel_opacity (a, top, 0, 0.5f);
		g_assert_cmpfloat (lrg_pixel_animation_get_cel_opacity (a, top, 0), ==, 0.5f);
		over = lrg_pixel_animation_flatten_frame (a, 0);
		assert_pixel (over, 0, 0, 127, 0, 128, 255);
		/* the live document agrees */
		assert_pixel (lrg_image_document_flatten (doc), 0, 0, 127, 0, 128, 255);
		lrg_pixel_animation_set_cel_z_index (a, top, 0, -2);
		under = lrg_pixel_animation_flatten_frame (a, 0);
		assert_pixel (under, 0, 0, 255, 0, 0, 255);
		g_assert_cmpint (lrg_pixel_animation_get_cel_z_index (a, top, 0), ==, -2);
	}
}

static void
test_resize (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 4);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	LrgPixelSliceKey key;
	g_autoptr(GrlImage) flat = NULL;

	memset (&key, 0, sizeof key);
	key.width = key.height = 2;
	dot (a, 0, 0, &RED);
	lrg_pixel_animation_add_slice (a, "box", &key);
	lrg_pixel_animation_add_frame (a, -1, 0, TRUE);
	lrg_pixel_animation_resize_canvas (a, 8, 6, 2, 1);
	g_assert_cmpint (lrg_image_document_get_width (doc), ==, 8);
	assert_pixel (lrg_image_document_flatten (doc), 2, 1, 255, 0, 0, 255);
	/* the shared cel moved once */
	flat = lrg_pixel_animation_flatten_frame (a, 1);
	g_assert_cmpint (grl_image_get_height (flat), ==, 6);
	assert_pixel (flat, 2, 1, 255, 0, 0, 255);
	g_assert_true (lrg_pixel_animation_get_slice (a, 0, 1, &key));
	g_assert_cmpint (key.x, ==, 2);
	dot (a, 7, 5, &GREEN);
	assert_pixel (lrg_image_document_flatten (doc), 7, 5, 0, 255, 0, 255);
}

static void
test_tags (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (2, 2);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	static const guint want[4][6] = {
		{ 1, 2, 3, 4, 0, 0 }, { 4, 3, 2, 1, 0, 0 }, { 1, 2, 3, 4, 3, 2 }, { 4, 3, 2, 1, 2, 3 }
	};
	guint first;
	guint last;
	guint d;
	guint i;

	for (i = 0; i < 5; i++)
		lrg_pixel_animation_add_frame (a, -1, -1, FALSE);
	g_assert_cmpint (lrg_pixel_animation_add_tag (a, "x", 3, 2, LRG_PIXEL_TAG_FORWARD, 0), ==, -1);
	g_assert_cmpint (lrg_pixel_animation_add_tag (a, "x", 3, 6, LRG_PIXEL_TAG_FORWARD, 0), ==, -1);
	for (d = 0; d < 4; d++)
	{
		gint tag = lrg_pixel_animation_add_tag (a, "walk", 1, 4, (LrgPixelTagDirection) d, 0);
		g_autofree guint *frames = NULL;
		guint n;

		frames = lrg_pixel_animation_get_tag_frames (a, (guint) tag, &n);
		g_assert_cmpuint (n, ==, d < 2 ? 4 : 6);
		for (i = 0; i < n; i++)
			g_assert_cmpuint (frames[i], ==, want[d][i]);
	}
	g_assert_cmpint (lrg_pixel_animation_find_tag (a, "walk"), ==, 0);
	/* tags follow inserted and removed frames */
	lrg_pixel_animation_add_frame (a, 0, -1, FALSE);
	lrg_pixel_animation_add_frame (a, 4, -1, FALSE);
	lrg_pixel_animation_get_tag (a, 0, &first, &last, NULL, NULL);
	g_assert_cmpuint (first, ==, 2);
	g_assert_cmpuint (last, ==, 6);
	lrg_pixel_animation_remove_frame (a, 6);
	lrg_pixel_animation_remove_frame (a, 2);
	lrg_pixel_animation_get_tag (a, 0, &first, &last, NULL, NULL);
	g_assert_cmpuint (first, ==, 2);
	g_assert_cmpuint (last, ==, 4);
	for (i = 0; i < 3; i++)
		lrg_pixel_animation_remove_frame (a, 2);
	g_assert_cmpuint (lrg_pixel_animation_get_n_tags (a), ==, 0);
}

static void
test_slices (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (16, 16);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	LrgPixelSliceKey key;
	LrgPixelSliceKey got;
	gint slice;
	guint i;

	for (i = 0; i < 4; i++)
		lrg_pixel_animation_add_frame (a, -1, -1, FALSE);
	memset (&key, 0, sizeof key);
	key.width = 4;
	key.height = 5;
	slice = lrg_pixel_animation_add_slice (a, "hit", &key);
	key.frame = 3;
	key.x = 9;
	lrg_pixel_animation_set_slice_key (a, (guint) slice, &key);
	g_assert_true (lrg_pixel_animation_get_slice (a, 0, 2, &got));
	g_assert_cmpint (got.x, ==, 0);
	g_assert_true (lrg_pixel_animation_get_slice (a, 0, 4, &got));
	g_assert_cmpint (got.x, ==, 9);
	/* a removed frame's value moves to the next one */
	lrg_pixel_animation_remove_frame (a, 3);
	g_assert_true (lrg_pixel_animation_get_slice (a, 0, 3, &got));
	g_assert_cmpint (got.x, ==, 9);
	g_assert_true (lrg_pixel_animation_get_slice (a, 0, 2, &got));
	g_assert_cmpint (got.x, ==, 0);
	g_assert_false (lrg_pixel_animation_get_slice (a, 1, 0, &got));
	g_assert_true (lrg_pixel_animation_remove_slice (a, 0));
	g_assert_cmpuint (lrg_pixel_animation_get_n_slices (a), ==, 0);
}

/* steps kept for a hidden frame must not land on another layer */
static void
test_undo_removed_layer (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (2, 1);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);

	lrg_image_document_add_layer (doc, "middle");
	dot (a, 0, 0, &RED);
	lrg_image_document_add_layer (doc, "top");
	lrg_pixel_animation_add_frame (a, -1, 0, FALSE);
	lrg_pixel_animation_set_current_frame (a, 1);
	g_assert_true (lrg_image_document_remove_layer (doc, 1));
	lrg_image_document_set_active_index (doc, 1);
	lrg_pixel_animation_set_current_frame (a, 0);
	lrg_image_document_fill_active (doc, &GREEN);
	g_assert_false (lrg_image_document_undo (doc));
	assert_pixel (lrg_image_document_flatten (doc), 0, 0, 0, 255, 0, 255);
}

/* whatever a slice is set to, the file written can be read again */
static void
test_far_slices (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 4);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(LrgPixelAnimation) b = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GError) error = NULL;
	LrgPixelSliceKey key;
	guint i;

	memset (&key, 0, sizeof key);
	key.width = G_MAXINT;
	key.height = 2;
	key.x = G_MININT;
	lrg_pixel_animation_add_slice (a, "far", &key);
	for (i = 0; i < 3; i++)
		lrg_pixel_animation_resize_canvas (a, 4, 4, G_MININT, G_MAXINT);
	bytes = lrg_pixel_animation_to_aseprite (a, &error);
	g_assert_no_error (error);
	b = lrg_pixel_animation_new_from_aseprite (bytes, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_pixel_animation_get_slice (b, 0, 0, &key));
	g_assert_cmpint (key.height, ==, 2);
}

/* keys set in any order end up by frame, and setting one again replaces it */
static void
test_slice_key_order (void)
{
	static const guint order[] = { 3, 1, 4, 2, 3, 0 };
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 4);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	LrgPixelSliceKey key;
	guint i;

	memset (&key, 0, sizeof key);
	key.width = key.height = 1;
	lrg_pixel_animation_add_slice (a, "s", &key);
	for (i = 0; i < 4; i++)
		lrg_pixel_animation_add_frame (a, -1, -1, FALSE);
	for (i = 0; i < G_N_ELEMENTS (order); i++)
	{
		key.frame = order[i];
		key.x = (gint) (order[i] * 10 + i);
		lrg_pixel_animation_set_slice_key (a, 0, &key);
	}
	for (i = 0; i < 5; i++)
	{
		static const gint want[] = { 5, 11, 23, 34, 42 };

		g_assert_true (lrg_pixel_animation_get_slice (a, 0, i, &key));
		g_assert_cmpuint (key.frame, ==, i);
		g_assert_cmpint (key.x, ==, want[i]);
	}
}

static void
test_ase_blend_over_clear (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (2, 1);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(LrgPixelAnimation) b = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GrlImage) flat = NULL;

	dot (a, 0, 0, &GREEN);
	lrg_image_layer_set_blend_mode (lrg_image_document_get_layer (doc, 0), GRL_IMAGE_BLEND_MULTIPLY);
	bytes = lrg_pixel_animation_to_aseprite (a, NULL);
	b = lrg_pixel_animation_new_from_aseprite (bytes, NULL);
	g_assert_nonnull (b);
	/* Aseprite shows the layer; the shown document and a flattened frame do too */
	flat = lrg_pixel_animation_flatten_frame (b, 0);
	assert_pixel (flat, 0, 0, 0, 255, 0, 255);
	assert_pixel (lrg_image_document_flatten (lrg_pixel_animation_get_document (b)), 0, 0,
	              0, 255, 0, 255);
}

static void
test_onion (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (3, 1);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(GrlImage) skin = NULL;
	GrlColor white = { 255, 255, 255, 255 };
	const guint8 *px;

	dot (a, 0, 0, &white);
	lrg_pixel_animation_add_frame (a, -1, -1, FALSE);
	lrg_pixel_animation_set_current_frame (a, 1);
	dot (a, 1, 0, &white);
	lrg_pixel_animation_add_frame (a, -1, -1, FALSE);
	lrg_pixel_animation_set_current_frame (a, 2);
	dot (a, 2, 0, &white);
	skin = lrg_pixel_animation_render_onion_skin (a, 1, 5, 5, 0.5f, &RED, &BLUE);
	px = grl_image_get_pixels (skin, NULL);
	g_assert_cmpuint (px[0], ==, 255);
	g_assert_cmpuint (px[1], ==, 85);
	g_assert_cmpuint (px[3], ==, 128);
	assert_pixel (skin, 1, 0, 255, 255, 255, 255);
	g_assert_cmpuint (px[10], ==, 255);
	g_assert_cmpuint (px[8], ==, 85);
	g_assert_null (lrg_pixel_animation_render_onion_skin (a, 3, 1, 1, 0.5f, NULL, NULL));
}

static void
test_sprite_sheet (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (4, 4);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(LrgSpriteSheetBuilder) builder = lrg_sprite_sheet_builder_new ();
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgSpriteSheet) sheet = NULL;
	LrgSpriteAnimation *clip;

	dot (a, 0, 0, &RED);
	lrg_pixel_animation_add_frame (a, -1, 0, FALSE);
	lrg_pixel_animation_add_frame (a, -1, 0, FALSE);
	lrg_pixel_animation_set_frame_duration (a, 1, 250);
	lrg_pixel_animation_add_tag (a, "idle", 1, 2, LRG_PIXEL_TAG_REVERSE, 0);
	lrg_pixel_animation_add_tag (a, "hop", 0, 2, LRG_PIXEL_TAG_PING_PONG, 2);
	sheet = lrg_pixel_animation_build_sprite_sheet (a, builder, "hero", &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_sprite_sheet_get_frame_count (sheet), ==, 3);
	g_assert_nonnull (lrg_sprite_sheet_builder_get_image (builder));
	clip = lrg_sprite_sheet_get_clip (sheet, "idle");
	g_assert_nonnull (clip);
	g_assert_cmpuint (lrg_sprite_animation_get_frame (clip, 0, NULL), ==, 2);
	g_assert_cmpfloat_with_epsilon (lrg_sprite_animation_get_frame_duration (clip, 1), 0.25f, 1e-5f);
	clip = lrg_sprite_sheet_get_clip (sheet, "hop");
	/* there and back: 0 1 2 1 0 */
	g_assert_cmpuint (lrg_sprite_animation_get_n_frames (clip), ==, 5);
	g_assert_cmpuint (lrg_sprite_animation_get_frame (clip, 2, NULL), ==, 2);
	g_assert_cmpuint (lrg_sprite_animation_get_frame (clip, 4, NULL), ==, 0);
	g_assert_cmpint (lrg_sprite_animation_get_loop_mode (clip), ==, LRG_SPRITE_LOOP_ONCE);
}

/* ==========================================================================
 * Aseprite
 * ========================================================================== */

/* something with every feature the format shares with the animation */
static LrgPixelAnimation *
make_artwork (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (12, 9);
	LrgPixelAnimation *a = lrg_pixel_animation_new (doc);
	g_autoptr(GrlImage) patch = grl_image_new_color (3, 2, &GREEN);
	g_autoptr(LrgPalette) palette = lrg_palette_new_builtin ("teletext", NULL);
	GrlColor pink = { 200, 100, 150, 255 };
	GrlColor grey = { 90, 90, 90, 255 };
	LrgPixelSliceKey key;
	LrgImageLayer *layer;
	guint arm;
	guint light;

	lrg_image_document_fill_active (doc, &BLUE);
	lrg_image_layer_set_name (lrg_image_document_get_layer (doc, 0), "Bäckground");
	arm = lrg_image_document_add_layer (doc, "arm");
	light = lrg_image_document_add_layer (doc, "light");
	lrg_pixel_animation_set_layer_group (a, arm, "body/limbs");
	lrg_pixel_animation_set_layer_group (a, light, "body");
	layer = lrg_image_document_get_layer (doc, light);
	lrg_image_layer_set_opacity (layer, 128.0f / 255.0f);
	lrg_image_layer_set_blend_mode (layer, (GrlImageBlendMode) LRG_IMAGE_LAYER_BLEND_SCREEN);
	lrg_image_layer_set_locked (lrg_image_document_get_layer (doc, arm), TRUE);
	lrg_pixel_animation_add_frame (a, -1, 0, TRUE);
	lrg_pixel_animation_add_frame (a, -1, 0, TRUE);
	lrg_pixel_animation_set_cel_image (a, arm, 0, patch, 2, 3);
	lrg_pixel_animation_set_cel_image (a, arm, 1, patch, -1, 8);
	lrg_pixel_animation_set_cel_opacity (a, arm, 1, 51.0f / 255.0f);
	lrg_pixel_animation_set_cel_z_index (a, arm, 1, 1);
	lrg_pixel_animation_link_cel (a, arm, 2, 0);
	lrg_pixel_animation_set_current_frame (a, 2);
	lrg_image_document_set_active_index (doc, light);
	dot (a, 11, 8, &RED);
	lrg_pixel_animation_set_frame_duration (a, 1, 42);
	lrg_pixel_animation_add_tag (a, "walk", 0, 1, LRG_PIXEL_TAG_PING_PONG, 3);
	lrg_pixel_animation_set_tag_color (a, 0, &pink);
	lrg_pixel_animation_add_tag (a, "", 2, 2, LRG_PIXEL_TAG_REVERSE, 0);
	lrg_pixel_animation_set_tag_color (a, 1, &grey);
	memset (&key, 0, sizeof key);
	key.x = -1;
	key.y = 1;
	key.width = 8;
	key.height = 6;
	key.has_center = TRUE;
	key.center_x = 2;
	key.center_width = 3;
	key.center_height = 4;
	key.has_pivot = TRUE;
	key.pivot_y = -5;
	lrg_pixel_animation_add_slice (a, "panel", &key);
	key.frame = 2;
	key.x = 4;
	lrg_pixel_animation_set_slice_key (a, 0, &key);
	lrg_palette_set_color_name (palette, 1, "Red");
	lrg_pixel_animation_set_palette (a, palette);
	return a;
}

static void
assert_same_picture (LrgPixelAnimation *a, LrgPixelAnimation *b)
{
	guint i;

	g_assert_cmpuint (lrg_pixel_animation_get_n_frames (a), ==, lrg_pixel_animation_get_n_frames (b));
	for (i = 0; i < lrg_pixel_animation_get_n_frames (a); i++)
	{
		g_autoptr(GrlImage) x = lrg_pixel_animation_flatten_frame (a, i);
		g_autoptr(GrlImage) y = lrg_pixel_animation_flatten_frame (b, i);
		gsize nx;
		gsize ny;
		const guint8 *px = grl_image_get_pixels (x, &nx);
		const guint8 *py = grl_image_get_pixels (y, &ny);

		g_assert_cmpmem (px, nx, py, ny);
	}
}

static void
test_ase_round_trip (void)
{
	g_autoptr(LrgPixelAnimation) a = make_artwork ();
	g_autoptr(LrgPixelAnimation) b = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) again = NULL;
	g_autoptr(GError) error = NULL;
	LrgImageDocument *doc;
	LrgImageLayer *layer;
	LrgPixelSliceKey key;
	LrgPixelTagDirection direction;
	GrlColor color;
	guint repeat;

	bytes = lrg_pixel_animation_to_aseprite (a, &error);
	g_assert_no_error (error);
	b = lrg_pixel_animation_new_from_aseprite (bytes, &error);
	g_assert_no_error (error);
	assert_same_picture (a, b);

	doc = lrg_pixel_animation_get_document (b);
	g_assert_cmpuint (lrg_image_document_get_n_layers (doc), ==, 3);
	g_assert_cmpstr (lrg_image_layer_get_name (lrg_image_document_get_layer (doc, 0)), ==, "Bäckground");
	g_assert_null (lrg_pixel_animation_get_layer_group (b, 0));
	g_assert_cmpstr (lrg_pixel_animation_get_layer_group (b, 1), ==, "body/limbs");
	g_assert_cmpstr (lrg_pixel_animation_get_layer_group (b, 2), ==, "body");
	g_assert_true (lrg_image_layer_get_locked (lrg_image_document_get_layer (doc, 1)));
	layer = lrg_image_document_get_layer (doc, 2);
	g_assert_false (lrg_image_layer_get_locked (layer));
	g_assert_cmpint ((gint) lrg_image_layer_get_blend_mode (layer), ==, LRG_IMAGE_LAYER_BLEND_SCREEN);
	g_assert_cmpfloat_with_epsilon (lrg_image_layer_get_opacity (layer), 128.0f / 255.0f, 1e-4f);
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (b, 0, 2), ==, 0);
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (b, 1, 2), ==, 0);
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (b, 1, 1), ==, 1);
	g_assert_cmpint (lrg_pixel_animation_get_cel_link (b, 2, 0), ==, -1);
	g_assert_cmpint (lrg_pixel_animation_get_cel_z_index (b, 1, 1), ==, 1);
	g_assert_cmpfloat_with_epsilon (lrg_pixel_animation_get_cel_opacity (b, 1, 1), 0.2f, 1e-4f);
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (b, 0), ==, 100);
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (b, 1), ==, 42);
	g_assert_cmpstr (lrg_pixel_animation_get_tag (b, 0, NULL, NULL, &direction, &repeat), ==, "walk");
	g_assert_cmpint (direction, ==, LRG_PIXEL_TAG_PING_PONG);
	g_assert_cmpuint (repeat, ==, 3);
	lrg_pixel_animation_get_tag_color (b, 0, &color);
	g_assert_cmpuint (color.g, ==, 100);
	lrg_pixel_animation_get_tag_color (b, 1, &color);
	g_assert_cmpuint (color.g, ==, 90);
	g_assert_true (lrg_pixel_animation_get_slice (b, 0, 1, &key));
	g_assert_cmpstr (lrg_pixel_animation_get_slice_name (b, 0), ==, "panel");
	g_assert_cmpint (key.x, ==, -1);
	g_assert_cmpint (key.center_height, ==, 4);
	g_assert_cmpint (key.pivot_y, ==, -5);
	g_assert_true (lrg_pixel_animation_get_slice (b, 0, 2, &key));
	g_assert_cmpint (key.x, ==, 4);
	g_assert_cmpstr (lrg_palette_get_color_name (lrg_pixel_animation_get_palette (b), 1), ==, "Red");
	g_assert_cmpuint (lrg_palette_get_n_colors (lrg_pixel_animation_get_palette (b)), ==, 8);

	/* writing what was read gives the same bytes */
	again = lrg_pixel_animation_to_aseprite (b, &error);
	g_assert_no_error (error);
	g_assert_true (g_bytes_equal (bytes, again));
}

static void
test_ase_indexed (void)
{
	g_autoptr(LrgPixelAnimation) a = make_artwork ();
	g_autoptr(LrgPixelAnimation) b = NULL;
	g_autoptr(LrgPixelAnimation) c = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GBytes) auto_bytes = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgPalette) big = lrg_palette_new_builtin ("rgb332", NULL);

	/* all colours are in the palette: nothing is lost */
	lrg_pixel_animation_set_color_mode (a, LRG_PIXEL_COLOR_MODE_INDEXED);
	bytes = lrg_pixel_animation_to_aseprite (a, &error);
	g_assert_no_error (error);
	b = lrg_pixel_animation_new_from_aseprite (bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_pixel_animation_get_color_mode (b), ==, LRG_PIXEL_COLOR_MODE_INDEXED);
	/* a ninth entry was added for transparency */
	g_assert_cmpuint (lrg_palette_get_n_colors (lrg_pixel_animation_get_palette (b)), ==, 9);
	g_assert_cmpint (lrg_palette_get_transparent_index (lrg_pixel_animation_get_palette (b)), ==, 8);
	assert_same_picture (a, b);

	/* without a palette one is collected */
	lrg_pixel_animation_set_palette (a, NULL);
	auto_bytes = lrg_pixel_animation_to_aseprite (a, &error);
	g_assert_no_error (error);
	c = lrg_pixel_animation_new_from_aseprite (auto_bytes, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_palette_get_n_colors (lrg_pixel_animation_get_palette (c)), ==, 4);
	assert_same_picture (a, c);

	/* no room for the transparent entry */
	lrg_pixel_animation_set_palette (a, big);
	g_assert_null (lrg_pixel_animation_to_aseprite (a, &error));
	g_assert_error (error, LRG_ASEPRITE_ERROR, LRG_ASEPRITE_ERROR_LIMIT);
}

static void
test_ase_greyscale (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (3, 1);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	g_autoptr(LrgPixelAnimation) b = NULL;
	g_autoptr(GBytes) bytes = NULL;
	g_autoptr(GrlImage) flat = NULL;
	GrlColor half = { 77, 77, 77, 100 };

	dot (a, 0, 0, &half);
	dot (a, 2, 0, &RED);
	lrg_pixel_animation_set_color_mode (a, LRG_PIXEL_COLOR_MODE_GREYSCALE);
	bytes = lrg_pixel_animation_to_aseprite (a, NULL);
	b = lrg_pixel_animation_new_from_aseprite (bytes, NULL);
	g_assert_nonnull (b);
	g_assert_cmpint (lrg_pixel_animation_get_color_mode (b), ==, LRG_PIXEL_COLOR_MODE_GREYSCALE);
	flat = lrg_pixel_animation_get_cel_image (b, 0, 0, NULL, NULL);
	assert_pixel (flat, 0, 0, 77, 77, 77, 100);
	assert_pixel (flat, 2, 0, 54, 54, 54, 255);
}

/* a writer for hand-made files */
static void
put_chunk (LrgByteWriter *w, guint type, GBytes *payload)
{
	lrg_byte_writer_write_u32 (w, (guint32) g_bytes_get_size (payload) + 6);
	lrg_byte_writer_write_u16 (w, (guint16) type);
	lrg_byte_writer_write_bytes (w, payload);
	g_bytes_unref (payload);
}

static LrgByteWriter *
le (void)
{
	return lrg_byte_writer_new (LRG_BYTE_ORDER_LITTLE_ENDIAN);
}

static GBytes *
done (LrgByteWriter *w)
{
	GBytes *bytes = lrg_byte_writer_steal_bytes (w);

	lrg_byte_writer_unref (w);
	return bytes;
}

static void
put_deflated (LrgByteWriter *w, const guint8 *data, gsize size)
{
	g_autoptr(GZlibCompressor) z = g_zlib_compressor_new (G_ZLIB_COMPRESSOR_FORMAT_ZLIB, 9);
	guint8 buffer[65536];
	gsize at = 0;
	GConverterResult result;

	do
	{
		gsize read = 0;
		gsize written = 0;

		result = g_converter_convert (G_CONVERTER (z), data + at, size - at, buffer, sizeof buffer,
		                              G_CONVERTER_INPUT_AT_END, &read, &written, NULL);
		g_assert_cmpint (result, !=, G_CONVERTER_ERROR);
		at += read;
		lrg_byte_writer_write_data (w, buffer, written);
	}
	while (result != G_CONVERTER_FINISHED);
}

/* header and one frame around CHUNKS (taken) */
static GBytes *
wrap (guint width, guint height, guint depth, guint transparent, guint n_chunks, LrgByteWriter *chunks)
{
	g_autoptr(GBytes) body = done (chunks);
	LrgByteWriter *w = le ();

	lrg_byte_writer_write_u32 (w, (guint32) (128 + 16 + g_bytes_get_size (body)));
	lrg_byte_writer_write_u16 (w, 0xA5E0);
	lrg_byte_writer_write_u16 (w, 1);
	lrg_byte_writer_write_u16 (w, (guint16) width);
	lrg_byte_writer_write_u16 (w, (guint16) height);
	lrg_byte_writer_write_u16 (w, (guint16) depth);
	lrg_byte_writer_write_u32 (w, 1);
	lrg_byte_writer_write_u16 (w, 100);
	lrg_byte_writer_write_zeros (w, 8);
	lrg_byte_writer_write_u8 (w, (guint8) transparent);
	lrg_byte_writer_write_zeros (w, 128 - lrg_byte_writer_get_size (w));
	lrg_byte_writer_write_u32 (w, (guint32) (16 + g_bytes_get_size (body)));
	lrg_byte_writer_write_u16 (w, 0xF1FA);
	/* only the old chunk count, as files before 1.2 have */
	lrg_byte_writer_write_u16 (w, (guint16) n_chunks);
	/* no duration: the header's speed counts */
	lrg_byte_writer_write_zeros (w, 8);
	lrg_byte_writer_write_bytes (w, body);
	return done (w);
}

static GBytes *
layer_payload (guint flags, guint type, guint level, const gchar *name, gint tileset)
{
	LrgByteWriter *w = le ();

	lrg_byte_writer_write_u16 (w, (guint16) flags);
	lrg_byte_writer_write_u16 (w, (guint16) type);
	lrg_byte_writer_write_u16 (w, (guint16) level);
	lrg_byte_writer_write_zeros (w, 6);
	lrg_byte_writer_write_u8 (w, 255);
	lrg_byte_writer_write_zeros (w, 3);
	lrg_byte_writer_write_u16 (w, (guint16) strlen (name));
	lrg_byte_writer_write_data (w, (const guint8 *) name, strlen (name));
	if (tileset >= 0)
		lrg_byte_writer_write_u32 (w, (guint32) tileset);
	return done (w);
}

static LrgByteWriter *
cel_start (guint layer, gint x, gint y, guint type)
{
	LrgByteWriter *w = le ();

	lrg_byte_writer_write_u16 (w, (guint16) layer);
	lrg_byte_writer_write_u16 (w, (guint16) x);
	lrg_byte_writer_write_u16 (w, (guint16) y);
	lrg_byte_writer_write_u8 (w, 255);
	lrg_byte_writer_write_u16 (w, (guint16) type);
	lrg_byte_writer_write_zeros (w, 7);
	return w;
}

/* an indexed file of the old kind: old palette chunk, raw cel, a hidden
 * group, a background layer, a chunk nobody knows */
static void
test_ase_by_hand (void)
{
	LrgByteWriter *chunks = le ();
	LrgByteWriter *w;
	g_autoptr(GBytes) file = NULL;
	g_autoptr(LrgPixelAnimation) a = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) flat = NULL;
	static const guint8 colors[] = { 9, 8, 7, 200, 0, 0 };
	static const guint8 back[] = { 0, 1, 0, 1 };
	static const guint8 front[] = { 0, 1 };
	LrgImageDocument *doc;

	w = le ();
	lrg_byte_writer_write_u16 (w, 1);
	lrg_byte_writer_write_u8 (w, 0);
	lrg_byte_writer_write_u8 (w, 2);
	lrg_byte_writer_write_data (w, colors, 6);
	put_chunk (chunks, 0x0004, done (w));
	put_chunk (chunks, 0x2004, layer_payload (1 | 2 | 8, 0, 0, "Background", -1));
	put_chunk (chunks, 0x7777, done (cel_start (9, 9, 9, 9)));
	put_chunk (chunks, 0x2004, layer_payload (2, 1, 0, "hid/den", -1));
	put_chunk (chunks, 0x2004, layer_payload (1 | 2, 0, 1, "inside", -1));
	put_chunk (chunks, 0x2004, layer_payload (1, 0, 0, "front", -1));
	w = cel_start (0, 0, 0, 0);
	lrg_byte_writer_write_u16 (w, 2);
	lrg_byte_writer_write_u16 (w, 2);
	lrg_byte_writer_write_data (w, back, 4);
	put_chunk (chunks, 0x2005, done (w));
	w = cel_start (3, 0, 1, 2);
	lrg_byte_writer_write_u16 (w, 2);
	lrg_byte_writer_write_u16 (w, 1);
	put_deflated (w, front, 2);
	put_chunk (chunks, 0x2005, done (w));
	file = wrap (2, 2, 8, 0, 8, chunks);

	a = lrg_pixel_animation_new_from_aseprite (file, &error);
	g_assert_no_error (error);
	doc = lrg_pixel_animation_get_document (a);
	g_assert_cmpuint (lrg_image_document_get_n_layers (doc), ==, 3);
	g_assert_false (lrg_image_layer_get_visible (lrg_image_document_get_layer (doc, 1)));
	g_assert_cmpstr (lrg_pixel_animation_get_layer_group (a, 1), ==, "hid_den");
	g_assert_true (lrg_image_layer_get_locked (lrg_image_document_get_layer (doc, 2)));
	g_assert_cmpuint (lrg_pixel_animation_get_frame_duration (a, 0), ==, 100);
	/* index 0 is a colour on the background, transparent above it */
	flat = lrg_pixel_animation_flatten_frame (a, 0);
	assert_pixel (flat, 0, 0, 9, 8, 7, 255);
	assert_pixel (flat, 1, 0, 200, 0, 0, 255);
	assert_pixel (flat, 0, 1, 9, 8, 7, 255);
	assert_pixel (flat, 1, 1, 200, 0, 0, 255);

	/* written back it is still a background */
	{
		g_autoptr(GBytes) out = lrg_pixel_animation_to_aseprite (a, &error);
		g_autoptr(LrgPixelAnimation) b = lrg_pixel_animation_new_from_aseprite (out, &error);

		g_assert_no_error (error);
		assert_same_picture (a, b);
	}
}

static GBytes *
tilemap_file (guint32 n_tiles, guint32 columns, guint32 cell)
{
	LrgByteWriter *chunks = le ();
	LrgByteWriter *w = le ();
	LrgByteWriter *z = le ();
	g_autoptr(GBytes) packed = NULL;
	g_autofree guint8 *cells = g_malloc0 (columns < 100 ? columns * 4 : 400);
	guint8 tiles[2 * 2 * 4 * 2];
	guint i;

	/* tile 0 is empty, tile 1 has one red pixel at its top left */
	memset (tiles, 0, sizeof tiles);
	tiles[16] = tiles[19] = 255;
	lrg_byte_writer_write_u32 (w, 5);
	lrg_byte_writer_write_u32 (w, 2 | 4);
	lrg_byte_writer_write_u32 (w, n_tiles);
	lrg_byte_writer_write_u16 (w, 2);
	lrg_byte_writer_write_u16 (w, 2);
	lrg_byte_writer_write_zeros (w, 16);
	lrg_byte_writer_write_u16 (w, 0);
	put_deflated (z, tiles, sizeof tiles);
	packed = done (z);
	lrg_byte_writer_write_u32 (w, (guint32) g_bytes_get_size (packed));
	lrg_byte_writer_write_bytes (w, packed);
	put_chunk (chunks, 0x2023, done (w));
	put_chunk (chunks, 0x2004, layer_payload (1 | 2, 2, 0, "map", 5));
	w = cel_start (0, 0, 0, 3);
	lrg_byte_writer_write_u16 (w, (guint16) columns);
	lrg_byte_writer_write_u16 (w, 1);
	lrg_byte_writer_write_u16 (w, 32);
	lrg_byte_writer_write_u32 (w, 0x1fffffff);
	lrg_byte_writer_write_u32 (w, 0x80000000);
	lrg_byte_writer_write_u32 (w, 0x40000000);
	lrg_byte_writer_write_u32 (w, 0x20000000);
	lrg_byte_writer_write_zeros (w, 10);
	for (i = 0; i < 4; i++)
		cells[i] = (guint8) (cell >> (8 * i));
	if (columns > 1 && columns < 100)
		cells[7] = 0x80, cells[4] = 1;
	put_deflated (w, cells, columns < 100 ? columns * 4 : 400);
	put_chunk (chunks, 0x2005, done (w));
	return wrap (4, 2, 32, 0, 3, chunks);
}

static void
test_ase_tilemap (void)
{
	g_autoptr(GBytes) file = tilemap_file (2, 2, 1);
	g_autoptr(GBytes) wild = tilemap_file (2, 1, 0x1ffffff0);
	g_autoptr(GBytes) many = tilemap_file (0x7fffffff, 1, 1);
	g_autoptr(GBytes) wide = tilemap_file (2, 65535, 1);
	g_autoptr(LrgPixelAnimation) a = NULL;
	g_autoptr(LrgPixelAnimation) b = NULL;
	g_autoptr(GError) error = NULL;
	g_autoptr(GrlImage) flat = NULL;

	a = lrg_pixel_animation_new_from_aseprite (file, &error);
	g_assert_no_error (error);
	flat = lrg_pixel_animation_flatten_frame (a, 0);
	assert_pixel (flat, 0, 0, 255, 0, 0, 255);
	assert_pixel (flat, 1, 0, 0, 0, 0, 0);
	/* the second one is flipped */
	assert_pixel (flat, 2, 0, 0, 0, 0, 0);
	assert_pixel (flat, 3, 0, 255, 0, 0, 255);
	/* a tile that does not exist draws nothing */
	b = lrg_pixel_animation_new_from_aseprite (wild, &error);
	g_assert_no_error (error);
	g_assert_null (lrg_pixel_animation_new_from_aseprite (many, &error));
	g_assert_error (error, LRG_ASEPRITE_ERROR, LRG_ASEPRITE_ERROR_LIMIT);
	g_clear_error (&error);
	g_assert_null (lrg_pixel_animation_new_from_aseprite (wide, &error));
	g_assert_nonnull (error);
}

/* every prefix of a file fails, and none of them crashes */
static void
test_ase_truncated (void)
{
	g_autoptr(LrgPixelAnimation) a = make_artwork ();
	guint mode;

	for (mode = 0; mode < 3; mode++)
	{
		g_autoptr(GBytes) whole = NULL;
		gsize size;
		gsize n;

		lrg_pixel_animation_set_color_mode (a, (LrgPixelColorMode) mode);
		whole = lrg_pixel_animation_to_aseprite (a, NULL);
		size = g_bytes_get_size (whole);
		for (n = 0; n < size; n++)
		{
			g_autoptr(GBytes) part = g_bytes_new_from_bytes (whole, 0, n);
			g_autoptr(GError) error = NULL;

			g_assert_null (lrg_pixel_animation_new_from_aseprite (part, &error));
			g_assert_error (error, LRG_ASEPRITE_ERROR, LRG_ASEPRITE_ERROR_CORRUPT);
		}
	}
}

/* damaged files either load or fail with an error of ours */
static void
test_ase_fuzz (void)
{
	g_autoptr(LrgPixelAnimation) a = make_artwork ();
	g_autoptr(GBytes) tiles = tilemap_file (2, 2, 1);
	GRand *rand = g_rand_new_with_seed (20261222);
	guint loaded = 0;
	guint rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 150 : 6000;
	guint i;

	for (i = 0; i < rounds; i++)
	{
		g_autoptr(GBytes) whole = NULL;
		g_autoptr(GBytes) bad = NULL;
		g_autoptr(LrgPixelAnimation) b = NULL;
		g_autoptr(GError) error = NULL;
		static const guint8 nasty[] = { 0, 1, 0x7f, 0x80, 0xff };
		guint8 *data;
		gsize size;
		guint k;

		lrg_pixel_animation_set_color_mode (a, (LrgPixelColorMode) (i % 3));
		whole = i % 4 == 3 ? g_bytes_ref (tiles) : lrg_pixel_animation_to_aseprite (a, NULL);
		data = g_memdup2 (g_bytes_get_data (whole, &size), g_bytes_get_size (whole));
		for (k = 0; k < 1 + i % 5; k++)
		{
			guint at = (guint) g_rand_int_range (rand, 0, (gint32) size);

			data[at] = i % 2 == 0 ? (guint8) g_rand_int (rand)
			                      : nasty[g_rand_int_range (rand, 0, G_N_ELEMENTS (nasty))];
		}
		bad = g_bytes_new_take (data, size);
		b = lrg_pixel_animation_new_from_aseprite (bad, &error);
		if (b != NULL)
		{
			g_autoptr(GrlImage) flat = NULL;

			g_assert_no_error (error);
			loaded++;
			/* and what loaded is usable */
			if (lrg_image_document_get_width (lrg_pixel_animation_get_document (b)) < 1000)
				flat = lrg_pixel_animation_flatten_frame (b, 0);
		}
		else
			g_assert_true (error != NULL && error->domain == LRG_ASEPRITE_ERROR);
	}
	g_test_message ("%u of %u damaged files still loaded", loaded, rounds);
	g_rand_free (rand);
}

static void
expect_failure (GBytes *file, gint code)
{
	g_autoptr(GError) error = NULL;

	g_assert_null (lrg_pixel_animation_new_from_aseprite (file, &error));
	g_assert_error (error, LRG_ASEPRITE_ERROR, code);
	g_bytes_unref (file);
}

static void
test_ase_hostile (void)
{
	LrgByteWriter *chunks;
	LrgByteWriter *w;
	guint i;

	/* a cel that claims 65535 x 65535 pixels in a few bytes */
	chunks = le ();
	put_chunk (chunks, 0x2004, layer_payload (3, 0, 0, "a", -1));
	w = cel_start (0, 0, 0, 2);
	lrg_byte_writer_write_u16 (w, 65535);
	lrg_byte_writer_write_u16 (w, 65535);
	lrg_byte_writer_write_zeros (w, 8);
	put_chunk (chunks, 0x2005, done (w));
	expect_failure (wrap (4, 4, 32, 0, 2, chunks), LRG_ASEPRITE_ERROR_LIMIT);
	/* and one that fits the limit but not the data */
	chunks = le ();
	put_chunk (chunks, 0x2004, layer_payload (3, 0, 0, "a", -1));
	w = cel_start (0, 0, 0, 2);
	lrg_byte_writer_write_u16 (w, 8000);
	lrg_byte_writer_write_u16 (w, 8000);
	lrg_byte_writer_write_zeros (w, 8);
	put_chunk (chunks, 0x2005, done (w));
	expect_failure (wrap (4, 4, 32, 0, 2, chunks), LRG_ASEPRITE_ERROR_CORRUPT);
	/* thousands of layers of a large canvas */
	chunks = le ();
	for (i = 0; i < 9; i++)
		put_chunk (chunks, 0x2004, layer_payload (3, 0, 0, "a", -1));
	expect_failure (wrap (8192, 8192, 32, 0, 9, chunks), LRG_ASEPRITE_ERROR_LIMIT);
	expect_failure (wrap (65535, 65535, 32, 0, 0, le ()), LRG_ASEPRITE_ERROR_LIMIT);
	expect_failure (wrap (0, 4, 32, 0, 0, le ()), LRG_ASEPRITE_ERROR_CORRUPT);
	expect_failure (wrap (4, 4, 24, 0, 0, le ()), LRG_ASEPRITE_ERROR_CORRUPT);
	/* a cel without its layer, one linked to itself, a layer without parent */
	chunks = le ();
	put_chunk (chunks, 0x2005, done (cel_start (0, 0, 0, 2)));
	expect_failure (wrap (4, 4, 32, 0, 1, chunks), LRG_ASEPRITE_ERROR_CORRUPT);
	chunks = le ();
	put_chunk (chunks, 0x2004, layer_payload (3, 0, 0, "a", -1));
	w = cel_start (0, 0, 0, 1);
	lrg_byte_writer_write_u16 (w, 0);
	put_chunk (chunks, 0x2005, done (w));
	expect_failure (wrap (4, 4, 32, 0, 2, chunks), LRG_ASEPRITE_ERROR_CORRUPT);
	chunks = le ();
	put_chunk (chunks, 0x2004, layer_payload (3, 0, 5, "a", -1));
	expect_failure (wrap (4, 4, 32, 0, 1, chunks), LRG_ASEPRITE_ERROR_CORRUPT);
	/* a palette of four billion colours */
	chunks = le ();
	w = le ();
	lrg_byte_writer_write_u32 (w, 0xffffffffu);
	lrg_byte_writer_write_u32 (w, 0);
	lrg_byte_writer_write_u32 (w, 0xfffffffeu);
	lrg_byte_writer_write_zeros (w, 8);
	put_chunk (chunks, 0x2019, done (w));
	expect_failure (wrap (4, 4, 8, 0, 1, chunks), LRG_ASEPRITE_ERROR_CORRUPT);
	/* nested groups: each path holds all names around it */
	{
		g_autofree gchar *name = g_strnfill (20000, 'g');

		chunks = le ();
		for (i = 0; i < 400; i++)
			put_chunk (chunks, 0x2004, layer_payload (1, 1, i, name, -1));
		expect_failure (wrap (4, 4, 32, 0, 400, chunks), LRG_ASEPRITE_ERROR_LIMIT);
	}
	/* a palette grown to its limit and dropped again, over and over */
	chunks = le ();
	for (i = 0; i < 10000; i++)
	{
		guint32 last = i % 2 == 0 ? 65535 : 0;

		w = le ();
		lrg_byte_writer_write_u32 (w, 1);
		lrg_byte_writer_write_u32 (w, last);
		lrg_byte_writer_write_u32 (w, last);
		lrg_byte_writer_write_zeros (w, 8 + 6);
		put_chunk (chunks, 0x2019, done (w));
	}
	expect_failure (wrap (4, 4, 8, 0, 10000, chunks), LRG_ASEPRITE_ERROR_LIMIT);
	/* more chunks than there are */
	expect_failure (wrap (4, 4, 32, 0, 65535, le ()), LRG_ASEPRITE_ERROR_CORRUPT);
}

static void
test_ase_files (void)
{
	g_autoptr(LrgPixelAnimation) a = make_artwork ();
	g_autoptr(LrgPixelAnimation) b = NULL;
	g_autoptr(GError) error = NULL;
	g_autofree gchar *dir = g_dir_make_tmp ("lrg-ase-XXXXXX", &error);
	g_autofree gchar *path = g_build_filename (dir, "hero.aseprite", NULL);

	g_assert_true (lrg_pixel_animation_save_aseprite (a, path, &error));
	g_assert_no_error (error);
	b = lrg_pixel_animation_new_from_aseprite_file (path, &error);
	g_assert_no_error (error);
	assert_same_picture (a, b);
	g_unlink (path);
	g_assert_null (lrg_pixel_animation_new_from_aseprite_file (path, &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	g_rmdir (dir);
}

static void
test_blend_modes (void)
{
	/* expected values from the W3C compositing formulas for a backdrop of
	 * (200, 100, 50) under (100, 150, 250), opaque; luminosity: 124.5 becomes
	 * 146 */
	static const struct { gint mode; guint8 want[3]; } cases[] = {
		{ LRG_IMAGE_LAYER_BLEND_DARKEN, { 100, 100, 50 } },
		{ LRG_IMAGE_LAYER_BLEND_LIGHTEN, { 200, 150, 250 } },
		{ LRG_IMAGE_LAYER_BLEND_DIFFERENCE, { 100, 50, 200 } },
		{ LRG_IMAGE_LAYER_BLEND_EXCLUSION, { 144, 133, 202 } },
		{ LRG_IMAGE_LAYER_BLEND_DIVIDE, { 255, 170, 51 } },
		{ LRG_IMAGE_LAYER_BLEND_LUMINOSITY, { 222, 122, 72 } }
	};
	GrlColor below = { 200, 100, 50, 255 };
	GrlColor above = { 100, 150, 250, 255 };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgImageDocument) doc = lrg_image_document_new (1, 1);
		GrlColor c;

		lrg_image_document_fill_active (doc, &below);
		lrg_image_document_add_layer (doc, "Top");
		lrg_image_document_fill_active (doc, &above);
		lrg_image_layer_set_blend_mode (lrg_image_document_get_active_layer (doc),
		                                (GrlImageBlendMode) cases[i].mode);
		lrg_image_document_mark_dirty (doc);
		lrg_image_document_get_pixel (doc, 0, 0, &c);
		g_test_message ("mode %d: %u %u %u", cases[i].mode, c.r, c.g, c.b);
		g_assert_cmpint (ABS ((gint) c.r - cases[i].want[0]), <=, 1);
		g_assert_cmpint (ABS ((gint) c.g - cases[i].want[1]), <=, 1);
		g_assert_cmpint (ABS ((gint) c.b - cases[i].want[2]), <=, 1);
	}
}

static void
test_small_parts (void)
{
	g_autoptr(LrgImageDocument) doc = lrg_image_document_new (2, 2);
	g_autoptr(LrgPixelAnimation) a = lrg_pixel_animation_new (doc);
	LrgImageLayer *layer = lrg_image_document_get_layer (doc, 0);
	LrgPixelSliceKey key;
	LrgPixelSliceKey *copy;

	lrg_pixel_animation_add_frame (a, -1, -1, FALSE);
	lrg_pixel_animation_add_tag (a, "one", 0, 0, LRG_PIXEL_TAG_FORWARD, 0);
	lrg_pixel_animation_add_tag (a, "two", 1, 1, LRG_PIXEL_TAG_FORWARD, 0);
	g_assert_true (lrg_pixel_animation_remove_tag (a, 0));
	g_assert_false (lrg_pixel_animation_remove_tag (a, 1));
	g_assert_cmpuint (lrg_pixel_animation_get_n_tags (a), ==, 1);
	g_assert_cmpint (lrg_pixel_animation_find_tag (a, "two"), ==, 0);

	memset (&key, 0, sizeof key);
	key.width = 7;
	copy = lrg_pixel_slice_key_copy (&key);
	key.width = 1;
	g_assert_cmpint (copy->width, ==, 7);
	lrg_pixel_slice_key_free (copy);

	g_assert_cmpfloat (lrg_image_layer_get_cel_opacity (layer), ==, 1.0f);
	lrg_image_layer_set_cel_opacity (layer, 0.5f);
	g_assert_cmpfloat (lrg_image_layer_get_cel_opacity (layer), ==, 0.5f);
	g_assert_cmpfloat (lrg_image_layer_get_opacity (layer), ==, 1.0f);
}

static GBytes *
tag_payload (const gchar *name)
{
	LrgByteWriter *w = le ();

	lrg_byte_writer_write_u16 (w, 1);
	lrg_byte_writer_write_zeros (w, 8);
	lrg_byte_writer_write_u16 (w, 0);
	lrg_byte_writer_write_u16 (w, 0);
	lrg_byte_writer_write_zeros (w, 13);
	lrg_byte_writer_write_u16 (w, (guint16) strlen (name));
	lrg_byte_writer_write_data (w, (const guint8 *) name, strlen (name));
	return done (w);
}

/* user data with a colour */
static GBytes *
color_payload (guint r, guint g, guint b)
{
	LrgByteWriter *w = le ();

	lrg_byte_writer_write_u32 (w, 2);
	lrg_byte_writer_write_u8 (w, (guint8) r);
	lrg_byte_writer_write_u8 (w, (guint8) g);
	lrg_byte_writer_write_u8 (w, (guint8) b);
	lrg_byte_writer_write_u8 (w, 255);
	return done (w);
}

/* each chunk of tags is followed by the colours of its own */
static void
test_ase_two_tag_chunks (void)
{
	LrgByteWriter *chunks = le ();
	g_autoptr(GBytes) file = NULL;
	g_autoptr(LrgPixelAnimation) a = NULL;
	g_autoptr(GError) error = NULL;
	GrlColor color;

	put_chunk (chunks, 0x2004, layer_payload (1, 0, 0, "layer", -1));
	put_chunk (chunks, 0x2018, tag_payload ("one"));
	put_chunk (chunks, 0x2020, color_payload (255, 0, 0));
	put_chunk (chunks, 0x2018, tag_payload ("two"));
	put_chunk (chunks, 0x2020, color_payload (0, 0, 255));
	/* one more than there are tags */
	put_chunk (chunks, 0x2020, color_payload (0, 255, 0));
	file = wrap (2, 2, 32, 0, 6, chunks);
	a = lrg_pixel_animation_new_from_aseprite (file, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_pixel_animation_get_n_tags (a), ==, 2);
	g_assert_cmpint (lrg_pixel_animation_find_tag (a, "two"), ==, 1);
	lrg_pixel_animation_get_tag_color (a, 0, &color);
	g_assert_cmpmem (&color, sizeof color, &RED, sizeof RED);
	lrg_pixel_animation_get_tag_color (a, 1, &color);
	g_assert_cmpmem (&color, sizeof color, &BLUE, sizeof BLUE);
}

int
main (int argc, char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/pixel-animation/frames", test_frames);
	g_test_add_func ("/pixel-animation/layers", test_layers);
	g_test_add_func ("/pixel-animation/cels", test_cels);
	g_test_add_func ("/pixel-animation/resize", test_resize);
	g_test_add_func ("/pixel-animation/tags", test_tags);
	g_test_add_func ("/pixel-animation/small-parts", test_small_parts);
	g_test_add_func ("/pixel-animation/slices", test_slices);
	g_test_add_func ("/pixel-animation/undo-removed-layer", test_undo_removed_layer);
	g_test_add_func ("/pixel-animation/far-slices", test_far_slices);
	g_test_add_func ("/pixel-animation/slice-key-order", test_slice_key_order);
	g_test_add_func ("/pixel-animation/ase-blend-over-clear", test_ase_blend_over_clear);
	g_test_add_func ("/pixel-animation/onion", test_onion);
	g_test_add_func ("/pixel-animation/sprite-sheet", test_sprite_sheet);
	g_test_add_func ("/pixel-animation/blend-modes", test_blend_modes);
	g_test_add_func ("/aseprite/round-trip", test_ase_round_trip);
	g_test_add_func ("/aseprite/indexed", test_ase_indexed);
	g_test_add_func ("/aseprite/greyscale", test_ase_greyscale);
	g_test_add_func ("/aseprite/by-hand", test_ase_by_hand);
	g_test_add_func ("/aseprite/tilemap", test_ase_tilemap);
	g_test_add_func ("/aseprite/truncated", test_ase_truncated);
	g_test_add_func ("/aseprite/fuzz", test_ase_fuzz);
	g_test_add_func ("/aseprite/hostile", test_ase_hostile);
	g_test_add_func ("/aseprite/files", test_ase_files);
	g_test_add_func ("/pixel-animation/ase-two-tag-chunks", test_ase_two_tag_chunks);

	return g_test_run ();
}
