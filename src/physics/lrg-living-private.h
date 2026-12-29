/* lrg-living-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of LrgLivingBody share: lrg-living-body.c (the object, what it feels and
 * what the muscles give), lrg-living-balance.c (feet, steps), lrg-living-fall.c (arms and
 * head on the way down, getting up).  Not installed.
 */

#pragma once

#include "lrg-living-body.h"
#include "lrg-limb-touch-private.h"
#include "lrg-muscle-private.h"

G_BEGIN_DECLS

#define LIVING_MAX_PARTS (32)
#define RISE_POSES (6)
#define RISE_AGAIN (3)
/* s; hip, knee and ankle of the upper leg (that of the side that comes over in a roll)
 * and of the other; legs apart, back ahead, back turned, hips to the side, arms ahead of
 * down, arms out, elbows; rad */
#define RISE_NUMBERS (14)
#define RISE_STAGES (6)       /* the last one of lrg-living-rise.c */
#define MOST_TRIES (4)         /* to get up, then it stays down */
#define LIVING_DELAY (32)      /* substeps that are remembered */

/* the parts that somebody has; those with a side have .L first */
typedef enum
{
	ROLE_HIPS,
	ROLE_TRUNK,
	ROLE_NECK,
	ROLE_HEAD,
	ROLE_UPPER_ARM,
	ROLE_UPPER_ARM_R,
	ROLE_FOREARM,
	ROLE_FOREARM_R,
	ROLE_HAND,
	ROLE_HAND_R,
	ROLE_THIGH,
	ROLE_THIGH_R,
	ROLE_SHANK,
	ROLE_SHANK_R,
	ROLE_FOOT,
	ROLE_FOOT_R,
	N_ROLES
} LivingRole;

typedef struct
{
	/* what it is */
	guint       body;
	gint        parent;
	LivingRole  role;
	guint32     below;         /* itself and what hangs on it */
	LrgJoint   *joint;         /* nullable, the ragdoll's */
	LrgMuscle  *muscle;        /* nullable, ours */
	gfloat      anchor[3];     /* of the joint in this body */
	gfloat      bind[3];       /* its origin in the bind pose */
	gfloat      rest[4];       /* its orientation in the bind pose */
	gfloat      frame_a[4];
	gfloat      frame_b[4];
	gfloat      inertia[3];
	gfloat      wanted[4];     /* the joint in the pose that was asked for */
	gint        region;
	LrgMuscleRest rests[3];

	/* how it is */
	gfloat      mass;
	gfloat      at[3];         /* centre of mass */
	gfloat      q[4];
	gfloat      v[3];
	gfloat      w[3];
	gfloat      pivot[3];
	gfloat      angle[3];      /* of the joint, rad */
	gfloat      speed[3];
	gfloat      wa[4];         /* the frame of the joint in the parent, in the world */

	/* what the muscles are to do */
	gfloat      aim[4];
	gfloat      stiff;
	gfloat      damp;
	gfloat      torque[3];     /* N m in the frame of the joint, as asked */
	gfloat      act[3];        /* and as the muscles are at it */
} LivingPart;

typedef struct
{
	gint     thigh, shank, foot;
	gfloat   upper, lower;         /* lengths, m */
	gfloat   thigh_way[3];         /* hip to knee in the bind pose, a unit vector */
	gfloat   shank_way[3];
	gfloat   ankle[3];             /* in the foot's body */
	gfloat   half[3];              /* of the box of the foot */
	gfloat   reach;                /* m, of the leg when it is straight */

	gboolean down;                 /* bears on something */
	gfloat   normal[3];
	gfloat   under[3];             /* the velocity of what is under it */
	gfloat   grip;                 /* friction */
	gfloat   force;                /* N, last step */
	guint    ground;               /* the body */
	gfloat   sole[3];              /* the middle of the sole in the world */
	gfloat   ahead[3];             /* where the toes point, level */
	gfloat   load;                 /* its share of the weight that is asked for */

	gfloat   wrench[3];            /* N that the ground is to give */
	gfloat   press[3];             /* and where */
	gfloat   twist;                /* N m about up */
} LivingLeg;

