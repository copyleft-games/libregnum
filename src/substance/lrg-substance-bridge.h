/* lrg-substance-bridge.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * From an LrgSubstance to the descriptions the modules have had so far.  Nobody
 * calls these unless asked to; the presets of the modules stay as they are.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-substance.h"
#include "../air/lrg-air-material.h"
#include "../air/lrg-impact.h"
#include "../depth/lrg-hull-wall.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-fire-profile.h"
#include "../physics/lrg-dynamics.h"

G_BEGIN_DECLS

/**
 * lrg_substance_make_destruction_material:
 * @self: an #LrgSubstance
 *
 * Weight, strengths, friction, colours and pattern go over as they are.  The
 * two energies are worked out: toughness from what new faces cost, of which a
 * blow does only a hundredth where a thing breaks without bending, and hardness
 * from a dent of a cubic centimetre.  They are orders of magnitude.
 *
 * Returns: (transfer full): what a destructible of it is made of
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial * lrg_substance_make_destruction_material (LrgSubstance *self);

/**
 * lrg_substance_make_fire_profile:
 * @self: an #LrgSubstance
 *
 * What has no "ignition-point" does not burn.  The heat is a hundredth of the
 * real one, as #LrgFireProfile wants it.
 *
 * Returns: (transfer full): how it burns
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFireProfile * lrg_substance_make_fire_profile (LrgSubstance *self);

/**
 * lrg_substance_make_air_material:
 * @self: an #LrgSubstance
 * @thickness: m of the wall, pane or layer
 *
 * Returns: (transfer full): what a tight wall of it does to sound and warmth
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_substance_make_air_material (LrgSubstance *self,
                                                  gdouble       thickness);

/**
 * lrg_substance_get_impact_material:
 * @self: an #LrgSubstance
 *
 * Returns: the one of the fourteen that is most like it in stiffness, weight,
 *   hardness and damping
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgImpactMaterial lrg_substance_get_impact_material (LrgSubstance *self);

/**
 * lrg_substance_fill_hull_material:
 * @self: an #LrgSubstance
 * @out: (out caller-allocates): the material to fill
 *
 * How a crack creeps below its critical size is not known of a material here; it
 * is taken from what tears and what breaks among the presets.
 *
 * Returns: %FALSE when one of the strengths is not known, with mild steel in @out
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_fill_hull_material (LrgSubstance    *self,
                                           LrgHullMaterial *out);

/**
 * lrg_substance_apply_to_body:
 * @self: an #LrgSubstance
 * @world: a world
 * @body_id: a body of it
 * @wet: 0 dry, 1 with a film of water on it
 * @error: (nullable): return location for a #GError
 *
 * Gives a body its friction and bounce.  Its mass is left alone.  The world
 * takes the root of the product of two bodies where lrg_substance_pair_get_friction()
 * takes the lower one or what a file says; for two of the same it is the same.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_substance_apply_to_body (LrgSubstance      *self,
                                      LrgDynamicsWorld  *world,
                                      guint              body_id,
                                      gdouble            wet,
                                      GError           **error);

G_END_DECLS
