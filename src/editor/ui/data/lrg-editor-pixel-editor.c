/* lrg-editor-pixel-editor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorPixelEditor: drawing pixel art in a tab.
 *
 * All drawing is the document's (press, drag, release on pixels); this file
 * maps the pointer to pixels, shows the picture, and puts every operation of
 * the document on a button.  The picture is a texture made anew when the
 * document's serial moves: the flattened frame over a checker, composited on
 * the CPU, so transparency looks the same at every zoom.  The frames share a
 * second texture of small pictures, which the strip and the preview draw
 * from; it follows a moment after the last change.
 */

#include "config.h"

#define LRG_EDITOR_PANEL_INTERNAL
#include "lrg-editor-pixel-editor.h"
#include "../lrg-editor-app-private.h"
#include "../../lrg-editor-pixel-document-private.h"
#include "../lrg-editor-console-panel.h"
#include "../../../atlas/lrg-sprite-sheet.h"
#include "../../../atlas/lrg-sprite-animation.h"
#include "../../../ui/lrg-color-picker.h"
#include "../../../ui/lrg-custom-widget.h"
#include "../../../ui/lrg-dialog.h"
#include "../../../ui/lrg-hbox.h"
#include "../../../ui/lrg-label.h"
#include "../../../ui/lrg-scroll-box.h"
#include "../../../ui/lrg-slider.h"
#include "../../../ui/lrg-spin-box.h"
#include "../../../ui/lrg-text-input.h"
#include "../../../ui/lrg-ui-actions.h"
#include "../../../ui/lrg-ui-event.h"
#include "../../../ui/lrg-vbox.h"
#include "../../../paint/lrg-paint-list.h"
#include "../../../pixelart/lrg-pixel-cleanup.h"

#include <math.h>
#include <raylib.h>
#include <string.h>

#define SET_KEY      "lrg-pixel-editors"
#define DIALOG_KEY   "lrg-editor-dialog"
#define MIN_ZOOM     (0.125f)
#define MAX_ZOOM     (64.0f)
#define GRID_ZOOM    (6.0f)      /* the grid would hide smaller pixels */
#define THUMB        (48)        /* side of a small picture of a frame */
#define THUMB_COLS   (32)
#define THUMB_MAX    (1024)
#define THUMB_DELAY  (0.15f)
#define LEFT_WIDTH   (176.0f)
#define RIGHT_WIDTH  (252.0f)
#define STRIP_CELL   (62.0f)
#define SWATCH       (20.0f)

#define RESPONSE_SAVE    (1)
#define RESPONSE_DISCARD (2)

/* The tools in the order of their buttons. */
static const struct
{
	LrgEditorPixelTool  tool;
	const gchar        *label;
	const gchar        *key;     /* shown in the button and pressed */
	GrlKey              code;
} tools[] = {
	{ LRG_EDITOR_PIXEL_TOOL_PENCIL, "Pencil", "B", GRL_KEY_B },
	{ LRG_EDITOR_PIXEL_TOOL_ERASER, "Eraser", "E", GRL_KEY_E },
	{ LRG_EDITOR_PIXEL_TOOL_LINE, "Line", "L", GRL_KEY_L },
	{ LRG_EDITOR_PIXEL_TOOL_RECTANGLE, "Box", "U", GRL_KEY_U },
	{ LRG_EDITOR_PIXEL_TOOL_ELLIPSE, "Ellipse", "O", GRL_KEY_O },
	{ LRG_EDITOR_PIXEL_TOOL_FILL, "Fill", "G", GRL_KEY_G },
	{ LRG_EDITOR_PIXEL_TOOL_GRADIENT, "Blend", "D", GRL_KEY_D },
	{ LRG_EDITOR_PIXEL_TOOL_SHADE, "Shade", "H", GRL_KEY_H },
	{ LRG_EDITOR_PIXEL_TOOL_PICKER, "Pick", "I", GRL_KEY_I },
	{ LRG_EDITOR_PIXEL_TOOL_SELECT, "Select", "M", GRL_KEY_M },
	{ LRG_EDITOR_PIXEL_TOOL_WAND, "Wand", "W", GRL_KEY_W },
	{ LRG_EDITOR_PIXEL_TOOL_MOVE, "Move", "V", GRL_KEY_V }
};

/* Switches of the document (or, with a mask, one bit of its mirror). */
static const struct
{
	const gchar *name;
	const gchar *label;
	const gchar *prop;
	guint        mask;
} switches[] = {
	{ "pixel-filled", "Filled", "filled", 0 },
	{ "pixel-connected", "Connected", "contiguous", 0 },
	{ "pixel-mirror-x", "Mirror X", "mirror", LRG_PIXEL_MIRROR_HORIZONTAL },
	{ "pixel-mirror-y", "Mirror Y", "mirror", LRG_PIXEL_MIRROR_VERTICAL },
	{ "pixel-tile-x", "Tile X", "tile-x", 0 },
	{ "pixel-tile-y", "Tile Y", "tile-y", 0 },
	{ "pixel-perfect", "Smooth line", "pixel-perfect", 0 }
};

struct _LrgEditorPixelEditor
{
	LrgContainer            parent_instance;

	LrgEditorApp           *app;        /* weak */
	LrgEditorPixelDocument *document;
	gchar                  *panel_id;
	gboolean                closing;
	gboolean                syncing;    /* widgets follow the document */

	/* children */
	LrgWidget              *toolbar;
	LrgWidget              *title;
	LrgWidget              *left;
	LrgWidget              *canvas;
	LrgWidget              *right;
	LrgWidget              *bottom;

	LrgWidget              *undo_chip;
	LrgWidget              *redo_chip;
	LrgWidget              *save_chip;
	LrgWidget              *grid_chip;
	LrgWidget              *zoom_chip;
	LrgWidget              *tool_chips[G_N_ELEMENTS (tools)];
	LrgWidget              *switch_chips[G_N_ELEMENTS (switches)];
	LrgWidget              *round_chip;
	LrgSpinBox             *brush;
	LrgSpinBox             *tolerance;
	LrgColorPicker         *pickers[2];
	LrgWidget              *palette;
	LrgWidget              *layers;
	LrgTextInput           *layer_name;
	LrgSlider              *layer_opacity;
	guint                   opacity_serial;    /* of the document after a change by this drag, 0 for none */
	guint                   opacity_layer;
	LrgWidget              *strip;
	LrgWidget              *preview;
	LrgWidget              *play_chip;
	LrgWidget              *onion_chip;
	LrgSpinBox             *duration;

	/* the canvas */
	gfloat                  zoom;       /* 0 fits */
	gfloat                  pan_x;      /* screen pixels from the middle */
	gfloat                  pan_y;
	gboolean                grid;
	gboolean                hover;
	gint                    hover_x;
	gint                    hover_y;
	gboolean                panning;
	gfloat                  grab_x;
	gfloat                  grab_y;
	gfloat                  strip_scroll;

	/* textures */
	GrlTexture             *texture;
	guint                   texture_serial;
	gboolean                texture_dark;
	GrlTexture             *thumbs;
	guint                   thumbs_serial;
	gfloat                  thumbs_wait;
	gint                    thumb_width;
	gint                    thumb_height;
	guint                   synced_serial;

	/* the preview */
	gboolean                playing;
	gdouble                 play_time;
	guint                   play_frame;
};

G_DEFINE_FINAL_TYPE (LrgEditorPixelEditor, lrg_editor_pixel_editor, LRG_TYPE_CONTAINER)

static void sync_widgets (LrgEditorPixelEditor *self);

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static gpointer
add_to (gpointer box,
        gpointer child)
{
	lrg_container_add_child (LRG_CONTAINER (box), LRG_WIDGET (child));
	g_object_unref (child);
	return child;
}

static LrgPixelAnimation *
animation_of (LrgEditorPixelEditor *self)
{
	return lrg_editor_pixel_document_get_animation (self->document);
}

static LrgImageDocument *
layers_of (LrgEditorPixelEditor *self)
{
	return lrg_editor_pixel_document_get_image_document (self->document);
}

static void
notify (LrgEditorPixelEditor *self,
        gint                  level,
        const gchar          *text)
{
	if (self->app != NULL)
		editor_app_notify (self->app, level, "%s", text);
}

/* The drawing tabs of an app, the one used last at the end (borrowed). */
static GPtrArray *
editors (LrgEditorApp *app)
{
	GPtrArray *all = g_object_get_data (G_OBJECT (app), SET_KEY);

	if (all == NULL)
	{
		all = g_ptr_array_new ();
		g_object_set_data_full (G_OBJECT (app), SET_KEY, all, (GDestroyNotify) g_ptr_array_unref);
	}
	return all;
}

static void
set_used (LrgEditorPixelEditor *self)
{
	GPtrArray *all = self->app != NULL ? editors (self->app) : NULL;

	if (all != NULL && g_ptr_array_remove (all, self))
		g_ptr_array_add (all, self);
	/* pixel.* methods without a path mean this one, too */
	if (self->app != NULL)
		lrg_editor_pixel_document_find (self->app->editor, lrg_editor_pixel_document_get_path (self->document));
}

/* After a click on a button, a swatch or a frame, keys draw again. */
static void
focus_canvas (LrgEditorPixelEditor *self)
{
	set_used (self);
	if (self->app != NULL && self->app->canvas != NULL && !self->closing &&
	    lrg_editor_view_state_get_dialog (self->app->view) == NULL)
		lrg_canvas_set_focused_widget (self->app->canvas, self->canvas);
}

static gboolean
is_dark (LrgTheme *theme)
{
	const GrlColor *c = lrg_theme_get_color (theme, LRG_THEME_COLOR_SURFACE);

	return c->r * 3 + c->g * 6 + c->b < 1280;
}

/* ==========================================================================
 * The canvas: where the picture lies
 * ========================================================================== */

static gfloat
fit_zoom (LrgEditorPixelEditor *self)
{
	gfloat w = (gfloat) lrg_image_document_get_width (layers_of (self));
	gfloat h = (gfloat) lrg_image_document_get_height (layers_of (self));
	gfloat z = MIN ((lrg_widget_get_width (self->canvas) - 32.0f) / w, (lrg_widget_get_height (self->canvas) - 32.0f) / h);

	/* whole factors keep pixels equally large */
	if (z >= 1.0f)
		z = floorf (z);
	return CLAMP (z, MIN_ZOOM, MAX_ZOOM);
}

static void
view_origin (LrgEditorPixelEditor *self,
             gfloat               *x,
             gfloat               *y,
             gfloat               *zoom)
{
	gfloat z = self->zoom > 0.0f ? self->zoom : fit_zoom (self);
	gfloat w = (gfloat) lrg_image_document_get_width (layers_of (self)) * z;
	gfloat h = (gfloat) lrg_image_document_get_height (layers_of (self)) * z;

	*x = floorf (lrg_widget_get_world_x (self->canvas) + (lrg_widget_get_width (self->canvas) - w) * 0.5f + self->pan_x);
	*y = floorf (lrg_widget_get_world_y (self->canvas) + (lrg_widget_get_height (self->canvas) - h) * 0.5f + self->pan_y);
	*zoom = z;
}

static void
pixel_at (LrgEditorPixelEditor *self,
          gfloat                x,
          gfloat                y,
          gint                 *px,
          gint                 *py)
{
	gfloat ox, oy, z;

	view_origin (self, &ox, &oy, &z);
	*px = (gint) floorf (CLAMP ((x - ox) / z, -65536.0f, 65536.0f));
	*py = (gint) floorf (CLAMP ((y - oy) / z, -65536.0f, 65536.0f));
}

void
lrg_editor_pixel_editor_pixel_to_canvas (LrgEditorPixelEditor *self,
                                         gint                  x,
                                         gint                  y,
                                         gfloat               *canvas_x,
                                         gfloat               *canvas_y)
{
	gfloat ox, oy, z;

	g_return_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self));
	g_return_if_fail (canvas_x != NULL && canvas_y != NULL);

	view_origin (self, &ox, &oy, &z);
	*canvas_x = ox + ((gfloat) x + 0.5f) * z;
	*canvas_y = oy + ((gfloat) y + 0.5f) * z;
}

/* Zooms by one step, keeping what is at X, Y where it is. */
static void
zoom_step (LrgEditorPixelEditor *self,
           gint                  step,
           gfloat                x,
           gfloat                y)
{
	static const gfloat levels[] = {
		0.125f, 0.25f, 0.5f, 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f, 24.0f, 32.0f, 48.0f, 64.0f
	};
	gfloat ox, oy, z, next, nx, ny;
	guint  i;

	view_origin (self, &ox, &oy, &z);
	next = z;
	if (step > 0)
	{
		for (i = 0; i < G_N_ELEMENTS (levels) && levels[i] <= z * 1.001f; i++)
			;
		next = levels[MIN (i, G_N_ELEMENTS (levels) - 1)];
	}
	else
	{
		for (i = G_N_ELEMENTS (levels); i > 0 && levels[i - 1] >= z * 0.999f; i--)
			;
		next = levels[i > 0 ? i - 1 : 0];
	}
	nx = x - (x - ox) / z * next;
	ny = y - (y - oy) / z * next;
	self->zoom = next;
	self->pan_x = nx - (lrg_widget_get_world_x (self->canvas) + (lrg_widget_get_width (self->canvas) -
	              (gfloat) lrg_image_document_get_width (layers_of (self)) * next) * 0.5f);
	self->pan_y = ny - (lrg_widget_get_world_y (self->canvas) + (lrg_widget_get_height (self->canvas) -
	              (gfloat) lrg_image_document_get_height (layers_of (self)) * next) * 0.5f);
	sync_widgets (self);
}

