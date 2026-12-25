/* lrg-air-follow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Things that follow the air of LrgAirFlow.  Their own units differ: this file
 * is where metres per second become the bend of a tree or the sway of hair.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-flow-private.h"
#include "lrg-air-follow.h"
#include "../graphics/lrg-billboard-batch.h"
#include "../graphics/lrg-grass-field.h"
#include "../graphics/lrg-foliage.h"
#include "../graphics/lrg-wind-private.h"
#include "../groom/lrg-groom-component.h"
#include "../landscape/lrg-landscape-component.h"
#include "../landscape/lrg-landscape-private.h"
#include "../particles/lrg-gpu-particles.h"
#include "../particles/lrg-particle-system.h"
#include "../physics/lrg-cloth.h"
#include "../voxel/lrg-voxel-weather-fx.h"
#include "../weather/lrg-cloud-layer.h"
#include "../weather/lrg-weather.h"
#include "../weather/lrg-weather-manager.h"
#include "../weather/lrg-wet-weather.h"
#include "../world3d/lrg-entity3d.h"
#include "../graphics/lrg-terrain-asset.h"
#include "../lighting/lrg-environment.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-foliage-component.h"
#include "../world3d/components/lrg-particle-component.h"
#include "../world3d/components/lrg-terrain-component.h"
#include "../world3d/components/lrg-water-component.h"

#define CLOUDS 1000.0f           /* m */

typedef struct
{
	GWeakRef  object;
	gpointer  key;               /* its address, in the table */
	guint     index;             /* in the list */
	gboolean  of_level;          /* led because a component of the level says so */
	gboolean  has_point;
	gfloat    point[3];
	gfloat    strength;
	gfloat    before[5];         /* the wind it had */
	guint     pass;              /* the last look through the level that met it */
	gchar    *text;              /* likewise, of a landscape */
	GObject  *force;             /* of particles */
	gpointer  cloth;             /* that has the wind, not a reference */
	gfloat    now[3];            /* smoothed, for things that bend slowly */
	guint     count;             /* systems of particles that have the force */
	GObject  *effect;            /* that they are of */
} Follower;

static void
follower_free (gpointer data)
{
	Follower *f = data;

	g_weak_ref_clear (&f->object);
	g_clear_object (&f->force);
	g_clear_object (&f->effect);
	g_free (f->text);
	g_free (f);
}

typedef struct
{
	GPtrArray  *list;            /* of Follower, owns them */
	GHashTable *table;           /* address of the object to Follower */
	guint       pass;
} Followers;

static void
followers_free (gpointer data)
{
	Followers *all = data;

	g_hash_table_unref (all->table);
	g_ptr_array_unref (all->list);
	g_free (all);
}

static Followers *
followers_of (LrgAirFlow *flow)
{
	static GQuark quark = 0;
	Followers    *all;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-air-followers");
	all = g_object_get_qdata (G_OBJECT (flow), quark);
	if (all == NULL)
	{
		all = g_new0 (Followers, 1);
		all->list = g_ptr_array_new_with_free_func (follower_free);
		all->table = g_hash_table_new (NULL, NULL);
		g_object_set_qdata_full (G_OBJECT (flow), quark, all, followers_free);
	}
	return all;
}

static void
forget (Followers *all,
        Follower  *f)
{
	const guint index = f->index;

	if (g_hash_table_lookup (all->table, f->key) == f)
		g_hash_table_remove (all->table, f->key);
	g_ptr_array_remove_index_fast (all->list, index);
	if (index < all->list->len)
		((Follower *) g_ptr_array_index (all->list, index))->index = index;
}

/* The follower that @object is.  One that is gone may have left its address to
 * another. */
static Follower *
find_follower (Followers *all,
               GObject   *object)
{
	Follower          *f = g_hash_table_lookup (all->table, object);
	g_autoptr(GObject) there = f != NULL ? g_weak_ref_get (&f->object) : NULL;

	return there == object ? f : NULL;
}

/* ==========================================================================
 * Particles
 * ========================================================================== */

struct _LrgAirParticleForce
{
	LrgParticleForce  parent_instance;

	GWeakRef          flow;
	LrgAirState      *state;
	gfloat            response;
	gfloat            strength;
};

