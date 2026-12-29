/* lrg-bake-bvh.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBakeBvh: a binned-SAH triangle BVH for the lightmap baker's CPU
 * ray tracer.  See the header for the overview.
 *
 * Layout
 *   nodes[]  32-byte nodes.  An interior node stores the index of its
 *            first child (the second is first + 1) and count 0; a leaf
 *            stores the first triangle of its run and the run length.
 *   tris[]   9 floats per triangle in leaf order: v0, edge1 = v1 - v0,
 *            edge2 = v2 - v0 (what Moller-Trumbore needs, nothing else).
 *   ids[]    the caller's triangle index of each reordered triangle.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-bake-bvh-private.h"

/* bins per axis of the SAH sweep */
#define BVH_BINS       (16)
#define BVH_ASIDE      (6000u)     /* triangles from which a half is built by another thread */
#define BVH_MOST_ASIDE (4u)        /* levels of that */
/* relative cost of a node visit against a triangle test */
#define BVH_TRAVERSAL_COST (1.0f)

struct _LrgBakeBvh
{
	GObject  parent_instance;

	BvhNode *nodes;
	guint    n_nodes;
	gfloat  *tris;       /* 9 floats per triangle, leaf order */
	guint   *ids;        /* caller triangle index per leaf-order triangle */
	guint    n_tris;
};

G_DEFINE_FINAL_TYPE (LrgBakeBvh, lrg_bake_bvh, G_TYPE_OBJECT)

/* ==========================================================================
 * LrgBakeHit (boxed)
 * ========================================================================== */

LrgBakeHit *
lrg_bake_hit_copy (const LrgBakeHit *hit)
{
	g_return_val_if_fail (hit != NULL, NULL);

	return (LrgBakeHit *)g_memdup2 (hit, sizeof (LrgBakeHit));
}

void
lrg_bake_hit_free (LrgBakeHit *hit)
{
	g_free (hit);
}

G_DEFINE_BOXED_TYPE (LrgBakeHit, lrg_bake_hit, lrg_bake_hit_copy, lrg_bake_hit_free)

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_bake_bvh_clear (LrgBakeBvh *self)
{
	g_clear_pointer (&self->nodes, g_free);
	g_clear_pointer (&self->tris, g_free);
	g_clear_pointer (&self->ids, g_free);
	self->n_nodes = 0;
	self->n_tris = 0;
}

static void
lrg_bake_bvh_finalize (GObject *object)
{
	lrg_bake_bvh_clear (LRG_BAKE_BVH (object));
	G_OBJECT_CLASS (lrg_bake_bvh_parent_class)->finalize (object);
}

static void
lrg_bake_bvh_class_init (LrgBakeBvhClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_bake_bvh_finalize;
}

static void
lrg_bake_bvh_init (LrgBakeBvh *self)
{
}

LrgBakeBvh *
lrg_bake_bvh_new (void)
{
	return g_object_new (LRG_TYPE_BAKE_BVH, NULL);
}

/* ==========================================================================
 * Build
 * ========================================================================== */

/* Per-triangle build record: bounds and centroid. */
typedef struct
{
	gfloat bmin[3];
	gfloat bmax[3];
	gfloat c[3];
} BuildTri;

typedef struct
{
	const BuildTri *recs;
	guint          *order;    /* triangle indices, partitioned in place */
	BvhNode        *nodes;
	guint           n_nodes;
	guint           cap_nodes;
} BuildCtx;

static void
box_reset (gfloat *bmin,
           gfloat *bmax)
{
	bmin[0] = bmin[1] = bmin[2] = G_MAXFLOAT;
	bmax[0] = bmax[1] = bmax[2] = -G_MAXFLOAT;
}

static void
box_grow_box (gfloat       *bmin,
              gfloat       *bmax,
              const gfloat *omin,
              const gfloat *omax)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		if (omin[k] < bmin[k])
			bmin[k] = omin[k];
		if (omax[k] > bmax[k])
			bmax[k] = omax[k];
	}
}

