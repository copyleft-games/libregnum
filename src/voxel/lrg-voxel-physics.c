/* lrg-voxel-physics.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel collision: per-chunk greedy collision surfaces, the collider
 * that keeps them in a collision mesh and a dynamics world, and the
 * grid AABB mover.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-physics.h"
#include "lrg-voxel-physics-private.h"
#include "lrg-voxel-chunk.h"
#include "lrg-voxel-private.h"
#include "../physics/lrg-physics-shape.h"
#include "../lrg-log.h"

#define CS   (LRG_VOXEL_CHUNK_SIZE)
#define PAD  (CS + 2)

/* ==========================================================================
 * Solid masks
 * ========================================================================== */

/* What a block id collides with (collidable_table()). */
#define SOLID_NONE   (0)   /* nothing: air, not collidable, unknown */
#define SOLID_CELL   (1)   /* the whole cell */
#define SOLID_BOXES  (2)   /* 0.31: its collision boxes, turned by its facing */

/* collidable_table:
 * One entry per block id: SOLID_NONE, SOLID_CELL or SOLID_BOXES. */
static guint8 *
collidable_table (LrgVoxelWorld *world,
                  guint         *out_count)
{
	const LrgVoxelBlockEntry *e;
	guint8 *t;
	guint   n = 0;
	guint   i;

	e = lrg_voxel_block_registry_peek_entries (lrg_voxel_world_get_registry (world), &n);
	t = g_new0 (guint8, MAX (n, 1u));
	for (i = 1; i < n; i++)
	{
		if (!e[i].collidable)
			t[i] = SOLID_NONE;
		else
			t[i] = (e[i].shape == LRG_VOXEL_SHAPE_BOXES) ? SOLID_BOXES : SOLID_CELL;
	}
	*out_count = n;
	return t;
}

/* id_kind:
 * What voxel @id collides with. */
static inline guint8
id_kind (const guint8 *table,
         guint         n,
         guint16       id)
{
	return (id != 0 && id < n) ? table[id] : SOLID_NONE;
}

/* id_solid:
 * Whether @id fills its whole cell for collision (box blocks do not:
 * they are handled box by box). */
static inline gboolean
id_solid (const guint8 *table,
          guint         n,
          guint16       id)
{
	return id_kind (table, n, id) == SOLID_CELL;
}

/* cell_boxes:
 * The collision boxes of the box block at world cell (@x, @y, @z)
 * (holding @id) turned by its facing, into @out; returns the count. */
static guint
cell_boxes (LrgVoxelWorld *world,
            gint           x,
            gint           y,
            gint           z,
            guint16        id,
            LrgVoxelBox   *out)
{
	const LrgVoxelBlockEntry *e;
	guint n = 0;

	e = lrg_voxel_block_registry_peek_entries (lrg_voxel_world_get_registry (world), &n);
	if (id >= n)
		return 0;
	e = &e[id];
	return lrg_voxel_block_entry_boxes (e,
	                                    e->facing ? lrg_voxel_block_entry_facing (e, lrg_voxel_world_get_state (world, x, y, z)) : 0,
	                                    TRUE, out);
}

/* fill_padded:
 * The solid mask of a chunk and a one-cell border, x fastest. Border
 * cells of unloaded chunks read as empty. Returns FALSE without the
 * chunk. */
static gboolean
fill_padded (LrgVoxelWorld *world,
             gint           cx,
             gint           cy,
             gint           cz,
             const guint8  *table,
             guint          n,
             guint8        *mask)
{
	LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);
	g_autofree guint16 *ids = NULL;
	gint x;
	gint y;
	gint z;

	if (chunk == NULL)
		return FALSE;
	memset (mask, 0, PAD * PAD * PAD);
	ids = g_new (guint16, CS * CS * CS);
	lrg_voxel_chunk_copy_ids (chunk, ids);
	for (z = 0; z < CS; z++)
		for (y = 0; y < CS; y++)
			for (x = 0; x < CS; x++)
				mask[(x + 1) + PAD * ((y + 1) + PAD * (z + 1))] =
					id_solid (table, n, ids[x + CS * (y + CS * z)]);
	/* the six border slabs, read through the world */
	for (z = -1; z <= CS; z++)
		for (y = -1; y <= CS; y++)
			for (x = -1; x <= CS; x++)
			{
				if (x >= 0 && x < CS && y >= 0 && y < CS && z >= 0 && z < CS)
					continue;
				/* only cells that share a face with the chunk matter */
				if ((x < 0 || x >= CS) + (y < 0 || y >= CS) + (z < 0 || z >= CS) != 1)
					continue;
				mask[(x + 1) + PAD * ((y + 1) + PAD * (z + 1))] =
					id_solid (table, n,
					          lrg_voxel_world_get_voxel (world, cx * CS + x, cy * CS + y, cz * CS + z));
			}
	return TRUE;
}

/* ==========================================================================
 * Greedy collision faces
 * ========================================================================== */

/* emit_quad:
 * Two triangles of the rectangle at slice @d on axis @a (the face plane),
 * spanning [u0, u1) on axis @ua and [v0, v1) on axis @va; @positive says
 * the solid lies below the plane (the face looks toward +a). */
static void
emit_quad (GArray   *out,
           guint     a,
           guint     ua,
           guint     va,
           gfloat    d,
           gfloat    u0,
           gfloat    u1,
           gfloat    v0,
           gfloat    v1,
           gboolean  positive,
           gfloat    scale,
           const gfloat *origin)
{
	gfloat c[4][3];
	gfloat tri[18];
	guint  order[6];
	guint  k;
	guint  i;

	for (k = 0; k < 4; k++)
	{
		c[k][a] = d;
		c[k][ua] = (k == 1 || k == 2) ? u1 : u0;
		c[k][va] = (k >= 2) ? v1 : v0;
	}
	/* (ua, va, a) is a right-handed cycle, so 0-1-2-3 winds counter-
	 * clockwise seen from +a; flip for faces looking toward -a */
	if (positive)
	{
		order[0] = 0; order[1] = 1; order[2] = 2;
		order[3] = 0; order[4] = 2; order[5] = 3;
	}
	else
	{
		order[0] = 0; order[1] = 2; order[2] = 1;
		order[3] = 0; order[4] = 3; order[5] = 2;
	}
	for (i = 0; i < 6; i++)
		for (k = 0; k < 3; k++)
			tri[i * 3 + k] = origin[k] + c[order[i]][k] * scale;
	g_array_append_vals (out, tri, 18);
}

