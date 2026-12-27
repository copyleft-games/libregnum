/* lrg-control-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-control-net.h"

G_BEGIN_DECLS

#define LRG_TYPE_CONTROL_PART_COMPONENT (lrg_control_part_component_get_type ())

/**
 * LrgControlPartComponent:
 *
 * What control logic and sensors of a level have in common: a block of the net of its
 * #LrgElectricComponent with the name of its entity.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgControlPartComponent, lrg_control_part_component, LRG, CONTROL_PART_COMPONENT, LrgComponent)

/**
 * LrgControlPartComponentClass:
 * @parent_class: the parent class
 * @describe: fills in what kind of block it is; texts stay with the component
 *
 * Since: 0.42
 */
struct _LrgControlPartComponentClass
{
	LrgComponentClass parent_class;

	void (*describe) (LrgControlPartComponent *self,
	                  LrgControlPart          *part);

	/*< private >*/
	gpointer _reserved[6];
};

/**
 * lrg_control_part_component_get_value:
 * @self: an #LrgControlPartComponent
 *
 * Returns: its number since the last step, 0 while it is in no level with an
 *   `electric3d`
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_control_part_component_get_value (LrgControlPartComponent *self);

/**
 * lrg_control_part_component_is_on:
 * @self: an #LrgControlPartComponent
 *
 * Returns: whether that is 0.5 or more
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_part_component_is_on (LrgControlPartComponent *self);

#define LRG_TYPE_CONTROL_COMPONENT (lrg_control_component_get_type ())

/**
 * LrgControlComponent:
 *
 * A button, relay, timer, latch, gate, comparator or counter of a level. In a level
 * file it is `control3d`.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgControlComponent, lrg_control_component, LRG, CONTROL_COMPONENT, LrgControlPartComponent)

/**
 * lrg_control_component_new:
 * @kind: what it does
 * @inputs: (nullable): what it asks, see #LrgControlPart
 *
 * Returns: (transfer full): a new one
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgControlComponent * lrg_control_component_new (LrgControlKind  kind,
                                                 const gchar    *inputs);

/**
 * lrg_control_component_set:
 * @self: an #LrgControlComponent of %LRG_CONTROL_KIND_INPUT
 * @value: 1 for a button that is pressed, 0 for one that is let go, or any number
 *
 * Returns: whether it is an input, and @value a number
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_control_component_set (LrgControlComponent *self,
                                    gdouble              value);

/**
 * LrgSensorKind:
 * @LRG_SENSOR_KIND_LIGHT: how bright it is there, 1 for a white light of intensity 1
 *   beside it
 * @LRG_SENSOR_KIND_HEAT: K of the air there, or of the fire
 * @LRG_SENSOR_KIND_WATER: m of liquid over it
 * @LRG_SENSOR_KIND_MOTION: m/s of the fastest thing it sees
 * @LRG_SENSOR_KIND_WEIGHT: kg that stand on it
 * @LRG_SENSOR_KIND_PRESSURE: Pa more than outside, of air and of liquid over it
 *
 * What a sensor measures.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_SENSOR_KIND_LIGHT,
	LRG_SENSOR_KIND_HEAT,
	LRG_SENSOR_KIND_WATER,
	LRG_SENSOR_KIND_MOTION,
	LRG_SENSOR_KIND_WEIGHT,
	LRG_SENSOR_KIND_PRESSURE
} LrgSensorKind;

#define LRG_TYPE_SENSOR_KIND (lrg_sensor_kind_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_sensor_kind_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_SENSOR_COMPONENT (lrg_sensor_component_get_type ())

/**
 * LrgSensorComponent:
 *
 * A sensor that switches: on from a value up, or from it down. What it measures is
 * there too, under its name and `.raw`. It looks in every step. In a level file it is
 * `sensor3d`.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSensorComponent, lrg_sensor_component, LRG, SENSOR_COMPONENT, LrgControlPartComponent)

/**
 * lrg_sensor_component_new:
 * @senses: what it measures
 * @value: from where on it is on
 *
 * Returns: (transfer full): a new one
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgSensorComponent * lrg_sensor_component_new (LrgSensorKind senses,
                                               gfloat        value);

/**
 * lrg_sensor_component_measure:
 * @self: an #LrgSensorComponent
 *
 * What it measured when it last looked, in the unit of its #LrgSensorKind.
 *
 * Returns: that number
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sensor_component_measure (LrgSensorComponent *self);

G_END_DECLS
