/* lrg-building-destruction.h - Placed buildings as members of a destructible structure
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgBuildingDestruction joins the building module to the destruction
 * module: every LrgBuildingInstance placed on one of its build grids
 * becomes a load-bearing member of one LrgDestructibleStructure. A piece
 * bonds to what it touches when it joins, can be damaged, falls when it
 * loses its support, frees its grid cells when it is destroyed, and can
 * be repaired.
 *
 * The building module is a 2D grid; the bridge gives it the third
 * dimension. Each build grid is one level (a build layer with a base
 * height), and each building definition maps to an LrgBuildingPiece: a
 * box (floor slab, wall on a cell edge, pillar, full block) of a
 * destruction material.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-enums.h"
#include "lrg-building-def.h"
#include "lrg-building-instance.h"
#include "lrg-build-grid.h"
#include "lrg-placement-system.h"
#include "../destruction/lrg-destruction-types.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-destruction-world.h"
#include "../destruction/lrg-destructible-structure.h"

G_BEGIN_DECLS

/* ==========================================================================
 * LrgBuildingPieceKind
 * ========================================================================== */

/**
 * LrgBuildingPieceKind:
 * @LRG_BUILDING_PIECE_FLOOR: a slab over the whole footprint (a floor, a
 *   roof)
 * @LRG_BUILDING_PIECE_WALL: a wall #LrgBuildingPiece.thickness thick on
 *   one edge of the footprint, inside it; the rotation picks the edge
 * @LRG_BUILDING_PIECE_PILLAR: a square post of side
 *   #LrgBuildingPiece.thickness in the middle of the footprint
 * @LRG_BUILDING_PIECE_BLOCK: a box over the whole footprint (the same
 *   box as a floor; the kinds differ in their defaults)
 *
 * The shape a building definition has in the world.
 *
 * Since: 0.17
 */
typedef enum
{
	LRG_BUILDING_PIECE_FLOOR,
	LRG_BUILDING_PIECE_WALL,
	LRG_BUILDING_PIECE_PILLAR,
	LRG_BUILDING_PIECE_BLOCK
} LrgBuildingPieceKind;

LRG_AVAILABLE_IN_ALL
GType lrg_building_piece_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_BUILDING_PIECE_KIND (lrg_building_piece_kind_get_type ())

/* ==========================================================================
 * LrgBuildingPiece
 * ========================================================================== */

#define LRG_TYPE_BUILDING_PIECE (lrg_building_piece_get_type ())

typedef struct _LrgBuildingPiece LrgBuildingPiece;

/**
 * LrgBuildingPiece:
 * @kind: the shape
 * @height: the vertical size in metres (> 0): a slab's thickness, a
 *   wall's or pillar's height
 * @thickness: the horizontal thickness of a wall or the side of a
 *   pillar in metres (> 0; limited to the footprint); floors and blocks
 *   ignore it
 * @material: (nullable): a destruction material preset name ("stone",
 *   "wood"...); set with lrg_building_piece_set_material()
 * @material_object: (nullable): a material that overrides @material; set
 *   with lrg_building_piece_set_material_object()
 * @chunks: the fracture chunk hint (1 .. %LRG_FRACTURE_MAX_CHUNKS): how
 *   many chunks the piece breaks into
 * @seed: the fracture seed; pieces of the same size, chunks and seed
 *   share one fracture
 * @anchored: %TRUE holds the piece where it is placed, whatever it
 *   touches (a foundation, a beam built into a cliff). Pieces standing
 *   on the ground hold without it.
 *
 * How a building definition is built in the world. A boxed value type:
 * copy with lrg_building_piece_copy(), free with
 * lrg_building_piece_free().
 *
 * Since: 0.17
 */
struct _LrgBuildingPiece
{
	LrgBuildingPieceKind    kind;
	gdouble                 height;
	gdouble                 thickness;
	gchar                  *material;
	LrgDestructionMaterial *material_object;
	guint                   chunks;
	guint                   seed;
	gboolean                anchored;
};

LRG_AVAILABLE_IN_ALL
GType lrg_building_piece_get_type (void) G_GNUC_CONST;

