/* lrg-failure-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFailureComponent: a panel of a level to which happens what its material, its
 * thickness and the load say.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-failure.h"
#include "lrg-failure-sheet.h"

G_BEGIN_DECLS

#define LRG_TYPE_FAILURE_COMPONENT (lrg_failure_component_get_type ())

/**
 * LrgFailureComponent:
 *
 * Off until switched on: by its own properties, by a `failure3d` in the level or by the
 * `failure:` block of the project, see #LrgFailureSettings.
 *
 * A component (`failure-panel3d` in levels) for an entity with a cube mesh renderer:
 * a wall, a door, a pane, a sheet; its thinnest side is the thickness.  Bullets of an
 * `air-gun3d` and all that reaches the
 * #LrgDestructionWorld of the level (blasts, blows of bodies, events of the game)
 * leave what they would in life: dents, holes one sees and shoots through, craters,
 * cracks, splinters.  Pieces fly off with weight.  Holes leak air, and sound with it;
 * from the size of the cells of the air on they are open for smoke and floods, and
 * for bodies from 4 cm on.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFailureComponent, lrg_failure_component, LRG, FAILURE_COMPONENT, LrgComponent)

/**
 * lrg_failure_component_new:
 * @made_of: (nullable): what #LrgFailureComponent:made-of says
 *
 * Returns: (transfer full): a new #LrgFailureComponent
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFailureComponent * lrg_failure_component_new (const gchar *made_of);

/**
 * lrg_failure_component_set_substance:
 * @self: an #LrgFailureComponent
 * @ask: (nullable) (scope notified) (closure substance) (destroy destroy): who knows
 *   the numbers of its material; %NULL for #LrgFailureComponent:made-of
 * @substance: (nullable): given to @ask
 * @destroy: (nullable): frees @substance
 *
 * Wins over #LrgFailureComponent:made-of and #LrgFailureComponent:numbers.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_component_set_substance (LrgFailureComponent *self,
                                          LrgSubstanceAskFunc  ask,
                                          gpointer             substance,
                                          GDestroyNotify       destroy);

/**
 * lrg_failure_component_join:
 * @self: an #LrgFailureComponent on an entity in a world
 * @error: (nullable): return location for an error
 *
 * Makes its sheet from the cube of the entity and adds it to the destruction world of
 * the level; the first fixed update does so by itself.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_component_join (LrgFailureComponent  *self,
                                     GError              **error);

/**
 * lrg_failure_component_get_sheet:
 * @self: an #LrgFailureComponent
 *
 * Returns: (transfer none) (nullable): what keeps its scars, once it has joined
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFailureSheet * lrg_failure_component_get_sheet (LrgFailureComponent *self);

/**
 * lrg_failure_component_strike:
 * @self: an #LrgFailureComponent
 * @load: what comes
 * @point: (array fixed-size=3): where it meets the panel, in the world
 * @direction: (array fixed-size=3): where it flies, in the world
 * @mark: (out caller-allocates) (optional): what it did and what is left of it
 *
 * Something hits it: lrg_failure_sheet_strike() in the world.
 *
 * Returns: whether it left a trace; %FALSE with everything switched off
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_component_strike (LrgFailureComponent *self,
                                       const LrgLoad       *load,
                                       const gfloat        *point,
                                       const gfloat        *direction,
                                       LrgFailureMark      *mark);

/**
 * lrg_failure_component_get_settings:
 * @self: an #LrgFailureComponent
 *
 * What holds for it now: its own switches, factors and constants, and where it says
 * nothing those of its level and project.  To change something set the properties of
 * the component.
 *
 * Returns: (transfer none): resolved settings
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFailureSettings * lrg_failure_component_get_settings (LrgFailureComponent *self);

/**
 * lrg_failure_component_get_n_pieces:
 * @self: an #LrgFailureComponent
 *
 * Returns: how many pieces of it fly or lie about
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_failure_component_get_n_pieces (LrgFailureComponent *self);

G_END_DECLS
