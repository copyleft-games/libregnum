/* lrg-hull-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What is seen of the water in a hull: how it stands in tilted rooms and moves where
 * jets beat it, and what runs down the walls below cracks.  Plain meshes in the
 * space of the hull; what flies is in lrg-hull-spray.c.
 */

#include "config.h"

#include <math.h>
#include <string.h>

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

/* How high the water stands above its level: small waves that never repeat, and
 * rings round where a jet goes in.  @beat: how high they are, m. */
static gfloat
wave_at (gfloat        x,
         gfloat        z,
         gfloat        time,
         gfloat        beat,
         const gfloat *hit)
{
	const gfloat dx = x - hit[0];
	const gfloat dz = z - hit[2];
	const gfloat r = sqrtf (dx * dx + dz * dz);
	gfloat       y;

	y = 0.30f * sinf (7.3f * x + 3.1f * z + 5.1f * time) + 0.26f * sinf (-4.7f * x + 9.1f * z + 6.3f * time)
	    + 0.20f * sinf (14.9f * x - 11.3f * z + 9.7f * time) + 0.13f * sinf (23.0f * x + 19.0f * z - 12.9f * time);
	return beat * (y + 0.9f * sinf (21.0f * r - 13.0f * time) * expf (-1.6f * r));
}

static void
add_fan (LrgMeshData *mesh,
         LrgHull     *self,
         gfloat     (*p)[3],
         guint        n,
         gfloat       time,
         gfloat       beat,
         const gfloat *hit)
{
	gfloat  middle[3] = { 0.0f, 0.0f, 0.0f };
	gfloat  angle[3 * ROUND];
	guint   order[3 * ROUND];
	guint   split = beat <= 0.0f ? 1u : n < 12u ? 8u : 3u;
	guint   round = n * split;
	guint   rings = beat > 0.0f ? 12u : 1u;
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
	for (j = 0; j <= rings; j++)
		for (i = 0; i <= round; i++)
		{
			const guint   at = (i / split) % n;
			const gfloat  part = (gfloat) (i % split) / (gfloat) split;
			const gfloat *a = p[order[at]];
			const gfloat *b = p[order[(at + 1u) % n]];
			const gfloat  out = (gfloat) j / (gfloat) rings;
			gfloat        world[3];
			gfloat        local[3];
			guint         index;

			for (k = 0; k < 3; k++)
				world[k] = middle[k] + out * (a[k] + part * (b[k] - a[k]) - middle[k]);
			world[1] += wave_at (world[0] - middle[0], world[2] - middle[2], time, beat, hit);
			_lrg_hull_to_local (self, world, local);
			index = lrg_mesh_data_add_vertex (mesh, local[0], local[1], local[2]);
			if (i > 0 && j > 0)
				lrg_mesh_data_add_quad (mesh, index - round - 2u, index - 1u, index, index - round - 1u);
		}
}

LrgMeshData *
_lrg_hull_make_water (LrgHull   *self,
                      HullSpray *spray,
                      gdouble    time)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;

	for (i = 0; i < self->rooms->len; i++)
	{
		const HullRoom *room = g_ptr_array_index (self->rooms, i);
		gfloat          p[3 * ROUND][3];
		gfloat          hit[3] = { 0.0f, 0.0f, 0.0f };
		gfloat          world[3];
		gfloat          watts;
		guint           n;

		/* none at all, or none that has a surface */
		if (room->shape == NULL || !(room->water > 0.5) || room->space < 1e-3 * room->volume)
			continue;
		n = cut (room, room->level, p);
		if (n < 3)
			continue;
		watts = spray != NULL ? _lrg_hull_spray_get_beat (spray, i + 1u, hit) : 0.0f;
		_lrg_hull_to_world (self, hit, world);
		{
			gfloat middle[3] = { 0.0f, 0.0f, 0.0f };
			guint  j;

			for (j = 0; j < n; j++)
			{
				middle[0] += p[j][0] / (gfloat) n;
				middle[2] += p[j][2] / (gfloat) n;
			}
			world[0] -= middle[0];
			world[2] -= middle[2];
		}
		/* A share of what the jets bring stands in waves: g rho a^2 / 2 for each m2,
		 * and they last for a second or two */
		add_fan (mesh, self, p, n, (gfloat) fmod (time, 3600.0),
		         watts <= 0.0f ? 0.0f : MIN (0.0008f + sqrtf (0.03f * watts / (gfloat) (MAX (room->plane, 0.1) * 0.5 * 1025.0 * 9.81)), 0.045f), world);
	}
	return mesh;
}