/**
 * lrg_building_piece_new:
 * @kind: the shape
 *
 * Creates a piece with the kind's defaults: a floor 0.2 m thick of 6
 * chunks, a wall 2.4 m high and 0.2 m thick of 8 chunks, a pillar 2.4 m
 * high and 0.3 m square of 3 chunks, a block 1 m high of 4 chunks; all
 * of "concrete", seed 1, not anchored.
 *
 * Returns: (transfer full): a new #LrgBuildingPiece
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBuildingPiece * lrg_building_piece_new (LrgBuildingPieceKind kind);

/**
 * lrg_building_piece_copy:
 * @piece: an #LrgBuildingPiece
 *
 * Returns: (transfer full): a copy of @piece
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBuildingPiece * lrg_building_piece_copy (const LrgBuildingPiece *piece);

/**
 * lrg_building_piece_free:
 * @piece: an #LrgBuildingPiece
 *
 * Frees @piece.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_piece_free (LrgBuildingPiece *piece);

/**
 * lrg_building_piece_set_material:
 * @piece: an #LrgBuildingPiece
 * @preset: (nullable): a destruction material preset name (see
 *   lrg_destruction_material_list_presets()); %NULL for "concrete"
 *
 * Sets the preset the piece is made of and clears a material object.
 * The name is checked when the piece is given to a bridge.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_piece_set_material (LrgBuildingPiece *piece,
                                      const gchar      *preset);

/**
 * lrg_building_piece_set_material_object:
 * @piece: an #LrgBuildingPiece
 * @material: (nullable): a material (a reference is taken); %NULL goes
 *   back to the preset name
 *
 * Sets a material of your own; it overrides the preset name.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_piece_set_material_object (LrgBuildingPiece       *piece,
                                             LrgDestructionMaterial *material);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgBuildingPiece, lrg_building_piece_free)

/* ==========================================================================
 * LrgBuildingDestruction
 * ========================================================================== */

#define LRG_TYPE_BUILDING_DESTRUCTION (lrg_building_destruction_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBuildingDestruction, lrg_building_destruction, LRG, BUILDING_DESTRUCTION, GObject)

/**
 * lrg_building_destruction_new:
 * @world: the #LrgDestructionWorld the structure lives in (a reference
 *   is taken)
 * @structure_id: the id of the bridge's #LrgDestructibleStructure,
 *   unique within @world
 *
 * Creates a bridge without grids and pieces. Its structure joins @world
 * when the first piece joins.
 *
 * Returns: (transfer full): a new #LrgBuildingDestruction
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBuildingDestruction * lrg_building_destruction_new (LrgDestructionWorld *world,
                                                       const gchar         *structure_id);

/**
 * lrg_building_destruction_get_world:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: (transfer none): the destruction world
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionWorld * lrg_building_destruction_get_world (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_get_structure:
 * @self: an #LrgBuildingDestruction
 *
 * The structure the pieces are members of. Draw its mesh
 * (lrg_destructible_structure_get_mesh()), set the mesh's strength scale
 * and save its rollback state as for any #LrgDestructibleMesh; leave
 * adding and removing members to the bridge.
 *
 * Returns: (transfer none): the structure
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleStructure * lrg_building_destruction_get_structure (LrgBuildingDestruction *self);

/* ---- mapping ---- */

