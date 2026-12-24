/* lrg-mesh-profile.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Profiles and paths, and the lathe, extrude, sweep and loft meshes made
 * from them.
 *
 * All four build a grid: one row of points for each step (an angle, a
 * height, a place on the path, a section), one column for each point of
 * the outline.  skin_grid() turns such a grid into triangles.
 */

#include "config.h"

#include <string.h>

#include "lrg-mesh-profile.h"
#include "lrg-modelling-private.h"
#include "../scene/lrg-mesh-data-private.h"

#define DEFAULT_SEGMENTS (8)
#define MAX_SEGMENTS     (256)
#define MAX_LATHE_STEPS  (65536)
#define MAX_POINTS       (65536)

#define FULL_TURN (2.0 * G_PI)

/* most points of a drawn outline times rows */
#define MAX_GRID (G_GUINT64_CONSTANT (1) << 24)

/* FALSE when the walls would get too large: checked before any allocation. */
static gboolean
check_grid (guint64   n_rows,
            guint64   n_columns,
            GError  **error)
{
	if (n_columns == 0 || n_rows <= MAX_GRID / n_columns)
		return TRUE;
	g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
	             "%" G_GUINT64_FORMAT " sections of %" G_GUINT64_FORMAT " points are too many", n_rows, n_columns);
	return FALSE;
}

/* ==========================================================================
 * LrgMeshProfile
 * ========================================================================== */

typedef struct
{
	gdouble  x;
	gdouble  y;
	gboolean smooth;
} ProfilePoint;

struct _LrgMeshProfile
{
	GObject    parent_instance;

	gboolean   closed;
	guint      segments;
	GArray    *points;     /* ProfilePoint */
	GPtrArray *holes;      /* LrgMeshProfile */
};

G_DEFINE_FINAL_TYPE (LrgMeshProfile, lrg_mesh_profile, G_TYPE_OBJECT)

static void
lrg_mesh_profile_finalize (GObject *object)
{
	LrgMeshProfile *self = LRG_MESH_PROFILE (object);

	g_array_unref (self->points);
	g_ptr_array_unref (self->holes);

	G_OBJECT_CLASS (lrg_mesh_profile_parent_class)->finalize (object);
}

static void
lrg_mesh_profile_class_init (LrgMeshProfileClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_mesh_profile_finalize;
}

static void
lrg_mesh_profile_init (LrgMeshProfile *self)
{
	self->segments = DEFAULT_SEGMENTS;
	self->points = g_array_new (FALSE, FALSE, sizeof (ProfilePoint));
	self->holes = g_ptr_array_new_with_free_func (g_object_unref);
}

LrgMeshProfile *
lrg_mesh_profile_new (gboolean closed)
{
	LrgMeshProfile *self = (LrgMeshProfile *) g_object_new (LRG_TYPE_MESH_PROFILE, NULL);

	self->closed = !!closed;
	return self;
}

LrgMeshProfile *
lrg_mesh_profile_new_rectangle (gfloat width,
                                gfloat height,
                                gfloat radius,
                                guint  segments)
{
	LrgMeshProfile *self;
	gdouble         w = 0.5 * width;
	gdouble         h = 0.5 * height;
	gdouble         r;
	guint           corner;
	guint           i;

	g_return_val_if_fail (width > 0.0f && height > 0.0f, NULL);

	self = lrg_mesh_profile_new (TRUE);
	self->segments = 1;
	r = CLAMP (radius, 0.0, MIN (w, h));
	segments = CLAMP (segments, 1, MAX_SEGMENTS);
	for (corner = 0; corner < 4; corner++)
	{
		gdouble sx = corner == 0 || corner == 3 ? 1.0 : -1.0;
		gdouble sy = corner < 2 ? 1.0 : -1.0;

		if (r <= 0.0)
		{
			lrg_mesh_profile_add_point (self, (gfloat) (sx * w), (gfloat) (sy * h), FALSE);
			continue;
		}
		for (i = 0; i <= segments; i++)
		{
			gdouble angle = 0.5 * G_PI * (corner + (gdouble) i / segments);

			lrg_mesh_profile_add_point (self, (gfloat) (sx * (w - r) + r * cos (angle)),
			                            (gfloat) (sy * (h - r) + r * sin (angle)), TRUE);
		}
	}
	return self;
}

LrgMeshProfile *
lrg_mesh_profile_new_circle (gfloat radius,
                             guint  segments)
{
	LrgMeshProfile *self;
	guint           i;

	g_return_val_if_fail (radius > 0.0f, NULL);

	self = lrg_mesh_profile_new (TRUE);
	self->segments = 1;
	segments = CLAMP (segments, 3, MAX_POINTS);
	for (i = 0; i < segments; i++)
	{
		gdouble angle = FULL_TURN * i / segments;

		lrg_mesh_profile_add_point (self, (gfloat) (radius * cos (angle)), (gfloat) (radius * sin (angle)), TRUE);
	}
	return self;
}

LrgMeshProfile *
lrg_mesh_profile_new_polygon (gfloat radius,
                              gfloat inner_radius,
                              guint  sides)
{
	LrgMeshProfile *self;
	guint           i;
	guint           n;

	g_return_val_if_fail (radius > 0.0f, NULL);

	self = lrg_mesh_profile_new (TRUE);
	sides = CLAMP (sides, 3, MAX_POINTS / 2);
	n = inner_radius > 0.0f ? sides * 2 : sides;
	for (i = 0; i < n; i++)
	{
		gdouble angle = 0.5 * G_PI + FULL_TURN * i / n;
		gdouble r = inner_radius > 0.0f && (i & 1) ? inner_radius : radius;

		lrg_mesh_profile_add_point (self, (gfloat) (r * cos (angle)), (gfloat) (r * sin (angle)), FALSE);
	}
	return self;
}

void
lrg_mesh_profile_add_point (LrgMeshProfile *self,
                            gfloat          x,
                            gfloat          y,
                            gboolean        smooth)
{
	ProfilePoint point;

	g_return_if_fail (LRG_IS_MESH_PROFILE (self));
	g_return_if_fail (isfinite (x) && isfinite (y));

	point.x = x;
	point.y = y;
	point.smooth = !!smooth;
	g_array_append_val (self->points, point);
}

guint
lrg_mesh_profile_get_n_points (LrgMeshProfile *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PROFILE (self), 0);

	return self->points->len;
}

gboolean
lrg_mesh_profile_get_point (LrgMeshProfile *self,
                            guint           index,
                            gfloat         *x,
                            gfloat         *y,
                            gboolean       *smooth)
{
	const ProfilePoint *point;

	g_return_val_if_fail (LRG_IS_MESH_PROFILE (self), FALSE);

	if (index >= self->points->len)
		return FALSE;
	point = &g_array_index (self->points, ProfilePoint, index);
	if (x != NULL)
		*x = (gfloat) point->x;
	if (y != NULL)
		*y = (gfloat) point->y;
	if (smooth != NULL)
		*smooth = point->smooth;
	return TRUE;
}

void
lrg_mesh_profile_set_segments (LrgMeshProfile *self,
                               guint           segments)
{
	g_return_if_fail (LRG_IS_MESH_PROFILE (self));

	self->segments = CLAMP (segments, 1, MAX_SEGMENTS);
}

guint
lrg_mesh_profile_get_segments (LrgMeshProfile *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PROFILE (self), 0);

	return self->segments;
}

gboolean
lrg_mesh_profile_get_closed (LrgMeshProfile *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PROFILE (self), FALSE);

	return self->closed;
}

gboolean
lrg_mesh_profile_add_hole (LrgMeshProfile *self,
                           LrgMeshProfile *hole)
{
	g_return_val_if_fail (LRG_IS_MESH_PROFILE (self), FALSE);
	g_return_val_if_fail (LRG_IS_MESH_PROFILE (hole), FALSE);

	if (self == hole || !self->closed || !hole->closed || hole->holes->len > 0)
		return FALSE;
	g_ptr_array_add (self->holes, g_object_ref (hole));
	return TRUE;
}

/* ==========================================================================
 * LrgMeshPath
 * ========================================================================== */

/* x, y, z, scale, roll */
#define PATH_VALUES (5)

struct _LrgMeshPath
{
	GObject   parent_instance;

	gboolean  closed;
	guint     segments;
	GArray   *values;    /* gdouble[PATH_VALUES] */
	GArray   *smooth;    /* guint8 */
};

G_DEFINE_FINAL_TYPE (LrgMeshPath, lrg_mesh_path, G_TYPE_OBJECT)

static void
lrg_mesh_path_finalize (GObject *object)
{
	LrgMeshPath *self = LRG_MESH_PATH (object);

	g_array_unref (self->values);
	g_array_unref (self->smooth);

	G_OBJECT_CLASS (lrg_mesh_path_parent_class)->finalize (object);
}

static void
lrg_mesh_path_class_init (LrgMeshPathClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_mesh_path_finalize;
}

