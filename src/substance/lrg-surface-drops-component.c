/* lrg-surface-drops-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-surface-drops-component.h"
#include "lrg-surface-drops-private.h"
#include "../air/lrg-air-flow-component.h"
#include "../air/lrg-air-gas.h"
#include "../air/lrg-air-share-private.h"
#include "../core/lrg-math3d.h"
#include "../liquid/lrg-liquid-air-private.h"
#include "../liquid/lrg-liquid-component.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-skinned-model-component.h"

#define SLOWEST (0.5f)        /* s between steps of what nobody sees */

struct _LrgSurfaceDropsComponent
{
	LrgComponent             parent_instance;

	LrgSurfaceDrops         *drops;
	LrgSurfaceDropsRenderer *renderer;
	gboolean                 given;       /* @drops belong to somebody else */
	gboolean                 failed;      /* there is a mesh nothing can lie on */
	LrgComponent            *on;          /* what they lie on; weak */
	LrgWorld3D              *home;        /* weak */

	gchar                   *liquid;
	gfloat                   advancing;
	gfloat                   receding;
	gfloat                   unevenness;
	gfloat                   spacing;
	guint                    max;
	gint                     submesh;
	gfloat                   rain;        /* mm/h */
	gfloat                   sweat;       /* litres an hour from 1.8 m2 */
	gfloat                   film;        /* mm at the start */
	gfloat                   uptake;
	gfloat                   capacity;
	gfloat                   surface_temperature;
	gfloat                   air_temperature;
	gfloat                   humidity;
	gfloat                   transfer;
	gfloat                   smallest;

	LiquidWind               wind;
	gboolean                 blown;
	gdouble                  dried;       /* m3 that the air of the room has had */
	gdouble                  dew;
	gfloat                   owed;        /* s that were not worked on, for want of a viewer */
	guint                    unseen;      /* updates since somebody looked */
	gboolean                 sleeps;
};

G_DEFINE_FINAL_TYPE (LrgSurfaceDropsComponent, lrg_surface_drops_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_LIQUID,
	PROP_ADVANCING,
	PROP_RECEDING,
	PROP_UNEVENNESS,
	PROP_SPACING,
	PROP_MAX,
	PROP_SUBMESH,
	PROP_RAIN,
	PROP_SWEAT,
	PROP_FILM,
	PROP_UPTAKE,
	PROP_CAPACITY,
	PROP_SURFACE_TEMPERATURE,
	PROP_AIR_TEMPERATURE,
	PROP_HUMIDITY,
	PROP_TRANSFER,
	PROP_SMALLEST,
	PROP_SLEEPS,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

enum
{
	SIGNAL_LANDED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* ==========================================================================
 * What they lie on
 * ========================================================================== */

static LrgMeshData *
take_submesh (LrgSurfaceDropsComponent *self,
              LrgMeshData              *mesh)
{
	LrgMeshData *part;

	if (mesh == NULL || self->submesh < 0 || (guint) self->submesh >= lrg_mesh_data_get_n_submeshes (mesh))
		return mesh;
	part = lrg_mesh_data_extract_submesh (mesh, (guint) self->submesh);
	if (part == NULL)
		return mesh;
	lrg_mesh_data_free (mesh);
	return part;
}

/* The mesh of the first thing beside it that has one; @out_on is that. */
static LrgMeshData *
find_mesh (LrgSurfaceDropsComponent  *self,
           LrgEntity3D               *entity,
           LrgComponent             **out_on)
{
	LrgComponent *c;

	c = lrg_entity3d_get_component (entity, LRG_TYPE_CLOTH_COMPONENT);
	if (c != NULL)
	{
		LrgCloth      *cloth = lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (c));
		guint          n;
		guint          m;
		const gfloat  *p = cloth != NULL ? lrg_cloth_get_rest_positions (cloth, &n) : NULL;
		const guint32 *t = cloth != NULL ? lrg_cloth_get_indices (cloth, &m) : NULL;

		*out_on = c;
		return p != NULL && t != NULL ? lrg_mesh_data_new_from_triangles (p, n, t, m, NULL) : NULL;
	}
	c = lrg_entity3d_get_component (entity, LRG_TYPE_SKINNED_MODEL_COMPONENT);
	if (c != NULL)
	{
		GrlModel *model = lrg_skinned_model_component_get_model (LRG_SKINNED_MODEL_COMPONENT (c));

		*out_on = c;
		return model != NULL ? take_submesh (self, lrg_mesh_data_new_from_model (model, NULL)) : NULL;
	}
	c = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	if (c != NULL)
	{
		const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (c));
		GrlModel          *model;

		*out_on = c;
		if (mesh != NULL)
			return take_submesh (self, lrg_mesh_data_copy (mesh));
		model = lrg_mesh_renderer_component_get_model (LRG_MESH_RENDERER_COMPONENT (c));
		return model != NULL ? take_submesh (self, lrg_mesh_data_new_from_model (model, NULL)) : NULL;
	}
	return NULL;
}