/* what a hand holds with: at a place, no harder than it can */
#define LRG_TYPE_GRIP (_lrg_grip_get_type ())
G_DECLARE_FINAL_TYPE (LrgGrip, _lrg_grip, LRG, GRIP, LrgPhysicsConstraint)

struct _LrgGrip
{
	LrgPhysicsConstraint parent_instance;

	gfloat local[2][3];                /* the place in the hand, and in what it holds */
	gfloat way_local[3];               /* of the bar, there */
	gfloat most;                       /* N across it */
	gfloat slipped;                    /* m */
	gfloat force[3];                   /* N the hand pulls it with */

	gfloat arm[2][3];
	gfloat axis[3][3];
	gfloat off[3];
	gfloat mass[3];
	gfloat soft[3];
	gfloat bias[3];
	gfloat impulse[3];
};

typedef struct
{
	gboolean      reaches;             /* is on its way */
	guint         body;
	gfloat        at_local[3];
	gfloat        way_local[3];
	gfloat        share;               /* of what a hand holds on a round bar */
	gfloat        looked;              /* s until it looks again */
	gfloat        wait;                /* s after it lost it */
	gfloat        calm;                /* s nothing has needed it */
	LrgMuscleRest rest;
	LrgGrip      *hold;                /* nullable: it holds */
} LivingGrip;

struct _LrgLivingBody
{
	GObject parent_instance;

	LrgRagdoll       *ragdoll;
	LrgDynamicsWorld *world;
	gulong            before;
	gboolean          stepping;        /* before_substep () is at work: changes are told at its end */
	LrgLivingState    told;
	LivingPart        parts[LIVING_MAX_PARTS];
	guint             n;
	gint              role[N_ROLES];
	gint              top;             /* the part of the trunk that the arms hang on */
	LivingLeg         legs[2];

	/* settings */
	gfloat   strength;
	gfloat   female;
	gfloat   height;
	gfloat   body_mass;                /* kg its muscles are made for; what it weighs is mass */
	/* how it is built, all 1 for 75 kg at 1.76 m */
	gfloat   size;                     /* times lengths: how long its legs are */
	gfloat   pace;                     /* times times: the root of that */
	gfloat   heavy;                    /* times moments: what it weighs, with its load, times size */
	gfloat   leg_heavy[2];             /* times what it takes to swing a leg: its inertia about the hip */
	gfloat   weighed;                  /* kg when that was worked out */
	gfloat   reaction;
	gfloat   help;                     /* N m at most about the hips, 0 */
	gfloat   grip;                     /* times a person's grip, 0: hands hold nothing */
	LivingGrip grips[2];
	gfloat   tone_time;                /* s in which muscles let go of who is limp, 0: at once */
	gfloat   tissue;                   /* times what the tissue of a limp body pulls with, 0 */
	gfloat   sway;                     /* times how wrongly somebody who stands feels where they are, 0 */
	guint    sway_seed;                /* counts on with each step */
	gfloat   sway_at[2][2];            /* m ahead and aside: as felt, and where that wanders to */
	gfloat   rise_help;                /* share of holding up while getting up, 0 */
	gfloat   rise_lifted;              /* N s of it, this time */
	gfloat   region[LRG_LIVING_N_REGIONS];
	gboolean awake;
	gboolean tires;
	gboolean rises;

	/* what is felt */
	gfloat   up[3];
	gfloat   gravity;
	gfloat   mass;
	gfloat   com[3];
	gfloat   vel[3];
	gfloat   spin[3];                  /* kg m2/s about it */
	gfloat   last_vel[3];
	gfloat   expected[3];              /* m/s2 */
	gfloat   surprise[LIVING_DELAY][3];
	guint    surprises;
	gfloat   felt_vel[3];
	gfloat   felt_com[3];
	gfloat   ahead[3];                 /* where it looks, level */
	gfloat   ground[3];                /* the velocity of what it stands on */

