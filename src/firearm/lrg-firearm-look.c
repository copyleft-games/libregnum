/* lrg-firearm-look.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Only looks: nothing in here changes what happens.
 */

#include "config.h"

#include <math.h>

#include "lrg-firearm-look-private.h"
#include "../air/lrg-air-surface-component.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-material.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d.h"

#define THICK  (0.014f)      /* m of a streak: more than a bullet, for it blinds a little */
#define SEEN   (790.0)       /* K at which steel begins to be red in the shade */
#define CHANGE (4.0)         /* K that are worth a new colour */

struct _FirearmLook
{
	GPtrArray   *streaks;       /* LrgEntity3D, in the level */
	guint        used;
	GPtrArray   *bullets;       /* LrgEntity3D, in the level */
	guint        used_bullets;
	LrgEntity3D *glow;          /* below the gun */
	LrgMaterial *hot;
	gdouble      kelvin;        /* that the colour is for */
};

FirearmLook *
_lrg_firearm_look_new (void)
{
	FirearmLook *self = g_new0 (FirearmLook, 1);

	self->streaks = g_ptr_array_new_with_free_func (g_object_unref);
	self->bullets = g_ptr_array_new_with_free_func (g_object_unref);
	return self;
}

static void
take_away (LrgEntity3D *entity)
{
	LrgWorld3D *world = lrg_entity3d_get_world (entity);

	if (lrg_entity3d_get_parent (entity) != NULL)
		lrg_entity3d_remove_child (lrg_entity3d_get_parent (entity), entity);
	else if (world != NULL)
		lrg_world3d_remove_entity (world, entity);
}

void
_lrg_firearm_look_free (FirearmLook *self)
{
	if (self == NULL)
		return;
	g_ptr_array_foreach (self->streaks, (GFunc) (void (*) (void)) take_away, NULL);
	g_ptr_array_unref (self->streaks);
	g_ptr_array_foreach (self->bullets, (GFunc) (void (*) (void)) take_away, NULL);
	g_ptr_array_unref (self->bullets);
	if (self->glow != NULL)
		take_away (self->glow);
	g_clear_object (&self->glow);
	g_clear_object (&self->hot);
	g_free (self);
}

/* something round that shines by itself, 1 m long along Y and 1 m thick */
static LrgEntity3D *
make_shine (const gchar  *name,
            const gfloat *color,
            LrgMaterial **out_material)
{
	LrgEntity3D                        *entity = lrg_entity3d_new_with_name (name);
	g_autoptr(LrgMeshRendererComponent) mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CYLINDER);
	g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new (NULL);
	g_autoptr(LrgMaterial)              material = lrg_material_new ();

	g_object_set (mesh, "radius", 0.5f, "height", 1.0f, "cast-shadows", FALSE, NULL);
	lrg_material_set_shading_model (material, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_ADDITIVE);
	lrg_material_set_depth_write (material, FALSE);
	lrg_material_set_base_color (material, color[0], color[1], color[2], 1.0f);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	/* sound goes through it */
	lrg_air_surface_component_set_solid (surface, FALSE);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (surface));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (mesh));
	if (out_material != NULL)
		*out_material = g_steal_pointer (&material);
	return entity;
}

void
_lrg_firearm_look_begin (FirearmLook *self)
{
	self->used = self->used_bullets = 0;
}

void
_lrg_firearm_look_trace (FirearmLook  *self,
                         LrgWorld3D   *world,
                         const gfloat *from,
                         const gfloat *to)
{
	/* strontium burns red */
	static const gfloat red[3] = { 1.0f, 0.30f, 0.12f };
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	LrgEntity3D        *streak;
	gfloat              way[3], middle[3], turn[4], scale[3] = { THICK, 0.0f, THICK };
	guint               k;

	for (k = 0; k < 3; k++)
	{
		way[k] = to[k] - from[k];
		middle[k] = 0.5f * (from[k] + to[k]);
		scale[1] += way[k] * way[k];
	}
	scale[1] = sqrtf (scale[1]);
	if (!(scale[1] > 1e-3f))
		return;
	for (k = 0; k < 3; k++)
		way[k] /= scale[1];
	if (self->used == self->streaks->len)
	{
		streak = make_shine ("Tracer", red, NULL);
		g_ptr_array_add (self->streaks, streak);
		lrg_world3d_add_entity (world, streak);
	}
	streak = g_ptr_array_index (self->streaks, self->used++);
	{
		/* from standing up to along its way */
		gfloat       axis[3] = { up[1] * way[2], 0.0f, -up[1] * way[0] };
		const gfloat size = hypotf (axis[0], axis[2]);

		if (size > 1e-6f)
		{
			axis[0] /= size;
			axis[2] /= size;
		}
		else
			axis[0] = 1.0f;
		lrg_math3d_quat_from_axis_angle (axis, atan2f (size, way[1]), turn);
	}
	lrg_entity3d_set_position (streak, middle);
	lrg_entity3d_set_rotation (streak, turn);
	lrg_entity3d_set_scale (streak, scale);
	lrg_entity3d_set_visible (streak, TRUE);
}

