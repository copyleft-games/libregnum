/* lrg-living-grip.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hands that hold on to things: a rail, the edge of a table, the frame of a bed.  Somebody
 * who stumbles or gets up looks for what is in reach, the hand goes there, and holds as hard
 * as a hand can: more pulls it off.  Off (LrgLivingBody:grip is 0) nothing of it runs.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

#ifdef RISE_DEV
#include <stdlib.h>
static float dv (int i, float d) { const char *e = g_getenv ("DV"); int k; for (k = 0; e != NULL && k < i; k++) { e = strchr (e, ','); if (e) e++; } return e != NULL ? atof (e) : d; }
#define DV(i, d) dv (i, d)
#else
#define DV(i, d) (d)
#endif
/* N that a hand closes with: 49.7 kg for men, 29.7 kg for women, the pooled peak of 2.4
 * million adults of 69 countries (at 30 to 39 years) */
#define GRIP_MAN    (487.0f)
#define GRIP_WOMAN  (291.0f)
/* of that a hand holds on a round bar that is pulled across the fingers: 1.26 when it is slippery, 1.58
 * when not (Young et al. 2009); and along a bar it is less: across it is 75 to 94 % more
 * (Young et al. 2012) */
#define ON_A_RAIL   (1.26f)
#define ALONG       (0.54f)
/* of that on an edge that fingers only hook over: no number was found, a guess */
#define ON_AN_EDGE  (0.40f)
#define RAIL_THICK  (0.045f)   /* m, half: what a hand closes around (a guess) */
#define TOUCHES_AT  (0.055f)   /* m from its place at which a hand closes */
#define TOO_FAST    (4.0f)     /* m/s at which it cannot any more (a guess) */
#define HAND_REACH  (0.07f)    /* m from the wrist to where it closes */
#define SLIPS_OFF   (0.10f)    /* m slipped, then it has lost it */
#define AGAIN       (0.8f)     /* s until that hand tries once more */
#define LETS_GO     (0.7f)     /* s of calm, then it lets go (a guess) */
#define LOOKS       (0.08f)    /* s from one look to the next */
#define HAND_STIFFNESS (3e4f)  /* N/m of what is soft on a hand (a guess) */
#define PULL_BACK   DV (0, 1.5f)       /* times what is missing under the feet */
#define PULL_SLOW   DV (1, 1.0f)       /* 1/s */
#define PULL_UP     DV (2, 3.0f)       /* 1/s */
#define HOLD_STIFF  DV (3, 120.0f)     /* N m/rad of an arm that holds */
#define LEAST_MASS  (12.0f)    /* kg: what is lighter comes along and is no hold (a guess) */

/* ==========================================================================
 * The hold itself
 * ========================================================================== */

G_DEFINE_FINAL_TYPE (LrgGrip, _lrg_grip, LRG_TYPE_PHYSICS_CONSTRAINT)

static void
grip_setup (LrgPhysicsConstraint *constraint,
            LrgSolverBody        *a,
            LrgSolverBody        *b,
            gfloat                dt)
{
	LrgGrip *self = LRG_GRIP (constraint);
	const gfloat hold = HAND_STIFFNESS * dt + 2.0f * sqrtf (HAND_STIFFNESS * 5.0f);
	gfloat   off[3];
	guint    i;
	guint    k;

	v3_sub (self->local[0], a->com_local, off);
	lrg_dyn_quat_rotate (a->orientation, off, self->arm[0]);
	v3_sub (self->local[1], b->com_local, off);
	lrg_dyn_quat_rotate (b->orientation, off, self->arm[1]);
	lrg_dyn_quat_rotate (b->orientation, self->way_local, self->axis[0]);
	lrg_dyn_perpendicular (self->axis[0], self->axis[1]);
	v3_cross (self->axis[0], self->axis[1], self->axis[2]);
	for (k = 0; k < 3; k++)
		self->off[k] = a->position[k] + self->arm[0][k] - b->position[k] - self->arm[1][k];
	for (i = 0; i < 3; i++)
	{
		gfloat turn[3];
		gfloat back[3];
		gfloat inverse = a->inv_mass + b->inv_mass;

		v3_cross (self->arm[0], self->axis[i], turn);
		lrg_solver_body_mul_inv_inertia (a, turn, back);
		inverse += v3_dot (turn, back);
		v3_cross (self->arm[1], self->axis[i], turn);
		lrg_solver_body_mul_inv_inertia (b, turn, back);
		inverse += v3_dot (turn, back);
		self->soft[i] = 1.0f / (dt * hold);
		self->mass[i] = inverse > 0.0f ? 1.0f / (inverse + self->soft[i]) : 0.0f;
		self->bias[i] = HAND_STIFFNESS * v3_dot (self->off, self->axis[i]) / hold;
	}
}

