/* lrg-pixel-animation.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Cels are kept per frame in a table keyed by the layer object, so layers
 * may be added, removed and moved on the document without telling the
 * animation.  The document's layers hold the current frame; "commit" writes
 * them back to its cels and "show" fills them from another frame's.
 */

#include "config.h"
#include "lrg-pixel-animation-private.h"
#include "lrg-pixelart-private.h"
#include "../imageedit/lrg-image-document-private.h"
#include "../atlas/lrg-sprite-animation.h"

#include <stdlib.h>

typedef struct
{
	GHashTable      *cels;      /* LrgImageLayer (ref) to LrgPixelCel (ref) */
	guint            duration;
	LrgImageHistory *history;   /* undo steps while the frame is not shown */
} Frame;

typedef struct
{
	gchar                *name;
	guint                 first;
	guint                 last;
	LrgPixelTagDirection  direction;
	guint                 repeat;
	GrlColor              color;
} Tag;

typedef struct
{
	gchar  *name;
	GArray *keys;               /* LrgPixelSliceKey, by frame */
} Slice;

struct _LrgPixelAnimation
{
	GObject            parent_instance;

	LrgImageDocument  *document;
	GPtrArray         *frames;
	GPtrArray         *tags;
	GPtrArray         *slices;
	guint              current;
	LrgPalette        *palette;
	LrgPixelColorMode  color_mode;
};

G_DEFINE_TYPE (LrgPixelAnimation, lrg_pixel_animation, G_TYPE_OBJECT)

G_DEFINE_BOXED_TYPE (LrgPixelSliceKey, lrg_pixel_slice_key, lrg_pixel_slice_key_copy,
                     lrg_pixel_slice_key_free)

#define V LRG_PIXELART_ENUM_VALUE
LRG_PIXELART_DEFINE_ENUM (LrgPixelTagDirection, lrg_pixel_tag_direction,
	V (LRG_PIXEL_TAG_FORWARD, "forward")
	V (LRG_PIXEL_TAG_REVERSE, "reverse")
	V (LRG_PIXEL_TAG_PING_PONG, "ping-pong")
	V (LRG_PIXEL_TAG_PING_PONG_REVERSE, "ping-pong-reverse"))

LRG_PIXELART_DEFINE_ENUM (LrgPixelColorMode, lrg_pixel_color_mode,
	V (LRG_PIXEL_COLOR_MODE_RGBA, "rgba")
	V (LRG_PIXEL_COLOR_MODE_GREYSCALE, "greyscale")
	V (LRG_PIXEL_COLOR_MODE_INDEXED, "indexed"))
#undef V

#define GROUP_KEY      "lrg-pixel-layer-group"
#define BACKGROUND_KEY "lrg-pixel-layer-background"

#define FRAME(self, i) ((Frame *) g_ptr_array_index ((self)->frames, (i)))
#define TAG(self, i)   ((Tag *) g_ptr_array_index ((self)->tags, (i)))
#define SLICE(self, i) ((Slice *) g_ptr_array_index ((self)->slices, (i)))

LrgPixelSliceKey *
lrg_pixel_slice_key_copy (const LrgPixelSliceKey *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	return g_memdup2 (self, sizeof *self);
}

void
lrg_pixel_slice_key_free (LrgPixelSliceKey *self)
{
	g_free (self);
}

/* ==========================================================================
 * Cels
 * ========================================================================== */

static LrgPixelCel *
cel_new (void)
{
	LrgPixelCel *cel = g_new0 (LrgPixelCel, 1);

	cel->ref_count = 1;
	cel->opacity = 1.0f;
	return cel;
}

static LrgPixelCel *
cel_ref (LrgPixelCel *cel)
{
	cel->ref_count++;
	return cel;
}

static void
cel_unref (gpointer data)
{
	LrgPixelCel *cel = data;

	if (--cel->ref_count > 0)
		return;
	g_free (cel->pixels);
	g_free (cel);
}

static LrgPixelCel *
cel_copy (const LrgPixelCel *from)
{
	LrgPixelCel *cel = g_memdup2 (from, sizeof *from);

	cel->ref_count = 1;
	if (from->pixels != NULL)
		cel->pixels = g_memdup2 (from->pixels, (gsize) from->w * from->h * 4);
	return cel;
}

/* stores the pixels without their transparent margins */
static void
cel_store (LrgPixelCel  *cel,
           const guint8 *px,
           gint          w,
           gint          h,
           gint          ox,
           gint          oy)
{
	gint x0 = w;
	gint y0 = h;
	gint x1 = -1;
	gint y1 = -1;
	gint x;
	gint y;

	for (y = 0; px != NULL && y < h; y++)
		for (x = 0; x < w; x++)
			if (px[((gsize) y * w + x) * 4 + 3] != 0)
			{
				x0 = MIN (x0, x);
				x1 = MAX (x1, x);
				y0 = MIN (y0, y);
				y1 = MAX (y1, y);
			}
	g_clear_pointer (&cel->pixels, g_free);
	cel->x = cel->y = cel->w = cel->h = 0;
	if (x1 < 0)
		return;
	cel->x = ox + x0;
	cel->y = oy + y0;
	cel->w = x1 - x0 + 1;
	cel->h = y1 - y0 + 1;
	cel->pixels = g_malloc ((gsize) cel->w * cel->h * 4);
	for (y = 0; y < cel->h; y++)
		memcpy (cel->pixels + (gsize) y * cel->w * 4,
		        px + ((gsize) (y0 + y) * w + x0) * 4, (gsize) cel->w * 4);
}

/*
 * The image a layer shows for a cel.  It covers the whole canvas, so there
 * is always something to draw on, and the cel where that hangs over the
 * edge, unless it lies so far away that this would waste memory.
 */
