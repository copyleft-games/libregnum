/* lrg-filling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The balance point c of a filling with a level surface lies, for each direction d
 * of down, on a surface c (d) whose normal is d itself: that is what naval
 * architects know of the centre of buoyancy, and by a turn of d it moves by the
 * second moments of the liquid's surface by its volume (metacentric radius).  So the
 * filling is a mass m that slides on that surface: along d it is held, across it
 * is free.
 *
 * A liquid moves more than its balance point: what flows round has energy but no
 * momentum.  With k times the inertia for its motion against the body, of which only
 * m is seen from outside, it swings at w^2 = g V / (I k), and k is chosen so that
 * this is that of the first standing wave, w^2 = g q tanh (q h), q = pi / L (Lamb,
 * Hydrodynamics, 257; L from I = A L^2 / 12, h = V / A).  This also gives the mass
 * that swings and that which seems fast, m / k and m (1 - 1 / k), of the mechanical
 * models of tanks (Abramson, NASA SP-106).
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-filling.h"
#include "../core/lrg-detmath-private.h"
#include "lrg-filling-private.h"
#include "lrg-weight-private.h"
#include "lrg-weight-settings-private.h"
#include "../physics/lrg-dynamics-private.h"

struct _LrgFilling
{
	LrgPhysicsConstraint  parent_instance;

	LrgWeight            *weight;       /* owned: a world may keep this for longer than the link */
	LrgDynamicsWorld     *world;        /* not owned: it owns this */
	guint                 part;
	LrgWeightFilling      kind;
	gdouble               grip;         /* loose: tan of its angle of rest */
	gdouble               heavier;      /* times as heavy as its material says */
	gdouble               damping;      /* times that of smooth walls */
	gdouble               thickness;    /* m2/s, viscosity by density */
	gdouble               across;       /* m, radius of a round surface as large */
	gdouble               deep;         /* m */
	gdouble               pace;         /* times as fast as in nature, not above 1 */

	/* in the coordinates of the thing */
	gdouble               down[3];
	gdouble               height;
	gdouble               center[3];
	gdouble               axes[2][3];
	gdouble               lever[3];     /* aa, bb, ab: how far it goes by radian, m */
	gdouble               extra[2];     /* k - 1 along the axes */
	gdouble               swing;        /* w^2 / g of the slower way, 1/m */
	gdouble               mass;
	gdouble               told;         /* the mass its body was last woken for */

	gfloat                velocity[3];  /* of it in the world */
	gfloat                flow[2];      /* against the body, along the axes */
	gboolean              started;

	/* of a substep */
	gfloat                arm[3];
	gfloat                rows[3][3];   /* the axes and down in the world */
	gfloat                k_inv[9];     /* of the three rows together */
	gfloat                soft[2];
	gfloat                impulse[3];
};

G_DEFINE_FINAL_TYPE (LrgFilling, lrg_filling, LRG_TYPE_PHYSICS_CONSTRAINT)

static gdouble
level_tanh (gdouble x)
{
	const gdouble e = lrg_det_exp (-2.0 * MIN (x, 50.0));

	return (1.0 - e) / (1.0 + e);
}

/* tells the world what hangs in the body and where */
static void
ride (LrgFilling *self,
      guint       body,
      gdouble     mass)
{
	const gfloat place[3] = { (gfloat) self->center[0], (gfloat) self->center[1], (gfloat) self->center[2] };

	lrg_dyn_world_set_riding (self->world, body, (guint64) (guintptr) self, (gfloat) mass, place);
}