/* Water that runs down a wall from a crack: bands that wander and never lie still. */
static void
add_run (LrgMeshData    *mesh,
         LrgHull        *self,
         const HullPart *part,
         const HullRoom *room,
         const gfloat   *from,
         gfloat          wide,
         gfloat          seed,
         gfloat          time)
{
	const gfloat *m = self->pose;
	const gfloat  down[3] = { -m[1], -m[5], -m[9] };
	gfloat        p[3];
	guint         i;
	guint         k;
	guint         last = 0;

	memcpy (p, from, sizeof p);
	for (i = 0; i < 64; i++)
	{
		gfloat in[3];
		gfloat way[3];
		gfloat side[3];
		gfloat world[3];
		gfloat u;
		gfloat v;
		gfloat length = 0.0f;
		gfloat through = 0.0f;
		gfloat half;
		guint  index;

		(void) _lrg_hull_find_on (part, p, &u, &v);
		if (u <= 0.002f || u >= 0.998f)
			break;
		_lrg_hull_point_on (part, u, v, p);
		_lrg_hull_way_in (part, p, in);
		if (part->pressure < 0.0)
			for (k = 0; k < 3; k++)
				in[k] = -in[k];
		for (k = 0; k < 3; k++)
			through += down[k] * in[k];
		for (k = 0; k < 3; k++)
		{
			way[k] = down[k] - through * in[k];
			length += way[k] * way[k];
		}
		length = sqrtf (length);
		/* a ceiling lets it fall */
		if (length < 0.08f || through > 0.75f)
			break;
		for (k = 0; k < 3; k++)
			way[k] /= length;
		side[0] = way[1] * in[2] - way[2] * in[1];
		side[1] = way[2] * in[0] - way[0] * in[2];
		side[2] = way[0] * in[1] - way[1] * in[0];
		_lrg_hull_to_world (self, p, world);
		if (world[1] < room->level - 0.02)
			break;
		half = 0.5f * wide * (0.7f + 0.3f * sinf (9.0f * (gfloat) i * 0.05f - 7.0f * time + seed)) * MIN (0.3f + 0.1f * (gfloat) i, 1.0f);
		for (k = 0; k < 3; k++)
		{
			const gfloat aside = (k == 0 ? -1.0f : k == 1 ? 0.0f : 1.0f) * half + 0.018f * sinf (0.35f * (gfloat) i + seed);
			const gfloat off = 0.007f + (k == 1 ? 0.0035f + 0.0015f * sinf (0.9f * (gfloat) i - 23.0f * time + seed) : 0.0f);
			const gfloat q[3] = { p[0] + aside * side[0] + off * in[0], p[1] + aside * side[1] + off * in[1], p[2] + aside * side[2] + off * in[2] };

			index = lrg_mesh_data_add_vertex (mesh, q[0], q[1], q[2]);
			if (i > 0 && k > 0)
				lrg_mesh_data_add_quad (mesh, last + k - 1u, last + k, index, index - 1u);
		}
		last = index - 2u;
		for (k = 0; k < 3; k++)
			p[k] += 0.05f * way[k];
	}
}

LrgMeshData *
_lrg_hull_make_runs (LrgHull *self,
                     gdouble  time)
{
	LrgMeshData *mesh = lrg_mesh_data_new ();
	guint        i;
	guint        c;
	guint        n;

	for (i = 0; i < self->parts->len; i++)
	{
		const HullPart *part = g_ptr_array_index (self->parts, i);
		const guint     into = part->pressure >= 0.0 ? part->to : part->from;
		const HullRoom *room = into > 0 ? g_ptr_array_index (self->rooms, into - 1u) : NULL;

		if (room == NULL || room->shape == NULL || part->broken || part->patch > 0.0)
			continue;
		for (c = 0; c < HULL_CRACKS; c++)
		{
			const HullCrack *crack = &part->cracks[c];
			const gdouble    length = _lrg_hull_crack_length (crack);
			const guint      runs = (guint) CLAMP (length / 0.07, 2.0, 9.0);

			if (!(length > 0.0) || !_lrg_hull_crack_leaks (part, crack))
				continue;
			for (n = 0; n < runs; n++)
			{
				const gdouble place = (n + 0.5 + 0.35 * sin (3.0 * n + crack->way)) / runs;
				gfloat        at[3];

				_lrg_hull_crack_at (part, crack, -crack->reach[0] + place * length, at);
				add_run (mesh, self, part, room, at, 0.016f + 0.02f * (gfloat) fabs (sin (5.0 * n + crack->way)), (gfloat) (n * 2.1 + crack->way),
				         (gfloat) fmod (time, 3600.0));
			}
		}
	}
	return mesh;
}