static gfloat
box_area (const gfloat *bmin,
          const gfloat *bmax)
{
	gfloat dx = bmax[0] - bmin[0];
	gfloat dy = bmax[1] - bmin[1];
	gfloat dz = bmax[2] - bmin[2];

	if (dx < 0.0f || dy < 0.0f || dz < 0.0f)
		return 0.0f;
	return 2.0f * (dx * dy + dy * dz + dz * dx);
}

static guint
alloc_node (BuildCtx *ctx)
{
	if (ctx->n_nodes == ctx->cap_nodes)
	{
		ctx->cap_nodes = ctx->cap_nodes * 2u + 16u;
		ctx->nodes = g_renew (BvhNode, ctx->nodes, ctx->cap_nodes);
	}
	return ctx->n_nodes++;
}

typedef struct
{
	BuildCtx ctx;
	guint    start, end, depth;
} Aside;

static void build_node (BuildCtx *ctx, guint ni, guint start, guint end, guint depth);

static gpointer
build_aside (gpointer data)
{
	Aside *it = data;

	it->ctx.nodes = NULL;
	it->ctx.n_nodes = it->ctx.cap_nodes = 0;
	(void)alloc_node (&it->ctx);
	build_node (&it->ctx, 0, it->start, it->end, it->depth);
	return NULL;
}

/* node 0 of @from becomes @at, the others go to the end */
static void
join_nodes (BuildCtx *ctx,
            guint     at,
            BuildCtx *from)
{
	const guint base = ctx->n_nodes;
	guint       i;

	if (ctx->n_nodes + from->n_nodes > ctx->cap_nodes)
	{
		ctx->cap_nodes = (ctx->n_nodes + from->n_nodes) * 2u;
		ctx->nodes = g_renew (BvhNode, ctx->nodes, ctx->cap_nodes);
	}
	for (i = 0; i < from->n_nodes; i++)
	{
		BvhNode node = from->nodes[i];

		if (node.count == 0)
			node.first += (gint32)base - 1;
		ctx->nodes[i == 0 ? at : base + i - 1u] = node;
	}
	ctx->n_nodes += from->n_nodes - 1u;
	g_free (from->nodes);
}

/*
 * Builds the subtree of the triangles order[start .. end) into node
 * @ni.  Splits with a 16-bin SAH sweep on the axis and plane of lowest
 * cost; a range that cannot be split profitably (or whose centroids all
 * coincide) becomes a leaf, chopped at the median when it is still too
 * big for one leaf.
 */
