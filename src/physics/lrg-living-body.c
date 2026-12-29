/* lrg-living-body.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a body feels, and what its muscles are told.  Each substep of the world, before it:
 * feel (every part, the centre of mass, the feet), decide (lrg-living-balance.c), tell the
 * muscles.  Nothing here pushes a body: all that is applied are torques between two parts,
 * equal and opposite, by LrgMuscle, but for the help at the hips, which is off.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../substance/lrg-handling.h"
#include "lrg-dynamics-private.h"
#include "lrg-living-private.h"

G_DEFINE_FINAL_TYPE (LrgLivingBody, lrg_living_body, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_STRENGTH,
	PROP_FEMALE,
	PROP_BODY_MASS,
	PROP_REACTION_TIME,
	PROP_HELP,
	PROP_RISE_HELP,
	PROP_GRIP,
	PROP_TONE_TIME,
	PROP_TISSUE,
	PROP_SWAY,
	PROP_AWAKE,
	PROP_TIRES,
	PROP_RISES,
	PROP_STATE,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_CHANGED,
	SIGNAL_STEPPED,
	SIGNAL_LANDED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

/* s until a muscle does what it is told, and s until it lets go: round numbers of
 * physiology (guesses) */
/* rounds of the solver more than the rest has, so that a load gets through all joints at once */
#define ROUNDS (32)
/* kg m2 of the leg of a man and a woman of 75 kg and 1.76 m about the hip, each part as a point */
#define LEG_INERTIA (2.4701f)
#define LEG_INERTIA_WOMAN (2.5741f)
/* m the balance point is lower when somebody stands than with the joints as they were made */
#define STANDS_LOWER (0.0407f)
#define RISE_TIME (0.045f)
#define LET_GO_TIME (0.055f)
/* s of muscles that knew what comes and were tense before a landing (a guess) */
#define TENSE_TIME (0.010f)

GType
lrg_living_state_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_LIVING_STANDS, "LRG_LIVING_STANDS", "stands" },
			{ LRG_LIVING_STEPS, "LRG_LIVING_STEPS", "steps" },
			{ LRG_LIVING_FLIES, "LRG_LIVING_FLIES", "flies" },
			{ LRG_LIVING_FALLS, "LRG_LIVING_FALLS", "falls" },
			{ LRG_LIVING_LIES, "LRG_LIVING_LIES", "lies" },
			{ LRG_LIVING_RISES, "LRG_LIVING_RISES", "rises" },
			{ LRG_LIVING_LIMP, "LRG_LIVING_LIMP", "limp" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgLivingState", values));
	}
	return type;
}

GType
lrg_living_region_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_LIVING_REGION_NECK, "LRG_LIVING_REGION_NECK", "neck" },
			{ LRG_LIVING_REGION_TRUNK, "LRG_LIVING_REGION_TRUNK", "trunk" },
			{ LRG_LIVING_REGION_ARM_L, "LRG_LIVING_REGION_ARM_L", "arm-l" },
			{ LRG_LIVING_REGION_ARM_R, "LRG_LIVING_REGION_ARM_R", "arm-r" },
			{ LRG_LIVING_REGION_LEG_L, "LRG_LIVING_REGION_LEG_L", "leg-l" },
			{ LRG_LIVING_REGION_LEG_R, "LRG_LIVING_REGION_LEG_R", "leg-r" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgLivingRegion", values));
	}
	return type;
}

/* ==========================================================================
 * Turns
 * ========================================================================== */

void
_living_quat_conj (const gfloat *q,
                   gfloat       *out)
{
	out[0] = -q[0];
	out[1] = -q[1];
	out[2] = -q[2];
	out[3] = q[3];
}

static void
quat_from_columns (const gfloat *x,
                   const gfloat *y,
                   const gfloat *z,
                   gfloat       *q)
{
	const gfloat trace = x[0] + y[1] + z[2];
	gfloat       s;

	if (trace > 0.0f)
	{
		s = 2.0f * sqrtf (trace + 1.0f);
		q[3] = 0.25f * s;
		q[0] = (y[2] - z[1]) / s;
		q[1] = (z[0] - x[2]) / s;
		q[2] = (x[1] - y[0]) / s;
	}
	else if (x[0] > y[1] && x[0] > z[2])
	{
		s = 2.0f * sqrtf (1.0f + x[0] - y[1] - z[2]);
		q[3] = (y[2] - z[1]) / s;
		q[0] = 0.25f * s;
		q[1] = (y[0] + x[1]) / s;
		q[2] = (z[0] + x[2]) / s;
	}
	else if (y[1] > z[2])
	{
		s = 2.0f * sqrtf (1.0f + y[1] - x[0] - z[2]);
		q[3] = (z[0] - x[2]) / s;
		q[0] = (y[0] + x[1]) / s;
		q[1] = 0.25f * s;
		q[2] = (z[1] + y[2]) / s;
	}
	else
	{
		s = 2.0f * sqrtf (1.0f + z[2] - x[0] - y[1]);
		q[3] = (x[1] - y[0]) / s;
		q[0] = (z[0] + x[2]) / s;
		q[1] = (z[1] + y[2]) / s;
		q[2] = 0.25f * s;
	}
	lrg_dyn_quat_normalize (q);
}

void
_living_quat_between (const gfloat *x,
                      const gfloat *y,
                      const gfloat *to_x,
                      const gfloat *to_y,
                      gfloat       *out)
{
	gfloat from[2][3][3];
	gfloat one[4];
	gfloat two[4];
	guint  i;

	for (i = 0; i < 2; i++)
	{
		memcpy (from[i][0], i == 0 ? x : to_x, sizeof from[i][0]);
		memcpy (from[i][1], i == 0 ? y : to_y, sizeof from[i][1]);
		v3_unit (from[i][0]);
		v3_level (from[i][1], from[i][0]);
		if (!v3_unit (from[i][1]))
			lrg_dyn_perpendicular (from[i][0], from[i][1]);
		v3_cross (from[i][0], from[i][1], from[i][2]);
	}
	quat_from_columns (from[0][0], from[0][1], from[0][2], one);
	quat_from_columns (from[1][0], from[1][1], from[1][2], two);
	_living_quat_conj (one, one);
	lrg_dyn_quat_mul (two, one, out);
}

void
_living_quat_vector (const gfloat *q,
                     gfloat       *turn)
{
	const gfloat sign = q[3] < 0.0f ? -1.0f : 1.0f;
	const gfloat length = v3_length (q);
	const gfloat scale = length > 1e-6f ? 2.0f * (gfloat) lrg_det_atan2 (length, sign * q[3]) / length : 2.0f;

	turn[0] = sign * q[0] * scale;
	turn[1] = sign * q[1] * scale;
	turn[2] = sign * q[2] * scale;
}