/**
 * lrg_building_destruction_set_origin:
 * @self: an #LrgBuildingDestruction
 * @x: world X of the grids' cell (0, 0) corner
 * @y: world height of the ground (the base of level 0)
 * @z: world Z of the grids' cell (0, 0) corner
 *
 * Sets where the grids lie in the world. Set it, the cell size and the
 * level bases before the first piece is placed: pieces already placed
 * do not move, and the ground anchor keeps the height the structure
 * first stood with.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_set_origin (LrgBuildingDestruction *self,
                                          gdouble                 x,
                                          gdouble                 y,
                                          gdouble                 z);

/**
 * lrg_building_destruction_get_origin:
 * @self: an #LrgBuildingDestruction
 * @x: (out) (optional): world X of the cell (0, 0) corner
 * @y: (out) (optional): world height of the ground
 * @z: (out) (optional): world Z of the cell (0, 0) corner
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_get_origin (LrgBuildingDestruction *self,
                                          gdouble                *x,
                                          gdouble                *y,
                                          gdouble                *z);

/**
 * lrg_building_destruction_set_cell_size:
 * @self: an #LrgBuildingDestruction
 * @cell_size: the side of a grid cell in metres (> 0; default 1)
 *
 * The world size of a cell. It replaces the build grid's own cell size
 * (which is in the game's 2D units) for the 3D mapping.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_set_cell_size (LrgBuildingDestruction *self,
                                             gdouble                 cell_size);

/**
 * lrg_building_destruction_get_cell_size:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: the side of a cell in metres
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_building_destruction_get_cell_size (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_set_level_height:
 * @self: an #LrgBuildingDestruction
 * @level_height: metres between the bases of consecutive levels that
 *   have no base of their own (> 0; default 3)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_set_level_height (LrgBuildingDestruction *self,
                                                gdouble                 level_height);

/**
 * lrg_building_destruction_get_level_height:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: the default distance between level bases in metres
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_building_destruction_get_level_height (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_set_level_base:
 * @self: an #LrgBuildingDestruction
 * @level: a level
 * @base: the height of the level's base above the origin, in metres
 *
 * Gives a level a base of its own. A level is a build layer, not
 * necessarily a storey: the build grid holds one building per cell, so
 * floors and the walls standing on them are placed on two grids, i.e.
 * two levels (floors at base 0, walls at base 0.2 for 0.2 m slabs).
 * Levels without a base of their own lie at level x level-height.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_set_level_base (LrgBuildingDestruction *self,
                                              guint                   level,
                                              gdouble                 base);

/**
 * lrg_building_destruction_get_level_base:
 * @self: an #LrgBuildingDestruction
 * @level: a level
 *
 * Returns: the height of the level's base above the origin, in metres
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_building_destruction_get_level_base (LrgBuildingDestruction *self,
                                                 guint                   level);

/**
 * lrg_building_destruction_cell_to_world:
 * @self: an #LrgBuildingDestruction
 * @x: grid X
 * @y: grid Y
 * @level: a level
 * @out: (out caller-allocates) (array fixed-size=3): the world position
 *   of the cell's lowest corner
 *
 * The mapping: world X = origin X + @x x cell size, world Y = origin Y +
 * the level's base, world Z = origin Z + @y x cell size (grid Y is
 * world Z). The cell covers one cell size from there along +X and +Z.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_cell_to_world (LrgBuildingDestruction *self,
                                             gint                    x,
                                             gint                    y,
                                             guint                   level,
                                             gdouble                *out);

/**
 * lrg_building_destruction_world_to_cell:
 * @self: an #LrgBuildingDestruction
 * @world_x: world X
 * @world_z: world Z
 * @x: (out) (optional): grid X of the cell that holds the point
 * @y: (out) (optional): grid Y of the cell that holds the point
 *
 * The inverse of lrg_building_destruction_cell_to_world() on the ground
 * plane (floor division: points left of the origin give negative
 * cells).
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_world_to_cell (LrgBuildingDestruction *self,
                                             gdouble                 world_x,
                                             gdouble                 world_z,
                                             gint                   *x,
                                             gint                   *y);

/**
 * lrg_building_destruction_get_piece_bounds:
 * @self: an #LrgBuildingDestruction
 * @definition: a building definition
 * @x: grid X of the footprint's lowest cell
 * @y: grid Y of the footprint's lowest cell
 * @rotation: the rotation
 * @level: the level
 * @min: (out caller-allocates) (array fixed-size=3): the box's world
 *   minimum
 * @max: (out caller-allocates) (array fixed-size=3): the box's world
 *   maximum
 *
 * The world box a building would be built as: what a placement ghost
 * draws. The footprint is the definition's width x height cells,
 * swapped at 90 and 270 degrees. A wall lies on the footprint's low Z
 * edge at 0 degrees, the high X edge at 90, the high Z edge at 180 and
 * the low X edge at 270.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_get_piece_bounds (LrgBuildingDestruction *self,
                                                LrgBuildingDef         *definition,
                                                gint                    x,
                                                gint                    y,
                                                LrgRotation             rotation,
                                                guint                   level,
                                                gdouble                *min,
                                                gdouble                *max);

/* ---- pieces and definitions ---- */

