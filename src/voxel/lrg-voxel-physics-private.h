/* lrg-voxel-physics-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the library itself needs from LrgVoxelCollider beyond its public
 * API: the static body a collider keeps for a chunk.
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

G_END_DECLS
