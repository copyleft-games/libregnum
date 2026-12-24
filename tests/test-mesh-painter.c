/* test-mesh-painter.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgMeshPainter.  Headless.
 *
 * On a ball every texel's place in space is known from its uv, so strokes
 * and projections are checked texel by texel against geometry.
 */

#include "test-mesh-shapes.h"

/* Where texel (x, y) of a width x height texture lies on shape_sphere(). */
static void
ball_point (gint    x,
            gint    y,
            gint    width,
            gint    height,
            gfloat  radius,
            gfloat *out)
{
	gdouble theta = G_PI * (y + 0.5) / height;
	gdouble phi = 2.0 * G_PI * (x + 0.5) / width;

	out[0] = (gfloat) (radius * sin (theta) * sin (phi));
	out[1] = (gfloat) (radius * cos (theta));
	out[2] = (gfloat) (radius * sin (theta) * cos (phi));
}

static guint8
alpha_at (GrlImage *image,
          gint      x,
          gint      y)
{
	g_autoptr(GrlColor) c = grl_image_get_pixel (image, x, y);

	return c->a;
}

static GrlImage *
active_image (LrgMeshPainter *painter)
{
	return lrg_image_layer_get_image (
		lrg_image_document_get_active_layer (lrg_mesh_painter_get_document (painter)));
}

/* A rectangle in a plane of constant z with uvs over the given range. */
static void
add_card (LrgMeshData *mesh,
          gfloat       x0,
          gfloat       y0,
          gfloat       x1,
          gfloat       y1,
          gfloat       z,
          gboolean     front,
          const gfloat *uv_box)
{
	guint i;
	guint v = 0;

	for (i = 0; i < 4; i++)
	{
		gboolean right = i == 1 || i == 2;
		gboolean top = i >= 2;
		gfloat   uv[2];

		uv[0] = right ? uv_box[2] : uv_box[0];
		uv[1] = top ? uv_box[1] : uv_box[3];
		v = lrg_mesh_data_add_vertex (mesh, right ? x1 : x0, top ? y1 : y0, z);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, v, uv);
	}
	if (front)
		lrg_mesh_data_add_quad (mesh, v - 3, v - 2, v - 1, v);
	else
		lrg_mesh_data_add_quad (mesh, v, v - 1, v - 2, v - 3);
}

static const gfloat whole[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
static const gfloat left_half[4] = { 0.0f, 0.0f, 0.5f, 1.0f };
static const gfloat right_half[4] = { 0.5f, 0.0f, 1.0f, 1.0f };

/* A 2 x 2 picture: red, green / blue, white, each a block of pixels. */
static GrlImage *
new_quarters (gint size)
{
	GrlColor  colors[4] = { { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 },
	                        { 255, 255, 255, 255 } };
	GrlImage *image = grl_image_new_color (size, size, &colors[0]);
	gint      i;

	for (i = 0; i < size * size; i++)
		grl_image_draw_pixel (image, i % size, i / size,
		                      &colors[(i % size >= size / 2) + 2 * (i / size >= size / 2)]);
	return image;
}

static void
assert_color (GrlImage *image,
              gint      x,
              gint      y,
              guint8    r,
              guint8    g,
              guint8    b,
              guint8    a)
{
	g_autoptr(GrlColor) c = grl_image_get_pixel (image, x, y);

	if (ABS (c->r - r) > 2 || ABS (c->g - g) > 2 || ABS (c->b - b) > 2 || ABS (c->a - a) > 2)
		g_error ("texel %d %d is %u %u %u %u, not %u %u %u %u", x, y, c->r, c->g, c->b, c->a, r, g, b, a);
}

/* ==========================================================================
 * Tests
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgMeshData)    mesh = shape_sphere (8, 12, 1.0f);
	g_autoptr(LrgMeshData)    empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     padding;
	gfloat                    radius;
	gfloat                    hardness;
	gfloat                    spacing;
	gfloat                    angle;
	gboolean                  erase;

	g_assert_null (lrg_mesh_painter_new (empty, 16, 16, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	painter = lrg_mesh_painter_new (mesh, 64, 32, &error);
	g_assert_no_error (error);
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_UV);
	g_assert_null (lrg_mesh_painter_new (mesh, 16, 16, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);

	g_assert_cmpfloat (fabsf (lrg_mesh_painter_get_brush_radius (painter) - 0.2f), <, 0.01f);
	lrg_mesh_painter_set_padding (painter, 3);
	lrg_mesh_painter_set_brush_radius (painter, 0.5f);
	lrg_mesh_painter_set_brush_hardness (painter, 2.0f);
	lrg_mesh_painter_set_brush_spacing (painter, 0.1f);
	lrg_mesh_painter_set_max_angle (painter, 60.0f);
	lrg_mesh_painter_set_erase (painter, TRUE);
	g_object_get (painter, "padding", &padding, "brush-radius", &radius, "brush-hardness", &hardness,
	              "brush-spacing", &spacing, "max-angle", &angle, "erase", &erase, NULL);
	g_assert_cmpuint (padding, ==, lrg_mesh_painter_get_padding (painter));
	g_assert_cmpfloat (radius, ==, 0.5f);
	g_assert_cmpfloat (hardness, ==, 1.0f);
	g_assert_cmpfloat (hardness, ==, lrg_mesh_painter_get_brush_hardness (painter));
	g_assert_cmpfloat (spacing, ==, lrg_mesh_painter_get_brush_spacing (painter));
	g_assert_cmpfloat (angle, ==, lrg_mesh_painter_get_max_angle (painter));
	g_assert_true (erase);
	g_assert_true (lrg_mesh_painter_get_erase (painter));
	/* the triangles at the poles leave gaps in the first and last row */
	g_assert_cmpfloat (lrg_mesh_painter_get_coverage (painter), >, 0.87);
	g_assert_cmpfloat (lrg_mesh_painter_get_coverage (painter), <, 1.0);
	g_assert_cmpint (lrg_image_document_get_width (lrg_mesh_painter_get_document (painter)), ==, 64);
}

