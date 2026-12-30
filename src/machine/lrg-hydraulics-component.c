/* lrg-hydraulics-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A pump and its cylinders in a level.
 *
 * Oil is stiffer than a step is short.  So before each substep the circuit says what each
 * cylinder would push with and how that changes with its speed; the solver finds the speeds
 * by that, together with the joints; and after it the oil moves as the cylinders did.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../physics/lrg-body-state-private.h"
#include "../physics/lrg-contact-solver.h"
#include "../physics/lrg-dynamics.h"
#include "../physics/lrg-dynamics-private.h"
#include "../physics/lrg-joint-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-look-private.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-hydraulics-component.h"
#include "lrg-hydraulics-private.h"

#define STATE_VERSION 1u
#define BAR           1e5
#define SHAFT         150.0         /* rad/s that the pump turns with */
#define HOSE          2e-3          /* m3 between a lever and a side of its cylinder; a guess */
#define OPEN_AT       20e5          /* Pa across a lever at its most speed; a guess */
#define THROUGH       0.6           /* of a hole */
#define FROM_ENDS     0.003         /* m that it keeps off its own ends */
#define ROUNDS        64u           /* more of the solver: a push of 40 t goes round through arms of 0.2 t; with 24 a full bucket shook */
#define MOST_JOINTS   4096u
#define MOST          48u           /* cylinders of a circuit: each has two lines, a tank and a feed more */

enum
{
	PUSHES,
	HOLDS_OUT,                      /* no shorter */
	HOLDS_IN,                       /* no longer */
	N_ROWS
};

/* ==== what a cylinder does to its bodies ==== */

#define LRG_TYPE_CYLINDER_PUSH (lrg_cylinder_push_get_type ())
G_DECLARE_FINAL_TYPE (LrgCylinderPush, lrg_cylinder_push, LRG, CYLINDER_PUSH, LrgPhysicsConstraint)

struct _LrgCylinderPush
{
	LrgPhysicsConstraint parent_instance;

	gfloat               at[2][3];     /* of its ends, in their bodies */
	gdouble              limits[2];    /* m between them */
	gdouble              force;        /* N at @speed */
	gdouble              by_speed;     /* N s/m */
	gdouble              speed;

	gfloat               place[2][3];
	gfloat               way[3];
	gdouble              length;
	gdouble              inverse;
	gdouble              impulse[N_ROWS];
	gboolean             active;
};

G_DEFINE_FINAL_TYPE (LrgCylinderPush, lrg_cylinder_push, LRG_TYPE_PHYSICS_CONSTRAINT)

static void
give (LrgCylinderPush *self,
      LrgSolverBody   *a,
      LrgSolverBody   *b,
      gdouble          impulse)
{
	gfloat push[3], back[3];
	guint  k;

	for (k = 0; k < 3u; k++)
	{
		push[k] = (gfloat) (impulse * (gdouble) self->way[k]);
		back[k] = -push[k];
	}
	lrg_solver_body_apply_impulse (b, push, self->place[1]);
	lrg_solver_body_apply_impulse (a, back, self->place[0]);
}

/* m/s by which its ends part */
static gdouble
get_parting (LrgCylinderPush     *self,
             const LrgSolverBody *a,
             const LrgSolverBody *b)
{
	gfloat  v[2][3];
	gdouble parting = 0.0;
	guint   k;

	lrg_solver_body_get_point_velocity (a, self->place[0], v[0]);
	lrg_solver_body_get_point_velocity (b, self->place[1], v[1]);
	for (k = 0; k < 3u; k++)
		parting += (gdouble) (v[1][k] - v[0][k]) * (gdouble) self->way[k];
	return parting;
}

static gboolean
find_way (LrgCylinderPush     *self,
          const LrgSolverBody *a,
          const LrgSolverBody *b)
{
	gdouble sum = 0.0;
	guint   k;

	lrg_solver_body_local_to_world (a, self->at[0], self->place[0]);
	lrg_solver_body_local_to_world (b, self->at[1], self->place[1]);
	for (k = 0; k < 3u; k++)
	{
		self->way[k] = self->place[1][k] - self->place[0][k];
		sum += (gdouble) self->way[k] * (gdouble) self->way[k];
	}
	self->length = sqrt (sum);
	if (self->length < 1e-4)
		return FALSE;
	for (k = 0; k < 3u; k++)
		self->way[k] /= (gfloat) self->length;
	return TRUE;
}

static void
lrg_cylinder_push_setup (LrgPhysicsConstraint *constraint,
                         LrgSolverBody        *a,
                         LrgSolverBody        *b,
                         gfloat                dt)
{
	LrgCylinderPush *self = LRG_CYLINDER_PUSH (constraint);

	self->active = dt > 0.0f && find_way (self, a, b);
	if (!self->active)
		return;
	self->inverse = (gdouble) lrg_solver_body_get_effective_mass_inv (a, self->place[0], self->way) +
	                (gdouble) lrg_solver_body_get_effective_mass_inv (b, self->place[1], self->way);
	self->active = self->inverse > 0.0;
}

static void
lrg_cylinder_push_warm_start (LrgPhysicsConstraint *constraint,
                              LrgSolverBody        *a,
                              LrgSolverBody        *b,
                              gfloat                ratio)
{
	LrgCylinderPush *self = LRG_CYLINDER_PUSH (constraint);
	guint            i;

	for (i = 0; i < N_ROWS; i++)
		self->impulse[i] = self->active ? self->impulse[i] * (gdouble) ratio : 0.0;
	if (self->active)
		give (self, a, b, self->impulse[PUSHES] + self->impulse[HOLDS_OUT] + self->impulse[HOLDS_IN]);
}

static gboolean
lrg_cylinder_push_solve_velocity (LrgPhysicsConstraint *constraint,
                                  LrgSolverBody        *a,
                                  LrgSolverBody        *b,
                                  gfloat                dt)
{
	LrgCylinderPush *self = LRG_CYLINDER_PUSH (constraint);
	const gdouble    step = (gdouble) dt;
	const gdouble    gives = -self->by_speed * step;
	gdouble          all = 0.0;
	guint            i;

	if (!self->active)
		return FALSE;
	for (i = 0; i < N_ROWS; i++)
	{
		const gdouble parting = get_parting (self, a, b);
		gdouble       next;

		if (i == PUSHES)
			/* the impulse is (F + F' (v - v0)) dt, with v that which comes of it */
			next = self->impulse[i] + (self->force * step + gives * self->speed - gives * parting - self->impulse[i]) / (1.0 + gives * self->inverse);
		else if (i == HOLDS_OUT)
			next = MAX (self->impulse[i] - (parting - (self->limits[0] - self->length) / step) / self->inverse, 0.0);
		else
			next = MIN (self->impulse[i] - (parting - (self->limits[1] - self->length) / step) / self->inverse, 0.0);
		give (self, a, b, next - self->impulse[i]);
		all += fabs (next - self->impulse[i]);
		self->impulse[i] = next;
	}
	return all > 1e-9;
}

