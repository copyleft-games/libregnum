/* lrg-camera-path.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCameraPath: a centripetal Catmull-Rom spline with a table of
 * distances, so it can be travelled at an even speed.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-camera-path.h"

/* table entries per segment between two points */
#define STEPS (64)

struct _LrgCameraPath
{
	GObject   parent_instance;

	GArray   *points;     /* gfloat[3] */
	gboolean  closed;
	gfloat   *distances;  /* n_segments * STEPS + 1 lengths, or NULL */
};

G_DEFINE_FINAL_TYPE (LrgCameraPath, lrg_camera_path, G_TYPE_OBJECT)

static void
lrg_camera_path_finalize (GObject *object)
{
	LrgCameraPath *self = LRG_CAMERA_PATH (object);

	g_clear_pointer (&self->points, g_array_unref);
	g_clear_pointer (&self->distances, g_free);

	G_OBJECT_CLASS (lrg_camera_path_parent_class)->finalize (object);
}

static void
lrg_camera_path_class_init (LrgCameraPathClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_camera_path_finalize;
}

static void
lrg_camera_path_init (LrgCameraPath *self)
{
	self->points = g_array_new (FALSE, FALSE, sizeof (gfloat) * 3);
}

/* ==========================================================================
 * The curve
 * ========================================================================== */

static gboolean
is_loop (LrgCameraPath *self)
{
	return self->closed && self->points->len >= 3;
}

static guint
n_segments (LrgCameraPath *self)
{
	if (self->points->len < 2)
		return 0;
	return is_loop (self) ? self->points->len : self->points->len - 1;
}

/* Point @i, which may lie one step outside an open path (mirrored). */
static void
control_point (LrgCameraPath *self,
               gint           i,
               gfloat        *out)
{
	gint          n = (gint) self->points->len;
	const gfloat *p = (const gfloat *) (gpointer) self->points->data;
	guint         k;

	if (is_loop (self))
		i = ((i % n) + n) % n;
	if (i >= 0 && i < n)
	{
		memcpy (out, p + i * 3, sizeof (gfloat) * 3);
		return;
	}
	for (k = 0; k < 3; k++)
		out[k] = (i < 0) ? 2.0f * p[k] - p[3 + k]
		                 : 2.0f * p[(n - 1) * 3 + k] - p[(n - 2) * 3 + k];
}

/* The knot spacing of the centripetal form: the square root of the chord. */
static gfloat
knot (const gfloat *a,
      const gfloat *b)
{
	gfloat x = b[0] - a[0], y = b[1] - a[1], z = b[2] - a[2];

	return MAX (sqrtf (sqrtf (x * x + y * y + z * z)), 1e-4f);
}

/* The segment from point @seg to the next one at @u in 0 .. 1. */
static void
curve_point (LrgCameraPath *self,
             guint          seg,
             gfloat         u,
             gfloat        *out)
{
	gfloat p[4][3];
	gfloat t1, t2, t3, t;
	guint  k;

	for (k = 0; k < 4; k++)
		control_point (self, (gint) seg + (gint) k - 1, p[k]);
	t1 = knot (p[0], p[1]);
	t2 = t1 + knot (p[1], p[2]);
	t3 = t2 + knot (p[2], p[3]);
	t = t1 + (t2 - t1) * u;

	/* Barry and Goldman's pyramid */
	for (k = 0; k < 3; k++)
	{
		gfloat a1 = p[0][k] + (p[1][k] - p[0][k]) * t / t1;
		gfloat a2 = p[1][k] + (p[2][k] - p[1][k]) * (t - t1) / (t2 - t1);
		gfloat a3 = p[2][k] + (p[3][k] - p[2][k]) * (t - t2) / (t3 - t2);
		gfloat b1 = a1 + (a2 - a1) * t / t2;
		gfloat b2 = a2 + (a3 - a2) * (t - t1) / (t3 - t1);

		out[k] = b1 + (b2 - b1) * (t - t1) / (t2 - t1);
	}
}

static void
changed (LrgCameraPath *self)
{
	g_clear_pointer (&self->distances, g_free);
}

