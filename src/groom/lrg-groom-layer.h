/* lrg-groom-layer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomLayer - one coat of a groom: hair, short fur or feathers, where it
 * grows and how it is styled.  LrgFeatherRow places feathers in explicit
 * rows and fans (wings, tails); LrgGroomGuide is a hand-made guide strand.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-groom-shape.h"
#include "lrg-feather.h"
#include "lrg-scatter.h"

G_BEGIN_DECLS

/**
 * LrgGroomKind:
 * @LRG_GROOM_KIND_HAIR: long strands styled along guides
 * @LRG_GROOM_KIND_FUR: short, dense strands lying along the comb direction
 * @LRG_GROOM_KIND_FEATHERS: overlapping feathers, or the layer's rows of
 *   them
 *
 * What a layer grows.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_GROOM_KIND_HAIR,
	LRG_GROOM_KIND_FUR,
	LRG_GROOM_KIND_FEATHERS
} LrgGroomKind;

LRG_AVAILABLE_IN_ALL
GType lrg_groom_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROOM_KIND (lrg_groom_kind_get_type ())

/**
 * LrgGroomTied:
 * @LRG_GROOM_TIED_NONE: it hangs on its roots alone
 * @LRG_GROOM_TIED_TAIL: tied together at a place and loose beyond it
 * @LRG_GROOM_TIED_BRAID: tied and held together to its end
 * @LRG_GROOM_TIED_BUN: all of it is fastened to the head
 *
 * What holds the strands of a layer that swings (#LrgGroomMotion) besides their roots.
 *
 * Since: 0.41
 */
typedef enum
{
	LRG_GROOM_TIED_NONE,
	LRG_GROOM_TIED_TAIL,
	LRG_GROOM_TIED_BRAID,
	LRG_GROOM_TIED_BUN
} LrgGroomTied;

LRG_AVAILABLE_IN_ALL
GType lrg_groom_tied_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROOM_TIED (lrg_groom_tied_get_type ())

/* ==========================================================================
 * LrgGroomGuide
 * ========================================================================== */

#define LRG_TYPE_GROOM_GUIDE (lrg_groom_guide_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroomGuide, lrg_groom_guide, LRG, GROOM_GUIDE, GObject)

/**
 * LRG_TYPE_GROOM_TIE:
 *
 * One of several places where hair of a layer is tied up: a kind and where it is.
 *
 * Since: 0.41
 */
#define LRG_TYPE_GROOM_TIE (lrg_groom_tie_get_type ())
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroomTie, lrg_groom_tie, LRG, GROOM_TIE, GObject)

/**
 * lrg_groom_tie_new:
 * @kind: how it is held
 * @x: where
 * @y: where
 * @z: where
 *
 * Hair is in it when the guide it follows has the number of the tie in its layer as
 * #LrgGroomGuide:tie, 1 for the first.
 *
 * Returns: (transfer full): a new tie
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgGroomTie * lrg_groom_tie_new (LrgGroomTied kind,
                                 gfloat       x,
                                 gfloat       y,
                                 gfloat       z);

/**
 * lrg_groom_guide_new:
 * @points: (array length=n_floats): x, y, z from root to tip, at least two
 *   points
 * @n_floats: 3 per point
 *
 * Makes a guide strand by hand.  Its first point is moved to the nearest
 * place on the skin when the layer grows.
 *
 * Returns: (transfer full) (nullable): the guide, %NULL for fewer than two
 *   points or a number that is not finite
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomGuide * lrg_groom_guide_new (const gfloat *points,
                                     gsize         n_floats);

/**
 * lrg_groom_guide_get_points:
 * @self: an #LrgGroomGuide
 * @n_floats: (out) (optional): 3 per point
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): the points
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_groom_guide_get_points (LrgGroomGuide *self,
                                           gsize         *n_floats);

/* ==========================================================================
 * LrgFeatherRow
 * ========================================================================== */

#define LRG_TYPE_FEATHER_ROW (lrg_feather_row_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFeatherRow, lrg_feather_row, LRG, FEATHER_ROW, GObject)

/**
 * lrg_feather_row_new:
 * @count: how many feathers
 *
 * Creates a row of feathers whose roots stand on a line from `start` to
 * `end` (bent through `middle` when `curved` is set).  The direction they
 * point in and the way their outer side faces change evenly along the
 * row, so a wide range of directions makes a fan.
 *
 * Returns: (transfer full): a new row
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFeatherRow * lrg_feather_row_new (guint count);

/**
 * lrg_feather_row_set_vector:
 * @self: an #LrgFeatherRow
 * @name: "start", "middle", "end", "direction-start", "direction-end",
 *   "facing-start" or "facing-end"
 * @x: first number
 * @y: second number
 * @z: third number
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_feather_row_set_vector (LrgFeatherRow *self,
                                     const gchar   *name,
                                     gfloat         x,
                                     gfloat         y,
                                     gfloat         z);

/**
 * lrg_feather_row_get_vector:
 * @self: an #LrgFeatherRow
 * @name: a three-number property
 * @out: (out caller-allocates) (array fixed-size=3): its value
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_feather_row_get_vector (LrgFeatherRow *self,
                                     const gchar   *name,
                                     gfloat        *out);

/**
 * lrg_feather_row_mirrored:
 * @self: an #LrgFeatherRow
 * @axis: 0, 1 or 2 for the X, Y or Z axis to flip
 *
 * Makes the row of the other wing: every position and direction is
 * mirrored, and the lopsided feathers turn over with it.
 *
 * Returns: (transfer full): the mirrored row
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFeatherRow * lrg_feather_row_mirrored (LrgFeatherRow *self,
                                          guint          axis);

/* ==========================================================================
 * LrgGroomLayer
 * ========================================================================== */

