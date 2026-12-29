/* lrg-groom-near.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What hair can touch.  First by boxes: what is nowhere near the hair costs a comparison.
 * Then each place of the guides gets the nearest places of what is left, with the way out
 * and how fast it goes there.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-groom-near-private.h"
#include "lrg-groom-motion-private.h"
#include "../core/lrg-math3d.h"
#include "../physics/lrg-cloth.h"
#include "../physics/lrg-collide.h"
#include "../physics/lrg-rope.h"
#include "../soft/lrg-rope-component.h"
#include "../soft/lrg-soft-body.h"
#include "../soft/lrg-soft-level.h"
#include "../soft/lrg-soft-rods.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-cloth-component.h"

#define WORLD_KEY "lrg-groom-near"
#define NET_KEY   "lrg-groom-net"
#define ROPE_KEY  "lrg-groom-rope"
#define AGAIN     (0.25)      /* s after which a level is looked through for cloth, ropes and planes */
#define EDGE      (0.004f)    /* m: how round an edge is taken for */
#define GRIP      (0.3f)      /* of hair on most things (a guess) */
#define FOLLOWS   (0.05f)     /* m that something may go through hair in a step and still have it on its side */
#define THIN      (0.05f)     /* m */
#define TABLE     (2048u)     /* a power of two */

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static gboolean
is_away (const GroomSpots *spots,
         const gfloat     *low,
         const gfloat     *high)
{
	return low[0] > spots->high[0] || high[0] < spots->low[0] || low[1] > spots->high[1] || high[1] < spots->low[1] || low[2] > spots->high[2] || high[2] < spots->low[2];
}

/* the nearest place of a simple shape to @p in its own space; FALSE for other shapes */
static gboolean
nearest_of (LrgPhysicsShape *shape,
            GroomV3          p,
            GroomV3         *out_at,
            GroomV3         *out_normal,
            gfloat          *out_round)
{
	switch (lrg_physics_shape_get_kind (shape))
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
	{
		const gfloat half = lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE ? lrg_physics_shape_get_half_height (shape) : 0.0f;
		const GroomV3 on = gv (0.0f, CLAMP (p.y, -half, half), 0.0f);

		*out_round = lrg_physics_shape_get_radius (shape);
		*out_normal = gv_unit_or (gv_sub (p, on), gv (1.0f, 0.0f, 0.0f));
		*out_at = gv_mad (on, *out_normal, *out_round);
		return TRUE;
	}
	case LRG_PHYSICS_SHAPE_KIND_PLANE:
	{
		gfloat way[3], far;

		(void) lrg_physics_shape_get_plane (shape, way, &far);
		*out_normal = gv_load (way);
		*out_at = gv_mad (p, *out_normal, far - gv_dot (p, *out_normal));
		*out_round = 0.0f;
		return TRUE;
	}
	case LRG_PHYSICS_SHAPE_KIND_BOX:
	{
		gfloat  h[3], q[3], in = G_MAXFLOAT;
		guint   k, best = 0, out = 0;
		GroomV3 at;

		lrg_physics_shape_get_half_extents (shape, h);
		gv_store (q, p);
		for (k = 0; k < 3; k++)
		{
			if (fabsf (q[k]) > h[k])
				out++;
			if (h[k] - fabsf (q[k]) < in)
			{
				in = h[k] - fabsf (q[k]);
				best = k;
			}
		}
		if (out == 0)
		{
			gfloat n[3] = { 0.0f, 0.0f, 0.0f };

			n[best] = q[best] < 0.0f ? -1.0f : 1.0f;
			q[best] = n[best] * h[best];
			*out_normal = gv_load (n);
			*out_at = gv_load (q);
			*out_round = 0.0f;
			return TRUE;
		}
		for (k = 0; k < 3; k++)
			q[k] = CLAMP (q[k], -h[k], h[k]);
		at = gv_load (q);
		*out_at = at;
		*out_normal = gv_unit_or (gv_sub (p, at), gv (0.0f, 1.0f, 0.0f));
		/* beside an edge or a corner it falls away */
		*out_round = out > 1 ? EDGE : 0.0f;
		return TRUE;
	}
	default:
		return FALSE;
	}
}

typedef struct
{
	const gfloat *before;                  /* a matrix, or: */
	gfloat        linear[3];
	gfloat        angular[3];
	gfloat        center[3];
} Going;

static GroomV3
speed_at (const Going *going,
          GroomV3      at,
          GroomV3      own,
          gfloat       dt)
{
	gfloat p[3], q[3];

	if (going->before == NULL)
		return gv_add (gv_load (going->linear), gv_cross (gv_load (going->angular), gv_sub (at, gv_load (going->center))));
	gv_store (p, own);
	lrg_math3d_transform_point (going->before, p, q);
	return gv_scale (gv_sub (at, gv_load (q)), 1.0f / dt);
}

