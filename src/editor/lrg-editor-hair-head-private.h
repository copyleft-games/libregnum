/* lrg-editor-hair-head-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A head that shows a style of hair as a game would: grown on a thread, moved by the solver
 * that moves hair in a game, in a world of its own.  Belongs to the main thread.
 */

#pragma once

#include <glib-object.h>
#include <graylib.h>

#include "../groom/lrg-hair-style.h"

G_BEGIN_DECLS

typedef struct _EditorHairHead EditorHairHead;

G_GNUC_INTERNAL EditorHairHead * editor_hair_head_new       (void);
G_GNUC_INTERNAL void             editor_hair_head_free      (EditorHairHead *self);
G_DEFINE_AUTOPTR_CLEANUP_FUNC (EditorHairHead, editor_hair_head_free)

/* Shows @style from now on, copied; the one before stays in sight until it has grown.  Only
 * the last of several that come while one is growing is grown. */
G_GNUC_INTERNAL void             editor_hair_head_set_style (EditorHairHead *self, LrgHairStyle *style);
/* the mesh of somebody's head; NULL: the one of the engine, which has shoulders */
G_GNUC_INTERNAL void             editor_hair_head_set_mesh  (EditorHairHead *self, const gchar *path);
G_GNUC_INTERNAL gboolean         editor_hair_head_is_busy   (EditorHairHead *self);
/* how many styles have been shown; and why the last was not, "" when it was */
G_GNUC_INTERNAL guint            editor_hair_head_get_count (EditorHairHead *self);
G_GNUC_INTERNAL const gchar *    editor_hair_head_get_error (EditorHairHead *self);
/* how many hairs are shown: fewer while a slider moves */
G_GNUC_INTERNAL guint            editor_hair_head_get_strands (EditorHairHead *self);
/* s that the last one grew */
G_GNUC_INTERNAL gdouble          editor_hair_head_get_took  (EditorHairHead *self);
/* m/s, from the left of the picture */
G_GNUC_INTERNAL void             editor_hair_head_set_wind  (EditorHairHead *self, gfloat speed);
/* looks to and fro */
G_GNUC_INTERNAL void             editor_hair_head_set_turns (EditorHairHead *self, gboolean turns);
/* wet through, or dry at once */
G_GNUC_INTERNAL void             editor_hair_head_set_wet   (EditorHairHead *self, gboolean wet);
/* kg of water in it */
G_GNUC_INTERNAL gdouble          editor_hair_head_get_water (EditorHairHead *self);
/* how far the ends are from where they were combed, the mean, m */
G_GNUC_INTERNAL gdouble          editor_hair_head_get_sway  (EditorHairHead *self);
G_GNUC_INTERNAL void             editor_hair_head_step      (EditorHairHead *self, gfloat delta);
/* Draws into what is bound; @yaw, @pitch: radians round it, 0 from the front; @near: 1, less
 * is nearer.  Needs a window. */
G_GNUC_INTERNAL void             editor_hair_head_draw      (EditorHairHead *self, gfloat width, gfloat height, gfloat yaw, gfloat pitch,
                                                             gfloat near, const GrlColor *background);
/* before the window goes */
G_GNUC_INTERNAL void             editor_hair_head_drop_gpu  (EditorHairHead *self);

G_END_DECLS