static void
grip_apply (LrgGrip       *self,
            LrgSolverBody *a,
            LrgSolverBody *b,
            guint          i,
            gfloat         impulse)
{
	const gfloat push[3] = { self->axis[i][0] * impulse, self->axis[i][1] * impulse, self->axis[i][2] * impulse };
	gfloat       turn[3];

	v3_add (a->linear_velocity, push, a->inv_mass, a->linear_velocity);
	v3_cross (self->arm[0], push, turn);
	lrg_solver_body_apply_angular_impulse (a, turn);
	v3_add (b->linear_velocity, push, -b->inv_mass, b->linear_velocity);
	v3_cross (self->arm[1], push, turn);
	turn[0] = -turn[0];
	turn[1] = -turn[1];
	turn[2] = -turn[2];
	lrg_solver_body_apply_angular_impulse (b, turn);
}

static void
grip_warm_start (LrgPhysicsConstraint *constraint,
                 LrgSolverBody        *a,
                 LrgSolverBody        *b,
                 gfloat                ratio)
{
	guint i;

	(void) ratio;
	for (i = 0; i < 3; i++)
		grip_apply (LRG_GRIP (constraint), a, b, i, LRG_GRIP (constraint)->impulse[i]);
}

static gboolean
grip_solve_velocity (LrgPhysicsConstraint *constraint,
                     LrgSolverBody        *a,
                     LrgSolverBody        *b,
                     gfloat                dt)
{
	LrgGrip *self = LRG_GRIP (constraint);
	gfloat   most[2] = { self->most * ALONG * dt, self->most * dt };
	gfloat   want[3];
	gfloat   across;
	gfloat   va[3];
	gfloat   vb[3];
	guint    i;

	for (i = 0; i < 3; i++)
	{
		gfloat speed;

		v3_cross (a->angular_velocity, self->arm[0], va);
		v3_add (va, a->linear_velocity, 1.0f, va);
		v3_cross (b->angular_velocity, self->arm[1], vb);
		v3_add (vb, b->linear_velocity, 1.0f, vb);
		v3_sub (va, vb, va);
		speed = v3_dot (va, self->axis[i]);
		want[i] = self->impulse[i] - self->mass[i] * (speed + self->bias[i] + self->soft[i] * self->impulse[i]);
		/* along the bar it only rubs */
		if (i == 0)
			want[0] = CLAMP (want[0], -most[0], most[0]);
		else
		{
			const gfloat other = self->impulse[3 - i];

			across = sqrtf (MAX (most[1] * most[1] - other * other, 0.0f));
			want[i] = CLAMP (want[i], -across, across);
		}
		grip_apply (self, a, b, i, want[i] - self->impulse[i]);
		self->impulse[i] = want[i];
	}
	return TRUE;
}

static void
grip_post_solve (LrgPhysicsConstraint *constraint,
                 LrgSolverBody        *a,
                 LrgSolverBody        *b,
                 gfloat                dt)
{
	LrgGrip     *self = LRG_GRIP (constraint);
	const gfloat give = self->most / HAND_STIFFNESS;
	const gfloat length = v3_length (self->off);
	gfloat       back[4];
	gfloat       slip[3];
	guint        k;

	(void) a;
	for (k = 0; k < 3; k++)
		self->force[k] = -(self->axis[0][k] * self->impulse[0] + self->axis[1][k] * self->impulse[1] + self->axis[2][k] * self->impulse[2]) / dt;
	/* what is stretched further than its force goes has slipped: the hand holds a bit further on */
	if (length > give)
	{
		v3_add (self->off, self->off, -give / length, slip);
		_living_quat_conj (b->orientation, back);
		lrg_dyn_quat_rotate (back, slip, slip);
		v3_add (self->local[1], slip, 1.0f, self->local[1]);
		self->slipped += length - give;
	}
}

