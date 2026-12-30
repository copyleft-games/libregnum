/* lrg-condition-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component.h"
#include "../air/lrg-air-gas-private.h"
#include "../bond/lrg-volatility.h"
#include "../core/lrg-math3d.h"
#include "../graphics/lrg-camera3d.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-condition-component-private.h"
#include "lrg-condition-look-private.h"
#include "lrg-substance-library.h"
#include "lrg-ageing-component.h"
#include "lrg-ageing-join.h"
#include "lrg-ageing-map.h"
#include "lrg-ageing-private.h"
#include "lrg-condition-component.h"
#include "lrg-surface-drops-private.h"
#include "lrg-condition-private.h"
#include "lrg-made-of.h"
#include "lrg-make-level-private.h"
#include "lrg-substance-parts.h"
#include "lrg-wound-settings.h"

/* ==========================================================================
 * What the things of a world share
 * ========================================================================== */

#define IN_WORLD "lrg-condition-world"

/* Made when the first thing of a world takes part.  It lives as long as the world. */
typedef struct
{
	LrgConditionStore          *store;
	LrgConditionWorldComponent *level;     /* of those there are the first; may be NULL */
	GQueue                      levels;    /* all of them, not owned: they go before the world */
	gdouble                     time;      /* s of the world of the things */
	gdouble                     given;     /* the time of the store after the last step */
	gdouble                     stepped;   /* when, by the clock of the level */
	gboolean                    told;      /* the store knows the weather */
	GHashTable                 *rooms;     /* number of a room of the air: Room */
	LrgConditionSettings       *project;   /* what its file says, or NULL */
} Shared;

/* how often the numbers of a level were others: things look at it in each frame, so it is
 * one for all levels and not to be asked for by world */
static gint settled;

/* a room with weather of its own */
typedef struct
{
	guint   place;                         /* of the store */
	gdouble told;                          /* when, by the clock of the level */
} Room;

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
	gchar       *save_id;
};

static void lrg_condition_world_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgConditionWorldComponent, lrg_condition_world_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_condition_world_component_saveable_init))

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
	g_queue_clear (&shared->levels);
	g_clear_pointer (&shared->rooms, g_hash_table_unref);
	g_clear_object (&shared->project);
	g_free (shared);
}

