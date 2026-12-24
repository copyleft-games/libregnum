/* lrg-hull-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is seen of the water in a hull: how it stands in tilted rooms, the jets
 * that shoot in and the drops that run and fall from seams.  Plain meshes in the
 * space of the hull.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "../core/lrg-math3d.h"
#include "lrg-hull-component-private.h"

#define ROUND 20u

/* The outline of a shape cut by the level, as points in the world: the shape is
 * taken as straight between rings of its corners. */
static guint
cut (const HullRoom *room,
     gdouble         level,
     gfloat        (*out)[3])
{
	gfloat ring[2][ROUND][3];
	gfloat lo[3];
	gfloat hi[3];
	guint  n = ROUND;
	guint  n_out = 0;
	guint  i;
	guint  j;
	guint  k;

	lrg_physics_shape_get_local_bounds (room->shape, lo, hi);
	switch (lrg_physics_shape_get_kind (room->shape))
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
		{
			/* round ones are cut level by level in their own way: a ray from the
			 * middle of the water to all sides */
			const gfloat *m = room->world;
			const gfloat  r = lrg_physics_shape_get_radius (room->shape);
			const gfloat  half = lrg_physics_shape_get_kind (room->shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE
			                     ? lrg_physics_shape_get_half_height (room->shape) : 0.0f;
			const gfloat  axis[3] = { m[4], m[5], m[6] };
			gfloat        middle[3];

			/* the point of the axis nearest to the level */
			{
				const gfloat t = fabsf (axis[1]) > 1e-3f ? CLAMP ((gfloat) (level - m[13]) / axis[1], -half, half) : 0.0f;

				for (k = 0; k < 3; k++)
					middle[k] = m[12 + k] + t * axis[k];
			}
			middle[1] = (gfloat) level;
			for (i = 0; i < ROUND; i++)
			{
				const gfloat a = 2.0f * (gfloat) G_PI * (gfloat) i / (gfloat) ROUND;
				const gfloat d[3] = { cosf (a), 0.0f, sinf (a) };
				gfloat       near = 0.0f;
				gfloat       far = r + 2.0f * half + 1.0f;
				guint        round;

				for (round = 0; round < 18; round++)
				{
					const gfloat t = 0.5f * (near + far);
					gfloat       p[3];
					gfloat       along;
					gfloat       off = 0.0f;

					for (k = 0; k < 3; k++)
						p[k] = middle[k] + t * d[k] - m[12 + k];
					along = CLAMP (p[0] * axis[0] + p[1] * axis[1] + p[2] * axis[2], -half, half);
					for (k = 0; k < 3; k++)
						off += (p[k] - along * axis[k]) * (p[k] - along * axis[k]);
					if (off < r * r)
						near = t;
					else
						far = t;
				}
				for (k = 0; k < 3; k++)
					out[i][k] = middle[k] + 0.995f * near * d[k];
			}
			return ROUND;
		}
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		for (i = 0; i < ROUND; i++)
		{
			const gfloat a = 2.0f * (gfloat) G_PI * (gfloat) i / (gfloat) ROUND;

			for (j = 0; j < 2; j++)
			{
				const gfloat p[3] = { hi[0] * cosf (a), j == 0 ? lo[1] : hi[1], hi[0] * sinf (a) };

				lrg_math3d_transform_point (room->world, p, ring[j][i]);
			}
		}
		break;
	default:
		n = 4;
		for (i = 0; i < 4; i++)
			for (j = 0; j < 2; j++)
			{
				const gfloat p[3] = { i == 0 || i == 3 ? lo[0] : hi[0], j == 0 ? lo[1] : hi[1], i < 2 ? lo[2] : hi[2] };

				lrg_math3d_transform_point (room->world, p, ring[j][i]);
			}
		break;
	}
	/* where edges go through the level */
	for (i = 0; i < 3u * n; i++)
	{
		const guint   a = i % n;
		const gfloat *p = i < n ? ring[0][a] : i < 2 * n ? ring[1][a] : ring[0][a];
		const gfloat *q = i < n ? ring[0][(a + 1) % n] : i < 2 * n ? ring[1][(a + 1) % n] : ring[1][a];
		const gdouble t = (level - p[1]) / (q[1] - p[1] != 0.0f ? q[1] - p[1] : 1e-9);

		if ((p[1] < level) == (q[1] < level))
			continue;
		for (k = 0; k < 3; k++)
			out[n_out][k] = p[k] + (gfloat) t * (q[k] - p[k]);
		n_out++;
	}
	return n_out;
}