void
_living_quat_from (const gfloat *turn,
                   gfloat       *out)
{
	const gfloat angle = v3_length (turn);
	const gfloat scale = angle > 1e-6f ? (gfloat) lrg_det_sin (0.5f * angle) / angle : 0.5f;

	out[0] = turn[0] * scale;
	out[1] = turn[1] * scale;
	out[2] = turn[2] * scale;
	out[3] = (gfloat) lrg_det_cos (0.5f * angle);
}

/* Where every part is now, and all of them together.  Before each step, and by whoever asks
 * between a body being made and its first one. */
void
_living_read (LrgLivingBody *self)
{
	gfloat momentum[3] = { 0.0f, 0.0f, 0.0f };
	guint  i;
	guint  k;

	self->mass = 0.0f;
	memset (self->com, 0, sizeof self->com);
	for (i = 0; i < self->n; i++)
	{
		LivingPart   *part = &self->parts[i];
		LrgSolverBody body;
		gfloat        off[3];

		if (!lrg_dynamics_world_get_solver_body (self->world, part->body, &body, NULL))
			continue;
		part->mass = body.inv_mass > 0.0f ? 1.0f / body.inv_mass : 0.0f;
		memcpy (part->at, body.position, sizeof part->at);
		memcpy (part->q, body.orientation, sizeof part->q);
		memcpy (part->v, body.linear_velocity, sizeof part->v);
		memcpy (part->w, body.angular_velocity, sizeof part->w);
		v3_sub (part->anchor, body.com_local, off);
		lrg_dyn_quat_rotate (part->q, off, part->pivot);
		v3_add (part->at, part->pivot, 1.0f, part->pivot);
		self->mass += part->mass;
		v3_add (self->com, part->at, part->mass, self->com);
		v3_add (momentum, part->v, part->mass, momentum);
	}
	for (k = 0; k < 3; k++)
	{
		self->com[k] /= MAX (self->mass, 1e-6f);
		self->vel[k] = momentum[k] / MAX (self->mass, 1e-6f);
	}
}

/* 1 when it is all but that: a mean body is to be one */
static gfloat
near_one (gfloat times)
{
	return fabsf (times - 1.0f) < 0.002f ? 1.0f : times;
}

/* How high the balance point is when it stands, and how much there is to hold and to swing:
 * by the masses the world has now, so that what it wears and carries counts. */
static void
measure (LrgLivingBody *self)
{
	gfloat sum = 0.0f;
	gfloat high = 0.0f;
	gfloat low = G_MAXFLOAT;
	guint  i;
	guint  k;

	self->size = near_one (self->legs[0].reach / 0.831f);
	self->pace = self->size == 1.0f ? 1.0f : sqrtf (self->size);
	for (i = 0; i < self->n; i++)
	{
		const LivingPart *part = &self->parts[i];
		LrgSolverBody     body;
		gfloat            center[3];

		if (!lrg_dynamics_world_get_solver_body (self->world, part->body, &body, NULL))
			continue;
		lrg_dyn_quat_rotate (part->rest, body.com_local, center);
		high += part->mass * (part->bind[1] + center[1]);
		sum += part->mass;
	}
	for (i = 0; i < 2; i++)
	{
		const LivingLeg *leg = &self->legs[i];
		const gint       joints[3] = { leg->thigh, leg->shank, leg->foot };
		gfloat           about = 0.0f;

		low = MIN (low, self->parts[leg->foot].bind[1] - leg->half[1]);
		for (k = 0; k < 3; k++)
		{
			const LivingPart *part = &self->parts[joints[k]];
			const gfloat      far = part->bind[1] - self->parts[leg->thigh].bind[1] - 0.5f * leg->upper;

			about += part->mass * far * far;
		}
		self->leg_heavy[i] = near_one (about / (LEG_INERTIA + self->female * (LEG_INERTIA_WOMAN - LEG_INERTIA)));
	}
	high = high / MAX (sum, 1e-6f) - low;
	/* the knees of who stands are not quite straight */
	self->high = MAX (high - STANDS_LOWER * self->size, 0.3f * self->height);
	self->heavy = near_one (sum / 75.0f) * self->size;
	self->weighed = sum;
}

/* ==========================================================================
 * Feeling
 * ========================================================================== */

static void
feel (LrgLivingBody *self,
      gfloat         dt)
{
	gfloat late[3] = { 0.0f, 0.0f, 0.0f };
	gfloat late_at[3] = { 0.0f, 0.0f, 0.0f };
	guint  delay;
	guint  i;
	guint  k;

	_living_read (self);
	if (fabsf (self->mass - self->weighed) > 1e-3f)
		measure (self);
	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];
		gfloat      wb[4];
		gfloat      inverse[4];
		gfloat      now[4];
		gfloat      turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		gfloat      length;
		gfloat      w[3];

		if (part->parent < 0)
			continue;
		lrg_dyn_quat_mul (self->parts[part->parent].q, part->frame_a, part->wa);
		lrg_dyn_quat_mul (part->q, part->frame_b, wb);
		_living_quat_conj (part->wa, inverse);
		lrg_dyn_quat_mul (inverse, wb, now);
		if (now[3] < 0.0f)
			for (k = 0; k < 4; k++)
				now[k] = -now[k];
		part->angle[0] = 2.0f * (gfloat) lrg_det_atan2 (now[0], now[3]);
		length = sqrtf (now[0] * now[0] + now[3] * now[3]);
		if (length > 1e-6f)
		{
			turn[0] = -now[0] / length;
			turn[3] = now[3] / length;
		}
		lrg_dyn_quat_mul (now, turn, now);
		_living_quat_vector (now, w);
		part->angle[1] = w[1];
		part->angle[2] = w[2];
		v3_sub (part->w, self->parts[part->parent].w, w);
		lrg_dyn_quat_inv_rotate (part->wa, w, part->speed);
	}
	/* What it had not expected it only knows of after a while: what the ground and the
	 * weight did it does. */
	delay = (guint) CLAMP (floorf (self->reaction / dt + 0.5f), 0.0f, (gfloat) (LIVING_DELAY - 1));
	for (k = 0; k < 3; k++)
	{
		const gfloat odd = self->vel[k] - self->last_vel[k] - self->expected[k] * dt;

		self->surprise[self->surprises % LIVING_DELAY][k] = self->surprises == 0 ? 0.0f : odd;
		self->last_vel[k] = self->vel[k];
	}
	self->surprises++;
	for (i = 1; i <= delay; i++)
	{
		const gfloat *odd = self->surprise[(self->surprises + LIVING_DELAY - i) % LIVING_DELAY];

		v3_add (late, odd, 1.0f, late);
		v3_add (late_at, odd, (gfloat) i * dt, late_at);
	}
	v3_add (self->com, late_at, -1.0f, self->felt_com);
	if (self->sway > 0.0f && self->awake)
		_living_sway (self, dt);
	v3_add (self->vel, late, -1.0f, self->felt_vel);
}