guint
lrg_voxel_world_build_collision_triangles (LrgVoxelWorld *world,
                                           gint           cx,
                                           gint           cy,
                                           gint           cz,
                                           gboolean       local,
                                           GArray        *out_vertices)
{
	g_autofree guint8 *table = NULL;
	g_autofree guint8 *mask = NULL;
	guint8  face[CS * CS];
	gfloat  origin[3];
	gfloat  scale;
	guint   n = 0;
	guint   before;
	guint   a;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), 0);
	g_return_val_if_fail (out_vertices != NULL, 0);

	table = collidable_table (world, &n);
	mask = g_malloc (PAD * PAD * PAD);
	if (!fill_padded (world, cx, cy, cz, table, n, mask))
		return 0;
	scale = lrg_voxel_world_get_voxel_size (world);
	origin[0] = local ? 0.0f : (gfloat) (cx * CS) * scale;
	origin[1] = local ? 0.0f : (gfloat) (cy * CS) * scale;
	origin[2] = local ? 0.0f : (gfloat) (cz * CS) * scale;
	before = out_vertices->len;

	/* for each axis, each face plane, each direction: mask, then merge */
	for (a = 0; a < 3; a++)
	{
		guint ua = (a + 1) % 3;
		guint va = (a + 2) % 3;
		gint  d;
		gint  dir;

		for (d = 0; d <= CS; d++)
			for (dir = 0; dir < 2; dir++)
			{
				gint u;
				gint v;

				/* dir 0: solid cell below the plane (index d - 1), empty above;
				 * only planes owned by this chunk (the solid side inside) */
				for (v = 0; v < CS; v++)
					for (u = 0; u < CS; u++)
					{
						gint p[3];
						gint q[3];
						gint below;
						gint above;

						p[a] = d - 1;
						p[ua] = u;
						p[va] = v;
						q[a] = d;
						q[ua] = u;
						q[va] = v;
						below = mask[(p[0] + 1) + PAD * ((p[1] + 1) + PAD * (p[2] + 1))];
						above = mask[(q[0] + 1) + PAD * ((q[1] + 1) + PAD * (q[2] + 1))];
						if (dir == 0)
							face[u + CS * v] = (below && !above && d - 1 >= 0) ? 1 : 0;
						else
							face[u + CS * v] = (above && !below && d < CS) ? 1 : 0;
					}
				/* greedy rectangles over the 2D mask */
				for (v = 0; v < CS; v++)
					for (u = 0; u < CS; u++)
					{
						gint w;
						gint h;
						gint k;
						gboolean grow;

						if (!face[u + CS * v])
							continue;
						for (w = 1; u + w < CS && face[(u + w) + CS * v]; w++)
							;
						for (h = 1, grow = TRUE; grow && v + h < CS; )
						{
							for (k = 0; k < w; k++)
								if (!face[(u + k) + CS * (v + h)])
								{
									grow = FALSE;
									break;
								}
							if (grow)
								h++;
						}
						for (k = 0; k < h; k++)
							memset (face + u + CS * (v + k), 0, (gsize) w);
						emit_quad (out_vertices, a, ua, va, (gfloat) d, (gfloat) u, (gfloat) (u + w),
						           (gfloat) v, (gfloat) (v + h), dir == 0, scale, origin);
					}
			}
	}

	/* 0.31: box blocks are left out of the greedy mask above; each of
	 * their (turned) collision boxes becomes a closed box of six quads */
	{
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (world, cx, cy, cz);
		gboolean       any = FALSE;
		guint          i;

		for (i = 1; i < n && !any; i++)
			any = table[i] == SOLID_BOXES;
		if (any && chunk != NULL)
		{
			g_autofree guint16 *ids = g_new (guint16, CS * CS * CS);
			gint x;
			gint y;
			gint z;

			lrg_voxel_chunk_copy_ids (chunk, ids);
			for (z = 0; z < CS; z++)
				for (y = 0; y < CS; y++)
					for (x = 0; x < CS; x++)
					{
						guint16     id = ids[x + CS * (y + CS * z)];
						LrgVoxelBox bx[LRG_VOXEL_BOX_MAX];
						gfloat      cell[3];
						guint       nb;
						guint       k;

						if (id_kind (table, n, id) != SOLID_BOXES)
							continue;
						nb = cell_boxes (world, cx * CS + x, cy * CS + y, cz * CS + z, id, bx);
						cell[0] = (gfloat) x;
						cell[1] = (gfloat) y;
						cell[2] = (gfloat) z;
						for (k = 0; k < nb; k++)
							for (a = 0; a < 3; a++)
							{
								guint ua = (a + 1) % 3;
								guint va = (a + 2) % 3;
								gfloat u0 = cell[ua] + bx[k].min[ua];
								gfloat u1 = cell[ua] + bx[k].max[ua];
								gfloat v0 = cell[va] + bx[k].min[va];
								gfloat v1 = cell[va] + bx[k].max[va];

								emit_quad (out_vertices, a, ua, va, cell[a] + bx[k].max[a], u0, u1, v0, v1,
								           TRUE, scale, origin);
								emit_quad (out_vertices, a, ua, va, cell[a] + bx[k].min[a], u0, u1, v0, v1,
								           FALSE, scale, origin);
							}
					}
		}
	}
	return (out_vertices->len - before) / 9;
}

/* ==========================================================================
 * The AABB mover
 * ========================================================================== */

/* The mover works in double precision throughout. A float has a step of
 * 0.0625 at one million, larger than MOVE_GAP and enough to make a
 * walking box jitter and sink into floors; a double keeps ~1e-10 of a
 * voxel there. The float entry points convert at the edges only. */
#define MOVE_GAP  (1e-4)
#define MOVE_MAX  (64.0)

typedef struct
{
	LrgVoxelWorld *world;
	const guint8  *table;
	guint          n;
} Grid;

/* grid_obstacles:
 * What the cell (@x, @y, @z) collides with, as boxes in world voxel
 * units in @out (room for LRG_VOXEL_BOX_MAX): the whole cell for a solid
 * cell, the turned collision boxes for a box block (0.31), nothing
 * otherwise. Returns the count. */
static guint
grid_obstacles (const Grid *g,
                gint        x,
                gint        y,
                gint        z,
                gdouble     out[][6])
{
	guint16     id = lrg_voxel_world_get_voxel (g->world, x, y, z);
	guint8      kind = id_kind (g->table, g->n, id);
	LrgVoxelBox bx[LRG_VOXEL_BOX_MAX];
	guint       nb;
	guint       k;

	if (kind == SOLID_NONE)
		return 0;
	if (kind == SOLID_CELL)
	{
		out[0][0] = (gdouble) x;
		out[0][1] = (gdouble) y;
		out[0][2] = (gdouble) z;
		out[0][3] = (gdouble) x + 1.0;
		out[0][4] = (gdouble) y + 1.0;
		out[0][5] = (gdouble) z + 1.0;
		return 1;
	}
	nb = cell_boxes (g->world, x, y, z, id, bx);
	for (k = 0; k < nb; k++)
	{
		out[k][0] = (gdouble) x + (gdouble) bx[k].min[0];
		out[k][1] = (gdouble) y + (gdouble) bx[k].min[1];
		out[k][2] = (gdouble) z + (gdouble) bx[k].min[2];
		out[k][3] = (gdouble) x + (gdouble) bx[k].max[0];
		out[k][4] = (gdouble) y + (gdouble) bx[k].max[1];
		out[k][5] = (gdouble) z + (gdouble) bx[k].max[2];
	}
	return nb;
}

