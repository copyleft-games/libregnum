/* lrg-liquid-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidComponent: grid, flow, buoyancy and surface, wired to a world.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <rlgl.h>

#include "lrg-liquid-component.h"
#include "lrg-liquid-component-private.h"
#include "lrg-liquid-air-private.h"
#include "lrg-liquid-flow-private.h"
#include "../air/lrg-air-grid-private.h"
#include "../graphics/lrg-light-set.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../world3d/components/lrg-water-component.h"

/* ==========================================================================
 * LrgLiquidSourceComponent
 * ========================================================================== */

struct _LrgLiquidSourceComponent
{
	LrgComponent parent_instance;

	gfloat   rate;
	gfloat   radius;
	gfloat   velocity[3];
	gfloat   volume;
	gfloat   fill;
	gboolean jet;
};

G_DEFINE_FINAL_TYPE (LrgLiquidSourceComponent, lrg_liquid_source_component, LRG_TYPE_COMPONENT)

enum
{
	SOURCE_0,
	SOURCE_RATE,
	SOURCE_RADIUS,
	SOURCE_VELOCITY_X,
	SOURCE_VELOCITY_Y,
	SOURCE_VELOCITY_Z,
	SOURCE_VOLUME,
	SOURCE_FILL,
	SOURCE_JET,
	N_SOURCE_PROPS
};

static GParamSpec *source_props[N_SOURCE_PROPS];

static gfloat *
source_field (LrgLiquidSourceComponent *self,
              guint                     prop_id)
{
	switch (prop_id)
	{
	case SOURCE_RATE: return &self->rate;
	case SOURCE_RADIUS: return &self->radius;
	case SOURCE_VELOCITY_X:
	case SOURCE_VELOCITY_Y:
	case SOURCE_VELOCITY_Z: return &self->velocity[prop_id - SOURCE_VELOCITY_X];
	case SOURCE_VOLUME: return &self->volume;
	case SOURCE_FILL: return &self->fill;
	default: return NULL;
	}
}

