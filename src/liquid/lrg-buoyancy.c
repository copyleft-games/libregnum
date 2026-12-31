/* lrg-buoyancy.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBuoyancy: before each substep every body near liquid is cut at the
 * surface.  Pressure at rest over the wet panels is Archimedes' lift with the
 * right torque; the flow presses on them in proportion to speed times its part
 * across the panel, scaled so that whole shapes have their published drag.
 * Added mass and the stiffness of all this go into an implicit solution for
 * the acceleration, so light things stay calm and final speeds are exact.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-buoyancy.h"
#include "lrg-liquid-private.h"
#include "lrg-liquid-component-private.h"
#include "lrg-liquid-flow-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../core/lrg-math3d.h"

G_DEFINE_BOXED_TYPE (LrgLiquidSubmerged, lrg_liquid_submerged, lrg_liquid_submerged_copy, lrg_liquid_submerged_free)
G_DEFINE_BOXED_TYPE (LrgBuoyancyState, lrg_buoyancy_state, lrg_buoyancy_state_copy, lrg_buoyancy_state_free)
G_DEFINE_BOXED_TYPE (LrgLiquidSplash, lrg_liquid_splash, lrg_liquid_splash_copy, lrg_liquid_splash_free)

/* ==========================================================================
 * Shapes as closed skins
 * ========================================================================== */

typedef struct
{
	GArray  *verts;       /* 3 floats each */
	GArray  *tris;        /* 3 guint each, facing out */
	GArray  *coef;        /* drag of each triangle, see drag_panels() */
	gdouble  volume;
	gdouble  added[3];    /* added mass per density along the shape's axes */
	gdouble  spin[3];     /* added inertia per density */
	gdouble  diameter;    /* of the sphere with its volume */
	gdouble  height;      /* the largest extent */
	gboolean sphere;
} Hull;

static void
hull_free (gpointer data)
{
	Hull *hull = data;

	g_array_unref (hull->verts);
	g_array_unref (hull->tris);
	g_array_unref (hull->coef);
	g_free (hull);
}

static guint
hull_vertex (Hull   *hull,
             gdouble x,
             gdouble y,
             gdouble z)
{
	gfloat v[3];

	v[0] = (gfloat) x;
	v[1] = (gfloat) y;
	v[2] = (gfloat) z;
	g_array_append_vals (hull->verts, v, 3);
	return hull->verts->len / 3 - 1;
}

static void
hull_triangle (Hull   *hull,
               guint   a,
               guint   b,
               guint   c,
               gdouble coef)
{
	guint  t[3];
	gfloat k = (gfloat) coef;

	t[0] = a;
	t[1] = b;
	t[2] = c;
	g_array_append_vals (hull->tris, t, 3);
	g_array_append_val (hull->coef, k);
}

/* Volume of the triangles from @first on. */
static gdouble
hull_volume (const Hull *hull,
             guint       first)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = first * 3; i + 2 < hull->tris->len; i += 3)
	{
		const gfloat *a = &g_array_index (hull->verts, gfloat, 3 * g_array_index (hull->tris, guint, i));
		const gfloat *b = &g_array_index (hull->verts, gfloat, 3 * g_array_index (hull->tris, guint, i + 1));
		const gfloat *c = &g_array_index (hull->verts, gfloat, 3 * g_array_index (hull->tris, guint, i + 2));

		sum += a[0] * ((gdouble) b[1] * c[2] - (gdouble) b[2] * c[1]) + a[1] * ((gdouble) b[2] * c[0] - (gdouble) b[0] * c[2]) +
		       a[2] * ((gdouble) b[0] * c[1] - (gdouble) b[1] * c[0]);
	}
	return sum / 6.0;
}

/* A body of revolution about y from its outline: radius and height from the
 * bottom pole to the top one, both on the axis. */
static void
hull_lathe (Hull          *hull,
            const gdouble *r,
            const gdouble *y,
            const gdouble *coef,
            guint          n,
            guint          sides)
{
	guint bottom = hull_vertex (hull, 0.0, y[0], 0.0);
	guint top = hull_vertex (hull, 0.0, y[n - 1], 0.0);
	guint first = hull->verts->len / 3;
	guint i;
	guint k;

	for (i = 1; i + 1 < n; i++)
	{
		for (k = 0; k < sides; k++)
		{
			gdouble a = 2.0 * G_PI * k / sides;

			hull_vertex (hull, r[i] * cos (a), y[i], r[i] * sin (a));
		}
	}
	for (k = 0; k < sides; k++)
	{
		guint l = (k + 1) % sides;
		guint last = first + (n - 3) * sides;

		hull_triangle (hull, bottom, first + k, first + l, coef[0]);
		hull_triangle (hull, top, last + l, last + k, coef[n - 2]);
		for (i = 0; i + 3 < n; i++)
		{
			guint a = first + i * sides;

			hull_triangle (hull, a + k, a + sides + k, a + sides + l, coef[i + 1]);
			hull_triangle (hull, a + k, a + sides + l, a + l, coef[i + 1]);
		}
	}
}

/* Scales the vertices from @first on, so that the volume of the triangles
 * from @first_tri on is right. */
static void
hull_fit (Hull   *hull,
          guint   first,
          guint   first_tri,
          gdouble volume)
{
	gdouble k = cbrt (volume / hull_volume (hull, first_tri));
	guint   i;

	for (i = first; i < hull->verts->len; i++)
		g_array_index (hull->verts, gfloat, i) *= (gfloat) k;
}

/* Added mass of a rectangular block moving along its side @l with a front of
 * @a x @b, per density: plates by DNV-RP-H103's table, cubes 0.68 of their
 * volume. */
static gdouble
block_added_mass (gdouble l,
                  gdouble a,
                  gdouble b)
{
	static const gdouble ratio[] = { 1.0, 1.25, 1.59, 2.0, 2.5, 3.17, 4.0, 5.0, 6.25, 8.0, 10.0 };
	static const gdouble ca[] = { 0.579, 0.642, 0.704, 0.757, 0.801, 0.840, 0.872, 0.897, 0.917, 0.934, 0.947 };
	gdouble              s = MIN (a, b);
	gdouble              t = MAX (a, b);
	gdouble              c = 1.0;
	gdouble              r = t / MAX (s, 1e-9);
	guint                i;

	if (r <= 10.0)
	{
		for (i = 1; i < G_N_ELEMENTS (ratio) - 1 && r > ratio[i]; i++)
			;
		c = ca[i - 1] + (ca[i] - ca[i - 1]) * (r - ratio[i - 1]) / (ratio[i] - ratio[i - 1]);
	}
	return c * G_PI / 4.0 * s * s * t * (1.0 + 0.495 * MIN (1.0, l / sqrt (s * t)));
}

/* Drag of a block along a side: plate 1.18, cube 1.07 (White, Fluid
 * Mechanics, table 7.3), 0.87 for bars along the flow. */
static gdouble
block_drag (gdouble l,
            gdouble a,
            gdouble b)
{
	gdouble r = l / sqrt (MAX (a * b, 1e-18));

	if (r < 1.0)
		return 1.18 - 0.11 * r;
	return MAX (0.87, 1.07 - 0.20 * (r - 1.0));
}