void
_lrg_firearm_look_end (FirearmLook *self)
{
	guint i;

	for (i = self->used; i < self->streaks->len; i++)
		lrg_entity3d_set_visible (g_ptr_array_index (self->streaks, i), FALSE);
	for (i = self->used_bullets; i < self->bullets->len; i++)
		lrg_entity3d_set_visible (g_ptr_array_index (self->bullets, i), FALSE);
}

void
_lrg_firearm_look_bullet (FirearmLook  *self,
                          LrgWorld3D   *world,
                          LrgMeshData  *mesh,
                          LrgMaterial  *material,
                          gfloat        base,
                          const gfloat *at,
                          const gfloat *way)
{
	LrgEntity3D *bullet;
	gfloat       turn[4];
	/* from looking along -Z to along its way: round Z x way */
	gfloat       axis[3] = { way[1], -way[0], 0.0f };
	const gfloat size = hypotf (axis[0], axis[1]);

	if (self->used_bullets == self->bullets->len)
	{
		g_autoptr(LrgMeshRendererComponent) look = lrg_mesh_renderer_component_new_mesh_data (mesh);
		g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new (NULL);
		g_autoptr(LrgEntity3D)              shape = lrg_entity3d_new_with_name ("Shape");
		const gfloat                        back[3] = { 0.0f, 0.0f, base };

		bullet = lrg_entity3d_new_with_name ("Bullet");
		lrg_mesh_renderer_component_set_material (look, G_OBJECT (material));
		lrg_air_surface_component_set_solid (surface, FALSE);
		lrg_entity3d_add_component (shape, LRG_COMPONENT (look));
		lrg_entity3d_add_component (bullet, LRG_COMPONENT (surface));
		lrg_entity3d_set_position (shape, back);
		lrg_entity3d_add_child (bullet, shape);
		g_ptr_array_add (self->bullets, bullet);
		lrg_world3d_add_entity (world, bullet);
	}
	bullet = g_ptr_array_index (self->bullets, self->used_bullets++);
	if (size > 1e-6f)
	{
		axis[0] /= size;
		axis[1] /= size;
	}
	else
		axis[0] = 1.0f;
	lrg_math3d_quat_from_axis_angle (axis, atan2f (size, -way[2]), turn);
	lrg_entity3d_set_position (bullet, at);
	lrg_entity3d_set_rotation (bullet, turn);
	lrg_entity3d_set_visible (bullet, TRUE);
}

void
_lrg_firearm_look_color (gdouble  kelvin,
                         gfloat  *out)
{
	/* as smiths name it: 550 C faint red, 750 cherry, 900 orange, 1100 yellow.  By
	 * day the first of it is hardly seen: what is hot gets brighter much faster than hotter */
	const gdouble t = CLAMP ((kelvin - SEEN) / 600.0, 0.0, 1.0);

	out[0] = (gfloat) MIN (2.0 * t * t, 1.0);
	out[1] = (gfloat) (0.80 * t * t * t);
	out[2] = (gfloat) (0.35 * t * t * t * t);
}

void
_lrg_firearm_look_glow (FirearmLook         *self,
                        LrgEntity3D         *gun,
                        const gfloat        *breech,
                        const LrgBarrelSpec *barrel,
                        gdouble              kelvin)
{
	gfloat color[3];

	if (!(kelvin > SEEN) && self->glow == NULL)
		return;
	_lrg_firearm_look_color (kelvin, color);
	if (self->glow == NULL)
	{
		const gfloat across[3] = { 1.0f, 0.0f, 0.0f };
		/* the steel round the chamber takes the heat away: from a fifth of it on */
		const gfloat size[3] = { (gfloat) barrel->width + 0.0008f, 0.8f * (gfloat) barrel->length, (gfloat) barrel->width + 0.0008f };
		const gfloat at[3] = { breech[0], breech[1], breech[2] - 0.6f * (gfloat) barrel->length };
		gfloat       turn[4];

		self->glow = make_shine ("Hot barrel", color, &self->hot);
		lrg_math3d_quat_from_axis_angle (across, (gfloat) (0.5 * G_PI), turn);
		lrg_entity3d_set_position (self->glow, at);
		lrg_entity3d_set_rotation (self->glow, turn);
		lrg_entity3d_set_scale (self->glow, size);
		lrg_entity3d_add_child (gun, self->glow);
	}
	else if (fabs (kelvin - self->kelvin) < CHANGE)
		return;
	self->kelvin = kelvin;
	lrg_material_set_base_color (self->hot, color[0], color[1], color[2], 1.0f);
	lrg_entity3d_set_visible (self->glow, kelvin > SEEN);
}