/* ==========================================================================
 * Telling the muscles
 * ========================================================================== */

/* the turn of a part from the bind pose, in the world -> its joint */
void
_living_aim_world (LrgLivingBody *self,
                   guint          index,
                   const gfloat  *orientation)
{
	LivingPart *part = &self->parts[index];
	gfloat      wb[4];
	gfloat      inverse[4];

	lrg_dyn_quat_mul (orientation, part->rest, wb);
	lrg_dyn_quat_mul (wb, part->frame_b, wb);
	_living_quat_conj (part->wa, inverse);
	lrg_dyn_quat_mul (inverse, wb, part->aim);
	lrg_dyn_quat_normalize (part->aim);
}

void
_living_hold (LrgLivingBody *self,
              guint          index,
              gfloat         stiff,
              gfloat         damp)
{
	self->parts[index].stiff = stiff;
	self->parts[index].damp = damp;
}

void
_living_carry (LrgLivingBody *self,
               guint          index,
               const gfloat  *force,
               const gfloat  *at,
               gfloat         twist,
               gfloat        *torque)
{
	const LivingPart *part = &self->parts[index];
	gfloat            sum[3] = { 0.0f, 0.0f, 0.0f };
	gfloat            arm[3];
	gfloat            one[3];
	guint             i;

	for (i = 0; i < self->n; i++)
	{
		gfloat weight[3];

		if ((part->below & (1u << i)) == 0)
			continue;
		v3_sub (self->parts[i].at, part->pivot, arm);
		v3_add (sum, sum, 0.0f, sum);
		weight[0] = -self->up[0] * self->parts[i].mass * self->gravity;
		weight[1] = -self->up[1] * self->parts[i].mass * self->gravity;
		weight[2] = -self->up[2] * self->parts[i].mass * self->gravity;
		v3_cross (arm, weight, one);
		v3_add (sum, one, 1.0f, sum);
	}
	if (force != NULL)
	{
		v3_sub (at, part->pivot, arm);
		v3_cross (arm, force, one);
		v3_add (sum, one, 1.0f, sum);
		v3_add (sum, self->up, twist, sum);
	}
	sum[0] = -sum[0];
	sum[1] = -sum[1];
	sum[2] = -sum[2];
	lrg_dyn_quat_inv_rotate (part->wa, sum, torque);
}

/* which muscles pull an axis of a joint the one way and the other; how flexion counts */
static void
kinds_of (LivingRole     role,
          guint          axis,
          LrgMuscleKind *minus,
          LrgMuscleKind *plus,
          gfloat        *flexion)
{
	*flexion = 1.0f;
	*minus = *plus = LRG_N_MUSCLES;
	switch (role)
	{
	case ROLE_THIGH:
	case ROLE_THIGH_R:
		*plus = axis == 0 ? LRG_MUSCLE_HIP_FLEXION : axis == 1 ? LRG_MUSCLE_HIP_TURN : LRG_MUSCLE_HIP_SIDE;
		*minus = axis == 0 ? LRG_MUSCLE_HIP_EXTENSION : *plus;
		break;
	case ROLE_SHANK:
	case ROLE_SHANK_R:
		*plus = axis == 0 ? LRG_MUSCLE_KNEE_EXTENSION : LRG_N_MUSCLES;
		*minus = axis == 0 ? LRG_MUSCLE_KNEE_FLEXION : LRG_N_MUSCLES;
		*flexion = -1.0f;
		break;
	case ROLE_FOOT:
	case ROLE_FOOT_R:
		*plus = axis == 0 ? LRG_MUSCLE_ANKLE_UP : axis == 1 ? LRG_MUSCLE_ANKLE_TURN : LRG_MUSCLE_ANKLE_SIDE;
		*minus = axis == 0 ? LRG_MUSCLE_ANKLE_DOWN : *plus;
		break;
	case ROLE_HIPS:
	case ROLE_TRUNK:
		*plus = axis == 0 ? LRG_MUSCLE_TRUNK_TURN : axis == 1 ? LRG_MUSCLE_TRUNK_SIDE : LRG_MUSCLE_TRUNK_EXTENSION;
		*minus = axis == 2 ? LRG_MUSCLE_TRUNK_FLEXION : *plus;
		break;
	case ROLE_UPPER_ARM:
	case ROLE_UPPER_ARM_R:
		*plus = *minus = axis == 0 ? LRG_MUSCLE_SHOULDER_TURN : LRG_MUSCLE_SHOULDER;
		break;
	case ROLE_FOREARM:
	case ROLE_FOREARM_R:
		*plus = axis == 0 ? LRG_MUSCLE_ELBOW_FLEXION : LRG_N_MUSCLES;
		*minus = axis == 0 ? LRG_MUSCLE_ELBOW_EXTENSION : LRG_N_MUSCLES;
		break;
	case ROLE_HAND:
	case ROLE_HAND_R:
		*plus = *minus = LRG_MUSCLE_WRIST;
		break;
	case ROLE_NECK:
	case ROLE_HEAD:
	case N_ROLES:
	default:
		*plus = *minus = LRG_MUSCLE_NECK;
		break;
	}
}