G_DEFINE_FINAL_TYPE (LrgAirParticleForce, lrg_air_particle_force, LRG_TYPE_PARTICLE_FORCE)

static void
lrg_air_particle_force_update (LrgParticleForce *force,
                               gfloat            delta_time)
{
	LrgAirParticleForce *self = LRG_AIR_PARTICLE_FORCE (force);
	g_autoptr(LrgAirFlow) flow = g_weak_ref_get (&self->flow);

	g_clear_pointer (&self->state, lrg_air_state_unref);
	if (flow != NULL)
		self->state = lrg_air_flow_ref_state (flow);
}

static void
lrg_air_particle_force_apply (LrgParticleForce *force,
                              LrgParticle      *particle,
                              gfloat            delta_time)
{
	LrgAirParticleForce *self = LRG_AIR_PARTICLE_FORCE (force);
	const gfloat         at[3] = { particle->position_x, particle->position_y, particle->position_z };
	gfloat               air[3];
	gfloat               share;

	if (self->state == NULL)
		return;
	lrg_air_state_get_velocity (self->state, at, air);
	share = 1.0f - expf (-self->response * delta_time);
	particle->velocity_x += share * (self->strength * air[0] - particle->velocity_x);
	particle->velocity_y += share * (self->strength * air[1] - particle->velocity_y);
	particle->velocity_z += share * (self->strength * air[2] - particle->velocity_z);
}

static void
lrg_air_particle_force_finalize (GObject *object)
{
	LrgAirParticleForce *self = LRG_AIR_PARTICLE_FORCE (object);

	g_weak_ref_clear (&self->flow);
	g_clear_pointer (&self->state, lrg_air_state_unref);
	G_OBJECT_CLASS (lrg_air_particle_force_parent_class)->finalize (object);
}

static void
lrg_air_particle_force_class_init (LrgAirParticleForceClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_particle_force_finalize;
	LRG_PARTICLE_FORCE_CLASS (klass)->apply = lrg_air_particle_force_apply;
	LRG_PARTICLE_FORCE_CLASS (klass)->update = lrg_air_particle_force_update;
}

static void
lrg_air_particle_force_init (LrgAirParticleForce *self)
{
	g_weak_ref_init (&self->flow, NULL);
	self->response = 3.0f;
	self->strength = 1.0f;
}

LrgAirParticleForce *
lrg_air_particle_force_new (LrgAirFlow *flow,
                            gfloat      response)
{
	LrgAirParticleForce *self;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (flow), NULL);
	self = g_object_new (LRG_TYPE_AIR_PARTICLE_FORCE, NULL);
	g_weak_ref_set (&self->flow, flow);
	self->state = lrg_air_flow_ref_state (flow);
	self->response = MAX (response, 0.0f);
	return self;
}

/* ==========================================================================
 * Followers
 * ========================================================================== */

typedef struct
{
	GWeakRef flow;
	gfloat   strength;
} ClothWind;

static void
cloth_wind (const gfloat *point,
            gfloat       *out_velocity,
            gpointer      user_data)
{
	ClothWind             *wind = user_data;
	g_autoptr(LrgAirFlow)  flow = g_weak_ref_get (&wind->flow);
	guint                  k;

	out_velocity[0] = out_velocity[1] = out_velocity[2] = 0.0f;
	if (flow == NULL)
		return;
	lrg_air_flow_get_velocity (point, out_velocity, flow);
	for (k = 0; k < 3; k++)
		out_velocity[k] *= wind->strength;
}

static void
cloth_wind_free (gpointer data)
{
	g_weak_ref_clear (&((ClothWind *) data)->flow);
	g_free (data);
}

static void
lead_cloth (LrgAirFlow *flow,
            LrgCloth   *cloth,
            gfloat      strength)
{
	ClothWind *wind = g_new0 (ClothWind, 1);

	g_weak_ref_init (&wind->flow, flow);
	wind->strength = strength;
	lrg_cloth_set_wind_func (cloth, cloth_wind, wind, cloth_wind_free);
}

