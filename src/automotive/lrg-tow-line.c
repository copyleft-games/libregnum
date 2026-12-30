/* lrg-tow-line.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A rope as one row of the solver.
 *
 * A short steel rope at a car swings faster than 60 steps a second can follow.  So its pull
 * is not worked out ahead of a step: the row asks for the pull that the rope has at the end
 * of it.  With
 *
 *   T  N in the rope,  s  m that it is stretched,  k = strength / (stretch * length),
 *   c  N s/m that it swallows,  v  m/s that its ends part with,  w - g T  m/s that a drum
 *   winds in (less the harder it pulls)
 *
 * the end of the step has  s' = v + w - g T  and  T = k (s + dt s') + c s', which makes
 *
 *   v + w + k s / (k dt + c) - T (g + 1 / (k dt + c)) = 0
 *
 * That is a spring by backward Euler: it never gains energy, however stiff it is and
 * however long the step.  A rope only pulls, so T is not less than 0.
 *
 * What it bears is a bound of the same row.  A step in which it reaches that is its last:
 * so what it did to the car is what it broke at, and no more.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "lrg-tow-line-private.h"

#define STATE_VERSION 1u
#define SHORTEST 0.05
#define LONGEST 1e4

struct _LrgTowLine
{
	LrgPhysicsConstraint parent_instance;
	LrgTowLineSpec       spec;
	gdouble              place[2][3];     /* in the frames of the bodies, or in the world */
	LrgTowAnchor        *anchor;

	gdouble              length;          /* m that is out, without a load */
	gdouble              pull;            /* N s of the last step */
	gdouble              tension;         /* N */
	gdouble              stretched;       /* m at the end of that */
	gboolean             snapped;
	gboolean             let_go;          /* its anchor came out */

	/* what a drum does */
	gdouble              reel, slope, least, most, holds;
	gdouble              reeled;          /* m/s */

	/* of this step */
	gboolean             acts;
	gdouble              ends[2][3];
	gdouble              way[3];
	gdouble              bias, soft, mass, cap;
	gdouble              over, stiffness, hard;
};

static void lrg_tow_line_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTowLine, lrg_tow_line, LRG_TYPE_PHYSICS_CONSTRAINT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_tow_line_stateful_init))

enum
{
	SIGNAL_SNAPPED,
	SIGNAL_TORN_OUT,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_tow_line_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_TOW_LINE_KIND_KINETIC, "LRG_TOW_LINE_KIND_KINETIC", "kinetic" },
			{ LRG_TOW_LINE_KIND_STRAP, "LRG_TOW_LINE_KIND_STRAP", "strap" },
			{ LRG_TOW_LINE_KIND_SYNTHETIC, "LRG_TOW_LINE_KIND_SYNTHETIC", "synthetic" },
			{ LRG_TOW_LINE_KIND_STEEL, "LRG_TOW_LINE_KIND_STEEL", "steel" },
			{ LRG_TOW_LINE_KIND_CHAIN, "LRG_TOW_LINE_KIND_CHAIN", "chain" },
			{ LRG_TOW_LINE_KIND_LASHING, "LRG_TOW_LINE_KIND_LASHING", "lashing" },
			{ LRG_TOW_LINE_KIND_BAR, "LRG_TOW_LINE_KIND_BAR", "bar" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgTowLineKind", values));
	}
	return type;
}

/* ==== what it is ==== */

