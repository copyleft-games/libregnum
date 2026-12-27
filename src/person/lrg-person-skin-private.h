/* lrg-person-skin-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The outside of somebody with flesh as it stands now, for what lies on it: cloth3d and
 * strands of hair.  Not installed.
 */

#pragma once

#include "../groom/lrg-groom-near-private.h"
#include "../physics/lrg-cloth-private.h"
#include "../soft/lrg-flesh.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-flesh-component.h"
#include "lrg-person.h"

G_BEGIN_DECLS

/* m from the skin at which it is still looked for, inside and outside */
#define LRG_PERSON_SKIN_REACH (0.08f)

typedef struct _PersonSkin PersonSkin;

/* Body and clothes, without what lies below clothes; NULL when there is nothing of it. */
G_GNUC_INTERNAL
PersonSkin * _lrg_person_skin_new     (LrgPerson      *person,
                                       LrgFlesh       *flesh,
                                       gfloat          swell);
/* The same for hair: all of it, with what lies below clothes and their inner sides, and
 * corners as they are drawn.  @flesh: nullable.  Only _lrg_person_skin_pose () and
 * _lrg_person_skin_look_later () are for it. */
G_GNUC_INTERNAL
PersonSkin * _lrg_person_skin_new_for_hair (LrgPerson *person,
                                       LrgRig         *rig,
                                       LrgFlesh       *flesh,
                                       gfloat          swell);
G_GNUC_INTERNAL
void         _lrg_person_skin_free    (PersonSkin     *self);
/* Hair at @points, 3 numbers each on the body as it was made: cloth lies on it, so much above
 * the skin. */
G_GNUC_INTERNAL
void         _lrg_person_skin_pad     (PersonSkin     *self,
                                       const gfloat   *points,
                                       guint           n);
/* The bones as they are from now on, 16 numbers each, from the body as it was made to the
 * world; @dt: s since the last time.  Nothing is worked out until somebody asks. */
G_GNUC_INTERNAL
void         _lrg_person_skin_pose    (PersonSkin     *self,
                                       const gfloat   *palette,
                                       guint           n_bones,
                                       gfloat          dt);
/* The skin nearest to @point within the reach: a plane n . x = d on it that looks away from
 * the body, and how fast it goes there. */
G_GNUC_INTERNAL
gboolean     _lrg_person_skin_find    (PersonSkin     *self,
                                       const gfloat   *point,
                                       gfloat         *out_plane,
                                       gfloat         *out_velocity);
/* The room that beds, cushions and the like take: 6 numbers each, low and high.  Cloth is not
 * pushed out of somebody down into one: it would get through to the ground below, a corner here
 * and there, and all of it be drawn after. */
G_GNUC_INTERNAL
void         _lrg_person_skin_set_beds (PersonSkin    *self,
                                       GArray         *beds);
/* Gives each vertex of @cloth that is near the ground it has, for a step that ends @ahead s
 * after the pose.  FALSE: it is nowhere near. */
G_GNUC_INTERNAL
void         _lrg_person_skin_set_flesh (PersonSkin   *self,
                                         LrgFlesh       *flesh);
G_GNUC_INTERNAL
gboolean     _lrg_person_skin_hold    (PersonSkin     *self,
                                       LrgCloth       *cloth,
                                       gfloat          ahead);
/* Out of the skin as it is drawn: bones may have gone elsewhere than they were on the way to. */
G_GNUC_INTERNAL
void         _lrg_person_skin_push    (PersonSkin     *self,
                                       LrgCloth       *cloth);
/* Places all over the skin, in the space of the body as it was made, @apart m from each
 * other, between @low and @high: their numbers, and where they are now */
G_GNUC_INTERNAL
GArray *     _lrg_person_skin_spread  (PersonSkin     *self,
                                       const gfloat   *low,
                                       const gfloat   *high,
                                       gfloat          apart);
G_GNUC_INTERNAL
void         _lrg_person_skin_get     (PersonSkin     *self,
                                       guint           place,
                                       gboolean        at_rest,
                                       gfloat         *out_position,
                                       gfloat         *out_normal);
/* m from @point to the nearest corner of the skin, both on the body as it was made */
G_GNUC_INTERNAL
gfloat       _lrg_person_skin_get_room (PersonSkin    *self,
                                       const gfloat   *point);
/* Finds what of one made for hair is near the places of @spots, on the thread that works out
 * @motion and with a copy of how it stands.  @leave: (nullable): 1 for each corner that does not
 * count.  mark (): 1 for each corner that one of @bones moves most; to be freed. */
G_GNUC_INTERNAL
void         _lrg_person_skin_look_later (PersonSkin     *self,
                                          LrgGroomMotion *motion,
                                          GroomSpots     *spots,
                                          const guint8   *leave,
                                          gfloat          grip);
G_GNUC_INTERNAL
guint8 *     _lrg_person_skin_mark    (PersonSkin     *self,
                                       const gboolean *bones);
G_GNUC_INTERNAL
guint        _lrg_person_skin_get_n   (PersonSkin     *self,
                                       guint          *out_triangles);

/* ==== lrg-flesh-component.c ==== */

/* whether a body in physics is a part of them, or what they walk about in */
G_GNUC_INTERNAL
gboolean     _lrg_flesh_component_is_part   (LrgFleshComponent *self,
                                             guint              body);

/* What the people of a level do to a cloth3d before it steps by @step.  Returns at once when
 * nobody there has flesh. */
G_GNUC_INTERNAL
void         _lrg_flesh_component_hold_cloth (LrgWorld3D *world,
                                              LrgCloth   *cloth,
                                              gfloat      step);
/* and before a picture; whether it is another cloth now */
G_GNUC_INTERNAL
gboolean     _lrg_flesh_component_push_cloth (LrgWorld3D *world,
                                              LrgCloth   *cloth);

G_END_DECLS
