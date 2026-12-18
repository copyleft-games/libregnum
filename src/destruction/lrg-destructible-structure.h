/* lrg-destructible-structure.h - A building of named members that stands as one
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgDestructibleStructure groups named members (walls, floors,
 * pillars, each a pre-fractured part) into one LrgDestructibleMesh, so
 * one stress graph carries them all. Members can join before the
 * structure stands or while it stands (they bond to what they touch at
 * once) and leave one at a time without tearing the rest down. It also
 * answers which member a chunk belongs to and how much of each member
 * still stands.
 *
 * The structure is a handle, not a destructible: add its mesh
 * (lrg_destructible_structure_get_mesh()) to the LrgDestructionWorld,
 * draw it and save its state as for any LrgDestructibleMesh.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "lrg-destructible-mesh.h"
#include "../physics/lrg-fracture.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_STRUCTURE (lrg_destructible_structure_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleStructure, lrg_destructible_structure, LRG, DESTRUCTIBLE_STRUCTURE, GObject)

/**
 * lrg_destructible_structure_new:
 * @id: the structure's id: its mesh's destructible id, unique within the
 *   #LrgDestructionWorld
 *
 * Creates a structure without members, and its (empty, unprepared)
 * mesh.
 *
 * Returns: (transfer full): a new #LrgDestructibleStructure
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleStructure * lrg_destructible_structure_new (const gchar *id);

/**
 * lrg_destructible_structure_get_id:
 * @self: an #LrgDestructibleStructure
 *
 * Returns: (transfer none): the structure's id
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_destructible_structure_get_id (LrgDestructibleStructure *self);

/**
 * lrg_destructible_structure_get_mesh:
 * @self: an #LrgDestructibleStructure
 *
 * The destructible that carries every member: add it to a destruction
 * world (which prepares it: the structure stands), set its anchors,
 * strength scale, collision mesh and nav rebaker, draw it.
 *
 * Returns: (transfer none): the structure's #LrgDestructibleMesh
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleMesh * lrg_destructible_structure_get_mesh (LrgDestructibleStructure *self);

/**
 * lrg_destructible_structure_is_standing:
 * @self: an #LrgDestructibleStructure
 *
 * Returns: %TRUE once the mesh is prepared (added to a world or
 *   lrg_destructible_mesh_prepare() called)
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_structure_is_standing (LrgDestructibleStructure *self);

/**
 * lrg_destructible_structure_add_member:
 * @self: an #LrgDestructibleStructure
 * @name: the member's name, unique among the current members (a name
 *   that left may be used again)
 * @fracture: a built #LrgFracture (a reference is taken)
 * @material: the member's #LrgDestructionMaterial (a reference is taken)
 * @matrix: (array fixed-size=16) (nullable): the member's rigid
 *   source-to-world matrix, column-major (%NULL: identity)
 * @error: (nullable): return location for an error
 *
 * Adds a member: one part of the mesh. Before the structure stands the
 * member is bonded when it is prepared; while it stands the member
 * joins the stress graph at once, bonded to every attached chunk its
 * faces lie on (see lrg_destructible_mesh_add_part()). Emits
 * #LrgDestructibleStructure::member-added.
 *
 * Returns: %TRUE on success; %FALSE with
 *   %LRG_DESTRUCTION_ERROR_DUPLICATE for a name already in use, or
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT for an empty or invalid
 *   UTF-8 name, an unbuilt fracture or a non-rigid matrix
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_structure_add_member (LrgDestructibleStructure  *self,
                                                const gchar               *name,
                                                LrgFracture               *fracture,
                                                LrgDestructionMaterial    *material,
                                                const gfloat              *matrix,
                                                GError                   **error);

/**
 * lrg_destructible_structure_remove_member:
 * @self: an #LrgDestructibleStructure
 * @name: a member's name
 *
 * Takes the member out in place (lrg_destructible_mesh_remove_part()):
 * its standing chunks go, the other members keep their state, and what
 * hung only from it falls at the next step. Emits
 * #LrgDestructibleStructure::member-removed.
 *
 * Returns: %TRUE when @name was a member
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_structure_remove_member (LrgDestructibleStructure *self,
                                                   const gchar              *name);

/**
 * lrg_destructible_structure_has_member:
 * @self: an #LrgDestructibleStructure
 * @name: a name
 *
 * Returns: %TRUE when @name is a current member
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_structure_has_member (LrgDestructibleStructure *self,
                                                const gchar              *name);

/**
 * lrg_destructible_structure_get_member_count:
 * @self: an #LrgDestructibleStructure
 *
 * Returns: the current members (removed ones do not count)
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_structure_get_member_count (LrgDestructibleStructure *self);

/**
 * lrg_destructible_structure_list_members:
 * @self: an #LrgDestructibleStructure
 *
 * Returns: (transfer full) (array zero-terminated=1): the current
 *   members' names in the order they joined; free with g_strfreev()
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_destructible_structure_list_members (LrgDestructibleStructure *self);

/**
 * lrg_destructible_structure_get_member_part:
 * @self: an #LrgDestructibleStructure
 * @name: a member's name
 *
 * Returns: the member's part index in the mesh, or
 *   %LRG_STRESS_SOLVER_NONE when @name is not a member
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_structure_get_member_part (LrgDestructibleStructure *self,
                                                  const gchar              *name);

/**
 * lrg_destructible_structure_get_part_member:
 * @self: an #LrgDestructibleStructure
 * @part: a part index of the mesh
 *
 * Returns: (transfer none) (nullable): the name of the member that is
 *   @part, %NULL for an unknown part or one whose member left
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_destructible_structure_get_part_member (LrgDestructibleStructure *self,
                                                          guint                     part);

/**
 * lrg_destructible_structure_get_chunk_member:
 * @self: an #LrgDestructibleStructure
 * @chunk: a chunk index of the mesh
 *
 * Which member a chunk came from: what a hit (a chunk index from a
 * pick or a body lookup) belongs to.
 *
 * Returns: (transfer none) (nullable): the member's name, %NULL before
 *   the structure stands, for an unknown chunk or a member that left
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_destructible_structure_get_chunk_member (LrgDestructibleStructure *self,
                                                           guint                     chunk);

/**
 * lrg_destructible_structure_count_member_chunks:
 * @self: an #LrgDestructibleStructure
 * @name: a member's name
 * @state: a chunk state
 *
 * How much of a member is left: count %LRG_DESTRUCTION_CHUNK_ATTACHED
 * against lrg_destructible_mesh_get_part_chunks() for "the east wall is
 * 40 % down".
 *
 * Returns: the member's chunks in @state (0 before the structure
 *   stands or for an unknown name)
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_structure_count_member_chunks (LrgDestructibleStructure *self,
                                                      const gchar              *name,
                                                      LrgDestructionChunkState  state);

/**
 * lrg_destructible_structure_restore_member:
 * @self: an #LrgDestructibleStructure
 * @name: a member's name
 * @error: (nullable): return location for an error
 *
 * Repairs a member in place (lrg_destructible_mesh_restore_part()): its
 * chunks stand again, whole; its debris is removed; it is bonded to
 * what stands around it now and anchored, exactly as a member joining
 * at this moment would be. The member keeps its name, its part index
 * and its chunk indices, no part is added, and every other member is
 * left as it is. The result is an ordinary simulation state: a state
 * saved before the repair loads after it and the other way round.
 * Deterministic; call it between steps. The member's new state is
 * reported by the next lrg_destructible_structure_update().
 *
 * A member that left (lrg_destructible_structure_remove_member()) is no
 * member and cannot be restored: add it again.
 *
 * Returns: %TRUE on success; %FALSE with %LRG_DESTRUCTION_ERROR_NOT_FOUND
 *   when @name is not a current member
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_structure_restore_member (LrgDestructibleStructure  *self,
                                                    const gchar               *name,
                                                    GError                   **error);

/**
 * lrg_destructible_structure_get_member_integrity:
 * @self: an #LrgDestructibleStructure
 * @name: a member's name
 *
 * How whole a member is: the health of its chunks that stand (attached)
 * over the health of all its chunks when whole. A chunk's full health
 * is its material's toughness times its volume, so this is the
 * standing, undamaged share of the member by volume: 1 untouched, lower
 * as chunks are worn down, break off or fall, 0 when none stands. It
 * says nothing about bonds.
 *
 * The figure is always current and is kept per member: asking costs
 * one comparison (lrg_destructible_mesh_get_part_revision()) for a
 * member nothing happened to since it was last asked, and one pass over
 * that member's chunks otherwise.
 *
 * Returns: 0 .. 1; 1 before the structure stands; 0 when @name is not a
 *   current member
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_destructible_structure_get_member_integrity (LrgDestructibleStructure *self,
                                                         const gchar              *name);

/**
 * lrg_destructible_structure_get_member_state:
 * @self: an #LrgDestructibleStructure
 * @name: a member's name
 *
 * The member's state by the rule the whole destructible uses:
 * %LRG_DESTRUCTIBLE_STATE_INTACT (every chunk stands with full health),
 * %LRG_DESTRUCTIBLE_STATE_DAMAGED (every chunk stands, some worn),
 * %LRG_DESTRUCTIBLE_STATE_BROKEN (some chunks gone or falling) or
 * %LRG_DESTRUCTIBLE_STATE_DESTROYED (none stands). Always current, at
 * the cost of lrg_destructible_structure_get_member_integrity().
 *
 * Returns: the state; %LRG_DESTRUCTIBLE_STATE_INTACT before the
 *   structure stands; %LRG_DESTRUCTIBLE_STATE_DESTROYED when @name is
 *   not a current member
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleState lrg_destructible_structure_get_member_state (LrgDestructibleStructure *self,
                                                                  const gchar              *name);

/**
 * lrg_destructible_structure_update:
 * @self: an #LrgDestructibleStructure
 *
 * Reports what happened to the members since the last call: emits
 * #LrgDestructibleStructure::member-state-changed for every member
 * whose state differs from the one last reported, in the order the
 * members joined. Call it once per fixed step, after
 * lrg_destruction_world_step() (and never from a damage or dynamics
 * handler); whoever owns the structure calls it (#LrgBuildingDestruction
 * does for its structure). Without the call nothing is emitted; the
 * getters are current all the same.
 *
 * Cost: one comparison per member, plus one pass over the chunks of
 * each member that changed.
 *
 * Returns: the number of signals emitted
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_structure_update (LrgDestructibleStructure *self);

G_END_DECLS
