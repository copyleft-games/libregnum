/* lrg-driven.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriven: a rod with a point that is driven into something blow by blow: a nail into
 * wood, a spike into brick, a stake into soil.  How hard it goes depends on how deep it
 * is, on what it goes through and on how thick it is; struck aslant or too hard it bends,
 * and near an edge it splits the wood.  Home, it is a joint like any other.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-fastened.h"
#include "lrg-strike.h"
#include "lrg-stuff.h"

G_BEGIN_DECLS

#define LRG_TYPE_DRIVEN (lrg_driven_get_type ())

/**
 * LrgDriven:
 *
 * One nail, stake or spike, and how deep it is in.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDriven, lrg_driven, LRG, DRIVEN, GObject)

/**
 * LRG_DRIVEN_MAX_LAYERS:
 *
 * The most things one of them goes through.
 *
 * Since: 0.37
 */
#define LRG_DRIVEN_MAX_LAYERS (8)

/**
 * lrg_driven_new:
 * @own: what it is made of
 * @diameter: m of its shank
 * @length: m from under its head to its point
 *
 * Returns: (transfer full): a nail with a usual head and point that stands before nothing
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgDriven * lrg_driven_new (const LrgStuff *own,
                            gdouble         diameter,
                            gdouble         length);

/**
 * lrg_driven_set_number:
 * @self: an #LrgDriven
 * @name: "head" (m across; 0: it has none), "point" (m long), "hole" (m across of one
 *   that was drilled for it), "edge-distance", "end-distance" (m of wood beside it; 0:
 *   enough), "grip" (friction between its head and what strikes it), "mass" (kg of what
 *   it stands in; 0: that does not move)
 * @value: in SI units; NaN for what is usual
 *
 * Says one of its sizes.
 *
 * Returns: %FALSE when there is none of that name
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_driven_set_number (LrgDriven   *self,
                                const gchar *name,
                                gdouble      value);

/**
 * lrg_driven_get_number:
 * @self: an #LrgDriven
 * @name: one of those of lrg_driven_set_number(), or "diameter" or "length"
 *
 * Returns: the number, NaN when there is none of that name
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_driven_get_number (LrgDriven   *self,
                               const gchar *name);

/**
 * lrg_driven_add_layer:
 * @self: an #LrgDriven
 * @stuff: what comes next
 * @thickness: m of it
 * @into_end: whether it goes into the end of a board, along the grain
 *
 * Says what it goes through, one after the other.
 *
 * Returns: %FALSE when there are too many
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_driven_add_layer (LrgDriven      *self,
                               const LrgStuff *stuff,
                               gdouble         thickness,
                               gboolean        into_end);

/**
 * lrg_driven_set_thing:
 * @self: an #LrgDriven
 * @thing: (nullable): a thing or a level whose settings of "striking" count; %NULL:
 *   those of the game
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_driven_set_thing (LrgDriven *self,
                           GObject   *thing);

/**
 * lrg_driven_set_depth:
 * @self: an #LrgDriven
 * @depth: m its point is in
 *
 * Puts it there: straight, and without a blow.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_driven_set_depth (LrgDriven *self,
                           gdouble    depth);

/**
 * lrg_driven_get_depth:
 * @self: an #LrgDriven
 *
 * Returns: m its point is in
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_driven_get_depth (LrgDriven *self);

/**
 * lrg_driven_get_free_length:
 * @self: an #LrgDriven
 *
 * Returns: m of its shank that stand out
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_driven_get_free_length (LrgDriven *self);

/**
 * lrg_driven_get_bend:
 * @self: an #LrgDriven
 *
 * Returns: radians that what stands out of it is bent by; half pi: it lies flat
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_driven_get_bend (LrgDriven *self);

/**
 * lrg_driven_set_bend:
 * @self: an #LrgDriven
 * @bend: radians
 *
 * Bends it, or makes it straight again.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_driven_set_bend (LrgDriven *self,
                          gdouble    bend);

/**
 * lrg_driven_is_home:
 * @self: an #LrgDriven
 *
 * Returns: whether it is in up to its head
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_driven_is_home (LrgDriven *self);

/**
 * lrg_driven_is_split:
 * @self: an #LrgDriven
 *
 * Returns: whether the wood split along its grain where it went in
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_driven_is_split (LrgDriven *self);

/**
 * lrg_driven_is_snapped:
 * @self: an #LrgDriven
 *
 * Returns: whether what stood out of it broke off
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_driven_is_snapped (LrgDriven *self);

/**
 * lrg_driven_get_blows:
 * @self: an #LrgDriven
 *
 * Returns: how many blows it took so far
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_driven_get_blows (LrgDriven *self);

/**
 * lrg_driven_get_resistance:
 * @self: an #LrgDriven
 * @depth: m its point is in
 * @speed: m/s it goes in with; 0: it is pressed in slowly
 *
 * What it takes to push it further: the point parts what is before it, and the shank
 * rubs in what it is in.
 *
 * Returns: N
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_driven_get_resistance (LrgDriven *self,
                                   gdouble    depth,
                                   gdouble    speed);

/**
 * lrg_driven_fill_striker:
 * @self: an #LrgDriven
 * @speed: m/s it is struck with
 * @striker: (out caller-allocates): it, as one of the two of lrg_strike_new()
 *
 * It holds as long as @self does not change.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_driven_fill_striker (LrgDriven  *self,
                              gdouble     speed,
                              LrgStriker *striker);

/**
 * lrg_driven_strike:
 * @self: an #LrgDriven
 * @other: what strikes it on its head
 * @speed: m/s
 * @lean: radians between the blow and the nail
 * @offset: m beside its middle
 *
 * One blow: it goes in, bends, snaps, or does none of these; and what struck it is
 * marked or breaks.  The nail is the second of the two in what is returned.
 *
 * Returns: (transfer full): what came of it
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgStrike * lrg_driven_strike (LrgDriven        *self,
                               const LrgStriker *other,
                               gdouble           speed,
                               gdouble           lean,
                               gdouble           offset);

/**
 * lrg_driven_get_hold:
 * @self: an #LrgDriven
 *
 * Returns: N to pull it out as it is: by the Wood Handbook in wood, by what rubs in
 *   anything else
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_driven_get_hold (LrgDriven *self);

/**
 * lrg_driven_pull:
 * @self: an #LrgDriven
 * @force: N along it, outwards
 *
 * Pulls at it.  It comes as far as it holds less than that: once it moves, all the way.
 *
 * Returns: m it came out
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_driven_pull (LrgDriven *self,
                         gdouble    force);

/**
 * lrg_driven_make_fastened:
 * @self: an #LrgDriven
 *
 * The joint it is now between the first and the second thing it goes through: one nail
 * that holds by how deep it is.
 *
 * Returns: (transfer full) (nullable): it, %NULL while it is not in the second one
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFastened * lrg_driven_make_fastened (LrgDriven *self);

/**
 * lrg_driven_save_state:
 * @self: an #LrgDriven
 * @buffer: a buffer
 *
 * Writes how it is: for a save, or for a guest.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_driven_save_state (LrgDriven      *self,
                            LrgStateBuffer *buffer);

/**
 * lrg_driven_load_state:
 * @self: an #LrgDriven
 * @buffer: a buffer
 * @error: return location for an error
 *
 * Reads what lrg_driven_save_state() has written.
 *
 * Returns: %FALSE when it does not fit; nothing is changed then
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_driven_load_state (LrgDriven       *self,
                                LrgStateBuffer  *buffer,
                                GError         **error);

G_END_DECLS
