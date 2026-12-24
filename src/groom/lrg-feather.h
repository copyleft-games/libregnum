/* lrg-feather.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFeather - the shape of one kind of feather: a shaft with barbs on both
 * sides, from settings and a seed, as full geometry, as a textured card, or
 * as a plain leaf.  A groom layer grows a coat of them; it can also be used
 * on its own.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * LrgGroomDetail:
 * @LRG_GROOM_DETAIL_FULL: every strand as a tube, every barb of a feather;
 *   for stills, close-ups and offline rendering
 * @LRG_GROOM_DETAIL_CARD: strips with an alpha texture baked from the full
 *   form (a feather each, or a lock of hair each); for real time
 * @LRG_GROOM_DETAIL_SIMPLE: few solid triangles without a texture; for the
 *   distance and for weak machines
 *
 * How finely a coat or a feather is modelled.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_GROOM_DETAIL_FULL,
	LRG_GROOM_DETAIL_CARD,
	LRG_GROOM_DETAIL_SIMPLE
} LrgGroomDetail;

LRG_AVAILABLE_IN_ALL
GType lrg_groom_detail_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROOM_DETAIL (lrg_groom_detail_get_type ())

/**
 * LrgFeatherPreset:
 * @LRG_FEATHER_PRESET_CONTOUR: a rounded body feather with a downy base
 * @LRG_FEATHER_PRESET_DOWN: loose, fluffy, without a closed vane
 * @LRG_FEATHER_PRESET_COVERT: a broad, tidy wing covert
 * @LRG_FEATHER_PRESET_FLIGHT: a long, stiff, lopsided wing feather
 * @LRG_FEATHER_PRESET_TAIL: a long, symmetric tail feather
 *
 * Starting points for #LrgFeather.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_FEATHER_PRESET_CONTOUR,
	LRG_FEATHER_PRESET_DOWN,
	LRG_FEATHER_PRESET_COVERT,
	LRG_FEATHER_PRESET_FLIGHT,
	LRG_FEATHER_PRESET_TAIL
} LrgFeatherPreset;

LRG_AVAILABLE_IN_ALL
GType lrg_feather_preset_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FEATHER_PRESET (lrg_feather_preset_get_type ())

#define LRG_TYPE_FEATHER (lrg_feather_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFeather, lrg_feather, LRG, FEATHER, GObject)

/**
 * lrg_feather_new:
 *
 * Returns: (transfer full): a contour feather with the default settings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFeather * lrg_feather_new (void);

/**
 * lrg_feather_new_preset:
 * @preset: the kind of feather
 *
 * Returns: (transfer full): a feather with the settings of @preset
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFeather * lrg_feather_new_preset (LrgFeatherPreset preset);

/**
 * lrg_feather_copy:
 * @self: an #LrgFeather
 *
 * Returns: (transfer full): a feather with the same settings
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFeather * lrg_feather_copy (LrgFeather *self);

/**
 * lrg_feather_set_vector:
 * @self: an #LrgFeather
 * @name: a colour property: "base-color", "middle-color", "tip-color",
 *   "shaft-color" or "bar-color"
 * @x: red, linear
 * @y: green
 * @z: blue
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_feather_set_vector (LrgFeather  *self,
                                 const gchar *name,
                                 gfloat       x,
                                 gfloat       y,
                                 gfloat       z);

/**
 * lrg_feather_get_vector:
 * @self: an #LrgFeather
 * @name: a colour property
 * @out: (out caller-allocates) (array fixed-size=3): its value
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_feather_get_vector (LrgFeather  *self,
                                 const gchar *name,
                                 gfloat      *out);

/**
 * lrg_feather_build:
 * @self: an #LrgFeather
 * @seed: which individual; the same seed gives the same feather
 * @detail: how finely
 *
 * Builds one feather, 1 unit long: the root at the origin, the shaft along
 * +Y, the vane across X, the outer side facing +Z.  The leading (narrow)
 * vane of a lopsided feather is on +X.
 *
 * uv follows the feather in every detail: u from root to tip, v from +X to
 * -X, matching lrg_feather_bake_texture() of the same seed.  Tangents run
 * along the shaft.
 *
 * Returns: (transfer full): the mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_feather_build (LrgFeather     *self,
                                 guint32         seed,
                                 LrgGroomDetail  detail);

/**
 * lrg_feather_bake_texture:
 * @self: an #LrgFeather
 * @seed: which individual
 * @width: pixels from root to tip (16 .. 4096, clamped)
 * @height: pixels across (8 .. 1024, clamped)
 *
 * Draws the full feather into an RGBA image for the card of the same
 * seed.  Works without a window.
 *
 * Returns: (transfer full) (nullable): the image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_feather_bake_texture (LrgFeather *self,
                                     guint32     seed,
                                     guint       width,
                                     guint       height);

G_END_DECLS