static void
grip_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	memset (LRG_GRIP (constraint)->impulse, 0, sizeof LRG_GRIP (constraint)->impulse);
}

static void
_lrg_grip_class_init (LrgGripClass *klass)
{
	LrgPhysicsConstraintClass *constraint = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	constraint->setup = grip_setup;
	constraint->warm_start = grip_warm_start;
	constraint->solve_velocity = grip_solve_velocity;
	constraint->post_solve = grip_post_solve;
	constraint->reset_warm_start = grip_reset_warm_start;
}

static void
_lrg_grip_init (LrgGrip *self)
{
	(void) self;
}

/* ==========================================================================
 * What can be held
 * ========================================================================== */

typedef struct
{
	gfloat best;               /* the lower the better */
	guint  body;
	gfloat at[3];
	gfloat way[3];             /* of the bar or the edge */
	gfloat share;
	/* what is looked for */
	gfloat from[3];            /* the shoulder */
	gfloat like[3];            /* where a hold would be best */
	gfloat reach;
	gfloat least;              /* m along up */
	gfloat highest;
	gfloat up[3];
} Search;

/* the place on the line from @a to @b nearest to where it would be best */
static void
offer (Search       *search,
       guint         body,
       const gfloat *a,
       const gfloat *b,
       gfloat        share)
{
	gfloat way[3];
	gfloat off[3];
	gfloat at[3];
	gfloat length;
	gfloat t;
	gfloat cost;

	v3_sub (b, a, way);
	length = v3_length (way);
	if (length < 0.08f)
		return;
	v3_unit (way);
	v3_sub (search->like, a, off);
	/* a hand is 8 cm wide */
	t = CLAMP (v3_dot (off, way), 0.04f, length - 0.04f);
	v3_add (a, way, t, at);
	v3_sub (at, search->from, off);
	if (v3_length (off) > search->reach || v3_dot (at, search->up) < search->least || v3_dot (at, search->up) > search->highest)
		return;
	v3_sub (at, search->like, off);
	cost = v3_length (off) + 0.25f * (1.0f - share);
	if (cost >= search->best)
		return;
	search->best = cost;
	search->body = body;
	search->share = share;
	memcpy (search->at, at, sizeof at);
	memcpy (search->way, way, sizeof way);
}

/* @m: 4 x 4, by columns */
static void
place (const gfloat *m,
       gfloat        x,
       gfloat        y,
       gfloat        z,
       gfloat       *out)
{
	guint k;

	for (k = 0; k < 3; k++)
		out[k] = m[12 + k] + m[k] * x + m[4 + k] * y + m[8 + k] * z;
}