static void
lrg_liquid_source_component_get_property (GObject    *object,
                                          guint       prop_id,
                                          GValue     *value,
                                          GParamSpec *pspec)
{
	gfloat *field = source_field (LRG_LIQUID_SOURCE_COMPONENT (object), prop_id);

	if (prop_id == SOURCE_JET)
		g_value_set_boolean (value, LRG_LIQUID_SOURCE_COMPONENT (object)->jet);
	else if (field != NULL)
		g_value_set_float (value, *field);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_liquid_source_component_set_property (GObject      *object,
                                          guint         prop_id,
                                          const GValue *value,
                                          GParamSpec   *pspec)
{
	gfloat *field = source_field (LRG_LIQUID_SOURCE_COMPONENT (object), prop_id);

	if (prop_id == SOURCE_JET)
		LRG_LIQUID_SOURCE_COMPONENT (object)->jet = g_value_get_boolean (value);
	else if (field == NULL)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	else if (*field != g_value_get_float (value))
	{
		*field = g_value_get_float (value);
		g_object_notify_by_pspec (object, pspec);
	}
}

static void
lrg_liquid_source_component_class_init (LrgLiquidSourceComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->get_property = lrg_liquid_source_component_get_property;
	object_class->set_property = lrg_liquid_source_component_set_property;

	/**
	 * LrgLiquidSourceComponent:rate:
	 *
	 * What comes in, m3/s; negative for a drain.  Change it to open or close.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_RATE] = g_param_spec_float ("rate", NULL, "Cubic metres a second", -1000.0f, 1000.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:radius:
	 *
	 * How wide it is, in metres.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_RADIUS] = g_param_spec_float ("radius", NULL, "Metres", 0.0f, 1000.0f, 0.2f, rw);

	/**
	 * LrgLiquidSourceComponent:velocity-x:
	 *
	 * Velocity it comes in with.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_VELOCITY_X] = g_param_spec_float ("velocity-x", NULL, "m/s", -100.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:velocity-y:
	 *
	 * Velocity it comes in with, upward.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_VELOCITY_Y] = g_param_spec_float ("velocity-y", NULL, "m/s", -100.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:velocity-z:
	 *
	 * Velocity it comes in with.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_VELOCITY_Z] = g_param_spec_float ("velocity-z", NULL, "m/s", -100.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:volume:
	 *
	 * m3 that are there at once when the level begins.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_VOLUME] = g_param_spec_float ("volume", NULL, "Cubic metres at the start", 0.0f, 1e9f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:fill:
	 *
	 * When the level begins everything joined to this place is full to this
	 * height above the entity, in metres: a pool, a bath, a flooded cellar.
	 * 0 for nothing.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_FILL] = g_param_spec_float ("fill", NULL, "Height of the surface at the start", 0.0f, 1e4f, 0.0f, rw);

	/**
	 * LrgLiquidSourceComponent:jet:
	 *
	 * Whether it is a jet of the #LrgLiquidParticlesComponent whose box it is
	 * in, with its radius and velocity; a rate of 0 closes it.
	 *
	 * Since: 0.34
	 */
	source_props[SOURCE_JET] = g_param_spec_boolean ("jet", NULL, "Comes out as particles", FALSE,
	                                                 G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_SOURCE_PROPS, source_props);
}

static void
lrg_liquid_source_component_init (LrgLiquidSourceComponent *self)
{
	self->radius = 0.2f;
}

LrgLiquidSourceComponent *
lrg_liquid_source_component_new (gfloat rate,
                                 gfloat radius)
{
	return g_object_new (LRG_TYPE_LIQUID_SOURCE_COMPONENT, "rate", rate, "radius", radius, NULL);
}

/* ==========================================================================
 * LrgLiquidComponent
 * ========================================================================== */

struct _LrgLiquidComponent
{
	LrgComponent     parent_instance;

	gchar           *liquid;
	gfloat           size[3];
	gfloat           cell;
	gboolean         follow;
	gboolean         floating;
	gfloat           water_depth;
	gfloat           manning;
	gfloat           rain;
	gboolean         capture;

	LrgAirGrid      *grid;
	gboolean         shared;
	guint            level;
	guint64          serial;
	LrgLiquidFlow   *flow;
	LrgLiquidFloating *floats;      /* shared with others in the world */
	LiquidAir       *air;           /* wind, sound, what is closed to the air */
	gchar           *saved;         /* what a saved game had on these floors */
	GHashTable      *sources;       /* LrgLiquidSourceComponent -> number + 1 */
	LrgWaterSurface *surface;
	gfloat           min[3];
	gfloat           max[3];
	gdouble          time;        /* a float stands still after some days */
};

G_DEFINE_FINAL_TYPE (LrgLiquidComponent, lrg_liquid_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_LIQUID,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_FOLLOW,
	PROP_FLOATING,
	PROP_WATER_DEPTH,
	PROP_MANNING,
	PROP_RAIN,
	PROP_CAPTURE,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

LrgLiquidFloating *
_lrg_liquid_floating_join (LrgDynamicsWorld *physics)
{
	LrgLiquidFloating *self = g_object_get_data (G_OBJECT (physics), "lrg-liquid-floating");

	if (self == NULL)
	{
		self = g_new0 (LrgLiquidFloating, 1);
		self->physics = physics;
		self->buoyancy = lrg_buoyancy_new (physics);
		self->basins = g_hash_table_new_full (NULL, NULL, NULL, g_object_unref);
		g_object_set_data (G_OBJECT (physics), "lrg-liquid-floating", self);
	}
	self->users++;
	return self;
}

void
_lrg_liquid_floating_leave (LrgLiquidFloating *self)
{
	if (--self->users > 0)
		return;
	g_object_set_data (G_OBJECT (self->physics), "lrg-liquid-floating", NULL);
	g_hash_table_unref (self->basins);
	/* somebody may still hold it; it must not go on lifting */
	g_object_run_dispose (G_OBJECT (self->buoyancy));
	g_object_unref (self->buoyancy);
	g_free (self);
}

static void
stop_floating (LrgLiquidComponent *self)
{
	if (self->floats == NULL)
		return;
	if (self->flow != NULL)
		lrg_buoyancy_remove_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow));
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
}

static void
reset (LrgLiquidComponent *self)
{
	if (self->floats != NULL && self->flow != NULL)
		lrg_buoyancy_remove_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow));
	_lrg_liquid_air_leave (self->air, lrg_component_get_world3d (LRG_COMPONENT (self)));
	g_clear_object (&self->flow);
	if (!self->shared)
		g_clear_object (&self->grid);
	g_hash_table_remove_all (self->sources);
}