static void
lrg_mesh_path_init (LrgMeshPath *self)
{
	self->segments = DEFAULT_SEGMENTS;
	self->values = g_array_new (FALSE, FALSE, sizeof (gdouble));
	self->smooth = g_array_new (FALSE, FALSE, sizeof (guint8));
}

LrgMeshPath *
lrg_mesh_path_new (gboolean closed)
{
	LrgMeshPath *self = (LrgMeshPath *) g_object_new (LRG_TYPE_MESH_PATH, NULL);

	self->closed = !!closed;
	return self;
}

void
lrg_mesh_path_add_point (LrgMeshPath *self,
                         gfloat       x,
                         gfloat       y,
                         gfloat       z,
                         gboolean     smooth)
{
	lrg_mesh_path_add_point_full (self, x, y, z, smooth, 1.0f, 0.0f);
}

void
lrg_mesh_path_add_point_full (LrgMeshPath *self,
                              gfloat       x,
                              gfloat       y,
                              gfloat       z,
                              gboolean     smooth,
                              gfloat       scale,
                              gfloat       roll)
{
	gdouble values[PATH_VALUES];
	guint8  flag = !!smooth;

	g_return_if_fail (LRG_IS_MESH_PATH (self));
	g_return_if_fail (isfinite (x) && isfinite (y) && isfinite (z));
	g_return_if_fail (isfinite (scale) && isfinite (roll));

	values[0] = x;
	values[1] = y;
	values[2] = z;
	values[3] = MAX (scale, 0.0f);
	values[4] = roll;
	g_array_append_vals (self->values, values, PATH_VALUES);
	g_array_append_val (self->smooth, flag);
}

guint
lrg_mesh_path_get_n_points (LrgMeshPath *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PATH (self), 0);

	return self->smooth->len;
}

void
lrg_mesh_path_set_segments (LrgMeshPath *self,
                            guint        segments)
{
	g_return_if_fail (LRG_IS_MESH_PATH (self));

	self->segments = CLAMP (segments, 1, MAX_SEGMENTS);
}

guint
lrg_mesh_path_get_segments (LrgMeshPath *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PATH (self), 0);

	return self->segments;
}

gboolean
lrg_mesh_path_get_closed (LrgMeshPath *self)
{
	g_return_val_if_fail (LRG_IS_MESH_PATH (self), FALSE);

	return self->closed;
}

/* ==========================================================================
 * Curves
 * ========================================================================== */

/*
 * A chain of points of dim values each.  The first n_place values are a
 * place, which is curved; the others change evenly between two points.
 */
typedef struct
{
	guint    dim;
	guint    n_place;
	guint    n;
	gboolean closed;
	guint    segments;
	gboolean round_ends;    /* a smooth end on x = 0 continues mirrored */
	gdouble *values;
	guint8  *smooth;
} Chain;

static gdouble
chain_distance (const Chain   *chain,
                const gdouble *a,
                const gdouble *b)
{
	gdouble sum = 0.0;
	guint   k;

	for (k = 0; k < chain->n_place; k++)
		sum += (b[k] - a[k]) * (b[k] - a[k]);
	return sqrt (sum);
}

/* Drops points at the place of the one before. */
static void
chain_clean (Chain *chain)
{
	guint kept = 0;
	guint i;

	for (i = 0; i < chain->n; i++)
	{
		const gdouble *from = chain->values + (gsize) i * chain->dim;

		if (kept > 0 && chain_distance (chain, chain->values + (gsize) (kept - 1) * chain->dim, from) <= 1e-9)
			continue;
		memmove (chain->values + (gsize) kept * chain->dim, from, chain->dim * sizeof (gdouble));
		chain->smooth[kept] = chain->smooth[i];
		kept++;
	}
	while (chain->closed && kept > 1 &&
	       chain_distance (chain, chain->values, chain->values + (gsize) (kept - 1) * chain->dim) <= 1e-9)
		kept--;
	chain->n = kept;
}

/* The point before (-1) or after (+1) point @i as a neighbour for a
 * tangent; FALSE where the chain ends or has a corner. */
static gboolean
chain_neighbour (const Chain *chain,
                 guint        i,
                 gint         step,
                 gdouble     *out)
{
	const gdouble *here = chain->values + (gsize) i * chain->dim;

	if (!chain->smooth[i])
		return FALSE;
	if (chain->closed)
		i = (i + chain->n + (guint) step) % chain->n;
	else if (step < 0 ? i > 0 : i + 1 < chain->n)
		i += (guint) step;
	else if (chain->round_ends && fabs (here[0]) < 1e-6)
	{
		/* the other side of the axis */
		memcpy (out, chain->values + (gsize) (i - (guint) step) * chain->dim, chain->n_place * sizeof (gdouble));
		out[0] = -out[0];
		return TRUE;
	}
	else
		return FALSE;
	memcpy (out, chain->values + (gsize) i * chain->dim, chain->n_place * sizeof (gdouble));
	return TRUE;
}

/* Draws the chain.  @out gets dim values for each point, @out_sharp a flag.
 * A closed chain does not repeat its first point. */
static void
chain_draw (const Chain *chain,
            GArray      *out,
            GArray      *out_sharp)
{
	g_autofree gdouble *before = g_new (gdouble, chain->dim);
	g_autofree gdouble *after = g_new (gdouble, chain->dim);
	g_autofree gdouble *m1 = g_new (gdouble, chain->dim);
	g_autofree gdouble *m2 = g_new (gdouble, chain->dim);
	g_autofree gdouble *value = g_new (gdouble, chain->dim);
	guint               spans = chain->closed ? chain->n : chain->n - 1;
	guint8              sharp;
	guint               i;
	guint               k;

	for (i = 0; i < spans; i++)
	{
		guint          j = (i + 1) % chain->n;
		const gdouble *p1 = chain->values + (gsize) i * chain->dim;
		const gdouble *p2 = chain->values + (gsize) j * chain->dim;
		gboolean       round1 = chain_neighbour (chain, i, -1, before);
		gboolean       round2 = chain_neighbour (chain, j, 1, after);
		guint          pieces = round1 || round2 ? chain->segments : 1;
		gdouble        dt = sqrt (chain_distance (chain, p1, p2));
		guint          s;

		for (k = chain->n_place; k < chain->dim; k++)
			if (p1[k] != p2[k])
				pieces = chain->segments;
		/* centripetal Catmull-Rom: no loops at uneven distances */
		for (k = 0; k < chain->n_place; k++)
		{
			gdouble d = p2[k] - p1[k];

			m1[k] = m2[k] = d;
			if (round1)
			{
				gdouble dt0 = sqrt (chain_distance (chain, before, p1));

				m1[k] = ((p1[k] - before[k]) / dt0 - (p2[k] - before[k]) / (dt0 + dt) + d / dt) * dt;
			}
			if (round2)
			{
				gdouble dt2 = sqrt (chain_distance (chain, p2, after));

				m2[k] = (d / dt - (after[k] - p1[k]) / (dt + dt2) + (after[k] - p2[k]) / dt2) * dt;
			}
			if (round1 && !round2)
				m2[k] = 2.0 * d - m1[k];
			else if (round2 && !round1)
				m1[k] = 2.0 * d - m2[k];
		}
		for (s = 0; s < pieces; s++)
		{
			gdouble t = (gdouble) s / pieces;
			gdouble t2 = t * t;
			gdouble t3 = t2 * t;

			for (k = 0; k < chain->dim; k++)
			{
				if (s == 0)
					value[k] = p1[k];
				else if (k < chain->n_place)
					value[k] = (2.0 * t3 - 3.0 * t2 + 1.0) * p1[k] + (t3 - 2.0 * t2 + t) * m1[k] +
					           (3.0 * t2 - 2.0 * t3) * p2[k] + (t3 - t2) * m2[k];
				else
					value[k] = p1[k] + (p2[k] - p1[k]) * t;
			}
			sharp = s == 0 && !chain->smooth[i];
			g_array_append_vals (out, value, chain->dim);
			g_array_append_val (out_sharp, sharp);
		}
	}
	if (!chain->closed)
	{
		sharp = !chain->smooth[chain->n - 1];
		g_array_append_vals (out, chain->values + (gsize) (chain->n - 1) * chain->dim, chain->dim);
		g_array_append_val (out_sharp, sharp);
	}
}

/* ==========================================================================
 * Outlines
 * ========================================================================== */

/* A drawn profile: the outline and its holes. */
typedef struct
{
	gboolean  closed;
	GArray   *points;      /* gdouble[2] */
	GArray   *sharp;       /* guint8 */
	GArray   *u;           /* gdouble: fraction of the ring's length */
	GArray   *ends;        /* guint: end of each ring, in points */
} Outline;