/* box_clear:
 * Whether the box [mn, mx) (voxel units) overlaps nothing solid: no
 * solid cell and (0.31) no collision box of a box block. Like the cell
 * test, the box is shrunk by half a MOVE_GAP, so a box resting against
 * an obstacle is clear. */
static gboolean
box_clear (const Grid    *g,
           const gdouble *mn,
           const gdouble *mx)
{
	gint lo[3];
	gint hi[3];
	gint x;
	gint y;
	gint z;
	guint a;

	for (a = 0; a < 3; a++)
	{
		lo[a] = (gint) floor (mn[a] + MOVE_GAP * 0.5);
		hi[a] = (gint) ceil (mx[a] - MOVE_GAP * 0.5) - 1;
	}
	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
			{
				gdouble ob[LRG_VOXEL_BOX_MAX][6];
				guint   no = grid_obstacles (g, x, y, z, ob);
				guint   k;

				for (k = 0; k < no; k++)
				{
					gboolean overlap = TRUE;

					for (a = 0; a < 3 && overlap; a++)
						overlap = mn[a] + MOVE_GAP * 0.5 < ob[k][3 + a] && mx[a] - MOVE_GAP * 0.5 > ob[k][a];
					if (overlap)
						return FALSE;
				}
			}
	return TRUE;
}

/* sweep_axis:
 * Moves the box along axis @a by up to @d (voxel units), stopping
 * MOVE_GAP short of the first solid cell it would enter, or (0.31) of
 * the first collision box of a box block ahead of it. Returns the
 * distance moved; *blocked says whether it stopped early.
 *
 * Cells are walked layer by layer, nearest first. Whole cells count
 * from the first layer the leading face enters (a cell the box already
 * overlaps does not hold it, as before 0.31); box blocks also count in
 * the layer the leading face is in, since their boxes may lie ahead
 * inside it, and only boxes whose near side is at or ahead of the
 * leading face stop the box (one it already overlaps does not). */
static gdouble
sweep_axis (const Grid *g,
            gdouble    *mn,
            gdouble    *mx,
            guint       a,
            gdouble     d,
            gboolean   *blocked)
{
	gint    lo[3];
	gint    hi[3];
	gdouble allowed = d;
	guint   b;
	gint    layer;
	gint    first;
	gint    last;
	gint    step;

	*blocked = FALSE;
	if (d == 0.0)
		return 0.0;
	/* the cross-section the box occupies on the other two axes */
	for (b = 0; b < 3; b++)
	{
		lo[b] = (gint) floor (mn[b] + MOVE_GAP * 0.5);
		hi[b] = (gint) ceil (mx[b] - MOVE_GAP * 0.5) - 1;
	}
	/* the cell layers the leading face crosses, nearest first */
	if (d > 0.0)
	{
		first = (gint) floor (mx[a] - MOVE_GAP * 0.5) + 1;
		last = (gint) floor (mx[a] + d);
		step = 1;
	}
	else
	{
		first = (gint) ceil (mn[a] + MOVE_GAP * 0.5) - 1;
		last = (gint) floor (mn[a] + d);
		step = -1;
	}
	for (layer = first - step; (step > 0) ? layer <= last : layer >= last; layer += step)
	{
		gint i;
		gint j;
		guint u = (a + 1) % 3;
		guint v = (a + 2) % 3;

		/* nothing in this layer can be nearer than what already stopped us */
		if (*blocked && ((step > 0) ? (gdouble) layer > mx[a] + allowed : (gdouble) (layer + 1) < mn[a] + allowed))
			break;
		for (i = lo[u]; i <= hi[u]; i++)
			for (j = lo[v]; j <= hi[v]; j++)
			{
				gdouble ob[LRG_VOXEL_BOX_MAX][6];
				gint    c[3];
				guint   no;
				guint   k;

				c[a] = layer;
				c[u] = i;
				c[v] = j;
				/* whole cells only from the first layer entered */
				if (layer == first - step &&
				    id_kind (g->table, g->n, lrg_voxel_world_get_voxel (g->world, c[0], c[1], c[2])) != SOLID_BOXES)
					continue;
				no = grid_obstacles (g, c[0], c[1], c[2], ob);
				for (k = 0; k < no; k++)
				{
					gdouble lim;

					/* the obstacle must overlap the cross-section */
					if (!(mn[u] + MOVE_GAP * 0.5 < ob[k][3 + u] && mx[u] - MOVE_GAP * 0.5 > ob[k][u] &&
					      mn[v] + MOVE_GAP * 0.5 < ob[k][3 + v] && mx[v] - MOVE_GAP * 0.5 > ob[k][v]))
						continue;
					if (step > 0)
					{
						/* ahead: its near side at or beyond the leading face */
						if (ob[k][a] < mx[a] - MOVE_GAP * 0.5)
							continue;
						lim = MAX (ob[k][a] - MOVE_GAP - mx[a], 0.0);
						if (lim < allowed)
						{
							allowed = lim;
							*blocked = TRUE;
						}
					}
					else
					{
						if (ob[k][3 + a] > mn[a] + MOVE_GAP * 0.5)
							continue;
						lim = MIN (ob[k][3 + a] + MOVE_GAP - mn[a], 0.0);
						if (lim > allowed)
						{
							allowed = lim;
							*blocked = TRUE;
						}
					}
				}
			}
	}
	mn[a] += allowed;
	mx[a] += allowed;
	return allowed;
}

/* move_box:
 * Y, then X, then Z. */
static void
move_box (const Grid    *g,
          gdouble       *mn,
          gdouble       *mx,
          const gdouble *m,
          gboolean      *hit)
{
	static const guint order[3] = { 1, 0, 2 };
	guint i;

	for (i = 0; i < 3; i++)
		sweep_axis (g, mn, mx, order[i], m[order[i]], &hit[order[i]]);
}

/* feet_to_box:
 * The box [mn, mx) in voxel units from its feet (bottom centre) in world
 * units. The division by the voxel size happens in double, so a far
 * position keeps its fraction. */
static void
feet_to_box (const gdouble *feet,
             gdouble        half_width,
             gdouble        height,
             gdouble        s,
             gdouble       *mn,
             gdouble       *mx)
{
	mn[0] = (feet[0] - half_width) / s;
	mx[0] = (feet[0] + half_width) / s;
	mn[1] = feet[1] / s;
	mx[1] = (feet[1] + height) / s;
	mn[2] = (feet[2] - half_width) / s;
	mx[2] = (feet[2] + half_width) / s;
}