static LrgLiquid *
get_liquid (LrgLiquidComponent *self)
{
	LrgLiquid *liquid = lrg_liquid_new_preset (self->liquid);

	if (liquid == NULL)
	{
		g_warning ("LrgLiquidComponent: there is no liquid '%s'", self->liquid);
		g_free (self->liquid);
		self->liquid = g_strdup ("water");
		liquid = lrg_liquid_new_preset (NULL);
	}
	return liquid;
}

static void
ensure_flow (LrgLiquidComponent *self,
             LrgWorld3D         *world,
             LrgEntity3D        *entity)
{
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	g_autoptr(LrgLiquid)      liquid = NULL;
	gfloat                    position[3];
	guint                     k;

	if (self->flow != NULL || !(self->size[0] > 0.0f && self->size[1] > 0.0f && self->size[2] > 0.0f))
		return;
	lrg_entity3d_get_world_position (entity, position);
	for (k = 0; k < 3; k++)
	{
		self->min[k] = position[k] - 0.5f * self->size[k];
		self->max[k] = position[k] + 0.5f * self->size[k];
	}
	if (self->grid == NULL)
	{
		self->grid = lrg_air_grid_new (self->min, self->size, 0.5f * self->cell);
		self->level = 1;
		lrg_air_grid_set_skip_movers (self->grid, TRUE);
		_lrg_air_grid_set_only_cells (self->grid);
		lrg_air_grid_sync_world (self->grid, world);
		lrg_air_grid_update (self->grid);
	}
	snapshot = lrg_air_grid_ref_snapshot (self->grid);
	if (snapshot == NULL)
		return;
	self->serial = lrg_air_snapshot_get_serial (snapshot);
	liquid = get_liquid (self);
	self->flow = lrg_liquid_flow_new (liquid, snapshot, self->level, self->min, self->max);
	lrg_liquid_flow_set_roughness (self->flow, self->manning);
	lrg_liquid_flow_set_rain (self->flow, self->rain);
	lrg_liquid_setup_surface (liquid, self->surface);
	if (self->floats != NULL)
		lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow));
}

/* Springs, baths and drains in the box. */
static void
ensure_sources (LrgLiquidComponent *self,
                LrgWorld3D         *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_SOURCE_COMPONENT);
	GHashTableIter       iter;
	gpointer             key;
	gpointer             value;
	guint                i;

	/* what was taken out of the level gives nothing any more */
	g_hash_table_iter_init (&iter, self->sources);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		if (g_ptr_array_find (all, key, NULL))
			continue;
		lrg_liquid_flow_set_source_rate (self->flow, GPOINTER_TO_UINT (value) - 1, 0.0f);
		g_hash_table_iter_remove (&iter);
	}

	for (i = 0; i < all->len; i++)
	{
		LrgLiquidSourceComponent *s = g_ptr_array_index (all, i);
		LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (s));
		gfloat                    p[3];
		gfloat                    rate;
		guint                     number;

		if (entity == NULL || s->jet)
			continue;
		lrg_entity3d_get_world_position (entity, p);
		if (p[0] < self->min[0] || p[0] > self->max[0] || p[1] < self->min[1] || p[1] > self->max[1] ||
		    p[2] < self->min[2] || p[2] > self->max[2])
			continue;
		rate = lrg_component_get_enabled (LRG_COMPONENT (s)) && lrg_entity3d_is_active_in_hierarchy (entity) ? s->rate : 0.0f;
		number = GPOINTER_TO_UINT (g_hash_table_lookup (self->sources, s));
		if (number == 0)
		{
			gfloat *last = g_new (gfloat, 1);

			*last = rate;
			number = lrg_liquid_flow_add_source (self->flow, p, s->radius, rate, s->velocity) + 1;
			g_hash_table_insert (self->sources, g_object_ref (s), GUINT_TO_POINTER (number));
			g_object_set_data_full (G_OBJECT (s), "lrg-liquid-rate", last, g_free);
			if (s->fill > 0.0f)
				lrg_liquid_flow_fill (self->flow, p, p[1] + s->fill);
			if (s->volume > 0.0f)
				lrg_liquid_flow_add_volume (self->flow, p, s->radius, s->volume, s->velocity);
		}
		else
		{
			gfloat *last = g_object_get_data (G_OBJECT (s), "lrg-liquid-rate");

			lrg_liquid_flow_set_source_point (self->flow, number - 1, p);

			if (last != NULL && *last != rate)
			{
				*last = rate;
				lrg_liquid_flow_set_source_rate (self->flow, number - 1, rate);
			}
		}
	}
}