static guint8 *
cel_render (LrgPixelAnimation *self,
            const LrgPixelCel *cel,
            gint              *x,
            gint              *y,
            gint              *w,
            gint              *h)
{
	gint cw = lrg_image_document_get_width (self->document);
	gint ch = lrg_image_document_get_height (self->document);
	guint8 *out;

	*x = 0;
	*y = 0;
	*w = cw;
	*h = ch;
	if (cel != NULL && cel->pixels != NULL)
	{
		gint x0 = MIN (cel->x, 0);
		gint y0 = MIN (cel->y, 0);
		gint x1 = MAX (cel->x + cel->w, cw);
		gint y1 = MAX (cel->y + cel->h, ch);

		gint64 area = (gint64) (x1 - x0) * (y1 - y0);
		gint64 needed = (gint64) cw * ch + (gint64) cel->w * cel->h;

		if (area <= needed * 2 || (area <= needed * 8 && area <= 1024 * 1024))
		{
			*x = x0;
			*y = y0;
			*w = x1 - x0;
			*h = y1 - y0;
		}
	}
	out = g_malloc0 ((gsize) *w * *h * 4);
	if (cel != NULL && cel->pixels != NULL)
	{
		gint left = MAX (cel->x, *x);
		gint right = MIN (cel->x + cel->w, *x + *w);
		gint row;

		for (row = MAX (cel->y, *y); row < MIN (cel->y + cel->h, *y + *h) && right > left; row++)
			memcpy (out + ((gsize) (row - *y) * *w + (left - *x)) * 4,
			        cel->pixels + ((gsize) (row - cel->y) * cel->w + (left - cel->x)) * 4,
			        (gsize) (right - left) * 4);
	}
	return out;
}

static Frame *
frame_new (guint duration)
{
	Frame *frame = g_new0 (Frame, 1);

	frame->cels = g_hash_table_new_full (NULL, NULL, g_object_unref, cel_unref);
	frame->duration = duration;
	return frame;
}

static void
frame_free (gpointer data)
{
	Frame *frame = data;

	g_hash_table_unref (frame->cels);
	_lrg_image_history_free (frame->history);
	g_free (frame);
}

static void
tag_free (gpointer data)
{
	Tag *tag = data;

	g_free (tag->name);
	g_free (tag);
}

static void
slice_free (gpointer data)
{
	Slice *slice = data;

	g_free (slice->name);
	g_array_unref (slice->keys);
	g_free (slice);
}

static LrgPixelCel *
frame_cel (Frame         *frame,
           LrgImageLayer *layer,
           gboolean       create)
{
	LrgPixelCel *cel = g_hash_table_lookup (frame->cels, layer);

	if (cel == NULL && create)
	{
		cel = cel_new ();
		g_hash_table_insert (frame->cels, g_object_ref (layer), cel);
	}
	return cel;
}

static gboolean
is_foreign_layer (gpointer key,
                  gpointer value,
                  gpointer data)
{
	return !g_hash_table_contains (data, key);
}

/* forgets the cels of layers the document has dropped */
static void
frame_drop_foreign (LrgPixelAnimation *self,
                    Frame             *frame)
{
	g_autoptr(GHashTable) layers = g_hash_table_new (NULL, NULL);
	guint i;

	for (i = 0; i < lrg_image_document_get_n_layers (self->document); i++)
		g_hash_table_add (layers, lrg_image_document_get_layer (self->document, i));
	g_hash_table_foreach_remove (frame->cels, is_foreign_layer, layers);
}

void
_lrg_pixel_animation_commit (LrgPixelAnimation *self)
{
	Frame *frame = FRAME (self, self->current);
	guint i;

	for (i = 0; i < lrg_image_document_get_n_layers (self->document); i++)
	{
		LrgImageLayer *layer = lrg_image_document_get_layer (self->document, i);
		GrlImage *image = lrg_image_layer_get_image (layer);
		LrgPixelCel *cel = frame_cel (frame, layer, FALSE);
		const guint8 *px = grl_image_get_pixels (image, NULL);
		g_autofree guint8 *was = NULL;
		gint x;
		gint y;
		gint w;
		gint h;
		gint lx;
		gint ly;

		lrg_image_layer_get_offset (layer, &lx, &ly);
		if (px == NULL)
			continue;
		if (cel != NULL)
			cel->opacity = lrg_image_layer_get_cel_opacity (layer);
		/* untouched layers keep their cel as it is, with anything that lies
		 * too far outside to be shown */
		was = cel_render (self, cel, &x, &y, &w, &h);
		if (x == lx && y == ly && w == grl_image_get_width (image)
		    && h == grl_image_get_height (image) && memcmp (was, px, (gsize) w * h * 4) == 0)
			continue;
		cel = frame_cel (frame, layer, TRUE);
		cel_store (cel, px, grl_image_get_width (image), grl_image_get_height (image), lx, ly);
		cel->opacity = lrg_image_layer_get_cel_opacity (layer);
	}
}

/* fills the document's layers from the current frame */
void
_lrg_pixel_animation_show (LrgPixelAnimation *self)
{
	Frame *frame = FRAME (self, self->current);
	guint i;

	for (i = 0; i < lrg_image_document_get_n_layers (self->document); i++)
	{
		LrgImageLayer *layer = lrg_image_document_get_layer (self->document, i);
		LrgPixelCel *cel = frame_cel (frame, layer, FALSE);
		g_autoptr(GrlImage) image = NULL;
		guint8 *px;
		gint x;
		gint y;
		gint w;
		gint h;

		px = cel_render (self, cel, &x, &y, &w, &h);
		image = _lrg_pixel_image_take (w, h, px);
		lrg_image_layer_set_image (layer, image);
		lrg_image_layer_set_offset (layer, x, y);
		lrg_image_layer_set_cel_opacity (layer, cel != NULL ? cel->opacity : 1.0f);
	}
	lrg_image_document_mark_dirty (self->document);
}

