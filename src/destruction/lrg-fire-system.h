/* lrg-fire-system.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFireSystem: fire and heat that spread through the destructibles of
 * one #LrgDestructionWorld. Heat lives in a sparse grid of cubic cells
 * made only where something is hot; a cell that holds flammable matter
 * (found through the destructibles' public API) ignites over its
 * material's ignition temperature, burns its fuel, heats its neighbours
 * and queues thermal #LrgDamageEvent s into the world, so every
 * destructible is weakened through its normal damage path. Deterministic
 * and #LrgSimStateful.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-world.h"
#include "lrg-fire-profile.h"

G_BEGIN_DECLS

#define LRG_TYPE_FIRE_SYSTEM (lrg_fire_system_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFireSystem, lrg_fire_system, LRG, FIRE_SYSTEM, GObject)

/**
 * LrgFireCellFunc:
 * @position: (array fixed-size=3): the cell's centre in world units
 * @temperature: its temperature in K
 * @fuel_fraction: the fuel left, 0 .. 1 (0 for a cell that never held
 *   fuel)
 * @burning: whether it burns
 * @user_data: the data given to lrg_fire_system_foreach_cell()
 *
 * Called for each cell by lrg_fire_system_foreach_cell(). It must not
 * change the fire system.
 *
 * Since: 0.17
 */
typedef void (*LrgFireCellFunc) (const gdouble *position,
                                 gdouble        temperature,
                                 gdouble        fuel_fraction,
                                 gboolean       burning,
                                 gpointer       user_data);

/**
 * LrgFireFuelFunc:
 * @self: the fire system
 * @min: (array fixed-size=3): the cell's lowest corner
 * @max: (array fixed-size=3): the cell's highest corner
 * @material: (out) (transfer none) (nullable): the name of the material
 *   in the cell (a string that outlives the call: a material's name, a
 *   literal), or %NULL for air
 * @fraction: (out): the share of the cell's volume that material fills,
 *   0 .. 1
 * @owner_id: (out) (transfer none) (nullable): the id of the destructible
 *   the matter belongs to, or %NULL
 * @user_data: the data given to lrg_fire_system_set_fuel_func()
 *
 * Answers "what is in this cell" for matter the built-in discovery does
 * not see (scenery that is not a destructible), or to overrule it. The
 * built-in discovery reads a prepared #LrgDestructibleMesh chunk by
 * chunk and asks every other destructible where its matter is
 * (lrg_destructible_get_occupancy(): solid voxels, standing tiles, solid
 * pixels, ground, the inside of a mesh), so voxel worlds and tilemaps
 * need no function. It must be a pure function of the simulation state.
 *
 * Returns: %TRUE when it answered; %FALSE to use the built-in discovery
 *   for this cell
 *
 * Since: 0.17
 */
typedef gboolean (*LrgFireFuelFunc) (LrgFireSystem  *self,
                                     const gdouble  *min,
                                     const gdouble  *max,
                                     const gchar   **material,
                                     gdouble        *fraction,
                                     const gchar   **owner_id,
                                     gpointer        user_data);