static Shared *
shared_of (LrgWorld3D *world)
{
	Shared *shared = g_object_get_data (G_OBJECT (world), IN_WORLD);

	if (shared == NULL)
	{
		shared = g_new0 (Shared, 1);
		g_queue_init (&shared->levels);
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
	LrgConditionSettings *settings = shared->project != NULL ? lrg_condition_settings_copy (shared->project) : lrg_condition_settings_new ();

	if (shared->level != NULL)
		settings_overlay (settings, shared->level->kinds, shared->level->settings);
	return settings;
}

/* The level has other numbers: for the store, and for things that joined it before. */
static void
settle_level (Shared *shared)
{
	g_autoptr(LrgConditionSettings) settings = NULL;

	g_atomic_int_inc (&settled);
	if (shared->store == NULL)
		return;
	settings = settings_of_level (shared);
	lrg_condition_store_set_settings (shared->store, settings);
}

void
_lrg_condition_enter_project (LrgWorld3D  *world,
                              const gchar *text,
                              const gchar *called)
{
	Shared            *shared = g_object_get_data (G_OBJECT (world), IN_WORLD);
	g_autoptr(GError)  error = NULL;

	/* most say nothing of it: then nothing is made */
	if (text != NULL && strstr (text, "condition:") == NULL)
		text = NULL;
	if (text == NULL && (shared == NULL || shared->project == NULL))
		return;
	if (shared == NULL)
		shared = shared_of (world);
	g_clear_object (&shared->project);
	if (text != NULL)
	{
		shared->project = _lrg_condition_settings_new_from_project (text, &error);
		if (shared->project == NULL)
			g_warning ("%s: condition block ignored: %s", called, error->message);
	}
	settle_level (shared);
}

void
_lrg_condition_forget (LrgWorld3D *world)
{
	g_object_set_data (G_OBJECT (world), IN_WORLD, NULL);
}

#define IDS "lrg-condition-ids"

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
		shared->given = _lrg_condition_store_get_time (shared->store);
		lrg_condition_store_set_settings (shared->store, settings);
		/* number: the component that has it, not owned; on the store, which each of them
		 * holds for as long as it is in there */
		g_object_set_data_full (G_OBJECT (shared->store), IDS, g_hash_table_new (NULL, NULL), (GDestroyNotify) g_hash_table_unref);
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
	/* a game loaded another world into the store, or the host did: it is that time now */
	if (_lrg_condition_store_get_time (shared->store) < shared->given)
		shared->time = _lrg_condition_store_get_time (shared->store);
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
	shared->given = _lrg_condition_store_get_time (shared->store);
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

/* @level says from now on what the weather is like and what is remembered. */
static void
level_counts (Shared                     *shared,
              LrgConditionWorldComponent *level)
{
	shared->level = level;
	shared->told = FALSE;
	settle_level (shared);
}

static void
lrg_condition_world_component_world_entered (LrgComponent *component,
                                             LrgWorld3D   *world)
{
	Shared *shared = shared_of (world);

	g_queue_push_tail (&shared->levels, component);
	/* the first one counts */
	if (shared->level == NULL)
		level_counts (shared, LRG_CONDITION_WORLD_COMPONENT (component));
}

static void
lrg_condition_world_component_world_exited (LrgComponent *component,
                                            LrgWorld3D   *world)
{
	Shared *shared = shared_of (world);

	g_queue_remove (&shared->levels, component);
	if (shared->level != LRG_CONDITION_WORLD_COMPONENT (component))
		return;
	shared->level = NULL;
	shared->told = FALSE;
	/* the next one has waited for that */
	if (shared->levels.head != NULL)
		level_counts (shared, shared->levels.head->data);
}

static void
lrg_condition_world_component_finalize (GObject *object)
{
	LrgConditionWorldComponent *self = LRG_CONDITION_WORLD_COMPONENT (object);

	g_free (self->kinds);
	g_free (self->settings);
	g_free (self->save_id);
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

/* What all things of the level have been through, and when that was. */

static const gchar *
lrg_condition_world_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_make_save_id (LRG_COMPONENT (saveable), "conditions", &LRG_CONDITION_WORLD_COMPONENT (saveable)->save_id);
}

static gboolean
lrg_condition_world_component_save (LrgSaveable     *saveable,
                                    LrgSaveContext  *context,
                                    GError         **error)
{
	Shared           *shared = shared_by (LRG_CONDITION_WORLD_COMPONENT (saveable));
	g_autoptr(GBytes) bytes = shared != NULL && shared->store != NULL ? lrg_condition_store_save (shared->store) : NULL;
	g_autofree gchar *text = NULL;
	gsize             size;
	gconstpointer     data;

	/* what is not there was not remembered: lrg_condition_world_component_load() */
	if (shared == NULL || shared->store == NULL)
		return TRUE;
	if (bytes == NULL)
	{
		g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_FULL, "more is remembered than a save can hold");
		return FALSE;
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_double (context, "time", shared->time);
	lrg_save_context_write_string (context, "things", text);
	return TRUE;
}

static gboolean
lrg_condition_world_component_load (LrgSaveable     *saveable,
                                    LrgSaveContext  *context,
                                    GError         **error)
{
	Shared            *shared = shared_by (LRG_CONDITION_WORLD_COMPONENT (saveable));
	const gchar       *text = lrg_save_context_read_string (context, "things", NULL);
	const gdouble      time = lrg_save_context_read_double (context, "time", NAN);
	g_autofree guchar *data = NULL;
	g_autoptr(GBytes)  bytes = NULL;
	gsize              size;

	if (shared == NULL)
		return TRUE;
	if (text == NULL)
	{
		/* nothing was remembered then: what has happened since goes */
		if (shared->store != NULL)
		{
			_lrg_condition_store_forget (shared->store, shared->level->time);
			shared->time = shared->level->time;
			shared->told = FALSE;
		}
		return TRUE;
	}
	if (!isfinite (time))
	{
		g_set_error_literal (error, LRG_CONDITION_ERROR, LRG_CONDITION_ERROR_CORRUPT, "conditions without the time they are of");
		return FALSE;
	}
	data = g_base64_decode (text, &size);
	bytes = g_bytes_new_take (g_steal_pointer (&data), size);
	if (!lrg_condition_store_load (shared_store (shared), bytes, error))
		return FALSE;
	shared->time = CLAMP (time, -1e12, 1e12);
	return TRUE;
}

static void
lrg_condition_world_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_condition_world_component_get_save_id;
	iface->save = lrg_condition_world_component_save;
	iface->load = lrg_condition_world_component_load;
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
	if (other)
		settle_level (shared);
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
	 * Since: 0.38
	 */
	world_properties[WORLD_KINDS] = g_param_spec_string ("kinds", NULL, "Which kinds are remembered", NULL, flags);

	/**
	 * LrgConditionWorldComponent:settings:
	 *
	 * What else is other than in the project, as lrg_condition_settings_apply_data()
	 * takes it: "rust-speed: 10".
	 *
	 * Since: 0.38
	 */
	world_properties[WORLD_SETTINGS] = g_param_spec_string ("settings", NULL, "Other numbers", NULL, flags);

	/**
	 * LrgConditionWorldComponent:temperature:
	 *
	 * Degrees Celsius of the air.
	 *
	 * Since: 0.38
	 */
	world_properties[WORLD_TEMPERATURE] = g_param_spec_double ("temperature", NULL, "Degrees Celsius", -100.0, 1000.0, 15.0, flags);

	/**
	 * LrgConditionWorldComponent:humidity:
	 *
	 * Relative, 0 to 1.
	 *
	 * Since: 0.38
	 */
	world_properties[WORLD_HUMIDITY] = g_param_spec_double ("humidity", NULL, "Relative", 0.0, 1.0, 0.7, flags);

	/**
	 * LrgConditionWorldComponent:wind:
	 *
	 * Along surfaces, m/s.
	 *
	 * Since: 0.38
	 */
	world_properties[WORLD_WIND] = g_param_spec_double ("wind", NULL, "m/s", 0.0, 200.0, 1.0, flags);

	/**
	 * LrgConditionWorldComponent:rain:
	 *
	 * Millimetres an hour.
	 *
	 * Since: 0.38
	 */
	world_properties[WORLD_RAIN] = g_param_spec_double ("rain", NULL, "mm/h", 0.0, 3600.0, 0.0, flags);

	/**
	 * LrgConditionWorldComponent:speed:
	 *
	 * Seconds of the world in a second of play.
	 *
	 * Since: 0.38
	 */
	world_properties[WORLD_SPEED] = g_param_spec_double ("speed", NULL, "Seconds in a second", 0.0, 1e9, 1.0, flags);

	/**
	 * LrgConditionWorldComponent:time:
	 *
	 * Seconds of the world.  Things take no notice when it is set back.
	 *
	 * Since: 0.38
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
	gboolean           thickness_given;   /* somebody said it */
	guint              place;             /* the weather it is in: 0, or that of a room */
	gdouble            aired;             /* when it last gave to the air and took its weather */
	gdouble            puddle;            /* kg that dripped from it and lie below */
	gdouble            holds;             /* kg of water in it and on it, as the air was told last */
	gchar             *kinds;
	gchar             *settings;
	gdouble            shelter;
	guint              spots;
	gfloat             grain;
	guint32            id;
	guint              path;       /* the hash that @id was made of */
	gboolean           showing;    /* somebody's painter has it just now */
	gboolean           leaves;     /* it was told to leave() meanwhile */
	LrgConditionStore *store;      /* that knows it */
	guint              generation; /* of the parts, when they were asked last */
	gint               settled;    /* of the level, likewise */
	gboolean           asked;
	gdouble            born;       /* when it first took part; NAN before */
	LrgConditionSettings *mine;     /* what the parts said then */
	LrgConditionSurface  *surface;  /* made once */
	gfloat             at[16];     /* where it was told to be */
	gboolean              shows;    /* one sees its condition */
	ConditionSkin        *skin;
	LrgConditionShows     seen;     /* what of it, asked in the frame */
	gfloat                strength;
	LrgSubstance         *of;       /* whose colours, or NULL */
	const LrgCondition   *look_of;  /* while a picture is made */
	LrgWoundSettings     *blood;    /* the same: of the level, for its colour; NULL when nobody said any */
	gboolean              blood_asked;
	LrgConditionLook     *aged_look; /* by spot, what an ageing3d beside it says of rust */
	gdouble               aged_at;  /* s of the level, when it was asked */
	LrgConditionPaintFunc paint;
	gpointer              paint_data;
	GDestroyNotify        paint_destroy;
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
	THING_GRAIN,
	THING_SHOWS,
	THING_N
};