static void
zoom_middle (LrgEditorPixelEditor *self,
             gint                  step)
{
	zoom_step (self, step, lrg_widget_get_world_x (self->canvas) + lrg_widget_get_width (self->canvas) * 0.5f,
	           lrg_widget_get_world_y (self->canvas) + lrg_widget_get_height (self->canvas) * 0.5f);
}

/* ==========================================================================
 * Textures
 * ========================================================================== */

/* IMAGE over a checker of CELL pixels, in place. */
static void
over_checker (GrlImage *image,
              gboolean  dark,
              gint      cell)
{
	guint8 *p = grl_image_get_pixels (image, NULL);
	gint    w = grl_image_get_width (image);
	gint    h = grl_image_get_height (image);
	gint    x, y, k;

	for (y = 0; y < h; y++)
	{
		for (x = 0; x < w; x++, p += 4)
		{
			guint paper = ((x / cell + y / cell) & 1) != 0 ? (dark ? 58 : 222) : (dark ? 74 : 246);
			guint a = p[3];

			for (k = 0; k < 3; k++)
				p[k] = (guint8) ((p[k] * a + paper * (255 - a) + 127) / 255);
			p[3] = 255;
		}
	}
}

static void
sync_texture (LrgEditorPixelEditor *self,
              gboolean              dark)
{
	guint               serial = lrg_editor_pixel_document_get_serial (self->document);
	g_autoptr(GrlImage) image = NULL;
	gint                size;

	if (self->texture != NULL && serial == self->texture_serial && dark == self->texture_dark)
		return;
	self->texture_serial = serial;
	self->texture_dark = dark;
	g_clear_object (&self->texture);
	if (!IsWindowReady ())
		return;
	image = lrg_editor_pixel_document_render (self->document, TRUE);
	if (image == NULL)
		return;
	size = MAX (grl_image_get_width (image), grl_image_get_height (image));
	over_checker (image, dark, size <= 24 ? 2 : size <= 64 ? 4 : size <= 256 ? 8 : 16);
	self->texture = grl_texture_new_from_image (image);
	if (self->texture != NULL)
		grl_texture_set_filter (self->texture, GRL_TEXTURE_FILTER_POINT);
}

/* The small pictures, one cell per frame.  Never enlarged. */
static void
build_thumbs (LrgEditorPixelEditor *self)
{
	guint                n = MIN (lrg_pixel_animation_get_n_frames (animation_of (self)), THUMB_MAX);
	gint                 w = lrg_image_document_get_width (layers_of (self));
	gint                 h = lrg_image_document_get_height (layers_of (self));
	gint                 rows = (gint) (n + THUMB_COLS - 1) / THUMB_COLS;
	const GrlColor       clear = { 0, 0, 0, 0 };
	g_autoptr(GrlImage)  sheet = NULL;
	guint                f;

	self->thumbs_serial = lrg_editor_pixel_document_get_serial (self->document);
	if (w > h)
	{
		self->thumb_width = MIN (w, THUMB);
		self->thumb_height = MAX (h * self->thumb_width / w, 1);
	}
	else
	{
		self->thumb_height = MIN (h, THUMB);
		self->thumb_width = MAX (w * self->thumb_height / h, 1);
	}
	g_clear_object (&self->thumbs);
	if (!IsWindowReady ())
		return;
	sheet = grl_image_new_color (MIN ((gint) n, THUMB_COLS) * THUMB, rows * THUMB, &clear);
	grl_image_set_format (sheet, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
	for (f = 0; f < n; f++)
	{
		g_autoptr(GrlImage) image = lrg_pixel_animation_flatten_frame (animation_of (self), f);
		g_autoptr(GrlImage) small = NULL;

		small = w > THUMB || h > THUMB ? grl_image_resized (image, self->thumb_width, self->thumb_height)
		                               : g_object_ref (image);
		grl_image_draw_image_at (sheet, small, (gint) (f % THUMB_COLS) * THUMB, (gint) (f / THUMB_COLS) * THUMB, NULL);
	}
	self->thumbs = grl_texture_new_from_image (sheet);
	if (self->thumbs != NULL)
		grl_texture_set_filter (self->thumbs, GRL_TEXTURE_FILTER_POINT);
}

/* Paints the small picture of a frame into a box, over a checker colour. */
static void
paint_frame (LrgEditorPixelEditor *self,
             LrgPaintList         *list,
             LrgTheme             *theme,
             guint                 frame,
             gfloat                x,
             gfloat                y,
             gfloat                size)
{
	static const GrlColor white = { 255, 255, 255, 255 };
	GrlColor              paper = { 74, 74, 74, 255 };
	GrlRectangle          from;
	gfloat                scale, w, h;

	if (self->thumb_width < 1 || self->thumb_height < 1)
		return;
	if (!is_dark (theme))
		paper.r = paper.g = paper.b = 236;
	scale = size / (gfloat) MAX (self->thumb_width, self->thumb_height);
	if (scale > 1.0f)
		scale = floorf (scale);
	w = (gfloat) self->thumb_width * scale;
	h = (gfloat) self->thumb_height * scale;
	x = floorf (x + (size - w) * 0.5f);
	y = floorf (y + (size - h) * 0.5f);
	lrg_paint_list_rect (list, x, y, w, h, 0.0f, &paper);
	if (self->thumbs == NULL || frame >= THUMB_MAX)
		return;
	from.x = (gfloat) ((frame % THUMB_COLS) * THUMB);
	from.y = (gfloat) ((frame / THUMB_COLS) * THUMB);
	from.width = (gfloat) self->thumb_width;
	from.height = (gfloat) self->thumb_height;
	if (from.x + from.width <= (gfloat) grl_texture_get_width (self->thumbs) &&
	    from.y + from.height <= (gfloat) grl_texture_get_height (self->thumbs))
		lrg_paint_list_image (list, self->thumbs, &from, x, y, w, h, 0.0f, &white);
}

/* ==========================================================================
 * The canvas
 * ========================================================================== */

/* One line of the selection's edge: dark below, light above, so it shows
 * on every colour. */
static void
edge_line (LrgPaintList *list,
           gfloat        x0,
           gfloat        y0,
           gfloat        x1,
           gfloat        y1)
{
	static const GrlColor dark = { 0, 0, 0, 200 };
	static const GrlColor light = { 255, 255, 255, 255 };

	lrg_paint_list_line (list, x0, y0, x1, y1, 3.0f, &dark);
	lrg_paint_list_line (list, x0, y0, x1, y1, 1.0f, &light);
}

/* The edges of the selected pixels, runs of them as one line. */
static void
paint_selection (LrgEditorPixelEditor *self,
                 LrgPaintList         *list,
                 gfloat                ox,
                 gfloat                oy,
                 gfloat                z)
{
	LrgPixelSelection *s = lrg_pixel_painter_get_selection (lrg_editor_pixel_document_get_painter (self->document));
	gint               bx, by, bw, bh, x, y;

	if (!lrg_pixel_selection_get_bounds (s, &bx, &by, &bw, &bh))
		return;
	/* a whole box, or too much to trace */
	if (lrg_pixel_selection_get_n_pixels (s) == (guint) (bw * bh) || bw * bh > 256 * 256)
	{
		gfloat x0 = ox + (gfloat) bx * z, y0 = oy + (gfloat) by * z;
		gfloat x1 = x0 + (gfloat) bw * z, y1 = y0 + (gfloat) bh * z;

		edge_line (list, x0, y0, x1, y0);
		edge_line (list, x0, y1, x1, y1);
		edge_line (list, x0, y0, x0, y1);
		edge_line (list, x1, y0, x1, y1);
		return;
	}
	for (y = by; y <= by + bh; y++)
	{
		gint from = -1;

		for (x = bx; x <= bx + bw; x++)
		{
			gboolean edge = lrg_pixel_selection_contains (s, x, y) != lrg_pixel_selection_contains (s, x, y - 1);

			if (edge && from < 0)
				from = x;
			else if (!edge && from >= 0)
			{
				edge_line (list, ox + (gfloat) from * z, oy + (gfloat) y * z, ox + (gfloat) x * z, oy + (gfloat) y * z);
				from = -1;
			}
		}
	}
	for (x = bx; x <= bx + bw; x++)
	{
		gint from = -1;

		for (y = by; y <= by + bh; y++)
		{
			gboolean edge = lrg_pixel_selection_contains (s, x, y) != lrg_pixel_selection_contains (s, x - 1, y);

			if (edge && from < 0)
				from = y;
			else if (!edge && from >= 0)
			{
				edge_line (list, ox + (gfloat) x * z, oy + (gfloat) from * z, ox + (gfloat) x * z, oy + (gfloat) y * z);
				from = -1;
			}
		}
	}
}

static void
canvas_paint (LrgCustomWidget *widget,
              LrgPaintList    *list,
              gfloat           x,
              gfloat           y,
              gfloat           width,
              gfloat           height,
              gpointer         user_data)
{
	static const GrlColor  white = { 255, 255, 255, 255 };
	LrgEditorPixelEditor  *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgTheme              *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	gint                   w = lrg_image_document_get_width (layers_of (self));
	gint                   h = lrg_image_document_get_height (layers_of (self));
	gfloat                 ox, oy, z;
	GrlColor               line;
	LrgEditorPixelTool     tool;
	guint                  brush;
	gint                   i;

	lrg_paint_list_rect (list, x, y, width, height, 0.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_WINDOW));
	sync_texture (self, is_dark (theme));
	view_origin (self, &ox, &oy, &z);
	lrg_paint_list_push_clip (list, x, y, width, height);
	if (self->texture != NULL)
	{
		GrlRectangle all = { 0.0f, 0.0f, (gfloat) w, (gfloat) h };

		lrg_paint_list_image (list, self->texture, &all, ox, oy, (gfloat) w * z, (gfloat) h * z, 0.0f, &white);
	}
	if (self->grid && z >= GRID_ZOOM)
	{
		/* only the lines that are in view */
		gint x0 = CLAMP ((gint) floorf ((x - ox) / z), 0, w), x1 = CLAMP ((gint) ceilf ((x + width - ox) / z), 0, w);
		gint y0 = CLAMP ((gint) floorf ((y - oy) / z), 0, h), y1 = CLAMP ((gint) ceilf ((y + height - oy) / z), 0, h);

		line.r = line.g = line.b = is_dark (theme) ? 255 : 0;
		for (i = x0; i <= x1; i++)
		{
			line.a = i % 8 == 0 ? 90 : 36;
			lrg_paint_list_rect (list, ox + (gfloat) i * z, oy + (gfloat) y0 * z, 1.0f, (gfloat) (y1 - y0) * z, 0.0f, &line);
		}
		for (i = y0; i <= y1; i++)
		{
			line.a = i % 8 == 0 ? 90 : 36;
			lrg_paint_list_rect (list, ox + (gfloat) x0 * z, oy + (gfloat) i * z, (gfloat) (x1 - x0) * z, 1.0f, 0.0f, &line);
		}
	}
	lrg_paint_list_border (list, ox - 1.0f, oy - 1.0f, (gfloat) w * z + 2.0f, (gfloat) h * z + 2.0f, 0.0f, 1.0f,
	                       lrg_theme_get_color (theme, LRG_THEME_COLOR_BORDER));
	paint_selection (self, list, ox, oy, z);

	/* what the tool would touch */
	g_object_get (self->document, "tool", &tool, "brush-size", &brush, NULL);
	if (self->hover && !self->panning)
	{
		gint size = tool <= LRG_EDITOR_PIXEL_TOOL_LINE ? (gint) brush : 1;
		gint bx = self->hover_x - (size - 1) / 2, by = self->hover_y - (size - 1) / 2;

		if (z >= 3.0f || size > 2)
		{
			static const GrlColor dark = { 0, 0, 0, 190 };

			lrg_paint_list_border (list, ox + (gfloat) bx * z - 2.0f, oy + (gfloat) by * z - 2.0f, (gfloat) size * z + 4.0f,
			                       (gfloat) size * z + 4.0f, 0.0f, 1.0f, &dark);
			lrg_paint_list_border (list, ox + (gfloat) bx * z - 1.0f, oy + (gfloat) by * z - 1.0f, (gfloat) size * z + 2.0f,
			                       (gfloat) size * z + 2.0f, 0.0f, 1.0f, &white);
		}
	}
	/* the axes of symmetry */
	{
		LrgPixelMirror mirror;

		g_object_get (self->document, "mirror", &mirror, NULL);
		if (mirror & LRG_PIXEL_MIRROR_HORIZONTAL)
			lrg_paint_list_line (list, ox + (gfloat) w * z * 0.5f, oy - 8.0f, ox + (gfloat) w * z * 0.5f,
			                     oy + (gfloat) h * z + 8.0f, 1.5f, lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
		if (mirror & LRG_PIXEL_MIRROR_VERTICAL)
			lrg_paint_list_line (list, ox - 8.0f, oy + (gfloat) h * z * 0.5f, ox + (gfloat) w * z + 8.0f,
			                     oy + (gfloat) h * z * 0.5f, 1.5f, lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
	}
	/* the size, and where the pointer is, in the corner */
	{
		g_autofree gchar *text = self->hover ? g_strdup_printf ("%d x %d   %d, %d", w, h, self->hover_x, self->hover_y)
		                                     : g_strdup_printf ("%d x %d", w, h);
		gfloat            fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);

		lrg_paint_list_text (list, lrg_theme_get_ui_font (theme), text, x + 8.0f, y + height - fs - 6.0f, fs, 0.0f,
		                     lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED));
	}
	lrg_paint_list_pop_clip (list);
}