const LrgPixelCel *
_lrg_pixel_animation_peek_cel (LrgPixelAnimation *self,
                               guint              layer,
                               guint              frame)
{
	LrgImageLayer *object = lrg_image_document_get_layer (self->document, layer);

	if (object == NULL || frame >= self->frames->len)
		return NULL;
	return frame_cel (FRAME (self, frame), object, FALSE);
}

void
_lrg_pixel_animation_append_frames (LrgPixelAnimation *self,
                                    guint              n)
{
	for (; n > 0; n--)
		g_ptr_array_add (self->frames, frame_new (100));
}

void
_lrg_pixel_animation_store_cel (LrgPixelAnimation *self,
                                guint              layer,
                                guint              frame,
                                const guint8      *rgba,
                                gint               width,
                                gint               height,
                                gint               x,
                                gint               y,
                                gfloat             opacity,
                                gint               z_index)
{
	LrgPixelCel *cel = cel_new ();

	cel_store (cel, rgba, width, height, x, y);
	cel->opacity = opacity;
	cel->z_index = z_index;
	g_hash_table_insert (FRAME (self, frame)->cels,
	                     g_object_ref (lrg_image_document_get_layer (self->document, layer)), cel);
}

void
_lrg_pixel_animation_share_cel (LrgPixelAnimation *self,
                                guint              layer,
                                guint              frame,
                                guint              source)
{
	LrgImageLayer *object = lrg_image_document_get_layer (self->document, layer);
	LrgPixelCel *cel = frame_cel (FRAME (self, source), object, FALSE);

	if (cel != NULL)
		g_hash_table_insert (FRAME (self, frame)->cels, g_object_ref (object), cel_ref (cel));
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_pixel_animation_finalize (GObject *object)
{
	LrgPixelAnimation *self = LRG_PIXEL_ANIMATION (object);

	g_clear_pointer (&self->frames, g_ptr_array_unref);
	g_clear_pointer (&self->tags, g_ptr_array_unref);
	g_clear_pointer (&self->slices, g_ptr_array_unref);
	g_clear_object (&self->palette);
	g_clear_object (&self->document);

	G_OBJECT_CLASS (lrg_pixel_animation_parent_class)->finalize (object);
}

static void
lrg_pixel_animation_class_init (LrgPixelAnimationClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_pixel_animation_finalize;
}

static void
lrg_pixel_animation_init (LrgPixelAnimation *self)
{
	self->frames = g_ptr_array_new_with_free_func (frame_free);
	self->tags = g_ptr_array_new_with_free_func (tag_free);
	self->slices = g_ptr_array_new_with_free_func (slice_free);
	g_ptr_array_add (self->frames, frame_new (100));
}

LrgPixelAnimation *
lrg_pixel_animation_new (LrgImageDocument *document)
{
	LrgPixelAnimation *self;

	g_return_val_if_fail (LRG_IS_IMAGE_DOCUMENT (document), NULL);

	self = g_object_new (LRG_TYPE_PIXEL_ANIMATION, NULL);
	self->document = g_object_ref (document);
	return self;
}

LrgImageDocument *
lrg_pixel_animation_get_document (LrgPixelAnimation *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);
	return self->document;
}

/* ==========================================================================
 * Frames
 * ========================================================================== */

guint
lrg_pixel_animation_get_n_frames (LrgPixelAnimation *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), 0);
	return self->frames->len;
}

guint
lrg_pixel_animation_get_current_frame (LrgPixelAnimation *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), 0);
	return self->current;
}

gboolean
lrg_pixel_animation_set_current_frame (LrgPixelAnimation *self,
                                       guint              frame)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);

	if (frame >= self->frames->len)
		return FALSE;
	if (frame == self->current)
		return TRUE;
	_lrg_pixel_animation_commit (self);
	FRAME (self, self->current)->history = _lrg_image_document_steal_history (self->document);
	self->current = frame;
	frame_drop_foreign (self, FRAME (self, frame));
	_lrg_pixel_animation_show (self);
	_lrg_image_document_take_history (self->document,
	                                  g_steal_pointer (&FRAME (self, frame)->history));
	return TRUE;
}

gint
lrg_pixel_animation_add_frame (LrgPixelAnimation *self,
                               gint               position,
                               gint               source,
                               gboolean           linked)
{
	Frame *frame;
	guint at;
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), -1);

	if (source >= (gint) self->frames->len)
		return -1;
	at = position < 0 || position > (gint) self->frames->len ? self->frames->len : (guint) position;
	_lrg_pixel_animation_commit (self);
	frame = frame_new (source >= 0 ? FRAME (self, source)->duration : 100);
	if (source >= 0)
	{
		GHashTableIter iter;
		gpointer layer;
		gpointer cel;

		g_hash_table_iter_init (&iter, FRAME (self, source)->cels);
		while (g_hash_table_iter_next (&iter, &layer, &cel))
			g_hash_table_insert (frame->cels, g_object_ref (layer),
			                     linked ? cel_ref (cel) : cel_copy (cel));
	}
	g_ptr_array_insert (self->frames, (gint) at, frame);
	if (at <= self->current)
		self->current++;
	for (i = 0; i < self->tags->len; i++)
	{
		if (TAG (self, i)->first >= at)
			TAG (self, i)->first++;
		if (TAG (self, i)->last >= at)
			TAG (self, i)->last++;
	}
	for (i = 0; i < self->slices->len; i++)
	{
		GArray *keys = SLICE (self, i)->keys;
		guint k;

		for (k = 0; k < keys->len; k++)
			if (g_array_index (keys, LrgPixelSliceKey, k).frame >= MAX (at, 1))
				g_array_index (keys, LrgPixelSliceKey, k).frame++;
	}
	return (gint) at;
}