static GParamSpec *thing_properties[THING_N];

static LrgConditionSurface *
surface_of (LrgConditionComponent *self,
            LrgEntity3D           *entity)
{
	LrgComponent           *cloth = lrg_entity3d_get_component (entity, LRG_TYPE_CLOTH_COMPONENT);
	g_autoptr(LrgMeshData)  mesh = cloth == NULL ? _lrg_condition_mesh_of (entity) : NULL;
	const gfloat           *positions;
	const guint32          *indices;
	gsize                   n_floats;
	gsize                   n_indices;

	if (cloth != NULL)
	{
		gfloat w, h;
		guint  columns;

		g_object_get (cloth, "width", &w, "height", &h, NULL);
		columns = CLAMP ((guint) sqrt (self->spots * w / h), 2u, 256u);
		return lrg_condition_surface_new_grid (columns, CLAMP (self->spots / columns, 2u, 256u), w, h);
	}
	if (mesh == NULL)
		return NULL;
	positions = lrg_mesh_data_get_positions (mesh, &n_floats);
	indices = lrg_mesh_data_get_indices (mesh, &n_indices);
	if (positions == NULL || indices == NULL)
		return NULL;
	return lrg_condition_surface_new_mesh (positions, n_floats, lrg_mesh_data_get_uvs (mesh, NULL), indices, n_indices, self->spots, NULL);
}

/* The number of a thing is that of its path, so that a save finds it again.  Two things may
 * have the same path, and two paths the same number: who comes second takes the next one
 * that is free, or both would be one thing. */
static void
take_id (LrgConditionComponent *self,
         LrgEntity3D           *entity)
{
	GHashTable       *ids = g_object_get_data (G_OBJECT (self->store), IDS);
	g_autofree gchar *path = lrg_entity3d_get_path (entity);
	const guint       hash = path != NULL ? g_str_hash (path) : 0;

	/* one that was away takes the one it had */
	if (self->path != hash || self->id == 0 || g_hash_table_contains (ids, GUINT_TO_POINTER (self->id)))
		for (self->id = hash; g_hash_table_contains (ids, GUINT_TO_POINTER (self->id)); self->id++)
			;
	self->path = hash;
	g_hash_table_insert (ids, GUINT_TO_POINTER (self->id), self);
}