static LrgCloth *
cloth_of (GObject *object)
{
	return LRG_IS_CLOTH (object) ? LRG_CLOTH (object)
	       : LRG_IS_CLOTH_COMPONENT (object) ? lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (object)) : NULL;
}

/* The force into every system of an effect there is by now. */
static void
lead_particles (Follower *f,
                GObject  *object)
{
	LrgParticleEffect *effect;
	guint              n;

	if (LRG_IS_PARTICLE_SYSTEM (object))
	{
		if (f->count == 0)
			lrg_particle_system_add_force (LRG_PARTICLE_SYSTEM (object), LRG_PARTICLE_FORCE (f->force));
		f->count = 1;
		return;
	}
	effect = lrg_particle_component_get_effect (LRG_PARTICLE_COMPONENT (object));
	/* another asset has made itself another effect */
	if (g_set_object (&f->effect, (GObject *) effect))
		f->count = 0;
	n = effect != NULL ? lrg_particle_effect_get_n_systems (effect) : 0;
	for (; f->count < n; f->count++)
		lrg_particle_system_add_force (lrg_particle_effect_get_system (effect, f->count), LRG_PARTICLE_FORCE (f->force));
}

/* The trees and grass of a thing that has some. */
static LrgFoliage *
foliage_of (GObject *object)
{
	if (LRG_IS_FOLIAGE (object))
		return LRG_FOLIAGE (object);
	if (LRG_IS_FOLIAGE_COMPONENT (object))
		return lrg_foliage_component_get_foliage_set (LRG_FOLIAGE_COMPONENT (object));
	if (LRG_IS_TERRAIN_COMPONENT (object) && lrg_terrain_component_get_asset (LRG_TERRAIN_COMPONENT (object)) != NULL)
		return lrg_terrain_asset_get_foliage (lrg_terrain_component_get_asset (LRG_TERRAIN_COMPONENT (object)));
	return NULL;
}

static gboolean
keep (Follower *f,
      GObject  *object)
{
	if (foliage_of (object) != NULL)
	{
		lrg_foliage_get_wind (foliage_of (object), &f->before[0], &f->before[2]);
		f->before[3] = _lrg_foliage_has_wind (foliage_of (object)) ? 1.0f : 0.0f;
	}
	else if (LRG_IS_BILLBOARD_BATCH (object))
		_lrg_billboard_batch_get_wind (LRG_BILLBOARD_BATCH (object), f->before);
	else if (LRG_IS_GRASS_FIELD (object))
		_lrg_grass_field_get_wind (LRG_GRASS_FIELD (object), f->before);
	else if (LRG_IS_GPU_PARTICLES (object))
		g_object_get (object, "wind-x", &f->before[0], "wind-y", &f->before[1], "wind-z", &f->before[2], NULL);
	else if (LRG_IS_VOXEL_WEATHER_FX (object))
	{
		gfloat wind[2];

		_lrg_voxel_weather_fx_get_wind (LRG_VOXEL_WEATHER_FX (object), wind);
		f->before[0] = wind[0];
		f->before[2] = wind[1];
	}
	else if (LRG_IS_WATER_COMPONENT (object))
		f->before[0] = lrg_water_surface_get_wave_scale (lrg_water_component_get_surface (LRG_WATER_COMPONENT (object)));
	else if (LRG_IS_GROOM_COMPONENT (object))
		lrg_groom_component_get_wind (LRG_GROOM_COMPONENT (object), f->before);
	else if (LRG_IS_LANDSCAPE_COMPONENT (object))
		g_object_get (object, "wind", &f->text, NULL);
	else if (LRG_IS_WEATHER (object))
		lrg_weather_get_wind (LRG_WEATHER (object), &f->before[0], &f->before[2]);
	else if (LRG_IS_WEATHER_MANAGER (object))
		lrg_weather_manager_get_wind (LRG_WEATHER_MANAGER (object), &f->before[0], &f->before[2]);
	else if (LRG_IS_WEATHER_EFFECT (object))
		lrg_weather_effect_get_wind (LRG_WEATHER_EFFECT (object), &f->before[0], &f->before[2]);
	else if (LRG_IS_WET_WEATHER (object))
		g_object_get (object, "wind-x", &f->before[0], "wind-z", &f->before[2], NULL);
	else if (LRG_IS_CLOUD_LAYER (object))
		lrg_cloud_layer_get_wind (LRG_CLOUD_LAYER (object), &f->before[0], &f->before[2]);
	else if (LRG_IS_FIRE_SYSTEM (object))
	{
		gdouble wind[3];
		guint   k;

		lrg_fire_system_get_wind (LRG_FIRE_SYSTEM (object), wind);
		for (k = 0; k < 3; k++)
			f->before[k] = (gfloat) wind[k];
	}
	else
		return cloth_of (object) != NULL || LRG_IS_PARTICLE_COMPONENT (object) || LRG_IS_PARTICLE_SYSTEM (object);
	return TRUE;
}

