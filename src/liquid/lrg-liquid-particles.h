/* lrg-liquid-particles.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidParticles: liquid in three dimensions near the action: splashes,
 * jets, pouring, a glass that fills and falls over.  Particles carry the
 * liquid and its motion, a grid in between makes it incompressible (APIC,
 * Jiang and others 2015), on the graphics card or the processor.  Several
 * liquids of different weight and thickness can meet in it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../air/lrg-air-grid.h"
#include "../air/lrg-air-wave.h"
#include "../graphics/lrg-gpu-compute.h"
#include "../physics/lrg-physics-shape.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-liquid.h"
#include "lrg-liquid-matter.h"
#include "lrg-liquid-flow.h"

G_BEGIN_DECLS

/**
 * LRG_LIQUID_PARTICLES_MAX_LIQUIDS:
 *
 * How many liquids one #LrgLiquidParticles can hold.
 *
 * Since: 0.36
 */
#define LRG_LIQUID_PARTICLES_MAX_LIQUIDS (4)

/**
 * LRG_LIQUID_PARTICLES_PER_CELL:
 *
 * How many particles fill a cell.
 *
 * Since: 0.36
 */
#define LRG_LIQUID_PARTICLES_PER_CELL (8)

#define LRG_TYPE_LIQUID_PARTICLES (lrg_liquid_particles_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidParticles, lrg_liquid_particles, LRG, LIQUID_PARTICLES, GObject)

/**
 * lrg_liquid_particles_new:
 * @liquid: (nullable): the first liquid, %NULL for water
 * @min: (array fixed-size=3): smallest corner of the box it can be in
 * @size: (array fixed-size=3): size of the box in metres
 * @cell: edge of a cell in metres; a quarter of the smallest thing that should
 *   show: 0.004 for a glass, 0.03 for a splash in a pool
 * @max_particles: the most there will be
 * @backend: where to work; %LRG_AIR_BACKEND_AUTO takes the graphics card when
 *   it can
 * @compute: (nullable): the graphics card, %NULL for the one of the window
 * @error: return location for a #GError
 *
 * Creates an empty box.  All its sides are walls, until
 * lrg_liquid_particles_set_open_sides().
 *
 * Returns: (transfer full) (nullable): a new #LrgLiquidParticles, %NULL when
 *   %LRG_AIR_BACKEND_GPU was asked for and is not there, and when the box has
 *   more than 1023 cells on a side or 16 million in all
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidParticles * lrg_liquid_particles_new (const LrgLiquid  *liquid,
                                               const gfloat     *min,
                                               const gfloat     *size,
                                               gfloat            cell,
                                               guint             max_particles,
                                               LrgAirBackend     backend,
                                               LrgGpuCompute    *compute,
                                               GError          **error);

/**
 * lrg_liquid_particles_get_backend:
 * @self: an #LrgLiquidParticles
 *
 * Returns: where the work is done
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirBackend lrg_liquid_particles_get_backend (LrgLiquidParticles *self);

/**
 * lrg_liquid_particles_add_liquid:
 * @self: an #LrgLiquidParticles
 * @liquid: another liquid
 *
 * Returns: its number; the first one is 0
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_add_liquid (LrgLiquidParticles *self,
                                       const LrgLiquid    *liquid);

/**
 * lrg_liquid_particles_get_n_liquids:
 * @self: an #LrgLiquidParticles
 *
 * Returns: how many liquids there are, one at first
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_get_n_liquids (LrgLiquidParticles *self);

/**
 * lrg_liquid_particles_get_liquid:
 * @self: an #LrgLiquidParticles
 * @number: the number of a liquid
 *
 * Returns: (transfer none) (nullable): the liquid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgLiquid * lrg_liquid_particles_get_liquid (LrgLiquidParticles *self,
                                                   guint               number);

/**
 * LRG_LIQUID_PARTICLES_MAX_MATTERS:
 *
 * How many kinds of matter one #LrgLiquidParticles can carry.
 *
 * Since: 0.36
 */
#define LRG_LIQUID_PARTICLES_MAX_MATTERS (3)

