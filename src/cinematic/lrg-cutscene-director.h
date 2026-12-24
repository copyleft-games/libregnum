/* lrg-cutscene-director.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCutsceneDirector: plays an #LrgCutscene in the world the player is
 * standing in, while the game goes on.
 *
 * A game makes one per #LrgWorld3D, calls lrg_cutscene_director_update()
 * once per frame before lrg_world3d_step(), and draws through the world's
 * active camera or lrg_cutscene_director_get_shot().  From the frame of
 * lrg_cutscene_director_play() on, the sequence moves the real entities
 * and the view; everything it does not name (traffic, weather, physics,
 * other characters) carries on.  At the end, however it ends, the actors'
 * AI, physics, animation, the player's controls, the HUD and the camera
 * are given back as they were.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-sequence-player.h"
#include "../audio/lrg-audio-mixer.h"
#include "../accessibility/lrg-accessibility-settings.h"
#include "../dialog/lrg-dialog-runner.h"
#include "../graphics/lrg-camera3d.h"
#include "../quest/lrg-quest-log.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "lrg-camera-shot.h"
#include "../level/lrg-level-stream.h"
#include "lrg-cutscene.h"

G_BEGIN_DECLS

/**
 * LrgCutsceneState:
 * @LRG_CUTSCENE_STATE_IDLE: no cutscene
 * @LRG_CUTSCENE_STATE_GATHERING: actors walk to their marks; the gameplay
 *   camera still shows the world
 * @LRG_CUTSCENE_STATE_PLAYING: the sequence plays
 * @LRG_CUTSCENE_STATE_RETURNING: the game has everything back, and the view
 *   blends to its camera
 *
 * What an #LrgCutsceneDirector is doing.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_CUTSCENE_STATE_IDLE,
	LRG_CUTSCENE_STATE_GATHERING,
	LRG_CUTSCENE_STATE_PLAYING,
	LRG_CUTSCENE_STATE_RETURNING
} LrgCutsceneState;

/**
 * lrg_cutscene_state_get_type:
 *
 * Returns: the #GType of #LrgCutsceneState
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_cutscene_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CUTSCENE_STATE (lrg_cutscene_state_get_type ())

/**
 * LrgCutsceneEnd:
 * @LRG_CUTSCENE_END_FINISHED: it played to its end
 * @LRG_CUTSCENE_END_SKIPPED: the player skipped it; every event of the game
 *   was still emitted once
 * @LRG_CUTSCENE_END_STOPPED: the game stopped it
 * @LRG_CUTSCENE_END_INTERRUPTED: a more important one took over
 * @LRG_CUTSCENE_END_LOST: the world, or a required actor, went away
 *
 * Why a cutscene ended.  After the last three, events that had not come yet
 * were not emitted.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_CUTSCENE_END_FINISHED,
	LRG_CUTSCENE_END_SKIPPED,
	LRG_CUTSCENE_END_STOPPED,
	LRG_CUTSCENE_END_INTERRUPTED,
	LRG_CUTSCENE_END_LOST
} LrgCutsceneEnd;

/**
 * lrg_cutscene_end_get_type:
 *
 * Returns: the #GType of #LrgCutsceneEnd
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_cutscene_end_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CUTSCENE_END (lrg_cutscene_end_get_type ())

/**
 * LrgCutsceneControl:
 * @LRG_CUTSCENE_CONTROL_NONE: the player watches
 * @LRG_CUTSCENE_CONTROL_CAMERA: the gameplay camera shows the scene
 * @LRG_CUTSCENE_CONTROL_MOVE: the "player" role is the game's again
 *
 * What the player may do while a cutscene goes on.
 *
 * Since: 0.34
 */
typedef enum /*< flags >*/
{
	LRG_CUTSCENE_CONTROL_NONE   = 0,
	LRG_CUTSCENE_CONTROL_CAMERA = 1 << 0,
	LRG_CUTSCENE_CONTROL_MOVE   = 1 << 1
} LrgCutsceneControl;