static gboolean
water_is_gone (gpointer key,
               gpointer value,
               gpointer user_data)
{
	gpointer *what = user_data;     /* the components there are, and who floats */

	if (g_ptr_array_find (what[0], key, NULL))
		return FALSE;
	lrg_buoyancy_remove_field (what[1], LRG_LIQUID_FIELD (value));
	return TRUE;
}

static void
ensure_buoyancy (LrgLiquidComponent *self,
                 LrgWorld3D         *world)
{
	LrgDynamicsWorld    *physics = lrg_world3d_get_physics (world);
	g_autoptr(GPtrArray) waters = NULL;
	gpointer             what[2];
	guint                i;

	if (self->floats != NULL && (!self->floating || physics != self->floats->physics))
		stop_floating (self);
	if (physics == NULL || !self->floating)
		return;
	if (self->floats == NULL)
	{
		self->floats = _lrg_liquid_floating_join (physics);
		if (self->flow != NULL)
			lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (self->flow));
	}
	waters = lrg_world3d_get_components_of_type (world, LRG_TYPE_WATER_COMPONENT);
	what[0] = waters;
	what[1] = self->floats->buoyancy;
	g_hash_table_foreach_remove (self->floats->basins, water_is_gone, what);
	for (i = 0; i < waters->len; i++)
	{
		LrgWaterComponent *water = g_ptr_array_index (waters, i);

		if (g_hash_table_lookup (self->floats->basins, water) == NULL)
		{
			g_autoptr(LrgLiquid) liquid = get_liquid (self);
			LrgLiquidBasin      *basin = lrg_liquid_basin_new_from_water (liquid, water, self->water_depth);

			lrg_buoyancy_add_field (self->floats->buoyancy, LRG_LIQUID_FIELD (basin));
			g_hash_table_insert (self->floats->basins, water, basin);
		}
	}
}

/* A component that is switched off, or whose entity leaves, lets go of the
 * bodies: buoyancy hears the physics, not the entity. */
static void
on_enabled (LrgLiquidComponent *self)
{
	if (lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	_lrg_liquid_air_leave (self->air, lrg_component_get_world3d (LRG_COMPONENT (self)));
	stop_floating (self);
}

static void
lrg_liquid_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	_lrg_liquid_air_leave (LRG_LIQUID_COMPONENT (component)->air, world);
	stop_floating (LRG_LIQUID_COMPONENT (component));
}

static void
lrg_liquid_component_fixed_update (LrgComponent *component,
                                   gfloat        step)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgWorld3D         *world = lrg_component_get_world3d (component);

	if (entity == NULL || world == NULL)
		return;
	ensure_flow (self, world, entity);
	ensure_buoyancy (self, world);
	_lrg_liquid_air_step (self->air, world, self->flow, self->floats != NULL ? self->floats->buoyancy : NULL, self->grid, step);
	if (self->flow == NULL)
		return;
	ensure_sources (self, world);
	/* after what a level begins with */
	if (self->saved != NULL)
	{
		(void) _lrg_liquid_flow_from_text (self->flow, self->saved);
		g_clear_pointer (&self->saved, g_free);
	}
	lrg_liquid_flow_advance (self->flow, step);
}

static void
lrg_liquid_component_update (LrgComponent *component,
                             gfloat        delta)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);
	LrgWorld3D         *world = lrg_component_get_world3d (component);

	if (delta > 0.0f)
		self->time += delta;
	if (self->flow == NULL || world == NULL)
		return;
	if (self->follow && !self->shared)
	{
		lrg_air_grid_sync_world (self->grid, world);
		lrg_air_grid_update (self->grid);
	}
	if (self->follow || self->shared)
	{
		g_autoptr(LrgAirSnapshot) snapshot = lrg_air_grid_ref_snapshot (self->grid);

		if (lrg_air_snapshot_get_serial (snapshot) != self->serial)
		{
			self->serial = lrg_air_snapshot_get_serial (snapshot);
			lrg_liquid_flow_set_snapshot (self->flow, snapshot);
		}
	}
}

/* What the draw callback needs (the list owns it). */
typedef struct
{
	LrgLiquidComponent *self;
	gfloat              eye[3];
} LiquidDraw;

