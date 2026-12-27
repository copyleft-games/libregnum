/* lrg-appliance-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgApplianceComponent: something with a plug.  It takes current and gives what
 * comes of it to the lamp, fan, heater, pump or motor on its entity.
 *
 * docs/modules/electric/appliances.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "lrg-electric-part.h"
#include "lrg-powered.h"

G_BEGIN_DECLS

/**
 * LrgApplianceKind:
 * @LRG_APPLIANCE_KIND_DEVICE: with electronics or a motor: takes its watts at any
 *   voltage it works at
 * @LRG_APPLIANCE_KIND_LAMP: with a filament: dim and red when the voltage is low
 * @LRG_APPLIANCE_KIND_HEATER: a resistance: its watts go with the square of the volts
 *
 * How an appliance takes its current.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_APPLIANCE_KIND_DEVICE,
	LRG_APPLIANCE_KIND_LAMP,
	LRG_APPLIANCE_KIND_HEATER
} LrgApplianceKind;

#define LRG_TYPE_APPLIANCE_KIND (lrg_appliance_kind_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_appliance_kind_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_APPLIANCE_COMPONENT (lrg_appliance_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgApplianceComponent, lrg_appliance_component, LRG, APPLIANCE_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_appliance_component_new:
 * @kind: how it takes its current
 * @watts: how much of it at its volts
 *
 * Returns: (transfer full): a new #LrgApplianceComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgApplianceComponent * lrg_appliance_component_new (LrgApplianceKind kind,
                                                     gfloat           watts);

/**
 * lrg_appliance_component_get_power:
 * @self: an #LrgApplianceComponent
 * @out_power: (out caller-allocates): what it got in the last step
 *
 * What it gives to the things on its entity.
 *
 * Returns: %FALSE when it is in no circuit, and they run by themselves
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_appliance_component_get_power (LrgApplianceComponent *self,
                                            LrgPower              *out_power);

G_END_DECLS