static void
update_hover (LrgEditorPixelEditor *self,
              gfloat                x,
              gfloat                y)
{
	pixel_at (self, x, y, &self->hover_x, &self->hover_y);
	self->hover = self->hover_x >= 0 && self->hover_y >= 0 &&
	              self->hover_x < lrg_image_document_get_width (layers_of (self)) &&
	              self->hover_y < lrg_image_document_get_height (layers_of (self));
}

static void
press_canvas (LrgEditorPixelEditor *self,
              gint                  button)
{
	LrgImageLayer      *layer = lrg_image_document_get_active_layer (layers_of (self));
	LrgEditorPixelTool  tool;

	if (lrg_editor_pixel_document_press (self->document, self->hover_x, self->hover_y, button == 1))
		return;
	g_object_get (self->document, "tool", &tool, NULL);
	/* say why nothing happens */
	if (tool == LRG_EDITOR_PIXEL_TOOL_SHADE)
		notify (self, EDITOR_NOTIFY_INFO, "Shade needs a pixel whose colour is part of a ramp of the palette");
	else if (layer != NULL && lrg_image_layer_get_locked (layer))
		notify (self, EDITOR_NOTIFY_WARNING, "The layer is locked");
	else if (layer != NULL && !lrg_image_layer_get_visible (layer))
		notify (self, EDITOR_NOTIFY_WARNING, "The layer is hidden");
}

static gboolean
canvas_event (LrgCustomWidget  *widget,
              const LrgUIEvent *event,
              gpointer          user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	gfloat                x = lrg_ui_event_get_x (event), y = lrg_ui_event_get_y (event);
	gint                  button = lrg_ui_event_get_button (event);

	switch (lrg_ui_event_get_event_type (event))
	{
	case LRG_UI_EVENT_MOUSE_BUTTON_DOWN:
		focus_canvas (self);
		if (button == 2)
		{
			/* from here on the view is where it is, not fitted */
			if (self->zoom <= 0.0f)
				self->zoom = fit_zoom (self);
			self->panning = TRUE;
			self->grab_x = x - self->pan_x;
			self->grab_y = y - self->pan_y;
			return TRUE;
		}
		update_hover (self, x, y);
		if (lrg_editor_pixel_document_is_drawing (self->document))
			/* the other button gives up */
			lrg_editor_pixel_document_release (self->document, FALSE);
		else
			press_canvas (self, button);
		return TRUE;
	case LRG_UI_EVENT_MOUSE_MOVE:
		if (self->panning)
		{
			self->pan_x = x - self->grab_x;
			self->pan_y = y - self->grab_y;
			return TRUE;
		}
		update_hover (self, x, y);
		if (lrg_editor_pixel_document_is_drawing (self->document))
		{
			lrg_editor_pixel_document_drag (self->document, self->hover_x, self->hover_y);
			return TRUE;
		}
		return FALSE;
	case LRG_UI_EVENT_MOUSE_BUTTON_UP:
		if (button == 2)
			self->panning = FALSE;
		else if (lrg_editor_pixel_document_is_drawing (self->document))
			lrg_editor_pixel_document_release (self->document, TRUE);
		return TRUE;
	case LRG_UI_EVENT_POINTER_LEAVE:
		self->hover = FALSE;
		return FALSE;
	case LRG_UI_EVENT_SCROLL:
		if (lrg_ui_event_get_scroll_y (event) != 0.0f)
			zoom_step (self, lrg_ui_event_get_scroll_y (event) > 0.0f ? 1 : -1, x, y);
		return TRUE;
	default:
		return FALSE;
	}
}

/* ==========================================================================
 * The palette
 * ========================================================================== */

static guint
palette_columns (gfloat width)
{
	return (guint) MAX (floorf (width / SWATCH), 1.0f);
}

static void
palette_measure (LrgCustomWidget     *widget,
                 gfloat               avail_width,
                 gfloat               avail_height,
                 LrgCustomWidgetSize *size,
                 gpointer             user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	guint                 n = lrg_palette_get_n_colors (lrg_editor_pixel_document_get_palette (self->document));
	gfloat                width = lrg_widget_get_width (LRG_WIDGET (widget));
	guint                 columns = palette_columns (width > SWATCH ? width : RIGHT_WIDTH - 40.0f);

	size->width = SWATCH * 4.0f;
	size->height = SWATCH * (gfloat) MAX ((n + columns - 1) / columns, 1u);
}

static void
palette_paint (LrgCustomWidget *widget,
               LrgPaintList    *list,
               gfloat           x,
               gfloat           y,
               gfloat           width,
               gfloat           height,
               gpointer         user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgPalette           *palette = lrg_editor_pixel_document_get_palette (self->document);
	LrgTheme             *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	guint                 columns = palette_columns (width);
	guint                 n = lrg_palette_get_n_colors (palette);
	GrlColor              first, second, c;
	guint                 i;

	lrg_editor_pixel_document_get_color (self->document, FALSE, &first);
	lrg_editor_pixel_document_get_color (self->document, TRUE, &second);
	for (i = 0; i < n; i++)
	{
		gfloat   cx = x + (gfloat) (i % columns) * SWATCH, cy = y + (gfloat) (i / columns) * SWATCH;
		gboolean one, two;

		lrg_palette_get_color (palette, i, &c);
		one = memcmp (&c, &first, sizeof c) == 0;
		two = memcmp (&c, &second, sizeof c) == 0;
		lrg_paint_list_rect (list, cx + 1.0f, cy + 1.0f, SWATCH - 2.0f, SWATCH - 2.0f, 3.0f, &c);
		lrg_paint_list_border (list, cx + 1.0f, cy + 1.0f, SWATCH - 2.0f, SWATCH - 2.0f, 3.0f, one || two ? 2.0f : 1.0f,
		                       lrg_theme_get_color (theme, one ? LRG_THEME_COLOR_ACCENT
		                                                       : two ? LRG_THEME_COLOR_TEXT : LRG_THEME_COLOR_BORDER));
	}
}

static gboolean
palette_event (LrgCustomWidget  *widget,
               const LrgUIEvent *event,
               gpointer          user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgPalette           *palette = lrg_editor_pixel_document_get_palette (self->document);
	gfloat                x = lrg_ui_event_get_x (event) - lrg_widget_get_world_x (LRG_WIDGET (widget));
	gfloat                y = lrg_ui_event_get_y (event) - lrg_widget_get_world_y (LRG_WIDGET (widget));
	guint                 columns = palette_columns (lrg_widget_get_width (LRG_WIDGET (widget)));
	guint                 index;
	GrlColor              c;

	if (lrg_ui_event_get_event_type (event) != LRG_UI_EVENT_MOUSE_BUTTON_DOWN || lrg_ui_event_get_button (event) > 1 ||
	    x < 0.0f || y < 0.0f || x >= (gfloat) columns * SWATCH)
		return FALSE;
	focus_canvas (self);
	index = (guint) (y / SWATCH) * columns + (guint) (x / SWATCH);
	if (lrg_palette_get_color (palette, index, &c))
	{
		lrg_editor_pixel_document_set_color (self->document, lrg_ui_event_get_button (event) == 1, &c);
		sync_widgets (self);
	}
	return TRUE;
}

/* ==========================================================================
 * The layers, top first
 * ========================================================================== */

static gfloat
row_height (LrgWidget *widget)
{
	return MAX (lrg_theme_get_metric (lrg_widget_get_theme (widget), LRG_THEME_METRIC_ROW_HEIGHT), 20.0f);
}

static void
layers_measure (LrgCustomWidget     *widget,
                gfloat               avail_width,
                gfloat               avail_height,
                LrgCustomWidgetSize *size,
                gpointer             user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);

	size->width = 120.0f;
	size->height = row_height (LRG_WIDGET (widget)) * (gfloat) lrg_image_document_get_n_layers (layers_of (self));
}

static void
layers_paint (LrgCustomWidget *widget,
              LrgPaintList    *list,
              gfloat           x,
              gfloat           y,
              gfloat           width,
              gfloat           height,
              gpointer         user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgTheme             *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlFont              *font = lrg_theme_get_ui_font (theme);
	gfloat                fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE);
	gfloat                row = row_height (LRG_WIDGET (widget));
	guint                 n = lrg_image_document_get_n_layers (layers_of (self));
	guint                 active = lrg_image_document_get_active_index (layers_of (self));
	guint                 i;

	lrg_paint_list_rect (list, x, y, width, height, 4.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
	for (i = 0; i < n; i++)
	{
		LrgImageLayer  *layer = lrg_image_document_get_layer (layers_of (self), n - 1 - i);
		gboolean        visible = lrg_image_layer_get_visible (layer);
		gfloat          ry = y + (gfloat) i * row;
		const GrlColor *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);
		const GrlColor *text = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT);
		GrlColor        faint;

		lrg_paint_color_with_alpha (muted, 0.35f, &faint);
		if (n - 1 - i == active)
			lrg_paint_list_rect (list, x, ry, width, row, 4.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_SELECTION));
		lrg_paint_list_icon (list, LRG_ICON_EYE, x + 6.0f, ry + (row - 16.0f) * 0.5f, 16.0f, 0.0f, visible ? text : &faint);
		lrg_paint_list_icon (list, LRG_ICON_LOCK, x + 28.0f, ry + (row - 14.0f) * 0.5f, 14.0f, 0.0f,
		                     lrg_image_layer_get_locked (layer) ? lrg_theme_get_color (theme, LRG_THEME_COLOR_WARNING)
		                                                        : &faint);
		lrg_paint_list_push_clip (list, x + 48.0f, ry, MAX (width - 52.0f, 0.0f), row);
		lrg_paint_list_text (list, font, lrg_image_layer_get_name (layer), x + 50.0f, ry + (row - fs) * 0.5f, fs, 0.0f,
		                     visible ? text : muted);
		lrg_paint_list_pop_clip (list);
	}
}

static void
toggle_layer (LrgEditorPixelEditor *self,
              guint                 index,
              gboolean              lock)
{
	LrgImageLayer *layer;

	if (!lrg_editor_pixel_document_begin (self->document, lock ? "Lock Layer" : "Show Layer", TRUE, NULL))
		return;
	layer = lrg_image_document_get_layer (layers_of (self), index);
	if (lock)
		lrg_image_layer_set_locked (layer, !lrg_image_layer_get_locked (layer));
	else
		lrg_image_layer_set_visible (layer, !lrg_image_layer_get_visible (layer));
	lrg_image_document_mark_dirty (layers_of (self));
	lrg_editor_pixel_document_end (self->document, TRUE);
}

static gboolean
layers_event (LrgCustomWidget  *widget,
              const LrgUIEvent *event,
              gpointer          user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	gfloat                x = lrg_ui_event_get_x (event) - lrg_widget_get_world_x (LRG_WIDGET (widget));
	gfloat                y = lrg_ui_event_get_y (event) - lrg_widget_get_world_y (LRG_WIDGET (widget));
	guint                 n = lrg_image_document_get_n_layers (layers_of (self));
	guint                 row, index;

	if (lrg_ui_event_get_event_type (event) != LRG_UI_EVENT_MOUSE_BUTTON_DOWN || lrg_ui_event_get_button (event) != 0 ||
	    y < 0.0f)
		return FALSE;
	focus_canvas (self);
	row = (guint) (y / row_height (LRG_WIDGET (widget)));
	if (row >= n)
		return FALSE;
	index = n - 1 - row;
	if (x < 25.0f)
		toggle_layer (self, index, FALSE);
	else if (x < 46.0f)
		toggle_layer (self, index, TRUE);
	else
		lrg_editor_pixel_document_set_active_layer (self->document, index);
	return TRUE;
}

/* ==========================================================================
 * The frames
 * ========================================================================== */

/* The left end of the strip's contents, so that the current frame shows. */
static gfloat
strip_offset (LrgEditorPixelEditor *self)
{
	gfloat width = lrg_widget_get_width (self->strip);
	gfloat all = (gfloat) lrg_pixel_animation_get_n_frames (animation_of (self)) * STRIP_CELL;
	gfloat at = (gfloat) lrg_pixel_animation_get_current_frame (animation_of (self)) * STRIP_CELL;

	if (self->strip_scroll > at)
		self->strip_scroll = at;
	if (self->strip_scroll < at + STRIP_CELL - width)
		self->strip_scroll = at + STRIP_CELL - width;
	self->strip_scroll = CLAMP (self->strip_scroll, 0.0f, MAX (all - width, 0.0f));
	return self->strip_scroll;
}