static void
near_shape (GroomSpots      *spots,
            LrgPhysicsShape *shape,
            const gfloat    *now,
            const Going     *going,
            gfloat           dt,
            gfloat           grip)
{
	const LrgPhysicsShapeKind kind = lrg_physics_shape_get_kind (shape);
	const gboolean            simple = kind == LRG_PHYSICS_SHAPE_KIND_SPHERE || kind == LRG_PHYSICS_SHAPE_KIND_CAPSULE || kind == LRG_PHYSICS_SHAPE_KIND_BOX || kind == LRG_PHYSICS_SHAPE_KIND_PLANE;
	gfloat                    low[3], high[3];
	guint                     strand, i, k;
	g_autoptr(LrgPhysicsShape) probe = NULL;
	g_autoptr(GArray)          found = NULL;

	if (kind == LRG_PHYSICS_SHAPE_KIND_COMPOUND)
	{
		for (i = 0; i < lrg_physics_shape_get_child_count (shape); i++)
		{
			gfloat           place[3], turn[4], own[16], all[16], was[16];
			LrgPhysicsShape *child = lrg_physics_shape_get_child (shape, i, place, turn);
			Going            by = *going;

			if (child == NULL)
				continue;
			lrg_math3d_quat_to_matrix (turn, own);
			memcpy (own + 12, place, sizeof place);
			lrg_math3d_multiply (now, own, all);
			if (going->before != NULL)
			{
				lrg_math3d_multiply (going->before, own, was);
				by.before = was;
			}
			near_shape (spots, child, all, &by, dt, grip);
		}
		return;
	}
	if (kind != LRG_PHYSICS_SHAPE_KIND_PLANE)
	{
		lrg_physics_shape_get_world_bounds (shape, now, low, high);
		if (is_away (spots, low, high))
			return;
	}
	if (!simple)
	{
		probe = lrg_physics_shape_new_sphere (0.001f);
		found = g_array_new (FALSE, FALSE, sizeof (LrgContactManifold));
	}
	for (strand = 0; strand < spots->n / spots->per; strand++)
	{
		const guint first = strand * spots->per;

		if (!simple)
		{
			/* most strands are nowhere near a wall: one question for each */
			gfloat                     from[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, to[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT }, at[16], size = 0.0f;
			g_autoptr(LrgPhysicsShape) round = NULL;

			lrg_math3d_identity (at);
			for (i = first; i < first + spots->per; i++)
				for (k = 0; k < 3; k++)
				{
					from[k] = MIN (from[k], spots->points[3 * (gsize) i + k] - spots->reach[i]);
					to[k] = MAX (to[k], spots->points[3 * (gsize) i + k] + spots->reach[i]);
				}
			for (k = 0; k < 3; k++)
			{
				at[12 + k] = 0.5f * (from[k] + to[k]);
				size += 0.25f * (to[k] - from[k]) * (to[k] - from[k]);
			}
			round = lrg_physics_shape_new_sphere (sqrtf (size));
			g_array_set_size (found, 0);
			if (lrg_collide_shapes_all (shape, now, round, at, 0.0f, found) == 0)
				continue;
		}
		for (i = first + 1; i < first + spots->per; i++)
		{
			const GroomV3 p = gv_load (spots->points + 3 * (gsize) i);
			const GroomV3 off = gv (p.x - now[12], p.y - now[13], p.z - now[14]);
			GroomTouch    touch = { 0 };
			GroomV3       own;

			touch.grip = grip;
			own = gv (now[0] * off.x + now[1] * off.y + now[2] * off.z, now[4] * off.x + now[5] * off.y + now[6] * off.z, now[8] * off.x + now[9] * off.y + now[10] * off.z);
			if (simple)
			{
				GroomV3 at, n;

				if (!nearest_of (shape, own, &at, &n, &touch.radius))
					continue;
				touch.normal = gv (now[0] * n.x + now[4] * n.y + now[8] * n.z, now[1] * n.x + now[5] * n.y + now[9] * n.z, now[2] * n.x + now[6] * n.y + now[10] * n.z);
				touch.at = gv (now[0] * at.x + now[4] * at.y + now[8] * at.z + now[12], now[1] * at.x + now[5] * at.y + now[9] * at.z + now[13],
				               now[2] * at.x + now[6] * at.y + now[10] * at.z + now[14]);
				touch.velocity = speed_at (going, touch.at, at, dt);
				_lrg_groom_spots_add (spots, i, &touch);
				continue;
			}
			{
				gfloat at[16];
				guint  t, q;

				lrg_math3d_identity (at);
				gv_store (at + 12, p);
				g_array_set_size (found, 0);
				if (lrg_collide_shapes_all (shape, now, probe, at, spots->reach[i], found) == 0)
					continue;
				for (t = 0; t < found->len; t++)
				{
					const LrgContactManifold *one = &g_array_index (found, LrgContactManifold, t);
					gfloat                    deep = -G_MAXFLOAT;

					for (q = 0; q < one->n_points; q++)
						deep = MAX (deep, one->depths[q]);
					if (!(deep > -G_MAXFLOAT))
						continue;
					/* the probe has a millimetre */
					touch.normal = gv_load (one->normal);
					touch.at = gv_mad (p, touch.normal, deep - 0.001f);
					/* triangles have two sides and nothing within: hair stays on the one it is on */
					if ((kind == LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH || kind == LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD) &&
					    gv_dot (gv_sub (gv_load (spots->from + 3 * (gsize) i), touch.at), touch.normal) < 0.0f)
						touch.normal = gv_scale (touch.normal, -1.0f);
					touch.radius = 0.0f;
					touch.velocity = speed_at (going, touch.at, own, dt);
					_lrg_groom_spots_add (spots, i, &touch);
				}
			}
		}
	}
}

void
_lrg_groom_near_shape (GroomSpots      *spots,
                       LrgPhysicsShape *shape,
                       const gfloat    *now,
                       const gfloat    *before,
                       gfloat           dt,
                       gfloat           grip)
{
	Going going = { NULL, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };

	going.before = before;
	near_shape (spots, shape, now, &going, MAX (dt, 1e-5f), grip);
}

/* ==========================================================================
 * Points, by where they are
 * ========================================================================== */

typedef struct
{
	gfloat  size;
	guint  *first;      /* TABLE + 1 */
	guint  *listed;
	guint   n;
} Table;

static inline guint
place_of (gint x,
          gint y,
          gint z)
{
	return ((guint) x * 73856093u ^ (guint) y * 19349663u ^ (guint) z * 83492791u) & (TABLE - 1u);
}

/* only points in the box of @spots, @wider all round */
static void
table_make (Table            *table,
            const GroomSpots *spots,
            const gfloat     *points,
            const guint8     *leave,
            guint             n,
            gfloat            size)
{
	g_autofree guint *in = g_new (guint, MAX (n, 1u));
	guint             i, k;

	table->size = size;
	table->first = g_new0 (guint, TABLE + 1u);
	table->n = 0;
	for (i = 0; i < n; i++)
	{
		const gfloat *p = points + 3 * (gsize) i;

		in[i] = TABLE;
		if (leave != NULL && leave[i])
			continue;
		for (k = 0; k < 3 && p[k] > spots->low[k] - size && p[k] < spots->high[k] + size; k++)
			;
		if (k < 3)
			continue;
		in[i] = place_of ((gint) floorf (p[0] / size), (gint) floorf (p[1] / size), (gint) floorf (p[2] / size));
		table->first[in[i]]++;
		table->n++;
	}
	table->listed = g_new (guint, MAX (table->n, 1u));
	for (i = 0, k = 0; i <= TABLE; i++)
	{
		const guint many = i < TABLE ? table->first[i] : 0;

		k += many;
		table->first[i] = k;
	}
	/* backwards: each first ends where its cell begins */
	for (i = n; i-- > 0;)
		if (in[i] < TABLE)
			table->listed[--table->first[in[i]]] = i;
}

static void
table_clear (Table *table)
{
	g_free (table->first);
	g_free (table->listed);
}

/* the point nearest to @p within the size of a cell, G_MAXUINT for none.  @normals: (nullable):
 * then also the nearest one that looks the other way, as on the other side of a thin wall. */
static guint
table_find (const Table  *table,
            const gfloat *points,
            const gfloat *normals,
            const gfloat *p,
            guint        *out_other)
{
	/* its own cell first: then most others are farther off than what was found there */
	static const guint8 order[27] = { 13, 4, 10, 12, 14, 16, 22, 1, 3, 5, 7, 9, 11, 15, 17, 19, 21, 23, 25, 0, 2, 6, 8, 18, 20, 24, 26 };
	const gint          at[3] = { (gint) floorf (p[0] / table->size), (gint) floorf (p[1] / table->size), (gint) floorf (p[2] / table->size) };
	gfloat              best = table->size * table->size, away[3][3];
	guint               who = G_MAXUINT, c, i, k;

	for (k = 0; k < 3; k++)
	{
		const gfloat in = p[k] - (gfloat) at[k] * table->size;

		away[k][0] = in * in;
		away[k][1] = 0.0f;
		away[k][2] = (table->size - in) * (table->size - in);
	}
	for (c = 0; c < 27; c++)
	{
		const guint o = order[c], x_ = o % 3u, y_ = o / 3u % 3u, z_ = o / 9u;
		guint       cell;

		if (away[0][x_] + away[1][y_] + away[2][z_] >= best)
			continue;
		cell = place_of (at[0] + (gint) x_ - 1, at[1] + (gint) y_ - 1, at[2] + (gint) z_ - 1);
		for (i = table->first[cell]; i < table->first[cell + 1u]; i++)
		{
			const gfloat *q = points + 3 * (gsize) table->listed[i];
			const gfloat  x = q[0] - p[0], y = q[1] - p[1], z = q[2] - p[2], d = x * x + y * y + z * z;

			if (d < best || (d == best && table->listed[i] < who))
			{
				best = d;
				who = table->listed[i];
			}
		}
	}
	/* a wall that is farther off than this is on one side of it only */
	if (normals != NULL)
	{
		const gfloat *n = who != G_MAXUINT && best < THIN * THIN ? normals + 3 * (gsize) who : NULL;

		*out_other = G_MAXUINT;
		best = table->size * table->size;
		for (c = 0; n != NULL && c < 27; c++)
		{
			const guint o = order[c], x_ = o % 3u, y_ = o / 3u % 3u, z_ = o / 9u;
			guint       cell;

			if (away[0][x_] + away[1][y_] + away[2][z_] >= best)
				continue;
			cell = place_of (at[0] + (gint) x_ - 1, at[1] + (gint) y_ - 1, at[2] + (gint) z_ - 1);
			for (i = table->first[cell]; i < table->first[cell + 1u]; i++)
			{
				const gfloat *q = points + 3 * (gsize) table->listed[i], *m = normals + 3 * (gsize) table->listed[i];
				const gfloat  x = q[0] - p[0], y = q[1] - p[1], z = q[2] - p[2], d = x * x + y * y + z * z;

				if (d < best && n[0] * m[0] + n[1] * m[1] + n[2] * m[2] < 0.0f)
				{
					best = d;
					*out_other = table->listed[i];
				}
			}
		}
	}
	return who;
}

/* ==========================================================================
 * Nets of triangles
 * ========================================================================== */

/* the nearest place of a triangle, as shares of its corners (Ericson 2005, 5.1.5) */
static void
nearest_on (GroomV3 p,
            GroomV3 a,
            GroomV3 b,
            GroomV3 c,
            gfloat *w)
{
	const GroomV3 ab = gv_sub (b, a), ac = gv_sub (c, a), ap = gv_sub (p, a), bp = gv_sub (p, b), cp = gv_sub (p, c);
	const gfloat  d1 = gv_dot (ab, ap), d2 = gv_dot (ac, ap), d3 = gv_dot (ab, bp), d4 = gv_dot (ac, bp), d5 = gv_dot (ab, cp), d6 = gv_dot (ac, cp);
	const gfloat  va = d3 * d6 - d5 * d4, vb = d5 * d2 - d1 * d6, vc = d1 * d4 - d3 * d2;

	w[0] = w[1] = w[2] = 0.0f;
	if (d1 <= 0.0f && d2 <= 0.0f)
		w[0] = 1.0f;
	else if (d3 >= 0.0f && d4 <= d3)
		w[1] = 1.0f;
	else if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
	{
		w[1] = d1 / MAX (d1 - d3, 1e-20f);
		w[0] = 1.0f - w[1];
	}
	else if (d6 >= 0.0f && d5 <= d6)
		w[2] = 1.0f;
	else if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
	{
		w[2] = d2 / MAX (d2 - d6, 1e-20f);
		w[0] = 1.0f - w[2];
	}
	else if (va <= 0.0f && d4 - d3 >= 0.0f && d5 - d6 >= 0.0f)
	{
		w[2] = (d4 - d3) / MAX (d4 - d3 + d5 - d6, 1e-20f);
		w[1] = 1.0f - w[2];
	}
	else
	{
		const gfloat t = 1.0f / MAX (va + vb + vc, 1e-30f);

		w[1] = vb * t;
		w[2] = vc * t;
		w[0] = 1.0f - w[1] - w[2];
	}
}

/* From corner @at to the nearest one to @p, along the faces. */
static guint
climb (const GroomNet *net,
       guint           at,
       GroomV3         p)
{
	guint turn;

	if (at >= net->n || (net->leave != NULL && net->leave[at]))
		return G_MAXUINT;
	for (turn = 0; turn < 12; turn++)
	{
		const GroomV3 own = gv_sub (gv_load (net->points + 3 * (gsize) at), p);
		gfloat        best = gv_dot (own, own);
		guint         next = at, f, k;

		for (f = net->first[at]; f < net->first[at + 1u]; f++)
			for (k = 0; k < 3; k++)
			{
				const guint32 to = net->triangles[3 * (gsize) net->around[f] + k];
				GroomV3       off;

				if (to == at || (net->leave != NULL && net->leave[to]))
					continue;
				off = gv_sub (gv_load (net->points + 3 * (gsize) to), p);
				if (gv_dot (off, off) < best)
				{
					best = gv_dot (off, off);
					next = to;
				}
			}
		if (next == at)
			break;
		at = next;
	}
	return at;
}

/* Whether the way from @a to @b goes through a triangle of @net round the corner @near_by, from
 * its outer side or, of a sheet, from either: where, and the way back. */
static gboolean
goes_through (const GroomNet *net,
              guint           near_by,
              GroomV3         a,
              GroomV3         b,
              GroomV3        *out_at,
              GroomV3        *out_back,
              guint          *out_face)
{
	const GroomV3 d = gv_sub (b, a);
	guint         f;

	for (f = net->first[near_by]; f < net->first[near_by + 1u]; f++)
	{
		const guint32 *t = net->triangles + 3 * (gsize) net->around[f];
		GroomV3        o, ab, ac, n, h, q;
		gfloat         det, u, v, s;

		if (net->leave != NULL && (net->leave[t[0]] || net->leave[t[1]] || net->leave[t[2]]))
			continue;
		o = gv_load (net->points + 3 * (gsize) t[0]);
		ab = gv_sub (gv_load (net->points + 3 * (gsize) t[1]), o);
		ac = gv_sub (gv_load (net->points + 3 * (gsize) t[2]), o);
		n = gv_cross (ab, ac);
		if (net->rims == NULL && gv_dot (d, n) >= 0.0f)
			continue;
		h = gv_cross (d, ac);
		det = gv_dot (ab, h);
		if (fabsf (det) < 1e-14f)
			continue;
		q = gv_sub (a, o);
		u = gv_dot (q, h) / det;
		h = gv_cross (q, ab);
		v = gv_dot (d, h) / det;
		s = gv_dot (ac, h) / det;
		if (u < -0.02f || v < -0.02f || u + v > 1.02f || s < 0.0f || s > 1.0f)
			continue;
		*out_at = gv_mad (a, d, s);
		*out_back = gv_unit_or (gv_scale (n, gv_dot (d, n) < 0.0f ? 1.0f : -1.0f), gv (0.0f, 1.0f, 0.0f));
		*out_face = net->around[f];
		return TRUE;
	}
	return FALSE;
}

void
_lrg_groom_near_net (GroomSpots     *spots,
                     const GroomNet *net,
                     gpointer        marks,
                     gfloat          dt)
{
	const gboolean is_sheet = net->rims != NULL;
	guint32       *faces = is_sheet ? NULL : marks, *places = is_sheet ? NULL : (guint32 *) marks + spots->n;
	gboolean       wrong = FALSE;        /* this far along the strand it is on the other side than its root */
	gfloat low[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat fast = 0.0f, longest = 0.0f, size = 0.0f;
	Table  table;
	guint  i, k, f, before = G_MAXUINT, often;

	for (i = 0; i < net->n; i++)
	{
		if (net->leave != NULL && net->leave[i])
			continue;
		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], net->points[3 * (gsize) i + k]);
			high[k] = MAX (high[k], net->points[3 * (gsize) i + k]);
		}
		if (net->velocities != NULL)
			fast = MAX (fast, gv_dot (gv_load (net->velocities + 3 * (gsize) i), gv_load (net->velocities + 3 * (gsize) i)));
	}
	if (net->n == 0 || is_away (spots, low, high))
		return;
	/* cells as large as the farthest anybody asks, and as an edge of the net is long */
	for (i = 0; i < spots->n; i += spots->per)
		size = MAX (size, spots->reach[i + spots->per - 1]);
	for (i = 0; i < net->n && i < 200u; i++)
		if (net->first[i] < net->first[i + 1u] && net->leave == NULL)
		{
			const guint32 *t = net->triangles + 3 * (gsize) net->around[net->first[i]];

			longest = MAX (longest, gv_len (gv_sub (gv_load (net->points + 3 * (gsize) t[0]), gv_load (net->points + 3 * (gsize) t[1]))));
		}
	size = MIN (MAX (size + (is_sheet ? MIN (sqrtf (fast) * dt, 0.1f) : 0.0f), longest) + net->thick, 0.2f);
	/* On skin that goes slowly each place is looked for among all corners now and then, and between
	 * among those round the last one: nothing gets farther than 2 cm in the meantime. */
	often = faces != NULL ? (guint) CLAMP (0.02f / MAX (sqrtf (fast) * dt, 1e-6f), 1.0f, 4.0f) : 1u;
	table_make (&table, spots, net->points, net->leave, net->n, size);
	for (i = 0; i < spots->n && table.n > 0; i++)
	{
		const GroomV3 p = gv_load (spots->points + 3 * (gsize) i);
		GroomTouch    touch = { 0 };
		guint         nearest, other = G_MAXUINT, turn;
		gfloat        best = G_MAXFLOAT, over;
		GroomV3       away;
		gboolean      at_rim = FALSE;
		guint         face = G_MAXUINT;

		if (i % spots->per <= 1)
		{
			before = G_MAXUINT;
			wrong = FALSE;
		}
		if (i % spots->per == 0)
			continue;
		if (faces != NULL && often > 1u && (i / spots->per + spots->turn) % often != 0 && places[2 * i] != 0)
		{
			nearest = climb (net, places[2 * i] - 1u, p);
			other = places[2 * i + 1u] != 0 ? climb (net, places[2 * i + 1u] - 1u, p) : G_MAXUINT;
		}
		else
			nearest = table_find (&table, net->points, is_sheet ? NULL : net->normals, spots->points + 3 * (gsize) i, &other);
		if (faces != NULL)
		{
			places[2 * i] = nearest + 1u;
			places[2 * i + 1u] = other + 1u;
		}
		if (nearest != G_MAXUINT && nearest == other)
			other = G_MAXUINT;
		if (nearest == G_MAXUINT)
		{
			if (faces != NULL)
				faces[i] = 0;
			before = G_MAXUINT;
			continue;
		}
		memset (&touch, 0, sizeof touch);
		for (turn = 0; turn < (other != G_MAXUINT ? 2u : 1u); turn++)
		for (f = net->first[turn == 0 ? nearest : other]; f < net->first[(turn == 0 ? nearest : other) + 1u]; f++)
		{
			const guint32 *t = net->triangles + 3 * (gsize) net->around[f];
			gfloat         w[3], d;
			GroomV3        on;

			if (net->leave != NULL && (net->leave[t[0]] || net->leave[t[1]] || net->leave[t[2]]))
				continue;
			nearest_on (p, gv_load (net->points + 3 * (gsize) t[0]), gv_load (net->points + 3 * (gsize) t[1]), gv_load (net->points + 3 * (gsize) t[2]), w);
			on = gv_add (gv_scale (gv_load (net->points + 3 * (gsize) t[0]), w[0]), gv_add (gv_scale (gv_load (net->points + 3 * (gsize) t[1]), w[1]), gv_scale (gv_load (net->points + 3 * (gsize) t[2]), w[2])));
			d = gv_dot (gv_sub (p, on), gv_sub (p, on));
			if (d >= best)
				continue;
			best = d;
			face = net->around[f];
			touch.at = on;
			touch.normal = gv (0.0f, 0.0f, 0.0f);
			touch.velocity = gv (0.0f, 0.0f, 0.0f);
			for (k = 0; k < 3; k++)
			{
				touch.normal = gv_mad (touch.normal, gv_load (net->normals + 3 * (gsize) t[k]), w[k]);
				if (net->velocities != NULL)
					touch.velocity = gv_mad (touch.velocity, gv_load (net->velocities + 3 * (gsize) t[k]), w[k]);
			}
			/* beyond the edge of a sheet there is nothing to be on a side of */
			at_rim = net->rims != NULL;
			for (k = 0; k < 3 && at_rim; k++)
				at_rim = !(w[k] > 1e-4f) || net->rims[t[k]];
		}
		if (!(best < G_MAXFLOAT))
			continue;
		touch.normal = gv_unit_or (touch.normal, gv (0.0f, 1.0f, 0.0f));
		away = gv_sub (p, touch.at);
		over = gv_dot (away, touch.normal);
		/* Hair is one from its root to its tip: when it goes through something between two of
		 * its places, the farther one comes back to the side of the other. */
		{
			const guint   first = before;
			const GroomV3 from = gv_load (spots->points + 3 * (gsize) i - 3);
			GroomV3       on, back;
			guint         which;

			before = nearest;
			if (!at_rim && (is_sheet || i % spots->per > 1) &&
			    (goes_through (net, nearest, from, p, &on, &back, &which) || (other != G_MAXUINT && goes_through (net, other, from, p, &on, &back, &which)) ||
			     (first != G_MAXUINT && first != nearest && goes_through (net, first, from, p, &on, &back, &which))))
			{
				if (is_sheet)
					wrong = !wrong;
				else
				{
					faces[i] = which + 1u;
					touch.at = gv_mad (on, back, net->thick);
					touch.normal = back;
					touch.grip = net->grip;
					_lrg_groom_spots_add (spots, i, &touch);
					continue;
				}
			}
		}
		if (faces != NULL)
		{
			/* What got more than half way through a collar or an arm since the last step has the
			 * other side of it nearer now.  It goes back to where it was. */
			if (over > -0.003f)
			{
				const guint32 last = faces[i];

				faces[i] = face + 1u;
				/* between two that are as near hair lies on the one it lay on, and is not thrown
				 * to and fro */
				if (last != 0 && last - 1u < net->n_triangles && last - 1u != face)
				{
					const guint32 *t = net->triangles + 3 * (gsize) (last - 1u);

					if (net->leave == NULL || !(net->leave[t[0]] || net->leave[t[1]] || net->leave[t[2]]))
					{
						const GroomV3 a = gv_load (net->points + 3 * (gsize) t[0]), b = gv_load (net->points + 3 * (gsize) t[1]), c = gv_load (net->points + 3 * (gsize) t[2]);
						const GroomV3 n = gv_unit_or (gv_cross (gv_sub (b, a), gv_sub (c, a)), touch.normal);
						gfloat        w[3];
						GroomV3       on, off;

						nearest_on (p, a, b, c, w);
						on = gv_add (gv_scale (a, w[0]), gv_add (gv_scale (b, w[1]), gv_scale (c, w[2])));
						off = gv_sub (p, on);
						if (gv_len (off) < gv_len (away) + 0.004f && gv_dot (off, n) > 0.0f && gv_dot (n, touch.normal) < 0.8f)
						{
							touch.at = on;
							touch.normal = n;
							away = off;
							over = gv_dot (off, n);
							faces[i] = last;
						}
					}
				}
			}
			else if (faces[i] != 0 && faces[i] - 1u < net->n_triangles && faces[i] - 1u != face)
			{
				const guint32 *t = net->triangles + 3 * (gsize) (faces[i] - 1u);

				if (net->leave == NULL || !(net->leave[t[0]] || net->leave[t[1]] || net->leave[t[2]]))
				{
					const GroomV3 a = gv_load (net->points + 3 * (gsize) t[0]), b = gv_load (net->points + 3 * (gsize) t[1]), c = gv_load (net->points + 3 * (gsize) t[2]);
					const GroomV3 n = gv_unit_or (gv_cross (gv_sub (b, a), gv_sub (c, a)), touch.normal);
					gfloat        w[3];
					GroomV3       on, off;

					nearest_on (p, a, b, c, w);
					on = gv_add (gv_scale (a, w[0]), gv_add (gv_scale (b, w[1]), gv_scale (c, w[2])));
					off = gv_sub (p, on);
					if (gv_dot (n, touch.normal) < 0.3f && gv_len (off) < FOLLOWS && gv_dot (off, n) < 0.0f)
					{
						touch.at = on;
						touch.normal = n;
						away = off;
						over = gv_dot (off, n);
					}
				}
			}
		}
		if (is_sheet)
		{
			if (at_rim)
			{
				/* beyond the edge there is nothing to be on a side of */
				touch.normal = gv_unit_or (away, touch.normal);
				touch.radius = EDGE;
				touch.at = gv_mad (touch.at, touch.normal, net->thick + 0.001f);
				touch.grip = net->grip;
				_lrg_groom_spots_add (spots, i, &touch);
				continue;
			}
			/* it belongs on the side of its root, whichever way that looks here */
			if ((over < 0.0f) != wrong)
			{
				touch.normal = gv_scale (touch.normal, -1.0f);
				over = -over;
			}
		}
		/* outside, the way out is straight away from the nearest place: over an edge as well */
		if (over > 0.002f && gv_dot (away, touch.normal) > 0.2f * gv_len (away))
			touch.normal = gv_unit_or (away, touch.normal);
		touch.at = gv_mad (touch.at, touch.normal, net->thick);
		touch.grip = net->grip;
		if (net->round != NULL && face != G_MAXUINT)
		{
			const guint32 *t = net->triangles + 3 * (gsize) face;

			/* all of it round */
			if (net->round[t[0]] > 0.0f && net->round[t[1]] > 0.0f && net->round[t[2]] > 0.0f)
				touch.radius = MIN (net->round[t[0]], MIN (net->round[t[1]], net->round[t[2]]));
		}
		_lrg_groom_spots_add (spots, i, &touch);
	}
	table_clear (&table);
}

