/* lrg-cutscene.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCutscene: a sequence plus everything a running game has to know to
 * play it live.
 *
 * An #LrgSequence says what moves and which camera shows it.  A cutscene
 * adds who plays the parts (roles that find live entities), how the game's
 * camera, actors and controls are taken over and given back, how it is
 * presented (black bars, fades, ducked sound) and where the player may
 * choose.  #LrgCutsceneDirector plays it.  It is plain data: made in code,
 * or read from a `.rcutscene` file.
 *
 * Settings are #GObject properties, for scripts and level files; every one
 * of them has a default that changes nothing.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../animation/lrg-sequence.h"

G_BEGIN_DECLS

/**
 * LRG_CUTSCENE_EVENT_PREFIX:
 *
 * Events of a sequence whose name starts with this are orders to the
 * #LrgCutsceneDirector; every other event goes to the game.
 *
 * - "cutscene.subtitle", payload "[seconds|[speaker|]]text": text is a
 *   localization key or the words themselves
 * - "cutscene.fade", payload "out|in [seconds] [#rrggbb]"
 * - "cutscene.letterbox", payload "aspect", 0 for no bars
 * - "cutscene.hud", payload "show" or "hide"
 * - "cutscene.time-scale", payload the speed of the world
 * - "cutscene.control", payload "camera", "move", "both" or "none",
 *   optionally followed by seconds: what the player may do from here on
 * - "cutscene.choice", payload the id of a choice of the #LrgCutscene
 *
 * Since: 0.34
 */
#define LRG_CUTSCENE_EVENT_PREFIX "cutscene."

/**
 * LrgCutsceneHandback:
 * @LRG_CUTSCENE_HANDBACK_LEAVE: the actor stays where the sequence left it
 * @LRG_CUTSCENE_HANDBACK_RESTORE: the actor returns to where it was taken
 *
 * What becomes of an actor's place and of animated properties at the end.
 * Control (AI, physics, animation) is given back either way.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_CUTSCENE_HANDBACK_LEAVE,
	LRG_CUTSCENE_HANDBACK_RESTORE
} LrgCutsceneHandback;

/**
 * lrg_cutscene_handback_get_type:
 *
 * Returns: the #GType of #LrgCutsceneHandback
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_cutscene_handback_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CUTSCENE_HANDBACK (lrg_cutscene_handback_get_type ())

/**
 * LrgCutsceneMark:
 * @LRG_CUTSCENE_MARK_WARP: the actor is at its first pose at once
 * @LRG_CUTSCENE_MARK_BLEND: it glides there over
 *   #LrgCutscene:mark-time while the sequence plays
 * @LRG_CUTSCENE_MARK_WALK: it walks there first (along the navigation mesh
 *   when it has an #LrgNavAgentComponent, else straight), and the sequence
 *   starts when everyone has arrived or #LrgCutscene:walk-timeout is over
 * @LRG_CUTSCENE_MARK_HIDDEN: it warps when neither place is in view of the
 *   gameplay camera, else it glides
 *
 * How an actor gets from where the game had it to its first pose.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_CUTSCENE_MARK_WARP,
	LRG_CUTSCENE_MARK_BLEND,
	LRG_CUTSCENE_MARK_WALK,
	LRG_CUTSCENE_MARK_HIDDEN
} LrgCutsceneMark;

/**
 * lrg_cutscene_mark_get_type:
 *
 * Returns: the #GType of #LrgCutsceneMark
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_cutscene_mark_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CUTSCENE_MARK (lrg_cutscene_mark_get_type ())

/**
 * LrgCutsceneHold:
 * @LRG_CUTSCENE_HOLD_NONE: nothing: the game keeps the actor
 * @LRG_CUTSCENE_HOLD_AI: its #LrgAiComponent, and the component types
 *   given to lrg_cutscene_director_add_controller_type()
 * @LRG_CUTSCENE_HOLD_NAVIGATION: its #LrgNavAgentComponent
 * @LRG_CUTSCENE_HOLD_PHYSICS: its dynamic #LrgRigidBodyComponent, which
 *   becomes kinematic: it pushes others and is not pushed
 * @LRG_CUTSCENE_HOLD_ANIMATION: its #LrgAnimatorComponent3D and the clip of
 *   its #LrgSkinnedModelComponent, when the sequence animates it
 * @LRG_CUTSCENE_HOLD_ALL: all of them
 *
 * What the sequence takes from the game while it plays an actor.
 *
 * Since: 0.34
 */