static void
leave (LrgConditionComponent *self)
{
	/* a painter that changes the thing it paints: when the picture is done */
	if (self->showing)
	{
		self->leaves = TRUE;
		return;
	}
	g_clear_pointer (&self->skin, _lrg_condition_skin_free);
	g_clear_pointer (&self->aged_look, g_free);
	g_clear_object (&self->of);
	/* what was remembered stays, for when it comes back */
	if (self->store != NULL)
	{
		lrg_condition_store_remove (self->store, self->id, FALSE);
		g_hash_table_remove (g_object_get_data (G_OBJECT (self->store), IDS), GUINT_TO_POINTER (self->id));
	}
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
	g_autoptr(LrgConditionSettings)  levels = NULL;
	g_autoptr(LrgConditionSettings)  mine = NULL;
	LrgConditionThing                thing = { 0 };

	if ((self->kinds != NULL && *self->kinds != '\0') || (self->settings != NULL && *self->settings != '\0'))
	{
		own = settings_of_level (shared);
		settings_overlay (own, self->kinds, self->settings);
	}
	/* no store, no shape and no material for what is off */
	else
	{
		levels = settings_of_level (shared);
	}
	mine = _lrg_condition_settings_for (own != NULL ? own : levels, G_OBJECT (entity));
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
		take_id (self, entity);
	}
	/* the time goes back when an older save is loaded */
	self->born = isnan (self->born) ? shared->time : MIN (self->born, shared->time);
	thing.surface = self->surface;
	thing.area = 1.0;
	thing.settings = own;
	thing.owner = G_OBJECT (entity);
	thing.shelter = self->shelter;
	thing.born = self->born;
	thing.place = self->place;
	{
		g_autoptr(LrgMadeOf) made = self->material == NULL || *self->material == '\0' ? lrg_made_of_find (entity) : NULL;
		gdouble              thick = self->thickness;

		/* nobody said it here: the outermost of what it is made of drinks and rusts */
		if (made != NULL && !self->thickness_given)
			lrg_made_of_get_layer (made, 0, &thick, NULL);
		{
			const gchar *name = made != NULL ? lrg_substance_get_name (lrg_made_of_get_outside (made)) : self->material;

			g_clear_object (&self->of);
			self->of = name != NULL && *name != '\0' ? lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL) : NULL;
			if (self->of != NULL)
				g_object_ref (self->of);
		}
		(void) lrg_condition_traits_init (&thing.traits, NULL, made != NULL ? (gpointer) lrg_substance_get_name (lrg_made_of_get_outside (made)) : self->material, thick);
	}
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

/* Seconds between two looks at the air round a thing. */
#define AIRS 0.5
/* m: how deep water stands on a floor that does not drink it (de Gennes, Brochard-Wyart and
 * Quere 2004, for 60 degrees) */
#define STANDS 2.7e-3

/* kg of water in a thing and on it */
static gdouble
water_of (LrgConditionComponent *self)
{
	LrgConditionKinds  *kinds = lrg_condition_store_get_kinds (self->store);
	const LrgCondition *now = lrg_condition_store_look (self->store, self->id);
	const gint          inside = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	const gint          film = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_FILM);
	gdouble             sum = 0.0;

	if (now == NULL)
		return 0.0;
	if (inside >= 0)
		sum += lrg_condition_get (now, (guint) inside);
	if (film >= 0)
		sum += lrg_condition_get (now, (guint) film);
	return MAX (sum, 0.0) * lrg_condition_get_area (now);
}

/* What has dripped goes to what lies below when that remembers water, else it stands
 * there. */
static void
drip (LrgConditionComponent *self,
      LrgWorld3D            *world,
      LrgEntity3D           *entity,
      gdouble                kg)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	LrgComponent     *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	const gfloat      down[3] = { 0.0f, -1.0f, 0.0f };
	LrgRayHit         hit;
	gfloat            from[3];

	if (!(kg > 0.0))
		return;
	lrg_entity3d_get_world_position (entity, from);
	if (physics != NULL && lrg_dynamics_world_raycast (physics, from, down, 20.0f, G_MAXUINT32,
	                                                   body != NULL ? lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) : LRG_PHYSICS_NO_BODY, &hit))
	{
		LrgEntity3D  *below = lrg_world3d_find_body_entity (world, hit.body);
		LrgComponent *floor = below != NULL ? lrg_entity3d_get_component (below, LRG_TYPE_CONDITION_COMPONENT) : NULL;

		if (floor != NULL && floor != LRG_COMPONENT (self))
			kg -= CLAMP (lrg_condition_component_happen (LRG_CONDITION_COMPONENT (floor), "water", hit.point, sqrt (kg / (1000.0 * STANDS * G_PI)), kg), 0.0, kg);
	}
	self->puddle += kg;
}

