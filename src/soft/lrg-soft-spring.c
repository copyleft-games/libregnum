/* lrg-soft-spring.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftSpring.  The laws and where they are from: docs/modules/soft/research.org.
 */

#include "config.h"

#include <gio/gio.h>

#include "../core/lrg-detmath-private.h"
#include "../physics/lrg-contact-solver.h"
#include "lrg-soft-private.h"
#include "lrg-soft-spring.h"

#define STATE_MARK (0x31475053u)      /* "SPG1" */

/* ==== between two bodies ==== */

#define LRG_TYPE_SOFT_SPRING_PUSH (lrg_soft_spring_push_get_type ())
G_DECLARE_FINAL_TYPE (LrgSoftSpringPush, lrg_soft_spring_push, LRG, SOFT_SPRING_PUSH, LrgPhysicsConstraint)

struct _LrgSoftSpringPush
{
	LrgPhysicsConstraint parent_instance;

	LrgSoftSpring *spring;           /* not owned: it owns this */
	gfloat         at[2][3];
	gdouble        rest[4];          /* how b was turned in the space of a */
	gfloat         place[2][3];
	gfloat         way[3];           /* from a to b, or the axis */
	gdouble        push;             /* N s of this step, from where they are now */
	gdouble        gives;            /* N s for each m/s they part with */
	gdouble        inverse;
	gdouble        impulse;
	gdouble        length;
	gdouble        turned;           /* radians at the last look: a spring may go round */
	gboolean       active;
	gdouble  brakes;      /* N s/m */
};

G_DEFINE_FINAL_TYPE (LrgSoftSpringPush, lrg_soft_spring_push, LRG_TYPE_PHYSICS_CONSTRAINT)

struct _LrgSoftSpring
{
	GObject            parent_instance;

	LrgSoftSpringKind  kind;
	LrgStuff          *stuff;
	SoftNumbers        numbers;
	gdouble            wire;         /* or the thickness of a leaf */
	gdouble            width;
	gdouble            turns;
	gdouble            reach;
	guint              leaves;
	gdouble            length;       /* as it was made */

	gdouble            rate;
	gdouble            shortest;
	gdouble            most;         /* N at which all of a section yields */
	gdouble            stress;       /* Pa for each N, that counts for a load that stays */
	gdouble            peak;         /* the same with what its curve adds, for tiredness */
	gdouble            strain;       /* of its outermost fibre for each m of set */
	gdouble            tired_at;     /* Pa that it bears ten million times */
	gdouble            breaks;       /* Pa */
	gdouble            buckles;      /* m */
	gdouble            note;
	gdouble            mass;

	gboolean           guided;
	gdouble            damping, yielding, tiring, sagging;

	gdouble            set;          /* m by which it stays shorter */
	gdouble            tired;
	gdouble            borne;        /* s under load */
	gdouble            turn[2];      /* N: the last two places where its load turned round */
	gdouble            last;
	gboolean           snapped;
	gdouble            lost;         /* J that bending for good, sagging and damping took */
	gdouble            warmed;       /* K, with @warms */
	gdouble            warms;        /* share of that which warms it; 0: none */
	gdouble            was;          /* its length a step ago, between bodies; 0: not known */

	LrgDynamicsWorld  *physics;
	LrgSoftSpringPush *push;
	gulong             handler;
	gboolean           tell;         /* that it snapped */
};

G_DEFINE_FINAL_TYPE (LrgSoftSpring, lrg_soft_spring, G_TYPE_OBJECT)

enum
{
	SIGNAL_SNAPPED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_soft_spring_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_SOFT_SPRING_COIL, "LRG_SOFT_SPRING_COIL", "coil" },
			{ LRG_SOFT_SPRING_LEAF, "LRG_SOFT_SPRING_LEAF", "leaf" },
			{ LRG_SOFT_SPRING_TORSION, "LRG_SOFT_SPRING_TORSION", "torsion" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgSoftSpringKind", values));
	}
	return type;
}

static gdouble
damping_of (const LrgSoftSpring *self,
            gdouble              length,
            gdouble              rate,
            gdouble              inverse)
{
	gdouble loss = self->numbers.damping * self->damping;

	(void) length;
	/* leaves that rub on each other lose a twentieth of their load each way: a guess */
	if (self->kind == LRG_SOFT_SPRING_LEAF && self->leaves > 1u)
		loss += 0.05 * self->damping * MIN (self->leaves - 1u, 6u);
	/* a loss factor n takes n sqrt (k m) N s/m */
	return inverse > 0.0 ? loss * sqrt (MAX (rate, 0.0) / inverse) : 0.0;
}

