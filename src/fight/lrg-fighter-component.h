/* lrg-fighter-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ecs/lrg-component.h"
#include "../lrg-types.h"
#include "../lrg-version.h"
#include "lrg-fighter.h"

G_BEGIN_DECLS

#define LRG_TYPE_FIGHTER_COMPONENT (lrg_fighter_component_get_type ())

/**
 * LrgFighterComponent:
 *
 * `fighter3d` in levels, beside a `creature3d`, which sees, hears and walks for them, and a
 * `shooter3d` or a `firearm3d` below it.  Whoever has another #LrgFighterComponent:team, or is of
 * a kind named in #LrgFighterComponent:foes, is fought.  An #LrgSimStateful and an #LrgSaveable.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFighterComponent, lrg_fighter_component, LRG, FIGHTER_COMPONENT, LrgComponent)

/**
 * lrg_fighter_component_new:
 * @team: (nullable): whom they belong to
 *
 * Returns: (transfer full): a new #LrgFighterComponent
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgFighterComponent * lrg_fighter_component_new (const gchar *team);

/**
 * lrg_fighter_component_get_nature:
 * @self: an #LrgFighterComponent
 *
 * Returns: (transfer none): what they are like; may be changed
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
LrgFighterNature * lrg_fighter_component_get_nature (LrgFighterComponent *self);

/**
 * lrg_fighter_component_get_mind:
 * @self: an #LrgFighterComponent
 * @out: (out caller-allocates): what goes on in them
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_fighter_component_get_mind (LrgFighterComponent *self,
                                     LrgFighterMind      *out);

/**
 * lrg_fighter_component_get_view:
 * @self: an #LrgFighterComponent
 * @out: (out caller-allocates): what they knew in the last step
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_fighter_component_get_view (LrgFighterComponent *self,
                                     LrgFighterView      *out);

/**
 * lrg_fighter_component_tell:
 * @self: an #LrgFighterComponent
 * @place: (array fixed-size=3): m
 *
 * Somebody tells them where whom they fight is, as if they had heard it.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_fighter_component_tell (LrgFighterComponent *self,
                                 const gdouble       *place);

/**
 * lrg_fighter_component_set_post:
 * @self: an #LrgFighterComponent
 * @place: (array fixed-size=3): m
 *
 * Where they belong: they walk there when they have nothing else to do.  Without this it is where
 * they were first.  Moved from place to place it is a patrol.
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
void lrg_fighter_component_set_post (LrgFighterComponent *self,
                                     const gdouble       *place);

/**
 * lrg_fighter_component_stops:
 * @self: an #LrgFighterComponent
 * @from: (array fixed-size=3): m
 * @to: (array fixed-size=3): m
 *
 * What their rule for cover says: whether something between two places stops a bullet of a rifle,
 * by what it is made of and how thick it is there.
 *
 * Returns: whether it does
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_fighter_component_stops (LrgFighterComponent *self,
                                      const gfloat        *from,
                                      const gfloat        *to);

G_END_DECLS
