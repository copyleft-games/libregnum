/* lrg-editor-pixel-document.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEditorPixelDocument: tools, undo and files over an LrgPixelAnimation.
 *
 * Undo.  The image document's own steps know one layer of one frame, and
 * nothing of layers, frames, tags or the palette, so they stay unused.  A
 * step here is either the pixels of one cel, or the whole picture as the
 * bytes of an Aseprite file, which keeps all of it.  Undo and redo swap the
 * step with the present state.
 */

#include "config.h"

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#include "lrg-editor-pixel-document-private.h"
#include "lrg-editor.h"
#include "../atlas/lrg-sprite-animation.h"
#include "../atlas/lrg-sprite-sheet.h"
#include "../atlas/lrg-sprite-sheet-builder.h"
#include "../atlas/lrg-sheet-file-private.h"
#include "../pixelart/lrg-aseprite.h"

#define DOCUMENTS_KEY    "lrg-editor-pixel-documents"
#define OPENED_KEY       "lrg-editor-pixel-opened"
#define MAX_STEPS        (200)
#define MAX_STEP_BYTES   ((gsize) 256 * 1024 * 1024)
#define IMAGE_COLORS     (64)

typedef struct
{
	gchar             *label;
	gboolean           whole;
	guint              state;      /* the state this step brings back */
	gsize              size;
	guint              layer;
	guint              frame;
	/* one cel */
	GrlImage          *image;      /* NULL when it was empty */
	gint               x;
	gint               y;
	/* everything */
	GBytes            *bytes;
	LrgPixelColorMode  mode;
	LrgPalette        *palette;
	gboolean           over_clear;
} Step;

struct _LrgEditorPixelDocument
{
	GObject             parent_instance;

	gchar              *path;
	LrgPixelAnimation  *animation;
	LrgPixelPainter    *painter;
	guint               serial;

	/* tool settings */
	LrgEditorPixelTool  tool;
	GrlColor            color[2];
	guint               brush_size;
	LrgPixelBrushShape  brush_shape;
	LrgPixelMirror      mirror;
	gboolean            pixel_perfect;
	gboolean            tiled[2];
	gboolean            filled;
	gboolean            contiguous;
	gfloat              tolerance;
	guint               onion[2];

	/* undo */
	GQueue             *undo;      /* of Step, newest at the tail */
	GQueue             *redo;
	Step               *open;      /* begin() without end() */
	guint               state;
	guint               next_state;
	guint               saved_state;
	guint               autosaved_state;  /* 0 for none */

	/* the tool is down */
	gboolean            down;
	gboolean            down_second;
	LrgEditorPixelTool  down_tool;
	gint                down_x;
	gint                down_y;
	guint8             *base;      /* the layer's pixels at the press */
	gsize               base_size;
	LrgPixelSelection  *base_selection;
};

G_DEFINE_FINAL_TYPE (LrgEditorPixelDocument, lrg_editor_pixel_document, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_TOOL,
	PROP_BRUSH_SIZE,
	PROP_BRUSH_SHAPE,
	PROP_MIRROR,
	PROP_PIXEL_PERFECT,
	PROP_TILE_X,
	PROP_TILE_Y,
	PROP_FILLED,
	PROP_CONTIGUOUS,
	PROP_TOLERANCE,
	PROP_ONION_BEFORE,
	PROP_ONION_AFTER,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_CHANGED,
	SIGNAL_CLOSED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_editor_pixel_tool_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_EDITOR_PIXEL_TOOL_PENCIL, "LRG_EDITOR_PIXEL_TOOL_PENCIL", "pencil" },
		{ LRG_EDITOR_PIXEL_TOOL_ERASER, "LRG_EDITOR_PIXEL_TOOL_ERASER", "eraser" },
		{ LRG_EDITOR_PIXEL_TOOL_SHADE, "LRG_EDITOR_PIXEL_TOOL_SHADE", "shade" },
		{ LRG_EDITOR_PIXEL_TOOL_LINE, "LRG_EDITOR_PIXEL_TOOL_LINE", "line" },
		{ LRG_EDITOR_PIXEL_TOOL_RECTANGLE, "LRG_EDITOR_PIXEL_TOOL_RECTANGLE", "rectangle" },
		{ LRG_EDITOR_PIXEL_TOOL_ELLIPSE, "LRG_EDITOR_PIXEL_TOOL_ELLIPSE", "ellipse" },
		{ LRG_EDITOR_PIXEL_TOOL_FILL, "LRG_EDITOR_PIXEL_TOOL_FILL", "fill" },
		{ LRG_EDITOR_PIXEL_TOOL_GRADIENT, "LRG_EDITOR_PIXEL_TOOL_GRADIENT", "gradient" },
		{ LRG_EDITOR_PIXEL_TOOL_PICKER, "LRG_EDITOR_PIXEL_TOOL_PICKER", "picker" },
		{ LRG_EDITOR_PIXEL_TOOL_SELECT, "LRG_EDITOR_PIXEL_TOOL_SELECT", "select" },
		{ LRG_EDITOR_PIXEL_TOOL_WAND, "LRG_EDITOR_PIXEL_TOOL_WAND", "wand" },
		{ LRG_EDITOR_PIXEL_TOOL_MOVE, "LRG_EDITOR_PIXEL_TOOL_MOVE", "move" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgEditorPixelTool"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static LrgImageDocument *
layers_of (LrgEditorPixelDocument *self)
{
	return lrg_pixel_animation_get_document (self->animation);
}

static void
touched (LrgEditorPixelDocument *self)
{
	self->serial++;
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0);
}

/* A change of the picture that undo can take back. */
static void
new_state (LrgEditorPixelDocument *self)
{
	self->state = ++self->next_state;
}

static void
setup_painter (LrgEditorPixelDocument *self,
               LrgPixelInk             ink,
               gboolean                second)
{
	lrg_pixel_painter_set_auto_undo (self->painter, FALSE);
	lrg_pixel_painter_set_color (self->painter, &self->color[second ? 1 : 0]);
	lrg_pixel_painter_set_ink (self->painter, ink);
	lrg_pixel_painter_set_brush (self->painter, self->brush_shape, self->brush_size);
	lrg_pixel_painter_set_pixel_perfect (self->painter, self->pixel_perfect);
	lrg_pixel_painter_set_mirror (self->painter, self->mirror);
	lrg_pixel_painter_set_tiled (self->painter, self->tiled[0], self->tiled[1]);
}

/* takes ownership of ANIMATION */
static void
adopt (LrgEditorPixelDocument *self,
       LrgPixelAnimation      *animation)
{
	g_autoptr(LrgPixelSelection) selection = NULL;
	LrgPixelPainter             *painter;

	if (self->painter != NULL)
		selection = lrg_pixel_selection_copy (lrg_pixel_painter_get_selection (self->painter));
	painter = lrg_pixel_painter_new (lrg_pixel_animation_get_document (animation));
	if (selection != NULL &&
	    lrg_pixel_selection_get_width (selection) ==
	    lrg_image_document_get_width (lrg_pixel_animation_get_document (animation)) &&
	    lrg_pixel_selection_get_height (selection) ==
	    lrg_image_document_get_height (lrg_pixel_animation_get_document (animation)))
		lrg_pixel_painter_set_selection (painter, selection);
	g_clear_object (&self->painter);
	g_clear_object (&self->animation);
	self->painter = painter;
	self->animation = animation;
	if (lrg_pixel_animation_get_palette (animation) == NULL)
	{
		g_autoptr(LrgPalette) palette = lrg_palette_new_builtin ("studio32", NULL);

		lrg_pixel_animation_set_palette (animation, palette);
	}
	setup_painter (self, LRG_PIXEL_INK_REPLACE, FALSE);
}

