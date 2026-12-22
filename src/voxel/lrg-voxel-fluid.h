/* lrg-voxel-fluid.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Volumetric voxel fluids: #LrgVoxelFluidSim moves a finite amount of
 * fluid per cell through an #LrgVoxelWorld (falling, spreading, pressure
 * pushing it up through U-bends, momentum, viscosity, density layering
 * and reactions between fluids); lrg_voxel_fluid_sample_box() tells what
 * a body is immersed in (buoyancy, drag, currents).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-fluid-types.h"
#include "lrg-voxel-world.h"

G_BEGIN_DECLS

/* ==========================================================================
 * LrgVoxelFluidChange
 * ========================================================================== */

#define LRG_TYPE_VOXEL_FLUID_CHANGE (lrg_voxel_fluid_change_get_type ())

/**
 * LrgVoxelFluidChange:
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @old_id: the block that was there (a washable block the fluid swept
 *   away, the fluid itself, or air)
 * @old_state: its block state
 * @new_id: the block there now
 * @new_state: its block state
 * @block: the box block of a waterlogged cell, or %LRG_VOXEL_AIR.
 *   When it is set, the old and new ids and states are the cell's fluid
 *   (%LRG_VOXEL_AIR: none), not its voxel, and the block stays: apply
 *   the change with lrg_voxel_world_set_fluid(), not by writing the
 *   voxel. Added in 0.32.
 *
 * One cell a fluid step changed (already written to the world).
 *
 * Since: 0.26
 */
typedef struct
{
	gint    x;
	gint    y;
	gint    z;
	guint16 old_id;
	guint16 old_state;
	guint16 new_id;
	guint16 new_state;
	guint16 block;
} LrgVoxelFluidChange;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_fluid_change_get_type (void) G_GNUC_CONST;

/**
 * lrg_voxel_fluid_change_copy:
 * @change: a change
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidChange *
lrg_voxel_fluid_change_copy (const LrgVoxelFluidChange *change);

/**
 * lrg_voxel_fluid_change_free:
 * @change: (nullable): a change
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_change_free (LrgVoxelFluidChange *change);

/* ==========================================================================
 * LrgVoxelFluidSample
 * ========================================================================== */

#define LRG_TYPE_VOXEL_FLUID_SAMPLE (lrg_voxel_fluid_sample_get_type ())

/**
 * LrgVoxelFluidSample:
 * @fluid: the block of the fluid filling most of the box (%LRG_VOXEL_AIR
 *   when the box is dry)
 * @volume: cubic voxels of the box under fluid
 * @fraction: @volume over the box's volume, 0 .. 1
 * @density: the volume-weighted density of the fluid around the box
 *   (kg/m^3; 0 when dry): buoyancy is @density x @volume x g
 * @viscosity: the volume-weighted viscosity (see #LrgVoxelFluidParams)
 * @flow: (array fixed-size=3): the volume-weighted current, in voxels
 *   per second (a falling column pulls downwards)
 * @surface: the highest fluid surface over the box (voxel Y; only
 *   meaningful when @volume is above 0)
 *
 * What a box (a swimmer's body) is immersed in.
 *
 * Since: 0.26
 */
typedef struct
{
	guint16 fluid;
	gdouble volume;
	gdouble fraction;
	gdouble density;
	gdouble viscosity;
	gdouble flow[3];
	gdouble surface;
} LrgVoxelFluidSample;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_fluid_sample_get_type (void) G_GNUC_CONST;

/**
 * lrg_voxel_fluid_sample_copy:
 * @sample: a sample
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidSample *
lrg_voxel_fluid_sample_copy (const LrgVoxelFluidSample *sample);

/**
 * lrg_voxel_fluid_sample_free:
 * @sample: (nullable): a sample
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_sample_free (LrgVoxelFluidSample *sample);

/**
 * lrg_voxel_fluid_sample_box:
 * @world: a world with a registry
 * @min: (array fixed-size=3): the box's low corner, in voxels
 * @max: (array fixed-size=3): its high corner
 * @out: (out caller-allocates): what the box is immersed in
 *
 * Measures how much of a box lies under fluid, counting each cell's
 * fluid up to its surface (full height under more of the same fluid,
 * else as high as its amount: a falling trickle is thin, though the
 * mesher draws it as a column). Unloaded cells are dry, as are boxes
 * that are not finite or reach beyond the coordinates a simulation
 * keys (X and Z +-8388000, Y +-32000). Any thread that owns @world may
 * call it.
 *
 * Returns: whether any of the box is under fluid
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_sample_box (LrgVoxelWorld       *world,
                            const gdouble       *min,
                            const gdouble       *max,
                            LrgVoxelFluidSample *out);

/**
 * lrg_voxel_fluid_at_point:
 * @world: a world with a registry
 * @x: voxel-space X
 * @y: voxel-space Y
 * @z: voxel-space Z
 * @out_surface: (out) (optional): the Y of the fluid's surface in that
 *   cell
 *
 * Whether a point is under fluid (an eye under water): the cell holds a
 * fluid whose surface stands above @y.
 *
 * Returns: the fluid's block, or %LRG_VOXEL_AIR
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_fluid_at_point (LrgVoxelWorld *world,
                          gdouble        x,
                          gdouble        y,
                          gdouble        z,
                          gdouble       *out_surface);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVoxelFluidChange, lrg_voxel_fluid_change_free)
G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVoxelFluidSample, lrg_voxel_fluid_sample_free)

/* ==========================================================================
 * LrgVoxelFluidSim
 * ========================================================================== */

