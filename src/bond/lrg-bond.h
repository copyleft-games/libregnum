/* lrg-bond.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBond: all that passes between air and liquid.  Vessels (tanks, bells,
 * kettles) hold both; ways (holes, pipes, siphons, pumps) join them with each
 * other, with the rooms of an #LrgAirGas, the floors of an #LrgLiquidFlow and
 * open water.  Pressure, evaporation, boiling, dew, bubbles, solution and fire go
 * through here, and a ledger says where every gram and joule is.
 *
 * docs/modules/bond/index.org has the equations, their sources and the checks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-gas.h"
#include "../liquid/lrg-liquid.h"
#include "../liquid/lrg-liquid-field.h"
#include "../liquid/lrg-liquid-flow.h"
#include "lrg-volatility.h"

G_BEGIN_DECLS

/**
 * LRG_BOND_MAX_LIQUIDS:
 *
 * How many liquids one #LrgBond can know.
 *
 * Since: 0.36
 */
#define LRG_BOND_MAX_LIQUIDS (8)

typedef struct _LrgBondWay    LrgBondWay;
typedef struct _LrgBondFlow   LrgBondFlow;
typedef struct _LrgBondVessel LrgBondVessel;
typedef struct _LrgBondSlick  LrgBondSlick;
typedef struct _LrgBondLedger LrgBondLedger;

/**
 * LrgBondWay:
 * @from: a vessel, or 0 for the place at @from_point: a room, a flooded floor,
 *   open water, the outside
 * @from_point: (array fixed-size=3): in the world, or from the middle of the
 *   bottom of the vessel
 * @to: the vessel at the other end, or 0
 * @to_point: (array fixed-size=3): likewise
 * @area: m2
 * @tall: metres from the lowest to the highest point of the opening, 0 for a
 *   small one and for one that lies flat
 * @length: of a pipe, metres; 0 for a hole
 * @roughness: of its wall, metres: 1.5e-6 drawn metal and plastic, 4.6e-5
 *   steel, 2.6e-4 cast iron
 * @loss: what bends, entry and exit cost, in ½ rho v2; 0 for a sharp hole
 *   (2.69, which lets 0.61 through) or a pipe that begins and ends (1.5)
 * @crest: metres that its highest point is over the higher end: a siphon
 * @open: 0 closed .. 1 open
 * @check: whether it only lets through from @from to @to
 * @pump_pressure: Pa that a pump in it has against a closed end
 * @pump_flow: m3/s it moves against nothing
 * @direction: (array fixed-size=3): how it leaves at @to; 0 for straight on
 * @follows: whether the end that is at a place is counted from the vessel at the
 *   other end, and goes along with it: the mouth of a bell
 *
 * What joins two of them.
 *
 * Since: 0.36
 */
struct _LrgBondWay
{
	guint    from;
	gfloat   from_point[3];
	guint    to;
	gfloat   to_point[3];
	gfloat   area;
	gfloat   tall;
	gfloat   length;
	gfloat   roughness;
	gfloat   loss;
	gfloat   crest;
	gfloat   open;
	gboolean check;
	gfloat   pump_pressure;
	gfloat   pump_flow;
	gfloat   direction[3];
	gboolean follows;
};

LRG_AVAILABLE_IN_ALL
GType lrg_bond_way_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BOND_WAY (lrg_bond_way_get_type ())

/**
 * lrg_bond_way_init:
 * @way: (out caller-allocates): the way to fill
 * @from: a vessel, or 0
 * @from_point: (array fixed-size=3): see #LrgBondWay
 * @to: a vessel, or 0
 * @to_point: (array fixed-size=3): see #LrgBondWay
 * @diameter: metres
 * @length: metres, 0 for a hole
 *
 * A round, open, smooth way; change what is different.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_way_init (LrgBondWay   *way,
                        guint         from,
                        const gfloat *from_point,
                        guint         to,
                        const gfloat *to_point,
                        gfloat        diameter,
                        gfloat        length);

/**
 * lrg_bond_way_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_bond_way_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondWay * lrg_bond_way_copy (const LrgBondWay *self);

/**
 * lrg_bond_way_free:
 * @self: (nullable) (transfer full): an #LrgBondWay
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_way_free (LrgBondWay *self);

/**
 * LrgBondFlow:
 * @liquid: m3/s of liquid from @from to @to of the way
 * @gas: kg/s of gas likewise
 * @speed: m/s in the way
 * @fill: the share of a pipe that is full of liquid
 * @drop: Pa between its ends
 *
 * What goes through a way.
 *
 * Since: 0.36
 */
