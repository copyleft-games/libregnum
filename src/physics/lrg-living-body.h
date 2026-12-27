/* lrg-living-body.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLivingBody - somebody who tries to stay up: a ragdoll with muscles of limited
 * strength, who sways, steps, stumbles, falls with the hands ahead and gets up again.
 * What holds them up goes through their feet.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../animation/lrg-rig.h"
#include "../substance/lrg-anatomy.h"
#include "../substance/lrg-body-build.h"
#include "lrg-ragdoll.h"

G_BEGIN_DECLS

/**
 * LrgLivingState:
 * @LRG_LIVING_STANDS: on both feet or on the one that is left, swaying at most
 * @LRG_LIVING_STEPS: a foot is on its way to where it is needed
 * @LRG_LIVING_FLIES: nothing under the feet, and not falling over: a jump
 * @LRG_LIVING_FALLS: no foot can get there in time; hands go to the ground, the head away
 * @LRG_LIVING_LIES: on the ground, and awake
 * @LRG_LIVING_RISES: getting up
 * @LRG_LIVING_LIMP: no muscle does anything: out cold, or dead
 *
 * What a living body is doing.
 *
 * Since: 0.40
 */
typedef enum
{
	LRG_LIVING_STANDS,
	LRG_LIVING_STEPS,
	LRG_LIVING_FLIES,
	LRG_LIVING_FALLS,
	LRG_LIVING_LIES,
	LRG_LIVING_RISES,
	LRG_LIVING_LIMP
} LrgLivingState;

LRG_AVAILABLE_IN_ALL
GType lrg_living_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIVING_STATE (lrg_living_state_get_type ())

/**
 * LrgLivingRegion:
 * @LRG_LIVING_REGION_NECK: neck and head
 * @LRG_LIVING_REGION_TRUNK: back and belly
 * @LRG_LIVING_REGION_ARM_L: the left arm with its shoulder
 * @LRG_LIVING_REGION_ARM_R: the right one
 * @LRG_LIVING_REGION_LEG_L: the left leg with its hip
 * @LRG_LIVING_REGION_LEG_R: the right one
 *
 * Muscles that are hurt, tired or strong together.
 *
 * Since: 0.40
 */
typedef enum
{
	LRG_LIVING_REGION_NECK,
	LRG_LIVING_REGION_TRUNK,
	LRG_LIVING_REGION_ARM_L,
	LRG_LIVING_REGION_ARM_R,
	LRG_LIVING_REGION_LEG_L,
	LRG_LIVING_REGION_LEG_R
} LrgLivingRegion;

LRG_AVAILABLE_IN_ALL
GType lrg_living_region_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIVING_REGION (lrg_living_region_get_type ())

/**
 * LRG_LIVING_N_REGIONS:
 *
 * How many there are.
 *
 * Since: 0.40
 */
#define LRG_LIVING_N_REGIONS (6)

