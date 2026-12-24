/* lrg-air-forces.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirForces.
 *
 * Flat faces work in pairs.  The force on a pair of faces of area A across
 * them, with the air coming at the sine s of the angle to them, is
 *
 *   F = C (4 + pi) s / (4 + pi s) A q
 *
 * which has the shape of Rayleigh's force on a plate (1876) with the measured
 * coefficient C of a plate that stands square to the wind.  For a square plate
 * its slope at small angles, 1.17 (4 + pi) / 4 = 2.09, is that of wings of that
 * form, 2 pi / (1 + 2) = 2.09, and a cube with an edge ahead gets 0.85 for a
 * measured 0.80.  It acts ahead of the middle by Rayleigh's
 * 3/4 cos a / (4 + pi sin a) of the length, which is what makes papers
 * flutter.
 *
 * Light things follow the air within a step, so forces are applied as if they
 * were those at the end of it, with the mass of air that goes with a plate.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-flow-private.h"
#include "lrg-air-forces.h"

#define VISCOSITY   1.81e-5f        /* Pa s, air at 20 C */
#define MOST_PARTS  32u
/* Of plates: how far out the points lie that stand for a face (0.577 would be
 * exact for forces that go with the speed; the dead air behind a plate damps
 * less than that), and the share of the moment of ideal flow (Munk) on top of
 * Rayleigh's.  Chosen so that papers sway and cards tumble, with the border
 * between the two where Belmonte, Eisenberg and Moses (1998) found it. */
#define REACH       0.33f
#define MUNK        0.1f
/* A sheet that lies on something: the air goes faster over it, and that under
 * it stands still.  0.3 of the dynamic pressure lifts it, more at the edge the
 * wind meets.  (Loose roof tiles and pavers give 0.2 to 1: Kind and Wardlaw
 * 1982; the middle of a sheet is not measured, this is a choice.) */
#define UPLIFT      0.3f
#define KNOWN_AIR   0.02f           /* of its weight: less does not move a body that rests */

/* A part of a shape in the space of the body. */
typedef struct
{
	enum { PART_BALL, PART_ROUND, PART_BOX } kind;
	gfloat center[3];
	gfloat axis[3][3];       /* of a round one: axis[1] is the long one */
	gfloat half[3];          /* of a ball: the radius; round: radius, half length */
	gfloat share[3];         /* of the faces of the box that are there */
} Part;

/* What a body is and was. */
typedef struct
{
	guint            id;
	LrgPhysicsShape *shape;
	gfloat           scale;
	gfloat           roughness;
	gfloat           volume;
	guint            n_parts;
	Part            *parts;
	gboolean         known;          /* the velocities before */
	gfloat           velocity[3];
	gfloat           spin[3];
	gfloat           given[3];       /* force and torque of the last step */
	gfloat           given_torque[3];
	guint            seen;
} Body;

/* Where something touches a body. */
typedef struct
{
	gfloat at[3];
	gfloat normal[3];
	guint  next;             /* of the same body: number + 1 */
} Touch;

struct _LrgAirForces
{
	GObject     parent_instance;

	LrgAirFlow *flow;
	GHashTable *bodies;              /* id to Body */
	guint       turn;
	GArray     *touches;             /* Touch, of the step @touched */
	GHashTable *touching;            /* id to the number + 1 of its first */
	guint       touched;
};

G_DEFINE_FINAL_TYPE (LrgAirForces, lrg_air_forces, G_TYPE_OBJECT)

static gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
cross3 (const gfloat *a,
        const gfloat *b,
        gfloat       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

static void
rotate (const gfloat *q,
        const gfloat *v,
        gfloat       *out)
{
	gfloat t[3];
	gfloat u[3];
	guint  k;

	cross3 (q, v, t);
	for (k = 0; k < 3; k++)
		t[k] *= 2.0f;
	cross3 (q, t, u);
	for (k = 0; k < 3; k++)
		out[k] = v[k] + q[3] * t[k] + u[k];
}

static void
unrotate (const gfloat *q,
          const gfloat *v,
          gfloat       *out)
{
	const gfloat back[4] = { -q[0], -q[1], -q[2], q[3] };

	rotate (back, v, out);
}

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static void
add_parts (LrgPhysicsShape *shape,
           const gfloat    *at,
           const gfloat    *turn,
           GArray          *parts)
{
	static const gfloat unit[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
	LrgPhysicsShapeKind kind = lrg_physics_shape_get_kind (shape);
	Part                part;
	gfloat              lo[3];
	gfloat              hi[3];
	guint               i;
	guint               k;

	if (parts->len >= MOST_PARTS)
		return;
	memset (&part, 0, sizeof part);
	memcpy (part.center, at, sizeof part.center);
	for (k = 0; k < 3; k++)
	{
		rotate (turn, unit[k], part.axis[k]);
		part.share[k] = 1.0f;
	}
	switch (kind)
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
		part.kind = PART_BALL;
		part.half[0] = lrg_physics_shape_get_radius (shape);
		break;
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		part.kind = PART_ROUND;
		part.half[0] = lrg_physics_shape_get_radius (shape);
		part.half[1] = lrg_physics_shape_get_half_height (shape)
		               + (kind == LRG_PHYSICS_SHAPE_KIND_CAPSULE ? 0.5f * part.half[0] : 0.0f);
		break;
	case LRG_PHYSICS_SHAPE_KIND_COMPOUND:
		for (i = 0; i < lrg_physics_shape_get_child_count (shape); i++)
		{
			gfloat           place[3];
			gfloat           spin[4];
			gfloat           moved[3];
			gfloat           both[4];
			LrgPhysicsShape *child = lrg_physics_shape_get_child (shape, i, place, spin);

			if (child == NULL)
				continue;
			rotate (turn, place, moved);
			for (k = 0; k < 3; k++)
				moved[k] += at[k];
			cross3 (turn, spin, both);
			for (k = 0; k < 3; k++)
				both[k] += turn[3] * spin[k] + spin[3] * turn[k];
			both[3] = turn[3] * spin[3] - dot3 (turn, spin);
			add_parts (child, moved, both, parts);
		}
		return;
	case LRG_PHYSICS_SHAPE_KIND_PLANE:
	case LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD:
		return;
	case LRG_PHYSICS_SHAPE_KIND_BOX:
	case LRG_PHYSICS_SHAPE_KIND_CONVEX_HULL:
	case LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH:
	default:
		/* the box round it, with the shadows of the hull along its axes */
		part.kind = PART_BOX;
		lrg_physics_shape_get_local_bounds (shape, lo, hi);
		{
			gfloat mid[3] = { 0.5f * (lo[0] + hi[0]), 0.5f * (lo[1] + hi[1]), 0.5f * (lo[2] + hi[2]) };
			gfloat moved[3];

			rotate (turn, mid, moved);
			for (k = 0; k < 3; k++)
			{
				part.center[k] += moved[k];
				part.half[k] = MAX (0.5f * (hi[k] - lo[k]), 1e-5f);
			}
		}
		if (kind == LRG_PHYSICS_SHAPE_KIND_CONVEX_HULL)
		{
			guint         n_floats = 0;
			const gfloat *points = lrg_physics_shape_get_hull_vertices (shape, &n_floats);
			gfloat        shadow[3] = { 0.0f, 0.0f, 0.0f };

			for (i = 0; i < lrg_physics_shape_get_hull_face_count (shape); i++)
			{
				guint        n = 0;
				const guint *face = lrg_physics_shape_get_hull_face (shape, i, &n, NULL);
				gfloat       area[3] = { 0.0f, 0.0f, 0.0f };
				guint        j;

				for (j = 1; points != NULL && face != NULL && j + 1u < n; j++)
				{
					const gfloat *a = points + 3u * face[0];
					const gfloat *b = points + 3u * face[j];
					const gfloat *c = points + 3u * face[j + 1u];
					gfloat        e[3];
					gfloat        f[3];
					gfloat        x[3];

					for (k = 0; k < 3; k++)
					{
						e[k] = b[k] - a[k];
						f[k] = c[k] - a[k];
					}
					cross3 (e, f, x);
					for (k = 0; k < 3; k++)
						area[k] += 0.5f * x[k];
				}
				for (k = 0; k < 3; k++)
					shadow[k] += 0.5f * fabsf (area[k]);
			}
			for (k = 0; k < 3; k++)
				part.share[k] = CLAMP (shadow[k] / (4.0f * part.half[(k + 1u) % 3u] * part.half[(k + 2u) % 3u]), 0.05f, 1.0f);
		}
		break;
	}
	g_array_append_val (parts, part);
}

/* A plate square to the wind, or a thicker body with that face: Hoerner,
 * Fluid-Dynamic Drag (1965), 3-16: 1.17 for a square, 1.10 + 0.02 (l + 1 / l)
 * for others; 1.05 for a cube, 0.85 for a long square rod along the wind. */
static gfloat
face_coefficient (gfloat a,
                  gfloat b,
                  gfloat thick)
{
	gfloat ratio = MIN (MAX (a, b) / MAX (MIN (a, b), 1e-6f), 40.0f);
	gfloat plate = 1.13f + 0.02f * (ratio + 1.0f / ratio);
	gfloat depth = thick / sqrtf (MAX (a * b, 1e-12f));

	if (depth < 1.0f)
		return plate * (1.0f - 0.103f * depth);
	return plate * MAX (0.897f - 0.085f * (depth - 1.0f), 0.726f);
}

/* Clift and Gauvin 1970, within 6 % of the standard drag curve of a sphere to
 * a Reynolds number of 3e5; beyond that the wake gets thin all at once. */
static gfloat
ball_coefficient (gfloat re)
{
	gfloat c;

	re = CLAMP (re, 0.01f, 1e7f);
	c = 24.0f / re * (1.0f + 0.15f * powf (re, 0.687f)) + 0.42f / (1.0f + 42500.0f * powf (re, -1.16f));
	return re < 2.5e5f ? c : re > 4e5f ? 0.2f : c + (0.2f - c) * (re - 2.5e5f) / 1.5e5f;
}

/* A round rod across the wind: Hoerner 3-16 for its length against its width,
 * 0.63 for 1, 0.74 for 5, 0.82 for 10, 0.98 for 40, 1.2 without end; 0.35
 * beyond the drag crisis. */
static gfloat
rod_coefficient (gfloat ratio,
                 gfloat re)
{
	gfloat free_end = 0.63f + 0.074f * logf (MAX (ratio, 1.0f)) + 0.006f * logf (MAX (ratio, 1.0f)) * logf (MAX (ratio, 1.0f));

	re = MAX (re, 0.1f);
	free_end = MIN (free_end, 1.2f);
	/* thick air round thin wires: White, Viscous Fluid Flow: 1 + 10 / Re^2/3 */
	free_end *= 1.0f + 8.0f * powf (re, -2.0f / 3.0f);
	return re < 2e5f ? free_end : re > 5e5f ? free_end * 0.35f : free_end * (1.0f - 0.65f * (re - 2e5f) / 3e5f);
}

/* ==========================================================================
 * Force
 * ========================================================================== */

typedef void (*AirAt) (const gfloat *point,       /* in the space of the body */
                       gfloat       *out,         /* velocity of the air there, likewise */
                       gpointer      data);

typedef struct
{
	gfloat force[3];
	gfloat torque[3];
	gfloat stiff[3];           /* N s/m along each axis: how force falls with speed */
	gfloat stiff_turn[3];      /* N m s about each */
	gfloat mass[3];            /* kg of air that goes with it */
	gfloat mass_turn[3];       /* kg m2 */
} Push;

static void
push_at (Push         *push,
         const gfloat *at,
         const gfloat *force)
{
	gfloat t[3];
	guint  k;

	cross3 (at, force, t);
	for (k = 0; k < 3; k++)
	{
		push->force[k] += force[k];
		push->torque[k] += t[k];
	}
}

/* Adds a stiffness @s along unit @a at @at to the axes of the body. */
static void
stiffen (Push         *push,
         const gfloat *at,
         const gfloat *a,
         gfloat        s,
         gfloat        mass)
{
	gfloat arm[3];
	guint  k;

	cross3 (at, a, arm);
	for (k = 0; k < 3; k++)
	{
		push->stiff[k] += s * fabsf (a[k]);
		push->stiff_turn[k] += s * arm[k] * arm[k];
		push->mass[k] += mass * fabsf (a[k]);
		/* spread over a plate it turns with 1/128 of the fourth power of the
		 * length, not the 1/48 of the points that stand for it */
		push->mass_turn[k] += 0.375f * mass * arm[k] * arm[k];
	}
}

static void
against (AirAt         air,
         gpointer      data,
         const gfloat *at,
         const gfloat *center,
         const gfloat *velocity,
         const gfloat *spin,
         gfloat       *out)
{
	gfloat arm[3] = { at[0] - center[0], at[1] - center[1], at[2] - center[2] };
	gfloat turn[3];
	guint  k;

	air (at, out, data);
	cross3 (spin, arm, turn);
	for (k = 0; k < 3; k++)
		out[k] -= velocity[k] + turn[k];
}

static void
push_ball (const Part   *part,
           gfloat        density,
           const gfloat *wind,
           const gfloat *spin,
           const gfloat *arm,
           Push         *push)
{
	const gfloat r = part->half[0];
	const gfloat area = (gfloat) G_PI * r * r;
	const gfloat speed = sqrtf (dot3 (wind, wind));
	const gfloat c = ball_coefficient (2.0f * r * speed * density / VISCOSITY);
	gfloat       force[3];
	gfloat       lift[3];
	gfloat       turning = sqrtf (dot3 (spin, spin));
	gfloat       way[3];
	guint        k;

	for (k = 0; k < 3; k++)
		force[k] = 0.5f * density * c * area * speed * wind[k];
	if (speed > 0.0f && turning > 0.0f)
	{
		/* a ball that spins: Sawicki, Hubbard and Stronge 2003 */
		gfloat s = r * turning / speed;
		gfloat cl = s < 0.1f ? 1.5f * s : MIN (0.09f + 0.6f * s, 0.6f);
		gfloat length;

		cross3 (wind, spin, lift);
		length = sqrtf (dot3 (lift, lift));
		for (k = 0; length > 1e-9f && k < 3; k++)
			force[k] += 0.5f * density * cl * area * speed * speed * (length / (speed * turning)) * lift[k] / length;
	}
	push_at (push, arm, force);
	for (k = 0; k < 3; k++)
	{
		memset (way, 0, sizeof way);
		way[k] = 1.0f;
		stiffen (push, arm, way, density * c * area * speed, 2.0f / 3.0f * (gfloat) G_PI * density * r * r * r);
	}
}

static void
push_part (const Part   *part,
           gfloat        density,
           gfloat        roughness,
           AirAt         air,
           gpointer      data,
           const gfloat *center,        /* of mass, in the space of the body */
           const gfloat *velocity,
           const gfloat *spin,
           Push         *push)
{
	const gfloat pi = (gfloat) G_PI;
	gfloat       wind[3];
	gfloat       arm[3];
	gfloat       speed;
	guint        i;
	guint        j;
	guint        k;

	for (k = 0; k < 3; k++)
		arm[k] = part->center[k] - center[k];
	against (air, data, part->center, center, velocity, spin, wind);
	speed = sqrtf (dot3 (wind, wind));
	if (part->kind == PART_BALL)
	{
		push_ball (part, density, wind, spin, arm, push);
		return;
	}
	if (part->kind == PART_ROUND)
	{
		const gfloat  r = part->half[0];
		const gfloat *a = part->axis[1];

		/* only what goes across a rod pushes it (Hoerner's rule of the
		 * cross flow), in five pieces; and its ends */
		for (i = 0; i < 5; i++)
		{
			gfloat at[3];
			gfloat from[3];
			gfloat v[3];
			gfloat along;
			gfloat across;
			gfloat area = 2.0f * r * 2.0f * part->half[1] / 5.0f;
			gfloat c;
			gfloat force[3];

			for (k = 0; k < 3; k++)
			{
				at[k] = part->center[k] + a[k] * part->half[1] * 0.4f * ((gfloat) i - 2.0f);
				from[k] = at[k] - center[k];
			}
			against (air, data, at, center, velocity, spin, v);
			along = dot3 (v, a);
			for (k = 0; k < 3; k++)
				v[k] -= along * a[k];
			across = sqrtf (dot3 (v, v));
			c = rod_coefficient (part->half[1] / r, 2.0f * r * across * density / VISCOSITY);
			for (k = 0; k < 3; k++)
				force[k] = 0.5f * density * area * (c * across * v[k] + pi * roughness * fabsf (along) * along * a[k]);
			push_at (push, from, force);
			for (j = 0; j < 3; j += 2)
				stiffen (push, from, part->axis[j], density * c * area * across,
				         density * pi * r * r * 2.0f * part->half[1] / 5.0f);
		}
		{
			gfloat along = dot3 (wind, a);
			gfloat c = MAX (1.17f * (1.0f - 0.15f * MIN (part->half[1] / r, 2.0f)), 0.82f);
			gfloat force[3];

			for (k = 0; k < 3; k++)
				force[k] = 0.5f * density * c * pi * r * r * fabsf (along) * along * a[k];
			push_at (push, arm, force);
			stiffen (push, arm, a, density * c * pi * r * r * fabsf (along), 0.0f);
		}
		return;
	}
	for (i = 0; i < 3; i++)
	{
		const guint   u = (i + 1u) % 3u;
		const guint   w = (i + 2u) % 3u;
		const gfloat *a = part->axis[i];
		const gfloat  area = 4.0f * part->half[u] * part->half[w] * part->share[i];
		const gfloat  thick = 2.0f * part->half[i];
		const gfloat  c = face_coefficient (part->half[u], part->half[w], thick * 0.5f);
		const gfloat  wide = 2.0f * MAX (part->half[u], part->half[w]);
		const gfloat  narrow = 2.0f * MIN (part->half[u], part->half[w]);
		/* DNV-RP-C205, appendix D: plates without thickness */
		const gfloat  carried = density * 0.25f * pi * narrow * narrow * wide * (wide / narrow) / (wide / narrow + 0.73f);
		gfloat        total = 0.0f;
		gfloat        side[3];
		gfloat        slip;

		for (j = 0; j < 4; j++)
		{
			gfloat       at[3];
			gfloat       from[3];
			gfloat       v[3];
			gfloat       force[3];
			gfloat       n;
			gfloat       size;
			gfloat       f;

			for (k = 0; k < 3; k++)
			{
				at[k] = part->center[k] + REACH * ((j & 1u ? 1.0f : -1.0f) * part->half[u] * part->axis[u][k]
				                                   + (j & 2u ? 1.0f : -1.0f) * part->half[w] * part->axis[w][k]);
				from[k] = at[k] - center[k];
			}
			against (air, data, at, center, velocity, spin, v);
			n = dot3 (v, a);
			size = sqrtf (dot3 (v, v));
			f = size > 1e-6f ? 0.5f * density * 0.25f * area * c * (4.0f + pi) * size * size * n / (4.0f * size + pi * fabsf (n)) : 0.0f;
			total += f;
			for (k = 0; k < 3; k++)
				force[k] = f * a[k];
			push_at (push, from, force);
			stiffen (push, from, a,
			         size > 1e-6f ? density * 0.25f * area * c * (4.0f + pi) * size * size / (4.0f * size + pi * fabsf (n)) : 0.0f,
			         0.25f * carried);
		}
		if (speed <= 1e-6f)
			continue;
		/* it acts towards the edge that the wind meets first */
		for (k = 0; k < 3; k++)
			side[k] = wind[k] - dot3 (wind, a) * a[k];
		slip = sqrtf (dot3 (side, side));
		if (slip > 1e-6f)
		{
			gfloat along = 2.0f * (fabsf (dot3 (side, part->axis[u])) * part->half[u] + fabsf (dot3 (side, part->axis[w])) * part->half[w]) / slip;
			gfloat sine = fabsf (dot3 (wind, a)) / speed;
			gfloat ahead = 0.75f * slip / speed / (4.0f + pi * sine) * along * MAX (1.0f - thick / along, 0.0f);
			gfloat force[3];
			gfloat shift[3];
			gfloat t[3];

			for (k = 0; k < 3; k++)
			{
				shift[k] = -ahead * side[k] / slip;
				force[k] = total * a[k];
			}
			cross3 (shift, force, t);
			for (k = 0; k < 3; k++)
				push->torque[k] += t[k];
			if (thick < 0.5f * narrow)
			{
				for (k = 0; k < 3; k++)
					force[k] = MUNK * carried * dot3 (wind, a) * a[k];
				cross3 (force, wind, t);
				for (k = 0; k < 3; k++)
					push->torque[k] += t[k];
			}
			/* and rubs along both faces */
			for (k = 0; k < 3; k++)
				force[k] = 0.5f * density * 2.0f * area * roughness * slip * side[k];
			push_at (push, arm, force);
			stiffen (push, arm, part->axis[u], density * 2.0f * area * roughness * slip, 0.0f);
			stiffen (push, arm, part->axis[w], density * 2.0f * area * roughness * slip, 0.0f);
		}
	}
}

typedef struct
{
	const gfloat *wind;
} EvenAir;

static void
even_air (const gfloat *point,
          gfloat       *out,
          gpointer      data)
{
	memcpy (out, ((EvenAir *) data)->wind, 3 * sizeof (gfloat));
}

void
lrg_air_drag_on_shape (LrgPhysicsShape *shape,
                       gfloat           density,
                       const gfloat    *wind,
                       const gfloat    *spin,
                       gfloat           roughness,
                       gfloat          *out_force,
                       gfloat          *out_torque)
{
	static const gfloat none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	g_autoptr(GArray)   parts = g_array_new (FALSE, FALSE, sizeof (Part));
	EvenAir             air;
	Push                push;
	guint               i;

	g_return_if_fail (LRG_IS_PHYSICS_SHAPE (shape) && wind != NULL && out_force != NULL && out_torque != NULL);

	memset (&push, 0, sizeof push);
	air.wind = wind;
	add_parts (shape, none, none, parts);
	for (i = 0; i < parts->len; i++)
		push_part (&g_array_index (parts, Part, i), density, roughness, even_air, &air, none, none, spin != NULL ? spin : none, &push);
	memcpy (out_force, push.force, sizeof push.force);
	memcpy (out_torque, push.torque, sizeof push.torque);
}

void
lrg_air_drag_on_person (gfloat        density,
                        const gfloat *wind,
                        gfloat       *out_force)
{
	gfloat speed;
	guint  k;

	g_return_if_fail (wind != NULL && out_force != NULL);
	speed = sqrtf (dot3 (wind, wind));
	for (k = 0; k < 3; k++)
		out_force[k] = 0.5f * density * 0.6f * speed * wind[k];
}

gdouble
lrg_air_flow_push_person (LrgAirFlow   *self,
                          const gfloat *point,
                          gfloat        mass,
                          gfloat        grip,
                          gfloat        dt,
                          gfloat       *velocity)
{
	LrgAirSample air;
	gdouble      gravity = 9.81;
	gfloat       wind[3];
	gfloat       force[3];
	gfloat       size;
	gfloat       speed;
	gfloat       hold;
	gfloat       part;
	guint        k;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (self) && point != NULL && velocity != NULL && mass > 0.0f && dt >= 0.0f, 0.0);

	if (!lrg_air_flow_sample (self, point, &air))
		return 0.0;
	g_object_get (lrg_air_flow_get_gas (self), "gravity", &gravity, NULL);
	hold = MAX (grip, 0.0f) * mass * (gfloat) gravity;
	for (k = 0; k < 3; k++)
		wind[k] = air.velocity[k] - velocity[k];
	/* on a floor only what goes along it */
	if (hold > 0.0f)
		wind[1] = 0.0f;
	lrg_air_drag_on_person (air.density, wind, force);
	size = sqrtf (dot3 (force, force));
	speed = sqrtf (dot3 (wind, wind));
	if (size > hold && speed > 0.0f)
	{
		/* never faster than the air */
		part = dt * (size - hold) / mass;
		part = part / (speed + part);
		for (k = 0; k < 3; k++)
			velocity[k] += part * wind[k];
	}
	return hold > 0.0f ? (gdouble) (size / hold) : G_MAXDOUBLE;
}

