/* lrg-sculpt-brush.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What one dab of each brush does.
 *
 * All symmetric sides look at the same shape and add their movements up;
 * where they overlap the sum is made no stronger than one of them, so a
 * symmetric mesh stays symmetric.  Threads only ever write to their own
 * points, and everything that is summed is summed in the order of the
 * points, so the number of threads changes nothing.
 */

#include "config.h"

#include <string.h>

#include "lrg-mesh-sculpt-private.h"

/* how far a dab of full strength moves the centre, in radii */
#define DAB_HEIGHT (0.1)
#define PINCH      (0.25)

/* half the side of the square tip of clay strips, in radii */
#define STRIP_SIZE (0.7)

/* elastic grab reaches this many radii */
#define ELASTIC_REACH (3.0)

/* twist without a direction, at full strength, in radians */
#define TWIST_STEP (0.5)

#define MAX_TAILS (4096)

/* What the sides of a dab do to a point. */
typedef struct
{
	guint32 point;
	gdouble move[3];
	gdouble paint;
	gdouble weight;       /* sum over the sides */
	gdouble most;         /* largest of them */
	gdouble from[3];      /* what a holding brush moves it from */
} Change;

/* One side of a dab. */
typedef struct
{
	LrgSculptCore           *core;
	const LrgSculptSettings *settings;
	const gfloat            *mask;
	const ScNear            *near;
	guint                    n;
	gdouble                  radius;
	gdouble                  strength;
	gdouble                  center[3];
	gdouble                  direction[3];
	gdouble                  normal[3];     /* of the surface under it */
	gdouble                  middle[3];     /* the average plane goes through it */
	gdouble                  x[3];          /* the picture and the square tip */
	gdouble                  y[3];
	gboolean                 one_set;
	guint32                  set;
	/* for each point */
	gdouble                 *fade;          /* 0 leaves it out */
	gdouble                 *move;          /* 3 */
	gdouble                 *flow;          /* 3, surface smooth */
} Side;

gboolean
_lrg_sculpt_brush_is_holding (gint brush)
{
	return brush == LRG_SCULPT_BRUSH_GRAB || brush == LRG_SCULPT_BRUSH_ELASTIC_GRAB ||
	       brush == LRG_SCULPT_BRUSH_THUMB || brush == LRG_SCULPT_BRUSH_TWIST;
}

static gboolean
changes_detail (gint brush)
{
	return !_lrg_sculpt_brush_is_holding (brush) && brush != LRG_SCULPT_BRUSH_LAYER &&
	       brush != LRG_SCULPT_BRUSH_MASK && brush != LRG_SCULPT_BRUSH_FACE_SET && brush != LRG_SCULPT_BRUSH_PAINT;
}

/* ==========================================================================
 * Sides
 * ========================================================================== */

guint
_lrg_sculpt_settings_get_n_sides (const LrgSculptSettings *settings)
{
	guint n = settings->radial_count;
	guint k;

	for (k = 0; k < 3; k++)
		if (settings->symmetry & (1u << k))
			n *= 2;
	return n;
}

void
_lrg_sculpt_settings_get_side (const LrgSculptSettings *settings,
                               guint                    side,
                               gdouble                 *matrix)
{
	guint   turn = side % settings->radial_count;
	guint   mirror = side / settings->radial_count;
	gdouble sign[3];
	guint   k;
	guint   i;

	for (k = 0; k < 3; k++)
	{
		sign[k] = 1.0;
		if (settings->symmetry & (1u << k))
		{
			if (mirror & 1)
				sign[k] = -1.0;
			mirror >>= 1;
		}
	}
	memset (matrix, 0, 9 * sizeof (gdouble));
	for (k = 0; k < 3; k++)
		matrix[k * 4] = sign[k];
	if (turn > 0)
	{
		gdouble angle = 2.0 * G_PI * turn / settings->radial_count;
		gdouble c = cos (angle);
		gdouble s = sin (angle);
		guint   a = (settings->radial_axis + 1) % 3;
		guint   b = (settings->radial_axis + 2) % 3;

		/* mirrored, then turned */
		for (i = 0; i < 3; i++)
		{
			gdouble p = matrix[a * 3 + i];
			gdouble q = matrix[b * 3 + i];

			matrix[a * 3 + i] = c * p - s * q;
			matrix[b * 3 + i] = s * p + c * q;
		}
	}
}

static void
transform (const gdouble *matrix,
           const gfloat  *in,
           gdouble       *out)
{
	gint k;

	for (k = 0; k < 3; k++)
		out[k] = matrix[k * 3] * in[0] + matrix[k * 3 + 1] * in[1] + matrix[k * 3 + 2] * in[2];
}

/* ==========================================================================
 * Weights
 * ========================================================================== */

/* 1 at the centre, 0 at the edge. */
static gdouble
fade (gint    falloff,
      gdouble t)
{
	gdouble s = 1.0 - t;

	switch (falloff)
	{
	case LRG_SCULPT_FALLOFF_SPHERE:
		return sqrt (MAX (1.0 - t * t, 0.0));
	case LRG_SCULPT_FALLOFF_LINEAR:
		return s;
	case LRG_SCULPT_FALLOFF_SHARP:
		return s * s;
	case LRG_SCULPT_FALLOFF_CONSTANT:
		return 1.0;
	case LRG_SCULPT_FALLOFF_SMOOTH:
	default:
		return s * s * (3.0 - 2.0 * s);
	}
}