/* Gives a thing the wind @v, m/s. */
static void
blow (GObject      *object,
      const gfloat *v)
{
	const gfloat flat = sqrtf (v[0] * v[0] + v[2] * v[2]);

	if (foliage_of (object) != NULL)
		lrg_foliage_set_wind (foliage_of (object), v[0], v[2]);
	else if (LRG_IS_GROOM_COMPONENT (object))
		/* a length of 1 bends a strand by 0.7: a wind of 10 m/s */
		lrg_groom_component_set_wind (LRG_GROOM_COMPONENT (object), 0.1f * v[0], 0.1f * v[1], 0.1f * v[2]);
	else if (LRG_IS_LANDSCAPE_COMPONENT (object))
		/* leaves tremble as the level says in 7 m/s, at most twice that */
		_lrg_landscape_component_blow (LRG_LANDSCAPE_COMPONENT (object), v, CLAMP (flat / 7.0f, 0.2f, 2.0f));
	else if (LRG_IS_GPU_PARTICLES (object))
		lrg_gpu_particles_set_wind (LRG_GPU_PARTICLES (object), v[0], v[1], v[2]);
	else if (LRG_IS_BILLBOARD_BATCH (object))
	{
		/* the drag on a tree goes with the square of the speed until its
		 * leaves fold, then with the speed; 0.05 is a breeze of 5 m/s.  How
		 * often it swings is its own: a frequency that goes with the wind
		 * would turn the phase by all the time that went by */
		gfloat lean = flat < 10.0f ? 0.002f * flat * flat : 0.02f * flat;

		lrg_billboard_batch_set_wind (LRG_BILLBOARD_BATCH (object), v[0], v[2], MIN (lean, 0.6f), 0.4f * MIN (lean, 0.6f),
		                              1.6f);
	}
	else if (LRG_IS_GRASS_FIELD (object))
		lrg_grass_field_set_wind (LRG_GRASS_FIELD (object), MIN (0.016f * flat, 0.3f), 1.6f);
	else if (LRG_IS_WEATHER (object))
		lrg_weather_set_wind (LRG_WEATHER (object), v[0], v[2]);
	else if (LRG_IS_WEATHER_MANAGER (object))
		lrg_weather_manager_set_wind (LRG_WEATHER_MANAGER (object), v[0], v[2]);
	else if (LRG_IS_WEATHER_EFFECT (object))
		lrg_weather_effect_set_wind (LRG_WEATHER_EFFECT (object), v[0], v[2]);
	else if (LRG_IS_WET_WEATHER (object))
		g_object_set (object, "wind-x", CLAMP (v[0], -100.0f, 100.0f), "wind-z", CLAMP (v[2], -100.0f, 100.0f), NULL);
	else if (LRG_IS_CLOUD_LAYER (object))
		lrg_cloud_layer_set_wind (LRG_CLOUD_LAYER (object), v[0], v[2]);
	else if (LRG_IS_VOXEL_WEATHER_FX (object))
		lrg_voxel_weather_fx_set_wind (LRG_VOXEL_WEATHER_FX (object), v[0], v[2]);
	else if (LRG_IS_FIRE_SYSTEM (object))
	{
		const gdouble wind[3] = { v[0], v[1], v[2] };

		lrg_fire_system_set_wind (LRG_FIRE_SYSTEM (object), wind);
	}
}