static void
strip_paint (LrgCustomWidget *widget,
             LrgPaintList    *list,
             gfloat           x,
             gfloat           y,
             gfloat           width,
             gfloat           height,
             gpointer         user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgTheme             *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlFont              *font = lrg_theme_get_ui_font (theme);
	gfloat                fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE_SMALL);
	guint                 n = lrg_pixel_animation_get_n_frames (animation_of (self));
	guint                 current = lrg_pixel_animation_get_current_frame (animation_of (self));
	gfloat                left = strip_offset (self);
	guint                 i;

	lrg_paint_list_rect (list, x, y, width, height, 4.0f, lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT));
	lrg_paint_list_push_clip (list, x, y, width, height);
	for (i = (guint) (left / STRIP_CELL); i < n; i++)
	{
		gfloat           cx = x + (gfloat) i * STRIP_CELL - left;
		g_autofree gchar *text = g_strdup_printf ("%u  %u ms", i + 1,
		                                          lrg_pixel_animation_get_frame_duration (animation_of (self), i));

		if (cx > x + width)
			break;
		if (i == current)
			lrg_paint_list_rect (list, cx + 1.0f, y + 1.0f, STRIP_CELL - 2.0f, height - 2.0f, 4.0f,
			                     lrg_theme_get_color (theme, LRG_THEME_COLOR_SELECTION));
		paint_frame (self, list, theme, i, cx + (STRIP_CELL - 48.0f) * 0.5f, y + 4.0f, 48.0f);
		lrg_paint_list_push_clip (list, cx + 2.0f, y, STRIP_CELL - 4.0f, height);
		lrg_paint_list_text (list, font, text, cx + 5.0f, y + 55.0f, fs, 0.0f,
		                     lrg_theme_get_color (theme, i == current ? LRG_THEME_COLOR_TEXT : LRG_THEME_COLOR_TEXT_MUTED));
		lrg_paint_list_pop_clip (list);
	}
	/* the tags as lines over their frames */
	for (i = 0; i < lrg_pixel_animation_get_n_tags (animation_of (self)); i++)
	{
		guint    first = 0, last = 0;
		GrlColor color = *lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);

		lrg_pixel_animation_get_tag (animation_of (self), i, &first, &last, NULL, NULL);
		/* a tag without a colour is black */
		if (!lrg_pixel_animation_get_tag_color (animation_of (self), i, &color) || color.r + color.g + color.b == 0)
			color = *lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT);
		color.a = 255;
		lrg_paint_list_rect (list, x + (gfloat) first * STRIP_CELL - left + 4.0f, y + 1.0f,
		                     (gfloat) (last - first + 1) * STRIP_CELL - 8.0f, 3.0f, 1.5f, &color);
	}
	lrg_paint_list_pop_clip (list);
}

static gboolean
strip_event (LrgCustomWidget  *widget,
             const LrgUIEvent *event,
             gpointer          user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgUIEventType        type = lrg_ui_event_get_event_type (event);
	gint                  frame = (gint) lrg_pixel_animation_get_current_frame (animation_of (self));
	gint                  n = (gint) lrg_pixel_animation_get_n_frames (animation_of (self));

	if (type == LRG_UI_EVENT_SCROLL)
	{
		frame = CLAMP (frame + (lrg_ui_event_get_scroll_y (event) > 0.0f ? -1 : 1), 0, n - 1);
		lrg_editor_pixel_document_set_frame (self->document, (guint) frame);
		return TRUE;
	}
	if (type != LRG_UI_EVENT_MOUSE_BUTTON_DOWN || lrg_ui_event_get_button (event) != 0)
		return FALSE;
	focus_canvas (self);
	frame = (gint) ((lrg_ui_event_get_x (event) - lrg_widget_get_world_x (LRG_WIDGET (widget)) + strip_offset (self)) /
	                STRIP_CELL);
	if (frame >= 0 && frame < n)
		lrg_editor_pixel_document_set_frame (self->document, (guint) frame);
	return TRUE;
}

static void
preview_paint (LrgCustomWidget *widget,
               LrgPaintList    *list,
               gfloat           x,
               gfloat           y,
               gfloat           width,
               gfloat           height,
               gpointer         user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	guint                 frame = self->playing ? self->play_frame
	                                            : lrg_pixel_animation_get_current_frame (animation_of (self));

	paint_frame (self, list, lrg_widget_get_theme (LRG_WIDGET (widget)), frame, x + (width - height) * 0.5f, y, height);
}

/* Moves the preview on: the frames of the current frame's tag in the order
 * the tag plays them, or all frames. */
static void
play_step (LrgEditorPixelEditor *self,
           gfloat                delta)
{
	LrgPixelAnimation *animation = animation_of (self);
	guint              current = lrg_pixel_animation_get_current_frame (animation);
	guint              n = lrg_pixel_animation_get_n_frames (animation);
	g_autofree guint  *order = NULL;
	guint              count = n, total = 0, i;
	gdouble            ms;

	for (i = 0; i < lrg_pixel_animation_get_n_tags (animation) && order == NULL; i++)
	{
		guint first = 0, last = 0;

		lrg_pixel_animation_get_tag (animation, i, &first, &last, NULL, NULL);
		if (current >= first && current <= last)
			order = lrg_pixel_animation_get_tag_frames (animation, i, &count);
	}
	for (i = 0; i < count; i++)
		total += lrg_pixel_animation_get_frame_duration (animation, order != NULL ? order[i] : i);
	self->play_time += delta;
	if (total == 0)
		return;
	ms = fmod (self->play_time * 1000.0, (gdouble) total);
	for (i = 0; i < count; i++)
	{
		guint frame = order != NULL ? order[i] : i;
		guint length = lrg_pixel_animation_get_frame_duration (animation, frame);

		self->play_frame = frame;
		if (ms < (gdouble) length)
			break;
		ms -= (gdouble) length;
	}
}

/* ==========================================================================
 * Commands
 * ========================================================================== */

typedef enum
{
	COMMAND_SAVE,
	COMMAND_UNDO,
	COMMAND_REDO,
	COMMAND_GRID,
	COMMAND_ZOOM_IN,
	COMMAND_ZOOM_OUT,
	COMMAND_ZOOM_FIT,
	COMMAND_SWAP,
	COMMAND_LAYER_ADD,
	COMMAND_LAYER_COPY,
	COMMAND_LAYER_UP,
	COMMAND_LAYER_DOWN,
	COMMAND_LAYER_REMOVE,
	COMMAND_FRAME_ADD,
	COMMAND_FRAME_COPY,
	COMMAND_FRAME_LEFT,
	COMMAND_FRAME_RIGHT,
	COMMAND_FRAME_REMOVE,
	COMMAND_FRAME_PREVIOUS,
	COMMAND_FRAME_NEXT,
	COMMAND_ONION,
	COMMAND_PLAY,
	COMMAND_SELECT_ALL,
	COMMAND_SELECT_NONE,
	COMMAND_DELETE,
	COMMAND_FLIP_X,
	COMMAND_FLIP_Y,
	COMMAND_ROTATE,
	COMMAND_OUTLINE,
	COMMAND_COLOR_ADD,
	COMMAND_EXTRACT,
	COMMAND_EXPORT
} Command;

/* An operation of the painter as one step. */
static void
painter_step (LrgEditorPixelEditor *self,
              Command               command)
{
	LrgPixelPainter *painter = lrg_editor_pixel_document_get_painter (self->document);
	gboolean         ok;

	if (!lrg_editor_pixel_document_begin (self->document, command == COMMAND_DELETE ? "Delete" : "Transform", FALSE, NULL))
		return;
	lrg_pixel_painter_set_tiled (painter, FALSE, FALSE);
	if (command == COMMAND_DELETE)
		ok = lrg_pixel_painter_delete_selection (painter);
	else if (command == COMMAND_ROTATE)
		ok = lrg_pixel_painter_rotate_selection (painter, 90.0);
	else
		ok = lrg_pixel_painter_flip_selection (painter, command == COMMAND_FLIP_X);
	lrg_editor_pixel_document_end (self->document, ok);
	if (!ok)
	{
		LrgImageLayer *layer = lrg_image_document_get_active_layer (layers_of (self));

		notify (self, EDITOR_NOTIFY_WARNING, layer != NULL && lrg_image_layer_get_locked (layer)
			? "The layer is locked" : "There is nothing to change here");
	}
}

static void
add_outline (LrgEditorPixelEditor *self)
{
	guint               layer = lrg_image_document_get_active_index (layers_of (self));
	guint               frame = lrg_pixel_animation_get_current_frame (animation_of (self));
	gint                x = 0, y = 0;
	g_autoptr(GrlImage) cel = lrg_pixel_animation_get_cel_image (animation_of (self), layer, frame, &x, &y);
	g_autoptr(GrlImage) padded = cel != NULL ? lrg_pixel_pad (cel, 1) : NULL;
	GrlColor            color;

	if (padded == NULL || lrg_image_layer_get_locked (lrg_image_document_get_layer (layers_of (self), layer)))
	{
		notify (self, EDITOR_NOTIFY_WARNING, padded == NULL ? "The layer is empty" : "The layer is locked");
		return;
	}
	lrg_editor_pixel_document_get_color (self->document, FALSE, &color);
	lrg_pixel_add_outline (padded, LRG_PIXEL_OUTLINE_OUTER, &color, FALSE);
	if (!lrg_editor_pixel_document_begin (self->document, "Outline", FALSE, NULL))
		return;
	lrg_pixel_animation_set_cel_image (animation_of (self), layer, frame, padded, x - 1, y - 1);
	lrg_editor_pixel_document_end (self->document, TRUE);
}

static void
change_palette (LrgEditorPixelEditor *self,
                gboolean              extract)
{
	g_autoptr(LrgPalette) palette = NULL;
	GrlColor              color;

	if (extract)
	{
		g_autoptr(GrlImage) image = lrg_editor_pixel_document_render (self->document, FALSE);

		palette = lrg_palette_new_from_image (image, 32, LRG_PALETTE_EXTRACTION_KMEANS);
	}
	else
	{
		palette = lrg_palette_copy (lrg_editor_pixel_document_get_palette (self->document));
		lrg_editor_pixel_document_get_color (self->document, FALSE, &color);
		if (lrg_palette_find_color (palette, &color) >= 0)
			return;
		lrg_palette_add_color (palette, &color, NULL);
	}
	if (palette == NULL || lrg_palette_get_n_colors (palette) == 0)
	{
		notify (self, EDITOR_NOTIFY_WARNING, "The picture has no colours");
		return;
	}
	if (!lrg_editor_pixel_document_begin (self->document, "Palette", TRUE, NULL))
		return;
	lrg_pixel_animation_set_palette (animation_of (self), palette);
	lrg_editor_pixel_document_end (self->document, TRUE);
}

/* Whether STEM.rsprite and STEM.png can be written: neither is there, or
 * they are a sheet and its image. */
static gboolean
is_sheet_target (LrgEditorPixelEditor *self,
                 const gchar          *stem)
{
	g_autofree gchar          *png = g_strconcat (stem, ".png", NULL);
	g_autofree gchar          *rsprite = g_strconcat (stem, ".rsprite", NULL);
	g_autofree gchar          *name = g_path_get_basename (png);
	g_autoptr(LrgSpriteSheet)  sheet = NULL;

	if (g_strcmp0 (png, lrg_editor_pixel_document_get_path (self->document)) == 0)
		return FALSE;
	if (!g_file_test (rsprite, G_FILE_TEST_EXISTS))
		return !g_file_test (png, G_FILE_TEST_EXISTS);
	sheet = lrg_sprite_sheet_new_from_rsprite_file (rsprite, NULL);
	return sheet != NULL && g_strcmp0 (lrg_sprite_sheet_get_texture_path (sheet), name) == 0;
}

/* The sprite sheet beside the picture: hero.aseprite to hero.rsprite, or
 * hero-sheet.rsprite when hero.png is the picture itself or of somebody
 * else.  A sheet from before is replaced. */
static void
export_sheet (LrgEditorPixelEditor *self)
{
	const gchar       *path = lrg_editor_pixel_document_get_path (self->document);
	const gchar       *dot = strrchr (path, '.');
	g_autofree gchar  *stem = g_strndup (path, (gsize) (dot - path));
	g_autofree gchar  *target = g_strdup (stem);
	g_autofree gchar  *output = NULL;
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *text = NULL;
	guint              i;

	/* never over a picture somebody else made */
	for (i = 1; !is_sheet_target (self, target); i++)
	{
		g_free (target);
		target = i == 1 ? g_strconcat (stem, "-sheet", NULL) : g_strdup_printf ("%s-sheet-%u", stem, i);
	}
	output = g_strconcat (target, ".rsprite", NULL);
	if (!lrg_editor_pixel_document_export (self->document, output, 1, &error))
	{
		notify (self, EDITOR_NOTIFY_ERROR, error->message);
		return;
	}
	text = g_strdup_printf ("Wrote %s and its image", output);
	notify (self, EDITOR_NOTIFY_SUCCESS, text);
}

static gboolean
save (LrgEditorPixelEditor *self)
{
	g_autoptr(GError) error = NULL;

	if (lrg_editor_pixel_document_save (self->document, NULL, &error))
	{
		if (self->app != NULL)
			editor_app_set_status (self->app, "Saved %s", lrg_editor_pixel_document_get_path (self->document));
		return TRUE;
	}
	notify (self, EDITOR_NOTIFY_ERROR, error->message);
	return FALSE;
}