/**
 * lrg_fire_system_new:
 * @world: the destruction world whose destructibles burn
 *
 * Creates a fire system bound to @world. It keeps a reference on the
 * world (the world keeps none on the fire system) and listens to its
 * #LrgDestructionWorld::event-applied signal for heat sources. Defaults:
 * 0.5 m cells, 293.15 K ambient, no wind, no budget, damage every 0.5 s.
 *
 * Returns: (transfer full): a new #LrgFireSystem
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgFireSystem *
lrg_fire_system_new (LrgDestructionWorld *world);

/**
 * lrg_fire_system_get_world:
 * @self: an #LrgFireSystem
 *
 * Returns: (transfer none): the destruction world
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld *
lrg_fire_system_get_world (LrgFireSystem *self);

/**
 * lrg_fire_system_set_profile:
 * @self: an #LrgFireSystem
 * @material_name: the name of a material (lrg_destruction_material_get_name())
 * @profile: (nullable): how that material burns (copied), or %NULL to go
 *   back to lrg_fire_profile_new_preset() for the name
 * @error: (nullable): return location for a #GError
 *
 * Overrides how a material burns. It applies to cells from then on,
 * also to those already burning. Profiles are simulation settings: they
 * are part of the saved state.
 *
 * Returns: %TRUE on success, %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for an empty name or an
 *   invalid profile
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_fire_system_set_profile (LrgFireSystem         *self,
                             const gchar           *material_name,
                             const LrgFireProfile  *profile,
                             GError               **error);

/**
 * lrg_fire_system_get_profile:
 * @self: an #LrgFireSystem
 * @material_name: (nullable): the name of a material
 * @out: (out caller-allocates): the profile in use for that name: the
 *   override, else the preset, else "does not burn"
 *
 * Returns: %TRUE when the profile is an override set with
 *   lrg_fire_system_set_profile()
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_fire_system_get_profile (LrgFireSystem  *self,
                             const gchar    *material_name,
                             LrgFireProfile *out);

/**
 * lrg_fire_system_set_fuel_func:
 * @self: an #LrgFireSystem
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   the function that says what a cell holds, or %NULL for the built-in
 *   discovery only
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Sets a function asked before the built-in discovery for every new
 * cell. The function is not part of the saved state: set the same one
 * on every peer and after loading.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_set_fuel_func (LrgFireSystem   *self,
                               LrgFireFuelFunc  func,
                               gpointer         user_data,
                               GDestroyNotify   destroy);

/**
 * LrgFireAirFunc:
 * @self: the fire system
 * @position: (array fixed-size=3): the centre of a cell that burns
 * @energy: joules of its fuel that would burn in this step, on the scale of
 *   #LrgFireProfile.fuel_density
 * @temperature: of the cell, in K
 * @user_data: the data given to lrg_fire_system_set_air_func()
 *
 * How much of it there is air for.
 *
 * Returns: 0 .. 1
 *
 * Since: 0.36
 */
typedef gdouble (*LrgFireAirFunc) (LrgFireSystem *self,
                                   const gdouble *position,
                                   gdouble        energy,
                                   gdouble        temperature,
                                   gpointer       user_data);