static gboolean
hull_add_shape (Hull            *hull,
                LrgPhysicsShape *shape)
{
	const guint first = hull->verts->len;
	const guint first_tri = hull->tris->len / 3;
	gdouble     radius;
	gdouble     half;
	guint       i;
	guint       k;

	switch (lrg_physics_shape_get_kind (shape))
	{
	case LRG_PHYSICS_SHAPE_KIND_SPHERE:
	case LRG_PHYSICS_SHAPE_KIND_CAPSULE:
		{
			gdouble r[24];
			gdouble y[24];
			gdouble c[24];
			guint   n = 0;
			gdouble ratio;
			gdouble side;

			radius = lrg_physics_shape_get_radius (shape);
			half = lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE
			           ? lrg_physics_shape_get_half_height (shape)
			           : 0.0;
			/* across the flow a round bar of finite length: 0.64 for 1
			 * diameter to 0.98 for 40 (White); its panels have pi / 4 of
			 * their front */
			ratio = half / radius + 0.7;
			side = MIN (1.2, 0.64 + 0.092 * log (MAX (ratio, 1.0))) * 4.0 / G_PI;
			for (i = 0; i <= 6; i++, n++)
			{
				r[n] = radius * sin (G_PI / 12.0 * i);
				y[n] = -half - radius * cos (G_PI / 12.0 * i);
				c[n] = 0.705;
			}
			if (half > 0.0)
			{
				c[n - 1] = side;
				for (i = 1; i <= 3; i++, n++)
				{
					r[n] = radius;
					y[n] = -half + half * 2.0 / 3.0 * i;
					c[n] = i < 3 ? side : 0.705;
				}
			}
			for (i = 5; i > 0; i--, n++)
			{
				r[n] = radius * sin (G_PI / 12.0 * i);
				y[n] = half + radius * cos (G_PI / 12.0 * i);
				c[n] = 0.705;
			}
			r[n] = 0.0;
			y[n++] = half + radius;
			r[0] = 0.0;
			hull_lathe (hull, r, y, c, n, 24);
			break;
		}
	case LRG_PHYSICS_SHAPE_KIND_CYLINDER:
		{
			gdouble r[7];
			gdouble y[7];
			gdouble c[7];
			gdouble end;
			gdouble side;

			radius = lrg_physics_shape_get_radius (shape);
			half = lrg_physics_shape_get_half_height (shape);
			/* along its axis 1.17 for a disc, 0.9 for one diameter, 0.85
			 * beyond (White) */
			end = MAX (0.85, 1.17 - 0.27 * half / radius);
			side = MIN (1.2, 0.64 + 0.092 * log (MAX (half / radius, 1.0))) * 4.0 / G_PI;
			r[0] = r[6] = 0.0;
			r[1] = r[2] = r[3] = r[4] = r[5] = radius;
			y[0] = y[1] = -half;
			y[2] = -0.5 * half;
			y[3] = 0.0;
			y[4] = 0.5 * half;
			y[5] = y[6] = half;
			c[0] = c[5] = end;
			c[1] = c[2] = c[3] = c[4] = side;
			hull_lathe (hull, r, y, c, 7, 24);
			break;
		}
	case LRG_PHYSICS_SHAPE_KIND_BOX:
		{
			gfloat h[3];

			lrg_physics_shape_get_half_extents (shape, h);
			for (k = 0; k < 3; k++)
			{
				const guint u = (k + 1) % 3;
				const guint v = (k + 2) % 3;
				gdouble     c = block_drag (h[k], h[u], h[v]);
				gint        s;

				for (s = -1; s <= 1; s += 2)
				{
					guint id[4];

					for (i = 0; i < 4; i++)
					{
						gdouble p[3];

						p[k] = s * h[k];
						p[u] = (i == 1 || i == 2) ? h[u] : -h[u];
						p[v] = i >= 2 ? h[v] : -h[v];
						id[i] = hull_vertex (hull, p[0], p[1], p[2]);
					}
					hull_triangle (hull, id[0], s > 0 ? id[1] : id[2], s > 0 ? id[2] : id[1], c);
					hull_triangle (hull, id[0], s > 0 ? id[2] : id[3], s > 0 ? id[3] : id[2], c);
				}
			}
			return TRUE;
		}
	case LRG_PHYSICS_SHAPE_KIND_CONVEX_HULL:
		{
			guint         n;
			const gfloat *v = lrg_physics_shape_get_hull_vertices (shape, &n);

			g_array_append_vals (hull->verts, v, n);
			for (i = 0; i < lrg_physics_shape_get_hull_face_count (shape); i++)
			{
				gfloat       plane[4];
				guint        m;
				const guint *f = lrg_physics_shape_get_hull_face (shape, i, &m, plane);

				for (k = 2; k < m; k++)
					hull_triangle (hull, first / 3 + f[0], first / 3 + f[k - 1], first / 3 + f[k], 1.07);
			}
			return hull_volume (hull, first_tri) > 0.0;
		}
	case LRG_PHYSICS_SHAPE_KIND_TRIANGLE_MESH:
		{
			guint n = lrg_physics_shape_get_triangle_count (shape);

			for (i = 0; i < n; i++)
			{
				gfloat v[9];
				guint  a;

				if (!lrg_physics_shape_get_triangle (shape, i, v, NULL, NULL, NULL))
					continue;
				a = hull_vertex (hull, v[0], v[1], v[2]);
				hull_vertex (hull, v[3], v[4], v[5]);
				hull_vertex (hull, v[6], v[7], v[8]);
				hull_triangle (hull, a, a + 1, a + 2, 1.07);
			}
			if (hull_volume (hull, first_tri) <= 0.0)
				return FALSE;
			return TRUE;
		}
	case LRG_PHYSICS_SHAPE_KIND_COMPOUND:
		{
			const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
			gboolean     any = FALSE;

			for (i = 0; i < lrg_physics_shape_get_child_count (shape); i++)
			{
				gfloat           p[3];
				gfloat           q[4];
				gfloat           m[16];
				guint            from = hull->verts->len;
				LrgPhysicsShape *child = lrg_physics_shape_get_child (shape, i, p, q);

				if (!hull_add_shape (hull, child))
					continue;
				any = TRUE;
				lrg_math3d_compose_quat (p, q, one, m);
				for (k = from; k < hull->verts->len; k += 3)
				{
					gfloat *v = &g_array_index (hull->verts, gfloat, k);
					gfloat  w[3];

					lrg_math3d_transform_point (m, v, w);
					memcpy (v, w, sizeof w);
				}
			}
			return any;
		}
	case LRG_PHYSICS_SHAPE_KIND_HEIGHTFIELD:
	case LRG_PHYSICS_SHAPE_KIND_PLANE:
	default:
		return FALSE;
	}
	hull_fit (hull, first, first_tri, lrg_physics_shape_get_volume (shape));
	return TRUE;
}

/* The skin of a shape, NULL for one without a volume. */
static Hull *
hull_new (LrgPhysicsShape *shape)
{
	Hull   *hull = g_new0 (Hull, 1);
	gfloat  lo[3];
	gfloat  hi[3];
	gdouble e[3];
	gdouble box;
	guint   k;

	hull->verts = g_array_new (FALSE, FALSE, sizeof (gfloat));
	hull->tris = g_array_new (FALSE, FALSE, sizeof (guint));
	hull->coef = g_array_new (FALSE, FALSE, sizeof (gfloat));
	if (!hull_add_shape (hull, shape))
	{
		hull_free (hull);
		return NULL;
	}
	hull->volume = hull_volume (hull, 0);
	/* one without a volume displaces nothing, and all is divided by it; float
	 * keeps no smaller lengths beside a metre than a tenth of a micrometre */
	if (!(hull->volume > 1e-21 && hull->volume < 1e21))
	{
		hull_free (hull);
		return NULL;
	}
	hull->diameter = cbrt (6.0 * hull->volume / G_PI);
	hull->sphere = lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_SPHERE;
	lrg_physics_shape_get_local_bounds (shape, lo, hi);
	box = 1.0;
	for (k = 0; k < 3; k++)
	{
		e[k] = MAX (hi[k] - lo[k], 1e-6f);
		box *= e[k];
		hull->height = MAX (hull->height, e[k]);
	}
	if (hull->sphere)
	{
		hull->added[0] = hull->added[1] = hull->added[2] = 0.5 * hull->volume;
		return hull;
	}
	if (lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CAPSULE ||
	    lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CYLINDER)
	{
		/* a disc along the axis (8/3 r3), across it a round bar without
		 * the factor for square ones */
		gdouble d = e[0];
		gdouble l = e[1];
		gdouble bar = block_added_mass (0.0, d, l) * hull->volume / (G_PI / 4.0 * d * d * l);

		hull->added[1] = lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_CYLINDER
		                     ? d * d * d / 3.0 * (1.0 + 0.495 * MIN (1.0, l / d))
		                     : 0.5 * G_PI / 6.0 * d * d * d;
		hull->added[0] = hull->added[2] = bar;
	}
	else
	{
		gdouble s = cbrt (hull->volume / box);

		for (k = 0; k < 3; k++)
			hull->added[k] = block_added_mass (s * e[k], s * e[(k + 1) % 3], s * e[(k + 2) % 3]);
	}
	/* strips along each length, half of them because the liquid slips round
	 * the ends: an estimate, there is no simple formula */
	for (k = 0; k < 3; k++)
	{
		const guint u = (k + 1) % 3;
		const guint v = (k + 2) % 3;
		gdouble     a = fabs (hull->added[u] * e[v] * e[v] - hull->added[v] * e[u] * e[u]);

		hull->spin[k] = 0.5 * a / 12.0;
	}
	return hull;
}

/* ==========================================================================
 * The surface near a body: 3 x 3 samples over its shadow
 * ========================================================================== */

typedef struct
{
	gdouble lo[2];
	gdouble step[2];
	gdouble surface[9];
	gdouble velocity[9][3];
	gdouble density;
	gdouble viscosity;
	/* the pressure where the liquid itself speeds up, in metres of it: at the
	 * height @middle, and how much it grows with each metre below that */
	gdouble press[9];
	gdouble grow[9];
	gdouble middle;
	gboolean moving;           /* otherwise it is the depth */
} Patch;

static void
patch_at (const Patch *p,
          gdouble      x,
          gdouble      z,
          gdouble     *surface,
          gdouble     *velocity)
{
	gdouble u = CLAMP ((x - p->lo[0]) / p->step[0], 0.0, 2.0);
	gdouble v = CLAMP ((z - p->lo[1]) / p->step[1], 0.0, 2.0);
	guint   i = u >= 1.0 ? 1 : 0;
	guint   j = v >= 1.0 ? 1 : 0;
	gdouble w[4];
	guint   c[4];
	guint   k;

	u -= i;
	v -= j;
	c[0] = j * 3 + i;
	c[1] = c[0] + 1;
	c[2] = c[0] + 3;
	c[3] = c[0] + 4;
	w[0] = (1.0 - u) * (1.0 - v);
	w[1] = u * (1.0 - v);
	w[2] = (1.0 - u) * v;
	w[3] = u * v;
	if (surface != NULL)
	{
		*surface = 0.0;
		for (k = 0; k < 4; k++)
			*surface += w[k] * p->surface[c[k]];
	}
	if (velocity != NULL)
	{
		guint a;

		for (a = 0; a < 3; a++)
			velocity[a] = w[0] * p->velocity[c[0]][a] + w[1] * p->velocity[c[1]][a] + w[2] * p->velocity[c[2]][a] +
			              w[3] * p->velocity[c[3]][a];
	}
}