static void
let_go (Follower *f,
        GObject  *object)
{
	guint i;

	if (cloth_of (object) != NULL)
		lrg_cloth_set_wind_func (cloth_of (object), NULL, NULL, NULL);
	else if (LRG_IS_WATER_COMPONENT (object))
		lrg_water_surface_set_wave_scale (lrg_water_component_get_surface (LRG_WATER_COMPONENT (object)), f->before[0]);
	else if (LRG_IS_PARTICLE_SYSTEM (object))
		lrg_particle_system_remove_force (LRG_PARTICLE_SYSTEM (object), LRG_PARTICLE_FORCE (f->force));
	else if (LRG_IS_PARTICLE_COMPONENT (object))
	{
		LrgParticleEffect *effect = lrg_particle_component_get_effect (LRG_PARTICLE_COMPONENT (object));

		for (i = 0; effect != NULL && (GObject *) effect == f->effect && i < MIN (f->count, lrg_particle_effect_get_n_systems (effect)); i++)
			lrg_particle_system_remove_force (lrg_particle_effect_get_system (effect, i), LRG_PARTICLE_FORCE (f->force));
	}
	else if (LRG_IS_LANDSCAPE_COMPONENT (object))
	{
		_lrg_landscape_component_blow (LRG_LANDSCAPE_COMPONENT (object), f->before, 1.0f);
		g_object_set (object, "wind", f->text, NULL);
	}
	else if (LRG_IS_GROOM_COMPONENT (object))
		lrg_groom_component_set_wind (LRG_GROOM_COMPONENT (object), f->before[0], f->before[1], f->before[2]);
	else if (LRG_IS_BILLBOARD_BATCH (object))
		lrg_billboard_batch_set_wind (LRG_BILLBOARD_BATCH (object), f->before[0], f->before[1], f->before[2], f->before[3], f->before[4]);
	else if (LRG_IS_GRASS_FIELD (object))
		lrg_grass_field_set_wind (LRG_GRASS_FIELD (object), f->before[0], f->before[1]);
	else if (foliage_of (object) != NULL && f->before[3] <= 0.0f)
		_lrg_foliage_unset_wind (foliage_of (object));
	else
		blow (object, f->before);
}

gboolean
lrg_air_flow_lead (LrgAirFlow   *self,
                   GObject      *object,
                   const gfloat *point,
                   gfloat        strength)
{
	Followers *all;
	Follower  *f;

	g_return_val_if_fail (LRG_IS_AIR_FLOW (self) && G_IS_OBJECT (object), FALSE);

	all = followers_of (self);
	f = find_follower (all, object);
	if (f == NULL)
	{
		f = g_new0 (Follower, 1);
		g_weak_ref_init (&f->object, object);
		if (!keep (f, object))
		{
			follower_free (f);
			return FALSE;
		}
		if (LRG_IS_PARTICLE_COMPONENT (object) || LRG_IS_PARTICLE_SYSTEM (object))
			f->force = G_OBJECT (lrg_air_particle_force_new (self, 3.0f));
		f->strength = -1.0f;
		f->key = object;
		f->index = all->list->len;
		g_ptr_array_add (all->list, f);
		g_hash_table_replace (all->table, object, f);
	}
	f->has_point = point != NULL;
	if (point != NULL)
		memcpy (f->point, point, sizeof f->point);
	/* a component may have made itself a new cloth */
	if (cloth_of (object) != NULL && (f->strength != strength || f->cloth != cloth_of (object)))
	{
		f->cloth = cloth_of (object);
		lead_cloth (self, cloth_of (object), strength);
	}
	if (f->force != NULL)
		LRG_AIR_PARTICLE_FORCE (f->force)->strength = strength;
	f->strength = strength;
	return TRUE;
}

void
lrg_air_flow_release (LrgAirFlow *self,
                      GObject    *object)
{
	Followers *all;
	Follower  *f;

	g_return_if_fail (LRG_IS_AIR_FLOW (self) && G_IS_OBJECT (object));

	all = followers_of (self);
	f = find_follower (all, object);
	if (f == NULL)
		return;
	let_go (f, object);
	forget (all, f);
}

