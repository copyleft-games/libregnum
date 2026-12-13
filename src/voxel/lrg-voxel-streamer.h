/* lrg-voxel-streamer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelStreamer - keeps the chunks around one or more viewers loaded:
 * loads them from a region store or generates them, meshes them, all on
 * worker threads, nearest first, with a per-frame budget for the work
 * that has to happen on the world's thread. Far chunks get downsampled
 * level-of-detail meshes; chunks that leave the radius are saved (when
 * edited) and unloaded.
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
#include "lrg-voxel-generator.h"
#include "lrg-voxel-region-store.h"
#include "lrg-voxel-renderer.h"
#include "lrg-voxel-lighting.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_STREAMER_MAX_LOD:
 *
 * The most level-of-detail levels (each halves the resolution).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_STREAMER_MAX_LOD (3)

/**
 * LrgVoxelStreamerStats:
 * @loaded: chunks loaded in the world
 * @wanted: chunks inside the load radius of some viewer
 * @in_flight: jobs queued or running on workers
 * @generated: chunks generated since creation
 * @restored: chunks loaded from the region store since creation
 * @meshed: chunk meshes built since creation
 * @unloaded: chunks unloaded since creation
 * @saved: edited chunks saved on unload or lrg_voxel_streamer_save()
 * @cancelled: jobs dropped because their chunk was no longer wanted
 * @failed: loads that failed (damaged region data: the chunk was
 *   generated instead)
 * @lod_chunks: chunks currently drawn with a level-of-detail mesh
 *
 * Streaming statistics (lrg_voxel_streamer_get_stats()).
 *
 * Since: 0.15
 */
typedef struct
{
	guint   loaded;
	guint   wanted;
	guint   in_flight;
	guint64 generated;
	guint64 restored;
	guint64 meshed;
	guint64 unloaded;
	guint64 saved;
	guint64 cancelled;
	guint64 failed;
	guint   lod_chunks;
} LrgVoxelStreamerStats;

#define LRG_TYPE_VOXEL_STREAMER (lrg_voxel_streamer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelStreamer, lrg_voxel_streamer, LRG, VOXEL_STREAMER, GObject)

