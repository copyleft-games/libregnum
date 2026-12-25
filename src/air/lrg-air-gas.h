/* lrg-air-gas.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGas: the air in the rooms of an #LrgAirSnapshot.  Each room has one
 * pressure, temperature and mixture; gas flows through openings, cracks, fans
 * and holes in tanks by the pressure and the weight of the air on both sides,
 * and takes heat from and gives it to the walls.  Mass and energy are kept to
 * rounding.
 *
 * docs/modules/air/gas.org has the equations, their sources and the checks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-air-grid.h"

G_BEGIN_DECLS

/**
 * LrgAirSpecies:
 * @LRG_AIR_NITROGEN: nitrogen, with the argon of air
 * @LRG_AIR_OXYGEN: oxygen
 * @LRG_AIR_CARBON_DIOXIDE: carbon dioxide
 * @LRG_AIR_WATER_VAPOUR: water vapour
 * @LRG_AIR_CARBON_MONOXIDE: carbon monoxide: toxic, burns
 * @LRG_AIR_METHANE: methane: lighter than air, burns
 * @LRG_AIR_PROPANE: propane: heavier than air, burns
 * @LRG_AIR_HYDROGEN_SULPHIDE: hydrogen sulphide: toxic, burns
 * @LRG_AIR_CHLORINE: chlorine: toxic, heavy
 * @LRG_AIR_HELIUM: helium
 * @LRG_AIR_SOOT: soot, solid particles that float
 * @LRG_AIR_TRACER: whatever a game wants to follow, a scent say
 * @LRG_AIR_PETROL_VAPOUR: vapour of petrol: more than twice as heavy as air,
 *   burns
 * @LRG_AIR_ETHANOL_VAPOUR: vapour of alcohol: heavier than air, burns
 *
 * What the air can hold.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_AIR_NITROGEN,
	LRG_AIR_OXYGEN,
	LRG_AIR_CARBON_DIOXIDE,
	LRG_AIR_WATER_VAPOUR,
	LRG_AIR_CARBON_MONOXIDE,
	LRG_AIR_METHANE,
	LRG_AIR_PROPANE,
	LRG_AIR_HYDROGEN_SULPHIDE,
	LRG_AIR_CHLORINE,
	LRG_AIR_HELIUM,
	LRG_AIR_SOOT,
	LRG_AIR_TRACER,
	LRG_AIR_PETROL_VAPOUR,
	LRG_AIR_ETHANOL_VAPOUR
} LrgAirSpecies;

/**
 * LRG_AIR_N_SPECIES:
 *
 * How many #LrgAirSpecies there are.
 *
 * Since: 0.36
 */
#define LRG_AIR_N_SPECIES (14)

LRG_AVAILABLE_IN_ALL
GType lrg_air_species_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_SPECIES (lrg_air_species_get_type ())

typedef struct _LrgAirSample LrgAirSample;

/**
 * LrgAirSample:
 * @velocity: (array fixed-size=3): m/s; 0 where a system does not know it
 * @pressure: absolute, in pascal
 * @temperature: kelvin
 * @density: kg/m3, everything in it together
 * @content: (array fixed-size=14): kg/m3 of each #LrgAirSpecies
 * @room: the number of the room it is in, 0 for none
 * @outside: whether that goes on beyond the grid
 *
 * The air at a point, or in a room.
 *
 * Since: 0.36
 */