void
lrg_tow_line_spec_init (LrgTowLineSpec *spec,
                        LrgTowLineKind  kind,
                        gdouble         length)
{
	/* Kinetic: makers of double braided polyamide ropes say up to 30 %; 22 mm holds about 13 t.
	 * Synthetic: 3.5 to 4 % for the fibre SK75, 10 mm holds about 9 t.
	 * Steel: 5/16 inch, 7 x 19: 9800 lb and 0.173 lb/ft; its stretch is a guess from 60 GPa.
	 * Chain: EN 818-2, 8 mm, grade 80 breaks at 80.4 kN; how stiff it is is a guess.
	 * Lashing: EN 12195-2 allows 7 % at the 25 kN that a strap of 50 mm is made for, and it
	 * breaks at twice that or more; common ones have about 4 %.
	 * The strap, the bar and all damping are guesses. */
	static const struct { gdouble strength, stretch, damping, mass; } known[] = {
		{ 130e3, 0.30, 0.15, 0.300 },
		{ 80e3, 0.12, 0.15, 0.200 },
		{ 88e3, 0.04, 0.10, 0.050 },
		{ 43.6e3, 0.02, 0.05, 0.257 },
		{ 80.4e3, 0.01, 0.10, 1.400 },
		{ 50e3, 0.08, 0.20, 0.150 },
		{ 60e3, 0.002, 0.30, 4.000 },
	};
	const guint i = MIN ((guint) kind, (guint) G_N_ELEMENTS (known) - 1);

	g_return_if_fail (spec != NULL);

	memset (spec, 0, sizeof *spec);
	spec->kind = (LrgTowLineKind) i;
	spec->length = length;
	spec->strength = known[i].strength;
	spec->stretch = known[i].stretch;
	spec->damping = known[i].damping;
	spec->mass = known[i].mass;
	spec->falls = 1;
}

gboolean
lrg_tow_line_spec_check (const LrgTowLineSpec  *spec,
                         GError               **error)
{
	const struct { const gchar *name; gdouble value, least, most; } bounds[] = {
		{ "kind", spec != NULL ? (gdouble) spec->kind : -1.0, 0.0, LRG_TOW_LINE_KIND_BAR },
		{ "length", spec != NULL ? spec->length : -1.0, SHORTEST, LONGEST },
		{ "strength", spec != NULL ? spec->strength : -1.0, 1.0, 1e9 },
		{ "stretch", spec != NULL ? spec->stretch : -1.0, 1e-4, 5.0 },
		{ "damping", spec != NULL ? spec->damping : -1.0, 0.0, 1.0 },
		{ "mass", spec != NULL ? spec->mass : -1.0, 0.0, 1e3 },
		{ "falls", spec != NULL ? (gdouble) spec->falls : -1.0, 1.0, 2.0 },
	};
	guint i;

	g_return_val_if_fail (spec != NULL, FALSE);

	for (i = 0; i < G_N_ELEMENTS (bounds); i++)
		if (!(bounds[i].value >= bounds[i].least && bounds[i].value <= bounds[i].most))
		{
			g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "%s of a rope is %g, not within %g and %g",
			             bounds[i].name, bounds[i].value, bounds[i].least, bounds[i].most);
			return FALSE;
		}
	return TRUE;
}

/* ==== in the solver ==== */

static gdouble
find_stiffness (LrgTowLine *self)
{
	/* a hook at the drum would be as stiff as steel */
	return self->spec.strength / (self->spec.stretch * MAX (self->length, 0.5));
}

static void
find_end (LrgTowLine          *self,
          guint                end,
          const LrgSolverBody *body,
          gdouble             *out)
{
	const gboolean in_world = (end == 0 ? lrg_physics_constraint_get_body_a (LRG_PHYSICS_CONSTRAINT (self)) : lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (self))) ==
	                          LRG_DYNAMICS_WORLD_BODY;
	gfloat         local[3], at[3];
	guint          k;

	if (in_world)
	{
		memcpy (out, self->place[end], 3 * sizeof *out);
		return;
	}
	for (k = 0; k < 3; k++)
		local[k] = (gfloat) self->place[end][k];
	lrg_solver_body_local_to_world (body, local, at);
	for (k = 0; k < 3; k++)
		out[k] = at[k];
}

