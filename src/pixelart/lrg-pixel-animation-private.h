/* lrg-pixel-animation-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-pixel-animation.h"

G_BEGIN_DECLS

/* Cels and slices lie within this distance of the canvas's corner, so that
 * sums of positions and sizes cannot overflow */
#define LRG_PIXEL_MAX_POSITION (1 << 24)

/* What a layer holds in one or more frames, without transparent margins */
typedef struct
{
	gint      ref_count;
	guint8   *pixels;      /* RGBA8, NULL when empty */
	gint      x;
	gint      y;
	gint      w;
	gint      h;
	gfloat    opacity;
	gint      z_index;
} LrgPixelCel;

/* Stores the shown frame, so that every cel is up to date */
G_GNUC_INTERNAL
void _lrg_pixel_animation_commit (LrgPixelAnimation *self);

/* The cel of a layer in a frame, or NULL; commit first */
G_GNUC_INTERNAL
const LrgPixelCel *_lrg_pixel_animation_peek_cel (LrgPixelAnimation *self,
                                                  guint              layer,
                                                  guint              frame);

/* For readers building an animation: these change the stored frames only;
 * end with show(), which fills the document from the current frame. */
G_GNUC_INTERNAL
void _lrg_pixel_animation_append_frames (LrgPixelAnimation *self,
                                         guint              n);
G_GNUC_INTERNAL
void _lrg_pixel_animation_store_cel (LrgPixelAnimation *self,
                                     guint              layer,
                                     guint              frame,
                                     const guint8      *rgba,
                                     gint               width,
                                     gint               height,
                                     gint               x,
                                     gint               y,
                                     gfloat             opacity,
                                     gint               z_index);
G_GNUC_INTERNAL
void _lrg_pixel_animation_share_cel (LrgPixelAnimation *self,
                                     guint              layer,
                                     guint              frame,
                                     guint              source);
G_GNUC_INTERNAL
void _lrg_pixel_animation_show (LrgPixelAnimation *self);

/* The keys of a slice, in frame order */
G_GNUC_INTERNAL
const LrgPixelSliceKey *_lrg_pixel_animation_peek_slice_keys (LrgPixelAnimation *self,
                                                              guint              slice,
                                                              guint             *n);

/* An opaque bottom layer that indexed files may use every colour in */
G_GNUC_INTERNAL
void _lrg_pixel_animation_set_background (LrgPixelAnimation *self,
                                          guint              layer);
G_GNUC_INTERNAL
gboolean _lrg_pixel_animation_get_background (LrgPixelAnimation *self,
                                              guint              layer);

G_END_DECLS
