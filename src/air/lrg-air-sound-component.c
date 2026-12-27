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

#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-manager.h"
#include "../world3d/lrg-entity3d.h"
#include "../graphics/lrg-camera3d.h"
#include "lrg-air-draught-private.h"
#include "lrg-air-flow-component-private.h"
#include "lrg-air-microphone.h"
#include "lrg-air-share-private.h"
#include "lrg-air-sound-bus.h"
#include "lrg-air-sound-component.h"
#include "lrg-air-sound-private.h"
#include "lrg-air-wind-noise.h"

#define WORLD_KEY "lrg-air-sound-component"
#define MOST_DRAUGHTS 16u

/* What listens, on the audio thread.  The sound keeps it, and the mixer keeps
 * the sound, so it outlives the component when it has to. */
typedef struct
{
	LrgAirWindNoise  *wind;
	LrgAirMicrophone *recorder;
	gint              records;     /* whether it goes through @recorder */
	gfloat            full_scale;  /* pascal, without it */
} Ear;

/* Air that rushes through an opening. */
typedef struct
{
	LrgAirDraught *source;       /* NULL: free */
	guint          id;           /* in the sound */
	gfloat         at[3];
	guint          idle;         /* looks since it was one of the loudest */
} Rush;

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

	gchar         *head_name;      /* of a measured head, or NULL */
	/* what the player said, as it was last looked at */
	LrgAudioListening listening;
	gboolean       mono;
	gchar         *player_head;
	gchar         *used_head;      /* the name the sound was given last */
	gchar         *microphone;     /* nick of an LrgAirMicrophoneKind, or NULL */
	guint          max_sources;

	LrgAirSound   *sound;
	AirShare      *share;
	LrgAirGrid    *grid;           /* its */
	LrgAirSoundBus *hears;
	gulong         heard;
	GWeakRef       air;            /* the LrgAirFlowComponent found last */
	guint          wait;
	gdouble        cost;           /* ms */
	gdouble        before;         /* the level's time after the last frame */
	gfloat         stood[3];       /* the listener then */
	gfloat         walks[3];       /* m/s */
	gboolean       has_stood;
	Ear           *ear;            /* the sound's */
	gconstpointer  sunk_by;        /* whose liquid the head is in, or NULL */
	gfloat         surface;        /* of it, world y */
	guint          sunk_for;       /* frames until that is old */
	gfloat         head[3];
	gboolean       has_head;
	guint          draughts;       /* the most openings that are heard */
	Rush           rushes[MOST_DRAUGHTS];
	guint          looks;
	LrgAudioMixer *mixer;          /* set by the game */
	LrgAudioMixer *playing_in;
	guint64        voice;
	guint          handed;         /* samples of the sound that were taken at the last frame */
	gfloat         unheard;        /* s that nobody took any, and there is no mixer */
	LrgWorld3D    *world;          /* weak: while it is in it */
};

G_DEFINE_FINAL_TYPE (LrgAirSoundComponent, lrg_air_sound_component, LRG_TYPE_COMPONENT)

#define RATE 48000u
#define MOST_SOURCES 96u
#define UNHEARD 0.25f          /* s without anybody who listens until pulses are let go */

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
	PROP_MICROPHONE,
	PROP_MAX_SOURCES,
	PROP_DRAUGHTS,
	PROP_HEAD,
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
	self->grid = NULL;
	g_clear_pointer (&self->share, _lrg_air_share_leave);
}

/* What listens, on the audio thread: the wind in it, then what turns pressure
 * into samples. */
static void
hear (gfloat   *samples,
      guint     frames,
      guint     channels,
      guint     rate,
      gpointer  user_data)
{
	Ear *ear = user_data;

	lrg_audio_effect_process (LRG_AUDIO_EFFECT (ear->wind), samples, frames, channels, rate);
	if (g_atomic_int_get (&ear->records))
		lrg_audio_effect_process (LRG_AUDIO_EFFECT (ear->recorder), samples, frames, channels, rate);
	else
		_lrg_air_plain_ear (samples, frames * channels, ear->full_scale);
}

