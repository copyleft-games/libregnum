/* lrg-gait.h - how something with four legs walks, trots and gallops
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * No clip: feet are put on the ground where the body will need them and stay there until
 * they are lifted, by the size of the legs and the speed.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-rig.h"

G_BEGIN_DECLS

/**
 * LRG_GAIT_FEET:
 *
 * The feet: front left, front right, back left, back right.
 *
 * Since: 0.43
 */
#define LRG_GAIT_FEET (4)

/**
 * LrgGaitKind:
 * @LRG_GAIT_KIND_STAND: all feet are on the ground, or one is put back under the body
 * @LRG_GAIT_KIND_WALK: one foot after the other, two or three on the ground
 * @LRG_GAIT_KIND_TROT: two and two across
 * @LRG_GAIT_KIND_GALLOP: the back feet, then the front feet
 *
 * In which order feet are put down.
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_GAIT_KIND_STAND,
	LRG_GAIT_KIND_WALK,
	LRG_GAIT_KIND_TROT,
	LRG_GAIT_KIND_GALLOP
} LrgGaitKind;

LRG_AVAILABLE_IN_ALL
GType lrg_gait_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GAIT_KIND (lrg_gait_kind_get_type ())

/**
 * LrgGaitPosture:
 * @LRG_GAIT_POSTURE_UP: the head as the rig has it
 * @LRG_GAIT_POSTURE_GRAZE: the mouth is on the ground: it eats or drinks
 * @LRG_GAIT_POSTURE_WATCH: the head is high
 * @LRG_GAIT_POSTURE_LIE: it lies on its belly, legs folded, and looks about
 * @LRG_GAIT_POSTURE_SLEEP: the same with the head on the ground
 * @LRG_GAIT_POSTURE_DEAD: it lies on its side
 *
 * What it does while it stands.  One that lies gets up when it moves.
 *
 * Since: 0.43
 */
typedef enum
{
	LRG_GAIT_POSTURE_UP,
	LRG_GAIT_POSTURE_GRAZE,
	LRG_GAIT_POSTURE_WATCH,
	LRG_GAIT_POSTURE_LIE,
	LRG_GAIT_POSTURE_SLEEP,
	LRG_GAIT_POSTURE_DEAD
} LrgGaitPosture;

LRG_AVAILABLE_IN_ALL
GType lrg_gait_posture_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GAIT_POSTURE (lrg_gait_posture_get_type ())

/**
 * LrgGaitGroundFunc:
 * @at: (array fixed-size=3): a place in the world
 * @out_height: (out): how high the ground is there
 * @out_normal: (out caller-allocates) (array fixed-size=3): where it looks, 1 long
 * @user_data: what was given with it
 *
 * Tells a gait where the ground is.
 *
 * Returns: %FALSE when there is none near
 *
 * Since: 0.43
 */
typedef gboolean (*LrgGaitGroundFunc) (const gfloat *at,
                                       gfloat       *out_height,
                                       gfloat       *out_normal,
                                       gpointer      user_data);

#define LRG_TYPE_GAIT (lrg_gait_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGait, lrg_gait, LRG, GAIT, GObject)

/**
 * lrg_gait_new:
 * @rig: bones, looking along +X, with the limbs "front_foot.L", "front_foot.R",
 *   "back_foot.L" and "back_foot.R"; the third bone of each is the one from the wrist or
 *   the hock to the hoof, and `toes` the hoof or the paw
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgGait, or %NULL when the rig has not these
 *   limbs (%LRG_MESH_DATA_ERROR_MISSING)
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgGait * lrg_gait_new (LrgRig  *rig,
                        GError **error);

/**
 * lrg_gait_set_ground:
 * @self: an #LrgGait
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): where the
 *   ground is; %NULL for a flat one under the body
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * It is asked about twice for each step of a foot.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_gait_set_ground (LrgGait           *self,
                          LrgGaitGroundFunc  func,
                          gpointer           user_data,
                          GDestroyNotify     destroy);

/**
 * lrg_gait_set_scale:
 * @self: an #LrgGait
 * @scale: how much larger the body is than its bones; above 0
 *
 * A body of twice the size takes slower and longer steps at the same speed.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_gait_set_scale (LrgGait *self,
                         gfloat   scale);

/**
 * lrg_gait_get_scale:
 * @self: an #LrgGait
 *
 * Returns: how much larger the body is than its bones
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_gait_get_scale (LrgGait *self);

/**
 * lrg_gait_set_posture:
 * @self: an #LrgGait
 * @posture: what it does from now on; it takes a second or two to get there
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_gait_set_posture (LrgGait        *self,
                           LrgGaitPosture  posture);

/**
 * lrg_gait_set_limp:
 * @self: an #LrgGait
 * @foot: a foot, below %LRG_GAIT_FEET
 * @share: 0 for a sound leg, 1 for one that it does not stand on
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_gait_set_limp (LrgGait *self,
                        guint    foot,
                        gfloat   share);

/**
 * lrg_gait_step:
 * @self: an #LrgGait
 * @position: (array fixed-size=3): where the body is now: the point between its feet
 * @rotation: (array fixed-size=4): how it is turned, a quaternion; only the turn about the
 *   upright counts
 * @delta: seconds since the last time
 *
 * Moves the feet along.  How fast it goes it sees by itself; one that was put somewhere
 * else stands there.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_gait_step (LrgGait      *self,
                    const gfloat *position,
                    const gfloat *rotation,
                    gfloat        delta);

/**
 * lrg_gait_get_kind:
 * @self: an #LrgGait
 *
 * Returns: how it goes at the moment
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgGaitKind lrg_gait_get_kind (LrgGait *self);

/**
 * lrg_gait_get_foot:
 * @self: an #LrgGait
 * @foot: a foot, below %LRG_GAIT_FEET
 * @out_position: (out caller-allocates) (array fixed-size=3): the middle of its sole in the
 *   world, as the bones really have it
 *
 * Returns: whether it stands on the ground
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gait_get_foot (LrgGait *self,
                            guint    foot,
                            gfloat  *out_position);

/**
 * lrg_gait_get_stride:
 * @self: an #LrgGait
 *
 * Returns: how far it goes from one step of a foot to the next step of the same foot, m; 0
 *   while it stands
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_gait_get_stride (LrgGait *self);

/**
 * lrg_gait_get_bone:
 * @self: an #LrgGait
 * @name: a bone of the rig
 * @out_position: (out caller-allocates) (array fixed-size=3): its joint in the world
 *
 * Returns: %FALSE when there is none of that name
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gait_get_bone (LrgGait     *self,
                            const gchar *name,
                            gfloat      *out_position);

G_END_DECLS