static void
apply (LrgSurfaceDropsComponent *self)
{
	if (self->drops == NULL || self->given)
		return;
	lrg_surface_drops_set_angles (self->drops, self->advancing, self->receding);
	lrg_surface_drops_set_unevenness (self->drops, self->unevenness);
	lrg_surface_drops_set_soaking (self->drops, self->uptake, self->capacity);
}

static void
ensure_drops (LrgSurfaceDropsComponent *self,
              LrgEntity3D              *entity)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(LrgLiquid)   liquid = NULL;
	g_autoptr(GError)      error = NULL;
	LrgComponent          *on = NULL;

	if (self->given || self->failed)
		return;
	if (self->drops != NULL && self->on != NULL)
		return;
	/* what they lay on is gone, and they with it */
	g_clear_object (&self->drops);
	mesh = find_mesh (self, entity, &on);
	if (mesh == NULL)
		return;
	liquid = lrg_liquid_new_preset (self->liquid);
	if (liquid == NULL)
		g_warning ("surface-drops3d: there is no liquid \"%s\"; it is water", self->liquid);
	self->drops = lrg_surface_drops_new (mesh, liquid, self->spacing, self->max, &error);
	if (self->drops == NULL)
	{
		g_warning ("surface-drops3d: %s", error->message);
		self->failed = TRUE;
		return;
	}
	g_set_weak_pointer (&self->on, on);
	self->blown = FALSE;
	self->dried = self->dew = 0.0;
	apply (self);
	if (self->film > 0.0f)
		lrg_surface_drops_add_film (self->drops, NULL, 0.0f, 1e-3 * self->film, 0.0f);
}

static void
follow_pose (LrgSurfaceDropsComponent *self,
             LrgEntity3D              *entity)
{
	if (self->given || self->on == NULL)
		return;
	if (LRG_IS_CLOTH_COMPONENT (self->on))
	{
		LrgCloth     *cloth = lrg_cloth_component_get_cloth (LRG_CLOTH_COMPONENT (self->on));
		guint         n = 0;
		const gfloat *p = cloth != NULL ? lrg_cloth_get_positions (cloth, &n) : NULL;

		/* they are in the world already */
		if (p != NULL)
			(void) lrg_surface_drops_set_positions (self->drops, p, n / 3);
		return;
	}
	if (LRG_IS_SKINNED_MODEL_COMPONENT (self->on))
	{
		guint         n = 0;
		const gfloat *p = lrg_skinned_model_component_get_palette (LRG_SKINNED_MODEL_COMPONENT (self->on), &n);

		lrg_surface_drops_set_skin (self->drops, p, p != NULL ? n : 0);
	}
	lrg_surface_drops_set_matrix (self->drops, lrg_entity3d_peek_world_matrix (entity));
}

/* ==========================================================================
 * Where they fall
 * ========================================================================== */