typedef enum /*< flags >*/
{
	LRG_CUTSCENE_HOLD_NONE       = 0,
	LRG_CUTSCENE_HOLD_AI         = 1 << 0,
	LRG_CUTSCENE_HOLD_NAVIGATION = 1 << 1,
	LRG_CUTSCENE_HOLD_PHYSICS    = 1 << 2,
	LRG_CUTSCENE_HOLD_ANIMATION  = 1 << 3,
	LRG_CUTSCENE_HOLD_ALL        = (1 << 4) - 1
} LrgCutsceneHold;

/**
 * lrg_cutscene_hold_get_type:
 *
 * Returns: the #GType of #LrgCutsceneHold
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_cutscene_hold_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CUTSCENE_HOLD (lrg_cutscene_hold_get_type ())

#define LRG_TYPE_CUTSCENE (lrg_cutscene_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCutscene, lrg_cutscene, LRG, CUTSCENE, GObject)

/**
 * lrg_cutscene_new:
 * @sequence: (nullable): the sequence, or %NULL to set it later
 *
 * Returns: (transfer full): a new #LrgCutscene
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutscene * lrg_cutscene_new (LrgSequence *sequence);

/**
 * lrg_cutscene_new_from_file:
 * @path: (type filename): a `.rcutscene` file, or an `.rseq` sequence to
 *   play with every setting at its default
 * @error: return location for a #GError
 *
 * Loads a cutscene and its sequence.  Relative paths in it start at its
 * directory.
 *
 * Returns: (transfer full) (nullable): the cutscene, or %NULL with an
 *   #LRG_SEQUENCE_ERROR
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutscene * lrg_cutscene_new_from_file (const gchar  *path,
                                          GError      **error);

/**
 * lrg_cutscene_new_from_data:
 * @data: the text of a `.rcutscene` file
 * @length: its length, or -1 when nul-terminated
 * @base_dir: (nullable) (type filename): where relative paths start
 * @error: return location for a #GError
 *
 * A key that does not exist and a value that makes no sense there are
 * warned about, and the setting keeps its default.
 *
 * Returns: (transfer full) (nullable): the cutscene, or %NULL with an
 *   #LRG_SEQUENCE_ERROR
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCutscene * lrg_cutscene_new_from_data (const gchar  *data,
                                          gssize        length,
                                          const gchar  *base_dir,
                                          GError      **error);

/**
 * lrg_cutscene_to_data:
 * @self: an #LrgCutscene
 * @error: return location for a #GError
 *
 * The cutscene as the text of a `.rcutscene` file.  The sequence is named
 * by #LrgCutscene:sequence-path, not included: save one that was made in
 * memory with lrg_sequence_save_to_file() and set the path first.
 *
 * Returns: (transfer full) (nullable): the text
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_cutscene_to_data (LrgCutscene  *self,
                              GError      **error);

/**
 * lrg_cutscene_save_to_file:
 * @self: an #LrgCutscene
 * @path: (type filename): the file to write
 * @error: return location for a #GError
 *
 * Writes lrg_cutscene_to_data().  A relative #LrgCutscene:sequence-path
 * is written as it is, and starts at the directory of the new file.
 *
 * Returns: whether the file was written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cutscene_save_to_file (LrgCutscene  *self,
                                    const gchar  *path,
                                    GError      **error);

/**
 * lrg_cutscene_get_name:
 * @self: an #LrgCutscene
 *
 * Returns: (nullable): the name it is registered and sent by; a loaded one
 *   without a name is called by its path
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_cutscene_get_name (LrgCutscene *self);

/**
 * lrg_cutscene_get_sequence:
 * @self: an #LrgCutscene
 *
 * The sequence, loaded from #LrgCutscene:sequence-path on first use (a
 * failure is logged once).
 *
 * Returns: (transfer none) (nullable): the sequence
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSequence * lrg_cutscene_get_sequence (LrgCutscene *self);

/**
 * lrg_cutscene_set_sequence:
 * @self: an #LrgCutscene
 * @sequence: (nullable): the sequence
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_set_sequence (LrgCutscene *self,
                                LrgSequence *sequence);

/**
 * lrg_cutscene_bind:
 * @self: an #LrgCutscene
 * @binding: a binding of the sequence, by GUID or by display name
 * @query: (nullable): who plays it, or %NULL for the default
 *
 * Says which live entity a binding means when the cutscene starts:
 *
 * - "role:player": what the game gave lrg_cutscene_director_set_role()
 * - "guid:…", "name:…"
 * - "tag:guard": the first entity with that tag
 * - "nearest:guard": the entity with that tag nearest to where the
 *   cutscene plays, not counting ones that already have a part
 * - "none": nobody; the part is not played
 *
 * A word without a prefix, and a binding that was never bound (looked up
 * by its GUID, then by its display name), is tried as a role, a GUID, a
 * name and a tag, in that order.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_bind (LrgCutscene *self,
                        const gchar *binding,
                        const gchar *query);

/**
 * lrg_cutscene_set_role_hold:
 * @self: an #LrgCutscene
 * @binding: a binding, by GUID or by display name
 * @hold: what the sequence takes from the game (default: everything)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_set_role_hold (LrgCutscene     *self,
                                 const gchar     *binding,
                                 LrgCutsceneHold  hold);

/**
 * lrg_cutscene_set_role_handback:
 * @self: an #LrgCutscene
 * @binding: a binding, by GUID or by display name
 * @handback: overrides #LrgCutscene:handback for it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_set_role_handback (LrgCutscene         *self,
                                     const gchar         *binding,
                                     LrgCutsceneHandback  handback);

/**
 * lrg_cutscene_set_role_mark:
 * @self: an #LrgCutscene
 * @binding: a binding, by GUID or by display name
 * @mark: overrides #LrgCutscene:mark for it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_set_role_mark (LrgCutscene     *self,
                                 const gchar     *binding,
                                 LrgCutsceneMark  mark);

/**
 * lrg_cutscene_set_role_required:
 * @self: an #LrgCutscene
 * @binding: a binding, by GUID or by display name
 * @required: whether the cutscene makes no sense without it
 *
 * A cutscene does not start without a required role, and ends when it
 * leaves the world.  Any other role is simply not played any more.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_set_role_required (LrgCutscene *self,
                                     const gchar *binding,
                                     gboolean     required);

/**
 * lrg_cutscene_add_choice:
 * @self: an #LrgCutscene
 * @id: the payload of the "cutscene.choice" event that opens it
 * @prompt: (nullable): what is asked: a localization key or the words
 * @seconds: how long the player has, 0 for ever
 * @hold: whether the sequence waits for the answer
 *
 * Adds (or replaces) a choice.  Without @hold it is a quick-time event:
 * the sequence plays on while the player may react.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_add_choice (LrgCutscene *self,
                              const gchar *id,
                              const gchar *prompt,
                              gfloat       seconds,
                              gboolean     hold);

/**
 * lrg_cutscene_add_option:
 * @self: an #LrgCutscene
 * @choice: the id of a choice
 * @text: (nullable): a localization key or the words
 * @action: (nullable): the input action that takes it
 *   (lrg_cutscene_director_handle_action())
 * @target: (nullable): what plays next: a cutscene registered with the
 *   director, a `.rcutscene` or an `.rseq`; %NULL to go on
 *
 * An `.rseq` keeps this cutscene's settings, roles and choices.
 *
 * Returns: the option's index, or -1 without such a choice
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_cutscene_add_option (LrgCutscene *self,
                              const gchar *choice,
                              const gchar *text,
                              const gchar *action,
                              const gchar *target);

/**
 * lrg_cutscene_set_choice_default:
 * @self: an #LrgCutscene
 * @choice: the id of a choice
 * @option: what happens when the time is up, -1 to just go on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_cutscene_set_choice_default (LrgCutscene *self,
                                      const gchar *choice,
                                      gint         option);

G_END_DECLS