#define LRG_TYPE_GROOM_LAYER (lrg_groom_layer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroomLayer, lrg_groom_layer, LRG, GROOM_LAYER, GObject)

/**
 * lrg_groom_layer_new:
 * @name: (nullable): its name, also that of its submesh and material slot
 * @kind: what it grows
 *
 * Creates a layer with settings that suit @kind on a body of about one
 * unit in radius; lrg_groom_layer_scale() fits them to another size.
 *
 * Returns: (transfer full): a new layer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomLayer * lrg_groom_layer_new (const gchar  *name,
                                     LrgGroomKind  kind);

/**
 * lrg_groom_layer_scale:
 * @self: an #LrgGroomLayer
 * @factor: the body's size compared to the one the settings were made for
 *
 * Multiplies every length by @factor and divides the density by its
 * square, so the coat looks the same on a larger or smaller body.  Rows,
 * guides and shapes stay where they are.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_scale (LrgGroomLayer *self,
                            gfloat         factor);

/**
 * lrg_groom_layer_set_vector:
 * @self: an #LrgGroomLayer
 * @name: "comb-direction", "gravity-direction", "root-color" or
 *   "tip-color"
 * @x: first number
 * @y: second number
 * @z: third number
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_layer_set_vector (LrgGroomLayer *self,
                                     const gchar   *name,
                                     gfloat         x,
                                     gfloat         y,
                                     gfloat         z);

/**
 * lrg_groom_layer_get_vector:
 * @self: an #LrgGroomLayer
 * @name: a three-number property
 * @out: (out caller-allocates) (array fixed-size=3): its value
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_layer_get_vector (LrgGroomLayer *self,
                                     const gchar   *name,
                                     gfloat        *out);

/**
 * lrg_groom_layer_get_feather:
 * @self: an #LrgGroomLayer
 *
 * Returns: (transfer none) (nullable): the feather the layer grows
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFeather * lrg_groom_layer_get_feather (LrgGroomLayer *self);

/**
 * lrg_groom_layer_set_feather:
 * @self: an #LrgGroomLayer
 * @feather: (nullable): the feather to grow, %NULL for a contour feather
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_set_feather (LrgGroomLayer *self,
                                  LrgFeather    *feather);

/**
 * lrg_groom_layer_add_row:
 * @self: an #LrgGroomLayer
 * @row: a row of feathers
 *
 * Adds an explicit row.  A feather layer with rows grows only those, not
 * an even coat.  Later rows lie on top of earlier ones only as far as
 * their own positions and `stack` say.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_add_row (LrgGroomLayer *self,
                              LrgFeatherRow *row);

/**
 * lrg_groom_layer_add_guide:
 * @self: an #LrgGroomLayer
 * @guide: a guide strand
 *
 * Adds a guide by hand.  With at least one, the layer grows no guides of
 * its own and its strands follow the nearest ones.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_add_guide (LrgGroomLayer *self,
                                LrgGroomGuide *guide);

/**
 * lrg_groom_layer_add_exclusion:
 * @self: an #LrgGroomLayer
 * @shape: where nothing is rooted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_add_exclusion (LrgGroomLayer *self,
                                    LrgGroomShape *shape);

/**
 * lrg_groom_layer_add_area:
 * @self: an #LrgGroomLayer
 * @shape: where something is rooted: with at least one, nothing outside of
 *   them all is
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_add_area (LrgGroomLayer *self,
                               LrgGroomShape *shape);

/**
 * lrg_groom_layer_add_trim:
 * @self: an #LrgGroomLayer
 * @shape: strands of hair and fur are cut where they enter it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_add_trim (LrgGroomLayer *self,
                               LrgGroomShape *shape);

/**
 * lrg_groom_layer_add_attractor:
 * @self: an #LrgGroomLayer
 * @shape: what the comb direction turns to within the shape's falloff
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_add_attractor (LrgGroomLayer *self,
                                    LrgGroomShape *shape);

/**
 * lrg_groom_layer_add_tie:
 * @self: an #LrgGroomLayer
 * @tie: one more place where hair is tied up
 *
 * For one tie of all the hair #LrgGroomLayer:tied and `tie-at` do.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_add_tie (LrgGroomLayer *self,
                              LrgGroomTie   *tie);

/**
 * lrg_groom_layer_set_field_func:
 * @self: an #LrgGroomLayer
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   gives comb directions after the comb direction, layer and attractors
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Sets a comb field in code.  It is not saved with the groom; bake it into
 * a `comb-layer` of the mesh for that.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_layer_set_field_func (LrgGroomLayer     *self,
                                     LrgGroomFieldFunc  func,
                                     gpointer           user_data,
                                     GDestroyNotify     destroy);

G_END_DECLS