/* The picture at a place on the brush, -1 .. 1 each way. */
static gdouble
sample_alpha (const LrgSculptSettings *settings,
              gdouble                  x,
              gdouble                  y)
{
	guint   w = settings->alpha_width;
	guint   h = settings->alpha_height;
	gdouble u;
	gdouble v;
	guint   x0;
	guint   y0;
	guint   x1;
	guint   y1;
	gdouble fx;
	gdouble fy;

	u = (x / settings->alpha_scale * 0.5 + 0.5);
	v = (0.5 - y / settings->alpha_scale * 0.5);
	u = (u - floor (u)) * w - 0.5;
	v = (v - floor (v)) * h - 0.5;
	u = u < 0.0 ? u + w : u;
	v = v < 0.0 ? v + h : v;
	x0 = MIN ((guint) u, w - 1);
	y0 = MIN ((guint) v, h - 1);
	x1 = (x0 + 1) % w;
	y1 = (y0 + 1) % h;
	fx = u - x0;
	fy = v - y0;
	return ((settings->alpha_values[(gsize) y0 * w + x0] * (1.0 - fx) +
	         settings->alpha_values[(gsize) y0 * w + x1] * fx) * (1.0 - fy) +
	        (settings->alpha_values[(gsize) y1 * w + x0] * (1.0 - fx) +
	         settings->alpha_values[(gsize) y1 * w + x1] * fx) * fy) / 255.0;
}

/* Two directions on the surface: @x along @toward, or @y with @upright. */
static void
make_frame (Side          *side,
            const gdouble *toward,
            gboolean       upright,
            const gdouble *matrix)
{
	gdouble along;
	gdouble det;
	gint    k;

	along = _lrg_mv_dot (toward, side->normal);
	for (k = 0; k < 3; k++)
		side->x[k] = toward[k] - side->normal[k] * along;
	if (_lrg_mv_dot (side->x, side->x) < 1e-6 || !_lrg_mv_normalize (side->x))
	{
		/* any direction, but the mirrored one on the mirrored side */
		static const gfloat ways[2][3] = { { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f } };
		gdouble             other[3];
		gint                i;

		for (i = 0; i < 2; i++)
		{
			transform (matrix, ways[i], other);
			along = _lrg_mv_dot (other, side->normal);
			for (k = 0; k < 3; k++)
				side->x[k] = other[k] - side->normal[k] * along;
			if (_lrg_mv_dot (side->x, side->x) > 0.01 && _lrg_mv_normalize (side->x))
				break;
		}
	}
	_lrg_mv_cross (side->normal, side->x, side->y);
	det = matrix[0] * (matrix[4] * matrix[8] - matrix[5] * matrix[7]) -
	      matrix[1] * (matrix[3] * matrix[8] - matrix[5] * matrix[6]) +
	      matrix[2] * (matrix[3] * matrix[7] - matrix[4] * matrix[6]);
	if (det < 0.0)
		for (k = 0; k < 3; k++)
			side->y[k] = -side->y[k];
	for (k = 0; k < 3 && upright; k++)
	{
		gdouble up = side->x[k];

		side->x[k] = -side->y[k];
		side->y[k] = up;
	}
}

static gboolean
is_in_set (const LrgSculptCore *core,
           guint32              point,
           guint32              set)
{
	guint32 c;

	for (c = core->first[point]; c != SC_NONE; c = core->next_corner[c])
		if ((core->sets != NULL ? core->sets[c / 3] : 0) != set)
			return FALSE;
	return TRUE;
}

/* Turns the fade by distance into the fade that counts. */
static void
weigh (gsize    first,
       gsize    last,
       gpointer user_data)
{
	Side                    *side = (Side *) user_data;
	const LrgSculptSettings *settings = side->settings;
	gdouble                  angle = settings->alpha_angle * G_PI / 180.0;
	gdouble                  c = cos (angle);
	gdouble                  s = sin (angle);
	gsize                    i;
	gint                     k;

	for (i = first; i < last; i++)
	{
		guint32       point = side->near[i].point;
		const gfloat *own = side->core->normals + (gsize) point * 3;
		gdouble       facing = own[0] * side->normal[0] + own[1] * side->normal[1] + own[2] * side->normal[2];
		gdouble       off[3];
		gdouble       x;
		gdouble       y;

		if ((settings->front_only && facing < 0.0) ||
		    (side->one_set && !is_in_set (side->core, point, side->set)))
		{
			side->fade[i] = 0.0;
			continue;
		}
		/* the brushes since 0.34 also fade out towards the far side, where
		 * the first ones stop short and can leave a step */
		if (settings->front_only && settings->brush > LRG_SCULPT_BRUSH_MASK && facing < 0.4)
			side->fade[i] *= facing / 0.4 * (facing / 0.4) * (3.0 - 2.0 * facing / 0.4);
		if (settings->brush != LRG_SCULPT_BRUSH_CLAY_STRIPS && settings->alpha_values == NULL)
			continue;
		for (k = 0; k < 3; k++)
			off[k] = (_lrg_sculpt_core_position (side->core, point)[k] - side->center[k]) / side->radius;
		x = _lrg_mv_dot (off, side->x);
		y = _lrg_mv_dot (off, side->y);
		if (settings->brush == LRG_SCULPT_BRUSH_CLAY_STRIPS)
		{
			/* a square, full to near its edge */
			gdouble t = MAX (fabs (x), fabs (y)) / STRIP_SIZE;

			t = t < 1.0 ? MIN ((1.0 - t) / 0.3, 1.0) : 0.0;
			side->fade[i] = t * t * (3.0 - 2.0 * t);
		}
		if (settings->alpha_values != NULL)
			side->fade[i] *= sample_alpha (settings, c * x + s * y, c * y - s * x);
	}
}

/* ==========================================================================
 * Movements
 * ========================================================================== */