static gdouble
yields_to (const LrgSolverBody *body,
           const gfloat        *place,
           const gfloat        *way,
           gboolean             turns)
{
	gfloat arm[3], turn[3], spun[3];
	guint  k;

	if (turns)
	{
		lrg_solver_body_mul_inv_inertia (body, way, spun);
		return (gdouble) way[0] * spun[0] + (gdouble) way[1] * spun[1] + (gdouble) way[2] * spun[2];
	}
	for (k = 0; k < 3; k++)
		arm[k] = place[k] - body->position[k];
	turn[0] = arm[1] * way[2] - arm[2] * way[1];
	turn[1] = arm[2] * way[0] - arm[0] * way[2];
	turn[2] = arm[0] * way[1] - arm[1] * way[0];
	lrg_solver_body_mul_inv_inertia (body, turn, spun);
	return (gdouble) body->inv_mass + (gdouble) turn[0] * spun[0] + (gdouble) turn[1] * spun[1] + (gdouble) turn[2] * spun[2];
}

/* how far b is turned against a about the axis, from how it was fitted; it goes on counting
 * past half a turn */
static gdouble
find_angle (LrgSoftSpringPush   *self,
            const LrgSolverBody *a,
            const LrgSolverBody *b)
{
	const gdouble qa[4] = { -a->orientation[0], -a->orientation[1], -a->orientation[2], a->orientation[3] };
	const gdouble qb[4] = { b->orientation[0], b->orientation[1], b->orientation[2], b->orientation[3] };
	const gdouble back[4] = { -self->rest[0], -self->rest[1], -self->rest[2], self->rest[3] };
	gdouble       q[4], angle;

	soft_quat_multiply (qa, qb, q);
	soft_quat_multiply (q, back, q);
	angle = 2.0 * lrg_det_atan2 (q[0] * self->at[0][0] + q[1] * self->at[0][1] + q[2] * self->at[0][2], q[3]);
	return angle + 2.0 * G_PI * floor ((self->turned - angle) / (2.0 * G_PI) + 0.5);
}

static void
lrg_soft_spring_push_setup (LrgPhysicsConstraint *constraint,
                            LrgSolverBody        *a,
                            LrgSolverBody        *b,
                            gfloat                dt)
{
	LrgSoftSpringPush *self = LRG_SOFT_SPRING_PUSH (constraint);
	const gboolean     turns = self->spring->kind == LRG_SOFT_SPRING_TORSION;
	gdouble            rate = 0.0, force, swing, later, distance = 0.0;
	guint              k;

	self->active = FALSE;
	if (dt <= 0.0f || self->spring->snapped)
		return;
	if (turns)
	{
		lrg_solver_body_rotate_to_world (a, self->at[0], self->way);
		self->turned = find_angle (self, a, b);
		self->length = self->spring->length + self->turned;
	}
	else
	{
		lrg_solver_body_local_to_world (a, self->at[0], self->place[0]);
		lrg_solver_body_local_to_world (b, self->at[1], self->place[1]);
		for (k = 0; k < 3; k++)
		{
			self->way[k] = self->place[1][k] - self->place[0][k];
			distance += (gdouble) self->way[k] * self->way[k];
		}
		distance = sqrt (distance);
		if (distance < 1e-6)
			return;
		for (k = 0; k < 3; k++)
			self->way[k] /= (gfloat) distance;
		self->length = distance;
	}
	force = lrg_soft_spring_get_force (self->spring, self->length, &rate);
	self->inverse = yields_to (a, self->place[0], self->way, turns) + yields_to (b, self->place[1], self->way, turns);
	if (self->inverse <= 0.0)
		return;
	/* Where a swing takes many steps the force of the place they are in keeps its energy;
	 * where it takes few, that of where they will be keeps it from running away. */
	swing = dt * sqrt (rate * self->inverse);
	later = CLAMP (swing - 1.0, 0.0, 1.0);
	self->brakes = damping_of (self->spring, self->length, rate, self->inverse);
	self->gives = dt * (later * dt * rate + self->brakes);
	self->push = force * dt;
	self->active = TRUE;
}

static void
give (LrgSoftSpringPush *self,
      LrgSolverBody     *a,
      LrgSolverBody     *b,
      gdouble            impulse)
{
	gfloat push[3], back[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		push[k] = (gfloat) (impulse * self->way[k]);
		back[k] = -push[k];
	}
	if (self->spring->kind == LRG_SOFT_SPRING_TORSION)
	{
		lrg_solver_body_apply_angular_impulse (b, push);
		lrg_solver_body_apply_angular_impulse (a, back);
	}
	else
	{
		lrg_solver_body_apply_impulse (b, push, self->place[1]);
		lrg_solver_body_apply_impulse (a, back, self->place[0]);
	}
}

static void
lrg_soft_spring_push_warm_start (LrgPhysicsConstraint *constraint,
                                 LrgSolverBody        *a,
                                 LrgSolverBody        *b,
                                 gfloat                ratio)
{
	LrgSoftSpringPush *self = LRG_SOFT_SPRING_PUSH (constraint);

	if (!self->active)
	{
		self->impulse = 0.0;
		return;
	}
	self->impulse *= ratio;
	give (self, a, b, self->impulse);
}

