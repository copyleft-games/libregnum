/* lrg-rig-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What motions and people need of an LrgRig: its bones as plain numbers,
 * and the arithmetic of poses.  Not installed.
 */

#pragma once

#include <math.h>
#include "lrg-rig.h"

G_BEGIN_DECLS

/* A soft place on the skin that follows a small bone (a lid, a lip). */
typedef struct
{
	gfloat at[3];
	gfloat radii[3];
	gfloat soft;          /* 0: full weight up to the edge .. 1: falls off from the middle */
	gfloat weight;
	gfloat side[3];       /* only on this side of @at; zero: both */
	gfloat edge;          /* over this distance */
} LrgRigArea;

typedef struct
{
	gchar  *name;
	gint    parent;
	gfloat  at[3];        /* the joint at rest, in the space of the body */
	gfloat  to[3];        /* the far end */
	gfloat  radius;       /* of the flesh around it; 0: moves no skin by itself */
	GArray *areas;        /* LrgRigArea, nullable */
	gint    twist_of;     /* takes a share of that bone's turn about the limb, or -1 */
	gfloat  twist_share;
	gint    follows;      /* turns with a share of that bone's turn, or -1 */
	gfloat  follow_share;
} LrgRigBone;

typedef struct
{
	gchar  *name;
	gint    bones[3];     /* upper, lower, end */
	gfloat  pole[3];      /* where the elbow or knee points to, from the middle of the limb */
	gboolean is_foot;     /* it has the rest: */
	gfloat  heel[3];      /* where it touches the ground, at rest, in the space of the body */
	gfloat  ball[3];
	gint    toes;         /* the bone that stays on the ground when the heel lifts, or -1 */
} LrgRigLimb;

typedef struct
{
	gchar  *name;
	GArray *bones;        /* gint, from the root out */
	gfloat  stiffness;    /* how strongly it goes back to its shape, 1/s^2 */
	gfloat  damping;      /* 1/s */
	gfloat  gravity;      /* m/s^2 */
	gfloat  radius;       /* kept from the colliders */
	gfloat  limit;        /* degrees it may leave its shape */
} LrgRigChain;

struct _LrgRig
{
	GObject  parent_instance;

	gchar   *name;
	GArray  *bones;       /* LrgRigBone, parents first */
	GArray  *limbs;       /* LrgRigLimb */
	GArray  *chains;      /* LrgRigChain */
	GArray  *colliders;   /* gint: bones that chains stay out of */
};

/* lrg_rig_new_from_file(), and the text it was made from. */
G_GNUC_INTERNAL LrgRig * _lrg_rig_load (const gchar  *path,
                                        GBytes      **out_text,
                                        GError      **error);

G_GNUC_INTERNAL const LrgRigBone * _lrg_rig_get_bones (LrgRig *self,
                                                       guint  *n_bones);
G_GNUC_INTERNAL gint _lrg_rig_find_limb (LrgRig      *self,
                                         const gchar *name);

/* The rest pose, each bone relative to its parent. */
G_GNUC_INTERNAL void _lrg_rig_rest (LrgRig      *self,
                                    LrgBonePose *local);

/* Local to body space, for all bones or those from @first on. */
G_GNUC_INTERNAL void _lrg_rig_to_world (LrgRig            *self,
                                        const LrgBonePose *local,
                                        LrgBonePose       *world,
                                        guint              first);

/*
 * Bends a limb so that its end is at @target (body space), the middle
 * joint towards @pole (nullable: that of the limb, turned with the upper
 * bone's parent), as far as @weight says.  @turn (nullable, quaternion in body space) is how the end is
 * turned then; NULL keeps its turn in body space.  Changes @local and
 * brings @world up to date.
 */
G_GNUC_INTERNAL void _lrg_rig_reach (LrgRig       *self,
                                     guint         limb,
                                     const gfloat *target,
                                     const gfloat *pole,
                                     const gfloat *turn,
                                     gfloat        weight,
                                     LrgBonePose  *local,
                                     LrgBonePose  *world);