/* The average of the neighbours of @point minus itself, times @share. */
static gboolean
laplacian (LrgSculptCore *core,
           guint32        point,
           gdouble        share,
           GArray        *around,
           gdouble       *out)
{
	const gfloat *at = _lrg_sculpt_core_position (core, point);
	guint         i;
	gint          k;

	out[0] = out[1] = out[2] = 0.0;
	_lrg_sculpt_core_neighbours (core, point, FALSE, around, NULL);
	for (i = 0; i < around->len; i++)
	{
		const gfloat *other = _lrg_sculpt_core_position (core, g_array_index (around, guint32, i));

		for (k = 0; k < 3; k++)
			out[k] += ((gdouble) other[k] - at[k]) / around->len * share;
	}
	return around->len > 0;
}

static void
find_flow (gsize    first,
           gsize    last,
           gpointer user_data)
{
	Side             *side = (Side *) user_data;
	g_autoptr(GArray) around = g_array_new (FALSE, FALSE, sizeof (guint32));
	gsize             i;

	for (i = first; i < last; i++)
		laplacian (side->core, side->near[i].point, 1.0, around, side->flow + i * 3);
}

static void
find_moves (gsize    first,
            gsize    last,
            gpointer user_data)
{
	Side             *side = (Side *) user_data;
	LrgSculptCore    *core = side->core;
	g_autoptr(GArray) around = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray) second = g_array_new (FALSE, FALSE, sizeof (guint32));
	const gdouble    *normal = side->normal;
	const gdouble    *middle = side->middle;
	const gdouble    *center = side->center;
	gdouble           r = side->radius;
	gdouble           way[3];
	gdouble           pull;
	gdouble           plane;
	gsize             i;
	gint              k;

	memcpy (way, side->direction, sizeof way);
	pull = sqrt (_lrg_mv_dot (way, way)) / r;
	if (!_lrg_mv_normalize (way))
		way[0] = way[1] = way[2] = 0.0;
	plane = side->settings->plane_offset * r;
	if (side->settings->brush == LRG_SCULPT_BRUSH_CLAY)
		plane += side->strength * r * DAB_HEIGHT;
	else if (side->settings->brush == LRG_SCULPT_BRUSH_CLAY_STRIPS)
		plane += side->strength * r * DAB_HEIGHT * 1.5;

	for (i = first; i < last; i++)
	{
		guint32       point = side->near[i].point;
		const gfloat *at = _lrg_sculpt_core_position (core, point);
		const gfloat *own = core->normals + (gsize) point * 3;
		gdouble      *move = side->move + i * 3;
		gdouble       w = side->fade[i] * side->strength;
		gdouble       free = 1.0;
		gdouble       height = 0.0;
		gdouble       size;

		if (side->mask != NULL && side->settings->brush != LRG_SCULPT_BRUSH_MASK)
		{
			free = 1.0 - CLAMP (side->mask[point], 0.0f, 1.0f);
			w *= free;
		}
		size = fabs (w);
		if (size <= 0.0)
		{
			side->fade[i] = 0.0;
			continue;
		}
		switch (side->settings->brush)
		{
		case LRG_SCULPT_BRUSH_DRAW:
			for (k = 0; k < 3; k++)
				move[k] = normal[k] * w * r * DAB_HEIGHT;
			break;
		case LRG_SCULPT_BRUSH_INFLATE:
			for (k = 0; k < 3; k++)
				move[k] = own[k] * w * r * DAB_HEIGHT;
			break;
		case LRG_SCULPT_BRUSH_BLOB:
			for (k = 0; k < 3; k++)
				height += (at[k] - center[k]) * normal[k];
			for (k = 0; k < 3; k++)
				move[k] = normal[k] * w * r * DAB_HEIGHT -
				          (center[k] + normal[k] * height - at[k]) * w * DAB_HEIGHT;
			break;
		case LRG_SCULPT_BRUSH_SMOOTH:
			laplacian (core, point, size, around, move);
			break;
		case LRG_SCULPT_BRUSH_SURFACE_SMOOTH:
		{
			/* smoothing, less what the neighbours are smoothed by: large
			 * shapes, where all move alike, stay (Vollmer et al.) */
			gdouble other[3] = { 0.0, 0.0, 0.0 };
			guint   j;

			_lrg_sculpt_core_neighbours (core, point, FALSE, around, NULL);
			for (j = 0; j < around->len; j++)
			{
				guint32 p = g_array_index (around, guint32, j);
				gdouble flow[3];

				if (core->mark[p] != SC_NONE)
					memcpy (flow, side->flow + (gsize) core->mark[p] * 3, sizeof flow);
				else
					laplacian (core, p, 1.0, second, flow);
				for (k = 0; k < 3; k++)
					other[k] += flow[k] / around->len;
			}
			for (k = 0; k < 3; k++)
				move[k] = 0.5 * (side->flow[i * 3 + (gsize) k] - other[k]) * size;
			break;
		}
		case LRG_SCULPT_BRUSH_FLATTEN:
		case LRG_SCULPT_BRUSH_SCRAPE:
		case LRG_SCULPT_BRUSH_FILL:
			for (k = 0; k < 3; k++)
				height += (at[k] - middle[k]) * normal[k];
			height -= plane;
			if ((side->settings->brush == LRG_SCULPT_BRUSH_SCRAPE && height < 0.0) ||
			    (side->settings->brush == LRG_SCULPT_BRUSH_FILL && height > 0.0))
				height = 0.0;
			for (k = 0; k < 3; k++)
				move[k] = -normal[k] * height * size;
			break;
		case LRG_SCULPT_BRUSH_CLAY:
		case LRG_SCULPT_BRUSH_CLAY_STRIPS:
			for (k = 0; k < 3; k++)
				height += (at[k] - middle[k]) * normal[k];
			height -= plane;
			/* clay is put on, never taken off */
			if (side->strength > 0.0 ? height > 0.0 : height < 0.0)
				height = 0.0;
			for (k = 0; k < 3; k++)
				move[k] = -normal[k] * height * side->fade[i] * free;
			break;
		case LRG_SCULPT_BRUSH_CREASE:
			for (k = 0; k < 3; k++)
				height += (at[k] - center[k]) * normal[k];
			for (k = 0; k < 3; k++)
				move[k] = -normal[k] * w * side->fade[i] * r * DAB_HEIGHT +
				          (center[k] + normal[k] * height - at[k]) * size * PINCH;
			break;
		case LRG_SCULPT_BRUSH_PINCH:
			for (k = 0; k < 3; k++)
				height += (at[k] - center[k]) * normal[k];
			for (k = 0; k < 3; k++)
				move[k] = (center[k] + normal[k] * height - at[k]) * w * PINCH;
			break;
		case LRG_SCULPT_BRUSH_SNAKE_HOOK:
			/* along, and a little towards the line of the pull, so that a
			 * horn gets thinner instead of ending in a disc */
			for (k = 0; k < 3; k++)
				height += (at[k] - center[k]) * way[k];
			for (k = 0; k < 3; k++)
				move[k] = side->direction[k] * size +
				          (center[k] + way[k] * height - at[k]) * size * MIN (pull * 0.4, 0.4);
			break;
		case LRG_SCULPT_BRUSH_MASK:
		case LRG_SCULPT_BRUSH_PAINT:
		case LRG_SCULPT_BRUSH_LAYER:
		default:
			break;
		}
	}
}