void
_lrg_groom_near_line (GroomSpots   *spots,
                      const gfloat *points,
                      const gfloat *velocities,
                      guint         n,
                      gfloat        radius,
                      gfloat        grip)
{
	guint i, j, k;

	for (j = 0; j + 1u < n; j++)
	{
		const GroomV3 a = gv_load (points + 3 * (gsize) j), b = gv_load (points + 3 * (gsize) j + 3), e = gv_sub (b, a);
		gfloat        low[3], high[3];

		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (points[3 * (gsize) j + k], points[3 * (gsize) j + 3 + k]) - radius;
			high[k] = MAX (points[3 * (gsize) j + k], points[3 * (gsize) j + 3 + k]) + radius;
		}
		if (is_away (spots, low, high))
			continue;
		for (i = 0; i < spots->n; i++)
		{
			const gfloat *p = spots->points + 3 * (gsize) i;
			const gfloat  reach = spots->reach[i];
			GroomTouch    touch = { 0 };
			gfloat        t;

			if (i % spots->per == 0 || p[0] < low[0] - reach || p[0] > high[0] + reach || p[1] < low[1] - reach || p[1] > high[1] + reach || p[2] < low[2] - reach || p[2] > high[2] + reach)
				continue;
			t = CLAMP (gv_dot (gv_sub (gv_load (p), a), e) / MAX (gv_dot (e, e), 1e-12f), 0.0f, 1.0f);
			touch.normal = gv_unit_or (gv_sub (gv_load (p), gv_mad (a, e, t)), gv (0.0f, 1.0f, 0.0f));
			touch.at = gv_mad (gv_mad (a, e, t), touch.normal, radius);
			touch.radius = radius;
			touch.is_long = TRUE;
			touch.grip = grip;
			touch.velocity = velocities != NULL ? gv_mix (gv_load (velocities + 3 * (gsize) j), gv_load (velocities + 3 * (gsize) j + 3), t) : gv (0.0f, 0.0f, 0.0f);
			_lrg_groom_spots_add (spots, i, &touch);
		}
	}
}