/*
 * Where the end of a foot is and how it is turned when it would be at
 * @target with @turn, and rolls by @degrees: over the ball when positive
 * (the heel lifts), over the heel when negative.
 */
G_GNUC_INTERNAL void _lrg_rig_roll_foot (LrgRig *self,
                                         guint   limb,
                                         gfloat  degrees,
                                         gfloat *target,
                                         gfloat *turn);

/* Gives bones their share of the turn of those they twist with or follow. */
G_GNUC_INTERNAL void _lrg_rig_twist (LrgRig      *self,
                                     LrgBonePose *local);

/* --- quaternions: x y z w ------------------------------------------------- */

static inline void
quat_mul (const gfloat *a,
          const gfloat *b,
          gfloat       *out)
{
	gfloat r[4];

	r[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
	r[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
	r[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
	r[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
	out[0] = r[0];
	out[1] = r[1];
	out[2] = r[2];
	out[3] = r[3];
}

static inline void
quat_conjugate (const gfloat *q,
                gfloat       *out)
{
	out[0] = -q[0];
	out[1] = -q[1];
	out[2] = -q[2];
	out[3] = q[3];
}

static inline void
quat_rotate (const gfloat *q,
             const gfloat *v,
             gfloat       *out)
{
	const gfloat tx = 2.0f * (q[1] * v[2] - q[2] * v[1]);
	const gfloat ty = 2.0f * (q[2] * v[0] - q[0] * v[2]);
	const gfloat tz = 2.0f * (q[0] * v[1] - q[1] * v[0]);
	const gfloat x = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
	const gfloat y = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);

	out[2] = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
	out[0] = x;
	out[1] = y;
}

/* Degrees about x (lean aside), y (turn) and z (nod); first z, then x, then y. */
static inline void
quat_from_turn (const gfloat *degrees,
                gfloat       *out)
{
	const gfloat half = (gfloat) G_PI / 360.0f;
	const gfloat x[4] = { sinf (degrees[0] * half), 0.0f, 0.0f, cosf (degrees[0] * half) };
	const gfloat y[4] = { 0.0f, sinf (degrees[1] * half), 0.0f, cosf (degrees[1] * half) };
	const gfloat z[4] = { 0.0f, 0.0f, sinf (degrees[2] * half), cosf (degrees[2] * half) };

	quat_mul (x, z, out);
	quat_mul (y, out, out);
}

/* The shortest turn from one direction to another (unit length). */
static inline void
quat_between (const gfloat *a,
              const gfloat *b,
              gfloat       *out)
{
	gfloat d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
	gfloat len;

	if (d < -0.99999f)
	{
		/* half a turn about anything across */
		const gfloat across[3] = { fabsf (a[0]) < 0.9f ? 0.0f : -a[2], fabsf (a[0]) < 0.9f ? a[2] : 0.0f,
		                           fabsf (a[0]) < 0.9f ? -a[1] : a[0] };

		len = sqrtf (across[0] * across[0] + across[1] * across[1] + across[2] * across[2]);
		out[0] = across[0] / len;
		out[1] = across[1] / len;
		out[2] = across[2] / len;
		out[3] = 0.0f;
		return;
	}
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
	out[3] = 1.0f + d;
	len = sqrtf (out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
	out[0] /= len;
	out[1] /= len;
	out[2] /= len;
	out[3] /= len;
}

/* From @a to @b the shorter way; close enough to even speed for blends. */
static inline void
quat_mix (const gfloat *a,
          const gfloat *b,
          gfloat        t,
          gfloat       *out)
{
	const gfloat s = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f ? -t : t;
	gfloat       r[4], len;
	guint        i;

	for (i = 0; i < 4; i++)
		r[i] = a[i] * (1.0f - t) + b[i] * s;
	len = sqrtf (r[0] * r[0] + r[1] * r[1] + r[2] * r[2] + r[3] * r[3]);
	for (i = 0; i < 4; i++)
		out[i] = len > 1e-8f ? r[i] / len : a[i];
}

G_END_DECLS