static void
outline_free (Outline *outline)
{
	if (outline == NULL)
		return;
	g_array_unref (outline->points);
	g_array_unref (outline->sharp);
	g_array_unref (outline->u);
	g_array_unref (outline->ends);
	g_free (outline);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (Outline, outline_free)

static Outline *
outline_new (gboolean closed)
{
	Outline *outline = g_new0 (Outline, 1);

	outline->closed = closed;
	outline->points = g_array_new (FALSE, FALSE, sizeof (gdouble));
	outline->sharp = g_array_new (FALSE, FALSE, sizeof (guint8));
	outline->u = g_array_new (FALSE, FALSE, sizeof (gdouble));
	outline->ends = g_array_new (FALSE, FALSE, sizeof (guint));
	return outline;
}

/* Fractions of the length at the points of a ring. */
static void
measure_ring (const gdouble *points,
              guint          n,
              gboolean       closed,
              gdouble       *u)
{
	gdouble length = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		const gdouble *a = points + i * 2;
		const gdouble *b = points + ((i + 1) % n) * 2;

		u[i] = length;
		if (i + 1 < n || closed)
			length += hypot (b[0] - a[0], b[1] - a[1]);
	}
	for (i = 0; i < n; i++)
		u[i] = length > 0.0 ? u[i] / length : 0.0;
}

static gboolean
outline_add_ring (Outline         *outline,
                  LrgMeshProfile  *profile,
                  gboolean         lathe,
                  gboolean         to_axis,
                  GError         **error)
{
	Chain               chain;
	g_autofree gdouble *values = g_new (gdouble, ((gsize) profile->points->len + 2) * 2);
	g_autofree guint8  *smooth = g_new (guint8, (gsize) profile->points->len + 2);
	guint               start = outline->sharp->len;
	guint               n = 0;
	guint               i;
	gdouble            *points;

	/* a line to the axis and back does not make one point an outline */
	to_axis = to_axis && profile->points->len > 1;
	for (i = 0; i < profile->points->len; i++)
	{
		const ProfilePoint *p = &g_array_index (profile->points, ProfilePoint, i);

		if (lathe && p->x < -1e-6)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "profile point %u is left of the axis", i);
			return FALSE;
		}
		if (to_axis && i == 0 && p->x > 1e-6)
		{
			values[0] = 0.0;
			values[1] = p->y;
			smooth[n++] = FALSE;
		}
		values[n * 2] = lathe && p->x < 1e-6 ? 0.0 : p->x;
		values[n * 2 + 1] = p->y;
		smooth[n++] = (guint8) p->smooth;
		if (to_axis && i + 1 == profile->points->len && p->x > 1e-6)
		{
			/* the flat end keeps its edge */
			values[n * 2] = 0.0;
			values[n * 2 + 1] = p->y;
			smooth[n++] = FALSE;
		}
	}
	if (to_axis && n > 2)
	{
		/* a line added to the axis meets the outline in a corner */
		if (n > profile->points->len && values[0] == 0.0 &&
		    g_array_index (profile->points, ProfilePoint, 0).x > 1e-6)
			smooth[1] = FALSE;
		if (g_array_index (profile->points, ProfilePoint, profile->points->len - 1).x > 1e-6)
			smooth[n - 2] = FALSE;
	}
	chain.dim = 2;
	chain.n_place = 2;
	chain.n = n;
	chain.closed = profile->closed;
	chain.segments = profile->segments;
	chain.round_ends = lathe;
	chain.values = values;
	chain.smooth = smooth;
	chain_clean (&chain);
	if (chain.n < (profile->closed ? 3u : 2u))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		             "a profile needs %d different points", profile->closed ? 3 : 2);
		return FALSE;
	}
	chain_draw (&chain, outline->points, outline->sharp);
	n = outline->sharp->len - start;
	points = &g_array_index (outline->points, gdouble, (gsize) start * 2);
	if (lathe)
		for (i = 0; i < n; i++)
			points[i * 2] = MAX (points[i * 2], 0.0);
	if (profile->closed)
	{
		/* the solid is always left: outlines run counter-clockwise, holes
		 * clockwise.  The first point stays the first. */
		gdouble area = _lrg_modelling_ring_area (points, n);

		if (area == 0.0)
		{
			g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			                     "a closed profile encloses no area");
			return FALSE;
		}
		if ((area > 0.0) != (outline->ends->len == 0))
		{
			guint8 *sharp = &g_array_index (outline->sharp, guint8, start);
			guint   a = 1;
			guint   b = n - 1;

			for (; a < b; a++, b--)
			{
				gdouble x = points[a * 2];
				gdouble y = points[a * 2 + 1];
				guint8  s = sharp[a];

				points[a * 2] = points[b * 2];
				points[a * 2 + 1] = points[b * 2 + 1];
				sharp[a] = sharp[b];
				points[b * 2] = x;
				points[b * 2 + 1] = y;
				sharp[b] = s;
			}
		}
	}
	g_array_set_size (outline->u, start + n);
	measure_ring (points, n, profile->closed, &g_array_index (outline->u, gdouble, start));
	n += start;
	g_array_append_val (outline->ends, n);
	return TRUE;
}

static Outline *
draw_profile (LrgMeshProfile  *profile,
              GError         **error)
{
	g_autoptr(Outline) outline = outline_new (profile->closed);
	guint              i;

	if (!outline_add_ring (outline, profile, FALSE, FALSE, error))
		return NULL;
	for (i = 0; i < profile->holes->len; i++)
		if (!outline_add_ring (outline, (LrgMeshProfile *) g_ptr_array_index (profile->holes, i),
		                       FALSE, FALSE, error))
			return NULL;
	return (Outline *) g_steal_pointer (&outline);
}

/* ==========================================================================
 * Grids
 * ========================================================================== */

/* One column or row of vertices: at a sharp line there are two. */
typedef struct
{
	guint   source;
	guint   group;     /* entries that share normals */
	gdouble at;        /* texture coordinate */
} Entry;

/* Fills @out with the entries for @n lines and @pairs with two entries for
 * each gap between lines; returns the number of entries. */
static guint
make_entries (guint          n,
              gboolean       wrap,
              const guint8  *sharp,
              const gdouble *at,
              Entry         *out,
              guint         *pairs)
{
	guint count = 0;
	guint i;

	for (i = 0; i < n; i++)
	{
		gboolean inner = i > 0 && i + 1 < n;

		out[count].source = i;
		out[count].group = count;
		out[count].at = at[i];
		if (i > 0)
			pairs[(i - 1) * 2 + 1] = count;
		if (inner && sharp != NULL && sharp[i])
		{
			count++;
			out[count] = out[count - 1];
			out[count].group = count;
		}
		else if (wrap && i + 1 == n && sharp != NULL && sharp[i])
		{
			count++;
			out[count] = out[count - 1];
			out[count].group = count;
		}
		if (i + 1 < n || wrap)
			pairs[i * 2] = count;
		count++;
	}
	if (wrap)
	{
		/* the first line again, at the far end of the texture */
		out[count].source = 0;
		out[count].group = sharp != NULL && sharp[0] ? count : 0;
		out[count].at = 1.0;
		pairs[(n - 1) * 2 + 1] = count;
		count++;
	}
	return count;
}

typedef struct
{
	const gdouble *points;       /* rows * columns * 3 */
	guint          stride;       /* columns from one row to the next */
	guint          n_rows;
	guint          n_columns;
	gboolean       wrap_rows;
	gboolean       wrap_columns;
	const guint8  *sharp_rows;   /* nullable */
	const guint8  *sharp_columns;
	const gdouble *row_at;
	const gdouble *column_at;
	gboolean       u_is_row;     /* u runs along the rows' numbers */
	gboolean       flip;
	gboolean       by_area;      /* flat walls stay flat next to roundings */
} Grid;

static gboolean
same_place (const gdouble *a,
            const gdouble *b)
{
	return fabs (a[0] - b[0]) + fabs (a[1] - b[1]) + fabs (a[2] - b[2]) <= 1e-9;
}

/* Numbers the normals of a grid.  Rows and columns that are one point (a
 * pole) have one normal while point_rows / point_columns say so. */
static void
group_grid (const Entry  *rows,
            guint         n_rows,
            const Entry  *columns,
            guint         n_columns,
            const guint8 *point_rows,
            const guint8 *point_columns,
            guint32      *groups)
{
	guint r;
	guint c;

	for (r = 0; r < n_rows; r++)
		for (c = 0; c < n_columns; c++)
			groups[(gsize) r * n_columns + c] =
				(point_columns[columns[c].source] ? 0 : rows[r].group) * n_columns +
				(point_rows[rows[r].source] ? 0 : columns[c].group);
}

/* A pole is round when its normal suits the triangles around it.  The tip
 * of a cone is not: there every side keeps its own.  Clears the flags of
 * such poles; returns whether there were any. */
static gboolean
find_tips (const LrgMeshData *mesh,
           const Entry       *rows,
           const Entry       *columns,
           guint              n_columns,
           guint8            *point_rows,
           guint8            *point_columns)
{
	const gfloat  *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const gfloat  *normals = lrg_mesh_data_get_normals (mesh, NULL);
	gsize          n_indices;
	const guint32 *indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	gboolean       found = FALSE;
	gsize          i;

	for (i = 0; i < n_indices; i++)
	{
		guint32       v = indices[i];
		const gfloat *n = normals + (gsize) v * 3;
		guint8       *row = &point_rows[rows[v / n_columns].source];
		guint8       *column = &point_columns[columns[v % n_columns].source];
		gdouble       face[3];

		if (!*row && !*column)
			continue;
		_lrg_mv_triangle (positions + (gsize) indices[i / 3 * 3] * 3,
		                  positions + (gsize) indices[i / 3 * 3 + 1] * 3,
		                  positions + (gsize) indices[i / 3 * 3 + 2] * 3, face);
		if (!_lrg_mv_normalize (face) || face[0] * n[0] + face[1] * n[1] + face[2] * n[2] > 0.75)
			continue;
		*row = *column = FALSE;
		found = TRUE;
	}
	return found;
}

