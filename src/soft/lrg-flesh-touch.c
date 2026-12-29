/* lrg-flesh-touch.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What presses flesh, and the bones by it.  Each column looks from the bone to the skin: what
 * it meets before that is where the skin is now.  With the bones in physics the column is a
 * spring with a brake between bone and what presses, solved together over all columns so that
 * hard ones are stable; what flesh swings with goes to the bone, so that no momentum is made.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../animation/lrg-rig-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-flesh-private.h"
#include "lrg-soft-body.h"
#include "lrg-soft-private.h"

#define ROUNDS      (8u)
/* what a column can be pressed to: its hard parts */
#define LEAST_LEFT  (0.12f)
/* how much of the way is a glance along the skin */
#define SLANT       (0.2f)
#define MOST_BODIES (64u)
/* s after which somebody who is no longer near a cushion has the smaller cores again */
#define SOFT_STAYS  (1.0f)
/* m from a cushion at which they are given up */
#define SOFT_AHEAD  (0.5f)

typedef struct
{
	guint            id;            /* a body; G_MAXUINT for others */
	guint            who;           /* 1 + number of the presser among pressers, or 0 */
	LrgSoftThing    *thing;
	guint            name;          /* the same from step to step */
	LrgPhysicsShape *shape;
	gfloat           p[3];
	gfloat           q[4];
	gfloat           middle[3];     /* of its mass */
	gfloat           v[3];
	gfloat           w[3];
	gfloat           inv_mass;
	gfloat           inv_inertia[9];
	gfloat           force[3];      /* N s, for it in the end */
	gfloat           torque[3];
	gboolean         sleeps;
} Mover;

typedef struct
{
	guint  pad;
	guint  bone;                    /* a mover */
	guint  by;                      /* a mover */
	guint  corner[3];               /* of a soft thing */
	gfloat at[3];
	gfloat axis[3][3];              /* out of what presses, and two across */
	gfloat mass[3];                 /* what a unit of impulse does, turned round */
	gfloat bias[3];
	gfloat soft[3];
	gfloat sum[3];
	gfloat slant;                   /* how much of its area looks there */
	gfloat was;                     /* what was left of it a step ago */
	gfloat aside[3];                /* m the skin is held beside where it would be */
	gfloat deep;
	gboolean new_one;
} Touch;

typedef struct
{
	LrgSoftThing *thing;
	guint         corner[3];
	gfloat        a[3], b[3], c[3];
	gfloat        middle[3];
	gfloat        radius;
} Face;

/* the turn of a matrix without a scale */
static void
turn_of (const gfloat *m,
         gfloat       *q)
{
	const gfloat t[4] = { 1.0f + m[0] - m[5] - m[10], 1.0f - m[0] + m[5] - m[10], 1.0f - m[0] - m[5] + m[10], 1.0f + m[0] + m[5] + m[10] };
	guint        best = 3, k;
	gfloat       s;

	for (k = 0; k < 3; k++)
		if (t[k] > t[best])
			best = k;
	s = 0.5f / sqrtf (MAX (t[best], 1e-12f));
	if (best == 3)
	{
		q[0] = s * (m[6] - m[9]);
		q[1] = s * (m[8] - m[2]);
		q[2] = s * (m[1] - m[4]);
	}
	else if (best == 0)
	{
		q[1] = s * (m[1] + m[4]);
		q[2] = s * (m[8] + m[2]);
		q[3] = s * (m[6] - m[9]);
	}
	else if (best == 1)
	{
		q[0] = s * (m[1] + m[4]);
		q[2] = s * (m[6] + m[9]);
		q[3] = s * (m[8] - m[2]);
	}
	else
	{
		q[0] = s * (m[8] + m[2]);
		q[1] = s * (m[6] + m[9]);
		q[3] = s * (m[1] - m[4]);
	}
	q[best] = s * t[best];
}