/* ==========================================================================
 * A level
 * ========================================================================== */

typedef struct
{
	gdouble    looked;       /* fixed time of the level */
	GPtrArray *cloths;       /* LrgClothComponent */
	GPtrArray *ropes;        /* LrgRopeComponent */
	GArray    *planes;       /* guint: bodies without a box */
	GPtrArray *hair;         /* LrgGroomMotion, not owned */
} Level;

static const GroomPeople *people = NULL;

void
_lrg_groom_near_set_people (const GroomPeople *them)
{
	people = them;
}

static void
level_free (gpointer data)
{
	Level *level = data;

	g_clear_pointer (&level->cloths, g_ptr_array_unref);
	g_clear_pointer (&level->ropes, g_ptr_array_unref);
	g_array_unref (level->planes);
	g_ptr_array_unref (level->hair);
	g_free (level);
}

/* somebody new may be in the middle of the hair before the next look */
static void
look_again (LrgWorld3D  *world,
            LrgEntity3D *entity,
            gpointer     data)
{
	(void) world;
	(void) entity;
	((Level *) data)->looked = -1.0;
}

static Level *
level_of (LrgWorld3D *world)
{
	Level *level = g_object_get_data (G_OBJECT (world), WORLD_KEY);

	if (level != NULL)
		return level;
	level = g_new0 (Level, 1);
	level->looked = -1.0;
	level->planes = g_array_new (FALSE, FALSE, sizeof (guint));
	level->hair = g_ptr_array_new ();
	g_object_set_data_full (G_OBJECT (world), WORLD_KEY, level, level_free);
	g_signal_connect (world, "entity-added", G_CALLBACK (look_again), level);
	return level;
}