struct _LrgBondFlow
{
	gdouble liquid;
	gdouble gas;
	gdouble speed;
	gdouble fill;
	gdouble drop;
};

LRG_AVAILABLE_IN_ALL
GType lrg_bond_flow_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BOND_FLOW (lrg_bond_flow_get_type ())

/**
 * lrg_bond_flow_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_bond_flow_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondFlow * lrg_bond_flow_copy (const LrgBondFlow *self);

/**
 * lrg_bond_flow_free:
 * @self: (nullable) (transfer full): an #LrgBondFlow
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_flow_free (LrgBondFlow *self);

/**
 * LrgBondVessel:
 * @position: (array fixed-size=3): the middle of its bottom
 * @area: m2 across
 * @height: metres inside
 * @air: the gas in it
 * @gas_volume: m3 of that
 * @liquid: (array fixed-size=8): kg of each liquid
 * @liquid_volume: m3 of them together
 * @displaced: m3 that things take in it, see lrg_bond_get_vessels()
 * @surface: height of the surface in the world; its bottom when it is dry
 * @temperature: of the liquid, K
 * @steam: kg/s that leave the liquid as vapour, below 0 for dew
 * @fire: W of burning on its surface
 * @lift: N that liquid around it pushes it up with, for the air it holds under the
 *   surface, less the weight of the liquid in it that is above
 *
 * A vessel at a moment.
 *
 * Since: 0.36
 */
struct _LrgBondVessel
{
	gfloat       position[3];
	gdouble      area;
	gdouble      height;
	LrgAirSample air;
	gdouble      gas_volume;
	gdouble      liquid[LRG_BOND_MAX_LIQUIDS];
	gdouble      liquid_volume;
	gdouble      displaced;
	gdouble      surface;
	gdouble      temperature;
	gdouble      steam;
	gdouble      fire;
	gdouble      lift;
};

LRG_AVAILABLE_IN_ALL
GType lrg_bond_vessel_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BOND_VESSEL (lrg_bond_vessel_get_type ())

/**
 * lrg_bond_vessel_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_bond_vessel_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondVessel * lrg_bond_vessel_copy (const LrgBondVessel *self);

/**
 * lrg_bond_vessel_free:
 * @self: (nullable) (transfer full): an #LrgBondVessel
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_vessel_free (LrgBondVessel *self);

/**
 * LrgBondSlick:
 * @id: its number
 * @liquid: which liquid
 * @position: (array fixed-size=3): its middle
 * @radius: metres
 * @thickness: metres
 * @mass: kg
 * @temperature: K
 * @fire: W it gives off
 * @flame: height of the flame, metres
 * @on_water: whether it floats
 *
 * Something spilled that does not mix with what is below: oil on water, petrol
 * on a floor.
 *
 * Since: 0.36
 */
struct _LrgBondSlick
{
	guint    id;
	guint    liquid;
	gfloat   position[3];
	gdouble  radius;
	gdouble  thickness;
	gdouble  mass;
	gdouble  temperature;
	gdouble  fire;
	gdouble  flame;
	gboolean on_water;
};

LRG_AVAILABLE_IN_ALL
GType lrg_bond_slick_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BOND_SLICK (lrg_bond_slick_get_type ())

