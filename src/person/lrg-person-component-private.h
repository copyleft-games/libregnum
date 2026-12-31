/* lrg-person-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What wounds and living bodies need of somebody.  Not installed.
 */

#pragma once

#include "../animation/lrg-rig-private.h"
#include "../world3d/components/lrg-skinned-model-component.h"
#include "lrg-person-component.h"

G_BEGIN_DECLS

/* 16 numbers a bone, from the body as it was made to the entity; NULL without a pose. */
G_GNUC_INTERNAL
const gfloat *_lrg_person_component_get_palette       (LrgPersonComponent *self,
                                                       guint              *out_n_bones);
/* Another material for a part of this one person; NULL for that of all who look so. */
G_GNUC_INTERNAL
void          _lrg_person_component_set_part_material (LrgPersonComponent *self,
                                                       guint               part,
                                                       LrgMaterial        *material);
/* A push at a bone, in radians a second about the axes of the world: it gives way and
 * comes back, as a spring.  A reaction of the animation, not a body in physics. */
G_GNUC_INTERNAL
void          _lrg_person_component_push_bone         (LrgPersonComponent *self,
                                                       guint               bone,
                                                       const gfloat       *spin);

/* Poses the bones in place of a motion graph: @local has the rest pose and gets the new one,
 * @root is where the body is in the world, @scale how large its entity makes it. */
typedef void (*LrgPersonPoser) (LrgPersonComponent *self,
                                LrgRig             *rig,
                                const LrgBonePose  *root,
                                gfloat              scale,
                                gfloat              delta,
                                LrgBonePose        *local,
                                gpointer            user_data);

/* NULL for none. */
G_GNUC_INTERNAL
void          _lrg_person_component_set_poser         (LrgPersonComponent *self,
                                                       LrgPersonPoser      poser,
                                                       gpointer            user_data);
/* Puts the legs where feet are: called with each update after the animation, before arms that
 * reach.  @local comes as the animation wants it, @world has the same in the space of the
 * body, and both have to fit each other when it returns.  NULL: nobody. */
typedef void (*LrgPersonFeetFunc) (LrgPersonComponent *self,
                                   LrgRig             *rig,
                                   const LrgBonePose  *root,
                                   gfloat              scale,
                                   gfloat              delta,
                                   LrgBonePose        *local,
                                   LrgBonePose        *world,
                                   gpointer            data);
G_GNUC_INTERNAL
void          _lrg_person_component_set_feet          (LrgPersonComponent *self,
                                                       LrgPersonFeetFunc   func,
                                                       gpointer            data);
/* The same for arms, after the legs: a shooter3d holds a gun with them. */
G_GNUC_INTERNAL
void          _lrg_person_component_set_arms          (LrgPersonComponent *self,
                                                       LrgPersonFeetFunc   func,
                                                       gpointer            data);
/* A hand round a bar, all in the world. */
typedef struct
{
	gfloat   at[3];          /* on the middle line of the bar, where the middle of the hand is */
	gfloat   along[3];       /* of the bar, towards the thumb */
	gfloat   want[3];        /* where the fingers point before they close */
	gfloat   palm[3];        /* where the palm looks */
	gfloat   thick;          /* m, half of the bar */
	gfloat   weight;         /* 0 to 1 */
	gboolean finger;         /* the index finger is on a trigger at @trigger */
	gfloat   trigger[3];
	gfloat   upright[3];  /* along the trigger */
	gfloat   elbow[3];    /* where the elbow points; 0, 0, 0: as it likes */
} PersonGrip;

/* Only from within a function of _lrg_person_component_set_arms(). @side: 0 the left hand */
G_GNUC_INTERNAL
void          _lrg_person_component_grip              (LrgPersonComponent *self,
                                                       guint               side,
                                                       const PersonGrip   *grip);
/* Somebody else has the body: called with each update, after the animation and before
 * hair and skirts, to write into @local and @root what is to be seen.  @local comes as the
 * animation wants it.  Strength that goes is theirs then too.  NULL: nobody. */
typedef void (*LrgPersonTakeFunc) (LrgPersonComponent *self,
                                   LrgBonePose        *local,
                                   LrgBonePose        *root,
                                   gfloat              delta,
                                   gpointer            data);
G_GNUC_INTERNAL
void          _lrg_person_component_set_taken         (LrgPersonComponent *self,
                                                       LrgPersonTakeFunc   func,
                                                       gpointer            data);
/* The bones as they were drawn last, in @out_root in the world, and the velocity of all of
 * it; NULL before there is a body. */
G_GNUC_INTERNAL
LrgRig       *_lrg_person_component_peek              (LrgPersonComponent *self,
                                                       const LrgBonePose **out_local,
                                                       LrgBonePose        *out_root,
                                                       gfloat             *out_velocity);
/* The entity was put where the body is: nobody walked there. */
G_GNUC_INTERNAL
void          _lrg_person_component_settle            (LrgPersonComponent *self);


/* Somebody who moves the skin on the bones: @moved comes at the end of each update, with
 * all bones where they are drawn; @shown before each picture, with the model that will be
 * drawn, its parts (guint for each mesh) and how far it is from the eye. */
typedef struct
{
	void (*moved) (LrgPersonComponent *self,
	               gfloat              delta,
	               gpointer            data);
	void (*shown) (LrgPersonComponent *self,
	               GrlModel           *model,
	               guint               level,
	               gfloat              distance,
	               gpointer            data);
} LrgPersonSkinClass;
G_GNUC_INTERNAL
void          _lrg_person_component_set_skin          (LrgPersonComponent       *self,
                                                       const LrgPersonSkinClass *klass,
                                                       gpointer                  data);
/* the component that draws them; nullable */
G_GNUC_INTERNAL
LrgSkinnedModelComponent *_lrg_person_component_get_model (LrgPersonComponent *self);
/* the hair of their own that swings; nullable */
G_GNUC_INTERNAL
struct _PersonHair       *_lrg_person_component_get_hair  (LrgPersonComponent *self);

/* What they wear in place of what their file says: a name for lrg_headwear_new_for_name (),
 * "none", or NULL for the file.  The body is made anew. */
G_GNUC_INTERNAL
void _lrg_person_component_set_wears (LrgPersonComponent *self,
                                      const gchar        *name,
                                      gfloat              spare,
                                      const gfloat       *tilt,
                                      const gfloat       *place);
/* A part that is worn is not there any more, or is back. */
G_GNUC_INTERNAL
void _lrg_person_component_take_off  (LrgPersonComponent *self,
                                      guint               part,
                                      gboolean            off,
                                      gfloat              flat_time);
/* how flat the hair still is, 1 .. 0 */
G_GNUC_INTERNAL
gfloat _lrg_person_component_get_flat (LrgPersonComponent *self);

/* LrgPersonComponent:wind */
G_GNUC_INTERNAL
void _lrg_person_component_get_wind (LrgPersonComponent *self,
                                     gfloat             *out);

G_END_DECLS
