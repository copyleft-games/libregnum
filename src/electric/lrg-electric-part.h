/* lrg-electric-part.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Electric things in levels.  Each is a part of the LrgWiring of the level's
 * LrgElectricComponent and is called there as its entity is.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-wiring.h"

G_BEGIN_DECLS

#define LRG_TYPE_ELECTRIC_PART_COMPONENT (lrg_electric_part_component_get_type ())

/**
 * LrgElectricPartComponent:
 *
 * What all electric things in a level have in common. The properties `from` and `to`
 * name what they are joined with: another entity, its path, or a part of a
 * #LrgCircuitComponent as "Fuse box/kitchen". See lrg_wiring_add() for ".in" and
 * ".out".
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgElectricPartComponent, lrg_electric_part_component, LRG, ELECTRIC_PART_COMPONENT, LrgComponent)

/**
 * LrgElectricPartComponentClass:
 * @parent_class: the parent class
 * @describe: called before it joins a wiring, to change what it is there
 * @joined: called when it has joined one
 * @leaves: called before it leaves it
 *
 * Since: 0.42
 */
struct _LrgElectricPartComponentClass
{
	LrgComponentClass parent_class;

	void (*describe) (LrgElectricPartComponent *self,
	                  LrgWiringPart            *part);
	void (*joined)   (LrgElectricPartComponent *self,
	                  LrgWiring                *wiring);
	void (*leaves)   (LrgElectricPartComponent *self,
	                  LrgWiring                *wiring);
	void (*stepped)  (LrgElectricPartComponent *self,
	                  LrgWiring                *wiring);
	void (*released) (LrgElectricPartComponent *self);

	gpointer _reserved[5];
};

