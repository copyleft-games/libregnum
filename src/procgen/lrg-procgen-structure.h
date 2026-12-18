/* lrg-procgen-structure.h - Destructible structures from procgen grids
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Turns an LrgProcgenGrid into a standing LrgDestructibleMesh: wall cells
 * become wall boxes merged greedily into runs and rectangles, open cells
 * get floor slabs, a roof slab covers the lot, every box is fractured with
 * its material's pattern and the boxes bond where their faces touch. A
 * seeded generator builds multi-storey buildings (outer walls with window
 * and door openings, BSP partitions, slabs, pillars) through the same
 * path. Each part remembers the grid cells it was made from, so a game
 * can open its grid (and its navigation) where a wall came down.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-enums.h"
#include "lrg-procgen-grid.h"
#include "lrg-procgen-tile-rules.h"
#include "../tilemap/lrg-tileset.h"
#include "../destruction/lrg-destruction-material.h"
#include "../destruction/lrg-destructible-mesh.h"
#include "../destruction/lrg-destructible-tilemap.h"

G_BEGIN_DECLS

/**
 * LRG_PROCGEN_STRUCTURE_MAX_RULES:
 *
 * Most cell rules one #LrgProcgenStructureOptions holds.
 *
 * Since: 0.17
 */
#define LRG_PROCGEN_STRUCTURE_MAX_RULES (32)

/**
 * LRG_PROCGEN_STRUCTURE_NAME_LEN:
 *
 * Bytes of a material name in the option structs (the terminating zero
 * included).
 *
 * Since: 0.17
 */
#define LRG_PROCGEN_STRUCTURE_NAME_LEN (32)

/**
 * LRG_PROCGEN_STRUCTURE_MAX_STOREYS:
 *
 * Most storeys lrg_procgen_building_generate() builds.
 *
 * Since: 0.17
 */
#define LRG_PROCGEN_STRUCTURE_MAX_STOREYS (16)

/**
 * LRG_PROCGEN_BUILDING_CELL_WINDOW:
 *
 * Cell tag of a window in the storey grids of
 * lrg_procgen_building_generate(): wall below the sill and above the
 * lintel, open between.
 *
 * Since: 0.17
 */
#define LRG_PROCGEN_BUILDING_CELL_WINDOW    (LRG_PROCGEN_CELL_CUSTOM + 0)

/**
 * LRG_PROCGEN_BUILDING_CELL_DOORWAY:
 *
 * Cell tag of a doorway in a building's storey grid: open up to the
 * lintel, wall above. Walkable.
 *
 * Since: 0.17
 */
#define LRG_PROCGEN_BUILDING_CELL_DOORWAY   (LRG_PROCGEN_CELL_CUSTOM + 1)

/**
 * LRG_PROCGEN_BUILDING_CELL_PILLAR:
 *
 * Cell tag of a pillar in a building's storey grid.
 *
 * Since: 0.17
 */
#define LRG_PROCGEN_BUILDING_CELL_PILLAR    (LRG_PROCGEN_CELL_CUSTOM + 2)

/**
 * LRG_PROCGEN_BUILDING_CELL_PARTITION:
 *
 * Cell tag of an interior partition wall in a building's storey grid.
 *
 * Since: 0.17
 */
#define LRG_PROCGEN_BUILDING_CELL_PARTITION (LRG_PROCGEN_CELL_CUSTOM + 3)

/**
 * LrgProcgenStructureRole:
 * @LRG_PROCGEN_STRUCTURE_ROLE_NONE: nothing is built on the cell (and no
 *   floor or roof either)
 * @LRG_PROCGEN_STRUCTURE_ROLE_WALL: a wall over the full wall height
 * @LRG_PROCGEN_STRUCTURE_ROLE_OPENING: wall from the ground up to the
 *   sill and from the lintel up to the wall height, open between (a
 *   window; a doorway when the sill is 0)
 * @LRG_PROCGEN_STRUCTURE_ROLE_OPEN: open space: a floor slab when floors
 *   are on, the roof above when roofs are on
 *
 * What lrg_procgen_structure_build() makes of the cells of one tag.
 *
 * Since: 0.17
 */
