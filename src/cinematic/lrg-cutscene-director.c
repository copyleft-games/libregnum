/* lrg-cutscene-director.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCutsceneDirector.
 *
 * One frame of a game:
 *
 *   lrg_cutscene_director_update()  the clock moves; the sequence writes
 *                                   its actors and cameras, then the
 *                                   events it passed are emitted
 *   lrg_world3d_step()              the game goes on; camera rigs run in
 *                                   the late update, after which the
 *                                   world's "late-updated" composes the view
 *   lrg_cutscene_director_get_shot()
 *
 * which is the order #LrgCinematicRenderer films in, so both show the same.
 *
 * The clock is a double, and the player is told where to be rather than
 * how far to move, so the frame rate does not matter.  Where the sequence
 * waits for a choice the step is split, for the same reason.
 *
 * Handlers may do anything: events and the news of actors are collected and
 * emitted when everything is consistent again.  The one question asked in
 * the middle, "resolve-binding", locks the director (self->setting).  So
 * does step_begin() while the player, the actors or borrowed properties are
 * at work, whose own signals reach the game directly: what a handler asks
 * for then is done by step_end().
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-cutscene-director.h"
#include "lrg-camera-rig.h"
#include "lrg-camera-rig-private.h"
#include "lrg-cutscene-actor-private.h"
#include "../person/lrg-person-component.h"
#include "lrg-cutscene-private.h"
#include "lrg-physical-camera.h"
#include "../animation/lrg-anim-graph.h"
#include "../animation/lrg-sequence-player-private.h"
#include "../core/lrg-math3d.h"
#include "../i18n/lrg-localization.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../text/lrg-font-manager.h"
#include "../world3d/components/lrg-ai-component.h"
#include "../world3d/components/lrg-audio-listener-component.h"
#include "../world3d/components/lrg-audio-source-component.h"
#include "../world3d/components/lrg-camera-component.h"
#include "../world3d/lrg-world3d-camera-private.h"
#include "../world3d/lrg-world3d-renderer.h"

/* The view when no camera of the sequence shows */
#define VIEW_GAME "\001game"

#define SYNC_TOLERANCE (0.1)

/* Of what get_sync() and the save game write */
#define STATE_VERSION (1)

/* What rounding may do to a time of @t seconds that went through a float */
#define ROUNDING(t) (1e-6 + (t) * 1.2e-7)

/* "Long ago", for an actor whose blends are over */
#define LONG_AGO (-1e6)

typedef struct
{
	LrgCutscene *cutscene;
	guint        id;
	gboolean     anchored;
	gfloat       position[3];
	gfloat       rotation[4];
	gboolean     keep_anchor;   /* a branch of the same cutscene */
	gboolean     now;           /* asked to interrupt when nobody could */
} Pending;

/* How a cutscene is entered */
typedef struct
{
	gdouble   time;
	GVariant *cast;     /* who plays, from another machine or a save */
	gboolean  branch;   /* follows the running one after a choice */
	gboolean  walk;     /* actors may walk to their marks first */
	gboolean  silent;   /* what is at @time has happened already */
} Entry;

/* A state that was sent or saved.  The strings belong to the variant. */
typedef struct
{
	const gchar *name;      /* NULL: nothing plays */
	gdouble      time;
	gboolean     told;      /* it says whether they gather */
	gboolean     gathering;
	gdouble      gathered;
	gboolean     paused;
	const gchar *choice;
	gdouble      left;
	GVariant    *cast;      /* owned */
	GVariant    *stage;     /* owned */
	Pending      place;     /* the anchor only */
} State;

typedef struct
{
	gchar  *name;
	gchar  *payload;
	gfloat  time;
	guint   serial;    /* of the sequence it came from */
	gboolean jumped;   /* passed by a skip */
} Event;

/* An actor was taken or released, and nobody was told yet */
typedef struct
{
	LrgEntity3D *entity;
	gboolean     taken;
} Notice;

typedef struct
{
	gfloat  time;
	gchar  *camera;
	gfloat  position[3];
} Hint;

typedef struct
{
	gchar   *bus;
	gdouble  base;
} Duck;

typedef struct
{
	LrgEntity3D             *entity;
	LrgAudioSourceComponent *source;
	gchar                   *sound;
	gdouble                  start;
	gfloat                   duration;
} Voice;

struct _LrgCutsceneDirector
{
	GObject parent_instance;

	/* The game */
	LrgWorld3D                *world;       /* weak */
	gulong                     removed_id;
	gulong                     late_id;
	gint                       width;
	gint                       height;
	LrgCamera3D               *gameplay_camera;
	LrgWorld3DRenderer        *renderer;    /* weak */
	gboolean                   on_renderer; /* it has our shot */
	LrgCutsceneCameraFunc      camera_func;
	gpointer                   camera_data;
	GDestroyNotify             camera_destroy;
	GHashTable                *roles;       /* name -> GWeakRef* */
	GPtrArray                 *inputs;
	GPtrArray                 *huds;
	LrgAudioMixer             *mixer;
	LrgAccessibilitySettings  *accessibility;
	GArray                    *controllers; /* GType */
	GHashTable                *registry;    /* name -> LrgCutscene */
	GPtrArray                 *watched;     /* DialogWatch* */
	GPtrArray                 *quest_logs;

	/* The performance */
	LrgSequencePlayer         *player;
	LrgCutscene               *cutscene;
	const LrgCutsceneSettings *s;           /* of cutscene */
	GPtrArray                 *queue;       /* Pending* */
	LrgCutsceneState           state;
	guint                      id;
	guint                      last_id;
	LrgCutscene               *root;        /* what was asked for, and the */
	GPtrArray                 *trail;       /* options taken from there on */
	gdouble                    clock;
	gdouble                    step_from;   /* clock before the player moves */
	gdouble                    mute_left;   /* seconds that were heard, -1 */
	gboolean                   mute_asks;   /* choices among them, too */
	gfloat                     held;        /* others still gather, seconds */
	gfloat                     gathered;    /* seconds actors have walked */
	gboolean                   paused;
	gboolean                   anchored;
	gfloat                     anchor_position[3];
	gfloat                     anchor_rotation[4];
	GPtrArray                 *actors;      /* LrgCutsceneActor* */
	guint                      n_cast;
	GPtrArray                 *bound;       /* bindings told to the player */
	GPtrArray                 *let_go;      /* the player role's, meanwhile */
	GArray                    *holds;       /* gfloat: times the clock waits */
	GArray                    *hints;       /* Hint */
	guint                      next_hint;
	GPtrArray                 *events;      /* Event*, not emitted yet */
	gboolean                   in_update;
	gboolean                   dispatching;
	gboolean                   jumping;     /* the event comes from a skip */
	guint                      serial;      /* counts starts, branches too */
	GPtrArray                 *notices;     /* Notice* */
	gboolean                   setting;     /* half way through a change */
	gboolean                   stepping;    /* by step_begin() */
	LrgWorld3D                *step_world;  /* kept alive meanwhile */
	gboolean                   want_stop;
	gboolean                   leaving;     /* the world: nothing starts */
	gboolean                   shared;      /* others know it by its name */
	gboolean                   want_skip;
	gboolean                   lost;        /* a required actor left */
	guint                      saving;      /* begin_save() calls */
	gboolean                   swapped;     /* the game has everything */
	guint                      loading;     /* begin_load() calls */
	gboolean                   overtaken;   /* a save was loaded over it */
	GVariant                  *loaded;      /* to be entered after that */

	/* What is held besides actors */
	LrgLoans                  *frozen;
	LrgLoans                  *input_loans;
	LrgLoans                  *hud_loans;
	gboolean                   input_blocked;
	gboolean                   hud_hidden;
	gboolean                   hud_wanted;  /* a "cutscene.hud" said show */
	gboolean                   scaled;
	gfloat                     scale_before;
	gfloat                     scale_set;
	GArray                    *ducks;       /* Duck */
	gfloat                     unduck_left;
	GPtrArray                 *bystanders;  /* LrgEntity3D */
	gfloat                     bystanders_age;

	/* The view */
	LrgCameraComponent        *output;      /* carries the camera we show */
	LrgCamera                 *camera_before;
	gboolean                   showing;     /* the output is active */
	LrgCameraShot              shot;
	gboolean                   have_shot;
	gchar                     *view;        /* what shot shows */
	LrgCameraShot              from_shot;
	gboolean                   from_fixed;  /* from from_shot, not the game */
	gboolean                   hears;       /* the ears are at the camera */
	gboolean                   follows;     /* one ended in this frame */
	gchar                     *last_view;   /* and what it showed */
	gboolean                   last_cut[2]; /* cut and cut_next before */
	gfloat                     blend_time;
	gfloat                     blend_duration;
	gboolean                   cut;
	gboolean                   cut_next;    /* asked for between frames */
	gboolean                   stale;       /* the world moved since */
	gdouble                    world_time;
	gfloat                     pending;     /* time the rigs have not seen */
	GPtrArray                 *after;       /* LrgCutsceneAfterPose* */

	/* Interactive parts */
	LrgCutsceneControl         control;
	gfloat                     control_left;
	gfloat                     control_weight;
	gfloat                     control_blend;

	/* Choices */
	LrgCutsceneChoice         *choice;      /* owned by cutscene */
	gboolean                   choice_timed;
	gfloat                     choice_left;

	/* The screen */
	gchar                     *subtitle;
	gchar                     *speaker;
	gfloat                     subtitle_left;
	gfloat                     fade;
	gfloat                     fade_target;
	gfloat                     fade_speed;
	gfloat                     fade_rgb[3];
	gboolean                   fading_out;
	gboolean                   skipping;    /* closes before the jump */
	gfloat                     bars;        /* 0 .. 1 */
	gfloat                     bars_target;
	gfloat                     bars_speed;
	gfloat                     bars_aspect;
	GPtrArray                 *voices;      /* Voice* */
};

enum
{
	PROP_0,
	PROP_WORLD,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_STARTED,
	SIGNAL_FINISHED,
	SIGNAL_EVENT,
	SIGNAL_RESOLVE_BINDING,
	SIGNAL_ACTOR_TAKEN,
	SIGNAL_ACTOR_RELEASED,
	SIGNAL_CHOICE_OPENED,
	SIGNAL_CHOICE_MADE,
	SIGNAL_PRELOAD_HINT,
	SIGNAL_LIP_SYNC,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static void lrg_cutscene_director_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCutsceneDirector, lrg_cutscene_director, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_cutscene_director_saveable_init))

static void     finish      (LrgCutsceneDirector *self,
                             LrgCutsceneEnd       reason);
static void     refresh     (LrgCutsceneDirector *self);
static void     swap_all    (LrgCutsceneDirector *self,
                             gboolean             to_game);
static void     sweep_actors (LrgCutsceneDirector *self);
static void     take_over   (LrgCutsceneDirector *self);
static gboolean can_cast    (LrgCutsceneDirector *self,
                             LrgCutscene         *cutscene);
static void     start_next  (LrgCutsceneDirector *self);
static void     apply_loaded (LrgCutsceneDirector *self);
static gboolean step_begin  (LrgCutsceneDirector *self);
static void     step_end    (LrgCutsceneDirector *self,
                             gboolean             mine);

/* ==========================================================================
 * Enumerations
 * ========================================================================== */

GType
lrg_cutscene_state_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_CUTSCENE_STATE_IDLE, "LRG_CUTSCENE_STATE_IDLE", "idle" },
			{ LRG_CUTSCENE_STATE_GATHERING, "LRG_CUTSCENE_STATE_GATHERING", "gathering" },
			{ LRG_CUTSCENE_STATE_PLAYING, "LRG_CUTSCENE_STATE_PLAYING", "playing" },
			{ LRG_CUTSCENE_STATE_RETURNING, "LRG_CUTSCENE_STATE_RETURNING", "returning" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgCutsceneState", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

GType
lrg_cutscene_end_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_CUTSCENE_END_FINISHED, "LRG_CUTSCENE_END_FINISHED", "finished" },
			{ LRG_CUTSCENE_END_SKIPPED, "LRG_CUTSCENE_END_SKIPPED", "skipped" },
			{ LRG_CUTSCENE_END_STOPPED, "LRG_CUTSCENE_END_STOPPED", "stopped" },
			{ LRG_CUTSCENE_END_INTERRUPTED, "LRG_CUTSCENE_END_INTERRUPTED", "interrupted" },
			{ LRG_CUTSCENE_END_LOST, "LRG_CUTSCENE_END_LOST", "lost" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgCutsceneEnd", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

GType
lrg_cutscene_control_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GFlagsValue values[] = {
			{ LRG_CUTSCENE_CONTROL_NONE, "LRG_CUTSCENE_CONTROL_NONE", "none" },
			{ LRG_CUTSCENE_CONTROL_CAMERA, "LRG_CUTSCENE_CONTROL_CAMERA", "camera" },
			{ LRG_CUTSCENE_CONTROL_MOVE, "LRG_CUTSCENE_CONTROL_MOVE", "move" },
			{ 0, NULL, NULL }
		};
		GType t = g_flags_register_static ("LrgCutsceneControl", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Small things
 * ========================================================================== */

static void
weak_ref_free (gpointer data)
{
	g_weak_ref_clear (data);
	g_free (data);
}

static void
pending_free (gpointer data)
{
	g_object_unref (((Pending *) data)->cutscene);
	g_free (data);
}

static void
event_free (gpointer data)
{
	Event *e = data;

	g_free (e->name);
	g_free (e->payload);
	g_free (e);
}

static void
notice_free (gpointer data)
{
	g_object_unref (((Notice *) data)->entity);
	g_free (data);
}

static void
hint_clear (gpointer data)
{
	g_free (((Hint *) data)->camera);
}

static void
duck_clear (gpointer data)
{
	g_free (((Duck *) data)->bus);
}

static void
voice_free (gpointer data)
{
	Voice *v = data;

	g_clear_object (&v->entity);
	g_clear_object (&v->source);
	g_free (v->sound);
	g_free (v);
}

static gboolean
is_playing (LrgCutsceneDirector *self)
{
	return self->state == LRG_CUTSCENE_STATE_GATHERING || self->state == LRG_CUTSCENE_STATE_PLAYING;
}

/* Whether the performance @serial is still the one that plays. */
static gboolean
goes_on (LrgCutsceneDirector *self,
         guint                serial)
{
	return is_playing (self) && self->serial == serial;
}

static gfloat
length_of (LrgCutsceneDirector *self)
{
	LrgSequence *seq = lrg_sequence_player_get_sequence (self->player);

	return (seq != NULL) ? lrg_sequence_get_length (seq) : 0.0f;
}

static gboolean
plays_once (LrgCutsceneDirector *self)
{
	return lrg_sequence_player_get_play_mode (self->player) == LRG_SEQUENCE_PLAY_ONCE;
}

/* Words, or the key of words. */
static const gchar *
translate (const gchar *text)
{
	const gchar *found = NULL;

	if (text != NULL && *text != '\0')
		found = lrg_localization_get (lrg_localization_get_default (), text);
	return (found != NULL) ? found : text;
}

/* Whether @entity has one of the tags in the list "a, b". */
static gboolean
has_any_tag (LrgEntity3D *entity,
             const gchar *tags)
{
	g_auto(GStrv) list = NULL;
	guint         i;

	if (tags == NULL)
		return FALSE;
	list = g_strsplit_set (tags, ", ", -1);
	for (i = 0; list[i] != NULL; i++)
	{
		if (*list[i] != '\0' && lrg_entity3d_has_tag (entity, list[i]))
			return TRUE;
	}
	return FALSE;
}

static LrgCutsceneActor *
find_actor (LrgCutsceneDirector *self,
            LrgEntity3D         *entity)
{
	guint i;

	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		if (a->entity == entity)
			return a;
	}
	return NULL;
}

/* What @cutscene is registered as, its own name first, or NULL. */
static const gchar *
registered_name (LrgCutsceneDirector *self,
                 LrgCutscene         *cutscene)
{
	const gchar    *name = lrg_cutscene_get_name (cutscene);
	GHashTableIter  iter;
	gpointer        key, value;

	if (name != NULL && g_hash_table_lookup (self->registry, name) == cutscene)
		return name;
	g_hash_table_iter_init (&iter, self->registry);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		if (value == cutscene)
			return key;
	}
	return NULL;
}

/* A jump of the view: this frame's, and the next one's when it happens
 * between two. */
static void
flag_cut (LrgCutsceneDirector *self)
{
	self->cut = TRUE;
	if (!self->in_update)
		self->cut_next = TRUE;
}

/* ==========================================================================
 * The view
 * ========================================================================== */

static gboolean
gameplay_shot (LrgCutsceneDirector *self,
               LrgCameraShot       *out)
{
	LrgCamera *camera = (LrgCamera *) self->gameplay_camera;

	lrg_camera_shot_init (out, self->width, self->height);
	if (self->camera_func != NULL)
		return self->camera_func (self, self->width, self->height, out, self->camera_data);
	if (camera == NULL && self->world != NULL)
	{
		if (!self->showing)
			camera = lrg_world3d_get_active_camera (self->world);
		else if (self->camera_before != NULL)
			camera = self->camera_before;
		else
			camera = _lrg_world3d_get_priority_camera (self->world);
	}
	if (camera == NULL || !LRG_IS_CAMERA3D (camera))
		return FALSE;
	lrg_camera_shot_init_from_camera (out, LRG_CAMERA3D (camera), self->width, self->height, 0.0f);
	return TRUE;
}

static gfloat
sequence_fps (LrgCutsceneDirector *self)
{
	LrgSequence *seq = lrg_sequence_player_get_sequence (self->player);

	return (seq != NULL) ? MAX (lrg_sequence_get_fps (seq), 1.0f) : 30.0f;
}

/* What the sequence shows now; FALSE when it asks for no camera. */
static gboolean
sequence_shot (LrgCutsceneDirector  *self,
               LrgCameraShot        *out,
               const gchar         **out_view,
               gboolean             *out_blending)
{
	const gchar  *from = NULL, *to = NULL;
	gfloat        weight = 1.0f;
	LrgEntity3D  *a = NULL, *b;
	LrgCameraShot first;

	*out_blending = FALSE;
	if (!lrg_sequence_player_get_camera_blend (self->player, &from, &to, &weight))
		return FALSE;
	b = lrg_sequence_player_resolve_binding (self->player, to);
	if (b == NULL || !lrg_camera_shot_init_from_entity (out, b, self->width, self->height, sequence_fps (self)))
		return FALSE;
	*out_view = to;
	if (from != NULL && self->s->camera_blends)
		a = lrg_sequence_player_resolve_binding (self->player, from);
	if (a != NULL && lrg_camera_shot_init_from_entity (&first, a, self->width, self->height, sequence_fps (self)))
	{
		lrg_camera_shot_blend (&first, out, weight, out);
		*out_blending = TRUE;
	}
	return TRUE;
}

/* Makes our camera the world's active one, remembering the game's. */
static void
show_output (LrgCutsceneDirector *self)
{
	LrgCamera *ours = LRG_CAMERA (lrg_camera_component_get_camera (self->output));
	LrgCamera *forced;

	if (self->world == NULL)
		return;
	forced = _lrg_world3d_get_forced_camera (self->world);
	if (forced == ours)
		return;
	/* The game may have switched its camera meanwhile: that is the one to
	 * go back to. */
	g_set_object (&self->camera_before, forced);
	self->showing = TRUE;
	lrg_world3d_set_active_camera (self->world, ours);
}

static void
hide_output (LrgCutsceneDirector *self)
{
	if (!self->showing)
		return;
	self->showing = FALSE;
	if (self->world != NULL &&
	    _lrg_world3d_get_forced_camera (self->world) == LRG_CAMERA (lrg_camera_component_get_camera (self->output)))
		lrg_world3d_set_active_camera (self->world, self->camera_before);
	g_clear_object (&self->camera_before);
}

/* The renderer draws with the game's camera again. */
static void
release_renderer (LrgCutsceneDirector *self)
{
	if (self->renderer != NULL && self->on_renderer)
		lrg_world3d_renderer_set_camera_shot (self->renderer, NULL);
	self->on_renderer = FALSE;
}

/* Lens, shutter and exposure of the frame to come, for the renderer. */
static void
feed_renderer (LrgCutsceneDirector *self)
{
	if (self->renderer == NULL)
		return;
	if (self->state != LRG_CUTSCENE_STATE_IDLE && self->have_shot)
	{
		lrg_world3d_renderer_set_camera_shot (self->renderer, &self->shot);
		self->on_renderer = TRUE;
	}
	else
		release_renderer (self);
	if (self->cut)
		lrg_world3d_renderer_reset_history (self->renderer);
}

/* Composes self->shot from where everything is now. */
static void
refresh (LrgCutsceneDirector *self)
{
	LrgCameraShot  game, shot;
	gboolean       have_game, have = FALSE, blending = FALSE;
	const gchar   *view = VIEW_GAME;
	gfloat         w = 1.0f;

	self->stale = FALSE;
	have_game = gameplay_shot (self, &game);
	if (self->blend_time < self->blend_duration)
		w = _lrg_cutscene_smooth (self->blend_time / self->blend_duration);

	shot = game;
	if (self->state == LRG_CUTSCENE_STATE_PLAYING)
		have = sequence_shot (self, &shot, &view, &blending);
	if (!have)
	{
		view = VIEW_GAME;
		blending = FALSE;
		have = have_game;
		shot = game;
	}
	else if (self->control_weight > 0.0f && have_game)
	{
		if (self->control_weight >= 1.0f)
			shot = game;
		else
			lrg_camera_shot_blend (&shot, &game, _lrg_cutscene_smooth (self->control_weight), &shot);
	}
	if (w < 1.0f && have && (self->from_fixed || have_game))
	{
		lrg_camera_shot_blend (self->from_fixed ? &self->from_shot : &game, &shot, w, &shot);
		blending = TRUE;
	}
	if (have)
	{
		self->shot = shot;
		self->have_shot = TRUE;
	}
	/* else a camera vanished: hold the last picture */

	if (g_strcmp0 (view, self->view) != 0)
	{
		if (self->view != NULL && !blending)
			flag_cut (self);
		g_free (self->view);
		self->view = g_strdup (view);
	}

	if (self->state != LRG_CUTSCENE_STATE_IDLE && self->have_shot)
	{
		LrgCamera3D *camera = lrg_camera_component_get_camera (self->output);

		lrg_camera_component_set_clip (self->output, self->shot.view.near_plane, self->shot.view.far_plane);
		lrg_camera_shot_apply (&self->shot, camera);
		lrg_camera3d_set_aspect (camera, (gfloat) self->width / (gfloat) self->height);
		show_output (self);
	}
}

/* The ears are at the camera, in worlds that have ears.  Their component
 * has written its own place just before, and does so again in the first
 * frame we leave alone. */
static void
move_listener (LrgCutsceneDirector *self)
{
	static const gfloat        rest[3] = { 0.0f, 0.0f, 0.0f };
	LrgEntity3D               *ears = lrg_world3d_get_audio_listener (self->world);
	LrgAudioListenerComponent *listener;
	LrgAudioManager           *manager;
	gfloat                     ahead[3];
	guint                      i;

	if (ears == NULL || !self->hears || !self->have_shot)
		return;
	listener = (LrgAudioListenerComponent *) lrg_entity3d_get_component (ears, LRG_TYPE_AUDIO_LISTENER_COMPONENT);
	if (listener == NULL || !lrg_component_get_enabled (LRG_COMPONENT (listener)))
		return;
	manager = lrg_audio_listener_component_get_audio_manager (listener);
	if (manager == NULL)
		manager = lrg_audio_manager_get_default ();
	for (i = 0; i < 3; i++)
		ahead[i] = self->shot.view.target[i] - self->shot.view.position[i];
	lrg_audio_manager_set_listener (manager, self->shot.view.position, ahead, self->shot.view.up);
	lrg_audio_manager_set_listener_velocity (manager, rest);
}

static void
run_rigs (LrgCutsceneDirector *self,
          gfloat               delta)
{
	const gboolean mine = step_begin (self);
	guint          i;

	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		if (a->taken && (a->use & ACTOR_CAMERA) != 0)
			lrg_camera_rig_update_entity (a->entity, delta);
	}
	step_end (self, mine);
}