/* ==========================================================================
 * Undo steps
 * ========================================================================== */

static void
step_free (gpointer data)
{
	Step *step = data;

	g_free (step->label);
	g_clear_object (&step->image);
	g_clear_object (&step->palette);
	g_clear_pointer (&step->bytes, g_bytes_unref);
	g_free (step);
}

static Step *
step_capture (LrgEditorPixelDocument  *self,
              const gchar             *label,
              gboolean                 whole,
              guint                    layer,
              guint                    frame,
              GError                 **error)
{
	Step *step = g_new0 (Step, 1);

	step->label = g_strdup (label);
	step->whole = whole;
	step->state = self->state;
	step->layer = layer;
	step->frame = frame;
	if (!whole)
	{
		step->image = lrg_pixel_animation_get_cel_image (self->animation, layer, frame, &step->x, &step->y);
		if (step->image != NULL)
			step->size = (gsize) grl_image_get_width (step->image) * (gsize) grl_image_get_height (step->image) * 4;
		return step;
	}
	step->mode = lrg_pixel_animation_get_color_mode (self->animation);
	step->over_clear = lrg_image_document_get_blend_over_clear (layers_of (self));
	step->palette = lrg_palette_copy (lrg_pixel_animation_get_palette (self->animation));
	/* the other modes would round the colours */
	lrg_pixel_animation_set_color_mode (self->animation, LRG_PIXEL_COLOR_MODE_RGBA);
	step->bytes = lrg_pixel_animation_to_aseprite (self->animation, error);
	lrg_pixel_animation_set_color_mode (self->animation, step->mode);
	if (step->bytes == NULL)
	{
		step_free (step);
		return NULL;
	}
	step->size = g_bytes_get_size (step->bytes);
	return step;
}

static gboolean
step_apply (LrgEditorPixelDocument *self,
            const Step             *step)
{
	if (step->whole)
	{
		g_autoptr(GError)  error = NULL;
		LrgPixelAnimation *animation = lrg_pixel_animation_new_from_aseprite (step->bytes, &error);

		if (animation == NULL)
		{
			g_warning ("LrgEditorPixelDocument: undo: %s", error->message);
			return FALSE;
		}
		lrg_pixel_animation_set_color_mode (animation, step->mode);
		lrg_pixel_animation_set_palette (animation, step->palette);
		lrg_image_document_set_blend_over_clear (lrg_pixel_animation_get_document (animation), step->over_clear);
		adopt (self, animation);
	}
	else if (!lrg_pixel_animation_set_cel_image (self->animation, step->layer, step->frame, step->image, step->x,
	                                             step->y))
		return FALSE;
	/* show where it happened */
	lrg_pixel_animation_set_current_frame (self->animation, step->frame);
	lrg_image_document_set_active_index (layers_of (self), step->layer);
	return TRUE;
}

static void
trim_steps (LrgEditorPixelDocument *self)
{
	gsize  total = 0;
	guint  n = 0;
	GList *l;

	for (l = self->undo->tail; l != NULL; l = l->prev)
	{
		total += ((Step *) l->data)->size;
		if (++n > MAX_STEPS || (total > MAX_STEP_BYTES && n > 1))
			break;
	}
	if (l == NULL)
		return;
	for (n = g_list_position (self->undo->head, l) + 1; n > 0; n--)
		step_free (g_queue_pop_head (self->undo));
}

gboolean
lrg_editor_pixel_document_begin (LrgEditorPixelDocument  *self,
                                 const gchar             *label,
                                 gboolean                 whole,
                                 GError                 **error)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->open != NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_BUSY, "Another change of the picture is not finished");
		return FALSE;
	}
	self->open = step_capture (self, label, whole, lrg_image_document_get_active_index (layers_of (self)),
	                           lrg_pixel_animation_get_current_frame (self->animation), error);
	return self->open != NULL;
}

static gboolean
same_image (GrlImage *a,
            GrlImage *b)
{
	gsize na = 0, nb = 0;
	const guint8 *pa, *pb;

	if (a == NULL || b == NULL)
		return a == b;
	if (grl_image_get_width (a) != grl_image_get_width (b) || grl_image_get_height (a) != grl_image_get_height (b))
		return FALSE;
	pa = grl_image_get_pixels (a, &na);
	pb = grl_image_get_pixels (b, &nb);
	return na == nb && memcmp (pa, pb, na) == 0;
}

gboolean
lrg_editor_pixel_document_end (LrgEditorPixelDocument *self,
                               gboolean                keep)
{
	Step *step;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	g_return_val_if_fail (self->open != NULL, FALSE);

	step = g_steal_pointer (&self->open);
	if (!keep)
	{
		step_apply (self, step);
		step_free (step);
		touched (self);
		return FALSE;
	}
	if (!step->whole)
	{
		gint                x = 0, y = 0;
		g_autoptr(GrlImage) now = lrg_pixel_animation_get_cel_image (self->animation, step->layer, step->frame, &x, &y);

		if (x == step->x && y == step->y && same_image (now, step->image))
		{
			step_free (step);
			touched (self);
			return FALSE;
		}
	}
	g_queue_push_tail (self->undo, step);
	g_queue_clear_full (self->redo, step_free);
	trim_steps (self);
	new_state (self);
	touched (self);
	return TRUE;
}

static gboolean
swap_step (LrgEditorPixelDocument *self,
           GQueue                 *from,
           GQueue                 *to)
{
	Step              *step;
	Step              *back;
	g_autoptr(GError)  error = NULL;

	if (self->down)
		lrg_editor_pixel_document_release (self, FALSE);
	step = g_queue_peek_tail (from);
	if (step == NULL || self->open != NULL)
		return FALSE;
	/* a whole picture goes back to the frame and layer that are shown now,
	 * a cel to the same cel */
	if (step->whole)
		back = step_capture (self, step->label, TRUE, lrg_image_document_get_active_index (layers_of (self)),
		                     lrg_pixel_animation_get_current_frame (self->animation), &error);
	else
		back = step_capture (self, step->label, FALSE, step->layer, step->frame, &error);
	if (back == NULL)
	{
		g_warning ("LrgEditorPixelDocument: undo: %s", error->message);
		return FALSE;
	}
	if (!step_apply (self, step))
	{
		step_free (back);
		return FALSE;
	}
	self->state = step->state;
	g_queue_pop_tail (from);
	step_free (step);
	g_queue_push_tail (to, back);
	touched (self);
	return TRUE;
}

gboolean
lrg_editor_pixel_document_undo (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	return swap_step (self, self->undo, self->redo);
}

gboolean
lrg_editor_pixel_document_redo (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	return swap_step (self, self->redo, self->undo);
}

const gchar *
lrg_editor_pixel_document_get_undo_label (LrgEditorPixelDocument *self,
                                          gboolean                redo)
{
	Step *step;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), NULL);
	step = g_queue_peek_tail (redo ? self->redo : self->undo);
	return step != NULL ? step->label : NULL;
}