typedef enum
{
	LRG_PROCGEN_STRUCTURE_ROLE_NONE,
	LRG_PROCGEN_STRUCTURE_ROLE_WALL,
	LRG_PROCGEN_STRUCTURE_ROLE_OPENING,
	LRG_PROCGEN_STRUCTURE_ROLE_OPEN
} LrgProcgenStructureRole;

/**
 * LrgProcgenStructurePartKind:
 * @LRG_PROCGEN_STRUCTURE_PART_WALL: a full-height wall box
 * @LRG_PROCGEN_STRUCTURE_PART_SILL: the wall below an opening
 * @LRG_PROCGEN_STRUCTURE_PART_LINTEL: the wall above an opening
 * @LRG_PROCGEN_STRUCTURE_PART_FLOOR: a floor slab under open cells
 * @LRG_PROCGEN_STRUCTURE_PART_ROOF: a slab over a storey (a roof, or the
 *   floor of the storey above)
 *
 * What a part of a generated structure is.
 *
 * Since: 0.17
 */
typedef enum
{
	LRG_PROCGEN_STRUCTURE_PART_WALL,
	LRG_PROCGEN_STRUCTURE_PART_SILL,
	LRG_PROCGEN_STRUCTURE_PART_LINTEL,
	LRG_PROCGEN_STRUCTURE_PART_FLOOR,
	LRG_PROCGEN_STRUCTURE_PART_ROOF
} LrgProcgenStructurePartKind;

/**
 * LrgProcgenStructureRule:
 * @tag: the cell tag the rule is for
 * @role: what is built on cells of @tag
 * @material: the material preset of the walls built (unused for
 *   %LRG_PROCGEN_STRUCTURE_ROLE_OPEN and
 *   %LRG_PROCGEN_STRUCTURE_ROLE_NONE)
 * @sill: for an opening, the height of the wall below it as a fraction
 *   of the wall height (0: none, a doorway)
 * @lintel: for an opening, the height the wall above it starts at as a
 *   fraction of the wall height (1: none)
 *
 * One row of the cell table of #LrgProcgenStructureOptions. Set rows
 * with lrg_procgen_structure_options_set_wall() and friends.
 *
 * Since: 0.17
 */
typedef struct
{
	guint8                  tag;
	LrgProcgenStructureRole role;
	gchar                   material[LRG_PROCGEN_STRUCTURE_NAME_LEN];
	gfloat                  sill;
	gfloat                  lintel;
} LrgProcgenStructureRule;

/**
 * LrgProcgenStructureOptions:
 * @cell_size: side of a grid cell in m (default 1)
 * @wall_height: height of the walls in m (default 3)
 * @origin: world position of the grid's corner (column 0, row 0) at
 *   ground level; columns run along +X, rows along +Z, walls rise along
 *   +Y (default 0, 0, 0)
 * @floor: whether open cells get a floor slab (default %FALSE)
 * @floor_thickness: floor slab thickness in m (default 0.2)
 * @floor_material: floor material preset (default "concrete")
 * @roof: whether a roof slab is built over the walls (default %FALSE)
 * @roof_rooms_only: with a roof, only over the grid's rooms and the ring
 *   of cells round each, when the grid has rooms (default %FALSE: over
 *   every cell that has a rule other than none)
 * @roof_thickness: roof slab thickness in m (default 0.25)
 * @roof_material: roof material preset (default "concrete")
 * @max_run: longest side of a merged wall box in cells (default 8)
 * @max_slab_run: longest side of a merged slab in cells (default 12)
 * @chunk_size: the edge of a fracture chunk to aim for in m; 0 uses each
 *   material's own chunk size (default 0.75)
 * @max_chunks: most chunks one part is fractured into (default 48)
 * @hierarchy_depth: child fracture levels of every part, 0..4 (default
 *   0; children make shards and cost build time)
 * @seed: seed of the parts' fractures (default 1)
 * @ground_anchor: whether chunks resting on the ground (the height of
 *   @origin) are anchored (default %TRUE)
 * @strength_scale: the destructible's strength scale (default 1)
 * @prepare: whether the result is prepared (standing) when returned;
 *   %FALSE leaves it open for anchor boxes or more parts of your own
 *   (default %TRUE)
 * @n_rules: rows used in @rules
 * @rules: the cell table: what is built for each tag. Tags without a
 *   row build nothing.
 *
 * Options of lrg_procgen_structure_build(): a plain boxed struct without
 * pointers. Fill it with lrg_procgen_structure_options_init(), then
 * change fields. The defaults map %LRG_PROCGEN_CELL_WALL to a concrete
 * wall, %LRG_PROCGEN_CELL_DOOR to a wooden one (a closed door that can
 * be broken down) and %LRG_PROCGEN_CELL_FLOOR and
 * %LRG_PROCGEN_CELL_CORRIDOR to open space.
 *
 * Since: 0.17
 */