static gboolean
on_fall (const gfloat *from,
         const gfloat *to,
         gdouble       volume,
         const gfloat *velocity,
         gpointer      data)
{
	LrgSurfaceDropsComponent *self = data;
	const gfloat              way[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
	LrgDynamicsWorld         *physics = self->home != NULL ? lrg_world3d_get_physics (self->home) : NULL;
	LrgLiquidFlow            *flow = NULL;
	gfloat                    at[3] = { to[0], to[1], to[2] };
	gboolean                  met = FALSE;
	LrgRayHit                 hit;
	guint                     k;

	if (physics != NULL && lrg_dynamics_world_raycast (physics, from, way, 1.0f, G_MAXUINT32, G_MAXUINT, &hit))
	{
		for (k = 0; k < 3; k++)
			at[k] = from[k] + hit.fraction * way[k];
		met = TRUE;
	}
	if (self->home != NULL)
	{
		g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_LIQUID_COMPONENT);
		guint                i;

		for (i = 0; i < all->len && flow == NULL; i++)
		{
			LrgLiquidFlow  *f = lrg_liquid_component_get_flow (g_ptr_array_index (all, i));
			LrgLiquidSample s;

			if (f == NULL || g_strcmp0 (self->liquid, "water") != 0)
				continue;
			/* onto the liquid there, or the floor it can stand on */
			if ((lrg_liquid_field_sample (LRG_LIQUID_FIELD (f), at, &s) && at[1] <= s.surface) || met)
				flow = f;
		}
		if (flow != NULL && lrg_liquid_flow_add_volume (flow, at, 0.0f, (gfloat) volume, NULL) > 0.0f)
			met = TRUE;
	}
	if (met)
		g_signal_emit (self, signals[SIGNAL_LANDED], 0, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2], volume,
		               (gdouble) sqrtf (velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2]));
	return met;
}

/* Whether it hangs into a liquid of its kind, and how high that stands. */
static void
follow_bath (LrgSurfaceDropsComponent *self)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_LIQUID_COMPONENT);
	gfloat               level = -G_MAXFLOAT;
	gfloat               places[8][3];
	guint                n;
	guint                i;
	guint                k;

	if (all->len == 0)
		return;
	n = _lrg_surface_drops_get_places (self->drops, places);
	for (i = 0; i < all->len; i++)
	{
		LrgLiquidFlow *flow = lrg_liquid_component_get_flow (g_ptr_array_index (all, i));

		for (k = 0; k < n && flow != NULL; k++)
		{
			LrgLiquidSample s;

			if (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), places[k], &s))
				level = MAX (level, s.surface);
		}
	}
	lrg_surface_drops_set_bath (self->drops, level);
}

/* ==========================================================================
 * The air round it
 * ========================================================================== */

/* How dry the air is: of the room when somebody works that out, else as the
 * properties say. */
static void
follow_air (LrgSurfaceDropsComponent *self,
            LrgEntity3D              *entity,
            LrgAirGas               **out_gas,
            guint                    *out_room)
{
	LrgAirFlowComponent *air = lrg_air_flow_component_find (self->home);
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	LrgAirGas           *gas = flow != NULL ? lrg_air_flow_get_gas (flow) : NULL;
	const gfloat        *m = lrg_entity3d_peek_world_matrix (entity);
	gdouble              warm = self->air_temperature;
	gdouble              difference;
	gfloat               speed;

	*out_gas = NULL;
	if (_lrg_liquid_wind_take (&self->wind, self->home, &speed) != self->blown)
	{
		self->blown = !self->blown;
		lrg_surface_drops_set_wind (self->drops, self->blown ? _lrg_liquid_wind_at : NULL, &self->wind, NULL);
	}
	if (self->transfer <= 0.0f)
	{
		lrg_surface_drops_set_air (self->drops, 0.0, 0.0);
		return;
	}
	difference = lrg_surface_drops_get_vapour_difference (self->surface_temperature > 0.0f ? self->surface_temperature : warm, warm, self->humidity);
	if (gas != NULL)
	{
		LrgAirSample s;

		if (lrg_air_flow_sample (flow, m + 12, &s) && s.temperature > 100.0f)
		{
			warm = s.temperature;
			difference = lrg_surface_drops_get_vapour_difference (self->surface_temperature > 0.0f ? self->surface_temperature : warm, warm, 0.0) -
			             s.content[LRG_AIR_WATER_VAPOUR];
			if (!s.outside)
			{
				*out_gas = gas;
				*out_room = s.room;
			}
		}
	}
	lrg_surface_drops_set_air (self->drops, difference, self->transfer);
}

