/* lrg-surface-drops-join.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgSurfaceDrops are joined to: a material of the library, the LrgCondition of
 * the thing they lie on, and the surface under a sleeve.
 *
 * Whose is what: drops and films that somebody sees from near are here, one by one;
 * what is in the material, what lies on it dry, and all that nobody looks at are the
 * condition's.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "lrg-condition-store.h"
#include "lrg-surface-drops.h"

G_BEGIN_DECLS

/**
 * lrg_surface_drops_set_material:
 * @self: an #LrgSurfaceDrops
 * @material: a material of the library: "skin", "window-glass", "waxed-cotton"
 * @liquid: (nullable): the preset the drops are of, %NULL for water
 * @thickness: of the material, for how much it can hold, in metres
 *
 * Takes the contact angles from the pair of the two: from a file of pairs when one
 * says "@liquid on @material", else from both surface energies
 * (lrg_substance_library_get_liquid_angle()).  And from the material how it drinks.
 *
 * Returns: %FALSE when there is no such material, and nothing changed
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_surface_drops_set_material (LrgSurfaceDrops *self,
                                         const gchar     *material,
                                         const gchar     *liquid,
                                         gdouble          thickness);

/**
 * lrg_surface_drops_set_condition:
 * @self: an #LrgSurfaceDrops
 * @store: (nullable): what remembers the thing; %NULL parts them
 * @id: the number of the thing in it
 * @surface: (nullable): its shape there; %NULL when it has none
 * @layer: (nullable): the layer that dry matter becomes: "blood", "mud" (as for
 *   %NULL), "salt"
 *
 * Joins the drops to what the thing has been through.  Twice a second:
 *
 * - what the material drank goes into the channel `water`, and how wet it is there
 *   comes back, so a shirt that has dried drinks again;
 * - what is left where drops dried, or was filtered out of them, becomes @layer;
 * - water that lies on the thing (channel `film`) comes here and becomes beads, where
 *   the material does not drink it; on cotton and wool the film from here goes there.
 *
 * What the condition has no room for stays here, and so does all of it while the
 * part `soaking` is off for the thing.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_condition (LrgSurfaceDrops     *self,
                                      LrgConditionStore   *store,
                                      guint32              id,
                                      LrgConditionSurface *surface,
                                      const gchar         *layer);

/**
 * lrg_surface_drops_rest_in_condition:
 * @self: an #LrgSurfaceDrops
 *
 * Nobody looks any more: all drops and films go into the channel `film` of the
 * condition, in up to 48 patches, and nothing is left to be worked out here.  What
 * falls goes on falling.  The next lrg_surface_drops_wake_from_condition() brings back
 * what is left by then.
 *
 * Returns: m3 that went over
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_rest_in_condition (LrgSurfaceDrops *self);

/**
 * lrg_surface_drops_wake_from_condition:
 * @self: an #LrgSurfaceDrops
 *
 * Takes the water that lies on the thing back from its condition, as a film that
 * tears into beads where the surface is not wetted.
 *
 * Returns: m3 that came
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_wake_from_condition (LrgSurfaceDrops *self);

/**
 * lrg_surface_drops_get_condition_temperature:
 * @self: an #LrgSurfaceDrops
 *
 * Returns: how warm the condition says the thing is, in kelvin; %NAN without one
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_get_condition_temperature (LrgSurfaceDrops *self);

/**
 * lrg_surface_drops_set_under:
 * @self: an #LrgSurfaceDrops on something thin that drinks: a sleeve
 * @under: (nullable): those on what it lies on: an arm; %NULL parts them
 * @gap: how near the two have to be to touch, in metres: 0.002
 *
 * Two surfaces that touch.  Where they do, cloth that is not full drinks from what is
 * under it, cloth that is nearly full wets it, drops between them are pressed flat, and
 * films even out.  It follows both as they move.  What lies under @self may not lie
 * on it, too, however many are between them.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_surface_drops_set_under (LrgSurfaceDrops *self,
                                  LrgSurfaceDrops *under,
                                  gdouble          gap);

/**
 * lrg_surface_drops_get_touching:
 * @self: an #LrgSurfaceDrops
 *
 * Returns: the share of its surface that touches what is under it, 0 to 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surface_drops_get_touching (LrgSurfaceDrops *self);

G_END_DECLS
