/* lrg-path-tracer-liquid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquids of LrgLiquidParticles in the path tracer: a mesh for each that keeps
 * apart, and what differs from place to place in them as a cloud.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-path-tracer-liquid.h"
#include "lrg-path-tracer-private.h"
#include "../liquid/lrg-liquid-component-private.h"

static gfloat
to_display (gfloat x)
{
	return powf (CLAMP (x, 0.0f, 1.0f), 1.0f / 2.2f);
}

void
lrg_liquid_setup_material (const LrgLiquid *self,
                           LrgMaterial     *material)
{
	const gfloat *a;
	gfloat        most;
	gfloat        least;

	g_return_if_fail (self != NULL);
	g_return_if_fail (LRG_IS_MATERIAL (material));
	a = self->absorption;
	most = MAX (MAX (a[0], a[1]), a[2]);
	least = MIN (MIN (a[0], a[1]), a[2]);
	lrg_material_set_ior (material, CLAMP (self->refraction, 1.01f, 3.0f));
	lrg_material_set_roughness (material, 0.0f);
	if (self->temperature > 800.0f)
	{
		gfloat glow[3];
		guint  k;

		lrg_liquid_get_glow (self->temperature, glow);
		for (k = 0; k < 3; k++)
			glow[k] = to_display (glow[k] * self->emissivity);
		lrg_material_set_emission_color (material, glow[0], glow[1], glow[2]);
		lrg_material_set_emission_strength (material, 1.0f);
	}
	/* half a centimetre and nothing comes through in any colour */
	if (self->family == LRG_LIQUID_FAMILY_METAL || least > 200.0f)
	{
		lrg_material_set_base_color (material, self->color[0], self->color[1], self->color[2], 1.0f);
		lrg_material_set_metallic (material, self->family == LRG_LIQUID_FAMILY_METAL ? 1.0f : 0.0f);
		lrg_material_set_transmission (material, 0.0f);
		lrg_material_set_roughness (material, self->family == LRG_LIQUID_FAMILY_METAL ? 0.02f : 0.12f);
		return;
	}
	lrg_material_set_base_color (material, 1.0f, 1.0f, 1.0f, 1.0f);
	lrg_material_set_metallic (material, 0.0f);
	lrg_material_set_transmission (material, 1.0f);
	if (most > 0.0f)
	{
		/* the colour that is left after a way on which most of the one it takes
		 * most is gone */
		const gfloat way = 2.0f / most;

		lrg_material_set_attenuation_color (material, to_display (expf (-a[0] * way)), to_display (expf (-a[1] * way)), to_display (expf (-a[2] * way)));
		lrg_material_set_attenuation_distance (material, way);
	}
}

/* What a particle with such a load takes from light, and its colour. */
static void
look_of (LrgLiquidParticles *particles,
         const gfloat       *load,
         gfloat             *out_absorption,
         gfloat             *out_color)
{
	gfloat all = 0.0f;
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
		out_absorption[k] = out_color[k] = 0.0f;
	for (i = 0; i < LRG_LIQUID_PARTICLES_MAX_LIQUIDS + LRG_LIQUID_PARTICLES_MAX_MATTERS; i++)
	{
		const gboolean         fluid = i < LRG_LIQUID_PARTICLES_MAX_LIQUIDS;
		const LrgLiquid       *l = fluid ? lrg_liquid_particles_get_liquid (particles, i) : NULL;
		const LrgLiquidMatter *m = fluid ? NULL : lrg_liquid_particles_get_matter (particles, i - LRG_LIQUID_PARTICLES_MAX_LIQUIDS);
		const gfloat          *a = l != NULL ? l->absorption : m != NULL ? m->absorption : NULL;
		const gfloat          *c = l != NULL ? l->color : m != NULL ? m->color : NULL;
		gfloat                 w;

		if (a == NULL || !(load[i] > 0.0f))
			continue;
		w = load[i] * (a[0] + a[1] + a[2] + 1e-3f);
		for (k = 0; k < 3; k++)
		{
			out_absorption[k] += load[i] * a[k];
			out_color[k] += w * c[k];
		}
		all += w;
	}
	for (k = 0; k < 3 && all > 0.0f; k++)
		out_color[k] /= all;
}