/**
 * lrg_electric_part_component_get_wiring:
 * @self: an #LrgElectricPartComponent
 *
 * Returns: (transfer none) (nullable): what it belongs to; %NULL before the level runs,
 *   and in one without an #LrgElectricComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgWiring * lrg_electric_part_component_get_wiring (LrgElectricPartComponent *self);

/**
 * lrg_electric_part_component_get_id:
 * @self: an #LrgElectricPartComponent
 *
 * Returns: its number in that, 0 before the level runs
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_electric_part_component_get_id (LrgElectricPartComponent *self);

/**
 * lrg_electric_part_component_read:
 * @self: an #LrgElectricPartComponent
 * @reading: (out caller-allocates): what it is doing; all 0 before the level runs
 *
 * Returns: %FALSE before the level runs
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_part_component_read (LrgElectricPartComponent *self,
                                           LrgWiringReading         *reading);

/**
 * lrg_electric_part_component_set_closed:
 * @self: an #LrgElectricPartComponent
 * @closed: whether current may go through it
 *
 * Switches it. A breaker that opened by itself closes again too; a melted fuse and
 * a burnt-out lamp do not, for these see lrg_electric_part_component_renew().
 *
 * Returns: %FALSE when it cannot be
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_part_component_set_closed (LrgElectricPartComponent *self,
                                                 gboolean                  closed);

/**
 * lrg_electric_part_component_get_closed:
 * @self: an #LrgElectricPartComponent
 *
 * Returns: whether current may go through it
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_part_component_get_closed (LrgElectricPartComponent *self);

/**
 * lrg_electric_part_component_get_watertight:
 * @self: an #LrgElectricPartComponent
 *
 * Returns: whether water does not get at its metal
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_part_component_get_watertight (LrgElectricPartComponent *self);

/**
 * lrg_electric_part_component_renew:
 * @self: an #LrgElectricPartComponent
 *
 * A new fuse, a new bulb, a full battery.
 *
 * Returns: %FALSE for what is none of these, and before the level runs
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_part_component_renew (LrgElectricPartComponent *self);

#define LRG_TYPE_POWER_SOURCE_COMPONENT (lrg_power_source_component_get_type ())

/**
 * LrgPowerSourceComponent:
 *
 * `power-source3d` in levels: the grid, a generator set, a solar panel.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPowerSourceComponent, lrg_power_source_component, LRG, POWER_SOURCE_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_power_source_component_new:
 *
 * Returns: (transfer full): one of 230 V and 50 Hz
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgPowerSourceComponent * lrg_power_source_component_new (void);

#define LRG_TYPE_BATTERY_COMPONENT (lrg_battery_component_get_type ())

/**
 * LrgBatteryComponent:
 *
 * `battery3d` in levels.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBatteryComponent, lrg_battery_component, LRG, BATTERY_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_battery_component_new:
 *
 * Returns: (transfer full): a full one of 12 V and 500 Wh
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgBatteryComponent * lrg_battery_component_new (void);

#define LRG_TYPE_SWITCH_COMPONENT (lrg_switch_component_get_type ())

/**
 * LrgSwitchComponent:
 *
 * `switch3d` in levels.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSwitchComponent, lrg_switch_component, LRG, SWITCH_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_switch_component_new:
 *
 * Returns: (transfer full): one that is on
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgSwitchComponent * lrg_switch_component_new (void);

/**
 * LrgBreakerKind:
 * @LRG_BREAKER_KIND_BREAKER: opens by heat and by magnet, and can be closed again
 * @LRG_BREAKER_KIND_FUSE: melts
 * @LRG_BREAKER_KIND_RESIDUAL: opens when some of the current does not come back
 *
 * What an #LrgBreakerComponent is.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_BREAKER_KIND_BREAKER,
	LRG_BREAKER_KIND_FUSE,
	LRG_BREAKER_KIND_RESIDUAL
} LrgBreakerKind;

#define LRG_TYPE_BREAKER_KIND (lrg_breaker_kind_get_type ())
LRG_AVAILABLE_IN_ALL
GType lrg_breaker_kind_get_type (void) G_GNUC_CONST;

#define LRG_TYPE_BREAKER_COMPONENT (lrg_breaker_component_get_type ())

/**
 * LrgBreakerComponent:
 *
 * `breaker3d` in levels: a breaker, a fuse or a residual-current device.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBreakerComponent, lrg_breaker_component, LRG, BREAKER_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_breaker_component_new:
 * @kind: what it is
 *
 * Returns: (transfer full): one for 16 A, or for 30 mA of difference
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgBreakerComponent * lrg_breaker_component_new (LrgBreakerKind kind);

#define LRG_TYPE_SOCKET_COMPONENT (lrg_socket_component_get_type ())

/**
 * LrgSocketComponent:
 *
 * `socket3d` in levels: a socket, a box where wires meet, an earth rod.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSocketComponent, lrg_socket_component, LRG, SOCKET_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_socket_component_new:
 *
 * Returns: (transfer full): a new one
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgSocketComponent * lrg_socket_component_new (void);

#define LRG_TYPE_TRANSFORMER_COMPONENT (lrg_transformer_component_get_type ())

/**
 * LrgTransformerComponent:
 *
 * `transformer3d` in levels.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTransformerComponent, lrg_transformer_component, LRG, TRANSFORMER_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_transformer_component_new:
 * @ratio: volts behind it for each before it
 *
 * Returns: (transfer full): a new one
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgTransformerComponent * lrg_transformer_component_new (gfloat ratio);

#define LRG_TYPE_CIRCUIT_COMPONENT (lrg_circuit_component_get_type ())

/**
 * LrgCircuitComponent:
 *
 * `circuit3d` in levels: all parts of an `.rcircuit` file, such as a fuse box. It is a
 * place where wires meet itself, which is what the file calls `feed`; its parts are
 * called as its entity is, with a slash and their own name.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCircuitComponent, lrg_circuit_component, LRG, CIRCUIT_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_circuit_component_new:
 * @path: (type filename) (nullable): an `.rcircuit` file
 *
 * Returns: (transfer full): a new one
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgCircuitComponent * lrg_circuit_component_new (const gchar *path);

#define LRG_TYPE_WIRE_COMPONENT (lrg_wire_component_get_type ())

/**
 * LrgWireComponent:
 *
 * `wire3d` in levels: a cable from one entity to another, by way of the children of its
 * own. When its entity has a mesh renderer it is drawn with that.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWireComponent, lrg_wire_component, LRG, WIRE_COMPONENT, LrgElectricPartComponent)

/**
 * lrg_wire_component_new:
 * @from: (nullable): the name of what feeds it
 * @to: (nullable): the name of what it leads to
 *
 * Returns: (transfer full): one of copper, 3 x 1.5 mm2
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgWireComponent * lrg_wire_component_new (const gchar *from,
                                           const gchar *to);

/**
 * lrg_wire_component_measure:
 * @self: an #LrgWireComponent
 *
 * Returns: metres it has: its `length`, or the way it goes with its slack
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_wire_component_measure (LrgWireComponent *self);

/**
 * lrg_wire_component_cut:
 * @self: an #LrgWireComponent
 * @at: (array fixed-size=3): where, in the level; the place of the cable nearest to it is
 *   cut
 *
 * Parts it. lrg_electric_part_component_renew() mends it.
 *
 * Returns: %FALSE when it is in no wiring
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wire_component_cut (LrgWireComponent *self,
                                 const gfloat     *at);

/**
 * lrg_wire_component_get_end:
 * @self: an #LrgWireComponent
 * @outlet: %FALSE for the piece that is fed, %TRUE for the other
 * @out: (out caller-allocates) (array fixed-size=3): where its bare end has come to
 *   rest: it hangs from the last thing that holds it, or lies on what is under that
 *
 * Returns: %FALSE when it is not cut
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_wire_component_get_end (LrgWireComponent *self,
                                     gboolean          outlet,
                                     gfloat           *out);

G_END_DECLS