static void
run_command (LrgEditorPixelEditor *self,
             Command               command)
{
	LrgEditorPixelDocument *doc = self->document;
	guint                   layer = lrg_image_document_get_active_index (layers_of (self));
	guint                   frame = lrg_pixel_animation_get_current_frame (animation_of (self));
	guint                   n_frames = lrg_pixel_animation_get_n_frames (animation_of (self));

	focus_canvas (self);
	switch (command)
	{
	case COMMAND_SAVE: save (self); break;
	case COMMAND_UNDO: lrg_editor_pixel_document_undo (doc); break;
	case COMMAND_REDO: lrg_editor_pixel_document_redo (doc); break;
	case COMMAND_GRID: self->grid = !self->grid; break;
	case COMMAND_ZOOM_IN: zoom_middle (self, 1); break;
	case COMMAND_ZOOM_OUT: zoom_middle (self, -1); break;
	case COMMAND_ZOOM_FIT: lrg_editor_pixel_editor_set_zoom (self, 0.0f); break;
	case COMMAND_SWAP:
		{
			GrlColor a, b;

			lrg_editor_pixel_document_get_color (doc, FALSE, &a);
			lrg_editor_pixel_document_get_color (doc, TRUE, &b);
			lrg_editor_pixel_document_set_color (doc, FALSE, &b);
			lrg_editor_pixel_document_set_color (doc, TRUE, &a);
		}
		break;
	case COMMAND_LAYER_ADD: lrg_editor_pixel_document_add_layer (doc, NULL); break;
	case COMMAND_LAYER_COPY: lrg_editor_pixel_document_duplicate_layer (doc, layer); break;
	case COMMAND_LAYER_UP: lrg_editor_pixel_document_move_layer (doc, layer, layer + 1); break;
	case COMMAND_LAYER_DOWN:
		if (layer > 0)
			lrg_editor_pixel_document_move_layer (doc, layer, layer - 1);
		break;
	case COMMAND_LAYER_REMOVE:
		if (!lrg_editor_pixel_document_remove_layer (doc, layer))
			notify (self, EDITOR_NOTIFY_INFO, "A picture has at least one layer");
		break;
	case COMMAND_FRAME_ADD: lrg_editor_pixel_document_add_frame (doc, FALSE); break;
	case COMMAND_FRAME_COPY: lrg_editor_pixel_document_add_frame (doc, TRUE); break;
	case COMMAND_FRAME_LEFT:
		if (frame > 0)
			lrg_editor_pixel_document_move_frame (doc, frame, frame - 1);
		break;
	case COMMAND_FRAME_RIGHT: lrg_editor_pixel_document_move_frame (doc, frame, frame + 1); break;
	case COMMAND_FRAME_REMOVE:
		if (!lrg_editor_pixel_document_remove_frame (doc, frame))
			notify (self, EDITOR_NOTIFY_INFO, "A picture has at least one frame");
		break;
	case COMMAND_FRAME_PREVIOUS: lrg_editor_pixel_document_set_frame (doc, frame > 0 ? frame - 1 : n_frames - 1); break;
	case COMMAND_FRAME_NEXT: lrg_editor_pixel_document_set_frame (doc, (frame + 1) % n_frames); break;
	case COMMAND_ONION:
		{
			guint before = 0;

			g_object_get (doc, "onion-before", &before, NULL);
			g_object_set (doc, "onion-before", before > 0 ? 0u : 1u, "onion-after", before > 0 ? 0u : 1u, NULL);
		}
		break;
	case COMMAND_PLAY: lrg_editor_pixel_editor_set_playing (self, !self->playing); break;
	case COMMAND_SELECT_ALL:
		lrg_pixel_selection_select_all (lrg_pixel_painter_get_selection (lrg_editor_pixel_document_get_painter (doc)));
		break;
	case COMMAND_SELECT_NONE:
		lrg_pixel_selection_clear (lrg_pixel_painter_get_selection (lrg_editor_pixel_document_get_painter (doc)));
		break;
	case COMMAND_DELETE:
	case COMMAND_FLIP_X:
	case COMMAND_FLIP_Y:
	case COMMAND_ROTATE: painter_step (self, command); break;
	case COMMAND_OUTLINE: add_outline (self); break;
	case COMMAND_COLOR_ADD: change_palette (self, FALSE); break;
	case COMMAND_EXTRACT: change_palette (self, TRUE); break;
	case COMMAND_EXPORT: export_sheet (self); break;
	default: break;
	}
	sync_widgets (self);
}

static void
on_command (LrgWidget *chip,
            gpointer   user_data)
{
	run_command (LRG_EDITOR_PIXEL_EDITOR (user_data),
	             (Command) GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "command")));
}

static LrgWidget *
command_chip (LrgEditorPixelEditor *self,
              gpointer              box,
              const gchar          *name,
              LrgIcon               icon,
              const gchar          *label,
              Command               command)
{
	LrgWidget *chip = editor_chip_new (name, icon, label, on_command, self);

	g_object_set_data (G_OBJECT (chip), "command", GUINT_TO_POINTER (command));
	return add_to (box, chip);
}

/* ==========================================================================
 * Widgets that follow the document
 * ========================================================================== */

static void
sync_widgets (LrgEditorPixelEditor *self)
{
	LrgImageLayer      *layer = lrg_image_document_get_active_layer (layers_of (self));
	LrgEditorPixelTool  tool;
	LrgPixelBrushShape  shape;
	guint               brush, before, i;
	gfloat              tolerance, ox, oy, zoom;
	g_autofree gchar   *percent = NULL;
	GrlColor            color;

	if (self->preview == NULL || self->syncing)
		return;
	self->syncing = TRUE;
	self->synced_serial = lrg_editor_pixel_document_get_serial (self->document);
	g_object_get (self->document, "tool", &tool, "brush-size", &brush, "brush-shape", &shape, "tolerance", &tolerance,
	              "onion-before", &before, NULL);
	for (i = 0; i < G_N_ELEMENTS (tools); i++)
		editor_chip_set_checked (self->tool_chips[i], tools[i].tool == tool);
	for (i = 0; i < G_N_ELEMENTS (switches); i++)
	{
		guint value = 0;

		g_object_get (self->document, switches[i].prop, &value, NULL);
		editor_chip_set_checked (self->switch_chips[i], switches[i].mask != 0 ? (value & switches[i].mask) != 0 : value != 0);
	}
	editor_chip_set_checked (self->round_chip, shape == LRG_PIXEL_BRUSH_CIRCLE);
	lrg_spin_box_set_value (self->brush, brush);
	lrg_spin_box_set_value (self->tolerance, tolerance);
	for (i = 0; i < 2; i++)
	{
		lrg_editor_pixel_document_get_color (self->document, i == 1, &color);
		lrg_color_picker_set_color (self->pickers[i], &color);
	}
	lrg_widget_set_enabled (self->undo_chip, lrg_editor_pixel_document_get_undo_label (self->document, FALSE) != NULL);
	lrg_widget_set_enabled (self->redo_chip, lrg_editor_pixel_document_get_undo_label (self->document, TRUE) != NULL);
	lrg_widget_set_enabled (self->save_chip, lrg_editor_pixel_document_get_dirty (self->document));
	editor_chip_set_checked (self->grid_chip, self->grid);
	editor_chip_set_checked (self->onion_chip, before > 0);
	editor_chip_set_checked (self->play_chip, self->playing);
	view_origin (self, &ox, &oy, &zoom);
	percent = g_strdup_printf ("%.0f%%", (gdouble) zoom * 100.0);
	editor_chip_set_label (self->zoom_chip, percent);
	if (layer != NULL && !lrg_text_input_get_focused (self->layer_name))
		lrg_text_input_set_text (self->layer_name, lrg_image_layer_get_name (layer));
	if (layer != NULL)
		lrg_slider_set_value (self->layer_opacity, lrg_image_layer_get_opacity (layer));
	lrg_spin_box_set_value (self->duration, lrg_pixel_animation_get_frame_duration (animation_of (self),
		lrg_pixel_animation_get_current_frame (animation_of (self))));
	/* rows and swatches may be more or fewer */
	lrg_widget_queue_layout (self->layers);
	lrg_widget_queue_layout (self->palette);
	self->syncing = FALSE;
}

static void
on_tool (LrgWidget *chip,
         gpointer   user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	guint                 i = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "index"));

	g_object_set (self->document, "tool", tools[i].tool, NULL);
	focus_canvas (self);
	sync_widgets (self);
}

static void
on_switch (LrgWidget *chip,
           gpointer   user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	guint                 i = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (chip), "index"));
	guint                 value = 0;

	g_object_get (self->document, switches[i].prop, &value, NULL);
	g_object_set (self->document, switches[i].prop, switches[i].mask != 0 ? value ^ switches[i].mask : (value == 0), NULL);
	sync_widgets (self);
}

static void
on_round (LrgWidget *chip,
          gpointer   user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgPixelBrushShape    shape;

	g_object_get (self->document, "brush-shape", &shape, NULL);
	g_object_set (self->document, "brush-shape", shape == LRG_PIXEL_BRUSH_CIRCLE ? LRG_PIXEL_BRUSH_SQUARE
	                                                                             : LRG_PIXEL_BRUSH_CIRCLE, NULL);
	sync_widgets (self);
}

static void
on_brush (LrgSpinBox *spin,
          gpointer    user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);

	if (!self->syncing)
		g_object_set (self->document, "brush-size", (guint) lrg_spin_box_get_value (spin), NULL);
}

static void
on_tolerance (LrgSpinBox *spin,
              gpointer    user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);

	if (!self->syncing)
		g_object_set (self->document, "tolerance", (gfloat) lrg_spin_box_get_value (spin), NULL);
}

static void
on_picker (LrgColorPicker *picker,
           gpointer        user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	GrlColor              color;

	if (self->syncing)
		return;
	lrg_color_picker_get_color (picker, &color);
	lrg_editor_pixel_document_set_color (self->document, picker == self->pickers[1], &color);
}

static void
on_layer_name (LrgTextInput *input,
               gpointer      user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	const gchar          *text = lrg_text_input_get_text (input);
	LrgImageLayer        *layer = lrg_image_document_get_active_layer (layers_of (self));

	if (self->syncing || layer == NULL || text == NULL || *text == '\0' ||
	    g_strcmp0 (text, lrg_image_layer_get_name (layer)) == 0 ||
	    !lrg_editor_pixel_document_begin (self->document, "Rename Layer", TRUE, NULL))
		return;
	lrg_image_layer_set_name (layer, text);
	lrg_editor_pixel_document_end (self->document, TRUE);
}

static void
on_layer_opacity (LrgSlider *slider,
                  gpointer   user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgImageLayer        *layer = lrg_image_document_get_active_layer (layers_of (self));
	gfloat                value = (gfloat) lrg_slider_get_value (slider);
	guint                 index = lrg_image_document_get_active_index (layers_of (self));

	if (self->syncing || layer == NULL || fabsf (value - lrg_image_layer_get_opacity (layer)) < 0.001f)
		return;
	/* a drag of the slider is one step: the step before the first change
	 * stays, later ones replace it; not one of another layer or drag */
	if (self->opacity_serial != 0 && self->opacity_serial == lrg_editor_pixel_document_get_serial (self->document) &&
	    self->opacity_layer == index)
		lrg_editor_pixel_document_undo (self->document);
	layer = lrg_image_document_get_active_layer (layers_of (self));
	if (layer == NULL || !lrg_editor_pixel_document_begin (self->document, "Layer Opacity", TRUE, NULL))
		return;
	lrg_image_layer_set_opacity (layer, value);
	lrg_image_document_mark_dirty (layers_of (self));
	lrg_editor_pixel_document_end (self->document, TRUE);
	if (lrg_widget_get_state_flags (LRG_WIDGET (slider)) & LRG_WIDGET_STATE_PRESSED)
	{
		self->opacity_serial = lrg_editor_pixel_document_get_serial (self->document);
		self->opacity_layer = index;
	}
}

static void
on_duration (LrgSpinBox *spin,
             gpointer    user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	guint                 frame = lrg_pixel_animation_get_current_frame (animation_of (self));
	guint                 ms = (guint) lrg_spin_box_get_value (spin);

	if (self->syncing || ms == lrg_pixel_animation_get_frame_duration (animation_of (self), frame) ||
	    !lrg_editor_pixel_document_begin (self->document, "Frame Duration", TRUE, NULL))
		return;
	lrg_pixel_animation_set_frame_duration (animation_of (self), frame, ms);
	lrg_editor_pixel_document_end (self->document, TRUE);
}

/* ==========================================================================
 * The title, and closing
 * ========================================================================== */

static LrgDockPanel *
dock_panel (LrgEditorPixelEditor *self)
{
	return self->app != NULL ? g_hash_table_lookup (self->app->panels, self->panel_id) : NULL;
}

static void
title_measure (LrgCustomWidget     *widget,
               gfloat               avail_width,
               gfloat               avail_height,
               LrgCustomWidgetSize *size,
               gpointer             user_data)
{
	size->width = 120.0f;
	size->height = 24.0f;
}

static void
title_paint (LrgCustomWidget *widget,
             LrgPaintList    *list,
             gfloat           x,
             gfloat           y,
             gfloat           width,
             gfloat           height,
             gpointer         user_data)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	LrgTheme             *theme = lrg_widget_get_theme (LRG_WIDGET (widget));
	GrlFont              *font = lrg_theme_get_ui_font (theme);
	gfloat                fs = lrg_theme_get_metric (theme, LRG_THEME_METRIC_FONT_SIZE);
	g_autofree gchar     *name = g_path_get_basename (lrg_editor_pixel_document_get_path (self->document));
	gfloat                tw = 0.0f, th = 0.0f;

	lrg_paint_list_push_clip (list, x, y, width, height);
	lrg_paint_list_icon (list, LRG_ICON_EDIT, x + 2.0f, y + (height - fs - 2.0f) * 0.5f, fs + 2.0f, 0.0f,
	                     lrg_theme_get_color (theme, LRG_THEME_COLOR_ACCENT));
	lrg_paint_measure_text (font, name, fs, 0.0f, &tw, &th);
	lrg_paint_list_text (list, font, name, x + fs + 12.0f, y + (height - fs) * 0.5f, fs, 0.0f,
	                     lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT));
	if (lrg_editor_pixel_document_get_dirty (self->document))
		lrg_paint_list_circle (list, x + fs + 22.0f + tw, y + height * 0.5f, 4.0f,
		                       lrg_theme_get_color (theme, LRG_THEME_COLOR_WARNING));
	lrg_paint_list_pop_clip (list);
}

