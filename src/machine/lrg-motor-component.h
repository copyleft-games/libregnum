/* lrg-motor-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorComponent, LrgGeneratorComponent: between a circuit and a shaft.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../electric/lrg-electric-part.h"
#include "lrg-drive-train.h"

G_BEGIN_DECLS

#define LRG_TYPE_MOTOR_COMPONENT (lrg_motor_component_get_type ())

/**
 * LrgMotorComponent:
 *
 * `motor3d` in levels: an electric motor by what is on its plate. It is a part of the
 * wiring (#LrgElectricComponent) and turns the shaft of an entity
 * (#LrgMachineComponent): its own or the one that `shaft` names. Without a shaft3d
 * there it has one of its own. Turned faster than its volts would it feeds them.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgMotorComponent, lrg_motor_component, LRG, MOTOR_COMPONENT, LrgElectricPartComponent)

/**
 * LrgMotorComponentClass:
 *
 * Since: 0.42
 */
struct _LrgMotorComponentClass
{
	LrgElectricPartComponentClass parent_class;

	/*< private >*/
	gpointer _reserved[4];
};

/**
 * lrg_motor_component_new:
 *
 * Returns: (transfer full): a motor of 1.5 kW for 230 V
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgMotorComponent * lrg_motor_component_new (void);

/**
 * lrg_motor_component_read_drive:
 * @self: an #LrgMotorComponent
 * @reading: (out caller-allocates): speed, torque, watts and amperes in the last step
 *
 * What its shaft had of it. lrg_electric_part_component_read() has its electric side.
 *
 * Returns: %FALSE when it is in no machine
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_component_read_drive (LrgMotorComponent *self,
                                         LrgDriveReading   *reading);

#define LRG_TYPE_GENERATOR_COMPONENT (lrg_generator_component_get_type ())

/**
 * LrgGeneratorComponent:
 *
 * `generator3d` in levels: a motor that is made to be turned. It has an electrode in
 * the ground as a source has, and what excites it is regulated: it keeps its volts at
 * any speed from about four fifths of that on its plate on.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGeneratorComponent, lrg_generator_component, LRG, GENERATOR_COMPONENT, LrgMotorComponent)

/**
 * lrg_generator_component_new:
 *
 * Returns: (transfer full): a generator of 5 kW for 230 V
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgGeneratorComponent * lrg_generator_component_new (void);

G_END_DECLS
