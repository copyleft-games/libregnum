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
#define SHELLS  (12u)       /* of a flash, inside each other */
#define SHELL_UP (12u)
#define SHELL_ROUND (20u)
#define JETS    (150u)      /* of water in a splash */
#define BUBBLES (0.012)     /* m between the bubbles of a wake */
#define MOST    (400u)      /* bubbles of one wake */
#define RISES   (0.25)      /* m/s of bubbles of some millimetres (Clift, Grace and Weber 1978) */
#define FALLS   (9.81)      /* m/s2 */

typedef enum
{
	BURST_FLASH,
	BURST_SPLASH,
	BURST_WAKE
} BurstKind;

typedef struct
{
	gfloat at[3];
	gfloat size;       /* m */
	gfloat fast;       /* m/s upwards */
	gfloat sways;      /* radians */
} Bubble;

struct _AirGunBurst
{
	BurstKind                 kind;
	GArray                   *bubbles;     /* Bubble */
	LrgMeshRendererComponent *foam;
	gfloat                    surface;     /* m, height of the liquid */
	gfloat                    up;          /* m/s that a splash begins with */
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

/* A flash has no edge: uneven shells inside each other, each of which adds a little, so that
 * the middle is white and the rim is thin.  1 m across. */
static LrgMeshData *
make_flash (guint32 luck)
{
	const guint         n = SHELLS * (SHELL_UP + 1u) * SHELL_ROUND;
	g_autofree gfloat  *points = g_new (gfloat, n * 3u);
	g_autofree guint32 *corners = g_new (guint32, SHELLS * SHELL_UP * SHELL_ROUND * 6u);
	guint               shell, i, k, at = 0;

	for (shell = 0; shell < SHELLS; shell++)
	{
		const guint32 first = shell * (SHELL_UP + 1u) * SHELL_ROUND;
		const gfloat  r = 0.5f * powf ((gfloat) (shell + 1u) / (gfloat) SHELLS, 1.3f);

		for (i = 0; i <= SHELL_UP; i++)
			for (k = 0; k < SHELL_ROUND; k++)
			{
				const gfloat up = (gfloat) G_PI * (gfloat) i / (gfloat) SHELL_UP, round = 2.0f * (gfloat) G_PI * (gfloat) k / (gfloat) SHELL_ROUND;
				/* tongues, the longer the further out; a pole is one point */
				const guint32 which = i == 0 || i == SHELL_UP ? 0u : k;
				const gfloat own = r * (1.0f + (0.15f + 0.55f * r) * (lrg_hash_unit (lrg_hash_2d (luck + shell, i, 41 + which)) - 0.5f));
				gfloat      *point = points + 3u * (first + i * SHELL_ROUND + k);

				point[0] = own * sinf (up) * cosf (round);
				point[1] = own * cosf (up);
				point[2] = own * sinf (up) * sinf (round);
			}
		for (i = 0; i < SHELL_UP; i++)
			for (k = 0; k < SHELL_ROUND; k++)
			{
				const guint32 a = first + i * SHELL_ROUND + k, b = first + i * SHELL_ROUND + (k + 1u) % SHELL_ROUND;
				const guint32 six[6] = { a, b, a + SHELL_ROUND, a + SHELL_ROUND, b, b + SHELL_ROUND };

				memcpy (corners + at, six, sizeof six);
				at += 6u;
			}
	}
	return lrg_mesh_data_new_from_triangles (points, n * 3u, corners, at, NULL);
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
	g_autoptr(LrgMeshRendererComponent) ball = NULL;
	g_autoptr(LrgMeshData)              flash = make_flash (luck);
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
	if (flash != NULL)
	{
		ball = lrg_mesh_renderer_component_new_mesh_data (flash);
		self->ball = add_look (self, ball, self->glow);
	}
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

static LrgMaterial *
make_foam (void)
{
	LrgMaterial *material = lrg_material_new ();

	lrg_material_set_base_color (material, 0.92f, 0.95f, 0.97f, 1.0f);
	lrg_material_set_roughness (material, 0.35f);
	lrg_material_set_metallic (material, 0.0f);
	lrg_material_set_double_sided (material, TRUE);
	return material;
}

/* an entity at the origin of the level that is only seen */
static AirGunBurst *
begin (LrgWorld3D  *world,
       BurstKind    kind,
       const gchar *name,
       gdouble      time,
       gdouble      lasts)
{
	AirGunBurst                      *self = g_new0 (AirGunBurst, 1);
	g_autoptr(LrgAirSurfaceComponent) surface = lrg_air_surface_component_new (NULL);

	g_set_weak_pointer (&self->world, world);
	self->kind = kind;
	self->begins = time;
	self->ends = time + lasts;
	self->entity = lrg_entity3d_new_with_name (name);
	lrg_air_surface_component_set_solid (surface, FALSE);
	lrg_entity3d_add_component (self->entity, LRG_COMPONENT (surface));
	self->shine = make_foam ();
	return self;
}

/* jets of water that go up in a narrow crown, 1 m high: drops at their ends, thin below */
static LrgMeshData *
make_crown (guint32 luck)
{
	g_autofree gfloat  *points = g_new (gfloat, JETS * 12u);
	g_autofree guint32 *corners = g_new (guint32, JETS * 6u);
	guint               i, k;

	for (i = 0; i < JETS; i++)
	{
		const gfloat  round = 2.0f * (gfloat) G_PI * lrg_hash_unit (lrg_hash_2d (luck, i, 21));
		/* most of it close to the middle, a few far out */
		const gfloat  lean = 0.04f + 0.45f * powf (lrg_hash_unit (lrg_hash_2d (luck, i, 22)), 2.2f);
		const gfloat  high = (0.25f + 0.75f * lrg_hash_unit (lrg_hash_2d (luck, i, 23))) * (1.0f - 0.9f * lean);
		const gfloat  low = high * (0.45f + 0.45f * lrg_hash_unit (lrg_hash_2d (luck, i, 24)));
		const gfloat  wide = 0.004f + 0.010f * lrg_hash_unit (lrg_hash_2d (luck, i, 25));
		const gfloat  way[3] = { lean * cosf (round), 1.0f, lean * sinf (round) };
		const gfloat  turn = 2.0f * (gfloat) G_PI * lrg_hash_unit (lrg_hash_2d (luck, i, 26));
		const gfloat  side[3] = { cosf (turn), 0.0f, sinf (turn) };
		const guint32 a = 4u * i;
		const guint32 two[6] = { a, a + 1u, a + 2u, a + 2u, a + 1u, a + 3u };

		for (k = 0; k < 3; k++)
		{
			points[12u * i + k] = low * way[k] - 0.3f * wide * side[k];
			points[12u * i + 3u + k] = low * way[k] + 0.3f * wide * side[k];
			points[12u * i + 6u + k] = high * way[k] - wide * side[k];
			points[12u * i + 9u + k] = high * way[k] + wide * side[k];
		}
		memcpy (corners + 6u * i, two, sizeof two);
	}
	return lrg_mesh_data_new_from_triangles (points, JETS * 12u, corners, JETS * 6u, NULL);
}

AirGunBurst *
_lrg_air_gun_splash_new (LrgWorld3D   *world,
                         const gfloat *at,
                         gdouble       energy,
                         guint32       luck,
                         gdouble       time)
{
	/* as high as films show it: some 60 cm for a pistol, 1.4 m for a rifle, 2.7 for .50 (guesses) */
	const gdouble                       high = MIN (0.045 * pow (MAX (energy, 1.0), 0.42), 10.0);
	const gdouble                       up = sqrt (2.0 * FALLS * high);
	AirGunBurst                        *self = begin (world, BURST_SPLASH, "Splash", time, 2.0 * up / FALLS);
	g_autoptr(LrgMeshData)              mesh = make_crown (luck);
	g_autoptr(LrgMeshRendererComponent) jets = NULL;

	self->up = (gfloat) up;
	lrg_entity3d_set_position (self->entity, at);
	if (mesh != NULL)
	{
		jets = lrg_mesh_renderer_component_new_mesh_data (mesh);
		self->sparks = add_look (self, jets, self->shine);
	}
	lrg_world3d_add_entity (world, self->entity);
	(void) _lrg_air_gun_burst_step (self, time);
	return self;
}

AirGunBurst *
_lrg_air_gun_wake_new (LrgWorld3D   *world,
                       const gfloat *from,
                       const gfloat *to,
                       gfloat        wide,
                       gfloat        surface,
                       guint32       luck,
                       gdouble       time)
{
	const gdouble length = sqrt ((gdouble) ((to[0] - from[0]) * (to[0] - from[0]) + (to[1] - from[1]) * (to[1] - from[1]) + (to[2] - from[2]) * (to[2] - from[2])));
	const guint   n = CLAMP ((guint) (length / BUBBLES), 1u, MOST);
	AirGunBurst  *self = begin (world, BURST_WAKE, "Wake", time, 1.0 + MAX ((gdouble) (surface - MIN (from[1], to[1])), 0.0) / (0.6 * RISES));
	guint         i, k;

	self->surface = surface;
	self->bubbles = g_array_sized_new (FALSE, FALSE, sizeof (Bubble), n);
	for (i = 0; i < n; i++)
	{
		const gfloat by = ((gfloat) i + lrg_hash_unit (lrg_hash_2d (luck, i, 31))) / (gfloat) n;
		Bubble       one;

		for (k = 0; k < 3; k++)
			one.at[k] = from[k] + by * (to[k] - from[k]) + wide * (lrg_hash_unit (lrg_hash_2d (luck, i, 32 + k)) - 0.5f);
		/* the hollow behind the bullet falls to bubbles, narrower to its end */
		one.size = (0.25f + 0.75f * lrg_hash_unit (lrg_hash_2d (luck, i, 36))) * 0.6f * wide * (1.0f - 0.6f * by);
		/* large ones rise faster */
		one.fast = (gfloat) RISES * (0.6f + 0.6f * lrg_hash_unit (lrg_hash_2d (luck, i, 37)));
		one.sways = 6.28f * lrg_hash_unit (lrg_hash_2d (luck, i, 38));
		g_array_append_val (self->bubbles, one);
	}
	self->foam = lrg_mesh_renderer_component_new ();
	self->ball = add_look (self, self->foam, self->shine);
	lrg_world3d_add_entity (world, self->entity);
	(void) _lrg_air_gun_burst_step (self, time);
	return self;
}

/* all bubbles that are under water still, eight faces each */
static void
draw_wake (AirGunBurst *self,
           gdouble      age)
{
	g_autoptr(GArray)      points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)      corners = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(LrgMeshData) mesh = NULL;
	guint                  i, k;

	for (i = 0; i < self->bubbles->len; i++)
	{
		static const guint32 faces[24] = { 0, 2, 4, 2, 1, 4, 1, 3, 4, 3, 0, 4, 2, 0, 5, 1, 2, 5, 3, 1, 5, 0, 3, 5 };
		const Bubble        *one = &g_array_index (self->bubbles, Bubble, i);
		/* they are there at once, and then they wobble upwards */
		const gfloat         y = one->at[1] + one->fast * (gfloat) MAX (age - 0.02, 0.0);
		const gfloat         x = one->at[0] + 0.004f * sinf (one->sways + 14.0f * (gfloat) age), z = one->at[2] + 0.004f * cosf (one->sways + 11.0f * (gfloat) age);
		const gfloat         r = 0.5f * one->size;
		const gfloat         six[18] = { x - r, y, z, x + r, y, z, x, y, z + r, x, y, z - r, x, y + 0.8f * r, z, x, y - 0.8f * r, z };
		const guint32        first = points->len / 3u;

		if (y > self->surface)
			continue;
		g_array_append_vals (points, six, 18);
		for (k = 0; k < 24u; k++)
		{
			const guint32 c = first + faces[k];

			g_array_append_val (corners, c);
		}
	}
	lrg_entity3d_set_visible (self->ball, corners->len > 0);
	if (corners->len == 0)
		return;
	mesh = lrg_mesh_data_new_from_triangles ((const gfloat *) (gpointer) points->data, points->len, (const guint32 *) (gpointer) corners->data, corners->len, NULL);
	if (mesh == NULL)
		return;
	lrg_mesh_data_compute_normals (mesh, 180.0f);
	lrg_mesh_renderer_component_set_mesh_data (self->foam, mesh);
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
	if (self->kind == BURST_WAKE)
	{
		draw_wake (self, age);
		return TRUE;
	}
	if (self->kind == BURST_SPLASH)
	{
		/* thrown up, and it falls back */
		const gfloat high = MAX ((gfloat) ((gdouble) self->up * age - 0.5 * FALLS * age * age), 0.01f);
		const gfloat most = self->up * self->up / (2.0f * (gfloat) FALLS);

		scale[1] = high;
		scale[0] = scale[2] = most * (0.35f + 0.65f * (gfloat) MIN (age * FALLS / (gdouble) self->up, 1.5));
		if (self->sparks != NULL)
			lrg_entity3d_set_scale (self->sparks, scale);
		return TRUE;
	}
	/* there at once, and out within some hundredths */
	bright = (gfloat) exp (-age / BRIGHT);
	wide = self->size * (0.45f + 0.55f * (gfloat) (1.0 - exp (-age / 0.004)));
	lrg_light_component_set_intensity (self->light, self->bright * bright);
	scale[0] = scale[1] = scale[2] = wide;
	if (self->ball != NULL)
	{
		lrg_entity3d_set_scale (self->ball, scale);
		lrg_entity3d_set_visible (self->ball, bright > 0.02f);
	}
	/* one shell of many, and each is seen twice */
	lrg_material_set_base_color (self->glow, 0.13f * bright, 0.095f * bright, 0.055f * bright * bright, 1.0f);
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
	g_clear_object (&self->foam);
	g_clear_pointer (&self->bubbles, g_array_unref);
	g_free (self);
}