struct _LrgAirSample
{
	gfloat   velocity[3];
	gdouble  pressure;
	gfloat   temperature;
	gfloat   density;
	gfloat   content[LRG_AIR_N_SPECIES];
	guint    room;
	gboolean outside;
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_sample_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_SAMPLE (lrg_air_sample_get_type ())

/**
 * lrg_air_sample_copy:
 * @sample: (nullable): an #LrgAirSample
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_sample_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSample * lrg_air_sample_copy (const LrgAirSample *sample);

/**
 * lrg_air_sample_free:
 * @sample: (transfer full) (nullable): an #LrgAirSample
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sample_free (LrgAirSample *sample);

/**
 * lrg_air_sample_init_standard:
 * @sample: (out caller-allocates): the sample to fill
 * @pressure: pascal
 * @temperature: kelvin
 * @humidity: relative humidity, 0 .. 1
 *
 * Ordinary air at rest.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sample_init_standard (LrgAirSample *sample,
                                   gdouble       pressure,
                                   gdouble       temperature,
                                   gdouble       humidity);

/**
 * lrg_air_sample_get_fraction:
 * @sample: an #LrgAirSample
 * @species: one of its gases
 *
 * The share of the molecules, which is also that of the volume and of the
 * pressure.  0 for %LRG_AIR_SOOT and %LRG_AIR_TRACER, which are no gases.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_sample_get_fraction (const LrgAirSample *sample,
                                     LrgAirSpecies       species);

/**
 * lrg_air_sample_get_speed_of_sound:
 * @sample: an #LrgAirSample
 *
 * Returns: m/s, from temperature and mixture; 0 in a vacuum
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_sample_get_speed_of_sound (const LrgAirSample *sample);

/**
 * lrg_air_sample_get_flammability:
 * @sample: an #LrgAirSample
 * @out_too_rich: (out) (optional): whether there is too much of it to burn
 *
 * How near the burning gases in it are to what a flame can go through: the
 * lower limits of the parts by Le Chatelier's rule, for the oxygen there is.
 *
 * Returns: 1 at the lower limit, more above it, 0 without anything that burns
 *   or with too little oxygen
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_sample_get_flammability (const LrgAirSample *sample,
                                         gboolean           *out_too_rich);

/**
 * LRG_AIR_GAS_LONGEST_STEP:
 *
 * The seconds that one lrg_air_gas_step() or lrg_air_layers_step() goes on for at
 * most: an hour.
 *
 * Since: 0.36
 */
#define LRG_AIR_GAS_LONGEST_STEP (3600.0)

#define LRG_TYPE_AIR_GAS (lrg_air_gas_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirGas, lrg_air_gas, LRG, AIR_GAS, GObject)

/**
 * LrgAirPressureFunc:
 * @point: (array fixed-size=3): the middle of an opening to the outside
 * @normal: (array fixed-size=3): from the building to the outside
 * @user_data: what was given with the function
 *
 * What wind adds to the pressure outside of an opening.
 *
 * Returns: pascal
 *
 * Since: 0.36
 */
typedef gdouble (*LrgAirPressureFunc) (const gfloat *point,
                                       const gfloat *normal,
                                       gpointer      user_data);

/**
 * lrg_air_gas_new:
 * @snapshot: (nullable): the rooms, or %NULL to give them later
 *
 * All rooms begin with the air of outside: 101325 Pa, 293.15 K, half as humid
 * as it can be.
 *
 * Returns: (transfer full): a new #LrgAirGas
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirGas * lrg_air_gas_new (LrgAirSnapshot *snapshot);

/**
 * lrg_air_gas_set_snapshot:
 * @self: an #LrgAirGas
 * @snapshot: (nullable): the place as it is now
 *
 * Takes over a change of the place.  Rooms keep their air; one that was parted
 * or joined gets the air that was where it is now.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_set_snapshot (LrgAirGas      *self,
                               LrgAirSnapshot *snapshot);

/**
 * lrg_air_gas_set_outside:
 * @self: an #LrgAirGas
 * @air: the air outside: its pressure is that at the height of 0 m; a
 *   @pressure of 0 is a vacuum
 *
 * Sets what is beyond the grid and in the rooms that go on there.  The rooms
 * keep what they have (lrg_air_gas_fill()).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_set_outside (LrgAirGas          *self,
                              const LrgAirSample *air);

/**
 * lrg_air_gas_get_outside:
 * @self: an #LrgAirGas
 * @out_air: (out caller-allocates): the air outside at the height of 0 m
 *
 * Reads lrg_air_gas_set_outside().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_get_outside (LrgAirGas    *self,
                              LrgAirSample *out_air);

/**
 * lrg_air_gas_set_wind_func:
 * @self: an #LrgAirGas
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): what wind
 *   does at openings, %NULL for calm
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Lets wind press on openings to the outside.  @func is called for each of
 * them once a step.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_set_wind_func (LrgAirGas          *self,
                                LrgAirPressureFunc  func,
                                gpointer            user_data,
                                GDestroyNotify      destroy);

/**
 * lrg_air_gas_fill:
 * @self: an #LrgAirGas
 * @room: the number of a room, 0 for all of them
 * @air: the air it gets: its pressure is that in the middle of the room, or
 *   for all of them that at the height of 0 m
 *
 * Exchanges the air of a room, and makes its walls as warm as that: for a
 * place that is set up, not for one that something has happened in.
 *
 * Returns: %FALSE when there is no such room, or it is outside
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_gas_fill (LrgAirGas          *self,
                           guint               room,
                           const LrgAirSample *air);

/**
 * lrg_air_gas_get_room:
 * @self: an #LrgAirGas
 * @room: the number of a room
 * @out_air: (out caller-allocates): its air; the pressure is that in the
 *   middle of its height
 *
 * The air of a room.  Rooms outside answer with the air of outside.
 *
 * Returns: %FALSE when there is no such room
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_gas_get_room (LrgAirGas    *self,
                               guint         room,
                               LrgAirSample *out_air);

/**
 * lrg_air_gas_release:
 * @self: an #LrgAirGas
 * @room: the number of a room
 * @species: what
 * @mass: kg; less than 0 takes it away, as far as there is any
 * @temperature: its temperature in kelvin
 *
 * Puts something into a room at once.  A room holds 1000 kg/m3.
 *
 * Returns: the kg that came in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_gas_release (LrgAirGas     *self,
                             guint          room,
                             LrgAirSpecies  species,
                             gdouble        mass,
                             gdouble        temperature);

/**
 * lrg_air_gas_heat:
 * @self: an #LrgAirGas
 * @room: the number of a room
 * @joules: energy; less than 0 cools
 *
 * Warms the air of a room.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_heat (LrgAirGas *self,
                       guint      room,
                       gdouble    joules);

/**
 * lrg_air_gas_burn:
 * @self: an #LrgAirGas
 * @room: the number of a room
 * @joules: what a fire of solid things wants to give off
 * @soot: kg of smoke for a kg of oxygen used
 *
 * A fire of wood, cloth or plastic in a room: 13.1 MJ for each kg of oxygen
 * (Huggett 1980), which becomes carbon dioxide and water, and with little
 * oxygen left carbon monoxide too.  Nothing burns below the limit of 13 % of
 * oxygen.
 *
 * Returns: the joules there was oxygen for
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_gas_burn (LrgAirGas *self,
                          guint      room,
                          gdouble    joules,
                          gdouble    soot);

/**
 * lrg_air_gas_ignite:
 * @self: an #LrgAirGas
 * @room: the number of a room
 *
 * A spark.  When the mixture can burn, a ball of flame grows through the room
 * in the next steps and its heat raises the pressure.
 *
 * Returns: whether it caught
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_gas_ignite (LrgAirGas *self,
                             guint      room);

/**
 * lrg_air_gas_add_source:
 * @self: an #LrgAirGas
 * @point: (array fixed-size=3): where it is
 * @species: what comes out
 * @rate: kg/s
 * @temperature: kelvin
 * @watts: heat that it gives off besides
 *
 * A pipe that leaks, a burner, a heater, a person who breathes out.  When
 * @point is in something solid it gives to the air beside that.
 *
 * Returns: its id
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_gas_add_source (LrgAirGas     *self,
                              const gfloat  *point,
                              LrgAirSpecies  species,
                              gdouble        rate,
                              gdouble        temperature,
                              gdouble        watts);

/**
 * lrg_air_gas_add_fan:
 * @self: an #LrgAirGas
 * @from: (array fixed-size=3): a point in the room it takes air from
 * @to: (array fixed-size=3): a point in the room it blows into; points in no
 *   room are outside, which makes it a vent.  From a point in a wall the duct
 *   goes on through it
 * @flow: m3/s that it moves with no pressure against it
 * @pressure: pascal against which it moves nothing
 *
 * A fan or a duct with one.
 *
 * Returns: its id
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_gas_add_fan (LrgAirGas    *self,
                           const gfloat *from,
                           const gfloat *to,
                           gdouble       flow,
                           gdouble       pressure);

/**
 * lrg_air_gas_add_tank:
 * @self: an #LrgAirGas
 * @point: (array fixed-size=3): where it stands
 * @volume: m3
 * @air: what is in it, with its pressure
 *
 * A closed tank or bottle.  lrg_air_gas_set_hole() opens it.
 *
 * Returns: its id
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_gas_add_tank (LrgAirGas          *self,
                            const gfloat       *point,
                            gdouble             volume,
                            const LrgAirSample *air);

/**
 * lrg_air_gas_set_hole:
 * @self: an #LrgAirGas
 * @tank: the id of a tank
 * @area: m2 of the hole, 0 to close it
 *
 * Opens a tank into the room it stands in.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_set_hole (LrgAirGas *self,
                           guint      tank,
                           gdouble    area);

/**
 * lrg_air_gas_get_tank:
 * @self: an #LrgAirGas
 * @tank: the id of a tank
 * @out_air: (out caller-allocates): what is in it
 * @out_rate: (out) (optional): kg/s that leave it
 *
 * Reads a tank.
 *
 * Returns: %FALSE when there is no such tank
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_gas_get_tank (LrgAirGas    *self,
                               guint         tank,
                               LrgAirSample *out_air,
                               gdouble      *out_rate);

/**
 * lrg_air_gas_remove:
 * @self: an #LrgAirGas
 * @id: the id of a source, fan or tank
 *
 * Takes it away.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_remove (LrgAirGas *self,
                         guint      id);

/**
 * lrg_air_gas_step:
 * @self: an #LrgAirGas
 * @dt: seconds
 *
 * Goes on in time.  Any @dt is stable: long ones, and those in which a room
 * would lose much of its air, are cut in parts, up to some 1200.  One call goes
 * on for %LRG_AIR_GAS_LONGEST_STEP at most: for a night, call it more often.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_step (LrgAirGas *self,
                       gdouble    dt);

/**
 * lrg_air_gas_get_flow:
 * @self: an #LrgAirGas
 * @opening: the number of an opening of the snapshot
 * @out_a_to_b: (out) (optional): kg/s from #LrgAirOpening.room_a to room_b
 * @out_b_to_a: (out) (optional): kg/s the other way, at the same time
 *
 * What went through an opening in the last step.
 *
 * Returns: %FALSE when there is no such opening
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_gas_get_flow (LrgAirGas *self,
                               guint      opening,
                               gdouble   *out_a_to_b,
                               gdouble   *out_b_to_a);

/**
 * lrg_air_gas_get_velocity:
 * @self: an #LrgAirGas
 * @point: (array fixed-size=3): a point in the world
 * @out: (out caller-allocates) (array fixed-size=3): m/s
 *
 * How the air of a room moves at a point: jets that come in through openings,
 * and the air that is drawn towards those it leaves by.
 *
 * Returns: %FALSE outside and in walls (@out is 0)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_gas_get_velocity (LrgAirGas    *self,
                                   const gfloat *point,
                                   gfloat       *out);

/**
 * lrg_air_gas_get_total:
 * @self: an #LrgAirGas
 * @out_mass: (out caller-allocates) (array fixed-size=14) (optional): kg of
 *   each species in rooms and tanks, with what has left to the outside
 * @out_energy: (out) (optional): joules, likewise with that taken by walls
 *
 * What must stay the same, but for sources, fires and lrg_air_gas_fill().
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_gas_get_total (LrgAirGas *self,
                            gdouble   *out_mass,
                            gdouble   *out_energy);

G_END_DECLS