/* ==========================================================================
 * The picture
 * ========================================================================== */

LrgPixelAnimation *
lrg_editor_pixel_document_get_animation (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), NULL);
	return self->animation;
}

LrgImageDocument *
lrg_editor_pixel_document_get_image_document (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), NULL);
	return layers_of (self);
}

LrgPixelPainter *
lrg_editor_pixel_document_get_painter (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), NULL);
	return self->painter;
}

LrgPalette *
lrg_editor_pixel_document_get_palette (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), NULL);
	return lrg_pixel_animation_get_palette (self->animation);
}

guint
lrg_editor_pixel_document_get_serial (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), 0);
	return self->serial;
}

GrlImage *
lrg_editor_pixel_document_render (LrgEditorPixelDocument *self,
                                  gboolean                onion)
{
	static const GrlColor before = { 235, 90, 90, 255 };
	static const GrlColor after = { 80, 130, 240, 255 };
	guint                 frame;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), NULL);

	frame = lrg_pixel_animation_get_current_frame (self->animation);
	if (onion && self->onion[0] + self->onion[1] > 0)
		return lrg_pixel_animation_render_onion_skin (self->animation, frame, self->onion[0], self->onion[1], 0.4f,
		                                              &before, &after);
	return lrg_pixel_animation_flatten_frame (self->animation, frame);
}

/* ==========================================================================
 * Colours and the pointer
 * ========================================================================== */

void
lrg_editor_pixel_document_set_color (LrgEditorPixelDocument *self,
                                     gboolean                second,
                                     const GrlColor         *color)
{
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self));
	g_return_if_fail (color != NULL);
	self->color[second ? 1 : 0] = *color;
}

void
lrg_editor_pixel_document_get_color (LrgEditorPixelDocument *self,
                                     gboolean                second,
                                     GrlColor               *out_color)
{
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self));
	g_return_if_fail (out_color != NULL);
	*out_color = self->color[second ? 1 : 0];
}

/* The ramp of the palette with the colour at a pixel of the active layer. */
static LrgPalette *
ramp_at (LrgEditorPixelDocument *self,
         gint                    x,
         gint                    y)
{
	LrgImageLayer        *layer = lrg_image_document_get_active_layer (layers_of (self));
	LrgPalette           *palette = lrg_editor_pixel_document_get_palette (self);
	g_autoptr(GrlColor)   color = NULL;
	g_autoptr(GPtrArray)  ramps = NULL;
	LrgPalette           *best = NULL;
	gint                  ox, oy;
	guint                 i;

	if (layer == NULL || palette == NULL)
		return NULL;
	lrg_image_layer_get_offset (layer, &ox, &oy);
	if (x < ox || y < oy || x >= ox + lrg_image_layer_get_width (layer) || y >= oy + lrg_image_layer_get_height (layer))
		return NULL;
	color = grl_image_get_pixel (lrg_image_layer_get_image (layer), x - ox, y - oy);
	if (color == NULL || color->a == 0)
		return NULL;
	ramps = lrg_palette_find_ramps (palette, 2);
	for (i = 0; ramps != NULL && i < ramps->len; i++)
	{
		LrgPalette *ramp = g_ptr_array_index (ramps, i);

		if (lrg_palette_find_color (ramp, color) >= 0 &&
		    (best == NULL || lrg_palette_get_n_colors (ramp) > lrg_palette_get_n_colors (best)))
			best = ramp;
	}
	return best != NULL ? g_object_ref (best) : NULL;
}

/* What was there at the press, under a shape that is still being dragged. */
static void
restore_base (LrgEditorPixelDocument *self)
{
	LrgImageLayer *layer = lrg_image_document_get_active_layer (layers_of (self));
	gsize          size = 0;
	guint8        *pixels = layer != NULL ? grl_image_get_pixels (lrg_image_layer_get_image (layer), &size) : NULL;

	if (pixels != NULL && self->base != NULL && size == self->base_size)
	{
		memcpy (pixels, self->base, size);
		lrg_image_document_mark_dirty (layers_of (self));
	}
	if (self->base_selection != NULL)
		lrg_pixel_painter_set_selection (self->painter, self->base_selection);
}

/* Draws the shape between the press and X, Y. */
static void
drag_shape (LrgEditorPixelDocument *self,
            gint                    x,
            gint                    y)
{
	gint left = MIN (self->down_x, x);
	gint top = MIN (self->down_y, y);
	gint width = ABS (x - self->down_x) + 1;
	gint height = ABS (y - self->down_y) + 1;

	restore_base (self);
	switch (self->down_tool)
	{
	case LRG_EDITOR_PIXEL_TOOL_LINE:
		lrg_pixel_painter_draw_line (self->painter, self->down_x, self->down_y, x, y);
		break;
	case LRG_EDITOR_PIXEL_TOOL_RECTANGLE:
		lrg_pixel_painter_draw_rectangle (self->painter, left, top, width, height, self->filled);
		break;
	case LRG_EDITOR_PIXEL_TOOL_ELLIPSE:
		lrg_pixel_painter_draw_ellipse (self->painter, left, top, width, height, self->filled);
		break;
	case LRG_EDITOR_PIXEL_TOOL_GRADIENT:
		{
			GrlColor              ends[2];
			g_autoptr(LrgPalette) colors = NULL;

			ends[0] = self->color[self->down_second ? 1 : 0];
			ends[1] = self->color[self->down_second ? 0 : 1];
			colors = lrg_palette_new_from_colors (NULL, ends, 2);
			lrg_pixel_painter_draw_gradient (self->painter, LRG_PIXEL_GRADIENT_LINEAR, colors, self->down_x, self->down_y,
			                                 x, y, LRG_PIXEL_DITHER_BAYER_4);
		}
		break;
	case LRG_EDITOR_PIXEL_TOOL_MOVE:
		lrg_pixel_painter_move_selection (self->painter, x - self->down_x, y - self->down_y, FALSE);
		break;
	case LRG_EDITOR_PIXEL_TOOL_SELECT:
		if (width > 1 || height > 1)
			lrg_pixel_selection_select_rectangle (lrg_pixel_painter_get_selection (self->painter), left, top, width,
			                                      height, self->down_second ? LRG_PIXEL_SELECTION_SUBTRACT
			                                                                : LRG_PIXEL_SELECTION_REPLACE);
		else if (!self->down_second)
			lrg_pixel_selection_clear (lrg_pixel_painter_get_selection (self->painter));
		break;
	default:
		break;
	}
}

static const gchar *
tool_label (LrgEditorPixelTool tool)
{
	static const gchar *const labels[] = {
		"Draw", "Erase", "Shade", "Line", "Rectangle", "Ellipse", "Fill", "Gradient", "Pick", "Select", "Select", "Move"
	};

	return labels[tool];
}