gboolean
lrg_pixel_animation_remove_frame (LrgPixelAnimation *self,
                                  guint              frame)
{
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);

	if (frame >= self->frames->len || self->frames->len < 2)
		return FALSE;
	if (frame == self->current)
		lrg_pixel_animation_set_current_frame (self, frame > 0 ? frame - 1 : 1);
	g_ptr_array_remove_index (self->frames, frame);
	if (self->current > frame)
		self->current--;
	for (i = self->tags->len; i > 0; i--)
	{
		Tag *tag = TAG (self, i - 1);

		if (tag->first == frame && tag->last == frame)
		{
			g_ptr_array_remove_index (self->tags, i - 1);
			continue;
		}
		if (tag->first > frame)
			tag->first--;
		if (tag->last >= frame)
			tag->last--;
	}
	for (i = 0; i < self->slices->len; i++)
	{
		GArray *keys = SLICE (self, i)->keys;
		guint k;

		for (k = keys->len; k > 0; k--)
		{
			LrgPixelSliceKey *key = &g_array_index (keys, LrgPixelSliceKey, k - 1);

			/* the value moves to the next frame unless that has its own */
			if (key->frame > frame)
				key->frame--;
			if (k < keys->len
			    && g_array_index (keys, LrgPixelSliceKey, k).frame == key->frame)
				g_array_remove_index (keys, k - 1);
			else if (key->frame >= self->frames->len)
				g_array_remove_index (keys, k - 1);
		}
	}
	return TRUE;
}

gboolean
lrg_pixel_animation_move_frame (LrgPixelAnimation *self,
                                guint              from,
                                guint              to)
{
	Frame *shown;
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);

	if (from >= self->frames->len || to >= self->frames->len)
		return FALSE;
	shown = FRAME (self, self->current);
	g_ptr_array_insert (self->frames, (gint) to, g_ptr_array_steal_index (self->frames, from));
	for (i = 0; i < self->frames->len; i++)
		if (FRAME (self, i) == shown)
			self->current = i;
	return TRUE;
}

guint
lrg_pixel_animation_get_frame_duration (LrgPixelAnimation *self,
                                        guint              frame)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), 0);
	return frame < self->frames->len ? FRAME (self, frame)->duration : 0;
}

void
lrg_pixel_animation_set_frame_duration (LrgPixelAnimation *self,
                                        guint              frame,
                                        guint              milliseconds)
{
	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));
	g_return_if_fail (frame < self->frames->len);
	FRAME (self, frame)->duration = CLAMP (milliseconds, 1, 65535);
}

static gint
move_position (gint at,
               gint by)
{
	return (gint) CLAMP ((gint64) at + by, -LRG_PIXEL_MAX_POSITION, LRG_PIXEL_MAX_POSITION);
}

void
lrg_pixel_animation_resize_canvas (LrgPixelAnimation *self,
                                   gint               width,
                                   gint               height,
                                   gint               offset_x,
                                   gint               offset_y)
{
	g_autoptr(GHashTable) moved = NULL;
	guint i;
	guint k;

	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));
	g_return_if_fail (width > 0 && height > 0);

	_lrg_pixel_animation_commit (self);
	moved = g_hash_table_new (NULL, NULL);
	for (i = 0; i < self->frames->len; i++)
	{
		GHashTableIter iter;
		gpointer value;

		g_clear_pointer (&FRAME (self, i)->history, _lrg_image_history_free);
		g_hash_table_iter_init (&iter, FRAME (self, i)->cels);
		while (g_hash_table_iter_next (&iter, NULL, &value))
		{
			LrgPixelCel *cel = value;

			/* a shared cel moves once */
			if (g_hash_table_add (moved, cel))
			{
				cel->x = move_position (cel->x, offset_x);
				cel->y = move_position (cel->y, offset_y);
			}
		}
	}
	for (i = 0; i < self->slices->len; i++)
		for (k = 0; k < SLICE (self, i)->keys->len; k++)
		{
			LrgPixelSliceKey *key = &g_array_index (SLICE (self, i)->keys, LrgPixelSliceKey, k);

			key->x = move_position (key->x, offset_x);
			key->y = move_position (key->y, offset_y);
		}
	_lrg_image_document_set_canvas_size (self->document, width, height);
	_lrg_image_document_take_history (self->document, NULL);
	_lrg_pixel_animation_show (self);
}

/* ==========================================================================
 * Cel access
 * ========================================================================== */

GrlImage *
lrg_pixel_animation_get_cel_image (LrgPixelAnimation *self,
                                   guint              layer,
                                   guint              frame,
                                   gint              *x,
                                   gint              *y)
{
	const LrgPixelCel *cel;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);

	_lrg_pixel_animation_commit (self);
	cel = _lrg_pixel_animation_peek_cel (self, layer, frame);
	if (x != NULL)
		*x = cel != NULL ? cel->x : 0;
	if (y != NULL)
		*y = cel != NULL ? cel->y : 0;
	if (cel == NULL || cel->pixels == NULL)
		return NULL;
	return grl_image_new_from_pixels (cel->w, cel->h, GRL_PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
	                                  cel->pixels);
}

