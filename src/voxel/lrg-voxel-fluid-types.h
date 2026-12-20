/* lrg-voxel-fluid-types.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The values a voxel fluid is made of: how much of it a cell holds and
 * which way it moves (both packed into the cell's 16-bit block state),
 * and the physical properties of a fluid kind (#LrgVoxelFluidParams),
 * which a block registry stores per fluid block. #LrgVoxelFluidSim moves
 * the fluid; these types are shared with the registry and the mesher.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_FLUID_FULL:
 *
 * The amount of fluid (in millibuckets, 1/1000 of a cell) that fills a
 * cell. A cell may hold more when the fluid above presses it together
 * (up to %LRG_VOXEL_FLUID_MAX_AMOUNT); it is then drawn full.
 *
 * Since: 0.26
 */
#define LRG_VOXEL_FLUID_FULL (1000)

/**
 * LRG_VOXEL_FLUID_MAX_AMOUNT:
 *
 * The most fluid one cell can hold (pressure included): the 12-bit
 * amount field of the state.
 *
 * Since: 0.26
 */
#define LRG_VOXEL_FLUID_MAX_AMOUNT (4095)

/**
 * LrgVoxelFluidFlow:
 * @LRG_VOXEL_FLUID_FLOW_NONE: at rest
 * @LRG_VOXEL_FLUID_FLOW_POS_X: moving towards +X
 * @LRG_VOXEL_FLUID_FLOW_NEG_X: moving towards -X
 * @LRG_VOXEL_FLUID_FLOW_POS_Z: moving towards +Z
 * @LRG_VOXEL_FLUID_FLOW_NEG_Z: moving towards -Z
 * @LRG_VOXEL_FLUID_FLOW_DOWN: falling (a waterfall): drawn full height
 *
 * Which way the fluid in a cell moves, as the last step left it: the
 * direction most of the fluid arrived from. It carries momentum into the
 * next step, pushes what swims in it and turns the surface texture.
 *
 * Since: 0.26
 */
typedef enum
{
	LRG_VOXEL_FLUID_FLOW_NONE,
	LRG_VOXEL_FLUID_FLOW_POS_X,
	LRG_VOXEL_FLUID_FLOW_NEG_X,
	LRG_VOXEL_FLUID_FLOW_POS_Z,
	LRG_VOXEL_FLUID_FLOW_NEG_Z,
	LRG_VOXEL_FLUID_FLOW_DOWN
} LrgVoxelFluidFlow;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_fluid_flow_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_FLUID_FLOW (lrg_voxel_fluid_flow_get_type ())

/* ==========================================================================
 * The block state of a fluid cell
 * ========================================================================== */

/**
 * lrg_voxel_fluid_state_get_amount:
 * @state: the block state of a fluid cell
 *
 * The fluid a cell holds. The state packs the amount into bits 0-11,
 * the flow into bits 12-14 and the source flag into bit 15; an amount
 * field of 0 means a full cell, so the state 0 a generator writes (a
 * still, full cell: an ocean) costs no state layer at all.
 *
 * Returns: the amount in millibuckets, 1 .. %LRG_VOXEL_FLUID_MAX_AMOUNT
 *   (%LRG_VOXEL_FLUID_FULL for state 0)
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_fluid_state_get_amount (guint16 state);

/**
 * lrg_voxel_fluid_state_get_flow:
 * @state: the block state of a fluid cell
 *
 * Returns: which way the cell's fluid moves (an unknown direction reads
 *   as %LRG_VOXEL_FLUID_FLOW_NONE)
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidFlow
lrg_voxel_fluid_state_get_flow (guint16 state);

/**
 * lrg_voxel_fluid_state_is_source:
 * @state: the block state of a fluid cell
 *
 * A source cell never runs dry: after every step it is topped up to
 * %LRG_VOXEL_FLUID_FULL (a spring, a creative-mode fountain).
 *
 * Returns: whether the cell is a source
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_state_is_source (guint16 state);

/**
 * lrg_voxel_fluid_state_new:
 * @amount: millibuckets, clamped to 1 .. %LRG_VOXEL_FLUID_MAX_AMOUNT
 * @flow: which way it moves
 * @source: whether the cell is a source
 *
 * Packs a fluid cell's state. A still, full, non-source cell packs to 0.
 *
 * Returns: the block state
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_fluid_state_new (guint             amount,
                           LrgVoxelFluidFlow flow,
                           gboolean          source);

/**
 * lrg_voxel_fluid_state_get_level:
 * @state: the block state of a fluid cell
 *
 * How high the cell's surface stands, as a fraction of the cell: the
 * amount over %LRG_VOXEL_FLUID_FULL, at most 1. A falling cell is a
 * column of fluid and stands full height.
 *
 * Returns: the fill level, 0 .. 1
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_voxel_fluid_state_get_level (guint16 state);

/* ==========================================================================
 * LrgVoxelFluidParams
 * ========================================================================== */

#define LRG_TYPE_VOXEL_FLUID_PARAMS (lrg_voxel_fluid_params_get_type ())