void
lrg_voxel_world_move_aabb_d (LrgVoxelWorld *world,
                             const gdouble *feet,
                             gdouble        half_width,
                             gdouble        height,
                             const gdouble *motion,
                             gdouble        step_height,
                             LrgVoxelMoveD *out)
{
	g_autofree guint8 *table = NULL;
	Grid     g;
	gdouble  s;
	gdouble  mn[3];
	gdouble  mx[3];
	gdouble  m[3];
	gboolean hit[3] = { FALSE, FALSE, FALSE };
	gboolean was_grounded;
	guint    a;

	g_return_if_fail (LRG_IS_VOXEL_WORLD (world));
	g_return_if_fail (feet != NULL && motion != NULL && out != NULL);
	g_return_if_fail (half_width > 0.0 && height > 0.0);

	memset (out, 0, sizeof *out);
	table = collidable_table (world, &g.n);
	g.world = world;
	g.table = table;
	s = (gdouble) lrg_voxel_world_get_voxel_size (world);

	/* --- to voxel units --- */
	feet_to_box (feet, half_width, height, s, mn, mx);
	for (a = 0; a < 3; a++)
		m[a] = CLAMP (motion[a] / s, -MOVE_MAX, MOVE_MAX);

	/* on the ground before moving: a probe just below the feet is solid */
	{
		gdouble pmn[3] = { mn[0], mn[1] - 2.0 * MOVE_GAP, mn[2] };
		gdouble pmx[3] = { mx[0], mn[1], mx[2] };

		was_grounded = !box_clear (&g, pmn, pmx);
	}

	/* --- the plain move --- */
	{
		gdouble bmn[3];
		gdouble bmx[3];

		memcpy (bmn, mn, sizeof bmn);
		memcpy (bmx, mx, sizeof bmx);
		move_box (&g, bmn, bmx, m, hit);

		/* --- step-up: blocked sideways on the ground; try raised --- */
		if (step_height > 0.0 && was_grounded && (hit[0] || hit[2]))
		{
			gdouble  smn[3];
			gdouble  smx[3];
			gdouble  up[3];
			gdouble  side[3];
			gdouble  down[3];
			gboolean shit[3];
			gdouble  plain;
			gdouble  raised;

			up[0] = 0.0;
			up[1] = step_height / s;
			up[2] = 0.0;
			side[0] = m[0];
			side[1] = 0.0;
			side[2] = m[2];
			memcpy (smn, mn, sizeof smn);
			memcpy (smx, mx, sizeof smx);
			move_box (&g, smn, smx, up, shit);
			move_box (&g, smn, smx, side, shit);
			down[0] = 0.0;
			down[1] = -(smn[1] - mn[1]) + MIN (m[1], 0.0);
			down[2] = 0.0;
			move_box (&g, smn, smx, down, shit);
			/* compare displacements, not positions: both are small even
			 * far from the origin */
			plain = (bmn[0] - mn[0]) * (bmn[0] - mn[0]) + (bmn[2] - mn[2]) * (bmn[2] - mn[2]);
			raised = (smn[0] - mn[0]) * (smn[0] - mn[0]) + (smn[2] - mn[2]) * (smn[2] - mn[2]);
			if (raised > plain + 1e-6)
			{
				memcpy (bmn, smn, sizeof bmn);
				memcpy (bmx, smx, sizeof bmx);
				hit[0] = (fabs (smn[0] - mn[0] - m[0]) > 1e-4);
				hit[2] = (fabs (smn[2] - mn[2] - m[2]) > 1e-4);
				out->stepped = smn[1] > mn[1] + 1e-4;
			}
		}
		memcpy (mn, bmn, sizeof mn);
		memcpy (mx, bmx, sizeof mx);
	}

	/* --- result --- */
	out->position[0] = (mn[0] + mx[0]) * 0.5 * s;
	out->position[1] = mn[1] * s;
	out->position[2] = (mn[2] + mx[2]) * 0.5 * s;
	out->hit_x = hit[0];
	out->hit_y = hit[1];
	out->hit_z = hit[2];
	{
		gdouble pmn[3] = { mn[0], mn[1] - 2.0 * MOVE_GAP, mn[2] };
		gdouble pmx[3] = { mx[0], mn[1], mx[2] };

		out->grounded = !box_clear (&g, pmn, pmx);
	}
}

void
lrg_voxel_world_move_aabb (LrgVoxelWorld *world,
                           const gfloat  *feet,
                           gfloat         half_width,
                           gfloat         height,
                           const gfloat  *motion,
                           gfloat         step_height,
                           LrgVoxelMove  *out)
{
	LrgVoxelMoveD r;
	gdouble       f[3];
	gdouble       m[3];
	guint         a;

	g_return_if_fail (LRG_IS_VOXEL_WORLD (world));
	g_return_if_fail (feet != NULL && motion != NULL && out != NULL);
	g_return_if_fail (half_width > 0.0f && height > 0.0f);

	/* the double mover does the work; floats only at the edges */
	for (a = 0; a < 3; a++)
	{
		f[a] = (gdouble) feet[a];
		m[a] = (gdouble) motion[a];
	}
	lrg_voxel_world_move_aabb_d (world, f, (gdouble) half_width, (gdouble) height, m,
	                             (gdouble) step_height, &r);
	for (a = 0; a < 3; a++)
		out->position[a] = (gfloat) r.position[a];
	out->grounded = r.grounded;
	out->hit_x = r.hit_x;
	out->hit_y = r.hit_y;
	out->hit_z = r.hit_z;
	out->stepped = r.stepped;
}

gboolean
lrg_voxel_world_box_is_clear_d (LrgVoxelWorld *world,
                                const gdouble *feet,
                                gdouble        half_width,
                                gdouble        height)
{
	g_autofree guint8 *table = NULL;
	Grid    g;
	gdouble mn[3];
	gdouble mx[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), FALSE);
	g_return_val_if_fail (feet != NULL, FALSE);

	table = collidable_table (world, &g.n);
	g.world = world;
	g.table = table;
	feet_to_box (feet, half_width, height, (gdouble) lrg_voxel_world_get_voxel_size (world), mn, mx);
	return box_clear (&g, mn, mx);
}

gboolean
lrg_voxel_world_box_is_clear (LrgVoxelWorld *world,
                              const gfloat  *feet,
                              gfloat         half_width,
                              gfloat         height)
{
	gdouble f[3];

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), FALSE);
	g_return_val_if_fail (feet != NULL, FALSE);

	f[0] = (gdouble) feet[0];
	f[1] = (gdouble) feet[1];
	f[2] = (gdouble) feet[2];
	return lrg_voxel_world_box_is_clear_d (world, f, (gdouble) half_width, (gdouble) height);
}

