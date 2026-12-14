/* lrg-collide2d.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * 2D narrowphase for LrgPhysicsWorld's contact solver.
 *
 * Every shape but the circle is a convex polygon in world space (a box
 * is four corners, a chain segment two: a degenerate polygon whose two
 * "edges" face opposite ways, so it collides from both sides). Two
 * polygons: for each, the edge whose outward normal separates the other
 * polygon most; the larger of the two separations names the reference
 * edge (on A unless B's is clearly larger); the edge of the other
 * polygon most anti-parallel to it is the incident edge, clipped to the
 * reference edge's extent; the clipped points behind the reference face
 * are the contacts. A circle against a polygon finds the polygon's
 * feature (edge or corner) nearest the centre.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-collide2d-private.h"
#include "../core/lrg-detmath-private.h"

#define MAX_VERTS   (64)
#define REF_BIAS    (0.0005f)

typedef struct
{
	gfloat   v[MAX_VERTS][2];
	gfloat   n[MAX_VERTS][2];
	guint    count;
} Poly;

/* world:
 * A local point of @p in world space. */
static void
world (const LrgRigidBodyPrivate *p,
       const gfloat              *local,
       gfloat                    *out)
{
	gfloat c = (gfloat) lrg_det_cos (p->rotation);
	gfloat s = (gfloat) lrg_det_sin (p->rotation);

	out[0] = c * local[0] - s * local[1] + p->pos_x;
	out[1] = s * local[0] + c * local[1] + p->pos_y;
}

/* finish:
 * Outward edge normals of a counter-clockwise polygon (a two-point
 * polygon gets opposite normals). */
static void
finish (Poly *q)
{
	guint i;

	for (i = 0; i < q->count; i++)
	{
		const gfloat *a = q->v[i];
		const gfloat *b = q->v[(i + 1) % q->count];
		gfloat        ex = b[0] - a[0];
		gfloat        ey = b[1] - a[1];
		gfloat        len = sqrtf (ex * ex + ey * ey);

		if (len < 1e-12f)
		{
			q->n[i][0] = 1.0f;
			q->n[i][1] = 0.0f;
			continue;
		}
		q->n[i][0] = ey / len;
		q->n[i][1] = -ex / len;
	}
}

/* poly_of:
 * A box or polygon body as a world-space polygon. */
static gboolean
poly_of (const LrgRigidBodyPrivate *p,
         Poly                      *q)
{
	guint i;

	if (p->shape_type == LRG_COLLISION_SHAPE_POLYGON && p->poly != NULL && p->n_poly >= 3)
	{
		q->count = MIN (p->n_poly, (guint) MAX_VERTS);
		for (i = 0; i < q->count; i++)
			world (p, p->poly + 2 * i, q->v[i]);
	}
	else
	{
		/* a box (and the capsule, approximated by its box) */
		gfloat hw = p->shape_width * 0.5f;
		gfloat hh = p->shape_height * 0.5f;
		gfloat corners[4][2] = { { -hw, -hh }, { hw, -hh }, { hw, hh }, { -hw, hh } };

		q->count = 4;
		for (i = 0; i < 4; i++)
			world (p, corners[i], q->v[i]);
	}
	finish (q);
	return TRUE;
}

static gfloat
dot2 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1];
}

/* max_separation:
 * The edge of @a whose normal separates @b most, and that separation. */
static gfloat
max_separation (const Poly *a,
                const Poly *b,
                guint      *edge)
{
	gfloat best = -G_MAXFLOAT;
	guint  i;
	guint  j;

	*edge = 0;
	for (i = 0; i < a->count; i++)
	{
		gfloat s = G_MAXFLOAT;

		for (j = 0; j < b->count; j++)
		{
			gfloat d[2] = { b->v[j][0] - a->v[i][0], b->v[j][1] - a->v[i][1] };

			s = MIN (s, dot2 (a->n[i], d));
		}
		if (s > best)
		{
			best = s;
			*edge = i;
		}
	}
	return best;
}

/* collide_polys:
 * The manifold of two polygons (normal from @a to @b). */