static gboolean
lrg_soft_spring_push_solve_velocity (LrgPhysicsConstraint *constraint,
                                     LrgSolverBody        *a,
                                     LrgSolverBody        *b,
                                     gfloat                dt)
{
	LrgSoftSpringPush *self = LRG_SOFT_SPRING_PUSH (constraint);
	gdouble            parting = 0.0, next, change;
	gfloat             v[2][3];
	guint              k;

	(void) dt;
	if (!self->active)
		return FALSE;
	if (self->spring->kind == LRG_SOFT_SPRING_TORSION)
		for (k = 0; k < 3; k++)
			parting += (gdouble) (b->angular_velocity[k] - a->angular_velocity[k]) * self->way[k];
	else
	{
		lrg_solver_body_get_point_velocity (a, self->place[0], v[0]);
		lrg_solver_body_get_point_velocity (b, self->place[1], v[1]);
		for (k = 0; k < 3; k++)
			parting += (gdouble) (v[1][k] - v[0][k]) * self->way[k];
	}
	/* the impulse is push - gives v, with v that which comes of it */
	next = self->impulse + (self->push - self->gives * parting - self->impulse) / (1.0 + self->gives * self->inverse);
	change = next - self->impulse;
	self->impulse = next;
	give (self, a, b, change);
	return fabs (change) > 1e-9;
}

static gboolean
lrg_soft_spring_push_solve_position (LrgPhysicsConstraint *constraint,
                                     LrgSolverBody        *a,
                                     LrgSolverBody        *b,
                                     gfloat                dt,
                                     gfloat                baumgarte)
{
	return FALSE;
}

static void
lrg_soft_spring_push_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	LRG_SOFT_SPRING_PUSH (constraint)->impulse = 0.0;
}

static void
lrg_soft_spring_push_class_init (LrgSoftSpringPushClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	constraint_class->setup = lrg_soft_spring_push_setup;
	constraint_class->warm_start = lrg_soft_spring_push_warm_start;
	constraint_class->solve_velocity = lrg_soft_spring_push_solve_velocity;
	constraint_class->solve_position = lrg_soft_spring_push_solve_position;
	constraint_class->reset_warm_start = lrg_soft_spring_push_reset_warm_start;
}

static void
lrg_soft_spring_push_init (LrgSoftSpringPush *self)
{
}

/* ==== the laws ==== */

static void
work_out (LrgSoftSpring *self)
{
	const SoftNumbers *m = &self->numbers;
	const gdouble      dense = m->density;
	const gdouble      yields = MIN (m->yields, m->breaks);
	const gdouble      shear = 1.0 / sqrt (3.0);               /* von Mises */
	const gdouble      d = self->wire, wide = self->width, n = self->turns;
	const gdouble      fatigue = lrg_stuff_ask_or (self->stuff, "fatigue-strength", m->breaks < G_MAXDOUBLE ? 0.4 * m->breaks : G_MAXDOUBLE);
	gdouble            half = 1.0;

	self->buckles = 0.0;
	switch (self->kind)
	{
	case LRG_SOFT_SPRING_LEAF:
	{
		const gdouble cubed = self->reach * self->reach * self->reach;

		self->rate = m->stiffness * wide * d * d * d / cubed * (self->leaves > 1u ? self->leaves / 6.0 : 0.25);
		self->shortest = 0.0;
		self->stress = self->peak = 6.0 * self->reach / (self->leaves * wide * d * d);
		self->most = yields < G_MAXDOUBLE ? 1.5 * yields / self->stress : G_MAXDOUBLE;
		/* the outermost fibre of a leaf that is bent to a deflection s */
		self->strain = (self->leaves > 1u ? 1.0 : 1.5) * d / (self->reach * self->reach);
		self->tired_at = fatigue;
		self->breaks = m->breaks;
		self->mass = dense * wide * d * self->reach * (self->leaves > 1u ? 0.5 * (self->leaves + 1.0) : 1.0);
		half = self->leaves > 1u ? 0.33 : 0.24;                /* of its mass that swings: known */
		break;
	}
	case LRG_SOFT_SPRING_TORSION:
		self->rate = m->stiffness * d * d * d * d / (64.0 * wide * n);
		self->shortest = 0.0;
		self->stress = 32.0 / (G_PI * d * d * d);
		self->peak = self->stress * (4.0 * wide * wide / (d * d) - wide / d - 1.0) / (4.0 * wide / d * (wide / d - 1.0));
		self->most = yields < G_MAXDOUBLE ? 16.0 / (3.0 * G_PI) * yields / self->stress : G_MAXDOUBLE;
		self->strain = d / (2.0 * G_PI * wide * n);
		self->tired_at = fatigue;
		self->breaks = m->breaks;
		self->mass = dense * G_PI * d * d / 4.0 * G_PI * wide * n;
		break;
	case LRG_SOFT_SPRING_COIL:
	default:
	{
		const gdouble c = wide / d;
		const gdouble stiff = m->stiffness, soft = m->shear;
		const gdouble c1 = stiff / (2.0 * (stiff - soft)), c2 = 2.0 * G_PI * G_PI * (stiff - soft) / (2.0 * soft + stiff);
		const gdouble slender = 0.5 * self->length / wide;

		self->rate = soft * d * d * d * d / (8.0 * wide * wide * wide * n);
		/* one turn more at each end that lies flat */
		self->shortest = MIN ((n + 2.0) * d, 0.98 * self->length);
		self->stress = (2.0 * c + 1.0) / (2.0 * c) * 8.0 * wide / (G_PI * d * d * d);
		self->peak = ((4.0 * c - 1.0) / (4.0 * c - 4.0) + 0.615 / c) * 8.0 * wide / (G_PI * d * d * d);
		self->most = yields < G_MAXDOUBLE ? 4.0 / 3.0 * shear * yields / self->stress : G_MAXDOUBLE;
		self->strain = d / (G_PI * wide * wide * n);
		self->tired_at = fatigue < G_MAXDOUBLE ? shear * fatigue : G_MAXDOUBLE;
		self->breaks = lrg_stuff_ask_or (self->stuff, "shear-strength", m->breaks < G_MAXDOUBLE ? 0.6 * m->breaks : G_MAXDOUBLE);
		self->mass = dense * G_PI * d * d / 4.0 * G_PI * wide * (n + 2.0);
		/* Haringx, both ends held level */
		if (slender * slender > c2)
			self->buckles = self->length * c1 * (1.0 - sqrt (1.0 - c2 / (slender * slender)));
		break;
	}
	}
	/* a coil is a bar in which waves run to and fro; the others swing as a mass on them */
	self->note = self->kind == LRG_SOFT_SPRING_COIL ? 0.5 * sqrt (self->rate / (self->mass * n / (n + 2.0)))
	             : self->kind == LRG_SOFT_SPRING_LEAF ? sqrt (self->rate / (half * self->mass)) / (2.0 * G_PI)
	                                                  : 0.5 * sqrt (self->rate / (self->mass * 0.25 * wide * wide));
}