static void
tell (LrgLivingBody *self,
      gfloat         dt)
{
	const gboolean limp = !self->awake;
	/* nothing steers them from now on, but what they were at runs out by and by */
	const gfloat   left = !limp ? 1.0f : self->tone_time > 0.0f && self->since < 7.0f * self->tone_time ? (gfloat) lrg_det_exp (-self->since / self->tone_time) : 0.0f;
	guint          i;
	guint          a;

	_living_slacken (self);
	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];
		LrgMuscle  *muscle = part->muscle;
		const gfloat has = left * self->strength * self->region[part->region];

		if (muscle == NULL)
			continue;
		memcpy (muscle->target, part->aim, sizeof muscle->target);
		for (a = 0; a < 3; a++)
		{
			LrgMuscleKind kind[2];
			gfloat        flexion;
			gfloat        want = part->torque[a];
			gfloat        step;
			gfloat        used;
			guint         s;

			kinds_of (part->role, a, &kind[0], &kind[1], &flexion);
			for (s = 0; s < 2; s++)
			{
				const gfloat sign = s == 0 ? -1.0f : 1.0f;
				gfloat       most = 0.0f;

				if (kind[s] != LRG_N_MUSCLES && has > 0.0f)
					most = has * (1.0f - part->rests[a].tired)
					       * (gfloat) _lrg_muscle_get_strength (kind[s], self->body_mass, self->height, self->female, flexion * part->angle[a],
					                                            sign * part->speed[a]);
				muscle->most[a][s] = sign * most;
			}
			used = muscle->gave[a] / MAX (muscle->gave[a] < 0.0f ? -muscle->most[a][0] : muscle->most[a][1], 1.0f);
			if (self->tires && kind[1] != LRG_N_MUSCLES)
			{
				gdouble tires;
				gdouble rests;

				_lrg_muscle_get_fatigue (kind[used < 0.0f ? 0 : 1], &tires, &rests);
				_lrg_muscle_rest_advance (&part->rests[a], fabsf (used) * (1.0f - part->rests[a].tired), tires, rests, dt);
			}
			if (!isfinite (want))
				want = 0.0f;
			want = CLAMP (want, muscle->most[a][0], muscle->most[a][1]);
			step = dt / (dt + (fabsf (want) > fabsf (part->act[a]) ? (self->crouch > 0.5f ? TENSE_TIME : RISE_TIME) : LET_GO_TIME));
			/* who has been standing already bears already */
			if (self->surprises == 1 && !limp)
				step = 1.0f;
			if (limp && left > 0.0f)
				part->act[a] = CLAMP (part->act[a] * (gfloat) lrg_det_exp (-dt / self->tone_time), muscle->most[a][0], muscle->most[a][1]);
			else
				part->act[a] += (want - part->act[a]) * step;
			muscle->torque[a] = part->act[a];
			muscle->stiffness[a] = left * part->stiff;
			muscle->damping[a] = left * part->damp;
		}
	}
}

/* ==========================================================================
 * A step
 * ========================================================================== */

void
_living_set_state (LrgLivingBody *self,
                   LrgLivingState state)
{
	if (self->state == state)
		return;
	self->state = state;
	self->since = 0.0f;
	/* within a step it is told at the end of that: whoever hears of it may let go of all this */
	if (self->stepping)
		return;
	self->told = state;
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0, state);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_STATE]);
}

static void
before_substep (LrgDynamicsWorld *world,
                gfloat            dt,
                gpointer          data)
{
	LrgLivingBody           *self = data;
	g_autoptr(LrgLivingBody) held = g_object_ref (self);
	LrgPhysicsSettings       settings;
	gboolean                 sleeping = FALSE;
	gfloat                   g;

	if (lrg_ragdoll_get_world (self->ragdoll) != world)
		return;
	if (lrg_dynamics_world_get_sleeping (world, self->parts[self->role[ROLE_HIPS]].body, &sleeping, NULL) && sleeping)
	{
		/* somebody who will get up does not sleep before, and who sways does not at all */
		if (self->awake && self->sway > 0.0f && self->state == LRG_LIVING_STANDS)
			;
		else if (!self->awake || !self->rises || self->tries >= MOST_TRIES || (self->state != LRG_LIVING_LIES && self->state != LRG_LIVING_FALLS && self->state != LRG_LIVING_RISES))
			return;
		lrg_dynamics_world_wake_body (world, self->parts[self->role[ROLE_HIPS]].body, NULL);
	}
	memset (&settings, 0, sizeof settings);
	lrg_dynamics_world_get_settings (world, &settings);
	g = v3_length (settings.gravity);
	self->gravity = g;
	if (g > 1e-3f)
	{
		self->up[0] = -settings.gravity[0] / g;
		self->up[1] = -settings.gravity[1] / g;
		self->up[2] = -settings.gravity[2] / g;
	}
	feel (self, dt);
	_living_feel_feet (self, dt);
	self->since += dt;
	self->told = self->state;
	self->stepping = TRUE;
	if (!self->awake)
		_living_set_state (self, LRG_LIVING_LIMP);
	else
		_living_decide (self, dt);
	tell (self, dt);
	self->stepping = FALSE;
	if (self->state != self->told)
	{
		self->told = self->state;
		g_signal_emit (self, signals[SIGNAL_CHANGED], 0, self->state);
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_STATE]);
	}
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static LivingRole
role_of (const gchar *bone,
         gboolean     root)
{
	const guint    side = g_str_has_suffix (bone, ".R") || g_str_has_suffix (bone, "_r") || g_str_has_suffix (bone, "_R") || strstr (bone, "ight") == bone + 1;
	LrgBodySegment segment;

	if (root)
		return ROLE_HIPS;
	if (!lrg_body_segment_from_bone (bone, &segment))
		return N_ROLES;
	switch (segment)
	{
	case LRG_BODY_SEGMENT_HEAD:
		return strstr (bone, "eck") != NULL ? ROLE_NECK : ROLE_HEAD;
	case LRG_BODY_SEGMENT_UPPER_ARM:
		return (LivingRole) (ROLE_UPPER_ARM + side);
	case LRG_BODY_SEGMENT_FOREARM:
		return (LivingRole) (ROLE_FOREARM + side);
	case LRG_BODY_SEGMENT_HAND:
		return (LivingRole) (ROLE_HAND + side);
	case LRG_BODY_SEGMENT_THIGH:
		return (LivingRole) (ROLE_THIGH + side);
	case LRG_BODY_SEGMENT_SHANK:
		return (LivingRole) (ROLE_SHANK + side);
	case LRG_BODY_SEGMENT_FOOT:
		return (LivingRole) (ROLE_FOOT + side);
	case LRG_BODY_SEGMENT_TRUNK:
	default:
		return ROLE_TRUNK;
	}
}

static gint
region_of (LivingRole role)
{
	switch (role)
	{
	case ROLE_NECK:
	case ROLE_HEAD:
		return LRG_LIVING_REGION_NECK;
	case ROLE_UPPER_ARM:
	case ROLE_FOREARM:
	case ROLE_HAND:
		return LRG_LIVING_REGION_ARM_L;
	case ROLE_UPPER_ARM_R:
	case ROLE_FOREARM_R:
	case ROLE_HAND_R:
		return LRG_LIVING_REGION_ARM_R;
	case ROLE_THIGH:
	case ROLE_SHANK:
	case ROLE_FOOT:
		return LRG_LIVING_REGION_LEG_L;
	case ROLE_THIGH_R:
	case ROLE_SHANK_R:
	case ROLE_FOOT_R:
		return LRG_LIVING_REGION_LEG_R;
	case ROLE_HIPS:
	case ROLE_TRUNK:
	case N_ROLES:
	default:
		return LRG_LIVING_REGION_TRUNK;
	}
}

/* where a joint is in the bind pose: the part's own anchor there */
static void
bind_pivot (const LrgBonePose *bind,
            const gfloat      *at,
            gfloat            *out)
{
	lrg_dyn_quat_rotate (&bind->rotation_x, at, out);
	v3_add (out, &bind->position_x, 1.0f, out);
}