static void
liquid_draw_free (gpointer data)
{
	LiquidDraw *d = data;

	g_object_unref (d->self);
	g_free (d);
}

static void
draw_liquid (const LrgRenderItem *item,
             LrgRenderCategory    category,
             gpointer             pass_data)
{
	LiquidDraw            *d = item->user_data;
	LrgWaterSurface       *surface = d->self->surface;
	LrgWorld3DRenderer    *renderer = LRG_IS_WORLD3D_RENDERER (pass_data) ? LRG_WORLD3D_RENDERER (pass_data) : NULL;
	LrgLightSet           *lights = renderer != NULL ? lrg_world3d_renderer_get_light_set (renderer) : NULL;
	g_autoptr(LrgLightSet) previous = NULL;

	if (category != LRG_RENDER_CATEGORY_TRANSPARENT)
		return;
	if (renderer != NULL && lrg_world3d_renderer_is_depth_pass (renderer))
	{
		lrg_water_surface_draw_depth (surface, (gfloat) d->self->time);
		return;
	}
	rlDrawRenderBatchActive ();
	if (renderer != NULL)
	{
		gfloat   sun[3];
		GrlColor glint = { 255, 242, 217, 255 };

		lrg_world3d_renderer_get_sun_direction (renderer, sun);
		lrg_water_surface_set_sun (surface, sun, &glint);
	}
	if (d->self->capture)
		lrg_water_surface_capture_scene (surface);
	else
		lrg_water_surface_drop_scene (surface);
	if (lrg_light_set_get_bound () != NULL)
		previous = g_object_ref (lrg_light_set_get_bound ());
	if (lights != NULL)
		lrg_light_set_bind (lights);
	lrg_water_surface_draw (surface, d->eye, (gfloat) d->self->time);
	rlDrawRenderBatchActive ();
	if (previous != NULL)
		lrg_light_set_bind (previous);
	else
		lrg_light_set_unbind ();
}

static void
lrg_liquid_component_collect_render (LrgComponent  *component,
                                     LrgRenderList *list)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (component);
	LrgRenderItem       item;
	LrgBoundingBox3D    local;
	LiquidDraw         *d;

	if (entity == NULL || self->flow == NULL || lrg_liquid_flow_get_n_wet (self->flow, NULL) == 0)
		return;
	lrg_liquid_flow_update_surface (self->flow, self->surface);
	lrg_render_item_init_for_entity (&item, entity, component);
	memset (item.world_matrix, 0, sizeof item.world_matrix);
	item.world_matrix[0] = item.world_matrix[5] = item.world_matrix[10] = item.world_matrix[15] = 1.0f;
	local.min.x = self->min[0];
	local.min.y = self->min[1];
	local.min.z = self->min[2];
	local.max.x = self->max[0];
	local.max.y = self->max[1];
	local.max.z = self->max[2];
	item.kind = LRG_RENDER_ITEM_CUSTOM;
	item.flags = (LrgRenderItemFlags) (LRG_RENDER_ITEM_FLAG_TRANSPARENT | LRG_RENDER_ITEM_FLAG_DOUBLE_SIDED |
	                                   LRG_RENDER_ITEM_FLAG_DRAWS_DEPTH);
	item.sort_key = ((guint64) LRG_RENDER_ITEM_CUSTOM << 56) | 0x201u;
	lrg_render_item_set_local_bounds (&item, &local);
	if (!lrg_render_list_accepts (list, &item))
		return;
	d = g_new0 (LiquidDraw, 1);
	d->self = g_object_ref (self);
	lrg_render_list_get_eye (list, d->eye);
	item.draw_func = draw_liquid;
	item.user_data = d;
	item.user_data_destroy = liquid_draw_free;
	lrg_render_list_add (list, &item);
}

static gboolean
lrg_liquid_component_get_bounds (LrgComponent     *component,
                                 LrgBoundingBox3D *out_local)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);

	out_local->min.x = -0.5f * self->size[0];
	out_local->min.y = -0.5f * self->size[1];
	out_local->min.z = -0.5f * self->size[2];
	out_local->max.x = 0.5f * self->size[0];
	out_local->max.y = 0.5f * self->size[1];
	out_local->max.z = 0.5f * self->size[2];
	return self->size[0] > 0.0f;
}