typedef struct _LrgProcgenStructureOptions LrgProcgenStructureOptions;

struct _LrgProcgenStructureOptions
{
	gfloat                  cell_size;
	gfloat                  wall_height;
	gfloat                  origin[3];
	gboolean                floor;
	gfloat                  floor_thickness;
	gchar                   floor_material[LRG_PROCGEN_STRUCTURE_NAME_LEN];
	gboolean                roof;
	gboolean                roof_rooms_only;
	gfloat                  roof_thickness;
	gchar                   roof_material[LRG_PROCGEN_STRUCTURE_NAME_LEN];
	guint                   max_run;
	guint                   max_slab_run;
	gfloat                  chunk_size;
	guint                   max_chunks;
	guint                   hierarchy_depth;
	guint                   seed;
	gboolean                ground_anchor;
	gdouble                 strength_scale;
	gboolean                prepare;
	guint                   n_rules;
	LrgProcgenStructureRule rules[LRG_PROCGEN_STRUCTURE_MAX_RULES];
};

#define LRG_TYPE_PROCGEN_STRUCTURE_OPTIONS (lrg_procgen_structure_options_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_procgen_structure_options_get_type (void) G_GNUC_CONST;

/**
 * lrg_procgen_structure_options_new:
 *
 * Returns: (transfer full): new options with the defaults of
 *   lrg_procgen_structure_options_init(); free with
 *   lrg_procgen_structure_options_free()
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgProcgenStructureOptions * lrg_procgen_structure_options_new (void);

/**
 * lrg_procgen_structure_options_init:
 * @self: (out caller-allocates): options to reset
 *
 * Fills @self with the defaults (see #LrgProcgenStructureOptions).
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_procgen_structure_options_init (LrgProcgenStructureOptions *self);

/**
 * lrg_procgen_structure_options_copy:
 * @self: options
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgProcgenStructureOptions * lrg_procgen_structure_options_copy (const LrgProcgenStructureOptions *self);

/**
 * lrg_procgen_structure_options_free:
 * @self: (nullable): options
 *
 * Frees options made by lrg_procgen_structure_options_new() or
 * lrg_procgen_structure_options_copy().
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_procgen_structure_options_free (LrgProcgenStructureOptions *self);

/**
 * lrg_procgen_structure_options_set_wall:
 * @self: options
 * @tag: a cell tag
 * @material: a material preset name
 *   (lrg_destruction_material_list_presets())
 *
 * Cells of @tag become full-height walls of @material. Replaces the
 * tag's rule.
 *
 * Returns: %FALSE when the table is full or @material is empty or too
 *   long
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procgen_structure_options_set_wall (LrgProcgenStructureOptions *self,
                                                 guint8                      tag,
                                                 const gchar                *material);

/**
 * lrg_procgen_structure_options_set_opening:
 * @self: options
 * @tag: a cell tag
 * @material: a material preset name
 * @sill: height of the wall below the opening, a fraction of the wall
 *   height in [0, 1) (0: no wall below, a doorway)
 * @lintel: height the wall above the opening starts at, a fraction in
 *   (@sill, 1] (1: no wall above)
 *
 * Cells of @tag become an opening in a wall of @material: a window, or a
 * doorway with @sill 0. Replaces the tag's rule.
 *
 * Returns: %FALSE when the table is full, @material is empty or too
 *   long or the fractions are out of range
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procgen_structure_options_set_opening (LrgProcgenStructureOptions *self,
                                                    guint8                      tag,
                                                    const gchar                *material,
                                                    gfloat                      sill,
                                                    gfloat                      lintel);

/**
 * lrg_procgen_structure_options_set_open:
 * @self: options
 * @tag: a cell tag
 *
 * Cells of @tag are open space (floor below, roof above when those are
 * on). Replaces the tag's rule.
 *
 * Returns: %FALSE when the table is full
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procgen_structure_options_set_open (LrgProcgenStructureOptions *self,
                                                 guint8                      tag);

/**
 * lrg_procgen_structure_options_clear_tag:
 * @self: options
 * @tag: a cell tag
 *
 * Removes the tag's rule: nothing is built on its cells.
 *
 * Returns: %TRUE when the tag had a rule
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procgen_structure_options_clear_tag (LrgProcgenStructureOptions *self,
                                                  guint8                      tag);

/**
 * lrg_procgen_structure_options_get_rule:
 * @self: options
 * @tag: a cell tag
 *
 * Returns: (transfer none) (nullable): the tag's rule, %NULL when it has
 *   none
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
const LrgProcgenStructureRule * lrg_procgen_structure_options_get_rule (const LrgProcgenStructureOptions *self,
                                                                       guint8                            tag);

/**
 * lrg_procgen_structure_options_validate:
 * @self: options
 * @error: (nullable): return location for an error
 *
 * Checks every field: finite positive sizes, thicknesses below the wall
 * height, run lengths of at least 1, a chunk budget of 1 to
 * %LRG_FRACTURE_MAX_CHUNKS, a hierarchy depth of at most 4, a positive
 * strength scale, known material presets, fractions in range and no tag
 * listed twice.
 *
 * Returns: %TRUE when valid, %FALSE with
 *   %LRG_PROCGEN_ERROR_INVALID_CONFIG naming the field
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procgen_structure_options_validate (const LrgProcgenStructureOptions  *self,
                                                 GError                           **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgProcgenStructureOptions, lrg_procgen_structure_options_free)

/**
 * LrgProcgenBuildingOptions:
 * @width: footprint columns, outer walls included (default 16)
 * @depth: footprint rows, outer walls included (default 12)
 * @storeys: number of storeys, 1..%LRG_PROCGEN_STRUCTURE_MAX_STOREYS
 *   (default 2)
 * @cell_size: side of a cell in m: the wall thickness (default 0.5)
 * @storey_height: clear height of a storey in m (default 3)
 * @slab_thickness: thickness of the slab over each storey in m (default
 *   0.25)
 * @origin: world position of the footprint's corner at ground level
 *   (default 0, 0, 0)
 * @window_chance: chance in [0, 1] that a window slot of an outer wall
 *   gets a window (default 0.6)
 * @window_width: window width in cells (default 2)
 * @window_sill: sill height as a fraction of the storey height (default
 *   0.3)
 * @window_lintel: lintel height as a fraction of the storey height
 *   (default 0.8)
 * @doors: outside doors of the ground storey (default 1)
 * @door_width: width of doorways in cells (default 2)
 * @door_lintel: doorway height as a fraction of the storey height
 *   (default 0.75)
 * @min_room: smallest room side the partition split leaves, in cells
 *   (default 4)
 * @max_span: rooms wider than this many cells get pillars (default 10)
 * @roof: whether the top storey gets a slab (default %TRUE)
 * @wall_material: outer wall material preset (default "brick")
 * @partition_material: partition wall material preset (default
 *   "plaster")
 * @slab_material: slab material preset (default "concrete")
 * @pillar_material: pillar material preset (default "concrete")
 * @chunk_size: fracture chunk edge to aim for in m (default 0.75)
 * @max_chunks: most chunks per part (default 48)
 * @hierarchy_depth: child fracture levels, 0..4 (default 0)
 * @ground_anchor: whether the ground storey is anchored to the ground
 *   (default %TRUE)
 * @strength_scale: the destructible's strength scale (default 1)
 * @prepare: whether the result is prepared when returned (default %TRUE)
 *
 * Options of lrg_procgen_building_generate(): a plain boxed struct
 * without pointers. Fill it with lrg_procgen_building_options_init().
 *
 * Since: 0.17
 */
