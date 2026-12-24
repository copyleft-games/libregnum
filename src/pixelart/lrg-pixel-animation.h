/* lrg-pixel-animation.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPixelAnimation: frames, tags and slices on top of an LrgImageDocument,
 * with linked cels and onion skins.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../imageedit/lrg-image-document.h"
#include "../atlas/lrg-sprite-sheet-builder.h"
#include "lrg-palette.h"

G_BEGIN_DECLS

/**
 * LrgPixelTagDirection:
 * @LRG_PIXEL_TAG_FORWARD: first frame to last
 * @LRG_PIXEL_TAG_REVERSE: last frame to first
 * @LRG_PIXEL_TAG_PING_PONG: forward, then backward
 * @LRG_PIXEL_TAG_PING_PONG_REVERSE: backward, then forward
 *
 * How the frames of a tag play.  The end frames of a ping-pong are not
 * doubled.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_TAG_FORWARD,
	LRG_PIXEL_TAG_REVERSE,
	LRG_PIXEL_TAG_PING_PONG,
	LRG_PIXEL_TAG_PING_PONG_REVERSE
} LrgPixelTagDirection;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_tag_direction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_TAG_DIRECTION (lrg_pixel_tag_direction_get_type ())

/**
 * LrgPixelColorMode:
 * @LRG_PIXEL_COLOR_MODE_RGBA: full colour
 * @LRG_PIXEL_COLOR_MODE_GREYSCALE: grey and alpha
 * @LRG_PIXEL_COLOR_MODE_INDEXED: indices into the palette
 *
 * How pixels are stored in a file.  In memory they are always RGBA8.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_COLOR_MODE_RGBA,
	LRG_PIXEL_COLOR_MODE_GREYSCALE,
	LRG_PIXEL_COLOR_MODE_INDEXED
} LrgPixelColorMode;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_color_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_COLOR_MODE (lrg_pixel_color_mode_get_type ())

/**
 * LrgPixelSliceKey:
 * @frame: first frame the values apply to
 * @x: left column
 * @y: top row
 * @width: width
 * @height: height
 * @has_center: whether the nine-slice centre is set
 * @center_x: left column of the centre, relative to @x
 * @center_y: top row of the centre, relative to @y
 * @center_width: width of the centre
 * @center_height: height of the centre
 * @has_pivot: whether the pivot is set
 * @pivot_x: pivot column, relative to @x
 * @pivot_y: pivot row, relative to @y
 *
 * Where a slice (a named rectangle) is from one frame on.
 *
 * Since: 0.34
 */
typedef struct _LrgPixelSliceKey LrgPixelSliceKey;

struct _LrgPixelSliceKey
{
	guint    frame;
	gint     x;
	gint     y;
	gint     width;
	gint     height;
	gboolean has_center;
	gint     center_x;
	gint     center_y;
	gint     center_width;
	gint     center_height;
	gboolean has_pivot;
	gint     pivot_x;
	gint     pivot_y;
};

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_slice_key_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_SLICE_KEY (lrg_pixel_slice_key_get_type ())

/**
 * lrg_pixel_slice_key_copy:
 * @self: an #LrgPixelSliceKey
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelSliceKey *lrg_pixel_slice_key_copy (const LrgPixelSliceKey *self);

/**
 * lrg_pixel_slice_key_free:
 * @self: (nullable): an #LrgPixelSliceKey
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_slice_key_free (LrgPixelSliceKey *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgPixelSliceKey, lrg_pixel_slice_key_free)

#define LRG_TYPE_PIXEL_ANIMATION (lrg_pixel_animation_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPixelAnimation, lrg_pixel_animation, LRG, PIXEL_ANIMATION, GObject)

/**
 * lrg_pixel_animation_new:
 * @document: the document to animate
 *
 * Animates a document.  The document's layers become the layers of the
 * animation and what they hold becomes the first frame (100 ms).  The
 * document always shows the current frame: draw on it with
 * #LrgPixelPainter or anything else, and switch frames with
 * lrg_pixel_animation_set_current_frame().  Layers may be added, removed and
 * reordered on the document at any time; a new layer is empty in the other
 * frames.  Each frame keeps its own undo steps.
 *
 * Returns: (transfer full): a new #LrgPixelAnimation
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelAnimation *lrg_pixel_animation_new (LrgImageDocument *document);

/**
 * lrg_pixel_animation_get_document:
 * @self: an #LrgPixelAnimation
 *
 * Returns: (transfer none): the document, showing the current frame
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgImageDocument *lrg_pixel_animation_get_document (LrgPixelAnimation *self);

/* ==========================================================================
 * Frames
 * ========================================================================== */