static void
lrg_liquid_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LIQUID: g_value_set_string (value, self->liquid); break;
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z: g_value_set_float (value, self->size[prop_id - PROP_SIZE_X]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_FOLLOW: g_value_set_boolean (value, self->follow); break;
	case PROP_FLOATING: g_value_set_boolean (value, self->floating); break;
	case PROP_WATER_DEPTH: g_value_set_float (value, self->water_depth); break;
	case PROP_MANNING: g_value_set_float (value, self->manning); break;
	case PROP_RAIN: g_value_set_float (value, self->rain); break;
	case PROP_CAPTURE: g_value_set_boolean (value, self->capture); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_LIQUID:
		g_free (self->liquid);
		self->liquid = g_value_dup_string (value);
		reset (self);
		break;
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z:
		self->size[prop_id - PROP_SIZE_X] = g_value_get_float (value);
		reset (self);
		break;
	case PROP_CELL:
		self->cell = g_value_get_float (value);
		reset (self);
		break;
	case PROP_FOLLOW: self->follow = g_value_get_boolean (value); break;
	case PROP_FLOATING: self->floating = g_value_get_boolean (value); break;
	case PROP_WATER_DEPTH: self->water_depth = g_value_get_float (value); break;
	case PROP_MANNING:
		self->manning = g_value_get_float (value);
		if (self->flow != NULL)
			lrg_liquid_flow_set_roughness (self->flow, self->manning);
		break;
	case PROP_RAIN:
		self->rain = g_value_get_float (value);
		if (self->flow != NULL)
			lrg_liquid_flow_set_rain (self->flow, self->rain);
		break;
	case PROP_CAPTURE: self->capture = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_liquid_component_dispose (GObject *object)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (object);

	g_clear_pointer (&self->air, _lrg_liquid_air_free);
	stop_floating (self);
	g_clear_object (&self->flow);
	g_clear_object (&self->grid);
	g_clear_object (&self->surface);
	g_clear_pointer (&self->sources, g_hash_table_unref);
	G_OBJECT_CLASS (lrg_liquid_component_parent_class)->dispose (object);
}

static void
lrg_liquid_component_finalize (GObject *object)
{
	g_free (LRG_LIQUID_COMPONENT (object)->liquid);
	g_free (LRG_LIQUID_COMPONENT (object)->saved);
	G_OBJECT_CLASS (lrg_liquid_component_parent_class)->finalize (object);
}

