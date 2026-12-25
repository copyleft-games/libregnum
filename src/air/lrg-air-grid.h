/* lrg-air-grid.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGrid: a place as solid and open space, for everything that moves
 * through air: sound, pressure, gas, smoke, liquids.  Shapes go in (meshes,
 * boxes, voxel worlds, or a whole LrgWorld3D), and out come immutable
 * #LrgAirSnapshot<!-- -->s that any thread can read.  When a door turns or a
 * wall breaks only the space around it is worked out again.
 *
 * The contract that the systems build on is docs/modules/air/grid.org.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../voxel/lrg-voxel-world.h"
#include "../world3d/lrg-world3d.h"
#include "../debug/lrg-debug-draw.h"
#include "lrg-air-material.h"

G_BEGIN_DECLS

/**
 * LRG_AIR_N_LEVELS:
 *
 * Resolutions of a grid.  Level 0 is the finest; the cells of each next one
 * are twice as large.
 *
 * Since: 0.36
 */
#define LRG_AIR_N_LEVELS (3)

/**
 * LRG_AIR_BRICK:
 *
 * Cells of level 0 along an edge of a brick, the piece in which memory is
 * used and changes are counted.
 *
 * Since: 0.36
 */
#define LRG_AIR_BRICK (16)

/**
 * LRG_AIR_NO_SHAPE:
 *
 * The id of no shape.
 *
 * Since: 0.36
 */
#define LRG_AIR_NO_SHAPE (0)

/**
 * LrgAirSides:
 * @LRG_AIR_SIDE_NONE: closed all round, a box with hard walls
 * @LRG_AIR_SIDE_X_MIN: open at the smallest x
 * @LRG_AIR_SIDE_X_MAX: open at the largest x
 * @LRG_AIR_SIDE_Y_MIN: open at the bottom
 * @LRG_AIR_SIDE_Y_MAX: open at the top
 * @LRG_AIR_SIDE_Z_MIN: open at the smallest z
 * @LRG_AIR_SIDE_Z_MAX: open at the largest z
 * @LRG_AIR_SIDE_ALL: open all round
 *
 * Where the space goes on beyond the grid.
 *
 * Since: 0.36
 */
typedef enum /*< flags >*/
{
	LRG_AIR_SIDE_NONE  = 0,
	LRG_AIR_SIDE_X_MIN = 1 << 0,
	LRG_AIR_SIDE_X_MAX = 1 << 1,
	LRG_AIR_SIDE_Y_MIN = 1 << 2,
	LRG_AIR_SIDE_Y_MAX = 1 << 3,
	LRG_AIR_SIDE_Z_MIN = 1 << 4,
	LRG_AIR_SIDE_Z_MAX = 1 << 5,
	LRG_AIR_SIDE_ALL   = 63
} LrgAirSides;

LRG_AVAILABLE_IN_ALL
GType lrg_air_sides_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_SIDES (lrg_air_sides_get_type ())

/**
 * LrgAirDebug:
 * @LRG_AIR_DEBUG_WALLS: the surfaces, as short lines along their normals
 * @LRG_AIR_DEBUG_ROOMS: the boxes around the rooms
 * @LRG_AIR_DEBUG_OPENINGS: the openings between rooms and their normals
 *
 * What lrg_air_grid_debug_draw() shows.
 *
 * Since: 0.36
 */
typedef enum /*< flags >*/
{
	LRG_AIR_DEBUG_WALLS    = 1 << 0,
	LRG_AIR_DEBUG_ROOMS    = 1 << 1,
	LRG_AIR_DEBUG_OPENINGS = 1 << 2
} LrgAirDebug;

LRG_AVAILABLE_IN_ALL
GType lrg_air_debug_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_DEBUG (lrg_air_debug_get_type ())

/* ==========================================================================
 * What a snapshot tells
 * ========================================================================== */

typedef struct _LrgAirCell    LrgAirCell;
typedef struct _LrgAirRoom    LrgAirRoom;
typedef struct _LrgAirOpening LrgAirOpening;
typedef struct _LrgAirWall    LrgAirWall;
typedef struct _LrgAirHit     LrgAirHit;