gboolean
lrg_pixel_animation_set_cel_image (LrgPixelAnimation *self,
                                   guint              layer,
                                   guint              frame,
                                   GrlImage          *image,
                                   gint               x,
                                   gint               y)
{
	LrgImageLayer *object;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);
	g_return_val_if_fail (image == NULL || GRL_IS_IMAGE (image), FALSE);

	object = lrg_image_document_get_layer (self->document, layer);
	if (object == NULL || frame >= self->frames->len)
		return FALSE;
	_lrg_pixel_animation_commit (self);
	cel_store (frame_cel (FRAME (self, frame), object, TRUE),
	           image != NULL ? grl_image_get_pixels (image, NULL) : NULL,
	           image != NULL ? grl_image_get_width (image) : 0,
	           image != NULL ? grl_image_get_height (image) : 0,
	           CLAMP (x, -65536, 65536), CLAMP (y, -65536, 65536));
	_lrg_pixel_animation_show (self);
	return TRUE;
}

gboolean
lrg_pixel_animation_link_cel (LrgPixelAnimation *self,
                              guint              layer,
                              guint              frame,
                              guint              source)
{
	LrgImageLayer *object;
	LrgPixelCel *cel;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);

	object = lrg_image_document_get_layer (self->document, layer);
	if (object == NULL || frame >= self->frames->len || source >= self->frames->len)
		return FALSE;
	_lrg_pixel_animation_commit (self);
	cel = frame_cel (FRAME (self, source), object, FALSE);
	if (cel == NULL)
		return FALSE;
	if (frame == source)
		return TRUE;
	g_hash_table_insert (FRAME (self, frame)->cels, g_object_ref (object), cel_ref (cel));
	_lrg_pixel_animation_show (self);
	return TRUE;
}

gboolean
lrg_pixel_animation_unlink_cel (LrgPixelAnimation *self,
                                guint              layer,
                                guint              frame)
{
	LrgImageLayer *object;
	LrgPixelCel *cel;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);

	object = lrg_image_document_get_layer (self->document, layer);
	if (object == NULL || frame >= self->frames->len)
		return FALSE;
	_lrg_pixel_animation_commit (self);
	cel = frame_cel (FRAME (self, frame), object, FALSE);
	if (cel == NULL || cel->ref_count < 2)
		return FALSE;
	g_hash_table_insert (FRAME (self, frame)->cels, g_object_ref (object), cel_copy (cel));
	return TRUE;
}

gint
lrg_pixel_animation_get_cel_link (LrgPixelAnimation *self,
                                  guint              layer,
                                  guint              frame)
{
	const LrgPixelCel *cel;
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), -1);

	_lrg_pixel_animation_commit (self);
	cel = _lrg_pixel_animation_peek_cel (self, layer, frame);
	if (cel == NULL || cel->pixels == NULL)
		return -1;
	for (i = 0; i < frame; i++)
		if (_lrg_pixel_animation_peek_cel (self, layer, i) == cel)
			return (gint) i;
	return (gint) frame;
}

gfloat
lrg_pixel_animation_get_cel_opacity (LrgPixelAnimation *self,
                                     guint              layer,
                                     guint              frame)
{
	const LrgPixelCel *cel;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), 1.0f);

	_lrg_pixel_animation_commit (self);
	cel = _lrg_pixel_animation_peek_cel (self, layer, frame);
	return cel != NULL ? cel->opacity : 1.0f;
}

void
lrg_pixel_animation_set_cel_opacity (LrgPixelAnimation *self,
                                     guint              layer,
                                     guint              frame,
                                     gfloat             opacity)
{
	LrgPixelCel *cel;

	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));

	_lrg_pixel_animation_commit (self);
	cel = (LrgPixelCel *) _lrg_pixel_animation_peek_cel (self, layer, frame);
	if (cel == NULL)
		return;
	cel->opacity = CLAMP (opacity, 0.0f, 1.0f);
	_lrg_pixel_animation_show (self);
}

gint
lrg_pixel_animation_get_cel_z_index (LrgPixelAnimation *self,
                                     guint              layer,
                                     guint              frame)
{
	const LrgPixelCel *cel;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), 0);

	_lrg_pixel_animation_commit (self);
	cel = _lrg_pixel_animation_peek_cel (self, layer, frame);
	return cel != NULL ? cel->z_index : 0;
}

void
lrg_pixel_animation_set_cel_z_index (LrgPixelAnimation *self,
                                     guint              layer,
                                     guint              frame,
                                     gint               z_index)
{
	LrgPixelCel *cel;

	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));

	_lrg_pixel_animation_commit (self);
	cel = (LrgPixelCel *) _lrg_pixel_animation_peek_cel (self, layer, frame);
	if (cel != NULL)
		cel->z_index = CLAMP (z_index, G_MININT16, G_MAXINT16);
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

typedef struct
{
	gint               order;
	gint               z;
	guint              layer;
	const LrgPixelCel *cel;
} DrawItem;

static int
draw_item_compare (const void *pa,
                   const void *pb)
{
	const DrawItem *a = pa;
	const DrawItem *b = pb;

	if (a->order != b->order)
		return a->order < b->order ? -1 : 1;
	if (a->z != b->z)
		return a->z < b->z ? -1 : 1;
	return a->layer < b->layer ? -1 : 1;
}

/* draws a frame onto DST (canvas size); commit first */
static void
draw_frame (LrgPixelAnimation *self,
            guint              frame,
            guint8            *dst)
{
	g_autofree DrawItem *items = NULL;
	guint n_layers = lrg_image_document_get_n_layers (self->document);
	guint n = 0;
	guint i;

	items = g_new0 (DrawItem, MAX (n_layers, 1));
	for (i = 0; i < n_layers; i++)
	{
		const LrgPixelCel *cel = _lrg_pixel_animation_peek_cel (self, i, frame);

		if (cel == NULL || cel->pixels == NULL
		    || !lrg_image_layer_get_visible (lrg_image_document_get_layer (self->document, i)))
			continue;
		items[n].layer = i;
		items[n].z = cel->z_index;
		items[n].order = (gint) i + cel->z_index;
		items[n++].cel = cel;
	}
	qsort (items, n, sizeof (DrawItem), draw_item_compare);
	for (i = 0; i < n; i++)
	{
		LrgImageLayer *layer = lrg_image_document_get_layer (self->document, items[i].layer);
		const LrgPixelCel *cel = items[i].cel;

		_lrg_image_composite (dst, lrg_image_document_get_width (self->document),
		                      lrg_image_document_get_height (self->document),
		                      cel->pixels, cel->w, cel->h, cel->x, cel->y,
		                      (gint) lrg_image_layer_get_blend_mode (layer),
		                      (guint) (lrg_image_layer_get_opacity (layer) * cel->opacity
		                               * 255.0f + 0.5f),
		                      lrg_image_document_get_blend_over_clear (self->document));
	}
}