static void
ear_clear (gpointer data)
{
	Ear *ear = data;

	g_object_unref (ear->wind);
	g_object_unref (ear->recorder);
}

static void
ear_free (gpointer data)
{
	g_atomic_rc_box_release_full (data, ear_clear);
}

/* Something in the level makes a sound. */
static void
on_pulse (LrgAirSoundBus       *bus,
          LrgAirPulse          *pulse,
          LrgAirSoundComponent *self)
{
	(void) bus;
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	/* without a mixer they would pile up, and all be heard in the moment there
	 * is one */
	if (self->unheard > UNHEARD)
		return;
	/* when there is much to hear, small things are the first to go */
	if (lrg_air_sound_get_n_playing (self->sound) >= (lrg_air_pulse_get_kind (pulse) == LRG_AIR_PULSE_CONTACT ? self->max_sources * 3u / 4u
	                                                                                                          : self->max_sources))
		return;
	if (!_lrg_air_sound_is_following (self->sound))
		lrg_air_sound_follow (self->sound, lrg_world3d_get_fixed_time (self->world));
	(void) lrg_air_sound_play_pulse (self->sound, pulse);
}

static void
stop_rush (LrgAirSoundComponent *self,
           Rush                 *rush)
{
	if (rush->source == NULL)
		return;
	lrg_air_sound_stop (self->sound, rush->id);
	g_clear_object (&rush->source);
}