/* What dries is in the air of the room from then on, with the warmth that took; and a
 * thing in a room dries by the air of that room.  A level that says what the weather is
 * like (condition-world3d) has the last word on that. */
static void
meet_air (LrgConditionComponent *self,
          LrgWorld3D            *world,
          LrgEntity3D           *entity)
{
	Shared                  *shared = shared_of (world);
	const gdouble            clock = lrg_world3d_get_time (world);
	const gdouble            since = clock - self->aired;
	LrgAirFlowComponent     *air;
	LrgAirFlow              *flow;
	LrgAirSample             sample;
	g_autoptr(LrgVolatility) water = NULL;
	gfloat                   at[3];
	gdouble                  holds;
	gdouble                  dried;
	gdouble                  dripped;
	gdouble                  share;
	guint                    place = 0;

	if (since >= 0.0 && since < AIRS)
		return;
	self->aired = clock;
	air = lrg_air_flow_component_find (world);
	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	share = flow != NULL && lrg_substance_part_is_on (G_OBJECT (entity), "soaking") ? lrg_substance_part_get_setting (G_OBJECT (entity), "soaking", "wets-air") : 0.0;
	if (!(share > 0.0) || !isfinite (share))
		return;
	/* what is not there any more fell off or went into the air; what came by other ways than
	 * lrg_condition_component_happen() is found here first */
	holds = water_of (self);
	dripped = MIN (_lrg_condition_store_take_dripped (self->store, self->id), MAX (self->holds - holds, 0.0));
	dried = MAX (self->holds - holds - dripped, 0.0);
	self->holds = holds;
	lrg_entity3d_get_world_position (entity, at);
	if (!lrg_air_flow_sample (flow, at, &sample) || !(sample.temperature > 0.0f))
		return;
	water = lrg_volatility_new_preset ("water");
	{
		/* A thing nobody is near is worked out from what is remembered of it, and that does not
		 * say how much of it dripped: no more dries than such air takes from both its faces. */
		const LrgCondition *thing = lrg_condition_store_look (self->store, self->id);
		const gdouble       area = thing != NULL ? lrg_condition_get_area (thing) : 0.0;
		const gdouble       speed = sqrt (sample.velocity[0] * sample.velocity[0] + sample.velocity[1] * sample.velocity[1] + sample.velocity[2] * sample.velocity[2]);
		const gdouble       most = 2.0 * 2.0 * MAX (lrg_volatility_get_evaporation (water, sample.temperature, &sample, speed, sqrt (area)), 0.0) * area * MAX (since, 0.0);

		if (dried > most)
		{
			dripped += dried - most;
			dried = most;
		}
	}
	drip (self, world, entity, dripped);
	if (self->puddle > 0.0 && since > 0.0)
	{
		const gdouble area = self->puddle / (1000.0 * STANDS);
		const gdouble gone = CLAMP (lrg_volatility_get_evaporation (water, sample.temperature, &sample, 0.0, sqrt (area)) * area * MIN (since, 10.0), 0.0, self->puddle);

		self->puddle -= gone;
		dried += gone;
	}
	if (dried > 0.0)
	{
		gdouble species[LRG_AIR_N_SPECIES] = { 0.0 };

		dried *= share;
		species[LRG_AIR_WATER_VAPOUR] = dried;
		_lrg_air_gas_exchange (lrg_air_flow_get_gas (flow), sample.room, (gdouble) NAN, species,
		                       dried * (_lrg_air_species_energy (LRG_AIR_WATER_VAPOUR, sample.temperature) - lrg_volatility_get_latent_heat (water, sample.temperature)));
	}
	if (shared->level == NULL && !sample.outside && sample.room != 0)
	{
		Room *room;

		if (shared->rooms == NULL)
			shared->rooms = g_hash_table_new_full (NULL, NULL, NULL, g_free);
		room = g_hash_table_lookup (shared->rooms, GUINT_TO_POINTER (sample.room));
		if (room == NULL && g_hash_table_size (shared->rooms) < 256u)
		{
			room = g_new0 (Room, 1);
			room->place = lrg_condition_store_add_place (self->store);
			room->told = -INFINITY;
			g_hash_table_insert (shared->rooms, GUINT_TO_POINTER (sample.room), room);
		}
		if (room != NULL)
		{
			place = room->place;
			if (!(fabs (clock - room->told) < AIRS))
			{
				LrgConditionWeather weather;

				lrg_condition_weather_init_air (&weather, &sample, sqrt (sample.velocity[0] * sample.velocity[0] + sample.velocity[1] * sample.velocity[1] + sample.velocity[2] * sample.velocity[2]));
				lrg_condition_store_set_weather (self->store, place, &weather);
				room->told = clock;
			}
		}
	}
	if (place != self->place)
	{
		/* told to the store when it joins again */
		self->place = place;
		g_clear_object (&self->mine);
		join (self, world);
	}
}

/* ===================================================================}

 * What it looks like
 * ========================================================================== */