LrgLivingBody *
lrg_living_body_new (LrgRagdoll  *ragdoll,
                     GError     **error)
{
	g_autoptr(LrgLivingBody) self = NULL;
	g_autofree LrgBonePose  *bind = NULL;
	LrgPhysicsAsset         *asset;
	LrgSkeleton             *skeleton;
	LrgBonePose              root;
	guint                    n_bones;
	guint                    i;
	guint                    k;

	g_return_val_if_fail (LRG_IS_RAGDOLL (ragdoll), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (lrg_ragdoll_get_world (ragdoll) == NULL)
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_STATE, "a ragdoll that lives has to be in a world");
		return NULL;
	}
	if (lrg_ragdoll_get_part_count (ragdoll) > LIVING_MAX_PARTS)
	{
		g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_SKELETON, "more than %d parts are none of a person's", LIVING_MAX_PARTS);
		return NULL;
	}
	self = g_object_new (LRG_TYPE_LIVING_BODY, NULL);
	self->ragdoll = g_object_ref (ragdoll);
	self->world = g_object_ref (lrg_ragdoll_get_world (ragdoll));
	self->n = lrg_ragdoll_get_part_count (ragdoll);
	asset = lrg_ragdoll_get_asset (ragdoll);
	skeleton = lrg_ragdoll_get_skeleton (ragdoll);
	n_bones = lrg_skeleton_get_bone_count (skeleton);
	bind = g_new0 (LrgBonePose, n_bones);
	lrg_skeleton_compute_bind_world_poses (skeleton, bind, n_bones);
	for (i = 0; i < N_ROLES; i++)
		self->role[i] = -1;
	for (i = 0; i < self->n; i++)
	{
		const LrgPhysicsAssetPart *desc = lrg_physics_asset_get_part (asset, i);
		LivingPart                *part = &self->parts[i];
		const LrgBonePose         *bone = &bind[lrg_ragdoll_get_part_bone (ragdoll, i)];

		part->body = lrg_ragdoll_get_body (ragdoll, i);
		part->parent = lrg_ragdoll_get_part_parent (ragdoll, i);
		part->role = role_of (desc->bone, part->parent < 0);
		part->region = region_of (part->role);
		part->mass = desc->mass;
		self->body_mass += desc->mass;
		part->joint = lrg_ragdoll_get_joint (ragdoll, i);
		lrg_dyn_quat_mul (&bone->rotation_x, desc->rotation, part->rest);
		bind_pivot (bone, desc->offset, part->bind);
		part->aim[3] = part->wanted[3] = part->wa[3] = 1.0f;
		if (part->role != N_ROLES && (self->role[part->role] < 0 || part->role == ROLE_HEAD))
			self->role[part->role] = (gint) i;
		if (part->joint != NULL)
		{
			lrg_joint_get_frame_a (part->joint, NULL, part->frame_a);
			lrg_joint_get_frame_b (part->joint, part->anchor, part->frame_b);
			part->muscle = _lrg_muscle_new (part->joint);
			if (!lrg_dynamics_world_add_constraint (self->world, LRG_PHYSICS_CONSTRAINT (part->muscle), NULL, error))
				return NULL;
		}
	}
	for (i = 0; i < self->n; i++)
	{
		gint up = (gint) i;

		for (k = 0; up >= 0 && k < LIVING_MAX_PARTS; k++)
		{
			self->parts[up].below |= 1u << i;
			up = self->parts[up].parent;
		}
	}
	for (i = 0; i < 2; i++)
	{
		LivingLeg                 *leg = &self->legs[i];
		const LrgPhysicsAssetPart *foot;
		gfloat                     joint[3][3];

		leg->thigh = self->role[ROLE_THIGH + i];
		leg->shank = self->role[ROLE_SHANK + i];
		leg->foot = self->role[ROLE_FOOT + i];
		if (self->role[ROLE_HIPS] < 0 || leg->thigh < 0 || leg->shank < 0 || leg->foot < 0)
		{
			g_set_error (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_SKELETON, "hips and two legs with thigh, shank and foot are needed");
			return NULL;
		}
		bind_pivot (&bind[lrg_ragdoll_get_part_bone (ragdoll, (guint) leg->thigh)], lrg_physics_asset_get_part (asset, (guint) leg->thigh)->joint_position, joint[0]);
		bind_pivot (&bind[lrg_ragdoll_get_part_bone (ragdoll, (guint) leg->shank)], lrg_physics_asset_get_part (asset, (guint) leg->shank)->joint_position, joint[1]);
		foot = lrg_physics_asset_get_part (asset, (guint) leg->foot);
		bind_pivot (&bind[lrg_ragdoll_get_part_bone (ragdoll, (guint) leg->foot)], foot->joint_position, joint[2]);
		v3_sub (joint[1], joint[0], leg->thigh_way);
		v3_sub (joint[2], joint[1], leg->shank_way);
		leg->upper = v3_length (leg->thigh_way);
		leg->lower = v3_length (leg->shank_way);
		v3_unit (leg->thigh_way);
		v3_unit (leg->shank_way);
		leg->reach = leg->upper + leg->lower;
		memcpy (leg->ankle, self->parts[leg->foot].anchor, sizeof leg->ankle);
		if (foot->shape == LRG_PHYSICS_ASSET_SHAPE_BOX)
			memcpy (leg->half, foot->half_extents, sizeof leg->half);
		else
		{
			leg->half[0] = foot->radius + (foot->shape == LRG_PHYSICS_ASSET_SHAPE_CAPSULE ? foot->half_height : 0.0f);
			leg->half[1] = leg->half[2] = foot->radius;
		}
	}
	self->height = 1.76f * self->legs[0].reach / 0.831f;
	self->top = self->role[ROLE_UPPER_ARM] >= 0 ? self->parts[self->role[ROLE_UPPER_ARM]].parent : self->role[ROLE_HIPS];
	if (!_living_touch_begin (self, error))
		return NULL;
	lrg_ragdoll_get_root_transform (ragdoll, &root);
	self->ahead[0] = 1.0f;
	lrg_dyn_quat_rotate (&root.rotation_x, self->ahead, self->ahead);
	lrg_living_body_set_pose (self, NULL);
	for (i = 0; i < self->n; i++)
		lrg_dyn_set_careful (self->world, self->parts[i].body, ROUNDS);
	measure (self);
	self->since = -1.0f;
	self->before = g_signal_connect (self->world, "pre-substep", G_CALLBACK (before_substep), self);
	return g_steal_pointer (&self);
}