/**
 * lrg_bond_slick_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_bond_slick_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondSlick * lrg_bond_slick_copy (const LrgBondSlick *self);

/**
 * lrg_bond_slick_free:
 * @self: (nullable) (transfer full): an #LrgBondSlick
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_slick_free (LrgBondSlick *self);

/**
 * LrgBondLedger:
 * @liquid: (array fixed-size=8): kg of each liquid there is: in vessels, pipes,
 *   slicks, dew and on the floors of the #LrgLiquidFlow
 * @liquid_left: (array fixed-size=8): kg that went to open water, drains and
 *   places without a floor, less what came from there
 * @liquid_made: (array fixed-size=8): kg that dew made less what evaporated and
 *   burned
 * @gas: (array fixed-size=14): kg of each #LrgAirSpecies: in vessels, bubbles, in
 *   solution and in the rooms of the #LrgAirGas
 * @gas_left: (array fixed-size=14): kg that went outside
 * @gas_made: (array fixed-size=14): kg that evaporating and fire made, less what
 *   they took
 * @energy: J in all of that
 * @energy_left: J that left with it
 * @heat: J that heaters and fires gave less what went into walls and water
 *   outside
 * @work: J that liquid did on gas by pressing it together
 * @impulse: (array fixed-size=3): N s that jets gave to what they went into; the
 *   vessels they left got as much the other way
 *
 * The books.  @liquid + @liquid_left - @liquid_made and @gas + @gas_left -
 * @gas_made never change but by what lrg_bond_fill() and the like put in; all of
 * @liquid_made and @gas_made together are 0; @energy + @energy_left - @heat -
 * @work does not change either.  Air, floors or a hull that join put in what they
 * have; when they are taken away that has left with them.  What lrg_bond_load()
 * changes has left, or come from outside.
 *
 * Since: 0.36
 */