static void
ensure_table (LrgCameraPath *self)
{
	guint   segs = n_segments (self);
	guint   i;
	gfloat  prev[3];
	gdouble total = 0.0;

	if (self->distances != NULL || segs == 0)
		return;
	self->distances = g_new0 (gfloat, segs * STEPS + 1);
	curve_point (self, 0, 0.0f, prev);
	for (i = 1; i <= segs * STEPS; i++)
	{
		gfloat p[3];
		guint  seg = (i - 1) / STEPS;

		curve_point (self, seg, (gfloat) (i - seg * STEPS) / (gfloat) STEPS, p);
		total += sqrt ((gdouble) ((p[0] - prev[0]) * (p[0] - prev[0]) +
		                          (p[1] - prev[1]) * (p[1] - prev[1]) +
		                          (p[2] - prev[2]) * (p[2] - prev[2])));
		self->distances[i] = (gfloat) total;
		memcpy (prev, p, sizeof prev);
	}
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgCameraPath *
lrg_camera_path_new (void)
{
	return (LrgCameraPath *) g_object_new (LRG_TYPE_CAMERA_PATH, NULL);
}

void
lrg_camera_path_add_point (LrgCameraPath *self,
                           gfloat         x,
                           gfloat         y,
                           gfloat         z)
{
	const gfloat p[3] = { x, y, z };

	g_return_if_fail (LRG_IS_CAMERA_PATH (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));

	g_array_append_vals (self->points, p, 1);
	changed (self);
}

void
lrg_camera_path_set_points (LrgCameraPath *self,
                            const gfloat  *xyz,
                            guint          n_points)
{
	gsize i;

	g_return_if_fail (LRG_IS_CAMERA_PATH (self));
	g_return_if_fail (xyz != NULL || n_points == 0);
	for (i = 0; i < (gsize) n_points * 3; i++)
		g_return_if_fail (isfinite (xyz[i]));

	g_array_set_size (self->points, 0);
	if (n_points > 0)
		g_array_append_vals (self->points, xyz, n_points);
	changed (self);
}

guint
lrg_camera_path_get_n_points (LrgCameraPath *self)
{
	g_return_val_if_fail (LRG_IS_CAMERA_PATH (self), 0);

	return self->points->len;
}

gboolean
lrg_camera_path_get_closed (LrgCameraPath *self)
{
	g_return_val_if_fail (LRG_IS_CAMERA_PATH (self), FALSE);

	return self->closed;
}

void
lrg_camera_path_set_closed (LrgCameraPath *self,
                            gboolean       closed)
{
	g_return_if_fail (LRG_IS_CAMERA_PATH (self));

	closed = !!closed;
	if (self->closed == closed)
		return;
	self->closed = closed;
	changed (self);
}

gfloat
lrg_camera_path_get_length (LrgCameraPath *self)
{
	guint segs;

	g_return_val_if_fail (LRG_IS_CAMERA_PATH (self), 0.0f);

	segs = n_segments (self);
	if (segs == 0)
		return 0.0f;
	ensure_table (self);
	return self->distances[segs * STEPS];
}

gboolean
lrg_camera_path_evaluate (LrgCameraPath *self,
                          gfloat         distance,
                          gfloat        *out_position,
                          gfloat        *out_tangent)
{
	gfloat length, u, a[3], b[3], len;
	guint  lo, hi, last, seg, k;

	g_return_val_if_fail (LRG_IS_CAMERA_PATH (self), FALSE);
	g_return_val_if_fail (out_position != NULL, FALSE);

	if (self->points->len == 0)
		return FALSE;
	length = lrg_camera_path_get_length (self);
	if (length <= 0.0f)
	{
		control_point (self, 0, out_position);
		if (out_tangent != NULL)
		{
			out_tangent[0] = out_tangent[1] = 0.0f;
			out_tangent[2] = -1.0f;
		}
		return TRUE;
	}

	if (!isfinite (distance))
		distance = 0.0f;
	if (is_loop (self))
	{
		distance = fmodf (distance, length);
		if (distance < 0.0f)
			distance += length;
	}
	distance = CLAMP (distance, 0.0f, length);

	/* The table step holding the distance */
	last = n_segments (self) * STEPS;
	lo = 0;
	hi = last;
	while (hi - lo > 1)
	{
		guint mid = (lo + hi) / 2;

		if (self->distances[mid] <= distance)
			lo = mid;
		else
			hi = mid;
	}
	len = self->distances[lo + 1] - self->distances[lo];
	u = (len > 0.0f) ? (distance - self->distances[lo]) / len : 0.0f;
	seg = lo / STEPS;
	u = ((gfloat) (lo - seg * STEPS) + CLAMP (u, 0.0f, 1.0f)) / (gfloat) STEPS;
	curve_point (self, seg, u, out_position);

	if (out_tangent != NULL)
	{
		const gfloat h = 0.5f / (gfloat) STEPS;

		curve_point (self, seg, MAX (u - h, 0.0f), a);
		curve_point (self, seg, MIN (u + h, 1.0f), b);
		len = 0.0f;
		for (k = 0; k < 3; k++)
		{
			out_tangent[k] = b[k] - a[k];
			len += out_tangent[k] * out_tangent[k];
		}
		len = sqrtf (len);
		for (k = 0; k < 3; k++)
			out_tangent[k] = (len > 0.0f) ? out_tangent[k] / len : (k == 2 ? -1.0f : 0.0f);
	}
	return TRUE;
}