/**
 * lrg_physics_asset_new_for_person:
 * @rig: the bones of a person, looking along +x with the feet at y = 0
 * @mass: kg
 * @female: 0 for a man's shares of weight, 1 for a woman's
 * @error: return location, or %NULL
 *
 * The parts of somebody who can stand: weights as measured, joints that go as far as a
 * person's, feet with soles.
 *
 * Returns: (transfer full) (nullable): the asset, or %NULL when the bones are none of a
 *   person's
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgPhysicsAsset * lrg_physics_asset_new_for_person (LrgRig   *rig,
                                                    gdouble   mass,
                                                    gdouble   female,
                                                    GError  **error);

/**
 * lrg_physics_asset_new_for_build:
 * @rig: the bones of a person, looking along +x with the feet at y = 0
 * @build: how they are built; its height should be that of @rig
 * @error: return location, or %NULL
 *
 * lrg_physics_asset_new_for_person() with parts as heavy and as thick as in somebody of that
 * build.  Set #LrgLivingBody:body-mass to lrg_body_build_get_muscle_mass() for their strength.
 *
 * Returns: (transfer full) (nullable): the asset, or %NULL when the bones are none of a
 *   person's
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgPhysicsAsset * lrg_physics_asset_new_for_build (LrgRig              *rig,
                                                   const LrgBodyBuild  *build,
                                                   GError             **error);

#define LRG_TYPE_LIVING_BODY (lrg_living_body_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLivingBody, lrg_living_body, LRG, LIVING_BODY, GObject)

/**
 * lrg_living_body_new:
 * @ragdoll: a ragdoll with the parts of a person, in a world
 * @error: return location, or %NULL
 *
 * Gives a ragdoll muscles and the will to stay up, from the next step of its world on
 * until the object is gone.  The ragdoll keeps its mode, which is best
 * %LRG_RAGDOLL_PASSIVE.
 *
 * Returns: (transfer full) (nullable): the living body, or %NULL when hips, legs or feet
 *   are missing, or the ragdoll is in no world
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgLivingBody * lrg_living_body_new (LrgRagdoll  *ragdoll,
                                     GError     **error);

/**
 * lrg_living_body_get_ragdoll:
 * @self: a #LrgLivingBody
 *
 * Returns: (transfer none): what it moves
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRagdoll * lrg_living_body_get_ragdoll (LrgLivingBody *self);

/**
 * lrg_living_body_get_state:
 * @self: a #LrgLivingBody
 *
 * Returns: what it is doing
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgLivingState lrg_living_body_get_state (LrgLivingBody *self);

/**
 * lrg_living_body_set_pose:
 * @self: a #LrgLivingBody
 * @pose: (nullable): bones as an animation has them, or %NULL to stand with the arms down
 *
 * What the muscles over the hips pull towards while nothing is wrong.  Legs go by where
 * the feet are.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_living_body_set_pose (LrgLivingBody *self,
                               LrgSkeleton   *pose);

/**
 * lrg_living_body_push:
 * @self: a #LrgLivingBody
 * @bone: the bone whose part is pushed
 * @impulse: (array fixed-size=3): N s in the world
 * @at: (array fixed-size=3) (nullable): where, in the world; %NULL for the middle of it
 *
 * Pushes them there with this.  An ordinary body that hits them does the same by itself.
 *
 * Returns: %FALSE when there is no such part
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_body_push (LrgLivingBody *self,
                               const gchar   *bone,
                               const gfloat  *impulse,
                               const gfloat  *at);

/**
 * lrg_living_body_set_region_strength:
 * @self: a #LrgLivingBody
 * @region: which muscles
 * @share: of what a healthy person has there: 1; 0 when they do nothing any more
 *
 * A broken leg, a trained arm.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_living_body_set_region_strength (LrgLivingBody   *self,
                                          LrgLivingRegion  region,
                                          gfloat           share);

/**
 * lrg_living_body_get_region_strength:
 * @self: a #LrgLivingBody
 * @region: which muscles
 *
 * Returns: the share that was set
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_living_body_get_region_strength (LrgLivingBody   *self,
                                            LrgLivingRegion  region);

/**
 * LrgLivingLoss:
 * @LRG_LIVING_LOSS_NONE: nothing
 * @LRG_LIVING_LOSS_ALL: every muscle at once: the brain, or the spine of the neck
 * @LRG_LIVING_LOSS_LEG_L: the left leg does not bear any more
 * @LRG_LIVING_LOSS_LEG_R: the right one
 * @LRG_LIVING_LOSS_LEGS: both: the spine of the back
 * @LRG_LIVING_LOSS_ARM_L: the left arm hangs, and holds nothing
 * @LRG_LIVING_LOSS_ARM_R: the right one
 *
 * What a body cannot do any more, at once.  What the loss of blood takes comes over time
 * and is #LrgLivingBody:strength.
 *
 * Since: 0.40
 */
typedef enum /*< flags >*/
{
	LRG_LIVING_LOSS_NONE = 0,
	LRG_LIVING_LOSS_ALL = 1 << 0,
	LRG_LIVING_LOSS_LEG_L = 1 << 1,
	LRG_LIVING_LOSS_LEG_R = 1 << 2,
	LRG_LIVING_LOSS_LEGS = (1 << 1) | (1 << 2),
	LRG_LIVING_LOSS_ARM_L = 1 << 3,
	LRG_LIVING_LOSS_ARM_R = 1 << 4
} LrgLivingLoss;

LRG_AVAILABLE_IN_ALL
GType lrg_living_loss_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_LIVING_LOSS (lrg_living_loss_get_type ())