/* The grid as a mesh whose front is on the side of column direction x row
 * direction. */
static LrgMeshData *
skin_grid (const Grid *grid)
{
	LrgMeshData        *mesh = lrg_mesh_data_new ();
	g_autofree Entry   *rows = g_new (Entry, (gsize) grid->n_rows * 2 + 2);
	g_autofree Entry   *columns = g_new (Entry, (gsize) grid->n_columns * 2 + 2);
	g_autofree guint   *row_pairs = g_new0 (guint, ((gsize) grid->n_rows + 1) * 2);
	g_autofree guint   *column_pairs = g_new0 (guint, ((gsize) grid->n_columns + 1) * 2);
	g_autofree guint32 *groups = NULL;
	guint               n_rows = make_entries (grid->n_rows, grid->wrap_rows, grid->sharp_rows, grid->row_at,
	                                           rows, row_pairs);
	guint               n_columns = make_entries (grid->n_columns, grid->wrap_columns, grid->sharp_columns,
	                                              grid->column_at, columns, column_pairs);
	guint               row_gaps = grid->wrap_rows ? grid->n_rows : grid->n_rows - 1;
	guint               column_gaps = grid->wrap_columns ? grid->n_columns : grid->n_columns - 1;
	gfloat             *positions;
	gfloat             *uvs;
	guint               r;
	guint               c;
	gint                k;

	g_autofree guint8 *point_rows = g_new (guint8, grid->n_rows);       /* all one place */
	g_autofree guint8 *point_columns = g_new (guint8, grid->n_columns);

	memset (point_rows, TRUE, grid->n_rows);
	memset (point_columns, TRUE, grid->n_columns);
	for (r = 0; r < grid->n_rows; r++)
		for (c = 0; c < grid->n_columns; c++)
		{
			const gdouble *p = grid->points + ((gsize) r * grid->stride + c) * 3;

			if (!same_place (p, grid->points + (gsize) r * grid->stride * 3))
				point_rows[r] = FALSE;
			if (!same_place (p, grid->points + (gsize) c * 3))
				point_columns[c] = FALSE;
		}

	_lrg_mesh_data_resize_vertices (mesh, n_rows * n_columns);
	positions = lrg_mesh_data_edit_positions (mesh);
	uvs = lrg_mesh_data_edit_uvs (mesh);
	groups = g_new (guint32, (gsize) n_rows * n_columns);
	for (r = 0; r < n_rows; r++)
		for (c = 0; c < n_columns; c++)
		{
			gsize          v = (gsize) r * n_columns + c;
			const gdouble *p = grid->points + ((gsize) rows[r].source * grid->stride + columns[c].source) * 3;
			gdouble        along = grid->u_is_row ? rows[r].at : columns[c].at;
			gdouble        up = grid->u_is_row ? columns[c].at : 1.0 - rows[r].at;

			for (k = 0; k < 3; k++)
				positions[v * 3 + (gsize) k] = (gfloat) p[k] + 0.0f;   /* never -0 */
			if (grid->u_is_row)
			{
				/* half a turn of the image keeps it readable */
				along = 1.0 - along;
				up = grid->flip ? up : 1.0 - up;
			}
			else if (grid->flip)
				along = 1.0 - along;
			uvs[v * 2] = (gfloat) along;
			uvs[v * 2 + 1] = (gfloat) up;
		}
	for (r = 0; r < row_gaps; r++)
		for (c = 0; c < column_gaps; c++)
		{
			guint32        a = row_pairs[r * 2] * n_columns + column_pairs[c * 2];
			guint32        b = row_pairs[r * 2] * n_columns + column_pairs[c * 2 + 1];
			guint32        d = row_pairs[r * 2 + 1] * n_columns + column_pairs[c * 2];
			guint32        e = row_pairs[r * 2 + 1] * n_columns + column_pairs[c * 2 + 1];
			guint32        t[6];
			gint           i;
			gdouble        ae = 0.0;
			gdouble        bd = 0.0;

			for (k = 0; k < 3; k++)
			{
				gdouble x = (gdouble) positions[(gsize) a * 3 + (gsize) k] - positions[(gsize) e * 3 + (gsize) k];
				gdouble y = (gdouble) positions[(gsize) b * 3 + (gsize) k] - positions[(gsize) d * 3 + (gsize) k];

				ae += x * x;
				bd += y * y;
			}
			if (ae <= bd * 1.0001)
			{
				t[0] = a; t[1] = b; t[2] = e;
				t[3] = a; t[4] = e; t[5] = d;
			}
			else
			{
				t[0] = a; t[1] = b; t[2] = d;
				t[3] = b; t[4] = e; t[5] = d;
			}
			for (i = 0; i < 6; i += 3)
			{
				const gfloat *p = positions + (gsize) t[i] * 3;
				const gfloat *q = positions + (gsize) t[i + 1] * 3;
				const gfloat *s = positions + (gsize) t[i + 2] * 3;

				/* the point of a cone, the foot of a dome */
				if (memcmp (p, q, 3 * sizeof (gfloat)) == 0 || memcmp (q, s, 3 * sizeof (gfloat)) == 0 ||
				    memcmp (s, p, 3 * sizeof (gfloat)) == 0)
					continue;
				if (grid->flip)
					lrg_mesh_data_add_triangle (mesh, t[i], t[i + 2], t[i + 1]);
				else
					lrg_mesh_data_add_triangle (mesh, t[i], t[i + 1], t[i + 2]);
			}
		}
	group_grid (rows, n_rows, columns, n_columns, point_rows, point_columns, groups);
	_lrg_modelling_group_normals (mesh, groups, grid->by_area);
	if (find_tips (mesh, rows, columns, n_columns, point_rows, point_columns))
	{
		group_grid (rows, n_rows, columns, n_columns, point_rows, point_columns, groups);
		_lrg_modelling_group_normals (mesh, groups, grid->by_area);
	}
	lrg_mesh_data_set_smooth (mesh, TRUE);
	lrg_mesh_data_remove_unused_vertices (mesh);
	return mesh;
}

static gboolean
lines_cross (const gdouble *a,
             const gdouble *b,
             const gdouble *c,
             const gdouble *d)
{
	gdouble s1;
	gdouble s2;
	gdouble s3;
	gdouble s4;

	if (MAX (a[0], b[0]) < MIN (c[0], d[0]) || MAX (c[0], d[0]) < MIN (a[0], b[0]) ||
	    MAX (a[1], b[1]) < MIN (c[1], d[1]) || MAX (c[1], d[1]) < MIN (a[1], b[1]))
		return FALSE;
	s1 = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
	s2 = (b[0] - a[0]) * (d[1] - a[1]) - (b[1] - a[1]) * (d[0] - a[0]);
	s3 = (d[0] - c[0]) * (a[1] - c[1]) - (d[1] - c[1]) * (a[0] - c[0]);
	s4 = (d[0] - c[0]) * (b[1] - c[1]) - (d[1] - c[1]) * (b[0] - c[0]);
	return s1 * s2 <= 0.0 && s3 * s4 <= 0.0;
}

/* The point after each point of the rings. */
static guint *
ring_successors (const Outline *outline)
{
	guint *next = g_new (guint, MAX (outline->sharp->len, 1));
	guint  start = 0;
	guint  i;
	guint  j;

	for (i = 0; i < outline->ends->len; i++)
	{
		guint end = g_array_index (outline->ends, guint, i);

		for (j = start; j < end; j++)
			next[j] = j + 1 < end ? j + 1 : start;
		start = end;
	}
	return next;
}

/* A line of a ring, from the lower end, and where it runs in one strip. */
typedef struct
{
	const gdouble *from;      /* the ends as the ring has them */
	const gdouble *to;
	guint          index;
	guint          next;
	gdouble        low;       /* y */
	gdouble        high;
	gdouble        left;
	gdouble        right;
} OutlineLine;

static int
compare_low (const void *a,
             const void *b)
{
	const OutlineLine *x = (const OutlineLine *) a;
	const OutlineLine *y = (const OutlineLine *) b;

	return x->low < y->low ? -1 : x->low > y->low;
}

static int
compare_left (const void *a,
              const void *b)
{
	const OutlineLine *x = (const OutlineLine *) a;
	const OutlineLine *y = (const OutlineLine *) b;

	return x->left < y->left ? -1 : x->left > y->left;
}