static void
lrg_cylinder_push_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	memset (LRG_CYLINDER_PUSH (constraint)->impulse, 0, sizeof LRG_CYLINDER_PUSH (constraint)->impulse);
}

static void
lrg_cylinder_push_class_init (LrgCylinderPushClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	constraint_class->setup = lrg_cylinder_push_setup;
	constraint_class->warm_start = lrg_cylinder_push_warm_start;
	constraint_class->solve_velocity = lrg_cylinder_push_solve_velocity;
	constraint_class->reset_warm_start = lrg_cylinder_push_reset_warm_start;
}

static void
lrg_cylinder_push_init (LrgCylinderPush *self)
{
	(void) self;
}

/* ==== the components ==== */

struct _LrgCylinderComponent
{
	LrgComponent            parent_instance;

	gchar                  *to;
	gfloat                  bore;       /* mm */
	gfloat                  rod;        /* mm */
	gfloat                  shortest;   /* m */
	gfloat                  stroke;     /* m */
	gfloat                  most_speed;
	gfloat                  friction;   /* bar */
	gfloat                  lever;
	gfloat                  leak;       /* mm2 */
	gboolean                aims;

	LrgHydraulicsComponent *owner;      /* while it is in its circuit; it lets go first */
	guint                   id;
	guint                   spool;
	guint                   hose[2];
	LrgCylinderPush        *push;
	guint                   bodies[2];
	gdouble                 was;        /* m before the substep */
	guint                   change;     /* grows when its numbers change */
	gboolean                complained;
};

struct _LrgHydraulicsComponent
{
	LrgComponent      parent_instance;

	gfloat            flow;             /* l/min */
	gfloat            pressure;         /* bar */
	gfloat            power;            /* kW */
	gfloat            tank;             /* l */
	gboolean          running;

	LrgWorld3D       *home;
	LrgDynamicsWorld *physics;
	gulong            handlers[2];
	LrgHydraulics    *circuit;
	guint             pump;
	guint             feed;
	guint             relief;
	GPtrArray        *cylinders;        /* borrowed; they are told when they leave */
	GArray           *changes;          /* guint, @change of each */
	gboolean          stale;

	gchar            *save_id;
	GBytes           *saved;
};

static void lrg_hydraulics_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_hydraulics_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgHydraulicsComponent, lrg_hydraulics_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_hydraulics_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_hydraulics_component_stateful_init))
G_DEFINE_FINAL_TYPE (LrgCylinderComponent, lrg_cylinder_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_FLOW,
	PROP_PRESSURE,
	PROP_POWER,
	PROP_TANK,
	PROP_RUNNING,
	PROP_FEED,
	PROP_LEAKED,
	N_PROPS
};

enum
{
	CYLINDER_PROP_0,
	CYLINDER_PROP_TO,
	CYLINDER_PROP_BORE,
	CYLINDER_PROP_ROD,
	CYLINDER_PROP_SHORTEST,
	CYLINDER_PROP_STROKE,
	CYLINDER_PROP_MOST_SPEED,
	CYLINDER_PROP_FRICTION,
	CYLINDER_PROP_LEVER,
	CYLINDER_PROP_LEAK,
	CYLINDER_PROP_AIMS,
	CYLINDER_PROP_LENGTH,
	CYLINDER_PROP_FORCE,
	CYLINDER_PROP_PRESSURE,
	N_CYLINDER_PROPS
};

static GParamSpec *properties[N_PROPS];
static GParamSpec *cylinder_properties[N_CYLINDER_PROPS];

/* ---- a cylinder ---- */

static LrgEntity3D *
find_other (LrgCylinderComponent *self,
            LrgWorld3D           *world)
{
	return _lrg_world3d_find_near (world, lrg_component_get_entity (LRG_COMPONENT (self)), self->to);
}

static guint
find_body (LrgEntity3D  *entity,
           LrgEntity3D **of)
{
	for (*of = entity; *of != NULL; *of = lrg_entity3d_get_parent (*of))
	{
		LrgComponent *body = lrg_entity3d_get_component (*of, LRG_TYPE_RIGID_BODY_COMPONENT);

		if (body != NULL)
			return lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
	}
	return LRG_PHYSICS_NO_BODY;
}

static void
turn (const gfloat *q,
      const gfloat *v,
      gboolean      back,
      gfloat       *out)
{
	const gfloat s = back ? -1.0f : 1.0f;
	const gfloat x = s * q[0], y = s * q[1], z = s * q[2], w = q[3];
	const gfloat t[3] = { 2.0f * (y * v[2] - z * v[1]), 2.0f * (z * v[0] - x * v[2]), 2.0f * (x * v[1] - y * v[0]) };

	out[0] = v[0] + w * t[0] + y * t[2] - z * t[1];
	out[1] = v[1] + w * t[1] + z * t[0] - x * t[2];
	out[2] = v[2] + w * t[2] + x * t[1] - y * t[0];
}

/* Where @entity sits on the body of @of */
static void
find_place (LrgEntity3D *entity,
            LrgEntity3D *of,
            gfloat      *out)
{
	gfloat at[3], base[3], q[4], v[3];
	guint  k;

	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_position (of, base);
	lrg_entity3d_get_world_rotation (of, q);
	for (k = 0; k < 3u; k++)
		v[k] = at[k] - base[k];
	turn (q, v, TRUE, out);
}

/* m between its ends, as the bodies are now */
static gboolean
measure (LrgCylinderComponent *self,
         LrgDynamicsWorld     *physics,
         gdouble              *length)
{
	gfloat  ends[2][3];
	gdouble sum = 0.0;
	guint   i, k;

	for (i = 0; i < 2u; i++)
	{
		gfloat at[3], q[4];

		if (!lrg_dynamics_world_get_position (physics, self->bodies[i], at, NULL) || !lrg_dynamics_world_get_orientation (physics, self->bodies[i], q, NULL))
			return FALSE;
		turn (q, self->push->at[i], FALSE, ends[i]);
		for (k = 0; k < 3u; k++)
			ends[i][k] += at[k];
	}
	for (k = 0; k < 3u; k++)
		sum += (gdouble) (ends[1][k] - ends[0][k]) * (gdouble) (ends[1][k] - ends[0][k]);
	*length = sqrt (sum);
	return TRUE;
}