/* ==========================================================================
 * Bodies in the air
 * ========================================================================== */

typedef struct
{
	LrgAirState *state;
	guint        id;
	const gfloat *place;           /* of the body */
	const gfloat *turn;
	gboolean     even;             /* small: one look is enough */
	gfloat       across[3];        /* its thinnest way, in the world */
	gfloat       step;             /* and how far along it is out of its own cells */
	gfloat       middle[3];
} RealAir;

/* The air that comes at a body.  One as large as a door is a wall in the grid
 * and in detailed air, where nothing moves: what counts is the wind of the
 * room on both sides of it. */
static gboolean
look_at (const RealAir *air,
         const gfloat  *at,
         LrgAirSample  *out)
{
	LrgAirSample side;
	gfloat       sum[3] = { 0.0f, 0.0f, 0.0f };
	guint        n = 0;
	guint        i;
	guint        k;

	if (_lrg_air_state_sample (air->state, at, air->id, !air->even, out))
		return TRUE;
	for (i = 0; i < 2; i++)
	{
		gfloat q[3];

		for (k = 0; k < 3; k++)
			q[k] = at[k] + (i == 0 ? -1.0f : 1.0f) * air->step * air->across[k];
		if (!_lrg_air_state_sample (air->state, q, air->id, TRUE, &side))
			continue;
		*out = side;
		for (k = 0; k < 3; k++)
			sum[k] += side.velocity[k];
		n++;
	}
	for (k = 0; k < 3; k++)
		out->velocity[k] = n > 0 ? sum[k] / (gfloat) n : 0.0f;
	return n > 0;
}