static void
lrg_living_body_dispose (GObject *object)
{
	LrgLivingBody *self = LRG_LIVING_BODY (object);
	guint          i;

	if (self->before != 0)
		g_signal_handler_disconnect (self->world, self->before);
	self->before = 0;
	for (i = 0; i < 2; i++)
		if (self->world != NULL)
			_living_let_go (self, i);
	/* whoever keeps the ragdoll has it as it was */
	if (self->world != NULL && self->leg_touch[0] != NULL)
		_living_let_legs_pass (self, 0);
	_living_touch_end (self);
	for (i = 0; i < self->n; i++)
	{
		if (self->world != NULL)
			lrg_dyn_set_careful (self->world, self->parts[i].body, 0);
		if (self->parts[i].muscle != NULL && self->world != NULL
		    && lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (self->parts[i].muscle)))
			lrg_dynamics_world_remove_constraint (self->world, LRG_PHYSICS_CONSTRAINT (self->parts[i].muscle));
		g_clear_object (&self->parts[i].muscle);
	}
	g_clear_object (&self->ragdoll);
	g_clear_object (&self->world);
	G_OBJECT_CLASS (lrg_living_body_parent_class)->dispose (object);
}

static void
lrg_living_body_get_property (GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	LrgLivingBody *self = LRG_LIVING_BODY (object);

	switch (prop_id)
	{
	case PROP_STRENGTH:      g_value_set_float (value, self->strength); break;
	case PROP_FEMALE:        g_value_set_float (value, self->female); break;
	case PROP_BODY_MASS:     g_value_set_float (value, self->body_mass); break;
	case PROP_REACTION_TIME: g_value_set_float (value, self->reaction); break;
	case PROP_HELP:          g_value_set_float (value, self->help); break;
	case PROP_RISE_HELP:     g_value_set_float (value, self->rise_help); break;
	case PROP_GRIP:          g_value_set_float (value, self->grip); break;
	case PROP_TONE_TIME:     g_value_set_float (value, self->tone_time); break;
	case PROP_TISSUE:        g_value_set_float (value, self->tissue); break;
	case PROP_SWAY:          g_value_set_float (value, self->sway); break;
	case PROP_AWAKE:         g_value_set_boolean (value, self->awake); break;
	case PROP_TIRES:         g_value_set_boolean (value, self->tires); break;
	case PROP_RISES:         g_value_set_boolean (value, self->rises); break;
	case PROP_STATE:         g_value_set_enum (value, self->state); break;
	default:                 G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_living_body_set_property (GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	LrgLivingBody *self = LRG_LIVING_BODY (object);

	switch (prop_id)
	{
	case PROP_STRENGTH:      self->strength = g_value_get_float (value); break;
	case PROP_FEMALE:
		self->female = g_value_get_float (value);
		self->weighed = 0.0f;
		break;
	case PROP_BODY_MASS:     self->body_mass = g_value_get_float (value); break;
	case PROP_REACTION_TIME: self->reaction = g_value_get_float (value); break;
	case PROP_HELP:          self->help = g_value_get_float (value); break;
	case PROP_RISE_HELP:     self->rise_help = g_value_get_float (value); break;
	case PROP_GRIP:          self->grip = g_value_get_float (value); break;
	case PROP_TONE_TIME:     self->tone_time = g_value_get_float (value); break;
	case PROP_TISSUE:        self->tissue = g_value_get_float (value); break;
	case PROP_SWAY:          self->sway = g_value_get_float (value); break;
	case PROP_AWAKE:
		if (self->awake != g_value_get_boolean (value))
		{
			self->awake = g_value_get_boolean (value);
			if (self->awake)
			{
				self->tries = 0;
				self->steady = 0.0f;
				_living_set_state (self, LRG_LIVING_FALLS);
			}
			lrg_dynamics_world_wake_body (self->world, self->parts[self->role[ROLE_HIPS]].body, NULL);
		}
		break;
	case PROP_TIRES:         self->tires = g_value_get_boolean (value); break;
	case PROP_RISES:
		self->rises = g_value_get_boolean (value);
		self->tries = 0;
		break;
	default:                 G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_living_body_class_init (LrgLivingBodyClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_living_body_dispose;
	object_class->get_property = lrg_living_body_get_property;
	object_class->set_property = lrg_living_body_set_property;

	/**
	 * LrgLivingBody:strength:
	 *
	 * Of all muscles, of what a healthy grown up of that weight and height has.
	 *
	 * Since: 0.45
	 */
	properties[PROP_STRENGTH] = g_param_spec_float ("strength", NULL, "Share of a healthy person's strength", 0.0f, 100.0f, 1.0f, rw);
	/**
	 * LrgLivingBody:female:
	 *
	 * 0 for a man's strength, 1 for a woman's.
	 *
	 * Since: 0.45
	 */
	properties[PROP_FEMALE] = g_param_spec_float ("female", NULL, "0: a man's strength, 1: a woman's", 0.0f, 1.0f, 0.5f, rw);
	/**
	 * LrgLivingBody:body-mass:
	 *
	 * Kilograms the muscles are made for: those of the ragdoll as it was made.  What
	 * somebody carries weighs on them and does not make them stronger.
	 *
	 * Since: 0.45
	 */
	properties[PROP_BODY_MASS] = g_param_spec_float ("body-mass", NULL, "kg the muscles are made for", 0.0f, 1e4f, 75.0f, rw);
	/**
	 * LrgLivingBody:reaction-time:
	 *
	 * Seconds until something unexpected is felt.  Muscles begin 0.073 to 0.110 s after
	 * the ground was moved (Horak and Nashner 1986).
	 *
	 * Since: 0.45
	 */
	properties[PROP_REACTION_TIME] = g_param_spec_float ("reaction-time", NULL, "s until something is felt", 0.0f, 0.5f, 0.09f, rw);
	/**
	 * LrgLivingBody:help:
	 *
	 * N m that may hold the hips upright out of nowhere, for a game that wants it easier.
	 * 0, as it is: feet and contacts do all of it.
	 *
	 * Since: 0.45
	 */
	properties[PROP_HELP] = g_param_spec_float ("help", NULL, "N m from nowhere at the hips", 0.0f, 1e4f, 0.0f, rw);
	/**
	 * LrgLivingBody:rise-help:
	 *
	 * What comes from nowhere while somebody pushes up from the floor: a force of at most
	 * this share of their weight, and a torque of at most this share of 160 N m for 75 kg.
	 * It is no physics; lrg_living_body_get_rise_help_used() has how much it was.  With 0
	 * all of it goes through hands, knees and feet.
	 *
	 * Since: 0.45
	 */
	properties[PROP_RISE_HELP] = g_param_spec_float ("rise-help", NULL, "Share of the weight that comes from nowhere while getting up", 0.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgLivingBody:grip:
	 *
	 * Whether hands hold on to a rail, the edge of a table or the frame of a bed when somebody
	 * stumbles or gets up, and how hard: 1 as a healthy grown up's (487 N for a man of 75 kg, 291 N for
	 * a woman, and 1.26 times as much on a round bar).  More pulls them off.  0: they hold nothing.
	 *
	 * Since: 0.45
	 */
	properties[PROP_GRIP] = g_param_spec_float ("grip", NULL, "Times a person's grip that hands hold on with", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLivingBody:tone-time:
	 *
	 * Seconds in which the muscles of somebody who is no longer awake let go, to 1/e of what they
	 * gave; 0 for at once.  Nothing is aimed at from the first moment on.  How long it takes is not
	 * known: 0.2 is a guess that fits how long falls last, and a thigh whose nerves fall silent
	 * needs 0.087 at least.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TONE_TIME] = g_param_spec_float ("tone-time", NULL, "Seconds in which muscles let go of who is limp", 0.0f, 10.0f, 0.0f, rw);

	/**
	 * LrgLivingBody:tissue:
	 *
	 * Times what tendons, ligaments, skin and slack muscles about the joints of a person pull back
	 * with, more towards the ends of a joint.  Only of somebody who is not awake; 0 for none.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TISSUE] = g_param_spec_float ("tissue", NULL, "Times what the tissue about the joints of who is limp pulls with", 0.0f, 100.0f, 0.0f, rw);

	/**
	 * LrgLivingBody:sway:
	 *
	 * Somebody who stands is never quite still, for nobody feels exactly where they are: times
	 * what makes them sway as people do (fitted to force plates, see the page of living bodies).
	 * The same body sways the same way each time.  While it is above 0 somebody who stands does
	 * not sleep, which costs a step; at 0 they stand like a statue.
	 *
	 * Since: 0.45
	 */
	properties[PROP_SWAY] = g_param_spec_float ("sway", NULL, "Times how much somebody who stands sways", 0.0f, 10.0f, 0.0f, rw);
	/**
	 * LrgLivingBody:awake:
	 *
	 * Without it no muscle does anything.
	 *
	 * Since: 0.45
	 */
	properties[PROP_AWAKE] = g_param_spec_boolean ("awake", NULL, "Muscles do something", TRUE, rw);
	/**
	 * LrgLivingBody:tires:
	 *
	 * Whether muscles that work get tired, and rest.
	 *
	 * Since: 0.45
	 */
	properties[PROP_TIRES] = g_param_spec_boolean ("tires", NULL, "Muscles get tired", TRUE, rw);
	/**
	 * LrgLivingBody:rises:
	 *
	 * Whether somebody who lies gets up again: over onto the belly, onto hands and knees, the
	 * feet under the body, and up (#LrgLivingBody:rise-help).
	 *
	 * Since: 0.45
	 */
	properties[PROP_RISES] = g_param_spec_boolean ("rises", NULL, "Gets up again", TRUE, rw);
	/**
	 * LrgLivingBody:state:
	 *
	 * What it is doing.
	 *
	 * Since: 0.45
	 */
	properties[PROP_STATE] = g_param_spec_enum ("state", NULL, "What it is doing", LRG_TYPE_LIVING_STATE, LRG_LIVING_STANDS, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgLivingBody::changed:
	 * @self: a #LrgLivingBody
	 * @state: what it does now
	 *
	 * It begins to step, to fall, lies, gets up, stands.  Comes from within a step of the
	 * world: do not add or remove bodies there.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_CHANGED] = g_signal_new ("changed", LRG_TYPE_LIVING_BODY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, LRG_TYPE_LIVING_STATE);
	/**
	 * LrgLivingBody::stepped:
	 * @self: a #LrgLivingBody
	 * @foot: 0 for the left one, 1 for the right one
	 * @force: N it came down with
	 *
	 * A foot came down.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_STEPPED] = g_signal_new ("stepped", LRG_TYPE_LIVING_BODY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_FLOAT);
	/**
	 * LrgLivingBody::landed:
	 * @self: a #LrgLivingBody
	 * @speed: m/s upwards, so less than 0: how fast it came down
	 *
	 * The feet met the ground after a jump or a drop.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_LANDED] = g_signal_new ("landed", LRG_TYPE_LIVING_BODY, G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_FLOAT);
}

static void
lrg_living_body_init (LrgLivingBody *self)
{
	guint i;


	self->strength = 1.0f;
	self->female = 0.5f;
	self->reaction = 0.09f;
	self->awake = self->tires = self->rises = TRUE;
	self->swing = self->shift = self->follow = -1;
	self->up[1] = 1.0f;
	self->gravity = 9.81f;
	for (i = 0; i < LRG_LIVING_N_REGIONS; i++)
		self->region[i] = 1.0f;
}

/* ==========================================================================
 * For others
 * ========================================================================== */

LrgRagdoll *
lrg_living_body_get_ragdoll (LrgLivingBody *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), NULL);
	return self->ragdoll;
}

LrgLivingState
lrg_living_body_get_state (LrgLivingBody *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), LRG_LIVING_LIMP);
	return self->state;
}

void
lrg_living_body_set_pose (LrgLivingBody *self,
                          LrgSkeleton   *pose)
{
	guint i;

	g_return_if_fail (LRG_IS_LIVING_BODY (self));
	g_return_if_fail (pose == NULL || LRG_IS_SKELETON (pose));

	if (pose != NULL)
	{
		/* the targets are those a powered ragdoll has; its motors are off */
		lrg_ragdoll_drive_to_pose (self->ragdoll, pose);
		for (i = 0; i < self->n; i++)
			if (self->parts[i].joint != NULL)
				lrg_joint_get_target_orientation (self->parts[i].joint, self->parts[i].wanted);
		return;
	}
	for (i = 0; i < self->n; i++)
	{
		LivingPart *part = &self->parts[i];
		gfloat      down[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

		if (part->joint == NULL)
			continue;
		if (part->role == ROLE_UPPER_ARM || part->role == ROLE_UPPER_ARM_R)
		{
			/* from where they are in the bind pose to nearly straight down */
			const gfloat out = part->role == ROLE_UPPER_ARM ? -1.0f : 1.0f;
			const gfloat hang[3] = { 0.0f, -1.0f, 0.18f * out };
			gfloat       x[3] = { 1.0f, 0.0f, 0.0f };
			gfloat       way[3];
			gfloat       across[3];
			gfloat       a[4];
			gfloat       turn[4];
			gfloat       inverse[4];

			lrg_dyn_quat_mul (self->parts[part->parent].rest, part->frame_a, a);
			lrg_dyn_quat_rotate (a, x, way);
			v3_cross (way, hang, across);
			_living_quat_between (way, across, hang, across, turn);
			_living_quat_conj (a, inverse);
			lrg_dyn_quat_mul (inverse, turn, down);
			lrg_dyn_quat_mul (down, a, down);
		}
		else if (part->role == ROLE_FOREARM || part->role == ROLE_FOREARM_R)
		{
			const gfloat bend[3] = { 0.30f, 0.0f, 0.0f };

			_living_quat_from (bend, down);
		}
		memcpy (part->wanted, down, sizeof part->wanted);
	}
}

static gint
part_of (LrgLivingBody *self,
         const gchar   *bone)
{
	return bone != NULL ? lrg_physics_asset_find_part (lrg_ragdoll_get_asset (self->ragdoll), bone) : -1;
}

gboolean
lrg_living_body_push (LrgLivingBody *self,
                      const gchar   *bone,
                      const gfloat  *impulse,
                      const gfloat  *at)
{
	gint part;

	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), FALSE);
	g_return_val_if_fail (impulse != NULL, FALSE);
	part = part_of (self, bone);
	return part >= 0 && lrg_dynamics_world_apply_impulse (self->world, self->parts[part].body, impulse, at, NULL);
}