/* The tab's own title follows the dirty state and a new name. */
static void
sync_title (LrgEditorPixelEditor *self)
{
	LrgDockPanel     *panel = dock_panel (self);
	g_autofree gchar *name = g_path_get_basename (lrg_editor_pixel_document_get_path (self->document));
	g_autofree gchar *title = g_strconcat (name, lrg_editor_pixel_document_get_dirty (self->document) ? " \342\200\242" : "",
	                                       NULL);

	if (panel != NULL && g_strcmp0 (lrg_dock_panel_get_title (panel), title) != 0)
		lrg_dock_panel_set_title (panel, title);
}

static void
on_document_changed (LrgEditorPixelDocument *document,
                     LrgEditorPixelEditor   *self)
{
	self->thumbs_wait = THUMB_DELAY;
	sync_title (self);
}

static void
really_close (LrgEditorPixelEditor *self)
{
	g_autoptr(LrgEditorPixelEditor) hold = g_object_ref (self);
	LrgDockPanel                   *panel = dock_panel (self);

	if (self->closing || self->app == NULL)
		return;
	self->closing = TRUE;
	/* saved, or thrown away on purpose */
	editor_app_drop_autosave (self->app, lrg_editor_pixel_document_get_path (self->document));
	g_ptr_array_remove (editors (self->app), self);
	lrg_editor_pixel_document_close (self->app->editor, self->document);
	if (panel != NULL)
	{
		g_autoptr(LrgDockPanel) keep = g_object_ref (panel);
		LrgDockArea            *area = lrg_dock_panel_get_dock_area (panel);

		if (area != NULL)
			lrg_dock_area_remove_panel (area, panel);
		g_hash_table_remove (self->app->panels, self->panel_id);
	}
}

/* pixel.close over IPC closes the tab, too. */
static void
on_document_closed (LrgEditorPixelDocument *document,
                    LrgEditorPixelEditor   *self)
{
	really_close (self);
}

static void
on_close_response (LrgDialog *dialog,
                   gint       response,
                   gpointer   user_data)
{
	LrgEditorPixelEditor            *self = LRG_EDITOR_PIXEL_EDITOR (user_data);
	g_autoptr(LrgDialog)             keep = g_object_ref (dialog);
	g_autoptr(LrgEditorPixelEditor)  hold = g_object_ref (self);

	if (self->app != NULL && g_object_get_data (G_OBJECT (self->app), DIALOG_KEY) == dialog)
	{
		g_object_set_data (G_OBJECT (self->app), DIALOG_KEY, NULL);
		lrg_editor_view_state_set_dialog (self->app->view, NULL);
		editor_window_set_menus_enabled (self->app->window, TRUE);
	}
	if (response == RESPONSE_DISCARD || (response == RESPONSE_SAVE && save (self)))
		really_close (self);
}

gboolean
lrg_editor_pixel_editor_close (LrgEditorPixelEditor *self,
                               gboolean              force)
{
	g_autoptr(LrgDialog) dialog = NULL;
	g_autofree gchar    *name = NULL;
	g_autofree gchar    *body = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self), FALSE);

	if (force || !lrg_editor_pixel_document_get_dirty (self->document) || self->app == NULL || self->app->canvas == NULL)
	{
		really_close (self);
		return TRUE;
	}
	name = g_path_get_basename (lrg_editor_pixel_document_get_path (self->document));
	body = g_strdup_printf ("%s has unsaved changes. Save them before closing?", name);
	dialog = lrg_dialog_new ("Save changes?", body);
	lrg_dialog_add_button (dialog, "Cancel", LRG_DIALOG_RESPONSE_CANCEL, FALSE);
	lrg_dialog_add_button (dialog, "Don't Save", RESPONSE_DISCARD, FALSE);
	lrg_dialog_add_button (dialog, "Save", RESPONSE_SAVE, TRUE);
	editor_dialog_close_all (self->app);
	g_signal_connect_object (dialog, "response", G_CALLBACK (on_close_response), self, 0);
	g_object_set_data_full (G_OBJECT (self->app), DIALOG_KEY, g_object_ref_sink (dialog), g_object_unref);
	lrg_editor_view_state_set_dialog (self->app->view, "pixel-close");
	editor_window_set_menus_enabled (self->app->window, FALSE);
	lrg_dialog_present (dialog, self->app->canvas);
	/* the data keeps it now */
	g_steal_pointer (&dialog);
	return FALSE;
}

static gboolean
on_dock_close_request (LrgDockArea  *dock,
                       LrgDockPanel *panel,
                       gpointer      user_data)
{
	LrgWidget *child = lrg_dock_panel_get_child (panel);

	if (child == NULL || !LRG_IS_EDITOR_PIXEL_EDITOR (child))
		return FALSE;
	/* closed already, or the question decides */
	lrg_editor_pixel_editor_close (LRG_EDITOR_PIXEL_EDITOR (child), FALSE);
	return TRUE;
}

/* ==========================================================================
 * Widget
 * ========================================================================== */

static gboolean
matches (LrgEditorPixelEditor *self,
         const gchar          *action,
         const gchar          *fallback,
         GrlKey                key,
         LrgInputModifiers     mods)
{
	const LrgInputModifiers mask = LRG_INPUT_MODIFIER_SHIFT | LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT |
	                               LRG_INPUT_MODIFIER_SUPER;
	g_auto(GStrv)           accels = self->app != NULL ? lrg_editor_actions_get_accels (self->app->actions, action) : NULL;
	guint                   i;

	if (accels == NULL || accels[0] == NULL)
	{
		g_strfreev (accels);
		accels = g_strsplit (fallback, "|", -1);
	}
	for (i = 0; accels[i] != NULL; i++)
	{
		GrlKey            k;
		LrgInputModifiers m;

		if (lrg_accel_parse (accels[i], &k, &m) && k == key && (m & mask) == (mods & mask))
			return TRUE;
	}
	return FALSE;
}

/* Keys that reach the tab from a focused child: undo and save act on the
 * picture, single letters choose tools. */
static gboolean
lrg_editor_pixel_editor_handle_event (LrgWidget        *widget,
                                      const LrgUIEvent *event)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (widget);
	GrlKey                key;
	LrgInputModifiers     mods;
	guint                 i;

	if (lrg_ui_event_get_event_type (event) == LRG_UI_EVENT_MOUSE_BUTTON_DOWN)
	{
		set_used (self);
		return FALSE;
	}
	if (lrg_ui_event_get_event_type (event) != LRG_UI_EVENT_KEY_DOWN)
		return FALSE;
	key = lrg_ui_event_get_key (event);
	mods = lrg_ui_event_get_modifiers (event) &
	       (LRG_INPUT_MODIFIER_SHIFT | LRG_INPUT_MODIFIER_CTRL | LRG_INPUT_MODIFIER_ALT | LRG_INPUT_MODIFIER_SUPER);
	if (key == GRL_KEY_ESCAPE && lrg_editor_pixel_document_is_drawing (self->document))
	{
		lrg_editor_pixel_document_release (self->document, FALSE);
		return TRUE;
	}
	if (matches (self, "edit.redo", "<Ctrl><Shift>z|<Ctrl>y", key, mods))
		run_command (self, COMMAND_REDO);
	else if (matches (self, "edit.undo", "<Ctrl>z", key, mods))
		run_command (self, COMMAND_UNDO);
	else if (matches (self, "file.save", "<Ctrl>s", key, mods))
		run_command (self, COMMAND_SAVE);
	else if (matches (self, "code.close-tab", "<Ctrl>w", key, mods))
		lrg_editor_pixel_editor_close (self, FALSE);
	else if (mods == LRG_INPUT_MODIFIER_CTRL && key == GRL_KEY_A)
		run_command (self, COMMAND_SELECT_ALL);
	else if (mods == LRG_INPUT_MODIFIER_CTRL && key == GRL_KEY_D)
		run_command (self, COMMAND_SELECT_NONE);
	else if (mods != 0)
		return FALSE;
	else if (key == GRL_KEY_DELETE)
		run_command (self, COMMAND_DELETE);
	else if (key == GRL_KEY_X)
		run_command (self, COMMAND_SWAP);
	else if (key == GRL_KEY_COMMA)
		run_command (self, COMMAND_FRAME_PREVIOUS);
	else if (key == GRL_KEY_PERIOD)
		run_command (self, COMMAND_FRAME_NEXT);
	else if (key == GRL_KEY_EQUAL)
		run_command (self, COMMAND_ZOOM_IN);
	else if (key == GRL_KEY_MINUS)
		run_command (self, COMMAND_ZOOM_OUT);
	else if (key == GRL_KEY_ZERO)
		run_command (self, COMMAND_ZOOM_FIT);
	else if (key == GRL_KEY_LEFT_BRACKET || key == GRL_KEY_RIGHT_BRACKET)
	{
		guint size = 1;

		g_object_get (self->document, "brush-size", &size, NULL);
		size = key == GRL_KEY_LEFT_BRACKET ? MAX (size, 2u) - 1 : MIN (size + 1, 256u);
		g_object_set (self->document, "brush-size", size, NULL);
		sync_widgets (self);
	}
	else
	{
		for (i = 0; i < G_N_ELEMENTS (tools) && tools[i].code != key; i++)
			;
		if (i == G_N_ELEMENTS (tools))
			return FALSE;
		g_object_set (self->document, "tool", tools[i].tool, NULL);
		sync_widgets (self);
	}
	return TRUE;
}

static gboolean
lrg_editor_pixel_editor_step (LrgWidget *widget,
                              gfloat     delta_time)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (widget);
	LrgWidgetClass       *parent = LRG_WIDGET_CLASS (lrg_editor_pixel_editor_parent_class);
	gboolean              busy = parent->step != NULL && parent->step (widget, delta_time);

	/* let go: the next drag is another step */
	if (!(lrg_widget_get_state_flags (LRG_WIDGET (self->layer_opacity)) & LRG_WIDGET_STATE_PRESSED))
		self->opacity_serial = 0;
	/* IPC may have changed anything */
	sync_widgets (self);
	if (self->thumbs_serial != lrg_editor_pixel_document_get_serial (self->document) || self->thumb_width == 0)
	{
		self->thumbs_wait -= delta_time;
		if (!lrg_editor_pixel_document_is_drawing (self->document) && self->thumbs_wait <= 0.0f)
			build_thumbs (self);
		busy = TRUE;
	}
	if (self->playing)
	{
		play_step (self, delta_time);
		busy = TRUE;
	}
	return busy;
}

static void
lrg_editor_pixel_editor_measure (LrgWidget *widget,
                                 gfloat    *width,
                                 gfloat    *height)
{
	*width = 480.0f;
	*height = 260.0f;
}

static void
lrg_editor_pixel_editor_layout_children (LrgContainer *container)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (container);
	gfloat                w = lrg_widget_get_width (LRG_WIDGET (self));
	gfloat                h = lrg_widget_get_height (LRG_WIDGET (self));
	gfloat                tw, th, bh, left, right, middle;

	if (self->bottom == NULL)
		return;
	editor_panel_fit_toolbar (self->toolbar, w);
	lrg_widget_get_preferred_size (self->toolbar, &tw, &th);
	lrg_widget_place_in_slot (self->toolbar, 0.0f, 0.0f, w, th);
	lrg_widget_get_preferred_size (self->bottom, &tw, &bh);
	lrg_widget_place_in_slot (self->bottom, 0.0f, h - bh, w, bh);

	/* a narrow tab keeps a canvas to draw on */
	left = MIN (LEFT_WIDTH, w * 0.28f);
	right = MIN (RIGHT_WIDTH, w * 0.34f);
	middle = MAX (h - th - bh, 1.0f);
	lrg_widget_place_in_slot (self->left, 0.0f, th, left, middle);
	lrg_widget_place_in_slot (self->canvas, left, th, MAX (w - left - right, 1.0f), middle);
	lrg_widget_place_in_slot (self->right, w - right, th, right, middle);
}

static LrgWidget *
heading (const gchar *text)
{
	LrgWidget      *label = LRG_WIDGET (lrg_label_new (text));
	const LrgInsets ins = { 0.0f, 6.0f, 0.0f, 0.0f };

	lrg_widget_add_class (label, "dim-label");
	lrg_widget_set_margin (label, &ins);
	return label;
}

static LrgWidget *
new_row (gpointer box)
{
	LrgWidget *row = LRG_WIDGET (lrg_hbox_new ());

	lrg_container_set_spacing (LRG_CONTAINER (row), 4.0f);
	return add_to (box, row);
}