gboolean
lrg_editor_pixel_document_press (LrgEditorPixelDocument *self,
                                 gint                    x,
                                 gint                    y,
                                 gboolean                second)
{
	LrgImageLayer *layer;
	const guint8  *pixels;
	gboolean       draws;
	gboolean       ok = TRUE;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);

	if (self->down || self->open != NULL)
		return FALSE;
	x = CLAMP (x, -65536, 65536);
	y = CLAMP (y, -65536, 65536);

	if (self->tool == LRG_EDITOR_PIXEL_TOOL_PICKER)
	{
		GrlColor color;

		if (!lrg_image_document_get_pixel (layers_of (self), x, y, &color) || color.a == 0)
			return FALSE;
		lrg_editor_pixel_document_set_color (self, second, &color);
		touched (self);
		return TRUE;
	}
	if (self->tool == LRG_EDITOR_PIXEL_TOOL_WAND)
	{
		lrg_pixel_painter_select_wand (self->painter, x, y, self->tolerance, self->contiguous,
		                               second ? LRG_PIXEL_SELECTION_SUBTRACT : LRG_PIXEL_SELECTION_REPLACE);
		touched (self);
		return TRUE;
	}

	draws = self->tool != LRG_EDITOR_PIXEL_TOOL_SELECT;
	layer = lrg_image_document_get_active_layer (layers_of (self));
	if (draws && (layer == NULL || lrg_image_layer_get_locked (layer) || !lrg_image_layer_get_visible (layer)))
		return FALSE;
	setup_painter (self, self->tool == LRG_EDITOR_PIXEL_TOOL_ERASER ? LRG_PIXEL_INK_ERASE : LRG_PIXEL_INK_REPLACE,
	               second);
	if (self->tool == LRG_EDITOR_PIXEL_TOOL_SHADE)
	{
		g_autoptr(LrgPalette) ramp = ramp_at (self, x, y);

		if (ramp == NULL)
			return FALSE;
		lrg_pixel_painter_set_shading (self->painter, ramp, second ? -1 : 1);
		lrg_pixel_painter_set_ink (self->painter, LRG_PIXEL_INK_SHADE);
	}
	if (draws && !lrg_editor_pixel_document_begin (self, tool_label (self->tool), FALSE, NULL))
		return FALSE;
	if (self->tool == LRG_EDITOR_PIXEL_TOOL_FILL)
	{
		ok = lrg_pixel_painter_fill (self->painter, x, y, self->tolerance, self->contiguous);
		lrg_editor_pixel_document_end (self, ok);
		return ok;
	}

	self->down = TRUE;
	self->down_second = second;
	self->down_tool = self->tool;
	self->down_x = x;
	self->down_y = y;
	self->base_selection = lrg_pixel_selection_copy (lrg_pixel_painter_get_selection (self->painter));
	pixels = layer != NULL ? grl_image_get_pixels (lrg_image_layer_get_image (layer), &self->base_size) : NULL;
	self->base = draws && pixels != NULL ? g_memdup2 (pixels, self->base_size) : NULL;
	if (self->tool <= LRG_EDITOR_PIXEL_TOOL_SHADE)
		ok = lrg_pixel_painter_stroke_begin (self->painter, x, y);
	else if (self->tool != LRG_EDITOR_PIXEL_TOOL_GRADIENT)
		drag_shape (self, x, y);
	if (!ok)
	{
		lrg_editor_pixel_document_release (self, FALSE);
		return FALSE;
	}
	touched (self);
	return TRUE;
}

void
lrg_editor_pixel_document_drag (LrgEditorPixelDocument *self,
                                gint                    x,
                                gint                    y)
{
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self));

	if (!self->down)
		return;
	x = CLAMP (x, -65536, 65536);
	y = CLAMP (y, -65536, 65536);
	if (self->down_tool <= LRG_EDITOR_PIXEL_TOOL_SHADE)
		lrg_pixel_painter_stroke_to (self->painter, x, y);
	else
		drag_shape (self, x, y);
	touched (self);
}

void
lrg_editor_pixel_document_release (LrgEditorPixelDocument *self,
                                   gboolean                keep)
{
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self));

	if (!self->down)
		return;
	if (self->down_tool <= LRG_EDITOR_PIXEL_TOOL_SHADE)
		lrg_pixel_painter_stroke_end (self->painter);
	if (!keep)
		restore_base (self);
	self->down = FALSE;
	g_clear_pointer (&self->base, g_free);
	g_clear_pointer (&self->base_selection, lrg_pixel_selection_free);
	/* taken back means nothing changed: no step */
	if (self->open != NULL)
		lrg_editor_pixel_document_end (self, TRUE);
	else
		touched (self);
}

gboolean
lrg_editor_pixel_document_is_drawing (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	return self->down;
}

/* ==========================================================================
 * Layers and frames
 * ========================================================================== */

/* begin() for the operations below, which have no error to give */
static gboolean
begin_whole (LrgEditorPixelDocument *self,
             const gchar            *label)
{
	g_autoptr(GError) error = NULL;

	if (self->down)
		lrg_editor_pixel_document_release (self, TRUE);
	if (lrg_editor_pixel_document_begin (self, label, TRUE, &error))
		return TRUE;
	g_warning ("LrgEditorPixelDocument: %s: %s", label, error->message);
	return FALSE;
}

gint
lrg_editor_pixel_document_add_layer (LrgEditorPixelDocument *self,
                                     const gchar            *name)
{
	LrgImageDocument *doc;
	g_autofree gchar *numbered = NULL;
	guint             at, index;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), -1);

	if (!begin_whole (self, "Add Layer"))
		return -1;
	doc = layers_of (self);
	if (name == NULL || *name == '\0')
		name = numbered = g_strdup_printf ("Layer %u", lrg_image_document_get_n_layers (doc) + 1);
	at = lrg_image_document_get_active_index (doc) + 1;
	index = lrg_image_document_add_layer (doc, name);
	if (index != at && lrg_image_document_move_layer (doc, index, at))
		index = at;
	lrg_image_document_set_active_index (doc, index);
	lrg_editor_pixel_document_end (self, TRUE);
	return (gint) index;
}

gint
lrg_editor_pixel_document_duplicate_layer (LrgEditorPixelDocument *self,
                                           guint                   layer)
{
	LrgImageDocument *doc;
	g_autofree gchar *group = NULL;
	gint              copy;
	guint             f;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), -1);

	if (layer >= lrg_image_document_get_n_layers (layers_of (self)) || !begin_whole (self, "Duplicate Layer"))
		return -1;
	doc = layers_of (self);
	group = g_strdup (lrg_pixel_animation_get_layer_group (self->animation, layer));
	copy = lrg_image_document_duplicate_layer (doc, layer);
	if (copy >= 0)
	{
		g_autofree gchar *name = g_strdup_printf ("%s copy",
			lrg_image_layer_get_name (lrg_image_document_get_layer (doc, layer)));

		lrg_image_layer_set_name (lrg_image_document_get_layer (doc, (guint) copy), name);
		lrg_pixel_animation_set_layer_group (self->animation, (guint) copy, group);
		/* the document only copied the frame it shows */
		for (f = 0; f < lrg_pixel_animation_get_n_frames (self->animation); f++)
		{
			gint                x = 0, y = 0;
			g_autoptr(GrlImage) cel = lrg_pixel_animation_get_cel_image (self->animation, layer, f, &x, &y);

			if (cel != NULL)
				lrg_pixel_animation_set_cel_image (self->animation, (guint) copy, f, cel, x, y);
			lrg_pixel_animation_set_cel_opacity (self->animation, (guint) copy, f,
			                                     lrg_pixel_animation_get_cel_opacity (self->animation, layer, f));
		}
	}
	lrg_editor_pixel_document_end (self, copy >= 0);
	return copy;
}

