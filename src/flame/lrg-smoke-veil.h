/* lrg-smoke-veil.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/**
 * LRG_FLAME_SYSTEM_SMOKE_HIDES:
 *
 * The part `smoke-hides`: creatures do not see through smoke, and lrg_smoke_veil_of() knows of all
 * that smokes in the level.  Without it smoke is only seen by who plays.
 *
 * Since: 0.56
 */
#define LRG_FLAME_SYSTEM_SMOKE_HIDES "smoke-hides"

/**
 * LRG_SMOKE_VEIL_MOST:
 *
 * How many puffs there are at most; more are joined to those beside them.
 *
 * Since: 0.56
 */
#define LRG_SMOKE_VEIL_MOST 256

#define LRG_TYPE_SMOKE_VEIL (lrg_smoke_veil_get_type ())

/**
 * LrgSmokeVeil:
 *
 * Smoke for all that decides something: who sees whom, in a game for one, on a server, on each of
 * the machines of a match.  It is as coarse as it can be, some round clouds that drift, rise and
 * thin out, but it is the same everywhere; what the graphics card draws is not.  An
 * #LrgSimStateful.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSmokeVeil, lrg_smoke_veil, LRG, SMOKE_VEIL, GObject)

/**
 * lrg_smoke_veil_new:
 *
 * Returns: (transfer full): clear air
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgSmokeVeil * lrg_smoke_veil_new (void);

/**
 * lrg_smoke_veil_of:
 * @world: a level
 *
 * That of a level, which all that smokes there gives to while `smoke-hides` is on.  It steps by
 * itself when it is asked.
 *
 * Returns: (transfer none): the smoke
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgSmokeVeil * lrg_smoke_veil_of (LrgWorld3D *world);

/**
 * lrg_smoke_veil_add:
 * @self: an #LrgSmokeVeil
 * @point: (array fixed-size=3): m
 * @radius: m
 * @cover: m2 of light that it stops: 3.5 for a gram of what a smoke grenade gives, 8.7 for a gram
 *   of soot
 * @rise: m/s with which it goes up at first
 *
 * Smoke comes into being.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_smoke_veil_add (LrgSmokeVeil *self,
                         const gfloat *point,
                         gdouble       radius,
                         gdouble       cover,
                         gdouble       rise);

/**
 * lrg_smoke_veil_push:
 * @self: an #LrgSmokeVeil
 * @point: (array fixed-size=3): m
 * @tnt: kg
 *
 * A charge goes off and clears a hole, 5.5 m to each side for 1 kg: what was in it lies round it.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_smoke_veil_push (LrgSmokeVeil *self,
                          const gfloat *point,
                          gdouble       tnt);

/**
 * lrg_smoke_veil_get_depth:
 * @self: an #LrgSmokeVeil
 * @from: (array fixed-size=3): m
 * @to: (array fixed-size=3): m
 *
 * How much smoke lies between two places: the light that comes through is exp (-depth).
 *
 * Returns: the optical depth, 0 for clear air
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_smoke_veil_get_depth (LrgSmokeVeil *self,
                                  const gfloat *from,
                                  const gfloat *to);

/**
 * lrg_smoke_veil_get_reach:
 * @self: an #LrgSmokeVeil
 * @from: (array fixed-size=3): m
 * @way: (array fixed-size=3): where one looks, of length 1
 * @far: m
 *
 * How far one sees: to where a twentieth of the contrast is left (Koschmieder 1924 with the 5 %
 * of the World Meteorological Organization).
 *
 * Returns: m, @far at most
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_smoke_veil_get_reach (LrgSmokeVeil *self,
                                  const gfloat *from,
                                  const gfloat *way,
                                  gdouble       far);

/**
 * lrg_smoke_veil_get_count:
 * @self: an #LrgSmokeVeil
 *
 * Returns: how many puffs there are
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
guint lrg_smoke_veil_get_count (LrgSmokeVeil *self);

/**
 * lrg_smoke_veil_step:
 * @self: an #LrgSmokeVeil
 * @wind: (array fixed-size=3): m/s
 * @dt: s
 *
 * Moves and thins them.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_smoke_veil_step (LrgSmokeVeil *self,
                          const gfloat *wind,
                          gdouble       dt);

G_END_DECLS
