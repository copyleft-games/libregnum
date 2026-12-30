/* lrg-tow-anchor.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTowAnchor: what a rope is made fast to: a tree, a rock, pickets, a buried log; and
 * how much it bears until it comes out of the ground.
 *
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ground/lrg-ground.h"

G_BEGIN_DECLS

/**
 * LrgTowingError:
 * @LRG_TOWING_ERROR_VALUE: a number that cannot be
 * @LRG_TOWING_ERROR_BODY: there is no such body, or it is on both ends
 * @LRG_TOWING_ERROR_REACH: the two parts of a coupling are not near each other, or do not
 *   point the same way
 * @LRG_TOWING_ERROR_STATE: a saved state is damaged, or of something else
 *
 * What can go wrong with ropes, winches, couplings and anchors.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_TOWING_ERROR_VALUE,
	LRG_TOWING_ERROR_BODY,
	LRG_TOWING_ERROR_REACH,
	LRG_TOWING_ERROR_STATE
} LrgTowingError;

/**
 * LRG_TOWING_ERROR:
 *
 * The domain of #LrgTowingError.
 *
 * Since: 0.49
 */
#define LRG_TOWING_ERROR (lrg_towing_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_towing_error_quark (void);

/**
 * LrgTowAnchorKind:
 * @LRG_TOW_ANCHOR_KIND_FIRM: does not give, whatever comes: a bollard, a bolt in bedrock
 * @LRG_TOW_ANCHOR_KIND_TREE: a living tree
 * @LRG_TOW_ANCHOR_KIND_ROCK: a boulder that lies there by its weight
 * @LRG_TOW_ANCHOR_KIND_PICKETS: steel or wooden pickets, driven in and lashed to each other
 * @LRG_TOW_ANCHOR_KIND_DEADMAN: a log, a spare wheel or a plate that is buried
 *
 * What a rope is made fast to.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_TOW_ANCHOR_KIND_FIRM,
	LRG_TOW_ANCHOR_KIND_TREE,
	LRG_TOW_ANCHOR_KIND_ROCK,
	LRG_TOW_ANCHOR_KIND_PICKETS,
	LRG_TOW_ANCHOR_KIND_DEADMAN
} LrgTowAnchorKind;

LRG_AVAILABLE_IN_ALL
GType lrg_tow_anchor_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TOW_ANCHOR_KIND (lrg_tow_anchor_kind_get_type ())

typedef struct _LrgTowAnchorSpec LrgTowAnchorSpec;

/**
 * LrgTowAnchorSpec:
 * @kind: what it is
 * @soil: what it stands in
 * @width: m: the trunk of a tree at breast height, or how long a buried log is
 * @depth: m: how deep pickets are driven in, or the middle of a buried log lies
 * @thickness: m: how high the face of a buried log is that presses on the soil
 * @height: m above the ground at which the rope is around it
 * @mass: kg of a rock
 * @pickets: how many there are, 1 to 6
 *
 * An anchor.  Begin with lrg_tow_anchor_spec_init().
 *
 * Since: 0.49
 */
struct _LrgTowAnchorSpec
{
	LrgTowAnchorKind kind;
	LrgGroundSoil    soil;
	gdouble          width;
	gdouble          depth;
	gdouble          thickness;
	gdouble          height;
	gdouble          mass;
	guint            pickets;
};

/**
 * lrg_tow_anchor_spec_init:
 * @spec: (out caller-allocates): to fill
 * @kind: what it is
 * @soil: what it stands in
 *
 * A usual one: a tree of 30 cm with the rope 30 cm above the ground, a rock of 2 t, two
 * pickets, a log of 1.2 m that lies 1 m deep.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_anchor_spec_init (LrgTowAnchorSpec  *spec,
                               LrgTowAnchorKind   kind,
                               LrgGroundSoilKind  soil);

/**
 * lrg_tow_anchor_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such an anchor
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_anchor_spec_check (const LrgTowAnchorSpec  *spec,
                                    GError                 **error);

/**
 * lrg_tow_anchor_spec_get_strength:
 * @spec: an anchor
 * @rise: rad above the ground that it is pulled up by; 0: along the ground
 *
 * Returns: N that it bears at first
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tow_anchor_spec_get_strength (const LrgTowAnchorSpec *spec,
                                          gdouble                 rise);

/**
 * lrg_tow_anchor_spec_get_travel:
 * @spec: an anchor
 *
 * Returns: m that it is dragged until it is out; %G_MAXDOUBLE: it never is, as a rock,
 *   which slides on
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tow_anchor_spec_get_travel (const LrgTowAnchorSpec *spec);

#define LRG_TYPE_TOW_ANCHOR (lrg_tow_anchor_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTowAnchor, lrg_tow_anchor, LRG, TOW_ANCHOR, GObject)

/**
 * lrg_tow_anchor_new:
 * @spec: what it is
 * @error: (nullable): return location for a #GError
 *
 * One rope at a time can hold on to it, see lrg_tow_line_set_anchor().
 *
 * Returns: (transfer full) (nullable): a new #LrgTowAnchor
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowAnchor * lrg_tow_anchor_new (const LrgTowAnchorSpec  *spec,
                                   GError                 **error);

/**
 * lrg_tow_anchor_get_spec:
 * @self: an #LrgTowAnchor
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_anchor_get_spec (LrgTowAnchor     *self,
                              LrgTowAnchorSpec *out);

/**
 * lrg_tow_anchor_get_strength:
 * @self: an #LrgTowAnchor
 * @rise: rad above the ground that it is pulled up by
 *
 * Returns: N that it bears now: less the further it was dragged, 0 when it is out
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tow_anchor_get_strength (LrgTowAnchor *self,
                                     gdouble       rise);

/**
 * lrg_tow_anchor_drag:
 * @self: an #LrgTowAnchor
 * @way: m that it is dragged further
 *
 * What a rope does that pulls more than it bears.
 *
 * Returns: whether that tore it out
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_anchor_drag (LrgTowAnchor *self,
                              gdouble       way);

/**
 * lrg_tow_anchor_get_dragged:
 * @self: an #LrgTowAnchor
 *
 * Returns: m that it was dragged
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_tow_anchor_get_dragged (LrgTowAnchor *self);

/**
 * lrg_tow_anchor_is_out:
 * @self: an #LrgTowAnchor
 *
 * Returns: whether it was torn out
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tow_anchor_is_out (LrgTowAnchor *self);

/**
 * lrg_tow_anchor_reset:
 * @self: an #LrgTowAnchor
 *
 * Sets it anew: it stands as at first.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_tow_anchor_reset (LrgTowAnchor *self);

G_END_DECLS