/**
 * lrg_fire_system_set_air_func:
 * @self: an #LrgFireSystem
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   asked in every step for every cell that burns; %NULL for air enough
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Lets fire need oxygen: cells burn by the share @func gives, and cool out
 * without it.  lrg_air_flow_add_fire() connects a fire to the air of a level.
 * It is no part of the saved state.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_set_air_func (LrgFireSystem  *self,
                              LrgFireAirFunc  func,
                              gpointer        user_data,
                              GDestroyNotify  destroy);

/**
 * lrg_fire_system_set_ambient_temperature:
 * @self: an #LrgFireSystem
 * @temperature: the temperature in K everything cools towards
 *   (0 .. 10000)
 *
 * Sets the ambient temperature (default 293.15 K, 20 °C). Cells keep
 * their temperature and cool or warm towards the new value.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_set_ambient_temperature (LrgFireSystem *self,
                                         gdouble        temperature);

/**
 * lrg_fire_system_get_ambient_temperature:
 * @self: an #LrgFireSystem
 *
 * Returns: the ambient temperature in K
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_fire_system_get_ambient_temperature (LrgFireSystem *self);

/**
 * lrg_fire_system_set_wind:
 * @self: an #LrgFireSystem
 * @wind: (array fixed-size=3) (nullable): the wind velocity in m/s, or
 *   %NULL for calm
 *
 * Sets the wind. Heat moves faster downwind and slower upwind (each
 * m/s along a direction adds #LrgFireSystem:wind-gain to that
 * direction's rate, within 0.1x .. 3x), so a fire spreads with the
 * wind. Non-finite components are refused.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_set_wind (LrgFireSystem *self,
                          const gdouble *wind);

/**
 * lrg_fire_system_get_wind:
 * @self: an #LrgFireSystem
 * @out: (out caller-allocates) (array fixed-size=3): the wind in m/s
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_get_wind (LrgFireSystem *self,
                          gdouble       *out);

/**
 * lrg_fire_system_set_budget:
 * @self: an #LrgFireSystem
 * @max_cells: the most cells one lrg_fire_system_step() advances; 0 for
 *   no limit
 *
 * Limits the work of a step. Cells are served round-robin in sorted
 * order from where the last step stopped, and a cell that waited is
 * advanced by all the time that passed since its last turn, so a
 * budgeted fire burns as long as an unbudgeted one, in coarser steps.
 * The budget is a simulation setting (part of the saved state).
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_set_budget (LrgFireSystem *self,
                            guint          max_cells);

/**
 * lrg_fire_system_get_budget:
 * @self: an #LrgFireSystem
 *
 * Returns: the most cells a step advances; 0 for no limit
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_fire_system_get_budget (LrgFireSystem *self);

/**
 * lrg_fire_system_ignite:
 * @self: an #LrgFireSystem
 * @position: (array fixed-size=3): the centre of the heat source
 * @radius: its radius in m (>= 0; at most 32 cells)
 * @temperature: its temperature in K
 *
 * A heat source (a torch, a spark, a flamethrower tick): every cell
 * whose centre lies within @radius, and always the cell holding
 * @position, is raised to at least @temperature (capped at
 * #LrgFireSystem:max-temperature). Cells are created as needed; those
 * with flammable matter over its ignition temperature start to burn at
 * the next lrg_fire_system_step(). Call it on the fixed step.
 *
 * Returns: the number of cells heated
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_fire_system_ignite (LrgFireSystem *self,
                        const gdouble *position,
                        gdouble        radius,
                        gdouble        temperature);

/**
 * lrg_fire_system_add_heat:
 * @self: an #LrgFireSystem
 * @position: (array fixed-size=3): where
 * @joules: how much, not less than 0
 *
 * Puts heat into the cell at @position: an electric arc, a hot pipe. The cell gets
 * warmer by it, as much as #LrgFireSystem:heat-capacity and its size say, up to
 * #LrgFireSystem:max-temperature. What burns there lights when it is hot enough, at the
 * next lrg_fire_system_step(). Call it on the fixed step.
 *
 * Returns: the joules that the cell took; the rest is still the caller's
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_fire_system_add_heat (LrgFireSystem *self,
                          const gdouble *position,
                          gdouble        joules);

/**
 * lrg_fire_system_extinguish:
 * @self: an #LrgFireSystem
 * @position: (array fixed-size=3): the centre (where the water lands)
 * @radius: the radius in m (>= 0)
 * @cooling: how many K every cell in reach is cooled by (>= 0), not
 *   below the ambient temperature
 *
 * Water or foam: cools the existing cells whose centre lies within
 * @radius (and the cell holding @position). A burning cell cooled below
 * its smoulder limit (half-way between ambient and its ignition
 * temperature) goes out and keeps the fuel it has left; one that stays
 * hotter burns on.
 *
 * Returns: the number of burning cells put out
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_fire_system_extinguish (LrgFireSystem *self,
                            const gdouble *position,
                            gdouble        radius,
                            gdouble        cooling);

/**
 * lrg_fire_system_step:
 * @self: an #LrgFireSystem
 * @dt: the fixed step in seconds (>= 0)
 *
 * One fixed step, stable for any @dt: heat moves between neighbouring
 * cells (upward and downwind faster), cells cool towards ambient, fuel
 * over its ignition temperature starts to burn, burning cells use fuel
 * and make heat, hot cells make their missing neighbours, cold ones are
 * dropped. Every #LrgFireSystem:damage-interval seconds each burning
 * cell queues one thermal damage event into the destruction world
 * (lrg_destruction_world_queue_damage()) and checks that its matter is
 * still there. Call it before lrg_destruction_world_step() so the
 * events are applied in the same tick. #LrgFireSystem::ignited and
 * #LrgFireSystem::burned-out are emitted at the end of the step.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_step (LrgFireSystem *self,
                      gdouble        dt);

/**
 * lrg_fire_system_get_cell_count:
 * @self: an #LrgFireSystem
 *
 * Returns: the number of live cells (hot air, heated or burning
 *   matter, partly burnt matter that went out)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_fire_system_get_cell_count (LrgFireSystem *self);

/**
 * lrg_fire_system_get_burning_count:
 * @self: an #LrgFireSystem
 *
 * Returns: the number of cells that burn
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_fire_system_get_burning_count (LrgFireSystem *self);

/**
 * lrg_fire_system_get_burnt_count:
 * @self: an #LrgFireSystem
 *
 * Cells whose fuel is used up are remembered (so what is left of the
 * matter there does not burn twice) until lrg_fire_system_clear().
 *
 * Returns: the number of burnt-out cells remembered
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_fire_system_get_burnt_count (LrgFireSystem *self);

/**
 * lrg_fire_system_foreach_cell:
 * @self: an #LrgFireSystem
 * @func: (scope call) (closure user_data): called for each live cell
 * @user_data: data for @func
 *
 * Visits every live cell in sorted order (by X, then Y, then Z cell
 * coordinate): the same order on every machine.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_foreach_cell (LrgFireSystem   *self,
                              LrgFireCellFunc  func,
                              gpointer         user_data);

/**
 * lrg_fire_system_sample_temperature:
 * @self: an #LrgFireSystem
 * @position: (array fixed-size=3): a world position
 *
 * Returns: the temperature in K of the cell holding @position; the
 *   ambient temperature where there is no cell
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_fire_system_sample_temperature (LrgFireSystem *self,
                                    const gdouble *position);

/**
 * lrg_fire_system_get_hottest:
 * @self: an #LrgFireSystem
 * @max: the most cells wanted (the length of the arrays)
 * @positions: (out caller-allocates) (array) (optional): 3 x @max
 *   doubles: the cells' centres
 * @temperatures: (out caller-allocates) (array) (optional): @max
 *   doubles: their temperatures in K
 *
 * The hottest burning cells, hottest first (ties: sorted cell order).
 * A game puts a point light at each (lrg_light_set_add_point_light()) so the
 * fire lights its surroundings.
 *
 * Returns: the number of cells written (at most @max)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_fire_system_get_hottest (LrgFireSystem *self,
                             guint          max,
                             gdouble       *positions,
                             gdouble       *temperatures);

/**
 * lrg_fire_system_clear:
 * @self: an #LrgFireSystem
 *
 * Removes every cell and forgets what burnt out (a level restart, after
 * lrg_destruction_world_restore_all()). Settings and profiles stay; the
 * system's clock and damage timer go back to 0.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_clear (LrgFireSystem *self);

/**
 * lrg_fire_system_set_time:
 * @self: an #LrgFireSystem
 * @time: the animation time in seconds
 *
 * Sets the time lrg_fire_system_draw() animates the flicker and the
 * rising smoke with. It is drawing state only: it never touches the
 * simulation, so it can run from the render clock.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_set_time (LrgFireSystem *self,
                          gdouble        time);

/**
 * lrg_fire_system_draw:
 * @self: an #LrgFireSystem
 * @camera_position: (nullable): the camera's world position; with it the
 *   smoke is drawn far to near
 *
 * Draws camera-facing additive flame quads on every burning cell and
 * darker smoke quads rising above it, in the material's flame and smoke
 * colours. Call it inside the 3D camera pass after the opaque geometry;
 * depth is tested but not written. Does nothing without a window.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_draw (LrgFireSystem    *self,
                      const GrlVector3 *camera_position);

/**
 * lrg_fire_system_release_gpu:
 * @self: an #LrgFireSystem
 *
 * Unloads the texture lrg_fire_system_draw() made. Call it before the
 * window closes.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void
lrg_fire_system_release_gpu (LrgFireSystem *self);

G_END_DECLS