/* Finds the part of the x axis @line covers between two heights. */
static void
clip_line (OutlineLine *line,
           gdouble      bottom,
           gdouble      top,
           gdouble      slack)
{
	const gdouble *a = line->from[1] <= line->to[1] ? line->from : line->to;
	const gdouble *b = a == line->from ? line->to : line->from;
	gdouble        height = b[1] - a[1];
	gdouble        x0 = a[0];
	gdouble        x1 = b[0];

	if (height > 0.0)
	{
		x0 = a[0] + (b[0] - a[0]) * CLAMP ((bottom - a[1]) / height, 0.0, 1.0);
		x1 = a[0] + (b[0] - a[0]) * CLAMP ((top - a[1]) / height, 0.0, 1.0);
	}
	line->left = MIN (x0, x1) - slack;
	line->right = MAX (x0, x1) + slack;
}

/* No line of the rings meets another but at their shared ends.  Works in
 * strips along x in which about sqrt (n) lines begin, and compares lines whose
 * parts in a strip are above each other. */
static gboolean
rings_are_simple (const Outline *outline,
                  const gdouble *points)
{
	g_autofree guint       *next = ring_successors (outline);
	guint                   n = outline->sharp->len;
	guint                   step = (guint) ceil (sqrt (n));
	g_autofree OutlineLine *lines = g_new (OutlineLine, MAX (n, 1));
	g_autofree OutlineLine *here = g_new (OutlineLine, MAX (n, 1));     /* those in the strip */
	guint                   n_here = 0;
	gdouble                 slack = 0.0;
	guint                   first;
	guint                   i;
	guint                   j;

	for (i = 0; i < n; i++)
	{
		OutlineLine *line = &lines[i];

		line->from = points + (gsize) i * 2;
		line->to = points + (gsize) next[i] * 2;
		line->index = i;
		line->next = next[i];
		line->low = MIN (line->from[1], line->to[1]);
		line->high = MAX (line->from[1], line->to[1]);
		/* more than rounding moves the ends of the parts */
		slack = MAX (slack, 1e-12 * fabs (line->from[0]));
	}
	qsort (lines, n, sizeof (OutlineLine), compare_low);
	for (first = 0; first < n; first += step)
	{
		guint   last = MIN (first + step, n);
		gdouble bottom = lines[first].low;
		gdouble top = last < n ? lines[last].low : G_MAXDOUBLE;
		guint   kept = 0;

		for (i = 0; i < n_here; i++)
			if (here[i].high >= bottom)
				here[kept++] = here[i];
		memcpy (here + kept, lines + first, (last - first) * sizeof (OutlineLine));
		n_here = kept + last - first;
		for (i = 0; i < n_here; i++)
			clip_line (&here[i], bottom, top, slack);
		qsort (here, n_here, sizeof (OutlineLine), compare_left);
		for (i = 0; i < n_here; i++)
			for (j = i + 1; j < n_here && here[j].left <= here[i].right; j++)
				if (here[i].next != here[j].index && here[j].next != here[i].index &&
				    lines_cross (here[i].from, here[i].to, here[j].from, here[j].to))
					return FALSE;
	}
	return TRUE;
}

/* Adds a flat end.  @flat are the 2D points of a row, @points where they
 * are; the front follows the 2D triangles, or their back with @back. */
static gboolean
add_cap (LrgMeshData   *mesh,
         const gchar   *name,
         const Outline *outline,
         const gdouble *flat,
         const gdouble *points,
         gboolean       back)
{
	g_autoptr(GArray)      triangles = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(LrgMeshData) cap = lrg_mesh_data_new ();
	gdouble                lo[2] = { G_MAXDOUBLE, G_MAXDOUBLE };
	gdouble                hi[2] = { -G_MAXDOUBLE, -G_MAXDOUBLE };
	gdouble                normal[3] = { 0.0, 0.0, 0.0 };
	gdouble                size;
	gboolean               clean;
	guint                  n = outline->sharp->len;
	guint                  i;
	gint                   k;

	if (!rings_are_simple (outline, flat))
		return FALSE;
	clean = _lrg_modelling_triangulate (flat, (const guint *) (gpointer) outline->ends->data,
	                                    outline->ends->len, triangles);
	if (triangles->len == 0)
		return clean;
	for (i = 0; i < n; i++)
	{
		for (k = 0; k < 2; k++)
		{
			lo[k] = MIN (lo[k], flat[i * 2 + (guint) k]);
			hi[k] = MAX (hi[k], flat[i * 2 + (guint) k]);
		}
		lrg_mesh_data_add_vertex (cap, (gfloat) points[i * 3], (gfloat) points[i * 3 + 1],
		                          (gfloat) points[i * 3 + 2]);
	}
	for (i = 0; i < triangles->len; i += 3)
	{
		guint32 a = g_array_index (triangles, guint32, i);
		guint32 b = g_array_index (triangles, guint32, i + (back ? 2 : 1));
		guint32 c = g_array_index (triangles, guint32, i + (back ? 1 : 2));
		gdouble e1[3];
		gdouble e2[3];
		gdouble area[3];

		lrg_mesh_data_add_triangle (cap, a, b, c);
		for (k = 0; k < 3; k++)
		{
			e1[k] = points[(gsize) b * 3 + (gsize) k] - points[(gsize) a * 3 + (gsize) k];
			e2[k] = points[(gsize) c * 3 + (gsize) k] - points[(gsize) a * 3 + (gsize) k];
		}
		_lrg_mv_cross (e1, e2, area);
		for (k = 0; k < 3; k++)
			normal[k] += area[k];
	}
	if (!_lrg_mv_normalize (normal))
		return clean;
	size = MAX (hi[0] - lo[0], hi[1] - lo[1]);
	for (i = 0; i < n; i++)
	{
		gfloat uv[2];
		gfloat unit[3];

		/* square pixels, upright and readable from the front */
		uv[0] = (gfloat) ((flat[i * 2] - lo[0]) / size);
		if (back)
			uv[0] = (gfloat) ((hi[0] - flat[i * 2]) / size);
		uv[1] = (gfloat) ((hi[1] - flat[i * 2 + 1]) / size);
		for (k = 0; k < 3; k++)
			unit[k] = (gfloat) normal[k];
		lrg_mesh_data_set_vertex (cap, LRG_MESH_ATTRIBUTE_UV, i, uv);
		lrg_mesh_data_set_vertex (cap, LRG_MESH_ATTRIBUTE_NORMAL, i, unit);
	}
	lrg_mesh_data_begin_submesh (mesh, name, 0);
	lrg_mesh_data_append (mesh, cap, NULL);
	return clean;
}

/* The walls of every ring of an outline, one row after another. */
static void
add_walls (LrgMeshData   *mesh,
           const Outline *outline,
           const gdouble *points,
           guint          n_rows,
           gboolean       wrap_rows,
           const guint8  *sharp_rows,
           const gdouble *row_at,
           gboolean       by_area)
{
	guint start = 0;
	guint i;

	lrg_mesh_data_begin_submesh (mesh, "side", 0);
	for (i = 0; i < outline->ends->len; i++)
	{
		g_autoptr(LrgMeshData) walls = NULL;
		Grid                   grid;
		guint                  end = g_array_index (outline->ends, guint, i);

		memset (&grid, 0, sizeof grid);
		grid.points = points + (gsize) start * 3;
		grid.stride = outline->sharp->len;
		grid.n_rows = n_rows;
		grid.n_columns = end - start;
		grid.wrap_rows = wrap_rows;
		grid.wrap_columns = outline->closed;
		grid.sharp_rows = sharp_rows;
		grid.sharp_columns = &g_array_index (outline->sharp, guint8, start);
		grid.row_at = row_at;
		grid.by_area = by_area;
		grid.column_at = &g_array_index (outline->u, gdouble, start);
		walls = skin_grid (&grid);
		lrg_mesh_data_append (mesh, walls, NULL);
		start = end;
	}
	lrg_mesh_data_set_smooth (mesh, TRUE);
}

static LrgMeshData *
check_result (LrgMeshData  *mesh,
              gboolean      clean,
              GError      **error)
{
	g_autoptr(LrgMeshData) owned = mesh;

	if (!clean)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "the profile crosses itself or a hole");
		return NULL;
	}
	if (lrg_mesh_data_get_n_triangles (owned) == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "the mesh has no area");
		return NULL;
	}
	return (LrgMeshData *) g_steal_pointer (&owned);
}

/* ==========================================================================
 * Lathe
 * ========================================================================== */

