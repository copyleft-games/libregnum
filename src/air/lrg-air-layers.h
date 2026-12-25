/* lrg-air-layers.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirLayers: what the air of a room is made of at a height.  A room of
 * #LrgAirGas has one pressure and one mixture; this cuts it into horizontal
 * layers, so that propane and carbon dioxide sink into pits and cellars and
 * methane, hydrogen and hot air gather under the ceiling.  Gas creeps from
 * room to room through the part of each opening where it stands, heavy air
 * under light air changes places, and what is well mixed stays mixed.
 *
 * docs/modules/air/layers.org has the equations, their sources and the checks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-air-gas.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_LAYERS (lrg_air_layers_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirLayers, lrg_air_layers, LRG, AIR_LAYERS, GObject)

/**
 * LRG_AIR_MOST_LAYERS:
 *
 * How many layers a room can have.
 *
 * Since: 0.36
 */
#define LRG_AIR_MOST_LAYERS (16)

/**
 * lrg_air_layers_new:
 * @gas: the air in the rooms it layers
 *
 * The air of each room of @gas by height.  Every room begins with the mixture
 * that @gas has for it, the same at every height.  @gas stays the one that
 * knows pressure and what flows through openings; this says what the air is
 * made of where.  Step it after lrg_air_gas_step().
 *
 * Returns: (transfer full): a new #LrgAirLayers
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirLayers * lrg_air_layers_new (LrgAirGas *gas);

/**
 * lrg_air_layers_get_gas:
 * @self: an #LrgAirLayers
 *
 * Returns: (transfer none): the rooms it layers
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirGas * lrg_air_layers_get_gas (LrgAirLayers *self);

/**
 * lrg_air_layers_set_snapshot:
 * @self: an #LrgAirLayers
 * @snapshot: (nullable): the place as it is now
 *
 * Takes over a change of the place, after lrg_air_gas_set_snapshot().  Rooms
 * keep what stands at each height as far as they are the same; what is left
 * over against the rooms of the gas is counted in
 * lrg_air_layers_get_handover().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_layers_set_snapshot (LrgAirLayers   *self,
                                  LrgAirSnapshot *snapshot);

/**
 * lrg_air_layers_take_from_gas:
 * @self: an #LrgAirLayers
 *
 * Takes what the rooms of the gas hold now, keeping the shape of every
 * profile: for a saved game that was loaded, a host that said what its rooms
 * hold, or lrg_air_gas_fill().  Without it the layers would write what they
 * had back over it in the next step.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_layers_take_from_gas (LrgAirLayers *self);

/**
 * lrg_air_layers_step:
 * @self: an #LrgAirLayers
 * @dt: seconds, the same step the gas took
 *
 * Goes on in time: what the gas moved through each opening is taken from and
 * given to the layers it goes through, heavy air sinks past light air, and
 * everything mixes slowly.
 *
 * A step may be long: it is cut into parts of at most a tenth of a second, two
 * seconds in a step of many minutes, and shorter ones where much air rushes
 * through a small room, up to some 2000.  What the rooms were given since the last
 * step comes evenly over all of it.  A room whose air changes more than about 400
 * times in one step is even afterwards.  One call goes on for
 * %LRG_AIR_GAS_LONGEST_STEP at most.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_layers_step (LrgAirLayers *self,
                          gdouble       dt);

/**
 * lrg_air_layers_get_n_layers:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 *
 * Returns: how many layers it has, 0 for a room that is outside or none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_layers_get_n_layers (LrgAirLayers *self,
                                   guint         room);

/**
 * lrg_air_layers_get_layer:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 * @index: 0 for the lowest layer
 * @out_air: (out caller-allocates) (optional): the air in it, with the
 *   pressure at the middle of its height
 * @out_low: (out) (optional): metres, the bottom of it in the world
 * @out_high: (out) (optional): the top of it
 * @out_volume: (out) (optional): m3 of the room at that height, which a pit or
 *   a stairwell makes smaller than the rest
 *
 * One layer as it is.
 *
 * Returns: %FALSE when there is no such layer
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_layers_get_layer (LrgAirLayers *self,
                                   guint         room,
                                   guint         index,
                                   LrgAirSample *out_air,
                                   gdouble      *out_low,
                                   gdouble      *out_high,
                                   gdouble      *out_volume);

/**
 * lrg_air_layers_get_at:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 * @height: metres in the world
 * @out_air: (out caller-allocates): the air there
 *
 * The air at a height of a room, between the middles of the layers above and
 * below it, which is what breathing, flames and sound ask for.
 *
 * Returns: %FALSE when there is no such room (@out_air is left alone)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_layers_get_at (LrgAirLayers *self,
                                guint         room,
                                gdouble       height,
                                LrgAirSample *out_air);

/**
 * lrg_air_layers_sample:
 * @self: an #LrgAirLayers
 * @point: (array fixed-size=3): a point in the world
 * @out_air: (out caller-allocates): the air there
 *
 * lrg_air_layers_get_at() for the room at a point.
 *
 * Returns: %FALSE outside, in walls and where there is no room
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_layers_sample (LrgAirLayers *self,
                                const gfloat *point,
                                LrgAirSample *out_air);

/**
 * lrg_air_layers_release:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 * @height: metres in the world where it comes out
 * @species: what
 * @mass: kg; less than 0 takes it away from that height, as far as there is any
 * @temperature: its temperature in kelvin
 *
 * Puts something into a room at a height: a bottle that leaks on the floor, a
 * flare that burns at the ceiling.  lrg_air_gas_release() does the same for a
 * whole room.
 *
 * Returns: the kg that came in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_layers_release (LrgAirLayers  *self,
                                guint          room,
                                gdouble        height,
                                LrgAirSpecies  species,
                                gdouble        mass,
                                gdouble        temperature);

/**
 * lrg_air_layers_heat:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 * @height: metres in the world where the heat comes in
 * @joules: energy; less than 0 cools
 *
 * Warms the air of a room at a height: a fire on the floor, a lamp under the
 * ceiling, what a box of smoke gives back.  In the next step it rises from
 * there as a plume, and cold sinks.
 * lrg_air_gas_heat() spreads the same joules over the whole room.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_layers_heat (LrgAirLayers *self,
                          guint         room,
                          gdouble       height,
                          gdouble       joules);

/**
 * lrg_air_layers_stir:
 * @self: an #LrgAirLayers
 * @room: the number of a room, 0 for all of them
 * @strength: m2/s that is mixed between the layers besides, 0 for nothing;
 *   0.01 is somebody walking through, 0.1 a fan that runs
 *
 * People, fans and fights mix the layers of a room.  It lasts a second unless
 * it is said again, which is what a walking person does every step.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_layers_stir (LrgAirLayers *self,
                          guint         room,
                          gdouble       strength);

/**
 * lrg_air_layers_burn:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 * @height: metres in the world: where the fire is
 * @joules: what a fire of solid things wants to give off
 * @soot: kg of smoke for a kg of oxygen used
 *
 * A fire at a height: it takes the oxygen of the layer it burns in, and in the
 * next step its heat, carbon dioxide, water, carbon monoxide and soot rise from
 * there as a plume, so the air under the ceiling is hot and foul first.
 * lrg_air_gas_burn() does the same for a whole room, with the numbers
 * and their sources.
 *
 * Returns: the joules there was oxygen for
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_layers_burn (LrgAirLayers *self,
                             guint         room,
                             gdouble       height,
                             gdouble       joules,
                             gdouble       soot);

/**
 * lrg_air_layers_ignite:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 * @height: metres in the world: the height of the pilot light, the spark or
 *   the flame
 *
 * A flame at a height.  When the layer there can burn, the flame runs through
 * it and through every layer above and below it that can burn too, as fast as
 * that mixture burns, and the heat of it stays where it was: a room whose air
 * is flammable only under the ceiling has a flash there and keeps its floor.
 *
 * Returns: whether it caught
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_layers_ignite (LrgAirLayers *self,
                                guint         room,
                                gdouble       height);

/**
 * lrg_air_layers_get_burning:
 * @self: an #LrgAirLayers
 * @room: the number of a room
 * @out_low: (out) (optional): metres, the bottom of what burns
 * @out_high: (out) (optional): the top of it
 *
 * What a flame of lrg_air_layers_ignite() has reached.
 *
 * Returns: whether anything burns in that room
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_layers_get_burning (LrgAirLayers *self,
                                     guint         room,
                                     gdouble      *out_low,
                                     gdouble      *out_high);

/**
 * lrg_air_layers_get_flow:
 * @self: an #LrgAirLayers
 * @opening: the number of an opening of the snapshot
 * @out_a_to_b: (out) (optional): kg/s from #LrgAirOpening.room_a to room_b over
 *   all of its height in the last step
 * @out_b_to_a: (out) (optional): kg/s the other way, at the same time
 * @out_neutral: (out) (optional): the height in the world where the flow turns
 *   round, the middle of the opening when nothing flows
 *
 * What went through an opening by height.  Heavy gas leaves a room through the
 * bottom of a doorway while air comes back in above it, which is what
 * lrg_air_gas_get_flow() cannot tell apart from the pressure of the rooms
 * alone.
 *
 * Returns: %FALSE when no such opening is between two rooms with layers
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_layers_get_flow (LrgAirLayers *self,
                                  guint         opening,
                                  gdouble      *out_a_to_b,
                                  gdouble      *out_b_to_a,
                                  gdouble      *out_neutral);

/**
 * lrg_air_layers_get_total:
 * @self: an #LrgAirLayers
 * @out_mass: (out caller-allocates) (array fixed-size=12) (optional): kg of
 *   each #LrgAirSpecies in all layers, with what has left to the outside and
 *   into tanks
 * @out_energy: (out) (optional): joules, likewise
 *
 * What must stay the same but for sources, fires and what is put in.  The
 * layers keep it to rounding whatever the gas does.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_layers_get_total (LrgAirLayers *self,
                               gdouble      *out_mass,
                               gdouble      *out_energy);

/**
 * lrg_air_layers_get_handover:
 * @self: an #LrgAirLayers
 * @out_mass: (out) (optional): kg that the layers and the rooms of the gas
 *   disagreed about since the start, added up as absolute values
 * @out_energy: (out) (optional): joules likewise
 *
 * The ledger between the layers and #LrgAirGas: a level that only runs should
 * keep this at a rounding error of what is in it.  It grows where a room is
 * cut in two or joined, or where so much leaves a layer in one step that it
 * has to be held back.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_layers_get_handover (LrgAirLayers *self,
                                  gdouble      *out_mass,
                                  gdouble      *out_energy);

G_END_DECLS