/**
 * LrgVoxelFluidParams:
 * @density: kilograms per cubic metre (water 1000). A denser fluid sinks
 *   through a lighter one below it (the two cells swap), so oil comes to
 *   float on water; things that swim float when they are lighter.
 * @viscosity: how readily the fluid runs, 0 .. 1: the share of a level
 *   difference that evens out per step (water 1, oil about 0.5, lava
 *   about 0.15). It also slows falling for thick fluids and is the drag
 *   a swimmer feels.
 * @min_level: millibuckets under which a cell stops spreading sideways:
 *   the thinnest film the fluid forms (surface tension; lava stays in
 *   thick tongues)
 * @evaporation: millibuckets a thin cell (under @min_level) loses per
 *   step while it rests on something; 0 never dries
 * @momentum: 0 .. 1, how much of its motion moving fluid keeps into the
 *   next step: a burst dam surges forward and sloshes back instead of
 *   only diffusing
 * @interval: steps between this fluid's updates (1: every step); thick
 *   fluids update less often
 * @current: metres per second a flowing cell carries what is in it
 *
 * The physical properties of one fluid kind. A block registry stores
 * them per fluid block (lrg_voxel_block_registry_set_fluid(), YAML
 * `fluid:`); #LrgVoxelFluidSim and lrg_voxel_fluid_sample_box() read them
 * from there.
 *
 * Since: 0.26
 */
typedef struct
{
	gdouble density;
	gdouble viscosity;
	guint   min_level;
	guint   evaporation;
	gdouble momentum;
	guint   interval;
	gdouble current;
} LrgVoxelFluidParams;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_fluid_params_get_type (void) G_GNUC_CONST;

/**
 * lrg_voxel_fluid_params_new:
 *
 * Returns: (transfer full): parameters of plain water (see
 *   lrg_voxel_fluid_params_init())
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidParams *
lrg_voxel_fluid_params_new (void);

/**
 * lrg_voxel_fluid_params_init:
 * @params: (out caller-allocates): the parameters to fill
 *
 * Fills @params with water: density 1000, viscosity 1, min level 12,
 * evaporation 1, momentum 0.35, interval 1, current 1.6 m/s.
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_params_init (LrgVoxelFluidParams *params);

/**
 * lrg_voxel_fluid_params_copy:
 * @params: parameters
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidParams *
lrg_voxel_fluid_params_copy (const LrgVoxelFluidParams *params);

/**
 * lrg_voxel_fluid_params_free:
 * @params: (nullable): parameters
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_params_free (LrgVoxelFluidParams *params);

/**
 * lrg_voxel_fluid_params_validate:
 * @params: parameters
 * @error: (nullable): where a reason is stored
 *
 * Checks the ranges: density above 0, viscosity in (0, 1], min level at
 * most %LRG_VOXEL_FLUID_FULL, momentum in [0, 1], interval 1 .. 1000,
 * current at least 0.
 *
 * Returns: whether @params may be used
 *
 * Since: 0.26
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_fluid_params_validate (const LrgVoxelFluidParams  *params,
                                 GError                    **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVoxelFluidParams, lrg_voxel_fluid_params_free)

/* ==========================================================================
 * Surface effect emitters (0.28)
 * ========================================================================== */

/**
 * LrgVoxelFluidEmitterKind:
 * @LRG_VOXEL_FLUID_EMITTER_SPLASH: falling fluid lands in a body of fluid:
 *   spray and rings
 * @LRG_VOXEL_FLUID_EMITTER_IMPACT: falling fluid lands on a solid block:
 *   spray only
 * @LRG_VOXEL_FLUID_EMITTER_FLOW: a surface running sideways: rings that
 *   drift with the current
 *
 * What a #LrgVoxelFluidEmitter makes.
 *
 * Since: 0.28
 */
typedef enum
{
	LRG_VOXEL_FLUID_EMITTER_SPLASH,
	LRG_VOXEL_FLUID_EMITTER_IMPACT,
	LRG_VOXEL_FLUID_EMITTER_FLOW
} LrgVoxelFluidEmitterKind;

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_fluid_emitter_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_VOXEL_FLUID_EMITTER_KIND (lrg_voxel_fluid_emitter_kind_get_type ())

/**
 * LrgVoxelFluidEmitter:
 * @kind: what it makes
 * @block: the fluid's block
 * @x: X of the point (chunk-local in mesh data, voxel space otherwise)
 * @y: Y of the surface (or the floor) the fluid strikes
 * @z: Z of the point
 * @strength: how much fluid is moving: the falling cell's amount over a
 *   full cell (0 .. 1) for splashes and impacts, the fluid's current for
 *   flows
 * @flow_x: X of the way a flow runs (-1, 0 or 1)
 * @flow_z: Z of the way a flow runs (-1, 0 or 1)
 *
 * A place where moving fluid shows: the mesher finds them while it builds
 * a chunk's fluid surfaces (lrg_voxel_mesh_data_get_fluid_emitters()), the
 * renderer gathers the ones near a point
 * (lrg_voxel_renderer_collect_fluid_emitters()) and #LrgVoxelFluidFx
 * turns them into spray and ripples.
 *
 * Since: 0.28
 */
typedef struct
{
	LrgVoxelFluidEmitterKind kind;
	guint16                  block;
	gdouble                  x;
	gdouble                  y;
	gdouble                  z;
	gfloat                   strength;
	gfloat                   flow_x;
	gfloat                   flow_z;
} LrgVoxelFluidEmitter;

#define LRG_TYPE_VOXEL_FLUID_EMITTER (lrg_voxel_fluid_emitter_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_voxel_fluid_emitter_get_type (void) G_GNUC_CONST;

/**
 * lrg_voxel_fluid_emitter_copy:
 * @emitter: an emitter
 *
 * Returns: (transfer full): a copy of @emitter
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFluidEmitter *
lrg_voxel_fluid_emitter_copy (const LrgVoxelFluidEmitter *emitter);

/**
 * lrg_voxel_fluid_emitter_free:
 * @emitter: (nullable): an emitter from lrg_voxel_fluid_emitter_copy()
 *
 * Frees an emitter.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_fluid_emitter_free (LrgVoxelFluidEmitter *emitter);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgVoxelFluidEmitter, lrg_voxel_fluid_emitter_free)

G_END_DECLS