static void
look_at_shape (Search          *search,
               guint            body,
               LrgPhysicsShape *shape,
               const gfloat    *m)
{
	const LrgPhysicsShapeKind kind = lrg_physics_shape_get_kind (shape);
	gfloat a[3];
	gfloat b[3];
	guint  i;
	guint  k;

	if (kind == LRG_PHYSICS_SHAPE_KIND_COMPOUND)
	{
		for (i = 0; i < lrg_physics_shape_get_child_count (shape); i++)
		{
			gfloat           p[3];
			gfloat           q[4];
			gfloat           child[16] = { 0.0f };
			LrgPhysicsShape *one = lrg_physics_shape_get_child (shape, i, p, q);

			if (one == NULL)
				continue;
			for (k = 0; k < 3; k++)
			{
				gfloat axis[3] = { 0.0f, 0.0f, 0.0f };

				axis[k] = 1.0f;
				lrg_dyn_quat_rotate (q, axis, axis);
				place (m, axis[0], axis[1], axis[2], child + 4 * k);
				v3_sub (child + 4 * k, m + 12, child + 4 * k);
			}
			place (m, p[0], p[1], p[2], child + 12);
			child[15] = 1.0f;
			look_at_shape (search, body, one, child);
		}
		return;
	}
	if (kind == LRG_PHYSICS_SHAPE_KIND_CAPSULE || kind == LRG_PHYSICS_SHAPE_KIND_CYLINDER)
	{
		const gfloat half = lrg_physics_shape_get_half_height (shape);

		if (lrg_physics_shape_get_radius (shape) > RAIL_THICK)
			return;
		place (m, 0.0f, -half, 0.0f, a);
		place (m, 0.0f, half, 0.0f, b);
		offer (search, body, a, b, 1.0f);
		return;
	}
	if (kind == LRG_PHYSICS_SHAPE_KIND_BOX)
	{
		gfloat h[3];
		guint  thin = 0;
		guint  top = 3;
		gfloat sign = 1.0f;

		lrg_physics_shape_get_half_extents (shape, h);
		for (k = 0; k < 3; k++)
		{
			const gfloat up = v3_dot (m + 4 * k, search->up);

			thin += h[k] <= RAIL_THICK;
			if (fabsf (up) > 0.85f)
			{
				top = k;
				sign = up < 0.0f ? -1.0f : 1.0f;
			}
		}
		if (thin >= 2)
		{
			/* a bar: along its longest side */
			const guint l = h[0] > h[1] ? (h[0] > h[2] ? 0 : 2) : (h[1] > h[2] ? 1 : 2);
			gfloat      e[3] = { 0.0f, 0.0f, 0.0f };

			e[l] = h[l];
			place (m, -e[0], -e[1], -e[2], a);
			place (m, e[0], e[1], e[2], b);
			offer (search, body, a, b, 1.0f);
			return;
		}
		if (top == 3)
			return;
		/* the four edges of what is its upper side, those that look at him */
		for (i = 0; i < 4; i++)
		{
			const guint u = (top + 1 + i / 2) % 3;
			const guint v = 3 - top - u;
			const gfloat out = (i & 1u) != 0u ? 1.0f : -1.0f;
			gfloat      e[3];
			gfloat      off[3];

			e[top] = sign * h[top];
			e[u] = out * h[u];
			e[v] = -h[v];
			place (m, e[0], e[1], e[2], a);
			e[v] = h[v];
			place (m, e[0], e[1], e[2], b);
			v3_sub (search->from, a, off);
			if (out * v3_dot (off, m + 4 * u) < -0.12f)
				continue;
			offer (search, body, a, b, h[top] <= RAIL_THICK || h[u] <= RAIL_THICK ? 0.5f * (1.0f + ON_AN_EDGE) : ON_AN_EDGE);
		}
	}
}

static gboolean
is_own (LrgLivingBody *self,
        guint          body)
{
	guint i;

	for (i = 0; i < self->n; i++)
		if (self->parts[i].body == body)
			return TRUE;
	return FALSE;
}

