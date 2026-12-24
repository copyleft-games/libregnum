/* lrg-vessel-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVesselComponent: a hull that swims: its weight and that of the water in it,
 * propeller, rudder and planes, ballast, and somebody who holds a depth.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-hull-component.h"

G_BEGIN_DECLS

typedef struct _LrgVesselGauges LrgVesselGauges;

/**
 * LrgVesselGauges:
 * @depth: metres below the surface
 * @crush_depth: metres at which its first wall fails
 * @climb: m/s upwards
 * @speed: m/s ahead through the water
 * @pitch: degrees, above 0 with the bow up
 * @roll: degrees, above 0 to starboard
 * @heading: degrees, 0 to 360, 0 towards -z and 90 towards +x
 * @mass: kg with the water in it
 * @lift: N of the water that carries it
 * @heavy: N by which it is too heavy; less than 0 when it wants to go up
 * @ballast: how full its tanks are, 0 to 1
 * @flooded: kg of water in its cabins
 * @air: pascal in its fullest bottle
 * @load: what its weakest wall bears, 0 to 1
 * @battery: joules that are left
 * @power: watts it uses
 *
 * The instruments of a vessel.
 *
 * Since: 0.36
 */
struct _LrgVesselGauges
{
	gdouble depth;
	gdouble crush_depth;
	gdouble climb;
	gdouble speed;
	gdouble pitch;
	gdouble roll;
	gdouble heading;
	gdouble mass;
	gdouble lift;
	gdouble heavy;
	gdouble ballast;
	gdouble flooded;
	gdouble air;
	gdouble load;
	gdouble battery;
	gdouble power;
};

LRG_AVAILABLE_IN_ALL
GType lrg_vessel_gauges_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VESSEL_GAUGES (lrg_vessel_gauges_get_type ())

LRG_AVAILABLE_IN_ALL
LrgVesselGauges * lrg_vessel_gauges_copy (const LrgVesselGauges *self);

LRG_AVAILABLE_IN_ALL
void lrg_vessel_gauges_free (LrgVesselGauges *self);

#define LRG_TYPE_VESSEL_COMPONENT (lrg_vessel_component_get_type ())

/**
 * LrgVesselComponent:
 *
 * A submarine or a ship (vessel3d), on the entity that has the rigid body, its
 * collider and the #LrgHullComponent.  Its bow is towards -z.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVesselComponent, lrg_vessel_component, LRG, VESSEL_COMPONENT, LrgComponent)

/**
 * lrg_vessel_component_new:
 *
 * Returns: (transfer full): a new #LrgVesselComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVesselComponent * lrg_vessel_component_new (void);

/**
 * lrg_vessel_component_get_gauges:
 * @self: an #LrgVesselComponent
 * @out: (out caller-allocates): what they show
 *
 * Returns: %FALSE when it is in no level with physics yet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vessel_component_get_gauges (LrgVesselComponent *self,
                                          LrgVesselGauges    *out);

/**
 * lrg_vessel_propeller_thrust:
 * @diameter: m
 * @turns: turns a second, less than 0 astern
 * @speed: m/s ahead through the water
 * @density: kg/m3
 * @out_power: (out) (optional): watts it takes
 *
 * A propeller of four blades whose pitch is its diameter: K_T from 0.45 standing
 * to 0 at an advance of 1.05, K_Q from 0.066 to 0.015, in straight lines through
 * the curves of Wageningen's B series.
 *
 * Returns: N ahead
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_vessel_propeller_thrust (gdouble  diameter,
                                     gdouble  turns,
                                     gdouble  speed,
                                     gdouble  density,
                                     gdouble *out_power);

G_END_DECLS