static void
real_air (const gfloat *point,
          gfloat       *out,
          gpointer      data)
{
	const RealAir *air = data;
	LrgAirSample   sample;
	gfloat         at[3];
	guint          k;

	if (air->even)
	{
		memcpy (out, air->middle, sizeof air->middle);
		return;
	}
	rotate (air->turn, point, at);
	for (k = 0; k < 3; k++)
		at[k] += air->place[k];
	(void) look_at (air, at, &sample);
	unrotate (air->turn, sample.velocity, out);
}

static void
body_free (gpointer data)
{
	Body *body = data;

	g_clear_object (&body->shape);
	g_free (body->parts);
	g_free (body);
}

static Body *
find_body (LrgAirForces *self,
           guint         id)
{
	Body *body = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (id));

	if (body == NULL)
	{
		body = g_new0 (Body, 1);
		body->id = id;
		body->scale = 1.0f;
		body->roughness = 0.005f;
		g_hash_table_insert (self->bodies, GUINT_TO_POINTER (id), body);
	}
	return body;
}

void
lrg_air_forces_set_body (LrgAirForces *self,
                         guint         body,
                         gfloat        scale,
                         gfloat        roughness)
{
	Body *b;

	g_return_if_fail (LRG_IS_AIR_FORCES (self));
	b = find_body (self, body);
	b->scale = MAX (scale, 0.0f);
	b->roughness = MAX (roughness, 0.0f);
	b->seen = self->turn;
}

