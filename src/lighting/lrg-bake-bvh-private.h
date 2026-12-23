/* lrg-bake-bvh-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Private: the node layout and slab test of LrgBakeBvh, a tree over plain
 * boxes (the upper level of LrgPathTracer's instances) and the triangle
 * query without argument checks for inner loops.
 */

#pragma once

#include <math.h>

#include "lrg-bake-bvh.h"

G_BEGIN_DECLS

/* traversal stack; a SAH tree over 2^32 triangles stays far below */
#define BVH_STACK      (96)

typedef struct
{
	gfloat bmin[3];
	gint32 first;        /* first child (interior) or first triangle (leaf) */
	gfloat bmax[3];
	gint32 count;        /* 0 = interior */
} BvhNode;

/* A ray prepared for slab tests. */
typedef struct
{
	gfloat o[3];
	gfloat d[3];
	gfloat inv[3];
} BvhRay;

static inline void
ray_init (BvhRay       *r,
          const gfloat *origin,
          const gfloat *direction)
{
	gint k;

	for (k = 0; k < 3; k++)
	{
		gfloat d = direction[k];

		r->o[k] = origin[k];
		r->d[k] = d;
		/* a zero component gets a huge finite inverse: no 0 * inf NaN */
		if (fabsf (d) < 1e-20f)
			d = d < 0.0f ? -1e-20f : 1e-20f;
		r->inv[k] = 1.0f / d;
	}
}

/* Entry distance into a node's box within (t_min, t_max), or +inf. */
static inline gfloat
slab (const BvhRay  *r,
      const BvhNode *n,
      gfloat         t_min,
      gfloat         t_max)
{
	gfloat tx1 = (n->bmin[0] - r->o[0]) * r->inv[0];
	gfloat tx2 = (n->bmax[0] - r->o[0]) * r->inv[0];
	gfloat ty1 = (n->bmin[1] - r->o[1]) * r->inv[1];
	gfloat ty2 = (n->bmax[1] - r->o[1]) * r->inv[1];
	gfloat tz1 = (n->bmin[2] - r->o[2]) * r->inv[2];
	gfloat tz2 = (n->bmax[2] - r->o[2]) * r->inv[2];
	gfloat tn = MAX (MAX (MIN (tx1, tx2), MIN (ty1, ty2)), MAX (MIN (tz1, tz2), t_min));
	gfloat tf = MIN (MIN (MAX (tx1, tx2), MAX (ty1, ty2)), MIN (MAX (tz1, tz2), t_max));

	return tn <= tf ? tn : G_MAXFLOAT;
}

/* A tree over @n boxes (6 floats each: smallest, then largest corner).
 * Leaves index @out_order, which maps to box numbers.  NULL without boxes;
 * free both with g_free(). */
G_GNUC_INTERNAL
BvhNode * _lrg_bake_bvh_build_boxes (const gfloat  *boxes,
                                     guint          n,
                                     guint        **out_order);

/* Whether a ray goes on through @hit as if nothing were there. */
typedef gboolean (*BvhPassFunc) (const LrgBakeHit *hit, gpointer data);

/* lrg_bake_bvh_intersect(), or lrg_bake_bvh_occluded() with @any.  @pass
 * (nullable) is asked once for each triangle the ray crosses, in no order
 * and also for some behind the hit that is returned. */
G_GNUC_INTERNAL
gboolean _lrg_bake_bvh_trace (LrgBakeBvh   *self,
                              const gfloat *origin,
                              const gfloat *direction,
                              gfloat        t_min,
                              gfloat        t_max,
                              gboolean      any,
                              BvhPassFunc   pass,
                              gpointer      pass_data,
                              LrgBakeHit   *out_hit);

G_END_DECLS
