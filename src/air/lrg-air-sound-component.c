/* lrg-air-sound-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSoundComponent: a grid that follows the world, an LrgAirSound in it
 * and a voice in the mixer.
 */

#include "config.h"

#include <string.h>

#include "../audio/lrg-audio-manager.h"
#include "../world3d/lrg-entity3d.h"
#include "../graphics/lrg-camera3d.h"
#include "lrg-air-sound-component.h"

#define WORLD_KEY "lrg-air-sound-component"

struct _LrgAirSoundComponent
{
	LrgComponent   parent_instance;

	gfloat         size[3];
	gfloat         cell;
	gfloat         live_cell;
	gfloat         reach;
	gchar         *responses;
	gchar         *bus;
	guint          max_responses;
	gfloat         full_scale;
	LrgAirEars     ears;

	LrgAirSound   *sound;
	LrgAirGrid    *grid;
	LrgAudioMixer *mixer;          /* set by the game */
	LrgAudioMixer *playing_in;
	guint64        voice;
	gboolean       warned;         /* of a mixer at another rate */
	LrgWorld3D    *world;          /* weak: while it is in it */
};

G_DEFINE_FINAL_TYPE (LrgAirSoundComponent, lrg_air_sound_component, LRG_TYPE_COMPONENT)

#define RATE 48000u

enum
{
	PROP_0,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_LIVE_CELL,
	PROP_REACH,
	PROP_RESPONSES,
	PROP_BUS,
	PROP_MAX_RESPONSES,
	PROP_FULL_SCALE,
	PROP_EARS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
stop (LrgAirSoundComponent *self)
{
	if (self->playing_in != NULL)
		lrg_audio_mixer_stop_voice (self->playing_in, self->voice);
	g_clear_object (&self->playing_in);
	self->voice = 0;
}

/* It is made anew, as large as is asked for now, by the next sync. */
static void
drop_grid (LrgAirSoundComponent *self)
{
	if (self->grid == NULL)
		return;
	lrg_air_sound_set_grid (self->sound, NULL);
	g_clear_object (&self->grid);
}

/* Plays into the mixer there is now. */
static void
follow_mixer (LrgAirSoundComponent *self)
{
	LrgAudioMixer *mixer = self->mixer != NULL ? self->mixer : lrg_audio_manager_get_mixer (lrg_audio_manager_get_default ());

	if (mixer == self->playing_in && (mixer == NULL || lrg_audio_mixer_has_voice (mixer, self->voice)))
		return;
	stop (self);
	if (mixer == NULL)
		return;
	if (lrg_audio_mixer_get_sample_rate (mixer) != RATE && !self->warned)
	{
		self->warned = TRUE;
		g_warning ("LrgAirSoundComponent: the mixer has %u samples a second, not %u: nothing will be heard",
		           lrg_audio_mixer_get_sample_rate (mixer), RATE);
	}
	self->voice = lrg_audio_mixer_play_source (mixer, LRG_AUDIO_SOURCE (self->sound),
	                                           self->bus != NULL && lrg_audio_mixer_has_bus (mixer, self->bus) ? self->bus : "master", 1.0);
	if (self->voice != 0)
		self->playing_in = g_object_ref (mixer);
}

static void
follow_listener (LrgAirSoundComponent *self)
{
	LrgEntity3D *entity = lrg_world3d_get_audio_listener (self->world);
	gfloat       position[3];
	gfloat       forward[3];
	gfloat       up[3] = { 0.0f, 1.0f, 0.0f };

	if (entity != NULL)
	{
		gfloat m[16];

		lrg_entity3d_get_world_matrix (entity, m);
		memcpy (position, m + 12, sizeof position);
		forward[0] = -m[8];
		forward[1] = -m[9];
		forward[2] = -m[10];
		memcpy (up, m + 4, sizeof up);
	}
	else
	{
		LrgCamera *camera = lrg_world3d_get_active_camera (self->world);

		if (!LRG_IS_CAMERA3D (camera))
			return;
		{
			g_autoptr(GrlVector3) at = lrg_camera3d_get_position (LRG_CAMERA3D (camera));
			g_autoptr(GrlVector3) to = lrg_camera3d_get_target (LRG_CAMERA3D (camera));

			position[0] = at->x;
			position[1] = at->y;
			position[2] = at->z;
			forward[0] = to->x - at->x;
			forward[1] = to->y - at->y;
			forward[2] = to->z - at->z;
		}
	}
	{
		const gfloat length = forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2];

		lrg_air_sound_set_listener (self->sound, position, length > 1e-9f ? forward : NULL, up);
	}
}