/* ==========================================================================
 * LrgVoxelCollider
 * ========================================================================== */

typedef struct
{
	LrgCollisionMesh *mesh;
	guint             instance;
	guint             body;
	gboolean          has_body;
	guint             triangles;
	GBytes           *geometry;   /* immediate mode (and a queued collider that keeps its
	                               * bodies, see collider_keep()): the triangles the mesh
	                               * and the body were made from (nine floats each), to
	                               * tell a rebuild that changes nothing; NULL otherwise */
} ChunkCollision;

/* Stamp:
 * Immediate mode: what a chunk's collision surface was last built from,
 * the content revisions of the chunk and of its six neighbours (whose
 * border cells decide its border faces). While they stand, building it
 * again gives the same triangles. A stamp is dropped when one of the
 * seven chunks is loaded, replaced or unloaded (a new chunk object
 * starts its revisions anew) and when everything is queued. */
typedef struct
{
	guint64 revision[7];
	guint8  present[7];
} Stamp;

enum
{
	PROP_0,
	PROP_IMMEDIATE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

struct _LrgVoxelCollider
{
	GObject           parent_instance;

	LrgVoxelWorld    *world;
	LrgCollisionMesh *scene;
	LrgDynamicsWorld *dynamics;
	GHashTable       *chunks;    /* gint64 key -> ChunkCollision */
	GHashTable       *pending;   /* gint64 key set */
	GHashTable       *stamps;    /* immediate mode or @keep: gint64 key -> Stamp */
	gboolean          immediate;
	gboolean          keep;      /* queued mode: bodies are replaced only when their triangles
	                              * changed, as in immediate mode; set for good by the first
	                              * snapshot that needs this collider's bodies current
	                              * (collider_keep()) */
	gboolean          flushing;  /* inside flush(): a change reported now is only queued */
	gulong            sig_changed;
	gulong            sig_loaded;
	gulong            sig_unloaded;
};

G_DEFINE_FINAL_TYPE (LrgVoxelCollider, lrg_voxel_collider, G_TYPE_OBJECT)

static void
chunk_collision_free (gpointer data)
{
	ChunkCollision *c = data;

	g_clear_object (&c->mesh);
	g_clear_pointer (&c->geometry, g_bytes_unref);
	g_free (c);
}

/* ==========================================================================
 * Who collides for a dynamics world
 *
 * The colliders that keep bodies in a dynamics world are listed on that
 * world (object data, unowned pointers: a collider takes itself off the
 * list before it lets go of the world), so that library code that holds
 * the dynamics world and the voxel world can find a chunk's body
 * (lrg_voxel_collider_find_chunk_body(), immediate-mode colliders only,
 * and lrg_voxel_collider_find_queued_chunk_body()) and bring queued
 * colliders up to date (lrg_voxel_collider_prepare_snapshot()).
 * ========================================================================== */

static GQuark
registry_quark (void)
{
	return g_quark_from_static_string ("lrg-voxel-collider-list");
}

/* registry_sync:
 * On the list exactly while the collider has a dynamics world. Call
 * before the dynamics world is let go (@leaving) and after it was set. */
static void
registry_sync (LrgVoxelCollider *self,
               gboolean          leaving)
{
	GPtrArray *list;

	if (self->dynamics == NULL)
		return;
	list = g_object_get_qdata (G_OBJECT (self->dynamics), registry_quark ());
	if (list != NULL)
		g_ptr_array_remove (list, self);
	if (leaving)
		return;
	if (list == NULL)
	{
		list = g_ptr_array_new ();
		g_object_set_qdata_full (G_OBJECT (self->dynamics), registry_quark (), list,
		                         (GDestroyNotify) g_ptr_array_unref);
	}
	g_ptr_array_add (list, self);
}

gboolean
lrg_voxel_collider_find_chunk_body (LrgDynamicsWorld *dynamics,
                                    LrgVoxelWorld    *world,
                                    gint64            key,
                                    guint            *body)
{
	GPtrArray *list;
	gboolean   found = FALSE;
	guint      i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (dynamics), FALSE);
	g_return_val_if_fail (body != NULL, FALSE);

	list = g_object_get_qdata (G_OBJECT (dynamics), registry_quark ());
	for (i = 0; list != NULL && i < list->len; i++)
	{
		LrgVoxelCollider *self = g_ptr_array_index (list, i);
		ChunkCollision   *c;

		if (self->world != world || !self->immediate)
			continue;
		c = g_hash_table_lookup (self->chunks, &key);
		if (c == NULL || !c->has_body)
			continue;
		if (found)
			return FALSE;
		found = TRUE;
		*body = c->body;
	}
	return found;
}

gboolean
lrg_voxel_collider_find_queued_chunk_body (LrgDynamicsWorld *dynamics,
                                           LrgVoxelWorld    *world,
                                           gint64            key,
                                           guint            *body)
{
	GPtrArray *list;
	gboolean   found = FALSE;
	guint      i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (dynamics), FALSE);
	g_return_val_if_fail (body != NULL, FALSE);

	list = g_object_get_qdata (G_OBJECT (dynamics), registry_quark ());
	for (i = 0; list != NULL && i < list->len; i++)
	{
		LrgVoxelCollider *self = g_ptr_array_index (list, i);
		ChunkCollision   *c;

		/* only a queued collider that was brought up to date and keeps
		 * its bodies: before that its bodies say nothing about the
		 * voxels */
		if (self->world != world || self->immediate || !self->keep)
			continue;
		c = g_hash_table_lookup (self->chunks, &key);
		if (c == NULL || !c->has_body)
			continue;
		if (found)
			return FALSE;
		found = TRUE;
		*body = c->body;
	}
	return found;
}

static const gint neighbour_offsets[7][3] = {
	{ 0, 0, 0 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }
};

/* stamp_read:
 * The revisions a chunk's collision surface depends on, as they are now. */
static void
stamp_read (LrgVoxelCollider *self,
            gint64            key,
            Stamp            *stamp)
{
	gint  c[3];
	guint i;

	memset (stamp, 0, sizeof (*stamp));
	lrg_voxel_chunk_key_unpack (key, &c[0], &c[1], &c[2]);
	for (i = 0; i < 7; i++)
	{
		LrgVoxelChunk *chunk = lrg_voxel_world_get_chunk (self->world, c[0] + neighbour_offsets[i][0],
		                                                  c[1] + neighbour_offsets[i][1], c[2] + neighbour_offsets[i][2]);

		if (chunk == NULL)
			continue;
		stamp->present[i] = 1;
		stamp->revision[i] = lrg_voxel_chunk_get_revision (chunk);
	}
}

/* stamps_forget:
 * A chunk was loaded, replaced or unloaded: the stamps that name it (its
 * own and its six neighbours') say nothing any more. */