LrgMeshData *
lrg_mesh_data_new_lathe (LrgMeshProfile  *profile,
                         guint            segments,
                         gfloat           start,
                         gfloat           sweep,
                         gboolean         capped,
                         GError         **error)
{
	g_autoptr(Outline)     outline = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(LrgMeshData) side = NULL;
	g_autofree gdouble    *points = NULL;
	g_autofree gdouble    *row_at = NULL;
	Grid                   grid;
	gboolean               full;
	gboolean               clean = TRUE;
	gdouble                turn;
	gdouble                outward = 0.0;
	const gdouble         *flat;
	guint                  n_rows;
	guint                  n;
	guint                  r;
	guint                  c;

	g_return_val_if_fail (LRG_IS_MESH_PROFILE (profile), NULL);
	g_return_val_if_fail (isfinite (start) && isfinite (sweep), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (profile->holes->len > 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
		                     "a lathe does not support holes");
		return NULL;
	}
	if (sweep == 0.0f)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "the lathe does not turn");
		return NULL;
	}
	turn = CLAMP (sweep, -FULL_TURN, FULL_TURN);
	full = fabs (turn) > FULL_TURN - 1e-4;
	outline = outline_new (profile->closed);
	if (!outline_add_ring (outline, profile, TRUE, capped && !profile->closed, error))
		return NULL;
	n = outline->sharp->len;
	flat = (const gdouble *) (gpointer) outline->points->data;

	/* angles go up, whatever the sign of the sweep */
	if (turn < 0.0)
	{
		start += (gfloat) turn;
		turn = -turn;
	}
	/* a step of half a turn or more would go round the other way */
	segments = CLAMP (segments, full ? 3u : (guint) ceil (turn * 3.0 / FULL_TURN - 1e-6), MAX_LATHE_STEPS);
	segments = MAX (segments, 1);
	n_rows = full ? segments : segments + 1;
	if (!check_grid (n_rows, n, error))
		return NULL;
	points = g_new (gdouble, (gsize) n_rows * n * 3);
	row_at = g_new (gdouble, n_rows);
	for (r = 0; r < n_rows; r++)
	{
		gdouble angle = start + (full ? FULL_TURN : turn) * r / segments;
		gdouble x = cos (angle);
		gdouble z = sin (angle);

		row_at[r] = (gdouble) r / segments;
		for (c = 0; c < n; c++)
		{
			gdouble *p = points + ((gsize) r * n + c) * 3;

			p[0] = flat[c * 2] * x;
			p[1] = flat[c * 2 + 1];
			p[2] = flat[c * 2] * z;
		}
	}
	/* the area between an open profile and the axis tells its direction */
	for (c = 0; c + 1 < n && !profile->closed; c++)
		outward += (flat[c * 2] + flat[c * 2 + 2]) * (flat[c * 2 + 3] - flat[c * 2 + 1]);

	memset (&grid, 0, sizeof grid);
	grid.points = points;
	grid.stride = n;
	grid.n_rows = n_rows;
	grid.n_columns = n;
	grid.wrap_rows = full;
	grid.wrap_columns = profile->closed;
	grid.sharp_columns = (const guint8 *) (gpointer) outline->sharp->data;
	grid.row_at = row_at;
	grid.column_at = (const gdouble *) (gpointer) outline->u->data;
	grid.u_is_row = TRUE;
	grid.flip = outward < 0.0;
	side = skin_grid (&grid);
	mesh = lrg_mesh_data_new ();
	lrg_mesh_data_begin_submesh (mesh, "side", 0);
	lrg_mesh_data_append (mesh, side, NULL);
	lrg_mesh_data_set_smooth (mesh, TRUE);
	if (capped && !full)
	{
		clean = add_cap (mesh, "start", outline, flat, points, TRUE);
		clean = add_cap (mesh, "end", outline, flat, points + (gsize) (n_rows - 1) * n * 3, FALSE) && clean;
	}
	return check_result ((LrgMeshData *) g_steal_pointer (&mesh), clean, error);
}

/* ==========================================================================
 * Extrude
 * ========================================================================== */

/* Moves every line of a closed ring @by to its left (into the solid). */
static void
inset_ring (const gdouble *points,
            guint          n,
            gdouble        by,
            gdouble       *out)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		const gdouble *a = points + ((i + n - 1) % n) * 2;
		const gdouble *b = points + i * 2;
		const gdouble *c = points + ((i + 1) % n) * 2;
		gdouble        l1 = hypot (b[0] - a[0], b[1] - a[1]);
		gdouble        l2 = hypot (c[0] - b[0], c[1] - b[1]);
		gdouble        n1[2];
		gdouble        n2[2];
		gdouble        k;

		n1[0] = -(b[1] - a[1]) / l1;
		n1[1] = (b[0] - a[0]) / l1;
		n2[0] = -(c[1] - b[1]) / l2;
		n2[1] = (c[0] - b[0]) / l2;
		/* a needle would fly away: at most four times the distance */
		k = by / MAX (1.0 + n1[0] * n2[0] + n1[1] * n2[1], 0.125);
		out[i * 2] = b[0] + (n1[0] + n2[0]) * k;
		out[i * 2 + 1] = b[1] + (n1[1] + n2[1]) * k;
	}
}

/* The rings of a closed outline moved inward by @by.  With 0 they are only
 * copied, which also works for an open one. */
static void
inset_rings (const Outline *outline,
             gdouble        by,
             gdouble       *out)
{
	const gdouble *points = (const gdouble *) (gpointer) outline->points->data;
	guint          start = 0;
	guint          i;

	if (by == 0.0)
	{
		memcpy (out, points, outline->points->len * sizeof (gdouble));
		return;
	}
	for (i = 0; i < outline->ends->len; i++)
	{
		guint end = g_array_index (outline->ends, guint, i);

		inset_ring (points + (gsize) start * 2, end - start, by, out + (gsize) start * 2);
		start = end;
	}
}

/* inset_rings(); FALSE when a line turned round or two lines meet. */
static gboolean
inset_outline (const Outline *outline,
               gdouble        by,
               gdouble       *out)
{
	const gdouble    *points = (const gdouble *) (gpointer) outline->points->data;
	g_autofree guint *next = NULL;
	guint             i;

	inset_rings (outline, by, out);
	if (by == 0.0)
		return TRUE;
	next = ring_successors (outline);
	for (i = 0; i < outline->sharp->len; i++)
	{
		const gdouble *a = points + (gsize) i * 2;
		const gdouble *b = points + (gsize) next[i] * 2;
		const gdouble *c = out + (gsize) i * 2;
		const gdouble *d = out + (gsize) next[i] * 2;

		if ((b[0] - a[0]) * (d[0] - c[0]) + (b[1] - a[1]) * (d[1] - c[1]) <= 0.0)
			return FALSE;
	}
	return rings_are_simple (outline, out);
}