static LrgSoftSpring *
make_spring (const LrgStuff    *stuff,
             LrgSoftSpringKind  kind,
             gdouble            wire,
             gdouble            width,
             gdouble            turns,
             gdouble            reach,
             guint              leaves,
             gdouble            length)
{
	LrgSoftSpring *self;

	if (!(wire > 0.0) || !(width > 0.0) || !(turns > 0.0) || !(reach > 0.0) || !isfinite (wire + width + turns + reach + length))
		return NULL;
	self = g_object_new (LRG_TYPE_SOFT_SPRING, NULL);
	self->stuff = lrg_stuff_copy (stuff);
	_lrg_soft_read_numbers (stuff, &self->numbers);
	self->kind = kind;
	self->wire = wire;
	self->width = width;
	self->turns = turns;
	self->reach = reach;
	self->leaves = leaves;
	self->length = length;
	work_out (self);
	return self;
}

LrgSoftSpring *
lrg_soft_spring_new_coil (const LrgStuff *stuff,
                          gdouble         wire,
                          gdouble         width,
                          gdouble         turns,
                          gdouble         length)
{
	g_return_val_if_fail (stuff != NULL, NULL);
	if (!(width > 1.5 * wire) || !(turns >= 0.5) || !(length > 0.0))
		return NULL;
	return make_spring (stuff, LRG_SOFT_SPRING_COIL, wire, width, turns, 1.0, 1, length);
}

LrgSoftSpring *
lrg_soft_spring_new_leaf (const LrgStuff *stuff,
                          gdouble         reach,
                          gdouble         width,
                          gdouble         thickness,
                          guint           leaves,
                          gdouble         length)
{
	g_return_val_if_fail (stuff != NULL, NULL);
	if (leaves < 1u || leaves > 50u || !(length >= 0.0) || !(reach > 2.0 * thickness))
		return NULL;
	return make_spring (stuff, LRG_SOFT_SPRING_LEAF, thickness, width, 1.0, reach, leaves, length);
}

LrgSoftSpring *
lrg_soft_spring_new_torsion (const LrgStuff *stuff,
                             gdouble         wire,
                             gdouble         width,
                             gdouble         turns,
                             gdouble         angle)
{
	g_return_val_if_fail (stuff != NULL, NULL);
	if (!(width > 1.5 * wire) || !(turns >= 0.5))
		return NULL;
	return make_spring (stuff, LRG_SOFT_SPRING_TORSION, wire, width, turns, 1.0, 1, angle);
}

/* ==== asking ==== */

LrgSoftSpringKind
lrg_soft_spring_get_kind (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), LRG_SOFT_SPRING_COIL);
	return self->kind;
}