static void
add_fan (LrgMeshData *mesh,
         LrgHull     *self,
         gfloat     (*p)[3],
         guint        n)
{
	gfloat  middle[3] = { 0.0f, 0.0f, 0.0f };
	gfloat  angle[3 * ROUND];
	gfloat  local[3];
	guint   order[3 * ROUND];
	guint   first;
	guint   i;
	guint   j;
	guint   k;

	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
			middle[k] += p[i][k] / (gfloat) n;
	for (i = 0; i < n; i++)
	{
		angle[i] = atan2f (p[i][2] - middle[2], p[i][0] - middle[0]);
		for (j = i; j > 0 && angle[order[j - 1]] < angle[i]; j--)
			order[j] = order[j - 1];
		order[j] = i;
	}
	_lrg_hull_to_local (self, middle, local);
	first = lrg_mesh_data_add_vertex (mesh, local[0], local[1], local[2]);
	for (i = 0; i < n; i++)
	{
		_lrg_hull_to_local (self, p[order[i]], local);
		(void) lrg_mesh_data_add_vertex (mesh, local[0], local[1], local[2]);
	}
	for (i = 0; i < n; i++)
		lrg_mesh_data_add_triangle (mesh, first, first + 1u + i, first + 1u + (i + 1u) % n);
}

LrgMeshData *
_lrg_hull_make_water (LrgHull *self)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;

	for (i = 0; i < self->rooms->len; i++)
	{
		const HullRoom *room = g_ptr_array_index (self->rooms, i);
		gfloat          p[3 * ROUND][3];
		guint           n;

		/* none at all, or none that has a surface */
		if (room->shape == NULL || !(room->water > 0.5) || room->space < 1e-3 * room->volume)
			continue;
		n = cut (room, room->level, p);
		if (n >= 3)
			add_fan (mesh, self, p, n);
	}
	return mesh;
}

/* A thin tube from @a to @b that gets wider. */
static void
add_spray (LrgMeshData  *mesh,
           LrgHull      *self,
           const gfloat *a,
           const gfloat *b,
           gfloat        ra,
           gfloat        rb)
{
	gfloat way[3];
	gfloat side[3];
	gfloat up[3];
	gfloat length = 0.0f;
	guint  first = 0;
	guint  i;
	guint  j;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		way[k] = b[k] - a[k];
		length += way[k] * way[k];
	}
	length = sqrtf (length);
	if (!(length > 1e-5f))
		return;
	for (k = 0; k < 3; k++)
		way[k] /= length;
	side[0] = fabsf (way[1]) < 0.9f ? way[2] : 0.0f;
	side[1] = fabsf (way[1]) < 0.9f ? 0.0f : -way[2];
	side[2] = fabsf (way[1]) < 0.9f ? -way[0] : way[1];
	length = MAX (sqrtf (side[0] * side[0] + side[1] * side[1] + side[2] * side[2]), 1e-6f);
	for (k = 0; k < 3; k++)
		side[k] /= length;
	up[0] = way[1] * side[2] - way[2] * side[1];
	up[1] = way[2] * side[0] - way[0] * side[2];
	up[2] = way[0] * side[1] - way[1] * side[0];
	for (i = 0; i < 2; i++)
		for (j = 0; j < 6; j++)
		{
			const gfloat  angle = (gfloat) G_PI / 3.0f * (gfloat) j;
			const gfloat  r = i == 0 ? ra : rb;
			const gfloat *at = i == 0 ? a : b;
			gfloat        p[3];
			gfloat        local[3];
			guint         index;

			for (k = 0; k < 3; k++)
				p[k] = at[k] + r * (cosf (angle) * side[k] + sinf (angle) * up[k]);
			_lrg_hull_to_local (self, p, local);
			index = lrg_mesh_data_add_vertex (mesh, local[0], local[1], local[2]);
			if (i == 0 && j == 0)
				first = index;
		}
	for (j = 0; j < 6; j++)
		lrg_mesh_data_add_quad (mesh, first + j, first + (j + 1u) % 6u, first + 6u + (j + 1u) % 6u, first + 6u + j);
}