static void
build_node (BuildCtx *ctx,
            guint     ni,
            guint     start,
            guint     end,
            guint     depth)
{
	gfloat bmin[3];
	gfloat bmax[3];
	gfloat cmin[3];
	gfloat cmax[3];
	guint  count = end - start;
	guint  i;
	gint   axis;
	gint   best_axis = -1;
	gint   best_split = -1;
	gfloat best_cost;
	gfloat leaf_cost;
	guint  mid;
	guint  left;
	gfloat bins_min[3][BVH_BINS][3];
	gfloat bins_max[3][BVH_BINS][3];
	guint  bins_n[3][BVH_BINS];
	gfloat scales[3];
	gint   k;

	/* bounds of the triangles and of their centroids */
	box_reset (bmin, bmax);
	box_reset (cmin, cmax);
	for (i = start; i < end; i++)
	{
		const BuildTri *r = &ctx->recs[ctx->order[i]];

		box_grow_box (bmin, bmax, r->bmin, r->bmax);
		box_grow_box (cmin, cmax, r->c, r->c);
	}
	memcpy (ctx->nodes[ni].bmin, bmin, sizeof bmin);
	memcpy (ctx->nodes[ni].bmax, bmax, sizeof bmax);

	if (count <= 1u || depth >= (guint)BVH_STACK - 8u)
	{
		ctx->nodes[ni].first = (gint32)start;
		ctx->nodes[ni].count = (gint32)count;
		return;
	}

	/* SAH sweep: cost = traversal + (A_l n_l + A_r n_r) / A_parent */
	leaf_cost = (gfloat)count;
	best_cost = G_MAXFLOAT;
	/* all three axes in one go: the records lie far apart in memory */
	for (axis = 0; axis < 3; axis++)
	{
		scales[axis] = cmax[axis] - cmin[axis] > 1e-12f ? (gfloat)BVH_BINS / (cmax[axis] - cmin[axis]) : 0.0f;
		for (i = 0; i < BVH_BINS; i++)
		{
			box_reset (bins_min[axis][i], bins_max[axis][i]);
			bins_n[axis][i] = 0;
		}
	}
	for (i = start; i < end; i++)
	{
		const BuildTri *r = &ctx->recs[ctx->order[i]];

		for (axis = 0; axis < 3; axis++)
		{
			gint b;

			if (scales[axis] == 0.0f)
				continue;
			b = (gint)((r->c[axis] - cmin[axis]) * scales[axis]);
			b = CLAMP (b, 0, BVH_BINS - 1);
			bins_n[axis][b]++;
			for (k = 0; k < 3; k++)
			{
				bins_min[axis][b][k] = MIN (bins_min[axis][b][k], r->bmin[k]);
				bins_max[axis][b][k] = MAX (bins_max[axis][b][k], r->bmax[k]);
			}
		}
	}
	for (axis = 0; axis < 3; axis++)
	{
		gfloat (*bin_min)[3] = bins_min[axis];
		gfloat (*bin_max)[3] = bins_max[axis];
		const guint *bin_n = bins_n[axis];
		gfloat right_area[BVH_BINS];
		guint  right_n[BVH_BINS];
		gfloat amin[3];
		gfloat amax[3];
		guint  acc;
		gint   b;

		if (scales[axis] == 0.0f)
			continue;
		/* suffix sweep: area and count right of each plane */
		box_reset (amin, amax);
		acc = 0;
		for (b = BVH_BINS - 1; b > 0; b--)
		{
			box_grow_box (amin, amax, bin_min[b], bin_max[b]);
			acc += bin_n[b];
			right_area[b] = box_area (amin, amax);
			right_n[b] = acc;
		}
		/* prefix sweep: evaluate the plane between bin b-1 and b */
		box_reset (amin, amax);
		acc = 0;
		for (b = 1; b < BVH_BINS; b++)
		{
			gfloat cost;

			box_grow_box (amin, amax, bin_min[b - 1], bin_max[b - 1]);
			acc += bin_n[b - 1];
			if (acc == 0 || right_n[b] == 0)
				continue;
			cost = box_area (amin, amax) * (gfloat)acc + right_area[b] * (gfloat)right_n[b];
			if (cost < best_cost)
			{
				best_cost = cost;
				best_axis = axis;
				best_split = b;
			}
		}
	}

	if (best_axis >= 0)
	{
		gfloat parent_area = box_area (bmin, bmax);

		if (parent_area > 0.0f)
			best_cost = BVH_TRAVERSAL_COST + best_cost / parent_area;
	}

	if (best_axis < 0 || (best_cost >= leaf_cost && count <= LRG_BAKE_BVH_MAX_LEAF_TRIANGLES))
	{
		if (count <= LRG_BAKE_BVH_MAX_LEAF_TRIANGLES)
		{
			ctx->nodes[ni].first = (gint32)start;
			ctx->nodes[ni].count = (gint32)count;
			return;
		}
		/* identical centroids (or no gain) but too many: median split */
		mid = start + count / 2u;
	}
	else
	{
		/* partition by the chosen bin plane */
		gfloat scale = (gfloat)BVH_BINS / (cmax[best_axis] - cmin[best_axis]);
		guint  lo = start;
		guint  hi = end;

		while (lo < hi)
		{
			const BuildTri *r = &ctx->recs[ctx->order[lo]];
			gint b = (gint)((r->c[best_axis] - cmin[best_axis]) * scale);

			b = CLAMP (b, 0, BVH_BINS - 1);
			if (b < best_split)
				lo++;
			else
			{
				guint tmp = ctx->order[lo];

				hi--;
				ctx->order[lo] = ctx->order[hi];
				ctx->order[hi] = tmp;
			}
		}
		mid = lo;
		if (mid == start || mid == end)
			mid = start + count / 2u;
	}

	/* two children side by side; the node array may move, so index */
	left = alloc_node (ctx);
	(void)alloc_node (ctx);
	ctx->nodes[ni].first = (gint32)left;
	ctx->nodes[ni].count = 0;
	if (count > BVH_ASIDE && depth < MIN (BVH_MOST_ASIDE, g_bit_storage (g_get_num_processors () - 1u)))
	{
		/* one half on another thread; put together the tree is the same, node for node */
		Aside    other = { *ctx, mid, end, depth + 1u };
		BuildCtx one = *ctx;
		GThread *thread;

		one.nodes = NULL;
		one.n_nodes = one.cap_nodes = 0;
		(void)alloc_node (&one);
		thread = g_thread_try_new ("lrg-bvh", build_aside, &other, NULL);
		if (thread == NULL)
			(void)build_aside (&other);
		build_node (&one, 0, start, mid, depth + 1u);
		if (thread != NULL)
			(void)g_thread_join (thread);
		join_nodes (ctx, left, &one);
		join_nodes (ctx, left + 1u, &other.ctx);
		return;
	}
	build_node (ctx, left, start, mid, depth + 1u);
	build_node (ctx, left + 1u, mid, end, depth + 1u);
}