void
_lrg_air_follow_drop_level (LrgAirFlow *self)
{
	Followers *all = followers_of (self);
	guint      i;

	for (i = all->list->len; i > 0; i--)
	{
		Follower          *f = g_ptr_array_index (all->list, i - 1u);
		g_autoptr(GObject) object = g_weak_ref_get (&f->object);

		if (!f->of_level)
			continue;
		if (object != NULL)
			let_go (f, object);
		forget (all, f);
	}
}

/* Where fires burn, for their wind. */
typedef struct
{
	gdouble sum[3];
	guint   n;
} Flames;

static void
count_flames (const gdouble *position,
              gdouble        temperature,
              gdouble        fuel_fraction,
              gboolean       burning,
              gpointer       user_data)
{
	Flames *flames = user_data;
	guint   k;

	if (!burning)
		return;
	for (k = 0; k < 3; k++)
		flames->sum[k] += position[k];
	flames->n++;
}

void
_lrg_air_follow_step (LrgAirFlow *self,
                      gfloat      dt)
{
	Followers              *all = followers_of (self);
	g_autoptr(LrgAirState)  state = NULL;
	guint                   i;
	guint                   k;

	if (all->list->len == 0)
		return;
	state = lrg_air_flow_ref_state (self);
	for (i = all->list->len; i > 0; i--)
	{
		Follower          *f = g_ptr_array_index (all->list, i - 1u);
		g_autoptr(GObject) object = g_weak_ref_get (&f->object);
		gfloat             at[3] = { 0.0f, 10.0f, 0.0f };
		gfloat             v[3];
		gfloat             share;

		if (object == NULL)
		{
			forget (all, f);
			continue;
		}
		if (cloth_of (object) != NULL)
			continue;
		if (f->force != NULL)
		{
			lead_particles (f, object);
			continue;
		}
		if (LRG_IS_FIRE_SYSTEM (object) && !f->has_point)
		{
			Flames flames = { { 0.0, 0.0, 0.0 }, 0 };

			lrg_fire_system_foreach_cell (LRG_FIRE_SYSTEM (object), count_flames, &flames);
			for (k = 0; flames.n > 0 && k < 3; k++)
				at[k] = (gfloat) (flames.sum[k] / flames.n);
		}
		else if (LRG_IS_CLOUD_LAYER (object))
			at[1] = CLOUDS;
		else if (f->has_point)
			memcpy (at, f->point, sizeof at);
		else if (LRG_IS_COMPONENT (object) && lrg_component_get_entity (LRG_COMPONENT (object)) != NULL
		         && !LRG_IS_LANDSCAPE_COMPONENT (object))
		{
			gfloat world[16];

			lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (object)), world);
			memcpy (at, world + 12, sizeof at);
			/* above the skin it sits on */
			at[1] += 0.2f;
		}
		lrg_air_state_get_velocity (state, at, v);
		/* leaves and clouds have a phase that jumps when the wind does */
		share = LRG_IS_GROOM_COMPONENT (object) || LRG_IS_GPU_PARTICLES (object) ? 1.0f : 1.0f - expf (-1.5f * dt);
		if (LRG_IS_CLOUD_LAYER (object) || LRG_IS_WATER_COMPONENT (object))
			share = 1.0f - expf (-0.1f * dt);
		for (k = 0; k < 3; k++)
			f->now[k] += share * (f->strength * v[k] - f->now[k]);
		if (LRG_IS_WATER_COMPONENT (object))
		{
			/* the waves a level has are those of a breeze of 5 m/s; how high
			 * they get goes with the square of the wind (Pierson and Moskowitz
			 * 1964).  Their way and length stay. */
			const gfloat square = (f->now[0] * f->now[0] + f->now[2] * f->now[2]) / 25.0f;

			lrg_water_surface_set_wave_scale (lrg_water_component_get_surface (LRG_WATER_COMPONENT (object)),
			                                  f->before[0] * CLAMP (square, 0.05f, 6.0f));
			continue;
		}
		blow (object, f->now);
	}
}

/* ==========================================================================
 * Fire
 * ========================================================================== */

typedef struct
{
	GWeakRef flow;
	gdouble  power;
} FireAir;

