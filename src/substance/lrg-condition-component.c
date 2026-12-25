/* lrg-condition-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-asset-manager.h"
#include "../core/lrg-engine.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-camera3d.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-condition-component.h"
#include "lrg-condition-private.h"

/* Where a world has its LrgConditionWorldComponent. */
#define IN_WORLD "lrg-condition-world"

/* ==========================================================================
 * The level
 * ========================================================================== */

struct _LrgConditionWorldComponent
{
	LrgComponent         parent_instance;
	gchar               *kinds;
	gchar               *settings;
	gdouble              temperature;
	gdouble              humidity;
	gdouble              wind;
	gdouble              rain;         /* mm/h */
	gdouble              speed;
	gdouble              time;
	LrgConditionStore   *store;
	gboolean             tried;        /* it was looked whether anything is on */
	gboolean             told;         /* the store knows the weather */
};

G_DEFINE_FINAL_TYPE (LrgConditionWorldComponent, lrg_condition_world_component, LRG_TYPE_COMPONENT)

enum
{
	WORLD_0,
	WORLD_KINDS,
	WORLD_SETTINGS,
	WORLD_TEMPERATURE,
	WORLD_HUMIDITY,
	WORLD_WIND,
	WORLD_RAIN,
	WORLD_SPEED,
	WORLD_TIME,
	WORLD_N
};

static GParamSpec *world_properties[WORLD_N];

/* What a component has of its own, on top of @self: a text of names switches on. */
static gboolean
settings_overlay (LrgConditionSettings *self,
                  const gchar          *kinds,
                  const gchar          *data)
{
	g_autoptr(GError) error = NULL;

	if (kinds != NULL && *kinds != '\0')
		g_object_set (self, "enabled", strcmp (kinds, "none") != 0, "kinds", kinds, NULL);
	if (data != NULL && *data != '\0' && !lrg_condition_settings_apply_data (self, data, -1, &error))
	{
		g_warning ("%s", error->message);
		return FALSE;
	}
	return TRUE;
}

static LrgConditionSettings *
settings_of_project (void)
{
	LrgAssetManager      *assets = lrg_engine_get_asset_manager (lrg_engine_get_default ());
	const gchar          *root = assets != NULL ? lrg_asset_manager_get_project_root (assets) : NULL;
	LrgConditionSettings *settings = NULL;
	g_autoptr(GError)     error = NULL;

	if (root != NULL)
		settings = lrg_condition_settings_new_for_project (root, &error);
	if (error != NULL)
		g_warning ("%s", error->message);
	return settings != NULL ? settings : lrg_condition_settings_new ();
}

/* Whether a thing of the level is switched on for itself. */
static gboolean
any_thing_on (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CONDITION_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		g_autofree gchar *kinds = NULL;
		g_autofree gchar *data = NULL;

		g_object_get (all->pdata[i], "kinds", &kinds, "settings", &data, NULL);
		if ((kinds != NULL && *kinds != '\0') || (data != NULL && *data != '\0'))
			return TRUE;
	}
	return FALSE;
}

LrgConditionStore *
lrg_condition_world_component_get_store (LrgConditionWorldComponent *self)
{
	LrgWorld3D *world;

	g_return_val_if_fail (LRG_IS_CONDITION_WORLD_COMPONENT (self), NULL);

	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	if (self->store == NULL && !self->tried && world != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)))
	{
		g_autoptr(LrgConditionSettings) settings = settings_of_project ();

		self->tried = TRUE;
		(void) settings_overlay (settings, self->kinds, self->settings);
		if (_lrg_condition_settings_on (settings) || any_thing_on (world))
		{
			g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();

			self->store = lrg_condition_store_new (kinds, self->time);
			lrg_condition_store_set_settings (self->store, settings);
			self->told = FALSE;
		}
	}
	return self->store;
}

static void
lrg_condition_world_component_update (LrgComponent *component,
                                      gfloat        delta)
{
	LrgConditionWorldComponent *self = LRG_CONDITION_WORLD_COMPONENT (component);
	LrgCamera                  *camera;
	gfloat                      eye[3];
	gboolean                    seen = FALSE;

	if (lrg_condition_world_component_get_store (self) == NULL)
		return;
	if (!self->told)
	{
		LrgConditionWeather weather;

		lrg_condition_weather_init (&weather);
		weather.temperature = self->temperature + 273.15;
		weather.humidity = self->humidity;
		weather.wind = self->wind;
		weather.rain = self->rain / 3600.0;
		lrg_condition_store_set_weather (self->store, 0, &weather);
		self->told = TRUE;
	}
	self->time += MAX (delta, 0.0f) * self->speed;
	camera = lrg_world3d_get_active_camera (lrg_component_get_world3d (component));
	if (LRG_IS_CAMERA3D (camera))
	{
		g_autoptr(GrlVector3) at = lrg_camera3d_get_position (LRG_CAMERA3D (camera));

		eye[0] = at->x;
		eye[1] = at->y;
		eye[2] = at->z;
		seen = TRUE;
	}
	lrg_condition_store_update (self->store, self->time, seen ? eye : NULL, seen ? 3 : 0);
}