/* A stroke over the seam where u jumps from 1 to 0. */
static void
test_stroke_over_seam (void)
{
	g_autoptr(LrgMeshData)    mesh = shape_sphere (96, 192, 1.0f);
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(GError)         error = NULL;
	const gfloat              from[3] = { -0.5f, 0.3f, 0.8f };
	const gfloat              to[3] = { 0.5f, 0.3f, 0.8f };
	const gfloat              view[3] = { 0.1f, 0.4f, 1.0f };
	const gint                width = 512;
	const gint                height = 256;
	GrlImage                 *image;
	gint                      x;
	gint                      y;
	gint                      w;
	gint                      h;
	guint                     n_left = 0;
	guint                     n_right = 0;

	painter = lrg_mesh_painter_new (mesh, (guint) width, (guint) height, &error);
	g_assert_no_error (error);
	lrg_mesh_painter_set_brush_radius (painter, 0.15f);
	lrg_mesh_painter_set_brush_hardness (painter, 1.0f);
	lrg_mesh_painter_set_brush_spacing (painter, 0.05f);
	lrg_mesh_painter_set_brush_color (painter, 0.8f, 0.2f, 0.1f, 1.0f);
	g_assert_false (lrg_mesh_painter_stroke_to (painter, from, 1.0f));
	g_assert_false (lrg_mesh_painter_take_dirty_rect (painter, NULL, NULL, NULL, NULL));
	g_assert_true (lrg_mesh_painter_begin_stroke (painter));
	g_assert_true (lrg_mesh_painter_stroke_to (painter, from, 1.0f));
	g_assert_true (lrg_mesh_painter_stroke_to (painter, to, 1.0f));
	lrg_mesh_painter_end_stroke (painter);
	image = lrg_mesh_painter_get_image (painter);
	shape_picture (mesh, view, image, NULL, NULL, 0, "paint-stroke");
	shape_save_image (image, "paint-stroke-texture");

	/* painted exactly where the ball is near the path */
	for (y = 0; y < height; y++)
		for (x = 0; x < width; x++)
		{
			gfloat p[3];
			gfloat nearest = G_MAXFLOAT;
			guint  i;

			ball_point (x, y, width, height, 1.0f, p);
			for (i = 0; i <= 200; i++)
			{
				gfloat q[3] = { from[0] + (to[0] - from[0]) * i / 200.0f, from[1], from[2] };

				shape_normalize (q);
				nearest = MIN (nearest, sqrtf ((p[0] - q[0]) * (p[0] - q[0]) + (p[1] - q[1]) * (p[1] - q[1]) +
				                               (p[2] - q[2]) * (p[2] - q[2])));
			}
			if (nearest < 0.145f)
			{
				assert_color (image, x, y, 204, 51, 26, 255);
				if (x < width / 2)
					n_right++;
				else
					n_left++;
			}
			else if (nearest > 0.156f)
				g_assert_cmpuint (alpha_at (image, x, y), ==, 0);
		}
	g_assert_cmpuint (n_left, >, 1000);
	g_assert_cmpuint (n_right, >, 1000);
	g_assert_true (lrg_mesh_painter_take_dirty_rect (painter, &x, &y, &w, &h));
	g_assert_cmpint (w, ==, width);
	g_assert_cmpint (h, <, height / 2);
	g_assert_false (lrg_mesh_painter_take_dirty_rect (painter, &x, &y, &w, &h));
	g_assert_cmpint (w, ==, 0);
}

