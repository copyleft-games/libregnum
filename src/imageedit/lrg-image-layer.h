/* lrg-image-layer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgImageLayer - one layer of an LrgImageDocument.
 *
 * Wraps an RGBA8 #GrlImage plus the per-layer compositing state (name,
 * opacity, blend mode, visibility, lock, and an x/y offset within the
 * document).  Layers are composited bottom-to-top by #LrgImageDocument.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgImageLayerBlend:
 * @LRG_IMAGE_LAYER_BLEND_SCREEN: screen
 * @LRG_IMAGE_LAYER_BLEND_OVERLAY: overlay
 * @LRG_IMAGE_LAYER_BLEND_SOFT_LIGHT: soft light
 * @LRG_IMAGE_LAYER_BLEND_COLOR_DODGE: color dodge
 * @LRG_IMAGE_LAYER_BLEND_COLOR_BURN: color burn
 * @LRG_IMAGE_LAYER_BLEND_DARKEN: the darker channel
 * @LRG_IMAGE_LAYER_BLEND_LIGHTEN: the lighter channel
 * @LRG_IMAGE_LAYER_BLEND_HARD_LIGHT: hard light
 * @LRG_IMAGE_LAYER_BLEND_DIFFERENCE: difference
 * @LRG_IMAGE_LAYER_BLEND_EXCLUSION: exclusion
 * @LRG_IMAGE_LAYER_BLEND_DIVIDE: divide
 * @LRG_IMAGE_LAYER_BLEND_HUE: the layer's hue
 * @LRG_IMAGE_LAYER_BLEND_SATURATION: the layer's saturation
 * @LRG_IMAGE_LAYER_BLEND_COLOR: the layer's hue and saturation
 * @LRG_IMAGE_LAYER_BLEND_LUMINOSITY: the layer's luminosity
 *
 * Blend modes of a layer beyond #GrlImageBlendMode, numbered after it; cast
 * one to #GrlImageBlendMode for lrg_image_layer_set_blend_mode().  They
 * change the colours below the layer and leave its alpha as it is.
 *
 * Since: 0.34
 */
typedef enum
{
    LRG_IMAGE_LAYER_BLEND_SCREEN = 5,
    LRG_IMAGE_LAYER_BLEND_OVERLAY,
    LRG_IMAGE_LAYER_BLEND_SOFT_LIGHT,
    LRG_IMAGE_LAYER_BLEND_COLOR_DODGE,
    LRG_IMAGE_LAYER_BLEND_COLOR_BURN,
    LRG_IMAGE_LAYER_BLEND_DARKEN,
    LRG_IMAGE_LAYER_BLEND_LIGHTEN,
    LRG_IMAGE_LAYER_BLEND_HARD_LIGHT,
    LRG_IMAGE_LAYER_BLEND_DIFFERENCE,
    LRG_IMAGE_LAYER_BLEND_EXCLUSION,
    LRG_IMAGE_LAYER_BLEND_DIVIDE,
    LRG_IMAGE_LAYER_BLEND_HUE,
    LRG_IMAGE_LAYER_BLEND_SATURATION,
    LRG_IMAGE_LAYER_BLEND_COLOR,
    LRG_IMAGE_LAYER_BLEND_LUMINOSITY
} LrgImageLayerBlend;

#define LRG_TYPE_IMAGE_LAYER (lrg_image_layer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgImageLayer, lrg_image_layer, LRG, IMAGE_LAYER, GObject)

/**
 * lrg_image_layer_new:
 * @width: layer width in pixels (> 0)
 * @height: layer height in pixels (> 0)
 * @name: (nullable): layer name, or %NULL for a default
 *
 * Creates a new fully-transparent RGBA8 layer.
 *
 * Returns: (transfer full): a new #LrgImageLayer
 */
LRG_AVAILABLE_IN_ALL
LrgImageLayer *lrg_image_layer_new (gint         width,
                                    gint         height,
                                    const gchar *name);

/**
 * lrg_image_layer_new_for_image:
 * @image: (transfer none): an existing #GrlImage (converted to RGBA8)
 * @name: (nullable): layer name, or %NULL for a default
 *
 * Creates a layer that owns a copy of @image (in RGBA8 format).
 *
 * Returns: (transfer full): a new #LrgImageLayer
 */
LRG_AVAILABLE_IN_ALL
LrgImageLayer *lrg_image_layer_new_for_image (GrlImage    *image,
                                              const gchar *name);

/**
 * lrg_image_layer_get_image:
 * @self: a #LrgImageLayer
 *
 * Returns: (transfer none): the layer's backing #GrlImage (RGBA8).  Draw onto
 * it directly (e.g. via #LrgImageCanvas) then mark the document dirty.
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_image_layer_get_image (LrgImageLayer *self);

/**
 * lrg_image_layer_set_image:
 * @self: a #LrgImageLayer
 * @image: (transfer none): the new backing image (converted to RGBA8)
 *
 * Replaces the layer's backing image with a copy of @image.
 */
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_image (LrgImageLayer *self,
                                GrlImage      *image);

LRG_AVAILABLE_IN_ALL
const gchar *lrg_image_layer_get_name (LrgImageLayer *self);
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_name (LrgImageLayer *self, const gchar *name);

LRG_AVAILABLE_IN_ALL
gfloat lrg_image_layer_get_opacity (LrgImageLayer *self);
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_opacity (LrgImageLayer *self, gfloat opacity);

/**
 * lrg_image_layer_get_cel_opacity:
 * @self: a #LrgImageLayer
 *
 * Returns: the opacity of the layer's current contents, 0 to 1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_image_layer_get_cel_opacity (LrgImageLayer *self);

/**
 * lrg_image_layer_set_cel_opacity:
 * @self: a #LrgImageLayer
 * @opacity: 0 to 1 (default 1)
 *
 * Sets a second opacity that multiplies the layer's.  #LrgPixelAnimation
 * uses it for the opacity one animation frame gives the layer.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_cel_opacity (LrgImageLayer *self,
                                      gfloat         opacity);

LRG_AVAILABLE_IN_ALL
GrlImageBlendMode lrg_image_layer_get_blend_mode (LrgImageLayer *self);
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_blend_mode (LrgImageLayer     *self,
                                     GrlImageBlendMode  mode);

LRG_AVAILABLE_IN_ALL
gboolean lrg_image_layer_get_visible (LrgImageLayer *self);
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_visible (LrgImageLayer *self, gboolean visible);

LRG_AVAILABLE_IN_ALL
gboolean lrg_image_layer_get_locked (LrgImageLayer *self);
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_locked (LrgImageLayer *self, gboolean locked);

LRG_AVAILABLE_IN_ALL
void lrg_image_layer_get_offset (LrgImageLayer *self, gint *x, gint *y);
LRG_AVAILABLE_IN_ALL
void lrg_image_layer_set_offset (LrgImageLayer *self, gint x, gint y);

LRG_AVAILABLE_IN_ALL
gint lrg_image_layer_get_width (LrgImageLayer *self);
LRG_AVAILABLE_IN_ALL
gint lrg_image_layer_get_height (LrgImageLayer *self);

G_END_DECLS