static void
complain (LrgCylinderComponent *self,
          const gchar          *what)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	if (!self->complained)
		g_warning ("cylinder3d of '%s': %s", entity != NULL ? lrg_entity3d_get_name (entity) : "", what);
	self->complained = TRUE;
}

static void
leave_circuit (LrgCylinderComponent *self,
               LrgDynamicsWorld     *physics)
{
	if (self->push != NULL && physics != NULL && lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (self->push)))
		(void) lrg_dynamics_world_remove_constraint (physics, LRG_PHYSICS_CONSTRAINT (self->push));
	g_clear_object (&self->push);
	self->owner = NULL;
	self->id = 0;
	self->bodies[0] = self->bodies[1] = LRG_PHYSICS_NO_BODY;
}

/* ---- the circuit ---- */

static void
drop_circuit (LrgHydraulicsComponent *self)
{
	guint i;

	for (i = 0; i < self->cylinders->len; i++)
		leave_circuit (g_ptr_array_index (self->cylinders, i), self->physics);
	g_ptr_array_set_size (self->cylinders, 0);
	g_array_set_size (self->changes, 0);
	g_clear_object (&self->circuit);
}

static void
let_go (LrgHydraulicsComponent *self)
{
	guint i;

	drop_circuit (self);
	if (self->physics == NULL)
		return;
	for (i = 0; i < 2u; i++)
		g_signal_handler_disconnect (self->physics, self->handlers[i]);
	g_clear_object (&self->physics);
}

/* Whose cylinder is it?  Of the nearest circuit above it; else of the first in the level. */
static LrgHydraulicsComponent *
find_owner (LrgCylinderComponent *cylinder,
            GPtrArray            *all)
{
	LrgEntity3D *above = lrg_component_get_entity (LRG_COMPONENT (cylinder));
	guint        i;

	for (; above != NULL; above = lrg_entity3d_get_parent (above))
	{
		LrgComponent *is = lrg_entity3d_get_component (above, LRG_TYPE_HYDRAULICS_COMPONENT);

		if (is != NULL)
			return LRG_HYDRAULICS_COMPONENT (is);
	}
	/* a circuit beside it, below the same root */
	for (above = lrg_component_get_entity (LRG_COMPONENT (cylinder)); above != NULL; above = lrg_entity3d_get_parent (above))
		for (i = 0; i < all->len; i++)
		{
			LrgEntity3D *there = lrg_component_get_entity (g_ptr_array_index (all, i));

			for (; there != NULL; there = lrg_entity3d_get_parent (there))
				if (there == above)
					return g_ptr_array_index (all, i);
		}
	return all->len > 0 ? g_ptr_array_index (all, 0) : NULL;
}

/* The cylinders that are ours, on two bodies that are there */
static GPtrArray *
list_cylinders (LrgHydraulicsComponent *self)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_HYDRAULICS_COMPONENT);
	g_autoptr(GPtrArray) those = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_CYLINDER_COMPONENT);
	GPtrArray           *out = g_ptr_array_new ();
	guint                i;

	for (i = 0; i < those->len && out->len < MOST; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (those, i);

		if (lrg_component_get_enabled (LRG_COMPONENT (is)) && find_owner (is, all) == self)
			g_ptr_array_add (out, is);
	}
	return out;
}

static gdouble
get_area (gdouble millimetres)
{
	return 0.25 * G_PI * millimetres * millimetres * 1e-6;
}

static gboolean
add_cylinder (LrgHydraulicsComponent *self,
              LrgCylinderComponent   *is,
              guint                   tank)
{
	LrgEntity3D         *ends[2] = { lrg_component_get_entity (LRG_COMPONENT (is)), find_other (is, self->home) };
	LrgHydraulicLine     hose = { HOSE, 0.0, 0.0 };
	LrgHydraulicSpool    spool;
	LrgHydraulicCylinder cylinder;
	LrgHydraulicOil      oil;
	g_autoptr(GError)    error = NULL;
	gdouble              length;
	guint                i;

	if (ends[1] == NULL)
	{
		complain (is, "there is no entity that 'to' names");
		return FALSE;
	}
	is->push = g_object_new (LRG_TYPE_CYLINDER_PUSH, NULL);
	for (i = 0; i < 2u; i++)
	{
		LrgEntity3D *of;

		is->bodies[i] = find_body (ends[i], &of);
		if (is->bodies[i] == LRG_PHYSICS_NO_BODY)
			return FALSE;
		find_place (ends[i], of, is->push->at[i]);
	}
	if (is->bodies[0] == is->bodies[1])
	{
		complain (is, "both of its ends are on one body");
		return FALSE;
	}
	if (!measure (is, self->physics, &length))
		return FALSE;
	memset (&spool, 0, sizeof spool);
	memset (&cylinder, 0, sizeof cylinder);
	lrg_hydraulics_get_oil (self->circuit, &oil);
	is->hose[0] = lrg_hydraulics_add_line (self->circuit, &hose, &error);
	is->hose[1] = error == NULL ? lrg_hydraulics_add_line (self->circuit, &hose, &error) : 0;
	spool.pump = self->feed;
	spool.tank = tank;
	spool.a = is->hose[0];
	spool.b = is->hose[1];
	spool.area = get_area ((gdouble) is->bore) * (gdouble) is->most_speed / (THROUGH * sqrt (2.0 * OPEN_AT / oil.density));
	spool.lap = 0.02;
	spool.check = TRUE;
	if (error == NULL)
		is->spool = lrg_hydraulics_add_spool (self->circuit, &spool, &error);
	cylinder.a = is->hose[0];
	cylinder.b = is->hose[1];
	cylinder.bore = 1e-3 * (gdouble) is->bore;
	cylinder.rod = 1e-3 * (gdouble) MIN (is->rod, 0.95f * is->bore);
	cylinder.stroke = (gdouble) is->stroke;
	cylinder.friction = 1e5 * (gdouble) is->friction * get_area ((gdouble) is->bore);
	cylinder.length = CLAMP (length - (gdouble) is->shortest, 0.0, cylinder.stroke);
	if (error == NULL)
		is->id = lrg_hydraulics_add_cylinder (self->circuit, &cylinder, &error);
	is->push->limits[0] = (gdouble) is->shortest + FROM_ENDS;
	is->push->limits[1] = (gdouble) (is->shortest + is->stroke) - FROM_ENDS;
	if (error == NULL)
	{
		(void) lrg_physics_constraint_set_bodies (LRG_PHYSICS_CONSTRAINT (is->push), is->bodies[0], is->bodies[1]);
		_lrg_physics_constraint_set_rounds (LRG_PHYSICS_CONSTRAINT (is->push), ROUNDS);
		(void) lrg_dynamics_world_add_constraint (self->physics, LRG_PHYSICS_CONSTRAINT (is->push), NULL, &error);
	}
	if (error != NULL)
	{
		complain (is, error->message);
		return FALSE;
	}
	is->owner = self;
	is->was = length;
	is->complained = FALSE;
	return TRUE;
}