/* the way from the first end to the other, a unit vector, and how long it is */
static gdouble
find_way (LrgTowLine *self)
{
	gdouble far2 = 0.0, size;
	guint   k;

	for (k = 0; k < 3; k++)
	{
		self->way[k] = self->ends[1][k] - self->ends[0][k];
		far2 += self->way[k] * self->way[k];
	}
	size = sqrt (far2);
	for (k = 0; k < 3; k++)
		self->way[k] = size > 1e-6 ? self->way[k] / size : (k == 0 ? 1.0 : 0.0);
	return size;
}

static void
lose_hold (LrgTowLine *self,
           guint       signal,
           gdouble     tension,
           gdouble     energy)
{
	self->acts = FALSE;
	self->pull = 0.0;
	lrg_physics_constraint_set_enabled (LRG_PHYSICS_CONSTRAINT (self), FALSE);
	g_signal_emit (self, signals[signal], 0, tension, energy);
}

static void
push_ends (LrgTowLine    *self,
           LrgSolverBody *a,
           LrgSolverBody *b,
           gdouble        pull)
{
	gfloat push[3], back[3], at[3], other[3];
	guint  k;

	for (k = 0; k < 3; k++)
	{
		push[k] = (gfloat) (self->way[k] * pull * self->spec.falls);
		back[k] = -push[k];
		at[k] = (gfloat) self->ends[0][k];
		other[k] = (gfloat) self->ends[1][k];
	}
	lrg_solver_body_apply_impulse (a, push, at);
	lrg_solver_body_apply_impulse (b, back, other);
}

static void
lrg_tow_line_setup (LrgPhysicsConstraint *constraint,
                    LrgSolverBody        *a,
                    LrgSolverBody        *b,
                    gfloat                dt)
{
	LrgTowLine   *self = LRG_TOW_LINE (constraint);
	const gdouble falls = self->spec.falls;
	gdouble       size, over, k, light, c, hard;
	gfloat        at[3], other[3], way[3];
	guint         m;

	self->acts = FALSE;
	if (self->snapped || self->let_go || !(dt > 0.0f))
		return;
	find_end (self, 0, a, self->ends[0]);
	find_end (self, 1, b, self->ends[1]);
	size = find_way (self);
	k = self->stiffness = find_stiffness (self);
	over = falls * size - self->length;
	self->cap = self->spec.strength;

	/* the brake of a drum slips until it holds again */
	if (self->holds > 0.0 && over > self->holds / k)
	{
		self->length = MIN (self->length + over - self->holds / k, MAX (self->most, self->length));
		over = falls * size - self->length;
	}
	if (self->holds > 0.0 && self->length < self->most)
		self->cap = MIN (self->cap, self->holds);
	/* and so does an anchor, which comes towards the rope */
	if (self->anchor != NULL)
	{
		const gdouble rise = -lrg_det_asin (CLAMP (self->way[1], -1.0, 1.0));
		gdouble       bears = lrg_tow_anchor_get_strength (self->anchor, rise) / falls;

		if (over > 0.0 && over * k > bears)
		{
			const gdouble way_out = MIN ((over - bears / k) / falls, size);
			const gdouble tension = self->tension, energy = lrg_tow_line_get_energy (self);

			for (m = 0; m < 3; m++)
				self->place[1][m] -= self->way[m] * way_out;
			if (lrg_tow_anchor_drag (self->anchor, way_out))
			{
				self->let_go = TRUE;
				self->tension = self->stretched = 0.0;
				lose_hold (self, SIGNAL_TORN_OUT, tension, energy);
				return;
			}
			memcpy (self->ends[1], self->place[1], sizeof self->ends[1]);
			size = find_way (self);
			over = falls * size - self->length;
			bears = lrg_tow_anchor_get_strength (self->anchor, rise) / falls;
		}
		self->cap = MIN (self->cap, bears);
	}

	for (m = 0; m < 3; m++)
	{
		at[m] = (gfloat) self->ends[0][m];
		other[m] = (gfloat) self->ends[1][m];
		way[m] = (gfloat) self->way[m];
	}
	light = falls * falls * ((gdouble) lrg_solver_body_get_effective_mass_inv (a, at, way) + (gdouble) lrg_solver_body_get_effective_mass_inv (b, other, way));
	if (!(light > 0.0))
		return;
	/* a rope that is still loose is a spring that begins later in the step */
	c = over > 0.0 || self->spec.kind == LRG_TOW_LINE_KIND_BAR ? 2.0 * self->spec.damping * sqrt (k / light) : 0.0;
	hard = k * dt + c;
	self->over = over;
	self->hard = hard;
	self->bias = self->reel + k * over / hard;
	self->soft = (self->slope + 1.0 / hard) / dt;
	self->mass = 1.0 / (light + self->soft);
	self->cap *= dt;
	self->acts = TRUE;
}

