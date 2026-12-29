/* lrg-muscle-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The muscles over one joint of a living body, and how strong such muscles are.  Not
 * installed.
 */

#pragma once

#include "lrg-contact-solver.h"
#include "lrg-joint.h"

G_BEGIN_DECLS

/* Muscles over one joint: a torque about its three axes (those of the frame of the joint
 * in its first body) that never is more than the muscles have.  What is asked for is a
 * torque, a pull towards a pose and a resistance to speed, solved together with contacts
 * and joints, so that stiff ones are stable at any step. */
#define LRG_TYPE_MUSCLE (_lrg_muscle_get_type ())
G_DECLARE_FINAL_TYPE (LrgMuscle, _lrg_muscle, LRG, MUSCLE, LrgPhysicsConstraint)

struct _LrgMuscle
{
	LrgPhysicsConstraint parent_instance;

	/* the joint */
	gfloat frame_a[4];
	gfloat frame_b[4];

	/* what is asked for */
	gfloat target[4];       /* the second frame in the first */
	gfloat torque[3];       /* N m, by itself */
	gfloat stiffness[3];    /* N m/rad towards the target */
	gfloat damping[3];      /* N m s/rad */
	gfloat most[3][2];      /* N m: the least (negative) and the most */

	/* the tissue about it, of who is limp: the torque where it is now, how that grows, a brake */
	gboolean slack;
	gfloat tissue[3];
	gfloat firm[3];
	gfloat brake[3];

	/* what came of it */
	gfloat gave[3];         /* N m in the last step */

	/* while a step is solved */
	gfloat axis[3][3];
	gfloat mass[3];
	gfloat soft[3];
	gfloat bias[3];
	gfloat least[3];
	gfloat largest[3];
	gfloat impulse[3];
	gfloat slack_mass[3];
	gfloat slack_soft[3];
	gfloat slack_bias[3];
	gfloat slack_impulse[3];
};

G_GNUC_INTERNAL LrgMuscle * _lrg_muscle_new (LrgJoint *joint);

/* --- how strong --- */

typedef enum
{
	LRG_MUSCLE_HIP_EXTENSION,
	LRG_MUSCLE_HIP_FLEXION,
	LRG_MUSCLE_KNEE_EXTENSION,
	LRG_MUSCLE_KNEE_FLEXION,
	LRG_MUSCLE_ANKLE_DOWN,       /* plantar flexion */
	LRG_MUSCLE_ANKLE_UP,         /* dorsiflexion */
	LRG_MUSCLE_HIP_SIDE,
	LRG_MUSCLE_HIP_TURN,
	LRG_MUSCLE_ANKLE_SIDE,
	LRG_MUSCLE_ANKLE_TURN,
	LRG_MUSCLE_TRUNK_EXTENSION,
	LRG_MUSCLE_TRUNK_FLEXION,
	LRG_MUSCLE_TRUNK_SIDE,
	LRG_MUSCLE_TRUNK_TURN,
	LRG_MUSCLE_NECK,
	LRG_MUSCLE_SHOULDER,
	LRG_MUSCLE_SHOULDER_TURN,
	LRG_MUSCLE_ELBOW_FLEXION,
	LRG_MUSCLE_ELBOW_EXTENSION,
	LRG_MUSCLE_WRIST,
	LRG_N_MUSCLES
} LrgMuscleKind;

/* N m a grown up of @mass kg and @height m gives at most, @angle rad (flexion is
 * positive, 0 stands straight) and @speed rad/s, positive when the muscle shortens.
 * @female 0 .. 1. */
G_GNUC_INTERNAL gdouble _lrg_muscle_get_strength (LrgMuscleKind kind,
                                                  gdouble       mass,
                                                  gdouble       height,
                                                  gdouble       female,
                                                  gdouble       angle,
                                                  gdouble       speed);

/* Tiredness: active, tired and resting parts of a muscle, together 1. */
typedef struct
{
	gfloat active;
	gfloat tired;
} LrgMuscleRest;

/* @load: 0 .. 1 of the strength that is used.  @tires, @rests: per second. */
G_GNUC_INTERNAL void _lrg_muscle_rest_advance (LrgMuscleRest *self,
                                               gdouble        load,
                                               gdouble        tires,
                                               gdouble        rests,
                                               gdouble        dt);
/* per second, for ankle, knee, trunk (hips with it), shoulder, elbow, hand */
G_GNUC_INTERNAL void _lrg_muscle_get_fatigue (LrgMuscleKind  kind,
                                              gdouble       *tires,
                                              gdouble       *rests);

G_END_DECLS