LrgMeshData *
lrg_mesh_data_new_extrude (LrgMeshProfile  *profile,
                           gfloat           depth,
                           gfloat           bevel,
                           guint            bevel_segments,
                           GError         **error)
{
	g_autoptr(Outline)     outline = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autofree gdouble    *flat = NULL;      /* rows of 2D points */
	g_autofree gdouble    *points = NULL;
	g_autofree gdouble    *row_at = NULL;
	g_autofree guint8     *sharp_rows = NULL;
	gdouble                size;
	gdouble                length = 0.0;
	gdouble                last_z = 0.0;
	gdouble                last_inset = 0.0;
	gboolean               clean = TRUE;
	gboolean               one_wall;
	guint                  half;             /* rows at one end */
	guint                  n_rows;
	guint                  n;
	guint                  r;
	guint                  c;
	gint                   step;

	g_return_val_if_fail (LRG_IS_MESH_PROFILE (profile), NULL);
	g_return_val_if_fail (isfinite (depth) && depth > 0.0f, NULL);
	g_return_val_if_fail (isfinite (bevel), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	outline = draw_profile (profile, error);
	if (outline == NULL)
		return NULL;
	n = outline->sharp->len;
	size = profile->closed ? CLAMP (bevel, 0.0, 0.5 * depth) : 0.0;
	bevel_segments = CLAMP (bevel_segments, 1, MAX_SEGMENTS);
	if (!check_grid (2 * ((guint64) bevel_segments + 1), n, error))
		return NULL;
	/* a bevel can pull lines that touch apart, so look before it does */
	if (size > 0.0 && !rings_are_simple (outline, (const gdouble *) (gpointer) outline->points->data))
		return check_result (lrg_mesh_data_new (), FALSE, error);
	flat = g_new (gdouble, (gsize) n * 2 * (2 * ((gsize) bevel_segments + 1)));
	if (size > 0.0 && !inset_outline (outline, size, flat))
	{
		/* the widest bevel that fits, with a little of the face left */
		gdouble fits = 0.0;
		gdouble fails = size;

		for (step = 0; step < 24; step++)
		{
			gdouble middle = 0.5 * (fits + fails);

			if (inset_outline (outline, middle, flat))
				fits = middle;
			else
				fails = middle;
		}
		size = fits * 0.99;
		if (size < 1e-6)
			size = 0.0;
	}
	half = size > 0.0 ? bevel_segments + 1 : 1;
	/* two bevels that meet share their middle row */
	one_wall = size > 0.0 && depth - 2.0 * size < 1e-6 * depth;
	n_rows = 2 * half - (one_wall ? 1 : 0);
	points = g_new (gdouble, (gsize) n_rows * n * 3);
	row_at = g_new (gdouble, n_rows);
	sharp_rows = g_new0 (guint8, n_rows);
	for (r = 0; r < n_rows; r++)
	{
		gboolean end = r >= half;
		guint    k = end ? n_rows - 1 - r : r;     /* rows from the end */
		gdouble  angle = half > 1 ? 0.5 * G_PI * k / (half - 1) : 0.5 * G_PI;
		gdouble  inset = k + 1 == half ? 0.0 : size * (1.0 - sin (angle));
		gdouble  z = -0.5 * depth + size * (k + 1 == half ? 1.0 : 1.0 - cos (angle));
		gdouble *row = flat + (gsize) r * n * 2;

		if (end)
			z = -z;
		inset_rings (outline, inset, row);
		for (c = 0; c < n; c++)
		{
			gdouble *p = points + ((gsize) r * n + c) * 3;

			p[0] = row[c * 2];
			p[1] = row[c * 2 + 1];
			p[2] = z;
		}
		if (r > 0)
			length += hypot (z - last_z, inset - last_inset);
		row_at[r] = length;
		last_z = z;
		last_inset = inset;
		/* a flat bevel has edges, a round one runs into the wall */
		sharp_rows[r] = bevel_segments == 1;
	}
	for (r = 0; r < n_rows; r++)
		row_at[r] /= length;
	mesh = lrg_mesh_data_new ();
	add_walls (mesh, outline, points, n_rows, FALSE, sharp_rows, row_at, TRUE);
	if (profile->closed)
	{
		gsize last = (gsize) (n_rows - 1) * n;

		clean = add_cap (mesh, "start", outline, flat, points, TRUE);
		clean = add_cap (mesh, "end", outline, flat + last * 2, points + last * 3, FALSE) && clean;
	}
	return check_result ((LrgMeshData *) g_steal_pointer (&mesh), clean, error);
}

/* ==========================================================================
 * Sweep
 * ========================================================================== */

/* Turns @v as the shortest turn from @from to @to does (unit vectors). */
static void
turn_with (const gdouble *from,
           const gdouble *to,
           gdouble       *v)
{
	gdouble axis[3];
	gdouble side[3];
	gdouble cosine = _lrg_mv_dot (from, to);
	gdouble along;
	gint    k;

	_lrg_mv_cross (from, to, axis);
	if (cosine < -0.999999)
	{
		/* straight back: v mirrored in the plane across the path */
		along = _lrg_mv_dot (v, from);
		for (k = 0; k < 3; k++)
			v[k] -= 2.0 * along * from[k];
		return;
	}
	_lrg_mv_cross (axis, v, side);
	along = _lrg_mv_dot (axis, v) / (1.0 + cosine);
	for (k = 0; k < 3; k++)
		v[k] = v[k] * cosine + side[k] + axis[k] * along;
}

LrgMeshData *
lrg_mesh_data_new_sweep (LrgMeshProfile  *profile,
                         LrgMeshPath     *path,
                         gboolean         capped,
                         GError         **error)
{
	g_autoptr(Outline)     outline = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GArray)      drawn = g_array_new (FALSE, FALSE, sizeof (gdouble));
	g_autoptr(GArray)      sharp_rows = g_array_new (FALSE, FALSE, sizeof (guint8));
	g_autofree gdouble    *values = NULL;
	g_autofree guint8     *smooth = NULL;
	g_autofree gdouble    *points = NULL;
	g_autofree gdouble    *row_at = NULL;
	g_autofree gdouble    *directions = NULL;   /* of the piece after each row */
	const gdouble         *flat;
	Chain                  chain;
	gdouble                up[3];
	gdouble                first_up[3];
	gdouble                length = 0.0;
	gdouble                closing = 0.0;
	gboolean               clean = TRUE;
	guint                  n_pieces;
	guint                  n_rows;
	guint                  n;
	guint                  r;
	guint                  c;
	gint                   k;

	g_return_val_if_fail (LRG_IS_MESH_PROFILE (profile), NULL);
	g_return_val_if_fail (LRG_IS_MESH_PATH (path), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	outline = draw_profile (profile, error);
	if (outline == NULL)
		return NULL;
	n = outline->sharp->len;
	flat = (const gdouble *) (gpointer) outline->points->data;

	values = (gdouble *) g_memdup2 (path->values->data, path->values->len * sizeof (gdouble));
	smooth = (guint8 *) g_memdup2 (path->smooth->data, path->smooth->len);
	chain.dim = PATH_VALUES;
	chain.n_place = 3;
	chain.n = path->smooth->len;
	chain.closed = path->closed;
	chain.segments = path->segments;
	chain.round_ends = FALSE;
	chain.values = values;
	chain.smooth = smooth;
	chain_clean (&chain);
	if (chain.n < (path->closed ? 3u : 2u))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		             "a path needs %d different points", path->closed ? 3 : 2);
		return NULL;
	}
	if (!check_grid ((guint64) chain.n * chain.segments + 1, n, error))
		return NULL;
	chain_draw (&chain, drawn, sharp_rows);
	n_rows = sharp_rows->len;
	n_pieces = path->closed ? n_rows : n_rows - 1;

	row_at = g_new (gdouble, n_rows);
	directions = g_new (gdouble, (gsize) n_rows * 3);
	for (r = 0; r < n_rows; r++)
	{
		const gdouble *a = &g_array_index (drawn, gdouble, (gsize) r * PATH_VALUES);
		const gdouble *b = &g_array_index (drawn, gdouble, (gsize) ((r + 1) % n_rows) * PATH_VALUES);
		gdouble       *d = directions + (gsize) r * 3;

		row_at[r] = length;
		if (r == n_pieces)
		{
			memcpy (d, d - 3, 3 * sizeof (gdouble));
			break;
		}
		for (k = 0; k < 3; k++)
			d[k] = b[k] - a[k];
		length += sqrt (_lrg_mv_dot (d, d));
		if (!_lrg_mv_normalize (d))
		{
			d[0] = d[1] = 0.0;
			d[2] = 1.0;
		}
	}
	for (r = 0; r < n_rows; r++)
		row_at[r] /= length;

	/* the profile's Y at the first piece */
	up[0] = 0.0;
	up[1] = fabs (directions[1]) > 0.99 ? 0.0 : 1.0;
	up[2] = fabs (directions[1]) > 0.99 ? -1.0 : 0.0;
	{
		gdouble along = _lrg_mv_dot (up, directions);

		for (k = 0; k < 3; k++)
			up[k] -= along * directions[k];
		_lrg_mv_normalize (up);
	}
	memcpy (first_up, up, sizeof up);
	if (path->closed)
	{
		/* a loop in space comes back turned: spread that over its length */
		gdouble end[3];
		gdouble side[3];

		memcpy (end, up, sizeof end);
		for (r = 0; r < n_rows; r++)
			turn_with (directions + (gsize) r * 3, directions + (gsize) ((r + 1) % n_rows) * 3, end);
		_lrg_mv_cross (first_up, directions, side);
		/* the roll is counted from the profile's X (side) to its Y (up) */
		closing = atan2 (_lrg_mv_dot (end, side), _lrg_mv_dot (end, first_up));
	}

	points = g_new (gdouble, (gsize) n_rows * n * 3);
	for (r = 0; r < n_rows; r++)
	{
		const gdouble *at = &g_array_index (drawn, gdouble, (gsize) r * PATH_VALUES);
		const gdouble *d = directions + (gsize) r * 3;
		const gdouble *before = r > 0 ? d - 3 : path->closed ? directions + (gsize) (n_rows - 1) * 3 : d;
		gdouble        across[3];
		gdouble        side[3];
		gdouble        slope;
		gdouble        roll = at[4] + closing * row_at[r];
		gdouble        co = cos (roll) * at[3];
		gdouble        si = sin (roll) * at[3];

		if (r > 0)
			turn_with (before, d, up);
		{
			/* rounding must not add up along the path */
			gdouble along = _lrg_mv_dot (up, d);

			for (k = 0; k < 3; k++)
				up[k] -= along * d[k];
			_lrg_mv_normalize (up);
		}
		_lrg_mv_cross (up, d, side);
		/* the section lies in the plane halfway between two pieces */
		for (k = 0; k < 3; k++)
			across[k] = before[k] + d[k];
		if (!_lrg_mv_normalize (across))
			memcpy (across, d, sizeof across);
		slope = MAX (_lrg_mv_dot (across, d), 0.25);
		for (c = 0; c < n; c++)
		{
			gdouble  x = flat[c * 2] * co - flat[c * 2 + 1] * si;
			gdouble  y = flat[c * 2] * si + flat[c * 2 + 1] * co;
			gdouble *p = points + ((gsize) r * n + c) * 3;
			gdouble  v[3];
			gdouble  shift;

			for (k = 0; k < 3; k++)
				v[k] = side[k] * x + up[k] * y;
			shift = -_lrg_mv_dot (v, across) / slope;
			for (k = 0; k < 3; k++)
				p[k] = at[k] + v[k] + d[k] * shift;
		}
	}

	mesh = lrg_mesh_data_new ();
	add_walls (mesh, outline, points, n_rows, path->closed, (const guint8 *) (gpointer) sharp_rows->data, row_at,
	           FALSE);
	if (capped && profile->closed && !path->closed)
	{
		gsize last = (gsize) (n_rows - 1);

		/* a tip needs no cap */
		if (g_array_index (drawn, gdouble, 3) > 0.0)
			clean = add_cap (mesh, "start", outline, flat, points, TRUE);
		if (g_array_index (drawn, gdouble, last * PATH_VALUES + 3) > 0.0)
			clean = add_cap (mesh, "end", outline, flat, points + last * n * 3, FALSE) && clean;
	}
	return check_result ((LrgMeshData *) g_steal_pointer (&mesh), clean, error);
}