/**
 * lrg_pixel_animation_get_n_frames:
 * @self: an #LrgPixelAnimation
 *
 * Returns: the number of frames (at least 1)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_animation_get_n_frames (LrgPixelAnimation *self);

/**
 * lrg_pixel_animation_get_current_frame:
 * @self: an #LrgPixelAnimation
 *
 * Returns: the frame the document shows
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_animation_get_current_frame (LrgPixelAnimation *self);

/**
 * lrg_pixel_animation_set_current_frame:
 * @self: an #LrgPixelAnimation
 * @frame: a frame
 *
 * Stores what the document shows in the current frame and shows another one.
 *
 * Returns: %FALSE when @frame is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_set_current_frame (LrgPixelAnimation *self,
                                                guint              frame);

/**
 * lrg_pixel_animation_add_frame:
 * @self: an #LrgPixelAnimation
 * @position: where to insert it, or -1 for the end
 * @source: the frame to take the contents and duration from, or -1 for an
 *   empty frame
 * @linked: share the source's cels, so that editing one changes both, instead
 *   of copying them
 *
 * Inserts a frame.  Tags grow when it lands inside them.  The current frame
 * stays the same picture.
 *
 * Returns: the new frame's index, or -1 when @source is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_animation_add_frame (LrgPixelAnimation *self,
                                    gint               position,
                                    gint               source,
                                    gboolean           linked);

/**
 * lrg_pixel_animation_remove_frame:
 * @self: an #LrgPixelAnimation
 * @frame: a frame
 *
 * Removes a frame.  Tags shrink with it; a tag without frames is removed.
 *
 * Returns: %FALSE for the only frame or one out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_remove_frame (LrgPixelAnimation *self,
                                           guint              frame);

/**
 * lrg_pixel_animation_move_frame:
 * @self: an #LrgPixelAnimation
 * @from: a frame
 * @to: its new index
 *
 * Reorders the frames.  Tags keep their frame numbers.
 *
 * Returns: %FALSE when an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_move_frame (LrgPixelAnimation *self,
                                         guint              from,
                                         guint              to);

/**
 * lrg_pixel_animation_get_frame_duration:
 * @self: an #LrgPixelAnimation
 * @frame: a frame
 *
 * Returns: how long the frame shows, in milliseconds
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_animation_get_frame_duration (LrgPixelAnimation *self,
                                              guint              frame);

/**
 * lrg_pixel_animation_set_frame_duration:
 * @self: an #LrgPixelAnimation
 * @frame: a frame
 * @milliseconds: how long it shows (1 to 65535)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_frame_duration (LrgPixelAnimation *self,
                                             guint              frame,
                                             guint              milliseconds);

/**
 * lrg_pixel_animation_resize_canvas:
 * @self: an #LrgPixelAnimation
 * @width: the new width (> 0)
 * @height: the new height (> 0)
 * @offset_x: columns to move the contents to the right
 * @offset_y: rows to move the contents down
 *
 * Changes the canvas size in every frame without scaling.  Slices move along.
 * The undo steps are dropped.  Use this instead of the document's own resize
 * and crop, which only know the current frame.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_resize_canvas (LrgPixelAnimation *self,
                                        gint               width,
                                        gint               height,
                                        gint               offset_x,
                                        gint               offset_y);

/* ==========================================================================
 * Cels: what one layer holds in one frame
 * ========================================================================== */