struct _LrgBondLedger
{
	gdouble liquid[LRG_BOND_MAX_LIQUIDS];
	gdouble liquid_left[LRG_BOND_MAX_LIQUIDS];
	gdouble liquid_made[LRG_BOND_MAX_LIQUIDS];
	gdouble gas[LRG_AIR_N_SPECIES];
	gdouble gas_left[LRG_AIR_N_SPECIES];
	gdouble gas_made[LRG_AIR_N_SPECIES];
	gdouble energy;
	gdouble energy_left;
	gdouble heat;
	gdouble work;
	gdouble impulse[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_bond_ledger_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BOND_LEDGER (lrg_bond_ledger_get_type ())

/**
 * lrg_bond_ledger_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_bond_ledger_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBondLedger * lrg_bond_ledger_copy (const LrgBondLedger *self);

/**
 * lrg_bond_ledger_free:
 * @self: (nullable) (transfer full): an #LrgBondLedger
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_ledger_free (LrgBondLedger *self);

#define LRG_TYPE_BOND (lrg_bond_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBond, lrg_bond, LRG, BOND, GObject)

/**
 * lrg_bond_new:
 *
 * Liquid 0 is water.  Without an #LrgAirGas all around is ordinary air.
 *
 * Returns: (transfer full): a new #LrgBond
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBond * lrg_bond_new (void);

/**
 * lrg_bond_set_air:
 * @self: an #LrgBond
 * @gas: (nullable): the rooms, or %NULL for none
 *
 * Joins rooms with air.  Call lrg_bond_step() before lrg_air_gas_step().  The
 * snapshots of @gas must not have the liquid in them as something solid.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_set_air (LrgBond   *self,
                       LrgAirGas *gas);

/**
 * lrg_bond_set_flow:
 * @self: an #LrgBond
 * @flow: (nullable): the floors, or %NULL for none
 * @liquid: (nullable): the name of what is on them, %NULL for water
 *
 * Joins floors with liquid.  From then on the air of the rooms presses on it, and
 * it takes room from the air.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_set_flow (LrgBond       *self,
                        LrgLiquidFlow *flow,
                        const gchar   *liquid);

/**
 * lrg_bond_add_water:
 * @self: an #LrgBond
 * @field: open water: a sea, a lake
 * @liquid: (nullable): what it is of, %NULL for water
 *
 * Joins open water, which has no end: what comes from it does not lower it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_add_water (LrgBond        *self,
                         LrgLiquidField *field,
                         const gchar    *liquid);

/**
 * lrg_bond_remove_water:
 * @self: an #LrgBond
 * @field: what was given to lrg_bond_add_water()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_remove_water (LrgBond        *self,
                            LrgLiquidField *field);

/**
 * lrg_bond_find_liquid:
 * @self: an #LrgBond
 * @name: one of lrg_liquid_list_presets()
 *
 * The number of a liquid, which it gets when it is asked for first.
 *
 * Returns: 0 to %LRG_BOND_MAX_LIQUIDS - 1, or -1 when there is no such liquid
 *   or no number left
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gint lrg_bond_find_liquid (LrgBond     *self,
                           const gchar *name);

/**
 * lrg_bond_get_liquid_name:
 * @self: an #LrgBond
 * @liquid: its number
 *
 * Returns: (transfer none) (nullable): the name, %NULL for a number nothing has
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_bond_get_liquid_name (LrgBond *self,
                                        guint    liquid);

/**
 * lrg_bond_add_vessel:
 * @self: an #LrgBond
 * @position: (array fixed-size=3): the middle of its bottom
 * @area: m2 across, the same at every height
 * @height: metres inside
 * @air: (nullable): the gas in it, %NULL for the air that is there
 *
 * Something that holds liquid and gas.  It is closed until ways join it: a
 * bell has one at its bottom, a bucket one at its top.
 *
 * Returns: its number, never 0; 0 when it was refused
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_bond_add_vessel (LrgBond            *self,
                           const gfloat       *position,
                           gdouble             area,
                           gdouble             height,
                           const LrgAirSample *air);

/**
 * lrg_bond_remove_vessel:
 * @self: an #LrgBond
 * @vessel: its number
 *
 * Takes it away with its ways.  What was in it has left.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_remove_vessel (LrgBond *self,
                             guint    vessel);

/**
 * lrg_bond_move_vessel:
 * @self: an #LrgBond
 * @vessel: its number
 * @position: (array fixed-size=3): the middle of its bottom
 *
 * Moves it, upright, with the ends of ways that are in it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_move_vessel (LrgBond      *self,
                           guint         vessel,
                           const gfloat *position);

/**
 * lrg_bond_set_vessel_displaces:
 * @self: an #LrgBond
 * @vessel: its number
 * @displaces: whether it takes room in the liquid around it; it does at first
 *
 * A vessel under water pushes away as much as it is large, whether air or water
 * is in it: that raises the level of a flood or a closed basin.  Not when a solid
 * body around it does that already.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_set_vessel_displaces (LrgBond *self,
                                    guint    vessel,
                                    gboolean displaces);

/**
 * lrg_bond_get_vessels:
 * @self: an #LrgBond
 *
 * The liquid in all vessels, for lrg_buoyancy_add_field(): bodies float in tanks
 * then, raise the level by the room they take, and make a full one run over
 * through what is open.  A vessel is taken for a square around its middle.
 *
 * Returns: (transfer none): liquid; there is none in it once @self is gone
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidField * lrg_bond_get_vessels (LrgBond *self);

/**
 * lrg_bond_set_heat:
 * @self: an #LrgBond
 * @vessel: its number
 * @watts: what a burner gives to the liquid in it, or to the gas when it is dry
 * @wall: W/(m2 K) through its walls to what is around it: 5 for thin ones, 0.5
 *   with insulation, 0 for none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_set_heat (LrgBond *self,
                        guint    vessel,
                        gdouble  watts,
                        gdouble  wall);

/**
 * lrg_bond_fill:
 * @self: an #LrgBond
 * @vessel: its number
 * @liquid: the number of a liquid
 * @mass: kg; less than 0 takes it out
 * @temperature: K
 *
 * Puts liquid into a vessel.  The gas in it is not pressed together: as much of
 * it leaves.
 *
 * Returns: the kg that fitted in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bond_fill (LrgBond *self,
                       guint    vessel,
                       guint    liquid,
                       gdouble  mass,
                       gdouble  temperature);

/**
 * lrg_bond_get_vessel:
 * @self: an #LrgBond
 * @vessel: its number
 * @out: (out caller-allocates): how it is
 *
 * Returns: %FALSE when there is no such vessel
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_bond_get_vessel (LrgBond       *self,
                              guint          vessel,
                              LrgBondVessel *out);

/**
 * lrg_bond_add_way:
 * @self: an #LrgBond
 * @way: how it is
 * @primed: whether a pipe is full of the liquid at its beginning
 *
 * Returns: its number, 0 when it was refused
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_bond_add_way (LrgBond          *self,
                        const LrgBondWay *way,
                        gboolean          primed);

/**
 * lrg_bond_set_way:
 * @self: an #LrgBond
 * @number: the number of a way
 * @way: how it is now: a valve turned, a pump switched on
 *
 * Changes it.  What is in a pipe stays there, as far as there is room.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_set_way (LrgBond          *self,
                       guint             number,
                       const LrgBondWay *way);

/**
 * lrg_bond_remove_way:
 * @self: an #LrgBond
 * @number: the number of a way
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_remove_way (LrgBond *self,
                          guint    number);

/**
 * lrg_bond_get_flow:
 * @self: an #LrgBond
 * @number: the number of a way
 * @out: (out caller-allocates): what went through it in the last step
 *
 * Returns: %FALSE when there is no such way
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_bond_get_flow (LrgBond     *self,
                            guint        number,
                            LrgBondFlow *out);

/**
 * lrg_bond_release:
 * @self: an #LrgBond
 * @point: (array fixed-size=3): where
 * @species: which gas
 * @mass: kg
 * @temperature: K
 * @diameter: of its bubbles, m
 *
 * Lets gas out.  Under water it rises in bubbles, which grow as the pressure
 * falls (Boyle), give some of it to the water, and join the air above; in air it
 * is there at once.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_release (LrgBond       *self,
                       const gfloat  *point,
                       LrgAirSpecies  species,
                       gdouble        mass,
                       gdouble        temperature,
                       gdouble        diameter);

/**
 * lrg_bond_get_bubbles:
 * @self: an #LrgBond
 * @out_n: (out): floats
 *
 * Clouds of bubbles that rise: x, y, z, radius of the cloud, diameter of a
 * bubble, and the share of gas in the cloud, six each.
 *
 * Returns: (transfer none) (array length=out_n): valid until the next call
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_bond_get_bubbles (LrgBond *self,
                                     guint   *out_n);

/**
 * lrg_bond_pour:
 * @self: an #LrgBond
 * @point: (array fixed-size=3): where
 * @liquid: the number of a liquid
 * @mass: kg
 * @temperature: K
 *
 * Pours something out.  What mixes with the liquid on the floor joins it; the
 * rest becomes a slick, also on open water.  Water on a burning slick cools it or,
 * when the oil is hotter than water boils, throws it into the air.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_pour (LrgBond      *self,
                    const gfloat *point,
                    guint         liquid,
                    gdouble       mass,
                    gdouble       temperature);

/**
 * lrg_bond_ignite:
 * @self: an #LrgBond
 * @point: (array fixed-size=3): where
 * @radius: metres
 *
 * A flame held to whatever there is: slicks, vessels and the air itself catch fire
 * when their vapour can.
 *
 * Returns: whether anything burns now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_bond_ignite (LrgBond      *self,
                          const gfloat *point,
                          gdouble       radius);

/**
 * lrg_bond_get_slicks:
 * @self: an #LrgBond
 *
 * Returns: (transfer none) (element-type LrgBondSlick): what lies about; valid
 *   until the next call
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_bond_get_slicks (LrgBond *self);

/**
 * lrg_bond_add_pane:
 * @self: an #LrgBond
 * @point: (array fixed-size=3): on the side that is looked at, a little before it
 * @behind: (array fixed-size=3): on the other side
 * @area: m2
 * @conductance: of the pane alone, W/(m2 K): 250 for 4 mm of glass, 6 for double
 *   glazing
 * @capacity: J/(m2 K): 8000 for 4 mm of glass
 *
 * A window, a mirror, a cold pipe: steam becomes dew on it when it is colder than
 * the dew point, and it dries again.
 *
 * Returns: its number
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_bond_add_pane (LrgBond      *self,
                         const gfloat *point,
                         const gfloat *behind,
                         gdouble       area,
                         gdouble       conductance,
                         gdouble       capacity);

/**
 * lrg_bond_get_pane:
 * @self: an #LrgBond
 * @pane: its number
 * @out_dew: (out) (optional): kg/m2 of water on it: from 0.005 it is white, at 0.1
 *   drops run down
 * @out_temperature: (out) (optional): K
 *
 * Returns: %FALSE when there is no such pane
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_bond_get_pane (LrgBond *self,
                            guint    pane,
                            gdouble *out_dew,
                            gdouble *out_temperature);

/**
 * lrg_bond_remove_pane:
 * @self: an #LrgBond
 * @pane: its number
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_remove_pane (LrgBond *self,
                           guint    pane);

/**
 * lrg_bond_get_pressure:
 * @self: an #LrgBond
 * @point: (array fixed-size=3): anywhere outside of vessels
 * @out_wet: (out) (optional): whether it is in liquid
 *
 * Returns: Pa, of the air or the liquid there
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bond_get_pressure (LrgBond      *self,
                               const gfloat *point,
                               gboolean     *out_wet);

/**
 * lrg_bond_get_load:
 * @self: an #LrgBond
 * @center: (array fixed-size=3): the middle of a door, hatch or wall
 * @normal: (array fixed-size=3): across it
 * @up: (array fixed-size=3): along its height
 * @width: metres
 * @height: metres
 * @reach: metres from the middle to where the pressures are looked for
 * @out_center: (out caller-allocates) (optional) (array fixed-size=3): where the
 *   force acts
 *
 * What air and liquid press on something flat.
 *
 * Returns: N along @normal: more than 0 when more presses from behind
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_bond_get_load (LrgBond      *self,
                           const gfloat *center,
                           const gfloat *normal,
                           const gfloat *up,
                           gdouble       width,
                           gdouble       height,
                           gdouble       reach,
                           gfloat       *out_center);

/**
 * lrg_bond_get_muffling:
 * @self: an #LrgBond
 * @from: (array fixed-size=3): where a sound is under water
 * @to: (array fixed-size=3): who hears it there
 * @out_gain: (out caller-allocates) (array fixed-size=8): a factor on its
 *   pressure in the octaves from 63 Hz to 8 kHz
 *
 * What clouds of bubbles between the two leave of a sound: each is a layer of a
 * mixture that is as heavy as water and as soft as air (Commander and Prosperetti
 * 1989; Wood 1930 for low notes).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_get_muffling (LrgBond      *self,
                            const gfloat *from,
                            const gfloat *to,
                            gfloat       *out_gain);

/**
 * lrg_bond_step:
 * @self: an #LrgBond
 * @dt: seconds
 *
 * Goes on in time, in as many parts as it needs.  Any @dt is stable.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_step (LrgBond *self,
                    gdouble  dt);

/**
 * lrg_bond_get_ledger:
 * @self: an #LrgBond
 * @out: (out caller-allocates): the books
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_get_ledger (LrgBond       *self,
                          LrgBondLedger *out);

/**
 * lrg_bond_save:
 * @self: an #LrgBond
 *
 * What is in vessels and pipes, how far these are open and what their pumps do,
 * slicks, dew, bubbles and what is dissolved, as text; not the rooms and floors,
 * which save themselves.  Give things a key with lrg_bond_set_key() when they come
 * and go.
 *
 * Returns: (transfer full): for lrg_bond_load()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_bond_save (LrgBond *self);

/**
 * lrg_bond_load:
 * @self: an #LrgBond in which the vessels, ways and panes are already made
 * @text: from lrg_bond_save()
 * @out_unfit: (out) (optional) (nullable) (transfer full) (array zero-terminated=1):
 *   what is only in the text or only in @self, or is not possible, such as "vessel
 *   Tank"; %NULL when all of it fits
 *
 * What the text has goes to the vessel, way or pane with the same key, else to that
 * with the same name, whatever their order; those without either are taken one after
 * the other.  What does not fit stays as it was.  A vessel that has become too small is
 * full.
 *
 * Returns: %FALSE, and nothing changed, when the text is damaged or of something
 *   else
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_bond_load (LrgBond      *self,
                        const gchar  *text,
                        GStrv        *out_unfit);

/**
 * lrg_bond_set_key:
 * @self: an #LrgBond
 * @number: that of a vessel, way or pane
 * @key: (nullable): what a saved game knows it by: the GUID of an entity
 * @name: (nullable): what it is known by when nothing has the key, as with entities
 *   that get another GUID each time a level is loaded
 *
 * Things with the same key are told apart by their order.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_bond_set_key (LrgBond     *self,
                       guint        number,
                       const gchar *key,
                       const gchar *name);

G_END_DECLS