void
lrg_soft_spring_set_guided (LrgSoftSpring *self,
                            gboolean       guided)
{
	g_return_if_fail (LRG_IS_SOFT_SPRING (self));
	self->guided = guided;
}

void
lrg_soft_spring_set_pace (LrgSoftSpring *self,
                          gdouble        damping,
                          gdouble        yielding,
                          gdouble        tiring,
                          gdouble        sagging)
{
	g_return_if_fail (LRG_IS_SOFT_SPRING (self));
	self->damping = isfinite (damping) ? MAX (damping, 0.0) : 1.0;
	self->yielding = isfinite (yielding) ? CLAMP (yielding, 0.0, 1.0) : 1.0;
	self->tiring = isfinite (tiring) ? MAX (tiring, 0.0) : 1.0;
	self->sagging = isfinite (sagging) ? CLAMP (sagging, 0.0, 1.0) : SOFT_SAGGING;
}

gdouble
lrg_soft_spring_get_rate (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return self->rate;
}

gdouble
lrg_soft_spring_get_length (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return self->length - self->set;
}

gdouble
lrg_soft_spring_get_shortest (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return self->shortest;
}

gdouble
lrg_soft_spring_get_most (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return self->most;
}

gdouble
lrg_soft_spring_get_buckling (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return self->guided ? 0.0 : self->buckles;
}

gdouble
lrg_soft_spring_get_note (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return self->note;
}

gdouble
lrg_soft_spring_get_mass (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return self->mass;
}

void
lrg_soft_spring_set_warms (LrgSoftSpring *self,
                           gdouble        share)
{
	g_return_if_fail (LRG_IS_SOFT_SPRING (self));
	self->warms = isfinite (share) ? CLAMP (share, 0.0, 1.0) : 0.0;
	if (self->warms <= 0.0)
		self->warmed = 0.0;
}

gdouble
lrg_soft_spring_get_lost (LrgSoftSpring *self,
                          gdouble       *out_warmer)
{
	if (out_warmer != NULL)
		*out_warmer = 0.0;
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	if (out_warmer != NULL)
		*out_warmer = self->warmed;
	return self->lost;
}

gdouble
lrg_soft_spring_get_tired (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	return MIN (self->tired, 1.0);
}

gboolean
lrg_soft_spring_get_snapped (LrgSoftSpring *self)
{
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), FALSE);
	return self->snapped;
}

/* What it bears now, and how much more for each metre that it lost: metal that was bent for good
 * gets harder, evenly from where it yields to where it breaks (a guess: real curves rise fast at
 * first).  Without that any load above the first would pull it out until it snaps. */
static gdouble
find_bears (const LrgSoftSpring *self,
            gdouble             *out_harder)
{
	const SoftNumbers *m = &self->numbers;
	const gdouble      gone = fabs (self->set) * self->strain / MAX (m->strain, 1e-9);
	const gdouble      more = m->breaks < G_MAXDOUBLE && m->breaks > m->yields ? m->breaks / m->yields - 1.0 : 0.0;

	*out_harder = self->most < G_MAXDOUBLE && gone < 1.0 ? self->most * more * self->strain / MAX (m->strain, 1e-9) : 0.0;
	return self->most < G_MAXDOUBLE ? self->most * (1.0 + more * MIN (gone, 1.0)) : G_MAXDOUBLE;
}

gdouble
lrg_soft_spring_get_force (LrgSoftSpring *self,
                           gdouble        length,
                           gdouble       *out_rate)
{
	gdouble pressed, rate, force, bears, harder;

	if (out_rate != NULL)
		*out_rate = 0.0;
	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	if (self->snapped || !isfinite (length))
		return 0.0;
	pressed = self->length - self->set - length;
	rate = self->rate;
	force = rate * pressed;
	bears = find_bears (self, &harder);
	if (self->yielding > 0.0 && fabs (force) > bears)
	{
		bears += (fabs (force) - bears) * harder / (rate + harder);
		force = force < 0.0 ? -bears : bears;
		rate *= harder / (rate + harder);
	}
	if (self->buckles > 0.0 && !self->guided && pressed > self->buckles)
	{
		/* it has gone aside and bears little more: a tenth of its rate, a guess */
		force = self->rate * (self->buckles + 0.1 * (pressed - self->buckles));
		rate = 0.1 * self->rate;
	}
	if (self->kind != LRG_SOFT_SPRING_TORSION && length < self->shortest)
	{
		/* wire on wire, or leaves that lie flat: thirty times as hard, so that a step can
		 * still see it */
		force += 30.0 * self->rate * (self->shortest - length);
		rate += 30.0 * self->rate;
	}
	if (out_rate != NULL)
		*out_rate = rate;
	return force;
}

/* ==== what it goes through ==== */

/* half a cycle between two loads: Goodman for the mean, and between a thousand and ten
 * million cycles a straight line in logarithms from 0.9 of its strength (known: Shigley) */