static void
looked (LrgConditionComponent *self)
{
	self->look_of = NULL;
	self->blood_asked = FALSE;
	g_clear_object (&self->blood);
}

static void
look_at (gpointer          component,
         guint             cell,
         LrgConditionLook *look)
{
	LrgConditionComponent *self = LRG_CONDITION_COMPONENT (component);

	if (!self->blood_asked && lrg_condition_get_n_layers (self->look_of) > 0)
	{
		LrgWorld3D       *world = lrg_component_get_world3d (LRG_COMPONENT (self));
		LrgWoundSettings *level = world != NULL ? lrg_wound_settings_get_level_of (world) : NULL;
		LrgWoundSettings *project = world != NULL ? lrg_wound_settings_get_project_of (world) : NULL;

		self->blood_asked = TRUE;
		if (level != NULL || project != NULL)
			self->blood = lrg_wound_settings_new_resolved (G_OBJECT (world), NULL, level, project);
	}
	/* an ageing3d knows more of its rust than this does */
	lrg_condition_look_init_with_blood (look, self->look_of, self->of, cell, self->aged_look != NULL ? self->seen & ~LRG_CONDITION_SHOWS_RUST : self->seen, self->blood);
	if (self->aged_look != NULL && cell < lrg_condition_surface_get_n_cells (self->surface))
	{
		const LrgConditionLook  above = *look;
		const LrgConditionLook *rust = &self->aged_look[cell];

		memset (look, 0, sizeof *look);
		look->roughness = 1.0f;
		lrg_condition_look_put (look, rust->color, rust->color[3], rust->roughness);
		lrg_condition_look_put (look, above.color, above.color[3], above.roughness);
	}
	look->color[3] *= self->strength;
	if (self->paint != NULL)
		self->paint (self, self->look_of, cell, look, self->paint_data);
}

/* Seconds between two pictures of age. */
#define AGES 1.0

/* The colours an ageing3d has for its face, spot by spot, where the shape has a picture of
 * its own; how much of a spot is rust or patina is how much of what is below it hides. */
static void
ask_age (LrgConditionComponent *self,
         LrgEntity3D           *entity,
         gdouble                now)
{
	LrgComponent       *beside = lrg_entity3d_get_component (entity, LRG_TYPE_AGEING_COMPONENT);
	LrgAgeing          *ageing = beside != NULL && lrg_component_get_enabled (beside) && (self->seen & LRG_CONDITION_SHOWS_RUST) && self->look_of != NULL
	                                 ? lrg_ageing_component_get_ageing (LRG_AGEING_COMPONENT (beside)) : NULL;
	const guint32      *texels;
	guint               columns = 0;
	guint               rows = 0;
	guint               n;
	guint               i;
	g_autofree gfloat  *colors = NULL;
	g_autofree gfloat  *crust = NULL;

	texels = ageing != NULL && self->surface != NULL ? _lrg_condition_surface_texels (self->surface, &columns, &rows) : NULL;
	if (texels == NULL)
	{
		g_clear_pointer (&self->aged_look, g_free);
		return;
	}
	if (self->aged_look != NULL && now >= self->aged_at && now < self->aged_at + AGES)
		return;
	self->aged_at = now;
	n = lrg_condition_surface_get_n_cells (self->surface);
	if (self->aged_look == NULL)
		self->aged_look = g_new0 (LrgConditionLook, n);
	colors = g_new (gfloat, 3 * (gsize) columns * rows);
	crust = g_new (gfloat, (gsize) columns * rows);
	lrg_ageing_fill_map (ageing, self->look_of, lrg_condition_store_get_kinds (self->store), NULL, sqrt (lrg_condition_surface_get_area (self->surface)), columns, rows, self->id, colors, NULL, crust);
	for (i = 0; i < columns * rows; i++)
	{
		LrgConditionLook *spot;

		if (texels[i] >= n)
			continue;
		spot = &self->aged_look[texels[i]];
		memcpy (spot->color, colors + 3 * (gsize) i, 3 * sizeof (gfloat));
		spot->color[3] = CLAMP (crust[i], 0.0f, 1.0f);
		spot->roughness = 0.92f;
		spot->metallic = 0.0f;
	}
}

/* Until look_done() nothing that is looked at goes away or changes. */
static void
look_begins (LrgConditionComponent *self)
{
	g_object_ref (self);
	self->showing = TRUE;
}

static void
look_done (LrgConditionComponent *self)
{
	self->showing = FALSE;
	if (self->leaves)
	{
		self->leaves = FALSE;
		leave (self);
	}
	g_object_unref (self);
}

static void
show (LrgConditionComponent *self,
      LrgEntity3D           *entity,
      gdouble                now)
{
	look_begins (self);
	self->seen = _lrg_condition_shows_of (entity, self->shows, &self->strength);
	self->look_of = self->seen != LRG_CONDITION_SHOWS_NOTHING ? lrg_condition_store_look (self->store, self->id) : NULL;
	ask_age (self, entity, now);
	if (self->look_of != NULL || self->skin != NULL)
		_lrg_condition_skin_update (&self->skin, entity, self->surface, self->look_of, self->grain, now, look_at, self);
	looked (self);
	look_done (self);
}