typedef struct _LrgProcgenBuildingOptions LrgProcgenBuildingOptions;

struct _LrgProcgenBuildingOptions
{
	guint    width;
	guint    depth;
	guint    storeys;
	gfloat   cell_size;
	gfloat   storey_height;
	gfloat   slab_thickness;
	gfloat   origin[3];
	gfloat   window_chance;
	guint    window_width;
	gfloat   window_sill;
	gfloat   window_lintel;
	guint    doors;
	guint    door_width;
	gfloat   door_lintel;
	guint    min_room;
	guint    max_span;
	gboolean roof;
	gchar    wall_material[LRG_PROCGEN_STRUCTURE_NAME_LEN];
	gchar    partition_material[LRG_PROCGEN_STRUCTURE_NAME_LEN];
	gchar    slab_material[LRG_PROCGEN_STRUCTURE_NAME_LEN];
	gchar    pillar_material[LRG_PROCGEN_STRUCTURE_NAME_LEN];
	gfloat   chunk_size;
	guint    max_chunks;
	guint    hierarchy_depth;
	gboolean ground_anchor;
	gdouble  strength_scale;
	gboolean prepare;
};

#define LRG_TYPE_PROCGEN_BUILDING_OPTIONS (lrg_procgen_building_options_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_procgen_building_options_get_type (void) G_GNUC_CONST;