static LrgSpinBox *
labelled_spin (LrgEditorPixelEditor *self,
               LrgWidget            *row,
               const gchar          *label,
               const gchar          *name,
               gdouble               min,
               gdouble               max,
               gdouble               step,
               guint                 digits,
               GCallback             callback)
{
	LrgSpinBox *spin = lrg_spin_box_new_with_range (min, max, step);

	if (label != NULL)
		lrg_widget_set_valign (add_to (row, lrg_label_new (label)), LRG_ALIGN_CENTER);
	lrg_spin_box_set_digits (spin, digits);
	lrg_widget_set_name (LRG_WIDGET (spin), name);
	lrg_widget_set_fill_weight (LRG_WIDGET (spin), 1.0f);
	lrg_widget_set_min_size (LRG_WIDGET (spin), 56.0f, 0.0f);
	g_signal_connect (spin, "value-changed", callback, self);
	return add_to (row, spin);
}

static LrgWidget *
custom (LrgEditorPixelEditor       *self,
        const gchar                *name,
        const LrgCustomWidgetFuncs *funcs)
{
	LrgWidget *widget = LRG_WIDGET (lrg_custom_widget_new ());

	lrg_widget_set_name (widget, name);
	lrg_custom_widget_set_funcs (LRG_CUSTOM_WIDGET (widget), funcs, self, NULL);
	return widget;
}

/* COLUMN in a scroll box of the tab. */
static LrgWidget *
scrolled (LrgEditorPixelEditor *self,
          LrgWidget            *column,
          const gchar          *name)
{
	const LrgInsets pad = { 8.0f, 4.0f, 8.0f, 8.0f };
	LrgWidget      *scroll = LRG_WIDGET (lrg_scroll_box_new ());

	lrg_widget_set_name (scroll, name);
	lrg_widget_set_margin (column, &pad);
	lrg_scroll_box_set_child (LRG_SCROLL_BOX (scroll), column);
	g_object_unref (column);
	return add_to (self, scroll);
}

static void
build (LrgEditorPixelEditor *self)
{
	static const LrgCustomWidgetFuncs title_funcs = { title_measure, title_paint, NULL, NULL, { NULL } };
	static const LrgCustomWidgetFuncs canvas_funcs = { NULL, canvas_paint, NULL, canvas_event, { NULL } };
	static const LrgCustomWidgetFuncs palette_funcs = { palette_measure, palette_paint, NULL, palette_event, { NULL } };
	static const LrgCustomWidgetFuncs layers_funcs = { layers_measure, layers_paint, NULL, layers_event, { NULL } };
	static const LrgCustomWidgetFuncs strip_funcs = { NULL, strip_paint, NULL, strip_event, { NULL } };
	static const LrgCustomWidgetFuncs preview_funcs = { NULL, preview_paint, NULL, NULL, { NULL } };
	LrgWidget                        *column, *row = NULL;
	guint                             i;

	/* --- the toolbar ------------------------------------------------------ */
	self->toolbar = add_to (self, lrg_hbox_new ());
	lrg_widget_set_name (self->toolbar, "pixel-toolbar");
	lrg_container_set_padding (LRG_CONTAINER (self->toolbar), 4.0f);
	lrg_container_set_spacing (LRG_CONTAINER (self->toolbar), 4.0f);
	self->title = add_to (self->toolbar, custom (self, "pixel-title", &title_funcs));
	lrg_widget_set_pointer_transparent (self->title, TRUE);
	lrg_widget_set_fill_weight (self->title, 1.0f);
	self->save_chip = command_chip (self, self->toolbar, "pixel-save", LRG_ICON_DOWNLOAD, "Save", COMMAND_SAVE);
	self->undo_chip = command_chip (self, self->toolbar, "pixel-undo", LRG_ICON_ARROW_LEFT, "Undo", COMMAND_UNDO);
	self->redo_chip = command_chip (self, self->toolbar, "pixel-redo", LRG_ICON_ARROW_RIGHT, "Redo", COMMAND_REDO);
	self->grid_chip = command_chip (self, self->toolbar, "pixel-grid", LRG_ICON_MENU, "Grid", COMMAND_GRID);
	command_chip (self, self->toolbar, "pixel-zoom-out", LRG_ICON_MINUS, NULL, COMMAND_ZOOM_OUT);
	self->zoom_chip = command_chip (self, self->toolbar, "pixel-zoom-fit", LRG_ICON_SEARCH, "100%", COMMAND_ZOOM_FIT);
	command_chip (self, self->toolbar, "pixel-zoom-in", LRG_ICON_PLUS, NULL, COMMAND_ZOOM_IN);
	command_chip (self, self->toolbar, "pixel-export", LRG_ICON_UPLOAD, "Sprite Sheet", COMMAND_EXPORT);

	/* --- tools ------------------------------------------------------------- */
	column = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (column), 4.0f);
	for (i = 0; i < G_N_ELEMENTS (tools); i++)
	{
		g_autofree gchar *name = g_strdup_printf ("pixel-tool-%s", tools[i].label);

		if (i % 2 == 0)
			row = new_row (column);
		self->tool_chips[i] = add_to (row, editor_chip_new (name, LRG_ICON_NONE, tools[i].label, on_tool, self));
		editor_chip_set_badge (self->tool_chips[i], tools[i].key);
		editor_chip_set_tint (self->tool_chips[i], LRG_THEME_COLOR_ACCENT);
		lrg_widget_set_fill_weight (self->tool_chips[i], 1.0f);
		lrg_widget_set_min_size (self->tool_chips[i], 74.0f, 0.0f);
		g_object_set_data (G_OBJECT (self->tool_chips[i]), "index", GUINT_TO_POINTER (i));
	}
	add_to (column, heading ("Brush"));
	row = new_row (column);
	self->brush = labelled_spin (self, row, NULL, "pixel-brush-size", 1.0, 256.0, 1.0, 0, G_CALLBACK (on_brush));
	self->round_chip = add_to (row, editor_chip_new ("pixel-brush-round", LRG_ICON_NONE, "Round", on_round, self));
	add_to (column, heading ("Options"));
	for (i = 0; i < G_N_ELEMENTS (switches); i++)
	{
		if (i % 2 == 0)
			row = new_row (column);
		self->switch_chips[i] = add_to (row, editor_chip_new (switches[i].name, LRG_ICON_NONE, switches[i].label,
		                                                      on_switch, self));
		lrg_widget_set_fill_weight (self->switch_chips[i], 1.0f);
		lrg_widget_set_min_size (self->switch_chips[i], 74.0f, 0.0f);
		g_object_set_data (G_OBJECT (self->switch_chips[i]), "index", GUINT_TO_POINTER (i));
	}
	row = new_row (column);
	self->tolerance = labelled_spin (self, row, "Tolerance", "pixel-tolerance", 0.0, 1.0, 0.01, 2,
	                                 G_CALLBACK (on_tolerance));
	add_to (column, heading ("Selection or layer"));
	row = new_row (column);
	command_chip (self, row, "pixel-flip-x", LRG_ICON_NONE, "Flip X", COMMAND_FLIP_X);
	command_chip (self, row, "pixel-flip-y", LRG_ICON_NONE, "Flip Y", COMMAND_FLIP_Y);
	row = new_row (column);
	command_chip (self, row, "pixel-rotate", LRG_ICON_REFRESH, "Turn", COMMAND_ROTATE);
	command_chip (self, row, "pixel-outline", LRG_ICON_NONE, "Outline", COMMAND_OUTLINE);
	self->left = scrolled (self, column, "pixel-left");

	/* --- the canvas --------------------------------------------------------- */
	self->canvas = add_to (self, custom (self, "pixel-canvas", &canvas_funcs));
	lrg_widget_set_focusable (self->canvas, TRUE);

	/* --- colours and layers ------------------------------------------------- */
	column = LRG_WIDGET (lrg_vbox_new ());
	lrg_container_set_spacing (LRG_CONTAINER (column), 4.0f);
	add_to (column, heading ("Colours (left and right button)"));
	row = new_row (column);
	for (i = 0; i < 2; i++)
	{
		self->pickers[i] = lrg_color_picker_new ();
		lrg_widget_set_name (LRG_WIDGET (self->pickers[i]), i == 0 ? "pixel-color" : "pixel-color2");
		lrg_color_picker_set_popup_mode (self->pickers[i], TRUE);
		lrg_widget_set_fill_weight (LRG_WIDGET (self->pickers[i]), 1.0f);
		g_signal_connect (self->pickers[i], "color-changed", G_CALLBACK (on_picker), self);
		add_to (row, self->pickers[i]);
	}
	command_chip (self, row, "pixel-swap", LRG_ICON_REFRESH, NULL, COMMAND_SWAP);
	add_to (column, heading ("Palette"));
	self->palette = add_to (column, custom (self, "pixel-palette", &palette_funcs));
	row = new_row (column);
	command_chip (self, row, "pixel-palette-add", LRG_ICON_PLUS, "Add Colour", COMMAND_COLOR_ADD);
	command_chip (self, row, "pixel-palette-extract", LRG_ICON_STAR, "From Picture", COMMAND_EXTRACT);
	add_to (column, heading ("Layers"));
	self->layers = add_to (column, custom (self, "pixel-layers", &layers_funcs));
	row = new_row (column);
	command_chip (self, row, "pixel-layer-add", LRG_ICON_PLUS, NULL, COMMAND_LAYER_ADD);
	command_chip (self, row, "pixel-layer-copy", LRG_ICON_FILE, NULL, COMMAND_LAYER_COPY);
	command_chip (self, row, "pixel-layer-up", LRG_ICON_CHEVRON_UP, NULL, COMMAND_LAYER_UP);
	command_chip (self, row, "pixel-layer-down", LRG_ICON_CHEVRON_DOWN, NULL, COMMAND_LAYER_DOWN);
	editor_chip_set_tint (command_chip (self, row, "pixel-layer-remove", LRG_ICON_TRASH, NULL, COMMAND_LAYER_REMOVE),
	                      LRG_THEME_COLOR_DANGER);
	self->layer_name = lrg_text_input_new_with_placeholder ("layer name");
	lrg_widget_set_name (LRG_WIDGET (self->layer_name), "pixel-layer-name");
	g_signal_connect (self->layer_name, "submitted", G_CALLBACK (on_layer_name), self);
	add_to (column, self->layer_name);
	row = new_row (column);
	lrg_widget_set_valign (add_to (row, lrg_label_new ("Opacity")), LRG_ALIGN_CENTER);
	self->layer_opacity = lrg_slider_new_with_range (0.0, 1.0, 0.05);
	lrg_widget_set_name (LRG_WIDGET (self->layer_opacity), "pixel-layer-opacity");
	lrg_widget_set_fill_weight (LRG_WIDGET (self->layer_opacity), 1.0f);
	g_signal_connect (self->layer_opacity, "value-changed", G_CALLBACK (on_layer_opacity), self);
	add_to (row, self->layer_opacity);
	self->right = scrolled (self, column, "pixel-right");

	/* --- the frames --------------------------------------------------------- */
	self->bottom = add_to (self, lrg_vbox_new ());
	lrg_widget_set_name (self->bottom, "pixel-frames");
	lrg_container_set_spacing (LRG_CONTAINER (self->bottom), 4.0f);
	lrg_container_set_padding (LRG_CONTAINER (self->bottom), 6.0f);
	row = new_row (self->bottom);
	command_chip (self, row, "pixel-frame-previous", LRG_ICON_CHEVRON_LEFT, NULL, COMMAND_FRAME_PREVIOUS);
	command_chip (self, row, "pixel-frame-next", LRG_ICON_CHEVRON_RIGHT, NULL, COMMAND_FRAME_NEXT);
	command_chip (self, row, "pixel-frame-add", LRG_ICON_PLUS, "Frame", COMMAND_FRAME_ADD);
	command_chip (self, row, "pixel-frame-copy", LRG_ICON_FILE, "Copy", COMMAND_FRAME_COPY);
	command_chip (self, row, "pixel-frame-left", LRG_ICON_ARROW_LEFT, NULL, COMMAND_FRAME_LEFT);
	command_chip (self, row, "pixel-frame-right", LRG_ICON_ARROW_RIGHT, NULL, COMMAND_FRAME_RIGHT);
	editor_chip_set_tint (command_chip (self, row, "pixel-frame-remove", LRG_ICON_TRASH, NULL, COMMAND_FRAME_REMOVE),
	                      LRG_THEME_COLOR_DANGER);
	self->onion_chip = command_chip (self, row, "pixel-onion", LRG_ICON_EYE, "Onion Skin", COMMAND_ONION);
	self->play_chip = command_chip (self, row, "pixel-play", LRG_ICON_PLAY, "Play", COMMAND_PLAY);
	editor_chip_set_tint (self->play_chip, LRG_THEME_COLOR_SUCCESS);
	self->duration = labelled_spin (self, row, "ms", "pixel-frame-duration", 1.0, 65535.0, 10.0, 0,
	                                G_CALLBACK (on_duration));
	lrg_widget_set_fill_weight (LRG_WIDGET (self->duration), 0.0f);
	lrg_widget_set_min_size (LRG_WIDGET (self->duration), 84.0f, 0.0f);
	row = new_row (self->bottom);
	self->strip = add_to (row, custom (self, "pixel-strip", &strip_funcs));
	lrg_custom_widget_set_preferred_width (LRG_CUSTOM_WIDGET (self->strip), 80.0f);
	lrg_custom_widget_set_preferred_height (LRG_CUSTOM_WIDGET (self->strip), 74.0f);
	lrg_widget_set_fill_weight (self->strip, 1.0f);
	self->preview = add_to (row, custom (self, "pixel-preview", &preview_funcs));
	lrg_custom_widget_set_preferred_width (LRG_CUSTOM_WIDGET (self->preview), 80.0f);
	lrg_custom_widget_set_preferred_height (LRG_CUSTOM_WIDGET (self->preview), 74.0f);
}