/* The openings that air rushes through loudest at the listener sound. */
static void
follow_draughts (LrgAirSoundComponent *self,
                 LrgAirFlow           *flow,
                 const gfloat         *ear)
{
	g_autoptr(LrgAirSnapshot) snap = NULL;
	gdouble                   loud[MOST_DRAUGHTS];
	gfloat                    at[MOST_DRAUGHTS][3];
	gdouble                   speed[MOST_DRAUGHTS];
	gdouble                   area[MOST_DRAUGHTS];
	gboolean                  given[MOST_DRAUGHTS] = { FALSE };
	guint                     n = 0;
	guint                     i;
	guint                     j;

	if (flow != NULL && self->grid != NULL && lrg_air_flow_get_grid (flow) == self->grid && self->draughts > 0)
		snap = lrg_air_grid_ref_snapshot (self->grid);
	for (i = 0; snap != NULL && i < lrg_air_snapshot_get_n_openings (snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (snap, i);
		const gfloat         far = sqrtf ((o->center[0] - ear[0]) * (o->center[0] - ear[0]) + (o->center[1] - ear[1]) * (o->center[1] - ear[1])
		                                  + (o->center[2] - ear[2]) * (o->center[2] - ear[2]));
		LrgAirSample         air;
		gdouble              ways[2];
		gdouble              through;
		gdouble              level;

		/* outdoors rooms join over any width: that is no hole */
		if (far > 40.0f || o->area > 12.0f || o->area < 0.002f)
			continue;
		/* the jet is narrower than its hole: 0.61 of it */
		(void) lrg_air_flow_sample (flow, o->center, &air);
		if (!lrg_air_gas_get_flow (lrg_air_flow_get_gas (flow), i, &ways[0], &ways[1]) || air.density <= 0.0f)
			continue;
		through = MAX (ways[0], ways[1]) / (air.density * 0.61 * o->area);
		if (through < 1.5)
			continue;
		level = _lrg_air_draught_get_power (through, 0.61 * o->area) - 20.0 * log10 (MAX (far, 1.0f));
		for (j = n; j > 0 && loud[j - 1u] < level; j--)
			if (j < self->draughts)
			{
				loud[j] = loud[j - 1u];
				memcpy (at[j], at[j - 1u], sizeof at[j]);
				speed[j] = speed[j - 1u];
				area[j] = area[j - 1u];
			}
		if (j >= self->draughts)
			continue;
		loud[j] = level;
		memcpy (at[j], o->center, sizeof at[j]);
		speed[j] = through;
		area[j] = 0.61 * o->area;
		n = MIN (n + 1u, self->draughts);
	}
	for (j = 0; j < MOST_DRAUGHTS; j++)
	{
		Rush *rush = &self->rushes[j];

		if (rush->source == NULL)
			continue;
		for (i = 0; i < n; i++)
			if (!given[i] && fabsf (at[i][0] - rush->at[0]) + fabsf (at[i][1] - rush->at[1]) + fabsf (at[i][2] - rush->at[2]) < 0.6f)
				break;
		if (i < n)
		{
			given[i] = TRUE;
			rush->idle = 0;
			memcpy (rush->at, at[i], sizeof rush->at);
			lrg_air_sound_move (self->sound, rush->id, rush->at, NULL);
			_lrg_air_draught_set (rush->source, speed[i], area[i]);
		}
		else
		{
			_lrg_air_draught_set (rush->source, 0.0, 0.0);
			if (++rush->idle > 10u || !lrg_air_sound_is_playing (self->sound, rush->id))
				stop_rush (self, rush);
		}
	}
	for (i = 0; i < n; i++)
	{
		for (j = 0; j < MOST_DRAUGHTS && self->rushes[j].source != NULL; j++)
			;
		if (given[i] || j == MOST_DRAUGHTS)
			continue;
		memcpy (self->rushes[j].at, at[i], sizeof at[i]);
		self->rushes[j].idle = 0;
		self->rushes[j].source = _lrg_air_draught_new (0x64726175u + self->looks);
		_lrg_air_draught_set (self->rushes[j].source, speed[i], area[i]);
		/* 1 is a pascal */
		self->rushes[j].id = lrg_air_sound_play_source (self->sound, LRG_AUDIO_SOURCE (self->rushes[j].source), 93.9794f, at[i]);
		if (self->rushes[j].id == 0)
			g_clear_object (&self->rushes[j].source);
	}
}

/* The air sound goes through, and what of its wind is on the listener. */
static void
follow_air (LrgAirSoundComponent *self,
            gfloat                delta)
{
	LrgAirFlowComponent   *air = _lrg_air_flow_component_seek (&self->air, &self->wait, self->world);
	LrgAirFlow            *flow;
	g_autoptr(LrgAirState) state = NULL;
	gfloat                 at[3];
	gfloat                 v[3];
	guint                  k;

	flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	if (flow != NULL)
		state = lrg_air_flow_ref_state (flow);
	lrg_air_sound_set_state (self->sound, state);
	if (state == NULL || !lrg_air_sound_bus_get_listener (self->hears, at))
	{
		lrg_air_wind_noise_set_speed (self->ear->wind, 0.0f);
		return;
	}
	lrg_air_state_get_velocity (state, at, v);
	for (k = 0; k < 3; k++)
	{
		const gfloat step = delta > 0.0f && self->has_stood ? (at[k] - self->stood[k]) / delta : 0.0f;

		/* who is put somewhere else does not run */
		if (fabsf (step) < 100.0f)
			self->walks[k] += (step - self->walks[k]) * (1.0f - expf (-delta / 0.1f));
		self->stood[k] = at[k];
		v[k] -= self->walks[k];
	}
	self->has_stood = TRUE;
	/* no wind blows over ears that are under */
	lrg_air_wind_noise_set_speed (self->ear->wind, self->sunk_by != NULL ? 0.0f : sqrtf (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
	if (self->looks++ % 6u == 0)
		follow_draughts (self, flow, at);
}

/* The microphone that is asked for, or the ears of a player. */
static void
choose_ear (LrgAirSoundComponent *self)
{
	g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_AIR_MICROPHONE_KIND);
	const GEnumValue     *kind = self->microphone != NULL ? g_enum_get_value_by_nick (klass, self->microphone) : NULL;
	const gboolean        body = kind == NULL || kind->value == LRG_AIR_MICROPHONE_EAR;
	LrgAirEars            ears = self->ears;
	const gchar          *head = self->head_name;

	/* what the player listens with counts more than what the level says; a film has
	 * no player */
	if (self->mono)
		ears = LRG_AIR_EARS_POINT;
	else if (self->listening == LRG_AUDIO_LISTENING_SPEAKERS)
		ears = LRG_AIR_EARS_SPEAKERS;
	else if (self->listening == LRG_AUDIO_LISTENING_HEADPHONES)
	{
		ears = LRG_AIR_EARS_BINAURAL;
		head = self->player_head != NULL ? self->player_head : head;
	}
	if (kind != NULL)
		lrg_air_microphone_set_kind (self->ear->recorder, (LrgAirMicrophoneKind) kind->value);
	g_atomic_int_set (&self->ear->records, kind != NULL);
	/* a recorder has no head */
	/* and sound goes through one that is under water */
	lrg_air_sound_set_ears (self->sound, body && self->sunk_by == NULL ? ears : LRG_AIR_EARS_POINT);
	/* only what is new: a program may have given the sound a head of its own */
	if (g_strcmp0 (head, self->used_head) != 0)
	{
		g_free (self->used_head);
		self->used_head = g_strdup (head);
		lrg_air_sound_set_head_name (self->sound, head);
	}
	lrg_air_wind_noise_set_diameter (self->ear->wind, body ? 0.18f : kind->value == LRG_AIR_MICROPHONE_MEASURING ? 0.09f : 0.03f);
}

/* Whether the player changed something (LrgAudioSettings). */
static void
follow_player (LrgAirSoundComponent *self)
{
	LrgAudioManager   *manager = lrg_audio_manager_get_default ();
	const gchar       *head = NULL;
	LrgAudioListening  listening = lrg_audio_manager_get_listening (manager, &head);
	gboolean           mono = lrg_audio_manager_get_mono (manager);

	if (_lrg_air_sound_is_offline (self->sound))
	{
		listening = LRG_AUDIO_LISTENING_GAME;
		mono = FALSE;
		head = NULL;
	}
	if (listening == self->listening && mono == self->mono && g_strcmp0 (head, self->player_head) == 0)
		return;
	self->listening = listening;
	self->mono = mono;
	if (g_strcmp0 (head, self->player_head) != 0)
	{
		g_free (self->player_head);
		self->player_head = g_strdup (head);
	}
	choose_ear (self);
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
	self->voice = lrg_audio_mixer_play_source (mixer, LRG_AUDIO_SOURCE (self->sound),
	                                           self->bus != NULL && lrg_audio_mixer_has_bus (mixer, self->bus) ? self->bus : "master", 1.0);
	if (self->voice != 0)
		self->playing_in = g_object_ref (mixer);
}

gboolean
_lrg_air_sound_component_get_head (LrgAirSoundComponent *self,
                                   gfloat               *out_position)
{
	memcpy (out_position, self->head, sizeof self->head);
	return self->has_head;
}

gboolean
_lrg_air_sound_component_is_under (LrgAirSoundComponent *self)
{
	return self->sunk_by != NULL;
}

void
_lrg_air_sound_component_immerse (LrgAirSoundComponent *self,
                                  gconstpointer         owner,
                                  gfloat                share,
                                  gfloat                surface,
                                  const gfloat         *gains)
{
	const gboolean was = self->sunk_by != NULL;

	if (share <= 0.0f && self->sunk_by != owner)
		return;
	self->sunk_by = share > 0.0f ? owner : NULL;
	if (self->sound != NULL && (self->sunk_by != NULL) != was)
		choose_ear (self);
	self->surface = surface;
	self->sunk_for = 30;
	if (self->sound != NULL)
		lrg_air_sound_set_immersion (self->sound, share, gains);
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

		memcpy (self->head, position, sizeof self->head);
		self->has_head = TRUE;
		/* what comes from above comes in right over the head: anywhere else
		 * the surface sends it back */
		if (self->sunk_by != NULL && self->sunk_for-- == 0)
			_lrg_air_sound_component_immerse (self, self->sunk_by, 0.0f, 0.0f, NULL);
		if (self->sunk_by != NULL)
			position[1] = MAX (position[1], self->surface + 0.05f);
		lrg_air_sound_set_listener (self->sound, position, length > 1e-9f ? forward : NULL, up);
		lrg_air_sound_bus_set_listener (self->hears, position);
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
	self->share = _lrg_air_share_join (self->world, at, self->size, self->cell, FALSE);
	self->grid = _lrg_air_share_get_grid (self->share);
	lrg_air_sound_set_grid (self->sound, self->grid);
}

static void
load_responses (LrgAirSoundComponent *self)
{
	g_autoptr(LrgAirResponses) responses = NULL;
	g_autoptr(GError)          error = NULL;

	if (self->responses == NULL)
		return;
	if (!g_file_test (self->responses, G_FILE_TEST_IS_REGULAR))
	{
		/* it may be named before it is baked */
		g_message ("LrgAirSoundComponent: there is no %s yet: what the rooms do to sound is worked out while the level runs", self->responses);
		return;
	}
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
	self->hears = g_object_ref (lrg_air_sound_bus_get (world));
	self->heard = g_signal_connect (self->hears, "sound", G_CALLBACK (on_pulse), self);
	self->has_stood = FALSE;
}

static void
lrg_air_sound_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (component);
	guint                 i;

	self->world = NULL;
	if (lrg_air_sound_component_find (world) == self)
	{
		g_autoptr(GPtrArray)  others = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_SOUND_COMPONENT);
		LrgAirSoundComponent *next = NULL;

		/* the next one has it now; not one that is leaving too */
		for (i = 0; i < others->len && next == NULL; i++)
			if (LRG_AIR_SOUND_COMPONENT (g_ptr_array_index (others, i))->world == world)
				next = g_ptr_array_index (others, i);
		g_object_set_data (G_OBJECT (world), WORLD_KEY, next);
	}
	stop (self);
	for (i = 0; i < MOST_DRAUGHTS; i++)
		stop_rush (self, &self->rushes[i]);
	/* what sounded in this world is not heard in the next */
	_lrg_air_sound_set_on (self->sound, FALSE);
	_lrg_air_sound_set_on (self->sound, lrg_component_get_enabled (component));
	g_clear_signal_handler (&self->heard, self->hears);
	g_clear_object (&self->hears);
	g_weak_ref_set (&self->air, NULL);
	lrg_air_sound_set_state (self->sound, NULL);
	drop_grid (self);
}