static void
test_opacity_erase_undo (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	LrgImageDocument         *document;
	const gfloat              middle[3] = { 0.5f, 0.5f, 0.0f };
	const gfloat              beside[3] = { 0.6f, 0.5f, 0.0f };
	const gfloat              eye[3] = { 0.5f, 0.5f, 3.0f };
	const gfloat              ahead[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat              away[3] = { 0.0f, 0.0f, 1.0f };

	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, whole);
	painter = lrg_mesh_painter_new (mesh, 64, 64, NULL);
	document = lrg_mesh_painter_get_document (painter);
	lrg_mesh_painter_set_brush_radius (painter, 0.3f);
	lrg_mesh_painter_set_brush_hardness (painter, 0.9f);

	/* half opaque stays half opaque under many dabs of one stroke */
	lrg_mesh_painter_set_brush_color (painter, 1.0f, 0.0f, 0.0f, 0.5f);
	lrg_mesh_painter_begin_stroke (painter);
	lrg_mesh_painter_stroke_to (painter, middle, 1.0f);
	lrg_mesh_painter_stroke_to (painter, beside, 1.0f);
	lrg_mesh_painter_stroke_to (painter, middle, 1.0f);
	lrg_mesh_painter_end_stroke (painter);
	assert_color (active_image (painter), 32, 32, 255, 0, 0, 128);

	/* a second stroke adds to it */
	lrg_mesh_painter_begin_stroke (painter);
	g_assert_true (lrg_mesh_painter_stroke_ray (painter, eye, ahead, 1.0f));
	g_assert_false (lrg_mesh_painter_stroke_ray (painter, eye, away, 1.0f));
	lrg_mesh_painter_end_stroke (painter);
	assert_color (active_image (painter), 32, 32, 255, 0, 0, 191);

	g_assert_true (lrg_image_document_undo (document));
	assert_color (active_image (painter), 32, 32, 255, 0, 0, 128);
	g_assert_true (lrg_image_document_redo (document));
	assert_color (active_image (painter), 32, 32, 255, 0, 0, 191);

	/* half pressure of a full eraser */
	lrg_mesh_painter_set_brush_color (painter, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_mesh_painter_set_erase (painter, TRUE);
	lrg_mesh_painter_begin_stroke (painter);
	lrg_mesh_painter_stroke_to (painter, middle, 0.5f);
	lrg_mesh_painter_end_stroke (painter);
	assert_color (active_image (painter), 32, 32, 255, 0, 0, 96);
	g_assert_true (lrg_mesh_painter_fill (painter, -1));
	g_assert_cmpuint (alpha_at (active_image (painter), 32, 32), ==, 0);
}

static void
test_layers (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	LrgImageDocument         *document;
	const gfloat              middle[3] = { 0.5f, 0.5f, 0.0f };

	lrg_mesh_data_begin_submesh (mesh, "left", 0);
	add_card (mesh, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f, TRUE, left_half);
	lrg_mesh_data_begin_submesh (mesh, "right", 1);
	add_card (mesh, 0.5f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, right_half);
	painter = lrg_mesh_painter_new (mesh, 64, 64, NULL);
	document = lrg_mesh_painter_get_document (painter);

	lrg_mesh_painter_set_brush_color (painter, 0.0f, 0.0f, 1.0f, 1.0f);
	g_assert_true (lrg_mesh_painter_fill (painter, -1));
	lrg_image_document_add_layer (document, "spots");
	lrg_mesh_painter_set_brush_color (painter, 1.0f, 1.0f, 0.0f, 1.0f);
	g_assert_true (lrg_mesh_painter_fill (painter, 1));
	assert_color (lrg_mesh_painter_get_image (painter), 5, 5, 0, 0, 255, 255);
	assert_color (lrg_mesh_painter_get_image (painter), 60, 5, 255, 255, 0, 255);

	/* the layer's own settings */
	lrg_image_layer_set_opacity (lrg_image_document_get_active_layer (document), 0.5f);
	assert_color (lrg_mesh_painter_get_image (painter), 60, 5, 127, 127, 127, 255);
	lrg_image_layer_set_visible (lrg_image_document_get_active_layer (document), FALSE);
	assert_color (lrg_mesh_painter_get_image (painter), 60, 5, 0, 0, 255, 255);
	lrg_image_layer_set_locked (lrg_image_document_get_active_layer (document), TRUE);
	g_assert_false (lrg_mesh_painter_begin_stroke (painter));
	g_assert_false (lrg_mesh_painter_stroke_to (painter, middle, 1.0f));
	g_assert_false (lrg_mesh_painter_fill (painter, -1));

	/* a moved layer is not over the texels any more */
	lrg_image_layer_set_locked (lrg_image_document_get_active_layer (document), FALSE);
	lrg_image_layer_set_offset (lrg_image_document_get_active_layer (document), 16, 0);
	g_assert_false (lrg_mesh_painter_begin_stroke (painter));
	g_assert_false (lrg_mesh_painter_fill (painter, -1));
	lrg_image_layer_set_offset (lrg_image_document_get_active_layer (document), 0, 0);
	g_assert_true (lrg_mesh_painter_fill (painter, -1));
}

/* A stroke that never meets the mesh is no step of undo, and keeps what can
 * be done again. */
static void
test_stroke_without_paint (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	LrgImageDocument         *document;
	const gfloat              beside[3] = { 5.0f, 5.0f, 1.0f };
	const gfloat              above[3] = { 0.5f, 0.5f, 1.0f };
	const gfloat              down[3] = { 0.0f, 0.0f, -1.0f };

	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, whole);
	painter = lrg_mesh_painter_new (mesh, 32, 32, NULL);
	document = lrg_mesh_painter_get_document (painter);
	lrg_mesh_painter_set_brush_radius (painter, 0.2f);
	g_assert_true (lrg_mesh_painter_begin_stroke (painter));
	g_assert_false (lrg_mesh_painter_stroke_ray (painter, beside, down, 1.0f));
	lrg_mesh_painter_end_stroke (painter);
	g_assert_false (lrg_image_document_can_undo (document));

	/* two dabs are one step */
	g_assert_true (lrg_mesh_painter_begin_stroke (painter));
	g_assert_true (lrg_mesh_painter_stroke_ray (painter, above, down, 1.0f));
	g_assert_true (lrg_mesh_painter_stroke_ray (painter, above, down, 1.0f));
	lrg_mesh_painter_end_stroke (painter);
	g_assert_cmpuint (alpha_at (active_image (painter), 16, 16), ==, 255);
	g_assert_true (lrg_image_document_undo (document));
	g_assert_cmpuint (alpha_at (active_image (painter), 16, 16), ==, 0);
	g_assert_false (lrg_image_document_can_undo (document));

	lrg_mesh_painter_begin_stroke (painter);
	lrg_mesh_painter_stroke_ray (painter, beside, down, 1.0f);
	lrg_mesh_painter_end_stroke (painter);
	g_assert_true (lrg_image_document_redo (document));
	g_assert_cmpuint (alpha_at (active_image (painter), 16, 16), ==, 255);
}