/**
 * lrg_pixel_animation_get_cel_image:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 * @x: (out) (optional): the image's left column on the canvas
 * @y: (out) (optional): its top row
 *
 * Gets a cel's pixels without the transparent margin.
 *
 * Returns: (transfer full) (nullable): a copy, or %NULL for an empty cel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_animation_get_cel_image (LrgPixelAnimation *self,
                                             guint              layer,
                                             guint              frame,
                                             gint              *x,
                                             gint              *y);

/**
 * lrg_pixel_animation_set_cel_image:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 * @image: (nullable) (transfer none): the pixels (copied), or %NULL to empty it
 * @x: left column on the canvas
 * @y: top row on the canvas
 *
 * Replaces a cel.  Frames it is linked with change too.
 *
 * Returns: %FALSE when an index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_set_cel_image (LrgPixelAnimation *self,
                                            guint              layer,
                                            guint              frame,
                                            GrlImage          *image,
                                            gint               x,
                                            gint               y);

/**
 * lrg_pixel_animation_link_cel:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 * @source: the frame to share the cel of
 *
 * Makes two frames share one cel.
 *
 * Returns: %FALSE when an index is out of range or @source has no cel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_link_cel (LrgPixelAnimation *self,
                                       guint              layer,
                                       guint              frame,
                                       guint              source);

/**
 * lrg_pixel_animation_unlink_cel:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 *
 * Gives a frame its own copy of a shared cel.
 *
 * Returns: %TRUE if the cel was shared
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_unlink_cel (LrgPixelAnimation *self,
                                         guint              layer,
                                         guint              frame);

/**
 * lrg_pixel_animation_get_cel_link:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 *
 * Returns: the first frame that shares this cel (@frame itself when no earlier
 *   one does), or -1 for no cel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_animation_get_cel_link (LrgPixelAnimation *self,
                                       guint              layer,
                                       guint              frame);

/**
 * lrg_pixel_animation_get_cel_opacity:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 *
 * Returns: the cel's opacity, which multiplies the layer's
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_pixel_animation_get_cel_opacity (LrgPixelAnimation *self,
                                            guint              layer,
                                            guint              frame);

/**
 * lrg_pixel_animation_set_cel_opacity:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 * @opacity: 0 to 1
 *
 * Sets the opacity of a cel; one without pixels has none.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_cel_opacity (LrgPixelAnimation *self,
                                          guint              layer,
                                          guint              frame,
                                          gfloat             opacity);

/**
 * lrg_pixel_animation_get_cel_z_index:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 *
 * Returns: how many layers the cel is drawn above (or below) its own
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_animation_get_cel_z_index (LrgPixelAnimation *self,
                                          guint              layer,
                                          guint              frame);

/**
 * lrg_pixel_animation_set_cel_z_index:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @frame: a frame
 * @z_index: layers to move up, or down when negative
 *
 * Moves a cel in the stack for one frame.  lrg_pixel_animation_flatten_frame()
 * honours it; the document's own composite shows the plain layer order.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_cel_z_index (LrgPixelAnimation *self,
                                          guint              layer,
                                          guint              frame,
                                          gint               z_index);

/* ==========================================================================
 * Pictures
 * ========================================================================== */

