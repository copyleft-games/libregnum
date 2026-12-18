/* lrg-destructible-mesh.h - Fractured meshes and structures that break apart
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgDestructibleMesh is one or more pre-fractured parts (a wall, a
 * floor slab, a pillar...) placed in the world. Their chunks are the
 * nodes of one LrgStressSolver graph, bonded inside each part by the
 * fracture's bonds and between parts where their faces touch. Damage
 * wears chunks down until they break off; the stress solver then decides
 * what the rest can still carry, and every island that no longer reaches
 * an anchor falls as one body, splitting into its chunks when it lands
 * hard and shattering further where a chunk has a child fracture.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "lrg-stress-solver.h"
#include "../physics/lrg-fracture.h"
#include "../physics/lrg-collision-mesh.h"
#include "../pathfinding/lrg-nav-rebaker.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_MESH (lrg_destructible_mesh_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleMesh, lrg_destructible_mesh, LRG, DESTRUCTIBLE_MESH, GObject)

/**
 * lrg_destructible_mesh_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 *
 * Creates an empty destructible. Add at least one part, then add it to a
 * destruction world (which prepares it) or call
 * lrg_destructible_mesh_prepare().
 *
 * Returns: (transfer full): a new #LrgDestructibleMesh
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleMesh * lrg_destructible_mesh_new (const gchar *id);

/**
 * lrg_destructible_mesh_add_part:
 * @self: an #LrgDestructibleMesh
 * @fracture: a built #LrgFracture (a reference is taken; it is not
 *   changed)
 * @material: the part's #LrgDestructionMaterial (a reference is taken)
 * @matrix: (array fixed-size=16) (nullable): the part's rigid
 *   source-to-world matrix, column-major (%NULL: identity)
 * @error: (nullable): return location for an error
 *
 * Adds a part. Several parts make a structure: a building of walls,
 * floors and pillars carried by one stress graph.
 *
 * Since 0.16.4 a prepared (standing) destructible takes parts too: the
 * new part's chunks join the graph at once, bonded inside the part and
 * to every attached chunk of another part its faces lie on, anchored by
 * the same ground height and anchor boxes, and the structure is solved
 * again at the next step. (Before 0.16.4 this failed.) Chunk indices of
 * the parts already there do not change. A part added to an undamaged
 * structure gets the same bonds as one prepared at once, in another
 * order, so the two are not bit-identical: peers in a networked game add
 * parts at the same tick in the same order. A part bonds only to what
 * stands when it joins: no bond to a chunk that is gone or falling then,
 * and restoring the destructible later does not add one.
 *
 * Returns: the part index, or %LRG_STRESS_SOLVER_NONE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT (an unbuilt fracture, a
 *   non-finite or non-rigid matrix)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_add_part (LrgDestructibleMesh     *self,
                                      LrgFracture             *fracture,
                                      LrgDestructionMaterial  *material,
                                      const gfloat            *matrix,
                                      GError                 **error);

/**
 * lrg_destructible_mesh_remove_part:
 * @self: an #LrgDestructibleMesh
 * @part: a part index
 *
 * Takes a part out of the structure in place: its attached chunks go
 * without debris, their nodes and bonds leave the stress graph and
 * their bodies, collision instances and nav solids are removed. Chunks
 * of the part that were already falling stay debris. Whatever hung only
 * from the part falls at the next step; the other parts keep their
 * state, bodies and chunk indices. The part keeps its index (it counts
 * in lrg_destructible_mesh_get_part_count()) and never stands again,
 * not even after lrg_destructible_restore() (which undoes damage, not
 * edits). Removing a part before preparing leaves it out of the
 * standing structure.
 *
 * A state saved while the part stood does not load afterwards
 * (%LRG_DESTRUCTION_ERROR_CORRUPT): membership is not part of the
 * simulation state, so peers remove parts at the same tick.
 *
 * Returns: %TRUE when the part was removed, %FALSE for an unknown or
 *   already removed part
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_remove_part (LrgDestructibleMesh *self,
                                            guint                part);

/**
 * lrg_destructible_mesh_is_part_removed:
 * @self: an #LrgDestructibleMesh
 * @part: a part index
 *
 * Returns: %TRUE when @part was removed with
 *   lrg_destructible_mesh_remove_part()
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_is_part_removed (LrgDestructibleMesh *self,
                                                guint                part);

/**
 * lrg_destructible_mesh_restore_part:
 * @self: an #LrgDestructibleMesh
 * @part: a part index
 * @error: (nullable): return location for an error
 *
 * Puts one part back to intact where it stands, without touching any
 * other part: a repair.
 *
 * - Every chunk of the part is attached again with full health, at its
 *   rest place.
 * - The part's debris goes: falling chunks, clusters made of its chunks
 *   and shards of its chunks are removed through the
 *   #LrgDebrisManager. A falling cluster that also holds chunks of other
 *   parts is formed again from those chunks alone (one body per group
 *   that is still bonded), where they are and with the cluster's linear
 *   velocity; the cluster's spin is not carried over.
 * - The part is bonded as a part joining at this moment would be
 *   (lrg_destructible_mesh_add_part() on a prepared destructible): whole
 *   inside, bonded to every *attached* chunk of another part its faces
 *   lie on, not bonded to chunks that are gone or falling. Every bond of
 *   the part starts without load; bonds that broke under load are whole
 *   again.
 * - Its chunks are anchored as a join would anchor them: on the ground
 *   or inside an anchor box.
 *
 * No part is added and no index moves: the part count, the chunk count
 * and the size of the stress graph are what they were, so the result is
 * an ordinary state for #LrgSimStateful. A state saved before the call
 * loads after it (and takes the damage back), a state saved after it
 * loads into any peer with the same parts. The call is deterministic:
 * peers that call it at the same tick hold the same bytes afterwards.
 * Call it between steps, never from a dynamics or damage signal handler.
 *
 * Before the destructible is prepared every part is whole and the call
 * does nothing. Cost: one pass over the stress graph (nodes and bonds)
 * and over the falling bodies, plus a static body and a collision
 * instance per chunk that stands again.
 *
 * Returns: %TRUE on success; %FALSE with
 *   %LRG_DESTRUCTION_ERROR_NOT_FOUND for an unknown part and
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for a removed one (a removed
 *   part never stands again: add a part instead); nothing has changed
 *   then
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_restore_part (LrgDestructibleMesh  *self,
                                             guint                 part,
                                             GError              **error);

/**
 * lrg_destructible_mesh_get_part_revision:
 * @self: an #LrgDestructibleMesh
 * @part: a part index
 *
 * A counter that moves whenever the standing picture of @part changes:
 * a chunk of it took damage, left the structure (gone or falling) or
 * stands again (lrg_destructible_mesh_restore_part(),
 * lrg_destructible_restore(), a loaded state). Code that keeps a figure
 * per part (how much of it stands) reads the chunks again only when the
 * number differs from the one it saw, instead of every step.
 *
 * The counter is bookkeeping of this object, not simulation state: it
 * is not saved, two peers in the same state may hold different values,
 * and it may wrap. Compare it for equality with a value read earlier
 * from the same object, nothing else. A chunk that goes from falling to
 * gone does not move it (it stood in neither state).
 *
 * Returns: the part's revision, 0 for an unknown part
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_get_part_revision (LrgDestructibleMesh *self,
                                               guint                part);

/**
 * lrg_destructible_mesh_get_part_chunks:
 * @self: a prepared #LrgDestructibleMesh
 * @part: a part index
 * @first: (out) (optional): the part's first chunk index
 * @count: (out) (optional): the part's number of chunks
 *
 * The part's chunks are @first to @first + @count - 1.
 *
 * Returns: %FALSE before preparing or for an unknown part
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_get_part_chunks (LrgDestructibleMesh *self,
                                                guint                part,
                                                guint               *first,
                                                guint               *count);

/**
 * lrg_destructible_mesh_get_part_count:
 * @self: an #LrgDestructibleMesh
 *
 * Returns: the number of parts
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_get_part_count (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_get_part_fracture:
 * @self: an #LrgDestructibleMesh
 * @part: a part index
 *
 * Returns: (transfer none) (nullable): the part's fracture
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgFracture * lrg_destructible_mesh_get_part_fracture (LrgDestructibleMesh *self,
                                                       guint                part);

/**
 * lrg_destructible_mesh_get_part_material:
 * @self: an #LrgDestructibleMesh
 * @part: a part index
 *
 * Returns: (transfer none) (nullable): the part's material
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial * lrg_destructible_mesh_get_part_material (LrgDestructibleMesh *self,
                                                                  guint                part);

/**
 * lrg_destructible_mesh_set_ground_anchor:
 * @self: an #LrgDestructibleMesh that is not prepared yet
 * @enabled: whether chunks resting on the ground are anchored
 * @height: the ground's world height
 *
 * With the ground anchor on (the default, at the lowest point of all
 * parts not removed when it is prepared) every chunk whose bottom lies within
 * #LrgDestructibleMesh:anchor-tolerance of @height holds.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_set_ground_anchor (LrgDestructibleMesh *self,
                                              gboolean             enabled,
                                              gdouble              height);

/**
 * lrg_destructible_mesh_add_anchor_box:
 * @self: an #LrgDestructibleMesh
 * @min: (array fixed-size=3): the box's world minimum
 * @max: (array fixed-size=3): the box's world maximum
 *
 * Anchors every chunk whose bounds overlap the box: where a wall is
 * built into something that does not break (a cliff, an indestructible
 * frame). Since 0.16.4 a box added after preparing anchors the chunks of
 * parts added from then on (lrg_destructible_mesh_add_part()); chunks
 * already standing keep their anchoring.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_add_anchor_box (LrgDestructibleMesh *self,
                                           const gdouble       *min,
                                           const gdouble       *max);

/**
 * lrg_destructible_mesh_clear_anchors:
 * @self: an #LrgDestructibleMesh that is not prepared yet
 *
 * Removes the anchor boxes and turns the ground anchor off.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_clear_anchors (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_prepare:
 * @self: an #LrgDestructibleMesh with at least one part
 * @error: (nullable): return location for an error
 *
 * Builds the stress graph: one node per chunk (mass from the part's
 * material density), the fractures' bonds, bonds between touching parts
 * (#LrgDestructibleMesh:bond-tolerance) and the anchors. Adding the
 * destructible to a world prepares it; preparing twice does nothing.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_prepare (LrgDestructibleMesh  *self,
                                        GError              **error);

/**
 * lrg_destructible_mesh_is_prepared:
 * @self: an #LrgDestructibleMesh
 *
 * Returns: %TRUE once prepared
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_is_prepared (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_get_stress_solver:
 * @self: a prepared #LrgDestructibleMesh
 *
 * Node i is chunk i; read bond loads for a stress overlay.
 *
 * Returns: (transfer none): the stress graph
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgStressSolver * lrg_destructible_mesh_get_stress_solver (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_get_chunk_count:
 * @self: an #LrgDestructibleMesh
 *
 * Returns: the chunks of all parts (part 0's first)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_get_chunk_count (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_get_chunk:
 * @self: an #LrgDestructibleMesh
 * @chunk: a chunk index
 * @part: (out) (optional): the chunk's part
 *
 * Returns: (transfer none) (nullable): the fracture chunk
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const LrgFractureChunk * lrg_destructible_mesh_get_chunk (LrgDestructibleMesh *self,
                                                          guint                chunk,
                                                          guint               *part);

/**
 * lrg_destructible_mesh_get_chunk_state:
 * @self: an #LrgDestructibleMesh
 * @chunk: a chunk index
 *
 * Returns: the chunk's state (%LRG_DESTRUCTION_CHUNK_GONE when out of
 *   range)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionChunkState lrg_destructible_mesh_get_chunk_state (LrgDestructibleMesh *self,
                                                                guint                chunk);

/**
 * lrg_destructible_mesh_get_chunk_health:
 * @self: an #LrgDestructibleMesh
 * @chunk: a chunk index
 * @max_health: (out) (optional): its health when whole
 *
 * Returns: the chunk's health (toughness x volume when whole)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_destructible_mesh_get_chunk_health (LrgDestructibleMesh *self,
                                                guint                chunk,
                                                gdouble             *max_health);

/**
 * lrg_destructible_mesh_get_chunk_body:
 * @self: an #LrgDestructibleMesh
 * @chunk: a chunk index
 * @body: (out) (optional): the dynamics body the chunk is part of
 *
 * Attached chunks have a static body each; falling ones share their
 * cluster's dynamic body.
 *
 * Returns: %TRUE when the chunk has a body
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_get_chunk_body (LrgDestructibleMesh *self,
                                               guint                chunk,
                                               guint               *body);

/**
 * lrg_destructible_mesh_get_chunk_matrix:
 * @self: an #LrgDestructibleMesh
 * @chunk: a chunk index
 * @out: (out caller-allocates) (array fixed-size=16): the world matrix
 *   of the chunk's centred mesh (lrg_fracture_chunk_create_mesh() with
 *   @centered %TRUE), column-major
 *
 * Returns: %FALSE for a gone chunk (nothing to draw)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_get_chunk_matrix (LrgDestructibleMesh *self,
                                                 guint                chunk,
                                                 gfloat              *out);

/**
 * lrg_destructible_mesh_count_chunks:
 * @self: an #LrgDestructibleMesh
 * @state: a chunk state
 *
 * Returns: the number of chunks in @state
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_count_chunks (LrgDestructibleMesh      *self,
                                          LrgDestructionChunkState  state);

/**
 * lrg_destructible_mesh_get_cluster_count:
 * @self: an #LrgDestructibleMesh
 *
 * Returns: the falling clusters that still hold more than one chunk
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_get_cluster_count (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_get_shard_count:
 * @self: an #LrgDestructibleMesh
 *
 * Shards are the pieces of child fractures thrown off by destroyed or
 * shattered chunks: debris bodies the destructible draws but that are
 * not part of the structure.
 *
 * Returns: the shards that have a body
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_get_shard_count (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_get_shard:
 * @self: an #LrgDestructibleMesh
 * @index: below lrg_destructible_mesh_get_shard_count()
 * @part: (out) (optional): the part it came from
 * @matrix: (out caller-allocates) (array fixed-size=16) (optional): the
 *   world matrix of its centred mesh
 *
 * Returns: (transfer none) (nullable): the shard's fracture chunk
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
const LrgFractureChunk * lrg_destructible_mesh_get_shard (LrgDestructibleMesh *self,
                                                          guint                index,
                                                          guint               *part,
                                                          gfloat              *matrix);

/**
 * lrg_destructible_mesh_set_collision_mesh:
 * @self: an #LrgDestructibleMesh
 * @mesh: (nullable): a collision mesh (a reference is taken)
 *
 * Every attached chunk is an instance in @mesh (a character controller
 * then walks on the structure and through its holes); a chunk that
 * breaks off is removed from it.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_set_collision_mesh (LrgDestructibleMesh *self,
                                               LrgCollisionMesh    *mesh);

/**
 * lrg_destructible_mesh_set_nav_rebaker:
 * @self: an #LrgDestructibleMesh
 * @rebaker: (nullable): a nav rebaker (a reference is taken)
 *
 * Every attached chunk is a dynamic solid of @rebaker (agents walk
 * round the structure); a chunk that breaks off is removed, so the next
 * rebake opens the way through the hole.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_set_nav_rebaker (LrgDestructibleMesh *self,
                                            LrgNavRebaker       *rebaker);

/**
 * lrg_destructible_mesh_set_colors:
 * @self: an #LrgDestructibleMesh
 * @part: a part index
 * @surface: (array fixed-size=4): RGBA of the original surface
 * @interior: (array fixed-size=4): RGBA of the cut (interior) faces
 *
 * Vertex colours of the part's chunk meshes. The default is the
 * material's debris colour for the surface and the same, 35 % darker,
 * for the inside.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_set_colors (LrgDestructibleMesh *self,
                                       guint                part,
                                       const guint8        *surface,
                                       const guint8        *interior);

/**
 * lrg_destructible_mesh_set_shader:
 * @self: an #LrgDestructibleMesh
 * @shader: (nullable): the shader chunks are drawn with (pass
 *   lrg_light_set_get_shader() for lighting), %NULL for raylib's default
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_set_shader (LrgDestructibleMesh *self,
                                       GrlShader           *shader);

/**
 * lrg_destructible_mesh_draw:
 * @self: an #LrgDestructibleMesh
 *
 * Draws every attached and falling chunk with its vertex colours, inside
 * a 3D mode. Chunk meshes are uploaded on first use. Does nothing without
 * a graphics context.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_draw (LrgDestructibleMesh *self);

/**
 * lrg_destructible_mesh_release_gpu:
 * @self: an #LrgDestructibleMesh
 *
 * Frees the uploaded chunk meshes (before the window closes).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_release_gpu (LrgDestructibleMesh *self);

G_END_DECLS