/* looks where it lies for @down; FALSE when there is nothing */
static gboolean
look (LrgFilling *self)
{
	LrgMass   mass;
	WeightCut cut;
	gdouble   volume;
	guint     k;

	if (!_lrg_weight_settle (self->weight, self->part, self->down, &self->height, &mass, &cut))
	{
		self->mass = 0.0;
		return FALSE;
	}
	volume = cut.inside.m;
	self->mass = mass.mass * self->heavier;
	memcpy (self->center, mass.center, sizeof self->center);
	memcpy (self->axes, cut.axes, sizeof self->axes);
	{
		/* nothing is so narrow that it does not move at all */
		const gdouble least = 1e-3 * lrg_det_cbrt (volume);

		self->lever[0] = MAX (cut.second[0] / volume, least);
		self->lever[1] = MAX (cut.second[1] / volume, least);
		self->lever[2] = CLAMP (cut.second[2] / volume, -0.99 * sqrt (self->lever[0] * self->lever[1]), 0.99 * sqrt (self->lever[0] * self->lever[1]));
	}
	self->across = sqrt (MAX (cut.area, 1e-12) / G_PI);
	self->deep = volume / MAX (cut.area, 1e-12);
	self->swing = INFINITY;
	for (k = 0; k < 2; k++)
	{
		const gdouble area = MAX (cut.area, 1e-12);
		const gdouble q = G_PI / sqrt (12.0 * self->lever[k] * volume / area);
		const gdouble wave = q * level_tanh (q * volume / area) * self->pace * self->pace;

		self->extra[k] = self->kind == LRG_WEIGHT_FILLING_LIQUID ? MAX (1.0 / (self->lever[k] * wave) - 1.0, 0.0) : 0.0;
		self->swing = MIN (self->swing, wave);
	}
	return TRUE;
}

static void
lrg_filling_setup (LrgPhysicsConstraint *constraint,
                   LrgSolverBody        *a,
                   LrgSolverBody        *b,
                   gfloat                dt)
{
	LrgFilling    *self = LRG_FILLING (constraint);
	LrgDynBodyView view;
	gfloat         gravity[3] = { 0.0f, 0.0f, 0.0f };
	gfloat         local[3];
	gfloat         body[3];
	gfloat         m[9];
	guint          i;
	guint          k;

	(void) b;
	if (!(self->mass > 0.0))
		return;
	if (lrg_dyn_world_view_body (self->world, a->id, &view))
		memcpy (gravity, view.gravity, sizeof gravity);
	for (k = 0; k < 3; k++)
		local[k] = (gfloat) self->center[k] - a->com_local[k];
	lrg_solver_body_rotate_to_world (a, local, self->arm);
	for (i = 0; i < 3; i++)
	{
		for (k = 0; k < 3; k++)
			local[k] = (gfloat) (i < 2 ? self->axes[i][k] : self->down[k]);
		lrg_solver_body_rotate_to_world (a, local, self->rows[i]);
	}
	if (!self->started)
	{
		/* it was at rest in the body */
		gfloat at[3];

		for (k = 0; k < 3; k++)
			at[k] = a->position[k] + self->arm[k];
		lrg_solver_body_get_point_velocity (a, at, body);
		for (k = 0; k < 3; k++)
			self->velocity[k] = body[k] - gravity[k] * dt;
		self->started = TRUE;
	}
	for (k = 0; k < 3; k++)
		self->velocity[k] += gravity[k] * dt;

	/* how much each push moves them against each other: both bodies, and across also
	 * what flows inside */
	for (i = 0; i < 3; i++)
	{
		gfloat turn[3];
		gfloat spin[3];
		gfloat moved[3];

		turn[0] = self->arm[1] * self->rows[i][2] - self->arm[2] * self->rows[i][1];
		turn[1] = self->arm[2] * self->rows[i][0] - self->arm[0] * self->rows[i][2];
		turn[2] = self->arm[0] * self->rows[i][1] - self->arm[1] * self->rows[i][0];
		lrg_solver_body_mul_inv_inertia (a, turn, spin);
		moved[0] = spin[1] * self->arm[2] - spin[2] * self->arm[1];
		moved[1] = spin[2] * self->arm[0] - spin[0] * self->arm[2];
		moved[2] = spin[0] * self->arm[1] - spin[1] * self->arm[0];
		for (k = 0; k < 3; k++)
			m[3 * i + k] = (a->inv_mass > 0.0f ? moved[0] * self->rows[k][0] + moved[1] * self->rows[k][1] + moved[2] * self->rows[k][2] : 0.0f) +
			               (i == k ? a->inv_mass + (gfloat) (1.0 / self->mass) : 0.0f);
	}
	for (i = 0; i < 2; i++)
	{
		self->soft[i] = 0.0f;
		if (self->kind == LRG_WEIGHT_FILLING_LIQUID)
		{
			self->soft[i] = (gfloat) (1.0 / (MAX (self->extra[i], 1e-3) * self->mass));
			m[4 * i] += self->soft[i];
		}
	}
	if (!lrg_dyn_mat3_invert (m, self->k_inv))
		memset (self->k_inv, 0, sizeof self->k_inv);
}