void
lrg_living_body_set_region_strength (LrgLivingBody   *self,
                                     LrgLivingRegion  region,
                                     gfloat           share)
{
	g_return_if_fail (LRG_IS_LIVING_BODY (self));
	g_return_if_fail ((guint) region < LRG_LIVING_N_REGIONS);
	self->region[region] = isfinite (share) ? MAX (share, 0.0f) : 0.0f;
}

gfloat
lrg_living_body_get_region_strength (LrgLivingBody   *self,
                                     LrgLivingRegion  region)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), 0.0f);
	g_return_val_if_fail ((guint) region < LRG_LIVING_N_REGIONS, 0.0f);
	return self->region[region];
}

gfloat
lrg_living_body_get_balance (LrgLivingBody *self,
                             gfloat        *center,
                             gfloat        *velocity,
                             gfloat        *capture)
{
	gfloat com[3] = { 0.0f, 0.0f, 0.0f };
	gfloat vel[3] = { 0.0f, 0.0f, 0.0f };
	gfloat mass = 0.0f;
	guint  i;
	guint  k;

	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), 0.0f);
	/* as it is now, not as it was felt before the last step */
	for (i = 0; i < self->n; i++)
	{
		LrgSolverBody body;

		if (!lrg_dynamics_world_get_solver_body (self->world, self->parts[i].body, &body, NULL) || !(body.inv_mass > 0.0f))
			continue;
		mass += 1.0f / body.inv_mass;
		v3_add (com, body.position, 1.0f / body.inv_mass, com);
		v3_add (vel, body.linear_velocity, 1.0f / body.inv_mass, vel);
	}
	for (k = 0; k < 3; k++)
	{
		com[k] /= MAX (mass, 1e-6f);
		vel[k] /= MAX (mass, 1e-6f);
	}
	if (center != NULL)
		memcpy (center, com, sizeof com);
	if (velocity != NULL)
		memcpy (velocity, vel, sizeof vel);
	if (capture != NULL)
	{
		gfloat way[3];
		gfloat high = 0.0f;

		for (i = 0; i < 2; i++)
		{
			v3_sub (com, self->legs[i].sole, way);
			high = MAX (high, v3_dot (way, self->up));
		}
		v3_sub (vel, self->ground, way);
		v3_level (way, self->up);
		v3_add (com, way, sqrtf (MAX (high, 0.05f) / MAX (self->gravity, 0.1f)), capture);
		v3_add (capture, self->up, -high, capture);
	}
	return v3_length (self->need);
}

