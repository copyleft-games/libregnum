/* lrg-voxel-lighting.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelLighting - flood-fill light for an #LrgVoxelWorld: sky light
 * that falls straight down undimmed through open air and spreads
 * sideways one level per step, and block light from emissive blocks.
 * Chunks are lit as they load and relit incrementally as voxels change,
 * across chunk borders, within a per-frame budget. The result is baked
 * into meshes (smooth per-corner light); nearby emitters can also become
 * point lights of an #LrgLightSet so torches glow at night.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-world.h"
#include "../graphics/lrg-light-set.h"

G_BEGIN_DECLS

/**
 * LrgVoxelEmitter:
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @id: the block id
 * @level: the block light it emits (1..15)
 * @distance: distance from the query point in world units
 *
 * One light-emitting voxel (lrg_voxel_lighting_get_emitters()).
 *
 * Since: 0.15
 */
typedef struct
{
	gint    x;
	gint    y;
	gint    z;
	guint16 id;
	guint8  level;
	gfloat  distance;
} LrgVoxelEmitter;

/**
 * LrgVoxelLightingStats:
 * @lit_chunks: chunks that have light
 * @pending_chunks: chunks waiting to be lit
 * @queued: light updates waiting in the queues
 * @processed: light updates done since creation
 * @last_update: light updates done by the last update
 * @emitters: emitting voxels in lit chunks
 *
 * Lighting statistics (lrg_voxel_lighting_get_stats()).
 *
 * Since: 0.15
 */
typedef struct
{
	guint   lit_chunks;
	guint   pending_chunks;
	guint   queued;
	guint64 processed;
	guint   last_update;
	guint   emitters;
} LrgVoxelLightingStats;

#define LRG_TYPE_VOXEL_LIGHTING (lrg_voxel_lighting_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelLighting, lrg_voxel_lighting, LRG, VOXEL_LIGHTING, GObject)