static gfloat
dot3 (const gfloat *a,
      const gfloat *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void
cross3 (const gfloat *a,
        const gfloat *b,
        gfloat       *out)
{
	const gfloat x = a[1] * b[2] - a[2] * b[1];
	const gfloat y = a[2] * b[0] - a[0] * b[2];

	out[2] = a[0] * b[1] - a[1] * b[0];
	out[0] = x;
	out[1] = y;
}

gfloat
_lrg_flesh_press (gfloat  mu,
                  gfloat  alpha,
                  gfloat  left,
                  gfloat *out_slope)
{
	/* Ogden, one term, pressed from one side and free to the others */
	const gfloat l = CLAMP (left, LEAST_LEFT, 2.0f);
	const gfloat a = (gfloat) lrg_det_pow (l, -0.5f * alpha - 1.0f);
	const gfloat b = (gfloat) lrg_det_pow (l, alpha - 1.0f);

	if (out_slope != NULL)
		*out_slope = 2.0f * mu / alpha * ((0.5f * alpha + 1.0f) * a + (alpha - 1.0f) * b) / l;
	return 2.0f * mu / alpha * (a - b);
}

/* ==========================================================================
 * The ragdoll
 * ========================================================================== */

/* What is left of a part when its flesh is as flat as it gets: as large as the columns over it
 * leave room for. */
static LrgPhysicsShape *
make_core (LrgFlesh                  *self,
           guint                      part,
           const LrgPhysicsAssetPart *desc)
{
	const gfloat share = (gfloat) self->settings[FLESH_CORE];
	const gfloat x[3] = { 1.0f, 0.0f, 0.0f }, z[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat *q = desc->rotation;
	gfloat       least[2] = { G_MAXFLOAT, G_MAXFLOAT };
	gfloat       round = 0.0f;
	guint        n = 0, i, k;
	const FleshPart *it = &g_array_index (self->parts, FleshPart, part);

	for (i = 0; i < self->n; i++)
	{
		const FleshPad *pad = &self->pads[i];
		gfloat          d[3], n_part[3], r;

		if (pad->part != (gint) part)
			continue;
		for (k = 0; k < 3; k++)
			d[k] = pad->rest[k] - it->middle[k];
		{
			gfloat back[4];

			quat_conjugate (q, back);
			quat_rotate (back, d, d);
			quat_rotate (back, pad->normal, n_part);
		}
		if (desc->shape == LRG_PHYSICS_ASSET_SHAPE_CAPSULE)
		{
			if (fabsf (d[1]) > desc->half_height + desc->radius)
				continue;
			r = sqrtf (d[0] * d[0] + d[2] * d[2]);
			round += r - share * pad->high;
			n++;
		}
		else if (desc->shape == LRG_PHYSICS_ASSET_SHAPE_BOX)
		{
			if (fabsf (dot3 (n_part, x)) > 0.8f)
				least[0] = MIN (least[0], fabsf (d[0]) - share * pad->high);
			if (fabsf (dot3 (n_part, z)) > 0.8f)
				least[1] = MIN (least[1], fabsf (d[2]) - share * pad->high);
		}
	}
	if (desc->shape == LRG_PHYSICS_ASSET_SHAPE_CAPSULE && n > 0)
	{
		const gfloat r = CLAMP (round / (gfloat) n, 0.4f * desc->radius, desc->radius);

		return r < 0.98f * desc->radius ? lrg_physics_shape_new_capsule (r, desc->half_height + desc->radius - r) : NULL;
	}
	if (desc->shape == LRG_PHYSICS_ASSET_SHAPE_BOX && (least[0] < G_MAXFLOAT || least[1] < G_MAXFLOAT))
	{
		const gfloat *h = desc->half_extents;

		/* ribs are hard, and their front has no columns */
		if (strstr (desc->bone, "chest") != NULL)
			return NULL;
		/* a trunk is round: the corners of the box have to be inside of that */
		return lrg_physics_shape_new_box (CLAMP (0.62f * least[0], 0.3f * h[0], h[0]), h[1], CLAMP (0.75f * least[1], 0.3f * h[2], h[2]));
	}
	return NULL;
}

/* another shape and nothing else: mass, balance point and inertia stay */
static void
change_shape (LrgDynamicsWorld *world,
              guint             body,
              LrgPhysicsShape  *shape)
{
	LrgSolverBody was;
	gfloat        own[3], inertia[9] = { 0.0f };
	const gfloat  mass = lrg_dynamics_world_get_mass (world, body);

	if (!lrg_dynamics_world_get_solver_body (world, body, &was, NULL) || !lrg_dynamics_world_get_inertia (world, body, own, NULL)
	    || !lrg_dynamics_world_set_shape (world, body, shape, NULL))
		return;
	inertia[0] = own[0];
	inertia[4] = own[1];
	inertia[8] = own[2];
	(void) lrg_dynamics_world_set_mass_properties (world, body, mass, was.com_local, inertia, NULL);
	(void) lrg_dynamics_world_set_linear_velocity (world, body, was.linear_velocity, NULL);
	(void) lrg_dynamics_world_set_angular_velocity (world, body, was.angular_velocity, NULL);
}

/* smaller hard shapes, or those they had */
static void
use_cores (LrgFlesh *self,
           gboolean  cores)
{
	LrgDynamicsWorld *world = lrg_ragdoll_get_world (self->ragdoll);
	guint             i;

	if (self->cores == cores)
		return;
	self->cores = cores;
	for (i = 0; i < self->parts->len; i++)
	{
		const FleshPart *part = &g_array_index (self->parts, FleshPart, i);

		if (part->core != NULL)
			change_shape (world, part->body, cores ? part->core : part->was);
	}
}

/* m from a column within which what is asked for lies over it */
#define COVER_REACH (0.09f)

/* What a cushion that presses at @p of part @index finds between it and the bone.  Asked while the
 * cushions are solved, from their threads: it only reads. */
static gboolean
cover_part (const gdouble *place,
            const gdouble *turn,
            const gdouble *p,
            const gdouble *way,
            gdouble        area,
            SoftCover     *out,
            gpointer       data,
            guint          index)
{
	/* where Ogden's curve is followed by straight pieces, as shares of the thickness */
	static const gfloat  shares[SOFT_COVER_STEPS] = { 0.35f, 0.55f, 0.65f };
	const LrgFlesh      *self = data;
	const FleshPart     *part = &g_array_index (self->parts, FleshPart, index);
	const FleshPad      *best = NULL;
	const gfloat         alpha = (gfloat) self->settings[FLESH_STIFFENS];
	const gfloat         core = (gfloat) self->settings[FLESH_CORE];
	gfloat               q[4], back[4], at[3], n[3], least = COVER_REACH * COVER_REACH, before = 0.0f, was = 0.0f;
	guint                i, k;

	if (self->settings[FLESH_CUSHIONS] <= 0.0)
		return FALSE;
	for (k = 0; k < 4; k++)
		q[k] = (gfloat) turn[k];
	quat_mul (q, part->back, q);
	quat_conjugate (q, back);
	for (k = 0; k < 3; k++)
	{
		at[k] = (gfloat) (p[k] - place[k]);
		n[k] = (gfloat) way[k];
	}
	quat_rotate (back, at, at);
	quat_rotate (back, n, n);
	for (k = 0; k < 3; k++)
		at[k] += part->middle[k];
	for (i = 0; i < self->n; i++)
	{
		const FleshPad *pad = &self->pads[i];
		gfloat          off[3], far;

		if (pad->part != (gint) index || dot3 (pad->normal, n) < 0.3f)
			continue;
		for (k = 0; k < 3; k++)
			off[k] = pad->rest[k] - at[k];
		/* how far beside it, not how deep */
		far = dot3 (off, pad->normal);
		for (k = 0; k < 3; k++)
			off[k] -= far * pad->normal[k];
		far = dot3 (off, off);
		if (far < least)
		{
			least = far;
			best = pad;
		}
	}
	if (best == NULL || !(best->mu > 0.0f) || !(best->high > 0.004f))
		return FALSE;
	for (i = 0; i < SOFT_COVER_STEPS; i++)
	{
		const gfloat to = shares[i] / shares[SOFT_COVER_STEPS - 1u] * core;
		const gfloat press = _lrg_flesh_press (best->mu, alpha, 1.0f - to, NULL);

		out->deep[i] = to * best->high;
		out->stiff[i] = MAX ((press - was) * (gfloat) area / ((to - before) * best->high), i > 0 ? (gfloat) out->stiff[i - 1u] : 1.0f);
		was = press;
		before = to;
	}
	out->brake = best->frequency > 0.0f ? out->stiff[0] * best->loss / (2.0f * (gfloat) G_PI * best->frequency) : 0.0;
	return TRUE;
}

void
_lrg_flesh_cover_parts (LrgFlesh *self,
                        gboolean  covers)
{
	guint i;

	for (i = 0; self->soft != NULL && i < self->parts->len; i++)
		_lrg_soft_world_set_cover (self->soft, g_array_index (self->parts, FleshPart, i).body, covers ? cover_part : NULL, self, i);
}

void
_lrg_flesh_leave_parts (LrgFlesh *self)
{
	LrgDynamicsWorld *world = self->ragdoll != NULL ? lrg_ragdoll_get_world (self->ragdoll) : NULL;
	guint             i;

	_lrg_flesh_cover_parts (self, FALSE);

	for (i = 0; i < self->parts->len; i++)
	{
		FleshPart *part = &g_array_index (self->parts, FleshPart, i);

		if (part->core != NULL && self->cores && world != NULL && lrg_dynamics_world_get_shape (world, part->body) != NULL)
			change_shape (world, part->body, part->was);
		g_clear_object (&part->was);
		g_clear_object (&part->core);
	}
	self->cores = FALSE;
	g_array_set_size (self->parts, 0);
	for (i = 0; i < self->n; i++)
		self->pads[i].part = -1;
	g_clear_object (&self->ragdoll);
	self->stale = TRUE;
}

void
lrg_flesh_set_ragdoll (LrgFlesh   *self,
                       LrgRagdoll *ragdoll)
{
	LrgDynamicsWorld *world;
	LrgPhysicsAsset  *asset;
	const LrgRigBone *bones;
	guint             n, i, k;

	g_return_if_fail (LRG_IS_FLESH (self));
	g_return_if_fail (ragdoll == NULL || LRG_IS_RAGDOLL (ragdoll));
	if (ragdoll == self->ragdoll)
		return;
	_lrg_flesh_leave_parts (self);
	/* others move the bones now: not a blow */
	self->fresh = TRUE;
	for (i = 0; i < self->n; i++)
	{
		self->pads[i].touches = FALSE;
		memcpy (self->pads[i].lag, self->pads[i].v, sizeof self->pads[i].v);
	}
	if (ragdoll == NULL)
		return;
	/* What swung before did it for its looks, and only where somebody saw it: how a fall goes
	 * must not hang on that. */
	for (i = 0; i < self->n; i++)
	{
		memset (self->pads[i].u, 0, sizeof self->pads[i].u);
		memset (self->pads[i].v, 0, sizeof self->pads[i].v);
		memset (self->pads[i].lag, 0, sizeof self->pads[i].lag);
		self->pads[i].bulge = 0.0f;
	}
	world = lrg_ragdoll_get_world (ragdoll);
	g_return_if_fail (world != NULL);
	self->ragdoll = g_object_ref (ragdoll);
	asset = lrg_ragdoll_get_asset (ragdoll);
	bones = _lrg_rig_get_bones (self->rig, &n);
	for (i = 0; i < lrg_ragdoll_get_part_count (ragdoll); i++)
	{
		const LrgPhysicsAssetPart *desc = lrg_physics_asset_get_part (asset, i);
		FleshPart                  part;

		memset (&part, 0, sizeof part);
		part.body = lrg_ragdoll_get_body (ragdoll, i);
		part.bone = lrg_rig_find_bone (self->rig, desc->bone);
		(void) lrg_dynamics_world_get_inertia (world, part.body, part.inertia, NULL);
		quat_conjugate (desc->rotation, part.back);
		for (k = 0; k < 3; k++)
			part.middle[k] = (part.bone >= 0 ? bones[part.bone].at[k] : 0.0f) + desc->offset[k];
		g_array_append_val (self->parts, part);
	}
	/* a column goes with the nearest part up the rig */
	for (i = 0; i < self->n; i++)
	{
		gint bone = self->pads[i].bone;

		for (; bone >= 0 && self->pads[i].part < 0; bone = bones[bone].parent)
			for (k = 0; k < self->parts->len; k++)
				if (g_array_index (self->parts, FleshPart, k).bone == bone)
					self->pads[i].part = (gint) k;
	}
	for (i = 0; i < self->parts->len; i++)
	{
		FleshPart                  *part = &g_array_index (self->parts, FleshPart, i);
		g_autoptr(LrgPhysicsShape)  core = part->bone >= 0 ? make_core (self, i, lrg_physics_asset_get_part (asset, i)) : NULL;
		LrgPhysicsShape            *now = lrg_dynamics_world_get_shape (world, part->body);

		if (core == NULL || now == NULL)
			continue;
		part->was = g_object_ref (now);
		part->core = g_steal_pointer (&core);
	}
	self->near_soft = 0.0f;
	use_cores (self, TRUE);
	_lrg_flesh_cover_parts (self, TRUE);
	self->stale = TRUE;
}

void
_lrg_flesh_read_parts (LrgFlesh *self)
{
	LrgDynamicsWorld *world = lrg_ragdoll_get_world (self->ragdoll);
	guint             i, k;

	for (i = 0; i < self->n; i++)
	{
		const FleshPad  *pad = &self->pads[i];
		const FleshPart *part;
		gfloat          *m = self->world + 16 * pad->bone;
		gfloat           p[3], q[4], at[3];

		if (pad->part < 0 || (i > 0 && self->pads[i - 1].bone == pad->bone))
			continue;
		part = &g_array_index (self->parts, FleshPart, pad->part);
		if (!lrg_dynamics_world_get_position (world, part->body, p, NULL) || !lrg_dynamics_world_get_orientation (world, part->body, q, NULL))
			continue;
		quat_mul (q, part->back, q);
		for (k = 0; k < 3; k++)
		{
			gfloat axis[3] = { 0.0f, 0.0f, 0.0f };

			axis[k] = 1.0f;
			quat_rotate (q, axis, m + 4 * k);
			m[4 * k + 3] = 0.0f;
		}
		quat_rotate (q, part->middle, at);
		for (k = 0; k < 3; k++)
			m[12 + k] = p[k] - at[k];
		m[15] = 1.0f;
	}
}

/* ==========================================================================
 * What is near
 * ========================================================================== */

static gboolean
read_mover (LrgDynamicsWorld *world,
            guint             id,
            Mover            *out)
{
	LrgSolverBody       body;
	LrgDynamicsBodyKind kind;

	memset (out, 0, sizeof *out);
	out->id = id;
	out->name = (id & 0x3fffffffu) + 1u;
	out->shape = lrg_dynamics_world_get_shape (world, id);
	if (out->shape == NULL || !lrg_dynamics_world_get_solver_body (world, id, &body, NULL) || !lrg_dynamics_world_get_body_kind (world, id, &kind, NULL)
	    || !lrg_dynamics_world_get_position (world, id, out->p, NULL))
		return FALSE;
	memcpy (out->q, body.orientation, sizeof out->q);
	memcpy (out->middle, body.position, sizeof out->middle);
	memcpy (out->v, body.linear_velocity, sizeof out->v);
	memcpy (out->w, body.angular_velocity, sizeof out->w);
	if (kind == LRG_DYNAMICS_BODY_DYNAMIC)
	{
		out->inv_mass = body.inv_mass;
		memcpy (out->inv_inertia, body.inv_inertia, sizeof out->inv_inertia);
	}
	(void) lrg_dynamics_world_get_sleeping (world, id, &out->sleeps, NULL);
	return TRUE;
}

/* bodies with no end are in no box: looked for now and then */
static void
find_planes (LrgFlesh         *self,
             LrgDynamicsWorld *world)
{
	g_autoptr(GArray) all = NULL;
	guint             i;

	if (self->planes_wait > 0)
	{
		self->planes_wait--;
		return;
	}
	self->planes_wait = 60;
	g_array_set_size (self->planes, 0);
	all = lrg_dynamics_world_get_body_ids (world);
	for (i = 0; all != NULL && i < all->len; i++)
	{
		const guint      id = g_array_index (all, guint, i);
		LrgPhysicsShape *shape = lrg_dynamics_world_get_shape (world, id);

		if (shape != NULL && lrg_physics_shape_get_kind (shape) == LRG_PHYSICS_SHAPE_KIND_PLANE)
			g_array_append_val (self->planes, id);
	}
}

static void
gather (LrgFlesh         *self,
        LrgDynamicsWorld *world,
        const gfloat     *low,
        const gfloat     *high,
        gfloat            dt,
        GArray           *movers)
{
	guint i, k;

	for (i = 0; self->ragdoll != NULL && i < self->parts->len; i++)
	{
		Mover it;

		(void) read_mover (world, g_array_index (self->parts, FleshPart, i).body, &it);
		it.shape = NULL;
		g_array_append_val (movers, it);
	}
	if (world != NULL)
	{
		g_autoptr(GArray) near = lrg_dynamics_world_overlap_aabb (world, low, high, G_MAXUINT32);

		find_planes (self, world);
		if (near != NULL && self->planes->len > 0)
			g_array_append_vals (near, self->planes->data, self->planes->len);
		for (i = 0; near != NULL && i < near->len && movers->len < MOST_BODIES; i++)
		{
			const guint id = g_array_index (near, guint, i);
			Mover       it;
			gboolean    own = FALSE;

			for (k = 0; k < self->parts->len && !own; k++)
				own = g_array_index (self->parts, FleshPart, k).body == id;
			own = own || (self->is_own != NULL && self->is_own (id, self->own_data));
			if (own || lrg_dynamics_world_get_sensor (world, id) || !read_mover (world, id, &it))
				continue;
			g_array_append_val (movers, it);
		}
	}
	for (i = 0; i < self->pressers->len; i++)
	{
		FleshPresser *presser = &g_array_index (self->pressers, FleshPresser, i);
		Mover         it;

		memset (&it, 0, sizeof it);
		it.id = G_MAXUINT;
		it.who = i + 1u;
		it.name = 0x40000000u + presser->number;
		it.shape = presser->shape;
		memcpy (it.p, presser->m + 12, sizeof it.p);
		turn_of (presser->m, it.q);
		memcpy (it.middle, it.p, sizeof it.middle);
		/* how fast it goes; how it turns is left out */
		for (k = 0; k < 3; k++)
			it.v[k] = (presser->m[12 + k] - presser->before[12 + k]) / dt;
		memcpy (presser->before, presser->m, sizeof presser->before);
		memset (presser->push, 0, sizeof presser->push);
		g_array_append_val (movers, it);
	}
}

/* whether there is a cushion they may come to lie on soon */
static gboolean
is_near_soft (LrgFlesh     *self,
              const gfloat *low,
              const gfloat *high)
{
	guint i, k;

	for (i = 0; self->soft != NULL && i < lrg_soft_world_get_n_things (self->soft); i++)
	{
		LrgSoftThing *thing = lrg_soft_world_get_thing (self->soft, i);
		gfloat        a[3], b[3];
		gboolean      near = LRG_IS_SOFT_BODY (thing) && lrg_soft_thing_get_bounds (thing, a, b);

		for (k = 0; k < 3 && near; k++)
			near = a[k] < high[k] + SOFT_AHEAD && b[k] > low[k] - SOFT_AHEAD;
		if (near)
			return TRUE;
	}
	return FALSE;
}

/* the skins of all that is soft and near, as faces in the world */
static void
gather_faces (LrgFlesh     *self,
              const gfloat *low,
              const gfloat *high,
              GArray       *faces)
{
	guint i, j, k;

	for (i = 0; self->soft != NULL && i < lrg_soft_world_get_n_things (self->soft); i++)
	{
		LrgSoftThing  *thing = lrg_soft_world_get_thing (self->soft, i);
		gfloat         a[3], b[3];
		const gfloat  *p;
		const guint32 *t;
		guint          n_p, n_t;

		if (!LRG_IS_SOFT_BODY (thing) || !lrg_soft_thing_get_bounds (thing, a, b) || a[0] > high[0] || a[1] > high[1] || a[2] > high[2] || b[0] < low[0]
		    || b[1] < low[1] || b[2] < low[2])
			continue;
		p = lrg_soft_thing_get_points (thing, &n_p);
		t = lrg_soft_body_get_triangles (LRG_SOFT_BODY (thing), &n_t);
		for (j = 0; p != NULL && t != NULL && j + 2 < n_t; j += 3)
		{
			Face face;

			if (3 * t[j] + 2 >= n_p || 3 * t[j + 1] + 2 >= n_p || 3 * t[j + 2] + 2 >= n_p)
				continue;
			face.thing = thing;
			for (k = 0; k < 3; k++)
			{
				face.corner[k] = t[j + k];
				face.a[k] = p[3 * t[j] + k];
				face.b[k] = p[3 * t[j + 1] + k];
				face.c[k] = p[3 * t[j + 2] + k];
				face.middle[k] = (face.a[k] + face.b[k] + face.c[k]) / 3.0f;
			}
			if (face.middle[0] < low[0] || face.middle[1] < low[1] || face.middle[2] < low[2] || face.middle[0] > high[0] || face.middle[1] > high[1]
			    || face.middle[2] > high[2])
				continue;
			{
				const gfloat d[3][3] = { { face.a[0] - face.middle[0], face.a[1] - face.middle[1], face.a[2] - face.middle[2] },
					                     { face.b[0] - face.middle[0], face.b[1] - face.middle[1], face.b[2] - face.middle[2] },
					                     { face.c[0] - face.middle[0], face.c[1] - face.middle[1], face.c[2] - face.middle[2] } };

				face.radius = sqrtf (MAX (dot3 (d[0], d[0]), MAX (dot3 (d[1], d[1]), dot3 (d[2], d[2]))));
			}
			g_array_append_val (faces, face);
		}
	}
}

/* how far along @way (a unit) from @from; @most when there is nothing before */
static gfloat
meet_face (const Face   *face,
           const gfloat *from,
           const gfloat *way,
           gfloat        most,
           gfloat       *out_normal)
{
	const gfloat to[3] = { face->middle[0] - from[0], face->middle[1] - from[1], face->middle[2] - from[2] };
	const gfloat along = dot3 (to, way);
	const gfloat e1[3] = { face->b[0] - face->a[0], face->b[1] - face->a[1], face->b[2] - face->a[2] };
	const gfloat e2[3] = { face->c[0] - face->a[0], face->c[1] - face->a[1], face->c[2] - face->a[2] };
	const gfloat s[3] = { from[0] - face->a[0], from[1] - face->a[1], from[2] - face->a[2] };
	gfloat       h[3], q[3], det, u, v, t;

	if (dot3 (to, to) - along * along > face->radius * face->radius || along < -face->radius || along > most + face->radius)
		return most;
	cross3 (way, e2, h);
	det = dot3 (e1, h);
	if (fabsf (det) < 1e-12f)
		return most;
	u = dot3 (s, h) / det;
	cross3 (s, e1, q);
	v = dot3 (way, q) / det;
	t = dot3 (e2, q) / det;
	if (u < 0.0f || v < 0.0f || u + v > 1.0f || t < 0.0f || t >= most)
		return most;
	cross3 (e1, e2, out_normal);
	det = sqrtf (MAX (dot3 (out_normal, out_normal), 1e-20f));
	/* towards the bone, from whichever side it is seen */
	if (dot3 (out_normal, way) > 0.0f)
		det = -det;
	out_normal[0] /= det;
	out_normal[1] /= det;
	out_normal[2] /= det;
	return t;
}

/* ==========================================================================
 * The step
 * ========================================================================== */

static void
speed_at (const Mover  *it,
          const gfloat *at,
          gfloat       *out)
{
	const gfloat r[3] = { at[0] - it->middle[0], at[1] - it->middle[1], at[2] - it->middle[2] };

	cross3 (it->w, r, out);
	out[0] += it->v[0];
	out[1] += it->v[1];
	out[2] += it->v[2];
}

static void
push_mover (Mover        *it,
            const gfloat *at,
            const gfloat *impulse)
{
	const gfloat r[3] = { at[0] - it->middle[0], at[1] - it->middle[1], at[2] - it->middle[2] };
	gfloat       spin[3];
	guint        k;

	cross3 (r, impulse, spin);
	for (k = 0; k < 3; k++)
	{
		it->force[k] += impulse[k];
		it->torque[k] += spin[k];
		it->v[k] += it->inv_mass * impulse[k];
		it->w[k] += it->inv_inertia[k] * spin[0] + it->inv_inertia[3 + k] * spin[1] + it->inv_inertia[6 + k] * spin[2];
	}
}

/* 1 by the mass of a body at a place along a way */
static gfloat
light_at (const Mover  *it,
          const gfloat *at,
          const gfloat *way)
{
	const gfloat r[3] = { at[0] - it->middle[0], at[1] - it->middle[1], at[2] - it->middle[2] };
	gfloat       s[3], t[3];
	guint        k;

	cross3 (r, way, s);
	for (k = 0; k < 3; k++)
		t[k] = it->inv_inertia[k] * s[0] + it->inv_inertia[3 + k] * s[1] + it->inv_inertia[6 + k] * s[2];
	return it->inv_mass + dot3 (s, t);
}

static void
to_rest (const gfloat *m,
         const gfloat *world,
         gfloat       *out)
{
	guint k;
	gfloat r[3];

	for (k = 0; k < 3; k++)
		r[k] = m[4 * k] * world[0] + m[4 * k + 1] * world[1] + m[4 * k + 2] * world[2];
	memcpy (out, r, sizeof r);
}

static void
to_world (const gfloat *m,
          const gfloat *rest,
          gfloat       *out)
{
	guint k;
	gfloat r[3];

	for (k = 0; k < 3; k++)
		r[k] = m[k] * rest[0] + m[4 + k] * rest[1] + m[8 + k] * rest[2];
	memcpy (out, r, sizeof r);
}

static void
let_go (LrgFlesh *self,
        FleshPad *pad)
{
	/* What pressed it gave the bone all it had, and the bone heard nothing of how fast the skin
	 * went meanwhile: so it sets out from rest, and what throws it back is its own spring. */
	if (pad->touches && self->ragdoll != NULL)
	{
		memset (pad->v, 0, sizeof pad->v);
		memset (pad->lag, 0, sizeof pad->lag);
	}
	pad->touches = FALSE;
	pad->by = 0;
	pad->force = 0.0f;
}

/* What a column that is pressed by @deep m bears, for its touch: N, and how that grows. */
static void
weigh (LrgFlesh *self,
       FleshPad *pad,
       Touch    *touch,
       gfloat    deep,
       gfloat    dt)
{
	const gfloat closing = (touch->was - (1.0f - deep / pad->high)) / dt;
	const gfloat alpha = (gfloat) self->settings[FLESH_STIFFENS];
	const gfloat left = 1.0f - deep / pad->high;
	gfloat       slope;
	const gfloat press = MAX (_lrg_flesh_press (pad->mu, alpha, left, &slope), 0.0f);
	gfloat       stiff = slope * pad->area * touch->slant / pad->high;
	/* what it resists fast: by its loss, at the pace it swings with */
	gfloat       brake;
	gfloat       drawn = 0.0f, holds = 0.0f;
	guint        i, k;
	const gfloat side = pad->k_along;
	const gfloat side_brake = side * pad->loss / (2.0f * (gfloat) G_PI * pad->frequency);

	/* the flesh beside it is drawn along, and holds against that */
	for (i = 0; i < 4; i++)
		if (pad->next[i] >= 0)
		{
			const FleshPad *other = &self->pads[pad->next[i]];
			const gfloat    both = 0.25f * (pad->mu * pad->high * pad->taper * pad->edge[i] + other->mu * other->high * other->taper * other->edge[i ^ 1u]);
			gfloat          aside = 0.0f;

			for (k = 0; k < 3; k++)
				aside += (pad->u[k] - other->u[k]) * pad->plane[k];
			drawn += both * aside;
			holds += both;
		}
	drawn += 0.5f * pad->mu * pad->high * pad->taper * pad->fixed * deep;
	stiff += holds + 0.5f * pad->mu * pad->high * pad->taper * pad->fixed;
	brake = stiff * pad->loss / (2.0f * (gfloat) G_PI * pad->frequency);
	pad->force = MAX (press * pad->area * touch->slant + drawn, 0.0f);
	touch->bias[0] = -pad->force / (brake + dt * stiff);
	touch->soft[0] = 1.0f / (dt * (brake + dt * stiff));
	/* where nobody is pushed this is all there is; else it is worked out */
	pad->force = MAX (pad->force + brake * closing * pad->high, 0.0f);
	for (k = 1; k < 3; k++)
	{
		touch->soft[k] = 1.0f / (dt * (side_brake + dt * side));
		/* the bone is drawn to where the skin is held */
		touch->bias[k] = -side * dot3 (touch->aside, touch->axis[k]) / (side_brake + dt * side);
	}

	pad->left = left;
	touch->deep = deep;
}

/* Finds what presses a column; the skin goes there.  FALSE when nothing does. */
static gboolean
look (LrgFlesh     *self,
      FleshPad     *pad,
      GArray       *movers,
      guint         first,
      GArray       *faces,
      const guint  *near,
      guint         n_near,
      gfloat        dt,
      Touch        *out)
{
	const gfloat *m = self->world + 16 * pad->bone;
	const gfloat  before = dot3 (pad->u, pad->normal);
	gfloat        way[3], from[3], normal[3] = { 0.0f, 0.0f, 0.0f }, at[3], skin[3], u[3], d[3];
	gfloat        most = pad->high + (pad->touches ? pad->bulge : before);
	gfloat        t, slant, deep, before_left;
	guint         by = G_MAXUINT, i, k;
	gint          face = -1;

	to_world (m, pad->normal, way);
	for (k = 0; k < 3; k++)
		from[k] = pad->last[k] - pad->high * way[k];
	most = MAX (most, 0.3f * pad->high);
	t = most;
	for (i = first; i < movers->len; i++)
	{
		const Mover *it = &g_array_index (movers, Mover, i);
		gfloat       back[4], o[3], w[3];
		LrgRayHit    hit;

		quat_conjugate (it->q, back);
		for (k = 0; k < 3; k++)
			o[k] = from[k] - it->p[k];
		quat_rotate (back, o, o);
		quat_rotate (back, way, w);
		if (!lrg_physics_shape_cast_ray (it->shape, o, w, t, &hit) || hit.fraction >= t)
			continue;
		/* What presses lies where the skin was, or did when it came.  A ball deep in the belly
		 * is also in the way of columns at its side, whose skin it never touched. */
		{
			const gfloat length = pad->high;
			const gfloat back_way[3] = { -w[0], -w[1], -w[2] };
			const gfloat end[3] = { o[0] + length * w[0], o[1] + length * w[1], o[2] + length * w[2] };
			LrgRayHit    other;

			if (hit.fraction < length && lrg_physics_shape_cast_ray (it->shape, end, back_way, length, &other)
			    && other.fraction > (pad->touches && pad->by == it->name ? 0.5f * length : 0.01f) && hit.fraction + other.fraction < length - 0.001f)
				continue;
		}
		t = hit.fraction;
		quat_rotate (it->q, hit.normal, normal);
		by = i;
		face = -1;
	}
	for (i = 0; i < n_near; i++)
	{
		gfloat       n[3];
		const gfloat r = meet_face (&g_array_index (faces, Face, near[i]), from, way, t, n);

		if (r < t)
		{
			t = r;
			memcpy (normal, n, sizeof n);
			face = (gint) near[i];
			by = movers->len;
		}
	}
	if (t >= most || -dot3 (normal, way) < SLANT)
	{
		let_go (self, pad);
		return FALSE;
	}
	/* Pressed at a slant, the skin goes the way it is pressed and not along its column: what
	 * counts is how far that is, and how much of its area looks there. */
	slant = MIN (-dot3 (normal, way), 1.0f);
	deep = MIN ((pad->high - t) * slant, (1.0f - LEAST_LEFT) * pad->high);
	for (k = 0; k < 3; k++)
		at[k] = pad->last[k] + deep * normal[k];

	/* the skin sticks to it, as far as friction holds */
	{
		const guint name = face >= 0 ? 0x80000000u + 0u : g_array_index (movers, Mover, by).name;
		gfloat      stuck[3];

		if (pad->touches && pad->by == name && face < 0)
		{
			const Mover *it = &g_array_index (movers, Mover, by);

			quat_rotate (it->q, pad->anchor, stuck);
			for (k = 0; k < 3; k++)
				d[k] = stuck[k] + it->p[k] - at[k];
		}
		else if (pad->touches && pad->by == name)
			/* a soft one goes along by itself: what is known is where the skin was */
			for (k = 0; k < 3; k++)
				d[k] = pad->anchor[k] - at[k];
		else
		{
			/* what it had when it came there */
			to_world (m, pad->u, d);
			{
				const gfloat along = dot3 (d, way);

				for (k = 0; k < 3; k++)
					d[k] -= along * way[k];
			}
		}
		{
			const gfloat out_of = dot3 (d, normal);
			gfloat       far;

			for (k = 0; k < 3; k++)
				d[k] -= out_of * normal[k];
			/* no farther than the flesh is thick, whatever holds it */
			far = sqrtf (dot3 (d, d)) / (0.6f * pad->high);
			if (far > 1.0f)
				for (k = 0; k < 3; k++)
					d[k] /= far;
		}
		pad->by = name;
	}
	memset (out, 0, sizeof *out);
	out->new_one = !pad->touches;
	pad->touches = TRUE;
	/* how fast it is pressed: from its rest at the first touch */
	before_left = pad->left;
	out->pad = (guint) (pad - self->pads);
	out->bone = pad->part >= 0 ? (guint) pad->part : G_MAXUINT;
	out->by = by;
	if (face >= 0)
	{
		memcpy (out->corner, g_array_index (faces, Face, face).corner, sizeof out->corner);
		out->by = movers->len + (guint) face;
	}
	memcpy (out->at, at, sizeof at);
	memcpy (out->axis[0], normal, sizeof normal);
	lrg_dyn_perpendicular (normal, out->axis[1]);
	cross3 (normal, out->axis[1], out->axis[2]);
	/* where it is drawn, and where nothing else of the skin may be beyond */
	for (k = 0; k < 3; k++)
	{
		skin[k] = at[k] + d[k];
		u[k] = skin[k] - pad->last[k];
	}
	to_rest (m, u, u);
	for (k = 0; k < 3; k++)
	{
		pad->v[k] = CLAMP ((u[k] - pad->u[k]) / dt, -20.0f, 20.0f);
		pad->u[k] = u[k];
	}
	to_rest (m, normal, pad->plane);
	for (k = 0; k < 3; k++)
		u[k] = at[k] - m[12 + k];
	to_rest (m, u, u);
	pad->plane[3] = dot3 (pad->plane, u);
	pad->ball[3] = 0.0f;
	if (face < 0 && lrg_physics_shape_get_kind (g_array_index (movers, Mover, by).shape) == LRG_PHYSICS_SHAPE_KIND_SPHERE)
	{
		const Mover *it = &g_array_index (movers, Mover, by);

		for (k = 0; k < 3; k++)
			u[k] = it->p[k] - m[12 + k];
		to_rest (m, u, pad->ball);
		pad->ball[3] = lrg_physics_shape_get_radius (it->shape);
	}
	out->slant = slant;
	out->was = out->new_one ? 1.0f : before_left;
	memcpy (out->aside, d, sizeof d);
	weigh (self, pad, out, deep, dt);
	return TRUE;
}

/* The pelvis gives when it is pressed from the side: bone under flesh, a spring behind springs.
 * All columns of that side sit on it, and what they bear together it bears.  By how far it goes
 * is worked out within the step, for flesh that is nearly flat is many times as stiff. */
static void
give_pelvis (LrgFlesh *self,
             GArray   *touches,
             gfloat    dt)
{
	const gdouble stiff = self->settings[FLESH_PELVIS];
	guint         side, i, round;

	if (!(stiff > 0.0))
		return;
	for (side = 0; side < 2; side++)
	{
		Touch  *on[16];
		gfloat  deep[16], share[16];
		gdouble low = 0.0, high, sum = 0.0, hold = 0.0;
		guint   n = 0;

		for (i = 0; i < touches->len && n < G_N_ELEMENTS (on); i++)
		{
			Touch          *touch = &g_array_index (touches, Touch, i);
			const FleshPad *pad = &self->pads[touch->pad];

			if (!g_str_equal (g_array_index (self->regions, FleshRegion, pad->region).name, "hip") || pad->normal[2] * (side == 0 ? -1.0f : 1.0f) < 0.5f
			    || fabsf (pad->plane[2]) < 0.5f)
				continue;
			on[n] = touch;
			deep[n] = touch->deep;
			/* what goes across the pelvis of how it is pressed */
			share[n] = fabsf (pad->plane[2]);
			sum += pad->force * share[n];
			n++;
		}
		if (n == 0 || sum / stiff < 1e-5)
			continue;
		high = sum / stiff;
		for (round = 0; round < 26; round++)
		{
			const gdouble at = 0.5 * (low + high);
			gdouble       bears = 0.0;

			for (i = 0; i < n; i++)
			{
				weigh (self, &self->pads[on[i]->pad], on[i], MAX (deep[i] - (gfloat) at * share[i], 0.0f), dt);
				bears += self->pads[on[i]->pad].force * share[i];
			}
			if (bears > stiff * at)
				low = at;
			else
				high = at;
		}
		/* and the two together are softer than the flesh */
		for (i = 0; i < n; i++)
			hold += share[i] * share[i] / (dt * dt * on[i]->soft[0]);
		for (i = 0; i < n; i++)
		{
			const gfloat less = (gfloat) (stiff / (stiff + hold));

			on[i]->soft[0] /= less;
			on[i]->bias[0] /= less;
		}
	}
}

/* the skin holds on where it is now, or where it slid to */
static void
hold_on (LrgFlesh     *self,
         const Touch  *touch,
         GArray       *movers)
{
	FleshPad     *pad = &self->pads[touch->pad];
	const gfloat *m = self->world + 16 * pad->bone;
	gfloat        skin[3];
	guint         k;

	to_world (m, pad->u, skin);
	for (k = 0; k < 3; k++)
		skin[k] += pad->last[k];
	if (touch->by < movers->len)
	{
		const Mover *it = &g_array_index (movers, Mover, touch->by);
		gfloat       back[4];

		for (k = 0; k < 3; k++)
			skin[k] -= it->p[k];
		quat_conjugate (it->q, back);
		quat_rotate (back, skin, pad->anchor);
	}
	else
		memcpy (pad->anchor, skin, sizeof skin);
}

void
_lrg_flesh_touch (LrgFlesh         *self,
                  LrgDynamicsWorld *world,
                  gfloat            dt)
{
	g_autoptr(GArray)  movers = g_array_new (FALSE, FALSE, sizeof (Mover));
	g_autoptr(GArray)  faces = g_array_new (FALSE, FALSE, sizeof (Face));
	g_autoptr(GArray)  touches = g_array_new (FALSE, FALSE, sizeof (Touch));
	g_autoptr(GArray)  near = g_array_new (FALSE, FALSE, sizeof (guint));
	const gfloat       friction = (gfloat) self->settings[FLESH_FRICTION];
	const gboolean     pushes = self->ragdoll != NULL;
	gfloat             low[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat             high[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat             gravity[3] = { 0.0f, 0.0f, 0.0f };
	guint              first, r, i, j, k;
	gboolean           lies_hard = FALSE;

	for (i = 0; i < self->n; i++)
		lies_hard = lies_hard || (self->pads[i].touches && self->pads[i].by != 0);
	for (i = 0; i < self->n; i++)
		for (k = 0; k < 3; k++)
		{
			low[k] = MIN (low[k], self->pads[i].last[k] - 0.06f);
			high[k] = MAX (high[k], self->pads[i].last[k] + 0.06f);
		}
	first = pushes ? self->parts->len : 0;
	gather (self, world, low, high, dt, movers);
	gather_faces (self, low, high, faces);
	if (pushes)
	{
		lrg_dyn_world_get_gravity (world, gravity);
		/* A cushion is solved together with what lies on it, and flesh is not in that: what
		 * two solvers tell each other from step to step shakes them.  So there the bones bear
		 * with the shapes they have without flesh, and flesh is pressed for its looks. */
		self->near_soft = is_near_soft (self, low, high) ? SOFT_STAYS : MAX (self->near_soft - dt, 0.0f);
		/* larger ones only in time: grown into a floor they would be thrown out of it */
		if (self->near_soft <= 0.0f)
			use_cores (self, TRUE);
		else if (!lies_hard)
			use_cores (self, FALSE);
	}

	for (r = 0; r < self->regions->len; r++)
	{
		const FleshRegion *region = &g_array_index (self->regions, FleshRegion, r);

		g_array_set_size (near, 0);
		if (faces->len > 0 && region->n > 0)
		{
			gfloat a[3], b[3];

			memcpy (a, self->pads[region->first].last, sizeof a);
			memcpy (b, a, sizeof b);
			for (i = region->first; i < region->first + region->n; i++)
				for (k = 0; k < 3; k++)
				{
					a[k] = MIN (a[k], self->pads[i].last[k]);
					b[k] = MAX (b[k], self->pads[i].last[k]);
				}
			for (i = 0; i < faces->len; i++)
			{
				const Face *face = &g_array_index (faces, Face, i);
				gboolean    in = TRUE;

				for (k = 0; k < 3; k++)
					in = in && face->middle[k] + face->radius > a[k] - 0.03f && face->middle[k] - face->radius < b[k] + 0.03f;
				if (in)
					g_array_append_val (near, i);
			}
		}
		for (i = region->first; i < region->first + region->n; i++)
		{
			Touch touch;

			if (movers->len == first && near->len == 0)
			{
				let_go (self, &self->pads[i]);
				continue;
			}
			if (look (self, &self->pads[i], movers, first, faces, (const guint *) (gpointer) near->data, near->len, dt, &touch))
				g_array_append_val (touches, touch);
		}
	}

	give_pelvis (self, touches, dt);
	if (!pushes)
	{
		/* nobody is pushed: but what is not in physics may ask how hard it presses */
		for (i = 0; i < touches->len; i++)
		{
			const Touch *touch = &g_array_index (touches, Touch, i);

			hold_on (self, touch, movers);
			if (touch->by < movers->len && g_array_index (movers, Mover, touch->by).who > 0)
				for (k = 0; k < 3; k++)
					g_array_index (self->pressers, FleshPresser, g_array_index (movers, Mover, touch->by).who - 1u).push[k]
						-= self->pads[touch->pad].force * touch->axis[0][k];
		}
		for (i = 0; i < self->n; i++)
			memcpy (self->pads[i].lag, self->pads[i].v, sizeof self->pads[i].v);
		return;
	}

	/* The momentum of what swings, by how it changed: the bone has the rest of it.  What is
	 * held by something has it from that, and the bone feels only the spring between them. */
	for (i = 0; i < self->n; i++)
	{
		FleshPad     *pad = &self->pads[i];
		const gfloat *m = self->world + 16 * pad->bone;
		gfloat        change[3];

		/* beside what lies on a cushion the pull of a neighbour has nobody who answers for it */
		if (pad->part >= 0 && !pad->touches && self->cores)
		{
			Mover *bone = &g_array_index (movers, Mover, pad->part);

			for (k = 0; k < 3; k++)
				change[k] = -(pad->v[k] - pad->lag[k]);
			to_world (m, change, change);
			for (k = 0; k < 3; k++)
				change[k] *= pad->turning;
			push_mover (bone, pad->last, change);
			for (k = 0; k < 3; k++)
				change[k] *= pad->turning > 0.0f ? pad->carried / pad->turning - 1.0f : 0.0f;
			push_mover (bone, bone->middle, change);
		}
		memcpy (pad->lag, pad->v, sizeof pad->v);
	}
	/* and what came just now has to take the flesh before it along */
	for (i = 0; i < touches->len; i++)
	{
		const Touch *touch = &g_array_index (touches, Touch, i);
		const gfloat *axis = touch->axis[0];
		gfloat        v[3], w[3], speed, push[3];
		Mover        *by;

		if (!touch->new_one || touch->by >= movers->len || touch->bone == G_MAXUINT)
			continue;
		by = &g_array_index (movers, Mover, touch->by);
		if (by->inv_mass <= 0.0f)
			continue;
		speed_at (by, touch->at, v);
		speed_at (&g_array_index (movers, Mover, touch->bone), touch->at, w);
		speed = (v[0] - w[0]) * axis[0] + (v[1] - w[1]) * axis[1] + (v[2] - w[2]) * axis[2];
		if (speed <= 0.0f)
			continue;
		for (k = 0; k < 3; k++)
			push[k] = -speed * axis[k] / (light_at (by, touch->at, axis) + 1.0f / self->pads[touch->pad].carried);
		push_mover (by, touch->at, push);
		for (k = 0; k < 3; k++)
			push[k] = -push[k];
		push_mover (&g_array_index (movers, Mover, touch->bone), touch->at, push);
	}
	/* what the world will do to all of them in the coming step anyway */
	for (i = 0; i < movers->len; i++)
	{
		Mover *it = &g_array_index (movers, Mover, i);

		for (k = 0; k < 3 && it->inv_mass > 0.0f && !it->sleeps; k++)
			it->v[k] += dt * gravity[k];
	}
	for (i = 0; i < touches->len; i++)
	{
		Touch *touch = &g_array_index (touches, Touch, i);

		for (k = 0; k < 3; k++)
		{
			gfloat light = touch->bone != G_MAXUINT ? light_at (&g_array_index (movers, Mover, touch->bone), touch->at, touch->axis[k]) : 0.0f;

			if (touch->by < movers->len)
				light += light_at (&g_array_index (movers, Mover, touch->by), touch->at, touch->axis[k]);
			touch->mass[k] = 1.0f / (light + touch->soft[k]);
		}
	}
	for (r = 0; r < ROUNDS; r++)
		for (j = 0; j < touches->len; j++)
		{
			Touch *touch = &g_array_index (touches, Touch, r % 2u == 0 ? j : touches->len - 1u - j);
			Mover *bone = touch->bone != G_MAXUINT ? &g_array_index (movers, Mover, touch->bone) : NULL;
			Mover *by = touch->by < movers->len ? &g_array_index (movers, Mover, touch->by) : NULL;
			gfloat v[3] = { 0.0f, 0.0f, 0.0f }, w[3] = { 0.0f, 0.0f, 0.0f }, most;

			/* what is soft has the bones themselves in its solver, see _lrg_flesh_touch() */
			if (bone == NULL || by == NULL)
				continue;
			for (k = 0; k < 3; k++)
			{
				const gfloat was = touch->sum[k];
				gfloat       push[3], change;

				speed_at (bone, touch->at, v);
				if (by != NULL)
					speed_at (by, touch->at, w);
				v[0] -= w[0];
				v[1] -= w[1];
				v[2] -= w[2];
				change = -touch->mass[k] * (dot3 (v, touch->axis[k]) + touch->bias[k] + touch->soft[k] * was);
				if (k == 0)
					touch->sum[0] = MAX (was + change, 0.0f);
				else
				{
					most = friction * touch->sum[0];
					touch->sum[k] = CLAMP (was + change, -most, most);
				}
				change = touch->sum[k] - was;
				push[0] = change * touch->axis[k][0];
				push[1] = change * touch->axis[k][1];
				push[2] = change * touch->axis[k][2];
				push_mover (bone, touch->at, push);
				if (by != NULL)
				{
					push[0] = -push[0];
					push[1] = -push[1];
					push[2] = -push[2];
					push_mover (by, touch->at, push);
				}
			}
		}
	for (i = 0; i < touches->len; i++)
	{
		const Touch *touch = &g_array_index (touches, Touch, i);
		FleshPad    *pad = &self->pads[touch->pad];
		const gfloat most = friction * touch->sum[0];

		if (touch->by >= movers->len)
		{
			hold_on (self, touch, movers);
			continue;
		}
		pad->force = touch->sum[0] / dt;
		/* what slides takes its hold along */
		if ((gfloat) lrg_det_hypot (touch->sum[1], touch->sum[2]) > 0.98f * most)
		{
			const gfloat *m = self->world + 16 * pad->bone;
			gfloat        aside[3], along;

			to_rest (m, touch->axis[0], aside);
			along = dot3 (pad->u, aside);
			for (k = 0; k < 3; k++)
				pad->u[k] = along * aside[k] + 0.85f * (pad->u[k] - along * aside[k]);
		}
		hold_on (self, touch, movers);
	}
	for (i = 0; i < movers->len; i++)
	{
		const Mover *it = &g_array_index (movers, Mover, i);
		gfloat       force[3], torque[3];

		if (it->who > 0)
		{
			FleshPresser *presser = &g_array_index (self->pressers, FleshPresser, it->who - 1u);

			for (k = 0; k < 3; k++)
				presser->push[k] = it->force[k] / dt;
			continue;
		}
		if (it->inv_mass <= 0.0f || (dot3 (it->force, it->force) == 0.0f && dot3 (it->torque, it->torque) == 0.0f))
			continue;
		for (k = 0; k < 3; k++)
		{
			force[k] = it->force[k] / dt;
			torque[k] = it->torque[k] / dt;
		}
		/* somebody who rests on what rests lets it sleep; a push wakes it */
		if (it->sleeps && it->inv_mass * sqrtf (dot3 (it->force, it->force)) > 1.5f * dt * sqrtf (dot3 (gravity, gravity)))
			(void) lrg_dynamics_world_wake_body (world, it->id, NULL);
		lrg_dyn_world_add_quiet_force (world, it->id, force, torque);
	}
}
