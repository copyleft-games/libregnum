/* lrg-voxel-nav.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel navigation: grid A* and nav poly mesh input.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-nav.h"
#include "lrg-voxel-physics.h"
#include "lrg-voxel-private.h"
#include "../lrg-log.h"

guint
lrg_voxel_world_add_to_nav_poly_mesh (LrgVoxelWorld  *world,
                                      LrgNavPolyMesh *mesh,
                                      gint            cx0,
                                      gint            cy0,
                                      gint            cz0,
                                      gint            cx1,
                                      gint            cy1,
                                      gint            cz1)
{
	g_autoptr(GArray) tri = g_array_new (FALSE, FALSE, sizeof (gfloat));
	gint  cx;
	gint  cy;
	gint  cz;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), 0);
	g_return_val_if_fail (LRG_IS_NAV_POLY_MESH (mesh), 0);

	for (cz = cz0; cz <= cz1; cz++)
		for (cy = cy0; cy <= cy1; cy++)
			for (cx = cx0; cx <= cx1; cx++)
				n += lrg_voxel_world_build_collision_triangles (world, cx, cy, cz, FALSE, tri);
	if (tri->len > 0)
		lrg_nav_poly_mesh_add_triangles (mesh, (const gfloat *) tri->data, tri->len, TRUE);
	return n;
}

/* ==========================================================================
 * Pathfinder
 * ========================================================================== */

typedef struct
{
	gint   c[3];
	gfloat g;
	gint   parent;
	gboolean closed;
} Node;

typedef struct
{
	gfloat f;
	gfloat g;
	gint64 key;
	gint   node;
} HeapItem;

struct _LrgVoxelPathfinder
{
	GObject        parent_instance;

	LrgVoxelWorld *world;
	guint          height;
	guint          step;
	guint          drop;
	guint          max_nodes;
	guint          last_expanded;

	/* per search */
	guint8        *table;
	guint          table_n;
};

G_DEFINE_FINAL_TYPE (LrgVoxelPathfinder, lrg_voxel_pathfinder, G_TYPE_OBJECT)

static void
lrg_voxel_pathfinder_finalize (GObject *object)
{
	LrgVoxelPathfinder *self = LRG_VOXEL_PATHFINDER (object);

	g_clear_object (&self->world);
	g_free (self->table);

	G_OBJECT_CLASS (lrg_voxel_pathfinder_parent_class)->finalize (object);
}

static void
lrg_voxel_pathfinder_class_init (LrgVoxelPathfinderClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_pathfinder_finalize;
}

static void
lrg_voxel_pathfinder_init (LrgVoxelPathfinder *self)
{
	self->height = 2;
	self->step = 1;
	self->drop = 3;
	self->max_nodes = 100000;
}

LrgVoxelPathfinder *
lrg_voxel_pathfinder_new (LrgVoxelWorld *world)
{
	LrgVoxelPathfinder *self;

	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_PATHFINDER, NULL);
	self->world = g_object_ref (world);
	return self;
}

void
lrg_voxel_pathfinder_set_agent (LrgVoxelPathfinder *self,
                                guint               height,
                                guint               step,
                                guint               drop)
{
	g_return_if_fail (LRG_IS_VOXEL_PATHFINDER (self));
	self->height = CLAMP (height, 1, 64);
	self->step = MIN (step, 64u);
	self->drop = MIN (drop, 256u);
}

void
lrg_voxel_pathfinder_set_max_nodes (LrgVoxelPathfinder *self,
                                    guint               max_nodes)
{
	g_return_if_fail (LRG_IS_VOXEL_PATHFINDER (self));
	self->max_nodes = MAX (max_nodes, 16u);
}

guint
lrg_voxel_pathfinder_get_last_expanded (LrgVoxelPathfinder *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_PATHFINDER (self), 0);
	return self->last_expanded;
}

/* refresh_table:
 * The registry's collidable flags, read once per search. */
static void
refresh_table (LrgVoxelPathfinder *self)
{
	const LrgVoxelBlockEntry *e;
	guint n = 0;
	guint i;

	e = lrg_voxel_block_registry_peek_entries (lrg_voxel_world_get_registry (self->world), &n);
	g_free (self->table);
	self->table = g_new0 (guint8, MAX (n, 1u));
	for (i = 1; i < n; i++)
		self->table[i] = e[i].collidable ? 1 : 0;
	self->table_n = n;
}

static inline gboolean
solid (LrgVoxelPathfinder *self,
       gint                x,
       gint                y,
       gint                z)
{
	guint16 id = lrg_voxel_world_get_voxel (self->world, x, y, z);

	return id != 0 && id < self->table_n && self->table[id];
}

/* column_clear:
 * Whether cells y0..y1 of column (x, z) hold no collidable block. */