/**
 * lrg_building_destruction_set_piece:
 * @self: an #LrgBuildingDestruction
 * @def_id: a building definition id
 * @piece: (nullable): the piece (copied); %NULL goes back to the default
 *   piece
 * @error: (nullable): return location for an error
 *
 * Sets how buildings of a definition are built. Buildings already
 * placed keep the piece they were built with (also through a repair,
 * which restores the part they have) until they are placed again.
 *
 * Returns: %TRUE on success; %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT (a size that is not
 *   positive and finite, a chunk hint out of range) or
 *   %LRG_DESTRUCTION_ERROR_NOT_FOUND (an unknown material preset)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_set_piece (LrgBuildingDestruction  *self,
                                             const gchar             *def_id,
                                             const LrgBuildingPiece  *piece,
                                             GError                 **error);

/**
 * lrg_building_destruction_get_piece:
 * @self: an #LrgBuildingDestruction
 * @def_id: a building definition id
 *
 * Returns: (transfer none): the piece buildings of @def_id are built
 *   as: its own, or the default piece
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const LrgBuildingPiece * lrg_building_destruction_get_piece (LrgBuildingDestruction *self,
                                                             const gchar            *def_id);

/**
 * lrg_building_destruction_set_default_piece:
 * @self: an #LrgBuildingDestruction
 * @piece: the piece (copied) for definitions without one
 * @error: (nullable): return location for an error
 *
 * The default piece is a concrete block 1 m high.
 *
 * Returns: %TRUE on success (errors as
 *   lrg_building_destruction_set_piece())
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_set_default_piece (LrgBuildingDestruction  *self,
                                                     const LrgBuildingPiece  *piece,
                                                     GError                 **error);

/**
 * lrg_building_destruction_get_default_piece:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: (transfer none): the piece for definitions without one
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const LrgBuildingPiece * lrg_building_destruction_get_default_piece (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_add_def:
 * @self: an #LrgBuildingDestruction
 * @definition: a building definition (a reference is taken)
 *
 * Makes a definition known by its id, so that
 * lrg_building_destruction_load() can create its buildings. Definitions
 * of buildings that are placed are added by themselves.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_add_def (LrgBuildingDestruction *self,
                                       LrgBuildingDef         *definition);

/**
 * lrg_building_destruction_lookup_def:
 * @self: an #LrgBuildingDestruction
 * @def_id: a building definition id
 *
 * Returns: (transfer none) (nullable): the known definition of that id
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBuildingDef * lrg_building_destruction_lookup_def (LrgBuildingDestruction *self,
                                                      const gchar            *def_id);

/* ---- grids ---- */

/**
 * lrg_building_destruction_add_grid:
 * @self: an #LrgBuildingDestruction
 * @grid: a build grid (a reference is taken)
 * @level: the level its buildings stand on
 * @error: (nullable): return location for an error
 *
 * Follows a grid: every building placed on it from now on becomes a
 * piece (#LrgBuildGrid::building-placed), and every building removed
 * from it leaves the structure (#LrgBuildGrid::building-removed).
 * Buildings already on the grid are not taken; add them with
 * lrg_building_destruction_add_instance().
 *
 * lrg_build_grid_clear() emits nothing: remove the grid's pieces with
 * lrg_building_destruction_remove_instance() before clearing it.
 *
 * Returns: %TRUE on success; %FALSE with
 *   %LRG_DESTRUCTION_ERROR_DUPLICATE when the level has a grid or the
 *   grid has a level
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_add_grid (LrgBuildingDestruction  *self,
                                            LrgBuildGrid            *grid,
                                            guint                    level,
                                            GError                 **error);

/**
 * lrg_building_destruction_get_grid:
 * @self: an #LrgBuildingDestruction
 * @level: a level
 *
 * Returns: (transfer none) (nullable): the level's grid
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBuildGrid * lrg_building_destruction_get_grid (LrgBuildingDestruction *self,
                                                  guint                   level);

/**
 * lrg_building_destruction_remove_grid:
 * @self: an #LrgBuildingDestruction
 * @level: a level
 *
 * Stops following the level's grid. Its pieces stay in the structure
 * (and on the grid) until they are removed.
 *
 * Returns: %TRUE when the level had a grid
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_remove_grid (LrgBuildingDestruction *self,
                                               guint                   level);

/* ---- placing and removing ---- */

