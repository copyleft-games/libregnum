/* lrg-car-lamp-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarLampComponent: a lamp of a vehicle that shines when the driver switches it on.
 *
 * docs/modules/automotive/electrics.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_CAR_LAMP_COMPONENT (lrg_car_lamp_component_get_type ())

/**
 * LrgCarLampComponent:
 *
 * `car-lamp3d` in levels, on what shines in a lamp of a vehicle, below the entity of the
 * #LrgMotorVehicleComponent. It follows one or more #LrgCarLoad: the driver switches them,
 * and with `car-electric` they get as dim as the battery is weak and dark with a dead bulb.
 * Without that they just shine.
 *
 * The material and the lights are ruled by the `lamp3d` (#LrgLampComponent) on the same
 * entity; where there is none it makes one with its own colour. A light below it, such as
 * the spot of a head lamp, shines along. A `lamp3d` that somebody else has switched on
 * shines as it did, whatever the car says.
 *
 * It is only looks: it never changes what the vehicle does, and no save has it.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarLampComponent, lrg_car_lamp_component, LRG, CAR_LAMP_COMPONENT, LrgComponent)

/**
 * lrg_car_lamp_component_new:
 * @loads: (nullable): as #LrgCarLampComponent:loads: "low" or "side: 0.3, brake"
 *
 * Returns: (transfer full): a new #LrgCarLampComponent
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarLampComponent * lrg_car_lamp_component_new (const gchar *loads);

/**
 * lrg_car_lamp_component_get_level:
 * @self: an #LrgCarLampComponent
 *
 * Returns: its light now: 0 dark, 1 as made, before #LrgCarLampComponent:brightness
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_car_lamp_component_get_level (LrgCarLampComponent *self);

G_END_DECLS