/* Rigs forget where they were: after a jump they start settled. */
static void
settle_rigs (LrgCutsceneDirector *self)
{
	const gboolean mine = step_begin (self);
	guint          i, j;

	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor     *a = g_ptr_array_index (self->actors, i);
		g_autoptr(GPtrArray)  rigs = NULL;

		if (!a->taken || (a->use & ACTOR_CAMERA) == 0)
			continue;
		rigs = lrg_entity3d_get_components_of_type (a->entity, LRG_TYPE_CAMERA_RIG);
		for (j = 0; j < rigs->len; j++)
			lrg_camera_rig_reset (g_ptr_array_index (rigs, j));
	}
	run_rigs (self, 0.0f);
	step_end (self, mine);
}

/* The world finished a frame. */
static void
on_late_updated (LrgWorld3D *world,
                 gfloat      delta,
                 gpointer    user_data)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (user_data);
	const gdouble        now = lrg_world3d_get_time (world);
	const gboolean       outer = self->in_update;
	guint                i;

	g_object_ref (self);
	for (i = self->after->len; i-- > 0;)
	{
		if (!_lrg_cutscene_after_pose_step (g_ptr_array_index (self->after, i), delta))
			g_ptr_array_remove_index (self->after, i);
	}

	if (self->state != LRG_CUTSCENE_STATE_IDLE)
	{
		self->in_update = TRUE;
		/* The rigs ran with the world's time, which may be slower than
		 * the cutscene's: they get the rest here. */
		if (self->state == LRG_CUTSCENE_STATE_PLAYING && !self->paused)
		{
			gfloat rest = self->pending - (gfloat) (now - self->world_time);

			if (rest > 1e-4f)
				run_rigs (self, rest);
		}
		refresh (self);
		move_listener (self);
		self->in_update = outer;
	}
	feed_renderer (self);
	self->follows = FALSE;
	self->world_time = now;
	self->pending = 0.0f;
	g_object_unref (self);
}

/* ==========================================================================
 * What is taken besides actors
 * ========================================================================== */

static void
lend_all (LrgLoans    *loans,
          GPtrArray   *objects,
          const gchar *property)
{
	guint i;

	for (i = 0; i < objects->len; i++)
		_lrg_loans_boolean (loans, g_ptr_array_index (objects, i), property, FALSE);
}

static void
update_input (LrgCutsceneDirector *self)
{
	gboolean blocked = is_playing (self) && self->s->block_input && self->control == LRG_CUTSCENE_CONTROL_NONE;
	gboolean mine;

	if (blocked == self->input_blocked)
		return;
	mine = step_begin (self);
	self->input_blocked = blocked;
	if (blocked)
		lend_all (self->input_loans, self->inputs, "enabled");
	else
		_lrg_loans_return (self->input_loans, FALSE);
	step_end (self, mine);
}

static void
update_hud (LrgCutsceneDirector *self)
{
	gboolean hidden = is_playing (self) && self->s->hide_hud && !self->hud_wanted;
	gboolean mine;

	if (hidden == self->hud_hidden)
		return;
	mine = step_begin (self);
	self->hud_hidden = hidden;
	if (hidden)
		lend_all (self->hud_loans, self->huds, "visible");
	else
		_lrg_loans_return (self->hud_loans, FALSE);
	step_end (self, mine);
}

/* The world is not kept alive for this, so it is no loan. */
static void
set_time_scale (LrgCutsceneDirector *self,
                gfloat               scale)
{
	if (self->world == NULL || !isfinite (scale))
		return;
	if (!self->scaled)
	{
		self->scaled = TRUE;
		self->scale_before = lrg_world3d_get_time_scale (self->world);
	}
	lrg_world3d_set_time_scale (self->world, scale);
	self->scale_set = lrg_world3d_get_time_scale (self->world);
}

static void
restore_time_scale (LrgCutsceneDirector *self)
{
	if (self->scaled && self->world != NULL && lrg_world3d_get_time_scale (self->world) == self->scale_set)
		lrg_world3d_set_time_scale (self->world, self->scale_before);
	self->scaled = FALSE;
}

static void
duck (LrgCutsceneDirector *self)
{
	g_auto(GStrv) buses = NULL;
	guint         i, j;

	if (self->mixer == NULL || self->s->duck_buses == NULL || self->s->duck_gain == 1.0f)
		return;
	buses = g_strsplit_set (self->s->duck_buses, ", ", -1);
	for (i = 0; buses[i] != NULL; i++)
	{
		if (*buses[i] == '\0' || !lrg_audio_mixer_has_bus (self->mixer, buses[i]))
			continue;
		/* A bus still coming back from the last time is not at its level */
		for (j = 0; j < self->ducks->len; j++)
		{
			if (strcmp (g_array_index (self->ducks, Duck, j).bus, buses[i]) == 0)
				break;
		}
		if (j == self->ducks->len)
		{
			Duck d;

			d.bus = g_strdup (buses[i]);
			d.base = lrg_audio_mixer_get_bus_gain (self->mixer, buses[i]);
			g_array_append_val (self->ducks, d);
		}
		lrg_audio_mixer_ramp_bus_gain (self->mixer, buses[i],
		                               g_array_index (self->ducks, Duck, j).base * (gdouble) self->s->duck_gain,
		                               (gdouble) self->s->duck_time);
	}
	self->unduck_left = -1.0f;
}

static void
unduck (LrgCutsceneDirector *self,
        gfloat               seconds)
{
	guint i;

	for (i = 0; self->mixer != NULL && i < self->ducks->len; i++)
	{
		const Duck *d = &g_array_index (self->ducks, Duck, i);

		lrg_audio_mixer_ramp_bus_gain (self->mixer, d->bus, d->base, (gdouble) seconds);
	}
	self->unduck_left = seconds;
	if (!(seconds > 0.0f))
		g_array_set_size (self->ducks, 0);
}

/* Named groups stand still: guards who would join in, say. */
static void
freeze_groups (LrgCutsceneDirector *self)
{
	g_auto(GStrv) tags = NULL;
	guint         i, j, k;

	if (self->s->freeze_tags == NULL)
		return;
	tags = g_strsplit_set (self->s->freeze_tags, ", ", -1);
	for (i = 0; tags[i] != NULL; i++)
	{
		g_autoptr(GPtrArray) found = NULL;

		if (*tags[i] == '\0')
			continue;
		found = lrg_world3d_find_by_tag (self->world, tags[i]);
		for (j = 0; j < found->len; j++)
		{
			LrgEntity3D          *e = g_ptr_array_index (found, j);
			g_autoptr(GPtrArray)  all = NULL;

			if (find_actor (self, e) != NULL)
				continue;
			all = lrg_entity3d_get_components (e);
			for (k = 0; k < all->len; k++)
			{
				LrgComponent *c = g_ptr_array_index (all, k);

				if (LRG_IS_AI_COMPONENT (c) || LRG_IS_NAV_AGENT_COMPONENT (c))
					_lrg_loans_boolean (self->frozen, c, "enabled", FALSE);
			}
		}
	}
}

/* ==========================================================================
 * Keeping bystanders out
 * ========================================================================== */

/* Where it happens: at the anchor, else round the player if in it, else
 * round the first actor. */
static void
scene_center (LrgCutsceneDirector *self,
              gfloat              *out)
{
	LrgEntity3D *player = lrg_cutscene_director_get_role (self, "player");
	guint        i;

	memset (out, 0, 3 * sizeof (gfloat));
	if (self->anchored)
	{
		memcpy (out, self->anchor_position, 3 * sizeof (gfloat));
		return;
	}
	if (player != NULL && find_actor (self, player) != NULL)
	{
		lrg_entity3d_get_world_position (player, out);
		return;
	}
	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		if ((a->use & ACTOR_CAMERA) == 0 && (a->use & ACTOR_MOVED) != 0)
		{
			lrg_entity3d_get_world_position (a->entity, out);
			return;
		}
	}
}

/* Sends @e out of the circle: on foot when it can find its way, by a push
 * when it is a body, else directly. */
static void
send_away (LrgCutsceneDirector *self,
           LrgEntity3D         *e,
           const gfloat        *center,
           gfloat               delta)
{
	const gfloat           radius = self->s->clear_radius, speed = self->s->walk_speed;
	LrgNavAgentComponent  *agent;
	LrgRigidBodyComponent *body;
	gfloat                 p[3], d[2], len;

	lrg_entity3d_get_world_position (e, p);
	d[0] = p[0] - center[0];
	d[1] = p[2] - center[2];
	len = sqrtf (d[0] * d[0] + d[1] * d[1]);
	if (len >= radius)
		return;
	d[0] = (len > 1e-3f) ? d[0] / len : 1.0f;
	d[1] = (len > 1e-3f) ? d[1] / len : 0.0f;

	agent = (LrgNavAgentComponent *) lrg_entity3d_get_component (e, LRG_TYPE_NAV_AGENT_COMPONENT);
	body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (e, LRG_TYPE_RIGID_BODY_COMPONENT);
	if (agent != NULL && lrg_world3d_get_navigation (self->world) != NULL)
	{
		gfloat goal[3];

		if (lrg_nav_agent_component_get_destination (agent, goal))
		{
			gfloat gx = goal[0] - center[0], gz = goal[2] - center[2];

			if (gx * gx + gz * gz >= radius * radius)
				return;   /* already on the way out */
		}
		goal[0] = center[0] + d[0] * (radius + 1.0f);
		goal[1] = p[1];
		goal[2] = center[2] + d[1] * (radius + 1.0f);
		lrg_nav_agent_component_set_destination (agent, goal);
	}
	else if (body != NULL && lrg_rigid_body_component_get_body_kind (body) == LRG_DYNAMICS_BODY_DYNAMIC)
	{
		gfloat v[3];

		lrg_rigid_body_component_get_linear_velocity (body, v);
		v[0] = d[0] * speed;
		v[2] = d[1] * speed;
		lrg_rigid_body_component_wake (body);
		lrg_rigid_body_component_set_linear_velocity (body, v);
	}
	else
	{
		p[0] += d[0] * speed * delta;
		p[2] += d[1] * speed * delta;
		lrg_entity3d_set_world_position (e, p);
	}
}

static void
clear_area (LrgCutsceneDirector *self,
            gfloat               delta)
{
	gboolean mine;
	gfloat   center[3];
	guint    i;

	if (!(self->s->clear_radius > 0.0f) || self->s->clear_tag == NULL)
		return;
	mine = step_begin (self);

	/* Whoever comes along later is found soon enough */
	self->bystanders_age -= delta;
	if (self->bystanders == NULL || self->bystanders_age <= 0.0f)
	{
		g_autoptr(GPtrArray) found = lrg_world3d_find_by_tag (self->world, self->s->clear_tag);

		g_clear_pointer (&self->bystanders, g_ptr_array_unref);
		self->bystanders = g_ptr_array_new_with_free_func (g_object_unref);
		for (i = 0; i < found->len; i++)
			g_ptr_array_add (self->bystanders, g_object_ref (g_ptr_array_index (found, i)));
		self->bystanders_age = 0.5f;
	}

	scene_center (self, center);
	for (i = 0; i < self->bystanders->len; i++)
	{
		LrgEntity3D *e = g_ptr_array_index (self->bystanders, i);

		if (lrg_entity3d_get_world (e) == self->world && find_actor (self, e) == NULL)
			send_away (self, e, center, delta);
	}
	step_end (self, mine);
}

/* ==========================================================================
 * Finding the cast
 * ========================================================================== */

typedef struct
{
	const gchar           *binding;
	const gchar           *display;
	guint                  use;
	const LrgCutsceneRole *role;
	LrgEntity3D           *entity;   /* owned */
	gboolean               spawned;
} Part;

static void
part_clear (gpointer data)
{
	g_clear_object (&((Part *) data)->entity);
}

static gboolean
has_part (GArray      *parts,
          LrgEntity3D *entity)
{
	guint i;

	for (i = 0; i < parts->len; i++)
	{
		if (g_array_index (parts, Part, i).entity == entity)
			return TRUE;
	}
	return FALSE;
}

static LrgEntity3D *
find_nearest (LrgCutsceneDirector *self,
              const gchar         *tag,
              GArray              *parts)
{
	g_autoptr(GPtrArray)  found = lrg_world3d_find_by_tag (self->world, tag);
	LrgEntity3D          *best = NULL;
	LrgEntity3D          *player = lrg_cutscene_director_get_role (self, "player");
	gfloat                from[3] = { 0.0f, 0.0f, 0.0f }, p[3], least = 0.0f;
	guint                 i;

	if (self->anchored)
		memcpy (from, self->anchor_position, sizeof from);
	else if (player != NULL)
		lrg_entity3d_get_world_position (player, from);
	for (i = 0; i < found->len; i++)
	{
		LrgEntity3D *e = g_ptr_array_index (found, i);
		gfloat       d;

		if (has_part (parts, e))
			continue;
		lrg_entity3d_get_world_position (e, p);
		d = (p[0] - from[0]) * (p[0] - from[0]) + (p[1] - from[1]) * (p[1] - from[1]) +
		    (p[2] - from[2]) * (p[2] - from[2]);
		if (best == NULL || d < least)
		{
			best = e;
			least = d;
		}
	}
	return best;
}

static LrgEntity3D *
find_tagged (LrgCutsceneDirector *self,
             const gchar         *tag)
{
	g_autoptr(GPtrArray) found = lrg_world3d_find_by_tag (self->world, tag);

	return (found->len > 0) ? g_ptr_array_index (found, 0) : NULL;
}

/* Role, GUID, name, tag. */
static LrgEntity3D *
find_word (LrgCutsceneDirector *self,
           const gchar         *word)
{
	LrgEntity3D *e;

	if (word == NULL || *word == '\0')
		return NULL;
	e = lrg_cutscene_director_get_role (self, word);
	if (e == NULL)
		e = lrg_world3d_find_by_guid (self->world, word);
	if (e == NULL)
		e = lrg_world3d_find_by_name (self->world, word);
	if (e == NULL)
		e = find_tagged (self, word);
	return e;
}

static LrgEntity3D *
find_query (LrgCutsceneDirector *self,
            const gchar         *query,
            GArray              *parts)
{
	if (g_str_has_prefix (query, "role:"))
		return lrg_cutscene_director_get_role (self, query + 5);
	if (g_str_has_prefix (query, "guid:"))
		return lrg_world3d_find_by_guid (self->world, query + 5);
	if (g_str_has_prefix (query, "name:"))
		return lrg_world3d_find_by_name (self->world, query + 5);
	if (g_str_has_prefix (query, "tag:"))
		return find_tagged (self, query + 4);
	if (g_str_has_prefix (query, "nearest:"))
		return find_nearest (self, query + 8, parts);
	return find_word (self, query);
}

static void
add_part (GArray      *parts,
          LrgCutscene *cutscene,
          GPtrArray   *sequences,
          const gchar *binding,
          guint        use)
{
	Part  part;
	guint i;

	if (binding == NULL || *binding == '\0')
		return;
	for (i = 0; i < parts->len; i++)
	{
		Part *p = &g_array_index (parts, Part, i);

		if (strcmp (p->binding, binding) == 0)
		{
			p->use |= use;
			return;
		}
	}
	memset (&part, 0, sizeof part);
	part.binding = binding;
	/* Sub-sequences name their own parts */
	for (i = 0; i < sequences->len && part.display == NULL; i++)
		part.display = lrg_sequence_get_binding_name (g_ptr_array_index (sequences, i), binding);
	part.role = _lrg_cutscene_get_role (cutscene, binding, part.display);
	part.use = use;
	g_array_append_val (parts, part);
}

/* A camera nobody placed in the level: the sequence brings its own. */
static LrgEntity3D *
make_camera (const gchar *binding,
             GPtrArray   *tracks)
{
	LrgEntity3D                   *e = lrg_entity3d_new_with_name ("cutscene camera");
	g_autoptr(LrgCameraComponent)  camera = lrg_camera_component_new ();
	guint                          i;

	g_type_ensure (LRG_TYPE_PHYSICAL_CAMERA);
	lrg_camera_component_set_active (camera, FALSE);   /* never the game's own choice */
	lrg_entity3d_add_component (e, LRG_COMPONENT (camera));
	for (i = 0; i < tracks->len; i++)
	{
		LrgSequenceTrack        *t = g_ptr_array_index (tracks, i);
		const gchar             *name = lrg_sequence_track_get_component_type (t);
		GType                    type;
		g_autoptr(LrgComponent)  c = NULL;

		if (lrg_sequence_track_get_kind (t) != LRG_SEQUENCE_TRACK_PROPERTY || name == NULL ||
		    g_strcmp0 (lrg_sequence_track_get_binding (t), binding) != 0)
			continue;
		type = g_type_from_name (name);
		if (type == G_TYPE_INVALID || !g_type_is_a (type, LRG_TYPE_COMPONENT) || G_TYPE_IS_ABSTRACT (type) ||
		    lrg_entity3d_has_component (e, type))
			continue;
		c = g_object_new (type, NULL);
		lrg_entity3d_add_component (e, c);
	}
	return e;
}

static void
list_parts (GArray      *parts,
            LrgCutscene *cutscene,
            GPtrArray   *sequences,
            GPtrArray   *tracks)
{
	guint i, j;

	for (i = 0; i < tracks->len; i++)
	{
		LrgSequenceTrack *t = g_ptr_array_index (tracks, i);
		const gchar      *binding = lrg_sequence_track_get_binding (t);

		switch (lrg_sequence_track_get_kind (t))
		{
		case LRG_SEQUENCE_TRACK_TRANSFORM:
			add_part (parts, cutscene, sequences, binding,
			          lrg_sequence_track_get_bone (t) != NULL ? ACTOR_POSED : ACTOR_MOVED);
			break;
		case LRG_SEQUENCE_TRACK_ANIMATION:
			add_part (parts, cutscene, sequences, binding, ACTOR_POSED);
			break;
		case LRG_SEQUENCE_TRACK_PROPERTY:
			add_part (parts, cutscene, sequences, binding, ACTOR_ANIMATED);
			break;
		case LRG_SEQUENCE_TRACK_CAMERA_CUT:
			for (j = 0; j < lrg_sequence_track_get_n_sections (t); j++)
				add_part (parts, cutscene, sequences, lrg_sequence_track_get_section (t, j)->name, ACTOR_CAMERA);
			break;
		case LRG_SEQUENCE_TRACK_AUDIO:
			add_part (parts, cutscene, sequences, binding, 0);
			break;
		case LRG_SEQUENCE_TRACK_EVENT:
		case LRG_SEQUENCE_TRACK_SUBSEQUENCE:
		default:
			break;
		}
	}
}

/* Who plays a part nobody was named for.  Returns: (transfer full) */
static LrgEntity3D *
find_default (LrgCutsceneDirector *self,
              LrgCutscene         *cutscene,
              const Part          *part)
{
	LrgEntity3D *found, *answer = NULL;

	found = lrg_cutscene_director_get_role (self, part->binding);
	if (found == NULL && part->display != NULL)
		found = lrg_cutscene_director_get_role (self, part->display);
	if (found != NULL)
		return g_object_ref (found);
	g_signal_emit (self, signals[SIGNAL_RESOLVE_BINDING], 0, cutscene, part->binding, part->display, &answer);
	if (answer != NULL)
		return answer;
	found = find_word (self, part->binding);
	if (found == NULL)
		found = find_word (self, part->display);
	return (found != NULL) ? g_object_ref (found) : NULL;
}

/*
 * Who plays what: every binding the tracks use, with the entity it means
 * now.  Returns NULL when a required part has nobody.
 */
static GArray *
find_cast (LrgCutsceneDirector *self,
           LrgCutscene         *cutscene,
           GPtrArray           *sequences,
           GPtrArray           *tracks,
           GVariant            *given)
{
	GArray *parts = g_array_new (FALSE, TRUE, sizeof (Part));
	guint   i;

	g_array_set_clear_func (parts, part_clear);
	list_parts (parts, cutscene, sequences, tracks);
	for (i = 0; i < parts->len; i++)
	{
		Part        *part = &g_array_index (parts, Part, i);
		LrgEntity3D *found = NULL;
		const gchar *guid = NULL;

		if (g_strcmp0 (part->role->query, "none") == 0)
			continue;
		if (given != NULL && g_variant_lookup (given, part->binding, "&s", &guid))
			found = lrg_world3d_find_by_guid (self->world, guid);
		else if (part->role->query != NULL)
			found = find_query (self, part->role->query, parts);
		else
			part->entity = find_default (self, cutscene, part);
		if (found != NULL)
			part->entity = g_object_ref (found);
		if (part->entity == NULL && (part->use & ACTOR_CAMERA) != 0)
		{
			part->entity = make_camera (part->binding, tracks);
			part->spawned = TRUE;
		}
		if (part->entity == NULL && part->role->required)
		{
			const gchar *name = lrg_cutscene_get_name (cutscene);

			g_message ("LrgCutsceneDirector: '%s' does not play: nobody for '%s'", name != NULL ? name : "cutscene",
			           part->display != NULL ? part->display : part->binding);
			g_array_unref (parts);
			return NULL;
		}
	}
	return parts;
}

/* ==========================================================================
 * Taking and giving back actors
 * ========================================================================== */

/* Tells rigs who is meant when they follow a part of the sequence. */
static void
point_rigs (LrgCutsceneActor *camera,
            GArray           *parts)
{
	g_autoptr(GPtrArray) rigs = lrg_entity3d_get_components_of_type (camera->entity, LRG_TYPE_CAMERA_RIG);
	guint                i, j, k;

	for (i = 0; i < rigs->len; i++)
	{
		GObject                *rig = g_ptr_array_index (rigs, i);
		guint                   n = 0;
		g_autofree GParamSpec **specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (rig), &n);

		for (j = 0; j < n; j++)
		{
			g_autofree gchar *name = NULL;

			if (G_PARAM_SPEC_VALUE_TYPE (specs[j]) != G_TYPE_STRING || (specs[j]->flags & G_PARAM_READABLE) == 0)
				continue;
			g_object_get (rig, specs[j]->name, &name, NULL);
			if (name == NULL || *name == '\0')
				continue;
			for (k = 0; k < parts->len; k++)
			{
				const Part *p = &g_array_index (parts, Part, k);

				if (p->entity == NULL || (strcmp (p->binding, name) != 0 && g_strcmp0 (p->display, name) != 0))
					continue;
				_lrg_loans_string (camera->loans, rig, specs[j]->name, lrg_entity3d_ensure_guid (p->entity));
				break;
			}
		}
	}
}

static void
take_camera (LrgCutsceneDirector *self,
             LrgCutsceneActor    *actor,
             GArray              *parts)
{
	LrgCameraComponent *camera =
		(LrgCameraComponent *) lrg_entity3d_get_component (actor->entity, LRG_TYPE_CAMERA_COMPONENT);
	LrgPhysicalCamera  *lens = lrg_physical_camera_from_entity (actor->entity);
	const gfloat        aspect = MIN ((gfloat) self->width / (gfloat) self->height, 16.0f);

	/* Rigs compose for the shape of the picture */
	if (camera != NULL)
	{
		_lrg_loans_float (actor->loans, camera, "aspect", aspect);
		/* While it is moved about it must not be taken for the gameplay
		 * camera, unless the level has no better one */
		if (LRG_CAMERA (lrg_camera_component_get_camera (camera)) != _lrg_world3d_get_priority_camera (self->world))
			_lrg_loans_boolean (actor->loans, camera, "active", FALSE);
	}
	if (lens != NULL)
		_lrg_loans_float (actor->loans, lens, "aspect", aspect);
	_lrg_camera_rig_set_anchor (actor->entity, self->anchored ? self->anchor_position : NULL,
	                            self->anchored ? self->anchor_rotation : NULL);
	point_rigs (actor, parts);
}

/* The properties the sequence animates, so they can be put back. */
static void
watch_properties (LrgCutsceneActor *actor,
                  GPtrArray        *tracks,
                  const gchar      *binding)
{
	guint i;

	for (i = 0; i < tracks->len; i++)
	{
		LrgSequenceTrack *t = g_ptr_array_index (tracks, i);
		const gchar      *name = lrg_sequence_track_get_component_type (t);
		const gchar      *property = lrg_sequence_track_get_property_name (t);
		gpointer          target = actor->entity;

		if (lrg_sequence_track_get_kind (t) != LRG_SEQUENCE_TRACK_PROPERTY || property == NULL ||
		    g_strcmp0 (lrg_sequence_track_get_binding (t), binding) != 0)
			continue;
		if (name != NULL)
		{
			GType type = g_type_from_name (name);

			target = NULL;
			if (type != G_TYPE_INVALID && g_type_is_a (type, LRG_TYPE_COMPONENT))
				target = lrg_entity3d_get_component (actor->entity, type);
		}
		if (target != NULL)
			_lrg_loans_watch (actor->loans, target, property);
	}
}