static void
lrg_editor_pixel_editor_dispose (GObject *object)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (object);
	GPtrArray            *all = self->app != NULL ? g_object_get_data (G_OBJECT (self->app), SET_KEY) : NULL;

	if (all != NULL)
		g_ptr_array_remove (all, self);
	if (self->document != NULL)
		g_signal_handlers_disconnect_by_data (self->document, self);
	g_clear_weak_pointer (&self->app);
	g_clear_object (&self->texture);
	g_clear_object (&self->thumbs);
	self->preview = NULL;
	self->bottom = NULL;
	G_OBJECT_CLASS (lrg_editor_pixel_editor_parent_class)->dispose (object);
}

static void
lrg_editor_pixel_editor_finalize (GObject *object)
{
	LrgEditorPixelEditor *self = LRG_EDITOR_PIXEL_EDITOR (object);

	g_clear_object (&self->document);
	g_free (self->panel_id);
	G_OBJECT_CLASS (lrg_editor_pixel_editor_parent_class)->finalize (object);
}

static void
lrg_editor_pixel_editor_class_init (LrgEditorPixelEditorClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_editor_pixel_editor_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_editor_pixel_editor_finalize;
	LRG_WIDGET_CLASS (klass)->measure = lrg_editor_pixel_editor_measure;
	LRG_WIDGET_CLASS (klass)->handle_event = lrg_editor_pixel_editor_handle_event;
	LRG_WIDGET_CLASS (klass)->step = lrg_editor_pixel_editor_step;
	LRG_CONTAINER_CLASS (klass)->layout_children = lrg_editor_pixel_editor_layout_children;
}

static void
lrg_editor_pixel_editor_init (LrgEditorPixelEditor *self)
{
	self->grid = TRUE;
	lrg_widget_set_name (LRG_WIDGET (self), "pixel-editor");
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgEditorPixelEditor *
lrg_editor_pixel_editor_find (LrgEditorApp *app,
                              const gchar  *path)
{
	GPtrArray        *all;
	g_autofree gchar *full = NULL;
	guint             i;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);

	all = editors (app);
	if (path == NULL)
		return all->len > 0 ? g_ptr_array_index (all, all->len - 1) : NULL;
	full = editor_app_project_path (app, path);
	for (i = 0; i < all->len; i++)
	{
		LrgEditorPixelEditor *self = g_ptr_array_index (all, i);

		if (g_strcmp0 (lrg_editor_pixel_document_get_path (self->document), full) == 0)
			return self;
	}
	return NULL;
}

/* Where a new tab goes: beside another drawing, else in the middle, where
 * the sprite editor's tabs are. */
static gchar *
dock_target (LrgEditorApp *app)
{
	GPtrArray   *all = editors (app);
	LrgDockArea *dock = lrg_editor_app_get_dock (app);
	guint        i;

	for (i = 0; i < all->len; i++)
	{
		LrgDockPanel *panel = dock_panel (g_ptr_array_index (all, i));

		if (panel != NULL && lrg_dock_panel_get_dock_area (panel) == dock && !lrg_dock_area_is_panel_floating (dock, panel))
			return g_strconcat ("tab:", lrg_dock_panel_get_id (panel), NULL);
	}
	return g_strdup ("center");
}

/* What a crash left behind comes back as a step: Undo shows the file. */
static void
restore_autosave (LrgEditorApp           *app,
                  LrgEditorPixelDocument *document,
                  const gchar            *path)
{
	g_autofree gchar  *autosave = editor_app_newer_autosave (app, path);
	g_autoptr(GError)  error = NULL;

	if (autosave == NULL)
		return;
	if (editor_pixel_document_restore (document, autosave, &error))
		editor_app_notify (app, EDITOR_NOTIFY_WARNING, "Restored the autosave of %s; Undo shows the file, Save keeps it", path);
	else
		editor_app_notify (app, EDITOR_NOTIFY_ERROR, "Could not restore the autosave of %s: %s", path, error->message);
}

LrgEditorPixelEditor *
lrg_editor_pixel_editor_open (LrgEditorApp  *app,
                              const gchar   *path,
                              GError       **error)
{
	LrgEditorPixelEditor   *self;
	LrgEditorPixelDocument *document;
	LrgDockPanel           *panel;
	LrgDockArea            *dock;
	g_autofree gchar       *full = NULL;
	g_autofree gchar       *where = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_APP (app), NULL);
	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	lrg_editor_pixel_editor_install (app);
	dock = lrg_editor_app_get_dock (app);
	self = lrg_editor_pixel_editor_find (app, path);
	if (self == NULL)
	{
		g_autofree gchar *name = NULL;
		gboolean          fresh;

		full = editor_app_project_path (app, path);
		fresh = lrg_editor_pixel_document_find (app->editor, full) == NULL;
		document = lrg_editor_pixel_document_open (app->editor, full, error);
		if (document == NULL)
			return NULL;
		if (fresh)
			restore_autosave (app, document, full);
		self = g_object_new (LRG_TYPE_EDITOR_PIXEL_EDITOR, NULL);
		g_set_weak_pointer (&self->app, app);
		self->document = g_object_ref (document);
		self->panel_id = g_strconcat (LRG_EDITOR_PIXEL_EDITOR_PANEL_PREFIX, full, NULL);
		g_signal_connect (document, "changed", G_CALLBACK (on_document_changed), self);
		g_signal_connect (document, "closed", G_CALLBACK (on_document_closed), self);
		build (self);
		name = g_path_get_basename (full);
		where = dock_target (app);
		panel = lrg_dock_panel_new (self->panel_id, name);
		lrg_dock_panel_set_icon (panel, "edit");
		lrg_dock_panel_set_closable (panel, TRUE);
		lrg_dock_panel_set_child (panel, LRG_WIDGET (self));
		g_object_unref (self);
		g_ptr_array_add (editors (app), self);
		lrg_editor_app_add_panel (app, panel, where);
		sync_title (self);
		sync_widgets (self);
	}
	panel = dock_panel (self);
	if (panel != NULL && dock != NULL && lrg_dock_panel_get_dock_area (panel) != NULL)
		lrg_dock_area_present_panel (lrg_dock_panel_get_dock_area (panel), panel);
	focus_canvas (self);
	return self;
}

LrgEditorPixelDocument *
lrg_editor_pixel_editor_get_document (LrgEditorPixelEditor *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self), NULL);
	return self->document;
}

gfloat
lrg_editor_pixel_editor_get_zoom (LrgEditorPixelEditor *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self), 1.0f);
	return self->zoom > 0.0f ? self->zoom : fit_zoom (self);
}

void
lrg_editor_pixel_editor_set_zoom (LrgEditorPixelEditor *self,
                                  gfloat                zoom)
{
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self));

	self->zoom = zoom > 0.0f ? CLAMP (zoom, MIN_ZOOM, MAX_ZOOM) : 0.0f;
	self->pan_x = self->pan_y = 0.0f;
	sync_widgets (self);
}

gboolean
lrg_editor_pixel_editor_get_show_grid (LrgEditorPixelEditor *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self), FALSE);
	return self->grid;
}

void
lrg_editor_pixel_editor_set_show_grid (LrgEditorPixelEditor *self,
                                       gboolean              show_grid)
{
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self));
	self->grid = show_grid != FALSE;
	sync_widgets (self);
}

gboolean
lrg_editor_pixel_editor_get_playing (LrgEditorPixelEditor *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self), FALSE);
	return self->playing;
}

void
lrg_editor_pixel_editor_set_playing (LrgEditorPixelEditor *self,
                                     gboolean              playing)
{
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_EDITOR (self));
	self->playing = playing != FALSE;
	self->play_time = 0.0;
	self->play_frame = lrg_pixel_animation_get_current_frame (animation_of (self));
	sync_widgets (self);
}

/* ==========================================================================
 * Actions and IPC
 * ========================================================================== */

/* pixel.show {path?, zoom?, grid?, play?}: opens or presents the tab. */
static JsonNode *
m_show (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditorApp         *app = LRG_EDITOR_APP (user_data);
	LrgEditorPixelEditor *self;
	const gchar          *path = NULL;
	g_autoptr(GError)     local = NULL;
	JsonObject           *o;
	JsonNode             *n;

	if (params != NULL && json_object_has_member (params, "path"))
		path = json_object_get_string_member_with_default (params, "path", NULL);
	if (path == NULL)
	{
		LrgEditorPixelDocument *last = lrg_editor_pixel_document_find (app->editor, NULL);

		path = last != NULL ? lrg_editor_pixel_document_get_path (last) : NULL;
	}
	if (path == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS,
		                     "No picture is open: give 'path'");
		return NULL;
	}
	self = lrg_editor_pixel_editor_open (app, path, &local);
	if (self == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s", local->message);
		return NULL;
	}
	if (params != NULL && json_object_has_member (params, "zoom"))
		lrg_editor_pixel_editor_set_zoom (self, (gfloat) json_object_get_double_member_with_default (params, "zoom", 0.0));
	if (params != NULL && json_object_has_member (params, "grid"))
		lrg_editor_pixel_editor_set_show_grid (self, json_object_get_boolean_member_with_default (params, "grid", TRUE));
	if (params != NULL && json_object_has_member (params, "play"))
		lrg_editor_pixel_editor_set_playing (self, json_object_get_boolean_member_with_default (params, "play", FALSE));
	o = json_object_new ();
	json_object_set_string_member (o, "path", lrg_editor_pixel_document_get_path (self->document));
	json_object_set_string_member (o, "panel", self->panel_id);
	json_object_set_double_member (o, "zoom", lrg_editor_pixel_editor_get_zoom (self));
	json_object_set_boolean_member (o, "grid", self->grid);
	json_object_set_boolean_member (o, "playing", self->playing);
	n = json_node_new (JSON_NODE_OBJECT);
	json_node_take_object (n, o);
	return n;
}

static gboolean
has_editor (gpointer data)
{
	return lrg_editor_pixel_editor_find (LRG_EDITOR_APP (data), NULL) != NULL;
}

static void
run_last (gpointer data,
          Command  command)
{
	LrgEditorPixelEditor *self = lrg_editor_pixel_editor_find (LRG_EDITOR_APP (data), NULL);

	if (self != NULL)
		run_command (self, command);
}

#define ACTION(fn, command) \
	static void a_##fn (gpointer data) \
	{ \
		run_last (data, command); \
	}

ACTION (grid, COMMAND_GRID)
ACTION (onion, COMMAND_ONION)
ACTION (play, COMMAND_PLAY)
ACTION (outline, COMMAND_OUTLINE)
ACTION (export, COMMAND_EXPORT)

/* An empty picture in the project (art/, or its top without one), opened. */
static void
a_new (gpointer data)
{
	LrgEditorApp                      *app = LRG_EDITOR_APP (data);
	g_autoptr(LrgEditorPixelDocument)  doc = NULL;
	g_autoptr(GError)                  error = NULL;
	g_autofree gchar                  *path = NULL;
	const gchar                       *dir = editor_app_base_dir (app);
	guint                              i;

	for (i = 1; i < 10000; i++)
	{
		g_autofree gchar *name = i == 1 ? g_strdup ("picture.aseprite") : g_strdup_printf ("picture-%u.aseprite", i);

		g_free (path);
		path = g_build_filename (dir != NULL ? dir : ".", name, NULL);
		if (!g_file_test (path, G_FILE_TEST_EXISTS))
			break;
	}
	doc = lrg_editor_pixel_document_new (32, 32);
	if (!lrg_editor_pixel_document_save (doc, path, &error) || lrg_editor_pixel_editor_open (app, path, &error) == NULL)
		editor_app_notify (app, EDITOR_NOTIFY_ERROR, "Cannot make a picture: %s", error->message);
}

void
lrg_editor_pixel_editor_install (LrgEditorApp *app)
{
	LrgEditorActions *actions;

	g_return_if_fail (LRG_IS_EDITOR_APP (app));

	if (g_object_get_data (G_OBJECT (app), "lrg-pixel-installed") != NULL)
		return;
	g_object_set_data (G_OBJECT (app), "lrg-pixel-installed", app);
	actions = lrg_editor_app_get_actions (app);
	lrg_editor_actions_add (actions, "pixel.new", "New Pixel Art", "Tools", NULL, a_new, NULL, NULL, app);
	lrg_editor_actions_add (actions, "pixel.grid", "Pixel Grid", "Pixel Art", NULL, a_grid, has_editor, NULL, app);
	lrg_editor_actions_add (actions, "pixel.onion", "Onion Skin", "Pixel Art", NULL, a_onion, has_editor, NULL, app);
	lrg_editor_actions_add (actions, "pixel.play", "Play Pixel Animation", "Pixel Art", NULL, a_play, has_editor, NULL, app);
	lrg_editor_actions_add (actions, "pixel.outline", "Outline Pixel Layer", "Pixel Art", NULL, a_outline, has_editor, NULL,
	                        app);
	lrg_editor_actions_add (actions, "pixel.export-sheet", "Export Sprite Sheet", "Pixel Art", NULL, a_export, has_editor,
	                        NULL, app);
	if (app->server != NULL)
		lrg_editor_server_register_method (app->server, "pixel.show", m_show, app, NULL);
	if (app->window != NULL && lrg_editor_app_get_dock (app) != NULL)
		g_signal_connect_object (lrg_editor_app_get_dock (app), "close-request", G_CALLBACK (on_dock_close_request), app, 0);
}