/**
 * lrg_pixel_animation_flatten_frame:
 * @self: an #LrgPixelAnimation
 * @frame: a frame
 *
 * Returns: (transfer full) (nullable): the visible layers of a frame in one
 *   image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_animation_flatten_frame (LrgPixelAnimation *self,
                                             guint              frame);

/**
 * lrg_pixel_animation_render_onion_skin:
 * @self: an #LrgPixelAnimation
 * @frame: the frame being drawn
 * @before: earlier frames to show
 * @after: later frames to show
 * @opacity: opacity of the nearest frame, 0 to 1; farther ones fade out
 * @before_tint: (nullable): colour for the earlier frames
 * @after_tint: (nullable): colour for the later frames
 *
 * Draws a frame over faded pictures of its neighbours.
 *
 * Returns: (transfer full) (nullable): the image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_animation_render_onion_skin (LrgPixelAnimation *self,
                                                 guint              frame,
                                                 guint              before,
                                                 guint              after,
                                                 gfloat             opacity,
                                                 const GrlColor    *before_tint,
                                                 const GrlColor    *after_tint);

/**
 * lrg_pixel_animation_build_sprite_sheet:
 * @self: an #LrgPixelAnimation
 * @builder: an empty builder, set up as wanted; it holds the image afterwards
 *   (lrg_sprite_sheet_builder_get_image())
 * @name: the sheet's name
 * @error: return location for a #GError
 *
 * Makes a sprite sheet of all frames.  Every tag becomes an #LrgSpriteAnimation
 * clip with the frames' own durations; repeats are written out as frames
 * (tags that would need more than 4096 loop instead).  Without tags there is
 * one clip named "default".
 *
 * Returns: (transfer full) (nullable): the sheet
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSpriteSheet *lrg_pixel_animation_build_sprite_sheet (LrgPixelAnimation      *self,
                                                        LrgSpriteSheetBuilder  *builder,
                                                        const gchar            *name,
                                                        GError                **error);

/* ==========================================================================
 * Tags
 * ========================================================================== */

/**
 * lrg_pixel_animation_add_tag:
 * @self: an #LrgPixelAnimation
 * @name: the tag's name ("walk")
 * @first: first frame
 * @last: last frame
 * @direction: how it plays
 * @repeat: how many times it plays, 0 for endlessly; for a ping-pong each
 *   direction counts, so 2 is once there and back
 *
 * Names a run of frames.
 *
 * Returns: the tag's index, or -1 when the frames are out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_animation_add_tag (LrgPixelAnimation    *self,
                                  const gchar          *name,
                                  guint                 first,
                                  guint                 last,
                                  LrgPixelTagDirection  direction,
                                  guint                 repeat);

/**
 * lrg_pixel_animation_get_n_tags:
 * @self: an #LrgPixelAnimation
 *
 * Returns: the number of tags
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_animation_get_n_tags (LrgPixelAnimation *self);

/**
 * lrg_pixel_animation_find_tag:
 * @self: an #LrgPixelAnimation
 * @name: a name
 *
 * Returns: the first tag of that name, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_animation_find_tag (LrgPixelAnimation *self,
                                   const gchar       *name);

/**
 * lrg_pixel_animation_get_tag:
 * @self: an #LrgPixelAnimation
 * @tag: a tag index
 * @first: (out) (optional): first frame
 * @last: (out) (optional): last frame
 * @direction: (out) (optional): how it plays
 * @repeat: (out) (optional): how many times it plays, 0 for endlessly
 *
 * Returns: (transfer none) (nullable): the tag's name, or %NULL when @tag is
 *   out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_pixel_animation_get_tag (LrgPixelAnimation    *self,
                                          guint                 tag,
                                          guint                *first,
                                          guint                *last,
                                          LrgPixelTagDirection *direction,
                                          guint                *repeat);

/**
 * lrg_pixel_animation_get_tag_color:
 * @self: an #LrgPixelAnimation
 * @tag: a tag index
 * @out_color: (out caller-allocates): the colour editors show it in
 *
 * Returns: %FALSE when @tag is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_get_tag_color (LrgPixelAnimation *self,
                                            guint              tag,
                                            GrlColor          *out_color);

/**
 * lrg_pixel_animation_set_tag_color:
 * @self: an #LrgPixelAnimation
 * @tag: a tag index
 * @color: the colour editors show it in
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_tag_color (LrgPixelAnimation *self,
                                        guint              tag,
                                        const GrlColor    *color);

/**
 * lrg_pixel_animation_get_tag_frames:
 * @self: an #LrgPixelAnimation
 * @tag: a tag index
 * @n_frames: (out): number of frames returned
 *
 * Returns: (transfer full) (array length=n_frames) (nullable): the frames of
 *   one round in playing order
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint *lrg_pixel_animation_get_tag_frames (LrgPixelAnimation *self,
                                           guint              tag,
                                           guint             *n_frames);

/**
 * lrg_pixel_animation_remove_tag:
 * @self: an #LrgPixelAnimation
 * @tag: a tag index
 *
 * Returns: %FALSE when @tag is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_remove_tag (LrgPixelAnimation *self,
                                         guint              tag);

/* ==========================================================================
 * Slices
 * ========================================================================== */