/* Makes the clip @name known to the player, from the actor's own ones.  One
 * the game registered itself goes first. */
static void
find_clip (LrgCutsceneDirector *self,
           LrgCutsceneActor    *actor,
           const gchar         *binding,
           const gchar         *name)
{
	LrgAnimGraph     *graph;
	LrgModelAnimator *models;
	gint              index;

	if (name == NULL || lrg_sequence_player_get_clip (self->player, name) != NULL)
		return;
	graph = (actor->animator != NULL) ? lrg_animator_component3d_get_graph (actor->animator) : NULL;
	if (graph != NULL && lrg_anim_graph_get_clip (graph, name) != NULL)
	{
		_lrg_sequence_player_set_own_clip (self->player, binding, name, lrg_anim_graph_get_clip (graph, name));
		return;
	}
	if (actor->model == NULL)
		return;
	/* The model plays it itself; the player only has to know its length */
	models = lrg_skinned_model_component_get_animator (actor->model);
	index = lrg_model_animator_find_clip (models, name);
	if (index >= 0)
	{
		g_autoptr(LrgAnimationClip) clip = lrg_animation_clip_new (name);

		lrg_animation_clip_set_duration (clip, (gfloat) lrg_model_animator_get_clip_duration (models, index));
		_lrg_sequence_player_set_own_clip (self->player, binding, name, clip);
	}
}

static void
bind_animation (LrgCutsceneDirector *self,
                LrgCutsceneActor    *actor,
                GPtrArray           *tracks,
                const gchar         *binding)
{
	guint i, j;

	if (actor->animator != NULL)
		lrg_sequence_player_bind_skeleton (self->player, binding,
		                                   lrg_animator_component3d_get_skeleton (actor->animator));
	for (i = 0; i < tracks->len; i++)
	{
		LrgSequenceTrack *t = g_ptr_array_index (tracks, i);

		if (lrg_sequence_track_get_kind (t) != LRG_SEQUENCE_TRACK_ANIMATION ||
		    g_strcmp0 (lrg_sequence_track_get_binding (t), binding) != 0)
			continue;
		for (j = 0; j < lrg_sequence_track_get_n_sections (t); j++)
			find_clip (self, actor, binding, lrg_sequence_track_get_section (t, j)->name);
	}
}

/* To be told by emit_notices(). */
static void
note_actor (LrgCutsceneDirector *self,
            LrgEntity3D         *entity,
            gboolean             taken)
{
	Notice *n = g_new0 (Notice, 1);

	n->entity = g_object_ref (entity);
	n->taken = taken;
	g_ptr_array_add (self->notices, n);
}

static void
emit_notices (LrgCutsceneDirector *self)
{
	g_object_ref (self);
	while (self->notices->len > 0)
	{
		Notice *n = g_ptr_array_steal_index (self->notices, 0);

		g_signal_emit (self, signals[n->taken ? SIGNAL_ACTOR_TAKEN : SIGNAL_ACTOR_RELEASED], 0, n->entity);
		notice_free (n);
	}
	g_object_unref (self);
}

static void
release_actor (LrgCutsceneDirector *self,
               LrgCutsceneActor    *actor,
               gboolean             in_world,
               const gfloat        *velocity)
{
	LrgCutsceneAfterPose *after;

	if (!actor->taken)
		return;
	actor->overwritten = self->overtaken;
	after = _lrg_cutscene_actor_release (actor, in_world, velocity,
	                                     self->s != NULL && !self->overtaken ? self->s->pose_blend_out : 0.0f);
	if (after != NULL)
		g_ptr_array_add (self->after, after);
	note_actor (self, actor->entity, FALSE);
	if (actor->spawned && in_world && self->world != NULL)
		lrg_world3d_remove_entity (self->world, actor->entity);
}

/* Makes the player forget the bindings of the last cutscene. */
static void
unbind_all (LrgCutsceneDirector *self)
{
	guint i;

	for (i = 0; i < self->bound->len; i++)
	{
		const gchar *b = g_ptr_array_index (self->bound, i);

		lrg_sequence_player_set_binding_override (self->player, b, NULL);
		lrg_sequence_player_set_binding_enabled (self->player, b, TRUE);
		lrg_sequence_player_bind_skeleton (self->player, b, NULL);
	}
	_lrg_sequence_player_clear_own_clips (self->player);
	g_ptr_array_set_size (self->bound, 0);
	g_ptr_array_set_size (self->let_go, 0);
}

/* The sequence does not move @entity any more.  @names: (nullable): takes
 * the bindings that were switched off */
static void
disable_bindings (LrgCutsceneDirector *self,
                  LrgEntity3D         *entity,
                  GPtrArray           *names)
{
	guint i;

	for (i = 0; i < self->bound->len; i++)
	{
		const gchar *b = g_ptr_array_index (self->bound, i);

		if (lrg_sequence_player_resolve_binding (self->player, b) != entity)
			continue;
		lrg_sequence_player_set_binding_enabled (self->player, b, FALSE);
		if (names != NULL)
			g_ptr_array_add (names, g_strdup (b));
	}
}

/* ==========================================================================
 * Events
 * ========================================================================== */

/*
 * Whether the event @name at @time was heard before the clock was put back,
 * or before the game was saved.  A question is asked again: it is open again.
 */
static gboolean
was_heard (LrgCutsceneDirector *self,
           const gchar         *name,
           gfloat               time)
{
	gdouble ahead = (gdouble) time - self->step_from;

	if (self->mute_left == -1.0)
		return FALSE;
	if (!self->mute_asks && strcmp (name, LRG_CUTSCENE_EVENT_PREFIX "choice") == 0)
		return FALSE;
	if (ahead < -ROUNDING ((gdouble) time) && !plays_once (self))
		ahead += (gdouble) length_of (self);   /* in the next round */
	return ahead <= self->mute_left + ROUNDING ((gdouble) time);
}

/* The clock went on by @seconds. */
static void
spend_mute (LrgCutsceneDirector *self,
            gdouble              seconds)
{
	if (self->mute_left == -1.0)
		return;
	self->mute_left -= seconds;
	if (self->mute_left < -ROUNDING (self->clock))
		self->mute_left = -1.0;
}

static void
on_player_event (LrgSequencePlayer *player,
                 LrgSequenceTrack  *track,
                 const gchar       *name,
                 const gchar       *payload,
                 gfloat             time,
                 gboolean           reverse,
                 gpointer           user_data)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (user_data);
	Event               *e;

	(void) player;
	(void) track;
	if (reverse || name == NULL || was_heard (self, name, time))
		return;
	e = g_new0 (Event, 1);
	e->name = g_strdup (name);
	e->payload = g_strdup (payload);
	e->time = time;
	e->serial = self->serial;
	e->jumped = self->jumping;
	g_ptr_array_add (self->events, e);
}

static void
on_player_audio (LrgSequencePlayer *player,
                 LrgSequenceTrack  *track,
                 LrgEntity3D       *entity,
                 const gchar       *sound,
                 gfloat             volume,
                 gpointer           user_data)
{
	LrgCutsceneDirector  *self = LRG_CUTSCENE_DIRECTOR (user_data);
	g_autoptr(GPtrArray)  cues = NULL;
	LrgComponent         *source;
	Voice                *v;
	guint                 i;

	(void) player;
	(void) track;
	(void) volume;
	if (entity == NULL)
		return;
	source = lrg_entity3d_get_component (entity, LRG_TYPE_AUDIO_SOURCE_COMPONENT);
	v = g_new0 (Voice, 1);
	v->entity = g_object_ref (entity);
	v->source = (source != NULL) ? g_object_ref (LRG_AUDIO_SOURCE_COMPONENT (source)) : NULL;
	v->sound = g_strdup (sound);
	v->start = self->clock;
	/* The section it is, for its start and length in our time */
	cues = _lrg_sequence_player_list_cues (self->player, LRG_SEQUENCE_TRACK_AUDIO);
	for (i = 0; i < cues->len; i++)
	{
		const LrgSequenceSection *s = g_ptr_array_index (cues, i);

		if (g_strcmp0 (s->name, sound) == 0 && (gdouble) s->start <= self->clock + 1e-3)
		{
			v->duration = s->duration;
			v->start = (gdouble) s->start;
		}
	}
	g_ptr_array_add (self->voices, v);
}

static gboolean
on_player_animation (LrgSequencePlayer *player,
                     LrgEntity3D       *entity,
                     const gchar       *binding,
                     const gchar       *clip,
                     gfloat             clip_time,
                     gfloat             weight,
                     gpointer           user_data)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (user_data);
	LrgCutsceneActor    *actor = (entity != NULL) ? find_actor (self, entity) : NULL;

	(void) player;
	(void) binding;
	(void) weight;
	return actor != NULL && clip != NULL && self->s != NULL &&
	       _lrg_cutscene_actor_show_clip (actor, clip, clip_time, (gfloat) (self->clock - actor->since),
	                                      self->s->pose_blend_in);
}

static void
clear_subtitle (LrgCutsceneDirector *self)
{
	g_clear_pointer (&self->subtitle, g_free);
	g_clear_pointer (&self->speaker, g_free);
}

/* Somebody with a face, by the name of the entity. */
static LrgPersonComponent *
find_person (LrgCutsceneDirector *self,
             const gchar         *name)
{
	LrgEntity3D *entity = self->world != NULL && *name != '\0' ? lrg_world3d_find_by_name (self->world, name) : NULL;

	return entity != NULL ? (LrgPersonComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT) : NULL;
}

/* "[seconds|[speaker|]]text" */
static void
set_subtitle (LrgCutsceneDirector *self,
              const gchar         *payload)
{
	g_auto(GStrv)  parts = g_strsplit (payload != NULL ? payload : "", "|", 3);
	const guint    n = g_strv_length (parts);
	const gchar   *text;
	gchar         *end = NULL;
	gdouble        seconds = 0.0;

	clear_subtitle (self);
	if (n == 0 || self->jumping)
		return;
	if (n >= 2)
	{
		seconds = g_ascii_strtod (parts[0], &end);
		if (end == parts[0] || !isfinite (seconds))
			seconds = 0.0;
	}
	text = translate (g_strstrip (parts[n - 1]));
	if (text == NULL || *text == '\0')
		return;
	self->subtitle = g_strdup (text);
	if (n >= 3 && *g_strstrip (parts[1]) != '\0')
		self->speaker = g_strdup (translate (parts[1]));
	/* Without a length, as long as it takes to read */
	self->subtitle_left = (seconds > 0.0) ? (gfloat) seconds
	                                      : MAX (1.5f, (gfloat) g_utf8_strlen (text, -1) / 15.0f);
	if (n >= 3)
	{
		LrgPersonComponent *person = find_person (self, parts[1]);

		/* the last quarter is for reading on */
		if (person != NULL)
			lrg_person_component_speak (person, text, MIN (self->subtitle_left * 0.8f, 0.4f + (gfloat) g_utf8_strlen (text, -1) / 14.0f));
	}
}

static void
fade_to (LrgCutsceneDirector *self,
         gfloat               target,
         gfloat               seconds)
{
	self->fade_target = CLAMP (target, 0.0f, 1.0f);
	self->fade_speed = (seconds > 0.0f) ? 1.0f / seconds : 0.0f;
	if (self->fade_speed == 0.0f)
		self->fade = self->fade_target;
}

/* To black, whatever colour the last fade had. */
static void
fade_to_black (LrgCutsceneDirector *self,
               gfloat               seconds)
{
	memset (self->fade_rgb, 0, sizeof self->fade_rgb);
	fade_to (self, 1.0f, seconds);
}

static void
bars_to (LrgCutsceneDirector *self,
         gfloat               aspect)
{
	if (aspect > 0.0f)
		self->bars_aspect = aspect;
	self->bars_target = (aspect > 0.0f) ? 1.0f : 0.0f;
	self->bars_speed = (self->s != NULL && self->s->letterbox_time > 0.0f) ? 1.0f / self->s->letterbox_time : 0.0f;
	if (self->bars_speed == 0.0f || self->jumping)
		self->bars = self->bars_target;
}

/* The words of a payload, with "" for missing ones up to @least. */
static gchar **
words_of (const gchar *payload,
          guint        least)
{
	g_auto(GStrv)  raw = g_strsplit_set (payload != NULL ? payload : "", " ,\t", -1);
	GPtrArray     *out = g_ptr_array_new ();
	guint          i;

	for (i = 0; raw[i] != NULL; i++)
	{
		if (*raw[i] != '\0')
			g_ptr_array_add (out, g_strdup (raw[i]));
	}
	while (out->len < least)
		g_ptr_array_add (out, g_strdup (""));
	g_ptr_array_add (out, NULL);
	return (gchar **) g_ptr_array_free (out, FALSE);
}

static void
open_choice (LrgCutsceneDirector *self,
             const gchar         *id)
{
	LrgCutsceneChoice *c = _lrg_cutscene_get_choice (self->cutscene, id);

	if (c == NULL || c->options->len == 0)
	{
		g_warning ("LrgCutsceneDirector: no choice '%s' with options", id);
		return;
	}
	if (self->jumping && !c->hold)
		return;   /* a reaction nobody can be asked for any more */
	self->jumping = FALSE;   /* what a handler starts is no part of it */
	if (c->hold && (self->skipping || self->want_skip))
	{
		/* The skip got as far as it may: open again for the question */
		self->skipping = FALSE;
		self->want_skip = FALSE;
		fade_to (self, 0.0f, self->s->skip_fade);
	}
	self->choice = c;
	self->choice_timed = c->seconds > 0.0f;
	self->choice_left = self->choice_timed ? c->seconds : -1.0f;
	g_signal_emit (self, signals[SIGNAL_CHOICE_OPENED], 0, c->id);
}

/* The open question is not asked any more. */
static void
withdraw_choice (LrgCutsceneDirector *self)
{
	LrgCutsceneChoice      *c = self->choice;
	g_autoptr(LrgCutscene)  keep = NULL;

	if (c == NULL)
		return;
	keep = g_object_ref (self->cutscene);   /* owns the choice */
	self->choice = NULL;
	g_signal_emit (self, signals[SIGNAL_CHOICE_MADE], 0, c->id, -1);
}

/* "out|in [seconds] [#rrggbb]" */
static void
obey_fade (LrgCutsceneDirector  *self,
           gchar               **w)
{
	const gboolean  in = strcmp (w[0], "in") == 0;
	const gchar    *color = (*w[1] == '#') ? w[1] : w[2];
	gfloat          seconds = (*w[1] == '#' || *w[1] == '\0') ? 0.5f : (gfloat) g_ascii_strtod (w[1], NULL);

	if (self->skipping)
		return;   /* it closes for the skip, which opens it again */
	if (!in)
	{
		guint rgb = (strlen (color) == 7 && *color == '#') ? (guint) g_ascii_strtoull (color + 1, NULL, 16) : 0;

		self->fade_rgb[0] = (gfloat) ((rgb >> 16) & 0xff) / 255.0f;
		self->fade_rgb[1] = (gfloat) ((rgb >> 8) & 0xff) / 255.0f;
		self->fade_rgb[2] = (gfloat) (rgb & 0xff) / 255.0f;
	}
	fade_to (self, in ? 0.0f : 1.0f, self->jumping ? 0.0f : seconds);
}

/* An order to us.  @name is without the prefix. */
static void
obey (LrgCutsceneDirector *self,
      const gchar         *name,
      const gchar         *payload)
{
	g_auto(GStrv) w = words_of (payload, 3);

	if (strcmp (name, "subtitle") == 0)
		set_subtitle (self, payload);
	else if (strcmp (name, "perform") == 0)
	{
		/* "name|action" */
		g_auto(GStrv)       who = g_strsplit (payload != NULL ? payload : "", "|", 2);
		LrgPersonComponent *person = g_strv_length (who) == 2 ? find_person (self, g_strstrip (who[0])) : NULL;

		if (person == NULL || !lrg_person_component_perform (person, g_strstrip (who[1])))
			g_warning ("LrgCutsceneDirector: nobody can perform '%s'", payload != NULL ? payload : "");
	}
	else if (strcmp (name, "fade") == 0)
		obey_fade (self, w);
	else if (strcmp (name, "letterbox") == 0)
		bars_to (self, (gfloat) g_ascii_strtod (w[0], NULL));
	else if (strcmp (name, "hud") == 0)
	{
		self->hud_wanted = strcmp (w[0], "show") == 0;
		update_hud (self);
	}
	else if (strcmp (name, "time-scale") == 0)
		set_time_scale (self, (gfloat) g_ascii_strtod (w[0], NULL));
	else if (strcmp (name, "control") == 0)
	{
		const gboolean both = strcmp (w[0], "both") == 0;
		guint          control = 0;

		if (both || strcmp (w[0], "camera") == 0)
			control |= LRG_CUTSCENE_CONTROL_CAMERA;
		if (both || strcmp (w[0], "move") == 0)
			control |= LRG_CUTSCENE_CONTROL_MOVE;
		if (self->jumping)
			control = 0;   /* nobody plays what is skipped */
		lrg_cutscene_director_set_control (self, (LrgCutsceneControl) control, 0.5f);
		if (control != 0 && *w[1] != '\0')
			self->control_left = MAX ((gfloat) g_ascii_strtod (w[1], NULL), 0.0f);
	}
	else if (strcmp (name, "choice") == 0)
		open_choice (self, w[0]);
	else
		g_warning ("LrgCutsceneDirector: unknown event '" LRG_CUTSCENE_EVENT_PREFIX "%s'", name);
}

/* Emits what the player passed.  Every event goes out, whatever handlers do
 * to the cutscene; orders only count for the one they came from. */
static void
dispatch (LrgCutsceneDirector *self)
{
	if (self->dispatching || self->setting)
		return;
	self->dispatching = TRUE;
	while (self->events->len > 0)
	{
		Event *e = g_ptr_array_steal_index (self->events, 0);

		if (g_str_has_prefix (e->name, LRG_CUTSCENE_EVENT_PREFIX))
		{
			if (is_playing (self) && self->serial == e->serial)
			{
				self->jumping = e->jumped;
				obey (self, e->name + strlen (LRG_CUTSCENE_EVENT_PREFIX), e->payload);
				self->jumping = FALSE;
			}
		}
		else
			g_signal_emit (self, signals[SIGNAL_EVENT], g_quark_from_string (e->name), e->name, e->payload,
			               e->time);
		event_free (e);
	}
	self->dispatching = FALSE;
}

/* ==========================================================================
 * Starting
 * ========================================================================== */

/* After every evaluation: the ways to marks and poses. */
static void
blend_actors (LrgCutsceneDirector *self)
{
	const gboolean mine = step_begin (self);
	guint          i;

	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		_lrg_cutscene_actor_blend (a, (gfloat) (self->clock - a->since), self->s->mark_time,
		                           self->s->pose_blend_in);
	}
	step_end (self, mine);
}

/* Evaluates the sequence where it is. */
static void
stay (LrgCutsceneDirector *self)
{
	const gboolean mine = step_begin (self);

	lrg_sequence_player_evaluate (self->player);
	blend_actors (self);
	step_end (self, mine);
}

/* Moves the clock on to @time, passing what is on the way.  @sounds: they
 * start, too */
static void
move_on_to (LrgCutsceneDirector *self,
            gdouble              time,
            gboolean             sounds)
{
	const gboolean mine = step_begin (self);

	self->step_from = self->clock;
	self->clock = time;
	/* What was heard already is passed without its sounds */
	if (sounds && self->mute_left > 0.0)
		lrg_sequence_player_scrub (self->player, (gfloat) MIN (time, self->step_from + self->mute_left));
	if (sounds)
		lrg_sequence_player_advance_to (self->player, (gfloat) time);
	else
		lrg_sequence_player_scrub (self->player, (gfloat) time);
	spend_mute (self, time - self->step_from);
	blend_actors (self);
	step_end (self, mine);
}

/* Moves it on by @seconds in a sequence that goes round. */
static void
move_round (LrgCutsceneDirector *self,
            gfloat               seconds)
{
	const gboolean mine = step_begin (self);

	self->step_from = self->clock;
	if (!lrg_sequence_player_is_playing (self->player))
		lrg_sequence_player_play (self->player);
	lrg_sequence_player_advance (self->player, seconds);
	spend_mute (self, (gdouble) seconds);
	self->clock = (gdouble) lrg_sequence_player_get_time (self->player);
	blend_actors (self);
	step_end (self, mine);
}

/* Where the keys of @camera put it at @time; FALSE when they do not say. */
static gboolean
keyed_position (LrgCutsceneDirector *self,
                LrgSequencePlayer   *player,
                const gchar         *camera,
                gfloat               time,
                gfloat              *out)
{
	guint k;

	if (!_lrg_sequence_player_sample_place (player, camera, time, out))
		return FALSE;
	if (self->anchored)
	{
		gfloat p[3];

		lrg_math3d_quat_rotate_vector (self->anchor_rotation, out, p);
		for (k = 0; k < 3; k++)
			out[k] = p[k] + self->anchor_position[k];
	}
	return TRUE;
}

/* Where each shot is, as far as can be told before it comes. */
static void
find_hints (LrgCutsceneDirector *self,
            LrgSequencePlayer   *player,
            GArray              *out)
{
	g_autoptr(GPtrArray) cuts = lrg_sequence_player_get_camera_cuts (player);
	guint                i;

	for (i = 0; i < cuts->len; i++)
	{
		const LrgSequenceSection *cut = g_ptr_array_index (cuts, i);
		LrgEntity3D              *e = lrg_sequence_player_resolve_binding (player, cut->name);
		LrgEntity3D              *parent = (e != NULL) ? lrg_entity3d_get_parent (e) : NULL;
		Hint                      hint;

		memset (&hint, 0, sizeof hint);
		hint.time = cut->start;
		hint.camera = g_strdup (cut->name);
		/* One that rides on something: where that is now */
		if ((parent != NULL && self->world != NULL && parent != lrg_world3d_get_root (self->world)) ||
		    !keyed_position (self, player, cut->name, cut->start, hint.position))
		{
			if (e != NULL)
				lrg_entity3d_get_world_position (e, hint.position);
		}
		g_array_append_val (out, hint);
	}
}

static void
emit_hint (LrgCutsceneDirector *self,
           const Hint          *h,
           gdouble              seconds)
{
	g_signal_emit (self, signals[SIGNAL_PRELOAD_HINT], 0, h->camera, seconds, (gdouble) h->position[0],
	               (gdouble) h->position[1], (gdouble) h->position[2]);
}

static void
emit_hints (LrgCutsceneDirector *self)
{
	const guint id = self->id;

	while (is_playing (self) && self->id == id && self->next_hint < self->hints->len)
	{
		Hint    h = g_array_index (self->hints, Hint, self->next_hint);
		gdouble left = (gdouble) h.time - self->clock;

		if (left > (gdouble) self->s->preload_lead)
			break;
		self->next_hint++;
		h.camera = g_strdup (h.camera);   /* a handler may end all this */
		emit_hint (self, &h, MAX (left, 0.0));
		g_free (h.camera);
	}
}

/* Times at which the clock stops for an answer. */
static void
find_holds (LrgCutsceneDirector *self)
{
	g_autoptr(GPtrArray) cues = _lrg_sequence_player_list_cues (self->player, LRG_SEQUENCE_TRACK_EVENT);
	guint                i;

	g_array_set_size (self->holds, 0);
	for (i = 0; i < cues->len; i++)
	{
		const LrgSequenceSection *s = g_ptr_array_index (cues, i);
		g_auto(GStrv)             w = NULL;
		LrgCutsceneChoice        *c;

		if (g_strcmp0 (s->name, LRG_CUTSCENE_EVENT_PREFIX "choice") != 0)
			continue;
		w = words_of (s->payload, 1);   /* as obey() reads it */
		c = _lrg_cutscene_get_choice (self->cutscene, w[0]);
		if (c != NULL && c->hold && c->options->len > 0)
			g_array_append_val (self->holds, s->start);
	}
}