/* The whole tree over @n records; at most 2n - 1 nodes. */
static void
build_tree (BuildCtx       *ctx,
            const BuildTri *recs,
            guint          *order,
            gsize           n)
{
	memset (ctx, 0, sizeof *ctx);
	ctx->recs = recs;
	ctx->order = order;
	ctx->cap_nodes = (guint)MIN (n * 2u, (gsize)G_MAXUINT / 2u);
	ctx->nodes = g_new (BvhNode, ctx->cap_nodes);
	(void)alloc_node (ctx);
	build_node (ctx, 0, 0, (guint)n, 0);
}

gboolean
lrg_bake_bvh_build (LrgBakeBvh    *self,
                    const gfloat  *positions,
                    gsize          n_floats,
                    const guint32 *indices,
                    gsize          n_indices)
{
	g_autofree BuildTri *recs = NULL;
	g_autofree guint    *order = NULL;
	BuildCtx             ctx;
	gsize                n_verts;
	gsize                n_tris;
	gsize                t;

	g_return_val_if_fail (LRG_IS_BAKE_BVH (self), FALSE);
	g_return_val_if_fail (positions != NULL || n_floats == 0, FALSE);

	lrg_bake_bvh_clear (self);

	n_verts = n_floats / 3u;
	n_tris = indices != NULL ? n_indices / 3u : n_verts / 3u;
	if (n_tris == 0)
		return TRUE;
	if (n_tris > (gsize)G_MAXINT32)
	{
		g_warning ("lrg_bake_bvh_build: %" G_GSIZE_FORMAT " triangles is too many", n_tris);
		return FALSE;
	}

	/* validate the indices before anything is allocated for the tree */
	if (indices != NULL)
	{
		for (t = 0; t < n_tris * 3u; t++)
		{
			if ((gsize)indices[t] >= n_verts)
			{
				g_warning ("lrg_bake_bvh_build: index %u out of range (%" G_GSIZE_FORMAT
				           " vertices)", indices[t], n_verts);
				return FALSE;
			}
		}
	}

	/* per-triangle bounds and centroid */
	recs = g_new (BuildTri, n_tris);
	order = g_new (guint, n_tris);
	for (t = 0; t < n_tris; t++)
	{
		const gfloat *v[3];
		gint          j;
		gint          k;

		for (j = 0; j < 3; j++)
		{
			gsize vi = indices != NULL ? (gsize)indices[t * 3u + (gsize)j] : t * 3u + (gsize)j;

			v[j] = positions + vi * 3u;
		}
		for (k = 0; k < 3; k++)
		{
			recs[t].bmin[k] = MIN (v[0][k], MIN (v[1][k], v[2][k]));
			recs[t].bmax[k] = MAX (v[0][k], MAX (v[1][k], v[2][k]));
			recs[t].c[k] = (recs[t].bmin[k] + recs[t].bmax[k]) * 0.5f;
		}
		order[t] = (guint)t;
	}

	build_tree (&ctx, recs, order, n_tris);

	/* triangles in leaf order, pre-transformed for the hit test */
	self->tris = g_new (gfloat, n_tris * 9u);
	self->ids = g_new (guint, n_tris);
	for (t = 0; t < n_tris; t++)
	{
		guint         src = order[t];
		const gfloat *v[3];
		gfloat       *dst = self->tris + t * 9u;
		gint          j;
		gint          k;

		for (j = 0; j < 3; j++)
		{
			gsize vi = indices != NULL ? (gsize)indices[(gsize)src * 3u + (gsize)j]
			                           : (gsize)src * 3u + (gsize)j;

			v[j] = positions + vi * 3u;
		}
		for (k = 0; k < 3; k++)
		{
			dst[k] = v[0][k];
			dst[3 + k] = v[1][k] - v[0][k];
			dst[6 + k] = v[2][k] - v[0][k];
		}
		self->ids[t] = src;
	}

	self->nodes = g_renew (BvhNode, ctx.nodes, MAX (ctx.n_nodes, 1u));
	self->n_nodes = ctx.n_nodes;
	self->n_tris = (guint)n_tris;
	return TRUE;
}