gboolean
lrg_editor_pixel_document_remove_layer (LrgEditorPixelDocument *self,
                                        guint                   layer)
{
	guint n;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);

	n = lrg_image_document_get_n_layers (layers_of (self));
	if (n < 2 || layer >= n || !begin_whole (self, "Remove Layer"))
		return FALSE;
	lrg_image_document_remove_layer (layers_of (self), layer);
	lrg_editor_pixel_document_end (self, TRUE);
	return TRUE;
}

gboolean
lrg_editor_pixel_document_move_layer (LrgEditorPixelDocument *self,
                                      guint                   from,
                                      guint                   to)
{
	guint n;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);

	n = lrg_image_document_get_n_layers (layers_of (self));
	if (from >= n || to >= n)
		return FALSE;
	if (from == to)
		return TRUE;
	if (!begin_whole (self, "Move Layer"))
		return FALSE;
	lrg_image_document_move_layer (layers_of (self), from, to);
	lrg_image_document_set_active_index (layers_of (self), to);
	lrg_editor_pixel_document_end (self, TRUE);
	return TRUE;
}

gboolean
lrg_editor_pixel_document_set_active_layer (LrgEditorPixelDocument *self,
                                            guint                   layer)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);

	if (layer >= lrg_image_document_get_n_layers (layers_of (self)))
		return FALSE;
	if (self->down)
		lrg_editor_pixel_document_release (self, TRUE);
	lrg_image_document_set_active_index (layers_of (self), layer);
	touched (self);
	return TRUE;
}

gint
lrg_editor_pixel_document_add_frame (LrgEditorPixelDocument *self,
                                     gboolean                copy)
{
	guint current;
	gint  added;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), -1);

	if (!begin_whole (self, copy ? "Duplicate Frame" : "Add Frame"))
		return -1;
	current = lrg_pixel_animation_get_current_frame (self->animation);
	added = lrg_pixel_animation_add_frame (self->animation, (gint) current + 1, copy ? (gint) current : -1, FALSE);
	if (added >= 0)
	{
		if (!copy)
			lrg_pixel_animation_set_frame_duration (self->animation, (guint) added,
			                                        lrg_pixel_animation_get_frame_duration (self->animation, current));
		lrg_pixel_animation_set_current_frame (self->animation, (guint) added);
	}
	lrg_editor_pixel_document_end (self, added >= 0);
	return added;
}

gboolean
lrg_editor_pixel_document_remove_frame (LrgEditorPixelDocument *self,
                                        guint                   frame)
{
	guint n;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);

	n = lrg_pixel_animation_get_n_frames (self->animation);
	if (n < 2 || frame >= n || !begin_whole (self, "Remove Frame"))
		return FALSE;
	lrg_pixel_animation_remove_frame (self->animation, frame);
	lrg_editor_pixel_document_end (self, TRUE);
	return TRUE;
}

gboolean
lrg_editor_pixel_document_move_frame (LrgEditorPixelDocument *self,
                                      guint                   from,
                                      guint                   to)
{
	guint n;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);

	n = lrg_pixel_animation_get_n_frames (self->animation);
	if (from >= n || to >= n)
		return FALSE;
	if (from == to)
		return TRUE;
	if (!begin_whole (self, "Move Frame"))
		return FALSE;
	lrg_pixel_animation_move_frame (self->animation, from, to);
	lrg_pixel_animation_set_current_frame (self->animation, to);
	lrg_editor_pixel_document_end (self, TRUE);
	return TRUE;
}

gboolean
lrg_editor_pixel_document_set_frame (LrgEditorPixelDocument *self,
                                     guint                   frame)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);

	if (frame >= lrg_pixel_animation_get_n_frames (self->animation))
		return FALSE;
	if (self->down)
		lrg_editor_pixel_document_release (self, TRUE);
	lrg_pixel_animation_set_current_frame (self->animation, frame);
	touched (self);
	return TRUE;
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static gboolean
has_ext (const gchar *path,
         const gchar *ext)
{
	gsize n = strlen (path), m = strlen (ext);

	return n > m && g_ascii_strcasecmp (path + n - m, ext) == 0;
}

static gboolean
is_aseprite (const gchar *path)
{
	return has_ext (path, ".aseprite") || has_ext (path, ".ase");
}

gboolean
lrg_editor_pixel_document_can_open (const gchar *path)
{
	return path != NULL && (is_aseprite (path) || has_ext (path, ".png"));
}

LrgEditorPixelDocument *
lrg_editor_pixel_document_new (gint width,
                               gint height)
{
	LrgEditorPixelDocument      *self;
	g_autoptr(LrgImageDocument)  document = NULL;

	g_return_val_if_fail (width > 0 && width <= LRG_EDITOR_PIXEL_MAX_SIZE, NULL);
	g_return_val_if_fail (height > 0 && height <= LRG_EDITOR_PIXEL_MAX_SIZE, NULL);

	self = g_object_new (LRG_TYPE_EDITOR_PIXEL_DOCUMENT, NULL);
	document = lrg_image_document_new (width, height);
	/* as Aseprite shows it, so the file looks the same there */
	lrg_image_document_set_blend_over_clear (document, TRUE);
	lrg_image_layer_set_name (lrg_image_document_get_layer (document, 0), "Layer 1");
	adopt (self, lrg_pixel_animation_new (document));
	return self;
}

LrgEditorPixelDocument *
lrg_editor_pixel_document_new_from_file (const gchar  *path,
                                         GError      **error)
{
	g_autoptr(LrgEditorPixelDocument) self = NULL;
	LrgPixelAnimation                *animation;
	LrgImageDocument                 *doc;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (is_aseprite (path))
		animation = lrg_pixel_animation_new_from_aseprite_file (path, error);
	else
	{
		g_autoptr(GrlImage)         image = NULL;
		g_autoptr(LrgImageDocument) document = NULL;
		g_autoptr(LrgPalette)       palette = NULL;

		if (!g_file_test (path, G_FILE_TEST_IS_REGULAR))
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "No file %s", path);
			return NULL;
		}
		image = grl_image_new_from_file (path);
		if (image == NULL || !grl_image_is_valid (image))
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "%s is not an image", path);
			return NULL;
		}
		if (grl_image_get_width (image) > LRG_EDITOR_PIXEL_MAX_SIZE ||
		    grl_image_get_height (image) > LRG_EDITOR_PIXEL_MAX_SIZE)
		{
			g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s is larger than %d pixels", path,
			             LRG_EDITOR_PIXEL_MAX_SIZE);
			return NULL;
		}
		document = lrg_image_document_new_from_image (image);
		lrg_image_document_set_blend_over_clear (document, TRUE);
		lrg_image_layer_set_name (lrg_image_document_get_layer (document, 0), "Layer 1");
		animation = lrg_pixel_animation_new (document);
		palette = lrg_palette_new_from_image (image, IMAGE_COLORS, LRG_PALETTE_EXTRACTION_MEDIAN_CUT);
		if (palette != NULL && lrg_palette_get_n_colors (palette) > 0)
			lrg_pixel_animation_set_palette (animation, palette);
	}
	if (animation == NULL)
		return NULL;
	doc = lrg_pixel_animation_get_document (animation);
	if (lrg_image_document_get_width (doc) > LRG_EDITOR_PIXEL_MAX_SIZE ||
	    lrg_image_document_get_height (doc) > LRG_EDITOR_PIXEL_MAX_SIZE)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s is larger than %d pixels", path,
		             LRG_EDITOR_PIXEL_MAX_SIZE);
		g_object_unref (animation);
		return NULL;
	}
	self = g_object_new (LRG_TYPE_EDITOR_PIXEL_DOCUMENT, NULL);
	adopt (self, animation);
	self->path = g_canonicalize_filename (path, NULL);
	return g_steal_pointer (&self);
}