static void
make_circuit (LrgHydraulicsComponent *self,
              GPtrArray              *those)
{
	LrgHydraulicTank    tank = { 0.3, 1e-3 * (gdouble) self->tank };
	LrgHydraulicLine    line = { HOSE, 0.0, 0.0 };
	LrgHydraulicMachine pump;
	LrgHydraulicValve   relief;
	guint               from, i;

	drop_circuit (self);
	self->stale = FALSE;
	self->circuit = lrg_hydraulics_new ();
	from = lrg_hydraulics_add_tank (self->circuit, &tank, NULL);
	self->feed = lrg_hydraulics_add_line (self->circuit, &line, NULL);
	memset (&pump, 0, sizeof pump);
	pump.from = from;
	pump.to = self->feed;
	pump.displacement = (gdouble) self->flow * 1e-3 / 60.0 / SHAFT;
	pump.efficiency = 0.9;
	/* it goes back before the relief valve has to open */
	pump.cut_off = 0.97 * (gdouble) self->pressure * BAR;
	pump.most = 1e3 * (gdouble) self->power / SHAFT;
	self->pump = lrg_hydraulics_add_machine (self->circuit, &pump, NULL);
	memset (&relief, 0, sizeof relief);
	relief.kind = LRG_HYDRAULIC_VALVE_RELIEF;
	relief.from = self->feed;
	relief.to = from;
	relief.area = MAX (pump.displacement * SHAFT / 60.0, 1e-6);
	relief.opens = (gdouble) self->pressure * BAR;
	self->relief = lrg_hydraulics_add_valve (self->circuit, &relief, NULL);
	for (i = 0; i < those->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (those, i);

		if (!add_cylinder (self, is, from))
		{
			leave_circuit (is, self->physics);
			/* it is asked again when something changes; a body may not be there yet */
			self->stale = TRUE;
		}
		g_ptr_array_add (self->cylinders, is);
		g_array_append_val (self->changes, is->change);
	}
}

static gboolean
is_same (LrgHydraulicsComponent *self,
         GPtrArray              *those)
{
	guint i;

	if (self->circuit == NULL || self->stale || those->len != self->cylinders->len)
		return FALSE;
	for (i = 0; i < those->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (those, i);
		LrgEntity3D          *of;

		if (is != g_ptr_array_index (self->cylinders, i) || is->change != g_array_index (self->changes, guint, i) || is->owner != self ||
		    is->bodies[0] != find_body (lrg_component_get_entity (LRG_COMPONENT (is)), &of))
			return FALSE;
	}
	return TRUE;
}

/* How far a spool opens: a valve before it keeps what is lost across it the same, so that
 * a lever asks for a speed, whatever hangs on the cylinder */
static gdouble
get_opening (LrgHydraulicsComponent *self,
             LrgCylinderComponent   *is)
{
	const gdouble       lever = (gdouble) is->lever;
	const guint         in = lever > 0.0 ? 0 : 1;
	LrgHydraulicReading feed, side[2];
	gdouble             across;

	if (lever == 0.0 || !lrg_hydraulics_read (self->circuit, self->feed, &feed) || !lrg_hydraulics_read (self->circuit, is->hose[0], &side[0]) ||
	    !lrg_hydraulics_read (self->circuit, is->hose[1], &side[1]))
		return lever;
	across = MAX (feed.pressure - side[in].pressure, side[1 - in].pressure);
	return across > OPEN_AT ? lever * sqrt (OPEN_AT / across) : lever;
}

static void
before_substep (LrgDynamicsWorld       *physics,
                gfloat                  dt,
                LrgHydraulicsComponent *self)
{
	guint i;

	if (self->circuit == NULL)
		return;
	(void) lrg_hydraulics_set_speed (self->circuit, self->pump, self->running ? SHAFT : 0.0);
	for (i = 0; i < self->cylinders->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (self->cylinders, i);
		gdouble               length;

		if (is->push == NULL || !measure (is, physics, &length))
			continue;
		/* the speed that it had in the last step is the best guess for this one */
		is->push->speed = is->was > 0.0 ? (length - is->was) / (gdouble) dt : 0.0;
		is->was = length;
		(void) lrg_hydraulics_set_opening (self->circuit, is->spool, get_opening (self, is));
		(void) lrg_hydraulics_set_leak (self->circuit, is->hose[0], 1e-6 * (gdouble) is->leak);
		(void) lrg_hydraulics_set_cylinder (self->circuit, is->id, CLAMP (length - (gdouble) is->shortest, 0.0, (gdouble) is->stroke), is->push->speed);
	}
	(void) lrg_hydraulics_try (self->circuit, (gdouble) dt);
	for (i = 0; i < self->cylinders->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (self->cylinders, i);
		LrgHydraulicReading   now;

		if (is->push == NULL || !lrg_hydraulics_read (self->circuit, is->id, &now))
			continue;
		is->push->force = now.force;
		is->push->by_speed = MIN (now.by_speed, 0.0);
	}
}

static void
after_substep (LrgDynamicsWorld       *physics,
               gfloat                  dt,
               LrgHydraulicsComponent *self)
{
	guint i;

	if (self->circuit == NULL)
		return;
	for (i = 0; i < self->cylinders->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (self->cylinders, i);
		gdouble               length, was;

		if (is->push == NULL || !measure (is, physics, &length))
			continue;
		was = CLAMP (is->was - (gdouble) is->shortest, 0.0, (gdouble) is->stroke);
		(void) lrg_hydraulics_set_cylinder (self->circuit, is->id, was, (length - is->was) / (gdouble) dt);
	}
	(void) lrg_hydraulics_step (self->circuit, (gdouble) dt);
}

static void
put_saved (LrgHydraulicsComponent *self)
{
	g_autoptr(GBytes)         saved = g_steal_pointer (&self->saved);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (saved);
	g_autoptr(GError)         error = NULL;

	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, &error))
		g_warning ("hydraulics3d: what was saved does not fit: %s", error->message);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	(void) before;
	(void) now;
	let_go (LRG_HYDRAULICS_COMPONENT (client));
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (client);
	g_autoptr(GPtrArray)    those = NULL;
	guint                   i, k;

	(void) dt;
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
	{
		let_go (self);
		return;
	}
	if (physics != self->physics)
	{
		let_go (self);
		self->physics = g_object_ref (physics);
		self->handlers[0] = g_signal_connect (physics, "pre-substep", G_CALLBACK (before_substep), self);
		self->handlers[1] = g_signal_connect (physics, "post-substep", G_CALLBACK (after_substep), self);
	}
	those = list_cylinders (self);
	if (!is_same (self, those))
		make_circuit (self, those);
	if (self->saved != NULL)
		put_saved (self);
	/* what rests on oil may sleep until somebody pulls a lever or cuts a hose */
	for (i = 0; i < self->cylinders->len; i++)
	{
		const LrgCylinderComponent *is = g_ptr_array_index (self->cylinders, i);

		if (is->push != NULL && (is->lever != 0.0f || is->leak > 0.0f))
			for (k = 0; k < 2u; k++)
				(void) lrg_dynamics_world_wake_body (physics, is->bodies[k], NULL);
	}
}