/**
 * lrg_voxel_streamer_new:
 * @world: the #LrgVoxelWorld to fill (referenced)
 * @generator: (nullable): the generator for chunks the store does not
 *   hold (referenced); %NULL leaves such chunks unloaded
 *
 * Creates a streamer with a load radius of 6 chunks, an unload margin of
 * 2, chunk rows -2 .. 3, as many workers as CPUs minus one (at least
 * one), no region store, no renderer and no level of detail.
 *
 * Returns: (transfer full): a new #LrgVoxelStreamer
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelStreamer *
lrg_voxel_streamer_new (LrgVoxelWorld     *world,
                        LrgVoxelGenerator *generator);

/**
 * lrg_voxel_streamer_get_world:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_streamer_get_world (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_region_store:
 * @self: an #LrgVoxelStreamer
 * @store: (nullable): where edited chunks are saved and restored from
 *
 * Stored chunks win over generation; edited chunks are saved before
 * they unload.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_region_store (LrgVoxelStreamer    *self,
                                     LrgVoxelRegionStore *store);

/**
 * lrg_voxel_streamer_get_region_store:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: (transfer none) (nullable): the region store
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRegionStore *
lrg_voxel_streamer_get_region_store (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_renderer:
 * @self: an #LrgVoxelStreamer
 * @renderer: (nullable): the renderer to feed
 *
 * Meshes on workers for @renderer (turning its automatic meshing off) and
 * hands it the results. The renderer's mesher settings are used.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_renderer (LrgVoxelStreamer *self,
                                 LrgVoxelRenderer *renderer);

/**
 * lrg_voxel_streamer_get_renderer:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: (transfer none) (nullable): the renderer
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRenderer *
lrg_voxel_streamer_get_renderer (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_lighting:
 * @self: an #LrgVoxelStreamer
 * @lighting: (nullable): the lighting of the same world
 *
 * Runs the lighting each update (after loading, before meshing) and
 * meshes only once it has settled, so meshes carry final light.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_lighting (LrgVoxelStreamer *self,
                                 LrgVoxelLighting *lighting);

/**
 * lrg_voxel_streamer_get_lighting:
 * @self: an #LrgVoxelStreamer
 *
 * Gets the lighting set with lrg_voxel_streamer_set_lighting().
 *
 * Returns: (transfer none) (nullable): the lighting
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelLighting *
lrg_voxel_streamer_get_lighting (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_load_radius:
 * @self: an #LrgVoxelStreamer
 * @chunks: horizontal radius in chunks around each viewer (1..64)
 *
 * Chunks whose column is within the radius (by centre distance) are
 * loaded.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_load_radius (LrgVoxelStreamer *self,
                                    guint             chunks);

/**
 * lrg_voxel_streamer_get_load_radius:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: the load radius in chunks
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_streamer_get_load_radius (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_unload_margin:
 * @self: an #LrgVoxelStreamer
 * @chunks: extra chunks beyond the load radius before a chunk unloads
 *
 * The hysteresis that stops chunks on the edge from loading and
 * unloading as a viewer moves back and forth.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_unload_margin (LrgVoxelStreamer *self,
                                      guint             chunks);

/**
 * lrg_voxel_streamer_get_unload_margin:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: the unload margin in chunks
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_streamer_get_unload_margin (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_height_range:
 * @self: an #LrgVoxelStreamer
 * @min_cy: the lowest chunk row loaded
 * @max_cy: the highest chunk row loaded
 *
 * Worlds are usually much wider than tall: only these chunk rows load.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_height_range (LrgVoxelStreamer *self,
                                     gint              min_cy,
                                     gint              max_cy);

/**
 * lrg_voxel_streamer_get_height_range:
 * @self: an #LrgVoxelStreamer
 * @out_min_cy: (out) (optional): lowest row
 * @out_max_cy: (out) (optional): highest row
 *
 * Gets the loaded chunk rows.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_get_height_range (LrgVoxelStreamer *self,
                                     gint             *out_min_cy,
                                     gint             *out_max_cy);

/**
 * lrg_voxel_streamer_set_worker_count:
 * @self: an #LrgVoxelStreamer
 * @workers: worker threads (1..64)
 *
 * Sets how many threads generate and mesh.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_worker_count (LrgVoxelStreamer *self,
                                     guint             workers);

/**
 * lrg_voxel_streamer_get_worker_count:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: the worker count
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_streamer_get_worker_count (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_integrate_budget:
 * @self: an #LrgVoxelStreamer
 * @results: the most finished jobs one update hands to the world and the
 *   renderer (at least 1)
 *
 * Bounds the world-thread work per frame.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_integrate_budget (LrgVoxelStreamer *self,
                                         guint             results);

/**
 * lrg_voxel_streamer_get_integrate_budget:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: the per-update result budget
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_streamer_get_integrate_budget (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_set_lod:
 * @self: an #LrgVoxelStreamer
 * @levels: level-of-detail levels (0 = off, at most
 *   %LRG_VOXEL_STREAMER_MAX_LOD)
 * @ring: chunks per ring: chunks farther than @ring from every viewer use
 *   level 1, farther than 2 @ring level 2, ...
 *
 * Far chunks are meshed downsampled (2^level voxels become one), with
 * their borders closed so rings never show holes.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_lod (LrgVoxelStreamer *self,
                            guint             levels,
                            guint             ring);

/**
 * lrg_voxel_streamer_get_lod:
 * @self: an #LrgVoxelStreamer
 * @out_levels: (out) (optional): levels
 * @out_ring: (out) (optional): ring size in chunks
 *
 * Gets the level-of-detail settings.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_get_lod (LrgVoxelStreamer *self,
                            guint            *out_levels,
                            guint            *out_ring);

/**
 * lrg_voxel_streamer_add_viewer:
 * @self: an #LrgVoxelStreamer
 * @x: world-space X
 * @y: world-space Y
 * @z: world-space Z
 *
 * Adds a point chunks are loaded around (a camera, a player, a server's
 * client).
 *
 * Returns: the viewer's id (never 0)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_streamer_add_viewer (LrgVoxelStreamer *self,
                               gdouble           x,
                               gdouble           y,
                               gdouble           z);

/**
 * lrg_voxel_streamer_set_viewer:
 * @self: an #LrgVoxelStreamer
 * @viewer: a viewer id
 * @x: world-space X
 * @y: world-space Y
 * @z: world-space Z
 *
 * Moves a viewer.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_set_viewer (LrgVoxelStreamer *self,
                               guint             viewer,
                               gdouble           x,
                               gdouble           y,
                               gdouble           z);

/**
 * lrg_voxel_streamer_remove_viewer:
 * @self: an #LrgVoxelStreamer
 * @viewer: a viewer id
 *
 * Removes a viewer.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_remove_viewer (LrgVoxelStreamer *self,
                                  guint             viewer);

/**
 * lrg_voxel_streamer_update:
 * @self: an #LrgVoxelStreamer
 *
 * One step on the world's thread: unloads (saving edits) chunks that
 * left every viewer's radius, cancels jobs nobody wants any more,
 * queues loads nearest first, queues meshes for changed chunks whose
 * neighbours are in, and hands at most the integrate budget of finished
 * results to the world and the renderer. Call once a frame.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_update (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_is_idle:
 * @self: an #LrgVoxelStreamer
 *
 * Returns: %TRUE when every wanted chunk is loaded and meshed and no job
 *   is in flight
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_streamer_is_idle (LrgVoxelStreamer *self);

/**
 * lrg_voxel_streamer_wait_idle:
 * @self: an #LrgVoxelStreamer
 * @timeout_ms: give up after this long (0 = no limit)
 *
 * Calls lrg_voxel_streamer_update() until the streamer is idle: for
 * loading screens, tools and tests.
 *
 * Returns: %TRUE when idle, %FALSE on timeout
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_streamer_wait_idle (LrgVoxelStreamer *self,
                              guint             timeout_ms);

/**
 * lrg_voxel_streamer_save:
 * @self: an #LrgVoxelStreamer
 * @error: return location for a #GError
 *
 * Saves every modified chunk to the region store and flushes it (does
 * nothing without a store).
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_streamer_save (LrgVoxelStreamer  *self,
                         GError           **error);

/**
 * lrg_voxel_streamer_get_chunk_lod:
 * @self: an #LrgVoxelStreamer
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: the level of detail the chunk is meshed at, or -1 when it has
 *   no mesh from the streamer
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gint
lrg_voxel_streamer_get_chunk_lod (LrgVoxelStreamer *self,
                                  gint              cx,
                                  gint              cy,
                                  gint              cz);

/**
 * lrg_voxel_streamer_get_stats:
 * @self: an #LrgVoxelStreamer
 * @out_stats: (out caller-allocates): the statistics
 *
 * Fills the statistics.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_streamer_get_stats (LrgVoxelStreamer      *self,
                              LrgVoxelStreamerStats *out_stats);

/**
 * lrg_voxel_volume_downsample:
 * @volume: an #LrgVoxelVolume
 * @factor: cells per output cell along each axis (2, 4, 8, ...)
 *
 * A coarser copy for level of detail: an output cell is solid when at
 * least half of its source cells are, and then holds their most common
 * non-air id (the lowest id on ties).
 *
 * Returns: (transfer full) (nullable): the downsampled volume, %NULL for a
 *   factor that is 0 or not a power of two
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_downsample (LrgVoxelVolume *volume,
                             guint           factor);

G_END_DECLS