/* ==========================================================================
 * Loft
 * ========================================================================== */

static gint
compare_doubles (gconstpointer a,
                 gconstpointer b)
{
	gdouble x = *(const gdouble *) a;
	gdouble y = *(const gdouble *) b;

	return x < y ? -1 : x > y;
}

/* Redraws a ring with points at the fractions @u. */
static void
resample_ring (const Outline *outline,
               const GArray  *u,
               gdouble       *out,
               guint8        *sharp)
{
	const gdouble *points = (const gdouble *) (gpointer) outline->points->data;
	guint          n = outline->sharp->len;
	guint          at = 0;
	guint          i;

	for (i = 0; i < u->len; i++)
	{
		gdouble        want = g_array_index (u, gdouble, i);
		const gdouble *a;
		const gdouble *b;
		gdouble        from;
		gdouble        to;
		gdouble        t;

		while (at + 1 < n && g_array_index (outline->u, gdouble, at + 1) <= want + 1e-6)
			at++;
		from = g_array_index (outline->u, gdouble, at);
		to = at + 1 < n ? g_array_index (outline->u, gdouble, at + 1) : 1.0;
		t = to > from ? CLAMP ((want - from) / (to - from), 0.0, 1.0) : 0.0;
		/* the points of the outline itself stay where they are */
		if (fabs (want - from) <= 1e-6)
		{
			t = 0.0;
			sharp[i] = sharp[i] || g_array_index (outline->sharp, guint8, at);
		}
		a = points + (gsize) at * 2;
		b = points + (gsize) (at + 1 < n ? at + 1 : outline->closed ? 0 : at) * 2;
		out[i * 2] = a[0] + (b[0] - a[0]) * t;
		out[i * 2 + 1] = a[1] + (b[1] - a[1]) * t;
	}
}

LrgMeshData *
lrg_mesh_data_new_loft (LrgMeshProfile *const  *profiles,
                        guint                   n_profiles,
                        const gfloat           *matrices,
                        gsize                   n_floats,
                        guint                   segments,
                        gboolean                capped,
                        GError                **error)
{
	g_autoptr(GPtrArray)   outlines = g_ptr_array_new_with_free_func ((GDestroyNotify) outline_free);
	g_autoptr(GArray)      all = g_array_new (FALSE, FALSE, sizeof (gdouble));
	g_autoptr(Outline)     shared = NULL;
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GArray)      drawn = g_array_new (FALSE, FALSE, sizeof (gdouble));
	g_autoptr(GArray)      drawn_sharp = g_array_new (FALSE, FALSE, sizeof (guint8));
	g_autofree gdouble    *flat = NULL;
	g_autofree gdouble    *values = NULL;     /* centre, then the points */
	g_autofree guint8     *smooth = NULL;
	g_autofree gdouble    *points = NULL;
	g_autofree gdouble    *row_at = NULL;
	Chain                  chain;
	gdouble                forward = 0.0;
	gdouble                length = 0.0;
	gboolean               clean = TRUE;
	gsize                  stride;
	gsize                  at;
	guint                  n_rows;
	guint                  n;
	guint                  i;
	guint                  c;
	gint                   k;

	g_return_val_if_fail (profiles != NULL, NULL);
	g_return_val_if_fail (n_profiles >= 2, NULL);
	g_return_val_if_fail (matrices != NULL && n_floats == (gsize) n_profiles * 16, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	for (at = 0; at < n_floats; at++)
		if (!isfinite (matrices[at]))
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "the matrix of section %" G_GSIZE_FORMAT " is not finite", at / 16);
			return NULL;
		}
	for (i = 0; i < n_profiles; i++)
	{
		Outline *outline;

		g_return_val_if_fail (LRG_IS_MESH_PROFILE (profiles[i]), NULL);

		if (profiles[i]->holes->len > 0 || profiles[i]->closed != profiles[0]->closed)
		{
			g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID,
			             "section %u has holes or is not %s like the first", i,
			             profiles[0]->closed ? "closed" : "open");
			return NULL;
		}
		outline = draw_profile (profiles[i], error);
		if (outline == NULL)
			return NULL;
		g_ptr_array_add (outlines, outline);
		g_array_append_vals (all, outline->u->data, outline->u->len);
	}

	/* every fraction that a point of some section is at */
	shared = outline_new (profiles[0]->closed);
	g_array_sort (all, compare_doubles);
	for (i = 0; i < all->len; i++)
	{
		gdouble u = g_array_index (all, gdouble, i);

		if (shared->u->len > 0 && u - g_array_index (shared->u, gdouble, shared->u->len - 1) <= 1e-6)
			continue;
		if (shared->closed && u > 1.0 - 1e-6)
			continue;
		g_array_append_val (shared->u, u);
	}
	n = shared->u->len;
	g_array_append_val (shared->ends, n);
	g_array_set_size (shared->sharp, n);
	memset (shared->sharp->data, 0, n);

	segments = CLAMP (segments, 1, MAX_SEGMENTS);
	if (!check_grid ((guint64) n_profiles * segments + 1, n, error))
		return NULL;
	flat = g_new (gdouble, (gsize) n_profiles * n * 2);
	stride = ((gsize) n + 1) * 3;
	values = g_new0 (gdouble, n_profiles * stride);
	smooth = g_new (guint8, n_profiles);
	for (i = 0; i < n_profiles; i++)
	{
		const gfloat *m = matrices + (gsize) i * 16;
		gdouble      *row = values + i * stride;
		gdouble      *plane = flat + (gsize) i * n * 2;

		resample_ring ((const Outline *) g_ptr_array_index (outlines, i), shared->u, plane,
		               (guint8 *) (gpointer) shared->sharp->data);
		smooth[i] = segments > 1;
		for (c = 0; c < n; c++)
			for (k = 0; k < 3; k++)
			{
				gdouble v = m[k] * plane[c * 2] + m[4 + k] * plane[c * 2 + 1] + m[12 + k];

				row[(c + 1) * 3 + (guint) k] = v;
				row[k] += v / n;
			}
		if (i > 0)
		{
			gdouble step = 0.0;

			/* do the sections follow each other along their Z? */
			for (k = 0; k < 3; k++)
			{
				gdouble z = (gdouble) m[(k + 1) % 3] * m[4 + (k + 2) % 3] -
				            (gdouble) m[(k + 2) % 3] * m[4 + (k + 1) % 3];

				step += (row[k] - row[(gssize) k - (gssize) stride]) * z;
			}
			forward += step;
		}
	}

	/* the chain follows the middles of the sections; the points come along */
	chain.dim = (guint) stride;
	chain.n_place = (guint) stride;
	chain.n = n_profiles;
	chain.closed = FALSE;
	chain.segments = segments;
	chain.round_ends = FALSE;
	chain.values = values;
	chain.smooth = smooth;
	chain_clean (&chain);
	if (chain.n < 2)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
		                     "all sections are at the same place");
		return NULL;
	}
	chain_draw (&chain, drawn, drawn_sharp);
	n_rows = drawn_sharp->len;
	points = g_new (gdouble, (gsize) n_rows * n * 3);
	row_at = g_new (gdouble, n_rows);
	for (i = 0; i < n_rows; i++)
	{
		const gdouble *row = &g_array_index (drawn, gdouble, i * stride);

		memcpy (points + (gsize) i * n * 3, row + 3, (gsize) n * 3 * sizeof (gdouble));
		if (i > 0)
			length += sqrt ((row[0] - row[-(gssize) stride]) * (row[0] - row[-(gssize) stride]) +
			                (row[1] - row[1 - (gssize) stride]) * (row[1] - row[1 - (gssize) stride]) +
			                (row[2] - row[2 - (gssize) stride]) * (row[2] - row[2 - (gssize) stride]));
		row_at[i] = length;
	}
	for (i = 0; i < n_rows; i++)
		row_at[i] = length > 0.0 ? row_at[i] / length : (gdouble) i / (n_rows - 1);

	mesh = lrg_mesh_data_new ();
	add_walls (mesh, shared, points, n_rows, FALSE,
	           segments > 1 ? NULL : (const guint8 *) (gpointer) drawn_sharp->data, row_at, FALSE);
	if (capped && shared->closed)
	{
		clean = add_cap (mesh, "start", shared, flat, points, TRUE);
		clean = add_cap (mesh, "end", shared, flat + (gsize) (n_profiles - 1) * n * 2,
		                 points + (gsize) (n_rows - 1) * n * 3, FALSE) && clean;
	}
	if (forward < 0.0)
		lrg_mesh_data_flip (mesh);
	return check_result ((LrgMeshData *) g_steal_pointer (&mesh), clean, error);
}