static gboolean
column_clear (LrgVoxelPathfinder *self,
              gint                x,
              gint                y0,
              gint                y1,
              gint                z)
{
	gint y;

	for (y = y0; y <= y1; y++)
		if (solid (self, x, y, z))
			return FALSE;
	return TRUE;
}

static gboolean
standable (LrgVoxelPathfinder *self,
           gint                x,
           gint                y,
           gint                z)
{
	return solid (self, x, y - 1, z) && column_clear (self, x, y, y + (gint) self->height - 1, z);
}

gboolean
lrg_voxel_pathfinder_is_standable (LrgVoxelPathfinder *self,
                                   gint                x,
                                   gint                y,
                                   gint                z)
{
	g_return_val_if_fail (LRG_IS_VOXEL_PATHFINDER (self), FALSE);
	refresh_table (self);
	return standable (self, x, y, z);
}

/* settle:
 * The cell itself when standable, else the first standable one below
 * within the drop; FALSE when there is none. */
static gboolean
settle (LrgVoxelPathfinder *self,
        const gint         *in,
        gint               *out)
{
	gint d;

	for (d = 0; d <= (gint) self->drop; d++)
		if (standable (self, in[0], in[1] - d, in[2]))
		{
			out[0] = in[0];
			out[1] = in[1] - d;
			out[2] = in[2];
			return TRUE;
		}
	return FALSE;
}

static inline gint64
pack (gint x,
      gint y,
      gint z)
{
	return lrg_voxel_chunk_key (x, y, z);
}

/* heap_less:
 * Lower f first; then higher g (deeper), then lower key. */
static gboolean
heap_less (const HeapItem *a,
           const HeapItem *b)
{
	if (a->f != b->f)
		return a->f < b->f;
	if (a->g != b->g)
		return a->g > b->g;
	return a->key < b->key;
}

static void
heap_push (GArray   *h,
           HeapItem  item)
{
	guint i;

	g_array_append_val (h, item);
	i = h->len - 1;
	while (i > 0)
	{
		guint     p = (i - 1) / 2;
		HeapItem *pi = &g_array_index (h, HeapItem, p);
		HeapItem *ii = &g_array_index (h, HeapItem, i);
		HeapItem  t;

		if (!heap_less (ii, pi))
			break;
		t = *pi;
		*pi = *ii;
		*ii = t;
		i = p;
	}
}

static HeapItem
heap_pop (GArray *h)
{
	HeapItem top = g_array_index (h, HeapItem, 0);
	guint    i = 0;

	g_array_index (h, HeapItem, 0) = g_array_index (h, HeapItem, h->len - 1);
	g_array_set_size (h, h->len - 1);
	for (;;)
	{
		guint l = i * 2 + 1;
		guint r = l + 1;
		guint m = i;
		HeapItem t;

		if (l < h->len && heap_less (&g_array_index (h, HeapItem, l), &g_array_index (h, HeapItem, m)))
			m = l;
		if (r < h->len && heap_less (&g_array_index (h, HeapItem, r), &g_array_index (h, HeapItem, m)))
			m = r;
		if (m == i)
			break;
		t = g_array_index (h, HeapItem, i);
		g_array_index (h, HeapItem, i) = g_array_index (h, HeapItem, m);
		g_array_index (h, HeapItem, m) = t;
		i = m;
	}
	return top;
}

static gfloat
octile (const gint *a,
        const gint *b)
{
	gfloat dx = (gfloat) ABS (a[0] - b[0]);
	gfloat dz = (gfloat) ABS (a[2] - b[2]);

	return (dx + dz) + (G_SQRT2 - 2.0f) * MIN (dx, dz);
}

/* move_to:
 * The cell a move from @c into column (c + dx, c + dz) lands on, or
 * FALSE when none is reachable. */
static gboolean
move_to (LrgVoxelPathfinder *self,
         const gint         *c,
         gint                dx,
         gint                dz,
         gint               *out)
{
	gint nx = c[0] + dx;
	gint nz = c[2] + dz;
	gint h = (gint) self->height;
	gint ny;

	for (ny = c[1] + (gint) self->step; ny >= c[1] - (gint) self->drop; ny--)
	{
		gint top;

		if (!standable (self, nx, ny, nz))
			continue;
		/* climbing: headroom over the current column up to the new top */
		if (ny > c[1] && !column_clear (self, c[0], c[1] + h, ny + h - 1, c[2]))
			continue;
		/* dropping: the target column is open from the feet to our head */
		if (ny < c[1] && !column_clear (self, nx, ny + h, c[1] + h - 1, nz))
			continue;
		/* diagonals squeeze past both side columns at the higher level */
		top = MAX (ny, c[1]);
		if (dx != 0 && dz != 0 &&
		    (!column_clear (self, c[0] + dx, top, top + h - 1, c[2]) ||
		     !column_clear (self, c[0], top, top + h - 1, c[2] + dz)))
			return FALSE;
		out[0] = nx;
		out[1] = ny;
		out[2] = nz;
		return TRUE;
	}
	return FALSE;
}

