/* lrg-swimmer-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSwimmerComponent ("swimmer3d"): a person whom a player or a script steers
 * on decks, on the beach, in the water and out of it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-swimmer.h"

G_BEGIN_DECLS

#define LRG_TYPE_SWIMMER_COMPONENT (lrg_swimmer_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSwimmerComponent, lrg_swimmer_component, LRG, SWIMMER_COMPONENT, LrgComponent)

/**
 * lrg_swimmer_component_new:
 *
 * The entity stands at the feet and looks along its x axis; a #LrgPersonComponent
 * beside it moves its arms and legs.
 *
 * Returns: (transfer full): a new #LrgSwimmerComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSwimmerComponent * lrg_swimmer_component_new (void);

/**
 * lrg_swimmer_component_get_swimmer:
 * @self: an #LrgSwimmerComponent
 *
 * Returns: (transfer none): the body
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSwimmer * lrg_swimmer_component_get_swimmer (LrgSwimmerComponent *self);

/**
 * lrg_swimmer_component_steer:
 * @self: an #LrgSwimmerComponent
 * @way: (array fixed-size=3): where to, in the world: along the ground on land,
 *   anywhere in water; 0 to stay
 * @effort: 0 to 1: how hard
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_component_steer (LrgSwimmerComponent *self,
                                  const gfloat        *way,
                                  gfloat               effort);

/**
 * lrg_swimmer_component_climb:
 * @self: an #LrgSwimmerComponent
 *
 * Climbs onto what is right ahead: a raft, a quay, a rock.  It has to be within
 * reach, with room over it and nothing over the head, and the arms have to have
 * the strength; a raft is pushed down by it.
 *
 * Returns: %TRUE when there is something to climb
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_swimmer_component_climb (LrgSwimmerComponent *self);

/**
 * lrg_swimmer_component_is_climbing:
 * @self: an #LrgSwimmerComponent
 *
 * Returns: whether he or she is on the way up
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_swimmer_component_is_climbing (LrgSwimmerComponent *self);

/**
 * lrg_swimmer_component_is_standing:
 * @self: an #LrgSwimmerComponent
 *
 * Returns: whether there is something under the feet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_swimmer_component_is_standing (LrgSwimmerComponent *self);

/**
 * lrg_swimmer_component_get_eyes:
 * @self: an #LrgSwimmerComponent
 * @out: (out caller-allocates) (array fixed-size=3): where the eyes are, for a
 *   camera
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_component_get_eyes (LrgSwimmerComponent *self,
                                     gfloat              *out);

/**
 * lrg_swimmer_component_get_body_id:
 * @self: an #LrgSwimmerComponent
 *
 * Returns: the body in the level's #LrgDynamicsWorld, %G_MAXUINT for none yet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_swimmer_component_get_body_id (LrgSwimmerComponent *self);

G_END_DECLS
