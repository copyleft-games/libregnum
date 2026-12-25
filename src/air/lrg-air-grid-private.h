/* lrg-air-grid-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How the shared grid keeps its cells.
 *
 * The finest level is a lattice of points, one in the middle of each cell.
 * A point is in something solid or not, and the way to the next point along
 * x, y and z is blocked when a surface crosses it.  A surface without holes
 * cannot be got round that way, however thin it is and however it is turned,
 * so nothing leaks.  Where a surface crosses is kept, which gives volumes and
 * areas far finer than the cells.
 *
 * Coarser cells join 2 x 2 x 2 finer ones.  When a wall cuts a cell, the
 * larger part stays and the rest goes to the neighbour it is joined to.
 *
 * A brick (16^3 points) has three parts that are shared between snapshots:
 * the points (AirFine), the two coarser levels (AirCoarse) and the rooms
 * (AirRooms).  Bricks where nothing is share one part for all.
 */

#pragma once

#include "lrg-air-grid.h"
#include "lrg-air-surface-component.h"

G_BEGIN_DECLS

#define AIR_B            LRG_AIR_BRICK
#define AIR_POINTS       (AIR_B * AIR_B * AIR_B)
#define AIR_L1           (AIR_B / 2)
#define AIR_L2           (AIR_B / 4)
#define AIR_N1           (AIR_L1 * AIR_L1 * AIR_L1)
#define AIR_N2           (AIR_L2 * AIR_L2 * AIR_L2)
#define AIR_NO_ROOM      0

#define AIR_SOLID        1u
#define AIR_BLOCKED(axis) (2u << (axis))

/* A way between two points that a surface crosses. */
typedef struct
{
	guint16 point;       /* x + 16 (y + 16 z), the point it starts from */
	guint8  axis;
	guint8  near_mat;    /* the surface seen from that point */
	guint8  far_mat;     /* and from the next one */
	guint8  near_t;      /* its distance from that point in 1/255 cells */
	guint8  far_t;       /* and from the next one */
	gint8   normal[2];   /* octahedral */
} AirLink;

typedef struct
{
	guint8   flags[AIR_POINTS];
	guint16  row[AIR_B * AIR_B + 1];    /* first link of each row along x */
	guint    n_links;
	AirLink  links[];
} AirFine;

/* A cell of a coarser level.  Volume, faces and walls in 1/8192. */
typedef struct
{
	guint16 volume;
	guint16 face[3];
	guint16 wall;
	guint8  mat[2];
	guint8  share;       /* of mat[0], 1/255 */
} AirCoarseCell;

#define AIR_UNIT 8192.0f

typedef struct
{
	AirCoarseCell cells[AIR_N1 + AIR_N2];     /* level 1, level 2 */
} AirCoarse;

/* What a brick adds to a room. */
typedef struct
{
	guint16 room;
	gfloat  cells;             /* volume in cells of level 1 */
	gfloat  moment[3];         /* volume times position, in cells */
	gint    min[3];            /* cells of level 1 */
	gint    max[3];
	GArray *walls;             /* AirWallShare */
} AirRoomShare;

typedef struct
{
	guint8 material;
	gfloat area;               /* faces of level 1 */
} AirWallShare;

/* One face between two rooms. */
typedef struct
{
	guint16 room_a;
	guint16 room_b;
	gint16  cell[3];           /* level 1, the one before the face */
	guint8  axis;
	gint8   sign;              /* +1: room_a is before the face */
	gfloat  area;
} AirRoomFace;

/* A brick of nothing but air of one room, with that all around, only keeps its
 * number: most of the outdoors is that. */
typedef struct
{
	guint16 *labels;           /* AIR_N1 cells of level 1, or NULL for */
	guint16  whole;            /* this in all of them; then there is no more */
	GArray  *shares;           /* AirRoomShare */
	GArray  *faces;            /* AirRoomFace */
	GArray  *walls;            /* LrgAirWall, whose means are sums: lrg-air-walls.c */
} AirRooms;

static inline guint16
air_label (const AirRooms *rooms,
           gint            cell)
{
	return rooms->labels != NULL ? rooms->labels[cell] : rooms->whole;
}

/* Bricks one after the other, with what they add up to.  Snapshots share them
 * and copy only those a change is in, so that a door costs the same in a house
 * and in a city. */
#define AIR_PAGE 256u