/**
 * lrg_cutscene_control_get_type:
 *
 * Returns: the #GType of #LrgCutsceneControl
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_cutscene_control_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CUTSCENE_CONTROL (lrg_cutscene_control_get_type ())

#define LRG_TYPE_CUTSCENE_DIRECTOR (lrg_cutscene_director_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCutsceneDirector, lrg_cutscene_director, LRG, CUTSCENE_DIRECTOR, GObject)

/**
 * LrgCutsceneCameraFunc:
 * @self: the director
 * @width: width of the picture in pixels
 * @height: height of the picture in pixels
 * @out: (out caller-allocates): the gameplay camera's shot now
 * @user_data: data given to lrg_cutscene_director_set_gameplay_camera_func()
 *
 * Tells the director where the gameplay camera is.  lrg_camera_shot_init()
 * was called on @out already.
 *
 * Returns: %FALSE when there is none now
 *
 * Since: 0.34
 */
typedef gboolean (*LrgCutsceneCameraFunc) (LrgCutsceneDirector *self,
                                           gint                 width,
                                           gint                 height,
                                           LrgCameraShot       *out,
                                           gpointer             user_data);

/**
 * lrg_cutscene_director_new:
 * @world: (nullable): the world to play in (held weakly)
 *
 * The first director of a world is also the one
 * lrg_cutscene_director_get_for_world() finds.
 *
 * Returns: (transfer full): a new #LrgCutsceneDirector
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutsceneDirector * lrg_cutscene_director_new (LrgWorld3D *world);

/**
 * lrg_cutscene_director_get_for_world:
 * @world: a world
 *
 * The world's director, for components and scripts that only know the
 * world.
 *
 * Returns: (transfer none) (nullable): the director
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutsceneDirector * lrg_cutscene_director_get_for_world (LrgWorld3D *world);

/**
 * lrg_cutscene_director_get_world:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: (transfer none) (nullable): the world
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3D * lrg_cutscene_director_get_world (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_set_world:
 * @self: an #LrgCutsceneDirector
 * @world: (nullable): the world to play in from now on
 *
 * For a level change that makes a new world.  A running cutscene ends with
 * %LRG_CUTSCENE_END_LOST after giving everything back, and queued ones are
 * dropped.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_world (LrgCutsceneDirector *self,
                                      LrgWorld3D          *world);

/**
 * lrg_cutscene_director_get_player:
 * @self: an #LrgCutsceneDirector
 *
 * The player emits its signals while the sequence moves the actors.  In
 * their handlers lrg_cutscene_director_stop(), a skip and playing something
 * more important take effect when the player is done with this step; the
 * director's own signals have no such limits.
 *
 * Returns: (transfer none): the sequence player, to register clips and
 *   sub-sequences with, or to hear of its sounds.  Leave the playhead to
 *   the director.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSequencePlayer * lrg_cutscene_director_get_player (LrgCutsceneDirector *self);

/* --- The game's side ------------------------------------------------------ */