static gboolean
collide_polys (const Poly    *a,
               const Poly    *b,
               LrgManifold2D *m)
{
	const Poly *ref;
	const Poly *inc;
	guint       edge_a;
	guint       edge_b;
	guint       r;
	guint       e = 0;
	gfloat      sep_a;
	gfloat      sep_b;
	gboolean    flip;
	gfloat      v1[2];
	gfloat      v2[2];
	gfloat      t[2];
	gfloat      len;
	gfloat      clip[2][2];
	guint       nc = 2;
	gfloat      best = G_MAXFLOAT;
	guint       i;
	guint       k;

	sep_a = max_separation (a, b, &edge_a);
	if (sep_a > 0.0f)
		return FALSE;
	sep_b = max_separation (b, a, &edge_b);
	if (sep_b > 0.0f)
		return FALSE;
	flip = sep_b > sep_a + REF_BIAS;
	ref = flip ? b : a;
	inc = flip ? a : b;
	r = flip ? edge_b : edge_a;

	/* the incident edge: most anti-parallel to the reference normal */
	for (i = 0; i < inc->count; i++)
	{
		gfloat d = dot2 (inc->n[i], ref->n[r]);

		if (d < best)
		{
			best = d;
			e = i;
		}
	}
	memcpy (clip[0], inc->v[e], sizeof (clip[0]));
	memcpy (clip[1], inc->v[(e + 1) % inc->count], sizeof (clip[1]));

	/* clip it to the reference edge's extent */
	memcpy (v1, ref->v[r], sizeof (v1));
	memcpy (v2, ref->v[(r + 1) % ref->count], sizeof (v2));
	t[0] = v2[0] - v1[0];
	t[1] = v2[1] - v1[1];
	len = sqrtf (t[0] * t[0] + t[1] * t[1]);
	if (len < 1e-12f)
		return FALSE;
	t[0] /= len;
	t[1] /= len;
	for (k = 0; k < 2 && nc == 2; k++)
	{
		/* plane k: k = 0 keeps dot (t, x) >= dot (t, v1); k = 1 keeps
		 * dot (t, x) <= dot (t, v2) */
		gfloat sign = k == 0 ? 1.0f : -1.0f;
		gfloat off = sign * dot2 (t, k == 0 ? v1 : v2);
		gfloat d0 = sign * dot2 (t, clip[0]) - off;
		gfloat d1 = sign * dot2 (t, clip[1]) - off;
		gfloat out[2][2];
		guint  no = 0;

		if (d0 >= 0.0f)
		{
			memcpy (out[no], clip[0], sizeof (out[0]));
			no++;
		}
		if (d1 >= 0.0f)
		{
			memcpy (out[no], clip[1], sizeof (out[0]));
			no++;
		}
		if (d0 * d1 < 0.0f && no < 2)
		{
			gfloat f = d0 / (d0 - d1);

			out[no][0] = clip[0][0] + f * (clip[1][0] - clip[0][0]);
			out[no][1] = clip[0][1] + f * (clip[1][1] - clip[0][1]);
			no++;
		}
		if (no < 2)
		{
			nc = no;
			if (no == 1)
				memcpy (clip[0], out[0], sizeof (clip[0]));
			break;
		}
		memcpy (clip, out, sizeof (clip));
	}
	if (nc == 0)
		return FALSE;

	/* the clipped points behind the reference face */
	m->n_points = 0;
	m->normal[0] = flip ? -ref->n[r][0] : ref->n[r][0];
	m->normal[1] = flip ? -ref->n[r][1] : ref->n[r][1];
	for (i = 0; i < nc; i++)
	{
		gfloat d[2] = { clip[i][0] - v1[0], clip[i][1] - v1[1] };
		gfloat s = dot2 (ref->n[r], d);

		if (s > 0.0f)
			continue;
		/* the point in the middle of the overlap */
		m->points[m->n_points][0] = clip[i][0] - 0.5f * s * ref->n[r][0];
		m->points[m->n_points][1] = clip[i][1] - 0.5f * s * ref->n[r][1];
		m->depths[m->n_points] = -s;
		m->ids[m->n_points] = (flip ? 0x80000000u : 0u) | (r << 16) | (e << 4) | i;
		m->n_points++;
	}
	return m->n_points > 0;
}

/* collide_circle_poly:
 * A circle against a polygon, normal from the polygon to the circle. */