/**
 * lrg_living_loss_of_track:
 * @track: the way of a bullet through somebody
 * @height: m, how tall they are; 0 for 1.76
 *
 * What fails by what was hit: bones and tissues as #LrgAnatomy has them, and the cord in
 * the spine.  Without a bone that broke, a limb still does what it did.
 *
 * Returns: what is lost at once
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgLivingLoss lrg_living_loss_of_track (const LrgWoundTrack *track,
                                        gdouble              height);

/**
 * lrg_living_body_lose:
 * @self: a #LrgLivingBody
 * @loss: what does not work any more
 *
 * It stays so until lrg_living_body_set_region_strength() or #LrgLivingBody:awake says
 * something else.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_living_body_lose (LrgLivingBody *self,
                           LrgLivingLoss  loss);

/**
 * lrg_living_body_flinch:
 * @self: a #LrgLivingBody
 * @bone: the bone whose part is hit
 * @at: (array fixed-size=3): where, in the world
 * @direction: (array fixed-size=3): the way it came, in the world
 * @drama: how much of it: 0 for somebody of stone, 1 for most, 2 for the stage
 * @seed: of the luck in it; the same gives the same
 *
 * What somebody does who is hurt: a behaviour that is chosen, not physics.  After 0.15 to
 * 0.3 s the trunk twists away or towards, bends over the place, a hand goes to it, and a
 * step or two follow; with their own muscles, over their own feet, so it can make them
 * fall.  What the blow itself does is lrg_living_body_push().
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_living_body_flinch (LrgLivingBody *self,
                             const gchar   *bone,
                             const gfloat  *at,
                             const gfloat  *direction,
                             gfloat         drama,
                             guint          seed);

/**
 * lrg_living_body_get_balance:
 * @self: a #LrgLivingBody
 * @center: (out caller-allocates) (array fixed-size=3) (optional): the centre of mass
 * @velocity: (out caller-allocates) (array fixed-size=3) (optional): its velocity, m/s
 * @capture: (out caller-allocates) (array fixed-size=3) (optional): the capture point:
 *   where a foot would have to stand for the body to come to rest over it
 *
 * Returns: how far the capture point is outside of the feet, m; 0 within them
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_living_body_get_balance (LrgLivingBody *self,
                                    gfloat        *center,
                                    gfloat        *velocity,
                                    gfloat        *capture);

/**
 * lrg_living_body_get_foot_force:
 * @self: a #LrgLivingBody
 * @foot: 0 for the left one, 1 for the right one
 *
 * Returns: N the ground gave it in the last step of the world, across the ground
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_living_body_get_foot_force (LrgLivingBody *self,
                                       guint          foot);

/**
 * lrg_living_body_get_joint_torque:
 * @self: a #LrgLivingBody
 * @bone: a bone with a joint to its parent
 * @torque: (out caller-allocates) (array fixed-size=3): N m of the muscles over it in the
 *   last step, about the axes of the joint
 *
 * Returns: %FALSE when there is no such joint
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_body_get_joint_torque (LrgLivingBody *self,
                                           const gchar   *bone,
                                           gfloat        *torque);

/**
 * lrg_living_body_is_busy:
 * @self: a #LrgLivingBody
 *
 * Returns: whether it is still about something: a flinch, a turn, a foot that stands
 *   badly
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_body_is_busy (LrgLivingBody *self);

/**
 * lrg_living_body_get_tiredness:
 * @self: a #LrgLivingBody
 * @region: which muscles
 *
 * Returns: 0 when they are fresh, 1 when nothing is left in the most tired of them
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_living_body_get_tiredness (LrgLivingBody   *self,
                                      LrgLivingRegion  region);

/**
 * lrg_living_body_set_tiredness:
 * @self: a #LrgLivingBody
 * @region: which muscles
 * @share: 0 .. 1
 *
 * Somebody who comes from a long run.  It rests from there.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_living_body_set_tiredness (LrgLivingBody   *self,
                                    LrgLivingRegion  region,
                                    gfloat           share);

/**
 * lrg_living_body_get_help_used:
 * @self: a #LrgLivingBody
 *
 * How much of keeping the trunk upright came from nowhere (#LrgLivingBody:help) and not
 * from the feet, since it was made.
 *
 * Returns: 0 .. 1; 0 without that help
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_living_body_get_help_used (LrgLivingBody *self);

/**
 * lrg_living_body_get_rise_help_used:
 * @self: a #LrgLivingBody
 *
 * Returns: N s that came from nowhere the last time they got up
 *   (#LrgLivingBody:rise-help); 0 without that help
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_living_body_get_rise_help_used (LrgLivingBody *self);

/**
 * lrg_living_body_get_hold:
 * @self: a #LrgLivingBody
 * @hand: 0 for the left one, 1 for the right one
 * @out_body: (out) (optional): the body it holds on to
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional): where, in the world
 * @out_force: (out) (optional): N it pulled with in the last step
 *
 * What a hand holds on to (#LrgLivingBody:grip).
 *
 * Returns: %FALSE when it holds nothing; then nothing is written
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_body_get_hold (LrgLivingBody *self,
                                   guint          hand,
                                   guint         *out_body,
                                   gfloat        *out_position,
                                   gfloat        *out_force);

/**
 * lrg_living_body_save:
 * @self: a #LrgLivingBody
 *
 * Where every part is, how fast, and what it is about to do.  The bytes are the same on
 * every machine.  What hands hold on to is not in it: they take hold again.
 *
 * Returns: (transfer full): for lrg_living_body_load()
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_living_body_save (LrgLivingBody *self);

/**
 * lrg_living_body_load:
 * @self: a #LrgLivingBody of the same asset
 * @data: from lrg_living_body_save()
 * @error: return location, or %NULL
 *
 * It goes on from there.  What the solver of the world remembers of its contacts is not
 * in it, so it goes on nearly, not to the last bit, as the one that was saved did.
 *
 * Returns: %FALSE with @error set and nothing changed when it is no such data
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_living_body_load (LrgLivingBody  *self,
                               GBytes         *data,
                               GError        **error);

/**
 * lrg_living_body_get_n_steps:
 * @self: a #LrgLivingBody
 *
 * Returns: steps taken so far
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_living_body_get_n_steps (LrgLivingBody *self);

G_END_DECLS