/* something for that hand; FALSE when there is nothing */
static gboolean
find_hold (LrgLivingBody *self,
           guint          hand,
           LivingGrip    *grip)
{
	const LivingPart *upper = &self->parts[self->role[ROLE_UPPER_ARM + hand]];
	const LivingPart *lower = &self->parts[self->role[ROLE_FOREARM + hand]];
	const LivingPart *wrist = &self->parts[self->role[ROLE_HAND + hand]];
	const gfloat      out = hand == 0 ? -1.0f : 1.0f;
	g_autoptr(GArray) near = NULL;
	Search            search;
	gfloat            side[3];
	gfloat            way[3];
	gfloat            low[3];
	gfloat            high[3];
	gfloat            floor_at;
	gfloat            fast;
	guint             i;
	guint             k;

	memset (&search, 0, sizeof search);
	search.best = G_MAXFLOAT;
	memcpy (search.up, self->up, sizeof search.up);
	memcpy (search.from, upper->pivot, sizeof search.from);
	/* where the shoulder is when the hand gets there */
	v3_sub (self->vel, self->ground, way);
	v3_add (search.from, way, 0.18f, search.from);
	v3_sub (lower->pivot, upper->pivot, side);
	search.reach = v3_length (side);
	v3_sub (wrist->pivot, lower->pivot, side);
	search.reach = 0.97f * (search.reach + v3_length (side)) + HAND_REACH;
	v3_cross (self->ahead, self->up, side);
	v3_level (way, self->up);
	fast = v3_length (way);
	memcpy (search.like, search.from, sizeof search.like);
	v3_add (search.like, self->up, self->state == LRG_LIVING_RISES ? -0.30f : -0.35f, search.like);
	v3_add (search.like, side, 0.15f * out, search.like);
	if (self->state == LRG_LIVING_RISES || fast < 0.1f)
		v3_add (search.like, self->ahead, 0.35f, search.like);
	else
		v3_add (search.like, way, 0.35f / fast, search.like);
	floor_at = MIN (v3_dot (self->legs[0].sole, self->up), v3_dot (self->legs[1].sole, self->up));
	search.least = floor_at + 0.25f;
	search.highest = v3_dot (search.from, self->up) + 0.35f;
	for (k = 0; k < 3; k++)
	{
		low[k] = search.from[k] - search.reach;
		high[k] = search.from[k] + search.reach;
	}
	near = lrg_dynamics_world_overlap_aabb (self->world, low, high, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL));
	for (i = 0; near != NULL && i < near->len; i++)
	{
		const guint         id = g_array_index (near, guint, i);
		LrgDynamicsBodyKind kind;
		LrgPhysicsShape    *shape = lrg_dynamics_world_get_shape (self->world, id);
		gfloat              m[16];

		if (shape == NULL || is_own (self, id) || lrg_dynamics_world_get_sensor (self->world, id) || !lrg_dynamics_world_get_body_kind (self->world, id, &kind, NULL)
		    || (kind == LRG_DYNAMICS_BODY_DYNAMIC && lrg_dynamics_world_get_mass (self->world, id) < LEAST_MASS) || !lrg_dynamics_world_get_transform (self->world, id, m, NULL))
			continue;
		look_at_shape (&search, id, shape, m);
	}
	if (search.best == G_MAXFLOAT)
		return FALSE;
	{
		/* nothing between him and it */
		gfloat    to[3];
		LrgRayHit hit;

		v3_sub (search.at, upper->pivot, to);
		lrg_ray_hit_reset (&hit);
		if (lrg_dynamics_world_raycast (self->world, upper->pivot, to, 0.9f, ~(1u << LRG_PHYSICS_LAYER_RAGDOLL), LRG_DYNAMICS_WORLD_BODY, &hit))
			return FALSE;
	}
	{
		LrgSolverBody held;
		gfloat        back[4];
		gfloat        off[3];
		gfloat        at[3];

		if (!lrg_dynamics_world_get_solver_body (self->world, search.body, &held, NULL))
			return FALSE;
		_living_quat_conj (held.orientation, back);
		v3_sub (search.at, held.position, off);
		lrg_dyn_quat_rotate (back, off, at);
		v3_add (at, held.com_local, 1.0f, grip->at_local);
		lrg_dyn_quat_rotate (back, search.way, grip->way_local);
	}
	grip->body = search.body;
	grip->share = search.share;
	return TRUE;
}

/* ==========================================================================
 * Reaching, holding, letting go
 * ========================================================================== */

void
_living_let_go (LrgLivingBody *self,
                guint          hand)
{
	LivingGrip *grip = &self->grips[hand];

	if (grip->hold != NULL)
	{
		if (lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (grip->hold)))
			lrg_dynamics_world_remove_constraint (self->world, LRG_PHYSICS_CONSTRAINT (grip->hold));
		g_clear_object (&grip->hold);
	}
	grip->reaches = FALSE;
	grip->calm = 0.0f;
}

/* where the hold is now; FALSE when what it was on is gone */
static gboolean
where_is_it (LrgLivingBody    *self,
             const LivingGrip *grip,
             gfloat           *at,
             gfloat           *speed)
{
	LrgSolverBody held;
	gfloat        off[3];

	if (!lrg_dynamics_world_get_solver_body (self->world, grip->body, &held, NULL))
		return FALSE;
	v3_sub (grip->hold != NULL ? grip->hold->local[1] : grip->at_local, held.com_local, off);
	lrg_dyn_quat_rotate (held.orientation, off, off);
	v3_add (held.position, off, 1.0f, at);
	v3_cross (held.angular_velocity, off, speed);
	v3_add (speed, held.linear_velocity, 1.0f, speed);
	return TRUE;
}