static void
tire (LrgSoftSpring *self,
      gdouble        from,
      gdouble        to)
{
	const gdouble swing = 0.5 * fabs (to - from) * self->peak;
	const gdouble mean = 0.5 * fabs (to + from) * self->stress;
	gdouble       alike, steep;

	if (self->breaks >= G_MAXDOUBLE || self->tiring <= 0.0 || swing <= 0.0)
		return;
	if (mean >= self->breaks)
	{
		self->tired = 1.0;
		return;
	}
	alike = swing / (1.0 - mean / self->breaks);
	if (alike < self->tired_at)
		return;
	steep = lrg_det_log10 (0.9 * self->breaks / MIN (self->tired_at, 0.89 * self->breaks)) / 4.0;
	self->tired += self->tiring * 0.5 / MAX (1e3 * lrg_det_pow (0.9 * self->breaks / alike, 1.0 / steep), 0.5);
}

/* one lump: wire is thin.  Off again into still air, by its skin */
static void
take_up (LrgSoftSpring *self,
         gdouble        joules,
         gdouble        dt)
{
	const gdouble holds = self->mass * lrg_stuff_ask_or (self->stuff, "heat-capacity", 490.0);
	const gdouble skin = (self->kind == LRG_SOFT_SPRING_LEAF ? 2.0 : 4.0) * self->mass / (self->numbers.density * MAX (self->wire, 1e-9));

	self->lost += joules;
	if (self->warms <= 0.0 || !(holds > 0.0))
		return;
	self->warmed += self->warms * joules / holds;
	self->warmed *= lrg_det_exp (-10.0 * skin * dt / holds);
}

gdouble
lrg_soft_spring_step (LrgSoftSpring *self,
                      gdouble        length,
                      gdouble        dt)
{
	gdouble force, pull, share, bears, harder;
	gdouble lost = 0.0;

	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), 0.0);
	if (self->snapped || !isfinite (length) || !(dt >= 0.0) || !isfinite (dt))
		return 0.0;
	/* its wire, whatever its coils bear on each other */
	pull = self->rate * (self->length - self->set - MAX (length, self->shortest));
	if (self->buckles > 0.0 && !self->guided && pull > self->rate * self->buckles)
		pull = self->rate * (self->buckles + 0.1 * (pull / self->rate - self->buckles));
	bears = find_bears (self, &harder);
	if (self->most < G_MAXDOUBLE && self->yielding > 0.0 && fabs (pull) > bears)
	{
		const gdouble goes = (fabs (pull) - bears) / (self->rate + harder);

		self->set += pull < 0.0 ? -self->yielding * goes : self->yielding * goes;
		/* the push falls from what it was to what it bears, while it gives by that */
		lost += 0.5 * (fabs (pull) + bears + harder * goes) * self->yielding * goes;
		bears += harder * goes;
		pull = pull < 0.0 ? -bears : bears;
		if (fabs (self->set) * self->strain > self->numbers.strain)
			self->tired = 1.0;
	}
	/* a load that stays: as much again for each ten times longer */
	share = self->most < G_MAXDOUBLE ? fabs (pull) / self->most : 0.0;
	if (share > 0.05 && self->sagging > 0.0)
	{
		const gdouble gives = self->sagging * share * share * pull / self->rate * lrg_det_log10 ((self->borne + dt + 1.0) / (self->borne + 1.0));

		self->set += gives;
		lost += pull * gives;
		self->borne += dt;
	}
	/* where the load turned round */
	if ((pull - self->last) * (self->last - self->turn[1]) < 0.0 && fabs (self->last - self->turn[1]) > 0.02 * MIN (self->most, G_MAXDOUBLE))
	{
		tire (self, self->turn[1], self->last);
		self->turn[0] = self->turn[1];
		self->turn[1] = self->last;
	}
	self->last = pull;
	take_up (self, lost, dt);
	if (self->tired >= 1.0)
	{
		self->snapped = TRUE;
		self->tell = TRUE;
		if (self->push == NULL)
		{
			self->tell = FALSE;
			g_signal_emit (self, signals[SIGNAL_SNAPPED], 0);
		}
		return 0.0;
	}
	force = lrg_soft_spring_get_force (self, length, NULL);
	return force;
}

/* ==== between bodies ==== */

static void
after_bodies (LrgDynamicsWorld *physics,
              gfloat            dt,
              LrgSoftSpring    *self)
{
	gboolean asleep[2] = { TRUE, TRUE };
	guint    bodies[2];
	guint    i;

	if (self->push == NULL || self->snapped)
		return;
	bodies[0] = lrg_physics_constraint_get_body_a (LRG_PHYSICS_CONSTRAINT (self->push));
	bodies[1] = lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (self->push));
	for (i = 0; i < 2; i++)
		if (bodies[i] != LRG_DYNAMICS_WORLD_BODY && !lrg_dynamics_world_get_sleeping (physics, bodies[i], &asleep[i], NULL))
		{
			lrg_soft_spring_take_out (self);       /* its body is gone */
			return;
		}
	(void) asleep;
	if (self->push->active)
	{
		/* what it brakes by, times how fast it went, twice */
		if (self->was > 0.0 && dt > 0.0f)
			take_up (self, self->push->brakes * lrg_det_square (self->push->length - self->was) / dt, 0.0);
		self->was = self->push->length;
		(void) lrg_soft_spring_step (self, self->push->length, dt);
	}
	else
		self->was = 0.0;
	if (self->tell)
	{
		self->tell = FALSE;
		g_signal_emit (self, signals[SIGNAL_SNAPPED], 0);
	}
}