gboolean
lrg_air_forces_get_body_force (LrgAirForces *self,
                               guint         body,
                               gfloat       *out_force,
                               gfloat       *out_torque)
{
	Body *b;

	g_return_val_if_fail (LRG_IS_AIR_FORCES (self) && out_force != NULL, FALSE);

	b = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body));
	memset (out_force, 0, 3 * sizeof *out_force);
	if (out_torque != NULL)
		memset (out_torque, 0, 3 * sizeof *out_torque);
	if (b == NULL || !b->known)
		return FALSE;
	memcpy (out_force, b->given, sizeof b->given);
	if (out_torque != NULL)
		memcpy (out_torque, b->given_torque, sizeof b->given_torque);
	return TRUE;
}

static void
add_touch (LrgAirForces *self,
           guint         id,
           const gfloat *at,
           const gfloat *normal)
{
	Touch touch;

	memcpy (touch.at, at, sizeof touch.at);
	memcpy (touch.normal, normal, sizeof touch.normal);
	touch.next = GPOINTER_TO_UINT (g_hash_table_lookup (self->touching, GUINT_TO_POINTER (id)));
	g_array_append_val (self->touches, touch);
	g_hash_table_insert (self->touching, GUINT_TO_POINTER (id), GUINT_TO_POINTER (self->touches->len));
}

