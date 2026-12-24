/* lrg-mesh-surface.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSurface: random points, closest points and rays on a snapshot of
 * an LrgMeshData.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-mesh-surface.h"

struct _LrgMeshSurface
{
	GObject      parent_instance;

	LrgMeshData *mesh;
	LrgBakeBvh  *bvh;
	gdouble     *cumulative;   /* weight of triangles 0 .. i */
	gfloat      *density;      /* per vertex, >= 0; NULL for even */
	gdouble      area;
	gdouble      weight;
};

G_DEFINE_FINAL_TYPE (LrgMeshSurface, lrg_mesh_surface, G_TYPE_OBJECT)

/* ==========================================================================
 * LrgMeshPoint (boxed)
 * ========================================================================== */

LrgMeshPoint *
lrg_mesh_point_copy (const LrgMeshPoint *point)
{
	g_return_val_if_fail (point != NULL, NULL);

	return (LrgMeshPoint *) g_memdup2 (point, sizeof (LrgMeshPoint));
}

void
lrg_mesh_point_free (LrgMeshPoint *point)
{
	g_free (point);
}

G_DEFINE_BOXED_TYPE (LrgMeshPoint, lrg_mesh_point, lrg_mesh_point_copy, lrg_mesh_point_free)

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_mesh_surface_finalize (GObject *object)
{
	LrgMeshSurface *self = LRG_MESH_SURFACE (object);

	g_clear_pointer (&self->mesh, lrg_mesh_data_free);
	g_clear_object (&self->bvh);
	g_free (self->cumulative);
	g_free (self->density);

	G_OBJECT_CLASS (lrg_mesh_surface_parent_class)->finalize (object);
}

static void
lrg_mesh_surface_class_init (LrgMeshSurfaceClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_mesh_surface_finalize;
}

static void
lrg_mesh_surface_init (LrgMeshSurface *self)
{
}

/* ==========================================================================
 * Construction
 * ========================================================================== */

/* cross (b - a, c - a) of a triangle: twice its area, along its front. */
static void
triangle_cross (const LrgMeshData *mesh,
                guint              triangle,
                gdouble           *out)
{
	const gfloat  *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const guint32 *tri = lrg_mesh_data_get_indices (mesh, NULL) + (gsize) triangle * 3;
	const gfloat  *a = positions + (gsize) tri[0] * 3;
	const gfloat  *b = positions + (gsize) tri[1] * 3;
	const gfloat  *c = positions + (gsize) tri[2] * 3;
	gdouble        e1[3];
	gdouble        e2[3];
	gint           k;

	for (k = 0; k < 3; k++)
	{
		e1[k] = (gdouble) b[k] - a[k];
		e2[k] = (gdouble) c[k] - a[k];
	}
	out[0] = e1[1] * e2[2] - e1[2] * e2[1];
	out[1] = e1[2] * e2[0] - e1[0] * e2[2];
	out[2] = e1[0] * e2[1] - e1[1] * e2[0];
}

/* Areas, and their running sum weighted by density. */
static void
build_distribution (LrgMeshSurface *self)
{
	guint          n = lrg_mesh_data_get_n_triangles (self->mesh);
	const guint32 *indices = lrg_mesh_data_get_indices (self->mesh, NULL);
	guint          t;

	self->cumulative = g_new (gdouble, MAX (n, 1));
	for (t = 0; t < n; t++)
	{
		gdouble cross[3];
		gdouble area;
		gdouble weight;

		triangle_cross (self->mesh, t, cross);
		area = 0.5 * sqrt (cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2]);
		if (!isfinite (area))
			area = 0.0;
		weight = area;
		if (self->density != NULL)
			weight *= ((gdouble) self->density[indices[(gsize) t * 3]] +
			           self->density[indices[(gsize) t * 3 + 1]] +
			           self->density[indices[(gsize) t * 3 + 2]]) / 3.0;
		self->area += area;
		self->weight += weight;
		self->cumulative[t] = self->weight;
	}
}