/* Switched off it is silent, takes no sounds, and does not play on what there
 * was: nobody renders it, so nothing in it would ever end. */
static void
on_enabled (LrgAirSoundComponent *self)
{
	const gboolean on = lrg_component_get_enabled (LRG_COMPONENT (self));
	guint          i;

	if (!on)
	{
		stop (self);
		for (i = 0; i < MOST_DRAUGHTS; i++)
			stop_rush (self, &self->rushes[i]);
	}
	_lrg_air_sound_set_on (self->sound, on);
}

/* Grid and sound as the level is; with @now also when no time has passed. */
static void
look (LrgAirSoundComponent *self,
      gboolean              now)
{
	if (self->grid == NULL)
		make_grid (self);
	_lrg_air_share_sync (self->share, now);
	follow_player (self);
	follow_mixer (self);
	lrg_air_sound_update (self->sound);
}

static void
lrg_air_sound_component_late_update (LrgComponent *component,
                                     gfloat        delta)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (component);
	gdouble               time;
	gint64                start;

	if (self->world == NULL)
		return;
	start = g_get_monotonic_time ();
	time = lrg_world3d_get_fixed_time (self->world);
	/* a film renders this frame now; a game plays what is there now */
	lrg_air_sound_follow (self->sound, _lrg_air_sound_is_offline (self->sound) ? self->before : time);
	self->before = time;
	follow_listener (self);
	follow_air (self, delta);
	look (self, FALSE);
	{
		const guint handed = _lrg_air_sound_get_handed (self->sound);

		self->unheard = self->playing_in != NULL || handed != self->handed ? 0.0f : self->unheard + delta;
		self->handed = handed;
	}
	/* the grid counts for itself */
	self->cost += (gdouble) (g_get_monotonic_time () - start) * 1e-3 - _lrg_air_share_get_last (self->share);
}