/* Who touches what, once a step: a heap of papers has more contacts than
 * papers, and to look through all of them for each took 30 ms for 1000. */
static void
find_touches (LrgAirForces     *self,
              LrgDynamicsWorld *world)
{
	const guint n = lrg_dynamics_world_get_contact_count (world);
	guint       i;

	if (self->touched == self->turn)
		return;
	self->touched = self->turn;
	g_array_set_size (self->touches, 0);
	g_hash_table_remove_all (self->touching);
	for (i = 0; i < n; i++)
	{
		LrgDynamicsContactKind kind;
		guint                  a;
		guint                  b;
		gfloat                 at[3];
		gfloat                 normal[3];
		gfloat                 depth;

		if (!lrg_dynamics_world_get_contact (world, i, &kind, &a, &b, at, normal, &depth, NULL))
			continue;
		add_touch (self, a, at, normal);
		if (b != a)
			add_touch (self, b, at, normal);
	}
}

/* Which sides of the bodies something lies against: bits, 1 for below along the
 * thin axis of a flat box, 2 for above. */
static guint
sides_covered (LrgAirForces     *self,
               LrgDynamicsWorld *world,
               guint             id,
               const Part       *part,
               const gfloat     *place,
               const gfloat     *turn,
               guint             thin)
{
	guint covered = 0;
	guint i;

	find_touches (self, world);
	for (i = GPOINTER_TO_UINT (g_hash_table_lookup (self->touching, GUINT_TO_POINTER (id))); i != 0 && covered != 3u;
	     i = g_array_index (self->touches, Touch, i - 1u).next)
	{
		const Touch *touch = &g_array_index (self->touches, Touch, i - 1u);
		gfloat       at[3];
		gfloat       in[3];
		gfloat       across;
		guint        k;

		unrotate (turn, touch->normal, in);
		if (fabsf (dot3 (in, part->axis[thin])) < 0.7f)
			continue;
		for (k = 0; k < 3; k++)
			at[k] = touch->at[k] - place[k];
		unrotate (turn, at, in);
		for (k = 0; k < 3; k++)
			in[k] -= part->center[k];
		across = dot3 (in, part->axis[thin]);
		covered |= across < 0.0f ? 1u : 2u;
	}
	return covered;
}

/* The lift of a sheet that lies on something in the wind @v over it. */
static void
lift_sheet (LrgAirForces     *self,
            LrgDynamicsWorld *world,
            guint             id,
            const Part       *part,
            const gfloat     *place,
            const gfloat     *turn,
            const gfloat     *center,
            const gfloat     *v,
            gfloat            density,
            gboolean          asleep,
            Push             *push)
{
	guint  thin = 0;
	guint  covered;
	guint  k;
	gfloat flat[3];
	gfloat speed;
	gfloat area;
	gfloat force[3];
	gfloat arm[3];
	gfloat along;

	for (k = 1; k < 3; k++)
		if (part->half[k] < part->half[thin])
			thin = k;
	if (part->kind != PART_BOX || part->half[thin] > 0.1f * MIN (part->half[(thin + 1u) % 3u], part->half[(thin + 2u) % 3u]))
		return;
	for (k = 0; k < 3; k++)
		flat[k] = v[k] - dot3 (v, part->axis[thin]) * part->axis[thin][k];
	speed = sqrtf (dot3 (flat, flat));
	if (speed < 0.5f)
		return;
	covered = sides_covered (self, world, id, part, place, turn, thin);
	/* what sleeps has no contacts, but lies on something */
	if (covered == 0 && asleep)
	{
		gfloat up[3];

		rotate (turn, part->axis[thin], up);
		covered = up[1] > 0.7f ? 1u : up[1] < -0.7f ? 2u : 0u;
	}
	if (covered != 1u && covered != 2u)
		return;
	area = 4.0f * part->half[(thin + 1u) % 3u] * part->half[(thin + 2u) % 3u];
	along = 2.0f * (fabsf (dot3 (flat, part->axis[(thin + 1u) % 3u])) * part->half[(thin + 1u) % 3u]
	                + fabsf (dot3 (flat, part->axis[(thin + 2u) % 3u])) * part->half[(thin + 2u) % 3u]) / speed;
	for (k = 0; k < 3; k++)
	{
		force[k] = (covered == 1u ? 1.0f : -1.0f) * UPLIFT * 0.5f * density * speed * speed * area * part->axis[thin][k];
		arm[k] = part->center[k] - center[k] - 0.25f * along * flat[k] / speed;
	}
	push_at (push, arm, force);
}

/* The pressure on the two sides of a flat thing that parts two rooms, or a
 * room from the outside. */