gfloat
lrg_living_body_get_foot_force (LrgLivingBody *self,
                                guint          foot)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), 0.0f);
	g_return_val_if_fail (foot < 2, 0.0f);
	return self->legs[foot].force;
}

gboolean
lrg_living_body_get_joint_torque (LrgLivingBody *self,
                                  const gchar   *bone,
                                  gfloat        *torque)
{
	gint part;

	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), FALSE);
	g_return_val_if_fail (torque != NULL, FALSE);
	part = part_of (self, bone);
	if (part < 0 || self->parts[part].muscle == NULL)
		return FALSE;
	memcpy (torque, self->parts[part].muscle->gave, 3 * sizeof *torque);
	return TRUE;
}

gboolean
lrg_living_body_is_busy (LrgLivingBody *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), FALSE);
	return self->flinch.wait > 0.0f || self->flinch.hold > 0.0f || self->turn_wish != 0.0f || self->swing >= 0 || self->low > 0.0f
	       || self->state != LRG_LIVING_STANDS;
}

gfloat
lrg_living_body_get_tiredness (LrgLivingBody   *self,
                               LrgLivingRegion  region)
{
	gfloat most = 0.0f;
	guint  i;
	guint  a;

	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), 0.0f);
	g_return_val_if_fail ((guint) region < LRG_LIVING_N_REGIONS, 0.0f);
	for (i = 0; i < self->n; i++)
		for (a = 0; a < 3 && self->parts[i].region == (gint) region; a++)
			most = MAX (most, self->parts[i].rests[a].tired);
	return most;
}

void
lrg_living_body_set_tiredness (LrgLivingBody   *self,
                               LrgLivingRegion  region,
                               gfloat           share)
{
	guint i;
	guint a;

	g_return_if_fail (LRG_IS_LIVING_BODY (self));
	g_return_if_fail ((guint) region < LRG_LIVING_N_REGIONS);
	share = isfinite (share) ? CLAMP (share, 0.0f, 1.0f) : 0.0f;
	for (i = 0; i < self->n; i++)
		for (a = 0; a < 3 && self->parts[i].region == (gint) region; a++)
		{
			self->parts[i].rests[a].tired = share;
			self->parts[i].rests[a].active = MIN (self->parts[i].rests[a].active, 1.0f - share);
		}
}

gfloat
lrg_living_body_get_help_used (LrgLivingBody *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), 0.0f);
	return self->help_used > 0.0f ? self->help_used / (self->help_used + self->muscles_used) : 0.0f;
}

gfloat
lrg_living_body_get_rise_help_used (LrgLivingBody *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), 0.0f);
	return self->rise_lifted;
}

guint
lrg_living_body_get_n_steps (LrgLivingBody *self)
{
	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), 0);
	return self->steps;
}

gboolean
lrg_living_body_get_hold (LrgLivingBody *self,
                          guint          hand,
                          guint         *out_body,
                          gfloat        *out_position,
                          gfloat        *out_force)
{
	gfloat at[3];
	gfloat most;

	g_return_val_if_fail (LRG_IS_LIVING_BODY (self), FALSE);
	g_return_val_if_fail (hand < 2, FALSE);
	if (!_living_holds (self, hand, at, &most))
		return FALSE;
	if (out_body != NULL)
		*out_body = self->grips[hand].body;
	if (out_position != NULL)
		memcpy (out_position, at, sizeof at);
	if (out_force != NULL)
		*out_force = v3_length (self->grips[hand].hold->force);
	return TRUE;
}
