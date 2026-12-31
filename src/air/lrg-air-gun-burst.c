/* lrg-air-gun-burst.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What burns in a bullet is some tenths of a gram: a white flash for some milliseconds, and
 * sparks that fly a metre.  Its heat goes to the fire of the level, which decides whether
 * anything there catches.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../destruction/lrg-fire-component.h"
#include "../graphics/lrg-hash-noise-private.h"
#include "../graphics/lrg-material.h"
#include "../world3d/components/lrg-light-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "lrg-air-charge-component.h"
#include "lrg-air-gun-burst-private.h"
#include "lrg-air-surface-component.h"

#define TNT     (4.6e6)     /* J/kg */
#define SPARKS  (70u)
#define BRIGHT  (0.012)     /* s that the flash is at its brightest: films of incendiary hits show one to three hundredths */
#define LASTS   (0.35)      /* s until the last spark is out */
#define HOT     (2800.0)    /* K of burning magnesium and its oxides */

struct _AirGunBurst
{
	LrgWorld3D        *world;       /* weak */
	LrgEntity3D       *entity;
	LrgEntity3D       *ball;
	LrgEntity3D       *sparks;
	LrgLightComponent *light;
	LrgMaterial       *glow;
	LrgMaterial       *shine;
	gdouble            begins;
	gdouble            ends;
	gfloat             size;        /* m, of the flash */
	gfloat             bright;
};

/* thin streaks from the middle outwards, over the half that is in front: 1 m long */
static LrgMeshData *
make_sparks (guint32 luck)
{
	g_autofree gfloat  *points = g_new (gfloat, SPARKS * 12u);
	g_autofree guint32 *corners = g_new (guint32, SPARKS * 6u);
	guint               i, k;

	for (i = 0; i < SPARKS; i++)
	{
		const gfloat  round = 2.0f * (gfloat) G_PI * lrg_hash_unit (lrg_hash_2d (luck, i, 1));
		/* more to the sides than straight back */
		const gfloat  up = 0.08f + 0.85f * powf (lrg_hash_unit (lrg_hash_2d (luck, i, 2)), 1.4f);
		const gfloat  out = sqrtf (1.0f - up * up);
		const gfloat  way[3] = { out * cosf (round), up, out * sinf (round) };
		const gfloat  side[3] = { -sinf (round), 0.0f, cosf (round) };
		const gfloat  far = 0.35f + 0.65f * lrg_hash_unit (lrg_hash_2d (luck, i, 3));
		const gfloat  near = far * (0.55f + 0.3f * lrg_hash_unit (lrg_hash_2d (luck, i, 4)));
		const gfloat  wide = 0.0035f + 0.004f * lrg_hash_unit (lrg_hash_2d (luck, i, 5));
		const guint32 a = 4u * i;
		const guint32 two[6] = { a, a + 1u, a + 2u, a + 2u, a + 1u, a + 3u };

		for (k = 0; k < 3; k++)
		{
			points[12u * i + k] = near * way[k] - 0.2f * wide * side[k];
			points[12u * i + 3u + k] = near * way[k] + 0.2f * wide * side[k];
			points[12u * i + 6u + k] = far * way[k] - wide * side[k];
			points[12u * i + 9u + k] = far * way[k] + wide * side[k];
		}
		memcpy (corners + 6u * i, two, sizeof two);
	}
	return lrg_mesh_data_new_from_triangles (points, SPARKS * 12u, corners, SPARKS * 6u, NULL);
}

static LrgMaterial *
make_glow (gfloat r,
           gfloat g,
           gfloat b)
{
	LrgMaterial *material = lrg_material_new ();

	lrg_material_set_shading_model (material, LRG_SHADING_MODEL_UNLIT);
	lrg_material_set_blend_mode (material, LRG_MATERIAL_BLEND_ADDITIVE);
	lrg_material_set_depth_write (material, FALSE);
	lrg_material_set_double_sided (material, TRUE);
	lrg_material_set_base_color (material, r, g, b, 1.0f);
	return material;
}

static LrgEntity3D *
add_look (AirGunBurst              *self,
          LrgMeshRendererComponent *mesh,
          LrgMaterial              *material)
{
	LrgEntity3D *look = lrg_entity3d_new ();

	g_object_set (mesh, "cast-shadows", FALSE, NULL);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (material));
	lrg_entity3d_add_component (look, LRG_COMPONENT (mesh));
	lrg_entity3d_add_child (self->entity, look);
	return look;
}