/* The first hold after @after and before @before, or @before. */
static gdouble
next_hold (LrgCutsceneDirector *self,
           gdouble              after,
           gdouble              before)
{
	guint i;

	for (i = 0; i < self->holds->len; i++)
	{
		gdouble t = (gdouble) g_array_index (self->holds, gfloat, i);

		if (t > after + 1e-6 && t < before)
			before = t;
	}
	return before;
}

/* Whether the player could see a person standing at @p. */
static gboolean
in_view (LrgCutsceneDirector *self,
         const gfloat        *p)
{
	gfloat view[16], projection[16], m[16];
	guint  i;

	if (!self->have_shot)
		return FALSE;
	lrg_world3d_view_get_view_matrix (&self->shot.view, view);
	lrg_world3d_view_get_projection_matrix (&self->shot.view, projection);
	lrg_math3d_multiply (projection, view, m);
	for (i = 0; i < 3; i++)
	{
		const gfloat h = p[1] + (gfloat) i;   /* feet, middle, head */
		const gfloat w = m[3] * p[0] + m[7] * h + m[11] * p[2] + m[15];
		const gfloat x = m[0] * p[0] + m[4] * h + m[8] * p[2] + m[12];
		const gfloat y = m[1] * p[0] + m[5] * h + m[9] * p[2] + m[13];

		if (w > 0.0f && fabsf (x) <= w * 1.1f && fabsf (y) <= w * 1.1f)
			return TRUE;
	}
	return FALSE;
}

/* The sequence begins to play at @time.  @silent: what is at that very
 * moment has happened already */
static void
begin_sequence (LrgCutsceneDirector *self,
                gdouble              time,
                gboolean             silent)
{
	const gboolean mine = step_begin (self);

	self->state = LRG_CUTSCENE_STATE_PLAYING;
	self->clock = self->step_from = time;
	self->mute_left = silent ? 0.0 : -1.0;
	self->mute_asks = silent;
	lrg_sequence_player_set_time (self->player, (gfloat) time);
	/* Events and sounds of this very moment */
	if (silent)
		lrg_sequence_player_scrub (self->player, (gfloat) time);
	else
		lrg_sequence_player_advance_to (self->player, (gfloat) time);
	self->mute_left = -1.0;
	blend_actors (self);
	settle_rigs (self);
	step_end (self, mine);
}

/* Everybody stays where they got to; the rest is blended from there. */
static void
end_gathering (LrgCutsceneDirector *self)
{
	const gboolean mine = step_begin (self);
	guint          i;

	for (i = 0; i < self->actors->len; i++)
		_lrg_cutscene_actor_stop_walking (g_ptr_array_index (self->actors, i));
	self->blend_time = 0.0f;
	self->blend_duration = self->s->blend_in;
	begin_sequence (self, 0.0, FALSE);
	step_end (self, mine);
}

/* The anchor the cutscene asks for: an entity's place and heading. */
static void
find_anchor (LrgCutsceneDirector *self,
             const Pending       *what)
{
	static const gfloat        up[3] = { 0.0f, 1.0f, 0.0f };
	static const gfloat        ahead[3] = { 0.0f, 0.0f, 1.0f };
	const LrgCutsceneSettings *s = _lrg_cutscene_get_settings (what->cutscene);
	g_autoptr(GArray)          nobody = NULL;
	LrgEntity3D               *e;
	gfloat                     q[4], d[3];

	if (what->keep_anchor)
		return;
	self->anchored = what->anchored;
	if (what->anchored)
	{
		memcpy (self->anchor_position, what->position, sizeof self->anchor_position);
		memcpy (self->anchor_rotation, what->rotation, sizeof self->anchor_rotation);
		return;
	}
	if (s->anchor == NULL)
		return;
	nobody = g_array_new (FALSE, TRUE, sizeof (Part));
	e = find_query (self, s->anchor, nobody);
	if (e == NULL)
	{
		g_message ("LrgCutsceneDirector: no entity '%s' to play at", s->anchor);
		return;
	}
	lrg_entity3d_get_world_position (e, self->anchor_position);
	lrg_entity3d_get_world_rotation (e, q);
	lrg_math3d_quat_rotate_vector (q, ahead, d);
	lrg_math3d_quat_from_axis_angle (up, atan2f (d[0], d[2]), self->anchor_rotation);
	self->anchored = TRUE;
}

/* Fills self->actors from the cast.  Those in @old who are in it again stay
 * as they are, and are taken out of @old. */
static void
hire (LrgCutsceneDirector *self,
      GArray              *parts,
      GPtrArray           *old,
      gboolean             branch)
{
	guint i, j;

	for (i = 0; i < parts->len; i++)
	{
		Part             *p = &g_array_index (parts, Part, i);
		LrgCutsceneActor *a;

		g_ptr_array_add (self->bound, g_strdup (p->binding));
		/* A handler of "resolve-binding" may have removed it again */
		if (p->entity != NULL && !p->spawned && lrg_entity3d_get_world (p->entity) != self->world)
		{
			g_clear_object (&p->entity);
			self->lost |= p->role->required;
		}
		if (p->entity == NULL)
		{
			lrg_sequence_player_set_binding_enabled (self->player, p->binding, FALSE);
			continue;
		}
		if (p->spawned)
		{
			/* What is not keyed is the anchor's, not the world's */
			if (self->anchored)
			{
				lrg_entity3d_set_position (p->entity, self->anchor_position);
				lrg_entity3d_set_rotation (p->entity, self->anchor_rotation);
			}
			lrg_world3d_add_entity (self->world, p->entity);
		}
		lrg_sequence_player_set_binding_override (self->player, p->binding, p->entity);
		if (p->use == 0)
			continue;

		a = find_actor (self, p->entity);
		for (j = 0; a == NULL && j < old->len; j++)
		{
			LrgCutsceneActor *o = g_ptr_array_index (old, j);

			if (o->entity != p->entity || !o->taken)
				continue;
			a = g_ptr_array_steal_index (old, j);
			a->use = 0;
			a->required = FALSE;
			a->since = LONG_AGO;
			g_ptr_array_add (self->actors, a);
		}
		if (a == NULL)
		{
			a = _lrg_cutscene_actor_new (p->entity, p->binding);
			g_ptr_array_add (self->actors, a);
		}
		if (a->use == 0)
		{
			a->spawned = a->spawned || p->spawned;
			a->hold = p->role->hold;
			a->handback = (LrgCutsceneHandback) (p->role->handback >= 0 ? p->role->handback : self->s->handback);
			a->mark = (LrgCutsceneMark) (p->role->mark >= 0 ? p->role->mark : self->s->mark);
			if (branch)
				a->mark = LRG_CUTSCENE_MARK_WARP;
		}
		a->required = a->required || p->role->required;
		a->use |= p->use;
	}
	self->n_cast = self->actors->len;
}

/* Takes all actors from the game and tells the player about them. */
static void
take_actors (LrgCutsceneDirector *self,
             GArray              *parts,
             GPtrArray           *tracks)
{
	guint i;

	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);
		const gboolean    is_new = !a->taken;

		_lrg_cutscene_actor_take (a, self->controllers);
		if (is_new)
			note_actor (self, a->entity, TRUE);
	}
	for (i = 0; i < parts->len; i++)
	{
		const Part       *p = &g_array_index (parts, Part, i);
		LrgCutsceneActor *a = (p->entity != NULL && p->use != 0) ? find_actor (self, p->entity) : NULL;

		if (a == NULL)
			continue;
		watch_properties (a, tracks, p->binding);
		if ((p->use & ACTOR_POSED) != 0)
			bind_animation (self, a, tracks, p->binding);
	}
	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		if ((a->use & ACTOR_CAMERA) != 0)
			take_camera (self, a, parts);
	}
}

/* With everyone at the first pose: who may simply be there, who glides and
 * who walks.  Returns whether anybody walks. */
static gboolean
find_marks (LrgCutsceneDirector *self,
            gboolean             may_walk)
{
	gboolean walk = FALSE;
	guint    i;

	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		if ((a->use & ACTOR_MOVED) == 0 || (a->use & ACTOR_CAMERA) != 0)
			continue;
		lrg_entity3d_get_world_position (a->entity, a->goal);
		if (a->mark == LRG_CUTSCENE_MARK_HIDDEN)
			a->mark = (self->s->blend_in > 0.0f && (in_view (self, a->from_position) || in_view (self, a->goal)))
			          ? LRG_CUTSCENE_MARK_BLEND : LRG_CUTSCENE_MARK_WARP;
		if (a->mark == LRG_CUTSCENE_MARK_WALK && may_walk)
		{
			a->walking = TRUE;
			walk = TRUE;
		}
	}
	return walk;
}

/* Starts @what as @entry says.  In a branch, actors who are in both stay
 * held. */
static gboolean
start (LrgCutsceneDirector *self,
       const Pending       *what,
       const Entry         *entry)
{
	const gboolean          branch = entry->branch;
	const gdouble           time = entry->time;
	LrgSequence            *sequence = (self->world != NULL) ? lrg_cutscene_get_sequence (what->cutscene) : NULL;
	g_autoptr(LrgWorld3D)   world = NULL;
	g_autoptr(GPtrArray)    sequences = NULL;
	g_autoptr(GPtrArray)    tracks = NULL;
	g_autoptr(GArray)       parts = NULL;
	g_autoptr(GPtrArray)    old = NULL;
	gboolean                walk;
	guint                   i, serial;

	if (sequence == NULL || self->leaving || self->loading > 0)
		return FALSE;
	world = g_object_ref (self->world);

	/* --- Can it play? --------------------------------------------------- */
	self->setting = TRUE;
	self->want_stop = FALSE;
	if (!branch || _lrg_cutscene_get_settings (what->cutscene)->anchor != NULL)
		find_anchor (self, what);
	unbind_all (self);
	lrg_sequence_player_stop (self->player);
	lrg_sequence_player_set_sequence (self->player, sequence);
	tracks = _lrg_sequence_player_list_tracks (self->player);
	sequences = _lrg_sequence_player_list_sequences (self->player);
	parts = find_cast (self, what->cutscene, sequences, tracks, entry->cast);
	if (parts == NULL)
	{
		/* A branch ends the old one, too: it must not move anybody now */
		lrg_sequence_player_set_sequence (self->player, NULL);
		if (!branch)
			self->anchored = FALSE;
		self->setting = FALSE;
		return FALSE;
	}

	/* --- The view we come from ------------------------------------------ */
	if (!branch)
	{
		/* From the picture that shows, or, right after another cutscene,
		 * from its last one: the game's was not seen in between */
		self->from_fixed = self->follows || (self->state != LRG_CUTSCENE_STATE_IDLE && self->have_shot);
		if (self->follows)
		{
			self->cut = self->last_cut[0];
			self->cut_next = self->last_cut[1];
			g_free (self->view);
			self->view = g_steal_pointer (&self->last_view);
			self->follows = FALSE;
		}
		else if (self->from_fixed)
			self->from_shot = self->shot;
		else
		{
			self->have_shot = FALSE;
			refresh (self);
		}
		self->id = what->id;
		self->shared = registered_name (self, what->cutscene) != NULL;
		g_set_object (&self->root, what->cutscene);
		g_ptr_array_set_size (self->trail, 0);
	}

	/* --- The performance ------------------------------------------------- */
	g_set_object (&self->cutscene, what->cutscene);
	self->s = _lrg_cutscene_get_settings (self->cutscene);
	self->state = LRG_CUTSCENE_STATE_PLAYING;
	self->serial++;
	self->hears = self->s->camera_hears;
	self->clock = time;
	self->gathered = 0.0f;
	self->held = 0.0f;
	self->mute_left = -1.0;
	self->paused = FALSE;
	self->lost = FALSE;
	self->want_skip = FALSE;
	self->skipping = FALSE;
	self->fading_out = FALSE;
	self->choice = NULL;
	self->control = LRG_CUTSCENE_CONTROL_NONE;
	self->control_weight = 0.0f;
	lrg_sequence_player_set_anchor (self->player, self->anchored ? self->anchor_position : NULL,
	                                self->anchored ? self->anchor_rotation : NULL);
	find_holds (self);

	/* --- The actors ------------------------------------------------------ */
	old = self->actors;
	self->actors = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_cutscene_actor_free);
	hire (self, parts, old, branch);
	for (i = 0; i < old->len; i++)
		release_actor (self, g_ptr_array_index (old, i), TRUE, NULL);
	take_actors (self, parts, tracks);

	/* --- The stage ------------------------------------------------------- */
	g_array_set_size (self->hints, 0);
	self->next_hint = 0;
	find_hints (self, self->player, self->hints);
	freeze_groups (self);
	if (self->scaled || self->s->time_scale != 1.0f)
		set_time_scale (self, self->s->time_scale);
	duck (self);
	self->hud_wanted = FALSE;
	update_input (self);
	update_hud (self);
	bars_to (self, self->s->letterbox);
	g_clear_pointer (&self->bystanders, g_ptr_array_unref);
	clear_subtitle (self);

	/* --- The first poses -------------------------------------------------- */
	lrg_sequence_player_set_time (self->player, (gfloat) time);
	walk = find_marks (self, entry->walk && time <= 0.0);
	if (!branch && self->s->fade_in > 0.0f && time <= 0.0)
	{
		fade_to_black (self, 0.0f);
		fade_to (self, 0.0f, self->s->fade_in);
	}
	self->blend_time = 0.0f;
	if (walk)
	{
		/* Nobody may be seen at a mark they have not walked to */
		for (i = 0; i < self->actors->len; i++)
			_lrg_cutscene_actor_rewind (g_ptr_array_index (self->actors, i));
		self->state = LRG_CUTSCENE_STATE_GATHERING;
		self->blend_duration = 0.0f;
	}
	else
	{
		self->blend_duration = branch ? 0.0f : self->s->blend_in;
		begin_sequence (self, time, entry->silent);
		if (branch)
			flag_cut (self);
	}
	self->world_time = lrg_world3d_get_time (self->world);
	self->pending = 0.0f;
	refresh (self);
	self->setting = FALSE;
	sweep_actors (self);

	/* --- Everybody may know, and do as they like ------------------------- */
	serial = self->serial;
	if (!branch)
		g_signal_emit (self, signals[SIGNAL_STARTED], 0, self->cutscene, self->id);
	emit_notices (self);
	if (self->want_stop && self->serial == serial)
		finish (self, LRG_CUTSCENE_END_STOPPED);
	self->want_stop = FALSE;
	if (self->serial == serial)
		emit_hints (self);
	dispatch (self);
	apply_loaded (self);
	take_over (self);
	return TRUE;
}

/* ==========================================================================
 * Ending
 * ========================================================================== */

/*
 * How fast the sequence moves the actors at its last moment, for bodies
 * that go on from there: a car does not stop because the camera is the
 * player's again.  Three floats per actor, or NULL.
 */
static gfloat *
last_velocities (LrgCutsceneDirector *self)
{
	const gdouble step = MIN (1.0 / 60.0, self->clock);
	gfloat       *out;
	gboolean      any = FALSE;
	guint         i, k;

	for (i = 0; i < self->actors->len; i++)
	{
		const LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		any |= a->taken && a->body != NULL && a->handback == LRG_CUTSCENE_HANDBACK_LEAVE;
	}
	if (!any || self->state != LRG_CUTSCENE_STATE_PLAYING || !(step > 1e-4))
		return NULL;

	out = g_new0 (gfloat, 3 * self->actors->len);
	lrg_sequence_player_set_time (self->player, (gfloat) (self->clock - step));
	for (i = 0; i < self->actors->len; i++)
		lrg_entity3d_get_world_position (((LrgCutsceneActor *) g_ptr_array_index (self->actors, i))->entity,
		                                 &out[3 * i]);
	lrg_sequence_player_set_time (self->player, (gfloat) self->clock);
	for (i = 0; i < self->actors->len; i++)
	{
		gfloat p[3];

		lrg_entity3d_get_world_position (((LrgCutsceneActor *) g_ptr_array_index (self->actors, i))->entity, p);
		for (k = 0; k < 3; k++)
			out[3 * i + k] = (p[k] - out[3 * i + k]) / (gfloat) step;
	}
	blend_actors (self);
	return out;
}

static void
finish (LrgCutsceneDirector *self,
        LrgCutsceneEnd       reason)
{
	g_autoptr(LrgCutscene) cutscene = NULL;
	g_autoptr(GPtrArray)   actors = NULL;
	g_autofree gfloat     *velocity = NULL;
	const guint            id = self->id;
	gfloat                 blend_out;
	guint                  i;

	if (!is_playing (self) || self->setting)
		return;
	self->setting = TRUE;
	if (self->swapped && !self->overtaken)
		swap_all (self, FALSE);   /* a save game is being made: as it was */
	self->swapped = FALSE;

	/* A sound that still rings when the pictures are over may ring on */
	if (reason == LRG_CUTSCENE_END_FINISHED)
		_lrg_sequence_player_forget_sounds (self->player);
	/* Nobody goes on from here into another save game */
	if (self->world != NULL && !self->overtaken && self->loading == 0)
		velocity = last_velocities (self);

	cutscene = g_steal_pointer (&self->cutscene);   /* self->s points into it */
	blend_out = (reason == LRG_CUTSCENE_END_FINISHED || reason == LRG_CUTSCENE_END_STOPPED) ? self->s->blend_out : 0.0f;
	if (self->state == LRG_CUTSCENE_STATE_GATHERING || self->control_weight >= 1.0f || !self->have_shot ||
	    self->overtaken)
		blend_out = 0.0f;   /* the view never left the game, or is back there */
	self->state = LRG_CUTSCENE_STATE_RETURNING;

	/* --- Actors ----------------------------------------------------------- */
	actors = self->actors;
	self->actors = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_cutscene_actor_free);
	for (i = 0; i < actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (actors, i);

		release_actor (self, a, self->world != NULL && lrg_entity3d_get_world (a->entity) == self->world,
		               velocity != NULL ? &velocity[3 * i] : NULL);
	}
	unbind_all (self);
	lrg_sequence_player_set_sequence (self->player, NULL);
	lrg_sequence_player_set_anchor (self->player, NULL, NULL);
	g_clear_object (&self->root);
	g_ptr_array_set_size (self->trail, 0);

	/* --- The game's controls ---------------------------------------------- */
	_lrg_loans_return (self->frozen, FALSE);
	restore_time_scale (self);
	self->control = LRG_CUTSCENE_CONTROL_NONE;
	self->control_left = -1.0f;
	self->control_weight = 0.0f;
	self->hud_wanted = FALSE;
	update_input (self);
	update_hud (self);
	unduck (self, self->s->duck_time);
	g_clear_pointer (&self->bystanders, g_ptr_array_unref);

	/* --- The screen -------------------------------------------------------- */
	self->choice = NULL;
	clear_subtitle (self);
	g_ptr_array_set_size (self->voices, 0);
	bars_to (self, 0.0f);
	if (self->fade > 0.0f || self->fade_target > 0.0f)
		fade_to (self, 0.0f, reason == LRG_CUTSCENE_END_SKIPPED ? self->s->skip_fade : MAX (self->s->fade_out, 0.25f));
	self->skipping = FALSE;
	self->want_skip = FALSE;

	/* --- The view ---------------------------------------------------------- */
	self->from_shot = self->shot;
	self->from_fixed = TRUE;
	self->follows = self->have_shot && reason != LRG_CUTSCENE_END_LOST;
	g_free (self->last_view);
	self->last_view = g_strdup (self->view);
	self->last_cut[0] = self->cut;
	self->last_cut[1] = self->cut_next;
	self->blend_time = 0.0f;
	self->blend_duration = blend_out;
	self->s = NULL;
	self->overtaken = FALSE;
	self->n_cast = 0;
	self->anchored = FALSE;
	if (!(blend_out > 0.0f) || self->world == NULL)
	{
		self->state = LRG_CUTSCENE_STATE_IDLE;
		self->from_fixed = FALSE;
		hide_output (self);
		release_renderer (self);
	}
	if (self->world != NULL)
		refresh (self);
	self->setting = FALSE;

	emit_notices (self);
	dispatch (self);   /* the last ones, when it ended in the middle of them */
	g_signal_emit (self, signals[SIGNAL_FINISHED], 0, cutscene, id, reason);
}

/* The next in the queue, once nothing plays. */
static void
start_next (LrgCutsceneDirector *self)
{
	const Entry entry = { 0.0, NULL, FALSE, TRUE, FALSE };

	while (!is_playing (self) && self->queue->len > 0)
	{
		Pending *next = g_ptr_array_steal_index (self->queue, 0);

		if (!start (self, next, &entry))
			g_signal_emit (self, signals[SIGNAL_FINISHED], 0, next->cutscene, next->id, LRG_CUTSCENE_END_LOST);
		pending_free (next);
	}
}

static void
do_skip (LrgCutsceneDirector *self)
{
	const gdouble  end = (gdouble) length_of (self);
	const guint    serial = self->serial;
	const gboolean gathering = self->state == LRG_CUTSCENE_STATE_GATHERING;
	gboolean       mine;

	self->want_skip = FALSE;
	self->skipping = FALSE;
	if (self->choice != NULL && self->choice->hold)
		return;   /* only the player can go past it */
	/* A quick reaction was asked for while it closed */
	withdraw_choice (self);
	if (!goes_on (self, serial))
		return;

	mine = step_begin (self);
	self->jumping = TRUE;   /* events are marked as they are passed */
	if (gathering)
		end_gathering (self);
	/* It starts no sounds */
	move_on_to (self, MIN (next_hold (self, gathering ? -1.0 : self->clock, end + 1.0), end), FALSE);
	self->jumping = FALSE;
	self->blend_duration = 0.0f;
	step_end (self, mine);
	dispatch (self);
	/* A handler may have ended it, and even started the next one */
	if (!goes_on (self, serial))
		return;
	settle_rigs (self);
	flag_cut (self);
	refresh (self);
	if (!goes_on (self, serial))
		return;
	if (self->choice == NULL)
	{
		finish (self, LRG_CUTSCENE_END_SKIPPED);
		start_next (self);
	}
	else if (self->fade > 0.0f && self->s->skip_fade > 0.0f)
		fade_to (self, 0.0f, self->s->skip_fade);
}

/* ==========================================================================
 * The frame
 * ========================================================================== */

static gfloat
approach (gfloat value,
          gfloat target,
          gfloat step)
{
	return (value < target) ? MIN (value + step, target) : MAX (value - step, target);
}

static void
update_screen (LrgCutsceneDirector *self,
               gfloat               delta)
{
	/* A speed of 0 stands for "at once" */
	self->fade = approach (self->fade, self->fade_target, self->fade_speed > 0.0f ? self->fade_speed * delta : 1.0f);
	self->bars = approach (self->bars, self->bars_target, self->bars_speed > 0.0f ? self->bars_speed * delta : 1.0f);
	if (self->ducks->len > 0 && self->unduck_left >= 0.0f)
	{
		self->unduck_left -= delta;
		if (self->unduck_left < 0.0f)
			g_array_set_size (self->ducks, 0);
	}
	if (self->subtitle != NULL)
	{
		self->subtitle_left -= delta;
		if (self->subtitle_left <= 0.0f)
			clear_subtitle (self);
	}
}

static void
update_voices (LrgCutsceneDirector *self)
{
	g_autoptr(GPtrArray) voices = NULL;
	const guint          id = self->id;
	guint                i;

	if (self->voices->len == 0)
		return;
	/* A handler may end the cutscene, and with it the voices */
	voices = g_steal_pointer (&self->voices);
	self->voices = g_ptr_array_new_with_free_func (voice_free);
	for (i = 0; i < voices->len; i++)
	{
		Voice    *v = g_ptr_array_index (voices, i);
		gdouble   t = self->clock - v->start;
		gboolean  sounds;

		if (!is_playing (self) || self->id != id)
			return;
		if (v->duration > 0.0f)
			sounds = t < (gdouble) v->duration;
		else
			sounds = v->source != NULL && lrg_audio_source_component_is_playing (v->source);
		if (sounds && lrg_entity3d_get_world (v->entity) == self->world)
			g_signal_emit (self, signals[SIGNAL_LIP_SYNC], 0, v->entity, v->sound, MAX (t, 0.0));
		else
			g_clear_object (&v->entity);
	}
	if (!is_playing (self) || self->id != id)
		return;
	while (voices->len > 0)
	{
		Voice *v = g_ptr_array_steal_index (voices, 0);

		if (v->entity != NULL)
			g_ptr_array_add (self->voices, v);
		else
			voice_free (v);
	}
}