/* The surface under the brush, which its middle knows best.  FALSE when
 * nothing is there. */
static gboolean
find_plane (Side *side)
{
	const LrgSculptCore *core = side->core;
	gdouble              total = 0.0;
	guint                i;
	gint                 k;

	for (i = 0; i < side->n; i++)
	{
		guint32 point = side->near[i].point;
		gdouble w = side->fade[i] * side->fade[i];

		for (k = 0; k < 3; k++)
		{
			side->normal[k] += w * core->normals[(gsize) point * 3 + (gsize) k];
			side->middle[k] += w * _lrg_sculpt_core_position (core, point)[k];
		}
		total += w;
	}
	if (!(total > 0.0))
		return FALSE;
	for (k = 0; k < 3; k++)
		side->middle[k] /= total;
	if (!_lrg_mv_normalize (side->normal))
		side->normal[0] = side->normal[1] = side->normal[2] = 0.0;
	if (side->settings->front_only)
	{
		/* the plane of the near side only */
		gdouble front[3] = { 0.0, 0.0, 0.0 };
		gdouble sum = 0.0;

		for (i = 0; i < side->n; i++)
		{
			guint32       point = side->near[i].point;
			const gfloat *n = core->normals + (gsize) point * 3;
			gdouble       w = side->fade[i] * side->fade[i];

			if (n[0] * side->normal[0] + n[1] * side->normal[1] + n[2] * side->normal[2] < 0.0)
				continue;
			for (k = 0; k < 3; k++)
				front[k] += w * _lrg_sculpt_core_position (core, point)[k];
			sum += w;
		}
		for (k = 0; k < 3 && sum > 0.0; k++)
			side->middle[k] = front[k] / sum;
	}
	return TRUE;
}

/* The change of @point in @changes, a new one when there is none yet. */
static Change *
get_change (LrgSculptCore *core,
            GArray        *changes,
            guint32        point)
{
	if (core->mark[point] == SC_NONE)
	{
		Change fresh;

		memset (&fresh, 0, sizeof fresh);
		fresh.point = point;
		core->mark[point] = changes->len;
		g_array_append_val (changes, fresh);
	}
	return &g_array_index (changes, Change, core->mark[point]);
}

/* ==========================================================================
 * Brushes that hold
 * ========================================================================== */

/* Takes hold of everything around the dab, on every side. */
static void
take_hold (LrgMeshSculpt           *self,
           const LrgSculptSettings *settings,
           const LrgSculptDab      *dab,
           const gfloat            *mask)
{
	LrgSculptCore    *core = self->core;
	gboolean          elastic = settings->brush == LRG_SCULPT_BRUSH_ELASTIC_GRAB;
	guint             n_sides = _lrg_sculpt_settings_get_n_sides (settings);
	g_autoptr(GArray) near = g_array_new (FALSE, FALSE, sizeof (ScNear));
	guint             s;
	guint             i;
	gint              k;

	g_array_set_size (self->held, 0);
	g_array_set_size (self->held_axes, 0);
	for (s = 0; s < n_sides; s++)
	{
		g_autofree gdouble *fades = NULL;
		Side                side;
		gdouble             matrix[9];
		gdouble             up[3];
		gdouble             axes[6];

		memset (&side, 0, sizeof side);
		side.core = core;
		side.settings = settings;
		side.radius = dab->radius;
		side.one_set = settings->one_set;
		side.set = self->set;
		_lrg_sculpt_settings_get_side (settings, s, matrix);
		transform (matrix, dab->center, side.center);
		_lrg_sculpt_core_find_points (core, side.center, elastic ? dab->radius * ELASTIC_REACH : dab->radius, near);
		side.near = (const ScNear *) (gpointer) near->data;
		side.n = near->len;
		side.fade = fades = g_new (gdouble, MAX (near->len, 1));
		for (i = 0; i < near->len; i++)
			fades[i] = side.near[i].distance < side.radius
			         ? fade (settings->falloff, side.near[i].distance / side.radius) : 0.0;
		if (find_plane (&side))
		{
			transform (matrix, settings->alpha_follow ? dab->along : (const gfloat[3]) { 0.0f, 1.0f, 0.0f }, up);
			make_frame (&side, up, !settings->alpha_follow, matrix);
			if (elastic)
				for (i = 0; i < near->len; i++)
				{
					gdouble t = side.near[i].distance / (side.radius * ELASTIC_REACH);

					fades[i] = (1.0 - t * t) * (1.0 - t * t);
				}
			weigh (0, near->len, &side);
			for (i = 0; i < near->len; i++)
			{
				SculptHeld held;
				gdouble    w = fades[i] * dab->strength;

				if (mask != NULL)
					w *= 1.0 - CLAMP (mask[side.near[i].point], 0.0f, 1.0f);
				if (w == 0.0)
					continue;
				held.point = side.near[i].point;
				held.side = s;
				held.weight = w;
				for (k = 0; k < 3; k++)
					held.from[k] = _lrg_sculpt_core_position (core, held.point)[k];
				g_array_append_val (self->held, held);
			}
		}
		memcpy (axes, side.center, 3 * sizeof (gdouble));
		memcpy (axes + 3, side.normal, 3 * sizeof (gdouble));
		g_array_append_vals (self->held_axes, axes, 1);
	}
}