static void
push_apart (LrgAirForces *self,
            LrgAirState  *state,
            const Part   *part,
            const gfloat *place,
            const gfloat *turn,
            const gfloat *center,
            gfloat        cell,
            Push         *push)
{
	guint i = 0;
	guint j;
	guint k;

	for (k = 1; k < 3; k++)
		if (part->half[k] < part->half[i])
			i = k;
	/* flat, and large enough to close something */
	if (part->kind != PART_BOX || part->half[i] > 0.25f * part->half[(i + 1u) % 3u] || part->half[i] > 0.25f * part->half[(i + 2u) % 3u]
	    || part->half[(i + 1u) % 3u] * part->half[(i + 2u) % 3u] < 0.02f)
		return;
	for (j = 0; j < 9; j++)
	{
		const guint  u = (i + 1u) % 3u;
		const guint  w = (i + 2u) % 3u;
		gfloat       at[3];
		gfloat       arm[3];
		gfloat       force[3];
		gfloat       out[3];
		gdouble      p[2];
		LrgAirSample sample[2];
		guint        side;
		gboolean     there = TRUE;

		for (k = 0; k < 3; k++)
		{
			at[k] = part->center[k] + 0.6667f * (((gfloat) (j % 3u) - 1.0f) * part->half[u] * part->axis[u][k]
			                                     + ((gfloat) (j / 3u) - 1.0f) * part->half[w] * part->axis[w][k]);
			arm[k] = at[k] - center[k];
		}
		rotate (turn, part->axis[i], out);
		for (side = 0; side < 2 && there; side++)
		{
			gfloat q[3];
			gfloat step = (side == 0 ? -1.0f : 1.0f) * (part->half[i] + 1.8f * cell);

			rotate (turn, at, q);
			for (k = 0; k < 3; k++)
				q[k] += place[k] + step * out[k];
			there = _lrg_air_state_sample (state, q, AIR_NO_MOVER, TRUE, &sample[side]);
			p[side] = sample[side].pressure;
		}
		if (!there || sample[0].room == sample[1].room || (sample[0].outside && sample[1].outside))
			continue;
		for (side = 0; side < 2; side++)
			if (sample[side].outside)
			{
				gfloat q[3];
				gfloat normal[3];

				rotate (turn, at, q);
				for (k = 0; k < 3; k++)
				{
					q[k] += place[k];
					normal[k] = side == 0 ? -out[k] : out[k];
				}
				p[side] += _lrg_air_flow_get_facade (self->flow, q, normal);
			}
		for (k = 0; k < 3; k++)
			force[k] = (gfloat) (p[0] - p[1]) * 4.0f * part->half[u] * part->half[w] / 9.0f * part->axis[i][k];
		push_at (push, arm, force);
	}
}