/* The pressure @depth below the surface, at the height @y, in metres of liquid.
 * Under a wave it grows faster or slower than in liquid at rest, for the liquid
 * itself falls or rises. */
static gdouble
press_at (const Patch *p,
          gdouble      x,
          gdouble      y,
          gdouble      z,
          gdouble      depth)
{
	gdouble u;
	gdouble v;
	guint   c;
	guint   k;
	gdouble out = 0.0;

	if (!p->moving)
		return depth;
	u = CLAMP ((x - p->lo[0]) / p->step[0], 0.0, 2.0);
	v = CLAMP ((z - p->lo[1]) / p->step[1], 0.0, 2.0);
	c = (v >= 1.0 ? 3 : 0) + (u >= 1.0 ? 1 : 0);
	u -= u >= 1.0 ? 1.0 : 0.0;
	v -= v >= 1.0 ? 1.0 : 0.0;
	for (k = 0; k < 4; k++)
	{
		const guint   at = c + (k & 1u) + 3 * (k >> 1);
		const gdouble w = ((k & 1u) != 0 ? u : 1.0 - u) * ((k >> 1) != 0 ? v : 1.0 - v);

		out += w * (p->press[at] + p->grow[at] * (p->middle - y));
	}
	return MAX (out, 0.0);
}

/* ==========================================================================
 * Pressure and flow over the wet skin
 * ========================================================================== */

typedef struct
{
	gdouble lift[3];
	gdouble lift_torque[3];
	gdouble drag[3];
	gdouble drag_torque[3];
	gdouble k[9];              /* how drag grows with speed */
	gdouble kw[9];             /* and its torque with spin */
	gdouble volume;
	gdouble moment[3];         /* of the volume about the reference */
	gdouble waterplane;
	gdouble plane_moment[2];   /* of the cut, x and z */
	gdouble wet_area;
} Wet;