/**
 * lrg_liquid_particles_add_matter:
 * @self: an #LrgLiquidParticles
 * @matter: what the liquid can carry from now on
 *
 * Salt, dye, mud: it moves with the liquid, spreads where that is stirred,
 * makes it heavier and coloured, and settles.  None is there until
 * lrg_liquid_particles_give_matter() or lrg_liquid_particles_set_added().
 *
 * Returns: its number, or %G_MAXUINT when there are
 *   %LRG_LIQUID_PARTICLES_MAX_MATTERS already
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_add_matter (LrgLiquidParticles    *self,
                                       const LrgLiquidMatter *matter);

/**
 * lrg_liquid_particles_get_matter:
 * @self: an #LrgLiquidParticles
 * @number: the number of a matter
 *
 * Returns: (transfer none) (nullable): the matter
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgLiquidMatter * lrg_liquid_particles_get_matter (LrgLiquidParticles *self,
                                                         guint               number);

/**
 * lrg_liquid_particles_set_added:
 * @self: an #LrgLiquidParticles
 * @temperature: in kelvin; 0: as each liquid's numbers are for
 * @matter: (array fixed-size=3) (nullable): kg/m3 of each matter; %NULL: none
 *
 * What liquid that is added from now on is like: that of
 * lrg_liquid_particles_add_box(), lrg_liquid_particles_add_ball(), and of jets
 * made after this.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_added (LrgLiquidParticles *self,
                                     gfloat              temperature,
                                     const gfloat       *matter);

/**
 * lrg_liquid_particles_set_surroundings:
 * @self: an #LrgLiquidParticles
 * @air_temperature: in kelvin
 * @air_transfer: W/(m2 K) through the surface: some 5 to 10 in a still room,
 *   50 in a wind; hot liquid shines as well.  0: no heat goes there
 * @wall_temperature: of all that is solid, in kelvin
 * @wall_transfer: W/(m2 K) into it: 200 for glass or stone, more for metal; 0:
 *   none
 *
 * Lets the liquid cool or warm.  Without this it keeps its heat.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_surroundings (LrgLiquidParticles *self,
                                            gfloat              air_temperature,
                                            gfloat              air_transfer,
                                            gfloat              wall_temperature,
                                            gfloat              wall_transfer);

/**
 * lrg_liquid_particles_give_heat:
 * @self: an #LrgLiquidParticles
 * @center: (array fixed-size=3): the middle of a ball
 * @radius: of it in metres
 * @joules: below 0 takes heat away
 *
 * Heats the liquid in a ball: a flame under it, a spark.  When there is none
 * there it waits until there is.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_give_heat (LrgLiquidParticles *self,
                                     const gfloat       *center,
                                     gfloat              radius,
                                     gdouble             joules);

/**
 * lrg_liquid_particles_give_matter:
 * @self: an #LrgLiquidParticles
 * @center: (array fixed-size=3): the middle of a ball
 * @radius: of it in metres
 * @matter: the number of a matter
 * @kilograms: how much
 *
 * Puts matter into the liquid in a ball: blood from a wound, mud that is
 * stirred up, a drop of ink.  When there is no liquid there it waits until
 * there is.  The liquid takes no more than lies in it as close as it can, the
 * density of the matter times its packing; what is beyond that is lost.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_give_matter (LrgLiquidParticles *self,
                                       const gfloat       *center,
                                       gfloat              radius,
                                       guint               matter,
                                       gdouble             kilograms);

/**
 * lrg_liquid_particles_read_loads:
 * @self: an #LrgLiquidParticles
 * @out_n: (out): how many
 *
 * What the particles carry, in the order of lrg_liquid_particles_read(): the
 * shares of the four liquids, kg/m3 of the three matters, and the temperature
 * in kelvin, 8 floats each.  On the graphics card this waits.
 *
 * Returns: (transfer none) (array length=out_n) (nullable): the numbers, valid
 *   until the next call, %NULL while no particle has numbers of its own
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_liquid_particles_read_loads (LrgLiquidParticles *self,
                                                guint              *out_n);

/**
 * lrg_liquid_particles_get_totals:
 * @self: an #LrgLiquidParticles
 * @out: (out caller-allocates): the sums
 *
 * Adds up everything there is.  On the graphics card this waits.
 *
 * Returns: %FALSE when only the volumes are known, as nothing carries anything
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_particles_get_totals (LrgLiquidParticles *self,
                                          LrgLiquidTotals    *out);

/**
 * lrg_liquid_particles_set_gravity:
 * @self: an #LrgLiquidParticles
 * @gravity: (array fixed-size=3): m/s2
 *
 * Sets which way is down.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_gravity (LrgLiquidParticles *self,
                                       const gfloat       *gravity);

/**
 * lrg_liquid_particles_set_quality:
 * @self: an #LrgLiquidParticles
 * @iterations: sweeps of the pressure solver a step; 40 at first. Deep liquid
 *   needs about as many as it is cells deep
 * @max_steps: the most steps one lrg_liquid_particles_advance() makes; 8 at
 *   first.  Fast liquid needs more, else it moves too far in one
 *
 * Weighs quality against time.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_quality (LrgLiquidParticles *self,
                                       guint               iterations,
                                       guint               max_steps);

/**
 * lrg_liquid_particles_set_tolerance:
 * @self: an #LrgLiquidParticles
 * @tolerance: what may be left of the forces, against the weight of the
 *   liquid; 0.01 at first, 0.001 for films and measurements
 *
 * How exactly the friction inside of thick liquid is solved.  It takes as many
 * rounds as that needs, whatever the viscosity; water has none of it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_tolerance (LrgLiquidParticles *self,
                                         gfloat              tolerance);

/**
 * lrg_liquid_particles_set_snapshot:
 * @self: an #LrgLiquidParticles
 * @snapshot: (nullable): the place, or %NULL for none
 *
 * Gives it the walls and floors of a place.  Cells here may be smaller than
 * there; call it again when the place changed.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_snapshot (LrgLiquidParticles *self,
                                        LrgAirSnapshot     *snapshot);

/**
 * lrg_liquid_particles_add_collider:
 * @self: an #LrgLiquidParticles
 * @shape: a sphere, capsule, cylinder, box or a compound of them
 * @matrix: (array fixed-size=16): where it is, rigid, column-major
 *
 * Adds a thing that can move and pushes the liquid.  Walls should be at least
 * a cell thick.
 *
 * Returns: its number, or %G_MAXUINT for a shape of another kind or with more
 *   than 64 parts in all
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_add_collider (LrgLiquidParticles *self,
                                         LrgPhysicsShape    *shape,
                                         const gfloat       *matrix);

/**
 * lrg_liquid_particles_move_collider:
 * @self: an #LrgLiquidParticles
 * @collider: the number of a collider
 * @matrix: (array fixed-size=16): where it is at the end of the next
 *   lrg_liquid_particles_advance()
 *
 * Moves a collider; its speed follows from the way it goes.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_move_collider (LrgLiquidParticles *self,
                                         guint               collider,
                                         const gfloat       *matrix);

/**
 * lrg_liquid_particles_remove_collider:
 * @self: an #LrgLiquidParticles
 * @collider: the number of a collider
 *
 * Takes a collider away.  Its number is not used again.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_remove_collider (LrgLiquidParticles *self,
                                           guint               collider);

/**
 * lrg_physics_shape_new_cup:
 * @radius: inside, in metres
 * @height: inside, in metres
 * @wall: thickness of wall and bottom
 *
 * A round cup, open at the top, its bottom's inner middle at the origin.
 *
 * Returns: (transfer full): a compound of 24 staves and a bottom
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgPhysicsShape * lrg_physics_shape_new_cup (gfloat radius,
                                            gfloat height,
                                            gfloat wall);

/**
 * lrg_liquid_particles_add_box:
 * @self: an #LrgLiquidParticles
 * @liquid: the number of a liquid
 * @min: (array fixed-size=3): smallest corner
 * @max: (array fixed-size=3): largest corner
 * @velocity: (array fixed-size=3) (nullable): m/s
 *
 * Fills a box with liquid, where there is nothing solid.
 *
 * Returns: how many particles were added
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_add_box (LrgLiquidParticles *self,
                                    guint               liquid,
                                    const gfloat       *min,
                                    const gfloat       *max,
                                    const gfloat       *velocity);

/**
 * lrg_liquid_particles_add_ball:
 * @self: an #LrgLiquidParticles
 * @liquid: the number of a liquid
 * @center: (array fixed-size=3): the middle
 * @radius: metres
 * @velocity: (array fixed-size=3) (nullable): m/s
 *
 * Adds a drop.
 *
 * Returns: how many particles were added
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_add_ball (LrgLiquidParticles *self,
                                     guint               liquid,
                                     const gfloat       *center,
                                     gfloat              radius,
                                     const gfloat       *velocity);

/**
 * lrg_liquid_particles_add_drop:
 * @self: an #LrgLiquidParticles
 * @liquid: the number of a liquid
 * @center: (array fixed-size=3): the middle
 * @volume: m3
 * @velocity: (array fixed-size=3) (nullable): m/s
 *
 * Adds as many particles as are in @volume, round @center.  What is less than one
 * is for the caller to keep for the next.
 *
 * Returns: m3 that were added, 0 outside of the box
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_liquid_particles_add_drop (LrgLiquidParticles *self,
                                       guint               liquid,
                                       const gfloat       *center,
                                       gdouble             volume,
                                       const gfloat       *velocity);

/**
 * LrgLiquidParticlesMeetFunc:
 * @from: (array fixed-size=3): where a particle was
 * @to: (array fixed-size=3): where it is
 * @volume: m3
 * @velocity: (array fixed-size=3): m/s
 * @user_data: what was given with the function
 *
 * Returns: %TRUE to take it: it is gone from the particles then
 *
 * Since: 0.38
 */