static void
lrg_liquid_component_class_init (LrgLiquidComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_liquid_component_dispose;
	object_class->finalize = lrg_liquid_component_finalize;
	object_class->get_property = lrg_liquid_component_get_property;
	object_class->set_property = lrg_liquid_component_set_property;
	component_class->fixed_update = lrg_liquid_component_fixed_update;
	component_class->update = lrg_liquid_component_update;
	component_class->collect_render = lrg_liquid_component_collect_render;
	component_class->get_bounds = lrg_liquid_component_get_bounds;
	component_class->world_exited = lrg_liquid_component_world_exited;

	/**
	 * LrgLiquidComponent:liquid:
	 *
	 * A preset of #LrgLiquid.
	 *
	 * Since: 0.34
	 */
	props[PROP_LIQUID] = g_param_spec_string ("liquid", NULL, "What flows", "water", rw);

	/**
	 * LrgLiquidComponent:size-x:
	 *
	 * Size of the box around the entity in which liquid flows, m.  0 for
	 * none: bodies still float in drawn water.
	 *
	 * Since: 0.34
	 */
	props[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Size of the box", 0.0f, 4096.0f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:size-y:
	 *
	 * Its height.
	 *
	 * Since: 0.34
	 */
	props[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Height of the box", 0.0f, 4096.0f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:size-z:
	 *
	 * Its depth.
	 *
	 * Since: 0.34
	 */
	props[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Depth of the box", 0.0f, 4096.0f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:cell:
	 *
	 * Edge of a cell in metres.
	 *
	 * Since: 0.34
	 */
	props[PROP_CELL] = g_param_spec_float ("cell", NULL, "Edge of a cell", 0.02f, 8.0f, 0.25f, rw);

	/**
	 * LrgLiquidComponent:follow:
	 *
	 * Whether doors and destruction change where the liquid goes.
	 *
	 * Since: 0.34
	 */
	props[PROP_FOLLOW] = g_param_spec_boolean ("follow", NULL, "Follow changes of the level", TRUE, rw);

	/**
	 * LrgLiquidComponent:floating:
	 *
	 * Whether liquid acts on the bodies of the world.
	 *
	 * Since: 0.34
	 */
	props[PROP_FLOATING] = g_param_spec_boolean ("floating", NULL, "Bodies float", TRUE, rw);

	/**
	 * LrgLiquidComponent:water-depth:
	 *
	 * How deep the water of #LrgWaterComponent is, m, for the bodies in it.
	 *
	 * Since: 0.34
	 */
	props[PROP_WATER_DEPTH] = g_param_spec_float ("water-depth", NULL, "Depth of drawn water", 0.0f, 1e5f, 50.0f, rw);

	/**
	 * LrgLiquidComponent:roughness:
	 *
	 * Manning's n of the floors (lrg_liquid_flow_set_roughness()).
	 *
	 * Since: 0.34
	 */
	props[PROP_MANNING] = g_param_spec_float ("roughness", NULL, "Manning's n of the floors", 0.0f, 1.0f, 0.012f, rw);

	/**
	 * LrgLiquidComponent:rain:
	 *
	 * Rain on every floor under the open sky, mm an hour.
	 *
	 * Since: 0.34
	 */
	props[PROP_RAIN] = g_param_spec_float ("rain", NULL, "Rain in mm an hour", 0.0f, 1e5f, 0.0f, rw);

	/**
	 * LrgLiquidComponent:capture:
	 *
	 * Whether the frame is copied, for reflection and to look through the
	 * surface.
	 *
	 * Since: 0.34
	 */
	props[PROP_CAPTURE] = g_param_spec_boolean ("capture", NULL, "See through the surface", TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_liquid_component_init (LrgLiquidComponent *self)
{
	self->liquid = g_strdup ("water");
	self->cell = 0.25f;
	self->follow = TRUE;
	self->floating = TRUE;
	self->water_depth = 50.0f;
	self->manning = 0.012f;
	self->capture = TRUE;
	self->surface = lrg_water_surface_new ();
	self->air = _lrg_liquid_air_new ();
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
	self->sources = g_hash_table_new_full (NULL, NULL, g_object_unref, NULL);
	lrg_water_surface_set_ripples (self->surface, 0.05f, 1.5f, 0.1f);
}

LrgLiquidComponent *
lrg_liquid_component_new (const gchar *liquid,
                          gfloat       size_x,
                          gfloat       size_y,
                          gfloat       size_z)
{
	return g_object_new (LRG_TYPE_LIQUID_COMPONENT, "liquid", liquid != NULL ? liquid : "water", "size-x", size_x,
	                     "size-y", size_y, "size-z", size_z, NULL);
}

void
lrg_liquid_component_set_grid (LrgLiquidComponent *self,
                               LrgAirGrid         *grid,
                               guint               level)
{
	g_return_if_fail (LRG_IS_LIQUID_COMPONENT (self));
	g_return_if_fail (grid == NULL || LRG_IS_AIR_GRID (grid));
	g_return_if_fail (level < LRG_AIR_N_LEVELS);
	reset (self);
	g_set_object (&self->grid, grid);
	self->shared = grid != NULL;
	self->level = level;
}

void
_lrg_liquid_component_restore (gpointer     component,
                               const gchar *text)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);

	g_free (self->saved);
	self->saved = g_strdup (text);
}

void
_lrg_liquid_component_prepare (gpointer component)
{
	LrgLiquidComponent *self = LRG_LIQUID_COMPONENT (component);
	LrgEntity3D        *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgWorld3D         *world = lrg_component_get_world3d (LRG_COMPONENT (self));

	if (entity != NULL && world != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)) && lrg_entity3d_is_active_in_hierarchy (entity))
		ensure_flow (self, world, entity);
}

LrgLiquidFlow *
lrg_liquid_component_get_flow (LrgLiquidComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_COMPONENT (self), NULL);
	return self->flow;
}

LrgBuoyancy *
lrg_liquid_component_get_buoyancy (LrgLiquidComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_COMPONENT (self), NULL);
	return self->floats != NULL ? self->floats->buoyancy : NULL;
}

LrgWaterSurface *
lrg_liquid_component_get_surface (LrgLiquidComponent *self)
{
	g_return_val_if_fail (LRG_IS_LIQUID_COMPONENT (self), NULL);
	return self->surface;
}