/* Everyone walks; the sequence starts when they are there. */
static void
update_gathering (LrgCutsceneDirector *self,
                  gfloat               delta)
{
	const guint    serial = self->serial;
	const gboolean mine = step_begin (self);
	gboolean       ready = TRUE;
	guint          i;

	self->gathered += delta;
	self->held = MAX (self->held - delta, 0.0f);
	for (i = 0; i < self->actors->len; i++)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		if (a->walking && !_lrg_cutscene_actor_walk (a, self->world, self->s->walk_speed, delta))
			ready = FALSE;
	}
	clear_area (self, delta);
	step_end (self, mine);
	if (goes_on (self, serial) && (ready || self->gathered >= self->s->walk_timeout))
		end_gathering (self);
}

/* The time to answer runs.  Returns how much of @delta comes after it: all
 * of it when nobody is asked, and what is over when the time is up. */
static gfloat
update_choice (LrgCutsceneDirector *self,
               gfloat               delta)
{
	LrgCutsceneChoice *c = self->choice;
	gfloat             over;

	if (c == NULL || !self->choice_timed)
		return delta;
	self->choice_left -= delta;
	if (self->choice_left > 0.0f)
		return c->hold ? 0.0f : delta;
	over = c->hold ? -self->choice_left : delta;
	if (c->fallback >= 0 && (guint) c->fallback < c->options->len)
		lrg_cutscene_director_choose (self, (guint) c->fallback);
	else
		withdraw_choice (self);
	return over;
}

static void
update_playing (LrgCutsceneDirector *self,
                gfloat               delta)
{
	const guint id = self->id;
	guint       serial;
	gdouble     over = 0.0;
	gfloat      length, moves;   /* what the clock gets of @delta */

	moves = update_choice (self, delta);
	if (!is_playing (self) || self->id != id)
		return;
	if (self->control_left >= 0.0f && self->control != LRG_CUTSCENE_CONTROL_NONE)
	{
		self->control_left -= delta;
		if (self->control_left < 0.0f)
			lrg_cutscene_director_set_control (self, LRG_CUTSCENE_CONTROL_NONE, self->control_blend);
		if (!is_playing (self) || self->id != id)
			return;
	}
	serial = self->serial;   /* an answer may have led to a branch */
	self->control_weight = approach (self->control_weight,
	                                 (self->control & LRG_CUTSCENE_CONTROL_CAMERA) != 0 ? 1.0f : 0.0f,
	                                 self->control_blend > 0.0f ? delta / self->control_blend : 1.0f);

	/* The clock */
	length = length_of (self);
	if (self->held > 0.0f)
	{
		/* Elsewhere they are still walking to their marks */
		self->held -= delta;
		stay (self);
	}
	else if (self->choice != NULL && self->choice->hold)
		stay (self);
	else if (plays_once (self))
	{
		const gdouble goal = MIN (self->clock + (gdouble) moves, (gdouble) length);
		const gdouble next = next_hold (self, self->clock, goal);

		over = goal - next;
		move_on_to (self, next, TRUE);
	}
	else
		move_round (self, moves);   /* until somebody ends it */
	if (goes_on (self, serial))
		clear_area (self, delta);
	if (!goes_on (self, serial))
	{
		dispatch (self);
		return;
	}

	if (self->s->fade_out > 0.0f && !self->fading_out && plays_once (self) &&
	    self->clock >= (gdouble) length - (gdouble) self->s->fade_out)
	{
		self->fading_out = TRUE;
		fade_to_black (self, self->s->fade_out);
	}

	dispatch (self);
	/* The rest of the frame was already spent on the question */
	if (self->choice != NULL && self->choice->hold && self->choice_timed && self->id == id)
		self->choice_left -= (gfloat) over;
	if (is_playing (self) && self->id == id)
		update_voices (self);
	if (is_playing (self) && self->id == id)
		emit_hints (self);
	if (!is_playing (self) || self->id != id || self->want_skip)
		return;
	if (self->choice == NULL && plays_once (self) && self->clock >= (gdouble) length_of (self))
		finish (self, LRG_CUTSCENE_END_FINISHED);
}

void
lrg_cutscene_director_update (LrgCutsceneDirector *self,
                              gfloat               delta)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	if (self->in_update || self->setting || self->saving > 0 || self->loading > 0)
		return;
	if (!isfinite (delta) || delta < 0.0f)
		delta = 0.0f;

	g_object_ref (self);
	self->in_update = TRUE;
	self->cut = self->cut_next;
	self->cut_next = FALSE;
	self->follows = FALSE;
	self->stale = TRUE;
	take_over (self);

	if (is_playing (self) && (self->lost || (self->n_cast > 0 && self->actors->len == 0)))
		finish (self, LRG_CUTSCENE_END_LOST);

	if (is_playing (self) && self->paused)
	{
		/* It stands still, whatever the world does to its actors */
		if (self->state == LRG_CUTSCENE_STATE_PLAYING)
			stay (self);
		self->pending = 0.0f;
	}
	else
	{
		update_screen (self, delta);
		self->pending += delta;
		if (self->blend_time < self->blend_duration)
			self->blend_time += delta;
		if (self->state == LRG_CUTSCENE_STATE_RETURNING && self->blend_time >= self->blend_duration)
		{
			self->state = LRG_CUTSCENE_STATE_IDLE;
			self->from_fixed = FALSE;
			hide_output (self);
			release_renderer (self);
		}

		if (self->skipping && self->fade >= 1.0f)
			do_skip (self);
		else if (self->state == LRG_CUTSCENE_STATE_GATHERING)
			update_gathering (self, delta);
		else if (self->state == LRG_CUTSCENE_STATE_PLAYING)
			update_playing (self, delta);
		if (self->want_skip && is_playing (self))
			do_skip (self);
		dispatch (self);
	}
	start_next (self);

	/* A world that does not move will not tell us when to look */
	if (self->state != LRG_CUTSCENE_STATE_IDLE && self->world != NULL && lrg_world3d_get_paused (self->world))
	{
		if (self->state == LRG_CUTSCENE_STATE_PLAYING && self->pending > 0.0f)
			run_rigs (self, self->pending);
		self->pending = 0.0f;
		refresh (self);
	}
	self->in_update = FALSE;
	g_object_unref (self);
}

/* ==========================================================================
 * The world
 * ========================================================================== */

static GQuark
world_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-cutscene-director");
	return quark;
}

static void
drop_actor (LrgCutsceneDirector *self,
            LrgCutsceneActor    *actor,
            gboolean             in_world)
{
	gboolean mine;

	if (self->setting)
	{
		/* Somebody is at work with the list: sweep_actors() does it */
		actor->gone = TRUE;
		return;
	}
	mine = step_begin (self);
	disable_bindings (self, actor->entity, NULL);
	if (actor->required)
		self->lost = TRUE;
	release_actor (self, actor, in_world, NULL);
	g_ptr_array_remove (self->actors, actor);
	step_end (self, mine);
}

/* Those who left the world while the director was at work. */
static void
sweep_actors (LrgCutsceneDirector *self)
{
	guint i = 0;

	while (i < self->actors->len)
	{
		LrgCutsceneActor *a = g_ptr_array_index (self->actors, i);

		if (!a->gone)
		{
			i++;
			continue;
		}
		a->gone = FALSE;
		drop_actor (self, a, FALSE);
		i = 0;
	}
}

/* ==========================================================================
 * At work
 * ========================================================================== */

/*
 * Nothing may change while the player, the actors or borrowed properties are
 * at work, but their signals reach the game, which may ask for anything.
 * Between step_begin() and step_end() a handler's stop(), and a play() of
 * something more important, only leave a note; step_end() does as it says,
 * so the caller has to look whether its performance goes on.  In another
 * step, or while a cutscene is cast or ended, both do nothing.
 */
static gboolean
step_begin (LrgCutsceneDirector *self)
{
	if (self->setting)
		return FALSE;
	g_object_ref (self);
	self->setting = TRUE;
	self->stepping = TRUE;
	self->want_stop = FALSE;
	self->step_world = (self->world != NULL) ? g_object_ref (self->world) : NULL;
	return TRUE;
}

/* One that asked to interrupt what plays while nothing could be changed. */
static void
take_over (LrgCutsceneDirector *self)
{
	guint i;

	for (i = 0; is_playing (self) && !self->setting && i < self->queue->len; i++)
	{
		Pending                   *p = g_ptr_array_index (self->queue, i);
		const LrgCutsceneSettings *s = _lrg_cutscene_get_settings (p->cutscene);

		if (!p->now)
			continue;
		p->now = FALSE;
		if (s->priority <= self->s->priority)
			continue;
		p = g_ptr_array_steal_index (self->queue, i);
		if (can_cast (self, p->cutscene))
		{
			g_ptr_array_insert (self->queue, 0, p);
			finish (self, LRG_CUTSCENE_END_INTERRUPTED);
			start_next (self);
			return;
		}
		g_signal_emit (self, signals[SIGNAL_FINISHED], 0, p->cutscene, p->id, LRG_CUTSCENE_END_LOST);
		pending_free (p);
		return;
	}
}

static void
step_end (LrgCutsceneDirector *self,
          gboolean             mine)
{
	LrgWorld3D *world;

	if (!mine)
		return;
	world = g_steal_pointer (&self->step_world);
	self->setting = FALSE;
	self->stepping = FALSE;
	if (self->want_stop)
	{
		self->want_stop = FALSE;
		finish (self, LRG_CUTSCENE_END_STOPPED);
	}
	else
		sweep_actors (self);
	emit_notices (self);
	apply_loaded (self);
	take_over (self);
	g_clear_object (&world);
	g_object_unref (self);
}

static void
on_entity_removed (LrgWorld3D  *world,
                   LrgEntity3D *entity,
                   gpointer     user_data)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (user_data);
	LrgCutsceneActor    *actor = find_actor (self, entity);

	(void) world;
	g_object_ref (self);
	if (actor != NULL)
		drop_actor (self, actor, FALSE);
	else
		disable_bindings (self, entity, NULL);
	g_object_unref (self);
}

static void
on_world_gone (gpointer  data,
               GObject  *where_it_was)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (data);

	(void) where_it_was;
	self->world = NULL;
	self->removed_id = 0;
	self->late_id = 0;
	self->showing = FALSE;
	g_clear_object (&self->camera_before);
	g_ptr_array_set_size (self->queue, 0);
	finish (self, LRG_CUTSCENE_END_LOST);
	self->state = LRG_CUTSCENE_STATE_IDLE;
	/* It may have been on its way back to the game's camera */
	release_renderer (self);
	self->have_shot = FALSE;
	self->from_fixed = FALSE;
	g_clear_pointer (&self->view, g_free);
	g_ptr_array_set_size (self->after, 0);
}

void
lrg_cutscene_director_set_world (LrgCutsceneDirector *self,
                                 LrgWorld3D          *world)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (world == NULL || LRG_IS_WORLD3D (world));

	if (self->world == world)
		return;
	if (self->setting)
	{
		g_warning ("LrgCutsceneDirector: the world cannot change while a cutscene is being cast or moved");
		return;
	}
	if (self->world != NULL)
	{
		g_ptr_array_set_size (self->queue, 0);
		self->leaving = TRUE;
		finish (self, LRG_CUTSCENE_END_LOST);
		self->leaving = FALSE;
		self->state = LRG_CUTSCENE_STATE_IDLE;
		hide_output (self);
		release_renderer (self);
		g_ptr_array_set_size (self->after, 0);
		g_clear_signal_handler (&self->removed_id, self->world);
		g_clear_signal_handler (&self->late_id, self->world);
		g_object_weak_unref (G_OBJECT (self->world), on_world_gone, self);
		if (g_object_get_qdata (G_OBJECT (self->world), world_quark ()) == self)
			g_object_set_qdata (G_OBJECT (self->world), world_quark (), NULL);
	}
	self->world = world;
	self->have_shot = FALSE;
	g_clear_pointer (&self->view, g_free);
	lrg_sequence_player_set_world (self->player, world);
	if (world != NULL)
	{
		g_object_weak_ref (G_OBJECT (world), on_world_gone, self);
		self->removed_id = g_signal_connect (world, "entity-removed", G_CALLBACK (on_entity_removed), self);
		self->late_id = g_signal_connect (world, "late-updated", G_CALLBACK (on_late_updated), self);
		if (g_object_get_qdata (G_OBJECT (world), world_quark ()) == NULL)
			g_object_set_qdata (G_OBJECT (world), world_quark (), self);
	}
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_WORLD]);
}

LrgWorld3D *
lrg_cutscene_director_get_world (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	return self->world;
}

LrgCutsceneDirector *
lrg_cutscene_director_get_for_world (LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);

	return g_object_get_qdata (G_OBJECT (world), world_quark ());
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

typedef struct
{
	LrgCutsceneDirector *director;    /* outlives the watch */
	LrgDialogRunner     *runner;
	gulong               entered_id;
	guint                waiting;     /* the performance to advance after */
} DialogWatch;

static void
dialog_watch_free (gpointer data)
{
	DialogWatch *w = data;

	g_clear_signal_handler (&w->entered_id, w->runner);
	g_object_unref (w->runner);
	g_free (w);
}

static gboolean
first_entity (GSignalInvocationHint *hint,
              GValue                *accumulated,
              const GValue          *returned,
              gpointer               data)
{
	(void) hint;
	(void) data;
	if (g_value_get_object (returned) == NULL)
		return TRUE;
	g_value_copy (returned, accumulated);
	return FALSE;
}

static void
lrg_cutscene_director_dispose (GObject *object)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (object);
	guint                i;

	for (i = 0; self->quest_logs != NULL && i < self->quest_logs->len; i++)
		g_signal_handlers_disconnect_by_data (g_ptr_array_index (self->quest_logs, i), self);
	g_clear_pointer (&self->quest_logs, g_ptr_array_unref);
	g_clear_pointer (&self->watched, g_ptr_array_unref);
	if (self->player != NULL)
	{
		lrg_cutscene_director_set_world (self, NULL);
		g_signal_handlers_disconnect_by_data (self->player, self);
		g_clear_object (&self->player);
	}
	if (self->camera_destroy != NULL)
		self->camera_destroy (self->camera_data);
	self->camera_destroy = NULL;
	self->camera_func = NULL;
	g_clear_object (&self->gameplay_camera);
	g_clear_weak_pointer (&self->renderer);
	g_clear_object (&self->mixer);
	g_clear_object (&self->accessibility);
	g_clear_object (&self->output);
	g_clear_object (&self->camera_before);
	g_clear_object (&self->root);
	g_clear_pointer (&self->loaded, g_variant_unref);

	G_OBJECT_CLASS (lrg_cutscene_director_parent_class)->dispose (object);
}

static void
lrg_cutscene_director_finalize (GObject *object)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (object);

	g_hash_table_unref (self->roles);
	g_ptr_array_unref (self->inputs);
	g_ptr_array_unref (self->huds);
	g_array_unref (self->controllers);
	g_hash_table_unref (self->registry);
	g_ptr_array_unref (self->queue);
	g_ptr_array_unref (self->actors);
	g_ptr_array_unref (self->bound);
	g_ptr_array_unref (self->let_go);
	g_ptr_array_unref (self->trail);
	g_array_unref (self->holds);
	g_array_unref (self->hints);
	g_ptr_array_unref (self->events);
	g_ptr_array_unref (self->notices);
	g_array_unref (self->ducks);
	g_ptr_array_unref (self->after);
	g_ptr_array_unref (self->voices);
	g_clear_pointer (&self->bystanders, g_ptr_array_unref);
	_lrg_loans_free (self->frozen);
	_lrg_loans_free (self->input_loans);
	_lrg_loans_free (self->hud_loans);
	g_free (self->view);
	g_free (self->last_view);
	g_free (self->subtitle);
	g_free (self->speaker);

	G_OBJECT_CLASS (lrg_cutscene_director_parent_class)->finalize (object);
}

static void
lrg_cutscene_director_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	if (prop_id == PROP_WORLD)
		g_value_set_object (value, LRG_CUTSCENE_DIRECTOR (object)->world);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_cutscene_director_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	if (prop_id == PROP_WORLD)
		lrg_cutscene_director_set_world (LRG_CUTSCENE_DIRECTOR (object), g_value_get_object (value));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_cutscene_director_class_init (LrgCutsceneDirectorClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	const GType   type = G_TYPE_FROM_CLASS (klass);

	object_class->dispose = lrg_cutscene_director_dispose;
	object_class->finalize = lrg_cutscene_director_finalize;
	object_class->get_property = lrg_cutscene_director_get_property;
	object_class->set_property = lrg_cutscene_director_set_property;

	/**
	 * LrgCutsceneDirector:world:
	 *
	 * The world it plays in, held weakly.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WORLD] =
		g_param_spec_object ("world", NULL, "The world", LRG_TYPE_WORLD3D,
		                     G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgCutsceneDirector::started:
	 * @self: the director
	 * @cutscene: the cutscene
	 * @id: the number of the performance
	 *
	 * A cutscene began; its actors are taken.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_STARTED] =
		g_signal_new ("started", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, LRG_TYPE_CUTSCENE, G_TYPE_UINT);

	/**
	 * LrgCutsceneDirector::finished:
	 * @self: the director
	 * @cutscene: the cutscene
	 * @id: the number of the performance
	 * @reason: why it ended
	 *
	 * A cutscene ended, and everything was given back.  The next one in the
	 * queue starts after this.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_FINISHED] =
		g_signal_new ("finished", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 3, LRG_TYPE_CUTSCENE, G_TYPE_UINT, LRG_TYPE_CUTSCENE_END);

	/**
	 * LrgCutsceneDirector::event:
	 * @self: the director
	 * @name: the event's name
	 * @payload: (nullable): its text
	 * @time: when it is in the sequence, in seconds
	 *
	 * The sequence calls the game: open the door, give the key, start the
	 * chase.  The detail is the name, so "event::door-open" hears one only.
	 * Emitted once per performance even when it is skipped.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_EVENT] =
		g_signal_new ("event", type, G_SIGNAL_RUN_LAST | G_SIGNAL_DETAILED, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_FLOAT);

	/**
	 * LrgCutsceneDirector::resolve-binding:
	 * @self: the director
	 * @cutscene: the cutscene that is about to start
	 * @binding: the binding's GUID
	 * @name: (nullable): its display name
	 *
	 * Asks the game who plays a part that has neither a query nor a role.
	 * The first handler that answers decides; %NULL leaves it to the usual
	 * search.
	 *
	 * Returns: (transfer full) (nullable): the entity, which is in the
	 *   world
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_RESOLVE_BINDING] =
		g_signal_new ("resolve-binding", type, G_SIGNAL_RUN_LAST, 0, first_entity, NULL, NULL,
		              LRG_TYPE_ENTITY3D, 3, LRG_TYPE_CUTSCENE, G_TYPE_STRING, G_TYPE_STRING);

	/**
	 * LrgCutsceneDirector::actor-taken:
	 * @self: the director
	 * @entity: the entity
	 *
	 * An entity became an actor.  A game whose controllers are not
	 * components stops them here.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_ACTOR_TAKEN] =
		g_signal_new ("actor-taken", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, LRG_TYPE_ENTITY3D);

	/**
	 * LrgCutsceneDirector::actor-released:
	 * @self: the director
	 * @entity: the entity
	 *
	 * An actor is the game's again.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_ACTOR_RELEASED] =
		g_signal_new ("actor-released", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, LRG_TYPE_ENTITY3D);

	/**
	 * LrgCutsceneDirector::choice-opened:
	 * @self: the director
	 * @choice: the choice's id
	 *
	 * The player is asked something (lrg_cutscene_director_get_choice()).
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_CHOICE_OPENED] =
		g_signal_new ("choice-opened", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 1, G_TYPE_STRING);

	/**
	 * LrgCutsceneDirector::choice-made:
	 * @self: the director
	 * @choice: the choice's id
	 * @option: the option, or -1 when it is not asked any more: the time ran
	 *   out without a default, it was answered on another machine, or a skip
	 *   went past it
	 *
	 * The player answered.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_CHOICE_MADE] =
		g_signal_new ("choice-made", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 2, G_TYPE_STRING, G_TYPE_INT);

	/**
	 * LrgCutsceneDirector::preload-hint:
	 * @self: the director
	 * @camera: the binding of the camera that will show the place
	 * @seconds: how soon
	 * @x: where the camera will be
	 * @y: the same
	 * @z: the same
	 *
	 * A cut is near: #LrgCutscene:preload-lead seconds before it, or for
	 * all of them from lrg_cutscene_director_prepare().  Load what can be
	 * seen from there, and the cut does not wait for it.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_PRELOAD_HINT] =
		g_signal_new ("preload-hint", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 5, G_TYPE_STRING, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE, G_TYPE_DOUBLE);

	/**
	 * LrgCutsceneDirector::lip-sync:
	 * @self: the director
	 * @entity: who speaks
	 * @sound: what is heard: "bank:sound" or a file
	 * @time: seconds into the sound
	 *
	 * Emitted every frame while an audio track's sound comes from an
	 * entity, for the game to move its mouth.
	 *
	 * Since: 0.34
	 */
	signals[SIGNAL_LIP_SYNC] =
		g_signal_new ("lip-sync", type, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
		              G_TYPE_NONE, 3, LRG_TYPE_ENTITY3D, G_TYPE_STRING, G_TYPE_DOUBLE);
}

static void
lrg_cutscene_director_init (LrgCutsceneDirector *self)
{
	self->width = 1280;
	self->height = 720;
	self->roles = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, weak_ref_free);
	self->inputs = g_ptr_array_new_with_free_func (g_object_unref);
	self->huds = g_ptr_array_new_with_free_func (g_object_unref);
	self->controllers = g_array_new (FALSE, FALSE, sizeof (GType));
	self->registry = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);
	self->watched = g_ptr_array_new_with_free_func (dialog_watch_free);
	self->quest_logs = g_ptr_array_new_with_free_func (g_object_unref);
	self->queue = g_ptr_array_new_with_free_func (pending_free);
	self->actors = g_ptr_array_new_with_free_func ((GDestroyNotify) _lrg_cutscene_actor_free);
	self->bound = g_ptr_array_new_with_free_func (g_free);
	self->let_go = g_ptr_array_new_with_free_func (g_free);
	self->trail = g_ptr_array_new_with_free_func (g_free);
	self->mute_left = -1.0;
	self->holds = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->hints = g_array_new (FALSE, FALSE, sizeof (Hint));
	g_array_set_clear_func (self->hints, hint_clear);
	self->events = g_ptr_array_new_with_free_func (event_free);
	self->notices = g_ptr_array_new_with_free_func (notice_free);
	self->ducks = g_array_new (FALSE, FALSE, sizeof (Duck));
	g_array_set_clear_func (self->ducks, duck_clear);
	self->after = g_ptr_array_new_with_free_func (_lrg_cutscene_after_pose_free);
	self->voices = g_ptr_array_new_with_free_func (voice_free);
	self->frozen = _lrg_loans_new ();
	self->input_loans = _lrg_loans_new ();
	self->hud_loans = _lrg_loans_new ();
	self->control_left = -1.0f;
	self->bars_aspect = 2.39f;

	/* A component that is on no entity: its camera keeps clip planes, which
	 * a plain one cannot */
	self->output = lrg_camera_component_new ();
	lrg_camera3d_set_interpolate (lrg_camera_component_get_camera (self->output), FALSE);

	self->player = lrg_sequence_player_new (NULL);
	lrg_sequence_player_set_drives_camera (self->player, FALSE);
	g_signal_connect (self->player, "event", G_CALLBACK (on_player_event), self);
	g_signal_connect (self->player, "audio-cue", G_CALLBACK (on_player_audio), self);
	g_signal_connect (self->player, "animation-sample", G_CALLBACK (on_player_animation), self);
}

