/* lrg-car-exhaust-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarExhaustComponent: the end of an exhaust pipe.
 *
 * docs/modules/automotive/exhaust.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../particles/lrg-particle-system.h"
#include "lrg-car-exhaust.h"

G_BEGIN_DECLS

#define LRG_TYPE_CAR_EXHAUST_COMPONENT (lrg_car_exhaust_component_get_type ())

/**
 * LrgCarExhaustComponent:
 *
 * `car-exhaust3d` in levels, on an entity below that of a #LrgMotorVehicleComponent, where
 * its pipe ends; the gas leaves to the back of the entity, along -X. When the level has an
 * `air-flow3d`, what the engine burns goes into the room that the pipe is in: a car that
 * runs in a closed garage kills. And it shows what comes out: white on a cold day, black
 * from a diesel that is made to work, blue from a worn engine.
 *
 * It never changes what the vehicle does. Its puffs are in no save.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarExhaustComponent, lrg_car_exhaust_component, LRG, CAR_EXHAUST_COMPONENT, LrgComponent)

/**
 * lrg_car_exhaust_component_new:
 *
 * Returns: (transfer full): a new #LrgCarExhaustComponent
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarExhaustComponent * lrg_car_exhaust_component_new (void);

/**
 * lrg_car_exhaust_component_read:
 * @self: an #LrgCarExhaustComponent
 * @out: (out caller-allocates): what came out in the last step, of this pipe alone
 *
 * Returns: %TRUE when an engine runs that has this pipe
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_exhaust_component_read (LrgCarExhaustComponent *self,
                                         LrgCarExhaust          *out);

/**
 * lrg_car_exhaust_component_get_system:
 * @self: an #LrgCarExhaustComponent
 *
 * Its puffs, for looking at them or for modules of your own. @self plays and steps it.
 *
 * Returns: (transfer none): the particle system
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgParticleSystem * lrg_car_exhaust_component_get_system (LrgCarExhaustComponent *self);

G_END_DECLS