static void
cross (const gdouble *a,
       const gdouble *b,
       gdouble       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* One wet triangle with the depths of its corners.  @com is the point torques
 * are about. */
static void
wet_triangle (Wet           *wet,
              const Patch   *patch,
              const gdouble  p[3][3],
              const gdouble *depth,
              const gdouble *com,
              const gdouble *velocity,
              const gdouble *spin,
              gdouble        gravity,
              gdouble        coef,
              gdouble        length)
{
	gdouble e1[3];
	gdouble e2[3];
	gdouble n[3];
	gdouble area;
	gdouble pressure = patch->density * gravity;
	guint   i;
	guint   k;
	guint   l;

	for (k = 0; k < 3; k++)
	{
		e1[k] = p[1][k] - p[0][k];
		e2[k] = p[2][k] - p[0][k];
	}
	cross (e1, e2, n);
	area = 0.5 * sqrt (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (area < 1e-14)
		return;
	for (k = 0; k < 3; k++)
		n[k] /= 2.0 * area;
	wet->wet_area += area;
	/* the volume between the skin and the surface, column by column */
	for (i = 0; i < 3; i++)
	{
		const gdouble *a = p[i];
		const gdouble *b = p[(i + 1) % 3];
		gdouble        d = 0.5 * (depth[i] + depth[(i + 1) % 3]);
		gdouble        w = area / 3.0;
		gdouble        r[3];
		gdouble        t[3];
		gdouble        v[3];
		gdouble        f[3];
		gdouble        speed;
		gdouble        across;

		for (k = 0; k < 3; k++)
			r[k] = 0.5 * (a[k] + b[k]) - com[k];
		/* pressure grows linearly, so edge middles integrate it and its
		 * torque exactly */
		speed = pressure * press_at (patch, r[0] + com[0], r[1] + com[1], r[2] + com[2], d);
		for (k = 0; k < 3; k++)
			f[k] = -n[k] * w * speed;
		cross (r, f, t);
		for (k = 0; k < 3; k++)
		{
			wet->lift[k] += f[k];
			wet->lift_torque[k] += t[k];
		}
		wet->volume -= n[1] * w * d;
		wet->moment[0] -= n[1] * w * d * r[0];
		wet->moment[1] -= n[1] * w * d * (r[1] + 0.5 * d);
		wet->moment[2] -= n[1] * w * d * r[2];
		wet->waterplane -= n[1] * w;
		wet->plane_moment[0] -= n[1] * w * r[0];
		wet->plane_moment[1] -= n[1] * w * r[2];

		if (velocity == NULL)
			continue;
		patch_at (patch, r[0] + com[0], r[2] + com[2], NULL, v);
		cross (spin, r, t);
		for (k = 0; k < 3; k++)
			v[k] -= velocity[k] + t[k];
		speed = sqrt (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
		if (speed < 1e-9)
			continue;
		across = v[0] * n[0] + v[1] * n[1] + v[2] * n[2];
		{
			/* half of the drag in front, half behind */
			gdouble c = 0.25 * patch->density * coef * speed * w;
			gdouble friction = 0.0;
			gdouble rn[3];

			if (length > 0.0)
			{
				/* skin friction, ITTC 1957, and Blasius' for laminar flow */
				gdouble re = MAX (patch->density * speed * length / patch->viscosity, 1.0);
				gdouble cf = re < 5e5 ? 1.328 / sqrt (re) : 0.075 / pow (log10 (re) - 2.0, 2.0);

				friction = 0.5 * patch->density * MIN (cf, 1.0) * speed * w;
			}
			for (k = 0; k < 3; k++)
				f[k] = c * across * n[k] + friction * (v[k] - across * n[k]);
			cross (r, f, t);
			cross (r, n, rn);
			for (k = 0; k < 3; k++)
			{
				wet->drag[k] += f[k];
				wet->drag_torque[k] += t[k];
				for (l = 0; l < 3; l++)
				{
					wet->k[k * 3 + l] += 2.0 * c * n[k] * n[l];
					wet->kw[k * 3 + l] += 2.0 * c * rn[k] * rn[l];
				}
				wet->k[k * 4] += 2.0 * friction;
				wet->kw[k * 4] += 2.0 * friction * (r[0] * r[0] + r[1] * r[1] + r[2] * r[2]) / 1.5;
			}
		}
	}
}

/* The wet part of a hull.  Without @velocity only the shape counts. */
static void
wet_hull (Wet           *wet,
          const Hull    *hull,
          const gfloat  *m,
          const Patch   *patch,
          const gdouble *com,
          const gdouble *velocity,
          const gdouble *spin,
          gdouble        gravity,
          gdouble        sphere_drag,
          gdouble       *scratch)
{
	const guint n = hull->verts->len / 3;
	guint       i;

	memset (wet, 0, sizeof *wet);
	for (i = 0; i < n; i++)
	{
		const gfloat *v = &g_array_index (hull->verts, gfloat, i * 3);
		gdouble      *w = &scratch[i * 4];
		gdouble       s;
		guint         k;

		for (k = 0; k < 3; k++)
			w[k] = (gdouble) m[k] * v[0] + (gdouble) m[4 + k] * v[1] + (gdouble) m[8 + k] * v[2] + m[12 + k];
		patch_at (patch, w[0], w[2], &s, NULL);
		w[3] = s - w[1];
	}
	for (i = 0; i + 2 < hull->tris->len; i += 3)
	{
		const guint *t = &g_array_index (hull->tris, guint, i);
		gdouble      coef = hull->sphere ? 1.5 * sphere_drag : g_array_index (hull->coef, gfloat, i / 3);
		gdouble      poly[4][3];
		gdouble      depth[4];
		guint        m_n = 0;
		guint        j;

		for (j = 0; j < 3; j++)
		{
			const gdouble *a = &scratch[t[j] * 4];
			const gdouble *b = &scratch[t[(j + 1) % 3] * 4];

			if (a[3] > 0.0)
			{
				memcpy (poly[m_n], a, 3 * sizeof (gdouble));
				depth[m_n++] = a[3];
			}
			if ((a[3] > 0.0) != (b[3] > 0.0))
			{
				gdouble u = a[3] / (a[3] - b[3]);
				guint   k;

				for (k = 0; k < 3; k++)
					poly[m_n][k] = a[k] + u * (b[k] - a[k]);
				depth[m_n++] = 0.0;
			}
		}
		for (j = 2; j < m_n; j++)
		{
			gdouble p[3][3];
			gdouble d[3];

			memcpy (p[0], poly[0], sizeof p[0]);
			memcpy (p[1], poly[j - 1], sizeof p[1]);
			memcpy (p[2], poly[j], sizeof p[2]);
			d[0] = depth[0];
			d[1] = depth[j - 1];
			d[2] = depth[j];
			wet_triangle (wet, patch, (const gdouble (*)[3]) p, d, com, velocity, spin, gravity, coef,
			              hull->sphere ? 0.0 : hull->height);
		}
	}
	wet->volume = CLAMP (wet->volume, 0.0, hull->volume);
	wet->waterplane = MAX (wet->waterplane, 0.0);
}

LrgLiquidSubmerged *
lrg_liquid_submerged_copy (const LrgLiquidSubmerged *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_submerged_free (LrgLiquidSubmerged *self)
{
	g_free (self);
}

LrgBuoyancyState *
lrg_buoyancy_state_copy (const LrgBuoyancyState *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_buoyancy_state_free (LrgBuoyancyState *self)
{
	g_free (self);
}

LrgLiquidSplash *
lrg_liquid_splash_copy (const LrgLiquidSplash *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_liquid_splash_free (LrgLiquidSplash *self)
{
	g_free (self);
}

gboolean
lrg_liquid_submerge_shape (LrgPhysicsShape    *shape,
                           const gfloat       *matrix,
                           gfloat              surface,
                           LrgLiquidSubmerged *out)
{
	g_autofree gdouble *scratch = NULL;
	gfloat              m[16];
	gdouble             com[3];
	Patch               patch = { { 0.0, 0.0 }, { 1.0, 1.0 }, { 0.0 }, { { 0.0 } }, 1.0, 1.0, { 0.0 }, { 0.0 }, 0.0, FALSE };
	Hull               *hull;
	Wet                 wet;
	guint               k;

	g_return_val_if_fail (LRG_IS_PHYSICS_SHAPE (shape), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	hull = hull_new (shape);
	if (hull == NULL)
		return FALSE;
	if (matrix != NULL)
		memcpy (m, matrix, sizeof m);
	else
		lrg_math3d_identity (m);
	for (k = 0; k < 9; k++)
		patch.surface[k] = surface;
	for (k = 0; k < 3; k++)
		com[k] = m[12 + k];
	scratch = g_new (gdouble, hull->verts->len / 3 * 4);
	wet_hull (&wet, hull, m, &patch, com, NULL, NULL, 1.0, 0.0, scratch);
	out->total_volume = (gfloat) hull->volume;
	out->volume = (gfloat) wet.volume;
	out->waterplane = (gfloat) wet.waterplane;
	out->wet_area = (gfloat) wet.wet_area;
	for (k = 0; k < 3; k++)
		out->center[k] = (gfloat) (com[k] + (wet.volume > 0.0 ? wet.moment[k] / wet.volume : 0.0));
	hull_free (hull);
	return TRUE;
}

/* ==========================================================================
 * LrgBuoyancy
 * ========================================================================== */

typedef struct
{
	gboolean         disabled;
	gboolean         wet;
	gdouble          added;       /* vertical, carried so far */
	LiquidRoom       room;
	gboolean         displaces;   /* a static one that takes room too */
	gboolean         seen;        /* one that is not free: @pose is */
	gfloat           pose[16];
	gboolean         waves;       /* the liquid makes its waves itself */
	LrgLiquidField  *holder;      /* that does; not owned */
	LrgBuoyancyState state;
} Body;

/* A field that may be there or not. */
typedef struct
{
	LrgLiquidField *field;
	GSourceFunc     func;
	gpointer        data;
	gboolean        shut;
} Gate;

struct _LrgBuoyancy
{
	GObject           parent_instance;

	LrgDynamicsWorld *world;
	gulong            handler;
	GPtrArray        *fields;
	GArray           *gates;      /* Gate */
	GHashTable       *hulls;      /* LrgPhysicsShape -> Hull or a dummy */
	GHashTable       *bodies;     /* id -> Body */
	gdouble          *scratch;
	guint             n_scratch;
	guint             steps;
	LrgBuoyancyInsideFunc inside;  /* who keeps the sea out of places, or NULL */
	gpointer          inside_data;
};

G_DEFINE_FINAL_TYPE (LrgBuoyancy, lrg_buoyancy, G_TYPE_OBJECT)

enum
{
	SIGNAL_SPLASH,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void
hull_free0 (gpointer data)
{
	if (data != NULL)
		hull_free (data);
}

static const Hull *
get_hull (LrgBuoyancy     *self,
          LrgPhysicsShape *shape)
{
	gpointer hull;

	if (!g_hash_table_lookup_extended (self->hulls, shape, NULL, &hull))
	{
		hull = hull_new (shape);
		g_hash_table_insert (self->hulls, g_object_ref (shape), hull);
	}
	/* and room to work it out */
	if (hull != NULL && self->n_scratch < ((const Hull *) hull)->verts->len / 3 * 4)
	{
		self->n_scratch = ((const Hull *) hull)->verts->len / 3 * 4;
		self->scratch = g_renew (gdouble, self->scratch, self->n_scratch);
	}
	return hull;
}

static Body *
get_body (LrgBuoyancy *self,
          guint        id)
{
	Body *body = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (id));

	if (body == NULL)
	{
		body = g_new0 (Body, 1);
		g_hash_table_insert (self->bodies, GUINT_TO_POINTER (id), body);
	}
	return body;
}

static gboolean
is_shut (LrgBuoyancy    *self,
         LrgLiquidField *field)
{
	guint i;

	for (i = 0; i < self->gates->len; i++)
		if (g_array_index (self->gates, Gate, i).field == field)
			return g_array_index (self->gates, Gate, i).shut;
	return FALSE;
}

static gboolean
sample_fields (LrgBuoyancy     *self,
               guint64          key,
               const gfloat    *point,
               LrgLiquidSample *out,
               LrgLiquidField **field)
{
	gboolean found = FALSE;
	guint    i;

	for (i = 0; i < self->fields->len; i++)
	{
		LrgLiquidField *f = g_ptr_array_index (self->fields, i);
		LrgLiquidSample s;

		if (self->gates->len > 0 && is_shut (self, f))
			continue;
		if (!lrg_liquid_field_sample_for (f, key, point, &s))
			continue;
		if (LRG_IS_LIQUID_FLOW (f))
			(void) _lrg_liquid_flow_is_full (LRG_LIQUID_FLOW (f), point, &s.surface);
		if (s.surface > s.floor + 1e-4f &&
		    (!found || s.surface > out->surface))
		{
			*out = s;
			found = TRUE;
			if (field != NULL)
				*field = f;
		}
	}
	return found;
}

gboolean
_lrg_buoyancy_sample (LrgBuoyancy     *self,
                      const gfloat    *point,
                      LrgLiquidSample *out)
{
	if (self->world == NULL)
		return FALSE;
	if (self->inside != NULL && self->inside (G_MAXUINT, point, out, self->inside_data))
		return out->surface > out->floor + 1e-4f;
	return sample_fields (self, G_MAXUINT64, point, out, NULL);
}

gboolean
_lrg_buoyancy_sample_sea (LrgBuoyancy     *self,
                          const gfloat    *point,
                          LrgLiquidSample *out,
                          gboolean        *out_full)
{
	LrgLiquidField *field = NULL;
	gfloat          head;

	*out_full = FALSE;
	if (self->world == NULL || !sample_fields (self, G_MAXUINT64, point, out, &field))
		return FALSE;
	*out_full = LRG_IS_LIQUID_FLOW (field) && _lrg_liquid_flow_is_full (LRG_LIQUID_FLOW (field), point, &head);
	return TRUE;
}

void
_lrg_buoyancy_push (LrgBuoyancy  *self,
                    const gfloat *point,
                    gfloat        radius,
                    const gfloat *impulse)
{
	LrgLiquidSample sample;
	LrgLiquidField *field = NULL;

	if (self == NULL || self->world == NULL || !sample_fields (self, G_MAXUINT64, point, &sample, &field) || field == NULL)
		return;
	lrg_liquid_field_push (field, point, radius, impulse, 0.0f);
}

/* The liquid @body was in gets its room back. */
static void
leave_field (Body  *body,
             guint  id)
{
	gfloat force[3];
	gfloat torque[3];

	_lrg_liquid_room_leave (&body->room);
	if (body->holder != NULL)
		(void) lrg_liquid_field_hold (body->holder, id, NULL, force, torque);
	body->holder = NULL;
	body->waves = FALSE;
}

void
_lrg_buoyancy_set_inside_func (LrgBuoyancy           *self,
                               LrgBuoyancyInsideFunc  func,
                               gpointer               data)
{
	self->inside = func;
	self->inside_data = data;
}

void
_lrg_buoyancy_tell_room (LrgBuoyancy  *self,
                         guint         id,
                         const gfloat *at,
                         gfloat        radius,
                         gdouble       volume)
{
	LrgLiquidField *field = NULL;
	LrgLiquidSample s;
	Body           *body;

	if (self->world == NULL)
		return;
	body = get_body (self, id);
	if (!(volume > 0.0) || (self->inside != NULL && self->inside (id, at, &s, self->inside_data)) ||
	    !sample_fields (self, G_MAXUINT64, at, &s, &field))
	{
		leave_field (body, id);
		body->wet = FALSE;
		return;
	}
	_lrg_liquid_room_tell (&body->room, field, at, radius, NULL, volume);
	body->wet = TRUE;
}

/* The body has left the liquid it was in. */
static void
body_dry (Body  *body,
          guint  id)
{
	leave_field (body, id);
	body->added = 0.0;
	body->wet = FALSE;
	memset (&body->state, 0, sizeof body->state);
}

/* The liquid lets go of a body, which may sleep on it. */
static void
release_body (LrgBuoyancy *self,
              guint        id,
              Body        *body)
{
	if (!body->wet)
		return;
	body_dry (body, id);
	lrg_dynamics_world_wake_body (self->world, id, NULL);
}

/* x = a^-1 b for a symmetric positive matrix; FALSE when it is not. */
static gboolean
solve3 (const gdouble *a,
        const gdouble *b,
        gdouble       *x)
{
	gdouble c0 = a[4] * a[8] - a[5] * a[7];
	gdouble c1 = a[5] * a[6] - a[3] * a[8];
	gdouble c2 = a[3] * a[7] - a[4] * a[6];
	gdouble det = a[0] * c0 + a[1] * c1 + a[2] * c2;

	if (!(fabs (det) > 0.0) || !isfinite (det))
		return FALSE;
	x[0] = (c0 * b[0] + (a[2] * a[7] - a[1] * a[8]) * b[1] + (a[1] * a[5] - a[2] * a[4]) * b[2]) / det;
	x[1] = (c1 * b[0] + (a[0] * a[8] - a[2] * a[6]) * b[1] + (a[2] * a[3] - a[0] * a[5]) * b[2]) / det;
	x[2] = (c2 * b[0] + (a[1] * a[6] - a[0] * a[7]) * b[1] + (a[0] * a[4] - a[1] * a[3]) * b[2]) / det;
	return TRUE;
}

/* R diag(d) R^T of a rigid column-major matrix, times @scale, added to @out. */
static void
add_rotated (gdouble       *out,
             const gfloat  *m,
             const gdouble *d,
             gdouble        scale)
{
	guint i;
	guint j;
	guint k;

	for (i = 0; i < 3; i++)
	{
		for (j = 0; j < 3; j++)
		{
			for (k = 0; k < 3; k++)
				out[i * 3 + j] += scale * d[k] * m[k * 4 + i] * m[k * 4 + j];
		}
	}
}

/* The surface over the shadow of a body and the pressure under it; FALSE when there
 * is none above its bottom.  @y: a height in the body, @fall: the gravity along y,
 * @room: the liquid of the ship it is in, or NULL, @out_drift: how the liquid
 * itself speeds up, or NULL. */
static gboolean
sample_patch (LrgBuoyancy     *self,
              guint            id,
              const gfloat    *lo,
              const gfloat    *hi,
              gfloat           y,
              gfloat           fall,
              const LrgLiquidSample *room,
              Patch           *patch,
              LrgLiquidField **out_field,
              gdouble         *out_drift)
{
	gboolean valid[9];
	guint    n_valid = 0;
	gdouble  mean = 0.0;
	gdouble  top = -G_MAXDOUBLE;
	gdouble  drift[3] = { 0.0, 0.0, 0.0 };
	guint    i;
	guint    k;

	*out_field = NULL;
	for (k = 0; k < 2; k++)
	{
		patch->lo[k] = lo[k * 2];
		patch->step[k] = MAX (0.5 * (hi[k * 2] - lo[k * 2]), 1e-4);
	}
	patch->density = patch->viscosity = 0.0;
	patch->moving = FALSE;
	patch->middle = y;
	for (i = 0; i < 9; i++)
	{
		LrgLiquidSample s;
		LrgLiquidField *from = NULL;
		gfloat          p[3];

		p[0] = (gfloat) (patch->lo[0] + patch->step[0] * (i % 3));
		p[1] = y;
		p[2] = (gfloat) (patch->lo[1] + patch->step[1] * (i / 3));
		if (room != NULL)
		{
			s = *room;
			valid[i] = s.surface > s.floor + 1e-4f;
		}
		else
			valid[i] = sample_fields (self, id, p, &s, &from);
		if (!valid[i])
			continue;
		n_valid++;
		patch->surface[i] = s.surface;
		mean += s.surface;
		top = MAX (top, (gdouble) s.surface);
		for (k = 0; k < 3; k++)
		{
			patch->velocity[i][k] = s.velocity[k];
			drift[k] += s.acceleration[k];
		}
		patch->press[i] = s.surface - y;
		patch->grow[i] = 1.0;
		if (s.excess != 0.0f && s.surface - y > 0.02f)
		{
			patch->moving = TRUE;
			patch->press[i] -= s.excess;
			/* What is under water altogether feels how the pressure grows where
			 * it is; what stands out of it, that there is none at the top. */
			patch->grow[i] = s.surface > hi[1] && fall < 0.0f ? 1.0 - s.acceleration[1] / fall
			                                                  : patch->press[i] / (s.surface - y);
			patch->grow[i] = CLAMP (patch->grow[i], 0.0, 3.0);
		}
		patch->density += s.density;
		patch->viscosity += s.viscosity;
		if (*out_field == NULL || i == 4)
			*out_field = from;
	}
	if (n_valid == 0 || top <= lo[1])
		return FALSE;
	mean /= n_valid;
	patch->density /= n_valid;
	patch->viscosity /= n_valid;
	for (k = 0; k < 3 && out_drift != NULL; k++)
		out_drift[k] = drift[k] / n_valid;
	for (i = 0; i < 9; i++)
	{
		/* behind the wall it leans on the liquid is as high as beside it */
		if (!valid[i])
		{
			patch->surface[i] = mean;
			patch->press[i] = mean - y;
			patch->grow[i] = 1.0;
			memset (patch->velocity[i], 0, sizeof patch->velocity[i]);
		}
	}
	return TRUE;
}

/* Tells the liquid where the body lies in it, its outline seen from above, and
 * adds how the waves that bodies make answer to the lift. */
static gboolean
tell_place (LrgLiquidField  *field,
            guint            id,
            LrgPhysicsShape *shape,
            const gfloat    *m,
            const gdouble   *com,
            const Patch     *patch,
            const gdouble   *rel,
            const gdouble   *spin,
            gdouble          dt,
            Wet             *wet)
{
	LrgLiquidFloater floater;
	gdouble          arm[3];
	gdouble          push[3];
	gdouble          turn[3];
	gfloat           force[3];
	gfloat           torque[3];
	gfloat           lo[3];
	gfloat           hi[3];
	gfloat           rise;
	gboolean         waves;
	guint            up = 0;
	guint            a;
	guint            b;
	guint            k;

	lrg_physics_shape_get_local_bounds (shape, lo, hi);
	for (k = 1; k < 3; k++)
		if (fabsf (m[k * 4 + 1]) > fabsf (m[up * 4 + 1]))
			up = k;
	/* of the two axes that lie flat the longer one is its length */
	a = (up + 1) % 3;
	b = (up + 2) % 3;
	if (hi[b] - lo[b] > hi[a] - lo[a])
	{
		k = a;
		a = b;
		b = k;
	}
	floater.half[0] = 0.5f * (hi[a] - lo[a]);
	floater.half[1] = 0.5f * (hi[b] - lo[b]);
	floater.heading = atan2f (m[a * 4 + 2], m[a * 4]);
	for (k = 0; k < 3; k++)
		floater.point[k] = 0.5f * ((lo[0] + hi[0]) * m[k] + (lo[1] + hi[1]) * m[4 + k] + (lo[2] + hi[2]) * m[8 + k]) + m[12 + k];
	floater.volume = (gfloat) wet->volume;
	floater.waterplane = (gfloat) wet->waterplane;
	/* the axis that points up is square to the deck */
	rise = copysignf (MAX (fabsf (m[up * 4 + 1]), 0.5f), m[up * 4 + 1]);
	floater.tilt[0] = -m[up * 4] / rise;
	floater.tilt[1] = -m[up * 4 + 2] / rise;
	/* against the liquid, which rises and slants with its waves as well */
	floater.next_volume = (gfloat) MAX (wet->volume - wet->waterplane * rel[1] * dt, 1e-3 * wet->volume);
	floater.next_tilt[0] = (gfloat) (floater.tilt[0] + (spin[2] - 0.5 * (patch->velocity[5][1] - patch->velocity[3][1]) / patch->step[0]) * dt);
	floater.next_tilt[1] = (gfloat) (floater.tilt[1] - (spin[0] + 0.5 * (patch->velocity[7][1] - patch->velocity[1][1]) / patch->step[1]) * dt);
	waves = lrg_liquid_field_hold (field, id, &floater, force, torque);
	for (k = 0; k < 3; k++)
	{
		arm[k] = floater.point[k] - com[k];
		push[k] = isfinite (force[k]) ? force[k] : 0.0;
	}
	cross (arm, push, turn);
	for (k = 0; k < 3; k++)
	{
		wet->lift[k] += push[k];
		wet->lift_torque[k] += turn[k] + (isfinite (torque[k]) ? torque[k] : 0.0);
	}
	return waves;
}

/* Whether a flow has a body among its walls: then it makes room for itself. */
static gboolean
is_wall (LrgLiquidField *field,
         const Hull     *hull,
         const gdouble  *scratch,
         const gdouble  *middle)
{
	const guint n = hull->verts->len / 3;
	guint       solid = 0;
	guint       tried = 0;
	guint       i;
	guint       k;

	if (!LRG_IS_LIQUID_FLOW (field))
		return FALSE;
	for (i = 0; i < 9; i++)
	{
		const gdouble *v = &scratch[(i > 0 ? (i - 1u) * n / 8u : 0) * 4];
		gfloat         p[3];

		for (k = 0; k < 3; k++)
			p[k] = (gfloat) (i == 0 ? middle[k] : 0.4 * v[k] + 0.6 * middle[k]);
		tried++;
		solid += _lrg_liquid_flow_is_solid (LRG_LIQUID_FLOW (field), p) ? 1u : 0u;
	}
	return 2u * solid > tried;
}

/* A body that liquid cannot move: the game or an animation does, or nobody.  It
 * takes room all the same, and what it drags through the liquid goes along. */
static void
step_fixed (LrgBuoyancy *self,
            guint        id,
            gdouble      dt)
{
	Body            *body = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (id));
	LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (self->world, id);
	LrgLiquidField  *field = NULL;
	const Hull      *hull;
	Patch            patch;
	Wet              wet;
	gfloat           lo[3];
	gfloat           hi[3];
	gfloat           m[16];
	gdouble          middle[3];
	gdouble          velocity[3] = { 0.0, 0.0, 0.0 };
	const gdouble    spin[3] = { 0.0, 0.0, 0.0 };
	gfloat           impulse[3];
	gfloat           at[3];
	LrgLiquidSample  room;
	gfloat           gravity[3] = { 0.0f, 0.0f, 0.0f };
	gdouble          speed = 0.0;
	gboolean         rests;
	guint            k;

	if ((body != NULL && body->disabled) || shape == NULL || !lrg_dynamics_world_get_body_aabb (self->world, id, lo, hi, NULL)
	    || !liquid_is_finite3 (lo) || !liquid_is_finite3 (hi) || !lrg_dynamics_world_get_transform (self->world, id, m, NULL))
		return;
	for (k = 0; k < 3; k++)
		at[k] = 0.5f * (lo[k] + hi[k]);
	lrg_dyn_world_get_gravity (self->world, gravity);
	/* in a ship it takes no room of the sea */
	if ((self->inside != NULL && self->inside (id, at, &room, self->inside_data)) ||
	    !sample_patch (self, id, lo, hi, at[1], gravity[1], NULL, &patch, &field, NULL) || (hull = get_hull (self, shape)) == NULL)
	{
		if (body != NULL && body->wet)
			body_dry (body, id);
		if (body != NULL)
			body->seen = FALSE;
		return;
	}
	body = get_body (self, id);
	for (k = 0; k < 3; k++)
	{
		middle[k] = 0.5 * ((gdouble) lo[k] + hi[k]);
		if (body->seen)
			velocity[k] = (m[12 + k] - body->pose[12 + k]) / dt;
		speed += velocity[k] * velocity[k];
	}
	rests = body->seen && memcmp (body->pose, m, sizeof m) == 0;
	body->seen = TRUE;
	memcpy (body->pose, m, sizeof m);
	if (rests && body->wet && body->room.field == field && fabs (patch.surface[4] - body->state.surface) < 1e-4)
		return;
	speed = sqrt (speed);
	/* faster than that it was put there */
	if (speed > 25.0)
		speed = velocity[0] = velocity[1] = velocity[2] = 0.0;
	wet_hull (&wet, hull, m, &patch, middle, velocity, spin, 0.0,
	          lrg_liquid_sphere_drag ((gfloat) MAX (patch.density * speed * hull->diameter / patch.viscosity, 1e-6)), self->scratch);
	if (wet.volume <= 0.0 || is_wall (field, hull, self->scratch, middle))
	{
		if (body->wet)
			body_dry (body, id);
		return;
	}
	for (k = 0; k < 3; k++)
	{
		impulse[k] = (gfloat) (-wet.drag[k] * dt);
		at[k] = (gfloat) middle[k];
	}
	/* a field that makes waves itself makes those of a lift or a crane's block too */
	if ((body->room.field != NULL || body->holder != NULL) && body->room.field != field)
		leave_field (body, id);
	body->waves = field != NULL && tell_place (field, id, shape, m, middle, &patch, velocity, spin, dt, &wet);
	body->holder = body->waves ? field : NULL;
	_lrg_liquid_room_tell (&body->room, field, at, (gfloat) MAX (sqrt (wet.waterplane / G_PI), 0.5 * hull->diameter), impulse, wet.volume);
	body->wet = TRUE;
	memset (&body->state, 0, sizeof body->state);
	body->state.submerged = (gfloat) (wet.volume / hull->volume);
	body->state.volume = (gfloat) wet.volume;
	body->state.surface = (gfloat) patch.surface[4];
	for (k = 0; k < 3; k++)
	{
		body->state.drag[k] = (gfloat) wet.drag[k];
		body->state.liquid_velocity[k] = (gfloat) patch.velocity[4][k];
	}
}

static void
step_body (LrgBuoyancy *self,
           guint        id,
           gdouble      dt)
{
	LrgDynBodyView   view;
	LrgPhysicsShape *shape;
	const Hull      *hull;
	Body            *body;
	Patch            patch;
	Wet              wet;
	g_autoptr(LrgLiquidField) held = NULL;     /* while others hear of it */
	LrgLiquidField  *field = NULL;
	gfloat           lo[3];
	gfloat           hi[3];
	gfloat           m[16];
	gdouble          com[3];
	gdouble          v[3];
	gdouble          w[3];
	gdouble          rel[3];
	gdouble          here[3];
	gdouble          surface;
	gdouble          speed;
	LrgLiquidSample  room;
	gboolean         inside;
	gdouble          gravity;
	gdouble          share;
	gdouble          re;
	gdouble          sphere_drag;
	gdouble          a[9];
	gdouble          f[3];
	gdouble          t[3];
	gdouble          x[3];
	gdouble          added;
	gdouble          slam = 0.0;
	gdouble          slam_at[3];
	gdouble          radiation;
	gdouble          still;
	gdouble          undo;
	gdouble          drift[3] = { 0.0, 0.0, 0.0 };     /* the liquid's acceleration */
	gfloat           force[3];
	gfloat           torque[3];
	gfloat           inertia[9];
	guint            k;

	body = g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (id));
	if ((body != NULL && body->disabled))
		return;
	if (!lrg_dyn_world_view_body (self->world, id, &view))
	{
		LrgDynamicsBodyKind kind = LRG_DYNAMICS_BODY_STATIC;

		(void) lrg_dynamics_world_get_body_kind (self->world, id, &kind, NULL);
		if (kind != LRG_DYNAMICS_BODY_STATIC || (body != NULL && body->displaces))
			step_fixed (self, id, dt);
		return;
	}
	shape = lrg_dynamics_world_get_shape (self->world, id);
	if (shape == NULL || !lrg_dynamics_world_get_body_aabb (self->world, id, lo, hi, NULL))
		return;
	if (view.riding > 0.0f)
	{
		/* what moves inside falls with it and pulls on it from where it is */
		view.mass += view.riding;
		view.torque[0] += view.riding * (view.ride_arm[1] * view.gravity[2] - view.ride_arm[2] * view.gravity[1]);
		view.torque[1] += view.riding * (view.ride_arm[2] * view.gravity[0] - view.ride_arm[0] * view.gravity[2]);
		view.torque[2] += view.riding * (view.ride_arm[0] * view.gravity[1] - view.ride_arm[1] * view.gravity[0]);
	}
	if (!liquid_is_finite3 (view.com) || !liquid_is_finite3 (view.velocity) || !liquid_is_finite3 (view.spin) ||
	    !liquid_is_finite3 (lo) || !liquid_is_finite3 (hi) || !(view.mass > 0.0f))
	{
		if (body != NULL && body->wet)
			body_dry (body, id);
		return;
	}

	/* in a ship it has only the ship's own water around it */
	inside = self->inside != NULL && self->inside (id, view.com, &room, self->inside_data);
	if (view.sleeping)
	{
		LrgLiquidSample s = room;
		gboolean        has = inside ? s.surface > s.floor + 1e-4f : sample_fields (self, G_MAXUINT64, view.com, &s, NULL);

		/* it sleeps on until the liquid rises, falls or flows */
		if (body == NULL || !body->wet)
		{
			if (!has || s.surface < lo[1] + 0.01f)
				return;
		}
		else if (has && fabsf (s.surface - body->state.surface) < 0.002f &&
		         fabsf (s.velocity[0]) + fabsf (s.velocity[2]) < 0.05f)
			return;
		lrg_dynamics_world_wake_body (self->world, id, NULL);
	}

	if (!sample_patch (self, id, lo, hi, view.com[1], view.gravity[1], inside ? &room : NULL, &patch, &field, drift))
	{
		if (body != NULL && body->wet)
			body_dry (body, id);
		return;
	}
	hull = get_hull (self, shape);
	if (hull == NULL)
		return;
	body = get_body (self, id);
	lrg_dynamics_world_get_transform (self->world, id, m, NULL);
	for (k = 0; k < 3; k++)
	{
		com[k] = view.com[k];
		v[k] = view.velocity[k];
		w[k] = view.spin[k];
	}
	gravity = -view.gravity[1];
	patch_at (&patch, com[0], com[2], &surface, here);
	for (k = 0; k < 3; k++)
		rel[k] = v[k] - here[k];
	speed = sqrt (rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
	re = MAX (patch.density * speed * hull->diameter / patch.viscosity, 1e-6);
	sphere_drag = lrg_liquid_sphere_drag ((gfloat) re);
	wet_hull (&wet, hull, m, &patch, com, v, w, MAX (gravity, 0.0), sphere_drag, self->scratch);
	if (wet.volume <= 0.0)
	{
		if (body->wet)
			body_dry (body, id);
		return;
	}
	share = wet.volume / hull->volume;
	if (hull->sphere)
	{
		/* the cut of a many-sided ball grows in jerks, which the blow at
		 * entry would show */
		gdouble r = 0.5 * hull->diameter;
		gdouble up = m[13] - surface;

		wet.waterplane = G_PI * MAX (r * r - up * up, 0.0);
	}
	if (!hull->sphere && speed > 0.0)
	{
		/* slow flow sticks: White's 24 / Re + 6 / (1 + sqrt Re) */
		gdouble c = 0.5 * patch.density * speed * G_PI / 4.0 * hull->diameter * hull->diameter * share *
		            (24.0 / re + 6.0 / (1.0 + sqrt (re)));

		for (k = 0; k < 3; k++)
		{
			wet.drag[k] -= c * rel[k];
			wet.k[k * 4] += c;
		}
	}
	/* and resists turning, 8 pi mu r3 for a sphere */
	for (k = 0; k < 3; k++)
	{
		gdouble c = G_PI * patch.viscosity * pow (hull->diameter, 3.0) * share;

		wet.drag_torque[k] -= c * w[k];
		wet.kw[k * 4] += c;
	}

	/* What moves along: the shape's added mass, at entry at least that of the
	 * disc the surface cuts out of it (von Karman 1929). */
	added = 0.0;
	for (k = 0; k < 3; k++)
		added += hull->added[k] * m[k * 4 + 1] * m[k * 4 + 1];
	added *= patch.density * share;
	added = MAX (added, 4.0 / 3.0 * patch.density * pow (wet.waterplane / G_PI, 1.5));
	if (wet.waterplane > 0.0)
	{
		/* as it goes under, the cut becomes nothing and rounding or a slanted
		 * surface would put its middle anywhere */
		slam_at[0] = CLAMP (wet.plane_moment[0] / wet.waterplane, lo[0] - com[0], hi[0] - com[0]);
		slam_at[2] = CLAMP (wet.plane_moment[1] / wet.waterplane, lo[2] - com[2], hi[2] - com[2]);
	}
	else
		slam_at[0] = slam_at[2] = 0.0;
	slam_at[1] = 0.0;
	if (added > body->added && rel[1] < 0.0)
	{
		/* the liquid that starts to move takes its momentum from the body */
		slam = -view.mass * (added - body->added) / (view.mass + added) * rel[1] / dt;
	}
	if (!body->wet)
	{
		body->wet = TRUE;
		if (rel[1] < -0.25)
		{
			LrgLiquidSplash splash;

			splash.body = id;
			splash.radius = (gfloat) sqrt ((hi[0] - lo[0]) * (hi[2] - lo[2]) / G_PI);
			splash.mass = view.mass;
			splash.density = (gfloat) patch.density;
			splash.position[0] = view.com[0];
			splash.position[1] = (gfloat) surface;
			splash.position[2] = view.com[2];
			for (k = 0; k < 3; k++)
				splash.velocity[k] = (gfloat) rel[k];
			held = field != NULL ? g_object_ref (field) : NULL;
			g_signal_emit (self, signals[SIGNAL_SPLASH], 0, &splash);
			/* it may have been taken away in answer */
			if (self->world == NULL || body->disabled || !lrg_dyn_world_view_body (self->world, id, &view))
				return;
			/* and so may the liquid */
			if (field != NULL && !g_ptr_array_find (self->fields, field, NULL))
			{
				body_dry (body, id);
				return;
			}
		}
	}

	if ((body->room.field != NULL || body->holder != NULL) && body->room.field != field)
		leave_field (body, id);
	body->waves = field != NULL && tell_place (field, id, shape, m, com, &patch, rel, w, dt, &wet);
	body->holder = body->waves ? field : NULL;

	/* Waves carry off the energy of what bobs up and down: about a third of
	 * the liquid it displaces times the frequency, an estimate for liquid that
	 * does not make them itself. */
	if (body->waves)
		radiation = 0.0;
	else
	{
		gdouble v_eff = MIN (wet.volume, wet.waterplane * hull->height);
		gdouble depth = wet.waterplane > 0.0 ? wet.volume / wet.waterplane : 1.0;

		radiation = 0.3 * patch.density * v_eff * sqrt (MAX (gravity, 0.0) / MAX (depth, 1e-3));
	}

	/* the acceleration, with the added mass, and drag and lift as they will
	 * have changed at the end of the step */
	memset (a, 0, sizeof a);
	add_rotated (a, m, hull->added, patch.density * share);
	if (body->waves)
		/* the water that goes up and down with it is in the waves too */
		a[1] = a[3] = a[4] = a[5] = a[7] = 0.0;
	/* what goes along with the body moves with the liquid already */
	for (k = 0; k < 3; k++)
		f[k] = a[k * 3] * drift[0] + a[k * 3 + 1] * drift[1] + a[k * 3 + 2] * drift[2];
	if (!body->waves)
		a[4] = MAX (a[4], added);
	for (k = 0; k < 9; k++)
		a[k] += dt * wet.k[k];
	a[0] += view.mass;
	a[4] += view.mass + dt * radiation + dt * dt * patch.density * MAX (gravity, 0.0) * wet.waterplane;
	a[8] += view.mass;
	for (k = 0; k < 3; k++)
		f[k] += view.mass * view.gravity[k] + view.force[k] + wet.lift[k] + wet.drag[k];
	f[1] -= radiation * rel[1];
	if (!solve3 (a, f, x))
		return;
	/* the body's own damping stands for air and is applied after the forces:
	 * in liquid it has the real thing */
	undo = 1.0 / MAX (1.0 - view.damping[0] * dt, 0.1);
	for (k = 0; k < 3; k++)
		force[k] = (gfloat) (view.mass * (((v[k] + x[k] * dt) * undo - v[k]) / dt - view.gravity[k]) - view.force[k]);
	force[1] += (gfloat) slam;
	still = fabs (x[0]) + fabs (x[1]) + fabs (x[2]);

	memset (torque, 0, sizeof torque);
	if (lrg_dyn_mat3_invert (view.inv_inertia, inertia))
	{
		gdouble arm[3];
		gdouble kick[3] = { 0.0, 0.0, 0.0 };
		gdouble roll = patch.density * MAX (gravity, 0.0) * wet.waterplane * wet.waterplane / 12.0;

		for (k = 0; k < 9 && view.riding > 0.0f; k++)
			inertia[k] += view.riding * ((k % 4 == 0 ? view.ride_arm[0] * view.ride_arm[0] + view.ride_arm[1] * view.ride_arm[1] + view.ride_arm[2] * view.ride_arm[2] : 0.0f) -
			                             view.ride_arm[k / 3] * view.ride_arm[k % 3]);
		kick[1] = slam;
		cross (slam_at, kick, arm);
		for (k = 0; k < 9; k++)
			a[k] = inertia[k] + dt * wet.kw[k];
		add_rotated (a, m, hull->spin, patch.density * share);
		a[0] += dt * dt * roll + 0.1 * dt * radiation * wet.waterplane / 12.0;
		a[8] += dt * dt * roll + 0.1 * dt * radiation * wet.waterplane / 12.0;
		for (k = 0; k < 3; k++)
			t[k] = view.torque[k] + wet.lift_torque[k] + wet.drag_torque[k];
		t[0] -= 0.1 * radiation * wet.waterplane / 12.0 * w[0];
		t[2] -= 0.1 * radiation * wet.waterplane / 12.0 * w[2];
		if (solve3 (a, t, x))
		{
			still += (fabs (x[0]) + fabs (x[1]) + fabs (x[2])) * 0.5 * hull->height;
			undo = 1.0 / MAX (1.0 - view.damping[1] * dt, 0.1);
			for (k = 0; k < 3; k++)
				x[k] = ((w[k] + x[k] * dt) * undo - w[k]) / dt;
			for (k = 0; k < 3; k++)
				torque[k] = (gfloat) (inertia[k] * x[0] + inertia[3 + k] * x[1] + inertia[6 + k] * x[2] - view.torque[k] +
				                      arm[k]);
		}
	}
	if (!liquid_is_finite3 (force) || !liquid_is_finite3 (torque))
		return;
	lrg_dyn_world_add_quiet_force (self->world, id, force, torque);
	/* at the top of its swing it is slow, but not at rest */
	if (still > (body->waves ? 0.002 : 0.01) || speed > 0.02)
		lrg_dynamics_world_wake_body (self->world, id, NULL);

	/* what the liquid gets back */
	if (field != NULL)
	{
		gfloat impulse[3];
		gfloat at[3];

		for (k = 0; k < 3; k++)
			impulse[k] = (gfloat) (-wet.drag[k] * dt);
		impulse[1] -= (gfloat) (slam * dt);
		at[0] = (gfloat) (com[0] + slam_at[0]);
		at[1] = view.com[1];
		at[2] = (gfloat) (com[2] + slam_at[2]);
		_lrg_liquid_room_tell (&body->room, field, at, (gfloat) MAX (sqrt (wet.waterplane / G_PI), 0.5 * hull->diameter), impulse, wet.volume);
	}
	body->added = added;
	body->state.submerged = (gfloat) share;
	body->state.volume = (gfloat) wet.volume;
	body->state.added_mass = (gfloat) added;
	body->state.surface = (gfloat) surface;
	for (k = 0; k < 3; k++)
	{
		body->state.lift[k] = (gfloat) wet.lift[k];
		body->state.drag[k] = (gfloat) wet.drag[k];
		body->state.slam[k] = k == 1 ? (gfloat) slam : 0.0f;
		body->state.liquid_velocity[k] = (gfloat) here[k];
	}
}

/* Bodies in a field are in none. */
static void
release_field (LrgBuoyancy    *self,
               LrgLiquidField *field)
{
	GHashTableIter iter;
	gpointer       key;
	gpointer       value;

	g_hash_table_iter_init (&iter, self->bodies);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		if (((Body *) value)->room.field == field || ((Body *) value)->holder == field)
			release_body (self, GPOINTER_TO_UINT (key), value);
	}
}

static gboolean
body_is_gone (gpointer key,
              gpointer value,
              gpointer user_data)
{
	LrgBuoyancy        *self = user_data;
	LrgDynamicsBodyKind kind;

	if (lrg_dynamics_world_get_body_kind (self->world, GPOINTER_TO_UINT (key), &kind, NULL))
		return FALSE;
	body_dry (value, GPOINTER_TO_UINT (key));
	return TRUE;
}

static gboolean
hull_is_unused (gpointer key,
                gpointer value,
                gpointer user_data)
{
	return G_OBJECT (key)->ref_count == 1;
}

static void
on_pre_substep (LrgDynamicsWorld *world,
                gfloat            dt,
                LrgBuoyancy      *self)
{
	g_autoptr(GArray)      ids = NULL;
	g_autoptr(LrgBuoyancy) keep = g_object_ref (self);     /* from who hears the splash */
	guint                  i;

	if (++self->steps % 256 == 0)
	{
		g_hash_table_foreach_remove (self->bodies, body_is_gone, self);
		g_hash_table_foreach_remove (self->hulls, hull_is_unused, NULL);
	}
	if (self->fields->len == 0 || !(dt > 0.0f))
		return;
	for (i = 0; i < self->gates->len; i++)
	{
		Gate          *gate = &g_array_index (self->gates, Gate, i);
		const gboolean shut = !gate->func (gate->data);

		if (shut && !gate->shut)
			release_field (self, gate->field);
		gate->shut = shut;
	}
	ids = lrg_dynamics_world_get_body_ids (world);
	for (i = 0; i < ids->len && self->world != NULL; i++)
		step_body (self, g_array_index (ids, guint, i), dt);
}

static void
lrg_buoyancy_dispose (GObject *object)
{
	LrgBuoyancy *self = LRG_BUOYANCY (object);

	if (self->world != NULL)
	{
		GHashTableIter iter;
		gpointer       key;
		gpointer       value;

		g_signal_handler_disconnect (self->world, self->handler);
		/* the liquid gets the room back that bodies took */
		g_hash_table_iter_init (&iter, self->bodies);
		while (g_hash_table_iter_next (&iter, &key, &value))
			release_body (self, GPOINTER_TO_UINT (key), value);
		g_clear_object (&self->world);
	}
	g_clear_pointer (&self->bodies, g_hash_table_unref);
	g_clear_pointer (&self->hulls, g_hash_table_unref);
	g_clear_pointer (&self->fields, g_ptr_array_unref);
	g_clear_pointer (&self->gates, g_array_unref);
	g_clear_pointer (&self->scratch, g_free);
	G_OBJECT_CLASS (lrg_buoyancy_parent_class)->dispose (object);
}

static void
lrg_buoyancy_class_init (LrgBuoyancyClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_buoyancy_dispose;

	/**
	 * LrgBuoyancy::splash:
	 * @self: an #LrgBuoyancy
	 * @splash: what hit the liquid, and how
	 *
	 * A body fell into liquid faster than 0.25 m/s.  Emitted during the
	 * physics step.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_SPLASH] = g_signal_new ("splash", LRG_TYPE_BUOYANCY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                       G_TYPE_NONE, 1, LRG_TYPE_LIQUID_SPLASH | G_SIGNAL_TYPE_STATIC_SCOPE);
}

static void
lrg_buoyancy_init (LrgBuoyancy *self)
{
	self->fields = g_ptr_array_new_with_free_func (g_object_unref);
	self->gates = g_array_new (FALSE, FALSE, sizeof (Gate));
	self->hulls = g_hash_table_new_full (NULL, NULL, g_object_unref, hull_free0);
	self->bodies = g_hash_table_new_full (NULL, NULL, NULL, g_free);
}

LrgBuoyancy *
lrg_buoyancy_new (LrgDynamicsWorld *world)
{
	LrgBuoyancy *self;

	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), NULL);
	self = g_object_new (LRG_TYPE_BUOYANCY, NULL);
	self->world = g_object_ref (world);
	self->handler = g_signal_connect (world, "pre-substep", G_CALLBACK (on_pre_substep), self);
	return self;
}

void
lrg_buoyancy_add_field (LrgBuoyancy    *self,
                        LrgLiquidField *field)
{
	g_return_if_fail (LRG_IS_BUOYANCY (self));
	g_return_if_fail (LRG_IS_LIQUID_FIELD (field));
	if (self->world != NULL && !g_ptr_array_find (self->fields, field, NULL))
		g_ptr_array_add (self->fields, g_object_ref (field));
}

void
_lrg_buoyancy_ask_field (LrgBuoyancy    *self,
                         LrgLiquidField *field,
                         GSourceFunc     func,
                         gpointer        user_data)
{
	const Gate gate = { field, func, user_data, FALSE };

	g_array_append_val (self->gates, gate);
}

void
lrg_buoyancy_remove_field (LrgBuoyancy    *self,
                           LrgLiquidField *field)
{
	guint i;

	g_return_if_fail (LRG_IS_BUOYANCY (self));
	g_return_if_fail (LRG_IS_LIQUID_FIELD (field));
	if (self->world == NULL)
		return;
	release_field (self, field);
	for (i = 0; i < self->gates->len; i++)
		if (g_array_index (self->gates, Gate, i).field == field)
		{
			g_array_remove_index (self->gates, i);
			break;
		}
	g_ptr_array_remove (self->fields, field);
}

void
lrg_buoyancy_set_body_enabled (LrgBuoyancy *self,
                               guint        body,
                               gboolean     enabled)
{
	Body *b;

	g_return_if_fail (LRG_IS_BUOYANCY (self));
	if (self->world == NULL)
		return;
	b = get_body (self, body);
	if (!enabled)
		release_body (self, body, b);
	b->disabled = !enabled;
}

void
lrg_buoyancy_set_body_displaces (LrgBuoyancy *self,
                                 guint        body,
                                 gboolean     displaces)
{
	Body *known;

	g_return_if_fail (LRG_IS_BUOYANCY (self));
	if (self->world == NULL)
		return;
	known = get_body (self, body);
	known->displaces = !!displaces;
	if (!displaces && known->wet)
	{
		LrgDynamicsBodyKind kind;

		if (lrg_dynamics_world_get_body_kind (self->world, body, &kind, NULL) && kind == LRG_DYNAMICS_BODY_STATIC)
			body_dry (known, body);
	}
}

gboolean
lrg_buoyancy_get_state (LrgBuoyancy      *self,
                        guint             body,
                        LrgBuoyancyState *out)
{
	const Body *b;

	g_return_val_if_fail (LRG_IS_BUOYANCY (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	/* without a world there are no bodies: it was disposed of */
	b = self->world != NULL ? g_hash_table_lookup (self->bodies, GUINT_TO_POINTER (body)) : NULL;
	if (b == NULL || !b->wet)
	{
		memset (out, 0, sizeof *out);
		return FALSE;
	}
	*out = b->state;
	return TRUE;
}