GrlImage *
lrg_pixel_animation_flatten_frame (LrgPixelAnimation *self,
                                   guint              frame)
{
	guint8 *out;
	gint w;
	gint h;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);

	if (frame >= self->frames->len)
		return NULL;
	_lrg_pixel_animation_commit (self);
	w = lrg_image_document_get_width (self->document);
	h = lrg_image_document_get_height (self->document);
	out = g_malloc0 ((gsize) w * h * 4);
	draw_frame (self, frame, out);
	return _lrg_pixel_image_take (w, h, out);
}

static void
draw_ghost (LrgPixelAnimation *self,
            guint              frame,
            guint8            *dst,
            gfloat             opacity,
            const GrlColor    *tint)
{
	gint w = lrg_image_document_get_width (self->document);
	gint h = lrg_image_document_get_height (self->document);
	g_autofree guint8 *ghost = g_malloc0 ((gsize) w * h * 4);
	gsize i;

	draw_frame (self, frame, ghost);
	for (i = 0; tint != NULL && i < (gsize) w * h; i++)
	{
		guint8 *p = ghost + i * 4;

		/* two thirds tint: the shape reads, its shading stays visible */
		p[0] = (guint8) ((p[0] + 2 * tint->r) / 3);
		p[1] = (guint8) ((p[1] + 2 * tint->g) / 3);
		p[2] = (guint8) ((p[2] + 2 * tint->b) / 3);
	}
	_lrg_image_composite (dst, w, h, ghost, w, h, 0, 0, GRL_IMAGE_BLEND_OVER,
	                      (guint) (CLAMP (opacity, 0.0f, 1.0f) * 255.0f + 0.5f), FALSE);
}

GrlImage *
lrg_pixel_animation_render_onion_skin (LrgPixelAnimation *self,
                                       guint              frame,
                                       guint              before,
                                       guint              after,
                                       gfloat             opacity,
                                       const GrlColor    *before_tint,
                                       const GrlColor    *after_tint)
{
	g_autofree guint8 *top = NULL;
	guint8 *out;
	guint i;
	gint w;
	gint h;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);

	if (frame >= self->frames->len)
		return NULL;
	_lrg_pixel_animation_commit (self);
	before = MIN (before, frame);
	after = MIN (after, self->frames->len - 1 - frame);
	w = lrg_image_document_get_width (self->document);
	h = lrg_image_document_get_height (self->document);
	out = g_malloc0 ((gsize) w * h * 4);
	/* far frames first */
	for (i = MAX (before, after); i > 0; i--)
	{
		if (i <= after)
			draw_ghost (self, frame + i, out,
			            opacity * (gfloat) (after + 1 - i) / (gfloat) after, after_tint);
		if (i <= before)
			draw_ghost (self, frame - i, out,
			            opacity * (gfloat) (before + 1 - i) / (gfloat) before, before_tint);
	}
	top = g_malloc0 ((gsize) w * h * 4);
	draw_frame (self, frame, top);
	_lrg_image_composite (out, w, h, top, w, h, 0, 0, GRL_IMAGE_BLEND_OVER, 255, FALSE);
	return _lrg_pixel_image_take (w, h, out);
}

static void
add_clip (LrgPixelAnimation    *self,
          LrgSpriteSheet       *sheet,
          const gchar          *name,
          guint                 first,
          guint                 last,
          LrgPixelTagDirection  direction,
          guint                 repeat)
{
	g_autoptr(LrgSpriteAnimation) clip = lrg_sprite_animation_new (name);
	gboolean reverse = direction == LRG_PIXEL_TAG_REVERSE
	                   || direction == LRG_PIXEL_TAG_PING_PONG_REVERSE;
	gboolean ping_pong = direction >= LRG_PIXEL_TAG_PING_PONG;
	guint n = last - first + 1;
	guint rounds = MAX (repeat, 1);
	guint round;
	guint i;

	/* A clip that ends plays its frames once, so the repeats are written out.
	 * Of a ping-pong each repeat is one direction, without its first frame,
	 * which has just been shown. */
	if ((guint64) rounds * n > 4096)
		rounds = 1;
	for (round = 0; round < rounds; round++)
		for (i = ping_pong && round > 0 && n > 1 ? 1 : 0; i < n; i++)
		{
			gboolean back = reverse != (ping_pong && round % 2 == 1);
			guint frame = back ? last - i : first + i;

			lrg_sprite_animation_add_frame (clip, frame,
			                                (gfloat) FRAME (self, frame)->duration / 1000.0f);
		}
	lrg_sprite_animation_set_loop_mode (clip, repeat > 0 && rounds == repeat ? LRG_SPRITE_LOOP_ONCE
	                                          : (ping_pong ? LRG_SPRITE_LOOP_PING_PONG
	                                                       : LRG_SPRITE_LOOP_LOOP));
	lrg_sprite_sheet_add_clip (sheet, clip);
}