static void
put_look (LrgEntity3D  *entity,
          const gfloat *at,
          const gfloat *to)
{
	if (entity == NULL)
		return;
	lrg_entity3d_set_world_position (entity, at);
	_lrg_entity3d_look (entity, to);
}

static void
client_interpolate (GObject          *client,
                    LrgDynamicsWorld *physics,
                    gfloat            alpha)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (client);
	guint                   i;

	(void) physics;
	(void) alpha;
	for (i = 0; i < self->cylinders->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (self->cylinders, i);
		LrgEntity3D          *entity = lrg_component_get_entity (LRG_COMPONENT (is));
		LrgEntity3D          *other = is->push != NULL && entity != NULL ? find_other (is, self->home) : NULL;
		gfloat                from[3], to[3];

		if (other == NULL)
			continue;
		lrg_entity3d_get_world_position (entity, from);
		lrg_entity3d_get_world_position (other, to);
		if (is->aims)
		{
			put_look (entity, from, to);
			put_look (other, to, from);
			continue;
		}
		put_look (lrg_entity3d_find_child (entity, "barrel", FALSE), from, to);
		put_look (lrg_entity3d_find_child (entity, "rod", FALSE), to, from);
	}
}

static const LrgPhysicsClientClass hydraulics_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	client_interpolate
};

static void
lrg_hydraulics_component_world_entered (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (component);

	self->home = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &hydraulics_client);
}

static void
lrg_hydraulics_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	let_go (self);
	self->home = NULL;
}

/* A cylinder that goes takes itself out of its circuit */
static void
leave (LrgCylinderComponent *self)
{
	LrgHydraulicsComponent *owner = self->owner;
	guint                   i;

	if (owner == NULL)
		return;
	leave_circuit (self, owner->physics);
	owner->stale = TRUE;
	if (g_ptr_array_find (owner->cylinders, self, &i))
	{
		g_ptr_array_remove_index (owner->cylinders, i);
		g_array_remove_index (owner->changes, i);
	}
}

static void
lrg_cylinder_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	(void) world;
	leave (LRG_CYLINDER_COMPONENT (component));
}

/* ==== saving ==== */

/* The joints between bodies that its cylinders push, in the order of the world */
static GPtrArray *
list_joints (LrgHydraulicsComponent *self)
{
	GPtrArray  *out = g_ptr_array_new ();
	const guint n = self->physics != NULL ? lrg_dynamics_world_get_constraint_count (self->physics) : 0;
	guint       i, j, k, l;

	for (i = 0; i < n; i++)
	{
		LrgPhysicsConstraint *is = lrg_dynamics_world_get_constraint (self->physics, i);
		guint                 ends[2];
		gboolean              ours = FALSE;

		if (!LRG_IS_JOINT (is))
			continue;
		ends[0] = lrg_physics_constraint_get_body_a (is);
		ends[1] = lrg_physics_constraint_get_body_b (is);
		for (j = 0; !ours && j < self->cylinders->len; j++)
		{
			const LrgCylinderComponent *cylinder = g_ptr_array_index (self->cylinders, j);

			for (k = 0; cylinder->push != NULL && k < 2u; k++)
				for (l = 0; l < 2u; l++)
					ours = ours || cylinder->bodies[k] == ends[l];
		}
		if (ours)
			g_ptr_array_add (out, is);
	}
	return out;
}

static const gchar *
lrg_hydraulics_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "hydraulics3d";
}

static void
lrg_hydraulics_component_save_state (LrgSimStateful *stateful,
                                     LrgStateBuffer *buffer)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (stateful);
	g_autoptr(GPtrArray)    joints = list_joints (self);
	guint                   i, k;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	lrg_state_buffer_write_boolean (buffer, self->running);
	lrg_state_buffer_write_uint32 (buffer, self->circuit != NULL ? self->cylinders->len : 0);
	if (self->circuit == NULL)
		return;
	for (i = 0; i < self->cylinders->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (self->cylinders, i);
		LrgBodyState          bodies[2];
		const gboolean        there = is->push != NULL && _lrg_body_state_get (self->physics, is->bodies[0], &bodies[0]) && _lrg_body_state_get (self->physics, is->bodies[1], &bodies[1]);

		lrg_state_buffer_write_float (buffer, is->lever);
		lrg_state_buffer_write_float (buffer, is->leak);
		lrg_state_buffer_write_boolean (buffer, there);
		if (!there)
			continue;
		for (k = 0; k < 2u; k++)
			_lrg_body_state_write (&bodies[k], buffer);
		for (k = 0; k < N_ROWS; k++)
			lrg_state_buffer_write_double (buffer, is->push->impulse[k]);
		lrg_state_buffer_write_double (buffer, is->was);
	}
	lrg_state_buffer_write_uint32 (buffer, joints->len);
	for (i = 0; i < joints->len; i++)
	{
		gfloat pushes[LRG_JOINT_N_PUSHES];

		_lrg_joint_get_pushes (g_ptr_array_index (joints, i), pushes);
		for (k = 0; k < LRG_JOINT_N_PUSHES; k++)
			lrg_state_buffer_write_float (buffer, pushes[k]);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self->circuit), buffer);
}

typedef struct
{
	gfloat       lever;
	gfloat       leak;
	gboolean     there;
	LrgBodyState bodies[2];
	gdouble      impulse[N_ROWS];
	gdouble      was;
} CylinderState;