/* Moves what is held; @direction is that of the first side. */
static void
move_held (LrgMeshSculpt           *self,
           const LrgSculptSettings *settings,
           const LrgSculptDab      *dab,
           GArray                  *changes)
{
	LrgSculptCore *core = self->core;
	const gdouble *all_axes = (const gdouble *) (gpointer) self->held_axes->data;
	gdouble        direction[3] = { 0.0, 0.0, 0.0 };
	gdouble        angle = 0.0;
	guint          side = G_MAXUINT;
	guint          i;
	gint           k;

	for (i = 0; i < self->held->len; i++)
	{
		const SculptHeld *held = &g_array_index (self->held, SculptHeld, i);
		const gdouble    *center = all_axes + (gsize) held->side * 6;
		const gdouble    *normal = center + 3;
		gdouble           size = fabs (held->weight);
		gdouble           move[3];
		Change           *change;

		if (held->side != side)
		{
			gdouble matrix[9];

			side = held->side;
			_lrg_sculpt_settings_get_side (settings, side, matrix);
			transform (matrix, dab->direction, direction);
			if (settings->brush == LRG_SCULPT_BRUSH_TWIST)
			{
				/* a turn runs the other way in a mirror */
				gdouble det = matrix[0] * (matrix[4] * matrix[8] - matrix[5] * matrix[7]) -
				              matrix[1] * (matrix[3] * matrix[8] - matrix[5] * matrix[6]) +
				              matrix[2] * (matrix[3] * matrix[7] - matrix[4] * matrix[6]);

				angle = sqrt (_lrg_mv_dot (direction, direction)) * det;
				if (!_lrg_mv_normalize (direction))
				{
					memcpy (direction, normal, sizeof direction);
					angle = dab->anchored != LRG_SCULPT_HOLD_NONE ? 0.0 : TWIST_STEP * det;
				}
			}
			else if (settings->brush == LRG_SCULPT_BRUSH_THUMB)
			{
				gdouble up = _lrg_mv_dot (direction, normal);

				for (k = 0; k < 3; k++)
					direction[k] -= normal[k] * up;
			}
		}
		if (settings->brush == LRG_SCULPT_BRUSH_TWIST)
		{
			gdouble to[3];
			gdouble across[3];
			gdouble c = cos (angle * held->weight);
			gdouble s = sin (angle * held->weight);
			gdouble along;

			for (k = 0; k < 3; k++)
				to[k] = held->from[k] - center[k];
			along = _lrg_mv_dot (to, direction);
			_lrg_mv_cross (direction, to, across);
			for (k = 0; k < 3; k++)
				move[k] = to[k] * c + across[k] * s + direction[k] * along * (1.0 - c) - to[k];
		}
		else if (settings->brush == LRG_SCULPT_BRUSH_ELASTIC_GRAB)
		{
			/* a pull on rubber that fills space, spread over the radius
			 * (regularized Kelvinlet, De Goes and James 2017; Poisson ratio
			 * 0.4), as much as the hand in the middle */
			const gdouble b = 1.0 / 2.4;
			gdouble       e = dab->radius;
			gdouble       to[3];
			gdouble       re;
			gdouble       straight;
			gdouble       radial;
			gdouble       whole = 1.5 - b;

			for (k = 0; k < 3; k++)
				to[k] = held->from[k] - center[k];
			re = sqrt (_lrg_mv_dot (to, to) + e * e) / e;
			for (k = 0; k < 3; k++)
				to[k] /= e;
			straight = ((1.0 - b) / re + 0.5 / (re * re * re)) / whole;
			radial = b * _lrg_mv_dot (to, direction) / (re * re * re) / whole;
			for (k = 0; k < 3; k++)
				move[k] = (direction[k] * straight + to[k] * radial) * size;
		}
		else
			for (k = 0; k < 3; k++)
				move[k] = direction[k] * size;

		change = get_change (core, changes, held->point);
		for (k = 0; k < 3; k++)
		{
			change->move[k] += move[k];
			change->from[k] = held->from[k];
		}
		change->weight += size;
		change->most = MAX (change->most, size);
	}
}

/* ==========================================================================
 * All together
 * ========================================================================== */