static void
lrg_tow_line_warm_start (LrgPhysicsConstraint *constraint,
                         LrgSolverBody        *a,
                         LrgSolverBody        *b,
                         gfloat                ratio)
{
	LrgTowLine *self = LRG_TOW_LINE (constraint);

	if (!self->acts)
		return;
	self->pull = CLAMP (self->pull * ratio, -self->cap, self->cap);
	push_ends (self, a, b, self->pull);
}

static gboolean
lrg_tow_line_solve_velocity (LrgPhysicsConstraint *constraint,
                             LrgSolverBody        *a,
                             LrgSolverBody        *b,
                             gfloat                dt)
{
	LrgTowLine *self = LRG_TOW_LINE (constraint);
	gfloat      at[3], other[3], speed[3], goes[3];
	gdouble     parts = 0.0, next, more;
	guint       k;

	(void) dt;
	if (!self->acts)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		at[k] = (gfloat) self->ends[0][k];
		other[k] = (gfloat) self->ends[1][k];
	}
	lrg_solver_body_get_point_velocity (a, at, speed);
	lrg_solver_body_get_point_velocity (b, other, goes);
	for (k = 0; k < 3; k++)
		parts += self->way[k] * ((gdouble) goes[k] - (gdouble) speed[k]);
	parts *= self->spec.falls;
	next = self->pull + self->mass * (parts + self->bias - self->soft * self->pull);
	next = CLAMP (next, self->spec.kind == LRG_TOW_LINE_KIND_BAR ? -self->cap : 0.0, self->cap);
	more = next - self->pull;
	self->pull = next;
	push_ends (self, a, b, more);
	return fabs (more) > 1e-9 * self->cap;
}

static void
lrg_tow_line_post_solve (LrgPhysicsConstraint *constraint,
                         LrgSolverBody        *a,
                         LrgSolverBody        *b,
                         gfloat                dt)
{
	LrgTowLine *self = LRG_TOW_LINE (constraint);
	gdouble     goes;

	(void) a;
	(void) b;
	if (!self->acts || !(dt > 0.0f))
	{
		self->reeled = 0.0;
		return;
	}
	self->tension = self->pull / dt;
	/* the damper has a part of the pull, but nothing is kept in it */
	self->stretched = self->over + dt * (self->tension - self->stiffness * self->over) / self->hard;
	if (self->stretched < 0.0 && self->spec.kind != LRG_TOW_LINE_KIND_BAR)
		self->stretched = 0.0;
	/* a drum that pulls does not run backward by its motor */
	goes = self->reel > 0.0 ? MAX (self->reel - self->slope * self->tension, 0.0) : self->reel;
	if (goes != 0.0)
	{
		const gdouble was = self->length;

		self->length = goes > 0.0 ? MAX (was - goes * dt, MIN (self->least, was)) : MIN (was - goes * dt, MAX (self->most, was));
		goes = (was - self->length) / dt;
	}
	self->reeled = goes;
	/* the row was cut off at what it bears; an anchor that bears less gives first */
	if (fabs (self->tension) >= self->spec.strength * (1.0 - 1e-6))
	{
		const gdouble tension = self->tension, energy = lrg_tow_line_get_energy (self);

		self->snapped = TRUE;
		self->tension = self->stretched = 0.0;
		lose_hold (self, SIGNAL_SNAPPED, tension, energy);
	}
}

