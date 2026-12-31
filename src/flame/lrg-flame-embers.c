/* lrg-flame-embers.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * They are light: they go with the gas that rises over the fire (McCaffrey 1979, his speeds), with
 * the wind and with eddies, cool within some seconds and are gone.  Only seen: whether
 * something catches fire far away is what LrgFireSystem says.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-surface-component.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "../graphics/lrg-material.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "lrg-flame-embers-private.h"

#define MOST   400u
#define HEATS  3u          /* white-yellow, orange, red */

typedef struct
{
	gfloat at[3];
	gfloat velocity[3];
	gfloat age;
	gfloat lasts;          /* s */
	gfloat size;           /* m */
	gfloat turn;           /* of its eddies */
	gfloat kilowatts;
	gfloat floor_;
} Ember;

struct _FlameEmbers
{
	GArray                   *all;
	guint64                   rng;
	gfloat                    time;
	LrgEntity3D              *looks[HEATS];
	LrgMeshRendererComponent *meshes[HEATS];
};

FlameEmbers *
_lrg_flame_embers_new (LrgEntity3D *parent)
{
	static const gfloat colors[HEATS][3] = { { 6.0f, 3.4f, 1.1f }, { 3.6f, 1.05f, 0.16f }, { 1.1f, 0.16f, 0.02f } };
	FlameEmbers *self = g_new0 (FlameEmbers, 1);
	guint        i;

	self->all = g_array_new (FALSE, FALSE, sizeof (Ember));
	self->rng = 0x656d62657273ull;
	for (i = 0; i < HEATS; i++)
	{
		g_autoptr(LrgMaterial)            material = lrg_material_new ();
		g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);

		lrg_material_set_shading_model (material, LRG_SHADING_MODEL_UNLIT);
		lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_ADDITIVE);
		lrg_material_set_depth_write (material, FALSE);
		lrg_material_set_double_sided (material, TRUE);
		lrg_material_set_base_color (material, MIN (colors[i][0], 1.0f), MIN (colors[i][1], 1.0f), MIN (colors[i][2], 1.0f), 1.0f);
		lrg_material_set_emission_color (material, colors[i][0], colors[i][1], colors[i][2]);
		self->looks[i] = lrg_entity3d_new_with_name ("Embers");
		self->meshes[i] = lrg_mesh_renderer_component_new ();
		g_object_set (self->meshes[i], "cast-shadows", FALSE, NULL);
		lrg_mesh_renderer_component_set_material (self->meshes[i], G_OBJECT (material));
		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (self->looks[i], LRG_COMPONENT (self->meshes[i]));
		lrg_entity3d_add_component (self->looks[i], LRG_COMPONENT (surface));
		lrg_entity3d_add_child (parent, self->looks[i]);
		lrg_entity3d_set_visible (self->looks[i], FALSE);
	}
	return self;
}

void
_lrg_flame_embers_free (FlameEmbers *self)
{
	guint i;

	if (self == NULL)
		return;
	for (i = 0; i < HEATS; i++)
	{
		g_clear_object (&self->meshes[i]);
		g_clear_object (&self->looks[i]);
	}
	g_array_unref (self->all);
	g_free (self);
}

static gfloat
luck (FlameEmbers *self)
{
	return (gfloat) lrg_dsp_rng_unit (&self->rng);
}

void
_lrg_flame_embers_throw (FlameEmbers  *self,
                         const gfloat *from,
                         gfloat        kilowatts,
                         gfloat        floor_,
                         guint         many)
{
	for (; many > 0 && self->all->len < MOST; many--)
	{
		const gfloat round = 6.2832f * luck (self);
		Ember        one;

		memcpy (one.at, from, sizeof one.at);
		one.velocity[0] = 0.5f * cosf (round) * luck (self);
		one.velocity[1] = 0.6f + 1.6f * luck (self);
		one.velocity[2] = 0.5f * sinf (round) * luck (self);
		one.age = 0.0f;
		one.lasts = 0.5f + 2.6f * luck (self) * luck (self);
		one.size = 0.0010f + 0.0022f * luck (self) * luck (self);
		one.turn = 6.2832f * luck (self);
		one.kilowatts = kilowatts;
		one.floor_ = floor_;
		g_array_append_val (self->all, one);
	}
}