guint
lrg_air_forces_apply (LrgAirForces     *self,
                      LrgDynamicsWorld *world,
                      gfloat            dt)
{
	static const gfloat    none[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	g_autoptr(LrgAirState) state = NULL;
	g_autoptr(GArray)      ids = NULL;
	GHashTableIter         iter;
	gpointer               value;
	LrgAirGrid            *grid;
	gfloat                 cell = 0.125f;
	gdouble                gravity = 9.81;
	guint                  moved = 0;
	guint                  i;

	g_return_val_if_fail (LRG_IS_AIR_FORCES (self) && LRG_IS_DYNAMICS_WORLD (world), 0);
	g_return_val_if_fail (dt > 0.0f, 0);

	self->turn++;
	state = lrg_air_flow_ref_state (self->flow);
	g_object_get (lrg_air_flow_get_gas (self->flow), "gravity", &gravity, NULL);
	grid = lrg_air_flow_get_grid (self->flow);
	if (grid != NULL)
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (grid);

		cell = lrg_air_snapshot_get_cell_size (snap, 0);
	}
	ids = lrg_dynamics_world_get_body_ids (world);
	for (i = 0; i < ids->len; i++)
	{
		const guint         id = g_array_index (ids, guint, i);
		LrgPhysicsShape    *shape = lrg_dynamics_world_get_shape (world, id);
		LrgDynamicsBodyKind kind;
		Body               *body;
		RealAir             air;
		LrgAirSample        sample;
		Push                push;
		gfloat              place[3];
		gfloat              mass_at[3];
		gfloat              center[3];
		gfloat              turn[4];
		gfloat              velocity[3];
		gfloat              spin[3];
		gfloat              v[3];
		gfloat              w[3];
		gfloat              inertia[3];
		gfloat              lo[3];
		gfloat              hi[3];
		gfloat              force[3];
		gfloat              torque[3];
		gfloat              mass;
		gfloat              size;
		gfloat              ball;
		gboolean            asleep = FALSE;
		guint               p;
		guint               k;

		if (shape == NULL || !lrg_dynamics_world_get_body_kind (world, id, &kind, NULL) || kind == LRG_DYNAMICS_BODY_STATIC)
			continue;
		body = find_body (self, id);
		body->seen = self->turn;
		if (!lrg_dynamics_world_get_position (world, id, place, NULL) || !lrg_dynamics_world_get_orientation (world, id, turn, NULL)
		    || !lrg_dynamics_world_get_linear_velocity (world, id, velocity, NULL)
		    || !lrg_dynamics_world_get_angular_velocity (world, id, spin, NULL)
		    || !lrg_dynamics_world_get_center_of_mass (world, id, mass_at, NULL))
			continue;
		/* a body that the physics lost has no place in the air */
		if (!isfinite (dot3 (mass_at, mass_at) + dot3 (velocity, velocity) + dot3 (spin, spin)))
			continue;
		if (body->shape != shape)
		{
			g_autoptr(GArray) parts = g_array_new (FALSE, FALSE, sizeof (Part));

			g_set_object (&body->shape, shape);
			add_parts (shape, none, none, parts);
			g_free (body->parts);
			body->n_parts = parts->len;
			body->parts = (Part *) (gpointer) g_array_free (g_steal_pointer (&parts), FALSE);
			body->volume = lrg_physics_shape_get_volume (shape);
		}
		lrg_physics_shape_get_local_bounds (shape, lo, hi);
		size = sqrtf ((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
		ball = body->volume > 0.0f ? cbrtf (body->volume * 0.2387f) : 0.25f * size;
		/* it pushes the air */
		if (dot3 (velocity, velocity) > 0.04f && ball > 0.05f)
			lrg_air_flow_set_mover (self->flow, id, mass_at, ball, velocity);
		if (kind != LRG_DYNAMICS_BODY_DYNAMIC || body->n_parts == 0 || body->scale <= 0.0f)
			continue;
		mass = lrg_dynamics_world_get_mass (world, id);
		(void) lrg_dynamics_world_get_sleeping (world, id, &asleep, NULL);
		if (mass <= 0.0f)
			continue;

		/* all of it in the space of the body */
		for (k = 0; k < 3; k++)
			v[k] = mass_at[k] - place[k];
		unrotate (turn, v, center);
		unrotate (turn, velocity, v);
		unrotate (turn, spin, w);
		memset (&push, 0, sizeof push);
		air.state = state;
		air.id = id;
		air.place = place;
		air.turn = turn;
		air.even = size < 1.0f;
		{
			const Part *part = &body->parts[0];
			guint       thin = 0;

			for (k = 1; k < 3; k++)
				if (part->kind == PART_BOX && part->half[k] < part->half[thin])
					thin = k;
			rotate (turn, part->axis[thin], air.across);
			air.step = part->half[thin] + 1.8f * cell;
		}
		(void) look_at (&air, mass_at, &sample);
		unrotate (turn, sample.velocity, air.middle);
		for (p = 0; p < body->n_parts; p++)
		{
			push_part (&body->parts[p], sample.density, body->roughness, real_air, &air, center, v, w, &push);
			push_apart (self, state, &body->parts[p], place, turn, center, cell, &push);
			lift_sheet (self, world, id, &body->parts[p], place, turn, center, air.middle, sample.density, asleep, &push);
		}

		/* the air it takes the place of */
		{
			const gfloat up[3] = { 0.0f, sample.density * body->volume * (gfloat) gravity, 0.0f };
			gfloat       in[3];

			unrotate (turn, up, in);
			for (k = 0; k < 3; k++)
				push.force[k] += in[k];
		}

		/* Applied as if it were the force after the step: with everything else
		 * that accelerates the body as it did in the last one. */
		memset (inertia, 0, sizeof inertia);
		(void) lrg_dynamics_world_get_inertia (world, id, inertia, NULL);
		for (k = 0; k < 3; k++)
		{
			gfloat stiff = dt * push.stiff[k] / mass + push.mass[k] / mass;
			gfloat round = MAX (inertia[k], 1e-12f);
			gfloat stiff_turn = dt * push.stiff_turn[k] / round + push.mass_turn[k] / round;
			gfloat before[3];
			gfloat other = 0.0f;
			gfloat other_turn = 0.0f;

			if (body->known)
			{
				unrotate (turn, body->velocity, before);
				other = CLAMP ((v[k] - before[k]) / dt, -30.0f, 30.0f);
				unrotate (turn, body->given, before);
				other -= before[k] / mass;
				unrotate (turn, body->spin, before);
				other_turn = CLAMP ((w[k] - before[k]) / dt, -300.0f, 300.0f);
				unrotate (turn, body->given_torque, before);
				other_turn -= before[k] / round;
			}
			push.force[k] = body->scale * (push.force[k] - stiff * mass * other) / (1.0f + stiff);
			push.torque[k] = body->scale * (push.torque[k] - stiff_turn * round * other_turn) / (1.0f + stiff_turn);
		}
		rotate (turn, push.force, force);
		rotate (turn, push.torque, torque);

		body->known = TRUE;
		memcpy (body->velocity, velocity, sizeof velocity);
		memcpy (body->spin, spin, sizeof spin);
		memset (body->given, 0, sizeof body->given);
		memset (body->given_torque, 0, sizeof body->given_torque);
		/* too weak to move what lies still: let it sleep */
		if (sqrtf (dot3 (force, force)) + sqrtf (dot3 (torque, torque)) / (0.5f * size + 1e-6f) < KNOWN_AIR * mass * 9.81f
		    && (asleep || dot3 (velocity, velocity) + dot3 (spin, spin) * size * size < 1e-3f))
			continue;
		for (k = 0; k < 3; k++)
			if (!isfinite (force[k]) || !isfinite (torque[k]))
				break;
		if (k < 3)
			continue;
		(void) lrg_dynamics_world_apply_force (world, id, force, NULL);
		(void) lrg_dynamics_world_apply_torque (world, id, torque, NULL);
		memcpy (body->given, force, sizeof force);
		memcpy (body->given_torque, torque, sizeof torque);
		moved++;
	}
	g_hash_table_iter_init (&iter, self->bodies);
	while (g_hash_table_iter_next (&iter, NULL, &value))
		if (((Body *) value)->seen + 600u < self->turn)
			g_hash_table_iter_remove (&iter);
	return moved;
}

static void
lrg_air_forces_finalize (GObject *object)
{
	LrgAirForces *self = LRG_AIR_FORCES (object);

	g_clear_object (&self->flow);
	g_hash_table_unref (self->bodies);
	g_hash_table_unref (self->touching);
	g_array_unref (self->touches);
	G_OBJECT_CLASS (lrg_air_forces_parent_class)->finalize (object);
}

static void
lrg_air_forces_class_init (LrgAirForcesClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_forces_finalize;
}

static void
lrg_air_forces_init (LrgAirForces *self)
{
	self->bodies = g_hash_table_new_full (NULL, NULL, NULL, body_free);
	self->touches = g_array_new (FALSE, FALSE, sizeof (Touch));
	self->touching = g_hash_table_new (NULL, NULL);
}

LrgAirForces *
lrg_air_forces_new (LrgAirFlow *flow)
{
	LrgAirForces *self;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (flow), NULL);
	self = g_object_new (LRG_TYPE_AIR_FORCES, NULL);
	self->flow = g_object_ref (flow);
	return self;
}