/* Paint stays off the back of a thin sheet, and reaches shared texels. */
static void
test_thin_and_mirrored (void)
{
	g_autoptr(LrgMeshData)    sheet = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData)    twins = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(LrgMeshPainter) mirrored = NULL;
	const gfloat              front[3] = { 0.5f, 0.5f, 0.01f };
	const gfloat              second[3] = { 2.5f, 0.5f, 0.0f };

	add_card (sheet, 0.0f, 0.0f, 1.0f, 1.0f, 0.01f, TRUE, left_half);
	add_card (sheet, 0.0f, 0.0f, 1.0f, 1.0f, -0.01f, FALSE, right_half);
	painter = lrg_mesh_painter_new (sheet, 128, 64, NULL);
	lrg_mesh_painter_set_brush_radius (painter, 0.3f);
	lrg_mesh_painter_begin_stroke (painter);
	g_assert_true (lrg_mesh_painter_stroke_to (painter, front, 1.0f));
	lrg_mesh_painter_end_stroke (painter);
	g_assert_cmpuint (alpha_at (active_image (painter), 32, 32), ==, 255);
	g_assert_cmpuint (alpha_at (active_image (painter), 96, 32), ==, 0);
	lrg_mesh_painter_set_max_angle (painter, 180.0f);
	lrg_mesh_painter_begin_stroke (painter);
	lrg_mesh_painter_stroke_to (painter, front, 1.0f);
	lrg_mesh_painter_end_stroke (painter);
	g_assert_cmpuint (alpha_at (active_image (painter), 96, 32), ==, 255);

	/* two cards with the same uvs */
	add_card (twins, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, whole);
	add_card (twins, 2.0f, 0.0f, 3.0f, 1.0f, 0.0f, TRUE, whole);
	mirrored = lrg_mesh_painter_new (twins, 64, 64, NULL);
	lrg_mesh_painter_set_brush_radius (mirrored, 0.2f);
	lrg_mesh_painter_begin_stroke (mirrored);
	g_assert_true (lrg_mesh_painter_stroke_to (mirrored, second, 1.0f));
	lrg_mesh_painter_end_stroke (mirrored);
	g_assert_cmpuint (alpha_at (active_image (mirrored), 32, 32), ==, 255);
}

/* Around every chart the paint goes on for the padding, and no further. */
static void
test_padding (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	const gfloat              box[4] = { 0.25f, 0.25f, 0.5f, 0.5f };
	GrlImage                 *image;
	gint                      x;
	gint                      y;

	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, box);
	painter = lrg_mesh_painter_new (mesh, 64, 64, NULL);
	lrg_mesh_painter_set_padding (painter, 5);
	lrg_mesh_painter_set_brush_color (painter, 0.0f, 1.0f, 0.0f, 1.0f);
	g_assert_cmpfloat (fabs (lrg_mesh_painter_get_coverage (painter) - 1.0 / 16.0), <, 1e-9);
	lrg_mesh_painter_fill (painter, -1);
	image = active_image (painter);
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++)
		{
			gint dx = MAX (MAX (16 - x, x - 31), 0);
			gint dy = MAX (MAX (16 - y, y - 31), 0);

			if (dx * dx + dy * dy <= 25)
				assert_color (image, x, y, 0, 255, 0, 255);
			else
				g_assert_cmpuint (alpha_at (image, x, y), ==, 0);
		}
}