LrgSpriteSheet *
lrg_pixel_animation_build_sprite_sheet (LrgPixelAnimation      *self,
                                        LrgSpriteSheetBuilder  *builder,
                                        const gchar            *name,
                                        GError                **error)
{
	LrgSpriteSheet *sheet;
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);
	g_return_val_if_fail (LRG_IS_SPRITE_SHEET_BUILDER (builder), NULL);
	g_return_val_if_fail (lrg_sprite_sheet_builder_get_n_frames (builder) == 0, NULL);
	g_return_val_if_fail (name != NULL, NULL);

	for (i = 0; i < self->frames->len; i++)
	{
		g_autoptr(GrlImage) image = lrg_pixel_animation_flatten_frame (self, i);

		lrg_sprite_sheet_builder_add_frame_image (builder, image);
	}
	sheet = lrg_sprite_sheet_builder_build (builder, name, error);
	if (sheet == NULL)
		return NULL;
	for (i = 0; i < self->tags->len; i++)
	{
		const Tag *tag = TAG (self, i);

		add_clip (self, sheet, tag->name, tag->first, tag->last, tag->direction, tag->repeat);
	}
	if (self->tags->len == 0)
		add_clip (self, sheet, "default", 0, self->frames->len - 1, LRG_PIXEL_TAG_FORWARD, 0);
	return sheet;
}

/* ==========================================================================
 * Tags
 * ========================================================================== */

gint
lrg_pixel_animation_add_tag (LrgPixelAnimation    *self,
                             const gchar          *name,
                             guint                 first,
                             guint                 last,
                             LrgPixelTagDirection  direction,
                             guint                 repeat)
{
	Tag *tag;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), -1);
	g_return_val_if_fail (name != NULL, -1);

	if (first > last || last >= self->frames->len)
		return -1;
	tag = g_new0 (Tag, 1);
	tag->name = g_strdup (name);
	tag->first = first;
	tag->last = last;
	tag->direction = MIN ((guint) direction, LRG_PIXEL_TAG_PING_PONG_REVERSE);
	tag->repeat = MIN (repeat, 65535);
	tag->color.a = 255;
	g_ptr_array_add (self->tags, tag);
	return (gint) self->tags->len - 1;
}

guint
lrg_pixel_animation_get_n_tags (LrgPixelAnimation *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), 0);
	return self->tags->len;
}

gint
lrg_pixel_animation_find_tag (LrgPixelAnimation *self,
                              const gchar       *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), -1);
	g_return_val_if_fail (name != NULL, -1);

	for (i = 0; i < self->tags->len; i++)
		if (g_str_equal (TAG (self, i)->name, name))
			return (gint) i;
	return -1;
}

const gchar *
lrg_pixel_animation_get_tag (LrgPixelAnimation    *self,
                             guint                 tag,
                             guint                *first,
                             guint                *last,
                             LrgPixelTagDirection *direction,
                             guint                *repeat)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);

	if (tag >= self->tags->len)
		return NULL;
	if (first != NULL)
		*first = TAG (self, tag)->first;
	if (last != NULL)
		*last = TAG (self, tag)->last;
	if (direction != NULL)
		*direction = TAG (self, tag)->direction;
	if (repeat != NULL)
		*repeat = TAG (self, tag)->repeat;
	return TAG (self, tag)->name;
}

gboolean
lrg_pixel_animation_get_tag_color (LrgPixelAnimation *self,
                                   guint              tag,
                                   GrlColor          *out_color)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);
	g_return_val_if_fail (out_color != NULL, FALSE);

	if (tag >= self->tags->len)
		return FALSE;
	*out_color = TAG (self, tag)->color;
	return TRUE;
}

void
lrg_pixel_animation_set_tag_color (LrgPixelAnimation *self,
                                   guint              tag,
                                   const GrlColor    *color)
{
	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));
	g_return_if_fail (tag < self->tags->len);
	g_return_if_fail (color != NULL);
	TAG (self, tag)->color = *color;
}

guint *
lrg_pixel_animation_get_tag_frames (LrgPixelAnimation *self,
                                    guint              tag,
                                    guint             *n_frames)
{
	const Tag *t;
	guint *frames;
	gboolean reverse;
	guint n;
	guint count;
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);
	g_return_val_if_fail (n_frames != NULL, NULL);

	*n_frames = 0;
	if (tag >= self->tags->len)
		return NULL;
	t = TAG (self, tag);
	reverse = t->direction == LRG_PIXEL_TAG_REVERSE
	          || t->direction == LRG_PIXEL_TAG_PING_PONG_REVERSE;
	n = t->last - t->first + 1;
	count = t->direction >= LRG_PIXEL_TAG_PING_PONG && n > 2 ? n * 2 - 2 : n;
	frames = g_new (guint, count);
	for (i = 0; i < count; i++)
	{
		guint step = i < n ? i : count - i;

		frames[i] = reverse ? t->last - step : t->first + step;
	}
	*n_frames = count;
	return frames;
}

gboolean
lrg_pixel_animation_remove_tag (LrgPixelAnimation *self,
                                guint              tag)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);

	if (tag >= self->tags->len)
		return FALSE;
	g_ptr_array_remove_index (self->tags, tag);
	return TRUE;
}

/* ==========================================================================
 * Slices
 * ========================================================================== */

/* keeps a slice where it can be computed with and written to a file */
static LrgPixelSliceKey
sane_slice_key (const LrgPixelSliceKey *key)
{
	LrgPixelSliceKey sane = *key;

	sane.x = move_position (key->x, 0);
	sane.y = move_position (key->y, 0);
	sane.width = CLAMP (key->width, 0, LRG_PIXEL_MAX_POSITION);
	sane.height = CLAMP (key->height, 0, LRG_PIXEL_MAX_POSITION);
	sane.center_width = CLAMP (key->center_width, 0, LRG_PIXEL_MAX_POSITION);
	sane.center_height = CLAMP (key->center_height, 0, LRG_PIXEL_MAX_POSITION);
	return sane;
}