static gdouble
fire_air (LrgFireSystem *fire,
          const gdouble *position,
          gdouble        energy,
          gdouble        temperature,
          gpointer       user_data)
{
	FireAir              *air = user_data;
	g_autoptr(LrgAirFlow) flow = g_weak_ref_get (&air->flow);
	const gfloat          at[3] = { (gfloat) position[0], (gfloat) position[1], (gfloat) position[2] };
	LrgAirSample          sample;
	LrgAirGas            *gas;
	LrgAirLayers         *layers;
	gboolean              rich;
	gdouble               got;
	gfloat                near[3] = { 0.0f, 0.0f, 0.0f };
	guint                 k;

	if (flow == NULL)
		return 1.0;
	gas = lrg_air_flow_get_gas (flow);
	layers = lrg_air_flow_get_layers (flow);
	/* a cell in a wall burns with the air in front of it */
	for (k = 0; k < 7; k++)
	{
		memcpy (near, at, sizeof near);
		if (k > 0)
			near[(k - 1u) / 2u] += k & 1u ? 0.6f : -0.6f;
		if (lrg_air_flow_sample (flow, near, &sample) && !sample.outside && sample.room != 0)
			break;
	}
	if (k == 7)
		return 1.0;
	/* 0.015 kg of soot for a kg of wood: 0.02 for a kg of oxygen (SFPE
	 * Handbook, yields of fuels).  Where the rooms have layers the fire burns
	 * the air it stands in and not the mean of the room */
	got = layers != NULL ? lrg_air_layers_burn (layers, sample.room, (gdouble) near[1], air->power * energy, 0.02)
	                     : lrg_air_gas_burn (gas, sample.room, air->power * energy, 0.02);
	if (lrg_air_sample_get_flammability (&sample, &rich) >= 1.0 && !rich)
	{
		if (layers != NULL)
			(void) lrg_air_layers_ignite (layers, sample.room, (gdouble) near[1]);
		else
			(void) lrg_air_gas_ignite (gas, sample.room);
	}
	return got / (air->power * energy);
}

static void
fire_air_free (gpointer data)
{
	g_weak_ref_clear (&((FireAir *) data)->flow);
	g_free (data);
}

void
lrg_air_flow_add_fire (LrgAirFlow    *self,
                       LrgFireSystem *fire,
                       gdouble        power)
{
	FireAir *air;

	g_return_if_fail (LRG_IS_AIR_FLOW (self) && LRG_IS_FIRE_SYSTEM (fire) && power > 0.0);

	air = g_new0 (FireAir, 1);
	air->power = power;
	g_weak_ref_init (&air->flow, self);
	lrg_fire_system_set_air_func (fire, fire_air, air, fire_air_free);
	(void) lrg_air_flow_lead (self, G_OBJECT (fire), NULL, 1.0f);
}

/* ==========================================================================
 * LrgAirFollowComponent
 * ========================================================================== */

struct _LrgAirFollowComponent
{
	LrgComponent parent_instance;

	gboolean     follow;
	gboolean     children;
	gfloat       strength;
};