/**
 * lrg_building_destruction_add_instance:
 * @self: an #LrgBuildingDestruction
 * @instance: a building (a reference is taken)
 * @level: the level it stands on
 * @error: (nullable): return location for an error
 *
 * Queues a building to join the structure as a piece; what a followed
 * grid does for every building placed on it. The piece joins in a later
 * lrg_building_destruction_step(), in the order pieces were added. Its
 * grid position and rotation are read now. Its member name is
 * `L<level>:<x>,<y>:<definition id>`.
 *
 * Returns: %TRUE on success; %FALSE with
 *   %LRG_DESTRUCTION_ERROR_DUPLICATE when @instance is a piece already
 *   or a piece of the same definition stands on the same cell and level
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_add_instance (LrgBuildingDestruction  *self,
                                                LrgBuildingInstance     *instance,
                                                guint                    level,
                                                GError                 **error);

/**
 * lrg_building_destruction_remove_instance:
 * @self: an #LrgBuildingDestruction
 * @instance: a building
 *
 * Takes a piece out of the structure in place
 * (lrg_destructible_structure_remove_member()): what a followed grid
 * does for every building removed from it. What hung only from the
 * piece falls at the next step. A piece that had not joined yet leaves
 * the queue. The building stays on its grid; `piece-destroyed` is not
 * emitted.
 *
 * Returns: %TRUE when @instance was a piece
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_remove_instance (LrgBuildingDestruction *self,
                                                   LrgBuildingInstance    *instance);

/**
 * lrg_building_destruction_has_instance:
 * @self: an #LrgBuildingDestruction
 * @instance: a building
 *
 * Returns: %TRUE when @instance is a piece (joined or queued)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_has_instance (LrgBuildingDestruction *self,
                                                LrgBuildingInstance    *instance);

/**
 * lrg_building_destruction_is_joined:
 * @self: an #LrgBuildingDestruction
 * @instance: a building
 *
 * Returns: %TRUE when @instance is a member of the structure, %FALSE
 *   while it waits in the queue or when it is no piece
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_is_joined (LrgBuildingDestruction *self,
                                             LrgBuildingInstance    *instance);

/**
 * lrg_building_destruction_get_instance_level:
 * @self: an #LrgBuildingDestruction
 * @instance: a building
 * @level: (out) (optional): the level the piece stands on
 *
 * Returns: %TRUE when @instance is a piece
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_get_instance_level (LrgBuildingDestruction *self,
                                                      LrgBuildingInstance    *instance,
                                                      guint                  *level);

/**
 * lrg_building_destruction_get_member_name:
 * @self: an #LrgBuildingDestruction
 * @instance: a building
 *
 * Returns: (transfer none) (nullable): the piece's member name in the
 *   structure (also before it joined), %NULL when @instance is no piece
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_building_destruction_get_member_name (LrgBuildingDestruction *self,
                                                        LrgBuildingInstance    *instance);

/**
 * lrg_building_destruction_lookup_instance:
 * @self: an #LrgBuildingDestruction
 * @member_name: a member name (as
 *   lrg_destructible_structure_get_chunk_member() gives for a hit chunk)
 *
 * Returns: (transfer none) (nullable): the building that is that member
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgBuildingInstance * lrg_building_destruction_lookup_instance (LrgBuildingDestruction *self,
                                                                const gchar            *member_name);

/**
 * lrg_building_destruction_get_piece_count:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: the pieces, joined and queued
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint lrg_building_destruction_get_piece_count (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_get_pending_count:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: the pieces that wait in the queue
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint lrg_building_destruction_get_pending_count (LrgBuildingDestruction *self);

/* ---- the fixed step ---- */

