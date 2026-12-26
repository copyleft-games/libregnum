/* lrg-living-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLivingComponent - somebody in a level who can be pushed, hit and knocked over: beside
 * an #LrgPersonComponent it gives the body to physics while it has to do with something,
 * and back to the animation when they stand again.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../physics/lrg-living-body.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIVING_COMPONENT (lrg_living_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLivingComponent, lrg_living_component, LRG, LIVING_COMPONENT, LrgComponent)

/**
 * lrg_living_component_new:
 *
 * Does nothing until the part "living" of #LrgSubstanceParts is on.
 *
 * Returns: (transfer full): a new #LrgLivingComponent
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
LrgLivingComponent * lrg_living_component_new (void);

/**
 * lrg_living_component_get_body:
 * @self: a #LrgLivingComponent
 *
 * Returns: (transfer none) (nullable): the body while physics has it, %NULL while the
 *   animation has
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
LrgLivingBody * lrg_living_component_get_body (LrgLivingComponent *self);

/**
 * lrg_living_component_wake:
 * @self: a #LrgLivingComponent
 *
 * Gives the body to physics now.  It happens by itself before something touches them, and
 * for lrg_living_component_push() and wounds; what pushes without touching, a blast or a
 * gale, needs it before.
 *
 * Returns: whether physics has it
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_component_wake (LrgLivingComponent *self);

/**
 * lrg_living_component_push:
 * @self: a #LrgLivingComponent
 * @bone: a bone of the rig; the nearest part takes it
 * @impulse: (array fixed-size=3): N s in the world
 * @at: (array fixed-size=3) (nullable): where, in the world
 *
 * Pushes them there with this.
 *
 * Returns: %FALSE while the part "living" is off, or when there is no such bone
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_component_push (LrgLivingComponent *self,
                                    const gchar        *bone,
                                    const gfloat       *impulse,
                                    const gfloat       *at);

/**
 * lrg_living_component_strike:
 * @self: a #LrgLivingComponent
 * @track: the way of a bullet through them, as #LrgWoundComponent::hit has it
 * @mass: kg the bullet had
 * @direction: (array fixed-size=3): the way it flew, in the world
 * @seed: of the luck in what they do
 *
 * The three things a hit does, one after the other: the momentum that stayed in the body
 * at the place, what fails (lrg_living_loss_of_track()), and what they do themselves
 * (lrg_living_body_flinch(), as much as #LrgLivingComponent:drama says).  An
 * #LrgWoundComponent on the same entity calls it by itself.
 *
 * Returns: %FALSE while the part "living" is off
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_component_strike (LrgLivingComponent  *self,
                                      const LrgWoundTrack *track,
                                      gdouble              mass,
                                      const gfloat        *direction,
                                      guint                seed);

/**
 * lrg_living_component_save:
 * @self: a #LrgLivingComponent
 *
 * Returns: (transfer full): the body as it is, some 2 KB, or a few bytes while the
 *   animation has it
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_living_component_save (LrgLivingComponent *self);

/**
 * lrg_living_component_load:
 * @self: a #LrgLivingComponent
 * @data: from lrg_living_component_save(), of the same person
 * @error: return location, or %NULL
 *
 * Puts them back; also what a guest does with what the host sends, who decides.
 *
 * Returns: %FALSE with @error set and nothing changed when it is no such data
 *
 * Since: 0.39
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_component_load (LrgLivingComponent  *self,
                                    GBytes              *data,
                                    GError             **error);

G_END_DECLS