/* the level a head of hair is in, and when it was last moved there */
typedef struct
{
	GWeakRef world;
	gdouble  at;
} Entered;

void
_lrg_groom_near_enter (LrgGroomMotion *motion,
                       LrgWorld3D     *world)
{
	Entered    *was = g_object_get_data (G_OBJECT (motion), WORLD_KEY);
	LrgWorld3D *old = was != NULL ? g_weak_ref_get (&was->world) : NULL;

	if (old != NULL && old != world)
		(void) g_ptr_array_remove (level_of (old)->hair, motion);
	if (world != NULL && old != world)
		g_ptr_array_add (level_of (world)->hair, motion);
	if (was == NULL)
	{
		was = g_new0 (Entered, 1);
		g_weak_ref_init (&was->world, world);
		g_object_set_data (G_OBJECT (motion), WORLD_KEY, was);
	}
	else
		g_weak_ref_set (&was->world, world);
	was->at = world != NULL ? lrg_world3d_get_fixed_time (world) : 0.0;
	g_clear_object (&old);
	if (world == NULL)
	{
		g_object_set_data (G_OBJECT (motion), WORLD_KEY, NULL);
		g_weak_ref_clear (&was->world);
		g_free (was);
	}
}

static void
look_through (Level      *level,
              LrgWorld3D *world)
{
	const gdouble     now = lrg_world3d_get_fixed_time (world);
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	guint             i;

	if (level->looked >= 0.0 && now >= level->looked && now < level->looked + AGAIN)
		return;
	level->looked = now;
	g_clear_pointer (&level->cloths, g_ptr_array_unref);
	g_clear_pointer (&level->ropes, g_ptr_array_unref);
	level->cloths = lrg_world3d_get_components_of_type (world, LRG_TYPE_CLOTH_COMPONENT);
	level->ropes = lrg_world3d_get_components_of_type (world, LRG_TYPE_ROPE_COMPONENT);
	/* they may be gone before the next look */
	for (i = 0; i < level->cloths->len; i++)
		g_object_ref (g_ptr_array_index (level->cloths, i));
	for (i = 0; i < level->ropes->len; i++)
		g_object_ref (g_ptr_array_index (level->ropes, i));
	g_ptr_array_set_free_func (level->cloths, g_object_unref);
	g_ptr_array_set_free_func (level->ropes, g_object_unref);
	g_array_set_size (level->planes, 0);
	if (physics != NULL)
	{
		g_autoptr(GArray) ids = lrg_dynamics_world_get_body_ids (physics);

		for (i = 0; ids != NULL && i < ids->len; i++)
		{
			LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (physics, g_array_index (ids, guint, i));

			if (shape != NULL && lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_PLANE)
				g_array_append_val (level->planes, g_array_index (ids, guint, i));
		}
	}
}