static void
test_stamp_and_decal (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(GrlImage)       quarters = new_quarters (32);
	const gfloat              middle[3] = { 0.5f, 0.5f, 0.0f };
	const gfloat              normal[3] = { 0.0f, 0.0f, 2.0f };
	const gfloat              back[3] = { 0.0f, 0.0f, -1.0f };
	const gfloat              up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat              sideways[3] = { 1.0f, 0.0f, 0.0f };
	GrlImage                 *image;

	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, whole);
	painter = lrg_mesh_painter_new (mesh, 64, 64, NULL);

	/* upright, as on paper */
	lrg_mesh_painter_set_brush_image (painter, quarters);
	lrg_mesh_painter_set_brush_radius (painter, 0.25f);
	lrg_mesh_painter_begin_stroke (painter);
	lrg_mesh_painter_stroke_to (painter, middle, 1.0f);
	lrg_mesh_painter_end_stroke (painter);
	image = active_image (painter);
	assert_color (image, 22, 22, 255, 0, 0, 255);
	assert_color (image, 42, 22, 0, 255, 0, 255);
	assert_color (image, 22, 42, 0, 0, 255, 255);
	assert_color (image, 42, 42, 255, 255, 255, 255);
	g_assert_cmpuint (alpha_at (image, 10, 32), ==, 0);
	lrg_mesh_painter_set_brush_image (painter, NULL);

	/* a decal the size of the card, then one turned a quarter */
	g_assert_true (lrg_mesh_painter_project_decal (painter, quarters, middle, normal, up, 1.0f, 1.0f, 0.1f, 1.0f));
	image = active_image (painter);
	assert_color (image, 5, 5, 255, 0, 0, 255);
	assert_color (image, 60, 5, 0, 255, 0, 255);
	assert_color (image, 5, 60, 0, 0, 255, 255);
	g_assert_true (lrg_mesh_painter_project_decal (painter, quarters, middle, normal, sideways, 1.0f, 1.0f,
	                                               0.1f, 1.0f));
	image = active_image (painter);
	assert_color (image, 60, 5, 255, 0, 0, 255);
	assert_color (image, 60, 60, 0, 255, 0, 255);

	/* from behind there is nothing to stick to */
	lrg_image_document_add_layer (lrg_mesh_painter_get_document (painter), NULL);
	g_assert_true (lrg_mesh_painter_project_decal (painter, quarters, middle, back, up, 1.0f, 1.0f, 0.1f, 1.0f));
	g_assert_cmpuint (alpha_at (active_image (painter), 32, 32), ==, 0);
	g_assert_false (lrg_mesh_painter_project_decal (painter, quarters, middle, up, up, 1.0f, 1.0f, 0.1f, 1.0f));
}