/* Detail at the places of the last dabs, of brushes that change it. */
static void
remember_tail (LrgMeshSculpt           *self,
               const LrgSculptSettings *settings,
               const gdouble           *center,
               gdouble                  radius,
               guint                    n_sides)
{
	SculptTail tail;
	guint      i;

	memcpy (tail.center, center, sizeof tail.center);
	tail.radius = radius;
	tail.longest = settings->detail_mode == LRG_SCULPT_DETAIL_COARSEN ? G_MAXFLOAT : settings->detail * SCULPT_LONGEST;
	tail.shortest = settings->detail_mode == LRG_SCULPT_DETAIL_REFINE ? 0.0 : settings->detail * SCULPT_SHORTEST;
	tail.max_vertices = settings->max_vertices;
	/* the next dab of a line does the work at the one before */
	for (i = self->tails->len > n_sides ? self->tails->len - n_sides : 0; i < self->tails->len; i++)
	{
		SculptTail *old = &g_array_index (self->tails, SculptTail, i);
		gdouble     to[3];
		gint        k;

		for (k = 0; k < 3; k++)
			to[k] = old->center[k] - center[k];
		if (_lrg_mv_dot (to, to) < 0.25 * radius * radius)
		{
			*old = tail;
			return;
		}
	}
	if (self->tails->len < MAX_TAILS)
		g_array_append_val (self->tails, tail);
}

static gboolean
refine_at (LrgMeshSculpt    *self,
           const SculptTail *tail)
{
	if (_lrg_sculpt_core_refine (self->core, tail->center, tail->radius, tail->longest, tail->shortest,
	                             tail->max_vertices) == 0)
		return FALSE;
	/* the numbers of points are others now */
	g_array_set_size (self->held, 0);
	g_array_set_size (self->layered, 0);
	g_hash_table_remove_all (self->layer_of);
	return TRUE;
}

/* The detail that was put off. */
static void
refine_tails (LrgMeshSculpt *self)
{
	guint i;

	for (i = 0; i < self->tails->len; i++)
		refine_at (self, &g_array_index (self->tails, SculptTail, i));
	g_array_set_size (self->tails, 0);
}

void
_lrg_mesh_sculpt_end_dabs (LrgMeshSculpt *self)
{
	refine_tails (self);
	g_array_set_size (self->held, 0);
	g_array_set_size (self->held_axes, 0);
	g_array_set_size (self->layered, 0);
	g_hash_table_remove_all (self->layer_of);
}

/* The face set brush: triangles whose middle is under it. */
static guint
paint_sets (LrgMeshSculpt           *self,
            const LrgSculptSettings *settings,
            const LrgSculptDab      *dab)
{
	LrgSculptCore    *core = self->core;
	guint             n_sides = _lrg_sculpt_settings_get_n_sides (settings);
	g_autoptr(GArray) tris = g_array_new (FALSE, FALSE, sizeof (guint32));
	guint             n = 0;
	guint             s;
	guint             i;
	gint              k;

	for (s = 0; s < n_sides; s++)
	{
		gdouble matrix[9];
		gdouble center[3];

		_lrg_sculpt_settings_get_side (settings, s, matrix);
		transform (matrix, dab->center, center);
		_lrg_sculpt_core_find_triangles (core, center, dab->radius, tris);
		for (i = 0; i < tris->len; i++)
		{
			guint32        t = g_array_index (tris, guint32, i);
			const guint32 *v = core->mesh->indices + (gsize) t * 3;
			gdouble        to[3];

			for (k = 0; k < 3; k++)
				to[k] = ((gdouble) _lrg_sculpt_core_position (core, v[0])[k] +
				         _lrg_sculpt_core_position (core, v[1])[k] +
				         _lrg_sculpt_core_position (core, v[2])[k]) / 3.0 - center[k];
			if (_lrg_mv_dot (to, to) >= (gdouble) dab->radius * dab->radius ||
			    (core->sets != NULL ? core->sets[t] : 0) == settings->face_set)
				continue;
			_lrg_sculpt_core_set_set (core, t, settings->face_set);
			_lrg_sculpt_core_touched (core, &core->point[v[0]], 1);
			n++;
		}
	}
	return n;
}

/* Smooths the points of a dab a little more. */
static void
smooth_changes (Side   *side,
                GArray *changes)
{
	g_autoptr(GArray)   around = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autofree gdouble *moves = g_new (gdouble, (gsize) changes->len * 3 + 1);
	guint               i;
	gint                k;

	for (i = 0; i < changes->len; i++)
		laplacian (side->core, g_array_index (changes, Change, i).point, 1.0, around, moves + (gsize) i * 3);
	for (i = 0; i < changes->len; i++)
	{
		const Change *change = &g_array_index (changes, Change, i);
		const gfloat *at = _lrg_sculpt_core_position (side->core, change->point);
		gdouble       w = side->settings->auto_smooth * MIN (change->most / MAX (fabs (side->strength), 1e-6), 1.0);
		gfloat        to[3];

		for (k = 0; k < 3; k++)
			to[k] = (gfloat) (at[k] + moves[(gsize) i * 3 + (gsize) k] * w);
		_lrg_sculpt_core_move_point (side->core, change->point, to);
	}
}

/* Where the layer brush leaves a point. */
static void
raise_layer (LrgMeshSculpt           *self,
             const LrgSculptSettings *settings,
             gdouble                  radius,
             const Change            *change,
             gdouble                  amount,
             gdouble                  sign,
             gfloat                  *out)
{
	gpointer       found = g_hash_table_lookup (self->layer_of, GUINT_TO_POINTER (change->point + 1));
	SculptLayered *layered;
	gdouble        height = settings->height > 0.0f ? settings->height : radius * DAB_HEIGHT;
	gint           k;

	if (found == NULL)
	{
		SculptLayered fresh;

		fresh.amount = 0.0;
		for (k = 0; k < 3; k++)
		{
			fresh.from[k] = _lrg_sculpt_core_position (self->core, change->point)[k];
			fresh.normal[k] = self->core->normals[(gsize) change->point * 3 + (gsize) k];
		}
		g_array_append_val (self->layered, fresh);
		found = GUINT_TO_POINTER (self->layered->len);
		g_hash_table_insert (self->layer_of, GUINT_TO_POINTER (change->point + 1), found);
	}
	layered = &g_array_index (self->layered, SculptLayered, GPOINTER_TO_UINT (found) - 1);
	if (fabs (amount) > fabs (layered->amount))
		layered->amount = amount * sign;
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) (layered->from[k] + layered->normal[k] * height * layered->amount);
}