static gboolean
lrg_hydraulics_component_load_state (LrgSimStateful  *stateful,
                                     LrgStateBuffer  *buffer,
                                     GError         **error)
{
	LrgHydraulicsComponent   *self = LRG_HYDRAULICS_COMPONENT (stateful);
	const guint32             version = lrg_state_buffer_read_uint32 (buffer);
	const gboolean            running = lrg_state_buffer_read_boolean (buffer);
	const guint32             n = lrg_state_buffer_read_uint32 (buffer);
	g_autofree CylinderState *states = NULL;
	g_autofree gfloat        *pushes = NULL;
	g_autoptr(GPtrArray)      joints = NULL;
	gboolean                  sane;
	guint                     n_joints = 0;
	guint                     i, k;

	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	sane = version == STATE_VERSION && n <= MOST && (n == 0 || (self->circuit != NULL && n == self->cylinders->len));
	if (sane)
		states = g_new0 (CylinderState, MAX (n, 1u));
	for (i = 0; sane && i < n; i++)
	{
		CylinderState              *is = &states[i];
		const LrgCylinderComponent *mine = g_ptr_array_index (self->cylinders, i);

		is->lever = lrg_state_buffer_read_float (buffer);
		is->leak = lrg_state_buffer_read_float (buffer);
		is->there = lrg_state_buffer_read_boolean (buffer);
		sane = is->lever >= -1.0f && is->lever <= 1.0f && is->leak >= 0.0f && is->leak <= 1e4f && is->there == (mine->push != NULL);
		if (!is->there)
			continue;
		for (k = 0; k < 2u; k++)
		{
			_lrg_body_state_read (&is->bodies[k], buffer);
			sane = sane && _lrg_body_state_is_sane (&is->bodies[k]);
		}
		for (k = 0; k < N_ROWS; k++)
		{
			is->impulse[k] = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (is->impulse[k]) <= 1e12;
		}
		is->was = lrg_state_buffer_read_double (buffer);
		sane = sane && is->was >= 0.0 && is->was <= 1e6;
	}
	if (sane && n > 0)
	{
		n_joints = lrg_state_buffer_read_uint32 (buffer);
		sane = n_joints <= MOST_JOINTS;
		pushes = g_new0 (gfloat, MAX (sane ? n_joints : 0u, 1u) * LRG_JOINT_N_PUSHES);
		for (i = 0; sane && i < n_joints * LRG_JOINT_N_PUSHES; i++)
		{
			pushes[i] = lrg_state_buffer_read_float (buffer);
			sane = fabsf (pushes[i]) <= 1e12f;
		}
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane)
	{
		g_set_error_literal (error, LRG_HYDRAULICS_ERROR, LRG_HYDRAULICS_ERROR_STATE, "This is not the state of this circuit");
		return FALSE;
	}
	if (n > 0 && !lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self->circuit), buffer, error))
		return FALSE;
	for (i = 0; i < n; i++)
	{
		const CylinderState  *is = &states[i];
		LrgCylinderComponent *mine = g_ptr_array_index (self->cylinders, i);

		mine->lever = is->lever;
		mine->leak = is->leak;
		if (!is->there)
			continue;
		for (k = 0; k < 2u; k++)
			_lrg_body_state_put (self->physics, mine->bodies[k], &is->bodies[k]);
		/* last: a body that is put somewhere forgets what pushed it */
		memcpy (mine->push->impulse, is->impulse, sizeof is->impulse);
		mine->was = is->was;
	}
	/* the joints of a level that was just opened may not be there yet; then they begin
	 * without, which is not the same to the bit but holds as well */
	joints = list_joints (self);
	for (i = 0; joints->len == n_joints && i < n_joints; i++)
		_lrg_joint_set_pushes (g_ptr_array_index (joints, i), pushes + i * LRG_JOINT_N_PUSHES);
	self->running = running;
	return TRUE;
}

static void
lrg_hydraulics_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_hydraulics_component_get_state_id;
	iface->save_state = lrg_hydraulics_component_save_state;
	iface->load_state = lrg_hydraulics_component_load_state;
}

static const gchar *
lrg_hydraulics_component_get_save_id (LrgSaveable *saveable)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (saveable);
	LrgEntity3D            *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "hydraulics";
	g_free (self->save_id);
	self->save_id = g_strconcat ("hydraulics-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_hydraulics_component_save (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (saveable);
	g_autoptr(GBytes)       bytes = NULL;
	g_autofree gchar       *text = NULL;
	gconstpointer           data;
	gsize                   size;

	(void) error;
	if (self->saved != NULL)
		bytes = g_bytes_ref (self->saved);
	else
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_hydraulics_component_save_state (LRG_SIM_STATEFUL (self), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "hydraulics", text);
	return TRUE;
}

static gboolean
lrg_hydraulics_component_load (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (saveable);
	const gchar            *text = lrg_save_context_read_string (context, "hydraulics", NULL);
	guchar                 *data;
	gsize                   size;

	(void) error;
	if (text == NULL)
		return TRUE;
	data = g_base64_decode (text, &size);
	g_clear_pointer (&self->saved, g_bytes_unref);
	self->saved = g_bytes_new_take (data, size);
	return TRUE;
}

static void
lrg_hydraulics_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_hydraulics_component_get_save_id;
	iface->save = lrg_hydraulics_component_save;
	iface->load = lrg_hydraulics_component_load;
}

/* ==== hydraulics3d ==== */

LrgHydraulics *
lrg_hydraulics_component_get_circuit (LrgHydraulicsComponent *self)
{
	g_return_val_if_fail (LRG_IS_HYDRAULICS_COMPONENT (self), NULL);
	return self->circuit;
}

gboolean
_lrg_hydraulics_component_read_pump (LrgHydraulicsComponent *self,
                                     HydraulicsPumpState    *out)
{
	LrgHydraulicReading now;
	guint               i;

	memset (out, 0, sizeof *out);
	out->running = self->running;
	out->most = 1e3 * (gdouble) self->power;
	if (self->circuit == NULL)
		return FALSE;
	if (lrg_hydraulics_read (self->circuit, self->pump, &now))
		out->watts = MAX (now.watts, 0.0);
	if (lrg_hydraulics_read (self->circuit, self->relief, &now))
		out->relief = MAX (now.heat, 0.0);
	for (i = 0; i < self->cylinders->len; i++)
	{
		LrgCylinderComponent *is = g_ptr_array_index (self->cylinders, i);

		if (is->lever == 0.0f)
			continue;
		out->asked = TRUE;
		/* the side that it goes to */
		if (is->owner == self && lrg_hydraulics_read (self->circuit, is->hose[is->lever > 0.0f ? 0 : 1], &now))
			out->needs = MAX (out->needs, now.pressure);
	}
	return TRUE;
}