	/* what it does */
	LrgLivingState state;
	gfloat   since;                    /* s in this state */
	gint     swing;                    /* the leg in the air, -1 */
	gboolean swing_off;                /* it has left the ground */
	gboolean swing_aimed;              /* its joints have been told where to go */
	gfloat   swing_aim[3][4];          /* where, the step before */
	gint     shift;                    /* the leg the weight goes to before the other is lifted, -1 */
	gfloat   landed_high;              /* m over the soles where the landing is to have ended */
	guint    legs_pass;                /* bits: which limbs of one leg go through which of the other */
	gboolean crossing;                 /* the foot that swings is not past the other one yet */
	gfloat   passing;                  /* s since they began to */
	LrgLimbTouch *leg_touch[9];        /* by the bits of legs_pass */
	LrgLimbTouch *arm_touch[2];        /* upper arms on the ribs; nullable */
	gboolean swing_dropped;            /* just down again, where it is */
	gfloat   shifted;                  /* 0 .. 1 of the way over that foot */
	gfloat   swing_done;               /* 0 .. 1 of its way */
	gfloat   swing_time;               /* s since it was chosen */
	gfloat   swing_lift;               /* s it takes to take the weight off */
	gfloat   swing_all;                /* s to be down */
	gfloat   swing_from[3];
	gfloat   swing_to[3];
	gboolean swing_calm;               /* only to stand better */
	gint     follow;                   /* the leg that comes after the one that caught him, -1 */
	gfloat   follow_time;              /* s since a foot landed last */
	gboolean closing;                  /* the leg in the air is that one */
	gboolean again;                    /* the leg in the air had to go right after another */
	gboolean backwards;                /* he goes backwards with it: another way to step */
	gfloat   hips_turn;                /* rad to the left that the hips go round with a leg that crosses */
	gfloat   hips_turn_to;
	gfloat   missing;                  /* m the step will be short of where it is needed */
	gfloat   airborne;                 /* s without ground */
	gfloat   steady;                   /* s without need */
	guint    steps;
	gfloat   stand[3];                 /* where the centre of mass is to be */
	gfloat   high;                     /* m of it over the soles when it stands */
	gfloat   lean[2];                  /* rad the trunk is bent for balance: ahead, aside */
	gfloat   need[3];                  /* how far the capture point is out of the feet */
	gfloat   sank;                     /* m/s down, the fastest of the last moments */
	gfloat   carried;                  /* 0 .. 1: something bears who fell, and the tension goes */
	gfloat   lost;                     /* 0 .. 1, how much of a fall it is */
	gfloat   arm_way;                  /* -1 .. 1: which leg steps, as the arms go along with it */
	gfloat   worry;                    /* 0 .. 1, arms out */
	gfloat   crouch;                   /* s that it may go down deep after a landing */
	gfloat   last_fall[3];             /* m/s before this step */
	gfloat   help_used;                /* N m s */
	gfloat   muscles_used;

	/* what they do themselves when they are hit (lrg-living-hit.c) */
	struct
	{
		gfloat wait;                   /* s until it begins */
		gfloat left;                   /* s it goes on, and the hand stays */
		gfloat hold;
		gfloat now;                    /* 0 .. 1, eased */
		gfloat twist;                  /* rad of the trunk about up */
		gfloat turn;                   /* rad, by steps */
		gfloat bend;                   /* rad ahead */
		gfloat drift[3];               /* m/s */
		gint   hand;                   /* that goes there, -1 */
		gint   part;
		gfloat place[3];
	} flinch;
	gfloat   turn_wish;                /* rad about up the feet are still to turn */

