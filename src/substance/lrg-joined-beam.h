/* lrg-joined-beam.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgJoinedBeam: planks one on the other, held together by nails, screws, bolts or
 * glue, on two supports and under a load: a shelf, a bridge, a deck.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-fastening.h"
#include "lrg-sounding-plate.h"

G_BEGIN_DECLS

#define LRG_TYPE_JOINED_BEAM (lrg_joined_beam_get_type ())

/**
 * LrgJoinedBeam:
 *
 * Planks that lie loose on each other bend each for itself; glued they are one
 * that is far stiffer.  Nails and screws are in between: they give, yield, and
 * those near the ends bear most.  What gives way hands its load on.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgJoinedBeam, lrg_joined_beam, LRG, JOINED_BEAM, GObject)

/**
 * lrg_joined_beam_new:
 * @length: m from support to support
 * @width: m
 *
 * Returns: (transfer full): a beam without planks
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgJoinedBeam * lrg_joined_beam_new (gdouble length,
                                     gdouble width);

/**
 * lrg_joined_beam_add_plank:
 * @self: an #LrgJoinedBeam
 * @stuff: what it is made of; its grain goes along the beam
 * @thickness: m
 *
 * Lays a plank on top; six at most.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_joined_beam_add_plank (LrgJoinedBeam  *self,
                                const LrgStuff *stuff,
                                gdouble         thickness);

/**
 * lrg_joined_beam_set_fastening:
 * @self: an #LrgJoinedBeam
 * @fastening: (nullable): what holds them together; %NULL: nothing, they lie loose
 * @columns: how many along it, evenly; of glue as many patches
 * @rows: how many beside each other
 *
 * Puts the same between all planks.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_joined_beam_set_fastening (LrgJoinedBeam *self,
                                    LrgFastening  *fastening,
                                    guint          columns,
                                    guint          rows);

/**
 * lrg_joined_beam_set_load:
 * @self: an #LrgJoinedBeam
 * @force: N downwards
 * @at: where, 0 to 1 from support to support
 * @spread: m it is spread over; 0: an edge
 * @everywhere: N/m all along it
 *
 * Loads it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_joined_beam_set_load (LrgJoinedBeam *self,
                               gdouble        force,
                               gdouble        at,
                               gdouble        spread,
                               gdouble        everywhere);

/**
 * lrg_joined_beam_step:
 * @self: an #LrgJoinedBeam
 * @seconds: any time
 *
 * Finds out how it bends, what slips, and what gives way.
 *
 * Returns: how many fastenings and planks gave way
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_joined_beam_step (LrgJoinedBeam *self,
                            gdouble        seconds);

/**
 * lrg_joined_beam_get_deflection:
 * @self: an #LrgJoinedBeam
 * @at: 0 to 1 from support to support
 *
 * Returns: m it hangs down there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_joined_beam_get_deflection (LrgJoinedBeam *self,
                                        gdouble        at);

/**
 * lrg_joined_beam_get_shift:
 * @self: an #LrgJoinedBeam
 * @plank: from below
 * @at: 0 to 1 from support to support
 *
 * Returns: m the middle of a plank has moved along the beam there: at the ends of a
 *   loose stack one sees it
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_joined_beam_get_shift (LrgJoinedBeam *self,
                                   guint          plank,
                                   gdouble        at);

/**
 * lrg_joined_beam_get_stress:
 * @self: an #LrgJoinedBeam
 * @plank: from below
 * @at: 0 to 1 from support to support
 *
 * Returns: the share of its strength the plank uses there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_joined_beam_get_stress (LrgJoinedBeam *self,
                                    guint          plank,
                                    gdouble        at);

/**
 * lrg_joined_beam_get_fastened:
 * @self: an #LrgJoinedBeam
 * @between: which seam between planks, from below
 * @column: which one along it
 * @out_at: (out) (optional): where, 0 to 1
 * @out_load: (out) (optional): the share of its strength that is used
 * @out_slip: (out) (optional): m it has given
 *
 * Returns: whether it still holds
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_joined_beam_get_fastened (LrgJoinedBeam *self,
                                       guint          between,
                                       guint          column,
                                       gdouble       *out_at,
                                       gdouble       *out_load,
                                       gdouble       *out_slip);

/**
 * lrg_joined_beam_get_left:
 * @self: an #LrgJoinedBeam
 *
 * Returns: the share of its fastenings that hold; 1 for none at all
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_joined_beam_get_left (LrgJoinedBeam *self);

/**
 * lrg_joined_beam_get_broken:
 * @self: an #LrgJoinedBeam
 * @out_at: (out) (optional): where the first of them broke, 0 to 1
 *
 * Returns: how many planks are broken; when it is all of them it has come down
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_joined_beam_get_broken (LrgJoinedBeam *self,
                                  gdouble       *out_at);

/**
 * lrg_joined_beam_get_n_planks:
 * @self: an #LrgJoinedBeam
 *
 * Returns: how many planks it has
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
guint lrg_joined_beam_get_n_planks (LrgJoinedBeam *self);

/**
 * lrg_joined_beam_plank_is_broken:
 * @self: an #LrgJoinedBeam
 * @plank: from below
 *
 * Returns: whether that one is
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_joined_beam_plank_is_broken (LrgJoinedBeam *self,
                                          guint          plank);

/**
 * lrg_joined_beam_make_sound:
 * @self: an #LrgJoinedBeam
 * @position: (array fixed-size=3): where, in m of the level
 * @time: when, in s
 *
 * What was heard of it since it was last asked: nails that creak while they give,
 * and the crack of a plank.
 *
 * Returns: (transfer full) (nullable): the sound, %NULL when it was quiet
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulse * lrg_joined_beam_make_sound (LrgJoinedBeam *self,
                                          const gfloat  *position,
                                          gdouble        time);

G_END_DECLS
