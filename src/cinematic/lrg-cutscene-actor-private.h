/* lrg-cutscene-actor-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One entity a cutscene has taken from the game: what it was like, and
 * how it is given back.
 */

#pragma once

#include "lrg-cutscene.h"
#include "../animation/lrg-sequence.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-animator-component3d.h"
#include "../world3d/components/lrg-nav-agent-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/components/lrg-skinned-model-component.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Borrowed properties
 * ========================================================================== */

/* A list of properties set for a while.  Giving back only undoes what is
 * still as it was set, so a change the game made meanwhile survives. */
typedef struct _LrgLoans LrgLoans;

LrgLoans * _lrg_loans_new     (void);
void       _lrg_loans_free    (LrgLoans *self);

/* Sets a boolean, remembering what it was; nothing without such a property */
void       _lrg_loans_boolean (LrgLoans    *self,
                               gpointer     object,
                               const gchar *property,
                               gboolean     value);
void       _lrg_loans_float   (LrgLoans    *self,
                               gpointer     object,
                               const gchar *property,
                               gfloat       value);
void       _lrg_loans_string  (LrgLoans    *self,
                               gpointer     object,
                               const gchar *property,
                               const gchar *value);

/* Remembers a property the sequence is going to animate */
void       _lrg_loans_watch   (LrgLoans    *self,
                               gpointer     object,
                               const gchar *property);

/* Gives everything back and forgets it.  @watched: animated ones too */
void       _lrg_loans_return  (LrgLoans *self,
                               gboolean  watched);

/* Gives back for a moment, and takes again (for a save game) */
void       _lrg_loans_swap    (LrgLoans *self);

/* Puts animated properties back without forgetting them */
void       _lrg_loans_rewind  (LrgLoans *self);

/* ==========================================================================
 * Actors
 * ========================================================================== */

typedef enum /*< skip >*/
{
	ACTOR_MOVED    = 1 << 0,   /* a transform track */
	ACTOR_POSED    = 1 << 1,   /* an animation or bone track */
	ACTOR_ANIMATED = 1 << 2,   /* a property track */
	ACTOR_CAMERA   = 1 << 3    /* a camera cut */
} ActorUse;

typedef struct
{
	gfloat   position[3];
	gfloat   rotation[4];
	gfloat   scale[3];
	gfloat   euler[3];
	gboolean has_euler;
} ActorPlace;

typedef struct
{
	LrgEntity3D             *entity;
	gchar                   *binding;
	guint                    use;       /* ActorUse */
	guint                    hold;      /* LrgCutsceneHold */
	LrgCutsceneHandback      handback;
	LrgCutsceneMark          mark;
	gboolean                 required;
	gboolean                 spawned;   /* made for the cutscene */
	gboolean                 taken;
	gboolean                 gone;      /* from the world, not dropped yet */
	gboolean                 overwritten;   /* a save game was loaded over it:
	                                         * where it is is not ours */

	LrgLoans                *loans;
	LrgEntity3D             *parent;    /* compared, never used */
	ActorPlace               place;     /* local, when taken */
	gfloat                   from_position[3];   /* world, when taken */
	gfloat                   from_rotation[4];
	gpointer                 authored;  /* what camera rigs remember */

	LrgRigidBodyComponent   *body;      /* made kinematic, or NULL */
	gfloat                   linear[3];
	gfloat                   angular[3];

	LrgNavAgentComponent    *agent;
	gboolean                 has_destination;
	gfloat                   destination[3];

	LrgAnimatorComponent3D  *animator;  /* poses a skeleton, or NULL */
	GArray                  *from_pose; /* LrgBonePose, or NULL */
	LrgSkinnedModelComponent *model;    /* plays a clip, or NULL */
	LrgModelAnimState        clip;      /* what it played when taken */

	gdouble                  since;     /* clock its blends start at */
	gboolean                 walking;
	gfloat                   goal[3];
} LrgCutsceneActor;

/* A pose fading out over the game's animation after the cutscene */
typedef struct
{
	LrgAnimatorComponent3D *animator;
	GArray                 *pose;
	gfloat                  time;
	gfloat                  duration;
} LrgCutsceneAfterPose;

LrgCutsceneActor * _lrg_cutscene_actor_new  (LrgEntity3D      *entity,
                                             const gchar      *binding);
void               _lrg_cutscene_actor_free (LrgCutsceneActor *self);

/* Stops AI, physics ... per @self->hold.  @controllers: (element-type GType) */
void     _lrg_cutscene_actor_take    (LrgCutsceneActor *self,
                                      GArray           *controllers);

/* Gives everything back.  @in_world: the entity still is where it was;
 * @velocity: of a body left where the sequence left it */
LrgCutsceneAfterPose *
         _lrg_cutscene_actor_release (LrgCutsceneActor *self,
                                      gboolean          in_world,
                                      const gfloat     *velocity,
                                      gfloat            pose_blend_out);

/* After the sequence was evaluated, @time seconds into it */
void     _lrg_cutscene_actor_blend   (LrgCutsceneActor *self,
                                      gfloat            time,
                                      gfloat            mark_time,
                                      gfloat            pose_time);

/* Shows @time of @clip on a clip-playing model; FALSE when it has none */
gboolean _lrg_cutscene_actor_show_clip (LrgCutsceneActor *self,
                                        const gchar      *clip,
                                        gfloat            clip_time,
                                        gfloat            time,
                                        gfloat            pose_time);

/* Back to where it was taken, without giving it back */
void     _lrg_cutscene_actor_rewind  (LrgCutsceneActor *self);

/* Walks towards the goal; TRUE when there */
gboolean _lrg_cutscene_actor_walk    (LrgCutsceneActor *self,
                                      LrgWorld3D       *world,
                                      gfloat            speed,
                                      gfloat            delta);
void     _lrg_cutscene_actor_stop_walking (LrgCutsceneActor *self);

/* As the game had it, for a save game; call again to go back */
void     _lrg_cutscene_actor_swap    (LrgCutsceneActor *self,
                                      gboolean          to_game);

/* TRUE while it still blends */
gboolean _lrg_cutscene_after_pose_step (LrgCutsceneAfterPose *self,
                                        gfloat                delta);
void     _lrg_cutscene_after_pose_free (gpointer              self);

gfloat   _lrg_cutscene_smooth        (gfloat t);

G_END_DECLS