/**
 * lrg_voxel_lighting_new:
 * @world: the #LrgVoxelWorld to light (referenced)
 *
 * Creates the lighting of a world. Every loaded chunk is queued for
 * lighting, and from now on chunks that load are lit and voxel edits
 * relight (through #LrgVoxelWorld::voxel-changed), as do state changes
 * of blocks whose emission depends on their state
 * (#LrgVoxelWorld::voxel-state-changed, see
 * lrg_voxel_block_registry_set_emission_state()). Nothing happens until
 * lrg_voxel_lighting_update().
 *
 * Returns: (transfer full): a new #LrgVoxelLighting
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelLighting *
lrg_voxel_lighting_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_lighting_get_world:
 * @self: an #LrgVoxelLighting
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_lighting_get_world (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_set_budget:
 * @self: an #LrgVoxelLighting
 * @updates: the most light updates (one cell visited) per
 *   lrg_voxel_lighting_update(), at least 1024
 *
 * Bounds the world-thread time lighting takes per frame.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_lighting_set_budget (LrgVoxelLighting *self,
                               guint             updates);

/**
 * lrg_voxel_lighting_get_budget:
 * @self: an #LrgVoxelLighting
 *
 * Returns: the per-update budget
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_lighting_get_budget (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_set_threaded:
 * @self: an #LrgVoxelLighting
 * @threaded: light on a thread of its own
 *
 * Threaded mode moves the flood fill off the world's thread. A light
 * thread owns a mirror of the world: chunk loads (copies without light),
 * unloads and voxel edits (ids with their states, and state changes of
 * conditionally emitting blocks) are forwarded to it, it lights them exactly as
 * the world's thread would, and lrg_voxel_lighting_update() copies the
 * light of every relit chunk (and its emitter list) back into the world,
 * marking it dirty for meshing. A chunk replaced since its light was
 * computed drops that light. The budget does not apply (the light thread
 * runs as fast as it can); update() costs a memcpy per relit chunk.
 *
 * lrg_voxel_lighting_is_idle() is %TRUE once the thread settled and its
 * light was applied; lrg_voxel_lighting_light_all() waits for that. Light
 * read on the world's thread (lrg_voxel_world_get_light(), meshes) lags
 * the latest edits by the time the thread takes. Turning it off stops the
 * thread and lights everything again on the world's thread. Off by
 * default.
 *
 * Since: 0.22
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_lighting_set_threaded (LrgVoxelLighting *self,
                                 gboolean          threaded);

/**
 * lrg_voxel_lighting_get_threaded:
 * @self: an #LrgVoxelLighting
 *
 * Returns: whether the lighting runs on its own thread
 *
 * Since: 0.22
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_lighting_get_threaded (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_set_open_sky:
 * @self: an #LrgVoxelLighting
 * @open: whether the space above a chunk with nothing loaded above it is
 *   open sky (full sky light falls in)
 *
 * %TRUE (the default) suits surface worlds; %FALSE keeps a world dark
 * from above until the chunks above load (caves, dungeons).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_lighting_set_open_sky (LrgVoxelLighting *self,
                                 gboolean          open);

/**
 * lrg_voxel_lighting_get_open_sky:
 * @self: an #LrgVoxelLighting
 *
 * Returns: whether unloaded space above is open sky
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_lighting_get_open_sky (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_update:
 * @self: an #LrgVoxelLighting
 *
 * Lights waiting chunks (higher rows first) and runs the light queues
 * (darkening before brightening) up to the budget. When everything has
 * settled, every chunk whose light changed (and its face neighbours,
 * whose borders see it) is marked dirty for re-meshing.
 *
 * Returns: the light updates done
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_lighting_update (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_is_idle:
 * @self: an #LrgVoxelLighting
 *
 * Returns: %TRUE when no chunk waits and the queues are empty
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_lighting_is_idle (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_light_all:
 * @self: an #LrgVoxelLighting
 *
 * Updates until idle (loading screens, tools, tests).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_lighting_light_all (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_relight_all:
 * @self: an #LrgVoxelLighting
 *
 * Throws every chunk's light away and queues them all (after the
 * registry's emission or opacity changed).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_lighting_relight_all (LrgVoxelLighting *self);

/**
 * lrg_voxel_lighting_get_emitters:
 * @self: an #LrgVoxelLighting
 * @x: world-space X of the query point
 * @y: world-space Y
 * @z: world-space Z
 * @radius: world-space search radius
 * @max: the most emitters returned
 *
 * The light-emitting voxels of lit chunks within @radius, nearest first
 * (ties by coordinate).
 *
 * Returns: (transfer full) (element-type LrgVoxelEmitter): the emitters
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_lighting_get_emitters (LrgVoxelLighting *self,
                                 gdouble           x,
                                 gdouble           y,
                                 gdouble           z,
                                 gdouble           radius,
                                 guint             max);

/**
 * lrg_voxel_lighting_sync_light_set:
 * @self: an #LrgVoxelLighting
 * @lights: an #LrgLightSet
 * @x: world-space X of the viewer
 * @y: world-space Y
 * @z: world-space Z
 * @max: the most point lights to keep (0 removes them)
 * @intensity: point light intensity
 *
 * Makes the nearest emitters point lights of @lights: each at its
 * voxel's centre, in its block's colour, reaching (level + 1) voxels.
 * The lights this call added last time are replaced, other lights of the
 * set are left alone. Call it once a frame (or when the viewer moves).
 *
 * Returns: the number of point lights now kept
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_lighting_sync_light_set (LrgVoxelLighting *self,
                                   LrgLightSet      *lights,
                                   gdouble           x,
                                   gdouble           y,
                                   gdouble           z,
                                   guint             max,
                                   gfloat            intensity);

/**
 * lrg_voxel_lighting_get_stats:
 * @self: an #LrgVoxelLighting
 * @out_stats: (out caller-allocates): the statistics
 *
 * Fills the statistics.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_lighting_get_stats (LrgVoxelLighting      *self,
                              LrgVoxelLightingStats *out_stats);

G_END_DECLS