gint
lrg_pixel_animation_add_slice (LrgPixelAnimation      *self,
                               const gchar            *name,
                               const LrgPixelSliceKey *key)
{
	LrgPixelSliceKey first;
	Slice *slice;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), -1);
	g_return_val_if_fail (name != NULL && key != NULL, -1);

	first = sane_slice_key (key);
	first.frame = 0;
	slice = g_new0 (Slice, 1);
	slice->name = g_strdup (name);
	slice->keys = g_array_new (FALSE, FALSE, sizeof (LrgPixelSliceKey));
	g_array_append_val (slice->keys, first);
	g_ptr_array_add (self->slices, slice);
	return (gint) self->slices->len - 1;
}

void
lrg_pixel_animation_set_slice_key (LrgPixelAnimation      *self,
                                   guint                   slice,
                                   const LrgPixelSliceKey *key)
{
	LrgPixelSliceKey sane;
	GArray *keys;
	guint i;

	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));
	g_return_if_fail (slice < self->slices->len);
	g_return_if_fail (key != NULL);

	sane = sane_slice_key (key);
	keys = SLICE (self, slice)->keys;
	/* from the end: files list the keys in order */
	for (i = keys->len; i > 0; i--)
	{
		LrgPixelSliceKey *old = &g_array_index (keys, LrgPixelSliceKey, i - 1);

		if (old->frame == key->frame)
		{
			*old = sane;
			return;
		}
		if (old->frame < key->frame)
			break;
	}
	g_array_insert_val (keys, i, sane);
}

guint
lrg_pixel_animation_get_n_slices (LrgPixelAnimation *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), 0);
	return self->slices->len;
}

const gchar *
lrg_pixel_animation_get_slice_name (LrgPixelAnimation *self,
                                    guint              slice)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);
	return slice < self->slices->len ? SLICE (self, slice)->name : NULL;
}

gboolean
lrg_pixel_animation_get_slice (LrgPixelAnimation *self,
                               guint              slice,
                               guint              frame,
                               LrgPixelSliceKey  *out_key)
{
	gboolean found = FALSE;
	GArray *keys;
	guint i;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);
	g_return_val_if_fail (out_key != NULL, FALSE);

	memset (out_key, 0, sizeof *out_key);
	if (slice >= self->slices->len)
		return FALSE;
	keys = SLICE (self, slice)->keys;
	for (i = 0; i < keys->len && g_array_index (keys, LrgPixelSliceKey, i).frame <= frame; i++)
	{
		*out_key = g_array_index (keys, LrgPixelSliceKey, i);
		found = TRUE;
	}
	/* an empty rectangle ends the slice */
	return found && out_key->width > 0 && out_key->height > 0;
}

const LrgPixelSliceKey *
_lrg_pixel_animation_peek_slice_keys (LrgPixelAnimation *self,
                                      guint              slice,
                                      guint             *n)
{
	*n = SLICE (self, slice)->keys->len;
	return (const LrgPixelSliceKey *) (gpointer) SLICE (self, slice)->keys->data;
}

gboolean
lrg_pixel_animation_remove_slice (LrgPixelAnimation *self,
                                  guint              slice)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), FALSE);

	if (slice >= self->slices->len)
		return FALSE;
	g_ptr_array_remove_index (self->slices, slice);
	return TRUE;
}

/* ==========================================================================
 * File properties
 * ========================================================================== */

LrgPalette *
lrg_pixel_animation_get_palette (LrgPixelAnimation *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);
	return self->palette;
}

void
lrg_pixel_animation_set_palette (LrgPixelAnimation *self,
                                 LrgPalette        *palette)
{
	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));
	g_return_if_fail (palette == NULL || LRG_IS_PALETTE (palette));
	g_set_object (&self->palette, palette);
}

LrgPixelColorMode
lrg_pixel_animation_get_color_mode (LrgPixelAnimation *self)
{
	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), LRG_PIXEL_COLOR_MODE_RGBA);
	return self->color_mode;
}

void
lrg_pixel_animation_set_color_mode (LrgPixelAnimation *self,
                                    LrgPixelColorMode  mode)
{
	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));
	self->color_mode = mode;
}

const gchar *
lrg_pixel_animation_get_layer_group (LrgPixelAnimation *self,
                                     guint              layer)
{
	LrgImageLayer *object;

	g_return_val_if_fail (LRG_IS_PIXEL_ANIMATION (self), NULL);

	object = lrg_image_document_get_layer (self->document, layer);
	return object != NULL ? g_object_get_data (G_OBJECT (object), GROUP_KEY) : NULL;
}

void
lrg_pixel_animation_set_layer_group (LrgPixelAnimation *self,
                                     guint              layer,
                                     const gchar       *path)
{
	LrgImageLayer *object;

	g_return_if_fail (LRG_IS_PIXEL_ANIMATION (self));

	object = lrg_image_document_get_layer (self->document, layer);
	g_return_if_fail (object != NULL);
	g_object_set_data_full (G_OBJECT (object), GROUP_KEY,
	                        path != NULL && *path != '\0' ? g_strdup (path) : NULL, g_free);
}

void
_lrg_pixel_animation_set_background (LrgPixelAnimation *self,
                                     guint              layer)
{
	g_object_set_data (G_OBJECT (lrg_image_document_get_layer (self->document, layer)),
	                   BACKGROUND_KEY, GINT_TO_POINTER (1));
}

gboolean
_lrg_pixel_animation_get_background (LrgPixelAnimation *self,
                                     guint              layer)
{
	return g_object_get_data (G_OBJECT (lrg_image_document_get_layer (self->document, layer)),
	                          BACKGROUND_KEY) != NULL;
}