GArray *
lrg_voxel_pathfinder_find_path (LrgVoxelPathfinder  *self,
                                const gint          *start,
                                const gint          *goal,
                                GError             **error)
{
	static const gint dirs[8][2] = {
		{ 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 }
	};
	g_autoptr(GArray)     nodes = NULL;
	g_autoptr(GArray)     heap = NULL;
	g_autoptr(GHashTable) index = NULL;
	GArray *path;
	gint    s[3];
	gint    t[3];
	gint    found = -1;

	g_return_val_if_fail (LRG_IS_VOXEL_PATHFINDER (self), NULL);
	g_return_val_if_fail (start != NULL && goal != NULL, NULL);

	refresh_table (self);
	self->last_expanded = 0;
	if (!settle (self, start, s) || !settle (self, goal, t))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "voxel path: no standable cell at the %s", settle (self, start, s) ? "goal" : "start");
		return NULL;
	}

	nodes = g_array_new (FALSE, FALSE, sizeof (Node));
	heap = g_array_new (FALSE, FALSE, sizeof (HeapItem));
	index = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	{
		Node      n;
		HeapItem  h;
		gint64   *k = g_new (gint64, 1);

		memcpy (n.c, s, sizeof n.c);
		n.g = 0.0f;
		n.parent = -1;
		n.closed = FALSE;
		g_array_append_val (nodes, n);
		*k = pack (s[0], s[1], s[2]);
		g_hash_table_insert (index, k, GINT_TO_POINTER (1));
		h.f = octile (s, t);
		h.g = 0.0f;
		h.key = *k;
		h.node = 0;
		heap_push (heap, h);
	}

	while (heap->len > 0)
	{
		HeapItem cur = heap_pop (heap);
		Node    *cn = &g_array_index (nodes, Node, cur.node);
		gint     c[3];
		gfloat   cg;
		guint    d;

		if (cn->closed || cur.g > cn->g)
			continue;
		cn->closed = TRUE;
		if (cn->c[0] == t[0] && cn->c[1] == t[1] && cn->c[2] == t[2])
		{
			found = cur.node;
			break;
		}
		if (++self->last_expanded >= self->max_nodes)
			break;
		memcpy (c, cn->c, sizeof c);
		cg = cn->g;
		for (d = 0; d < 8; d++)
		{
			gint     n[3];
			gfloat   cost;
			gint64   key;
			gpointer slot;

			if (!move_to (self, c, dirs[d][0], dirs[d][1], n))
				continue;
			cost = (d < 4) ? 1.0f : G_SQRT2;
			if (n[1] > c[1])
				cost += 0.5f * (gfloat) (n[1] - c[1]);
			else
				cost += 0.25f * (gfloat) (c[1] - n[1]);
			key = pack (n[0], n[1], n[2]);
			slot = g_hash_table_lookup (index, &key);
			if (slot == NULL)
			{
				Node      nn;
				gint64   *k = g_new (gint64, 1);

				memcpy (nn.c, n, sizeof nn.c);
				nn.g = cg + cost;
				nn.parent = cur.node;
				nn.closed = FALSE;
				g_array_append_val (nodes, nn);
				*k = key;
				g_hash_table_insert (index, k, GINT_TO_POINTER ((gint) nodes->len));
			}
			else
			{
				Node *on = &g_array_index (nodes, Node, GPOINTER_TO_INT (slot) - 1);

				if (on->closed || on->g <= cg + cost)
					continue;
				on->g = cg + cost;
				on->parent = cur.node;
			}
			{
				gint      ni = GPOINTER_TO_INT (g_hash_table_lookup (index, &key)) - 1;
				Node     *np = &g_array_index (nodes, Node, ni);
				HeapItem  h;

				h.g = np->g;
				h.f = np->g + octile (n, t);
				h.key = key;
				h.node = ni;
				heap_push (heap, h);
			}
		}
	}

	if (found < 0)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_FAILED,
		             "voxel path: no path within %u cells", self->max_nodes);
		return NULL;
	}

	/* walk back from the goal, then reverse */
	path = g_array_new (FALSE, FALSE, sizeof (gint));
	{
		gint i = found;

		while (i >= 0)
		{
			Node *n = &g_array_index (nodes, Node, i);

			g_array_append_vals (path, n->c, 3);
			i = n->parent;
		}
	}
	{
		guint a = 0;
		guint b = path->len / 3;

		while (b > a + 1)
		{
			gint tmp[3];

			b--;
			memcpy (tmp, &g_array_index (path, gint, a * 3), sizeof tmp);
			memcpy (&g_array_index (path, gint, a * 3), &g_array_index (path, gint, b * 3), sizeof tmp);
			memcpy (&g_array_index (path, gint, b * 3), tmp, sizeof tmp);
			a++;
		}
	}
	return path;
}