/* A slide on a ball with a card before half of it. */
static void
test_projection (void)
{
	g_autoptr(LrgMeshData)    mesh = shape_sphere (64, 128, 1.0f);
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(GrlImage)       quarters = new_quarters (64);
	g_autoptr(GError)         error = NULL;
	const gfloat              eye[3] = { 0.0f, 0.0f, 5.0f };
	const gfloat              target[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat              view_from[3] = { 0.3f, 0.3f, 1.0f };
	const gint                width = 256;
	const gint                height = 128;
	gfloat                    view[16];
	gfloat                    projection[16];
	gfloat                    matrix[16];
	guint                     pass;
	gint                      i;

	/* covers x > 0 as seen from the eye */
	add_card (mesh, 0.0f, -2.0f, 2.0f, 2.0f, 2.0f, TRUE, whole);
	painter = lrg_mesh_painter_new (mesh, (guint) width, (guint) height, &error);
	g_assert_no_error (error);
	lrg_math3d_look_at (eye, target, up, view);
	lrg_math3d_perspective (40.0f * (gfloat) G_PI / 180.0f, 1.0f, 0.1f, 100.0f, projection);
	lrg_math3d_multiply (projection, view, matrix);

	for (pass = 0; pass < 2; pass++)
	{
		GrlImage *image;
		guint     n_seen = 0;

		if (pass == 1)
			lrg_image_document_add_layer (lrg_mesh_painter_get_document (painter), "through");
		g_assert_true (lrg_mesh_painter_project_image (painter, quarters, matrix, 1.0f, pass == 1));
		image = active_image (painter);
		if (pass == 1)
			shape_picture (mesh, view_from, image, NULL, NULL, 0, "paint-projection");
		for (i = 0; i < width * height; i++)
		{
			gfloat p[3];
			gfloat facing;

			ball_point (i % width, i / width, width, height, 1.0f, p);
			facing = p[2] * 5.0f - 1.0f;   /* > 0: visible from the eye */
			if (fabsf (p[0]) < 0.05f || fabsf (p[1]) < 0.05f)
				continue;
			if (facing < -0.1f)
				continue;   /* the card shares these texels, see below */
			if (p[0] > 0.0f && pass == 0)
				continue;
			/* well inside the angle */
			if (facing > 2.5f)
			{
				assert_color (image, i % width, i / width, p[1] > 0.0f && p[0] > 0.0f ? 0 : p[1] > 0.0f ? 255
				              : p[0] > 0.0f ? 255 : 0, p[0] > 0.0f ? 255 : 0, p[1] > 0.0f ? 0 : 255, 255);
				n_seen++;
			}
		}
		g_assert_cmpuint (n_seen, >, 500);
	}
}

/* The same with a card that has texels of its own: its shadow is empty. */
static void
test_projection_shadow (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(GrlImage)       quarters = new_quarters (64);
	const gfloat              eye[3] = { 0.5f, 0.5f, 5.0f };
	const gfloat              target[3] = { 0.5f, 0.5f, 0.0f };
	const gfloat              up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                    view[16];
	gfloat                    projection[16];
	gfloat                    matrix[16];
	GrlImage                 *image;

	/* a wall, and a small card before its lower left */
	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, left_half);
	add_card (mesh, 0.1f, 0.1f, 0.4f, 0.4f, 0.5f, TRUE, right_half);
	painter = lrg_mesh_painter_new (mesh, 128, 64, NULL);
	lrg_math3d_look_at (eye, target, up, view);
	lrg_math3d_ortho (-0.5f, 0.5f, -0.5f, 0.5f, 0.1f, 10.0f, projection);
	lrg_math3d_multiply (projection, view, matrix);
	g_assert_true (lrg_mesh_painter_project_image (painter, quarters, matrix, 1.0f, FALSE));
	image = active_image (painter);
	assert_color (image, 16, 16, 255, 0, 0, 255);          /* open wall */
	g_assert_cmpuint (alpha_at (image, 16, 48), ==, 0);    /* behind the card */
	assert_color (image, 96, 32, 0, 0, 255, 255);          /* the card has it */
	assert_color (image, 48, 48, 255, 255, 255, 255);
	g_assert_true (lrg_mesh_painter_project_image (painter, quarters, matrix, 1.0f, TRUE));
	assert_color (active_image (painter), 16, 48, 0, 0, 255, 255);
}

static void
test_vertex_colors (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) plain = NULL;
	g_autoptr(LrgMeshPainter) painter = NULL;
	const gfloat              orange[4] = { 1.0f, 0.5f, 0.2f, 1.0f };
	gfloat                    linear[4];

	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, whole);
	plain = lrg_mesh_painter_new (mesh, 16, 16, NULL);
	g_assert_false (lrg_mesh_painter_paint_vertex_colors (plain));
	lrg_mesh_data_color_from_srgb (orange, linear);
	lrg_mesh_data_fill_color (mesh, linear[0], linear[1], linear[2], linear[3]);
	painter = lrg_mesh_painter_new (mesh, 16, 16, NULL);
	g_assert_true (lrg_mesh_painter_paint_vertex_colors (painter));
	assert_color (active_image (painter), 8, 8, 255, 128, 51, 255);
	g_assert_nonnull (lrg_mesh_painter_get_surface (painter));
}

/* Another layer chosen in the middle of a stroke stays as it is. */
static void
test_layer_change_in_stroke (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	LrgImageDocument         *document;
	const gfloat              middle[3] = { 0.5f, 0.5f, 0.0f };

	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, whole);
	painter = lrg_mesh_painter_new (mesh, 64, 64, NULL);
	document = lrg_mesh_painter_get_document (painter);
	lrg_mesh_painter_set_brush_color (painter, 1.0f, 0.0f, 0.0f, 1.0f);
	lrg_mesh_painter_fill (painter, -1);
	lrg_mesh_painter_set_brush_color (painter, 0.0f, 0.0f, 1.0f, 0.5f);
	g_assert_true (lrg_mesh_painter_begin_stroke (painter));
	lrg_image_document_add_layer (document, "other");
	lrg_mesh_painter_stroke_to (painter, middle, 1.0f);
	lrg_mesh_painter_end_stroke (painter);
	g_assert_cmpuint (alpha_at (active_image (painter), 32, 32), ==, 0);
}