const gchar *
lrg_editor_pixel_document_get_path (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), NULL);
	return self->path;
}

gboolean
lrg_editor_pixel_document_get_dirty (LrgEditorPixelDocument *self)
{
	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	return self->state != self->saved_state || self->path == NULL;
}

/* PNG through memory, so that a failed write is an error and never half a
 * file over the old one */
static gboolean
write_png (GrlImage     *image,
           const gchar  *path,
           guint         scale,
           GError      **error)
{
	g_autoptr(GrlImage) large = NULL;
	gsize               size = 0;
	guint8             *data;
	gboolean            ok;

	if (scale > 1)
		large = grl_image_scaled_nearest (image, grl_image_get_width (image) * (gint) scale,
		                                  grl_image_get_height (image) * (gint) scale);
	data = grl_image_export_to_memory (large != NULL ? large : image, ".png", &size);
	if (data == NULL || size == 0)
	{
		g_free (data);
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot encode %s", path);
		return FALSE;
	}
	ok = g_file_set_contents (path, (const gchar *) data, (gssize) size, error);
	g_free (data);
	return ok;
}

static gboolean
write_gif (LrgEditorPixelDocument  *self,
           const gchar             *path,
           guint                    scale,
           GError                 **error)
{
	gint                    w = lrg_image_document_get_width (layers_of (self)) * (gint) scale;
	gint                    h = lrg_image_document_get_height (layers_of (self)) * (gint) scale;
	g_autoptr(GrlGifWriter) writer = grl_gif_writer_new (path, w, h, 0, error);
	guint                   f;

	if (writer == NULL)
		return FALSE;
	grl_gif_writer_set_transparency (writer, TRUE, 128);
	for (f = 0; f < lrg_pixel_animation_get_n_frames (self->animation); f++)
	{
		g_autoptr(GrlImage) image = lrg_pixel_animation_flatten_frame (self->animation, f);
		g_autoptr(GrlImage) large = grl_image_scaled_nearest (image, w, h);
		guint               ms = lrg_pixel_animation_get_frame_duration (self->animation, f);

		/* viewers take 0 and 1 for "slow" */
		if (!grl_gif_writer_add_frame (writer, large, (gint) MAX ((ms + 5) / 10, 2u), error))
			return FALSE;
	}
	return grl_gif_writer_close (writer, error);
}

/* what a sheet is made from: the document's own file, the file it was read
 * from */
typedef struct
{
	const gchar *own;
	const gchar *source;
} SheetSource;

static gboolean
uses_file (const gchar *path,
           gpointer     user_data)
{
	const SheetSource *from = user_data;
	g_autofree gchar  *source = from->source != NULL ? g_canonicalize_filename (from->source, NULL) : NULL;

	return g_strcmp0 (path, from->own) == 0 || g_strcmp0 (path, source) == 0;
}

gboolean
lrg_editor_pixel_document_export_sheet (LrgEditorPixelDocument  *self,
                                        const gchar             *path,
                                        const gchar             *source,
                                        gchar                  **out_image,
                                        GError                 **error)
{
	static const gchar *const         endings[] = { ".png", NULL };
	g_autoptr(LrgSpriteSheetBuilder)  builder = NULL;
	g_autoptr(LrgSpriteSheet)         sheet = NULL;
	g_autofree gchar                 *name = NULL;
	g_autofree gchar                 *stem = NULL;
	g_autofree gchar                 *png = NULL;
	g_autofree gchar                 *texture = NULL;
	SheetSource                       from;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!has_ext (path, ".rsprite"))
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s: a sprite sheet is a .rsprite file", path);
		return FALSE;
	}
	builder = lrg_sprite_sheet_builder_new ();
	name = g_path_get_basename (path);
	name[strlen (name) - strlen (".rsprite")] = '\0';
	sheet = lrg_pixel_animation_build_sprite_sheet (self->animation, builder, name, error);
	if (sheet == NULL)
		return FALSE;

	/* nobody named the image, so it must not replace somebody's picture */
	from.own = self->path;
	from.source = source;
	stem = _lrg_sheet_pick_stem (path, endings, uses_file, &from);
	png = g_strconcat (stem, ".png", NULL);
	if (!_lrg_sheet_write_image (lrg_sprite_sheet_builder_get_image (builder), png, error))
		return FALSE;
	texture = g_path_get_basename (png);
	lrg_sprite_sheet_set_texture_path (sheet, texture);
	if (!lrg_sprite_sheet_save_rsprite_to_file (sheet, path, error))
		return FALSE;
	if (out_image != NULL)
		*out_image = g_steal_pointer (&png);
	return TRUE;
}

gboolean
lrg_editor_pixel_document_save (LrgEditorPixelDocument  *self,
                                const gchar             *path,
                                GError                 **error)
{
	g_autofree gchar *target = NULL;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (path == NULL && self->path == NULL)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME, "The picture has no file yet");
		return FALSE;
	}
	target = path != NULL ? g_canonicalize_filename (path, NULL) : g_strdup (self->path);
	if (self->down)
		lrg_editor_pixel_document_release (self, TRUE);
	if (is_aseprite (target))
	{
		if (!lrg_pixel_animation_save_aseprite (self->animation, target, error))
			return FALSE;
	}
	else if (has_ext (target, ".png"))
	{
		g_autoptr(GrlImage) image = NULL;

		if (lrg_pixel_animation_get_n_frames (self->animation) > 1 ||
		    lrg_image_document_get_n_layers (layers_of (self)) > 1)
		{
			g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
			                     "A PNG keeps one layer and one frame: save as .aseprite, or export the PNG");
			return FALSE;
		}
		image = lrg_pixel_animation_flatten_frame (self->animation, 0);
		if (!write_png (image, target, 1, error))
			return FALSE;
	}
	else
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s: pixel art is saved as .aseprite or .png", target);
		return FALSE;
	}
	g_free (self->path);
	self->path = g_steal_pointer (&target);
	self->saved_state = self->state;
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0);
	return TRUE;
}

gboolean
lrg_editor_pixel_document_export (LrgEditorPixelDocument  *self,
                                  const gchar             *path,
                                  guint                    scale,
                                  GError                 **error)
{
	gint size;

	g_return_val_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	size = MAX (lrg_image_document_get_width (layers_of (self)), lrg_image_document_get_height (layers_of (self)));
	if (scale < 1 || scale > 32 || size * (gint) scale > 16384)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		                     "The scale is 1 to 32, for at most 16384 pixels a side");
		return FALSE;
	}
	if (is_aseprite (path))
		return lrg_pixel_animation_save_aseprite (self->animation, path, error);
	if (has_ext (path, ".gif"))
		return write_gif (self, path, scale, error);
	if (has_ext (path, ".rsprite"))
		return lrg_editor_pixel_document_export_sheet (self, path, NULL, NULL, error);
	if (has_ext (path, ".png"))
	{
		g_autoptr(GrlImage) image = lrg_pixel_animation_flatten_frame (
			self->animation, lrg_pixel_animation_get_current_frame (self->animation));

		return write_png (image, path, scale, error);
	}
	g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, "%s is none of .png, .gif, .rsprite and .aseprite", path);
	return FALSE;
}