static void
lrg_tow_line_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	LRG_TOW_LINE (constraint)->pull = 0.0;
}

/* ==== the object ==== */

static void
lrg_tow_line_dispose (GObject *object)
{
	g_clear_object (&LRG_TOW_LINE (object)->anchor);
	G_OBJECT_CLASS (lrg_tow_line_parent_class)->dispose (object);
}

static void
lrg_tow_line_class_init (LrgTowLineClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	G_OBJECT_CLASS (klass)->dispose = lrg_tow_line_dispose;
	constraint_class->setup = lrg_tow_line_setup;
	constraint_class->warm_start = lrg_tow_line_warm_start;
	constraint_class->solve_velocity = lrg_tow_line_solve_velocity;
	constraint_class->post_solve = lrg_tow_line_post_solve;
	constraint_class->reset_warm_start = lrg_tow_line_reset_warm_start;

	/**
	 * LrgTowLine::snapped:
	 * @self: the rope
	 * @tension: N that it broke at
	 * @energy: J that were in it, and that its ends whip back with
	 *
	 * It broke.  Said from within a step of the world: take nothing out of that here.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                        G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
	/**
	 * LrgTowLine::torn-out:
	 * @self: the rope
	 * @tension: N that it pulled with in the step before
	 * @energy: J that were in it
	 *
	 * Its anchor came out of the ground.  Said from within a step of the world, too.
	 *
	 * Since: 0.49
	 */
	signals[SIGNAL_TORN_OUT] = g_signal_new ("torn-out", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL,
	                                         G_TYPE_NONE, 2, G_TYPE_DOUBLE, G_TYPE_DOUBLE);
}

static void
lrg_tow_line_init (LrgTowLine *self)
{
	lrg_tow_line_spec_init (&self->spec, LRG_TOW_LINE_KIND_STRAP, 5.0);
	self->length = 5.0;
	self->least = SHORTEST;
	self->most = LONGEST;
}

static gboolean
is_place (const gfloat *place)
{
	return isfinite (place[0]) && isfinite (place[1]) && isfinite (place[2]);
}

LrgTowLine *
lrg_tow_line_new (const LrgTowLineSpec  *spec,
                  guint                  body,
                  const gfloat          *place,
                  guint                  other,
                  const gfloat          *other_place,
                  GError               **error)
{
	LrgTowLine *self;
	guint       k;

	g_return_val_if_fail (spec != NULL, NULL);
	g_return_val_if_fail (place != NULL && other_place != NULL, NULL);

	if (!lrg_tow_line_spec_check (spec, error))
		return NULL;
	if (body == other || !is_place (place) || !is_place (other_place))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_BODY, "A rope goes from one body to another, or to a place in the world");
		return NULL;
	}
	self = g_object_new (LRG_TYPE_TOW_LINE, NULL);
	(void) lrg_physics_constraint_set_bodies (LRG_PHYSICS_CONSTRAINT (self), body, other);
	self->spec = *spec;
	self->length = spec->length;
	for (k = 0; k < 3; k++)
	{
		self->place[0][k] = place[k];
		self->place[1][k] = other_place[k];
	}
	return self;
}

void
lrg_tow_line_get_spec (LrgTowLine     *self,
                       LrgTowLineSpec *out)
{
	g_return_if_fail (LRG_IS_TOW_LINE (self));
	g_return_if_fail (out != NULL);

	*out = self->spec;
}

gboolean
lrg_tow_line_set_anchor (LrgTowLine   *self,
                         LrgTowAnchor *anchor)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE (self), FALSE);
	g_return_val_if_fail (anchor == NULL || LRG_IS_TOW_ANCHOR (anchor), FALSE);

	if (lrg_physics_constraint_get_body_b (LRG_PHYSICS_CONSTRAINT (self)) != LRG_DYNAMICS_WORLD_BODY)
		return FALSE;
	g_set_object (&self->anchor, anchor);
	return TRUE;
}

