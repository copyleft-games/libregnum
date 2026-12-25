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
#include "lrg-condition-component-private.h"
#include "lrg-ageing-join.h"
#include "lrg-ageing-private.h"
#include "lrg-condition-component.h"
#include "lrg-surface-drops-private.h"
#include "lrg-condition-private.h"
#include "lrg-substance-parts.h"

/* ==========================================================================
 * What the things of a world share
 * ========================================================================== */

#define IN_WORLD "lrg-condition-world"

/* Made when the first thing of a world takes part.  It lives as long as the world. */
typedef struct
{
	LrgConditionStore          *store;
	LrgConditionWorldComponent *level;     /* of those there are the first; may be NULL */
	gdouble                     time;      /* s of the world of the things */
	gdouble                     stepped;   /* when, by the clock of the level */
	gboolean                    told;      /* the store knows the weather */
} Shared;

struct _LrgConditionWorldComponent
{
	LrgComponent parent_instance;
	gchar       *kinds;
	gchar       *settings;
	gdouble      temperature;
	gdouble      humidity;
	gdouble      wind;
	gdouble      rain;         /* mm/h */
	gdouble      speed;
	gdouble      time;         /* until there is a store */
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

static void
shared_free (gpointer data)
{
	Shared *shared = data;

	g_clear_object (&shared->store);
	g_free (shared);
}

static Shared *
shared_of (LrgWorld3D *world)
{
	Shared *shared = g_object_get_data (G_OBJECT (world), IN_WORLD);

	if (shared == NULL)
	{
		shared = g_new0 (Shared, 1);
		shared->stepped = -1.0;
		g_object_set_data_full (G_OBJECT (world), IN_WORLD, shared, shared_free);
	}
	return shared;
}

/* What a component has other than the one above it. */
static void
settings_overlay (LrgConditionSettings *self,
                  const gchar          *kinds,
                  const gchar          *data)
{
	g_autoptr(GError) error = NULL;

	if (kinds != NULL && *kinds != '\0')
		g_object_set (self, "kinds", kinds, NULL);
	if (data != NULL && *data != '\0' && !lrg_condition_settings_apply_data (self, data, -1, &error))
		g_warning ("%s", error->message);
}

/* Those of the project, and what the level has of its own. */
static LrgConditionSettings *
settings_of_level (const Shared *shared)
{
	LrgAssetManager      *assets = lrg_engine_get_asset_manager (lrg_engine_get_default ());
	const gchar          *root = assets != NULL ? lrg_asset_manager_get_project_root (assets) : NULL;
	LrgConditionSettings *settings = NULL;
	g_autoptr(GError)     error = NULL;

	if (root != NULL)
		settings = lrg_condition_settings_new_for_project (root, &error);
	if (error != NULL)
		g_warning ("%s", error->message);
	if (settings == NULL)
		settings = lrg_condition_settings_new ();
	if (shared->level != NULL)
		settings_overlay (settings, shared->level->kinds, shared->level->settings);
	return settings;
}

static LrgConditionStore *
shared_store (Shared *shared)
{
	if (shared->store == NULL)
	{
		g_autoptr(LrgConditionKinds)    kinds = lrg_condition_kinds_new ();
		g_autoptr(LrgConditionSettings) settings = settings_of_level (shared);

		if (shared->level != NULL)
			shared->time = shared->level->time;
		shared->store = lrg_condition_store_new (kinds, shared->time);
		lrg_condition_store_set_settings (shared->store, settings);
		shared->told = FALSE;
	}
	return shared->store;
}

/* Once in a frame, by whichever thing comes first. */
static void
shared_step (Shared     *shared,
             LrgWorld3D *world,
             gfloat      delta)
{
	const LrgConditionWorldComponent *level = shared->level;
	const gdouble                     clock = lrg_world3d_get_time (world);
	LrgCamera                        *camera;
	gfloat                            eye[3];
	gboolean                          seen = FALSE;

	if (shared->store == NULL || clock == shared->stepped)
		return;
	shared->stepped = clock;
	if (!shared->told)
	{
		LrgConditionWeather weather;

		lrg_condition_weather_init (&weather);
		if (level != NULL)
		{
			weather.temperature = level->temperature + 273.15;
			weather.humidity = level->humidity;
			weather.wind = level->wind;
			weather.rain = level->rain / 3600.0;
		}
		lrg_condition_store_set_weather (shared->store, 0, &weather);
		shared->told = TRUE;
	}
	shared->time += MAX (delta, 0.0f) * (level != NULL ? level->speed : 1.0);
	camera = lrg_world3d_get_active_camera (world);
	if (LRG_IS_CAMERA3D (camera))
	{
		g_autoptr(GrlVector3) at = lrg_camera3d_get_position (LRG_CAMERA3D (camera));

		eye[0] = at->x;
		eye[1] = at->y;
		eye[2] = at->z;
		seen = TRUE;
	}
	lrg_condition_store_update (shared->store, shared->time, seen ? eye : NULL, seen ? 3 : 0);
}

/* ==========================================================================
 * The level
 * ========================================================================== */

LrgConditionStore *
lrg_condition_world_component_get_store (LrgConditionWorldComponent *self)
{
	LrgWorld3D *world;

	g_return_val_if_fail (LRG_IS_CONDITION_WORLD_COMPONENT (self), NULL);

	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	return world != NULL ? shared_of (world)->store : NULL;
}

static void
lrg_condition_world_component_world_entered (LrgComponent *component,
                                             LrgWorld3D   *world)
{
	Shared *shared = shared_of (world);

	/* the first one counts */
	if (shared->level != NULL)
		return;
	shared->level = LRG_CONDITION_WORLD_COMPONENT (component);
	shared->told = FALSE;
	if (shared->store != NULL)
	{
		g_autoptr(LrgConditionSettings) settings = settings_of_level (shared);

		lrg_condition_store_set_settings (shared->store, settings);
	}
}

static void
lrg_condition_world_component_world_exited (LrgComponent *component,
                                            LrgWorld3D   *world)
{
	Shared *shared = shared_of (world);

	if (shared->level != LRG_CONDITION_WORLD_COMPONENT (component))
		return;
	shared->level = NULL;
	shared->told = FALSE;
}

static void
lrg_condition_world_component_finalize (GObject *object)
{
	LrgConditionWorldComponent *self = LRG_CONDITION_WORLD_COMPONENT (object);

	g_free (self->kinds);
	g_free (self->settings);
	G_OBJECT_CLASS (lrg_condition_world_component_parent_class)->finalize (object);
}

/* The one that counts in its world, or NULL. */
static Shared *
shared_by (LrgConditionWorldComponent *self)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (self));
	Shared     *shared = world != NULL ? shared_of (world) : NULL;

	return shared != NULL && shared->level == self ? shared : NULL;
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
	case WORLD_TIME:
		g_value_set_double (value, shared_by (self) != NULL && shared_by (self)->store != NULL ? shared_by (self)->time : self->time);
		break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_condition_world_component_set_property (GObject      *object,
                                            guint         prop_id,
                                            const GValue *value,
                                            GParamSpec   *pspec)
{
	LrgConditionWorldComponent *self = LRG_CONDITION_WORLD_COMPONENT (object);
	Shared                     *shared = shared_by (self);
	gboolean                    other = FALSE;

	switch (prop_id)
	{
	case WORLD_KINDS:       other = g_set_str (&self->kinds, g_value_get_string (value)); break;
	case WORLD_SETTINGS:    other = g_set_str (&self->settings, g_value_get_string (value)); break;
	case WORLD_TEMPERATURE: self->temperature = g_value_get_double (value); break;
	case WORLD_HUMIDITY:    self->humidity = g_value_get_double (value); break;
	case WORLD_WIND:        self->wind = g_value_get_double (value); break;
	case WORLD_RAIN:        self->rain = g_value_get_double (value); break;
	case WORLD_SPEED:       self->speed = g_value_get_double (value); break;
	case WORLD_TIME:
		self->time = g_value_get_double (value);
		if (shared != NULL)
			shared->time = self->time;
		return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (shared == NULL)
		return;
	shared->told = FALSE;
	if (other && shared->store != NULL)
	{
		g_autoptr(LrgConditionSettings) settings = settings_of_level (shared);

		lrg_condition_store_set_settings (shared->store, settings);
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
	component_class->world_entered = lrg_condition_world_component_world_entered;
	component_class->world_exited = lrg_condition_world_component_world_exited;

	/**
	 * LrgConditionWorldComponent:kinds:
	 *
	 * Which of the kinds that the parts switch on are remembered in this level:
	 * "water, rust, mud", "all, -mud" or "none"; empty for what the project says.
	 *
	 * Since: 0.36
	 */
	world_properties[WORLD_KINDS] = g_param_spec_string ("kinds", NULL, "Which kinds are remembered", NULL, flags);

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
	guint              generation; /* of the parts, when they were asked last */
	gboolean           asked;
	gdouble            born;       /* when it first took part; NAN before */
	LrgConditionSettings *mine;     /* what the parts said then */
	LrgConditionSurface  *surface;  /* made once */
	gfloat             at[16];     /* where it was told to be */
	gdouble            aged[3];    /* corrosion, its power and creep as an ageing3d has them; the first below 0: none */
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
	g_clear_object (&self->mine);
	g_clear_object (&self->surface);
	self->asked = FALSE;
}

static void
join (LrgConditionComponent *self,
      LrgWorld3D            *world)
{
	LrgEntity3D                     *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	Shared                          *shared = shared_of (world);
	g_autoptr(LrgConditionSettings)  own = NULL;
	g_autoptr(LrgConditionSettings)  mine = NULL;
	g_autofree gchar                *path = NULL;
	LrgConditionThing                thing = { 0 };

	if ((self->kinds != NULL && *self->kinds != '\0') || (self->settings != NULL && *self->settings != '\0'))
	{
		own = settings_of_level (shared);
		settings_overlay (own, self->kinds, self->settings);
	}
	/* no store, no shape and no material for what is off */
	mine = _lrg_condition_settings_for (own, G_OBJECT (entity));
	if (mine == NULL)
	{
		leave (self);
		return;
	}
	/* somebody said something, but not of this one */
	if (self->store != NULL && self->mine != NULL && _lrg_condition_settings_equal (mine, self->mine))
		return;
	g_set_object (&self->mine, mine);
	if (self->store == NULL)
	{
		self->store = g_object_ref (shared_store (shared));
		self->surface = surface_of (self, entity);
		if (isnan (self->born))
			self->born = shared->time;
	}
	path = lrg_entity3d_get_path (entity);
	self->id = path != NULL ? g_str_hash (path) : 0;
	thing.surface = self->surface;
	thing.area = 1.0;
	thing.settings = own;
	thing.owner = G_OBJECT (entity);
	thing.shelter = self->shelter;
	thing.born = self->born;
	(void) lrg_condition_traits_init (&thing.traits, NULL, self->material, self->thickness);
	if (self->aged[0] >= 0.0)
	{
		thing.traits.corrosion = self->aged[0];
		thing.traits.corrosion_power = self->aged[1];
		thing.traits.creep = self->aged[2];
	}
	lrg_entity3d_get_world_matrix (entity, self->at);
	memcpy (thing.position, self->at + 12, sizeof thing.position);
	lrg_condition_store_add (self->store, self->id, &thing);
	lrg_condition_store_set_pose (self->store, self->id, self->at, 1, NULL);
}

void
_lrg_condition_component_age (LrgConditionComponent *self,
                              LrgAgeing             *ageing,
                              gdouble                pace)
{
	LrgConditionTraits traits;
	gdouble            now[3];
	gboolean           other = self->aged[0] < 0.0;
	guint              i;

	(void) lrg_condition_traits_init (&traits, NULL, self->material, self->thickness);
	lrg_ageing_fill_traits (ageing, &traits, NULL, 0.0, 0.0);
	/* its rust goes with a power of time, and the creep evenly */
	pace = CLAMP (pace, 0.0, 1e12);
	now[0] = traits.corrosion * pow (pace, traits.corrosion_power);
	now[1] = traits.corrosion_power;
	now[2] = pace > 0.0 ? traits.creep * pow (pace, 1.0 - traits.corrosion_power) : 0.0;
	/* a store works out all that was before it takes another speed: not for a trifle */
	for (i = 0; i < 3; i++)
		other = other || fabs (now[i] - self->aged[i]) > 0.02 * fabs (self->aged[i]);
	if (!other)
		return;
	memcpy (self->aged, now, sizeof now);
	/* the next frame tells the store */
	self->asked = FALSE;
	g_clear_object (&self->mine);
}

static void
lrg_condition_component_update (LrgComponent *component,
                                gfloat        delta)
{
	LrgConditionComponent *self = LRG_CONDITION_COMPONENT (component);
	LrgWorld3D            *world = lrg_component_get_world3d (component);
	LrgEntity3D           *entity = lrg_component_get_entity (component);
	gfloat                 now[16];

	if (world == NULL || entity == NULL)
		return;
	if (!self->asked || self->generation != lrg_substance_parts_get_generation ())
	{
		self->generation = lrg_substance_parts_get_generation ();
		join (self, world);
		self->asked = TRUE;
	}
	if (self->store == NULL)
		return;
	shared_step (shared_of (world), world, delta);
	lrg_entity3d_get_world_matrix (entity, now);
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

LrgConditionKinds *
_lrg_condition_component_get_kinds (LrgConditionComponent *self)
{
	return self->store != NULL ? lrg_condition_store_get_kinds (self->store) : NULL;
}

const LrgCondition *
lrg_condition_component_get_condition (LrgConditionComponent *self)
{
	g_return_val_if_fail (LRG_IS_CONDITION_COMPONENT (self), NULL);
	return self->store != NULL ? lrg_condition_store_look (self->store, self->id) : NULL;
}

LrgConditionStore *
_lrg_condition_component_get_place (LrgConditionComponent  *self,
                                    LrgConditionSurface   **out_surface)
{
	*out_surface = self->surface;
	return self->store;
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
	 * Which of the kinds that the parts switch on are remembered of this thing, when
	 * that is not what the level has: "water, mud", "all, -mud" or "none".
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
	self->born = NAN;
	self->aged[0] = -1.0;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (leave), NULL);
}

LrgConditionComponent *
lrg_condition_component_new (const gchar *material,
                             gdouble      thickness)
{
	return g_object_new (LRG_TYPE_CONDITION_COMPONENT, "material", material, "thickness", CLAMP (isfinite (thickness) ? thickness : 1e-3, 1e-6, 100.0), NULL);
}