/* the filling gets +@impulse along the rows, the body the opposite */
static void
push (LrgFilling    *self,
      LrgSolverBody *a,
      const gfloat  *impulse)
{
	gfloat world[3];
	gfloat at[3];
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		world[k] = 0.0f;
		for (i = 0; i < 3; i++)
			world[k] += impulse[i] * self->rows[i][k];
		at[k] = a->position[k] + self->arm[k];
	}
	for (k = 0; k < 3; k++)
	{
		self->velocity[k] += (gfloat) (world[k] / self->mass);
		world[k] = -world[k];
	}
	lrg_solver_body_apply_impulse (a, world, at);
	for (i = 0; i < 2; i++)
		self->flow[i] -= impulse[i] * self->soft[i];
}

static void
lrg_filling_warm_start (LrgPhysicsConstraint *constraint,
                        LrgSolverBody        *a,
                        LrgSolverBody        *b,
                        gfloat                ratio)
{
	LrgFilling *self = LRG_FILLING (constraint);
	guint       i;

	(void) b;
	if (!(self->mass > 0.0))
		return;
	for (i = 0; i < 3; i++)
		self->impulse[i] *= ratio;
	push (self, a, self->impulse);
}

static gboolean
lrg_filling_solve_velocity (LrgPhysicsConstraint *constraint,
                            LrgSolverBody        *a,
                            LrgSolverBody        *b,
                            gfloat                dt)
{
	LrgFilling *self = LRG_FILLING (constraint);
	gfloat      body[3];
	gfloat      at[3];
	gfloat      miss[3];
	gfloat      by[3];
	guint       i;
	guint       k;

	(void) b;
	(void) dt;
	if (!(self->mass > 0.0))
		return FALSE;
	for (k = 0; k < 3; k++)
		at[k] = a->position[k] + self->arm[k];
	lrg_solver_body_get_point_velocity (a, at, body);
	for (i = 0; i < 3; i++)
	{
		miss[i] = 0.0f;
		for (k = 0; k < 3; k++)
			miss[i] += (self->velocity[k] - body[k]) * self->rows[i][k];
		if (i < 2 && self->kind == LRG_WEIGHT_FILLING_LIQUID)
			miss[i] -= self->flow[i];
	}
	for (i = 0; i < 3; i++)
		by[i] = -(self->k_inv[i] * miss[0] + self->k_inv[3 + i] * miss[1] + self->k_inv[6 + i] * miss[2]);
	if (self->kind == LRG_WEIGHT_FILLING_LOOSE)
	{
		/* it holds by friction, as far as it presses on what is below */
		const gfloat most = (gfloat) self->grip * MAX (-(self->impulse[2] + by[2]), 0.0f);
		gfloat       u = self->impulse[0] + by[0];
		gfloat       v = self->impulse[1] + by[1];
		const gfloat size = sqrtf (u * u + v * v);

		if (size > most)
		{
			u *= most / size;
			v *= most / size;
		}
		by[0] = u - self->impulse[0];
		by[1] = v - self->impulse[1];
	}
	for (i = 0; i < 3; i++)
		self->impulse[i] += by[i];
	push (self, a, by);
	return TRUE;
}

/* The share of the critical damping: the logarithmic decrement by 2 pi.  Round tanks:
 * 5.23 nu^(1/2) R^(-3/4) g^(-1/4) (1 + 2 (1 - h / R) / sinh (3.68 h / R)), NASA TN D-1367;
 * others are taken for round ones with as large a surface. */