/* Normals of no length: the triangle's own are used. */
static void
test_zero_normals (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(GrlImage)       quarters = new_quarters (32);
	const gfloat              middle[3] = { 0.5f, 0.5f, 0.0f };
	const gfloat              normal[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat              up[3] = { 0.0f, 1.0f, 0.0f };

	add_card (mesh, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, TRUE, whole);
	memset (lrg_mesh_data_edit_normals (mesh), 0, 4 * 3 * sizeof (gfloat));
	painter = lrg_mesh_painter_new (mesh, 64, 64, NULL);
	g_assert_true (lrg_mesh_painter_project_decal (painter, quarters, middle, normal, up, 1.0f, 1.0f, 0.1f, 1.0f));
	assert_color (active_image (painter), 5, 5, 255, 0, 0, 255);
}

/* An unwrapped body: a stroke is whole in 3D however the charts lie. */
static void
test_unwrapped (void)
{
	static const ShapeCone cones[] = {
		{ { 0.0f, 0.2f, -0.18f }, { 0.0f, 0.2f, 0.15f }, 0.17f, 0.19f },
		{ { 0.0f, 0.3f, 0.24f }, { 0.0f, 0.57f, 0.28f }, 0.09f, 0.1f },
		{ { 0.0f, 0.54f, 0.38f }, { 0.0f, 0.53f, 0.48f }, 0.045f, 0.03f }
	};
	g_autoptr(LrgMeshData)    mesh = shape_body (cones, 3, 0.03f, 0.05f);
	g_autoptr(LrgUvUnwrap)    unwrap = lrg_uv_unwrap_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(LrgMeshSurface) surface = NULL;
	g_autoptr(GError)         error = NULL;
	const gfloat              view[3] = { 1.0f, 0.3f, 0.3f };
	LrgMeshPoint             *points;
	GrlImage                 *image;
	guint                     n = 0;
	guint                     i;
	guint                     n_checked = 0;

	lrg_uv_unwrap_set_resolution (unwrap, 512);
	lrg_uv_unwrap_set_padding (unwrap, 4);
	g_assert_true (lrg_mesh_data_unwrap (mesh, unwrap, LRG_MESH_ATTRIBUTE_UV, &error));
	g_assert_no_error (error);
	painter = lrg_mesh_painter_new (mesh, 512, 512, &error);
	g_assert_no_error (error);
	lrg_mesh_painter_set_padding (painter, 2);
	lrg_mesh_painter_set_brush_color (painter, 0.95f, 0.75f, 0.2f, 1.0f);
	lrg_mesh_painter_fill (painter, -1);
	lrg_image_document_add_layer (lrg_mesh_painter_get_document (painter), "ring");
	lrg_mesh_painter_set_brush_color (painter, 0.1f, 0.3f, 0.6f, 1.0f);
	lrg_mesh_painter_set_brush_radius (painter, 0.05f);
	lrg_mesh_painter_set_brush_hardness (painter, 0.8f);
	lrg_mesh_painter_begin_stroke (painter);
	for (i = 0; i <= 48; i++)
	{
		gfloat a = i * 2.0f * (gfloat) G_PI / 48.0f;
		gfloat p[3] = { 0.12f * sinf (a), 0.42f, 0.26f + 0.12f * cosf (a) };

		g_assert_true (lrg_mesh_painter_stroke_to (painter, p, 1.0f));
	}
	lrg_mesh_painter_end_stroke (painter);
	image = lrg_mesh_painter_get_image (painter);
	shape_picture (mesh, view, image, NULL, NULL, 0, "paint-duck");
	shape_save_image (image, "paint-duck-texture");

	/* look the texture up all over the mesh: blue in the ring, else yellow */
	surface = lrg_mesh_surface_new (mesh, NULL, NULL);
	points = lrg_mesh_surface_sample_points (surface, 20000, 3, &n);
	for (i = 0; i < n; i++)
	{
		g_autoptr(GrlColor) c = NULL;
		gfloat              uv[4];

		lrg_mesh_data_interpolate (mesh, LRG_MESH_ATTRIBUTE_UV, points[i].triangle, points[i].u, points[i].v,
		                           uv);
		c = grl_image_get_pixel (image, (gint) CLAMP (uv[0] * 512.0f, 0.0f, 511.0f),
		                         (gint) CLAMP (uv[1] * 512.0f, 0.0f, 511.0f));
		g_assert_cmpuint (c->a, ==, 255);
		if (points[i].position[1] < 0.3f)
			g_assert_cmpuint (c->r, >, 230);
		else if (fabsf (points[i].position[1] - 0.42f) < 0.025f)
		{
			g_assert_cmpuint (c->r, <, 60);
			n_checked++;
		}
	}
	g_assert_cmpuint (n_checked, >, 200);
	g_free (points);
}

/* A mesh so large that squares of its size are no floats any more: the
 * stroke has as many dabs as on a small one, and paints. */
static void
test_huge_mesh (void)
{
	g_autoptr(LrgMeshData)    mesh = shape_sphere (16, 24, 1e20f);
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(GrlImage)       image = NULL;
	g_autoptr(GError)         error = NULL;
	const gfloat              from[3] = { 1e20f, 0.0f, 0.0f };
	const gfloat              to[3] = { 0.0f, 0.0f, 1e20f };
	const guint8             *pixels;
	gsize                     size = 0;
	gsize                     i;
	guint                     n = 0;
	gint64                    began;

	painter = lrg_mesh_painter_new (mesh, 256, 256, &error);
	g_assert_no_error (error);
	began = g_get_monotonic_time ();
	g_assert_true (lrg_mesh_painter_begin_stroke (painter));
	lrg_mesh_painter_stroke_to (painter, from, 1.0f);
	lrg_mesh_painter_stroke_to (painter, to, 1.0f);
	lrg_mesh_painter_end_stroke (painter);
	g_assert_cmpint (g_get_monotonic_time () - began, <, 20 * G_USEC_PER_SEC);
	image = g_object_ref (lrg_mesh_painter_get_image (painter));
	pixels = grl_image_get_pixels (image, &size);
	for (i = 3; i < size; i += 4)
		n += pixels[i] > 0;
	g_assert_cmpuint (n, >, 500);
	g_assert_cmpuint (n, <, 256 * 256 / 4);
}

/* Undo of large textures may not take all memory. */
static void
test_undo_memory (void)
{
	static const guint     sizes[3][2] = { { 64, 64 }, { 2048, 32 }, { 4096, 8 } };
	g_autoptr(LrgMeshData) mesh = shape_sphere (8, 12, 1.0f);
	guint                  i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(GError)         error = NULL;
		g_autoptr(LrgMeshPainter) painter = lrg_mesh_painter_new (mesh, sizes[i][0], sizes[i][0], &error);

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_image_document_get_undo_limit (lrg_mesh_painter_get_document (painter)), ==,
		                  sizes[i][1]);
	}
}