static void
stamps_forget (LrgVoxelCollider *self,
               gint              cx,
               gint              cy,
               gint              cz)
{
	guint i;

	for (i = 0; i < 7; i++)
	{
		gint64 key = lrg_voxel_chunk_key (cx + neighbour_offsets[i][0], cy + neighbour_offsets[i][1],
		                                  cz + neighbour_offsets[i][2]);

		g_hash_table_remove (self->stamps, &key);
	}
}

/* drop_chunk:
 * Removes a chunk's instance and body. */
static void
drop_chunk (LrgVoxelCollider *self,
            gint64            key)
{
	ChunkCollision *c = g_hash_table_lookup (self->chunks, &key);

	if (c == NULL)
		return;
	lrg_collision_mesh_remove_instance (self->scene, c->instance);
	if (c->has_body && self->dynamics != NULL)
		lrg_dynamics_world_remove_body (self->dynamics, c->body, NULL);
	g_hash_table_remove (self->chunks, &key);
}

/* queue:
 * Marks a chunk for rebuilding. */
static void
queue (LrgVoxelCollider *self,
       gint              cx,
       gint              cy,
       gint              cz)
{
	gint64 *k = g_new (gint64, 1);

	*k = lrg_voxel_chunk_key (cx, cy, cz);
	g_hash_table_add (self->pending, k);
}

/* queue_with_neighbours:
 * A chunk and the six whose border faces depend on it. */
static void
queue_with_neighbours (LrgVoxelCollider *self,
                       gint              cx,
                       gint              cy,
                       gint              cz)
{
	queue (self, cx, cy, cz);
	queue (self, cx - 1, cy, cz);
	queue (self, cx + 1, cy, cz);
	queue (self, cx, cy - 1, cz);
	queue (self, cx, cy + 1, cz);
	queue (self, cx, cy, cz - 1);
	queue (self, cx, cy, cz + 1);
}

static void flush (LrgVoxelCollider *self);

static void
on_chunk_changed (LrgVoxelWorld    *world,
                  gint              cx,
                  gint              cy,
                  gint              cz,
                  LrgVoxelCollider *self)
{
	queue_with_neighbours (self, cx, cy, cz);
	flush (self);
}

static void
on_chunk_loaded (LrgVoxelWorld    *world,
                 gint              cx,
                 gint              cy,
                 gint              cz,
                 LrgVoxelCollider *self)
{
	/* another chunk object stands there now */
	stamps_forget (self, cx, cy, cz);
	queue_with_neighbours (self, cx, cy, cz);
	flush (self);
}

static void
on_chunk_unloaded (LrgVoxelWorld    *world,
                   gint              cx,
                   gint              cy,
                   gint              cz,
                   LrgVoxelCollider *self)
{
	/* neighbours now face an unloaded chunk; this one is dropped by update */
	stamps_forget (self, cx, cy, cz);
	queue_with_neighbours (self, cx, cy, cz);
	flush (self);
}

static void
lrg_voxel_collider_dispose (GObject *object)
{
	LrgVoxelCollider *self = LRG_VOXEL_COLLIDER (object);

	if (self->world != NULL)
	{
		g_clear_signal_handler (&self->sig_changed, self->world);
		g_clear_signal_handler (&self->sig_loaded, self->world);
		g_clear_signal_handler (&self->sig_unloaded, self->world);
	}
	registry_sync (self, TRUE);
	if (self->chunks != NULL && self->dynamics != NULL)
	{
		GHashTableIter it;
		gpointer       value;

		g_hash_table_iter_init (&it, self->chunks);
		while (g_hash_table_iter_next (&it, NULL, &value))
		{
			ChunkCollision *c = value;

			if (c->has_body)
				lrg_dynamics_world_remove_body (self->dynamics, c->body, NULL);
			c->has_body = FALSE;
		}
	}
	g_clear_object (&self->dynamics);
	g_clear_object (&self->world);

	G_OBJECT_CLASS (lrg_voxel_collider_parent_class)->dispose (object);
}

static void
lrg_voxel_collider_finalize (GObject *object)
{
	LrgVoxelCollider *self = LRG_VOXEL_COLLIDER (object);

	g_hash_table_unref (self->chunks);
	g_hash_table_unref (self->pending);
	g_hash_table_unref (self->stamps);
	g_clear_object (&self->scene);

	G_OBJECT_CLASS (lrg_voxel_collider_parent_class)->finalize (object);
}

static void
lrg_voxel_collider_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
	LrgVoxelCollider *self = LRG_VOXEL_COLLIDER (object);

	switch (prop_id)
	{
	case PROP_IMMEDIATE:
		lrg_voxel_collider_set_immediate (self, g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_voxel_collider_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
	LrgVoxelCollider *self = LRG_VOXEL_COLLIDER (object);

	switch (prop_id)
	{
	case PROP_IMMEDIATE:
		g_value_set_boolean (value, self->immediate);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_voxel_collider_class_init (LrgVoxelColliderClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = lrg_voxel_collider_dispose;
	object_class->finalize = lrg_voxel_collider_finalize;
	object_class->set_property = lrg_voxel_collider_set_property;
	object_class->get_property = lrg_voxel_collider_get_property;

	/**
	 * LrgVoxelCollider:immediate:
	 *
	 * Whether a changed, loaded or unloaded chunk (and its six
	 * neighbours) is rebuilt at once, inside the world's notification,
	 * instead of waiting for lrg_voxel_collider_update(). See
	 * lrg_voxel_collider_set_immediate().
	 *
	 * Since: 0.24
	 */
	properties[PROP_IMMEDIATE] =
		g_param_spec_boolean ("immediate", NULL, NULL, FALSE,
		                      G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_voxel_collider_init (LrgVoxelCollider *self)
{
	self->scene = lrg_collision_mesh_new ();
	self->chunks = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, chunk_collision_free);
	self->pending = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	self->stamps = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
}

/* queue_all:
 * Every loaded chunk and every chunk with geometry. */
static void
queue_all (LrgVoxelCollider *self)
{
	g_autoptr(GArray) coords = lrg_voxel_world_get_chunk_coords (self->world);
	GHashTableIter    it;
	gpointer          key;
	guint i;

	/* everything is built again, whatever it was built from (the block
	 * registry's collidable flags are not in a stamp) */
	g_hash_table_remove_all (self->stamps);
	for (i = 0; i + 2 < coords->len; i += 3)
		queue (self, g_array_index (coords, gint, i), g_array_index (coords, gint, i + 1),
		       g_array_index (coords, gint, i + 2));
	g_hash_table_iter_init (&it, self->chunks);
	while (g_hash_table_iter_next (&it, &key, NULL))
	{
		gint64 *k = g_new (gint64, 1);

		*k = *(gint64 *) key;
		g_hash_table_add (self->pending, k);
	}
}

LrgVoxelCollider *
lrg_voxel_collider_new (LrgVoxelWorld *world)
{
	LrgVoxelCollider *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_COLLIDER, NULL);
	self->world = g_object_ref (world);
	self->sig_changed = g_signal_connect (world, "chunk-changed", G_CALLBACK (on_chunk_changed), self);
	self->sig_loaded = g_signal_connect (world, "chunk-loaded", G_CALLBACK (on_chunk_loaded), self);
	self->sig_unloaded = g_signal_connect (world, "chunk-unloaded", G_CALLBACK (on_chunk_unloaded), self);
	queue_all (self);
	return self;
}

LrgVoxelWorld *
lrg_voxel_collider_get_world (LrgVoxelCollider *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), NULL);
	return self->world;
}

LrgCollisionMesh *
lrg_voxel_collider_get_mesh (LrgVoxelCollider *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), NULL);
	return self->scene;
}