guint
_lrg_mesh_sculpt_dab (LrgMeshSculpt      *self,
                      LrgSculptSettings  *settings,
                      const LrgSculptDab *dab)
{
	LrgSculptCore      *core = self->core;
	g_autoptr(GArray)   changes = g_array_new (FALSE, FALSE, sizeof (Change));
	g_autoptr(GArray)   near = NULL;
	g_autofree guint32 *points = NULL;
	const gfloat       *mask;
	gint                brush = settings->brush;
	guint               n_sides = _lrg_sculpt_settings_get_n_sides (settings);
	gboolean            holding = _lrg_sculpt_brush_is_holding (brush);
	Side                side;
	guint               s;
	guint               i;
	gint                k;

	if (dab->strength == 0.0f)
		return 0;
	/* new layers first: a record of everything about a vertex includes them */
	if (brush == LRG_SCULPT_BRUSH_PAINT)
		_lrg_mesh_data_ensure_attribute (core->mesh, LRG_MESH_ATTRIBUTE_COLOR);
	_lrg_sculpt_core_mask (core, brush == LRG_SCULPT_BRUSH_MASK);
	near = g_array_new (FALSE, FALSE, sizeof (ScNear));

	if (settings->one_set && !self->has_set)
	{
		/* the set of the nearest point */
		gdouble c[3] = { dab->center[0], dab->center[1], dab->center[2] };
		guint32 best = SC_NONE;
		gdouble distance = G_MAXDOUBLE;

		_lrg_sculpt_core_find_points (core, c, dab->radius, near);
		for (i = 0; i < near->len; i++)
			if (g_array_index (near, ScNear, i).distance < distance)
			{
				best = g_array_index (near, ScNear, i).point;
				distance = g_array_index (near, ScNear, i).distance;
			}
		if (best != SC_NONE && core->first[best] != SC_NONE)
		{
			self->has_set = TRUE;
			self->set = core->sets != NULL ? core->sets[core->first[best] / 3] : 0;
		}
	}
	if (brush == LRG_SCULPT_BRUSH_FACE_SET)
		return paint_sets (self, settings, dab);

	/* the hand let go of what it held before */
	if (holding && dab->anchored == LRG_SCULPT_HOLD_TAKE)
		refine_tails (self);
	if (settings->detail > 0.0f && changes_detail (brush))
		for (s = 0; s < n_sides; s++)
		{
			SculptTail tail;
			gdouble    matrix[9];

			_lrg_sculpt_settings_get_side (settings, s, matrix);
			transform (matrix, dab->center, tail.center);
			remember_tail (self, settings, tail.center, dab->radius, n_sides);
			tail = g_array_index (self->tails, SculptTail, self->tails->len - 1);
			transform (matrix, dab->center, tail.center);
			refine_at (self, &tail);
		}
	mask = _lrg_sculpt_core_mask (core, FALSE);

	memset (&side, 0, sizeof side);
	side.strength = dab->strength;
	if (holding)
	{
		if (dab->anchored != LRG_SCULPT_HOLD_KEEP || self->held->len == 0)
			take_hold (self, settings, dab, mask);
		move_held (self, settings, dab, changes);
		if (settings->detail > 0.0f)
		{
			/* along everything that was stretched, when the hand lets go */
			gdouble length = 0.0;
			guint   n_tails;

			for (k = 0; k < 3; k++)
				length += (gdouble) dab->direction[k] * dab->direction[k];
			length = brush == LRG_SCULPT_BRUSH_TWIST ? 0.0 : sqrt (length);
			n_tails = 1 + (guint) MIN (length / (dab->radius * 0.5), 63.0);
			if (dab->anchored == LRG_SCULPT_HOLD_KEEP)
				g_array_set_size (self->tails, 0);
			for (s = 0; s < n_sides; s++)
				for (i = 0; i < n_tails; i++)
				{
					gdouble matrix[9];
					gdouble center[3];
					gfloat  at[3];

					for (k = 0; k < 3; k++)
						at[k] = dab->center[k] + dab->direction[k] * ((gfloat) i / (gfloat) MAX (n_tails - 1, 1)) *
						        (brush == LRG_SCULPT_BRUSH_TWIST ? 0.0f : 1.0f);
					_lrg_sculpt_settings_get_side (settings, s, matrix);
					transform (matrix, at, center);
					remember_tail (self, settings, center, dab->radius, 0);
				}
		}
	}
	/* all sides see the same shape, so that they stay the same */
	for (s = 0; s < n_sides && !holding; s++)
	{
		g_autofree gdouble *fades = NULL;
		g_autofree gdouble *moves = NULL;
		g_autofree gdouble *flow = NULL;
		gdouble             matrix[9];
		gdouble             toward[3];
		guint               threads;

		memset (&side, 0, sizeof side);
		side.core = core;
		side.settings = settings;
		side.mask = mask;
		side.radius = dab->radius;
		side.strength = dab->strength;
		side.one_set = settings->one_set;
		side.set = self->set;
		_lrg_sculpt_settings_get_side (settings, s, matrix);
		transform (matrix, dab->center, side.center);
		transform (matrix, dab->direction, side.direction);
		_lrg_sculpt_core_find_points (core, side.center, side.radius, near);
		if (near->len == 0)
			continue;
		side.near = (const ScNear *) (gpointer) near->data;
		side.n = near->len;
		side.fade = fades = g_new (gdouble, near->len);
		side.move = moves = g_new0 (gdouble, (gsize) near->len * 3);
		for (i = 0; i < near->len; i++)
			fades[i] = fade (settings->falloff, side.near[i].distance / side.radius);
		if (!find_plane (&side))
			continue;
		if (brush == LRG_SCULPT_BRUSH_CLAY_STRIPS || settings->alpha_values != NULL)
		{
			const gboolean by_stroke = settings->alpha_follow || brush == LRG_SCULPT_BRUSH_CLAY_STRIPS;

			transform (matrix, by_stroke ? dab->along : (const gfloat[3]) { 0.0f, 1.0f, 0.0f }, toward);
			make_frame (&side, toward, !by_stroke, matrix);
		}
		threads = _lrg_sculpt_core_get_threads (core, near->len);
		if (brush == LRG_SCULPT_BRUSH_CLAY_STRIPS || settings->alpha_values != NULL || settings->front_only ||
		    side.one_set)
			_lrg_modelling_parallel (near->len, 2048, threads, weigh, &side);
		if (brush == LRG_SCULPT_BRUSH_SURFACE_SMOOTH)
		{
			side.flow = flow = g_new (gdouble, (gsize) near->len * 3);
			_lrg_modelling_parallel (near->len, 1024, threads, find_flow, &side);
			/* the marks hold places in the list of changes in between */
			for (i = 0; i < changes->len; i++)
				core->mark[g_array_index (changes, Change, i).point] = SC_NONE;
			for (i = 0; i < near->len; i++)
				core->mark[side.near[i].point] = i;
		}
		_lrg_modelling_parallel (near->len, 1024, threads, find_moves, &side);
		if (brush == LRG_SCULPT_BRUSH_SURFACE_SMOOTH)
		{
			for (i = 0; i < near->len; i++)
				core->mark[side.near[i].point] = SC_NONE;
			for (i = 0; i < changes->len; i++)
				core->mark[g_array_index (changes, Change, i).point] = i;
		}
		for (i = 0; i < near->len; i++)
		{
			Change *change;
			gdouble w = fades[i] * side.strength;

			if (w == 0.0)
				continue;
			if (mask != NULL && brush != LRG_SCULPT_BRUSH_MASK)
				w *= 1.0 - CLAMP (mask[side.near[i].point], 0.0f, 1.0f);
			change = get_change (core, changes, side.near[i].point);
			for (k = 0; k < 3; k++)
				change->move[k] += moves[(gsize) i * 3 + (gsize) k];
			change->paint += w;
			change->weight += fabs (w);
			change->most = MAX (change->most, fabs (w));
		}
	}
	for (i = 0; i < changes->len; i++)
		core->mark[g_array_index (changes, Change, i).point] = SC_NONE;
	if (changes->len == 0)
		return 0;

	points = g_new (guint32, changes->len);
	for (i = 0; i < changes->len; i++)
	{
		const Change *change = &g_array_index (changes, Change, i);
		/* where sides overlap the brush is no stronger than one of them */
		gdouble       share = change->most / change->weight;
		gfloat        to[4];
		guint32       v;

		points[i] = change->point;
		if (brush == LRG_SCULPT_BRUSH_MASK)
		{
			_lrg_sculpt_core_set_mask (core, change->point,
			                           (gfloat) CLAMP (mask[change->point] + change->paint * share, 0.0, 1.0));
			continue;
		}
		if (brush == LRG_SCULPT_BRUSH_PAINT)
		{
			gdouble t = MIN (fabs (change->paint * share), 1.0);

			for (v = change->point; v != SC_NONE; v = core->next[v])
			{
				const gfloat *old = (const gfloat *) core->mesh->attrs[LRG_MESH_ATTRIBUTE_COLOR] + (gsize) v * 4;

				for (k = 0; k < 4; k++)
					to[k] = (gfloat) (old[k] + ((change->paint < 0.0 ? 1.0 : settings->color[k]) - old[k]) * t);
				_lrg_sculpt_core_set_color (core, v, to);
			}
			continue;
		}
		if (brush == LRG_SCULPT_BRUSH_LAYER)
			raise_layer (self, settings, dab->radius, change, change->most, dab->strength < 0.0f ? -1.0 : 1.0, to);
		else if (holding)
			for (k = 0; k < 3; k++)
				to[k] = (gfloat) (change->from[k] + change->move[k] * share);
		else
			for (k = 0; k < 3; k++)
				to[k] = (gfloat) (_lrg_sculpt_core_position (core, change->point)[k] + change->move[k] * share);
		if (isfinite (to[0]) && isfinite (to[1]) && isfinite (to[2]))
			_lrg_sculpt_core_move_point (core, change->point, to);
	}
	if (brush == LRG_SCULPT_BRUSH_MASK || brush == LRG_SCULPT_BRUSH_PAINT)
	{
		_lrg_sculpt_core_touched (core, points, changes->len);
		return changes->len;
	}
	if (settings->auto_smooth > 0.0f && !holding && brush != LRG_SCULPT_BRUSH_LAYER &&
	    brush != LRG_SCULPT_BRUSH_SMOOTH && brush != LRG_SCULPT_BRUSH_SURFACE_SMOOTH)
	{
		side.core = core;
		side.settings = settings;
		smooth_changes (&side, changes);
	}
	_lrg_sculpt_core_moved (core, points, changes->len);
	return changes->len;
}
