/* lrg-raft-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRaftComponent ("raft3d"): a raft or boat that is built from parts: the
 * entities below it that have an #LrgRaftPartComponent ("raft-part3d").  Together
 * they are one body as heavy as they are, where they are; water that comes over
 * its sides stays in it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-deck-water.h"

G_BEGIN_DECLS

#define LRG_TYPE_RAFT_PART_COMPONENT (lrg_raft_part_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRaftPartComponent, lrg_raft_part_component, LRG, RAFT_PART_COMPONENT, LrgComponent)

/**
 * lrg_raft_part_component_new:
 * @kind: (nullable): "plank", "log", "barrel", "foam" or "box"
 * @size_x: metres
 * @size_y: metres
 * @size_z: metres
 *
 * Logs and barrels lie along x and are round, @size_y across.
 *
 * Returns: (transfer full): a new #LrgRaftPartComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgRaftPartComponent * lrg_raft_part_component_new (const gchar *kind,
                                                    gfloat       size_x,
                                                    gfloat       size_y,
                                                    gfloat       size_z);

/**
 * lrg_raft_part_component_get_mass:
 * @self: an #LrgRaftPartComponent
 *
 * Returns: kg
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_raft_part_component_get_mass (LrgRaftPartComponent *self);

#define LRG_TYPE_RAFT_COMPONENT (lrg_raft_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRaftComponent, lrg_raft_component, LRG, RAFT_COMPONENT, LrgComponent)

/**
 * lrg_raft_component_new:
 *
 * Returns: (transfer full): a new #LrgRaftComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgRaftComponent * lrg_raft_component_new (void);

/**
 * lrg_raft_component_get_body_id:
 * @self: an #LrgRaftComponent
 *
 * Returns: the body in the level's #LrgDynamicsWorld, %G_MAXUINT for none yet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_raft_component_get_body_id (LrgRaftComponent *self);

/**
 * lrg_raft_component_get_mass:
 * @self: an #LrgRaftComponent
 *
 * Returns: kg of all parts, without water in it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_raft_component_get_mass (LrgRaftComponent *self);

/**
 * lrg_raft_component_get_water:
 * @self: an #LrgRaftComponent
 *
 * Returns: (transfer none) (nullable): what stands in it, %NULL for one without
 *   sides
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgDeckWater * lrg_raft_component_get_water (LrgRaftComponent *self);

/**
 * lrg_raft_component_measure:
 * @self: an #LrgRaftComponent
 * @load: kg more in the middle of the deck
 * @density: of the water, kg/m3
 * @out_draft: (out) (optional): metres from the lowest point to the surface
 * @out_freeboard: (out) (optional): metres from the surface to the highest point
 * @out_stiffness: (out) (optional): metacentric height for a roll about the longer
 *   side, metres: below 0 it turns over
 *
 * How it would lie in still water: for whoever builds one.
 *
 * Returns: %FALSE when it would sink, or has no parts
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_raft_component_measure (LrgRaftComponent *self,
                                     gfloat            load,
                                     gfloat            density,
                                     gfloat           *out_draft,
                                     gfloat           *out_freeboard,
                                     gfloat           *out_stiffness);

/**
 * lrg_raft_component_push:
 * @self: an #LrgRaftComponent
 * @point: (array fixed-size=3): in its own space: a mast, an oar, a motor
 * @force: (array fixed-size=3): N in the world, for the next step
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_raft_component_push (LrgRaftComponent *self,
                              const gfloat     *point,
                              const gfloat     *force);

G_END_DECLS