void
lrg_voxel_collider_set_dynamics (LrgVoxelCollider *self,
                                 LrgDynamicsWorld *dynamics)
{
	GHashTableIter it;
	gpointer       value;

	g_return_if_fail (LRG_IS_VOXEL_COLLIDER (self));
	g_return_if_fail (dynamics == NULL || LRG_IS_DYNAMICS_WORLD (dynamics));

	/* bodies in the old world go */
	registry_sync (self, TRUE);
	g_hash_table_iter_init (&it, self->chunks);
	while (g_hash_table_iter_next (&it, NULL, &value))
	{
		ChunkCollision *c = value;

		if (c->has_body && self->dynamics != NULL)
			lrg_dynamics_world_remove_body (self->dynamics, c->body, NULL);
		c->has_body = FALSE;
	}
	g_set_object (&self->dynamics, dynamics);
	registry_sync (self, FALSE);
	queue_all (self);
	flush (self);
}

LrgDynamicsWorld *
lrg_voxel_collider_get_dynamics (LrgVoxelCollider *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), NULL);
	return self->dynamics;
}

static gint
compare_keys (gconstpointer a,
              gconstpointer b)
{
	gint64 x = **(gint64 * const *) a;
	gint64 y = **(gint64 * const *) b;

	return (x > y) - (x < y);
}

/* rebuild:
 * One chunk's collision mesh, instance and body. */
static void
rebuild (LrgVoxelCollider *self,
         gint64            key)
{
	g_autoptr(GArray) tri = g_array_new (FALSE, FALSE, sizeof (gfloat));
	ChunkCollision   *c;
	gint   cx;
	gint   cy;
	gint   cz;
	guint  n;
	gfloat s = lrg_voxel_world_get_voxel_size (self->world);
	gfloat m[16];
	/* replace only what changed: immediate mode, and a queued collider
	 * after its first snapshot (collider_keep()) */
	gboolean tracked = self->immediate || self->keep;

	if (tracked)
	{
		/* Immediate mode replaces a chunk's instance and body exactly
		 * when its triangles changed. A body that is replaced drops the
		 * contacts on it and wakes what rests there, so replacing one
		 * for nothing would make what lies on the voxels depend on who
		 * reported a change and when: the lighting reports chunks whose
		 * light changed (at a moment its worker threads decide), an edit
		 * reports the six neighbours of its chunk. Two processes that
		 * hold the same voxels must hold the same bodies with the same
		 * history. First the cheap answer: nothing the surface is built
		 * from has changed since it was built. */
		Stamp  now;
		Stamp *stamp = g_hash_table_lookup (self->stamps, &key);

		stamp_read (self, key, &now);
		if (stamp != NULL && memcmp (stamp, &now, sizeof now) == 0)
			return;
		if (stamp == NULL)
		{
			gint64 *k = g_new (gint64, 1);

			*k = key;
			stamp = g_new (Stamp, 1);
			g_hash_table_insert (self->stamps, k, stamp);
		}
		*stamp = now;
	}
	lrg_voxel_chunk_key_unpack (key, &cx, &cy, &cz);
	n = lrg_voxel_world_build_collision_triangles (self->world, cx, cy, cz, TRUE, tri);
	c = g_hash_table_lookup (self->chunks, &key);
	if (tracked)
	{
		/* then the exact one: the same triangles (and a body where one
		 * is wanted) */
		if (c != NULL && c->geometry != NULL && c->triangles == n && c->has_body == (self->dynamics != NULL) &&
		    g_bytes_get_size (c->geometry) == (gsize) tri->len * sizeof (gfloat) &&
		    memcmp (g_bytes_get_data (c->geometry, NULL), tri->data, (gsize) tri->len * sizeof (gfloat)) == 0)
			return;
	}
	drop_chunk (self, key);
	if (n == 0)
		return;

	c = g_new0 (ChunkCollision, 1);
	c->mesh = lrg_collision_mesh_new ();
	c->triangles = n;
	if (tracked)
		c->geometry = g_bytes_new (tri->data, (gsize) tri->len * sizeof (gfloat));
	if (!lrg_collision_mesh_set_triangles (c->mesh, (const gfloat *) tri->data, tri->len, NULL, NULL))
	{
		chunk_collision_free (c);
		return;
	}
	memset (m, 0, sizeof m);
	m[0] = m[5] = m[10] = m[15] = 1.0f;
	m[12] = (gfloat) (cx * CS) * s;
	m[13] = (gfloat) (cy * CS) * s;
	m[14] = (gfloat) (cz * CS) * s;
	c->instance = lrg_collision_mesh_add_instance (self->scene, c->mesh, m, (guint64) key);

	/* the same triangles as a static body, indexed one-to-one */
	if (self->dynamics != NULL)
	{
		g_autoptr(LrgPhysicsShape) shape = NULL;
		g_autofree guint          *idx = g_new (guint, n * 3);
		guint i;

		for (i = 0; i < n * 3; i++)
			idx[i] = i;
		shape = lrg_physics_shape_new_triangle_mesh ((const gfloat *) tri->data, tri->len, idx, n * 3, NULL);
		if (shape != NULL &&
		    lrg_dynamics_world_add_body (self->dynamics, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, m + 12, NULL,
		                                 &c->body, NULL))
			c->has_body = TRUE;
	}
	{
		gint64 *k = g_new (gint64, 1);

		*k = key;
		g_hash_table_insert (self->chunks, k, c);
	}
}

/* flush:
 * Immediate mode: everything pending is rebuilt now. Called from the
 * world's notifications, so it runs wherever voxels are edited: it reads
 * the voxel world and never writes it (no notification can come out of
 * it), and what it changes is this collider's scene and its static
 * bodies. @flushing keeps a second call out all the same. */