/* What dried is in the air, and dew is out of it. */
static void
settle_steam (LrgSurfaceDropsComponent *self,
              LrgAirGas                *gas,
              guint                     room)
{
	const LrgLiquid      *l = lrg_surface_drops_get_liquid (self->drops);
	LrgSurfaceDropsTotals t;
	gdouble               mass;

	lrg_surface_drops_get_totals (self->drops, &t);
	mass = ((t.dried - self->dried) - (t.dew - self->dew)) * l->density;
	if (gas != NULL && fabs (mass) > 0.0)
		(void) lrg_air_gas_release (gas, room, LRG_AIR_WATER_VAPOUR, mass,
		                            self->surface_temperature > 0.0f ? self->surface_temperature : self->air_temperature);
	self->dried = t.dried;
	self->dew = t.dew;
}

/* ==========================================================================
 * Component
 * ========================================================================== */

static void
lrg_surface_drops_component_late_update (LrgComponent *component,
                                         gfloat        delta)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	LrgWorld3D               *world = lrg_component_get_world3d (component);
	LrgAirGas                *gas = NULL;
	guint                     room = 0;

	if (entity == NULL || world == NULL || !(delta > 0.0f))
		return;
	g_set_weak_pointer (&self->home, world);
	ensure_drops (self, entity);
	if (self->drops == NULL)
		return;
	/* nobody looks: a few long steps do */
	self->owed += MIN (delta, SLOWEST);
	if (++self->unseen > 30 && self->owed < 0.1f && self->sleeps && !_lrg_air_share_is_offline (world))
		return;
	delta = self->owed;
	self->owed = 0.0f;
	follow_pose (self, entity);
	if (!self->given)
	{
		lrg_surface_drops_set_land (self->drops, on_fall, self, NULL);
		follow_air (self, entity, &gas, &room);
		follow_bath (self);
		if (self->rain > 0.0f)
		{
			gfloat way[3] = { 0.0f, -8.0f, 0.0f };

			if (self->blown)
			{
				gfloat w[3];

				_lrg_liquid_wind_at (lrg_entity3d_peek_world_matrix (entity) + 12, w, &self->wind);
				way[0] = w[0];
				way[2] = w[2];
			}
			(void) lrg_surface_drops_add_rain (self->drops, way, self->rain / 3600.0, delta);
		}
		if (self->sweat > 0.0f)
			(void) lrg_surface_drops_add_sweat (self->drops, self->sweat / 3600.0 / 1.8, 2e5, delta);
	}
	lrg_surface_drops_advance (self->drops, MIN (delta, SLOWEST));
	if (!self->given)
		settle_steam (self, gas, room);
}

typedef struct
{
	LrgSurfaceDropsComponent *self;
} DropsDraw;

static void
drops_draw_free (gpointer data)
{
	g_object_unref (((DropsDraw *) data)->self);
	g_free (data);
}

static void
draw_drops (const LrgRenderItem *item,
            LrgRenderCategory    category,
            gpointer             pass_data)
{
	LrgSurfaceDropsComponent *self = ((DropsDraw *) item->user_data)->self;
	LrgWorld3DRenderer       *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet              *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT || lights == NULL || self->drops == NULL)
		return;
	self->unseen = 0;
	if (lrg_world3d_renderer_is_depth_pass (renderer))
		_lrg_surface_drops_renderer_draw_depth (self->renderer, self->drops, lights);
	else
		(void) lrg_surface_drops_renderer_draw (self->renderer, self->drops, lights);
}

static void
lrg_surface_drops_component_collect_render (LrgComponent  *component,
                                            LrgRenderList *list)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (component);
	LrgEntity3D              *entity = lrg_component_get_entity (component);
	LrgRenderItem             item;
	LrgBoundingBox3D          local;
	DropsDraw                *d;
	gfloat                    lo[3];
	gfloat                    hi[3];

	if (entity == NULL || self->drops == NULL || !_lrg_surface_drops_get_bounds (self->drops, lo, hi))
		return;
	lrg_render_item_init_for_entity (&item, entity, component);
	lrg_math3d_identity (item.world_matrix);
	local.min.x = lo[0];
	local.min.y = lo[1];
	local.min.z = lo[2];
	local.max.x = hi[0];
	local.max.y = hi[1];
	local.max.z = hi[2];
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED | LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
	/* after the liquids, which it may stand in */
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x203u;
	lrg_render_item_set_local_bounds (&item, &local);
	if (!lrg_render_list_accepts (list, &item))
		return;
	d = g_new0 (DropsDraw, 1);
	d->self = g_object_ref (self);
	item.draw_func = draw_drops;
	item.user_data = d;
	item.user_data_destroy = drops_draw_free;
	lrg_render_list_add (list, &item);
}

