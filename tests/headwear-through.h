/* headwear-through.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Whether a straight piece of hair goes through a mesh: its triangles, sorted into boxes.
 */

#pragma once

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define THROUGH_BOXES (32)

typedef struct
{
	const LrgMeshData *mesh;
	gfloat             lo[3], hi[3], size[3];
	GArray            *in[THROUGH_BOXES * THROUGH_BOXES * THROUGH_BOXES];
} Through;

static inline gint
through_box (const Through *self,
             gfloat         p,
             guint          k)
{
	return CLAMP ((gint) ((p - self->lo[k]) / self->size[k]), 0, THROUGH_BOXES - 1);
}

G_GNUC_UNUSED static void
through_init (Through           *self,
              const LrgMeshData *mesh)
{
	const gfloat  *p = lrg_mesh_data_get_positions (mesh, NULL);
	gsize          n = 0;
	const guint32 *f = lrg_mesh_data_get_indices (mesh, &n);
	guint32        t;
	guint          k;

	memset (self, 0, sizeof *self);
	self->mesh = mesh;
	(void) lrg_mesh_data_get_bounds (mesh, self->lo, self->hi);
	for (k = 0; k < 3; k++)
		self->size[k] = MAX ((self->hi[k] - self->lo[k]) / THROUGH_BOXES, 1e-6f);
	for (t = 0; t < n / 3; t++)
	{
		guint slot = 0;
		gint  a[3], b[3], x, y, z;

		/* hair goes past a strap as it likes */
		if (lrg_mesh_data_get_n_submeshes (mesh) > 0)
			(void) lrg_mesh_data_get_submesh (mesh, lrg_mesh_data_get_triangle_submesh (mesh, t), NULL, &slot, NULL, NULL);
		if (g_strcmp0 (lrg_mesh_data_get_material_slot_name (mesh, slot), LRG_GROOM_STRAP_SLOT) == 0)
			continue;
		for (k = 0; k < 3; k++)
		{
			const gfloat u = p[3 * f[3 * t] + k], v = p[3 * f[3 * t + 1] + k], w = p[3 * f[3 * t + 2] + k];

			a[k] = through_box (self, MIN (MIN (u, v), w), k);
			b[k] = through_box (self, MAX (MAX (u, v), w), k);
		}
		for (z = a[2]; z <= b[2]; z++)
			for (y = a[1]; y <= b[1]; y++)
				for (x = a[0]; x <= b[0]; x++)
				{
					GArray **box = &self->in[(z * THROUGH_BOXES + y) * THROUGH_BOXES + x];

					if (*box == NULL)
						*box = g_array_new (FALSE, FALSE, sizeof (guint32));
					g_array_append_val (*box, t);
				}
	}
}

G_GNUC_UNUSED static void
through_clear (Through *self)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (self->in); i++)
		g_clear_pointer (&self->in[i], g_array_unref);
}

static gboolean
through_triangle (const gfloat *v,
                  const gfloat *x,
                  const gfloat *y,
                  const gfloat *a,
                  const gdouble *d)
{
	gdouble e[3], g[3], s[3], c[3], q[3], det, u, w, r;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		e[k] = (gdouble) x[k] - v[k];
		g[k] = (gdouble) y[k] - v[k];
		s[k] = (gdouble) a[k] - v[k];
	}
	c[0] = d[1] * g[2] - d[2] * g[1];
	c[1] = d[2] * g[0] - d[0] * g[2];
	c[2] = d[0] * g[1] - d[1] * g[0];
	det = e[0] * c[0] + e[1] * c[1] + e[2] * c[2];
	if (fabs (det) < 1e-18)
		return FALSE;
	u = (s[0] * c[0] + s[1] * c[1] + s[2] * c[2]) / det;
	q[0] = s[1] * e[2] - s[2] * e[1];
	q[1] = s[2] * e[0] - s[0] * e[2];
	q[2] = s[0] * e[1] - s[1] * e[0];
	w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
	r = (g[0] * q[0] + g[1] * q[1] + g[2] * q[2]) / det;
	return u >= 0.0 && w >= 0.0 && u + w <= 1.0 && r >= 0.0 && r <= 1.0;
}

G_GNUC_UNUSED static gboolean
through_goes (const Through *self,
              const gfloat  *a,
              const gfloat  *b)
{
	const gfloat  *p = lrg_mesh_data_get_positions (self->mesh, NULL);
	const guint32 *f = lrg_mesh_data_get_indices (self->mesh, NULL);
	gdouble        d[3];
	gint           lo[3], hi[3], x, y, z;
	guint          k;

	for (k = 0; k < 3; k++)
	{
		if (MAX (a[k], b[k]) < self->lo[k] || MIN (a[k], b[k]) > self->hi[k])
			return FALSE;
		d[k] = (gdouble) b[k] - a[k];
		lo[k] = through_box (self, MIN (a[k], b[k]), k);
		hi[k] = through_box (self, MAX (a[k], b[k]), k);
	}
	for (z = lo[2]; z <= hi[2]; z++)
		for (y = lo[1]; y <= hi[1]; y++)
			for (x = lo[0]; x <= hi[0]; x++)
			{
				const GArray *box = self->in[(z * THROUGH_BOXES + y) * THROUGH_BOXES + x];

				for (k = 0; box != NULL && k < box->len; k++)
				{
					const guint32 t = g_array_index (box, guint32, k);

					if (through_triangle (p + 3 * f[3 * t], p + 3 * f[3 * t + 1], p + 3 * f[3 * t + 2], a, d))
						return TRUE;
				}
			}
	return FALSE;
}