/* What was remembered goes with the world, or when it is switched off. */
static void
forget_all (LrgConditionWorldComponent *self)
{
	g_clear_object (&self->store);
	self->tried = FALSE;
}

static void
lrg_condition_world_component_world_entered (LrgComponent *component,
                                             LrgWorld3D   *world)
{
	/* the first one counts */
	if (g_object_get_data (G_OBJECT (world), IN_WORLD) == NULL)
		g_object_set_data (G_OBJECT (world), IN_WORLD, component);
}

static void
lrg_condition_world_component_world_exited (LrgComponent *component,
                                            LrgWorld3D   *world)
{
	if (g_object_get_data (G_OBJECT (world), IN_WORLD) == component)
		g_object_set_data (G_OBJECT (world), IN_WORLD, NULL);
	forget_all (LRG_CONDITION_WORLD_COMPONENT (component));
}

static void
lrg_condition_world_component_finalize (GObject *object)
{
	LrgConditionWorldComponent *self = LRG_CONDITION_WORLD_COMPONENT (object);

	g_clear_object (&self->store);
	g_free (self->kinds);
	g_free (self->settings);
	G_OBJECT_CLASS (lrg_condition_world_component_parent_class)->finalize (object);
}

static void
lrg_condition_world_component_get_property (GObject    *object,
                                            guint       prop_id,
                                            GValue     *value,
                                            GParamSpec *pspec)
{
	LrgConditionWorldComponent *self = LRG_CONDITION_WORLD_COMPONENT (object);

	switch (prop_id)
	{
	case WORLD_KINDS:       g_value_set_string (value, self->kinds); break;
	case WORLD_SETTINGS:    g_value_set_string (value, self->settings); break;
	case WORLD_TEMPERATURE: g_value_set_double (value, self->temperature); break;
	case WORLD_HUMIDITY:    g_value_set_double (value, self->humidity); break;
	case WORLD_WIND:        g_value_set_double (value, self->wind); break;
	case WORLD_RAIN:        g_value_set_double (value, self->rain); break;
	case WORLD_SPEED:       g_value_set_double (value, self->speed); break;
	case WORLD_TIME:        g_value_set_double (value, self->time); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* The store, when there is one, has new settings at once. */
static void
settings_changed (LrgConditionWorldComponent *self)
{
	g_autoptr(LrgConditionSettings) settings = NULL;

	self->tried = FALSE;
	if (self->store == NULL)
		return;
	settings = settings_of_project ();
	(void) settings_overlay (settings, self->kinds, self->settings);
	lrg_condition_store_set_settings (self->store, settings);
}

static void
lrg_condition_world_component_set_property (GObject      *object,
                                            guint         prop_id,
                                            const GValue *value,
                                            GParamSpec   *pspec)
{
	LrgConditionWorldComponent *self = LRG_CONDITION_WORLD_COMPONENT (object);

	switch (prop_id)
	{
	case WORLD_KINDS:
		if (g_set_str (&self->kinds, g_value_get_string (value)))
			settings_changed (self);
		break;
	case WORLD_SETTINGS:
		if (g_set_str (&self->settings, g_value_get_string (value)))
			settings_changed (self);
		break;
	case WORLD_TEMPERATURE: self->temperature = g_value_get_double (value); self->told = FALSE; break;
	case WORLD_HUMIDITY:    self->humidity = g_value_get_double (value); self->told = FALSE; break;
	case WORLD_WIND:        self->wind = g_value_get_double (value); self->told = FALSE; break;
	case WORLD_RAIN:        self->rain = g_value_get_double (value); self->told = FALSE; break;
	case WORLD_SPEED:       self->speed = g_value_get_double (value); break;
	case WORLD_TIME:        self->time = g_value_get_double (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_condition_world_component_class_init (LrgConditionWorldComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_condition_world_component_finalize;
	object_class->get_property = lrg_condition_world_component_get_property;
	object_class->set_property = lrg_condition_world_component_set_property;
	component_class->update = lrg_condition_world_component_update;
	component_class->world_entered = lrg_condition_world_component_world_entered;
	component_class->world_exited = lrg_condition_world_component_world_exited;

	/**
	 * LrgConditionWorldComponent:kinds:
	 *
	 * What is remembered in this level: "water, rust, mud", or "all"; "none" for
	 * nothing, whatever the project says; empty for what the project says.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_KINDS] = g_param_spec_string ("kinds", NULL, "What is remembered", NULL, flags);

	/**
	 * LrgConditionWorldComponent:settings:
	 *
	 * What else is other than in the project, as lrg_condition_settings_apply_data()
	 * takes it: "rust-speed: 10".
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_SETTINGS] = g_param_spec_string ("settings", NULL, "Other numbers", NULL, flags);

	/**
	 * LrgConditionWorldComponent:temperature:
	 *
	 * Degrees Celsius of the air.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_TEMPERATURE] = g_param_spec_double ("temperature", NULL, "Degrees Celsius", -100.0, 1000.0, 15.0, flags);

	/**
	 * LrgConditionWorldComponent:humidity:
	 *
	 * Relative, 0 to 1.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_HUMIDITY] = g_param_spec_double ("humidity", NULL, "Relative", 0.0, 1.0, 0.7, flags);

	/**
	 * LrgConditionWorldComponent:wind:
	 *
	 * Along surfaces, m/s.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_WIND] = g_param_spec_double ("wind", NULL, "m/s", 0.0, 200.0, 1.0, flags);

	/**
	 * LrgConditionWorldComponent:rain:
	 *
	 * Millimetres an hour.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_RAIN] = g_param_spec_double ("rain", NULL, "mm/h", 0.0, 3600.0, 0.0, flags);

	/**
	 * LrgConditionWorldComponent:speed:
	 *
	 * Seconds of the world in a second of play.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_SPEED] = g_param_spec_double ("speed", NULL, "Seconds in a second", 0.0, 1e9, 1.0, flags);

	/**
	 * LrgConditionWorldComponent:time:
	 *
	 * Seconds of the world.  Things take no notice when it is set back.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_TIME] = g_param_spec_double ("time", NULL, "Seconds of the world", -1e12, 1e12, 0.0, flags);
	g_object_class_install_properties (object_class, WORLD_N, world_properties);
}

static void
lrg_condition_world_component_init (LrgConditionWorldComponent *self)
{
	self->temperature = 15.0;
	self->humidity = 0.7;
	self->wind = 1.0;
	self->speed = 1.0;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (forget_all), NULL);
}

LrgConditionWorldComponent *
lrg_condition_world_component_new (void)
{
	return g_object_new (LRG_TYPE_CONDITION_WORLD_COMPONENT, NULL);
}

/* ==========================================================================
 * A thing
 * ========================================================================== */

struct _LrgConditionComponent
{
	LrgComponent       parent_instance;
	gchar             *material;
	gdouble            thickness;
	gchar             *kinds;
	gchar             *settings;
	gdouble            shelter;
	guint              spots;
	guint32            id;
	LrgConditionStore *store;      /* that knows it */
	gfloat             at[16];     /* where it was told to be */
};

G_DEFINE_FINAL_TYPE (LrgConditionComponent, lrg_condition_component, LRG_TYPE_COMPONENT)

enum
{
	THING_0,
	THING_MATERIAL,
	THING_THICKNESS,
	THING_KINDS,
	THING_SETTINGS,
	THING_SHELTER,
	THING_SPOTS,
	THING_N
};

static GParamSpec *thing_properties[THING_N];

static LrgConditionStore *
store_of (LrgConditionComponent *self)
{
	LrgWorld3D   *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	LrgComponent *level = world != NULL ? g_object_get_data (G_OBJECT (world), IN_WORLD) : NULL;

	return level != NULL && lrg_component_get_enabled (level)
	       ? lrg_condition_world_component_get_store (LRG_CONDITION_WORLD_COMPONENT (level)) : NULL;
}

static LrgConditionSurface *
surface_of (LrgConditionComponent *self,
            LrgEntity3D           *entity)
{
	LrgComponent           *drawn = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	const LrgMeshData      *mesh = drawn != NULL ? lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (drawn)) : NULL;
	g_autoptr(LrgMeshData)  copy = NULL;
	const gfloat           *positions;
	const guint32          *indices;
	gsize                   n_floats;
	gsize                   n_indices;

	if (mesh == NULL && drawn != NULL)
	{
		GrlModel *model = lrg_mesh_renderer_component_get_model (LRG_MESH_RENDERER_COMPONENT (drawn));

		if (model != NULL)
			mesh = copy = lrg_mesh_data_new_from_model (model, NULL);
	}
	if (mesh == NULL)
		return NULL;
	positions = lrg_mesh_data_get_positions (mesh, &n_floats);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	if (positions == NULL || indices == NULL)
		return NULL;
	return lrg_condition_surface_new_mesh (positions, n_floats, lrg_mesh_data_get_uvs (mesh, NULL), indices, n_indices, self->spots, NULL);
}

static void
leave (LrgConditionComponent *self)
{
	/* what was remembered stays, for when it comes back */
	if (self->store != NULL)
		lrg_condition_store_remove (self->store, self->id, FALSE);
	g_clear_object (&self->store);
}

static void
join (LrgConditionComponent *self,
      LrgConditionStore     *store)
{
	LrgEntity3D                     *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	g_autoptr(LrgConditionSurface)   surface = NULL;
	g_autoptr(LrgConditionSettings)  own = NULL;
	g_autofree gchar                *path = NULL;
	LrgConditionThing                thing = { 0 };

	if (entity == NULL)
		return;
	if ((self->kinds != NULL && *self->kinds != '\0') || (self->settings != NULL && *self->settings != '\0'))
	{
		LrgConditionSettings *level = lrg_condition_store_get_settings (store);

		own = level != NULL ? lrg_condition_settings_copy (level) : lrg_condition_settings_new ();
		(void) settings_overlay (own, self->kinds, self->settings);
	}
	self->store = g_object_ref (store);
	if (!_lrg_condition_settings_on (own != NULL ? own : lrg_condition_store_get_settings (store)))
		return;
	path = lrg_entity3d_get_path (entity);
	self->id = path != NULL ? g_str_hash (path) : 0;
	surface = surface_of (self, entity);
	thing.surface = surface;
	thing.area = 1.0;
	thing.settings = own;
	thing.shelter = self->shelter;
	(void) lrg_condition_traits_init (&thing.traits, NULL, self->material, self->thickness);
	lrg_entity3d_get_world_matrix (entity, self->at);
	memcpy (thing.position, self->at + 12, sizeof thing.position);
	lrg_condition_store_add (store, self->id, &thing);
	lrg_condition_store_set_pose (store, self->id, self->at, 1, NULL);
}

static void
lrg_condition_component_update (LrgComponent *component,
                                gfloat        delta)
{
	LrgConditionComponent *self = LRG_CONDITION_COMPONENT (component);
	LrgConditionStore     *store = store_of (self);
	gfloat                 now[16];

	if (store != self->store)
	{
		leave (self);
		if (store != NULL)
			join (self, store);
		return;
	}
	if (self->store == NULL)
		return;
	lrg_entity3d_get_world_matrix (lrg_component_get_entity (component), now);
	if (memcmp (now, self->at, sizeof now) == 0)
		return;
	memcpy (self->at, now, sizeof now);
	lrg_condition_store_move (self->store, self->id, now + 12);
	lrg_condition_store_set_pose (self->store, self->id, now, 1, NULL);
}

static void
lrg_condition_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	leave (LRG_CONDITION_COMPONENT (component));
}

const LrgCondition *
lrg_condition_component_get_condition (LrgConditionComponent *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_COMPONENT (self), NULL);
	return self->store != NULL ? lrg_condition_store_look (self->store, self->id) : NULL;
}

guint32
lrg_condition_component_get_id (LrgConditionComponent *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_COMPONENT (self), 0);
	return self->id;
}

gdouble
lrg_condition_component_happen (LrgConditionComponent *self,
                                const gchar           *name,
                                const gfloat          *position,
                                gdouble                radius,
                                gdouble                amount)
{
	LrgConditionKinds *kinds;
	gfloat             back[16];
	gfloat             local[3];
	gint               at;

	g_return_val_if_fail (LRG_IS_CONDITION_COMPONENT (self), 0.0);
	g_return_val_if_fail (name != NULL, 0.0);

	if (self->store == NULL)
		return 0.0;
	if (position != NULL)
	{
		if (!lrg_math3d_invert (self->at, back))
			return 0.0;
		lrg_math3d_transform_point (back, position, local);
		position = local;
	}
	kinds = lrg_condition_store_get_kinds (self->store);
	at = lrg_condition_kinds_find_channel (kinds, name);
	if (at >= 0)
		return lrg_condition_store_happen (self->store, self->id, (guint) at, position, radius, amount);
	at = lrg_condition_kinds_find_layer (kinds, name);
	if (at < 0 || lrg_condition_store_look (self->store, self->id) == NULL)
		return 0.0;
	{
		const gdouble before = lrg_condition_get_added_mass (lrg_condition_store_look (self->store, self->id), 0.0);

		lrg_condition_store_add_layer (self->store, self->id, (guint) at, position, radius, amount, 0.0);
		return lrg_condition_get_added_mass (lrg_condition_store_look (self->store, self->id), 0.0) - before;
	}
}

static void
lrg_condition_component_finalize (GObject *object)
{
	LrgConditionComponent *self = LRG_CONDITION_COMPONENT (object);

	leave (self);
	g_free (self->material);
	g_free (self->kinds);
	g_free (self->settings);
	G_OBJECT_CLASS (lrg_condition_component_parent_class)->finalize (object);
}

static void
lrg_condition_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgConditionComponent *self = LRG_CONDITION_COMPONENT (object);

	switch (prop_id)
	{
	case THING_MATERIAL:  g_value_set_string (value, self->material); break;
	case THING_THICKNESS: g_value_set_double (value, self->thickness); break;
	case THING_KINDS:     g_value_set_string (value, self->kinds); break;
	case THING_SETTINGS:  g_value_set_string (value, self->settings); break;
	case THING_SHELTER:   g_value_set_double (value, self->shelter); break;
	case THING_SPOTS:     g_value_set_uint (value, self->spots); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_condition_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgConditionComponent *self = LRG_CONDITION_COMPONENT (object);

	switch (prop_id)
	{
	case THING_MATERIAL:  g_set_str (&self->material, g_value_get_string (value)); break;
	case THING_THICKNESS: self->thickness = g_value_get_double (value); break;
	case THING_KINDS:     g_set_str (&self->kinds, g_value_get_string (value)); break;
	case THING_SETTINGS:  g_set_str (&self->settings, g_value_get_string (value)); break;
	case THING_SHELTER:   self->shelter = g_value_get_double (value); break;
	case THING_SPOTS:     self->spots = g_value_get_uint (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* the next frame tells the store */
	leave (self);
}

static void
lrg_condition_component_class_init (LrgConditionComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_condition_component_finalize;
	object_class->get_property = lrg_condition_component_get_property;
	object_class->set_property = lrg_condition_component_set_property;
	component_class->update = lrg_condition_component_update;
	component_class->world_exited = lrg_condition_component_world_exited;

	/**
	 * LrgConditionComponent:material:
	 *
	 * A material of the library: "cotton", "mild-steel".
	 *
	 * Since: 0.36
	 */
	thing_properties[THING_MATERIAL] = g_param_spec_string ("material", NULL, "A material of the library", NULL, flags);

	/**
	 * LrgConditionComponent:thickness:
	 *
	 * Metres.
	 *
	 * Since: 0.36
	 */
	thing_properties[THING_THICKNESS] = g_param_spec_double ("thickness", NULL, "Metres", 1e-6, 100.0, 1e-3, flags);

	/**
	 * LrgConditionComponent:kinds:
	 *
	 * What is remembered of this thing, when that is not what the level says:
	 * "water, mud", "all" or "none".
	 *
	 * Since: 0.36
	 */
	thing_properties[THING_KINDS] = g_param_spec_string ("kinds", NULL, "What is remembered of it", NULL, flags);

	/**
	 * LrgConditionComponent:settings:
	 *
	 * What else is other than in the level: "drying-speed: 0.1".
	 *
	 * Since: 0.36
	 */
	thing_properties[THING_SETTINGS] = g_param_spec_string ("settings", NULL, "Other numbers", NULL, flags);

	/**
	 * LrgConditionComponent:shelter:
	 *
	 * Share of the rain that is kept off it.
	 *
	 * Since: 0.36
	 */
	thing_properties[THING_SHELTER] = g_param_spec_double ("shelter", NULL, "Share of the rain kept off", 0.0, 1.0, 0.0, flags);

	/**
	 * LrgConditionComponent:spots:
	 *
	 * How finely it is remembered at best.
	 *
	 * Since: 0.36
	 */
	thing_properties[THING_SPOTS] = g_param_spec_uint ("spots", NULL, "How finely at best", 8, 32768, 2048, flags);
	g_object_class_install_properties (object_class, THING_N, thing_properties);
}

static void
lrg_condition_component_init (LrgConditionComponent *self)
{
	self->thickness = 1e-3;
	self->spots = 2048;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (leave), NULL);
}

LrgConditionComponent *
lrg_condition_component_new (const gchar *material,
                             gdouble      thickness)
{
	return g_object_new (LRG_TYPE_CONDITION_COMPONENT, "material", material, "thickness", CLAMP (isfinite (thickness) ? thickness : 1e-3, 1e-6, 100.0), NULL);
}