/**
 * lrg_cutscene_director_set_view_size:
 * @self: an #LrgCutsceneDirector
 * @width: width of the picture in pixels
 * @height: height of the picture in pixels
 *
 * The size shots are made for (1280 x 720 until set).  Call it when the
 * window changes.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_view_size (LrgCutsceneDirector *self,
                                          gint                 width,
                                          gint                 height);

/**
 * lrg_cutscene_director_set_gameplay_camera:
 * @self: an #LrgCutsceneDirector
 * @camera: (nullable): the camera the game is played with: third or first
 *   person, a component's, any 3D camera; %NULL for the world's active one
 *
 * What cutscenes blend from and back to.  It is read every frame, so the
 * way back ends where the camera is then.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_gameplay_camera (LrgCutsceneDirector *self,
                                                LrgCamera3D         *camera);

/**
 * lrg_cutscene_director_set_gameplay_camera_func:
 * @self: an #LrgCutsceneDirector
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   where the gameplay camera is, or %NULL for
 *   lrg_cutscene_director_set_gameplay_camera()'s
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * For a game whose camera is not an #LrgCamera3D.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_gameplay_camera_func (LrgCutsceneDirector   *self,
                                                     LrgCutsceneCameraFunc  func,
                                                     gpointer               user_data,
                                                     GDestroyNotify         destroy);

/**
 * lrg_cutscene_director_set_role:
 * @self: an #LrgCutsceneDirector
 * @role: what cutscenes call it: "player", "vehicle", ...
 * @entity: (nullable): who that is at the moment (held weakly), or %NULL
 *
 * Keep it current as the player changes character or car; a cutscene looks
 * when it starts.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_role (LrgCutsceneDirector *self,
                                     const gchar         *role,
                                     LrgEntity3D         *entity);

/**
 * lrg_cutscene_director_get_role:
 * @self: an #LrgCutsceneDirector
 * @role: a role
 *
 * Returns: (transfer none) (nullable): who has it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEntity3D * lrg_cutscene_director_get_role (LrgCutsceneDirector *self,
                                              const gchar         *role);

/**
 * lrg_cutscene_director_add_input:
 * @self: an #LrgCutsceneDirector
 * @input: an object whose "enabled" property gives the player control: an
 *   #LrgInputMap, an #LrgInput source, the #LrgInputManager
 *
 * What cutscenes switch off.  Give the gameplay action map only, and keep
 * skipping and choosing in another one.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_add_input (LrgCutsceneDirector *self,
                                      GObject             *input);

/**
 * lrg_cutscene_director_remove_input:
 * @self: an #LrgCutsceneDirector
 * @input: an object from lrg_cutscene_director_add_input()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_remove_input (LrgCutsceneDirector *self,
                                         GObject             *input);

/**
 * lrg_cutscene_director_is_input_blocked:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: whether the player has no control now, for a game that reads
 *   the devices itself
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_is_input_blocked (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_add_hud:
 * @self: an #LrgCutsceneDirector
 * @widget: an object with a "visible" property, such as an #LrgWidget
 *
 * What cutscenes hide.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_add_hud (LrgCutsceneDirector *self,
                                    GObject             *widget);

/**
 * lrg_cutscene_director_remove_hud:
 * @self: an #LrgCutsceneDirector
 * @widget: an object from lrg_cutscene_director_add_hud()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_remove_hud (LrgCutsceneDirector *self,
                                       GObject             *widget);

/**
 * lrg_cutscene_director_is_hud_hidden:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: whether the HUD should not be drawn now
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_is_hud_hidden (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_set_mixer:
 * @self: an #LrgCutsceneDirector
 * @mixer: (nullable): the mixer whose buses #LrgCutscene:duck-buses names
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_mixer (LrgCutsceneDirector *self,
                                      LrgAudioMixer       *mixer);

/**
 * lrg_cutscene_director_set_accessibility:
 * @self: an #LrgCutsceneDirector
 * @settings: (nullable): whether subtitles are shown, and how
 *
 * Without settings subtitles are always shown.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_accessibility (LrgCutsceneDirector      *self,
                                              LrgAccessibilitySettings *settings);

/**
 * lrg_cutscene_director_add_controller_type:
 * @self: an #LrgCutsceneDirector
 * @type: an #LrgComponent type of the game that moves or decides for an
 *   entity
 *
 * Components of that type are disabled on actors like #LrgAiComponent is.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_add_controller_type (LrgCutsceneDirector *self,
                                                GType                type);

/**
 * lrg_cutscene_director_remove_controller_type:
 * @self: an #LrgCutsceneDirector
 * @type: a type from lrg_cutscene_director_add_controller_type()
 *
 * Leaves components of that type alone from the next cutscene on.
 *
 * Returns: whether it had been added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_remove_controller_type (LrgCutsceneDirector *self,
                                                       GType                type);

/* --- Playing -------------------------------------------------------------- */

