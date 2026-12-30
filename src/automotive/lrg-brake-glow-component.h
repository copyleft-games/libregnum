/* lrg-brake-glow-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBrakeGlowComponent: discs of brakes that are red hot are seen to be.
 *
 * docs/modules/automotive/brakes.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_BRAKE_GLOW_COMPONENT (lrg_brake_glow_component_get_type ())

/**
 * LrgBrakeGlowComponent:
 *
 * `brake-glow3d` in levels, on the entity of a #LrgMotorVehicleComponent or on one below
 * it. The entities below the vehicle that are called `brake-disc-front-left` and so on, as
 * those of the shipped cars are, glow by the heat that the system `brake-heat` works out.
 * While that is off nothing glows.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBrakeGlowComponent, lrg_brake_glow_component, LRG, BRAKE_GLOW_COMPONENT, LrgComponent)

/**
 * lrg_brake_glow_component_new:
 *
 * Returns: (transfer full): a new #LrgBrakeGlowComponent
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgBrakeGlowComponent * lrg_brake_glow_component_new (void);

/**
 * lrg_brake_glow_component_get_n_discs:
 * @self: an #LrgBrakeGlowComponent
 *
 * Returns: how many discs it has found; 0 before the first frame
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_brake_glow_component_get_n_discs (LrgBrakeGlowComponent *self);

G_END_DECLS