LrgTowAnchor *
lrg_tow_line_get_anchor (LrgTowLine *self)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE (self), NULL);

	return self->anchor;
}

void
lrg_tow_line_set_length (LrgTowLine *self,
                         gdouble     length)
{
	g_return_if_fail (LRG_IS_TOW_LINE (self));
	g_return_if_fail (isfinite (length));

	self->length = CLAMP (length, SHORTEST, LONGEST);
}

gdouble
lrg_tow_line_get_length (LrgTowLine *self)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE (self), 0.0);

	return self->length;
}

/* its ends as the bodies are now */
static gboolean
look_for_ends (LrgTowLine        *self,
               LrgDynamicsWorld  *world,
               GError           **error)
{
	LrgPhysicsConstraint *constraint = LRG_PHYSICS_CONSTRAINT (self);
	guint                 k;

	for (k = 0; k < 2; k++)
	{
		const guint   id = k == 0 ? lrg_physics_constraint_get_body_a (constraint) : lrg_physics_constraint_get_body_b (constraint);
		LrgSolverBody body;

		if (id != LRG_DYNAMICS_WORLD_BODY && !lrg_dynamics_world_get_solver_body (world, id, &body, NULL))
		{
			g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_BODY, "There is no body %u at the end of a rope", id);
			return FALSE;
		}
		find_end (self, k, &body, self->ends[k]);
	}
	return TRUE;
}

gboolean
lrg_tow_line_tighten (LrgTowLine        *self,
                      LrgDynamicsWorld  *world,
                      gdouble            tension,
                      GError           **error)
{
	gdouble apart;

	g_return_val_if_fail (LRG_IS_TOW_LINE (self), FALSE);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), FALSE);

	if (!(tension >= 0.0 && tension < self->spec.strength))
	{
		g_set_error (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_VALUE, "A rope that breaks at %.0f N cannot be tightened to %g", self->spec.strength, tension);
		return FALSE;
	}
	if (!look_for_ends (self, world, error))
		return FALSE;
	apart = self->spec.falls * find_way (self);
	/* it is stretched by tension * stretch * length / strength */
	self->length = apart / (1.0 + tension * self->spec.stretch / self->spec.strength);
	/* a very short one is as stiff as half a metre is */
	if (self->length < 0.5)
		self->length = apart - tension * self->spec.stretch * 0.5 / self->spec.strength;
	self->length = CLAMP (self->length, SHORTEST, LONGEST);
	self->tension = tension;
	self->stretched = tension / find_stiffness (self);
	return TRUE;
}

gdouble
lrg_tow_line_get_tension (LrgTowLine *self)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE (self), 0.0);

	return self->tension;
}

gdouble
lrg_tow_line_get_energy (LrgTowLine *self)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE (self), 0.0);

	return 0.5 * find_stiffness (self) * self->stretched * self->stretched;
}

void
lrg_tow_line_get_ends (LrgTowLine *self,
                       gfloat     *end,
                       gfloat     *other)
{
	guint k;

	g_return_if_fail (LRG_IS_TOW_LINE (self));
	g_return_if_fail (end != NULL && other != NULL);

	for (k = 0; k < 3; k++)
	{
		end[k] = (gfloat) self->ends[0][k];
		other[k] = (gfloat) self->ends[1][k];
	}
}

gboolean
lrg_tow_line_is_snapped (LrgTowLine *self)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE (self), FALSE);

	return self->snapped;
}

gboolean
lrg_tow_line_is_loose (LrgTowLine *self)
{
	g_return_val_if_fail (LRG_IS_TOW_LINE (self), FALSE);

	return self->snapped || self->let_go;
}

void
lrg_tow_line_mend (LrgTowLine *self)
{
	g_return_if_fail (LRG_IS_TOW_LINE (self));

	self->snapped = self->let_go = FALSE;
	self->pull = self->tension = self->stretched = 0.0;
	lrg_physics_constraint_set_enabled (LRG_PHYSICS_CONSTRAINT (self), TRUE);
}