/**
 * lrg_building_destruction_set_max_joins_per_step:
 * @self: an #LrgBuildingDestruction
 * @max_joins: the pieces that may join in one
 *   lrg_building_destruction_step() (0: no limit; default 4)
 *
 * Joining costs a contact search against the whole structure; the
 * limit spreads a burst of placements over several fixed steps.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_set_max_joins_per_step (LrgBuildingDestruction *self,
                                                      guint                   max_joins);

/**
 * lrg_building_destruction_get_max_joins_per_step:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: the join limit of one step (0: none)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint lrg_building_destruction_get_max_joins_per_step (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_set_collapse_threshold:
 * @self: an #LrgBuildingDestruction
 * @threshold: the integrity (0 .. 1) at or below which a piece counts
 *   as destroyed (default 0: when none of its chunks stands)
 *
 * With a threshold above 0 the chunks of a destroyed piece that still
 * stood vanish without debris.
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_set_collapse_threshold (LrgBuildingDestruction *self,
                                                      gdouble                 threshold);

/**
 * lrg_building_destruction_get_collapse_threshold:
 * @self: an #LrgBuildingDestruction
 *
 * Returns: the integrity at or below which a piece is destroyed
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_building_destruction_get_collapse_threshold (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_step:
 * @self: an #LrgBuildingDestruction
 *
 * Call once per fixed step, after lrg_destruction_world_step(). First
 * the structure reports its members
 * (lrg_destructible_structure_update(): this is where
 * #LrgDestructibleStructure::member-state-changed is emitted for the
 * bridge's structure), and every joined piece none of whose chunks
 * stands, or whose integrity fell to the collapse threshold, is
 * destroyed, in the order the pieces were placed: its member leaves the
 * structure (chunks that are falling stay debris), its building is
 * removed from its grid (the cells are free again) and
 * #LrgBuildingDestruction::piece-destroyed is emitted. Then up to
 * max-joins-per-step queued pieces join the structure, in the order
 * they were placed, each emitting #LrgBuildingDestruction::piece-joined.
 * Last, the placement systems bound with
 * lrg_building_destruction_bind_placement() work validity out again
 * when pieces were placed, removed or destroyed since the last step.
 *
 * The step reads no chunk of a piece nothing happened to: a step in
 * which nothing changed costs one comparison per member (plus one
 * lookup per piece while the collapse threshold is above 0).
 *
 * Returns: the pieces that joined in this step
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint lrg_building_destruction_step (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_flush:
 * @self: an #LrgBuildingDestruction
 *
 * Joins every queued piece now, in order, without the per-step limit
 * (after building a base from code or a file).
 *
 * Returns: the pieces that joined
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint lrg_building_destruction_flush (LrgBuildingDestruction *self);

/* ---- damage, repair, support ---- */

/**
 * lrg_building_destruction_get_integrity:
 * @self: an #LrgBuildingDestruction
 * @instance: a building
 *
 * How whole a piece is: the health of its chunks that still stand
 * (attached to the structure) over the health of all its chunks when
 * whole. A chunk's health is its material's toughness times its volume,
 * so this is the standing, undamaged share of the piece by volume: 1
 * for an untouched piece, lower as chunks are worn down, break off or
 * fall, 0 when none stands. It says nothing about the piece's bonds: a
 * whole piece whose support is failing still reports 1 until it falls.
 * A queued piece reports 1. The figure is the structure's
 * (lrg_destructible_structure_get_member_integrity()): always current,
 * and kept per member, so asking for a piece nothing happened to reads
 * no chunk.
 *
 * Returns: the integrity in 0 .. 1 (0 when @instance is no piece)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_building_destruction_get_integrity (LrgBuildingDestruction *self,
                                                LrgBuildingInstance    *instance);

/**
 * lrg_building_destruction_repair:
 * @self: an #LrgBuildingDestruction
 * @instance: a building that is a piece
 * @error: (nullable): return location for an error
 *
 * Repairs a piece in place
 * (lrg_destructible_structure_restore_member()): its chunks stand
 * again, whole; its debris (falling chunks and shards) is removed; it
 * is bonded to every standing chunk it touches now. The piece keeps its
 * member, its part of the mesh and its chunk indices: nothing joins or
 * leaves, the part count does not grow however often a base is
 * repaired, and the saved piece list does not change. A repair is
 * damage state of the structure's mesh, like the damage it undoes: a
 * mesh state saved before it loads after it. Deterministic: peers
 * repair at the same tick. Emits
 * #LrgBuildingDestruction::piece-repaired (not
 * #LrgBuildingDestruction::piece-joined, which 0.17.0 emitted when a
 * repair made a new part). A queued piece is whole and stays queued.
 *
 * Returns: %TRUE on success; %FALSE with
 *   %LRG_DESTRUCTION_ERROR_NOT_FOUND when @instance is no piece (a
 *   destroyed piece is none: place it again)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_repair (LrgBuildingDestruction  *self,
                                          LrgBuildingInstance     *instance,
                                          GError                 **error);

/**
 * lrg_building_destruction_can_place_supported:
 * @self: an #LrgBuildingDestruction
 * @definition: a building definition
 * @x: grid X
 * @y: grid Y
 * @rotation: the rotation
 * @level: the level
 *
 * A placement rule: whether a new piece would rest on something. %TRUE
 * when its box stands on the ground, when its piece is anchored, or
 * when a face of its box lies on a face of a piece that is placed
 * (joined or queued); %FALSE when it would float or when its box
 * overlaps a placed piece. The test uses the pieces' boxes, not their
 * chunks: a neighbour that is half shot away still counts.
 *
 * lrg_building_destruction_bind_placement() makes an
 * #LrgPlacementSystem ask this for its ghost.
 *
 * Returns: %TRUE when the piece would be supported
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_can_place_supported (LrgBuildingDestruction *self,
                                                       LrgBuildingDef         *definition,
                                                       gint                    x,
                                                       gint                    y,
                                                       LrgRotation             rotation,
                                                       guint                   level);

/**
 * lrg_building_destruction_bind_placement:
 * @self: an #LrgBuildingDestruction
 * @system: the placement system of one level's grid
 * @level: the level @system places on
 *
 * Plugs the support rule into a placement system: installs
 * lrg_building_destruction_can_place_supported() for @level as the
 * system's position check (lrg_placement_system_set_placement_check(),
 * replacing a check the system had). From then on the system is valid
 * only where the grid takes the building, the player can pay and the
 * piece would rest on something, so the ghost is invalid where a piece
 * would float and lrg_placement_system_confirm() refuses there.
 *
 * Validity follows the cursor at once and the base at the next
 * lrg_building_destruction_step() (or lrg_building_destruction_flush()):
 * a ghost standing still over a spot that gained or lost its support
 * changes there. The bridge does not keep the system alive, nor the
 * system the bridge: a system that outlives the bridge accepts every
 * position again. Binding a bound system again changes its level.
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
void lrg_building_destruction_bind_placement (LrgBuildingDestruction *self,
                                              LrgPlacementSystem     *system,
                                              guint                   level);

/**
 * lrg_building_destruction_unbind_placement:
 * @self: an #LrgBuildingDestruction
 * @system: a placement system
 *
 * Takes the support rule out of a bound placement system (its position
 * check is cleared).
 *
 * Returns: %TRUE when @system was bound to this bridge
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_unbind_placement (LrgBuildingDestruction *self,
                                                    LrgPlacementSystem     *system);

/* ---- state ---- */

