/* lrg-glass-cracks.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A windscreen is two panes with a film between them: it cracks and stays where it is.  A
 * few places give first; cracks run out from each, and others go round it from one to the
 * next.  All are drawn in the plane of the pane and then laid on its surface.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-glass-cracks-private.h"

#define PLACES 3
#define RAYS   15
#define STEPS  12
#define RINGS  5
#define LIFT   0.0012        /* m over the face of the pane */

typedef struct
{
	const gfloat *at;        /* corners of the triangles */
	const guint32 *index;
	gsize         n_index;
	gdouble       u[3], v[3], out[3];
	gdouble       low[2], high[2];
	GArray       *corners;   /* gfloat */
} Pane;

static gdouble
lucky (guint32 *state)
{
	guint32 x = *state;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return (gdouble) x / 4294967296.0;
}

static gdouble
dot (const gdouble *a,
     const gfloat  *b)
{
	return a[0] * (gdouble) b[0] + a[1] * (gdouble) b[1] + a[2] * (gdouble) b[2];
}

/* The plane that it lies in, more or less. */
static gboolean
find_plane (Pane *pane)
{
	gdouble best = 0.0, size;
	gsize   i;
	guint   k;

	for (i = 0; i + 2 < pane->n_index; i += 3)
	{
		const gfloat *a = pane->at + 3 * pane->index[i], *b = pane->at + 3 * pane->index[i + 1], *c = pane->at + 3 * pane->index[i + 2];
		gdouble       p[3], q[3], n[3];

		for (k = 0; k < 3; k++)
		{
			p[k] = (gdouble) (b[k] - a[k]);
			q[k] = (gdouble) (c[k] - a[k]);
		}
		n[0] = p[1] * q[2] - p[2] * q[1];
		n[1] = p[2] * q[0] - p[0] * q[2];
		n[2] = p[0] * q[1] - p[1] * q[0];
		/* both faces count alike */
		size = pane->out[0] * n[0] + pane->out[1] * n[1] + pane->out[2] * n[2] < 0.0 ? -1.0 : 1.0;
		for (k = 0; k < 3; k++)
			pane->out[k] += size * n[k];
	}
	size = sqrt (pane->out[0] * pane->out[0] + pane->out[1] * pane->out[1] + pane->out[2] * pane->out[2]);
	if (!(size > 1e-9))
		return FALSE;
	for (k = 0; k < 3; k++)
		pane->out[k] /= size;
	/* across: whichever axis lies most in it */
	for (k = 0; k < 3; k++)
	{
		const gdouble in = 1.0 - pane->out[k] * pane->out[k];

		if (in > best + 1e-9)
		{
			best = in;
			memset (pane->u, 0, sizeof pane->u);
			pane->u[k] = 1.0;
		}
	}
	size = pane->u[0] * pane->out[0] + pane->u[1] * pane->out[1] + pane->u[2] * pane->out[2];
	for (k = 0; k < 3; k++)
		pane->u[k] = (pane->u[k] - size * pane->out[k]) / sqrt (best);
	pane->v[0] = pane->out[1] * pane->u[2] - pane->out[2] * pane->u[1];
	pane->v[1] = pane->out[2] * pane->u[0] - pane->out[0] * pane->u[2];
	pane->v[2] = pane->out[0] * pane->u[1] - pane->out[1] * pane->u[0];
	pane->low[0] = pane->low[1] = G_MAXDOUBLE;
	pane->high[0] = pane->high[1] = -G_MAXDOUBLE;
	for (i = 0; i < pane->n_index; i++)
	{
		const gfloat *p = pane->at + 3 * pane->index[i];
		const gdouble is[2] = { dot (pane->u, p), dot (pane->v, p) };

		for (k = 0; k < 2; k++)
		{
			pane->low[k] = MIN (pane->low[k], is[k]);
			pane->high[k] = MAX (pane->high[k], is[k]);
		}
	}
	return TRUE;
}

/* How high the glass is over that plane at (x, y): its lowest and its highest face. */
static gboolean
find_faces (const Pane *pane,
            gdouble     x,
            gdouble     y,
            gdouble    *low,
            gdouble    *high)
{
	gboolean any = FALSE;
	gsize    i;

	for (i = 0; i + 2 < pane->n_index; i += 3)
	{
		const gfloat *p[3];
		gdouble       at[3][2], share[3], area, height;
		guint         k;

		for (k = 0; k < 3; k++)
		{
			p[k] = pane->at + 3 * pane->index[i + k];
			at[k][0] = dot (pane->u, p[k]) - x;
			at[k][1] = dot (pane->v, p[k]) - y;
		}
		for (k = 0; k < 3; k++)
			share[k] = at[(k + 1) % 3][0] * at[(k + 2) % 3][1] - at[(k + 2) % 3][0] * at[(k + 1) % 3][1];
		area = share[0] + share[1] + share[2];
		if (fabs (area) < 1e-10)
			continue;
		if (share[0] / area < 0.0 || share[1] / area < 0.0 || share[2] / area < 0.0)
			continue;
		height = (share[0] * dot (pane->out, p[0]) + share[1] * dot (pane->out, p[1]) + share[2] * dot (pane->out, p[2])) / area;
		*low = any ? MIN (*low, height) : height;
		*high = any ? MAX (*high, height) : height;
		any = TRUE;
	}
	return any;
}

static void
add_corner (Pane    *pane,
            gdouble  x,
            gdouble  y,
            gdouble  height)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		const gfloat is = (gfloat) (pane->u[k] * x + pane->v[k] * y + pane->out[k] * height);

		g_array_append_val (pane->corners, is);
	}
}

