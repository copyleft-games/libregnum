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

typedef struct
{
	guint16  rooms[AIR_N1];
	GArray  *shares;           /* AirRoomShare */
	GArray  *faces;            /* AirRoomFace */
} AirRooms;

struct _LrgAirSnapshot
{
	guint64     serial;
	gfloat      origin[3];
	gfloat      cell;                 /* level 0 */
	gint        n[3];                 /* bricks */
	LrgAirSides sides;
	AirFine   **fine;
	AirCoarse **coarse;
	AirRooms  **rooms;
	guint64    *changed;              /* the serial of the last change of each brick */
	GArray     *room_table;           /* LrgAirRoom */
	GArray     *openings;             /* LrgAirOpening */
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

/* The shared parts of bricks where nothing or everything is solid. */
G_GNUC_INTERNAL AirFine        * _lrg_air_fine_open       (void);
G_GNUC_INTERNAL AirFine        * _lrg_air_fine_solid      (void);
G_GNUC_INTERNAL AirCoarse      * _lrg_air_coarse_open     (void);
G_GNUC_INTERNAL AirCoarse      * _lrg_air_coarse_solid    (void);
G_GNUC_INTERNAL void             _lrg_air_rooms_clear     (gpointer rooms);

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
 * differ, or with @settle those that did since the rooms were last found. */
G_GNUC_INTERNAL void             _lrg_air_rooms_update    (LrgAirSnapshot       *snap,
                                                           const LrgAirSnapshot *before,
                                                           const guint          *dirty,
                                                           guint                 n_dirty,
                                                           gboolean              settle,
                                                           guint                *next_room);

/* A copy that shares every part; the tables are not copied. */
G_GNUC_INTERNAL LrgAirSnapshot * _lrg_air_snapshot_fork   (const LrgAirSnapshot *from);

/* An entry of the world the shapes were read from: lrg-air-grid-world.c. */
G_GNUC_INTERNAL guint            _lrg_air_world_sync      (LrgAirGrid *grid,
                                                           LrgWorld3D *world,
                                                           GHashTable *known);
G_GNUC_INTERNAL void             _lrg_air_world_part_free (gpointer part);

/* A ground: everything below its triangles is solid. */
G_GNUC_INTERNAL void             _lrg_air_grid_set_ground (LrgAirGrid *self,
                                                           guint       shape);

G_END_DECLS