LrgConditionShows
_lrg_condition_component_get_shows (LrgConditionComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       strength;

	/* it can be seen on a mesh that stays as it is and on cloth, not on a body that bends */
	if (entity != NULL && lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) == NULL && lrg_entity3d_get_component (entity, LRG_TYPE_CLOTH_COMPONENT) == NULL)
		return LRG_CONDITION_SHOWS_NOTHING;
	return self->store != NULL && entity != NULL ? _lrg_condition_shows_of (entity, self->shows, &strength) : LRG_CONDITION_SHOWS_NOTHING;
}

void
lrg_condition_component_set_painter (LrgConditionComponent *self,
                                     LrgConditionPaintFunc  paint,
                                     gpointer               user_data,
                                     GDestroyNotify         destroy)
{
	g_return_if_fail (LRG_IS_CONDITION_COMPONENT (self));
	if (self->paint_destroy != NULL)
		self->paint_destroy (self->paint_data);
	self->paint = paint;
	self->paint_data = user_data;
	self->paint_destroy = destroy;
}

gboolean
lrg_condition_component_look_at (LrgConditionComponent *self,
                                 const gfloat          *position,
                                 LrgConditionLook      *look)
{
	LrgEntity3D *entity;
	gfloat       back[16];
	gfloat       local[3];

	g_return_val_if_fail (LRG_IS_CONDITION_COMPONENT (self), FALSE);
	g_return_val_if_fail (position != NULL && look != NULL, FALSE);
	memset (look, 0, sizeof *look);
	look->roughness = 1.0f;
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	/* nor from its own painter */
	if (self->showing || self->store == NULL || entity == NULL || !lrg_math3d_invert (self->at, back))
		return FALSE;
	self->seen = _lrg_condition_shows_of (entity, self->shows, &self->strength);
	self->look_of = self->seen != LRG_CONDITION_SHOWS_NOTHING ? lrg_condition_store_look (self->store, self->id) : NULL;
	if (self->look_of == NULL)
		return FALSE;
	lrg_math3d_transform_point (back, position, local);
	look_begins (self);
	look_at (self, self->surface != NULL ? lrg_condition_surface_find_cell (self->surface, local) : 0, look);
	looked (self);
	look_done (self);
	return TRUE;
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

	{
		LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (self));
		g_autoptr(LrgMadeOf) made = entity != NULL && (self->material == NULL || *self->material == '\0') ? lrg_made_of_find (entity) : NULL;
		gdouble              thick = self->thickness;

		if (made != NULL && !self->thickness_given)
			lrg_made_of_get_layer (made, 0, &thick, NULL);
		(void) lrg_condition_traits_init (&traits, NULL, made != NULL ? (gpointer) lrg_substance_get_name (lrg_made_of_get_outside (made)) : self->material, thick);
	}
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
	if (!self->asked || self->generation != lrg_substance_parts_get_generation () || self->settled != g_atomic_int_get (&settled))
	{
		self->settled = g_atomic_int_get (&settled);
		self->generation = lrg_substance_parts_get_generation ();
		join (self, world);
		self->asked = TRUE;
	}
	if (self->store == NULL)
		return;
	shared_step (shared_of (world), world, delta);
	meet_air (self, world, entity);
	if (self->store == NULL)
		return;
	show (self, entity, lrg_world3d_get_time (world));
	/* its painter may have changed it */
	if (self->store == NULL)
		return;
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

void
_lrg_condition_component_take_part (LrgEntity3D *entity)
{
	static const gchar *const parts[] = { "soaking", "decay" };
	guint                     i;

	if (lrg_entity3d_get_component (entity, LRG_TYPE_CONDITION_COMPONENT) != NULL)
		return;
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
		if (lrg_substance_part_is_on (G_OBJECT (entity), parts[i]) && lrg_substance_part_get_setting (G_OBJECT (entity), parts[i], "everything") > 0.0)
		{
			g_autoptr(LrgConditionComponent) mine = g_object_new (LRG_TYPE_CONDITION_COMPONENT, NULL);

			lrg_entity3d_add_component (entity, LRG_COMPONENT (mine));
			return;
		}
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
	return _lrg_condition_component_splash (self, name, position, radius, amount, 0.0);
}