/**
 * LrgAirCell:
 * @volume: the air that belongs to the cell, in cells: 0 is solid.  Air that
 *   a thin wall cuts off from the rest of its cell belongs to the neighbour
 *   on its side, so a cell beside a wall can hold more than 1
 * @face: (array fixed-size=3): the open area to the next cell along x, y and
 *   z, in cell faces
 * @wall_area: the surface in the cell, in cell faces
 * @material: the number of the material with the largest share of
 *   @wall_area, 0 without a surface
 * @material2: the number of the second one, or 0
 * @share: the share of @wall_area that is of @material
 * @room: the room it is in, 0 for none
 *
 * One cell.  Two sides of a wall are never joined: when there is a way of
 * open faces from one cell to another, there is one through the air.
 *
 * Since: 0.36
 */
struct _LrgAirCell
{
	gfloat volume;
	gfloat face[3];
	gfloat wall_area;
	guint  material;
	guint  material2;
	gfloat share;
	guint  room;
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_cell_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_CELL (lrg_air_cell_get_type ())

/**
 * lrg_air_cell_copy:
 * @cell: (nullable): an #LrgAirCell
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_cell_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirCell * lrg_air_cell_copy (const LrgAirCell *cell);

/**
 * lrg_air_cell_free:
 * @cell: (transfer full) (nullable): an #LrgAirCell
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_cell_free (LrgAirCell *cell);

/**
 * LrgAirRoom:
 * @id: its number, which it keeps through changes; never 0
 * @outside: whether it goes on beyond the grid
 * @volume: m3 (only what is inside the grid)
 * @surface: area of its walls in m2
 * @center: (array fixed-size=3): the middle of its air
 * @min: (array fixed-size=3): smallest corner of the box around it
 * @max: (array fixed-size=3): largest corner
 * @absorption: (array fixed-size=8): the equivalent absorption area of its
 *   walls in m2, an octave band each (Sabine's A, without openings)
 *
 * A room: air that is only joined to the rest through something narrower.
 *
 * Since: 0.36
 */
struct _LrgAirRoom
{
	guint    id;
	gboolean outside;
	gfloat   volume;
	gfloat   surface;
	gfloat   center[3];
	gfloat   min[3];
	gfloat   max[3];
	gfloat   absorption[LRG_AIR_N_BANDS];
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_room_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_ROOM (lrg_air_room_get_type ())

/**
 * lrg_air_room_copy:
 * @room: (nullable): an #LrgAirRoom
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_room_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirRoom * lrg_air_room_copy (const LrgAirRoom *room);

/**
 * lrg_air_room_free:
 * @room: (transfer full) (nullable): an #LrgAirRoom
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_room_free (LrgAirRoom *room);

/**
 * LrgAirOpening:
 * @room_a: the room with the smaller number
 * @room_b: the other one
 * @area: open area in m2, along @normal
 * @center: (array fixed-size=3): the middle of it
 * @normal: (array fixed-size=3): from @room_a to @room_b
 * @min: (array fixed-size=3): smallest corner of the box around it
 * @max: (array fixed-size=3): largest corner
 *
 * Where two rooms join: a door, a window, a hole.  Everything two rooms
 * share within half a metre is one opening.
 *
 * Since: 0.36
 */
struct _LrgAirOpening
{
	guint  room_a;
	guint  room_b;
	gfloat area;
	gfloat center[3];
	gfloat normal[3];
	gfloat min[3];
	gfloat max[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_opening_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_OPENING (lrg_air_opening_get_type ())

/**
 * lrg_air_opening_copy:
 * @opening: (nullable): an #LrgAirOpening
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_opening_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirOpening * lrg_air_opening_copy (const LrgAirOpening *opening);

/**
 * lrg_air_opening_free:
 * @opening: (transfer full) (nullable): an #LrgAirOpening
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_opening_free (LrgAirOpening *opening);

/**
 * LrgAirWall:
 * @room_a: a room it closes; the smaller number
 * @room_b: the room behind it, 0 when what is solid there is thicker than
 *   0.75 m, @room_a for a thing that stands inside the room
 * @material_a: the number of the material on the side of @room_a
 * @material_b: that on the other side, 0 for none
 * @area: m2, of one side
 * @leakage: the open area of its cracks and holes in m2, from
 *   lrg_air_material_get_leakage() of the tighter side
 * @thickness: metres, a mean
 * @center: (array fixed-size=3): the middle of it
 * @normal: (array fixed-size=3): from @room_a to @room_b, 0 when it goes all
 *   round
 * @min: (array fixed-size=3): smallest corner of the box around it
 * @max: (array fixed-size=3): largest corner
 *
 * What is closed between two rooms: all of it that has the same material on
 * each side is one.  A closed door in a wall is therefore a wall of its own.
 *
 * Since: 0.36
 */
struct _LrgAirWall
{
	guint  room_a;
	guint  room_b;
	guint  material_a;
	guint  material_b;
	gfloat area;
	gfloat leakage;
	gfloat thickness;
	gfloat center[3];
	gfloat normal[3];
	gfloat min[3];
	gfloat max[3];
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_wall_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_WALL (lrg_air_wall_get_type ())

/**
 * lrg_air_wall_copy:
 * @wall: (nullable): an #LrgAirWall
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_wall_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirWall * lrg_air_wall_copy (const LrgAirWall *wall);

/**
 * lrg_air_wall_free:
 * @wall: (transfer full) (nullable): an #LrgAirWall
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wall_free (LrgAirWall *wall);

/**
 * LrgAirHit:
 * @distance: metres along the ray
 * @position: (array fixed-size=3): the point on the surface
 * @normal: (array fixed-size=3): of the surface, against the ray
 * @material: the number of its material
 *
 * What a ray met.
 *
 * Since: 0.36
 */
struct _LrgAirHit
{
	gfloat distance;
	gfloat position[3];
	gfloat normal[3];
	guint  material;
};

LRG_AVAILABLE_IN_ALL
GType lrg_air_hit_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_HIT (lrg_air_hit_get_type ())

/**
 * lrg_air_hit_copy:
 * @hit: (nullable): an #LrgAirHit
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_air_hit_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirHit * lrg_air_hit_copy (const LrgAirHit *hit);

/**
 * lrg_air_hit_free:
 * @hit: (transfer full) (nullable): an #LrgAirHit
 *
 * Frees a copy.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_hit_free (LrgAirHit *hit);

/* ==========================================================================
 * LrgAirSnapshot
 * ========================================================================== */

/**
 * LrgAirSnapshot:
 *
 * The grid as it was at one moment.  It never changes and shares what did not
 * change with the snapshots before and after it; every call is safe from any
 * thread.
 *
 * Since: 0.36
 */
typedef struct _LrgAirSnapshot LrgAirSnapshot;

LRG_AVAILABLE_IN_ALL
GType lrg_air_snapshot_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_SNAPSHOT (lrg_air_snapshot_get_type ())

/**
 * lrg_air_snapshot_ref:
 * @self: an #LrgAirSnapshot
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSnapshot * lrg_air_snapshot_ref (LrgAirSnapshot *self);

/**
 * lrg_air_snapshot_unref:
 * @self: (transfer full): an #LrgAirSnapshot
 *
 * Gives a reference back.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_snapshot_unref (LrgAirSnapshot *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgAirSnapshot, lrg_air_snapshot_unref)

/**
 * lrg_air_snapshot_get_serial:
 * @self: an #LrgAirSnapshot
 *
 * Returns: the number of the change it was made after; it only goes up
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_air_snapshot_get_serial (LrgAirSnapshot *self);

/**
 * lrg_air_snapshot_get_changed_box:
 * @self: an #LrgAirSnapshot
 * @serial: the serial of the snapshot known so far
 * @out_min: (out caller-allocates) (array fixed-size=3): smallest corner of
 *   what changed since
 * @out_max: (out caller-allocates) (array fixed-size=3): largest corner
 *
 * What a system that worked with an older snapshot has to look at again.
 *
 * Returns: %FALSE when nothing changed (the box is empty)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_snapshot_get_changed_box (LrgAirSnapshot *self,
                                           guint64         serial,
                                           gfloat         *out_min,
                                           gfloat         *out_max);

/**
 * lrg_air_snapshot_get_origin:
 * @self: an #LrgAirSnapshot
 * @out: (out caller-allocates) (array fixed-size=3): the smallest corner of
 *   the grid in the world
 *
 * Where cell 0, 0, 0 begins, on every level.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_snapshot_get_origin (LrgAirSnapshot *self,
                                  gfloat         *out);

/**
 * lrg_air_snapshot_get_cell_size:
 * @self: an #LrgAirSnapshot
 * @level: 0 to %LRG_AIR_N_LEVELS - 1
 *
 * Returns: the edge of a cell in metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_air_snapshot_get_cell_size (LrgAirSnapshot *self,
                                       guint           level);

/**
 * lrg_air_snapshot_get_n_cells:
 * @self: an #LrgAirSnapshot
 * @level: 0 to %LRG_AIR_N_LEVELS - 1
 * @out: (out caller-allocates) (array fixed-size=3): cells along x, y and z
 *
 * How large a level is.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_snapshot_get_n_cells (LrgAirSnapshot *self,
                                   guint           level,
                                   guint          *out);

/**
 * lrg_air_snapshot_get_open_sides:
 * @self: an #LrgAirSnapshot
 *
 * Returns: where the space goes on beyond the grid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSides lrg_air_snapshot_get_open_sides (LrgAirSnapshot *self);

/**
 * lrg_air_snapshot_get_cell:
 * @self: an #LrgAirSnapshot
 * @level: 0 to %LRG_AIR_N_LEVELS - 1
 * @x: cell along x
 * @y: cell along y
 * @z: cell along z
 * @out: (out caller-allocates): the cell
 *
 * One cell of a level.
 *
 * Returns: %FALSE outside the grid (@out is solid)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_snapshot_get_cell (LrgAirSnapshot *self,
                                    guint           level,
                                    gint            x,
                                    gint            y,
                                    gint            z,
                                    LrgAirCell     *out);

/**
 * lrg_air_snapshot_get_room_at:
 * @self: an #LrgAirSnapshot
 * @point: (array fixed-size=3): a point in the world
 *
 * Returns: the number of the room @point is in, 0 in a wall or outside the
 *   grid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_snapshot_get_room_at (LrgAirSnapshot *self,
                                    const gfloat   *point);

/**
 * lrg_air_snapshot_get_n_rooms:
 * @self: an #LrgAirSnapshot
 *
 * Returns: how many rooms there are, those outside too
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_snapshot_get_n_rooms (LrgAirSnapshot *self);

/**
 * lrg_air_snapshot_get_room:
 * @self: an #LrgAirSnapshot
 * @index: 0 to lrg_air_snapshot_get_n_rooms() - 1
 *
 * Returns: (transfer none) (nullable): the room
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgAirRoom * lrg_air_snapshot_get_room (LrgAirSnapshot *self,
                                              guint           index);

/**
 * lrg_air_snapshot_find_room:
 * @self: an #LrgAirSnapshot
 * @id: the number of a room
 *
 * Returns: (transfer none) (nullable): the room, %NULL when there is none
 *   with that number (any more)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgAirRoom * lrg_air_snapshot_find_room (LrgAirSnapshot *self,
                                               guint           id);

/**
 * lrg_air_snapshot_get_n_openings:
 * @self: an #LrgAirSnapshot
 *
 * Returns: how many openings join rooms
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_snapshot_get_n_openings (LrgAirSnapshot *self);

/**
 * lrg_air_snapshot_get_opening:
 * @self: an #LrgAirSnapshot
 * @index: 0 to lrg_air_snapshot_get_n_openings() - 1
 *
 * Returns: (transfer none) (nullable): the opening
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgAirOpening * lrg_air_snapshot_get_opening (LrgAirSnapshot *self,
                                                    guint           index);

/**
 * lrg_air_snapshot_get_n_walls:
 * @self: an #LrgAirSnapshot
 *
 * Returns: how many walls close rooms
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_snapshot_get_n_walls (LrgAirSnapshot *self);

/**
 * lrg_air_snapshot_get_wall:
 * @self: an #LrgAirSnapshot
 * @index: 0 to lrg_air_snapshot_get_n_walls() - 1, in the order of the rooms
 *
 * Returns: (transfer none) (nullable): the wall
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgAirWall * lrg_air_snapshot_get_wall (LrgAirSnapshot *self,
                                              guint           index);

/**
 * lrg_air_snapshot_get_material:
 * @self: an #LrgAirSnapshot
 * @number: the number of a material from a cell or a hit
 *
 * Returns: (transfer none) (nullable): the material, %NULL for 0
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_air_snapshot_get_material (LrgAirSnapshot *self,
                                                guint           number);

/**
 * lrg_air_snapshot_trace:
 * @self: an #LrgAirSnapshot
 * @origin: (array fixed-size=3): where the ray begins, in open space
 * @direction: (array fixed-size=3): its direction, of any length but 0
 * @max_distance: how far it goes, in metres
 * @out_hit: (out caller-allocates) (optional): what it met
 *
 * Follows a ray through the finest level.  Walls thinner than a cell stop it
 * too, and where they are flat the point and the normal are those of the
 * surface, not of the cells.
 *
 * Returns: %TRUE when it met a surface
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_snapshot_trace (LrgAirSnapshot *self,
                                 const gfloat   *origin,
                                 const gfloat   *direction,
                                 gfloat          max_distance,
                                 LrgAirHit      *out_hit);

/**
 * lrg_air_snapshot_get_memory:
 * @self: an #LrgAirSnapshot
 *
 * Returns: the bytes its cells take, shared ones counted once
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_air_snapshot_get_memory (LrgAirSnapshot *self);

/* ==========================================================================
 * LrgAirGrid
 * ========================================================================== */

#define LRG_TYPE_AIR_GRID (lrg_air_grid_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirGrid, lrg_air_grid, LRG, AIR_GRID, GObject)

/**
 * lrg_air_grid_new:
 * @min: (array fixed-size=3): smallest corner in the world, in metres
 * @size: (array fixed-size=3): size in metres, rounded up to whole bricks
 *   (%LRG_AIR_BRICK cells)
 * @cell: the edge of the finest cell in metres: 0.125 for buildings, 0.25 for
 *   large levels
 *
 * Creates an empty grid, open on every side but the bottom.  It has at most
 * 262144 bricks, 1024 along an edge: 256 x 32 x 256 m with cells of 0.125 m,
 * twice that with 0.25.  When @size needs more, cells are made larger until it
 * fits, and a warning says so (lrg_air_snapshot_get_cell_size()).
 *
 * Returns: (transfer full): a new #LrgAirGrid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirGrid * lrg_air_grid_new (const gfloat *min,
                               const gfloat *size,
                               gfloat        cell);

/**
 * lrg_air_grid_set_open_sides:
 * @self: an #LrgAirGrid
 * @sides: where the space goes on
 *
 * Which sides of the grid are open.  Takes effect with the next update.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_grid_set_open_sides (LrgAirGrid  *self,
                                  LrgAirSides  sides);

/**
 * lrg_air_grid_add_material:
 * @self: an #LrgAirGrid
 * @material: a material; the grid keeps a copy
 *
 * Gives a material a number in this grid.  One that is there already keeps
 * its number.
 *
 * Returns: its number, 1 to 255; 1 (plaster) when there are too many
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_grid_add_material (LrgAirGrid     *self,
                                 LrgAirMaterial *material);

/**
 * lrg_air_grid_add_mesh:
 * @self: an #LrgAirGrid
 * @positions: (array length=n_floats): vertices, 3 floats each
 * @n_floats: floats in @positions
 * @indices: (array length=n_indices) (nullable): triangles, or %NULL for
 *   every 3 vertices
 * @n_indices: numbers in @indices
 * @matrix: (array fixed-size=16) (nullable): from its space to the world,
 *   column-major like lrg_entity3d_get_world_matrix(), %NULL for none
 * @material: the number of its material
 * @triangle_materials: (nullable): a material number for each triangle, or
 *   %NULL
 *
 * Adds a triangle mesh.  Inside a closed mesh whose triangles face outward is
 * solid; open meshes and those that face inward (a room modelled from inside)
 * are walls without thickness.  A number that is no material counts as
 * @material.
 *
 * Returns: the id of the shape, %LRG_AIR_NO_SHAPE for no triangles or a matrix
 *   that is not finite
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_grid_add_mesh (LrgAirGrid    *self,
                             const gfloat  *positions,
                             gsize          n_floats,
                             const guint32 *indices,
                             gsize          n_indices,
                             const gfloat  *matrix,
                             guint          material,
                             const guint8  *triangle_materials);

/**
 * lrg_air_grid_add_box:
 * @self: an #LrgAirGrid
 * @half_extents: (array fixed-size=3): half its size in metres
 * @matrix: (array fixed-size=16) (nullable): where it is, %NULL for the
 *   origin
 * @material: the number of its material
 *
 * Adds a solid box about its own origin.
 *
 * Returns: the id of the shape
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_grid_add_box (LrgAirGrid   *self,
                            const gfloat *half_extents,
                            const gfloat *matrix,
                            guint         material);

/**
 * lrg_air_grid_add_voxels:
 * @self: an #LrgAirGrid
 * @world: a voxel world
 *
 * Adds a voxel world, which the grid follows from now on: a voxel that
 * changes counts with the next update.  Blocks that things collide with are
 * solid, with the boxes of their collision shape; their materials follow from
 * the names of the blocks.
 *
 * Returns: the id of the shape
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_grid_add_voxels (LrgAirGrid    *self,
                               LrgVoxelWorld *world);

/**
 * lrg_air_grid_set_shape_matrix:
 * @self: an #LrgAirGrid
 * @shape: the id of a mesh or box
 * @matrix: (array fixed-size=16): from its space to the world
 *
 * Moves a shape: a door that turns.  Counts with the next update.  A matrix
 * that is not finite leaves it where it is.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_grid_set_shape_matrix (LrgAirGrid   *self,
                                    guint         shape,
                                    const gfloat *matrix);

/**
 * lrg_air_grid_set_shape_enabled:
 * @self: an #LrgAirGrid
 * @shape: the id of a shape
 * @enabled: whether it is there
 *
 * Takes a shape away for a while: a pane that broke.  Counts with the next
 * update.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_grid_set_shape_enabled (LrgAirGrid *self,
                                     guint       shape,
                                     gboolean    enabled);

/**
 * lrg_air_grid_remove_shape:
 * @self: an #LrgAirGrid
 * @shape: the id of a shape
 *
 * Takes a shape away for good.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_grid_remove_shape (LrgAirGrid *self,
                                guint       shape);

/**
 * lrg_air_grid_sync_world:
 * @self: an #LrgAirGrid
 * @world: a world
 *
 * Brings the shapes up to date with a world: mesh renderers, terrain, voxel
 * worlds, broken things, and the colliders of entities that show nothing.
 * The first call reads it all, later ones only what moved, came, went or
 * broke, so it can be called every frame.  An #LrgAirSurfaceComponent on an
 * entity (or above it) names its material or leaves it out; without one the
 * material is guessed from names.  Follow it with lrg_air_grid_update().
 *
 * Returns: how many shapes changed
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_grid_sync_world (LrgAirGrid *self,
                               LrgWorld3D *world);

/**
 * lrg_air_grid_set_skip_movers:
 * @self: an #LrgAirGrid
 * @skip: whether to leave them out
 *
 * Leaves what moves by itself, dynamic bodies and loose pieces, out of
 * lrg_air_grid_sync_world().  A grid for liquids wants this: a crate floats in
 * the water, it is not a wall to it.  So does one that systems share, or every
 * casing on its way down would be a change of the level.  What hangs on a joint
 * stays in: a door.  Off at first; set it before the first sync.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_grid_set_skip_movers (LrgAirGrid *self,
                                   gboolean    skip);

/**
 * lrg_air_grid_update:
 * @self: an #LrgAirGrid
 *
 * Works out what changed since the last call and makes a new snapshot when
 * something did.  While things move, the borders between rooms stay where they
 * are and only what opened or closed there is counted; the first call after
 * they have come to rest looks for new rooms and makes one more snapshot.  The
 * rooms are then those that a new grid of the same shapes has; those that were
 * there before keep their numbers.
 *
 * Returns: %TRUE when there is a new snapshot
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_grid_update (LrgAirGrid *self);

/**
 * lrg_air_grid_update_in_background:
 * @self: an #LrgAirGrid
 * @wait_ms: milliseconds to wait for it at most, 0 for none
 *
 * Does what lrg_air_grid_update() does on a thread of its own, with a quarter
 * of the processors and no more than four.  Call it once a frame.  It returns
 * at once; until the new snapshot is there the last one stays
 * (lrg_air_grid_ref_snapshot()), and what is added, moved and removed meanwhile
 * counts with the update after that.  Only blocks of an #LrgVoxelWorld are read
 * by the caller, for two milliseconds a call.  A new snapshot is there for
 * everybody when a call has returned %TRUE.
 *
 * lrg_air_grid_update() waits for what is under way and then does the rest
 * itself.  Dropping the last reference stops the thread.
 *
 * Returns: %TRUE when a new snapshot has come since the last call of either
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_grid_update_in_background (LrgAirGrid *self,
                                            guint       wait_ms);

/**
 * lrg_air_grid_is_updating:
 * @self: an #LrgAirGrid
 *
 * Returns: whether an update of lrg_air_grid_update_in_background() is under
 *   way
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_grid_is_updating (LrgAirGrid *self);

/**
 * lrg_air_grid_ref_snapshot:
 * @self: an #LrgAirGrid
 *
 * The newest snapshot.  This may be called from any thread, also while
 * another one updates the grid.
 *
 * Returns: (transfer full): the snapshot
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSnapshot * lrg_air_grid_ref_snapshot (LrgAirGrid *self);

/**
 * lrg_air_grid_debug_draw:
 * @self: an #LrgAirGrid
 * @draw: where the lines go
 * @what: what to show
 * @around: (array fixed-size=3) (nullable): show walls only near this point
 * @radius: how near, in metres
 *
 * Draws what the grid sees.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_grid_debug_draw (LrgAirGrid   *self,
                              LrgDebugDraw *draw,
                              LrgAirDebug   what,
                              const gfloat *around,
                              gfloat        radius);

G_END_DECLS