/**
 * lrg_cutscene_director_play:
 * @self: an #LrgCutsceneDirector
 * @cutscene: the cutscene
 *
 * Starts it now: the entities are in place, and the view is the
 * cutscene's, when this returns.  While another one plays, a higher
 * #LrgCutscene:priority interrupts it; else this one waits in the queue, or
 * is refused without #LrgCutscene:queue.
 *
 * Returns: a number for this performance, 0 when it will not play
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cutscene_director_play (LrgCutsceneDirector *self,
                                  LrgCutscene         *cutscene);

/**
 * lrg_cutscene_director_play_at:
 * @self: an #LrgCutsceneDirector
 * @cutscene: the cutscene
 * @position: (array fixed-size=3): where the sequence's origin goes
 * @yaw: turn about the vertical in degrees
 *
 * lrg_cutscene_director_play() at any place in the world.
 *
 * Returns: a number for this performance, 0 when it will not play
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cutscene_director_play_at (LrgCutsceneDirector *self,
                                     LrgCutscene         *cutscene,
                                     const gfloat        *position,
                                     gfloat               yaw);

/**
 * lrg_cutscene_director_play_name:
 * @self: an #LrgCutsceneDirector
 * @name: a registered cutscene, or the path of a `.rcutscene` or `.rseq`
 * @error: return location for a #GError
 *
 * Returns: a number for this performance; 0 when it will not play, with
 *   @error set if it could not be loaded
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cutscene_director_play_name (LrgCutsceneDirector  *self,
                                       const gchar          *name,
                                       GError              **error);

/**
 * lrg_cutscene_director_register:
 * @self: an #LrgCutsceneDirector
 * @name: (nullable): a name, or %NULL for lrg_cutscene_get_name()
 * @cutscene: the cutscene
 *
 * Makes a cutscene known to choices, dialogs, quests, scripts and other
 * machines by name.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_register (LrgCutsceneDirector *self,
                                     const gchar         *name,
                                     LrgCutscene         *cutscene);

/**
 * lrg_cutscene_director_unregister:
 * @self: an #LrgCutsceneDirector
 * @name: a name from lrg_cutscene_director_register()
 *
 * Forgets the name.  The cutscene goes on if it plays.
 *
 * Returns: whether there was one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_unregister (LrgCutsceneDirector *self,
                                           const gchar         *name);

/**
 * lrg_cutscene_director_lookup:
 * @self: an #LrgCutsceneDirector
 * @name: a name
 *
 * Returns: (transfer none) (nullable): the cutscene registered by it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutscene * lrg_cutscene_director_lookup (LrgCutsceneDirector *self,
                                            const gchar         *name);

/**
 * lrg_cutscene_director_prepare:
 * @self: an #LrgCutsceneDirector
 * @cutscene: a cutscene that will play soon
 *
 * Loads its sub-sequences now and emits
 * #LrgCutsceneDirector::preload-hint for every shot, so that the game can
 * load what they show.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_prepare (LrgCutsceneDirector *self,
                                    LrgCutscene         *cutscene);

/**
 * lrg_cutscene_director_update:
 * @self: an #LrgCutsceneDirector
 * @delta: seconds since the last frame, in real time
 *
 * Moves the cutscene on.  Call it once per frame before
 * lrg_world3d_step(), whether one plays or not.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_update (LrgCutsceneDirector *self,
                                   gfloat               delta);

/**
 * lrg_cutscene_director_update_stream:
 * @self: an #LrgCutsceneDirector
 * @stream: the cells of the world
 * @margin: how far outside a cell still counts as inside
 * @out_load: (out) (transfer full) (array zero-terminated=1) (optional):
 *   cell ids to load
 * @out_unload: (out) (transfer full) (array zero-terminated=1) (optional):
 *   cell ids to drop
 *
 * Updates a level stream with every place that is seen or soon will be:
 * the gameplay camera, the cutscene's camera and the shots that begin
 * within #LrgCutscene:preload-lead seconds.  A game calls this every frame
 * instead of lrg_level_stream_update(), whether a cutscene plays or not.
 * It only decides; load with lrg_level_stream_load_async().
 *
 * Returns: %TRUE
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_update_stream (LrgCutsceneDirector  *self,
                                              LrgLevelStream       *stream,
                                              gfloat                margin,
                                              gchar              ***out_load,
                                              gchar              ***out_unload);

/**
 * lrg_cutscene_director_skip:
 * @self: an #LrgCutsceneDirector
 *
 * Jumps to the end (or to the next choice, which the player still has to
 * make): every actor where it would have been, every event of the game
 * emitted once and in order.
 *
 * Returns: %FALSE when nothing can be skipped now
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_skip (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_stop:
 * @self: an #LrgCutsceneDirector
 *
 * Ends the cutscene where it is and gives everything back.  Queued ones
 * are dropped.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_stop (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_get_paused:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: whether the cutscene stands still
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_get_paused (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_set_paused:
 * @self: an #LrgCutsceneDirector
 * @paused: whether the cutscene stands still
 *
 * Only the cutscene: a game that pauses its world as well uses
 * lrg_world3d_set_paused().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_paused (LrgCutsceneDirector *self,
                                       gboolean             paused);

/**
 * lrg_cutscene_director_get_state:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: what it is doing
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutsceneState lrg_cutscene_director_get_state (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_is_playing:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: whether a cutscene has started and not ended
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_is_playing (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_get_cutscene:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: (transfer none) (nullable): the one that plays
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutscene * lrg_cutscene_director_get_cutscene (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_get_time:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: seconds into the sequence
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cutscene_director_get_time (LrgCutsceneDirector *self);

/* --- The view ------------------------------------------------------------- */