/* N a hand holds with, before what it is on */
static gfloat
strength_of (LrgLivingBody *self,
             guint          hand)
{
	return self->grip * self->strength * self->region[LRG_LIVING_REGION_ARM_L + hand] * (1.0f - self->grips[hand].rest.tired)
	       * (GRIP_MAN + (GRIP_WOMAN - GRIP_MAN) * self->female) * ON_A_RAIL * self->body_mass / 75.0f;
}

gboolean
_living_holds (LrgLivingBody *self,
               guint          hand,
               gfloat        *at,
               gfloat        *most)
{
	gfloat speed[3];

	if (self->grips[hand].hold == NULL || !where_is_it (self, &self->grips[hand], at, speed))
		return FALSE;
	*most = self->grips[hand].hold->most;
	return TRUE;
}

/* After arms were told what to do: those that reach for something or hold it do that. */
void
_living_grip (LrgLivingBody *self,
              gfloat         dt)
{
	const gboolean stumbles = (self->state == LRG_LIVING_STANDS || self->state == LRG_LIVING_STEPS) && (v3_length (self->need) > 0.01f || self->worry > 0.12f || self->lost > 0.05f);
	const gboolean falls = self->state == LRG_LIVING_FALLS && self->since < 0.5f;
	const gboolean rises = self->state == LRG_LIVING_RISES && _living_rise_wants_hold (self);
	const gboolean may = self->state != LRG_LIVING_LIMP && self->state != LRG_LIVING_LIES && self->state != LRG_LIVING_FLIES;
	gfloat         side[3];
	guint          i;
	guint          k;

	if (self->grip <= 0.0f)
	{
		for (i = 0; i < 2; i++)
			if (self->grips[i].hold != NULL || self->grips[i].reaches)
				_living_let_go (self, i);
		return;
	}
	v3_cross (self->ahead, self->up, side);
	for (i = 0; i < 2; i++)
	{
		LivingGrip *grip = &self->grips[i];
		LivingPart *hand;
		gfloat      at[3];
		gfloat      speed[3];
		gfloat      off[3];
		gfloat      elbow[3];
		gfloat      pull[3];
		gfloat      most;

		if (self->role[ROLE_UPPER_ARM + i] < 0 || self->role[ROLE_FOREARM + i] < 0 || self->role[ROLE_HAND + i] < 0)
			continue;
		hand = &self->parts[self->role[ROLE_HAND + i]];
		grip->wait = MAX (grip->wait - dt, 0.0f);
		{
			gdouble tires;
			gdouble rests;

			_lrg_muscle_get_fatigue (LRG_MUSCLE_WRIST, &tires, &rests);
			_lrg_muscle_rest_advance (&grip->rest, grip->hold != NULL ? MIN (v3_length (grip->hold->force) / MAX (grip->hold->most, 1.0f), 1.0f) * (1.0f - grip->rest.tired) : 0.0f,
			                          tires, rests, dt);
		}
		most = strength_of (self, i);
		if ((grip->hold != NULL || grip->reaches) && (!may || most < 20.0f || !where_is_it (self, grip, at, speed)))
			_living_let_go (self, i);
		if (grip->hold != NULL)
		{
			gfloat far[3];

			grip->hold->most = most * grip->share;
			v3_sub (hand->pivot, at, far);
			if (grip->hold->slipped > SLIPS_OFF || v3_length (far) > 0.30f)
			{
				_living_let_go (self, i);
				grip->wait = AGAIN;
				continue;
			}
			/* nothing needs it any more: at rest, and the feet beside each other */
			v3_sub (self->legs[1].sole, self->legs[0].sole, far);
			if (stumbles || falls || self->state == LRG_LIVING_RISES || self->state == LRG_LIVING_FALLS || self->low > 0.02f)
				grip->calm = 0.0f;
			else
				grip->calm += self->swing < 0 && fabsf (v3_dot (far, self->ahead)) < 0.10f && fabsf (v3_dot (far, side) - 0.21f) < 0.10f ? dt : 0.12f * dt;
			if (grip->calm > LETS_GO)
			{
				_living_let_go (self, i);
				continue;
			}
		}
		else
		{
			if (!(stumbles || falls || rises) || grip->wait > 0.0f)
			{
				grip->reaches = FALSE;
				continue;
			}
			grip->looked -= dt;
			if (!grip->reaches || grip->looked <= 0.0f)
			{
				grip->looked = LOOKS;
				grip->reaches = find_hold (self, i, grip) && where_is_it (self, grip, at, speed);
			}
			if (!grip->reaches)
				continue;
			/* there: it closes */
			{
				gfloat palm[3];
				gfloat v[3];

				v3_sub (hand->at, hand->pivot, off);
				if (!v3_unit (off))
					continue;
				v3_add (hand->pivot, off, HAND_REACH, palm);
				v3_sub (palm, at, off);
				v3_sub (hand->v, speed, v);
				if (v3_length (off) < TOUCHES_AT + 0.02f && v3_length (v) < TOO_FAST)
				{
					LrgSolverBody own;
					gfloat        back[4];

					if (!lrg_dynamics_world_get_solver_body (self->world, hand->body, &own, NULL))
						continue;
					grip->hold = g_object_new (LRG_TYPE_GRIP, "body-a", hand->body, "body-b", grip->body, NULL);
					/* held as it lies there, the hand is not drawn into the bar */
					_living_quat_conj (own.orientation, back);
					v3_sub (at, own.position, v);
					lrg_dyn_quat_rotate (back, v, v);
					v3_add (v, own.com_local, 1.0f, grip->hold->local[0]);
					memcpy (grip->hold->local[1], grip->at_local, sizeof grip->at_local);
					memcpy (grip->hold->way_local, grip->way_local, sizeof grip->way_local);
					grip->hold->most = most * grip->share;
					grip->calm = 0.0f;
					if (!lrg_dynamics_world_add_constraint (self->world, LRG_PHYSICS_CONSTRAINT (grip->hold), NULL, NULL))
						g_clear_object (&grip->hold);
				}
			}
		}
		/* the wrist short of it, the elbow down and out; and who holds on pulls himself back
		 * to where he stood */
		v3_sub (at, self->parts[self->role[ROLE_UPPER_ARM + i]].pivot, off);
		if (!v3_unit (off))
			continue;
		v3_add (at, off, -HAND_REACH, off);
		memset (pull, 0, sizeof pull);
		if (grip->hold != NULL && (self->state <= LRG_LIVING_STEPS || self->state == LRG_LIVING_FALLS))
		{
			/* What the feet do not give: the pressure under them is short of where it would have
			 * to be by so much, and the hand makes that up; and who sinks hangs on it. */
			const gfloat high = MAX (_living_height (self), 0.4f);
			const gfloat sinks = v3_dot (self->vel, self->up) - v3_dot (self->ground, self->up);
			const guint  hands = self->grips[1 - i].hold != NULL ? 2 : 1;
			gfloat       length;

			for (k = 0; k < 3; k++)
				pull[k] = -PULL_BACK * self->mass * self->gravity / high * self->need[k] - PULL_SLOW * self->mass * (self->felt_vel[k] - self->ground[k]);
			v3_level (pull, self->up);
			v3_add (pull, self->up, CLAMP (-PULL_UP * self->mass * MIN (sinks, 0.0f), 0.0f, 0.5f * self->mass * self->gravity), pull);
			length = v3_length (pull);
			if (length > 0.95f * (gfloat) hands * grip->hold->most)
				v3_add (pull, pull, 0.95f * (gfloat) hands * grip->hold->most / length - 1.0f, pull);
			for (k = 0; k < 3; k++)
				pull[k] /= (gfloat) hands;
		}
		if (grip->hold == NULL)
			v3_add (off, speed, 0.05f, off);
		for (k = 0; k < 3; k++)
			elbow[k] = -self->up[k] + (i == 0 ? -0.6f : 0.6f) * side[k] - 0.3f * self->ahead[k];
		_living_put_hand (self, i, off, elbow, grip->hold != NULL ? HOLD_STIFF : 130.0f);
		if (grip->hold != NULL && self->state != LRG_LIVING_RISES)
			for (k = 0; k < 3; k++)
				_living_carry (self, (guint) self->role[k == 0 ? ROLE_UPPER_ARM + i : k == 1 ? ROLE_FOREARM + i : ROLE_HAND + i], pull, at, 0.0f,
				               self->parts[self->role[k == 0 ? ROLE_UPPER_ARM + i : k == 1 ? ROLE_FOREARM + i : ROLE_HAND + i]].torque);
	}
}