/* ==========================================================================
 * The documents of an editor
 * ========================================================================== */

static GPtrArray *
documents (LrgEditor *editor)
{
	GPtrArray *all = g_object_get_data (G_OBJECT (editor), DOCUMENTS_KEY);

	if (all == NULL)
	{
		all = g_ptr_array_new_with_free_func (g_object_unref);
		g_object_set_data_full (G_OBJECT (editor), DOCUMENTS_KEY, all, (GDestroyNotify) g_ptr_array_unref);
	}
	return all;
}

LrgEditorPixelDocument *
lrg_editor_pixel_document_find (LrgEditor   *editor,
                                const gchar *path)
{
	GPtrArray        *all;
	g_autofree gchar *full = NULL;
	guint             i;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);

	all = documents (editor);
	if (path == NULL)
		return all->len > 0 ? g_ptr_array_index (all, all->len - 1) : NULL;
	full = g_canonicalize_filename (path, NULL);
	for (i = 0; i < all->len; i++)
	{
		LrgEditorPixelDocument *doc = g_ptr_array_index (all, i);

		if (g_strcmp0 (doc->path, full) != 0)
			continue;
		/* the one used last goes to the end */
		g_ptr_array_add (all, g_object_ref (doc));
		g_ptr_array_remove_index (all, i);
		return doc;
	}
	return NULL;
}

typedef struct
{
	EditorPixelOpened func;
	gpointer          user_data;
} OpenedHook;

void
editor_pixel_documents_set_opened_func (LrgEditor         *editor,
                                        EditorPixelOpened  func,
                                        gpointer           user_data)
{
	OpenedHook *hook = NULL;

	if (func != NULL)
	{
		hook = g_new0 (OpenedHook, 1);
		hook->func = func;
		hook->user_data = user_data;
	}
	g_object_set_data_full (G_OBJECT (editor), OPENED_KEY, hook, g_free);
}

LrgEditorPixelDocument *
lrg_editor_pixel_document_open (LrgEditor    *editor,
                                const gchar  *path,
                                GError      **error)
{
	LrgEditorPixelDocument *doc;
	const OpenedHook       *hook;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);
	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	doc = lrg_editor_pixel_document_find (editor, path);
	if (doc != NULL)
		return doc;
	doc = lrg_editor_pixel_document_new_from_file (path, error);
	if (doc == NULL)
		return NULL;
	g_ptr_array_add (documents (editor), doc);
	hook = (const OpenedHook *) g_object_get_data (G_OBJECT (editor), OPENED_KEY);
	if (hook != NULL)
		hook->func (doc, hook->user_data);
	return doc;
}

GList *
lrg_editor_pixel_document_list (LrgEditor *editor)
{
	GPtrArray *all;
	GList     *out = NULL;
	guint      i;

	g_return_val_if_fail (LRG_IS_EDITOR (editor), NULL);

	all = documents (editor);
	for (i = all->len; i > 0; i--)
		out = g_list_prepend (out, g_ptr_array_index (all, i - 1));
	return out;
}

void
lrg_editor_pixel_document_close (LrgEditor              *editor,
                                 LrgEditorPixelDocument *document)
{
	g_return_if_fail (LRG_IS_EDITOR (editor));
	g_return_if_fail (LRG_IS_EDITOR_PIXEL_DOCUMENT (document));

	g_object_ref (document);
	if (g_ptr_array_remove (documents (editor), document))
		g_signal_emit (document, signals[SIGNAL_CLOSED], 0);
	g_object_unref (document);
}

/* ==========================================================================
 * Autosave
 * ========================================================================== */

/* The picture as .aseprite, through memory like the others. */
static gboolean
write_autosave (LrgEditorPixelDocument  *self,
                const gchar             *path,
                GError                 **error)
{
	g_autoptr(GBytes)  bytes = lrg_pixel_animation_to_aseprite (self->animation, error);
	g_autofree gchar  *dir = g_path_get_dirname (path);

	if (bytes == NULL)
		return FALSE;
	if (g_mkdir_with_parents (dir, 0755) != 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Cannot create %s", dir);
		return FALSE;
	}
	return g_file_set_contents (path, (const gchar *) g_bytes_get_data (bytes, NULL),
	                            (gssize) g_bytes_get_size (bytes), error);
}

gboolean
editor_pixel_documents_autosave (LrgEditor           *editor,
                                 EditorAutosaveMode   mode,
                                 EditorAutosaveName   name,
                                 gpointer             user_data,
                                 GError             **error)
{
	GPtrArray *all = documents (editor);
	gboolean   ok = TRUE;
	guint      i;

	for (i = 0; i < all->len; i++)
	{
		LrgEditorPixelDocument *doc = (LrgEditorPixelDocument *) g_ptr_array_index (all, i);
		g_autofree gchar       *path = doc->path != NULL ? name (doc->path, user_data) : NULL;

		if (path == NULL)
			continue;
		/* what was undone since must not come back */
		if (mode == EDITOR_AUTOSAVE_DROP || !lrg_editor_pixel_document_get_dirty (doc))
		{
			g_unlink (path);
			doc->autosaved_state = 0;
		}
		else if (mode == EDITOR_AUTOSAVE_WRITE && !doc->down && doc->open == NULL && doc->autosaved_state != doc->state)
		{
			if (write_autosave (doc, path, ok ? error : NULL))
				doc->autosaved_state = doc->state;
			else
				ok = FALSE;
		}
	}
	return ok;
}

