/* lrg-wound-world-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What all wounded people of a level share: drops in the air, floors, dust.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-blood.h"
#include "lrg-wound-settings.h"

G_BEGIN_DECLS

typedef struct _WoundWorld WoundWorld;

typedef void (*WoundLandedFunc) (const gfloat *at,
                                 gdouble       volume,
                                 gdouble       speed,
                                 gpointer      user_data);

/* The one of @world; made at the first call and there as long as somebody uses it. */
G_GNUC_INTERNAL
WoundWorld *_lrg_wound_world_join       (LrgWorld3D       *world,
                                         gpointer          user);
G_GNUC_INTERNAL
void        _lrg_wound_world_leave      (WoundWorld       *self,
                                         gpointer          user);
G_GNUC_INTERNAL
WoundWorld *_lrg_wound_world_peek       (LrgWorld3D       *world);
/* Whether @user is the one who lets it go on; or, when @draws, who draws it. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_world_is_led_by  (WoundWorld       *self,
                                         gpointer          user,
                                         gboolean          draws);
/* Whether @user, who joined, is there, on and switched on, so that its component is asked
 * each frame; when @draws, also that anything may be seen of it. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_can_lead         (gpointer          user,
                                         gboolean          draws);
/* What holds for them. */
G_GNUC_INTERNAL
LrgWoundSettings *_lrg_wound_get_rules_of (gpointer        user);
/* @whose: a person; the first who says it is heard as long as they are there.  NULL for
 * the level, which is heard while no person says anything. */
G_GNUC_INTERNAL
void        _lrg_wound_world_set_settings (WoundWorld       *self,
                                           LrgWoundSettings *settings,
                                           gpointer          whose);
/* What the ground is made of where nothing says it, how high it is where no body is,
 * and its joints. */
G_GNUC_INTERNAL
void        _lrg_wound_world_set_ground (WoundWorld       *self,
                                         const gchar      *material,
                                         gfloat            height,
                                         const gfloat     *joints,
                                         gfloat            joint_width);
/* m/s2 of the physics of the level. */
G_GNUC_INTERNAL
const gfloat *_lrg_wound_world_get_gravity (WoundWorld     *self);
G_GNUC_INTERNAL
gboolean    _lrg_wound_world_is_weightless (WoundWorld     *self);
/* kg/(m2 s) that a wet face loses to the air of the level, by its warmth, damp and wind
 * (the weather of condition-world3d); without it a still room of 22 degrees. */
G_GNUC_INTERNAL
gdouble     _lrg_wound_world_get_drying (WoundWorld       *self);
/* m/s of rain, 0 for none. */
G_GNUC_INTERNAL
gdouble     _lrg_wound_world_get_rain   (WoundWorld       *self);
/* Whether something is over a place that keeps the rain off. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_world_is_sheltered (WoundWorld     *self,
                                           const gfloat   *at);
/* All who use it: people and the level. */
G_GNUC_INTERNAL
gpointer const *_lrg_wound_world_get_users (WoundWorld     *self,
                                            guint          *out_n);
/* Blood of @mass kg that stands on a wound because nothing pulls it down. */
G_GNUC_INTERNAL
void        _lrg_wound_world_collect_dome (WoundWorld       *self,
                                           const gfloat     *at,
                                           const gfloat     *normal,
                                           gdouble           mass,
                                           LrgComponent     *component,
                                           LrgRenderList    *list);
G_GNUC_INTERNAL
guint       _lrg_wound_world_get_n_users (WoundWorld       *self);
/* Somebody of this level was asked for a picture now; and whether that was so within the
 * last second. */
G_GNUC_INTERNAL
void        _lrg_wound_world_was_drawn  (WoundWorld       *self);
G_GNUC_INTERNAL
gboolean    _lrg_wound_world_may_make   (WoundWorld       *self);
G_GNUC_INTERNAL
gboolean    _lrg_wound_world_is_drawn   (WoundWorld       *self);
G_GNUC_INTERNAL
void        _lrg_wound_world_set_landed (WoundWorld       *self,
                                         WoundLandedFunc   func,
                                         gpointer          user_data);

G_GNUC_INTERNAL
void        _lrg_wound_world_add_drop   (WoundWorld         *self,
                                         const LrgBloodDrop *drop);
G_GNUC_INTERNAL
void        _lrg_wound_world_add_dust   (WoundWorld       *self,
                                         const gfloat     *at,
                                         const gfloat     *way,
                                         gfloat            much,
                                         guint32           seed);
/* Whether the way from @from to @to meets something; a drop of @volume lands on it
 * (0: only look).  @out_at, @out_floor: nullable. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_world_land       (WoundWorld       *self,
                                         const gfloat     *from,
                                         const gfloat     *to,
                                         const gfloat     *velocity,
                                         gdouble           volume,
                                         gfloat           *out_at,
                                         LrgBloodFloor   **out_floor);
G_GNUC_INTERNAL
void        _lrg_wound_world_advance    (WoundWorld       *self,
                                         gdouble           dt,
                                         gdouble           real_dt);
G_GNUC_INTERNAL
void        _lrg_wound_world_collect    (WoundWorld       *self,
                                         LrgComponent     *component,
                                         LrgRenderList    *list);
/* kg in the air, on floors, dried there, and gone. */
G_GNUC_INTERNAL
void        _lrg_wound_world_get_sums   (WoundWorld       *self,
                                         gdouble          *air,
                                         gdouble          *floor,
                                         gdouble          *dried,
                                         gdouble          *gone);
G_GNUC_INTERNAL
guint       _lrg_wound_world_get_n_floors (WoundWorld     *self);
G_GNUC_INTERNAL
LrgBloodFloor *_lrg_wound_world_get_floor (WoundWorld     *self,
                                           guint           i);
G_GNUC_INTERNAL
GBytes     *_lrg_wound_world_save       (WoundWorld       *self);
G_GNUC_INTERNAL
gboolean    _lrg_wound_world_load       (WoundWorld       *self,
                                         GBytes           *bytes,
                                         GError          **error);

/* A bullet on its way from @from along @way for @length m: whom it meets.  Returns
 * whether it was stopped; else @load is what is left of it.  @reach: m in which the air
 * takes 1 - 1/e of its speed. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_meet             (LrgWorld3D       *world,
                                         const gfloat     *from,
                                         const gfloat     *way,
                                         gdouble           length,
                                         gdouble           reach,
                                         LrgLoad          *load);
/* The first one near that way: m to the middle of a ball round them, and its radius. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_find_near        (LrgWorld3D       *world,
                                         const gfloat     *from,
                                         const gfloat     *way,
                                         gdouble           length,
                                         gdouble          *out_along,
                                         gdouble          *out_radius);
/* Whether @entity is somebody whose wounds are on: bullets go by the body, not by the
 * capsule physics have for it. */
G_GNUC_INTERNAL
gboolean    _lrg_wound_is_somebody      (LrgEntity3D      *entity);

G_END_DECLS