LrgCutsceneDirector *
lrg_cutscene_director_new (LrgWorld3D *world)
{
	g_return_val_if_fail (world == NULL || LRG_IS_WORLD3D (world), NULL);

	return g_object_new (LRG_TYPE_CUTSCENE_DIRECTOR, "world", world, NULL);
}

LrgSequencePlayer *
lrg_cutscene_director_get_player (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	return self->player;
}

/* ==========================================================================
 * The game's side
 * ========================================================================== */

void
lrg_cutscene_director_set_view_size (LrgCutsceneDirector *self,
                                     gint                 width,
                                     gint                 height)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	self->width = CLAMP (width, 1, 32768);
	self->height = CLAMP (height, 1, 32768);
	self->stale = TRUE;
}

void
lrg_cutscene_director_set_gameplay_camera (LrgCutsceneDirector *self,
                                           LrgCamera3D         *camera)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (camera == NULL || LRG_IS_CAMERA3D (camera));

	g_set_object (&self->gameplay_camera, camera);
	self->stale = TRUE;
}

void
lrg_cutscene_director_set_gameplay_camera_func (LrgCutsceneDirector   *self,
                                                LrgCutsceneCameraFunc  func,
                                                gpointer               user_data,
                                                GDestroyNotify         destroy)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	if (self->camera_destroy != NULL)
		self->camera_destroy (self->camera_data);
	self->camera_func = func;
	self->camera_data = user_data;
	self->camera_destroy = destroy;
	self->stale = TRUE;
}

void
lrg_cutscene_director_set_role (LrgCutsceneDirector *self,
                                const gchar         *role,
                                LrgEntity3D         *entity)
{
	GWeakRef *ref;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (role != NULL);
	g_return_if_fail (entity == NULL || LRG_IS_ENTITY3D (entity));

	if (entity == NULL)
	{
		g_hash_table_remove (self->roles, role);
		return;
	}
	ref = g_new0 (GWeakRef, 1);
	g_weak_ref_init (ref, entity);
	g_hash_table_replace (self->roles, g_strdup (role), ref);
}

LrgEntity3D *
lrg_cutscene_director_get_role (LrgCutsceneDirector *self,
                                const gchar         *role)
{
	GWeakRef    *ref;
	LrgEntity3D *e;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);
	g_return_val_if_fail (role != NULL, NULL);

	ref = g_hash_table_lookup (self->roles, role);
	e = (ref != NULL) ? g_weak_ref_get (ref) : NULL;
	if (e == NULL)
		return NULL;
	g_object_unref (e);   /* its world holds it for this call */
	return (self->world != NULL && lrg_entity3d_get_world (e) == self->world) ? e : NULL;
}

/* An object to borrow that is added while a cutscene plays, too. */
static void
add_borrowed (GPtrArray   *list,
              GObject     *object,
              LrgLoans    *loans,
              const gchar *property,
              gboolean     now)
{
	if (g_ptr_array_find (list, object, NULL))
		return;
	g_ptr_array_add (list, g_object_ref (object));
	if (now)
		_lrg_loans_boolean (loans, object, property, FALSE);
}

static void
remove_borrowed (GPtrArray   *list,
                 GObject     *object,
                 LrgLoans    *loans,
                 const gchar *property,
                 gboolean     now)
{
	if (now)
		_lrg_loans_return (loans, FALSE);
	g_ptr_array_remove (list, object);
	if (now)
		lend_all (loans, list, property);
}

void
lrg_cutscene_director_add_input (LrgCutsceneDirector *self,
                                 GObject             *input)
{
	gboolean mine;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (G_IS_OBJECT (input));

	mine = step_begin (self);
	add_borrowed (self->inputs, input, self->input_loans, "enabled", self->input_blocked);
	step_end (self, mine);
}

void
lrg_cutscene_director_remove_input (LrgCutsceneDirector *self,
                                    GObject             *input)
{
	gboolean mine;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (G_IS_OBJECT (input));

	mine = step_begin (self);
	remove_borrowed (self->inputs, input, self->input_loans, "enabled", self->input_blocked);
	step_end (self, mine);
}

gboolean
lrg_cutscene_director_is_input_blocked (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	return self->input_blocked;
}

void
lrg_cutscene_director_add_hud (LrgCutsceneDirector *self,
                               GObject             *widget)
{
	gboolean mine;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (G_IS_OBJECT (widget));

	mine = step_begin (self);
	add_borrowed (self->huds, widget, self->hud_loans, "visible", self->hud_hidden);
	step_end (self, mine);
}

void
lrg_cutscene_director_remove_hud (LrgCutsceneDirector *self,
                                  GObject             *widget)
{
	gboolean mine;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (G_IS_OBJECT (widget));

	mine = step_begin (self);
	remove_borrowed (self->huds, widget, self->hud_loans, "visible", self->hud_hidden);
	step_end (self, mine);
}

gboolean
lrg_cutscene_director_is_hud_hidden (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	return self->hud_hidden;
}

void
lrg_cutscene_director_set_mixer (LrgCutsceneDirector *self,
                                 LrgAudioMixer       *mixer)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (mixer == NULL || LRG_IS_AUDIO_MIXER (mixer));

	if (self->mixer == mixer)
		return;
	unduck (self, 0.0f);
	g_set_object (&self->mixer, mixer);
	if (is_playing (self))
		duck (self);
}

void
lrg_cutscene_director_set_accessibility (LrgCutsceneDirector      *self,
                                         LrgAccessibilitySettings *settings)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (settings == NULL || LRG_IS_ACCESSIBILITY_SETTINGS (settings));

	g_set_object (&self->accessibility, settings);
}

void
lrg_cutscene_director_add_controller_type (LrgCutsceneDirector *self,
                                           GType                type)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (g_type_is_a (type, LRG_TYPE_COMPONENT));

	g_array_append_val (self->controllers, type);
}

gboolean
lrg_cutscene_director_remove_controller_type (LrgCutsceneDirector *self,
                                              GType                type)
{
	gboolean found = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	for (i = self->controllers->len; i-- > 0;)
	{
		if (g_array_index (self->controllers, GType, i) != type)
			continue;
		g_array_remove_index (self->controllers, i);
		found = TRUE;
	}
	return found;
}

/* ==========================================================================
 * Playing
 * ========================================================================== */

static guint
new_id (LrgCutsceneDirector *self)
{
	if (++self->last_id == 0)
		self->last_id = 1;
	return self->last_id;
}

/*
 * Whether every part @cutscene cannot do without has somebody, asked before
 * a running one is interrupted for it.  A part only a handler of
 * "resolve-binding" can fill counts as filled.
 */
static gboolean
can_cast (LrgCutsceneDirector *self,
          LrgCutscene         *cutscene)
{
	LrgSequence                  *sequence = lrg_cutscene_get_sequence (cutscene);
	g_autoptr(LrgSequencePlayer)  player = lrg_sequence_player_new (sequence);
	g_autoptr(GPtrArray)          sequences = _lrg_sequence_player_list_sequences (player);
	g_autoptr(GPtrArray)          tracks = _lrg_sequence_player_list_tracks (player);
	g_autoptr(GArray)             parts = g_array_new (FALSE, TRUE, sizeof (Part));
	guint                         i;

	g_array_set_clear_func (parts, part_clear);
	list_parts (parts, cutscene, sequences, tracks);
	for (i = 0; i < parts->len; i++)
	{
		Part        *part = &g_array_index (parts, Part, i);
		LrgEntity3D *found;

		if (!part->role->required || (part->use & ACTOR_CAMERA) != 0 || g_strcmp0 (part->role->query, "none") == 0)
			continue;
		if (part->role->query != NULL)
			found = find_query (self, part->role->query, parts);
		else
		{
			found = find_word (self, part->binding);
			if (found == NULL)
				found = find_word (self, part->display);
			if (found == NULL && g_signal_has_handler_pending (self, signals[SIGNAL_RESOLVE_BINDING], 0, FALSE))
				continue;
		}
		if (found == NULL)
			return FALSE;
		part->entity = g_object_ref (found);
	}
	return TRUE;
}

/* Takes @what. */
static guint
play (LrgCutsceneDirector *self,
      Pending             *what)
{
	const LrgCutsceneSettings *s = _lrg_cutscene_get_settings (what->cutscene);
	const Entry                entry = { 0.0, NULL, FALSE, TRUE, FALSE };
	guint                      id = 0;

	g_object_ref (self);
	if (self->world != NULL && self->loading == 0 && lrg_cutscene_get_sequence (what->cutscene) != NULL)
	{
		const gboolean busy = self->setting || self->saving > 0;

		/* Its turn comes as soon as the director is done, see take_over() */
		what->now = busy && (self->stepping || self->saving > 0 || is_playing (self)) &&
		            (!is_playing (self) || self->want_stop || s->priority > self->s->priority);
		id = what->id = new_id (self);
		if (!busy && is_playing (self) && s->priority > self->s->priority && !can_cast (self, what->cutscene))
		{
			g_message ("LrgCutsceneDirector: '%s' interrupts nothing: a part it needs has nobody",
			           lrg_cutscene_get_name (what->cutscene) != NULL ? lrg_cutscene_get_name (what->cutscene)
			                                                          : "cutscene");
			pending_free (g_steal_pointer (&what));
			g_object_unref (self);
			return 0;
		}
		/* A handler of "finished" may start another one: ask again */
		while (!busy && is_playing (self) && s->priority > self->s->priority)
			finish (self, LRG_CUTSCENE_END_INTERRUPTED);
		if (busy || is_playing (self))
		{
			if (s->queue || what->now)
				g_ptr_array_add (self->queue, g_steal_pointer (&what));
			else
				id = 0;
		}
		else if (!start (self, what, &entry))
			id = 0;
	}
	g_clear_pointer (&what, pending_free);
	g_object_unref (self);
	return id;
}

guint
lrg_cutscene_director_play (LrgCutsceneDirector *self,
                            LrgCutscene         *cutscene)
{
	Pending *what;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), 0);
	g_return_val_if_fail (LRG_IS_CUTSCENE (cutscene), 0);

	what = g_new0 (Pending, 1);
	what->cutscene = g_object_ref (cutscene);
	return play (self, what);
}

guint
lrg_cutscene_director_play_at (LrgCutsceneDirector *self,
                               LrgCutscene         *cutscene,
                               const gfloat        *position,
                               gfloat               yaw)
{
	static const gfloat  up[3] = { 0.0f, 1.0f, 0.0f };
	Pending             *what;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), 0);
	g_return_val_if_fail (LRG_IS_CUTSCENE (cutscene), 0);
	g_return_val_if_fail (position != NULL, 0);

	what = g_new0 (Pending, 1);
	what->cutscene = g_object_ref (cutscene);
	what->anchored = TRUE;
	memcpy (what->position, position, sizeof what->position);
	lrg_math3d_quat_from_axis_angle (up, yaw * (gfloat) G_PI / 180.0f, what->rotation);
	return play (self, what);
}

/* A registered one, or a file. */
static LrgCutscene *
load_named (LrgCutsceneDirector  *self,
            const gchar          *name,
            GError              **error)
{
	LrgCutscene *c = g_hash_table_lookup (self->registry, name);

	return (c != NULL) ? g_object_ref (c) : lrg_cutscene_new_from_file (name, error);
}

guint
lrg_cutscene_director_play_name (LrgCutsceneDirector  *self,
                                 const gchar          *name,
                                 GError              **error)
{
	g_autoptr(LrgCutscene) c = NULL;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), 0);
	g_return_val_if_fail (name != NULL, 0);
	g_return_val_if_fail (error == NULL || *error == NULL, 0);

	c = load_named (self, name, error);
	return (c != NULL) ? lrg_cutscene_director_play (self, c) : 0;
}

void
lrg_cutscene_director_register (LrgCutsceneDirector *self,
                                const gchar         *name,
                                LrgCutscene         *cutscene)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (LRG_IS_CUTSCENE (cutscene));

	if (name == NULL)
		name = lrg_cutscene_get_name (cutscene);
	g_return_if_fail (name != NULL);
	g_hash_table_replace (self->registry, g_strdup (name), g_object_ref (cutscene));
}

gboolean
lrg_cutscene_director_unregister (LrgCutsceneDirector *self,
                                  const gchar         *name)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (name != NULL, FALSE);

	return g_hash_table_remove (self->registry, name);
}

LrgCutscene *
lrg_cutscene_director_lookup (LrgCutsceneDirector *self,
                              const gchar         *name)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	return g_hash_table_lookup (self->registry, name);
}

void
lrg_cutscene_director_prepare (LrgCutsceneDirector *self,
                               LrgCutscene         *cutscene)
{
	g_autoptr(LrgSequencePlayer) player = NULL;
	g_autoptr(GArray)            hints = NULL;
	LrgSequence                 *sequence;
	guint                        i;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (LRG_IS_CUTSCENE (cutscene));

	sequence = lrg_cutscene_get_sequence (cutscene);
	if (sequence == NULL)
		return;
	/* Ours finds what this one loads */
	player = lrg_sequence_player_new (sequence);
	_lrg_sequence_player_load_for (player, self->player);
	lrg_sequence_player_set_drives_camera (player, FALSE);
	lrg_sequence_player_set_world (player, self->world);
	hints = g_array_new (FALSE, FALSE, sizeof (Hint));
	g_array_set_clear_func (hints, hint_clear);
	find_hints (self, player, hints);
	for (i = 0; i < hints->len; i++)
		emit_hint (self, &g_array_index (hints, Hint, i), (gdouble) g_array_index (hints, Hint, i).time);
}

gboolean
lrg_cutscene_director_update_stream (LrgCutsceneDirector  *self,
                                     LrgLevelStream       *stream,
                                     gfloat                margin,
                                     gchar              ***out_load,
                                     gchar              ***out_unload)
{
	g_autoptr(GArray) points = NULL;
	LrgCameraShot     shot;
	guint             i;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (LRG_IS_LEVEL_STREAM (stream), FALSE);

	points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	/* Where the game is: the way back must not wait either */
	if (gameplay_shot (self, &shot))
		g_array_append_vals (points, shot.view.position, 3);
	if (self->state != LRG_CUTSCENE_STATE_IDLE && lrg_cutscene_director_get_shot (self, &shot))
		g_array_append_vals (points, shot.view.position, 3);
	/* The shots that were announced and are still to come */
	for (i = 0; is_playing (self) && i < self->next_hint; i++)
	{
		const Hint *h = &g_array_index (self->hints, Hint, i);

		if ((gdouble) h->time > self->clock || self->state == LRG_CUTSCENE_STATE_GATHERING)
			g_array_append_vals (points, h->position, 3);
	}
	return lrg_level_stream_update_points (stream, (const gfloat *) (gpointer) points->data, points->len, margin,
	                                       out_load, out_unload);
}

gboolean
lrg_cutscene_director_skip (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	if (!is_playing (self) || (self->setting && !self->stepping) || !self->s->skippable || self->saving > 0 ||
	    self->skipping || self->choice != NULL || self->clock < (gdouble) self->s->skip_after)
		return FALSE;
	self->paused = FALSE;
	if (self->s->skip_fade > 0.0f)
	{
		self->skipping = TRUE;
		fade_to_black (self, self->s->skip_fade);
	}
	else if (self->in_update || self->dispatching || self->stepping)
		self->want_skip = TRUE;   /* once what is going on is done */
	else
	{
		g_object_ref (self);
		do_skip (self);
		g_object_unref (self);
	}
	return TRUE;
}

void
lrg_cutscene_director_stop (LrgCutsceneDirector *self)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	g_ptr_array_set_size (self->queue, 0);
	g_object_ref (self);
	self->want_stop = self->setting;
	finish (self, LRG_CUTSCENE_END_STOPPED);
	g_object_unref (self);
}

gboolean
lrg_cutscene_director_get_paused (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	return self->paused;
}

void
lrg_cutscene_director_set_paused (LrgCutsceneDirector *self,
                                  gboolean             paused)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	self->paused = paused && is_playing (self);
}

LrgCutsceneState
lrg_cutscene_director_get_state (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), LRG_CUTSCENE_STATE_IDLE);

	return self->state;
}

gboolean
lrg_cutscene_director_is_playing (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	return is_playing (self);
}

LrgCutscene *
lrg_cutscene_director_get_cutscene (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	return self->cutscene;
}

gdouble
lrg_cutscene_director_get_time (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), 0.0);

	return is_playing (self) ? self->clock : 0.0;
}

gboolean
lrg_cutscene_director_get_shot (LrgCutsceneDirector *self,
                                LrgCameraShot       *out)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	if (self->state == LRG_CUTSCENE_STATE_IDLE)
		return gameplay_shot (self, out);
	if (self->stale)
	{
		const gboolean outer = self->in_update;

		self->in_update = TRUE;
		refresh (self);
		self->in_update = outer;
	}
	*out = self->shot;
	return self->have_shot;
}

void
lrg_cutscene_director_set_renderer (LrgCutsceneDirector *self,
                                    LrgWorld3DRenderer  *renderer)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (renderer == NULL || LRG_IS_WORLD3D_RENDERER (renderer));

	if (renderer == self->renderer)
		return;
	release_renderer (self);
	g_set_weak_pointer (&self->renderer, renderer);
}

LrgWorld3DRenderer *
lrg_cutscene_director_get_renderer (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	return self->renderer;
}

gboolean
lrg_cutscene_director_get_cut (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	return self->cut;
}

/* ==========================================================================
 * Who is in it
 * ========================================================================== */

LrgEntity3D *
lrg_cutscene_director_get_actor (LrgCutsceneDirector *self,
                                 const gchar         *binding)
{
	g_autoptr(GPtrArray)  sequences = NULL;
	LrgEntity3D          *e;
	guint                 i, j;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);
	g_return_val_if_fail (binding != NULL, NULL);

	if (!is_playing (self))
		return NULL;
	e = lrg_sequence_player_resolve_binding (self->player, binding);
	if (e != NULL)
		return e;
	sequences = _lrg_sequence_player_list_sequences (self->player);
	for (j = 0; j < sequences->len; j++)
	{
		LrgSequence *seq = g_ptr_array_index (sequences, j);

		for (i = 0; e == NULL && i < lrg_sequence_get_n_bindings (seq); i++)
		{
			const gchar *guid = NULL, *name = NULL;

			if (lrg_sequence_get_binding (seq, i, &guid, &name) && g_strcmp0 (name, binding) == 0)
				e = lrg_sequence_player_resolve_binding (self->player, guid);
		}
	}
	return e;
}

gboolean
lrg_cutscene_director_is_actor (LrgCutsceneDirector *self,
                                LrgEntity3D         *entity)
{
	LrgCutsceneActor *a;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), FALSE);

	a = find_actor (self, entity);
	return a != NULL && a->taken;
}

gboolean
lrg_cutscene_director_is_protected (LrgCutsceneDirector *self,
                                    LrgEntity3D         *entity)
{
	LrgEntity3D *e;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), FALSE);

	if (!is_playing (self))
		return FALSE;
	for (e = entity; e != NULL; e = lrg_entity3d_get_parent (e))
	{
		if ((self->s->protect_actors && find_actor (self, e) != NULL) || has_any_tag (e, self->s->protect_tags))
			return TRUE;
	}
	return FALSE;
}

gboolean
lrg_cutscene_director_release_actor (LrgCutsceneDirector *self,
                                     LrgEntity3D         *entity)
{
	LrgCutsceneActor *a;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), FALSE);

	a = find_actor (self, entity);
	if (a == NULL || self->setting)
		return FALSE;
	/* Where it is: a body falls where it was hit */
	a->handback = LRG_CUTSCENE_HANDBACK_LEAVE;
	g_object_ref (self);
	drop_actor (self, a, TRUE);
	g_object_unref (self);
	return TRUE;
}

LrgCutsceneControl
lrg_cutscene_director_get_control (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), LRG_CUTSCENE_CONTROL_NONE);

	return self->control;
}

/* The player role is the game's for a while, where it is or (@handback) as
 * it was taken.  It stays in the cast. */
static void
let_go (LrgCutsceneDirector *self,
        LrgCutsceneActor    *actor,
        LrgCutsceneHandback  handback)
{
	const LrgCutsceneHandback own = actor->handback;

	disable_bindings (self, actor->entity, self->let_go);
	/* What the sequence animates is forgotten with the loans: a role that
	 * is given back as it was gets it now */
	if (own == LRG_CUTSCENE_HANDBACK_RESTORE)
		_lrg_loans_rewind (actor->loans);
	actor->handback = handback;
	release_actor (self, actor, TRUE, NULL);
	actor->handback = own;
}

/* From wherever the player went, back into the part. */
static void
fetch_back (LrgCutsceneDirector *self,
            LrgCutsceneActor    *actor)
{
	g_autoptr(GPtrArray) tracks = _lrg_sequence_player_list_tracks (self->player);
	guint                i;

	_lrg_cutscene_actor_take (actor, self->controllers);
	actor->mark = LRG_CUTSCENE_MARK_BLEND;
	actor->since = self->clock;
	for (i = 0; i < self->let_go->len; i++)
	{
		const gchar *b = g_ptr_array_index (self->let_go, i);

		watch_properties (actor, tracks, b);
		lrg_sequence_player_set_binding_enabled (self->player, b, TRUE);
		if (actor->animator != NULL)
			lrg_sequence_player_bind_skeleton (self->player, b,
			                                   lrg_animator_component3d_get_skeleton (actor->animator));
	}
	g_ptr_array_set_size (self->let_go, 0);
	note_actor (self, actor->entity, TRUE);
}

void
lrg_cutscene_director_set_control (LrgCutsceneDirector *self,
                                   LrgCutsceneControl   control,
                                   gfloat               blend)
{
	LrgEntity3D      *player;
	LrgCutsceneActor *actor;
	gboolean          mine;
	guint             changed;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	if (self->state != LRG_CUTSCENE_STATE_PLAYING || self->setting)
		return;
	mine = step_begin (self);
	changed = (guint) self->control ^ (guint) control;
	self->control = control;
	self->control_blend = (isfinite (blend) && blend > 0.0f) ? blend : 0.0f;
	self->control_left = -1.0f;
	if ((changed & LRG_CUTSCENE_CONTROL_CAMERA) != 0 && self->control_blend == 0.0f)
	{
		self->control_weight = (control & LRG_CUTSCENE_CONTROL_CAMERA) != 0 ? 1.0f : 0.0f;
		flag_cut (self);
	}

	player = lrg_cutscene_director_get_role (self, "player");
	actor = (player != NULL) ? find_actor (self, player) : NULL;
	if ((changed & LRG_CUTSCENE_CONTROL_MOVE) != 0 && actor != NULL)
	{
		if ((control & LRG_CUTSCENE_CONTROL_MOVE) != 0)
			let_go (self, actor, LRG_CUTSCENE_HANDBACK_LEAVE);
		else
			fetch_back (self, actor);
	}
	update_input (self);
	step_end (self, mine);
}

/* ==========================================================================
 * Choices
 * ========================================================================== */

const gchar *
lrg_cutscene_director_get_choice (LrgCutsceneDirector  *self,
                                  const gchar         **out_prompt,
                                  gfloat               *out_remaining)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	if (out_prompt != NULL)
		*out_prompt = (self->choice != NULL) ? translate (self->choice->prompt) : NULL;
	if (out_remaining != NULL)
		*out_remaining = (self->choice != NULL && self->choice_timed) ? MAX (self->choice_left, 0.0f) : -1.0f;
	return (self->choice != NULL) ? self->choice->id : NULL;
}

guint
lrg_cutscene_director_get_n_options (LrgCutsceneDirector *self)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), 0);

	return (self->choice != NULL) ? self->choice->options->len : 0;
}

const gchar *
lrg_cutscene_director_get_option (LrgCutsceneDirector  *self,
                                  guint                 index,
                                  const gchar         **out_action)
{
	const LrgCutsceneOption *o = NULL;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	if (self->choice != NULL && index < self->choice->options->len)
		o = g_ptr_array_index (self->choice->options, index);
	if (out_action != NULL)
		*out_action = (o != NULL) ? o->action : NULL;
	return (o != NULL) ? translate (o->text) : NULL;
}

/*
 * What an option of @from names.  An `.rseq` plays with the settings of
 * @from, and is called by its file here or, for a cutscene that other
 * machines know, by the option's own word, which is the same everywhere.
 */