/**
 * lrg_procgen_building_options_new:
 *
 * Returns: (transfer full): new options with the defaults; free with
 *   lrg_procgen_building_options_free()
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgProcgenBuildingOptions * lrg_procgen_building_options_new (void);

/**
 * lrg_procgen_building_options_init:
 * @self: (out caller-allocates): options to reset
 *
 * Fills @self with the defaults (see #LrgProcgenBuildingOptions).
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_procgen_building_options_init (LrgProcgenBuildingOptions *self);

/**
 * lrg_procgen_building_options_copy:
 * @self: options
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgProcgenBuildingOptions * lrg_procgen_building_options_copy (const LrgProcgenBuildingOptions *self);

/**
 * lrg_procgen_building_options_free:
 * @self: (nullable): options
 *
 * Frees options made by lrg_procgen_building_options_new() or
 * lrg_procgen_building_options_copy().
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
void lrg_procgen_building_options_free (LrgProcgenBuildingOptions *self);

/**
 * lrg_procgen_building_options_validate:
 * @self: options
 * @error: (nullable): return location for an error
 *
 * Checks every field: a footprint of at least 5 x 5 and at most 256 x
 * 256 cells, 1 to %LRG_PROCGEN_STRUCTURE_MAX_STOREYS storeys, finite
 * positive sizes, a slab thinner than a storey, fractions in range (sill
 * below lintel), widths that fit the footprint, known material presets.
 *
 * Returns: %TRUE when valid, %FALSE with
 *   %LRG_PROCGEN_ERROR_INVALID_CONFIG naming the field (or
 *   %LRG_PROCGEN_ERROR_TOO_SMALL for the footprint)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procgen_building_options_validate (const LrgProcgenBuildingOptions  *self,
                                                GError                          **error);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgProcgenBuildingOptions, lrg_procgen_building_options_free)

/**
 * LrgProcgenStructurePart:
 * @kind: what the part is
 * @storey: the storey it belongs to (0 for
 *   lrg_procgen_structure_build())
 * @tag: the cell tag it was built from (for slabs: the tag of the first
 *   cell)
 * @x: left column of its cells
 * @y: top row of its cells
 * @width: columns it covers
 * @height: rows it covers
 * @min: world minimum corner of its box in m
 * @max: world maximum corner of its box in m
 *
 * Where a part of a generated structure came from: a rectangle of grid
 * cells of one storey. A plain struct filled by
 * lrg_procgen_structure_get_part_cells().
 *
 * Since: 0.17
 */
typedef struct
{
	LrgProcgenStructurePartKind kind;
	guint                       storey;
	guint8                      tag;
	gint                        x;
	gint                        y;
	gint                        width;
	gint                        height;
	gfloat                      min[3];
	gfloat                      max[3];
} LrgProcgenStructurePart;