gdouble
_lrg_air_sound_component_take_cost (LrgAirSoundComponent *self)
{
	const gdouble cost = self->cost;

	self->cost = 0.0;
	return cost;
}

static void
lrg_air_sound_component_dispose (GObject *object)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (object);

	guint                 i;

	stop (self);
	for (i = 0; i < MOST_DRAUGHTS; i++)
		g_clear_object (&self->rushes[i].source);
	g_clear_signal_handler (&self->heard, self->hears);
	g_clear_object (&self->hears);
	g_clear_object (&self->mixer);
	if (self->sound != NULL)
		drop_grid (self);
	g_clear_object (&self->sound);
	G_OBJECT_CLASS (lrg_air_sound_component_parent_class)->dispose (object);
}

static void
lrg_air_sound_component_finalize (GObject *object)
{
	LrgAirSoundComponent *self = LRG_AIR_SOUND_COMPONENT (object);

	g_free (self->responses);
	g_free (self->bus);
	g_free (self->microphone);
	g_free (self->head_name);
	g_free (self->player_head);
	g_free (self->used_head);
	ear_free (self->ear);
	g_weak_ref_clear (&self->air);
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
	case PROP_MICROPHONE:    g_value_set_string (value, self->microphone); break;
	case PROP_MAX_SOURCES:   g_value_set_uint (value, self->max_sources); break;
	case PROP_DRAUGHTS:      g_value_set_uint (value, self->draughts); break;
	case PROP_HEAD:          g_value_set_string (value, self->head_name); break;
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
		self->ear->full_scale = 20e-6f * powf (10.0f, 0.05f * self->full_scale);
		break;
	case PROP_EARS:
		self->ears = (LrgAirEars) g_value_get_enum (value);
		choose_ear (self);
		break;
	case PROP_MICROPHONE:
	{
		g_autoptr(GEnumClass) klass = g_type_class_ref (LRG_TYPE_AIR_MICROPHONE_KIND);
		const gchar          *nick = g_value_get_string (value);

		if (nick != NULL && *nick != '\0' && g_enum_get_value_by_nick (klass, nick) == NULL)
		{
			g_warning ("LrgAirSoundComponent: no microphone is called \"%s\"", nick);
			break;
		}
		g_free (self->microphone);
		self->microphone = nick != NULL && *nick != '\0' ? g_strdup (nick) : NULL;
		choose_ear (self);
		break;
	}
	case PROP_MAX_SOURCES:
		self->max_sources = g_value_get_uint (value);
		break;
	case PROP_HEAD:
		g_free (self->head_name);
		self->head_name = g_value_dup_string (value);
		choose_ear (self);
		break;
	case PROP_DRAUGHTS:
		self->draughts = g_value_get_uint (value);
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
	 * Since: 0.36
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x around the entity", 1.0f, 4096.0f, 48.0f, rw);

	/**
	 * LrgAirSoundComponent:size-y:
	 *
	 * The same along y.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres along y around the entity", 1.0f, 1024.0f, 16.0f, rw);

	/**
	 * LrgAirSoundComponent:size-z:
	 *
	 * The same along z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z around the entity", 1.0f, 4096.0f, 48.0f, rw);

	/**
	 * LrgAirSoundComponent:cell:
	 *
	 * The finest cells of the grid in metres: 0.125 for buildings, 0.25 for
	 * large levels.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Cells of the grid in metres", 0.02f, 1.0f, 0.125f, rw);

	/**
	 * LrgAirSoundComponent:live-cell:
	 *
	 * Cells of the waves worked out while playing, where the baked responses
	 * have nothing or a door has moved; 0 for none.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LIVE_CELL] = g_param_spec_float ("live-cell", NULL, "Cells of live waves in metres, 0 for none", 0.0f, 2.0f, 0.25f, rw);

	/**
	 * LrgAirSoundComponent:reach:
	 *
	 * How far around the listener live waves go, in metres.
	 *
	 * Since: 0.36
	 */
	properties[PROP_REACH] = g_param_spec_float ("reach", NULL, "Metres live waves go", 3.0f, 100.0f, 12.0f, rw);

	/**
	 * LrgAirSoundComponent:responses-path:
	 *
	 * A file of lrg_air_responses_save(), baked for the level.
	 *
	 * Since: 0.36
	 */
	properties[PROP_RESPONSES] = g_param_spec_string ("responses-path", NULL, "Baked responses (.rair)", NULL, rw);

	/**
	 * LrgAirSoundComponent:bus:
	 *
	 * The bus of the mixer it plays into, else master.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BUS] = g_param_spec_string ("bus", NULL, "Bus of the mixer", NULL, rw);

	/**
	 * LrgAirSoundComponent:max-responses:
	 *
	 * lrg_air_sound_set_max_responses().
	 *
	 * Since: 0.36
	 */
	properties[PROP_MAX_RESPONSES] = g_param_spec_uint ("max-responses", NULL, "Responses that play at a time", 1, 32, 8, rw);

	/**
	 * LrgAirSoundComponent:full-scale:
	 *
	 * lrg_air_sound_set_full_scale().
	 *
	 * Since: 0.36
	 */
	properties[PROP_FULL_SCALE] = g_param_spec_float ("full-scale", NULL, "Decibels of a full sample", 40.0f, 200.0f, 120.0f, rw);

	/**
	 * LrgAirSoundComponent:ears:
	 *
	 * What hears: headphones, speakers, a point, or a head that was measured
	 * ("binaural", #LrgAirSoundComponent:head).
	 *
	 * Since: 0.36
	 */
	properties[PROP_EARS] = g_param_spec_enum ("ears", NULL, "What hears", LRG_TYPE_AIR_EARS, LRG_AIR_EARS_HEADPHONES, rw);

	/**
	 * LrgAirSoundComponent:microphone:
	 *
	 * An #LrgAirMicrophoneKind by its nick, "body-camera", "phone", "measuring"
	 * or "ear": the level is heard as that has it, overload and all.  %NULL
	 * for #LrgAirSoundComponent:full-scale alone.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MICROPHONE] = g_param_spec_string ("microphone", NULL, "What records", NULL, rw);

	/**
	 * LrgAirSoundComponent:max-sources:
	 *
	 * The most sounds at a time; what touches and falls leaves a quarter of
	 * them to the rest.  A magazine emptied into a wall in a small room has
	 * some 60.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MAX_SOURCES] = g_param_spec_uint ("max-sources", NULL, "Sounds at a time", 1, MOST_SOURCES, 48, rw);

	/**
	 * LrgAirSoundComponent:draughts:
	 *
	 * How many openings are heard that air rushes through, the loudest first: a
	 * broken window in a storm.  It needs an #LrgAirFlowComponent.
	 *
	 * Since: 0.36
	 */
	properties[PROP_DRAUGHTS] = g_param_spec_uint ("draughts", NULL, "Openings that rush", 0, MOST_DRAUGHTS, 4, rw);

	/**
	 * LrgAirSoundComponent:head:
	 *
	 * With "binaural" ears, whose they are: a head's name or the path of its
	 * file, as lrg_air_sound_set_head_name() takes it.  %NULL for "ku100".
	 *
	 * Since: 0.41
	 */
	properties[PROP_HEAD] = g_param_spec_string ("head", NULL, "Whose ears", NULL, rw);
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
	g_weak_ref_init (&self->air, NULL);
	self->ear = g_atomic_rc_box_new0 (Ear);
	self->ear->wind = lrg_air_wind_noise_new (0.18f);
	self->ear->recorder = lrg_air_microphone_new (LRG_AIR_MICROPHONE_EAR);
	self->ear->full_scale = 20.0f;
	self->max_sources = 48;
	self->draughts = 4;
	self->sound = lrg_air_sound_new (RATE, MOST_SOURCES);
	lrg_air_sound_set_ear_func (self->sound, hear, g_atomic_rc_box_acquire (self->ear), ear_free);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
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
	follow_listener (self);
	follow_air (self, 0.0f);
	look (self, TRUE);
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
	_lrg_air_share_sync (self->share, TRUE);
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