void
_lrg_tow_line_reel (LrgTowLine *self,
                    gdouble     speed,
                    gdouble     slope,
                    gdouble     least,
                    gdouble     most,
                    gdouble     holds)
{
	self->reel = speed;
	self->slope = slope;
	self->least = MAX (least, SHORTEST);
	self->most = MIN (most, LONGEST);
	self->holds = holds;
}

gdouble
_lrg_tow_line_get_reeled (LrgTowLine *self)
{
	return self->reeled;
}

/* ==== state ==== */

static const gchar *
lrg_tow_line_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "tow-line";
}

static void
lrg_tow_line_save_state (LrgSimStateful *stateful,
                         LrgStateBuffer *buffer)
{
	LrgTowLine *self = LRG_TOW_LINE (stateful);
	guint       k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_uint32 (buffer, (self->snapped ? 1u : 0u) | (self->let_go ? 2u : 0u) | (self->anchor != NULL ? 4u : 0u));
	lrg_state_buffer_write_double (buffer, self->length);
	lrg_state_buffer_write_double (buffer, self->pull);
	lrg_state_buffer_write_double (buffer, self->tension);
	lrg_state_buffer_write_double (buffer, self->reeled);
	lrg_state_buffer_write_double (buffer, self->stretched);
	/* an anchor is dragged */
	for (k = 0; k < 3; k++)
		lrg_state_buffer_write_double (buffer, self->place[1][k]);
	if (self->anchor != NULL)
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->anchor), buffer);
}

static gboolean
lrg_tow_line_load_state (LrgSimStateful  *stateful,
                         LrgStateBuffer  *buffer,
                         GError         **error)
{
	LrgTowLine   *self = LRG_TOW_LINE (stateful);
	const guint32 version = lrg_state_buffer_read_uint32 (buffer);
	const guint32 bits = lrg_state_buffer_read_uint32 (buffer);
	const gdouble most = 1e9;
	gdouble       is[8];
	guint         k;

	for (k = 0; k < G_N_ELEMENTS (is); k++)
		is[k] = lrg_state_buffer_read_double (buffer);
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (version != STATE_VERSION || (bits & ~7u) != 0 || ((bits & 4u) != 0) != (self->anchor != NULL) || !(is[0] >= SHORTEST && is[0] <= LONGEST) ||
	    !(fabs (is[1]) <= most) || !(fabs (is[2]) <= most) || !(fabs (is[3]) <= 1e6) || !(fabs (is[4]) <= 1e6) || !(fabs (is[5]) <= 1e7) ||
	    !(fabs (is[6]) <= 1e7) || !(fabs (is[7]) <= 1e7) ||
	    ((bits & 3u) != 0 && is[1] != 0.0))
	{
		g_set_error_literal (error, LRG_TOWING_ERROR, LRG_TOWING_ERROR_STATE, "This is not the state of this rope");
		return FALSE;
	}
	if (self->anchor != NULL && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->anchor), buffer, error))
		return FALSE;
	self->snapped = (bits & 1u) != 0;
	self->let_go = (bits & 2u) != 0;
	self->length = is[0];
	self->pull = is[1];
	self->tension = is[2];
	self->reeled = is[3];
	self->stretched = is[4];
	for (k = 0; k < 3; k++)
		self->place[1][k] = is[5 + k];
	lrg_physics_constraint_set_enabled (LRG_PHYSICS_CONSTRAINT (self), !self->snapped && !self->let_go);
	/* one that is new to its world would forget what it pulled with */
	(void) lrg_dyn_constraint_take_dirty (LRG_PHYSICS_CONSTRAINT (self));
	return TRUE;
}

static void
lrg_tow_line_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_tow_line_get_state_id;
	iface->save_state = lrg_tow_line_save_state;
	iface->load_state = lrg_tow_line_load_state;
}