gboolean
lrg_soft_spring_fit (LrgSoftSpring     *self,
                     LrgDynamicsWorld  *physics,
                     guint              body_a,
                     const gfloat      *at_a,
                     guint              body_b,
                     const gfloat      *at_b,
                     GError           **error)
{
	LrgSolverBody a, b;
	gdouble       qa[4], qb[4], axis[3], size;
	guint         k;

	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (physics) && at_a != NULL && at_b != NULL, FALSE);
	lrg_soft_spring_take_out (self);
	if (!lrg_dynamics_world_get_solver_body (physics, body_a, &a, error) || !lrg_dynamics_world_get_solver_body (physics, body_b, &b, error))
		return FALSE;
	self->push = g_object_new (LRG_TYPE_SOFT_SPRING_PUSH, "body-a", body_a, "body-b", body_b, NULL);
	self->push->spring = self;
	for (k = 0; k < 3; k++)
		axis[k] = at_a[k];
	size = soft_length (axis);
	for (k = 0; k < 3; k++)
	{
		self->push->at[0][k] = self->kind == LRG_SOFT_SPRING_TORSION ? (gfloat) (size > 0.0 ? axis[k] / size : (k == 1 ? 1.0 : 0.0)) : at_a[k];
		self->push->at[1][k] = at_b[k];
		qa[k] = -a.orientation[k];
		qb[k] = b.orientation[k];
	}
	qa[3] = a.orientation[3];
	qb[3] = b.orientation[3];
	soft_quat_multiply (qa, qb, self->push->rest);
	soft_quat_normalize (self->push->rest);
	if (!lrg_dynamics_world_add_constraint (physics, LRG_PHYSICS_CONSTRAINT (self->push), NULL, error))
	{
		g_clear_object (&self->push);
		return FALSE;
	}
	self->physics = g_object_ref (physics);
	self->handler = g_signal_connect (physics, "post-substep", G_CALLBACK (after_bodies), self);
	return TRUE;
}

void
lrg_soft_spring_take_out (LrgSoftSpring *self)
{
	g_return_if_fail (LRG_IS_SOFT_SPRING (self));
	if (self->push == NULL)
		return;
	g_clear_signal_handler (&self->handler, self->physics);
	lrg_dynamics_world_remove_constraint (self->physics, LRG_PHYSICS_CONSTRAINT (self->push));
	g_clear_object (&self->push);
	g_clear_object (&self->physics);
}

/* ==== for somebody who looks ==== */