typedef struct
{
	AirFine   *fine[AIR_PAGE];
	AirCoarse *coarse[AIR_PAGE];
	AirRooms  *rooms[AIR_PAGE];
	guint64    changed[AIR_PAGE];     /* the serial of the last change of each brick */
	guint64    newest;                /* the largest of them */
	guint64    serial;                /* the snapshot it was made for: only that writes */
	GArray    *shares;                /* AirRoomShare, of all its bricks */
	GArray    *faces;                 /* AirRoomFace */
	GArray    *walls;                 /* LrgAirWall */
} AirPage;

struct _LrgAirSnapshot
{
	guint64     serial;
	guint64     number;               /* no other in the program has it, of whatever grid */
	gfloat      origin[3];
	gfloat      cell;                 /* level 0 */
	gint        n[3];                 /* bricks */
	LrgAirSides sides;
	AirPage   **pages;
	GArray     *room_table;           /* LrgAirRoom */
	GArray     *openings;             /* LrgAirOpening */
	GArray     *walls;                /* LrgAirWall */
	GPtrArray  *materials;            /* number - 1 */
};

static inline gsize
air_brick_index (const gint *n,
                 gint        x,
                 gint        y,
                 gint        z)
{
	return (gsize) x + (gsize) n[0] * ((gsize) y + (gsize) n[1] * (gsize) z);
}

static inline gsize
air_n_bricks (const gint *n)
{
	return (gsize) n[0] * (gsize) n[1] * (gsize) n[2];
}

static inline gsize
air_n_pages (const gint *n)
{
	return (air_n_bricks (n) + AIR_PAGE - 1u) / AIR_PAGE;
}

static inline AirFine *
air_fine (const LrgAirSnapshot *snap,
          gsize                 brick)
{
	return snap->pages[brick / AIR_PAGE]->fine[brick % AIR_PAGE];
}

static inline AirCoarse *
air_coarse (const LrgAirSnapshot *snap,
            gsize                 brick)
{
	return snap->pages[brick / AIR_PAGE]->coarse[brick % AIR_PAGE];
}

static inline AirRooms *
air_rooms (const LrgAirSnapshot *snap,
           gsize                 brick)
{
	return snap->pages[brick / AIR_PAGE]->rooms[brick % AIR_PAGE];
}

/* The page of @brick, to write to while @snap is made.  One thread at a time. */
G_GNUC_INTERNAL AirPage        * _lrg_air_page_edit       (LrgAirSnapshot *snap,
                                                           gsize           brick);
G_GNUC_INTERNAL void             _lrg_air_page_forget     (AirPage        *page);
/* A page in which nothing is. */
G_GNUC_INTERNAL AirPage        * _lrg_air_page_new        (void);

/* The shared parts of bricks where nothing or everything is solid. */
G_GNUC_INTERNAL AirFine        * _lrg_air_fine_open       (void);
G_GNUC_INTERNAL AirFine        * _lrg_air_fine_solid      (void);
G_GNUC_INTERNAL AirCoarse      * _lrg_air_coarse_open     (void);
G_GNUC_INTERNAL AirCoarse      * _lrg_air_coarse_solid    (void);
G_GNUC_INTERNAL void             _lrg_air_rooms_clear     (gpointer rooms);
G_GNUC_INTERNAL void             _lrg_air_rooms_drop_counts (AirRooms *self);

/* What a place is inside of.  AIR_INSIDE_THIN: a wall that no point of the
 * lattice is in. */
typedef enum
{
	AIR_INSIDE_NOTHING,
	AIR_INSIDE_THIN,
	AIR_INSIDE_SOLID
} AirInside;

G_GNUC_INTERNAL AirInside        _lrg_air_snapshot_look   (const LrgAirSnapshot *self,
                                                           const gfloat         *point);

/* Whether a place is inside something, by the point it belongs to; outside the
 * grid too. */
G_GNUC_INTERNAL gboolean         _lrg_air_snapshot_is_solid (const LrgAirSnapshot *self,
                                                             const gfloat         *point);

/* Finds the link of a blocked way. */
G_GNUC_INTERNAL const AirLink  * _lrg_air_fine_find       (const AirFine *fine,
                                                           guint          point,
                                                           guint          axis);

G_GNUC_INTERNAL void             _lrg_air_normal_encode   (const gfloat *n,
                                                           gint8        *out);
G_GNUC_INTERNAL void             _lrg_air_normal_decode   (const gint8 *in,
                                                           gfloat      *out);

/* Works out level 1 of a brick of @snap from the points of it and its
 * neighbours; _lrg_air_coarse_finish() then does level 2 from level 1, once
 * all bricks have that. */