/**
 * lrg_building_destruction_save:
 * @self: an #LrgBuildingDestruction
 *
 * The piece list: every member the structure ever took, in order, with
 * its level, cell, rotation and definition id, every member that left
 * (demolished or destroyed; in lists written by 0.17.0 also repaired,
 * which was a leave and a join then and still loads as that), then the
 * queued pieces. A repair is not in the list (it is damage state of the
 * mesh), so the format is unchanged. No pointers, little-endian. Loading it into a fresh bridge rebuilds the
 * structure with the same part and chunk indices; the damage is the
 * structure mesh's own #LrgSimStateful state, saved and loaded by the
 * game.
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_building_destruction_save (LrgBuildingDestruction *self);

/**
 * lrg_building_destruction_load:
 * @self: a fresh #LrgBuildingDestruction: configured (origin, cell
 *   size, level bases, pieces, definitions, grids) as the one that
 *   saved, without pieces
 * @bytes: bytes from lrg_building_destruction_save()
 * @error: (nullable): return location for an error
 *
 * Rebuilds a saved base: creates the buildings, places them on their
 * levels' grids and replays every join and leave in the saved order,
 * at once (no join limit). All or nothing: the bytes are checked
 * completely (format, known definitions and levels, free cells, no
 * piece twice) before anything changes, and a grid that refuses a
 * building undoes the placements made.
 *
 * Returns: %TRUE on success; %FALSE with
 *   %LRG_DESTRUCTION_ERROR_INVALID_ARGUMENT (the bridge has or had
 *   pieces), %LRG_DESTRUCTION_ERROR_CORRUPT (malformed bytes),
 *   %LRG_DESTRUCTION_ERROR_VERSION, %LRG_DESTRUCTION_ERROR_NOT_FOUND (an
 *   unknown definition, a level without a grid),
 *   %LRG_DESTRUCTION_ERROR_DUPLICATE (the world has a destructible of
 *   the structure's id) or %LRG_DESTRUCTION_ERROR_FAILED (a cell that
 *   is not free or not buildable)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_building_destruction_load (LrgBuildingDestruction  *self,
                                        GBytes                  *bytes,
                                        GError                 **error);

G_END_DECLS