G_DEFINE_FINAL_TYPE (LrgAirFollowComponent, lrg_air_follow_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_FOLLOW,
	PROP_CHILDREN,
	PROP_STRENGTH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
lrg_air_follow_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgAirFollowComponent *self = LRG_AIR_FOLLOW_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_FOLLOW:   g_value_set_boolean (value, self->follow); break;
	case PROP_CHILDREN: g_value_set_boolean (value, self->children); break;
	case PROP_STRENGTH: g_value_set_float (value, self->strength); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_follow_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgAirFollowComponent *self = LRG_AIR_FOLLOW_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_FOLLOW:   self->follow = g_value_get_boolean (value); break;
	case PROP_CHILDREN: self->children = g_value_get_boolean (value); break;
	case PROP_STRENGTH: self->strength = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_follow_component_class_init (LrgAirFollowComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_air_follow_component_get_property;
	object_class->set_property = lrg_air_follow_component_set_property;

	/**
	 * LrgAirFollowComponent:follow:
	 *
	 * Whether it follows.  %FALSE keeps it out where the whole level does.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FOLLOW] = g_param_spec_boolean ("follow", NULL, "Follows the air of the level", TRUE, flags);

	/**
	 * LrgAirFollowComponent:children:
	 *
	 * Whether it speaks for everything below its entity too.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CHILDREN] = g_param_spec_boolean ("children", NULL, "And all below it", TRUE, flags);

	/**
	 * LrgAirFollowComponent:strength:
	 *
	 * How much of the wind it feels.
	 *
	 * Since: 0.36
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "Share of the wind", 0.0f, 10.0f, 1.0f, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_follow_component_init (LrgAirFollowComponent *self)
{
	self->follow = TRUE;
	self->children = TRUE;
	self->strength = 1.0f;
}

LrgAirFollowComponent *
lrg_air_follow_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_FOLLOW_COMPONENT, NULL);
}

/* Who follows in @entity and below; @follow and @strength are set further up. */
static void
lead_entity (LrgAirFlow  *flow,
             LrgEntity3D *entity,
             gboolean     follow,
             gfloat       strength)
{
	g_autoptr(GPtrArray)   components = NULL;
	g_autoptr(GPtrArray)   children = NULL;
	LrgComponent          *said = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_FOLLOW_COMPONENT);
	gboolean               here = follow;
	gfloat                 how = strength;
	guint                  i;

	if (said != NULL && lrg_component_get_enabled (said))
	{
		here = LRG_AIR_FOLLOW_COMPONENT (said)->follow;
		how = LRG_AIR_FOLLOW_COMPONENT (said)->strength;
		if (LRG_AIR_FOLLOW_COMPONENT (said)->children)
		{
			follow = here;
			strength = how;
		}
	}
	components = lrg_entity3d_get_components (entity);
	for (i = 0; i < components->len; i++)
	{
		GObject  *component = g_ptr_array_index (components, i);
		Follower *f;

		if (!LRG_IS_CLOTH_COMPONENT (component) && !LRG_IS_GROOM_COMPONENT (component)
		    && !LRG_IS_LANDSCAPE_COMPONENT (component) && !LRG_IS_PARTICLE_COMPONENT (component)
		    && !LRG_IS_WATER_COMPONENT (component) && foliage_of (component) == NULL)
			continue;
		f = find_follower (followers_of (flow), component);
		/* what a game leads itself is not the business of the level */
		if (f != NULL && !f->of_level)
			continue;
		if (here && lrg_air_flow_lead (flow, component, NULL, how))
		{
			f = find_follower (followers_of (flow), component);
			if (f != NULL)
			{
				f->of_level = TRUE;
				f->pass = followers_of (flow)->pass;
			}
		}
		else if (!here && f != NULL)
			lrg_air_flow_release (flow, component);
	}
	children = lrg_entity3d_get_children (entity);
	for (i = 0; i < children->len; i++)
		lead_entity (flow, g_ptr_array_index (children, i), follow, strength);
}

void
_lrg_air_follow_world (LrgAirFlow  *self,
                       LrgEntity3D *root,
                       gboolean     follow)
{
	LrgWorld3D     *world = lrg_entity3d_get_world (root);
	LrgEnvironment *environment = world != NULL ? lrg_world3d_get_environment (world) : NULL;
	LrgWetWeather  *wet = environment != NULL ? lrg_environment_get_wet_weather (environment) : NULL;
	Followers      *all = followers_of (self);
	guint           i;

	all->pass++;
	lead_entity (self, root, follow, 1.0f);
	/* the rain of a level is on no entity */
	if (wet != NULL && follow)
	{
		Follower *f = find_follower (all, G_OBJECT (wet));

		if (f == NULL && lrg_air_flow_lead (self, G_OBJECT (wet), NULL, 1.0f))
		{
			f = find_follower (all, G_OBJECT (wet));
			if (f != NULL)
				f->of_level = TRUE;
		}
		if (f != NULL)
			f->pass = all->pass;
	}
	/* what is not in the level any more, or is not to follow, has its own wind
	 * again */
	for (i = all->list->len; i > 0; i--)
	{
		Follower          *f = g_ptr_array_index (all->list, i - 1u);
		g_autoptr(GObject) object = NULL;

		if (!f->of_level || f->pass == all->pass)
			continue;
		object = g_weak_ref_get (&f->object);
		if (object != NULL)
			let_go (f, object);
		forget (all, f);
	}
}