G_GNUC_INTERNAL AirCoarse      * _lrg_air_coarse_build    (const LrgAirSnapshot *snap,
                                                           gint                  bx,
                                                           gint                  by,
                                                           gint                  bz);

G_GNUC_INTERNAL void             _lrg_air_coarse_finish   (const LrgAirSnapshot *snap,
                                                           gint                  bx,
                                                           gint                  by,
                                                           gint                  bz,
                                                           AirCoarse            *out);

/* Gives rooms to @snap, whose points and coarse levels are done.  @before is
 * the snapshot before it, or NULL to begin anew; @dirty the bricks that
 * differ.  With @settled, the last snapshot whose rooms were all looked for,
 * they are the bricks that differ from that one, and the rooms are looked for
 * again.  On @threads, 0 for all.  Returns FALSE when it gave up because @stop
 * was set: @snap is good for nothing then. */
G_GNUC_INTERNAL gboolean         _lrg_air_rooms_update    (LrgAirSnapshot       *snap,
                                                           const LrgAirSnapshot *before,
                                                           const guint          *dirty,
                                                           guint                 n_dirty,
                                                           const LrgAirSnapshot *settled,
                                                           guint                 threads,
                                                           const gint           *stop,
                                                           guint                *next_room);

/* The walls between rooms, whose numbers are done: of a brick, of a page, and
 * the table of all. */
G_GNUC_INTERNAL void             _lrg_air_walls_count     (const LrgAirSnapshot *snap,
                                                           AirRooms             *rooms,
                                                           gint                  bx,
                                                           gint                  by,
                                                           gint                  bz);
G_GNUC_INTERNAL void             _lrg_air_walls_sum       (AirPage        *page);
G_GNUC_INTERNAL void             _lrg_air_walls_table     (LrgAirSnapshot *snap);

/* A copy that shares every part; the tables are not copied. */
G_GNUC_INTERNAL LrgAirSnapshot * _lrg_air_snapshot_fork   (const LrgAirSnapshot *from);

/* What tells a snapshot from every other.  Serials count from 1 in each grid, so
 * they only say something about snapshots of the same one. */
G_GNUC_INTERNAL guint64          _lrg_air_snapshot_next_number (void);
G_GNUC_INTERNAL guint64          _lrg_air_snapshot_get_number  (const LrgAirSnapshot *self);

/* An entry of the world the shapes were read from: lrg-air-grid-world.c. */
G_GNUC_INTERNAL guint            _lrg_air_world_sync      (LrgAirGrid *grid,
                                                           LrgWorld3D *world,
                                                           GHashTable *known);
G_GNUC_INTERNAL void             _lrg_air_world_part_free (gpointer part);

/* Gives back the components the shapes were read from, for a grid that is not
 * read from its level again.  On the thread of the level, also while another one
 * updates the grid: that needs only the shapes, which stay. */
G_GNUC_INTERNAL void             _lrg_air_grid_let_go_of_world (LrgAirGrid *self);

/* Where it is, without a snapshot. */
G_GNUC_INTERNAL void             _lrg_air_grid_get_box (LrgAirGrid *self,
                                                        gfloat     *min,
                                                        gfloat     *max);

/* A ground: everything below its triangles is solid. */
G_GNUC_INTERNAL void             _lrg_air_grid_set_ground (LrgAirGrid *self,
                                                           guint       shape);

/* For a grid that only liquid uses: what changes does not look for rooms, walls
 * and openings again, which is most of the work. */
G_GNUC_INTERNAL void             _lrg_air_grid_set_only_cells (LrgAirGrid *self);
G_GNUC_INTERNAL gboolean _lrg_air_grid_get_skip_movers (LrgAirGrid *self);

/* lrg_air_grid_update_in_background() for games: the result is taken exactly two
 * calls later, also when it was done before, so that a level goes the same way
 * on every machine that is fast enough.  Others have it as soon as it is done. */
G_GNUC_INTERNAL gboolean         _lrg_air_grid_update_live (LrgAirGrid *self);

/* Whether all that was asked for is in the snapshot, rooms and all. */
G_GNUC_INTERNAL gboolean         _lrg_air_grid_is_settled (LrgAirGrid *self);

/* lrg_air_grid_debug_draw() of a grid that is gone. */
G_GNUC_INTERNAL void             _lrg_air_snapshot_debug_draw (LrgAirSnapshot *snap,
                                                               LrgDebugDraw   *draw,
                                                               LrgAirDebug     what,
                                                               const gfloat   *around,
                                                               gfloat          radius);

G_END_DECLS
