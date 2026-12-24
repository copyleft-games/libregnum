/* lrg-cutscene-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a cutscene is made of, for the director.
 */

#pragma once

#include "lrg-cutscene.h"

G_BEGIN_DECLS

/* The GObject properties of a cutscene, one field each */
typedef struct
{
	gchar    *name;
	gchar    *sequence_path;
	gchar    *anchor;
	gchar    *freeze_tags;
	gchar    *protect_tags;
	gchar    *clear_tag;
	gchar    *duck_buses;
	gint      priority;
	gint      handback;
	gint      mark;
	gboolean  queue;
	gboolean  skippable;
	gboolean  block_input;
	gboolean  hide_hud;
	gboolean  camera_blends;
	gboolean  protect_actors;
	gfloat    blend_in;
	gfloat    blend_out;
	gfloat    pose_blend_in;
	gfloat    pose_blend_out;
	gfloat    mark_time;
	gfloat    walk_speed;
	gfloat    walk_timeout;
	gfloat    skip_after;
	gfloat    skip_fade;
	gfloat    time_scale;
	gfloat    letterbox;
	gfloat    letterbox_time;
	gfloat    fade_in;
	gfloat    fade_out;
	gfloat    duck_gain;
	gfloat    duck_time;
	gfloat    clear_radius;
	gfloat    preload_lead;
	gboolean  camera_hears;
} LrgCutsceneSettings;

typedef struct
{
	gchar    *query;      /* NULL: look the binding up itself */
	guint     hold;
	gint      handback;   /* -1: the cutscene's */
	gint      mark;       /* -1: the cutscene's */
	gboolean  required;
} LrgCutsceneRole;

typedef struct
{
	gchar *text;
	gchar *action;
	gchar *target;
} LrgCutsceneOption;

typedef struct
{
	gchar     *id;
	gchar     *prompt;
	gfloat     seconds;
	gboolean   hold;
	gint       fallback;
	GPtrArray *options;   /* LrgCutsceneOption* */
} LrgCutsceneChoice;

const LrgCutsceneSettings * _lrg_cutscene_get_settings (LrgCutscene *self);

/* The role set for a binding or its display name; never NULL */
const LrgCutsceneRole * _lrg_cutscene_get_role (LrgCutscene *self,
                                                const gchar *binding,
                                                const gchar *display_name);

LrgCutsceneChoice * _lrg_cutscene_get_choice (LrgCutscene *self,
                                              const gchar *id);

/* Whether an option of any choice leads to @target */
gboolean _lrg_cutscene_has_target (LrgCutscene *self,
                                   const gchar *target);

/* The file it was loaded from, or NULL */
const gchar * _lrg_cutscene_get_path (LrgCutscene *self);

/* @path relative to the cutscene's directory; g_free() */
gchar * _lrg_cutscene_resolve_path (LrgCutscene *self,
                                    const gchar *path);

/* Settings, roles and choices of @self around another sequence */
LrgCutscene * _lrg_cutscene_copy_with_sequence (LrgCutscene *self,
                                                LrgSequence *sequence,
                                                const gchar *name);

G_END_DECLS