static void
near_body (GroomSpots       *spots,
           LrgDynamicsWorld *physics,
           guint             body,
           gfloat            dt)
{
	LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (physics, body);
	gfloat           at[16];
	Going            going = { NULL, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } };

	if (shape == NULL || lrg_dynamics_world_get_sensor (physics, body) || !lrg_dynamics_world_get_transform (physics, body, at, NULL))
		return;
	if (!lrg_dynamics_world_get_linear_velocity (physics, body, going.linear, NULL))
		memset (going.linear, 0, sizeof going.linear);
	if (!lrg_dynamics_world_get_angular_velocity (physics, body, going.angular, NULL))
		memset (going.angular, 0, sizeof going.angular);
	memcpy (going.center, at + 12, sizeof going.center);
	near_shape (spots, shape, at, &going, dt, GRIP);
}

/* the triangles round each corner of a net, once for as long as it has these */
typedef struct
{
	const guint32 *of;
	guint          n;
	guint          n_triangles;
	guint32       *first;
	guint32       *around;
	guint8        *rims;
} Round;

static void
round_free (gpointer data)
{
	Round *it = data;

	g_free (it->first);
	g_free (it->around);
	g_free (it->rims);
	g_free (it);
}

static const Round *
round_of (GObject       *thing,
          const guint32 *triangles,
          guint          n_triangles,
          guint          n)
{
	Round *it = g_object_get_data (thing, NET_KEY);
	guint  f, k, j, i;

	if (it != NULL && it->of == triangles && it->n == n && it->n_triangles == n_triangles)
		return it;
	it = g_new0 (Round, 1);
	it->of = triangles;
	it->n = n;
	it->n_triangles = n_triangles;
	it->first = g_new0 (guint32, n + 2u);
	it->around = g_new0 (guint32, 3 * MAX (n_triangles, 1u));
	it->rims = g_new0 (guint8, MAX (n, 1u));
	for (f = 0; f < 3 * n_triangles; f++)
		if (triangles[f] < n)
			it->first[triangles[f] + 2u]++;
	for (k = 0; k < n; k++)
		it->first[k + 2u] += it->first[k + 1u];
	for (f = 0; f < n_triangles; f++)
		for (k = 0; k < 3; k++)
			if (triangles[3 * f + k] < n)
				it->around[it->first[triangles[3 * f + k] + 1u]++] = f;
	/* a corner is at the rim when some edge of it has one triangle only */
	for (i = 0; i < n; i++)
		for (f = it->first[i]; f < it->first[i + 1u] && !it->rims[i]; f++)
			for (k = 0; k < 3; k++)
			{
				const guint32 other = triangles[3 * it->around[f] + k];
				guint         many = 0;

				if (other == i)
					continue;
				for (j = it->first[i]; j < it->first[i + 1u]; j++)
				{
					const guint32 *t = triangles + 3 * it->around[j];

					many += t[0] == other || t[1] == other || t[2] == other;
				}
				it->rims[i] = it->rims[i] || many < 2;
			}
	g_object_set_data_full (thing, NET_KEY, it, round_free);
	return it;
}

/* a net as it was, for a thread that looks at it later */
typedef struct
{
	GroomNet net;
	gpointer marks;
} NetThen;

static void
net_then_free (gpointer data)
{
	NetThen *it = data;

	g_free ((gpointer) it->net.points);
	g_free ((gpointer) it->net.normals);
	g_free ((gpointer) it->net.velocities);
	g_free ((gpointer) it->net.triangles);
	g_free ((gpointer) it->net.first);
	g_free ((gpointer) it->net.around);
	g_free ((gpointer) it->net.rims);
	g_free (it);
}

static void
net_then_run (GroomSpots *spots,
              gpointer    data,
              gfloat      dt)
{
	const NetThen *it = data;

	_lrg_groom_near_net (spots, &it->net, it->marks, dt);
}

static void
net_later (LrgGroomMotion *motion,
           const GroomNet *net,
           gpointer        marks)
{
	NetThen *it = g_new0 (NetThen, 1);

	it->net = *net;
	it->marks = marks;
	it->net.points = g_memdup2 (net->points, 3 * (gsize) net->n * sizeof (gfloat));
	it->net.normals = g_memdup2 (net->normals, 3 * (gsize) net->n * sizeof (gfloat));
	it->net.velocities = net->velocities != NULL ? g_memdup2 (net->velocities, 3 * (gsize) net->n * sizeof (gfloat)) : NULL;
	it->net.triangles = g_memdup2 (net->triangles, 3 * (gsize) net->n_triangles * sizeof (guint32));
	it->net.first = g_memdup2 (net->first, ((gsize) net->n + 1u) * sizeof (guint32));
	it->net.around = g_memdup2 (net->around, 3 * (gsize) net->n_triangles * sizeof (guint32));
	it->net.rims = net->rims != NULL ? g_memdup2 (net->rims, net->n) : NULL;
	_lrg_groom_motion_later (motion, net_then_run, it, net_then_free);
}

