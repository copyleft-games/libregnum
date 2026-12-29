/* lrg-flesh-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Columns of flesh, for lrg-flesh*.c.  Not installed.
 */

#pragma once

#include "lrg-flesh.h"

G_BEGIN_DECLS

#define FLESH_NO_PAD (-1)

typedef enum
{
	FLESH_FAT_LOSS,        /* counts where the material does not say it */
	FLESH_MUSCLE_LOSS,
	FLESH_SWING_LOSS,
	FLESH_DAMPING,
	FLESH_STIFFNESS,
	FLESH_RATE_FROM,
	FLESH_STIFFENS,
	FLESH_TENSED,
	FLESH_WALL,
	FLESH_FRICTION,
	FLESH_BULGES,
	FLESH_CORE,
	FLESH_MOST_MASS,
	FLESH_SWINGS,
	FLESH_CUSHIONS,
	FLESH_PELVIS,
	N_FLESH_SETTINGS
} FleshSetting;

typedef struct
{
	gchar   *name;
	gint     bone;
	guint    first;
	guint    n;
	gfloat   tension;
	gfloat   spacing;       /* m from one to the next */
} FleshRegion;

typedef struct
{
	/* what it is */
	guint    region;
	gint     bone;
	gint     part;          /* of the ragdoll, -1 */
	gfloat   rest[3];
	gfloat   normal[3];
	gfloat   fat;           /* m, with the skin */
	gfloat   muscle;        /* m that tense */
	gfloat   deep;          /* m of bowels */
	gfloat   high;          /* all of it */
	gfloat   area;
	gfloat   taper;         /* its volume by area and height: limbs are round */
	gfloat   swell;         /* m it is thicker than in the engine's own body */
	gint     next[4];       /* neighbours */
	gfloat   edge[4];       /* width by distance */
	gfloat   fixed;         /* the same to what does not move */

	/* by its tension now */
	gfloat   mu;            /* Pa, pressed slowly */
	gfloat   shear;         /* Pa, at the pace it swings with */
	gfloat   loss;
	gfloat   column;        /* kg */
	gfloat   mass;          /* of the swing: half of it */
	gfloat   carried;       /* its momentum by the speed of the skin: 2 / pi of it */
	gfloat   turning;       /* the same for what turns its bone */
	gfloat   k_along;       /* N/m */
	gfloat   k_across;
	gfloat   c;             /* N s/m */
	gfloat   frequency;

	/* how it is, along the axes of the body as it was made */
	gfloat   u[3];
	gfloat   v[3];
	gfloat   lag[3];        /* the speed whose momentum the bone knows */
	gfloat   bulge;         /* m outwards, by what is pressed beside it */
	gfloat   last[3];       /* the skin in the world without any of it */
	gfloat   last_v[3];
	gboolean touches;
	gfloat   anchor[3];     /* what the skin sticks to, on what presses it */
	guint    by;            /* that */
	gfloat   plane[4];      /* that, on the body as it was made: normal and distance */
	gfloat   ball[4];       /* when a ball presses: its middle there, and its radius; else 0 */
	gfloat   force;
	gfloat   left;          /* of its thickness, while it is pressed */
	gfloat   impulse[3];
} FleshPad;

typedef struct
{
	guint            number;
	LrgPhysicsShape *shape;
	gfloat           m[16];
	gfloat           before[16];
	gfloat           push[3];
} FleshPresser;

/* a part of the ragdoll as flesh has it */
typedef struct
{
	guint            body;
	gint             bone;
	LrgPhysicsShape *was;           /* nullable: its shape before */
	LrgPhysicsShape *core;          /* nullable: that with its flesh pressed flat */
	gfloat           inertia[3];
	gfloat           back[4];       /* from the body's turn to the bone's */
	gfloat           middle[3];     /* its origin, on the body as it was made */
} FleshPart;

struct _LrgFlesh
{
	GObject       parent_instance;

	LrgRig       *rig;
	LrgAnatomy   *anatomy;
	gdouble       body_mass;
	gdouble       female;
	gdouble       bmi;
	gdouble       settings[N_FLESH_SETTINGS];
	GArray       *regions;       /* FleshRegion */
	FleshPad     *pads;
	guint         n;
	gboolean      stale;         /* stiffness has to be worked out again */
	gboolean      fresh;         /* has not seen a step yet */
	gfloat       *world;         /* 16 a bone */
	guint         n_bones;

	/* materials */
	gdouble       fat[3];        /* density, shear modulus, loss */
	gdouble       lean[3];
	gdouble       bowels[3];

	/* the body in physics */
	LrgRagdoll   *ragdoll;
	GArray       *parts;         /* FleshPart */
	gboolean      cores;         /* the parts have the smaller shapes now */
	LrgSoftWorld *soft;
	gfloat        near_soft;     /* s that is still to be thought of */
	GArray       *pressers;      /* FleshPresser */
	guint         numbers;
	GArray       *planes;        /* guint: bodies without a box */
	guint         planes_wait;
	/* bodies that are their own: a capsule they walk about in, a hat */
	gboolean    (*is_own) (guint body, gpointer data);
	gpointer      own_data;
};

/* the constants, as they are registered for the part "flesh" too */
typedef struct
{
	const gchar *name;
	const gchar *unit;
	gdouble      real;
	const gchar *meaning;
} FleshConstant;

G_GNUC_INTERNAL const FleshConstant * _lrg_flesh_get_constants (guint *out_n);

/* --- lrg-flesh-touch.c --- */
/* what presses, and what that does to bones and to it */
G_GNUC_INTERNAL void _lrg_flesh_touch       (LrgFlesh         *self,
                                             LrgDynamicsWorld *world,
                                             gfloat            dt);
/* the bones by the parts of the ragdoll */
G_GNUC_INTERNAL void _lrg_flesh_read_parts  (LrgFlesh         *self);
G_GNUC_INTERNAL void _lrg_flesh_leave_parts (LrgFlesh         *self);
/* tells the cushions what is soft on the parts of the ragdoll, or no more */
G_GNUC_INTERNAL void _lrg_flesh_cover_parts (LrgFlesh         *self,
                                             gboolean          covers);
/* Pa that press a column to @left of its thickness, and how fast that grows */
G_GNUC_INTERNAL gfloat _lrg_flesh_press     (gfloat            mu,
                                             gfloat            alpha,
                                             gfloat            left,
                                             gfloat           *out_slope);

/* --- lrg-flesh-skin.c --- */
/* The four columns each of @n places goes with, by @who and @share, none: -1 */
G_GNUC_INTERNAL void _lrg_flesh_bind        (LrgFlesh         *self,
                                             const gfloat     *rest,
                                             guint             n,
                                             gint16           *who,
                                             gfloat           *share);
G_GNUC_INTERNAL void _lrg_flesh_move        (LrgFlesh         *self,
                                             const gfloat     *rest,
                                             const gint16     *who,
                                             const gfloat     *share,
                                             gfloat           *out,
                                             guint             n,
                                             gfloat            swell);

G_END_DECLS