static gdouble
wall_damping (const LrgFilling *self,
              gdouble           g)
{
	const gdouble by = self->deep / self->across;
	const gdouble x = lrg_det_exp (MIN (3.68 * by, 50.0));
	const gdouble depth = by < 1.0 ? 1.0 + 2.0 * (1.0 - by) * 2.0 / (x - 1.0 / x) : 1.0;

	if (!(g > 0.0))
		return 0.0;
	return MIN (self->damping * 5.23 / (2.0 * G_PI) * sqrt (self->thickness) / (sqrt (self->across) * sqrt (sqrt (self->across)) * sqrt (sqrt (g))) * depth, 1.0);
}

static void
lrg_filling_post_solve (LrgPhysicsConstraint *constraint,
                        LrgSolverBody        *a,
                        LrgSolverBody        *b,
                        gfloat                dt)
{
	LrgFilling   *self = LRG_FILLING (constraint);
	const gdouble whole = self->lever[0] * self->lever[1] - self->lever[2] * self->lever[2];
	gfloat        at[3];
	gfloat        body[3];
	gdouble       u;
	gdouble       v;
	gdouble       turn[2];
	gdouble       size;
	gdouble       n = 0.0;
	guint         i;
	guint         k;

	(void) b;
	if (!(self->mass > 0.0))
		return;
	for (k = 0; k < 3; k++)
		at[k] = a->position[k] + self->arm[k];
	lrg_solver_body_get_point_velocity (a, at, body);
	/* how it moved against the body */
	for (i = 0; i < 2; i++)
	{
		self->flow[i] = 0.0f;
		for (k = 0; k < 3; k++)
			self->flow[i] += (self->velocity[k] - body[k]) * self->rows[i][k];
	}
	/* a tank does not go to sleep with a wave in it */
	if (self->flow[0] * self->flow[0] + self->flow[1] * self->flow[1] > 1e-6f)
		lrg_dynamics_world_wake_body (self->world, a->id, NULL);
	u = self->flow[0] * dt;
	v = self->flow[1] * dt;
	if (u * u + v * v < 1e-18 * self->lever[0] * self->lever[0])
		return;
	turn[0] = (self->lever[1] * u - self->lever[2] * v) / whole;
	turn[1] = (self->lever[0] * v - self->lever[2] * u) / whole;
	size = sqrt (turn[0] * turn[0] + turn[1] * turn[1]);
	if (!isfinite (size))
		return;
	if (size > 0.3)
	{
		turn[0] *= 0.3 / size;
		turn[1] *= 0.3 / size;
	}
	{
		gdouble way[3];
		gdouble pushed[3];
		gdouble along[2] = { 0.0, 0.0 };
		gdouble held[3] = { 0.0, 0.0, 0.0 };

		for (k = 0; k < 3; k++)
		{
			way[k] = self->flow[0] * self->axes[0][k] + self->flow[1] * self->axes[1][k];
			pushed[k] = self->impulse[0] * self->axes[0][k] + self->impulse[1] * self->axes[1][k] + self->impulse[2] * self->down[k];
		}
		for (k = 0; k < 3; k++)
		{
			self->down[k] += turn[0] * self->axes[0][k] + turn[1] * self->axes[1][k];
			n += self->down[k] * self->down[k];
		}
		for (k = 0; k < 3; k++)
			self->down[k] /= sqrt (n);
		look (self);
		ride (self, a->id, self->mass);
		/* the axes may lie another way now */
		for (k = 0; k < 3; k++)
		{
			for (i = 0; i < 2; i++)
			{
				along[i] += way[k] * self->axes[i][k];
				held[i] += pushed[k] * self->axes[i][k];
			}
			held[2] += pushed[k] * self->down[k];
		}
		for (k = 0; k < 3; k++)
		{
			if (k < 2)
				self->flow[k] = (gfloat) along[k];
			self->impulse[k] = (gfloat) held[k];
		}
	}
	if (self->kind == LRG_WEIGHT_FILLING_LIQUID)
	{
		/* it calms down by the friction at its walls */
		LrgDynBodyView view;

		if (lrg_dyn_world_view_body (self->world, a->id, &view))
		{
			const gdouble g = sqrt (view.gravity[0] * view.gravity[0] + view.gravity[1] * view.gravity[1] + view.gravity[2] * view.gravity[2]);
			const gdouble rate = 2.0 * wall_damping (self, g) * sqrt (g * self->swing) * dt;

			/* only what flows round is slowed here, and has to lose what all of it does */
			for (i = 0; i < 2; i++)
				if (self->extra[i] > 0.0)
					self->flow[i] *= (gfloat) lrg_det_exp (-rate * MIN ((1.0 + self->extra[i]) / self->extra[i], 100.0));
		}
	}
}