typedef gboolean (*LrgLiquidParticlesMeetFunc) (const gfloat *from,
                                                const gfloat *to,
                                                gdouble       volume,
                                                const gfloat *velocity,
                                                gpointer      user_data);

/**
 * lrg_liquid_particles_take:
 * @self: an #LrgLiquidParticles
 * @min: (array fixed-size=3): smallest corner of a box, in the world
 * @max: (array fixed-size=3): largest corner
 * @dt: seconds back that count as the way of a particle
 * @func: (scope call) (closure user_data): asked of each particle in the box
 * @user_data: data for @func
 *
 * Lets something that is no collider take what splashes on it: a mesh, a sponge, a
 * drain.  On the graphics card it waits for the card and reads all particles.
 *
 * Returns: m3 that were taken
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_liquid_particles_take (LrgLiquidParticles         *self,
                                   const gfloat               *min,
                                   const gfloat               *max,
                                   gdouble                     dt,
                                   LrgLiquidParticlesMeetFunc  func,
                                   gpointer                    user_data);

/**
 * lrg_liquid_particles_add_jet:
 * @self: an #LrgLiquidParticles
 * @liquid: the number of a liquid
 * @point: (array fixed-size=3): the middle of the mouth
 * @velocity: (array fixed-size=3): m/s
 * @radius: of the mouth
 *
 * A tap, a hose, the lip of a jug.  It gives pi radius2 speed m3/s, until the
 * box is full to the last cell with all its sides closed.
 *
 * Returns: the number of the jet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_add_jet (LrgLiquidParticles *self,
                                    guint               liquid,
                                    const gfloat       *point,
                                    const gfloat       *velocity,
                                    gfloat              radius);

/**
 * lrg_liquid_particles_set_jet:
 * @self: an #LrgLiquidParticles
 * @jet: the number of a jet
 * @point: (array fixed-size=3) (nullable): the middle of the mouth, %NULL to
 *   leave it
 * @velocity: (array fixed-size=3) (nullable): m/s, %NULL to close the jet
 *
 * Moves, turns or closes a jet.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_jet (LrgLiquidParticles *self,
                                   guint               jet,
                                   const gfloat       *point,
                                   const gfloat       *velocity);

/**
 * lrg_liquid_particles_set_flow:
 * @self: an #LrgLiquidParticles
 * @flow: (nullable): the liquid on the floors, or %NULL for none
 * @min_fall: falls at least this high are taken from it as particles, m
 *
 * Joins it with an #LrgLiquidFlow: falls come out of the flow as particles,
 * and particles that reach its surface or a floor go back to it.  The volume
 * stays the same.  On the graphics card what goes back arrives a few frames
 * later.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_flow (LrgLiquidParticles *self,
                                    LrgLiquidFlow      *flow,
                                    gfloat              min_fall);

/**
 * lrg_liquid_particles_take_push:
 * @self: an #LrgLiquidParticles
 * @collider: the number of a collider
 * @out_impulse: (out caller-allocates) (array fixed-size=3) (nullable): Ns
 * @out_torque: (out caller-allocates) (array fixed-size=3) (nullable): Nms
 *   around the origin of the collider
 *
 * What the liquid gave a thing since this was last asked, by its pressure and
 * by what stopped at it: the blow of a jet, a wave that breaks over it.  Only
 * from liquid above the level lrg_liquid_field_sample() tells, as #LrgBuoyancy
 * does the rest.  It is counted from the first call on, and on the graphics
 * card up to three advances late.
 *
 * Returns: %TRUE when there was any
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_particles_take_push (LrgLiquidParticles *self,
                                         guint               collider,
                                         gfloat             *out_impulse,
                                         gfloat             *out_torque);

/**
 * lrg_liquid_particles_set_wetting:
 * @self: an #LrgLiquidParticles
 * @collider: the number of a collider, %G_MAXUINT for the walls and the box
 * @advancing: contact angle in degrees before the liquid moves on
 * @receding: before it draws back; the difference is what holds a drop on a
 *   slope
 *
 * How the liquid wets what is solid: it stands on wax at 110 degrees, lies flat
 * on clean glass, climbs between plates, hangs under a ledge.  Until the first
 * call nothing clings, and all meets walls at a right angle.  It acts where
 * surface tension does, in cells smaller than 2 cm.
 * lrg_sessile_get_angle_of() has the angle of another liquid than water.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_wetting (LrgLiquidParticles *self,
                                       guint               collider,
                                       gdouble             advancing,
                                       gdouble             receding);

/**
 * lrg_liquid_particles_set_open_sides:
 * @self: an #LrgLiquidParticles
 * @sides: those without a wall; %LRG_AIR_SIDE_NONE at first
 *
 * What comes to an open side leaves: it goes to the floor there when there is a
 * flow (lrg_liquid_particles_set_flow()), and is gone when there is none.  Walls
 * of the snapshot that stand in a side stay.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_open_sides (LrgLiquidParticles *self,
                                          LrgAirSides         sides);

/**
 * lrg_liquid_particles_set_wind:
 * @self: an #LrgLiquidParticles
 * @func: (scope notified) (closure user_data) (destroy destroy) (nullable):
 *   velocity of the air at a point, or %NULL for a vacuum
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Lets the air slow drops down, blow them away, and drag at the surface.  It
 * is called for 64 places of the box in each lrg_liquid_particles_advance(), on
 * the thread of that.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_particles_set_wind (LrgLiquidParticles *self,
                                    LrgAirVelocityFunc  func,
                                    gpointer            user_data,
                                    GDestroyNotify      destroy);

/**
 * lrg_liquid_particles_advance:
 * @self: an #LrgLiquidParticles
 * @dt: seconds
 *
 * Lets the liquid move.
 *
 * Returns: the number of steps
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_advance (LrgLiquidParticles *self,
                                    gfloat              dt);

/**
 * lrg_liquid_particles_get_pressure:
 * @self: an #LrgLiquidParticles
 * @point: (array fixed-size=3): where, in the world
 *
 * The pressure in the cell around a point after the last step, against that of
 * the air: weight, impact and the pull of the surface, 2 sigma / r in a drop.
 * With particles on the graphics card this waits for it.
 *
 * Returns: Pa; 0 where there is no liquid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_particles_get_pressure (LrgLiquidParticles *self,
                                          const gfloat       *point);

/**
 * lrg_liquid_particles_get_count:
 * @self: an #LrgLiquidParticles
 *
 * Returns: how many particles there are
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_particles_get_count (LrgLiquidParticles *self);

/**
 * lrg_liquid_particles_get_particle_volume:
 * @self: an #LrgLiquidParticles
 *
 * Returns: m3 one particle stands for
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_liquid_particles_get_particle_volume (LrgLiquidParticles *self);

/**
 * lrg_liquid_particles_read:
 * @self: an #LrgLiquidParticles
 * @out_n: (out): how many
 *
 * The particles as they are now: x, y, z, the number of the liquid, then the
 * velocity and how much liquid is around it (1: a full cell), 8 floats each.
 * On the graphics card this waits; it is for tests, sound and offline work.
 *
 * Returns: (transfer none) (array length=out_n): the numbers, valid until the
 *   next call; @out_n counts floats
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_liquid_particles_read (LrgLiquidParticles *self,
                                          guint              *out_n);

/**
 * lrg_liquid_particles_get_buffer:
 * @self: an #LrgLiquidParticles
 * @out_slots: (out) (optional): particles in the buffer, the empty ones too
 *
 * The particles on the graphics card, 20 floats each: position and number of
 * the liquid (below 0: empty), velocity and filling, and 12 more.
 *
 * Returns: (transfer none) (nullable): the buffer, %NULL when the processor
 *   does the work
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgGpuBuffer * lrg_liquid_particles_get_buffer (LrgLiquidParticles *self,
                                                guint              *out_slots);

/**
 * lrg_liquid_particles_get_cell_size:
 * @self: an #LrgLiquidParticles
 *
 * Returns: metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_particles_get_cell_size (LrgLiquidParticles *self);

/**
 * lrg_liquid_particles_create_mesh:
 * @self: an #LrgLiquidParticles
 * @liquid: the number of a liquid, or -1 for all of them together
 *
 * The surface of the liquid as a closed mesh, for the path tracer with a clear
 * material, or to keep.
 *
 * Returns: (transfer full) (nullable): the mesh, %NULL when there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_liquid_particles_create_mesh (LrgLiquidParticles *self,
                                                gint                liquid);

G_END_DECLS