/* a streak from where it is back to where it was, as two crossed leaves */
static void
add_streak (GArray       *points,
            GArray       *corners,
            const Ember  *one,
            gfloat        dt)
{
	static const guint32 two[12] = { 0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7 };
	const guint32        first = points->len / 3u;
	const gfloat         r = 0.5f * one->size;
	gfloat               back[3];
	guint                i, k;

	for (k = 0; k < 3; k++)
		back[k] = one->at[k] - 0.7f * dt * one->velocity[k];
	back[1] -= one->size;
	for (i = 0; i < 2u; i++)
	{
		const gfloat x = i == 0 ? r : 0.0f, z = i == 0 ? 0.0f : r;
		const gfloat leaf[12] = {
			one->at[0] - x, one->at[1], one->at[2] - z, one->at[0] + x, one->at[1], one->at[2] + z, back[0] - x, back[1], back[2] - z, back[0] + x, back[1], back[2] + z
		};

		g_array_append_vals (points, leaf, 12);
	}
	for (i = 0; i < 12u; i++)
	{
		const guint32 c = first + two[i];

		g_array_append_val (corners, c);
	}
}

void
_lrg_flame_embers_step (FlameEmbers  *self,
                        const gfloat *wind,
                        const gfloat *middle,
                        gfloat        dt)
{
	GArray *points[HEATS], *corners[HEATS];
	guint   i, k;

	self->time += dt;
	for (i = 0; i < HEATS; i++)
	{
		points[i] = g_array_new (FALSE, FALSE, sizeof (gfloat));
		corners[i] = g_array_new (FALSE, FALSE, sizeof (guint32));
	}
	for (i = self->all->len; i-- > 0u;)
	{
		Ember       *one = &g_array_index (self->all, Ember, i);
		const gfloat up = MAX (one->at[1] - one->floor_, 0.05f);
		const gfloat zq = up / powf (one->kilowatts, 0.4f);
		/* speed on the middle line, and how wide the plume is there */
		const gfloat rises = zq < 0.08f ? 6.8f * sqrtf (up) : zq < 0.2f ? 1.9f * powf (one->kilowatts, 0.2f) : 1.1f * powf (one->kilowatts, 0.2f) * powf (zq, -0.3333f);
		const gfloat wide = 0.12f + 0.13f * up;
		const gfloat blows = powf (CLAMP (up / 2.0f, 0.02f, 8.0f), 0.16f);
		/* the plume leans as the flames do */
		const gfloat lean = up / MAX (rises, 0.5f) * 0.7f;
		const gfloat off[2] = { one->at[0] - middle[0] - lean * wind[0], one->at[2] - middle[2] - lean * wind[2] };
		const gfloat in = expf (-(off[0] * off[0] + off[1] * off[1]) / (wide * wide));
		const gfloat follows = 1.0f - expf (-dt / (0.05f + 40.0f * one->size));
		const gfloat t = 5.0f * self->time;
		gfloat       air[3];
		gfloat       left;
		guint        heat;

		one->age += dt;
		left = 1.0f - one->age / one->lasts;
		if (!(left > 0.0f) || one->at[1] < one->floor_ - 0.05f)
		{
			g_array_remove_index_fast (self->all, i);
			continue;
		}
		air[0] = wind[0] * blows + 0.45f * rises * in * sinf (one->turn + t + 3.1f * up) + 0.25f * sinf (2.3f * one->turn + 1.7f * t);
		air[1] = rises * in * (0.75f + 0.25f * sinf (one->turn * 3.0f + 1.3f * t)) - 0.35f;
		air[2] = wind[2] * blows + 0.45f * rises * in * cosf (1.7f * one->turn + 1.2f * t + 2.7f * up) + 0.25f * cosf (one->turn + 1.9f * t);
		for (k = 0; k < 3; k++)
		{
			one->velocity[k] += (air[k] - one->velocity[k]) * follows;
			one->at[k] += one->velocity[k] * dt;
		}
		heat = left > 0.62f ? 0u : left > 0.22f ? 1u : 2u;
		add_streak (points[heat], corners[heat], one, dt);
	}
	for (i = 0; i < HEATS; i++)
	{
		lrg_entity3d_set_visible (self->looks[i], corners[i]->len > 0);
		if (corners[i]->len > 0)
		{
			g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) points[i]->data, points[i]->len, (const guint32 *) (gpointer) corners[i]->data,
			                                                                corners[i]->len, NULL);

			if (mesh != NULL)
				lrg_mesh_renderer_component_set_mesh_data (self->meshes[i], mesh);
		}
		g_array_unref (points[i]);
		g_array_unref (corners[i]);
	}
}

guint
_lrg_flame_embers_count (FlameEmbers *self)
{
	return self->all->len;
}