static void
lrg_filling_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	memset (LRG_FILLING (constraint)->impulse, 0, sizeof LRG_FILLING (constraint)->impulse);
}

static void
lrg_filling_finalize (GObject *object)
{
	g_clear_object (&LRG_FILLING (object)->weight);
	G_OBJECT_CLASS (lrg_filling_parent_class)->finalize (object);
}

static void
lrg_filling_class_init (LrgFillingClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	G_OBJECT_CLASS (klass)->finalize = lrg_filling_finalize;
	constraint_class->setup = lrg_filling_setup;
	constraint_class->warm_start = lrg_filling_warm_start;
	constraint_class->solve_velocity = lrg_filling_solve_velocity;
	constraint_class->post_solve = lrg_filling_post_solve;
	constraint_class->reset_warm_start = lrg_filling_reset_warm_start;
}

static void
lrg_filling_init (LrgFilling *self)
{
	self->height = NAN;
	self->heavier = 1.0;
	self->damping = 1.0;
	self->thickness = 1.0e-6;
	self->pace = 1.0;
	self->part = LRG_WEIGHT_NO_PART;
}

void
lrg_filling_get_center (LrgFilling *self,
                        gfloat     *out)
{
	guint k;

	g_return_if_fail (LRG_IS_FILLING (self) && out != NULL);
	for (k = 0; k < 3; k++)
		out[k] = (gfloat) self->center[k];
}

void
lrg_filling_get_velocity (LrgFilling *self,
                          gfloat     *out)
{
	g_return_if_fail (LRG_IS_FILLING (self) && out != NULL);
	memcpy (out, self->velocity, sizeof self->velocity);
}

gdouble
lrg_filling_get_mass (LrgFilling *self)
{
	g_return_val_if_fail (LRG_IS_FILLING (self), 0.0);
	return self->mass;
}

gdouble
lrg_filling_get_frequency (LrgFilling *self,
                           gdouble     gravity)
{
	g_return_val_if_fail (LRG_IS_FILLING (self), 0.0);
	if (self->kind != LRG_WEIGHT_FILLING_LIQUID || !(gravity > 0.0) || !(self->mass > 0.0) || !isfinite (self->swing))
		return 0.0;
	return sqrt (gravity * self->swing) / (2.0 * G_PI);
}

/* ==========================================================================
 * LrgWeightLink
 * ========================================================================== */

struct _LrgWeightLink
{
	GObject           parent_instance;

	LrgWeight        *weight;
	LrgDynamicsWorld *world;       /* weak */
	guint             body;
	GPtrArray        *fillings;
	guint             version;
	LrgWeightSettings *settings;   /* or NULL */
	gboolean          moves;
	gdouble           total;       /* kg it weighs whatever it is of; 0: not said */
	LrgMass           applied;     /* what the world has, without what moves */
};

G_DEFINE_FINAL_TYPE (LrgWeightLink, lrg_weight_link, G_TYPE_OBJECT)