LrgMeshSurface *
lrg_mesh_surface_new (const LrgMeshData  *mesh,
                      const gchar        *density_layer,
                      GError            **error)
{
	g_autoptr(LrgMeshSurface) self = NULL;
	const gfloat             *density = NULL;
	gsize                     n_floats;
	gsize                     i;

	g_return_val_if_fail (mesh != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	self = g_object_new (LRG_TYPE_MESH_SURFACE, NULL);
	if (density_layer != NULL)
	{
		guint n_components;

		density = lrg_mesh_data_get_layer (mesh, density_layer, &n_components, &n_floats);
		if (n_components != 1)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING,
			             "The mesh has no 1-component layer \"%s\"", density_layer);
			return NULL;
		}
		self->density = g_new0 (gfloat, MAX (n_floats, 1));
		for (i = 0; i < n_floats; i++)
			if (density[i] > 0.0f && isfinite (density[i]))
				self->density[i] = density[i];
	}
	self->bvh = lrg_mesh_data_to_bvh (mesh, error);
	if (self->bvh == NULL)
		return NULL;
	self->mesh = lrg_mesh_data_copy (mesh);
	build_distribution (self);
	return g_steal_pointer (&self);
}

const LrgMeshData *
lrg_mesh_surface_get_mesh (LrgMeshSurface *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), NULL);

	return self->mesh;
}

LrgBakeBvh *
lrg_mesh_surface_get_bvh (LrgMeshSurface *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), NULL);

	return self->bvh;
}

gdouble
lrg_mesh_surface_get_area (LrgMeshSurface *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), 0.0);

	return self->area;
}

gdouble
lrg_mesh_surface_get_weight (LrgMeshSurface *self)
{
	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), 0.0);

	return self->weight;
}

/* ==========================================================================
 * Points
 * ========================================================================== */

/* Fills everything but distance and backface. */
static void
evaluate (LrgMeshSurface *self,
          guint           triangle,
          gfloat          u,
          gfloat          v,
          LrgMeshPoint   *out)
{
	gfloat  value[4];
	gdouble cross[3];
	gdouble length;
	gint    k;

	memset (out, 0, sizeof *out);
	out->triangle = triangle;
	out->u = u;
	out->v = v;
	lrg_mesh_data_interpolate (self->mesh, LRG_MESH_ATTRIBUTE_POSITION, triangle, u, v, value);
	memcpy (out->position, value, sizeof out->position);

	triangle_cross (self->mesh, triangle, cross);
	length = sqrt (cross[0] * cross[0] + cross[1] * cross[1] + cross[2] * cross[2]);
	for (k = 0; k < 3; k++)
		out->face_normal[k] = length > 0.0 ? (gfloat) (cross[k] / length) : 0.0f;

	/* opposite vertex normals cancel out: use the face then */
	if (lrg_mesh_data_interpolate (self->mesh, LRG_MESH_ATTRIBUTE_NORMAL, triangle, u, v, value) &&
	    value[0] * value[0] + value[1] * value[1] + value[2] * value[2] > 0.5f)
		memcpy (out->normal, value, sizeof out->normal);
	else
		memcpy (out->normal, out->face_normal, sizeof out->normal);
}

void
lrg_mesh_surface_get_point (LrgMeshSurface *self,
                            guint           triangle,
                            gfloat          u,
                            gfloat          v,
                            LrgMeshPoint   *out_point)
{
	g_return_if_fail (LRG_IS_MESH_SURFACE (self));
	g_return_if_fail (triangle < lrg_mesh_data_get_n_triangles (self->mesh));
	g_return_if_fail (out_point != NULL);

	evaluate (self, triangle, u, v, out_point);
}