/**
 * lrg_cutscene_director_get_shot:
 * @self: an #LrgCutsceneDirector
 * @out: (out caller-allocates): the camera to draw this frame with
 *
 * The view after lrg_world3d_step(): the cutscene's with its lens, focus
 * and shutter, the gameplay camera's when none plays, or a blend.  The
 * world's active camera shows the same without the lens.
 *
 * Returns: %FALSE when there is no camera at all
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_get_shot (LrgCutsceneDirector *self,
                                         LrgCameraShot       *out);

/**
 * lrg_cutscene_director_get_cut:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: whether this frame's view does not continue the last one's, so
 *   that motion blur, temporal filters and interpolation have to start anew
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_get_cut (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_set_renderer:
 * @self: an #LrgCutsceneDirector
 * @renderer: (nullable) (transfer none): what the game draws the world with
 *
 * Lets cutscenes be drawn with their lens, focus, shutter and exposure:
 * after every lrg_world3d_step() the director gives @renderer the shot with
 * lrg_world3d_renderer_set_camera_shot(), calls
 * lrg_world3d_renderer_reset_history() at cuts, and takes the shot back when
 * the cutscene has ended.  Without a cutscene @renderer is left alone.  It
 * is not kept alive.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_renderer (LrgCutsceneDirector *self,
                                         LrgWorld3DRenderer  *renderer);

/**
 * lrg_cutscene_director_get_renderer:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: (transfer none) (nullable): the renderer cutscenes are drawn with
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DRenderer * lrg_cutscene_director_get_renderer (LrgCutsceneDirector *self);

/* --- Who is in it --------------------------------------------------------- */

/**
 * lrg_cutscene_director_get_actor:
 * @self: an #LrgCutsceneDirector
 * @binding: a binding of the sequence, by GUID or by display name
 *
 * Returns: (transfer none) (nullable): who plays it now
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEntity3D * lrg_cutscene_director_get_actor (LrgCutsceneDirector *self,
                                               const gchar         *binding);

/**
 * lrg_cutscene_director_is_actor:
 * @self: an #LrgCutsceneDirector
 * @entity: an entity
 *
 * Returns: whether the cutscene holds @entity
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_is_actor (LrgCutsceneDirector *self,
                                         LrgEntity3D         *entity);

/**
 * lrg_cutscene_director_is_protected:
 * @self: an #LrgCutsceneDirector
 * @entity: an entity
 *
 * For the game's damage code: whether @entity (or an ancestor) must not be
 * hurt now, being an actor (#LrgCutscene:protect-actors) or tagged with one
 * of #LrgCutscene:protect-tags.
 *
 * Returns: whether to ignore the hit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_is_protected (LrgCutsceneDirector *self,
                                             LrgEntity3D         *entity);

/**
 * lrg_cutscene_director_release_actor:
 * @self: an #LrgCutsceneDirector
 * @entity: an actor
 *
 * Gives an actor back early, where it is: it died, or something more
 * important wants it.  The cutscene goes on without it, or ends if it was
 * required.
 *
 * Returns: whether it was an actor
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_release_actor (LrgCutsceneDirector *self,
                                              LrgEntity3D         *entity);

/**
 * lrg_cutscene_director_get_control:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: what the player may do in the running cutscene
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutsceneControl lrg_cutscene_director_get_control (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_set_control:
 * @self: an #LrgCutsceneDirector
 * @control: what the player may do from now on
 * @blend: seconds the camera takes to change
 *
 * An interactive part of a cutscene, as the "cutscene.control" event
 * starts one.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_set_control (LrgCutsceneDirector *self,
                                        LrgCutsceneControl   control,
                                        gfloat               blend);

/* --- Choices -------------------------------------------------------------- */

