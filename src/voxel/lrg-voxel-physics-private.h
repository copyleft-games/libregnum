/* lrg-voxel-physics-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the library itself needs from LrgVoxelCollider beyond its public
 * API: the static body a collider keeps for a chunk, and a way to bring
 * the colliders of a voxel world up to date for a snapshot.
 */

#pragma once

#include <glib-object.h>
#include "lrg-voxel-physics.h"

G_BEGIN_DECLS

/* The static body an immediate-mode collider (LrgVoxelCollider:immediate)
 * over @world keeps in @dynamics for the chunk with packed key @key.
 * %FALSE when there is no such collider, when the chunk has no collision
 * geometry, or when two such colliders both keep one (nobody could say
 * which is meant).
 *
 * Only immediate-mode colliders answer: their bodies are current whenever
 * anyone can ask, and are a function of the voxels alone. A replication
 * snapshot of what lies on the voxels (LrgVoxelDestructible) lists these
 * bodies with its own, so that they stand in the same place of the
 * receiver's solver order as in the sender's. */
G_GNUC_INTERNAL gboolean lrg_voxel_collider_find_chunk_body (LrgDynamicsWorld *dynamics,
                                                             LrgVoxelWorld    *world,
                                                             gint64            key,
                                                             guint            *body);

/* What keeps chunk bodies for a voxel world in a dynamics world. */
typedef enum
{
	LRG_VOXEL_COLLIDER_BODIES_NONE,        /* no collider over that world keeps bodies there */
	LRG_VOXEL_COLLIDER_BODIES_IMMEDIATE,   /* only immediate-mode colliders do */
	LRG_VOXEL_COLLIDER_BODIES_QUEUED       /* a collider in the default (queued) mode does */
} LrgVoxelColliderBodies;

/* Says which kind of collider over @world keeps chunk bodies in
 * @dynamics and, with @flush_queued, brings every queued (default mode)
 * one into the state a replication snapshot of what lies on the voxels
 * needs, on the side that saves it (LrgVoxelDestructible:exact-snapshots)
 * and on the side that loads such a block (version 4):
 *
 *   - what is pending is rebuilt now, without a budget, as
 *     lrg_voxel_collider_update (collider, 0) would: every chunk has
 *     the body of its voxels;
 *   - from then on, for good, that collider replaces a chunk's body
 *     only when its triangles changed, as an immediate-mode collider
 *     does. It still rebuilds in lrg_voxel_collider_update() only, in
 *     key order and within the caller's budget: when a body is replaced
 *     stays the host's business, whether it is replaced no longer
 *     depends on who reported a chunk.
 *
 * A collider nobody ever calls this for (a world that never saves or
 * loads such a snapshot) does what it always did. Without @flush_queued
 * nothing is touched. Immediate-mode colliders are always current. */
G_GNUC_INTERNAL LrgVoxelColliderBodies lrg_voxel_collider_prepare_snapshot (LrgDynamicsWorld *dynamics,
                                                                            LrgVoxelWorld    *world,
                                                                            gboolean          flush_queued);

/* The static body a queued (default mode) collider over @world, prepared
 * by lrg_voxel_collider_prepare_snapshot(), keeps in @dynamics for the
 * chunk with packed key @key; %FALSE as for
 * lrg_voxel_collider_find_chunk_body(), and for a queued collider that
 * was never prepared (its bodies say nothing about the voxels). */
G_GNUC_INTERNAL gboolean lrg_voxel_collider_find_queued_chunk_body (LrgDynamicsWorld *dynamics,
                                                                    LrgVoxelWorld    *world,
                                                                    gint64            key,
                                                                    guint            *body);

G_END_DECLS