BvhNode *
_lrg_bake_bvh_build_boxes (const gfloat  *boxes,
                           guint          n,
                           guint        **out_order)
{
	g_autofree BuildTri *recs = g_new (BuildTri, MAX (n, 1u));
	guint               *order = g_new (guint, MAX (n, 1u));
	BuildCtx             ctx;
	guint                i;
	gint                 k;

	for (i = 0; i < n; i++)
	{
		const gfloat *b = boxes + (gsize)i * 6u;

		for (k = 0; k < 3; k++)
		{
			recs[i].bmin[k] = b[k];
			recs[i].bmax[k] = b[3 + k];
			recs[i].c[k] = (b[k] + b[3 + k]) * 0.5f;
		}
		order[i] = i;
	}
	*out_order = order;
	if (n == 0)
		return NULL;
	build_tree (&ctx, recs, order, n);
	return ctx.nodes;
}

guint
lrg_bake_bvh_get_n_triangles (LrgBakeBvh *self)
{
	g_return_val_if_fail (LRG_IS_BAKE_BVH (self), 0);
	return self->n_tris;
}

guint
lrg_bake_bvh_get_n_nodes (LrgBakeBvh *self)
{
	g_return_val_if_fail (LRG_IS_BAKE_BVH (self), 0);
	return self->n_nodes;
}