#define LRG_TYPE_VOXEL_FLUID_SIM (lrg_voxel_fluid_sim_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelFluidSim, lrg_voxel_fluid_sim, LRG, VOXEL_FLUID_SIM, GObject)

/**
 * lrg_voxel_fluid_sim_new:
 * @world: the world the fluid lives in (its registry says which blocks
 *   are fluids)
 *
 * Creates a simulation with nothing awake. Only cells that are woken
 * (lrg_voxel_fluid_sim_wake()) or that a step disturbed are updated;
 * fluid comes to rest when no level differences remain, so a calm ocean
 * costs nothing. The simulation keeps no copy of the world: a step reads
 * and writes @world directly, on the thread that owns it.
 *
 * Returns: (transfer full): a new #LrgVoxelFluidSim
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidSim *
lrg_voxel_fluid_sim_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_fluid_sim_get_world:
 * @self: a simulation
 *
 * Returns: (transfer none): its world
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_fluid_sim_get_world (LrgVoxelFluidSim *self);

/**
 * lrg_voxel_fluid_sim_set_max_cells:
 * @self: a simulation
 * @max_cells: the most cells one step updates (at least 1)
 *
 * Bounds a step's cost: a step runs at most @max_cells cells and looks
 * at no more than four times as many awake ones, and its pressure
 * searches visit at most 32768 cells together. Awake cells wait in the
 * order they woke, so under a flood bigger than the budget every cell
 * still gets its turn; the flood slows down rather than stalling the
 * caller. Default 16384.
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_sim_set_max_cells (LrgVoxelFluidSim *self,
                                   guint             max_cells);

/**
 * lrg_voxel_fluid_sim_get_max_cells:
 * @self: a simulation
 *
 * Returns: the per-step cell budget
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_sim_get_max_cells (LrgVoxelFluidSim *self);

/**
 * lrg_voxel_fluid_sim_set_washable:
 * @self: a simulation
 * @id: a block
 * @washable: whether fluid sweeps it away
 *
 * Makes fluid flow into @id as into air, replacing it (plants, torches,
 * snow layers). The replacement shows in the step's changes with @id as
 * the old block, so the caller can drop it as an item.
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_sim_set_washable (LrgVoxelFluidSim *self,
                                  guint16           id,
                                  gboolean          washable);

/**
 * lrg_voxel_fluid_sim_is_washable:
 * @self: a simulation
 * @id: a block
 *
 * Returns: whether fluid sweeps @id away
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_sim_is_washable (LrgVoxelFluidSim *self,
                                 guint16           id);

/**
 * lrg_voxel_fluid_sim_add_reaction:
 * @self: a simulation
 * @fluid: the fluid that reacts
 * @touching: the fluid whose touch sets it off
 * @product: what a cell of @fluid holding at least half a cell becomes
 * @thin_product: what a thinner cell becomes (%LRG_VOXEL_AIR: it
 *   vanishes, as steam)
 *
 * When a cell of @fluid touches @touching on any face, it turns into a
 * solid block at the start of the next step: lava meeting water becomes
 * obsidian where it was deep and cobblestone where it was thin. Only
 * @fluid changes; add the reverse pair for a two-sided reaction. A later
 * call for the same pair replaces the earlier one.
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_sim_add_reaction (LrgVoxelFluidSim *self,
                                  guint16           fluid,
                                  guint16           touching,
                                  guint16           product,
                                  guint16           thin_product);

/**
 * lrg_voxel_fluid_sim_wake:
 * @self: a simulation
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Wakes the cell and its six neighbours: call it whenever a block
 * changes next to fluid (one was dug out, one placed, fluid poured).
 * Waking cells that hold no fluid costs a lookup in the next step.
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_sim_wake (LrgVoxelFluidSim *self,
                          gint              x,
                          gint              y,
                          gint              z);

/**
 * lrg_voxel_fluid_sim_wake_cell:
 * @self: a simulation
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Wakes only this cell (restoring a saved awake set).
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_sim_wake_cell (LrgVoxelFluidSim *self,
                               gint              x,
                               gint              y,
                               gint              z);

/**
 * lrg_voxel_fluid_sim_is_awake:
 * @self: a simulation
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Returns: whether the cell runs in the next step
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_sim_is_awake (LrgVoxelFluidSim *self,
                              gint              x,
                              gint              y,
                              gint              z);

/**
 * lrg_voxel_fluid_sim_get_awake_count:
 * @self: a simulation
 *
 * Returns: how many cells are awake (0: all fluid is at rest)
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_sim_get_awake_count (LrgVoxelFluidSim *self);

/**
 * lrg_voxel_fluid_sim_take_chunk:
 * @self: a simulation
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @remove: whether the cells go to sleep here (a chunk unloading or
 *   moving to another simulation) or stay awake (saving)
 *
 * The awake cells inside one chunk, so they can be saved with it or
 * handed to another simulation (lrg_voxel_fluid_sim_wake_cell()).
 *
 * Returns: (transfer full) (element-type gint): x, y, z of each cell,
 *   three ints per cell
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_fluid_sim_take_chunk (LrgVoxelFluidSim *self,
                                gint              cx,
                                gint              cy,
                                gint              cz,
                                gboolean          remove);

/**
 * lrg_voxel_fluid_sim_get_awake_chunks:
 * @self: a simulation
 *
 * The chunks holding awake cells (kept as counts, so this costs one entry
 * per chunk, not per cell): a server saves these with the rest, so fluid
 * still moving in a chunk nothing else changed keeps moving after a
 * restart.
 *
 * Returns: (transfer full) (element-type gint): cx, cy, cz of each chunk,
 *   three ints per chunk
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_fluid_sim_get_awake_chunks (LrgVoxelFluidSim *self);

/**
 * lrg_voxel_fluid_sim_clear:
 * @self: a simulation
 *
 * Puts every cell to sleep.
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_sim_clear (LrgVoxelFluidSim *self);

/**
 * lrg_voxel_fluid_sim_step:
 * @self: a simulation
 * @changes: (nullable) (element-type LrgVoxelFluidChange): receives the
 *   cells the step changed, in the order they were written
 *
 * Runs one step (one game tick) over the awake cells of every fluid
 * whose interval comes up:
 *
 *  1. reactions: a fluid touching what it reacts with solidifies;
 *  2. layering: a denser fluid over a lighter one swaps places with it;
 *  3. flow, computed from the levels as they were when the step began
 *     and applied at once: fluid falls into the cell below (pressing
 *     into it up to a stable, slightly compressed split), spreads to the
 *     four sides by viscosity (plus momentum along the way it already
 *     moves) and, compressed, pushes up into the cell above, which is
 *     how pressure carries it up the far side of a U-bend;
 *  4. thin resting cells evaporate; sources refill.
 *
 * Fluid never enters an unloaded cell or a solid block, and two
 * different fluids never share a cell. Cells whose level moved, and
 * their neighbours, stay awake; the rest sleep. The world is written in
 * one lrg_voxel_world_begin_batch() block.
 *
 * Returns: how many cells changed
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_sim_step (LrgVoxelFluidSim *self,
                          GArray           *changes);

/**
 * lrg_voxel_fluid_sim_get_tick:
 * @self: a simulation
 *
 * Returns: how many steps have run
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_fluid_sim_get_tick (LrgVoxelFluidSim *self);

/**
 * lrg_voxel_fluid_sim_count_fluid:
 * @self: a simulation
 * @fluid: a fluid block
 * @min: (array fixed-size=3): the low corner of a box (inclusive)
 * @max: (array fixed-size=3): the high corner (inclusive)
 *
 * Sums the millibuckets of @fluid in a box: a check that a step kept the
 * amount (fluid only appears from sources and vanishes by evaporation
 * and reactions).
 *
 * Returns: the total amount
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_fluid_sim_count_fluid (LrgVoxelFluidSim *self,
                                 guint16           fluid,
                                 const gint       *min,
                                 const gint       *max);

G_END_DECLS