	gboolean rise_mirrored;            /* over the left side and not over the right */
	guint    rise_pose;
	guint    rise_stage;
	gfloat   rise_hands[2][3];         /* where the hands are to stand */
	gfloat   rise_flat;                /* 0 .. 1: how much of the roll is over */
	gfloat   rise_time;
	gboolean rise_again;               /* once more, from the side */
	gboolean rise_turned;              /* has turned on the knees for want of room */
	gfloat   rise_turn;                /* rad about up he is still to */
	guint    rise_front;               /* the leg that goes ahead */
	gfloat   rise_from[3];             /* where the weight was as that began */
	gfloat   rise_high;                /* m the weight is to be over the foot */
	guint    tries;
	gfloat   low;                      /* m it stands lower than it will, as it gets up */
	gfloat   stooped;                  /* rad it is bent ahead then */
};


/* --- vectors --- */

static inline gfloat
v3_dot (const gfloat *a, const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void
v3_cross (const gfloat *a, const gfloat *b, gfloat *out)
{
	const gfloat x = a[1] * b[2] - a[2] * b[1];
	const gfloat y = a[2] * b[0] - a[0] * b[2];
	const gfloat z = a[0] * b[1] - a[1] * b[0];

	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static inline gfloat
v3_length (const gfloat *a)
{
	return sqrtf (v3_dot (a, a));
}

/* out = a + b * s */
static inline void
v3_add (const gfloat *a, const gfloat *b, gfloat s, gfloat *out)
{
	out[0] = a[0] + b[0] * s;
	out[1] = a[1] + b[1] * s;
	out[2] = a[2] + b[2] * s;
}

static inline void
v3_sub (const gfloat *a, const gfloat *b, gfloat *out)
{
	out[0] = a[0] - b[0];
	out[1] = a[1] - b[1];
	out[2] = a[2] - b[2];
}

static inline gboolean
v3_unit (gfloat *a)
{
	const gfloat length = v3_length (a);

	if (!(length > 1e-6f))
		return FALSE;
	a[0] /= length;
	a[1] /= length;
	a[2] /= length;
	return TRUE;
}

/* takes away what is along the unit vector @n */
static inline void
v3_level (gfloat *a, const gfloat *n)
{
	v3_add (a, n, -v3_dot (a, n), a);
}

G_GNUC_INTERNAL void _living_quat_conj    (const gfloat *q, gfloat *out);
/* the turn that brings the frame of @x (and @y, as far as it is across) to that of @to_x, @to_y */
G_GNUC_INTERNAL void _living_quat_between (const gfloat *x, const gfloat *y, const gfloat *to_x, const gfloat *to_y, gfloat *out);
G_GNUC_INTERNAL void _living_quat_vector  (const gfloat *q, gfloat *turn);
G_GNUC_INTERNAL void _living_quat_from    (const gfloat *turn, gfloat *out);

/* --- lrg-living-balance.c --- */
/* which of all this it is time for, and that */
G_GNUC_INTERNAL void     _living_decide      (LrgLivingBody *self, gfloat dt);
G_GNUC_INTERNAL void     _living_feel_feet   (LrgLivingBody *self, gfloat dt);
G_GNUC_INTERNAL void     _living_sway        (LrgLivingBody *self, gfloat dt);
/* the joints of a leg so that its sole is at @sole and points along @ahead */
G_GNUC_INTERNAL void     _living_place_foot  (LrgLivingBody *self, guint leg, const gfloat *hip, const gfloat *sole, const gfloat *normal, const gfloat *ahead,
                                              gfloat stiff, gfloat damp);
/* m, of the centre of mass over the lower foot or what is under it */
G_GNUC_INTERNAL gfloat   _living_height      (LrgLivingBody *self);
/* --- lrg-living-touch.c --- */
/* the parts of one body that press on each other in place of a hard contact */
G_GNUC_INTERNAL gboolean _living_touch_begin   (LrgLivingBody *self, GError **error);
G_GNUC_INTERNAL void     _living_touch_end     (LrgLivingBody *self);
G_GNUC_INTERNAL void     _living_touch_self    (LrgLivingBody *self, gfloat dt);
/* @pairs: which limbs of the left leg by which of the right press softly and do not stop each other */
G_GNUC_INTERNAL void     _living_let_legs_pass (LrgLivingBody *self, guint pairs);
/* --- lrg-living-fall.c --- */
G_GNUC_INTERNAL void     _living_fall         (LrgLivingBody *self, gfloat dt);
G_GNUC_INTERNAL void     _living_lie          (LrgLivingBody *self, gfloat dt);
G_GNUC_INTERNAL void     _living_fly          (LrgLivingBody *self, gfloat dt);
/* its crown points along @way, and it looks where the chest looks */
G_GNUC_INTERNAL void     _living_hold_head    (LrgLivingBody *self, const gfloat *way, gfloat stiff);
/* arms to where the shoulders fall, head away: @much of it, 0 .. 1 */
G_GNUC_INTERNAL void     _living_reach_ground (LrgLivingBody *self, gfloat much);
G_GNUC_INTERNAL void     _living_point_arm    (LrgLivingBody *self, guint arm, const gfloat *way, const gfloat *toward, gfloat elbow,
                                                gfloat stiff);
G_GNUC_INTERNAL void     _living_put_hand     (LrgLivingBody *self, guint arm, const gfloat *at, const gfloat *elbow, gfloat stiff);
/* --- lrg-living-grip.c --- */
G_GNUC_INTERNAL void     _living_grip         (LrgLivingBody *self, gfloat dt);
G_GNUC_INTERNAL void     _living_let_go       (LrgLivingBody *self, guint hand);
/* where that hand holds on, and N it can at most */
G_GNUC_INTERNAL gboolean _living_holds        (LrgLivingBody *self, guint hand, gfloat *at, gfloat *most);
/* --- lrg-living-limp.c --- */
G_GNUC_INTERNAL void     _living_slacken      (LrgLivingBody *self);
/* --- lrg-living-hit.c --- */
G_GNUC_INTERNAL void     _living_flinch       (LrgLivingBody *self, gfloat dt);
G_GNUC_INTERNAL void     _living_flinch_hand  (LrgLivingBody *self);
/* --- lrg-living-rise.c --- */
G_GNUC_INTERNAL void     _living_rise_begin   (LrgLivingBody *self);
/* somebody who gets up is where a hand on something helps */
G_GNUC_INTERNAL gboolean _living_rise_wants_hold (LrgLivingBody *self);
G_GNUC_INTERNAL gfloat   _living_air_below    (LrgLivingBody *self);
G_GNUC_INTERNAL void     _living_read         (LrgLivingBody *self);
G_GNUC_INTERNAL void     _living_rise         (LrgLivingBody *self, gfloat dt);
/* --- lrg-living-balance.c again --- */
/* somebody who stands on one foot, half up: the other one goes beside it */
G_GNUC_INTERNAL void     _living_step_beside (LrgLivingBody *self, guint leg);
G_GNUC_INTERNAL gboolean _living_foot_flat    (LrgLivingBody *self, guint leg);
/* --- lrg-living-body.c --- */
G_GNUC_INTERNAL void     _living_set_state   (LrgLivingBody *self, LrgLivingState state);
G_GNUC_INTERNAL void     _living_aim_world   (LrgLivingBody *self, guint part, const gfloat *orientation);
G_GNUC_INTERNAL void     _living_hold        (LrgLivingBody *self, guint part, gfloat stiff, gfloat damp);
/* the torque that carries what hangs on the part, N m in the frame of the joint */
G_GNUC_INTERNAL void     _living_carry       (LrgLivingBody *self, guint part, const gfloat *force, const gfloat *at, gfloat twist, gfloat *torque);

G_END_DECLS