/* A piece of a crack, on both faces.  FALSE where the pane ends. */
static gboolean
add_line (Pane          *pane,
          const gdouble *a,
          const gdouble *b,
          gdouble        wide_a,
          gdouble        wide_b)
{
	gdouble low[2], high[2], side[2], length;
	guint   face;

	if (!find_faces (pane, a[0], a[1], &low[0], &high[0]) || !find_faces (pane, b[0], b[1], &low[1], &high[1]))
		return FALSE;
	side[0] = a[1] - b[1];
	side[1] = b[0] - a[0];
	length = sqrt (side[0] * side[0] + side[1] * side[1]);
	if (length < 1e-5)
		return TRUE;
	side[0] *= 0.5 / length;
	side[1] *= 0.5 / length;
	for (face = 0; face < 2; face++)
	{
		const gdouble at_a = face == 0 ? high[0] + LIFT : low[0] - LIFT, at_b = face == 0 ? high[1] + LIFT : low[1] - LIFT;
		const gdouble turn = face == 0 ? 1.0 : -1.0;
		const gdouble ax = side[0] * wide_a * turn, ay = side[1] * wide_a * turn, bx = side[0] * wide_b * turn, by = side[1] * wide_b * turn;

		add_corner (pane, a[0] - ax, a[1] - ay, at_a);
		add_corner (pane, b[0] - bx, b[1] - by, at_b);
		add_corner (pane, b[0] + bx, b[1] + by, at_b);
		add_corner (pane, a[0] - ax, a[1] - ay, at_a);
		add_corner (pane, b[0] + bx, b[1] + by, at_b);
		add_corner (pane, a[0] + ax, a[1] + ay, at_a);
	}
	return TRUE;
}

static void
add_web (Pane    *pane,
         gdouble  x,
         gdouble  y,
         gdouble  reach,
         gdouble  grown,
         guint32  luck)
{
	gdouble at[RAYS][STEPS + 1][2];
	guint   length[RAYS], i, k;

	for (i = 0; i < RAYS; i++)
	{
		const gdouble around = 2.0 * G_PI * ((gdouble) i + 0.7 * lucky (&luck)) / RAYS;
		const gdouble goes = reach * (0.35 + 0.65 * lucky (&luck)) * grown;
		gdouble       heading = around;

		at[i][0][0] = x;
		at[i][0][1] = y;
		length[i] = STEPS;
		for (k = 1; k <= STEPS; k++)
		{
			const gdouble step = reach / STEPS;

			/* drawn also where it does not get to, so that luck goes on alike */
			heading += 0.35 * (lucky (&luck) - 0.5);
			at[i][k][0] = at[i][k - 1][0] + step * cos (heading);
			at[i][k][1] = at[i][k - 1][1] + step * sin (heading);
			if (k > length[i])
				continue;
			if (step * (k - 1) > goes ||
			    !add_line (pane, at[i][k - 1], at[i][k], 0.0040 * (1.0 - 0.7 * (k - 1) / STEPS), 0.0040 * (1.0 - 0.7 * k / STEPS)))
				length[i] = k - 1;
		}
	}
	/* round it, from one crack to the next; closer together near the middle */
	for (k = 1; k <= RINGS; k++)
		for (i = 0; i < RAYS; i++)
		{
			const guint next = (i + 1) % RAYS, on = (guint) MIN (k * (k + 1) / 2, STEPS);

			if (lucky (&luck) < 0.12 * k || on > length[i] || on > length[next])
				continue;
			(void) add_line (pane, at[i][on], at[next][on], 0.0025, 0.0025);
		}
}

LrgMeshData *
_lrg_glass_cracks_make (const LrgMeshData *mesh,
                        gdouble            amount,
                        guint32            seed)
{
	Pane         pane;
	LrgMeshData *out = NULL;
	gsize        n_floats = 0;
	guint32      luck = seed * 2654435761u + 12345u;
	guint        i;

	if (!(amount > 0.0) || mesh == NULL)
		return NULL;
	memset (&pane, 0, sizeof pane);
	pane.at = lrg_mesh_data_get_positions (mesh, &n_floats);
	pane.index = lrg_mesh_data_get_indices (mesh, &pane.n_index);
	if (pane.at == NULL || pane.index == NULL || !find_plane (&pane))
		return NULL;
	if (luck == 0)
		luck = 1;
	pane.corners = g_array_new (FALSE, FALSE, sizeof (gfloat));
	for (i = 0; i < PLACES; i++)
	{
		const gdouble wide = pane.high[0] - pane.low[0], tall = pane.high[1] - pane.low[1];
		const gdouble x = pane.low[0] + wide * (i == 0 ? 0.15 + 0.2 * lucky (&luck) : i == 1 ? 0.6 + 0.25 * lucky (&luck) : 0.4 + 0.2 * lucky (&luck));
		const gdouble y = pane.low[1] + tall * (0.2 + 0.6 * lucky (&luck));
		/* one after the other */
		const gdouble grown = CLAMP (amount * PLACES * 0.6 - 0.4 * i, 0.0, 1.0);
		const guint32 own = (guint32) (lucky (&luck) * 4294967295.0) | 1u;

		if (grown > 0.0)
			add_web (&pane, x, y, 0.55 * MAX (wide, tall), grown, own);
	}
	if (pane.corners->len > 0)
		out = lrg_mesh_data_new_from_triangles ((const gfloat *) (gconstpointer) pane.corners->data, pane.corners->len, NULL, 0, NULL);
	g_array_unref (pane.corners);
	return out;
}