static void
near_cloth (GroomSpots     *spots,
            LrgGroomMotion *motion,
            LrgCloth       *cloth)
{
	GroomNet     net = { 0 };
	const Round *around;
	gfloat       low[3], high[3], thick = 0.0f;
	guint        n = 0, n_indices = 0, k;

	if (cloth == NULL || !lrg_cloth_get_bounds (cloth, low, high))
		return;
	for (k = 0; k < 3; k++)
	{
		low[k] -= 0.05f;
		high[k] += 0.05f;
	}
	if (is_away (spots, low, high))
		return;
	net.points = lrg_cloth_get_positions (cloth, &n);
	net.normals = lrg_cloth_get_normals (cloth, NULL);
	net.velocities = lrg_cloth_get_velocities (cloth, NULL);
	net.triangles = lrg_cloth_get_indices (cloth, &n_indices);
	if (net.points == NULL || net.normals == NULL || net.triangles == NULL || n_indices < 3)
		return;
	net.n = n / 3;
	net.n_triangles = n_indices / 3;
	around = round_of (G_OBJECT (cloth), net.triangles, n_indices / 3, net.n);
	net.first = around->first;
	net.around = around->around;
	net.rims = around->rims;
	g_object_get (cloth, "thickness", &thick, NULL);
	/* it is drawn as thin as a sheet: hair only has to be clear of that */
	net.thick = CLAMP (0.5f * thick, 0.0f, 0.002f);
	net.grip = GRIP;
	net_later (motion, &net, NULL);
}

/* where a rope was: it does not say how fast it goes */
typedef struct
{
	gdouble at;
	gdouble step;
	GArray *before;
	GArray *now;
} RopeWas;

static void
rope_was_free (gpointer data)
{
	RopeWas *was = data;

	g_array_unref (was->before);
	g_array_unref (was->now);
	g_free (was);
}

static void
near_rope (GroomSpots       *spots,
           LrgRopeComponent *component,
           gdouble           now)
{
	LrgRope            *rope = lrg_rope_component_get_rope (component);
	RopeWas            *was;
	const gfloat       *points;
	g_autofree gfloat  *velocities = NULL;
	gfloat              radius = 0.008f;
	guint               n = 0, i;

	/* it counts points and not numbers */
	if (rope == NULL || (points = lrg_rope_get_points (rope, &n)) == NULL)
		return;
	n *= 3;
	g_object_get (component, "radius", &radius, NULL);
	was = g_object_get_data (G_OBJECT (rope), ROPE_KEY);
	if (was == NULL)
	{
		was = g_new0 (RopeWas, 1);
		was->at = now;
		was->before = g_array_new (FALSE, FALSE, sizeof (gfloat));
		was->now = g_array_new (FALSE, FALSE, sizeof (gfloat));
		g_array_append_vals (was->now, points, n);
		g_object_set_data_full (G_OBJECT (rope), ROPE_KEY, was, rope_was_free);
	}
	if (now > was->at)
	{
		GArray *old = was->before;

		was->before = was->now;
		was->now = old;
		g_array_set_size (old, 0);
		g_array_append_vals (old, points, n);
		was->step = now - was->at;
		was->at = now;
	}
	velocities = g_new0 (gfloat, MAX (n, 1u));
	for (i = 0; i < n && was->before->len == n && was->step > 1e-5 && was->step < 0.1; i++)
		velocities[i] = CLAMP ((points[i] - g_array_index (was->before, gfloat, i)) / (gfloat) was->step, -20.0f, 20.0f);
	_lrg_groom_near_line (spots, points, velocities, n / 3, radius, GRIP);
}

/* somebody else's hair as it was when this step began */
typedef struct
{
	guint    n;        /* nodes */
	guint    m;        /* in a strand */
	guint   *many;
	gfloat  *points;
	GroomV3 *velocities;
	gfloat   size;
	gfloat   radius;
} HairThen;

static void
hair_then_free (gpointer data)
{
	HairThen *it = data;

	g_free (it->many);
	g_free (it->points);
	g_free (it->velocities);
	g_free (it);
}

static void hair_then_run (GroomSpots *spots,
                           gpointer    data,
                           gfloat      dt);

/* Whether somebody still moves it: hair that is switched off, or too far off for that, would else
 * stay in the air where it was last, for others to walk into. */
static gboolean
is_there (LrgGroomMotion *other,
          LrgWorld3D     *world)
{
	const Entered *entered = g_object_get_data (G_OBJECT (other), WORLD_KEY);

	return entered != NULL && lrg_world3d_get_fixed_time (world) - entered->at < 0.25;
}

/* Somebody else's hair: each of their guides is as thick as the lock it stands for. */
static void
near_hair (GroomSpots     *spots,
           LrgGroomMotion *motion,
           LrgGroomMotion *other)
{
	const GroomSolve *s = _lrg_groom_motion_peek_solve (other);
	const guint       n = s->n * s->m;
	HairThen         *it;
	gfloat            low[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT }, high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT }, size = 0.0f;
	guint             i, k;

	/* one that nobody has seen yet */
	if (!s->is_seen || n == 0)
		return;
	it = g_new0 (HairThen, 1);
	it->points = g_new (gfloat, 3 * (gsize) n);
	for (i = 0; i < n; i++)
	{
		gv_store (it->points + 3 * (gsize) i, _lrg_groom_solve_get_seen (s, i));
		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], it->points[3 * (gsize) i + k]);
			high[k] = MAX (high[k], it->points[3 * (gsize) i + k]);
		}
		size = MAX (size, s->length[i]);
	}
	if (is_away (spots, low, high))
	{
		hair_then_free (it);
		return;
	}
	it->n = n;
	it->m = s->m;
	it->many = g_memdup2 (s->many, s->n * sizeof *s->many);
	it->velocities = g_memdup2 (s->seen_v, n * sizeof *s->seen_v);
	/* there is hair between their guides, too */
	it->radius = 0.5f * MAX ((gfloat) _lrg_groom_motion_get_room (other), 0.9f * _lrg_groom_motion_get_apart (other));
	it->size = size;
	_lrg_groom_motion_later (motion, hair_then_run, it, hair_then_free);
}