gdouble
_lrg_condition_component_splash (LrgConditionComponent *self,
                                 const gchar           *name,
                                 const gfloat          *position,
                                 gdouble                radius,
                                 gdouble                amount,
                                 gdouble                wet)
{
	LrgConditionKinds *kinds;
	gfloat             back[16];
	gfloat             local[3];
	gint               at;

	g_return_val_if_fail (LRG_IS_CONDITION_COMPONENT (self), 0.0);
	g_return_val_if_fail (name != NULL, 0.0);

	/* a painter only looks */
	if (self->store == NULL || self->showing)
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
	{
		const gdouble before = g_str_equal (name, LRG_CONDITION_WATER) || g_str_equal (name, LRG_CONDITION_FILM) ? water_of (self) : NAN;
		const gdouble found = lrg_condition_store_happen (self->store, self->id, (guint) at, position, radius, amount);

		if (!isnan (before))
			self->holds = MAX (self->holds + water_of (self) - before, 0.0);
		return found;
	}
	at = lrg_condition_kinds_find_layer (kinds, name);
	if (at < 0 || lrg_condition_store_look (self->store, self->id) == NULL)
		return 0.0;
	{
		const gdouble before = lrg_condition_get_added_mass (lrg_condition_store_look (self->store, self->id), 0.0);

		lrg_condition_store_add_layer (self->store, self->id, (guint) at, position, radius, amount, wet);
		return lrg_condition_get_added_mass (lrg_condition_store_look (self->store, self->id), 0.0) - before;
	}
}

static void
lrg_condition_component_finalize (GObject *object)
{
	LrgConditionComponent *self = LRG_CONDITION_COMPONENT (object);

	leave (self);
	lrg_condition_component_set_painter (self, NULL, NULL, NULL);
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
	case THING_GRAIN:     g_value_set_float (value, self->grain); break;
	case THING_SHOWS:     g_value_set_boolean (value, self->shows); break;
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
	case THING_THICKNESS:
		self->thickness = g_value_get_double (value);
		self->thickness_given = TRUE;
		break;
	case THING_KINDS:     g_set_str (&self->kinds, g_value_get_string (value)); break;
	case THING_SETTINGS:  g_set_str (&self->settings, g_value_get_string (value)); break;
	case THING_SHELTER:   self->shelter = g_value_get_double (value); break;
	case THING_SPOTS:     self->spots = g_value_get_uint (value); break;
	case THING_GRAIN:     self->grain = g_value_get_float (value); break;
	case THING_SHOWS:     self->shows = g_value_get_boolean (value); return;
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
	 * A material of the library: "cotton", "mild-steel".  Without one it is the outermost
	 * of what an #LrgWeightComponent beside it or above it says the thing is made of.
	 *
	 * Since: 0.38
	 */
	thing_properties[THING_MATERIAL] = g_param_spec_string ("material", NULL, "A material of the library", NULL, flags);

	/**
	 * LrgConditionComponent:thickness:
	 *
	 * Metres.  Where nobody sets it and the thing says what it is made of, it is that of
	 * its outermost layer.
	 *
	 * Since: 0.38
	 */
	thing_properties[THING_THICKNESS] = g_param_spec_double ("thickness", NULL, "Metres", 1e-6, 100.0, 1e-3, flags);

	/**
	 * LrgConditionComponent:kinds:
	 *
	 * Which of the kinds that the parts switch on are remembered of this thing, when
	 * that is not what the level has: "water, mud", "all, -mud" or "none".
	 *
	 * Since: 0.38
	 */
	thing_properties[THING_KINDS] = g_param_spec_string ("kinds", NULL, "What is remembered of it", NULL, flags);

	/**
	 * LrgConditionComponent:settings:
	 *
	 * What else is other than in the level: "drying-speed: 0.1".
	 *
	 * Since: 0.38
	 */
	thing_properties[THING_SETTINGS] = g_param_spec_string ("settings", NULL, "Other numbers", NULL, flags);

	/**
	 * LrgConditionComponent:shelter:
	 *
	 * Share of the rain that is kept off it.
	 *
	 * Since: 0.38
	 */
	thing_properties[THING_SHELTER] = g_param_spec_double ("shelter", NULL, "Share of the rain kept off", 0.0, 1.0, 0.0, flags);

	/**
	 * LrgConditionComponent:spots:
	 *
	 * How finely it is remembered at best.
	 *
	 * Since: 0.38
	 */
	thing_properties[THING_SPOTS] = g_param_spec_uint ("spots", NULL, "How finely at best", 8, 32768, 2048, flags);
	/**
	 * LrgConditionComponent:grain:
	 *
	 * How large the clods are that one sees what lies on it in, in metres: 0.012 for mud on a
	 * car.  At 0 each spot is one patch of one colour.  Only the picture changes.  It counts
	 * from when its coat is made: set it before anything shows.
	 *
	 * Since: 0.47
	 */
	thing_properties[THING_GRAIN] = g_param_spec_float ("grain", NULL, "Metres, of the clods in the picture", 0.0f, 1.0f, 0.0f, flags);
	/**
	 * LrgConditionComponent:shows:
	 *
	 * Whether one sees what it has been through, for the parts that are on: "soaking" wet and
	 * dirty, "decay" rusty, "heat" charred.  A level says the same of all its things with the
	 * setting "shows" of these parts.  Whatever draws a part of it by itself (drops, ageing,
	 * wounds) keeps doing that alone.
	 *
	 * Since: 0.38
	 */
	thing_properties[THING_SHOWS] = g_param_spec_boolean ("shows", NULL, "One sees its condition", FALSE, flags);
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