static void
lrg_hydraulics_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (object);
	LrgHydraulicReading     now;
	LrgHydraulicsLedger     books;

	switch (prop_id)
	{
	case PROP_FLOW:
		g_value_set_float (value, self->flow);
		break;
	case PROP_PRESSURE:
		g_value_set_float (value, self->pressure);
		break;
	case PROP_POWER:
		g_value_set_float (value, self->power);
		break;
	case PROP_TANK:
		g_value_set_float (value, self->tank);
		break;
	case PROP_RUNNING:
		g_value_set_boolean (value, self->running);
		break;
	case PROP_FEED:
		g_value_set_float (value, self->circuit != NULL && lrg_hydraulics_read (self->circuit, self->feed, &now) ? (gfloat) (now.pressure / BAR) : 0.0f);
		break;
	case PROP_LEAKED:
		memset (&books, 0, sizeof books);
		if (self->circuit != NULL)
			lrg_hydraulics_get_ledger (self->circuit, &books);
		g_value_set_float (value, (gfloat) (1e3 * books.leaked));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hydraulics_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_FLOW:
		self->flow = g_value_get_float (value);
		self->stale = TRUE;
		break;
	case PROP_PRESSURE:
		self->pressure = g_value_get_float (value);
		self->stale = TRUE;
		break;
	case PROP_POWER:
		self->power = g_value_get_float (value);
		self->stale = TRUE;
		break;
	case PROP_TANK:
		self->tank = g_value_get_float (value);
		self->stale = TRUE;
		break;
	case PROP_RUNNING:
		self->running = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hydraulics_component_dispose (GObject *object)
{
	let_go (LRG_HYDRAULICS_COMPONENT (object));
	G_OBJECT_CLASS (lrg_hydraulics_component_parent_class)->dispose (object);
}

static void
lrg_hydraulics_component_finalize (GObject *object)
{
	LrgHydraulicsComponent *self = LRG_HYDRAULICS_COMPONENT (object);

	g_ptr_array_unref (self->cylinders);
	g_array_unref (self->changes);
	g_free (self->save_id);
	g_clear_pointer (&self->saved, g_bytes_unref);
	G_OBJECT_CLASS (lrg_hydraulics_component_parent_class)->finalize (object);
}

static void
lrg_hydraulics_component_class_init (LrgHydraulicsComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags  ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_hydraulics_component_get_property;
	object_class->set_property = lrg_hydraulics_component_set_property;
	object_class->dispose = lrg_hydraulics_component_dispose;
	object_class->finalize = lrg_hydraulics_component_finalize;
	component_class->world_entered = lrg_hydraulics_component_world_entered;
	component_class->world_exited = lrg_hydraulics_component_world_exited;

	/**
	 * LrgHydraulicsComponent:flow:
	 *
	 * Litres a minute that the pump gives.
	 *
	 * Since: 0.47
	 */
	properties[PROP_FLOW] = g_param_spec_float ("flow", NULL, "Of the pump (l/min)", 0.1f, 10000.0f, 200.0f, rw);
	/**
	 * LrgHydraulicsComponent:pressure:
	 *
	 * Bar at which the relief valve opens.
	 *
	 * Since: 0.47
	 */
	properties[PROP_PRESSURE] = g_param_spec_float ("pressure", NULL, "At most (bar)", 1.0f, 1000.0f, 250.0f, rw);
	/**
	 * LrgHydraulicsComponent:power:
	 *
	 * Kilowatts that the pump takes at most: above that it gives less oil.
	 *
	 * Since: 0.47
	 */
	properties[PROP_POWER] = g_param_spec_float ("power", NULL, "The pump takes at most (kW)", 0.1f, 10000.0f, 80.0f, rw);
	/**
	 * LrgHydraulicsComponent:tank:
	 *
	 * Litres of oil in the tank at first.
	 *
	 * Since: 0.47
	 */
	properties[PROP_TANK] = g_param_spec_float ("tank", NULL, "Oil at first (l)", 0.0f, 100000.0f, 150.0f, rw);
	/**
	 * LrgHydraulicsComponent:running:
	 *
	 * Whether the pump turns. When it stands, the levers can still let loads down.
	 *
	 * Since: 0.47
	 */
	properties[PROP_RUNNING] = g_param_spec_boolean ("running", NULL, "The pump turns", TRUE, rw);
	/**
	 * LrgHydraulicsComponent:feed:
	 *
	 * Bar behind the pump now.
	 *
	 * Since: 0.47
	 */
	properties[PROP_FEED] = g_param_spec_float ("feed", NULL, "Behind the pump (bar)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgHydraulicsComponent:leaked:
	 *
	 * Litres that ran out of hoses.
	 *
	 * Since: 0.47
	 */
	properties[PROP_LEAKED] = g_param_spec_float ("leaked", NULL, "Ran out (l)", 0.0f, G_MAXFLOAT, 0.0f, ro);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_hydraulics_component_init (LrgHydraulicsComponent *self)
{
	self->flow = 200.0f;
	self->pressure = 250.0f;
	self->power = 80.0f;
	self->tank = 150.0f;
	self->running = TRUE;
	self->cylinders = g_ptr_array_new ();
	self->changes = g_array_new (FALSE, FALSE, sizeof (guint));
}

LrgHydraulicsComponent *
lrg_hydraulics_component_new (void)
{
	return g_object_new (LRG_TYPE_HYDRAULICS_COMPONENT, NULL);
}

/* ==== cylinder3d ==== */

gboolean
lrg_cylinder_component_read (LrgCylinderComponent *self,
                             LrgHydraulicReading  *out)
{
	g_return_val_if_fail (LRG_IS_CYLINDER_COMPONENT (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	return self->owner != NULL && lrg_hydraulics_read (self->owner->circuit, self->id, out);
}

static void
lrg_cylinder_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgCylinderComponent *self = LRG_CYLINDER_COMPONENT (object);
	LrgHydraulicReading   now, other;

	memset (&other, 0, sizeof other);
	switch (prop_id)
	{
	case CYLINDER_PROP_TO:
		g_value_set_string (value, self->to);
		break;
	case CYLINDER_PROP_BORE:
		g_value_set_float (value, self->bore);
		break;
	case CYLINDER_PROP_ROD:
		g_value_set_float (value, self->rod);
		break;
	case CYLINDER_PROP_SHORTEST:
		g_value_set_float (value, self->shortest);
		break;
	case CYLINDER_PROP_STROKE:
		g_value_set_float (value, self->stroke);
		break;
	case CYLINDER_PROP_MOST_SPEED:
		g_value_set_float (value, self->most_speed);
		break;
	case CYLINDER_PROP_FRICTION:
		g_value_set_float (value, self->friction);
		break;
	case CYLINDER_PROP_LEVER:
		g_value_set_float (value, self->lever);
		break;
	case CYLINDER_PROP_LEAK:
		g_value_set_float (value, self->leak);
		break;
	case CYLINDER_PROP_AIMS:
		g_value_set_boolean (value, self->aims);
		break;
	case CYLINDER_PROP_LENGTH:
		(void) lrg_cylinder_component_read (self, &now);
		g_value_set_float (value, (gfloat) now.length);
		break;
	case CYLINDER_PROP_FORCE:
		(void) lrg_cylinder_component_read (self, &now);
		g_value_set_float (value, (gfloat) now.force);
		break;
	case CYLINDER_PROP_PRESSURE:
		if (lrg_cylinder_component_read (self, &now))
			(void) lrg_hydraulics_read (self->owner->circuit, self->hose[1], &other);
		g_value_set_float (value, (gfloat) (MAX (now.pressure, other.pressure) / BAR));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_cylinder_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgCylinderComponent *self = LRG_CYLINDER_COMPONENT (object);

	switch (prop_id)
	{
	case CYLINDER_PROP_TO:
		g_free (self->to);
		self->to = g_value_dup_string (value);
		break;
	case CYLINDER_PROP_BORE:
		self->bore = g_value_get_float (value);
		break;
	case CYLINDER_PROP_ROD:
		self->rod = g_value_get_float (value);
		break;
	case CYLINDER_PROP_SHORTEST:
		self->shortest = g_value_get_float (value);
		break;
	case CYLINDER_PROP_STROKE:
		self->stroke = g_value_get_float (value);
		break;
	case CYLINDER_PROP_MOST_SPEED:
		self->most_speed = g_value_get_float (value);
		break;
	case CYLINDER_PROP_FRICTION:
		self->friction = g_value_get_float (value);
		break;
	case CYLINDER_PROP_LEVER:
		self->lever = g_value_get_float (value);
		return;
	case CYLINDER_PROP_LEAK:
		self->leak = g_value_get_float (value);
		return;
	case CYLINDER_PROP_AIMS:
		self->aims = g_value_get_boolean (value);
		return;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	/* its circuit is made anew */
	self->change++;
	self->complained = FALSE;
}

static void
lrg_cylinder_component_dispose (GObject *object)
{
	leave (LRG_CYLINDER_COMPONENT (object));
	G_OBJECT_CLASS (lrg_cylinder_component_parent_class)->dispose (object);
}

static void
lrg_cylinder_component_finalize (GObject *object)
{
	g_free (LRG_CYLINDER_COMPONENT (object)->to);
	G_OBJECT_CLASS (lrg_cylinder_component_parent_class)->finalize (object);
}

static void
lrg_cylinder_component_class_init (LrgCylinderComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_cylinder_component_get_property;
	object_class->set_property = lrg_cylinder_component_set_property;
	object_class->dispose = lrg_cylinder_component_dispose;
	object_class->finalize = lrg_cylinder_component_finalize;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_cylinder_component_world_exited;

	/**
	 * LrgCylinderComponent:to:
	 *
	 * Name of the entity at its other end. The nearest one of that name counts.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_TO] = g_param_spec_string ("to", NULL, "Entity at its other end", NULL, rw);
	/**
	 * LrgCylinderComponent:bore:
	 *
	 * Millimetres across its piston.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_BORE] = g_param_spec_float ("bore", NULL, "Across the piston (mm)", 5.0f, 2000.0f, 100.0f, rw);
	/**
	 * LrgCylinderComponent:rod:
	 *
	 * Millimetres across its rod.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_ROD] = g_param_spec_float ("rod", NULL, "Across the rod (mm)", 1.0f, 1900.0f, 70.0f, rw);
	/**
	 * LrgCylinderComponent:shortest:
	 *
	 * Metres between its ends when it is all in.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_SHORTEST] = g_param_spec_float ("shortest", NULL, "Between its ends, all in (m)", 0.01f, 100.0f, 1.0f, rw);
	/**
	 * LrgCylinderComponent:stroke:
	 *
	 * Metres that it can come out.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_STROKE] = g_param_spec_float ("stroke", NULL, "It comes out by (m)", 0.02f, 100.0f, 0.8f, rw);
	/**
	 * LrgCylinderComponent:most-speed:
	 *
	 * Metres a second with its lever all the way, while the pump gives enough.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_MOST_SPEED] = g_param_spec_float ("most-speed", NULL, "With the lever all the way (m/s)", 0.001f, 10.0f, 0.3f, rw);
	/**
	 * LrgCylinderComponent:friction:
	 *
	 * What its seals hold, as the pressure on the whole piston that it takes to move it
	 * (bar).  It lets a load on a closed cylinder come to rest, which would bounce on
	 * the oil for long without it.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_FRICTION] = g_param_spec_float ("friction", NULL, "What its seals hold, as pressure on the piston (bar)", 0.0f, 100.0f, 5.0f, rw);
	/**
	 * LrgCylinderComponent:lever:
	 *
	 * 1 makes it longer, -1 shorter; in the middle it holds.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_LEVER] = g_param_spec_float ("lever", NULL, "Its lever, 1: longer", -1.0f, 1.0f, 0.0f, rw);
	/**
	 * LrgCylinderComponent:leak:
	 *
	 * Square millimetres of a hole in the hose that makes it longer.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_LEAK] = g_param_spec_float ("leak", NULL, "Hole in its hose (mm2)", 0.0f, 10000.0f, 0.0f, rw);
	/**
	 * LrgCylinderComponent:aims:
	 *
	 * Turns its entity, and the one at its other end, so that the x of each points to the
	 * other: for models where these are the barrel and the rod.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_AIMS] = g_param_spec_boolean ("aims", NULL, "Its ends are barrel and rod", FALSE, rw);
	/**
	 * LrgCylinderComponent:length:
	 *
	 * Metres that it is out.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_LENGTH] = g_param_spec_float ("length", NULL, "It is out by (m)", 0.0f, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgCylinderComponent:force:
	 *
	 * Newtons that it pushes with; less than 0: it pulls.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_FORCE] = g_param_spec_float ("force", NULL, "It pushes with (N)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgCylinderComponent:pressure:
	 *
	 * Bar on the side that has more.
	 *
	 * Since: 0.47
	 */
	cylinder_properties[CYLINDER_PROP_PRESSURE] = g_param_spec_float ("pressure", NULL, "In it (bar)", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, ro);
	g_object_class_install_properties (object_class, N_CYLINDER_PROPS, cylinder_properties);
}

static void
lrg_cylinder_component_init (LrgCylinderComponent *self)
{
	self->bore = 100.0f;
	self->rod = 70.0f;
	self->shortest = 1.0f;
	self->stroke = 0.8f;
	self->most_speed = 0.3f;
	self->friction = 5.0f;
	self->bodies[0] = self->bodies[1] = LRG_PHYSICS_NO_BODY;
}

LrgCylinderComponent *
lrg_cylinder_component_new (const gchar *to)
{
	return g_object_new (LRG_TYPE_CYLINDER_COMPONENT, "to", to, NULL);
}