gboolean
lrg_bake_bvh_get_bounds (LrgBakeBvh *self,
                         gfloat     *out_min,
                         gfloat     *out_max)
{
	g_return_val_if_fail (LRG_IS_BAKE_BVH (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	if (self->n_nodes == 0)
	{
		memset (out_min, 0, 3 * sizeof (gfloat));
		memset (out_max, 0, 3 * sizeof (gfloat));
		return FALSE;
	}
	memcpy (out_min, self->nodes[0].bmin, 3 * sizeof (gfloat));
	memcpy (out_max, self->nodes[0].bmax, 3 * sizeof (gfloat));
	return TRUE;
}

/* ==========================================================================
 * Traversal
 * ========================================================================== */

/*
 * Moller-Trumbore on a pre-transformed triangle.  Returns TRUE with
 * t / u / v / det when the ray crosses it inside (t_min, t_max).
 */
static inline gboolean
hit_tri (const BvhRay *r,
         const gfloat *tri,
         gfloat        t_min,
         gfloat        t_max,
         gfloat       *out_t,
         gfloat       *out_u,
         gfloat       *out_v,
         gfloat       *out_det)
{
	const gfloat *e1 = tri + 3;
	const gfloat *e2 = tri + 6;
	gfloat p[3];
	gfloat s[3];
	gfloat q[3];
	gfloat det;
	gfloat inv;
	gfloat u;
	gfloat v;
	gfloat t;

	p[0] = r->d[1] * e2[2] - r->d[2] * e2[1];
	p[1] = r->d[2] * e2[0] - r->d[0] * e2[2];
	p[2] = r->d[0] * e2[1] - r->d[1] * e2[0];
	det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
	if (fabsf (det) < 1e-20f)
		return FALSE;
	inv = 1.0f / det;
	s[0] = r->o[0] - tri[0];
	s[1] = r->o[1] - tri[1];
	s[2] = r->o[2] - tri[2];
	u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * inv;
	if (u < 0.0f || u > 1.0f)
		return FALSE;
	q[0] = s[1] * e1[2] - s[2] * e1[1];
	q[1] = s[2] * e1[0] - s[0] * e1[2];
	q[2] = s[0] * e1[1] - s[1] * e1[0];
	v = (r->d[0] * q[0] + r->d[1] * q[1] + r->d[2] * q[2]) * inv;
	if (v < 0.0f || u + v > 1.0f)
		return FALSE;
	t = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
	if (t <= t_min || t >= t_max)
		return FALSE;
	*out_t = t;
	*out_u = u;
	*out_v = v;
	*out_det = det;
	return TRUE;
}

/*
 * The shared traversal: near child first, far child on the stack.
 * @any stops at the first hit (shadow rays).
 */
static gboolean
traverse (LrgBakeBvh   *self,
          const gfloat *origin,
          const gfloat *direction,
          gfloat        t_min,
          gfloat        t_max,
          gboolean      any,
          BvhPassFunc   pass,
          gpointer      pass_data,
          LrgBakeHit   *out_hit)
{
	BvhRay  r;
	guint   stack[BVH_STACK];
	guint   sp = 0;
	guint   ni = 0;
	gfloat  best = t_max;
	gint    best_tri = -1;
	gfloat  best_u = 0.0f;
	gfloat  best_v = 0.0f;
	gfloat  best_det = 0.0f;

	if (self->n_nodes == 0)
		return FALSE;
	ray_init (&r, origin, direction);
	if (slab (&r, &self->nodes[0], t_min, best) == G_MAXFLOAT)
		return FALSE;

	for (;;)
	{
		const BvhNode *n = &self->nodes[ni];

		if (n->count > 0)
		{
			gint i;

			for (i = 0; i < n->count; i++)
			{
				gint   ti = n->first + i;
				gfloat t;
				gfloat u;
				gfloat v;
				gfloat det;

				if (hit_tri (&r, self->tris + (gsize)ti * 9u, t_min, best, &t, &u, &v, &det))
				{
					if (pass != NULL)
					{
						LrgBakeHit h;

						h.t = t;
						h.triangle = self->ids[ti];
						h.u = u;
						h.v = v;
						h.backface = det < 0.0f;
						if (pass (&h, pass_data))
							continue;
					}
					best = t;
					best_tri = ti;
					best_u = u;
					best_v = v;
					best_det = det;
					if (any)
						goto done;
				}
			}
			if (sp == 0)
				break;
			ni = stack[--sp];
		}
		else
		{
			guint  c0 = (guint)n->first;
			guint  c1 = c0 + 1u;
			gfloat t0 = slab (&r, &self->nodes[c0], t_min, best);
			gfloat t1 = slab (&r, &self->nodes[c1], t_min, best);

			if (t1 < t0)
			{
				gfloat tt = t0;
				guint  tc = c0;

				t0 = t1;
				t1 = tt;
				c0 = c1;
				c1 = tc;
			}
			if (t0 == G_MAXFLOAT)
			{
				if (sp == 0)
					break;
				ni = stack[--sp];
			}
			else
			{
				ni = c0;
				if (t1 != G_MAXFLOAT && sp < BVH_STACK)
					stack[sp++] = c1;
			}
		}
	}

done:
	if (best_tri < 0)
		return FALSE;
	if (out_hit != NULL)
	{
		out_hit->t = best;
		out_hit->triangle = self->ids[best_tri];
		out_hit->u = best_u;
		out_hit->v = best_v;
		/* det < 0 <=> the ray runs along the face normal (e1 x e2) */
		out_hit->backface = best_det < 0.0f;
	}
	return TRUE;
}

gboolean
_lrg_bake_bvh_trace (LrgBakeBvh   *self,
                     const gfloat *origin,
                     const gfloat *direction,
                     gfloat        t_min,
                     gfloat        t_max,
                     gboolean      any,
                     BvhPassFunc   pass,
                     gpointer      pass_data,
                     LrgBakeHit   *out_hit)
{
	return traverse (self, origin, direction, t_min, t_max, any, pass, pass_data, out_hit);
}

gboolean
lrg_bake_bvh_intersect (LrgBakeBvh   *self,
                        const gfloat *origin,
                        const gfloat *direction,
                        gfloat        t_min,
                        gfloat        t_max,
                        LrgBakeHit   *out_hit)
{
	g_return_val_if_fail (LRG_IS_BAKE_BVH (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);

	return traverse (self, origin, direction, t_min, t_max, FALSE, NULL, NULL, out_hit);
}

gboolean
lrg_bake_bvh_occluded (LrgBakeBvh   *self,
                       const gfloat *origin,
                       const gfloat *direction,
                       gfloat        t_min,
                       gfloat        t_max)
{
	g_return_val_if_fail (LRG_IS_BAKE_BVH (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);

	return traverse (self, origin, direction, t_min, t_max, TRUE, NULL, NULL, NULL);
}

/* ==========================================================================
 * Closest point
 * ========================================================================== */

/* Squared distance from @p to a node's box, 0 inside. */
static gdouble
box_distance2 (const BvhNode *n,
               const gfloat  *p)
{
	gdouble sum = 0.0;
	gint    k;

	for (k = 0; k < 3; k++)
	{
		gdouble d = 0.0;

		if (p[k] < n->bmin[k])
			d = (gdouble)n->bmin[k] - p[k];
		else if (p[k] > n->bmax[k])
			d = (gdouble)p[k] - n->bmax[k];
		sum += d * d;
	}
	return sum;
}

/*
 * The closest point of a triangle to @p, as weights @out_u / @out_v of its
 * second and third vertex, by the region @p projects into (Ericson,
 * Real-Time Collision Detection, 5.1.5).  Returns the squared distance,
 * or -1 for a degenerate triangle.
 */
static gdouble
closest_on_tri (const gfloat *tri,
                const gfloat *p,
                gdouble      *out_u,
                gdouble      *out_v,
                gboolean     *out_behind)
{
	gdouble ab[3];
	gdouble ac[3];
	gdouble ap[3];
	gdouble n[3];
	gdouble d1;
	gdouble d2;
	gdouble d3;
	gdouble d4;
	gdouble d5;
	gdouble d6;
	gdouble ab_ab = 0.0;
	gdouble ab_ac = 0.0;
	gdouble ac_ac = 0.0;
	gdouble va;
	gdouble vb;
	gdouble vc;
	gdouble u;
	gdouble v;
	gdouble sum = 0.0;
	gint    k;

	d1 = d2 = 0.0;
	for (k = 0; k < 3; k++)
	{
		ab[k] = tri[3 + k];
		ac[k] = tri[6 + k];
		ap[k] = (gdouble)p[k] - tri[k];
		d1 += ab[k] * ap[k];
		d2 += ac[k] * ap[k];
		ab_ab += ab[k] * ab[k];
		ab_ac += ab[k] * ac[k];
		ac_ac += ac[k] * ac[k];
	}
	n[0] = ab[1] * ac[2] - ab[2] * ac[1];
	n[1] = ab[2] * ac[0] - ab[0] * ac[2];
	n[2] = ab[0] * ac[1] - ab[1] * ac[0];
	if (!(n[0] * n[0] + n[1] * n[1] + n[2] * n[2] > 0.0))
		return -1.0;

	/* the same products from b and c */
	d3 = d1 - ab_ab;
	d4 = d2 - ab_ac;
	d5 = d1 - ab_ac;
	d6 = d2 - ac_ac;
	vc = d1 * d4 - d3 * d2;
	vb = d5 * d2 - d1 * d6;
	va = d3 * d6 - d5 * d4;
	if (d1 <= 0.0 && d2 <= 0.0)
	{
		u = 0.0;
		v = 0.0;
	}
	else if (d3 >= 0.0 && d4 <= d3)
	{
		u = 1.0;
		v = 0.0;
	}
	else if (d6 >= 0.0 && d5 <= d6)
	{
		u = 0.0;
		v = 1.0;
	}
	else if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
	{
		u = d1 / (d1 - d3);
		v = 0.0;
	}
	else if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
	{
		u = 0.0;
		v = d2 / (d2 - d6);
	}
	else if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0)
	{
		v = (d4 - d3) / ((d4 - d3) + (d5 - d6));
		u = 1.0 - v;
	}
	else
	{
		gdouble denom = 1.0 / (va + vb + vc);

		u = vb * denom;
		v = vc * denom;
	}

	for (k = 0; k < 3; k++)
	{
		gdouble d = ap[k] - ab[k] * u - ac[k] * v;

		sum += d * d;
	}
	*out_u = u;
	*out_v = v;
	*out_behind = ap[0] * n[0] + ap[1] * n[1] + ap[2] * n[2] < 0.0;
	return sum;
}

gboolean
lrg_bake_bvh_closest_point (LrgBakeBvh   *self,
                            const gfloat *point,
                            gfloat        max_distance,
                            LrgBakeHit   *out_hit)
{
	guint    stack[BVH_STACK];
	guint    sp = 0;
	gdouble  best;
	gint     best_tri = -1;
	gdouble  best_u = 0.0;
	gdouble  best_v = 0.0;
	gboolean best_behind = FALSE;

	g_return_val_if_fail (LRG_IS_BAKE_BVH (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);

	if (self->n_nodes == 0 || !(max_distance >= 0.0f) ||
	    !isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2]))
		return FALSE;

	best = (gdouble)max_distance * max_distance;
	stack[sp++] = 0;
	while (sp > 0)
	{
		const BvhNode *n = &self->nodes[stack[--sp]];

		/* the bound may have shrunk since the node was pushed */
		if (box_distance2 (n, point) > best)
			continue;
		if (n->count > 0)
		{
			gint i;

			for (i = 0; i < n->count; i++)
			{
				gint     ti = n->first + i;
				gdouble  u;
				gdouble  v;
				gboolean behind;
				gdouble  d = closest_on_tri (self->tris + (gsize)ti * 9u, point, &u, &v, &behind);

				if (d < 0.0 || d > best || (d == best && best_tri >= 0))
					continue;
				best = d;
				best_tri = ti;
				best_u = u;
				best_v = v;
				best_behind = behind;
			}
		}
		else
		{
			guint c0 = (guint)n->first;
			guint c1 = c0 + 1u;

			/* the nearer child is visited first */
			if (box_distance2 (&self->nodes[c1], point) < box_distance2 (&self->nodes[c0], point))
			{
				c0 = c1;
				c1 = (guint)n->first;
			}
			if (sp + 2u <= BVH_STACK)
			{
				stack[sp++] = c1;
				stack[sp++] = c0;
			}
		}
	}

	if (best_tri < 0)
		return FALSE;
	if (out_hit != NULL)
	{
		out_hit->t = (gfloat)sqrt (best);
		out_hit->triangle = self->ids[best_tri];
		out_hit->u = (gfloat)best_u;
		out_hit->v = (gfloat)best_v;
		out_hit->backface = best_behind;
	}
	return TRUE;
}