/* What is in the liquid beyond its own colour, as a cloud in cells. */
static void
add_cloud (LrgPathTracer      *self,
           LrgLiquidParticles *particles,
           const gfloat       *q,
           const gfloat       *loads,
           guint               n)
{
	const gfloat h = lrg_liquid_particles_get_cell_size (particles);
	PtSmoke     *s = g_atomic_rc_box_new0 (PtSmoke);
	gfloat       hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gdouble      tint[3] = { 0.0, 0.0, 0.0 };
	gdouble      all = 0.0;
	gsize        total;
	gsize        c;
	guint        i;
	guint        k;

	s->lo[0] = s->lo[1] = s->lo[2] = G_MAXFLOAT;
	for (i = 0; i < n; i += 8)
		for (k = 0; k < 3; k++)
		{
			s->lo[k] = MIN (s->lo[k], q[i + k]);
			hi[k] = MAX (hi[k], q[i + k]);
		}
	for (k = 0; k < 3; k++)
	{
		s->lo[k] -= h;
		s->n[k] = (gint) ((hi[k] - s->lo[k]) / h) + 2;
	}
	s->h = h;
	s->within = TRUE;
	total = (gsize) s->n[0] * (gsize) s->n[1] * (gsize) s->n[2];
	s->cells = g_new0 (gfloat, total * 4);
	for (i = 0; i < n; i += 8)
	{
		const LrgLiquid *own = lrg_liquid_particles_get_liquid (particles, 0);
		const gint       x = (gint) ((q[i] - s->lo[0]) / h);
		const gint       y = (gint) ((q[i + 1] - s->lo[1]) / h);
		const gint       z = (gint) ((q[i + 2] - s->lo[2]) / h);
		gfloat           a[3];
		gfloat           color[3];
		gfloat           more = 0.0f;

		look_of (particles, &loads[i], a, color);
		for (k = 0; k < 3; k++)
			more += MAX (a[k] - own->absorption[k], 0.0f) / 3.0f;
		c = (gsize) x + (gsize) s->n[0] * ((gsize) y + (gsize) s->n[1] * (gsize) z);
		s->cells[c * 4] += more / LRG_LIQUID_PARTICLES_PER_CELL;
		for (k = 0; k < 3; k++)
			tint[k] += (gdouble) more * powf (MAX (color[k], 0.0f), 2.2f);
		all += more;
	}
	for (c = 0; c < total; c++)
	{
		/* no light finds its way through a cell of more than this */
		s->cells[c * 4] = MIN (s->cells[c * 4], 8.0f / h);
		s->most = MAX (s->most, s->cells[c * 4]);
	}
	for (k = 0; k < 3 && all > 0.0; k++)
		s->tint[k] = (gfloat) CLAMP (tint[k] / all, 0.0, 0.98);
	_lrg_path_tracer_take_smoke (self, s);
}

guint
lrg_path_tracer_add_liquid (LrgPathTracer      *self,
                            LrgLiquidParticles *particles)
{
	g_autofree gfloat *q = NULL;
	const gfloat      *loads;
	guint              n;
	guint              m = 0;
	guint              made = 0;
	guint              i;

	g_return_val_if_fail (LRG_IS_PATH_TRACER (self), 0);
	g_return_val_if_fail (LRG_IS_LIQUID_PARTICLES (particles), 0);
	{
		const gfloat *now = lrg_liquid_particles_read (particles, &n);

		if (n == 0)
			return 0;
		q = g_memdup2 (now, sizeof (gfloat) * n);
	}
	loads = lrg_liquid_particles_read_loads (particles, &m);
	for (i = 0; i < LRG_LIQUID_PARTICLES_MAX_LIQUIDS; i++)
	{
		const LrgLiquid       *liquid = lrg_liquid_particles_get_liquid (particles, i);
		g_autoptr(LrgMeshData) mesh = NULL;
		g_autoptr(LrgMaterial) material = NULL;
		LrgLiquid              look;
		guint                  k;

		if (liquid == NULL)
			break;
		/* those that blend are one body, that of the first of them */
		for (k = 0; k < i && !lrg_liquid_mixes_with (liquid, lrg_liquid_particles_get_liquid (particles, k)); k++)
			;
		if (k < i)
			continue;
		mesh = _lrg_liquid_particles_create_body (particles, i);
		if (mesh == NULL)
			continue;
		look = *liquid;
		if (loads != NULL && m == n)
		{
			gdouble t = 0.0;
			guint   count = 0;

			/* as hot as it is where it is seen is more than one material can
			 * say: as it is on average */
			for (k = 0; k < n; k += 8)
				if (lrg_liquid_mixes_with (liquid, lrg_liquid_particles_get_liquid (particles, (guint) q[k + 3])))
				{
					t += loads[k + 7];
					count++;
				}
			if (count > 0)
				look.temperature = (gfloat) (t / count);
		}
		material = lrg_material_new ();
		lrg_liquid_setup_material (&look, material);
		lrg_path_tracer_add_instance (self, lrg_path_tracer_add_mesh (self, mesh), G_OBJECT (material), NULL, NULL);
		made++;
	}
	if (loads != NULL && m == n && (lrg_liquid_particles_get_matter (particles, 0) != NULL || made < lrg_liquid_particles_get_n_liquids (particles)))
		add_cloud (self, particles, q, loads, n);
	return made;
}