static void
drop_filling (LrgWeightLink *self,
              guint          index)
{
	if (self->world != NULL)
	{
		ride (g_ptr_array_index (self->fillings, index), self->body, 0.0);
		lrg_dynamics_world_remove_constraint (self->world, g_ptr_array_index (self->fillings, index));
		/* within a step a world keeps it: then it is the filling of nothing */
		((LrgFilling *) g_ptr_array_index (self->fillings, index))->part = LRG_WEIGHT_NO_PART;
		((LrgFilling *) g_ptr_array_index (self->fillings, index))->mass = 0.0;
	}
	g_ptr_array_remove_index (self->fillings, index);
}

static void
lrg_weight_link_dispose (GObject *object)
{
	LrgWeightLink *self = LRG_WEIGHT_LINK (object);

	while (self->fillings->len > 0)
		drop_filling (self, self->fillings->len - 1u);
	if (self->world != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->world), (gpointer *) &self->world);
	self->world = NULL;
	g_clear_object (&self->weight);
	g_clear_object (&self->settings);
	G_OBJECT_CLASS (lrg_weight_link_parent_class)->dispose (object);
}

static void
lrg_weight_link_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_WEIGHT_LINK (object)->fillings);
	G_OBJECT_CLASS (lrg_weight_link_parent_class)->finalize (object);
}

static void
lrg_weight_link_class_init (LrgWeightLinkClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = lrg_weight_link_dispose;
	G_OBJECT_CLASS (klass)->finalize = lrg_weight_link_finalize;
}

static void
lrg_weight_link_init (LrgWeightLink *self)
{
	self->fillings = g_ptr_array_new_with_free_func (g_object_unref);
	self->moves = TRUE;
}

LrgWeightLink *
lrg_weight_link_new (LrgWeight        *weight,
                     LrgDynamicsWorld *world,
                     guint             body)
{
	return _lrg_weight_link_new_by (weight, world, body, NULL, TRUE, 0.0);
}

LrgWeightLink *
_lrg_weight_link_new_by (LrgWeight         *weight,
                         LrgDynamicsWorld  *world,
                         guint              body,
                         LrgWeightSettings *settings,
                         gboolean           moves,
                         gdouble            total)
{
	LrgWeightLink *self;

	g_return_val_if_fail (LRG_IS_WEIGHT (weight), NULL);
	g_return_val_if_fail (LRG_IS_DYNAMICS_WORLD (world), NULL);
	self = g_object_new (LRG_TYPE_WEIGHT_LINK, NULL);
	self->weight = g_object_ref (weight);
	g_set_weak_pointer (&self->world, world);
	self->body = body;
	self->settings = settings != NULL ? g_object_ref (settings) : NULL;
	self->moves = moves;
	self->total = total;
	lrg_weight_link_update (self, LRG_DYNAMICS_MASS_LEAVES, NULL);
	return self;
}

static LrgFilling *
find_filling (LrgWeightLink *self,
              guint          part,
              guint         *index)
{
	for (*index = 0; *index < self->fillings->len; (*index)++)
	{
		LrgFilling *filling = g_ptr_array_index (self->fillings, *index);

		if (filling->part == part)
			return filling;
	}
	return NULL;
}

static void
to_floats (const LrgMass *mass,
           gfloat        *center,
           gfloat        *inertia)
{
	/* a point can be turned with no effort, which no solver likes */
	const gdouble least = 1e-9 + 1e-6 * mass->mass * 1e-2 + 1e-6 * (mass->inertia[0] + mass->inertia[1] + mass->inertia[2]);
	guint         k;

	for (k = 0; k < 3; k++)
	{
		center[k] = (gfloat) mass->center[k];
		inertia[4 * k] = (gfloat) MAX (mass->inertia[k], least);
	}
	inertia[1] = inertia[3] = (gfloat) mass->inertia[3];
	inertia[2] = inertia[6] = (gfloat) mass->inertia[4];
	inertia[5] = inertia[7] = (gfloat) mass->inertia[5];
}