static void
hair_then_run (GroomSpots *spots,
               gpointer    data,
               gfloat      dt)
{
	const HairThen *s = data;
	const guint     n = s->n;
	const gfloat    radius = s->radius, *points = s->points;
	gfloat          size = s->size;
	Table           table;
	guint           i, e;

	(void) dt;
	size = MIN (MAX (size, 0.03f) + radius, 0.1f);
	table_make (&table, spots, points, NULL, n, size);
	for (i = 0; i < spots->n && table.n > 0; i++)
	{
		const GroomV3 p = gv_load (spots->points + 3 * (gsize) i);
		const guint   at = i % spots->per > 0 ? table_find (&table, points, NULL, spots->points + 3 * (gsize) i, NULL) : G_MAXUINT;
		GroomTouch    touch = { 0 };
		gfloat        best = G_MAXFLOAT;

		if (at == G_MAXUINT)
			continue;
		memset (&touch, 0, sizeof touch);
		for (e = 0; e < 2; e++)
		{
			const guint a = e == 0 ? at : at - 1u;
			GroomV3     from, way, on;
			gfloat      t, d;

			if ((e == 0 && at % s->m + 1u >= s->many[at / s->m]) || (e == 1 && at % s->m == 0))
				continue;
			from = gv_load (points + 3 * (gsize) a);
			way = gv_sub (gv_load (points + 3 * (gsize) a + 3), from);
			t = CLAMP (gv_dot (gv_sub (p, from), way) / MAX (gv_dot (way, way), 1e-12f), 0.0f, 1.0f);
			on = gv_mad (from, way, t);
			d = gv_len (gv_sub (p, on));
			if (d >= best)
				continue;
			best = d;
			touch.normal = gv_unit_or (gv_sub (p, on), gv (0.0f, 1.0f, 0.0f));
			touch.at = gv_mad (on, touch.normal, radius);
			touch.velocity = gv_mix (s->velocities[a], s->velocities[a + 1u], t);
		}
		if (!(best < G_MAXFLOAT))
			continue;
		touch.radius = radius;
		touch.grip = 0.15f;
		/* both give way: each half of it */
		_lrg_groom_spots_add (spots, i, &touch);
	}
	table_clear (&table);
}

static void
near_soft (GroomSpots     *spots,
           LrgGroomMotion *motion,
           LrgSoftThing   *thing)
{
	gfloat low[3], high[3];
	guint  n = 0, i;

	if (!lrg_soft_thing_get_bounds (thing, low, high) || is_away (spots, low, high))
		return;
	if (LRG_IS_SOFT_BODY (thing))
	{
		GroomNet     net = { 0 };
		guint        n_triangles = 0;
		const Round *around;

		net.points = lrg_soft_thing_get_points (thing, &n);
		net.normals = lrg_soft_body_get_normals (LRG_SOFT_BODY (thing), NULL);
		net.velocities = lrg_soft_thing_get_velocities (thing, NULL);
		net.triangles = lrg_soft_body_get_triangles (LRG_SOFT_BODY (thing), &n_triangles);
		if (net.points == NULL || net.normals == NULL || net.triangles == NULL)
			return;
		net.n = n / 3;
		net.n_triangles = n_triangles / 3u;
		around = round_of (G_OBJECT (thing), net.triangles, n_triangles / 3u, net.n);
		net.first = around->first;
		net.around = around->around;
		net.grip = GRIP;
		net_later (motion, &net, _lrg_groom_motion_get_marks (motion, thing, 12 * spots->n));
	}
	else if (LRG_IS_SOFT_RODS (thing))
	{
		const gfloat *points = lrg_soft_thing_get_points (thing, &n), *velocities = lrg_soft_thing_get_velocities (thing, NULL), *radii = lrg_soft_rods_get_radii (LRG_SOFT_RODS (thing), NULL);

		for (i = 0; points != NULL && i < lrg_soft_rods_get_n_strands (LRG_SOFT_RODS (thing)); i++)
		{
			guint first, many;

			if (lrg_soft_rods_get_strand (LRG_SOFT_RODS (thing), i, &first, &many) && many > 1)
				_lrg_groom_near_line (spots, points + 3 * (gsize) first, velocities != NULL ? velocities + 3 * (gsize) first : NULL, many, radii != NULL ? radii[first] : 0.002f, GRIP);
		}
	}
}

static gboolean
is_of (LrgWorld3D  *world,
       guint        body,
       LrgEntity3D *entity)
{
	LrgEntity3D *it = lrg_world3d_find_body_entity (world, body);

	for (; it != NULL; it = lrg_entity3d_get_parent (it))
		if (it == entity)
			return TRUE;
	return FALSE;
}

#define COMES_FROM (0.6f)     /* m: as far as something at 8 m/s goes in four steps */
#define COMES_AT   (0.35f)    /* m/s */

gboolean
_lrg_groom_near_comes (LrgWorld3D   *world,
                       LrgEntity3D  *entity,
                       const gfloat *low,
                       const gfloat *high)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	g_autoptr(GArray) found = NULL;
	gfloat            from[3], to[3], v[3];
	guint             i, k;

	if (physics == NULL)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		from[k] = low[k] - COMES_FROM;
		to[k] = high[k] + COMES_FROM;
	}
	found = lrg_dynamics_world_overlap_aabb (physics, from, to, G_MAXUINT32);
	for (i = 0; found != NULL && i < found->len; i++)
	{
		const guint body = g_array_index (found, guint, i);

		if (lrg_dynamics_world_get_linear_velocity (physics, body, v, NULL) && v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > COMES_AT * COMES_AT &&
		    !(entity != NULL && is_of (world, body, entity)))
			return TRUE;
	}
	return FALSE;
}

void
_lrg_groom_near_world (GroomSpots     *spots,
                       LrgWorld3D     *world,
                       LrgGroomMotion *motion,
                       LrgEntity3D    *entity,
                       gfloat          dt)
{
	Level            *level = level_of (world);
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	LrgSoftWorld     *soft;
	guint             i;

	look_through (level, world);
	if (physics != NULL)
	{
		g_autoptr(GArray) found = lrg_dynamics_world_overlap_aabb (physics, spots->low, spots->high, G_MAXUINT32);
		guint             part;

		for (part = 0; part < 2; part++)
		{
			const GArray *some = part == 0 ? found : level->planes;

			for (i = 0; some != NULL && i < some->len; i++)
			{
				const guint body = g_array_index (some, guint, i);

				/* what somebody carries is no part of them */
				if ((people != NULL && people->owns (world, body)) || (entity != NULL && !(people != NULL && people->is (entity)) && is_of (world, body, entity)))
					continue;
				near_body (spots, physics, body, dt);
			}
		}
	}
	soft = lrg_substance_part_is_on (entity != NULL ? G_OBJECT (entity) : NULL, "soft") ? lrg_soft_world_get_for_level (world) : NULL;
	for (i = 0; soft != NULL && i < lrg_soft_world_get_n_things (soft); i++)
		near_soft (spots, motion, lrg_soft_world_get_thing (soft, i));
	for (i = 0; i < level->cloths->len; i++)
	{
		LrgComponent *one = g_ptr_array_index (level->cloths, i);

		if (lrg_component_get_world3d (one) == world && lrg_component_get_enabled (one))
			near_cloth (spots, motion, lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (one)));
	}
	for (i = 0; i < level->ropes->len; i++)
	{
		LrgComponent *one = g_ptr_array_index (level->ropes, i);

		if (lrg_component_get_world3d (one) == world && lrg_component_get_enabled (one))
			near_rope (spots, LRG_ROPE_COMPONENT (one), lrg_world3d_get_fixed_time (world));
	}
	for (i = 0; i < level->hair->len; i++)
		if (g_ptr_array_index (level->hair, i) != motion && is_there (g_ptr_array_index (level->hair, i), world))
			near_hair (spots, motion, g_ptr_array_index (level->hair, i));
	if (people != NULL)
		people->find (spots, motion, world, entity, dt);
}