gboolean
lrg_mesh_surface_sample (LrgMeshSurface *self,
                         gdouble         r1,
                         gdouble         r2,
                         gdouble         r3,
                         LrgMeshPoint   *out_point)
{
	gdouble target;
	gdouble before;
	gdouble w[3];
	gdouble root;
	guint   lo = 0;
	guint   hi;

	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), FALSE);
	g_return_val_if_fail (out_point != NULL, FALSE);

	memset (out_point, 0, sizeof *out_point);
	if (!(self->weight > 0.0) || !isfinite (self->weight))
		return FALSE;
	r1 = CLAMP (r1, 0.0, 1.0);
	r2 = CLAMP (r2, 0.0, 1.0);
	r3 = CLAMP (r3, 0.0, 1.0);

	/* the first triangle whose running sum passes the target; weightless
	 * triangles do not raise the sum, so they are never it */
	target = r1 * self->weight;
	hi = lrg_mesh_data_get_n_triangles (self->mesh) - 1;
	while (lo < hi)
	{
		guint mid = lo + (hi - lo) / 2;

		if (self->cumulative[mid] > target)
			hi = mid;
		else
			lo = mid + 1;
	}
	/* r1 = 1 ends on the last triangle: step back over weightless ones */
	while (lo > 0 && self->cumulative[lo] <= self->cumulative[lo - 1])
		lo--;
	before = lo > 0 ? self->cumulative[lo - 1] : 0.0;

	if (self->density == NULL)
	{
		root = sqrt (r2);
		w[1] = root * (1.0 - r3);
		w[2] = root * r3;
	}
	else
	{
		/*
		 * The density d0 w0 + d1 w1 + d2 w2 is a mix of three simple
		 * ones: choose a corner k by its d (with what is left of r1),
		 * then draw w[k] from the distribution proportional to w[k],
		 * whose CDF is 3 x^2 - 2 x^3, and share the rest evenly.
		 */
		const guint32 *tri = lrg_mesh_data_get_indices (self->mesh, NULL) + (gsize) lo * 3;
		gdouble        d[3];
		gdouble        pick;
		gdouble        x;
		gint           k;

		for (k = 0; k < 3; k++)
			d[k] = self->density[tri[k]];
		pick = (target - before) / (self->cumulative[lo] - before) * (d[0] + d[1] + d[2]);
		for (k = 0; k < 2 && pick >= d[k]; k++)
			pick -= d[k];
		while (k > 0 && d[k] == 0.0)
			k--;
		x = 0.5 - sin (asin (CLAMP (1.0 - 2.0 * r2, -1.0, 1.0)) / 3.0);
		w[k] = x;
		w[(k + 1) % 3] = (1.0 - x) * r3;
		w[(k + 2) % 3] = (1.0 - x) * (1.0 - r3);
	}
	evaluate (self, lo, (gfloat) w[1], (gfloat) w[2], out_point);
	return TRUE;
}

LrgMeshPoint *
lrg_mesh_surface_sample_points (LrgMeshSurface *self,
                                guint           n_points,
                                guint32         seed,
                                guint          *out_n_points)
{
	LrgMeshPoint *points;
	GRand        *rand;
	guint         i;

	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), NULL);
	g_return_val_if_fail (out_n_points != NULL, NULL);

	*out_n_points = 0;
	if (n_points == 0 || !(self->weight > 0.0) || !isfinite (self->weight))
		return NULL;
	points = g_new (LrgMeshPoint, n_points);
	rand = g_rand_new_with_seed (seed);
	for (i = 0; i < n_points; i++)
	{
		gdouble r1 = g_rand_double (rand);
		gdouble r2 = g_rand_double (rand);
		gdouble r3 = g_rand_double (rand);

		lrg_mesh_surface_sample (self, r1, r2, r3, &points[i]);
	}
	g_rand_free (rand);
	*out_n_points = n_points;
	return points;
}

/* ==========================================================================
 * Queries
 * ========================================================================== */

static gboolean
finite3 (const gfloat *p)
{
	return isfinite (p[0]) && isfinite (p[1]) && isfinite (p[2]);
}

static void
fill_from_hit (LrgMeshSurface   *self,
               const LrgBakeHit *hit,
               LrgMeshPoint     *out)
{
	if (out == NULL)
		return;
	evaluate (self, hit->triangle, hit->u, hit->v, out);
	out->distance = hit->t;
	out->backface = hit->backface;
}

gboolean
lrg_mesh_surface_closest_point (LrgMeshSurface *self,
                                const gfloat   *point,
                                gfloat          max_distance,
                                LrgMeshPoint   *out_point)
{
	LrgBakeHit hit;

	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), FALSE);
	g_return_val_if_fail (point != NULL, FALSE);

	if (!lrg_bake_bvh_closest_point (self->bvh, point, max_distance, &hit))
		return FALSE;
	fill_from_hit (self, &hit, out_point);
	return TRUE;
}

gboolean
lrg_mesh_surface_ray_cast (LrgMeshSurface *self,
                           const gfloat   *origin,
                           const gfloat   *direction,
                           gfloat          max_distance,
                           LrgMeshPoint   *out_point)
{
	LrgBakeHit hit;

	g_return_val_if_fail (LRG_IS_MESH_SURFACE (self), FALSE);
	g_return_val_if_fail (origin != NULL && direction != NULL, FALSE);

	if (!finite3 (origin) || !finite3 (direction))
		return FALSE;
	if (!lrg_bake_bvh_intersect (self->bvh, origin, direction, 0.0f, max_distance, &hit))
		return FALSE;
	fill_from_hit (self, &hit, out_point);
	return TRUE;
}