static LrgCutscene *
load_target (LrgCutsceneDirector  *self,
             LrgCutscene          *from,
             const gchar          *target,
             gboolean              shared,
             GError              **error)
{
	LrgCutscene            *known = g_hash_table_lookup (self->registry, target);
	g_autofree gchar       *path = NULL;
	g_autoptr(LrgSequence)  sequence = NULL;

	if (known != NULL)
		return g_object_ref (known);
	path = _lrg_cutscene_resolve_path (from, target);
	if (!g_str_has_suffix (path, ".rseq"))
		return lrg_cutscene_new_from_file (path, error);
	sequence = lrg_sequence_new_from_file (path, error);
	return (sequence != NULL) ? _lrg_cutscene_copy_with_sequence (from, sequence, shared ? target : path) : NULL;
}

/* Goes on with the cutscene an option names. */
static void
branch_to (LrgCutsceneDirector *self,
           const gchar         *target)
{
	const Entry       entry = { 0.0, NULL, TRUE, FALSE, FALSE };
	g_autoptr(GError) error = NULL;
	Pending           what;

	memset (&what, 0, sizeof what);
	what.cutscene = load_target (self, self->cutscene, target, self->shared, &error);
	if (what.cutscene == NULL)
	{
		g_warning ("LrgCutsceneDirector: %s", error->message);
		return;
	}
	/* The same cutscene in other words stays where it is */
	what.keep_anchor = g_hash_table_lookup (self->registry, target) == NULL && g_str_has_suffix (target, ".rseq");
	/* How to get here again, for a save game */
	if (g_hash_table_lookup (self->registry, target) != NULL)
	{
		g_set_object (&self->root, what.cutscene);
		g_ptr_array_set_size (self->trail, 0);
	}
	else
		g_ptr_array_add (self->trail, g_strdup (target));
	if (!start (self, &what, &entry))
		self->lost = TRUE;   /* it cannot go on without a required part */
	g_object_unref (what.cutscene);
}

gboolean
lrg_cutscene_director_choose (LrgCutsceneDirector *self,
                              guint                index)
{
	LrgCutsceneChoice      *c;
	g_autofree gchar       *target = NULL;
	g_autoptr(LrgCutscene)  keep = NULL;
	guint                   id;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	c = self->choice;
	if (c == NULL || index >= c->options->len || self->setting)
		return FALSE;
	id = self->id;
	keep = g_object_ref (self->cutscene);   /* owns the choice */
	target = g_strdup (((LrgCutsceneOption *) g_ptr_array_index (c->options, index))->target);
	self->choice = NULL;
	g_object_ref (self);
	g_signal_emit (self, signals[SIGNAL_CHOICE_MADE], 0, c->id, (gint) index);
	if (target != NULL && is_playing (self) && self->id == id)
		branch_to (self, target);
	g_object_unref (self);
	return TRUE;
}

gboolean
lrg_cutscene_director_handle_action (LrgCutsceneDirector *self,
                                     const gchar         *action)
{
	guint i;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (action != NULL, FALSE);

	for (i = 0; self->choice != NULL && i < self->choice->options->len; i++)
	{
		const LrgCutsceneOption *o = g_ptr_array_index (self->choice->options, i);

		if (g_strcmp0 (o->action, action) == 0)
			return lrg_cutscene_director_choose (self, i);
	}
	return FALSE;
}

/* ==========================================================================
 * On the screen
 * ========================================================================== */

const gchar *
lrg_cutscene_director_get_subtitle (LrgCutsceneDirector  *self,
                                    const gchar         **out_speaker)
{
	gboolean shown;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	shown = self->subtitle != NULL && (self->accessibility == NULL ||
	                                   lrg_accessibility_settings_get_subtitles_enabled (self->accessibility));
	if (out_speaker != NULL)
		*out_speaker = shown ? self->speaker : NULL;
	return shown ? self->subtitle : NULL;
}

gboolean
lrg_cutscene_director_get_bars (LrgCutsceneDirector *self,
                                gint                 width,
                                gint                 height,
                                gfloat              *out_x,
                                gfloat              *out_y)
{
	gfloat x = 0.0f, y = 0.0f;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);

	if (self->bars > 0.0f && width > 0 && height > 0)
	{
		const gfloat w = _lrg_cutscene_smooth (self->bars);

		if ((gfloat) width / (gfloat) height > self->bars_aspect)
			x = ((gfloat) width - (gfloat) height * self->bars_aspect) * 0.5f * w;
		else
			y = ((gfloat) height - (gfloat) width / self->bars_aspect) * 0.5f * w;
	}
	if (out_x != NULL)
		*out_x = x;
	if (out_y != NULL)
		*out_y = y;
	return x > 0.0f || y > 0.0f;
}

gfloat
lrg_cutscene_director_get_fade (LrgCutsceneDirector *self,
                                gfloat              *out_rgb)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), 0.0f);

	if (out_rgb != NULL)
		memcpy (out_rgb, self->fade_rgb, sizeof self->fade_rgb);
	return self->fade;
}

static void
draw_box (gfloat x,
          gfloat y,
          gfloat w,
          gfloat h,
          guint8 grey,
          guint8 alpha)
{
	GrlRectangle rect;
	GrlColor     color;

	rect.x = x;
	rect.y = y;
	rect.width = w;
	rect.height = h;
	color.r = color.g = color.b = grey;
	color.a = alpha;
	grl_draw_rectangle_rec (&rect, &color);
}

/* The width of @text as draw_line() draws it. */
static gfloat
line_width (const gchar *text,
            gfloat       size)
{
	LrgFontManager *fonts = lrg_font_manager_get_default ();
	gfloat          w = 0.0f;

	if (lrg_font_manager_get_font (fonts, NULL) == NULL)
		return (gfloat) grl_measure_text (text, (gint) size);
	lrg_font_manager_measure_text (fonts, NULL, text, size, &w, NULL);
	return w;
}

static void
draw_line (const gchar *text,
           gfloat       center,
           gfloat       y,
           gfloat       size)
{
	LrgFontManager *fonts = lrg_font_manager_get_default ();
	const gfloat    x = center - line_width (text, size) * 0.5f;
	const gfloat    edge = MAX (size / 16.0f, 1.0f);

	/* A dark edge, so that it reads on any picture */
	lrg_font_manager_draw_text (fonts, NULL, text, x + edge, y + edge, size, 0, 0, 0, 200);
	lrg_font_manager_draw_text (fonts, NULL, text, x, y, size, 255, 255, 255, 255);
}

/* Breaks @text into lines no wider than @width. */
static GPtrArray *
wrap (const gchar *text,
      gfloat       size,
      gfloat       width)
{
	GPtrArray          *lines = g_ptr_array_new_with_free_func (g_free);
	g_auto(GStrv)       words = g_strsplit_set (text, " \n", -1);
	g_autoptr(GString)  line = g_string_new (NULL);
	guint               i;

	for (i = 0; words[i] != NULL; i++)
	{
		const gsize before = line->len;

		if (*words[i] == '\0')
			continue;
		g_string_append_printf (line, "%s%s", before > 0 ? " " : "", words[i]);
		if (before > 0 && line_width (line->str, size) > width)
		{
			g_string_truncate (line, before);
			g_ptr_array_add (lines, g_strdup (line->str));
			g_string_assign (line, words[i]);
		}
	}
	if (line->len > 0)
		g_ptr_array_add (lines, g_strdup (line->str));
	return lines;
}

/* Draws the subtitle above @bottom; returns where it begins. */
static gfloat
draw_subtitle (LrgCutsceneDirector *self,
               gfloat               w,
               gfloat               bottom,
               gfloat               size)
{
	g_autoptr(GPtrArray)  lines = NULL;
	g_autofree gchar     *said = NULL;
	const gchar          *speaker = NULL, *text = lrg_cutscene_director_get_subtitle (self, &speaker);
	gfloat                top, widest = 0.0f;
	guint                 i;

	if (text == NULL)
		return bottom;
	said = (speaker != NULL) ? g_strdup_printf ("%s: %s", speaker, text) : g_strdup (text);
	if (self->accessibility != NULL)
		size = floorf (size * CLAMP (lrg_accessibility_settings_get_subtitle_size (self->accessibility), 0.5f, 3.0f));
	lines = wrap (said, size, w * 0.8f);
	top = bottom - (gfloat) lines->len * size * 1.25f;
	for (i = 0; i < lines->len; i++)
		widest = MAX (widest, line_width (g_ptr_array_index (lines, i), size));
	if (self->accessibility != NULL && lrg_accessibility_settings_get_subtitle_background (self->accessibility))
		draw_box (w * 0.5f - widest * 0.5f - size * 0.4f, top - size * 0.2f, widest + size * 0.8f,
		          bottom - top + size * 0.2f, 0, 180);
	for (i = 0; i < lines->len; i++)
		draw_line (g_ptr_array_index (lines, i), w * 0.5f, top + (gfloat) i * size * 1.25f, size);
	return top - size * 0.5f;
}

static void
draw_choice (LrgCutsceneDirector *self,
             gfloat               w,
             gfloat               bottom,
             gfloat               size)
{
	const guint   n = self->choice->options->len;
	const gchar  *prompt = translate (self->choice->prompt);
	const gfloat  row = size * 1.6f;
	guint         i;

	if (prompt != NULL)
		draw_line (prompt, w * 0.5f, bottom - row * (gfloat) (n + 1), size);
	for (i = 0; i < n; i++)
	{
		const gchar      *action = NULL;
		const gchar      *words = lrg_cutscene_director_get_option (self, i, &action);
		const gfloat      top = bottom - row * (gfloat) (n - i);
		g_autofree gchar *label = NULL;
		gfloat            half;

		if (action != NULL)
			label = g_strdup_printf ("[%s] %s", action, words != NULL ? words : "");
		else
			label = g_strdup_printf ("%u. %s", i + 1, words != NULL ? words : "");
		half = line_width (label, size) * 0.5f + size * 0.6f;
		draw_box (w * 0.5f - half, top - size * 0.2f, half * 2.0f, size * 1.4f, 0, 150);
		draw_line (label, w * 0.5f, top, size);
	}
	if (self->choice_timed && self->choice->seconds > 0.0f)
		draw_box (w * 0.35f, bottom + size * 0.1f,
		          w * 0.3f * CLAMP (self->choice_left / self->choice->seconds, 0.0f, 1.0f), MAX (size * 0.12f, 2.0f),
		          255, 220);
}

void
lrg_cutscene_director_draw (LrgCutsceneDirector *self,
                            gint                 width,
                            gint                 height)
{
	const gfloat w = (gfloat) width, h = (gfloat) height;
	gfloat       x = 0.0f, y = 0.0f, size, bottom;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	if (lrg_cutscene_director_get_bars (self, width, height, &x, &y))
	{
		if (x > 0.0f)
		{
			draw_box (0.0f, 0.0f, x, h, 0, 255);
			draw_box (w - x, 0.0f, x, h, 0, 255);
		}
		if (y > 0.0f)
		{
			draw_box (0.0f, 0.0f, w, y, 0, 255);
			draw_box (0.0f, h - y, w, y, 0, 255);
		}
	}
	if (self->fade > 0.0f)
	{
		GrlRectangle rect;
		GrlColor     color;

		rect.x = rect.y = 0.0f;
		rect.width = w;
		rect.height = h;
		color.r = (guint8) lroundf (self->fade_rgb[0] * 255.0f);
		color.g = (guint8) lroundf (self->fade_rgb[1] * 255.0f);
		color.b = (guint8) lroundf (self->fade_rgb[2] * 255.0f);
		color.a = (guint8) lroundf (self->fade * 255.0f);
		grl_draw_rectangle_rec (&rect, &color);
	}

	size = floorf (MAX (h / 24.0f, 10.0f));
	bottom = h - MAX (y, h * 0.04f) - size * 0.5f;
	bottom = draw_subtitle (self, w, bottom, size);
	if (self->choice != NULL)
		draw_choice (self, w, bottom, size);
}

/* ==========================================================================
 * Dialogs and quests
 * ========================================================================== */

/* Plays @name if it is known; says why not. */
static guint
play_for_game (LrgCutsceneDirector *self,
               const gchar         *name)
{
	g_autoptr(GError) error = NULL;
	guint             id = lrg_cutscene_director_play_name (self, name, &error);

	if (error != NULL)
		g_warning ("LrgCutsceneDirector: %s", error->message);
	return id;
}

/* The watch of @runner, or NULL. */
static DialogWatch *
find_watch (LrgCutsceneDirector *self,
            LrgDialogRunner     *runner)
{
	guint i;

	for (i = 0; self->watched != NULL && i < self->watched->len; i++)
	{
		DialogWatch *w = g_ptr_array_index (self->watched, i);

		if (w->runner == runner)
			return w;
	}
	return NULL;
}

static void
on_dialog_node (LrgDialogRunner *runner,
                LrgDialogNode   *node,
                gpointer         user_data)
{
	DialogWatch                    *w = user_data;
	g_autoptr(LrgCutsceneDirector)  self = g_object_ref (w->director);
	const gchar                    *name = lrg_dialog_node_get_metadata_value (node, "cutscene");
	gboolean                        advance;
	guint                           id;

	w->waiting = 0;
	if (name == NULL)
		return;
	advance = g_strcmp0 (lrg_dialog_node_get_metadata_value (node, "cutscene-then"), "advance") == 0;
	id = play_for_game (self, name);
	w = find_watch (self, runner);   /* a handler may have ended it */
	if (w != NULL && advance)
		w->waiting = id;
}

static void
on_finished_dialog (LrgCutsceneDirector *self,
                    LrgCutscene         *cutscene,
                    guint                id,
                    LrgCutsceneEnd       reason,
                    gpointer             user_data)
{
	guint i;

	(void) cutscene;
	(void) reason;
	(void) user_data;
	for (i = 0; self->watched != NULL && i < self->watched->len; i++)
	{
		DialogWatch                *w = g_ptr_array_index (self->watched, i);
		g_autoptr(LrgDialogRunner)  runner = NULL;

		if (w->waiting == 0 || w->waiting != id)
			continue;
		w->waiting = 0;
		runner = g_object_ref (w->runner);
		if (lrg_dialog_runner_is_active (runner) && !lrg_dialog_runner_is_at_choice (runner))
			lrg_dialog_runner_advance (runner, NULL);
	}
}

void
lrg_cutscene_director_watch_dialog (LrgCutsceneDirector *self,
                                    LrgDialogRunner     *runner)
{
	DialogWatch *w;

	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (LRG_IS_DIALOG_RUNNER (runner));

	if (find_watch (self, runner) != NULL)
		return;
	if (self->watched->len == 0)
		g_signal_connect (self, "finished", G_CALLBACK (on_finished_dialog), NULL);
	w = g_new0 (DialogWatch, 1);
	w->director = self;
	w->runner = g_object_ref (runner);
	w->entered_id = g_signal_connect (runner, "node-entered", G_CALLBACK (on_dialog_node), w);
	g_ptr_array_add (self->watched, w);
}

gboolean
lrg_cutscene_director_unwatch_dialog (LrgCutsceneDirector *self,
                                      LrgDialogRunner     *runner)
{
	DialogWatch *w;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (LRG_IS_DIALOG_RUNNER (runner), FALSE);

	w = find_watch (self, runner);
	if (w == NULL)
		return FALSE;
	g_ptr_array_remove (self->watched, w);
	if (self->watched->len == 0)
		g_signal_handlers_disconnect_by_func (self, on_finished_dialog, NULL);
	return TRUE;
}

static void
quest_step (LrgCutsceneDirector *self,
            LrgQuestInstance    *quest,
            const gchar         *step)
{
	LrgQuestDef      *def = lrg_quest_instance_get_quest_def (quest);
	g_autofree gchar *name = NULL;

	if (def == NULL)
		return;
	name = g_strdup_printf ("quest:%s:%s", lrg_quest_def_get_id (def), step);
	if (g_hash_table_contains (self->registry, name))
		play_for_game (self, name);
}

static void
on_quest_started (LrgQuestLog      *log,
                  LrgQuestInstance *quest,
                  gpointer          user_data)
{
	(void) log;
	quest_step (LRG_CUTSCENE_DIRECTOR (user_data), quest, "started");
}

static void
on_quest_completed (LrgQuestLog      *log,
                    LrgQuestInstance *quest,
                    gpointer          user_data)
{
	(void) log;
	quest_step (LRG_CUTSCENE_DIRECTOR (user_data), quest, "completed");
}

static void
on_quest_failed (LrgQuestLog      *log,
                 LrgQuestInstance *quest,
                 gpointer          user_data)
{
	(void) log;
	quest_step (LRG_CUTSCENE_DIRECTOR (user_data), quest, "failed");
}

static void
on_objective (LrgQuestLog       *log,
              LrgQuestInstance  *quest,
              LrgQuestObjective *objective,
              gpointer           user_data)
{
	(void) log;
	if (objective != NULL && lrg_quest_objective_is_complete (objective))
		quest_step (LRG_CUTSCENE_DIRECTOR (user_data), quest, lrg_quest_objective_get_id (objective));
}

void
lrg_cutscene_director_watch_quests (LrgCutsceneDirector *self,
                                    LrgQuestLog         *log)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));
	g_return_if_fail (LRG_IS_QUEST_LOG (log));

	if (g_ptr_array_find (self->quest_logs, log, NULL))
		return;
	g_ptr_array_add (self->quest_logs, g_object_ref (log));
	g_signal_connect (log, "quest-started", G_CALLBACK (on_quest_started), self);
	g_signal_connect (log, "quest-completed", G_CALLBACK (on_quest_completed), self);
	g_signal_connect (log, "quest-failed", G_CALLBACK (on_quest_failed), self);
	g_signal_connect (log, "objective-updated", G_CALLBACK (on_objective), self);
}

gboolean
lrg_cutscene_director_unwatch_quests (LrgCutsceneDirector *self,
                                      LrgQuestLog         *log)
{
	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (LRG_IS_QUEST_LOG (log), FALSE);

	if (!g_ptr_array_find (self->quest_logs, log, NULL))
		return FALSE;
	g_signal_handlers_disconnect_by_data (log, self);
	g_ptr_array_remove (self->quest_logs, log);
	return TRUE;
}

/* ==========================================================================
 * Save games and other machines
 * ========================================================================== */

static void
swap_all (LrgCutsceneDirector *self,
          gboolean             to_game)
{
	const gboolean mine = step_begin (self);
	guint          i;

	for (i = 0; i < self->actors->len; i++)
		_lrg_cutscene_actor_swap (g_ptr_array_index (self->actors, i), to_game);
	_lrg_loans_swap (self->frozen);
	_lrg_loans_swap (self->input_loans);
	_lrg_loans_swap (self->hud_loans);
	if (self->scaled && self->world != NULL)
		lrg_world3d_set_time_scale (self->world, to_game ? self->scale_before : self->scale_set);
	step_end (self, mine);
}

void
lrg_cutscene_director_begin_save (LrgCutsceneDirector *self)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	if (self->saving++ > 0 || !is_playing (self))
		return;
	self->swapped = TRUE;
	swap_all (self, TRUE);
}

void
lrg_cutscene_director_end_save (LrgCutsceneDirector *self)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	if (self->saving == 0 || --self->saving > 0 || !self->swapped)
		return;
	self->swapped = FALSE;
	g_object_ref (self);
	swap_all (self, FALSE);
	if (self->state == LRG_CUTSCENE_STATE_PLAYING)
		stay (self);
	g_object_unref (self);
}

static GVariant *
place_to_variant (const gfloat *p,
                  const gfloat *q)
{
	return g_variant_new ("(ddddddd)", (gdouble) p[0], (gdouble) p[1], (gdouble) p[2], (gdouble) q[0],
	                      (gdouble) q[1], (gdouble) q[2], (gdouble) q[3]);
}

/* What orders and the game made of the stage: nobody can tell from the clock. */
static GVariant *
stage_to_variant (LrgCutsceneDirector *self)
{
	/* A fade for a skip is not carried on without the skip */
	const gfloat    target = self->skipping ? 0.0f : self->fade_target;
	GVariantBuilder b;

	g_variant_builder_init (&b, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add (&b, "{sv}", "control", g_variant_new_uint32 ((guint32) self->control));
	g_variant_builder_add (&b, "{sv}", "control-left", g_variant_new_double ((gdouble) self->control_left));
	g_variant_builder_add (&b, "{sv}", "hud", g_variant_new_boolean (self->hud_wanted));
	g_variant_builder_add (&b, "{sv}", "fade",
	                       g_variant_new ("(dddddd)", (gdouble) self->fade, (gdouble) target,
	                                      (gdouble) self->fade_speed, (gdouble) self->fade_rgb[0],
	                                      (gdouble) self->fade_rgb[1], (gdouble) self->fade_rgb[2]));
	g_variant_builder_add (&b, "{sv}", "bars",
	                       g_variant_new ("(dddd)", (gdouble) self->bars, (gdouble) self->bars_target,
	                                      (gdouble) self->bars_speed, (gdouble) self->bars_aspect));
	if (self->scaled)
		g_variant_builder_add (&b, "{sv}", "time-scale", g_variant_new_double ((gdouble) self->scale_set));
	return g_variant_builder_end (&b);
}

/* What the sync and the save game have in common, all but the name. */
static void
write_state (LrgCutsceneDirector *self,
             GVariantBuilder     *b)
{
	GVariantBuilder cast;
	guint           i;

	g_variant_builder_add (b, "{sv}", "time", g_variant_new_double (self->clock));
	g_variant_builder_add (b, "{sv}", "gathering",
	                       g_variant_new_boolean (self->state == LRG_CUTSCENE_STATE_GATHERING));
	g_variant_builder_add (b, "{sv}", "gathered", g_variant_new_double ((gdouble) self->gathered));
	g_variant_builder_add (b, "{sv}", "paused", g_variant_new_boolean (self->paused));
	if (self->anchored)
		g_variant_builder_add (b, "{sv}", "anchor",
		                       place_to_variant (self->anchor_position, self->anchor_rotation));
	if (self->choice != NULL)
	{
		g_variant_builder_add (b, "{sv}", "choice", g_variant_new_string (self->choice->id));
		g_variant_builder_add (b, "{sv}", "choice-left", g_variant_new_double (self->choice_timed ? (gdouble) MAX (self->choice_left, 0.0f) : -1.0));
	}
	g_variant_builder_init (&cast, G_VARIANT_TYPE_VARDICT);
	for (i = 0; i < self->bound->len; i++)
	{
		const gchar      *binding = g_ptr_array_index (self->bound, i);
		LrgEntity3D      *e = lrg_sequence_player_resolve_binding (self->player, binding);
		LrgCutsceneActor *a = (e != NULL) ? find_actor (self, e) : NULL;

		if (e != NULL && (a == NULL || !a->spawned))
			g_variant_builder_add (&cast, "{sv}", binding, g_variant_new_string (lrg_entity3d_ensure_guid (e)));
	}
	g_variant_builder_add (b, "{sv}", "cast", g_variant_builder_end (&cast));
	g_variant_builder_add (b, "{sv}", "stage", stage_to_variant (self));
}

GVariant *
lrg_cutscene_director_get_sync (LrgCutsceneDirector *self)
{
	GVariantBuilder b;
	const gchar    *name;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), NULL);

	g_variant_builder_init (&b, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add (&b, "{sv}", "version", g_variant_new_uint32 (STATE_VERSION));
	name = is_playing (self) ? registered_name (self, self->cutscene) : NULL;
	if (name == NULL && is_playing (self))
		name = lrg_cutscene_get_name (self->cutscene);
	if (is_playing (self) && name == NULL)
		g_message ("LrgCutsceneDirector: a cutscene without a name cannot be sent");
	if (name != NULL)
	{
		g_variant_builder_add (&b, "{sv}", "cutscene", g_variant_new_string (name));
		g_variant_builder_add (&b, "{sv}", "id", g_variant_new_uint32 (self->id));
		write_state (self, &b);
	}
	return g_variant_ref_sink (g_variant_builder_end (&b));
}

/* By what @cutscene is found again after loading, or NULL. */
static const gchar *
saved_name (LrgCutsceneDirector *self,
            LrgCutscene         *cutscene)
{
	const gchar *name = registered_name (self, cutscene);

	if (name != NULL)
		return name;
	name = _lrg_cutscene_get_path (cutscene);
	if (name == NULL)
		name = lrg_cutscene_get_name (cutscene);
	if (name != NULL)
		g_message ("LrgCutsceneDirector: '%s' is not registered: the save game only knows it by that", name);
	else
		g_message ("LrgCutsceneDirector: a cutscene without a name cannot be saved");
	return name;
}