static gboolean
is_other (const LrgMass *a,
          const LrgMass *b,
          gdouble        room)
{
	const gdouble spin = a->inertia[0] + a->inertia[1] + a->inertia[2];
	const gdouble size = a->mass > 0.0 ? sqrt (spin / a->mass) : 0.0;
	guint         k;

	if (fabs (a->mass - b->mass) > room * a->mass)
		return TRUE;
	for (k = 0; k < 6; k++)
		if (fabs (a->inertia[k] - b->inertia[k]) > room * spin || (k < 3 && fabs (a->center[k] - b->center[k]) > room * size))
			return TRUE;
	return FALSE;
}

gboolean
lrg_weight_link_update (LrgWeightLink         *self,
                        LrgDynamicsMassChange  how,
                        const gfloat          *velocity)
{
	guint               version;
	const WeightRules  *rules;
	gdouble             heavier;
	LrgDynamicsBodyKind kind;
	LrgMass             mass;
	Moments             sum;
	gfloat              center[3];
	gfloat              inertia[9];
	gfloat              back[3] = { 0.0f, 0.0f, 0.0f };
	gdouble             returned = 0.0;
	gboolean            others = FALSE;
	guint               i;
	guint               k;

	g_return_val_if_fail (LRG_IS_WEIGHT_LINK (self), FALSE);
	version = lrg_weight_get_version (self->weight);
	rules = _lrg_weight_settings_get_rules (self->settings);
	if (version == self->version)
		return FALSE;
	if (self->world == NULL || !lrg_dynamics_world_get_body_kind (self->world, self->body, &kind, NULL) || kind != LRG_DYNAMICS_BODY_DYNAMIC)
		return FALSE;
	self->version = version;
	if (!lrg_weight_get_mass (self->weight, &mass))
		return FALSE;
	heavier = self->total > 0.0 ? self->total / mass.mass : rules->weight_scale;
	lrg_mass_scale (&mass, heavier);
	_lrg_moments_from_mass (&sum, &mass);
	for (i = 0; i < lrg_weight_get_n_parts (self->weight); i++)
	{
		LrgWeightFilling way = LRG_WEIGHT_FILLING_FIXED;
		gdouble          rest = 0.0;
		gdouble          thick = 1.0e-6;
		guint            index;
		LrgFilling      *filling = find_filling (self, i, &index);
		LrgMass          inside;
		Moments          m;

		lrg_weight_get_filling (self->weight, i, &inside);
		lrg_mass_scale (&inside, heavier);
		if (!self->moves || !_lrg_weight_part_moves (self->weight, i, &way, &rest, &thick) || !(inside.mass > 0.0) ||
		    /* there has to be something left that is a body */
		    !(sum.m - inside.mass > 1e-3 * mass.mass))
		{
			if (filling != NULL)
			{
				/* it is one with the body again and brings its momentum */
				for (k = 0; k < 3; k++)
					back[k] += (gfloat) filling->mass * filling->velocity[k];
				returned += filling->mass;
				drop_filling (self, index);
				others = TRUE;
			}
			continue;
		}
		if (filling == NULL)
		{
			filling = g_object_new (LRG_TYPE_FILLING, NULL);
			filling->weight = g_object_ref (self->weight);
			filling->world = self->world;
			filling->part = i;
			filling->kind = way;
			memcpy (filling->down, (const gdouble[3]) { 0.0, -1.0, 0.0 }, sizeof filling->down);
			lrg_physics_constraint_set_bodies (LRG_PHYSICS_CONSTRAINT (filling), self->body, G_MAXUINT);
			/* as the body lies now */
			{
				gfloat gravity[3];
				gfloat q[4];
				gfloat d[3];

				lrg_dyn_world_get_gravity (self->world, gravity);
				if (lrg_dynamics_world_get_orientation (self->world, self->body, q, NULL))
				{
					gdouble n = 0.0;

					lrg_dyn_quat_inv_rotate (q, gravity, d);
					for (k = 0; k < 3; k++)
						n += d[k] * d[k];
					for (k = 0; k < 3 && n > 0.0 && way == LRG_WEIGHT_FILLING_LIQUID; k++)
						filling->down[k] = d[k] / sqrt (n);
				}
			}
			if (!lrg_dynamics_world_add_constraint (self->world, LRG_PHYSICS_CONSTRAINT (filling), NULL, NULL))
			{
				g_object_unref (filling);
				continue;
			}
			g_ptr_array_add (self->fillings, filling);
			others = TRUE;
		}
		if (isnan (rest))
			rest = rules->rest_angle;
		filling->heavier = heavier;
		filling->damping = rules->moving_damping;
		filling->pace = rules->moving_speed;
		filling->thickness = thick;
		filling->kind = way;
		filling->grip = lrg_det_sin (MIN (rest, 89.0) * G_PI / 180.0) / lrg_det_cos (MIN (rest, 89.0) * G_PI / 180.0);
		{
			const gdouble before = filling->mass;

			look (filling);
			/* what is poured in is as fast as it came and slows the rest down */
			if (how == LRG_DYNAMICS_MASS_JOINS && velocity != NULL && filling->started && before > 0.0 && filling->mass > before)
				for (k = 0; k < 3; k++)
				{
					const gfloat by = (gfloat) ((filling->mass - before) / filling->mass) * (velocity[k] - filling->velocity[k]);
					guint        row;

					filling->velocity[k] += by;
					for (row = 0; row < 2; row++)
						filling->flow[row] += by * filling->rows[row][k];
				}
		}
		ride (filling, self->body, filling->mass);
		/* the world does not see it in the mass of the body, so what sleeps has to
		 * be told that it is fuller or emptier now */
		if (fabs (filling->mass - filling->told) > 1e-3 * filling->told)
		{
			filling->told = filling->mass;
			lrg_dynamics_world_wake_body (self->world, self->body, NULL);
		}
		/* water does not turn with its tank; gravel does */
		_lrg_moments_from_mass (&m, &inside);
		_lrg_moments_add (&sum, &m, -1.0);
		if (way == LRG_WEIGHT_FILLING_LOOSE)
		{
			LrgMass rest_mass;
			guint   c;

			_lrg_moments_to_mass (&sum, &rest_mass);
			for (c = 0; c < 6; c++)
				rest_mass.inertia[c] += inside.inertia[c];
			_lrg_moments_from_mass (&sum, &rest_mass);
		}
	}
	_lrg_moments_to_mass (&sum, &mass);
	if (!others && self->applied.mass > 0.0 && !is_other (&self->applied, &mass, rules->keep_up))
		return FALSE;
	to_floats (&mass, center, inertia);
	if (returned > 0.0)
	{
		for (k = 0; k < 3; k++)
			back[k] /= (gfloat) returned;
		how = LRG_DYNAMICS_MASS_JOINS;
		velocity = back;
	}
	if (!lrg_dynamics_world_change_mass (self->world, self->body, how, (gfloat) mass.mass, center, inertia, velocity, NULL))
		return FALSE;
	self->applied = mass;
	return TRUE;
}

void
_lrg_weight_link_forget (LrgWeightLink *self)
{
	self->version = 0;
	memset (&self->applied, 0, sizeof self->applied);
}

guint
lrg_weight_link_get_n_fillings (LrgWeightLink *self)
{
	g_return_val_if_fail (LRG_IS_WEIGHT_LINK (self), 0);
	return self->fillings->len;
}

LrgFilling *
lrg_weight_link_get_filling (LrgWeightLink *self,
                             guint          index)
{
	g_return_val_if_fail (LRG_IS_WEIGHT_LINK (self), NULL);
	return index < self->fillings->len ? g_ptr_array_index (self->fillings, index) : NULL;
}

gdouble
lrg_weight_link_get_mass (LrgWeightLink *self)
{
	gdouble mass;
	guint   i;

	g_return_val_if_fail (LRG_IS_WEIGHT_LINK (self), 0.0);
	mass = self->applied.mass;
	for (i = 0; i < self->fillings->len; i++)
		mass += lrg_filling_get_mass (g_ptr_array_index (self->fillings, i));
	return mass;
}