static void
flush (LrgVoxelCollider *self)
{
	if (!self->immediate || self->flushing)
		return;
	self->flushing = TRUE;
	lrg_voxel_collider_update (self, 0);
	self->flushing = FALSE;
}

void
lrg_voxel_collider_set_immediate (LrgVoxelCollider *self,
                                  gboolean          immediate)
{
	GHashTableIter it;
	gpointer       value;

	g_return_if_fail (LRG_IS_VOXEL_COLLIDER (self));

	immediate = !!immediate;
	if (self->immediate == immediate)
		return;
	self->immediate = immediate;
	/* what was built in the other mode has nothing to compare with (or
	 * needs it no longer); a collider that keeps its bodies in queued
	 * mode too (collider_keep()) has its records in both and keeps them */
	if (!self->keep)
	{
		g_hash_table_remove_all (self->stamps);
		g_hash_table_iter_init (&it, self->chunks);
		while (g_hash_table_iter_next (&it, NULL, &value))
			g_clear_pointer (&((ChunkCollision *) value)->geometry, g_bytes_unref);
	}
	/* idle from now on: what waits is built */
	flush (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_IMMEDIATE]);
}

gboolean
lrg_voxel_collider_get_immediate (LrgVoxelCollider *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), FALSE);
	return self->immediate;
}

guint
lrg_voxel_collider_update (LrgVoxelCollider *self,
                           guint             max_chunks)
{
	g_autoptr(GPtrArray) keys = NULL;
	GHashTableIter it;
	gpointer       key;
	guint          done = 0;
	guint          i;

	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), 0);

	if (g_hash_table_size (self->pending) == 0)
		return 0;
	/* key order makes the work, and so the mesh, deterministic */
	keys = g_ptr_array_new ();
	g_hash_table_iter_init (&it, self->pending);
	while (g_hash_table_iter_next (&it, &key, NULL))
		g_ptr_array_add (keys, key);
	g_ptr_array_sort (keys, compare_keys);
	for (i = 0; i < keys->len && (max_chunks == 0 || done < max_chunks); i++)
	{
		gint64 k = *(gint64 *) g_ptr_array_index (keys, i);

		rebuild (self, k);
		g_hash_table_remove (self->pending, &k);
		done++;
	}
	return done;
}

/* collider_keep:
 * A queued collider is brought up to date for a snapshot and from now
 * on replaces a body only when its triangles changed.
 *
 * What is pending is rebuilt now, without a budget (the first time as
 * the queued mode always did: every pending chunk gets a new body).
 * Then, once, every chunk that was not pending gets the record a later
 * rebuild compares with: its triangles as they are built from the
 * voxels now, which are the triangles its body was made from (a change
 * since would have queued it). The body itself stays. */
static void
collider_keep (LrgVoxelCollider *self)
{
	GHashTableIter it;
	gpointer       k;
	gpointer       value;

	guint          waiting;

	if (self->immediate)
		return;
	/* A process that is in step with this one and takes no snapshot now
	 * rebuilds these chunks at its next update(): the same thing a
	 * moment later when it has no budget, later still when it has one.
	 * Worth a line for whoever wonders why two such hosts parted. */
	waiting = g_hash_table_size (self->pending);
	if (waiting > 0)
		lrg_debug (LRG_LOG_DOMAIN_VOXEL, "voxel collider: a snapshot rebuilds %u waiting chunk(s) now, ahead of update()",
		           waiting);
	if (self->keep)
	{
		lrg_voxel_collider_update (self, 0);
		return;
	}
	lrg_voxel_collider_update (self, 0);
	self->keep = TRUE;
	g_hash_table_iter_init (&it, self->chunks);
	while (g_hash_table_iter_next (&it, &k, &value))
	{
		g_autoptr(GArray) tri = g_array_new (FALSE, FALSE, sizeof (gfloat));
		ChunkCollision   *c = value;
		gint64            key = *(gint64 *) k;
		Stamp            *stamp;
		gint64           *stamp_key;
		gint              cx;
		gint              cy;
		gint              cz;

		lrg_voxel_chunk_key_unpack (key, &cx, &cy, &cz);
		/* not what the body was made from (a block's collidable flag
		 * changed and nobody called rebuild_all()): no record, the next
		 * report replaces the body */
		if (lrg_voxel_world_build_collision_triangles (self->world, cx, cy, cz, TRUE, tri) != c->triangles)
			continue;
		g_clear_pointer (&c->geometry, g_bytes_unref);
		c->geometry = g_bytes_new (tri->data, (gsize) tri->len * sizeof (gfloat));
		stamp = g_new (Stamp, 1);
		stamp_read (self, key, stamp);
		stamp_key = g_new (gint64, 1);
		*stamp_key = key;
		g_hash_table_insert (self->stamps, stamp_key, stamp);
	}
}

LrgVoxelColliderBodies
lrg_voxel_collider_prepare_snapshot (LrgDynamicsWorld *dynamics,
                                     LrgVoxelWorld    *world,
                                     gboolean          flush_queued)
{
	LrgVoxelColliderBodies  mode = LRG_VOXEL_COLLIDER_BODIES_NONE;
	GPtrArray              *list;
	guint                   i;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (dynamics), LRG_VOXEL_COLLIDER_BODIES_NONE);

	list = g_object_get_qdata (G_OBJECT (dynamics), registry_quark ());
	for (i = 0; list != NULL && i < list->len; i++)
	{
		LrgVoxelCollider *self = g_ptr_array_index (list, i);

		if (self->world != world)
			continue;
		if (self->immediate)
		{
			if (mode == LRG_VOXEL_COLLIDER_BODIES_NONE)
				mode = LRG_VOXEL_COLLIDER_BODIES_IMMEDIATE;
			continue;
		}
		mode = LRG_VOXEL_COLLIDER_BODIES_QUEUED;
		if (flush_queued)
			collider_keep (self);
	}
	return mode;
}

void
lrg_voxel_collider_rebuild_all (LrgVoxelCollider *self)
{
	g_return_if_fail (LRG_IS_VOXEL_COLLIDER (self));
	queue_all (self);
	lrg_voxel_collider_update (self, 0);
}

gboolean
lrg_voxel_collider_is_idle (LrgVoxelCollider *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), TRUE);
	return g_hash_table_size (self->pending) == 0;
}

guint
lrg_voxel_collider_get_chunk_count (LrgVoxelCollider *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), 0);
	return g_hash_table_size (self->chunks);
}

guint
lrg_voxel_collider_get_triangle_count (LrgVoxelCollider *self)
{
	GHashTableIter it;
	gpointer       value;
	guint          n = 0;

	g_return_val_if_fail (LRG_IS_VOXEL_COLLIDER (self), 0);
	g_hash_table_iter_init (&it, self->chunks);
	while (g_hash_table_iter_next (&it, NULL, &value))
		n += ((ChunkCollision *) value)->triangles;
	return n;
}