LrgSoftRods *
lrg_soft_spring_make_rods (LrgSoftSpring *self,
                           const gfloat  *from,
                           const gfloat  *to)
{
	LrgSoftRods       *rods;
	const gdouble      all = self->kind == LRG_SOFT_SPRING_COIL ? self->turns + 2.0 : self->turns;
	const guint        n = self->kind == LRG_SOFT_SPRING_LEAF ? 17u : (guint) CLAMP (ceil (all * 16.0), 8.0, 4000.0) + 1u;
	g_autofree gfloat *points = NULL;
	gfloat             radius = (gfloat) (0.5 * self->wire);
	gdouble            axis[3], side[3], up[3], size;
	guint              i, k, pass;

	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), NULL);
	g_return_val_if_fail (from != NULL && to != NULL, NULL);
	for (k = 0; k < 3; k++)
		axis[k] = (gdouble) to[k] - from[k];
	size = soft_length (axis);
	for (k = 0; k < 3; k++)
		axis[k] = size > 1e-9 ? axis[k] / size : (k == 1 ? 1.0 : 0.0);
	size = MAX (size, 1e-6);
	side[0] = fabs (axis[0]) < 0.8 ? 1.0 : 0.0;
	side[1] = 0.0;
	side[2] = 1.0 - side[0];
	soft_cross (axis, side, up);
	for (k = 0; k < 3; k++)
		side[k] = up[k] / soft_length (up);
	soft_cross (axis, side, up);
	points = g_new (gfloat, 3 * n);
	rods = lrg_soft_rods_new (self->stuff);
	/* first as it is at rest, then as it is between the two */
	for (pass = 0; pass < 2; pass++)
	{
		const gdouble length = pass == 1 ? size : self->kind == LRG_SOFT_SPRING_COIL ? self->length - self->set : size;

		for (i = 0; i < n; i++)
		{
			const gdouble part = i / (n - 1.0);

			if (self->kind == LRG_SOFT_SPRING_LEAF)
			{
				/* a leaf from where it is held to where it is loaded, bent as a bar is */
				const gdouble off = (pass == 0 ? self->length - self->set : 0.0) * 0.5 * part * part * (3.0 - part);

				for (k = 0; k < 3; k++)
					points[3 * i + k] = (gfloat) (from[k] + axis[k] * size * part + up[k] * off);
			}
			else
			{
				const gdouble turned = all * part, angle = 2.0 * G_PI * turned + (self->kind == LRG_SOFT_SPRING_TORSION ? part * self->set : 0.0);
				const gdouble flat = self->kind == LRG_SOFT_SPRING_COIL ? self->wire : 0.0;
				gdouble       along;

				/* the turns at its ends lie flat */
				if (self->kind == LRG_SOFT_SPRING_COIL)
					along = turned < 1.0 ? flat * turned : turned > all - 1.0 ? length - flat * (all - turned) : flat + (length - 2.0 * flat) * (turned - 1.0) / (all - 2.0);
				else
					along = length * part;
				for (k = 0; k < 3; k++)
					points[3 * i + k] = (gfloat) (from[k] + axis[k] * along + 0.5 * self->width * (lrg_det_cos (angle) * side[k] + lrg_det_sin (angle) * up[k]));
			}
		}
		if (pass == 0)
			(void) lrg_soft_rods_add (rods, points, n, &radius, 1);
		else
			(void) lrg_soft_rods_place (rods, 0, points, n);
	}
	if (self->kind == LRG_SOFT_SPRING_LEAF && self->width > self->wire)
	{
		const gfloat across[3] = { (gfloat) side[0], (gfloat) side[1], (gfloat) side[2] };

		(void) lrg_soft_rods_set_flat (rods, 0, MIN (self->width / self->wire, 1000.0), across, TRUE);
	}
	return rods;
}

/* ==== saving ==== */

void
lrg_soft_spring_save_state (LrgSoftSpring  *self,
                            LrgStateBuffer *buffer)
{
	g_return_if_fail (LRG_IS_SOFT_SPRING (self));
	g_return_if_fail (LRG_IS_STATE_BUFFER (buffer));
	{
		const gdouble all[] = { self->set, self->tired, self->borne, self->turn[0], self->turn[1], self->last, self->push != NULL ? self->push->turned : 0.0,
			                    self->push != NULL ? self->push->impulse : 0.0 };

		lrg_state_buffer_write_uint32 (buffer, STATE_MARK);
		_lrg_soft_write (buffer, all, G_N_ELEMENTS (all));
		lrg_state_buffer_write_boolean (buffer, self->snapped);
	}
}

gboolean
lrg_soft_spring_load_state (LrgSoftSpring   *self,
                            LrgStateBuffer  *buffer,
                            GError         **error)
{
	gdouble all[8];

	g_return_val_if_fail (LRG_IS_SOFT_SPRING (self), FALSE);
	g_return_val_if_fail (LRG_IS_STATE_BUFFER (buffer), FALSE);
	if (lrg_state_buffer_get_remaining (buffer) < 4u + sizeof all + 1u || lrg_state_buffer_read_uint32 (buffer) != STATE_MARK ||
	    !_lrg_soft_read (buffer, all, G_N_ELEMENTS (all)) || all[1] < 0.0 || all[2] < 0.0 || fabs (all[6]) > 1e6)
	{
		g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "that is no state of a spring");
		return FALSE;
	}
	self->set = all[0];
	self->tired = all[1];
	self->borne = all[2];
	self->turn[0] = all[3];
	self->turn[1] = all[4];
	self->last = all[5];
	if (self->push != NULL)
	{
		self->push->turned = all[6];
		self->push->impulse = all[7];
	}
	self->snapped = lrg_state_buffer_read_boolean (buffer);
	return TRUE;
}

/* ==== the object ==== */

static void
lrg_soft_spring_dispose (GObject *object)
{
	lrg_soft_spring_take_out (LRG_SOFT_SPRING (object));
	G_OBJECT_CLASS (lrg_soft_spring_parent_class)->dispose (object);
}

static void
lrg_soft_spring_finalize (GObject *object)
{
	g_clear_pointer (&LRG_SOFT_SPRING (object)->stuff, lrg_stuff_free);
	G_OBJECT_CLASS (lrg_soft_spring_parent_class)->finalize (object);
}

static void
lrg_soft_spring_class_init (LrgSoftSpringClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_soft_spring_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_soft_spring_finalize;

	/**
	 * LrgSoftSpring::snapped:
	 * @self: the spring
	 *
	 * It is in two, and pushes no more.
	 *
	 * Since: 0.45
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_soft_spring_init (LrgSoftSpring *self)
{
	self->damping = self->yielding = self->tiring = 1.0;
	self->sagging = SOFT_SAGGING;
}