static void
make_grid (LrgAirSoundComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       at[3] = { 0.0f, 0.0f, 0.0f };
	guint        k;

	if (entity != NULL)
		lrg_entity3d_get_world_position (entity, at);
	for (k = 0; k < 3; k++)
		at[k] -= 0.5f * self->size[k];
	self->grid = lrg_air_grid_new (at, self->size, self->cell);
	lrg_air_sound_set_grid (self->sound, self->grid);
}

static void
load_responses (LrgAirSoundComponent *self)
{
	g_autoptr(LrgAirResponses) responses = NULL;
	g_autoptr(GError)          error = NULL;

	if (self->responses == NULL || !g_file_test (self->responses, G_FILE_TEST_IS_REGULAR))
		return;
	responses = lrg_air_responses_load (self->responses, &error);
	if (responses == NULL)
		g_warning ("LrgAirSoundComponent: %s", error->message);
	else
		lrg_air_sound_set_responses (self->sound, responses);
}

static void
lrg_air_sound_component_world_entered (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (component);

	self->world = world;
	/* the first one has it */
	if (lrg_air_sound_component_find (world) == NULL)
		g_object_set_data (G_OBJECT (world), WORLD_KEY, self);
}

static void
lrg_air_sound_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (component);

	if (lrg_air_sound_component_find (world) == self)
		g_object_set_data (G_OBJECT (world), WORLD_KEY, NULL);
	stop (self);
	lrg_air_sound_set_grid (self->sound, NULL);
	g_clear_object (&self->grid);
	self->world = NULL;
}

static void
lrg_air_sound_component_late_update (LrgComponent *component,
                                     gfloat        delta)
{
	(void) delta;
	lrg_air_sound_component_sync (LRG_AIR_SOUND_COMPONENT (component));
}

static void
lrg_air_sound_component_dispose (GObject *object)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (object);

	stop (self);
	g_clear_object (&self->mixer);
	g_clear_object (&self->sound);
	g_clear_object (&self->grid);
	G_OBJECT_CLASS (lrg_air_sound_component_parent_class)->dispose (object);
}

static void
lrg_air_sound_component_finalize (GObject *object)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (object);

	g_free (self->responses);
	g_free (self->bus);
	G_OBJECT_CLASS (lrg_air_sound_component_parent_class)->finalize (object);
}