gboolean
editor_pixel_document_restore (LrgEditorPixelDocument  *self,
                               const gchar             *autosave,
                               GError                 **error)
{
	g_autofree gchar             *contents = NULL;
	g_autoptr(GBytes)             bytes = NULL;
	g_autoptr(LrgPixelAnimation)  animation = NULL;
	gsize                         length = 0;

	if (!g_file_get_contents (autosave, &contents, &length, error))
		return FALSE;
	bytes = g_bytes_new_take (g_steal_pointer (&contents), length);
	animation = lrg_pixel_animation_new_from_aseprite (bytes, error);
	if (animation == NULL || !lrg_editor_pixel_document_begin (self, "Restore Autosave", TRUE, error))
		return FALSE;
	adopt (self, (LrgPixelAnimation *) g_steal_pointer (&animation));
	return lrg_editor_pixel_document_end (self, TRUE);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_editor_pixel_document_finalize (GObject *object)
{
	LrgEditorPixelDocument *self = LRG_EDITOR_PIXEL_DOCUMENT (object);

	g_free (self->path);
	g_clear_object (&self->painter);
	g_clear_object (&self->animation);
	g_queue_free_full (self->undo, step_free);
	g_queue_free_full (self->redo, step_free);
	g_clear_pointer (&self->open, step_free);
	g_free (self->base);
	g_clear_pointer (&self->base_selection, lrg_pixel_selection_free);
	G_OBJECT_CLASS (lrg_editor_pixel_document_parent_class)->finalize (object);
}

static void
lrg_editor_pixel_document_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgEditorPixelDocument *self = LRG_EDITOR_PIXEL_DOCUMENT (object);

	switch (prop_id)
	{
	case PROP_TOOL: g_value_set_enum (value, (gint) self->tool); break;
	case PROP_BRUSH_SIZE: g_value_set_uint (value, self->brush_size); break;
	case PROP_BRUSH_SHAPE: g_value_set_enum (value, (gint) self->brush_shape); break;
	case PROP_MIRROR: g_value_set_flags (value, (guint) self->mirror); break;
	case PROP_PIXEL_PERFECT: g_value_set_boolean (value, self->pixel_perfect); break;
	case PROP_TILE_X: g_value_set_boolean (value, self->tiled[0]); break;
	case PROP_TILE_Y: g_value_set_boolean (value, self->tiled[1]); break;
	case PROP_FILLED: g_value_set_boolean (value, self->filled); break;
	case PROP_CONTIGUOUS: g_value_set_boolean (value, self->contiguous); break;
	case PROP_TOLERANCE: g_value_set_float (value, self->tolerance); break;
	case PROP_ONION_BEFORE: g_value_set_uint (value, self->onion[0]); break;
	case PROP_ONION_AFTER: g_value_set_uint (value, self->onion[1]); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_editor_pixel_document_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgEditorPixelDocument *self = LRG_EDITOR_PIXEL_DOCUMENT (object);

	switch (prop_id)
	{
	case PROP_TOOL: self->tool = (LrgEditorPixelTool) g_value_get_enum (value); break;
	case PROP_BRUSH_SIZE: self->brush_size = g_value_get_uint (value); break;
	case PROP_BRUSH_SHAPE: self->brush_shape = (LrgPixelBrushShape) g_value_get_enum (value); break;
	case PROP_MIRROR: self->mirror = (LrgPixelMirror) g_value_get_flags (value); break;
	case PROP_PIXEL_PERFECT: self->pixel_perfect = g_value_get_boolean (value); break;
	case PROP_TILE_X: self->tiled[0] = g_value_get_boolean (value); break;
	case PROP_TILE_Y: self->tiled[1] = g_value_get_boolean (value); break;
	case PROP_FILLED: self->filled = g_value_get_boolean (value); break;
	case PROP_CONTIGUOUS: self->contiguous = g_value_get_boolean (value); break;
	case PROP_TOLERANCE: self->tolerance = g_value_get_float (value); break;
	case PROP_ONION_BEFORE: self->onion[0] = g_value_get_uint (value); self->serial++; break;
	case PROP_ONION_AFTER: self->onion[1] = g_value_get_uint (value); self->serial++; break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); break;
	}
}

static void
lrg_editor_pixel_document_class_init (LrgEditorPixelDocumentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_editor_pixel_document_finalize;
	object_class->get_property = lrg_editor_pixel_document_get_property;
	object_class->set_property = lrg_editor_pixel_document_set_property;

	/**
	 * LrgEditorPixelDocument:tool:
	 *
	 * What the pointer does.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TOOL] = g_param_spec_enum ("tool", NULL, "Tool", LRG_TYPE_EDITOR_PIXEL_TOOL,
	                                           LRG_EDITOR_PIXEL_TOOL_PENCIL, rw);
	/**
	 * LrgEditorPixelDocument:brush-size:
	 *
	 * Width of the brush in pixels.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BRUSH_SIZE] = g_param_spec_uint ("brush-size", NULL, "Brush size", 1, 256, 1, rw);
	/**
	 * LrgEditorPixelDocument:brush-shape:
	 *
	 * Shape of the brush.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BRUSH_SHAPE] = g_param_spec_enum ("brush-shape", NULL, "Brush shape", LRG_TYPE_PIXEL_BRUSH_SHAPE,
	                                                  LRG_PIXEL_BRUSH_CIRCLE, rw);
	/**
	 * LrgEditorPixelDocument:mirror:
	 *
	 * The axes strokes are repeated across.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MIRROR] = g_param_spec_flags ("mirror", NULL, "Mirror", LRG_TYPE_PIXEL_MIRROR,
	                                              LRG_PIXEL_MIRROR_NONE, rw);
	/**
	 * LrgEditorPixelDocument:pixel-perfect:
	 *
	 * Leave out the corners a freehand line of one pixel makes.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PIXEL_PERFECT] = g_param_spec_boolean ("pixel-perfect", NULL, "Pixel perfect", TRUE, rw);
	/**
	 * LrgEditorPixelDocument:tile-x:
	 *
	 * Strokes leave at one side and come back at the other.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TILE_X] = g_param_spec_boolean ("tile-x", NULL, "Repeat sideways", FALSE, rw);
	/**
	 * LrgEditorPixelDocument:tile-y:
	 *
	 * Strokes leave at the top or bottom and come back at the other end.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TILE_Y] = g_param_spec_boolean ("tile-y", NULL, "Repeat up and down", FALSE, rw);
	/**
	 * LrgEditorPixelDocument:filled:
	 *
	 * Rectangles and ellipses are filled.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FILLED] = g_param_spec_boolean ("filled", NULL, "Filled shapes", FALSE, rw);
	/**
	 * LrgEditorPixelDocument:contiguous:
	 *
	 * Fill and the wand take only what is connected, not every pixel of the
	 * colour.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CONTIGUOUS] = g_param_spec_boolean ("contiguous", NULL, "Connected only", TRUE, rw);
	/**
	 * LrgEditorPixelDocument:tolerance:
	 *
	 * How different a colour fill and the wand still take, 0 to 1.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TOLERANCE] = g_param_spec_float ("tolerance", NULL, "Tolerance", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgEditorPixelDocument:onion-before:
	 *
	 * Earlier frames that show through.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ONION_BEFORE] = g_param_spec_uint ("onion-before", NULL, "Onion skin before", 0, 8, 0, rw);
	/**
	 * LrgEditorPixelDocument:onion-after:
	 *
	 * Later frames that show through.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ONION_AFTER] = g_param_spec_uint ("onion-after", NULL, "Onion skin after", 0, 8, 0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgEditorPixelDocument::changed:
	 * @self: the document
	 *
	 * The picture, the selection, the shown frame, the active layer or the
	 * file changed.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 0);

	/**
	 * LrgEditorPixelDocument::closed:
	 * @self: the document
	 *
	 * The editor forgot the document (lrg_editor_pixel_document_close()).
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_CLOSED] = g_signal_new ("closed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                       G_TYPE_NONE, 0);
}

static void
lrg_editor_pixel_document_init (LrgEditorPixelDocument *self)
{
	static const GrlColor black = { 0, 0, 0, 255 };
	static const GrlColor white = { 255, 255, 255, 255 };

	self->color[0] = black;
	self->color[1] = white;
	self->brush_size = 1;
	self->brush_shape = LRG_PIXEL_BRUSH_CIRCLE;
	self->pixel_perfect = TRUE;
	self->contiguous = TRUE;
	self->undo = g_queue_new ();
	self->redo = g_queue_new ();
}