AirGunBurst *
_lrg_air_gun_burst_new (LrgWorld3D   *world,
                        const gfloat *at,
                        const gfloat *normal,
                        gdouble       heat,
                        gdouble       blast,
                        guint32       luck,
                        gdouble       time)
{
	AirGunBurst                        *self = g_new0 (AirGunBurst, 1);
	g_autoptr(LrgAirSurfaceComponent)   surface = lrg_air_surface_component_new (NULL);
	g_autoptr(LrgMeshRendererComponent) ball = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_UV_SPHERE);
	g_autoptr(LrgMeshRendererComponent) streaks = NULL;
	g_autoptr(LrgMeshData)              mesh = make_sparks (luck);
	LrgFireSystem                      *fire = lrg_fire_component_find (world);
	const gdouble                       all = heat + blast;
	gfloat                              turn[4];
	/* from up to the normal */
	gfloat                              axis[3] = { normal[2], 0.0f, -normal[0] };
	const gfloat                        size = hypotf (axis[0], axis[2]);

	g_set_weak_pointer (&self->world, world);
	self->begins = time;
	self->ends = time + LASTS;
	/* the third root of what is set free: a gram of it makes a ball of some 25 cm */
	self->size = (gfloat) (0.0058 * cbrt (all));
	self->bright = (gfloat) MIN (0.10 * sqrt (all), 60.0);
	if (size > 1e-6f)
	{
		axis[0] /= size;
		axis[2] /= size;
	}
	else
		axis[0] = 1.0f;
	lrg_math3d_quat_from_axis_angle (axis, atan2f (size, normal[1]), turn);

	self->entity = lrg_entity3d_new_with_name ("Burst");
	lrg_entity3d_set_position (self->entity, at);
	lrg_entity3d_set_rotation (self->entity, turn);
	lrg_air_surface_component_set_solid (surface, FALSE);
	lrg_entity3d_add_component (self->entity, LRG_COMPONENT (surface));
	self->light = lrg_light_component_new_with_kind (LRG_LIGHT3D_POINT);
	lrg_light_component_set_color (self->light, 1.0f, 0.86f, 0.66f);
	lrg_light_component_set_range (self->light, 12.0f);
	lrg_light_component_set_cast_shadows (self->light, FALSE);
	lrg_light_component_set_intensity (self->light, self->bright);
	lrg_entity3d_add_component (self->entity, LRG_COMPONENT (self->light));
	self->glow = make_glow (1.0f, 0.9f, 0.7f);
	self->shine = make_glow (1.0f, 0.72f, 0.36f);
	g_object_set (ball, "radius", 0.5f, NULL);
	self->ball = add_look (self, ball, self->glow);
	if (mesh != NULL)
	{
		streaks = lrg_mesh_renderer_component_new_mesh_data (mesh);
		self->sparks = add_look (self, streaks, self->shine);
	}
	if (blast > 0.0)
	{
		g_autoptr(LrgAirChargeComponent) charge = lrg_air_charge_component_new (CLAMP (blast / TNT, 1e-6, 1e3), "tnt");

		g_object_set (charge, "on-ground", FALSE, NULL);
		lrg_entity3d_add_component (self->entity, LRG_COMPONENT (charge));
		(void) lrg_air_charge_component_detonate (charge, 0.0);
	}
	lrg_world3d_add_entity (world, self->entity);
	if (fire != NULL && heat > 0.0)
	{
		const gdouble place[3] = { at[0], at[1], at[2] };

		(void) lrg_fire_system_ignite (fire, place, 0.4 * (gdouble) self->size, HOT);
	}
	(void) _lrg_air_gun_burst_step (self, time);
	return self;
}

gboolean
_lrg_air_gun_burst_step (AirGunBurst *self,
                         gdouble      time)
{
	/* a bullet that is there at once hits later than the step that it is worked out in */
	const gdouble age = MAX (time - self->begins, 0.0);
	gfloat        bright, wide, far, scale[3];

	if (self->world == NULL || !(time <= self->ends))
		return FALSE;
	/* there at once, and out within some hundredths */
	bright = (gfloat) exp (-age / BRIGHT);
	wide = self->size * (0.45f + 0.55f * (gfloat) (1.0 - exp (-age / 0.004)));
	lrg_light_component_set_intensity (self->light, self->bright * bright);
	scale[0] = scale[1] = scale[2] = wide;
	lrg_entity3d_set_scale (self->ball, scale);
	lrg_entity3d_set_visible (self->ball, bright > 0.02f);
	lrg_material_set_base_color (self->glow, bright, 0.9f * bright, 0.7f * bright * bright, 1.0f);
	if (self->sparks != NULL)
	{
		const gfloat dies = (gfloat) MAX (1.0 - age / LASTS, 0.0);

		/* fast at first: air slows what is as light as that */
		far = 6.0f * self->size * (gfloat) (1.0 - exp (-age / 0.06)) + 0.3f * self->size;
		scale[0] = scale[1] = scale[2] = far;
		lrg_entity3d_set_scale (self->sparks, scale);
		lrg_material_set_base_color (self->shine, dies, 0.72f * dies * dies, 0.36f * dies * dies * dies, 1.0f);
	}
	return TRUE;
}

void
_lrg_air_gun_burst_free (AirGunBurst *self)
{
	if (self == NULL)
		return;
	if (self->world != NULL && lrg_entity3d_get_world (self->entity) == self->world)
		lrg_world3d_remove_entity (self->world, self->entity);
	g_clear_weak_pointer (&self->world);
	g_clear_object (&self->entity);
	g_clear_object (&self->ball);
	g_clear_object (&self->sparks);
	g_clear_object (&self->light);
	g_clear_object (&self->glow);
	g_clear_object (&self->shine);
	g_free (self);
}