static void
lrg_surface_drops_component_world_exited (LrgComponent *component,
                                          LrgWorld3D   *world)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (component);

	if (self->drops != NULL && !self->given)
	{
		lrg_surface_drops_set_wind (self->drops, NULL, NULL, NULL);
		lrg_surface_drops_set_land (self->drops, NULL, NULL, NULL);
	}
	self->blown = FALSE;
	g_clear_weak_pointer (&self->home);
}

static gfloat *
place_of (LrgSurfaceDropsComponent *self,
          guint                     id)
{
	switch (id)
	{
	case PROP_ADVANCING: return &self->advancing;
	case PROP_RECEDING: return &self->receding;
	case PROP_UNEVENNESS: return &self->unevenness;
	case PROP_SPACING: return &self->spacing;
	case PROP_RAIN: return &self->rain;
	case PROP_SWEAT: return &self->sweat;
	case PROP_FILM: return &self->film;
	case PROP_UPTAKE: return &self->uptake;
	case PROP_CAPACITY: return &self->capacity;
	case PROP_SURFACE_TEMPERATURE: return &self->surface_temperature;
	case PROP_AIR_TEMPERATURE: return &self->air_temperature;
	case PROP_HUMIDITY: return &self->humidity;
	case PROP_TRANSFER: return &self->transfer;
	case PROP_SMALLEST: return &self->smallest;
	default: return NULL;
	}
}