static gboolean
collide_circle_poly (const Poly    *q,
                     const gfloat  *c,
                     gfloat         radius,
                     LrgManifold2D *m)
{
	gfloat best = -G_MAXFLOAT;
	guint  edge = 0;
	guint  i;
	gfloat n[2];
	gfloat depth;
	const gfloat *v1;
	const gfloat *v2;
	gfloat u1;
	gfloat u2;

	for (i = 0; i < q->count; i++)
	{
		gfloat d[2] = { c[0] - q->v[i][0], c[1] - q->v[i][1] };
		gfloat s = dot2 (q->n[i], d);

		if (s > radius)
			return FALSE;
		if (s > best)
		{
			best = s;
			edge = i;
		}
	}
	v1 = q->v[edge];
	v2 = q->v[(edge + 1) % q->count];
	{
		gfloat a[2] = { c[0] - v1[0], c[1] - v1[1] };
		gfloat b[2] = { v2[0] - v1[0], v2[1] - v1[1] };
		gfloat a2[2] = { c[0] - v2[0], c[1] - v2[1] };
		gfloat b2[2] = { v1[0] - v2[0], v1[1] - v2[1] };

		u1 = dot2 (a, b);
		u2 = dot2 (a2, b2);
	}
	if (best < 1e-6f || (u1 > 0.0f && u2 > 0.0f))
	{
		/* the face region (or the centre inside) */
		n[0] = q->n[edge][0];
		n[1] = q->n[edge][1];
		depth = radius - best;
	}
	else
	{
		const gfloat *corner = u1 <= 0.0f ? v1 : v2;
		gfloat        d[2] = { c[0] - corner[0], c[1] - corner[1] };
		gfloat        dist = sqrtf (dot2 (d, d));

		if (dist > radius)
			return FALSE;
		if (dist < 1e-9f)
		{
			n[0] = q->n[edge][0];
			n[1] = q->n[edge][1];
		}
		else
		{
			n[0] = d[0] / dist;
			n[1] = d[1] / dist;
		}
		depth = radius - dist;
	}
	m->normal[0] = n[0];
	m->normal[1] = n[1];
	m->n_points = 1;
	m->points[0][0] = c[0] - n[0] * (radius - 0.5f * depth);
	m->points[0][1] = c[1] - n[1] * (radius - 0.5f * depth);
	m->depths[0] = depth;
	m->ids[0] = edge;
	return TRUE;
}

/* segment_poly:
 * Chain segment @i of @p as a two-point polygon. */
static void
segment_poly (const LrgRigidBodyPrivate *p,
              guint                      i,
              Poly                      *q)
{
	guint j = (i + 1) % p->n_chain;

	q->count = 2;
	world (p, p->chain + 2 * i, q->v[0]);
	world (p, p->chain + 2 * j, q->v[1]);
	finish (q);
}

static guint
segment_count (const LrgRigidBodyPrivate *p)
{
	if (p->chain == NULL || p->n_chain < 2)
		return 0;
	return p->chain_loop ? p->n_chain : p->n_chain - 1;
}

/* collide_one:
 * Two non-chain shapes (or a segment polygon in @qa/@qb). */
static gboolean
collide_convex (const LrgRigidBodyPrivate *a,
                const Poly                *qa,
                const LrgRigidBodyPrivate *b,
                const Poly                *qb,
                LrgManifold2D             *m)
{
	gboolean ca = qa == NULL && a->shape_type == LRG_COLLISION_SHAPE_CIRCLE;
	gboolean cb = qb == NULL && b->shape_type == LRG_COLLISION_SHAPE_CIRCLE;
	Poly     pa;
	Poly     pb;

	if (ca && cb)
	{
		gfloat d[2] = { b->pos_x - a->pos_x, b->pos_y - a->pos_y };
		gfloat dist = sqrtf (dot2 (d, d));
		gfloat sum = a->shape_radius + b->shape_radius;

		if (dist > sum)
			return FALSE;
		m->normal[0] = dist > 1e-9f ? d[0] / dist : 1.0f;
		m->normal[1] = dist > 1e-9f ? d[1] / dist : 0.0f;
		m->n_points = 1;
		m->depths[0] = sum - dist;
		m->points[0][0] = a->pos_x + m->normal[0] * (a->shape_radius - 0.5f * m->depths[0]);
		m->points[0][1] = a->pos_y + m->normal[1] * (a->shape_radius - 0.5f * m->depths[0]);
		m->ids[0] = 0;
		return TRUE;
	}
	if (qa == NULL && !ca)
	{
		poly_of (a, &pa);
		qa = &pa;
	}
	if (qb == NULL && !cb)
	{
		poly_of (b, &pb);
		qb = &pb;
	}
	if (ca)
	{
		gfloat c[2] = { a->pos_x, a->pos_y };

		/* normal from the polygon (B) to the circle (A): flip it */
		if (!collide_circle_poly (qb, c, a->shape_radius, m))
			return FALSE;
		m->normal[0] = -m->normal[0];
		m->normal[1] = -m->normal[1];
		return TRUE;
	}
	if (cb)
	{
		gfloat c[2] = { b->pos_x, b->pos_y };

		return collide_circle_poly (qa, c, b->shape_radius, m);
	}
	return collide_polys (qa, qb, m);
}