/**
 * lrg_cutscene_director_get_choice:
 * @self: an #LrgCutsceneDirector
 * @out_prompt: (out) (optional) (nullable) (transfer none): what is asked,
 *   translated
 * @out_remaining: (out) (optional): seconds left, -1 without a limit
 *
 * Returns: (nullable) (transfer none): the id of the open choice, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_cutscene_director_get_choice (LrgCutsceneDirector  *self,
                                                const gchar         **out_prompt,
                                                gfloat               *out_remaining);

/**
 * lrg_cutscene_director_get_n_options:
 * @self: an #LrgCutsceneDirector
 *
 * Returns: how many options the open choice has
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cutscene_director_get_n_options (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_get_option:
 * @self: an #LrgCutsceneDirector
 * @index: an option of the open choice
 * @out_action: (out) (optional) (nullable) (transfer none): the input
 *   action that takes it
 *
 * Returns: (nullable) (transfer none): its words, translated
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_cutscene_director_get_option (LrgCutsceneDirector  *self,
                                                guint                 index,
                                                const gchar         **out_action);

/**
 * lrg_cutscene_director_choose:
 * @self: an #LrgCutsceneDirector
 * @index: an option of the open choice
 *
 * Takes it: the sequence goes on, or the option's cutscene follows without
 * a gap, with the actors the two share staying in their parts.
 *
 * Returns: whether there was such an option
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_choose (LrgCutsceneDirector *self,
                                       guint                index);

/**
 * lrg_cutscene_director_handle_action:
 * @self: an #LrgCutsceneDirector
 * @action: an input action that was just pressed
 *
 * Takes the option of the open choice that names @action.
 *
 * Returns: whether there was one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_handle_action (LrgCutsceneDirector *self,
                                              const gchar         *action);

/* --- On the screen -------------------------------------------------------- */

/**
 * lrg_cutscene_director_get_subtitle:
 * @self: an #LrgCutsceneDirector
 * @out_speaker: (out) (optional) (nullable) (transfer none): who says it
 *
 * Returns: (nullable) (transfer none): the line to show now, translated by
 *   the default #LrgLocalization; %NULL for none, or when the player has
 *   subtitles switched off
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_cutscene_director_get_subtitle (LrgCutsceneDirector  *self,
                                                  const gchar         **out_speaker);

/**
 * lrg_cutscene_director_get_bars:
 * @self: an #LrgCutsceneDirector
 * @width: width of the screen
 * @height: height of the screen
 * @out_x: (out) (optional): width of the black bar at each side
 * @out_y: (out) (optional): height of the black bar at top and bottom
 *
 * The letterbox now, while it opens and closes too.
 *
 * Returns: whether there are bars
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_get_bars (LrgCutsceneDirector *self,
                                         gint                 width,
                                         gint                 height,
                                         gfloat              *out_x,
                                         gfloat              *out_y);

/**
 * lrg_cutscene_director_get_fade:
 * @self: an #LrgCutsceneDirector
 * @out_rgb: (out caller-allocates) (optional) (array fixed-size=3): the
 *   colour, 0 .. 1
 *
 * Returns: how much of the picture the fade covers, 0 .. 1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_cutscene_director_get_fade (LrgCutsceneDirector *self,
                                       gfloat              *out_rgb);

/**
 * lrg_cutscene_director_draw:
 * @self: an #LrgCutsceneDirector
 * @width: width of the screen
 * @height: height of the screen
 *
 * Draws bars, fade, subtitle and choice over the finished picture, in 2D
 * and in that order.  A game with a look of its own draws from the getters
 * instead.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_draw (LrgCutsceneDirector *self,
                                 gint                 width,
                                 gint                 height);

/* --- Other systems -------------------------------------------------------- */