LrgMeshData *
_lrg_hull_make_jets (LrgHull *self,
                     gdouble  time)
{
	LrgMeshData      *mesh = lrg_mesh_data_new ();
	g_autoptr(GArray) jets = lrg_hull_get_jets (self);
	guint             i;
	guint             k;

	for (i = 0; i < jets->len && i < 64u; i++)
	{
		const LrgHullJet *jet = &g_array_index (jets, LrgHullJet, i);
		const HullRoom   *room = jet->room > 0 && jet->room <= self->rooms->len ? g_ptr_array_index (self->rooms, jet->room - 1u) : NULL;
		const gfloat      wide = MAX (sqrtf (jet->area / (gfloat) G_PI), 0.0015f);
		guint64           rng = lrg_dsp_rng_seed (i * 977u + jet->part);
		gfloat            p[3];
		gfloat            v[3];
		guint             drop;

		if (room == NULL || jet->under || room->shape == NULL)
			continue;
		if (jet->rate > 0.02f)
		{
			/* strands that fly as anything thrown, until they are in the water or out
			 * of the room; others every thirtieth of a second */
			const gfloat dt = MAX (0.25f / MAX (jet->speed, 0.5f), 0.004f);
			const guint  strands = (guint) CLAMP (4.0f + 2.0f * jet->rate, 4.0f, 16.0f);
			guint        strand;

			rng = lrg_dsp_rng_seed (i * 977u + (guint64) (time * 30.0) * 65537u);
			for (strand = 0; strand < strands; strand++)
			{
				/* a jet of water in air gets wider by a tenth or so of its way */
				const gfloat wide_by = strand == 0 ? 0.0f : 0.07f;
				gfloat       wider = strand == 0 ? wide : 0.4f * wide;

				memcpy (p, jet->position, sizeof p);
				for (k = 0; k < 3; k++)
					v[k] = jet->direction[k] * jet->speed + wide_by * jet->speed * (gfloat) lrg_dsp_rng_noise (&rng);
				for (drop = 0; drop < 32; drop++)
				{
					gfloat   next[3];
					gfloat   more;
					gboolean torn;

					for (k = 0; k < 3; k++)
						next[k] = p[k] + v[k] * dt;
					v[1] -= (gfloat) self->gravity * dt;
					more = wider + (strand == 0 ? 0.006f : 0.002f) * jet->speed * dt;
					/* it tears into pieces the further it is */
					torn = lrg_dsp_rng_unit (&rng) < MIN (0.05 * drop, 0.6);
					if (!torn)
						add_spray (mesh, self, p, next, wider, more);
					wider = more;
					memcpy (p, next, sizeof p);
					if (p[1] < room->level || (drop > 0 && lrg_hull_sample (self, p, NULL, NULL) != jet->room))
						break;
				}
			}
			continue;
		}
		/* beads that grow at the seam and fall one after the other: a tenth of a
		 * millilitre each */
		{
			const gdouble each = 1e-4 / MAX (jet->rate, 1e-7f);
			const gdouble phase = time / each + 0.37 * i;
			const gfloat  grown = (gfloat) cbrt (phase - floor (phase)) * 0.003f;
			const guint   falling = (guint) MIN (0.6 / each, 12.0);

			for (k = 0; k < 3; k++)
				p[k] = jet->position[k] + 0.01f * jet->direction[k];
			memcpy (v, p, sizeof v);
			v[1] -= 2.0f * grown;
			add_spray (mesh, self, p, v, 0.6f * grown + 0.0005f, grown + 0.0005f);
			for (drop = 0; drop <= falling; drop++)
			{
				const gdouble t = (phase - floor (phase) + drop) * each;
				const gfloat  y = p[1] - (gfloat) (0.5 * self->gravity * t * t);

				if (t > 1.0 || y < room->level || y < room->bottom)
					break;
				v[1] = y - 0.012f;
				{
					const gfloat from[3] = { p[0], y, p[2] };

					add_spray (mesh, self, from, v, 0.0012f, 0.003f);
				}
			}
		}
	}
	return mesh;
}