/* The running cutscene and those that wait, for a save game.
 * Returns: (transfer full) */
static GVariant *
get_saved (LrgCutsceneDirector *self)
{
	GVariantBuilder  b, list;
	const gchar     *name;
	guint            i;

	g_variant_builder_init (&b, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add (&b, "{sv}", "version", g_variant_new_uint32 (STATE_VERSION));
	name = (is_playing (self) && self->root != NULL) ? saved_name (self, self->root) : NULL;
	if (name != NULL)
	{
		g_variant_builder_add (&b, "{sv}", "cutscene", g_variant_new_string (name));
		if (self->trail->len > 0)
			g_variant_builder_add (&b, "{sv}", "branches",
			                       g_variant_new_strv ((const gchar * const *) self->trail->pdata, (gssize) self->trail->len));
		write_state (self, &b);
	}
	g_variant_builder_init (&list, G_VARIANT_TYPE ("aa{sv}"));
	for (i = 0; i < self->queue->len; i++)
	{
		const Pending *p = g_ptr_array_index (self->queue, i);

		name = saved_name (self, p->cutscene);
		if (name == NULL)
			continue;
		g_variant_builder_open (&list, G_VARIANT_TYPE_VARDICT);
		g_variant_builder_add (&list, "{sv}", "cutscene", g_variant_new_string (name));
		if (p->anchored)
			g_variant_builder_add (&list, "{sv}", "anchor", place_to_variant (p->position, p->rotation));
		g_variant_builder_close (&list);
	}
	g_variant_builder_add (&b, "{sv}", "queue", g_variant_builder_end (&list));
	return g_variant_ref_sink (g_variant_builder_end (&b));
}

/* An anchor that was sent; FALSE for one that is no place. */
static gboolean
read_anchor (GVariant *sync,
             Pending  *what)
{
	gdouble a[7];
	gfloat  len = 0.0f;
	guint   i;

	if (!g_variant_lookup (sync, "anchor", "(ddddddd)", &a[0], &a[1], &a[2], &a[3], &a[4], &a[5], &a[6]))
		return TRUE;
	for (i = 0; i < 7; i++)
	{
		if (!isfinite (a[i]) || fabs (a[i]) > (i < 3 ? 1e9 : 2.0))
			return FALSE;
	}
	for (i = 0; i < 3; i++)
		what->position[i] = (gfloat) a[i];
	for (i = 0; i < 4; i++)
	{
		what->rotation[i] = (gfloat) a[3 + i];
		len += what->rotation[i] * what->rotation[i];
	}
	if (len < 0.25f)
		return FALSE;
	for (i = 0; i < 4; i++)
		what->rotation[i] /= sqrtf (len);
	what->anchored = TRUE;
	return TRUE;
}

static void
state_clear (State *st)
{
	g_clear_pointer (&st->cast, g_variant_unref);
	g_clear_pointer (&st->stage, g_variant_unref);
}

G_DEFINE_AUTO_CLEANUP_CLEAR_FUNC (State, state_clear)

/* It may come from anywhere; FALSE when it makes no sense. */
static gboolean
read_state (GVariant *from,
            State    *st)
{
	g_autoptr(GVariant) name = NULL;
	guint32             version = STATE_VERSION;

	memset (st, 0, sizeof *st);
	st->left = -1.0;
	if (!g_variant_is_of_type (from, G_VARIANT_TYPE_VARDICT) || !g_variant_is_normal_form (from))
		return FALSE;
	g_variant_lookup (from, "version", "u", &version);
	if (version > STATE_VERSION)
		return FALSE;
	name = g_variant_lookup_value (from, "cutscene", NULL);
	if (name == NULL)
		return TRUE;   /* nothing plays there */
	if (!g_variant_lookup (from, "cutscene", "&s", &st->name) || !g_variant_lookup (from, "time", "d", &st->time) ||
	    !isfinite (st->time) || st->time < 0.0 || !read_anchor (from, &st->place))
		return FALSE;
	st->told = g_variant_lookup (from, "gathering", "b", &st->gathering);
	g_variant_lookup (from, "gathered", "d", &st->gathered);
	if (!isfinite (st->gathered) || st->gathered < 0.0)
		st->gathered = 0.0;
	g_variant_lookup (from, "paused", "b", &st->paused);
	g_variant_lookup (from, "choice", "&s", &st->choice);
	g_variant_lookup (from, "choice-left", "d", &st->left);
	st->cast = g_variant_lookup_value (from, "cast", G_VARIANT_TYPE_VARDICT);
	st->stage = g_variant_lookup_value (from, "stage", G_VARIANT_TYPE_VARDICT);
	return TRUE;
}

/* Puts the stage as it was there. */
static void
apply_stage (LrgCutsceneDirector *self,
             GVariant            *stage)
{
	LrgEntity3D *player = lrg_cutscene_director_get_role (self, "player");
	gdouble      d[6], left = -1.0;
	guint32      control = 0;
	gboolean     hud = FALSE;
	const guint  serial = self->serial;
	guint        i;

	if (g_variant_lookup (stage, "fade", "(dddddd)", &d[0], &d[1], &d[2], &d[3], &d[4], &d[5]) && isfinite (d[2]))
	{
		self->fade = (gfloat) (isfinite (d[0]) ? CLAMP (d[0], 0.0, 1.0) : 0.0);
		self->fade_target = (gfloat) (isfinite (d[1]) ? CLAMP (d[1], 0.0, 1.0) : 0.0);
		self->fade_speed = (gfloat) MAX (d[2], 0.0);
		for (i = 0; i < 3; i++)
			self->fade_rgb[i] = (gfloat) (isfinite (d[3 + i]) ? CLAMP (d[3 + i], 0.0, 1.0) : 0.0);
	}
	if (g_variant_lookup (stage, "bars", "(dddd)", &d[0], &d[1], &d[2], &d[3]) && isfinite (d[0]) && isfinite (d[1]) &&
	    isfinite (d[2]) && isfinite (d[3]) && d[3] > 0.0)
	{
		self->bars = (gfloat) CLAMP (d[0], 0.0, 1.0);
		self->bars_target = (gfloat) CLAMP (d[1], 0.0, 1.0);
		self->bars_speed = (gfloat) MAX (d[2], 0.0);
		self->bars_aspect = (gfloat) CLAMP (d[3], 0.01, 100.0);
	}
	if (g_variant_lookup (stage, "time-scale", "d", &d[0]) && isfinite (d[0]) && d[0] >= 0.0)
		set_time_scale (self, (gfloat) MIN (d[0], 100.0));
	g_variant_lookup (stage, "hud", "b", &hud);
	self->hud_wanted = hud;
	update_hud (self);
	if (!goes_on (self, serial) || self->state != LRG_CUTSCENE_STATE_PLAYING)
		return;

	g_variant_lookup (stage, "control", "u", &control);
	g_variant_lookup (stage, "control-left", "d", &left);
	control &= LRG_CUTSCENE_CONTROL_CAMERA | LRG_CUTSCENE_CONTROL_MOVE;
	if (control == 0)
		return;
	/* The player is where the game says, not where the sequence has them */
	if ((control & LRG_CUTSCENE_CONTROL_MOVE) != 0 && player != NULL && find_actor (self, player) != NULL)
	{
		const gboolean mine = step_begin (self);

		let_go (self, find_actor (self, player), LRG_CUTSCENE_HANDBACK_RESTORE);
		self->control = LRG_CUTSCENE_CONTROL_MOVE;
		step_end (self, mine);
		if (!goes_on (self, serial))
			return;
	}
	lrg_cutscene_director_set_control (self, (LrgCutsceneControl) control, 0.0f);
	self->control_blend = 0.5f;
	if (isfinite (left) && left >= 0.0)
		self->control_left = (gfloat) left;
}

/* Makes the question here the one there, which has @st->left to answer. */
static void
match_choice (LrgCutsceneDirector *self,
              const State         *st)
{
	const guint serial = self->serial;

	if (g_strcmp0 (self->choice != NULL ? self->choice->id : NULL, st->choice) != 0)
	{
		withdraw_choice (self);
		if (!goes_on (self, serial))
			return;
		if (_lrg_cutscene_get_choice (self->cutscene, st->choice) != NULL)
			open_choice (self, st->choice);
	}
	if (goes_on (self, serial) && self->choice != NULL && self->choice_timed && isfinite (st->left) && st->left >= 0.0 &&
	    fabs (st->left - (gdouble) self->choice_left) > SYNC_TOLERANCE)
		self->choice_left = (gfloat) MIN (st->left, (gdouble) self->choice->seconds);
}

/* Where the clock of the other one is, @lag seconds after it was at @time.
 * Nobody can tell what was answered since. */
static gdouble
time_there (LrgCutsceneDirector *self,
            gdouble              time,
            gdouble              lag)
{
	const gdouble length = (gdouble) length_of (self);

	time = MIN (time, length);
	if (lrg_sequence_player_get_play_mode (self->player) == LRG_SEQUENCE_PLAY_LOOP && length > 0.0)
		return fmod (time + lag, length);
	return next_hold (self, time, MIN (time + lag, length));
}

/* The clock goes to @target.  What is on the way forward is passed; what is
 * passed again after going back was heard already. */
static void
jump_to (LrgCutsceneDirector *self,
         gdouble              target)
{
	const guint   serial = self->serial;
	const gdouble length = (gdouble) length_of (self);
	gdouble       way = target - self->clock;

	if (lrg_sequence_player_get_play_mode (self->player) == LRG_SEQUENCE_PLAY_LOOP && length > 0.0)
		way -= length * floor (way / length + 0.5);   /* the short way round */
	if (way > 0.0 && target >= self->clock)
		move_on_to (self, target, TRUE);
	else if (way > 0.0)
		move_round (self, (gfloat) way);
	else
	{
		const gboolean mine = step_begin (self);

		self->mute_left = MAX (self->mute_left, 0.0) - way;
		self->mute_asks = FALSE;
		self->clock = self->step_from = target;
		lrg_sequence_player_set_time (self->player, (gfloat) target);
		blend_actors (self);
		step_end (self, mine);
	}
	if (goes_on (self, serial))
	{
		settle_rigs (self);
		flag_cut (self);
	}
	dispatch (self);
}

/* Follows the other machine in the cutscene that runs here, too. */
static void
follow (LrgCutsceneDirector *self,
        const State         *st,
        gdouble              lag)
{
	const guint serial = self->serial;
	gdouble     target;
	gboolean    jump;

	if (st->gathering)
	{
		/* Whoever is ready here waits for those who are not there */
		if (self->choice != NULL)
			withdraw_choice (self);
		if (goes_on (self, serial) && self->state == LRG_CUTSCENE_STATE_PLAYING && self->clock > SYNC_TOLERANCE)
			jump_to (self, 0.0);
		if (goes_on (self, serial))
			self->held = (gfloat) MAX ((gdouble) self->s->walk_timeout - st->gathered - lag, 0.0);
		return;
	}
	if (self->state == LRG_CUTSCENE_STATE_GATHERING)
	{
		/* It has begun there */
		end_gathering (self);
		dispatch (self);
	}
	if (!goes_on (self, serial) || self->state != LRG_CUTSCENE_STATE_PLAYING)
		return;
	self->held = 0.0f;

	target = time_there (self, st->time, lag);
	jump = fabs (target - self->clock) > SYNC_TOLERANCE;
	if (lrg_sequence_player_get_play_mode (self->player) == LRG_SEQUENCE_PLAY_LOOP)
		jump = jump && (gdouble) length_of (self) - fabs (target - self->clock) > SYNC_TOLERANCE;
	/* It was answered there, and went on; or it is not asked yet */
	if (st->choice == NULL && self->choice != NULL &&
	    ((self->choice->hold && st->time > self->clock + 1e-3) || (jump && target < self->clock)))
		withdraw_choice (self);
	if (goes_on (self, serial) && jump)
		jump_to (self, target);
	if (st->choice != NULL && goes_on (self, serial) && (jump || self->choice != NULL))
		match_choice (self, st);
}

/* The cutscene @name of another machine: one that is registered here, or
 * what an option of one leads to.  Never just any file. */
static LrgCutscene *
load_known (LrgCutsceneDirector *self,
            const gchar         *name)
{
	LrgCutscene    *c = g_hash_table_lookup (self->registry, name);
	GHashTableIter  iter;
	gpointer        value;

	if (c != NULL)
		return g_object_ref (c);
	g_hash_table_iter_init (&iter, self->registry);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		if (g_str_has_suffix (name, ".rseq") && _lrg_cutscene_has_target (value, name))
			return load_target (self, value, name, TRUE, NULL);
	}
	return NULL;
}

/* Starts @cutscene where @st says it is.  @saved: this game was there
 * itself; else its events at that very moment are still to come when it is
 * the first one.  FALSE when it does not play. */
static gboolean
enter (LrgCutsceneDirector *self,
       LrgCutscene         *cutscene,
       const State         *st,
       gdouble              lag,
       gboolean             saved)
{
	Pending  what = st->place;
	Entry    entry;
	guint    serial;
	gdouble  target;

	what.cutscene = cutscene;
	what.id = new_id (self);
	memset (&entry, 0, sizeof entry);
	entry.time = st->gathering ? 0.0 : MIN (st->time, (gdouble) lrg_sequence_get_length (lrg_cutscene_get_sequence (cutscene)));
	entry.cast = st->cast;
	entry.walk = st->gathering || !st->told;
	entry.silent = !st->gathering && (saved || entry.time > 0.0);
	serial = self->serial + 1;
	if (!start (self, &what, &entry))
		return FALSE;
	if (!goes_on (self, serial))
		return TRUE;

	if (st->stage != NULL)
		apply_stage (self, st->stage);
	if (st->gathering)
	{
		if (!goes_on (self, serial))
			return TRUE;
		if (self->state == LRG_CUTSCENE_STATE_GATHERING)
			self->gathered = (gfloat) MIN (st->gathered, 1e6);
		if (!saved)
			self->held = (gfloat) MAX ((gdouble) self->s->walk_timeout - st->gathered - lag, 0.0);
	}
	else if (goes_on (self, serial) && self->state == LRG_CUTSCENE_STATE_PLAYING && lag > 0.0)
	{
		target = time_there (self, entry.time, lag);
		if (target != self->clock)
			jump_to (self, target);
	}
	if (st->choice != NULL && goes_on (self, serial))
		match_choice (self, st);
	if (goes_on (self, serial))
		self->paused = st->paused;
	return TRUE;
}

static gboolean
apply_state (LrgCutsceneDirector *self,
             GVariant            *sync,
             gdouble              lag)
{
	g_autoptr(LrgCutscene) cutscene = NULL;
	g_auto(State)          st = { 0 };

	if (self->setting || self->loading > 0 || !read_state (sync, &st))
		return FALSE;
	if (st.name == NULL)
	{
		lrg_cutscene_director_stop (self);
		return TRUE;
	}
	if (st.paused || st.choice != NULL || !isfinite (lag) || lag < 0.0)
		lag = 0.0;

	if (is_playing (self) && (g_hash_table_lookup (self->registry, st.name) == self->cutscene ||
	                          g_strcmp0 (lrg_cutscene_get_name (self->cutscene), st.name) == 0))
	{
		const guint serial = self->serial;

		follow (self, &st, lag);
		if (goes_on (self, serial))
			self->paused = st.paused;
		return TRUE;
	}

	cutscene = load_known (self, st.name);
	if (cutscene == NULL || self->world == NULL || lrg_cutscene_get_sequence (cutscene) == NULL)
		return FALSE;
	finish (self, LRG_CUTSCENE_END_INTERRUPTED);
	if (is_playing (self))
		return FALSE;   /* a handler had other plans */
	if (!enter (self, cutscene, &st, lag, FALSE))
		return FALSE;
	if (is_playing (self) && self->cutscene == cutscene)
		self->shared = TRUE;
	return TRUE;
}

gboolean
lrg_cutscene_director_apply_sync (LrgCutsceneDirector *self,
                                  GVariant            *sync,
                                  gfloat               lag)
{
	gboolean ok;

	g_return_val_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self), FALSE);
	g_return_val_if_fail (sync != NULL, FALSE);

	g_object_ref (self);
	ok = apply_state (self, sync, (gdouble) lag);
	g_object_unref (self);
	return ok;
}

/* ==========================================================================
 * Save games
 * ========================================================================== */

/* Ends everything at once, for another game to take its place.  @over: that
 * one is there already, so nothing is put where this one had it. */
static void
leave_game (LrgCutsceneDirector *self,
            gboolean             over)
{
	const gboolean leaving = self->leaving;

	g_ptr_array_set_size (self->queue, 0);
	self->overtaken = over;
	if (self->setting)
	{
		self->want_stop = TRUE;   /* whoever is at work does it */
		self->overtaken = TRUE;
		return;
	}
	self->leaving = TRUE;
	finish (self, LRG_CUTSCENE_END_STOPPED);
	self->leaving = leaving;
	self->overtaken = FALSE;
	self->state = LRG_CUTSCENE_STATE_IDLE;
	self->from_fixed = FALSE;
	self->follows = FALSE;
	hide_output (self);
	release_renderer (self);
	g_ptr_array_set_size (self->after, 0);
	self->fade = self->fade_target = 0.0f;
	self->bars = self->bars_target = 0.0f;
}

/* A cutscene of a save game: registered, or a file. */
static LrgCutscene *
load_saved (LrgCutsceneDirector *self,
            const gchar         *name,
            GVariant            *from)
{
	LrgCutscene       *c = load_known (self, name);
	g_autofree gchar **trail = NULL;
	guint              i;

	if (c == NULL)
		c = lrg_cutscene_new_from_file (name, NULL);
	g_variant_lookup (from, "branches", "^a&s", &trail);
	for (i = 0; c != NULL && trail != NULL && trail[i] != NULL; i++)
	{
		LrgCutscene *next = load_target (self, c, trail[i], registered_name (self, c) != NULL, NULL);

		g_object_unref (c);
		c = next;
	}
	return c;
}

/* What waited, waits again. */
static void
load_queue (LrgCutsceneDirector *self,
            GVariant            *saved)
{
	g_autoptr(GVariant) list = g_variant_lookup_value (saved, "queue", G_VARIANT_TYPE ("aa{sv}"));
	gsize               i;

	for (i = 0; list != NULL && i < g_variant_n_children (list); i++)
	{
		g_autoptr(GVariant)     one = g_variant_get_child_value (list, i);
		g_autoptr(LrgCutscene)  c = NULL;
		const gchar            *name = NULL;
		Pending                *what = g_new0 (Pending, 1);

		if (g_variant_lookup (one, "cutscene", "&s", &name) && read_anchor (one, what))
			c = load_saved (self, name, one);
		if (c == NULL || lrg_cutscene_get_sequence (c) == NULL)
		{
			g_message ("LrgCutsceneDirector: the waiting cutscene '%s' is not known any more", name != NULL ? name : "");
			g_free (what);
			continue;
		}
		what->cutscene = g_steal_pointer (&c);
		what->id = new_id (self);
		g_ptr_array_add (self->queue, what);
	}
}

/* Enters what the save game had, once everything is loaded. */
static void
apply_loaded (LrgCutsceneDirector *self)
{
	g_autoptr(GVariant)     saved = NULL;
	g_autoptr(LrgCutscene)  cutscene = NULL;
	g_auto(State)           st = { 0 };
	g_autofree gchar      **trail = NULL;
	gboolean                ok;
	guint                   i;

	if (self->loaded == NULL || self->loading > 0 || self->setting)
		return;
	saved = g_steal_pointer (&self->loaded);
	leave_game (self, TRUE);
	ok = read_state (saved, &st);
	if (ok)
		load_queue (self, saved);
	if (ok && st.name != NULL)
	{
		/* It goes first, whoever waits */
		cutscene = load_saved (self, st.name, saved);
		ok = cutscene != NULL && self->world != NULL && lrg_cutscene_get_sequence (cutscene) != NULL &&
		     enter (self, cutscene, &st, 0.0, TRUE);
		if (ok && is_playing (self) && self->cutscene == cutscene &&
		    g_variant_lookup (saved, "branches", "^a&s", &trail))
		{
			/* The way it got here, for the next save */
			g_autoptr(LrgCutscene) root = g_hash_table_lookup (self->registry, st.name) != NULL
				? g_object_ref (g_hash_table_lookup (self->registry, st.name))
				: lrg_cutscene_new_from_file (st.name, NULL);

			if (root != NULL)
			{
				g_set_object (&self->root, root);
				self->shared = registered_name (self, root) != NULL;
				for (i = 0; trail[i] != NULL; i++)
					g_ptr_array_add (self->trail, g_strdup (trail[i]));
			}
		}
	}
	/* A cutscene this version does not have is over, and no reason to
	 * refuse the save */
	if (!ok)
		g_message ("LrgCutsceneDirector: the saved cutscene is not known any more");
}

void
lrg_cutscene_director_begin_load (LrgCutsceneDirector *self)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	g_object_ref (self);
	if (self->loading++ == 0)
	{
		g_clear_pointer (&self->loaded, g_variant_unref);
		leave_game (self, FALSE);
	}
	g_object_unref (self);
}

void
lrg_cutscene_director_end_load (LrgCutsceneDirector *self)
{
	g_return_if_fail (LRG_IS_CUTSCENE_DIRECTOR (self));

	if (self->loading == 0 || --self->loading > 0)
		return;
	g_object_ref (self);
	apply_loaded (self);
	g_object_unref (self);
}

static const gchar *
director_get_save_id (LrgSaveable *saveable)
{
	(void) saveable;
	return "cutscene-director";
}

static gboolean
director_save (LrgSaveable     *saveable,
               LrgSaveContext  *context,
               GError         **error)
{
	g_autoptr(GVariant) saved = get_saved (LRG_CUTSCENE_DIRECTOR (saveable));
	g_autofree gchar   *text = g_variant_print (saved, TRUE);

	(void) error;
	lrg_save_context_write_string (context, "cutscene", text);
	return TRUE;
}

static gboolean
director_load (LrgSaveable     *saveable,
               LrgSaveContext  *context,
               GError         **error)
{
	LrgCutsceneDirector *self = LRG_CUTSCENE_DIRECTOR (saveable);
	const gchar         *text = lrg_save_context_read_string (context, "cutscene", NULL);
	g_autoptr(GError)    local = NULL;
	GVariant            *saved = NULL;

	/* One without it, or with nonsense, is a game in which nothing plays:
	 * no reason to refuse the rest of it */
	(void) error;
	if (text != NULL)
		saved = g_variant_parse (G_VARIANT_TYPE_VARDICT, text, NULL, NULL, &local);
	if (local != NULL)
		g_message ("LrgCutsceneDirector: the saved cutscene cannot be read: %s", local->message);
	if (saved == NULL)
		saved = g_variant_ref_sink (g_variant_new_parsed ("@a{sv} {}"));
	g_clear_pointer (&self->loaded, g_variant_unref);
	self->loaded = saved;
	g_object_ref (self);
	if (self->setting && self->loading == 0)
		leave_game (self, TRUE);
	apply_loaded (self);   /* now, or at end_load() */
	g_object_unref (self);
	return TRUE;
}

static void
director_begin_save (LrgSaveable *saveable)
{
	lrg_cutscene_director_begin_save (LRG_CUTSCENE_DIRECTOR (saveable));
}

static void
director_end_save (LrgSaveable *saveable)
{
	lrg_cutscene_director_end_save (LRG_CUTSCENE_DIRECTOR (saveable));
}

static void
director_begin_load (LrgSaveable *saveable)
{
	lrg_cutscene_director_begin_load (LRG_CUTSCENE_DIRECTOR (saveable));
}

static void
director_end_load (LrgSaveable *saveable)
{
	lrg_cutscene_director_end_load (LRG_CUTSCENE_DIRECTOR (saveable));
}

static void
lrg_cutscene_director_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = director_get_save_id;
	iface->save = director_save;
	iface->load = director_load;
	iface->begin_save = director_begin_save;
	iface->end_save = director_end_save;
	iface->begin_load = director_begin_load;
	iface->end_load = director_end_load;
}