/**
 * lrg_cutscene_director_watch_dialog:
 * @self: an #LrgCutsceneDirector
 * @runner: a dialog runner
 *
 * Plays the cutscene named by the metadata "cutscene" of every dialog node
 * the runner enters.  With the metadata "cutscene-then" set to "advance",
 * the dialog goes on when the cutscene ends.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_watch_dialog (LrgCutsceneDirector *self,
                                         LrgDialogRunner     *runner);

/**
 * lrg_cutscene_director_unwatch_dialog:
 * @self: an #LrgCutsceneDirector
 * @runner: a runner from lrg_cutscene_director_watch_dialog()
 *
 * Leaves the runner alone again.  A cutscene it started goes on, and does
 * not advance the dialog any more.
 *
 * Returns: whether it was watched
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_unwatch_dialog (LrgCutsceneDirector *self,
                                               LrgDialogRunner     *runner);

/**
 * lrg_cutscene_director_watch_quests:
 * @self: an #LrgCutsceneDirector
 * @log: a quest log
 *
 * Plays registered cutscenes as quests move on: "quest:ID:started",
 * "quest:ID:completed", "quest:ID:failed", and "quest:ID:OBJECTIVE" when
 * an objective is done.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_watch_quests (LrgCutsceneDirector *self,
                                         LrgQuestLog         *log);

/**
 * lrg_cutscene_director_unwatch_quests:
 * @self: an #LrgCutsceneDirector
 * @log: a log from lrg_cutscene_director_watch_quests()
 *
 * Leaves the quest log alone again.
 *
 * Returns: whether it was watched
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_unwatch_quests (LrgCutsceneDirector *self,
                                               LrgQuestLog         *log);

/**
 * lrg_cutscene_director_begin_save:
 * @self: an #LrgCutsceneDirector
 *
 * Puts everything the cutscene holds back for a moment, so that a save
 * game written now has actors with their AI and physics (and, where they
 * will be restored, their places) instead of a cutscene's puppets.  Call
 * lrg_cutscene_director_end_save() before the next frame.  Pairs nest.
 *
 * #LrgSaveManager calls this for a director that is registered with it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_begin_save (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_end_save:
 * @self: an #LrgCutsceneDirector
 *
 * Takes everything again.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_end_save (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_begin_load:
 * @self: an #LrgCutsceneDirector
 *
 * Ends the running cutscene, and those that wait, for a save game that is
 * about to be loaded: everything goes back to the game before the save
 * game puts it elsewhere.  Until lrg_cutscene_director_end_load() nothing
 * can be played.  Pairs nest.
 *
 * #LrgSaveManager calls this for a director that is registered with it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_begin_load (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_end_load:
 * @self: an #LrgCutsceneDirector
 *
 * Everything is loaded: a cutscene that played when the save game was made
 * goes on, with actors that are where the save game put them.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_director_end_load (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_get_sync:
 * @self: an #LrgCutsceneDirector
 *
 * The running cutscene as plain data, to send to other machines: its name,
 * time, place, open choice, fade, bars and control, and who plays which
 * part.  Not those that wait: that is up to each machine.
 * docs/modules/cinematic/cutscene.org has all keys.
 *
 * This is not for save games.  #LrgCutsceneDirector is #LrgSaveable and
 * saves more.
 *
 * Returns: (transfer full): an "a{sv}" variant, without the key "cutscene"
 *   when none plays
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GVariant * lrg_cutscene_director_get_sync (LrgCutsceneDirector *self);

/**
 * lrg_cutscene_director_apply_sync:
 * @self: an #LrgCutsceneDirector
 * @sync: a variant from lrg_cutscene_director_get_sync()
 * @lag: seconds the variant is old
 *
 * Follows another machine's cutscene: starts it at the same moment with
 * the same actors (by GUID), or puts the clock of the running one right
 * when it is more than a tenth of a second off.  When it has to go back,
 * nothing that was heard is emitted again.  One that starts late does not
 * emit the events before that moment: what they changed belongs to the
 * game's own state.
 *
 * @sync may come from anybody.  Its cutscene has to be registered here
 * (lrg_cutscene_director_register()), or be the `.rseq` an option of a
 * registered one leads to; a name is never opened as a file.
 *
 * Returns: %FALSE when @sync is not one, or its cutscene is not known here
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_director_apply_sync (LrgCutsceneDirector *self,
                                           GVariant            *sync,
                                           gfloat               lag);

G_END_DECLS