guint
lrg_collide2d (const LrgRigidBodyPrivate *a,
               const LrgRigidBodyPrivate *b,
               GArray                    *out)
{
	gboolean      chain_a = a->shape_type == LRG_COLLISION_SHAPE_CHAIN;
	gboolean      chain_b = b->shape_type == LRG_COLLISION_SHAPE_CHAIN;
	LrgManifold2D m;
	guint         added = 0;
	guint         i;

	if (chain_a && chain_b)
		return 0;
	if (chain_a || chain_b)
	{
		const LrgRigidBodyPrivate *chain = chain_a ? a : b;
		const LrgRigidBodyPrivate *other = chain_a ? b : a;
		gfloat                     hx;
		gfloat                     hy;

		lrg_collide2d_half_extents (other, &hx, &hy);
		for (i = 0; i < segment_count (chain); i++)
		{
			Poly  seg;
			guint k;
			gfloat lo[2];
			gfloat hi[2];

			segment_poly (chain, i, &seg);
			/* cheap reject against the other body's box */
			for (k = 0; k < 2; k++)
			{
				lo[k] = MIN (seg.v[0][k], seg.v[1][k]);
				hi[k] = MAX (seg.v[0][k], seg.v[1][k]);
			}
			if (hi[0] < other->pos_x - hx || lo[0] > other->pos_x + hx || hi[1] < other->pos_y - hy ||
			    lo[1] > other->pos_y + hy)
				continue;
			memset (&m, 0, sizeof (m));
			if (chain_a ? collide_convex (a, &seg, b, NULL, &m) : collide_convex (a, NULL, b, &seg, &m))
			{
				guint p;

				for (p = 0; p < m.n_points; p++)
					m.ids[p] ^= i << 20;
				g_array_append_val (out, m);
				added++;
			}
		}
		return added;
	}
	memset (&m, 0, sizeof (m));
	if (collide_convex (a, NULL, b, NULL, &m))
	{
		g_array_append_val (out, m);
		added++;
	}
	return added;
}

void
lrg_collide2d_half_extents (const LrgRigidBodyPrivate *p,
                            gfloat                    *hx,
                            gfloat                    *hy)
{
	const gfloat *pts = NULL;
	guint         n = 0;
	gfloat        c = (gfloat) lrg_det_cos (p->rotation);
	gfloat        s = (gfloat) lrg_det_sin (p->rotation);
	guint         i;

	if (p->shape_type == LRG_COLLISION_SHAPE_CIRCLE)
	{
		*hx = *hy = fabsf (p->shape_radius);
		return;
	}
	if (p->shape_type == LRG_COLLISION_SHAPE_POLYGON && p->poly != NULL)
	{
		pts = p->poly;
		n = p->n_poly;
	}
	else if (p->shape_type == LRG_COLLISION_SHAPE_CHAIN && p->chain != NULL)
	{
		pts = p->chain;
		n = p->n_chain;
	}
	if (pts == NULL)
	{
		gfloat w = fabsf (p->shape_width) * 0.5f;
		gfloat h = fabsf (p->shape_height) * 0.5f;

		*hx = fabsf (c) * w + fabsf (s) * h;
		*hy = fabsf (s) * w + fabsf (c) * h;
		return;
	}
	*hx = 0.0f;
	*hy = 0.0f;
	for (i = 0; i < n; i++)
	{
		gfloat x = c * pts[2 * i] - s * pts[2 * i + 1];
		gfloat y = s * pts[2 * i] + c * pts[2 * i + 1];

		*hx = MAX (*hx, fabsf (x));
		*hy = MAX (*hy, fabsf (y));
	}
}

gfloat
lrg_collide2d_inertia (const LrgRigidBodyPrivate *p,
                       gfloat                     mass)
{
	switch (p->shape_type)
	{
	case LRG_COLLISION_SHAPE_CIRCLE:
		return 0.5f * mass * p->shape_radius * p->shape_radius;
	case LRG_COLLISION_SHAPE_CHAIN:
		return 0.0f;
	case LRG_COLLISION_SHAPE_POLYGON:
		if (p->poly != NULL && p->n_poly >= 3)
		{
			gdouble num = 0.0;
			gdouble den = 0.0;
			guint   i;

			/* about the body origin, uniform density */
			for (i = 0; i < p->n_poly; i++)
			{
				const gfloat *a = p->poly + 2 * i;
				const gfloat *b = p->poly + 2 * ((i + 1) % p->n_poly);
				gdouble       cr = (gdouble) a[0] * b[1] - (gdouble) b[0] * a[1];

				num += cr * ((gdouble) a[0] * a[0] + (gdouble) a[0] * b[0] + (gdouble) b[0] * b[0] +
				             (gdouble) a[1] * a[1] + (gdouble) a[1] * b[1] + (gdouble) b[1] * b[1]);
				den += cr;
			}
			if (fabs (den) > 1e-12)
				return (gfloat) (mass * num / (6.0 * den));
		}
		/* fall through */
	case LRG_COLLISION_SHAPE_BOX:
	case LRG_COLLISION_SHAPE_CAPSULE:
	default:
		return mass * (p->shape_width * p->shape_width + p->shape_height * p->shape_height) / 12.0f;
	}
}
