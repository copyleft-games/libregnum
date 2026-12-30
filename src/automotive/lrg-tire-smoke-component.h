/* lrg-tire-smoke-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireSmokeComponent: the smoke of tires that slide.
 *
 * docs/modules/automotive/marks.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../particles/lrg-particle-system.h"

G_BEGIN_DECLS

#define LRG_TYPE_TIRE_SMOKE_COMPONENT (lrg_tire_smoke_component_get_type ())

/**
 * LrgTireSmokeComponent:
 *
 * `tire-smoke3d` in levels, on the entity of a #LrgMotorVehicleComponent or on one below
 * it. A tire that slides hard on firm ground gets hot and smokes: the more it is pressed
 * and dragged the more. All wheels of the vehicle share one #LrgParticleSystem, whose
 * puffs grow, get thinner and go with the air of an `air-flow3d` if the level has one.
 *
 * It is only looks: it never changes what the vehicle does, and no save has it.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTireSmokeComponent, lrg_tire_smoke_component, LRG, TIRE_SMOKE_COMPONENT, LrgComponent)

/**
 * lrg_tire_smoke_component_new:
 *
 * Returns: (transfer full): a new #LrgTireSmokeComponent
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgTireSmokeComponent * lrg_tire_smoke_component_new (void);

/**
 * lrg_tire_smoke_component_get_system:
 * @self: an #LrgTireSmokeComponent
 *
 * Its puffs, for looking at them or for modules of your own. @self plays and steps it.
 *
 * Returns: (transfer none): the particle system that all wheels share
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgParticleSystem * lrg_tire_smoke_component_get_system (LrgTireSmokeComponent *self);

/**
 * lrg_tire_smoke_component_get_heat:
 * @self: an #LrgTireSmokeComponent
 * @axle: an axle
 * @side: 0 left, 1 right
 *
 * Returns: W that the tire turned into heat by sliding, as the mean of the last moments;
 *   it smokes above some 8000
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_tire_smoke_component_get_heat (LrgTireSmokeComponent *self,
                                          guint                  axle,
                                          guint                  side);

G_END_DECLS