/* A few triangles whose uvs repeat a small texture: an error, not 4 GiB. */
static void
test_repeated (void)
{
	g_autoptr(LrgMeshData)    mesh = lrg_mesh_data_new ();
	g_autoptr(LrgMeshPainter) painter = NULL;
	g_autoptr(LrgMeshPainter) fine = NULL;
	g_autoptr(LrgMeshBaker)   baker = NULL;
	g_autoptr(GrlImage)       map = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	for (i = 0; i < 4; i++)
	{
		const gfloat uv[2] = { i == 1 || i == 2 ? 60.0f : 0.0f, i >= 2 ? 60.0f : 0.0f };

		lrg_mesh_data_add_vertex (mesh, uv[0], uv[1], 0.0f);
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_UV, i, uv);
	}
	lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	fine = lrg_mesh_painter_new (mesh, 32, 32, &error);
	g_assert_no_error (error);
	g_assert_nonnull (fine);
	for (i = 0; i < 7; i++)
		lrg_mesh_data_add_quad (mesh, 0, 1, 2, 3);
	painter = lrg_mesh_painter_new (mesh, 64, 64, &error);
	g_assert_null (painter);
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_clear_error (&error);

	/* a baker needs one place per texel only */
	baker = lrg_mesh_baker_new (mesh, NULL, &error);
	g_assert_no_error (error);
	lrg_mesh_baker_set_size (baker, 64, 64);
	map = lrg_mesh_baker_bake (baker, LRG_MESH_BAKE_HEIGHT, &error);
	g_assert_no_error (error);
	g_assert_nonnull (map);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/mesh-painter/settings", test_settings);
	g_test_add_func ("/mesh-painter/stroke-over-seam", test_stroke_over_seam);
	g_test_add_func ("/mesh-painter/opacity-erase-undo", test_opacity_erase_undo);
	g_test_add_func ("/mesh-painter/layers", test_layers);
	g_test_add_func ("/mesh-painter/stroke-without-paint", test_stroke_without_paint);
	g_test_add_func ("/mesh-painter/thin-and-mirrored", test_thin_and_mirrored);
	g_test_add_func ("/mesh-painter/padding", test_padding);
	g_test_add_func ("/mesh-painter/stamp-and-decal", test_stamp_and_decal);
	g_test_add_func ("/mesh-painter/projection", test_projection);
	g_test_add_func ("/mesh-painter/projection-shadow", test_projection_shadow);
	g_test_add_func ("/mesh-painter/vertex-colors", test_vertex_colors);
	g_test_add_func ("/mesh-painter/unwrapped", test_unwrapped);
	g_test_add_func ("/mesh-painter/layer-change-in-stroke", test_layer_change_in_stroke);
	g_test_add_func ("/mesh-painter/zero-normals", test_zero_normals);
	g_test_add_func ("/mesh-painter/repeated", test_repeated);
	g_test_add_func ("/mesh-painter/huge-mesh", test_huge_mesh);
	g_test_add_func ("/mesh-painter/undo-memory", test_undo_memory);

	return g_test_run ();
}