/**
 * lrg_pixel_animation_add_slice:
 * @self: an #LrgPixelAnimation
 * @name: the slice's name
 * @key: where it is from the first frame on (its frame is taken as 0)
 *
 * Adds a named rectangle: a hit box, a nine-slice or a pivot.
 *
 * Returns: the slice's index
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_animation_add_slice (LrgPixelAnimation      *self,
                                    const gchar            *name,
                                    const LrgPixelSliceKey *key);

/**
 * lrg_pixel_animation_set_slice_key:
 * @self: an #LrgPixelAnimation
 * @slice: a slice index
 * @key: where it is from the key's frame on
 *
 * Adds a change to a slice, or replaces the one at the same frame.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_slice_key (LrgPixelAnimation      *self,
                                        guint                   slice,
                                        const LrgPixelSliceKey *key);

/**
 * lrg_pixel_animation_get_n_slices:
 * @self: an #LrgPixelAnimation
 *
 * Returns: the number of slices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_animation_get_n_slices (LrgPixelAnimation *self);

/**
 * lrg_pixel_animation_get_slice_name:
 * @self: an #LrgPixelAnimation
 * @slice: a slice index
 *
 * Returns: (transfer none) (nullable): the slice's name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_pixel_animation_get_slice_name (LrgPixelAnimation *self,
                                                 guint              slice);

/**
 * lrg_pixel_animation_get_slice:
 * @self: an #LrgPixelAnimation
 * @slice: a slice index
 * @frame: a frame
 * @out_key: (out caller-allocates): where the slice is in that frame
 *
 * Returns: %FALSE when the slice does not exist (yet) in @frame
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_get_slice (LrgPixelAnimation *self,
                                        guint              slice,
                                        guint              frame,
                                        LrgPixelSliceKey  *out_key);

/**
 * lrg_pixel_animation_remove_slice:
 * @self: an #LrgPixelAnimation
 * @slice: a slice index
 *
 * Returns: %FALSE when @slice is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_remove_slice (LrgPixelAnimation *self,
                                           guint              slice);

/* ==========================================================================
 * File properties
 * ========================================================================== */

/**
 * lrg_pixel_animation_get_palette:
 * @self: an #LrgPixelAnimation
 *
 * Returns: (transfer none) (nullable): the palette kept with the artwork
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_pixel_animation_get_palette (LrgPixelAnimation *self);

/**
 * lrg_pixel_animation_set_palette:
 * @self: an #LrgPixelAnimation
 * @palette: (nullable) (transfer none): the palette kept with the artwork
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_palette (LrgPixelAnimation *self,
                                      LrgPalette        *palette);

/**
 * lrg_pixel_animation_get_color_mode:
 * @self: an #LrgPixelAnimation
 *
 * Returns: how files store the pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelColorMode lrg_pixel_animation_get_color_mode (LrgPixelAnimation *self);

/**
 * lrg_pixel_animation_set_color_mode:
 * @self: an #LrgPixelAnimation
 * @mode: how files store the pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_color_mode (LrgPixelAnimation *self,
                                         LrgPixelColorMode  mode);

/**
 * lrg_pixel_animation_get_layer_group:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 *
 * Returns: (transfer none) (nullable): the groups the layer is in, outermost
 *   first, separated by "/", or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_pixel_animation_get_layer_group (LrgPixelAnimation *self,
                                                  guint              layer);

/**
 * lrg_pixel_animation_set_layer_group:
 * @self: an #LrgPixelAnimation
 * @layer: a layer index of the document
 * @path: (nullable): group names separated by "/"
 *
 * Puts a layer in a group.  Groups only organise layers in files.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_animation_set_layer_group (LrgPixelAnimation *self,
                                          guint              layer,
                                          const gchar       *path);

G_END_DECLS