static void
lrg_air_sound_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:        g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y:        g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z:        g_value_set_float (value, self->size[2]); break;
	case PROP_CELL:          g_value_set_float (value, self->cell); break;
	case PROP_LIVE_CELL:     g_value_set_float (value, self->live_cell); break;
	case PROP_REACH:         g_value_set_float (value, self->reach); break;
	case PROP_RESPONSES:     g_value_set_string (value, self->responses); break;
	case PROP_BUS:           g_value_set_string (value, self->bus); break;
	case PROP_MAX_RESPONSES: g_value_set_uint (value, self->max_responses); break;
	case PROP_FULL_SCALE:    g_value_set_float (value, self->full_scale); break;
	case PROP_EARS:          g_value_set_enum (value, (gint) self->ears); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_sound_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:
	case PROP_SIZE_Y:
	case PROP_SIZE_Z:
		self->size[prop_id - PROP_SIZE_X] = g_value_get_float (value);
		drop_grid (self);
		break;
	case PROP_CELL:
		self->cell = g_value_get_float (value);
		drop_grid (self);
		break;
	case PROP_LIVE_CELL:
		self->live_cell = g_value_get_float (value);
		lrg_air_sound_set_live (self->sound, self->live_cell, 0.5f, self->reach, NULL);
		break;
	case PROP_REACH:
		self->reach = g_value_get_float (value);
		lrg_air_sound_set_live (self->sound, self->live_cell, 0.5f, self->reach, NULL);
		break;
	case PROP_RESPONSES:
		g_free (self->responses);
		self->responses = g_value_dup_string (value);
		load_responses (self);
		break;
	case PROP_BUS:
		g_free (self->bus);
		self->bus = g_value_dup_string (value);
		stop (self);
		break;
	case PROP_MAX_RESPONSES:
		self->max_responses = g_value_get_uint (value);
		lrg_air_sound_set_max_responses (self->sound, self->max_responses);
		break;
	case PROP_FULL_SCALE:
		self->full_scale = g_value_get_float (value);
		lrg_air_sound_set_full_scale (self->sound, self->full_scale);
		break;
	case PROP_EARS:
		self->ears = (LrgAirEars) g_value_get_enum (value);
		lrg_air_sound_set_ears (self->sound, self->ears);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_sound_component_class_init (LrgAirSoundComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_air_sound_component_dispose;
	object_class->finalize = lrg_air_sound_component_finalize;
	object_class->get_property = lrg_air_sound_component_get_property;
	object_class->set_property = lrg_air_sound_component_set_property;
	component_class->world_entered = lrg_air_sound_component_world_entered;
	component_class->world_exited = lrg_air_sound_component_world_exited;
	component_class->late_update = lrg_air_sound_component_late_update;

	/**
	 * LrgAirSoundComponent:size-x:
	 *
	 * The space around the entity that carries sound, in metres along x.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x around the entity", 1.0f, 4096.0f, 48.0f, rw);

	/**
	 * LrgAirSoundComponent:size-y:
	 *
	 * The same along y.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres along y around the entity", 1.0f, 1024.0f, 16.0f, rw);

	/**
	 * LrgAirSoundComponent:size-z:
	 *
	 * The same along z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z around the entity", 1.0f, 4096.0f, 48.0f, rw);

	/**
	 * LrgAirSoundComponent:cell:
	 *
	 * The finest cells of the grid in metres: 0.125 for buildings, 0.25 for
	 * large levels.
	 *
	 * Since: 0.34
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Cells of the grid in metres", 0.02f, 1.0f, 0.125f, rw);

	/**
	 * LrgAirSoundComponent:live-cell:
	 *
	 * Cells of the waves worked out while playing, where the baked responses
	 * have nothing or a door has moved; 0 for none.
	 *
	 * Since: 0.34
	 */
	properties[PROP_LIVE_CELL] = g_param_spec_float ("live-cell", NULL, "Cells of live waves in metres, 0 for none", 0.0f, 2.0f, 0.25f, rw);

	/**
	 * LrgAirSoundComponent:reach:
	 *
	 * How far around the listener live waves go, in metres.
	 *
	 * Since: 0.34
	 */
	properties[PROP_REACH] = g_param_spec_float ("reach", NULL, "Metres live waves go", 3.0f, 100.0f, 12.0f, rw);

	/**
	 * LrgAirSoundComponent:responses:
	 *
	 * A file of lrg_air_responses_save(), baked for the level.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RESPONSES] = g_param_spec_string ("responses", NULL, "Baked responses (.rair)", NULL, rw);

	/**
	 * LrgAirSoundComponent:bus:
	 *
	 * The bus of the mixer it plays into, else master.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BUS] = g_param_spec_string ("bus", NULL, "Bus of the mixer", NULL, rw);

	/**
	 * LrgAirSoundComponent:max-responses:
	 *
	 * lrg_air_sound_set_max_responses().
	 *
	 * Since: 0.34
	 */
	properties[PROP_MAX_RESPONSES] = g_param_spec_uint ("max-responses", NULL, "Responses that play at a time", 1, 32, 8, rw);

	/**
	 * LrgAirSoundComponent:full-scale:
	 *
	 * lrg_air_sound_set_full_scale().
	 *
	 * Since: 0.34
	 */
	properties[PROP_FULL_SCALE] = g_param_spec_float ("full-scale", NULL, "Decibels of a full sample", 40.0f, 200.0f, 120.0f, rw);

	/**
	 * LrgAirSoundComponent:ears:
	 *
	 * What hears: headphones, speakers or a point.
	 *
	 * Since: 0.34
	 */
	properties[PROP_EARS] = g_param_spec_enum ("ears", NULL, "What hears", LRG_TYPE_AIR_EARS, LRG_AIR_EARS_HEADPHONES, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_sound_component_init (LrgAirSoundComponent *self)
{
	self->size[0] = 48.0f;
	self->size[1] = 16.0f;
	self->size[2] = 48.0f;
	self->cell = 0.125f;
	self->live_cell = 0.25f;
	self->reach = 12.0f;
	self->max_responses = 8;
	self->full_scale = 120.0f;
	self->sound = lrg_air_sound_new (RATE, 32);
}

LrgAirSoundComponent *
lrg_air_sound_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_SOUND_COMPONENT, NULL);
}