/**
 * lrg_procgen_structure_build:
 * @grid: the grid
 * @id: the destructible's id, unique within the #LrgDestructionWorld
 * @options: (nullable): options (%NULL: the defaults)
 * @error: (nullable): return location for an error
 *
 * Builds a destructible structure from @grid. Each part is an
 * axis-aligned box, fractured with its material's pattern; the parts are
 * made in this order, which decides the part indices:
 *
 * 1. walls: the cells are visited row by row (row 0 first), left to
 *    right. An unclaimed cell with a wall or opening rule starts a box:
 *    it grows to the right over unclaimed cells of the same tag (at most
 *    @max_run cells), then downwards row by row while the whole row
 *    below is unclaimed cells of that tag (at most @max_run rows). A
 *    wall rule gives one part; an opening gives its sill (if any), then
 *    its lintel (if any);
 * 2. floors (when on): the same greedy pass over the open cells and the
 *    doorways (openings with no sill), with @max_slab_run;
 * 3. the roof (when on): the same pass over the covered cells.
 *
 * Walls stand on the ground between the floor slabs (not on them), the
 * roof lies on the wall tops, and no two boxes overlap, so every pair of
 * boxes that touch share a face and bond. The same grid and options give
 * the same structure (lrg_procgen_structure_hash()) on every run.
 *
 * The result is prepared (unless @options says otherwise): add it to a
 * destruction world with lrg_destruction_world_add().
 *
 * Returns: (transfer full) (nullable): the structure, or %NULL with
 *   %LRG_PROCGEN_ERROR_INVALID_CONFIG (invalid options or id) or
 *   %LRG_PROCGEN_ERROR_FAILED (no cell builds anything, a part could not
 *   be fractured)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleMesh * lrg_procgen_structure_build (LrgProcgenGrid                    *grid,
                                                   const gchar                       *id,
                                                   const LrgProcgenStructureOptions  *options,
                                                   GError                           **error);

/**
 * lrg_procgen_building_generate_grid:
 * @seed: the building's seed
 * @options: (nullable): options (%NULL: the defaults)
 * @storey: the storey, below @options' storey count
 * @error: (nullable): return location for an error
 *
 * The floor plan lrg_procgen_building_generate() builds storey @storey
 * from: %LRG_PROCGEN_CELL_WALL outer walls,
 * %LRG_PROCGEN_BUILDING_CELL_WINDOW, %LRG_PROCGEN_BUILDING_CELL_DOORWAY,
 * %LRG_PROCGEN_BUILDING_CELL_PARTITION and
 * %LRG_PROCGEN_BUILDING_CELL_PILLAR cells, %LRG_PROCGEN_CELL_FLOOR
 * inside, with the rooms of the partition split recorded. Doorways are
 * walkable. Every room can be reached from every other one.
 *
 * Returns: (transfer full) (nullable): the grid, or %NULL with the
 *   errors of lrg_procgen_building_options_validate() (or
 *   %LRG_PROCGEN_ERROR_INVALID_CONFIG for a @storey out of range)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgProcgenGrid * lrg_procgen_building_generate_grid (guint64                           seed,
                                                     const LrgProcgenBuildingOptions  *options,
                                                     guint                             storey,
                                                     GError                          **error);

/**
 * lrg_procgen_building_generate:
 * @id: the destructible's id, unique within the #LrgDestructionWorld
 * @seed: the building's seed
 * @options: (nullable): options (%NULL: the defaults)
 * @error: (nullable): return location for an error
 *
 * Generates a multi-storey building as one destructible: per storey the
 * outer walls with window openings (and door openings on the ground
 * storey), partition walls from a binary split of the interior with a
 * doorway in each, pillars in rooms wider than the longest span, and a
 * slab over it (the floor of the next storey; the roof on the top one).
 * All randomness comes from an #LrgRandomStream seeded with @seed: the
 * same seed and options give the same building
 * (lrg_procgen_structure_hash()) on every run, another seed another
 * one. Parts are numbered storey by storey from the ground, in the
 * order of lrg_procgen_structure_build().
 *
 * Returns: (transfer full) (nullable): the building, or %NULL with the
 *   errors of lrg_procgen_building_options_validate() or
 *   %LRG_PROCGEN_ERROR_FAILED
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleMesh * lrg_procgen_building_generate (const gchar                      *id,
                                                     guint64                           seed,
                                                     const LrgProcgenBuildingOptions  *options,
                                                     GError                          **error);

/**
 * lrg_procgen_structure_get_storey_count:
 * @mesh: a destructible
 *
 * Returns: the storeys of a structure made by
 *   lrg_procgen_structure_build() (1) or
 *   lrg_procgen_building_generate(); 0 for any other destructible
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint lrg_procgen_structure_get_storey_count (LrgDestructibleMesh *mesh);

/**
 * lrg_procgen_structure_get_grid:
 * @mesh: a generated structure
 * @storey: a storey
 *
 * The grid storey @storey was built from: a copy taken when it was
 * built, which lrg_procgen_structure_write_back() can keep current.
 *
 * Returns: (transfer none) (nullable): the grid, %NULL for an unknown
 *   storey or a destructible that was not generated
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgProcgenGrid * lrg_procgen_structure_get_grid (LrgDestructibleMesh *mesh,
                                                 guint                storey);

/**
 * lrg_procgen_structure_get_cell_size:
 * @mesh: a generated structure
 * @origin: (out caller-allocates) (array fixed-size=3) (optional): the
 *   world position of the grid's corner at ground level
 *
 * Returns: the side of a grid cell in m (0 for a destructible that was
 *   not generated)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_procgen_structure_get_cell_size (LrgDestructibleMesh *mesh,
                                            gfloat              *origin);

/**
 * lrg_procgen_structure_get_part_cells:
 * @mesh: a generated structure
 * @part: a part index of @mesh
 * @out: (out caller-allocates): the part's kind, storey, tag, cell
 *   rectangle and world box
 *
 * Maps a part back to the grid cells it was built from, so a game can
 * update its grid and navigation when the part comes down.
 *
 * Returns: %FALSE for an unknown part (one you added yourself) or a
 *   destructible that was not generated
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_procgen_structure_get_part_cells (LrgDestructibleMesh     *mesh,
                                               guint                    part,
                                               LrgProcgenStructurePart *out);

/**
 * lrg_procgen_structure_write_back:
 * @mesh: a generated, prepared structure
 * @storey: a storey
 * @grid: the grid to update: the storey's own
 *   (lrg_procgen_structure_get_grid()) or one of the same size
 * @floor_tag: the tag written where a wall is gone (usually
 *   %LRG_PROCGEN_CELL_FLOOR)
 *
 * Writes what was destroyed back into @grid: every cell of a wall part
 * of @storey over which no chunk of the part still stands (attached)
 * and that still holds the part's tag becomes @floor_tag. Openings and
 * slabs are not written. Call it after damage (for instance from
 * #LrgDestructionWorld::damaged or once a second), then rebuild the
 * navigation grid when it returns more than 0.
 *
 * Returns: the number of cells changed
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint lrg_procgen_structure_write_back (LrgDestructibleMesh *mesh,
                                        guint                storey,
                                        LrgProcgenGrid      *grid,
                                        guint8               floor_tag);

/**
 * lrg_procgen_structure_hash:
 * @mesh: a generated structure
 *
 * A 64-bit FNV-1a hash of what was generated: every part's kind,
 * storey, tag, cells, box and material and every chunk's volume and
 * centre of mass. Damage does not change it. Equal on every run for
 * equal inputs.
 *
 * Returns: the hash (0 for a destructible that was not generated)
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_procgen_structure_hash (LrgDestructibleMesh *mesh);

/**
 * lrg_procgen_structure_build_tilemap:
 * @grid: the grid, seen from the side (row 0 at the top; the bottom row
 *   holds the rest up)
 * @id: the destructible's id, unique within the #LrgDestructionWorld
 * @rules: the tile rules that turn cell tags into tile ids
 * @tileset: the tileset (lrg_tileset_new_empty() works headless)
 * @material: (nullable): the tiles' default material (%NULL: stone)
 * @units_per_meter: map units per metre (> 0; 32 for 32-pixel tiles
 *   that are a metre)
 * @error: (nullable): return location for an error
 *
 * The 2D counterpart: builds the tilemap of @grid
 * (lrg_procgen_tile_rules_build_tilemap()) and makes its layer 0 a
 * destructible tilemap. Get the map with
 * lrg_destructible_tilemap_get_tilemap().
 *
 * Returns: (transfer full) (nullable): the destructible tilemap, or
 *   %NULL with %LRG_PROCGEN_ERROR_INVALID_CONFIG (an empty id, a
 *   non-positive scale) or %LRG_PROCGEN_ERROR_FAILED
 *
 * Since: 0.17
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleTilemap * lrg_procgen_structure_build_tilemap (LrgProcgenGrid          *grid,
                                                              const gchar             *id,
                                                              LrgProcgenTileRules     *rules,
                                                              LrgTileset              *tileset,
                                                              LrgDestructionMaterial  *material,
                                                              gdouble                  units_per_meter,
                                                              GError                 **error);

G_END_DECLS
