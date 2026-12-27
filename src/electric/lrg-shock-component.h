/* lrg-shock-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgShockComponent (shock3d): somebody whom the wiring of a level can hurt.
 *
 * docs/modules/electric/water-and-shock.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-electric-part.h"
#include "lrg-shock.h"

G_BEGIN_DECLS

/**
 * LrgShockLimb:
 * @LRG_SHOCK_LIMB_LEFT_HAND: the left hand
 * @LRG_SHOCK_LIMB_RIGHT_HAND: the right hand
 * @LRG_SHOCK_LIMB_FEET: both feet, or for an animal all of them
 *
 * What somebody touches something with.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_SHOCK_LIMB_LEFT_HAND,
	LRG_SHOCK_LIMB_RIGHT_HAND,
	LRG_SHOCK_LIMB_FEET
} LrgShockLimb;

#define LRG_TYPE_SHOCK_LIMB (lrg_shock_limb_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_shock_limb_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_SHOCK_COMPONENT (lrg_shock_component_get_type ())

/**
 * LrgShockComponent:
 *
 * A body in the wiring of a level: `type: shock3d` on a person or an animal whose entity
 * stands on its feet. What is bare and in reach is touched, water with current in it is
 * stood in, and what goes through the body goes through the circuit, so that a
 * residual-current device sees it. Without an #LrgElectricComponent it does nothing.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgShockComponent, lrg_shock_component, LRG, SHOCK_COMPONENT, LrgComponent)

/**
 * lrg_shock_component_new:
 *
 * Returns: (transfer full): a new #LrgShockComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgShockComponent * lrg_shock_component_new (void);

/**
 * lrg_shock_component_get_shock:
 * @self: an #LrgShockComponent
 *
 * Returns: (transfer none): what current has done to the body
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
const LrgShock * lrg_shock_component_get_shock (LrgShockComponent *self);

/**
 * lrg_shock_component_touch:
 * @self: an #LrgShockComponent
 * @limb: with what
 * @part: what
 * @outlet: whether its outlet, else where it is fed
 * @conductor: 0 live, 1 neutral, 2 earth, which is its casing too
 *
 * Holds on to something, wherever it is, until lrg_shock_component_let_go().
 *
 * Returns: %FALSE when that is not there in the wiring
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shock_component_touch (LrgShockComponent        *self,
                                    LrgShockLimb              limb,
                                    LrgElectricPartComponent *part,
                                    gboolean                  outlet,
                                    guint                     conductor);

/**
 * lrg_shock_component_let_go:
 * @self: an #LrgShockComponent
 * @limb: with what
 *
 * Returns: %FALSE when the hand cannot open, for the current through it is too strong
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shock_component_let_go (LrgShockComponent *self,
                                     LrgShockLimb       limb);

/**
 * lrg_shock_component_is_touching:
 * @self: an #LrgShockComponent
 * @limb: with what
 *
 * Returns: whether that limb is on metal of the wiring
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shock_component_is_touching (LrgShockComponent *self,
                                          LrgShockLimb       limb);

/**
 * lrg_shock_component_revive:
 * @self: an #LrgShockComponent
 *
 * What a defibrillator does, see lrg_shock_revive().
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_shock_component_revive (LrgShockComponent *self);

G_END_DECLS