LrgAirSoundComponent *
lrg_air_sound_component_find (LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	return g_object_get_data (G_OBJECT (world), WORLD_KEY);
}

LrgAirSound *
lrg_air_sound_component_get_sound (LrgAirSoundComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_SOUND_COMPONENT (self), NULL);
	return self->sound;
}

LrgAirGrid *
lrg_air_sound_component_get_grid (LrgAirSoundComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_SOUND_COMPONENT (self), NULL);
	return self->grid;
}

void
lrg_air_sound_component_sync (LrgAirSoundComponent *self)
{
	g_return_if_fail (LRG_IS_AIR_SOUND_COMPONENT (self));

	if (self->world == NULL)
		return;
	if (self->grid == NULL)
		make_grid (self);
	(void) lrg_air_grid_sync_world (self->grid, self->world);
	(void) lrg_air_grid_update (self->grid);
	follow_listener (self);
	follow_mixer (self);
	lrg_air_sound_update (self->sound);
}

void
lrg_air_sound_component_set_mixer (LrgAirSoundComponent *self,
                                   LrgAudioMixer        *mixer)
{
	g_return_if_fail (LRG_IS_AIR_SOUND_COMPONENT (self));
	g_return_if_fail (mixer == NULL || LRG_IS_AUDIO_MIXER (mixer));

	if (g_set_object (&self->mixer, mixer))
		stop (self);
}

gboolean
lrg_air_sound_component_bake (LrgAirSoundComponent  *self,
                              const gchar           *path,
                              guint                  level,
                              gfloat                 seconds,
                              LrgAirBackend          backend,
                              LrgGpuCompute         *compute,
                              LrgAirBakeProgress     progress,
                              gpointer               user_data,
                              GError               **error)
{
	g_autoptr(LrgAirResponses) responses = NULL;
	g_autoptr(LrgAirSnapshot)  snapshot = NULL;
	gboolean                   done;

	g_return_val_if_fail (LRG_IS_AIR_SOUND_COMPONENT (self), FALSE);
	g_return_val_if_fail (self->world != NULL && level < LRG_AIR_N_LEVELS && seconds > 0.0f, FALSE);

	if (path == NULL)
		path = self->responses;
	if (path == NULL)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT, "The component names no file for its responses");
		return FALSE;
	}
	if (g_file_test (path, G_FILE_TEST_EXISTS))
		responses = lrg_air_responses_load (path, error);
	else
		responses = lrg_air_responses_new ();
	if (responses == NULL)
		return FALSE;
	if (self->grid == NULL)
		make_grid (self);
	(void) lrg_air_grid_sync_world (self->grid, self->world);
	(void) lrg_air_grid_update (self->grid);
	/* rooms that a wall parts are found one call later */
	(void) lrg_air_grid_update (self->grid);
	snapshot = lrg_air_grid_ref_snapshot (self->grid);
	(void) lrg_air_responses_add_places (responses, snapshot, NULL, 0.0f, 0.0f);
	done = lrg_air_responses_bake (responses, snapshot, level, seconds, 0.0f, backend, compute, progress, user_data, error);
	/* the first error counts */
	if (!lrg_air_responses_save (responses, path, done ? error : NULL))
		done = FALSE;
	lrg_air_sound_set_responses (self->sound, responses);
	return done;
}