static void
lrg_surface_drops_component_get_property (GObject    *object,
                                          guint       id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (object);
	const gfloat             *f = place_of (self, id);

	if (f != NULL)
		g_value_set_float (value, *f);
	else if (id == PROP_LIQUID)
		g_value_set_string (value, self->liquid);
	else if (id == PROP_MAX)
		g_value_set_uint (value, self->max);
	else if (id == PROP_SUBMESH)
		g_value_set_int (value, self->submesh);
	else if (id == PROP_SLEEPS)
		g_value_set_boolean (value, self->sleeps);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_surface_drops_component_set_property (GObject      *object,
                                          guint         id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (object);
	gfloat                   *f = place_of (self, id);

	if (f != NULL)
		*f = g_value_get_float (value);
	else if (id == PROP_LIQUID)
	{
		g_free (self->liquid);
		self->liquid = g_value_dup_string (value);
	}
	else if (id == PROP_MAX)
		self->max = g_value_get_uint (value);
	else if (id == PROP_SUBMESH)
		self->submesh = g_value_get_int (value);
	else if (id == PROP_SLEEPS)
		self->sleeps = g_value_get_boolean (value);
	else
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	if (id == PROP_SMALLEST)
		lrg_surface_drops_renderer_set_smallest (self->renderer, self->smallest);
	/* these are of how it is made */
	if (!self->given && (id == PROP_LIQUID || id == PROP_SPACING || id == PROP_MAX || id == PROP_SUBMESH || id == PROP_FILM))
	{
		g_clear_object (&self->drops);
		self->failed = FALSE;
	}
	else if (id == PROP_ADVANCING || id == PROP_RECEDING || id == PROP_UNEVENNESS || id == PROP_UPTAKE || id == PROP_CAPACITY)
		apply (self);
}

static void
lrg_surface_drops_component_finalize (GObject *object)
{
	LrgSurfaceDropsComponent *self = LRG_SURFACE_DROPS_COMPONENT (object);

	if (self->drops != NULL && !self->given)
	{
		lrg_surface_drops_set_wind (self->drops, NULL, NULL, NULL);
		lrg_surface_drops_set_land (self->drops, NULL, NULL, NULL);
	}
	_lrg_liquid_wind_clear (&self->wind);
	g_clear_object (&self->drops);
	g_clear_object (&self->renderer);
	g_clear_weak_pointer (&self->on);
	g_clear_weak_pointer (&self->home);
	g_free (self->liquid);
	G_OBJECT_CLASS (lrg_surface_drops_component_parent_class)->finalize (object);
}

static void
lrg_surface_drops_component_class_init (LrgSurfaceDropsComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_surface_drops_component_get_property;
	object_class->set_property = lrg_surface_drops_component_set_property;
	object_class->finalize = lrg_surface_drops_component_finalize;
	component_class->late_update = lrg_surface_drops_component_late_update;
	component_class->collect_render = lrg_surface_drops_component_collect_render;
	component_class->world_exited = lrg_surface_drops_component_world_exited;

	/**
	 * LrgSurfaceDropsComponent:liquid:
	 *
	 * What the drops are of, a name of lrg_liquid_new_preset().
	 *
	 * Since: 0.36
	 */
	props[PROP_LIQUID] = g_param_spec_string ("liquid", NULL, "What the drops are of", "water", rw);

	/**
	 * LrgSurfaceDropsComponent:advancing-angle:
	 *
	 * lrg_surface_drops_set_angles().
	 *
	 * Since: 0.36
	 */
	props[PROP_ADVANCING] = g_param_spec_float ("advancing-angle", NULL, "Angle before a drop moves on", 0.0f, 178.0f, 70.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:receding-angle:
	 *
	 * lrg_surface_drops_set_angles().
	 *
	 * Since: 0.36
	 */
	props[PROP_RECEDING] = g_param_spec_float ("receding-angle", NULL, "Angle before a drop draws back", 0.0f, 178.0f, 40.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:unevenness:
	 *
	 * lrg_surface_drops_set_unevenness().
	 *
	 * Since: 0.36
	 */
	props[PROP_UNEVENNESS] = g_param_spec_float ("unevenness", NULL, "How much the grip differs from spot to spot", 0.0f, 1.0f, 0.25f, rw);

	/**
	 * LrgSurfaceDropsComponent:spacing:
	 *
	 * How far apart the points may be that keep the film, in metres; 0 leaves the
	 * mesh as it is.
	 *
	 * Since: 0.36
	 */
	props[PROP_SPACING] = g_param_spec_float ("spacing", NULL, "Between the points that keep the film", 0.0f, 1000.0f, 0.01f, rw);

	/**
	 * LrgSurfaceDropsComponent:max-drops:
	 *
	 * The most drops there will be.
	 *
	 * Since: 0.36
	 */
	props[PROP_MAX] = g_param_spec_uint ("max-drops", NULL, "The most drops", 1, LRG_SURFACE_DROPS_MAX, 4096, rw);

	/**
	 * LrgSurfaceDropsComponent:submesh:
	 *
	 * The part of the mesh they lie on, -1 for all of it.
	 *
	 * Since: 0.36
	 */
	props[PROP_SUBMESH] = g_param_spec_int ("submesh", NULL, "The part they lie on", -1, G_MAXINT, -1, rw);

	/**
	 * LrgSurfaceDropsComponent:rain:
	 *
	 * How hard it rains on it, in mm an hour: 2 is a drizzle, 10 rain, 50 a
	 * cloudburst.
	 *
	 * Since: 0.36
	 */
	props[PROP_RAIN] = g_param_spec_float ("rain", NULL, "Rain on it, mm an hour", 0.0f, 10000.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:sweat:
	 *
	 * How much it sweats, in litres an hour for all of a grown person: 0.5 at
	 * work, 1.5 in a race.
	 *
	 * Since: 0.36
	 */
	props[PROP_SWEAT] = g_param_spec_float ("sweat", NULL, "Sweat, litres an hour from a person", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:film:
	 *
	 * How wet it is at first, in millimetres.
	 *
	 * Since: 0.36
	 */
	props[PROP_FILM] = g_param_spec_float ("film", NULL, "Film on it at first, mm", 0.0f, 10.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:uptake:
	 *
	 * How fast it drinks, kg/(m2 s^1/2).
	 *
	 * Since: 0.36
	 */
	props[PROP_UPTAKE] = g_param_spec_float ("uptake", NULL, "How fast it drinks", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:capacity:
	 *
	 * How much it can hold, kg/m2.
	 *
	 * Since: 0.36
	 */
	props[PROP_CAPACITY] = g_param_spec_float ("capacity", NULL, "How much it holds, kg/m2", 0.0f, 10000.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:surface-temperature:
	 *
	 * Of what they lie on, in kelvin; colder than the dew point it sweats.  0: as
	 * warm as the air.
	 *
	 * Since: 0.36
	 */
	props[PROP_SURFACE_TEMPERATURE] = g_param_spec_float ("surface-temperature", NULL, "Of the surface, K", 0.0f, 5000.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:air-temperature:
	 *
	 * In kelvin, where no `air-flow3d` knows better.
	 *
	 * Since: 0.36
	 */
	props[PROP_AIR_TEMPERATURE] = g_param_spec_float ("air-temperature", NULL, "Of the air, K", 1.0f, 5000.0f, 293.15f, rw);

	/**
	 * LrgSurfaceDropsComponent:humidity:
	 *
	 * Of the air, 0 to 1, where no `air-flow3d` knows better.
	 *
	 * Since: 0.36
	 */
	props[PROP_HUMIDITY] = g_param_spec_float ("humidity", NULL, "Of the air", 0.0f, 1.0f, 0.5f, rw);

	/**
	 * LrgSurfaceDropsComponent:transfer:
	 *
	 * How fast air carries steam to and from it, m/s: 0.003 in a still room, 0.02 in
	 * wind; 0: it neither dries nor dews.
	 *
	 * Since: 0.36
	 */
	props[PROP_TRANSFER] = g_param_spec_float ("transfer", NULL, "How fast air carries steam, m/s", 0.0f, 10.0f, 0.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:smallest:
	 *
	 * lrg_surface_drops_renderer_set_smallest().
	 *
	 * Since: 0.36
	 */
	props[PROP_SMALLEST] = g_param_spec_float ("smallest", NULL, "Pixels a drop needs to be drawn as one", 0.1f, 1000.0f, 2.0f, rw);

	/**
	 * LrgSurfaceDropsComponent:sleeps:
	 *
	 * Whether ten steps a second do while nobody has seen it for half a second.
	 *
	 * Since: 0.36
	 */
	props[PROP_SLEEPS] = g_param_spec_boolean ("sleeps", NULL, "Works less while nobody looks", TRUE, rw);

	g_object_class_install_properties (object_class, N_PROPS, props);

	/**
	 * LrgSurfaceDropsComponent::landed:
	 * @self: the component
	 * @x: where, in the world
	 * @y: where
	 * @z: where
	 * @volume: m3
	 * @speed: m/s
	 *
	 * A drop that fell off has landed on something.
	 *
	 * Since: 0.36
	 */
	signals[SIGNAL_LANDED] = g_signal_new ("landed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 5,
	                                       G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_surface_drops_component_init (LrgSurfaceDropsComponent *self)
{
	self->renderer = lrg_surface_drops_renderer_new ();
	self->liquid = g_strdup ("water");
	self->advancing = 70.0f;
	self->receding = 40.0f;
	self->unevenness = 0.25f;
	self->spacing = 0.01f;
	self->max = 4096;
	self->submesh = -1;
	self->air_temperature = 293.15f;
	self->humidity = 0.5f;
	self->smallest = 2.0f;
	self->sleeps = TRUE;
	_lrg_liquid_wind_init (&self->wind);
}

LrgSurfaceDropsComponent *
lrg_surface_drops_component_new (LrgSurfaceDrops *drops)
{
	LrgSurfaceDropsComponent *self = g_object_new (LRG_TYPE_SURFACE_DROPS_COMPONENT, NULL);

	g_return_val_if_fail (drops == NULL || LRG_IS_SURFACE_DROPS (drops), self);
	if (drops != NULL)
	{
		self->drops = g_object_ref (drops);
		self->given = TRUE;
	}
	return self;
}

LrgSurfaceDrops *
lrg_surface_drops_component_get_drops (LrgSurfaceDropsComponent *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS_COMPONENT (self), NULL);
	return self->drops;
}

LrgSurfaceDropsRenderer *
lrg_surface_drops_component_get_renderer (LrgSurfaceDropsComponent *self)
{
	g_return_val_if_fail (LRG_IS_SURFACE_DROPS_COMPONENT (self), NULL);
	return self->renderer;
}
