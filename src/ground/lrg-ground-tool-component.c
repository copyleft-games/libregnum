/* lrg-ground-tool-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The edge of a blade or a bucket in a level.
 *
 * Soil holds as friction does: it gives nothing until something pushes, then as much as it
 * takes, up to what breaks it.  So it is a constraint with a most, solved together with the
 * joints and cylinders that move the tool, and not a force.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "../physics/lrg-body-state-private.h"
#include "../physics/lrg-contact-solver.h"
#include "../physics/lrg-dynamics-private.h"
#include "../replay/lrg-sim-stateful.h"
#include "../replay/lrg-state-buffer.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-ground-component-private.h"
#include "lrg-ground-tool-component-private.h"

#define STATE_VERSION 1u
#define ROWS    3u
#define FIRM    1e7             /* N that the firm floor holds with */
#define ASIDE   0.5             /* sideways it is held by this part of what holds it back; a guess */
#define LOAD_UP  0.5            /* of its height, from the edge: where a load has its middle; a guess */
#define LOAD_IN  0.35           /* the same, behind the mouth; a guess */
#define SPILLS  1.0             /* s in which a full bucket runs empty; a guess */
#define STEEP   0.5             /* sine of how far its mouth looks down when it begins to spill, */
#define EMPTY   0.95            /* and when nothing stays */
#define NOTHING 0.01            /* kg */

#define MOST_ARMS 4u

/* ==== what the soil does to the body ==== */

#define LRG_TYPE_GROUND_TOOL_PUSH (lrg_ground_tool_push_get_type ())
G_DECLARE_FINAL_TYPE (LrgGroundToolPush, lrg_ground_tool_push, LRG, GROUND_TOOL_PUSH, LrgPhysicsConstraint)

struct _LrgGroundToolPush
{
	LrgPhysicsConstraint parent_instance;

	gfloat               at[3];           /* in the frame of the body */
	gfloat               rows[ROWS][3];   /* back, up, aside; in the world */
	gdouble              least[ROWS];     /* N */
	gdouble              most[ROWS];
	gdouble              lifts;           /* N up while all of what holds it back is used */
	gfloat               middle[3];       /* of what it carries, in the frame of the body */
	gfloat               weight[3];       /* N of that */

	gdouble              inverse[ROWS];
	gdouble              impulse[ROWS];
	gfloat               place[3];
	gboolean             fresh;
	gdouble              used;            /* part of what can hold it back, of the last step */
};

G_DEFINE_FINAL_TYPE (LrgGroundToolPush, lrg_ground_tool_push, LRG_TYPE_PHYSICS_CONSTRAINT)

static void
push_row (LrgGroundToolPush *self,
          LrgSolverBody     *body,
          guint              row,
          gdouble            impulse)
{
	gfloat push[3];
	guint  k;

	for (k = 0; k < 3u; k++)
		push[k] = (gfloat) (impulse * self->rows[row][k]);
	lrg_solver_body_apply_impulse (body, push, self->place);
}

static void
lrg_ground_tool_push_setup (LrgPhysicsConstraint *constraint,
                            LrgSolverBody        *a,
                            LrgSolverBody        *b,
                            gfloat                dt)
{
	LrgGroundToolPush *self = LRG_GROUND_TOOL_PUSH (constraint);
	guint              i;

	(void) b;
	(void) dt;
	lrg_solver_body_local_to_world (a, self->at, self->place);
	for (i = 0; i < ROWS; i++)
		self->inverse[i] = (gdouble) lrg_solver_body_get_effective_mass_inv (a, self->place, self->rows[i]);
	self->fresh = TRUE;
}

static void
lrg_ground_tool_push_warm_start (LrgPhysicsConstraint *constraint,
                                 LrgSolverBody        *a,
                                 LrgSolverBody        *b,
                                 gfloat                ratio)
{
	LrgGroundToolPush *self = LRG_GROUND_TOOL_PUSH (constraint);
	guint              i;

	(void) b;
	for (i = 0; i < ROWS; i++)
	{
		self->impulse[i] *= (gdouble) ratio;
		push_row (self, a, i, self->impulse[i]);
	}
}

static gboolean
lrg_ground_tool_push_solve_velocity (LrgPhysicsConstraint *constraint,
                                     LrgSolverBody        *a,
                                     LrgSolverBody        *b,
                                     gfloat                dt)
{
	LrgGroundToolPush *self = LRG_GROUND_TOOL_PUSH (constraint);
	gboolean           changed = FALSE;
	guint              i, k;

	(void) b;
	if (self->fresh)
	{
		gfloat push[3], middle[3];

		self->fresh = FALSE;
		lrg_solver_body_local_to_world (a, self->middle, middle);
		for (k = 0; k < 3u; k++)
			push[k] = self->weight[k] * dt;
		lrg_solver_body_apply_impulse (a, push, middle);
		push[0] = push[2] = 0.0f;
		push[1] = (gfloat) (self->lifts * self->used * (gdouble) dt);
		lrg_solver_body_apply_impulse (a, push, self->place);
	}
	for (i = 0; i < ROWS; i++)
	{
		gfloat  speed[3];
		gdouble goes = 0.0, next;

		if (!(self->inverse[i] > 0.0) || (self->least[i] == 0.0 && self->most[i] == 0.0 && self->impulse[i] == 0.0))
			continue;
		lrg_solver_body_get_point_velocity (a, self->place, speed);
		for (k = 0; k < 3u; k++)
			goes += (gdouble) speed[k] * (gdouble) self->rows[i][k];
		next = CLAMP (self->impulse[i] - goes / self->inverse[i], self->least[i] * (gdouble) dt, self->most[i] * (gdouble) dt);
		if (next == self->impulse[i])
			continue;
		push_row (self, a, i, next - self->impulse[i]);
		changed = changed || fabs (next - self->impulse[i]) > 1e-9;
		self->impulse[i] = next;
	}
	return changed;
}

static void
lrg_ground_tool_push_post_solve (LrgPhysicsConstraint *constraint,
                                 LrgSolverBody        *a,
                                 LrgSolverBody        *b,
                                 gfloat                dt)
{
	LrgGroundToolPush *self = LRG_GROUND_TOOL_PUSH (constraint);

	(void) a;
	(void) b;
	self->used = self->most[0] > 0.0 && dt > 0.0f ? CLAMP (self->impulse[0] / (self->most[0] * (gdouble) dt), 0.0, 1.0) : 0.0;
}

static void
lrg_ground_tool_push_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	LrgGroundToolPush *self = LRG_GROUND_TOOL_PUSH (constraint);

	memset (self->impulse, 0, sizeof self->impulse);
	self->used = 0.0;
}

static void
lrg_ground_tool_push_class_init (LrgGroundToolPushClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	constraint_class->setup = lrg_ground_tool_push_setup;
	constraint_class->warm_start = lrg_ground_tool_push_warm_start;
	constraint_class->solve_velocity = lrg_ground_tool_push_solve_velocity;
	constraint_class->post_solve = lrg_ground_tool_push_post_solve;
	constraint_class->reset_warm_start = lrg_ground_tool_push_reset_warm_start;
}

static void
lrg_ground_tool_push_init (LrgGroundToolPush *self)
{
	(void) self;
}

/* ==== the component ==== */

struct _LrgGroundToolComponent
{
	LrgComponent        parent_instance;

	gfloat              width;
	gfloat              height;
	gfloat              capacity;

	gdouble             masses[LRG_GROUND_SOILS];
	gdouble             load;
	LrgGroundEdge       was;
	gboolean            known;       /* @was */
	LrgGroundHold       hold;
	gboolean            in_soil;

	LrgWorld3D         *home;
	LrgGroundToolPush  *push;
	LrgDynamicsWorld   *physics;     /* that has @push */
	guint               body;
	LrgGroundComponent *through;     /* weak: whose bodies let it through */
	guint               through_first;
	guint               arms;        /* bodies above that go through too */
	guint               more[MOST_ARMS];
	gdouble             fallen[LRG_GROUND_SOILS];   /* kg, for the picture */

	gchar              *save_id;
	GBytes             *saved;
};

static void lrg_ground_tool_component_saveable_init (LrgSaveableInterface *iface);
static void lrg_ground_tool_component_stateful_init (LrgSimStatefulInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgGroundToolComponent, lrg_ground_tool_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_ground_tool_component_saveable_init)
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL, lrg_ground_tool_component_stateful_init))

enum
{
	PROP_0,
	PROP_WIDTH,
	PROP_HEIGHT,
	PROP_CAPACITY,
	PROP_LOAD,
	PROP_FORCE,
	PROP_DEPTH,
	PROP_ARMS,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
stop_through (LrgGroundToolComponent *self)
{
	guint i;

	if (self->through != NULL)
	{
		_lrg_ground_component_let_through (self->through, self->body, FALSE);
		for (i = 0; i < MOST_ARMS; i++)
			_lrg_ground_component_let_through (self->through, self->more[i], FALSE);
		g_clear_weak_pointer (&self->through);
	}
	for (i = 0; i < MOST_ARMS; i++)
		self->more[i] = LRG_PHYSICS_NO_BODY;
	self->through_first = LRG_PHYSICS_NO_BODY;
}

static void
let_go (LrgGroundToolComponent *self)
{
	stop_through (self);
	if (self->physics != NULL)
	{
		if (lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (self->push)))
			(void) lrg_dynamics_world_remove_constraint (self->physics, LRG_PHYSICS_CONSTRAINT (self->push));
		g_clear_object (&self->physics);
	}
	g_clear_object (&self->push);
	self->body = LRG_PHYSICS_NO_BODY;
	self->known = FALSE;
	self->in_soil = FALSE;
}

/* The nearest body at the entity or above it */
static guint
find_body (LrgGroundToolComponent  *self,
           LrgEntity3D            **of)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	*of = NULL;
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		return LRG_PHYSICS_NO_BODY;
	for (; entity != NULL; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

		if (body != NULL)
		{
			*of = entity;
			return lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
		}
	}
	return LRG_PHYSICS_NO_BODY;
}

/* What carries the tool goes where it goes: the frame of a blade in its slot */
static void
take_arms (LrgGroundToolComponent *self,
           LrgEntity3D            *of)
{
	LrgEntity3D *entity = lrg_entity3d_get_parent (of);
	guint        n = 0;

	for (; entity != NULL && n < self->arms; entity = lrg_entity3d_get_parent (entity))
	{
		LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

		if (body == NULL)
			continue;
		self->more[n] = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
		_lrg_ground_component_let_through (self->through, self->more[n], TRUE);
		n++;
	}
}

static LrgGroundComponent *
find_ground (LrgGroundToolComponent *self)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (self->home, LRG_TYPE_GROUND_COMPONENT);
	guint                i;

	for (i = 0; i < all->len; i++)
		if (lrg_ground_component_get_ground (g_ptr_array_index (all, i)) != NULL)
			return g_ptr_array_index (all, i);
	return NULL;
}

static void
turn (const gdouble *q,
      const gdouble *v,
      gdouble       *out)
{
	const gdouble t[3] = { 2.0 * (q[1] * v[2] - q[2] * v[1]), 2.0 * (q[2] * v[0] - q[0] * v[2]), 2.0 * (q[0] * v[1] - q[1] * v[0]) };

	out[0] = v[0] + q[3] * t[0] + q[1] * t[2] - q[2] * t[1];
	out[1] = v[1] + q[3] * t[1] + q[2] * t[0] - q[0] * t[2];
	out[2] = v[2] + q[3] * t[2] + q[0] * t[1] - q[1] * t[0];
}

/* Where the edge is.  The body knows best where it is; from its entity comes only how the
 * tool sits on it. */
static gboolean
find_edge (LrgGroundToolComponent *self,
           LrgDynamicsWorld       *physics,
           LrgEntity3D            *of,
           LrgGroundEdge          *out,
           gdouble                 axes[3][3],
           gfloat                 *local)
{
	static const gdouble units[3][3] = { { 1.0, 0.0, 0.0 }, { 0.0, 1.0, 0.0 }, { 0.0, 0.0, 1.0 } };
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       at[3], base[3], turned[4], base_turned[4], p[3], q[4];
	gdouble      back[4], mine[4], place[4], v[3], beside[3], size;
	guint        k;

	if (!lrg_dynamics_world_get_position (physics, self->body, p, NULL) || !lrg_dynamics_world_get_orientation (physics, self->body, q, NULL))
		return FALSE;
	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_world_position (of, base);
	lrg_entity3d_get_world_rotation (entity, turned);
	lrg_entity3d_get_world_rotation (of, base_turned);
	for (k = 0; k < 3u; k++)
	{
		back[k] = (gdouble) -base_turned[k];
		v[k] = (gdouble) at[k] - (gdouble) base[k];
	}
	back[3] = (gdouble) base_turned[3];
	turn (back, v, beside);
	for (k = 0; k < 4u; k++)
	{
		mine[k] = (gdouble) turned[k];
		place[k] = (gdouble) q[k];
	}
	turn (place, beside, v);
	for (k = 0; k < 3u; k++)
	{
		local[k] = (gfloat) beside[k];
		out->at[k] = (gdouble) p[k] + v[k];
	}
	for (k = 0; k < 3u; k++)
	{
		turn (mine, units[k], v);
		turn (back, v, beside);
		turn (place, beside, axes[k]);
	}
	/* where it cuts to along the ground; a mouth that looks straight down has its face for that */
	size = sqrt (axes[0][0] * axes[0][0] + axes[0][2] * axes[0][2]);
	if (size > 0.2)
	{
		out->ahead[0] = axes[0][0] / size;
		out->ahead[1] = axes[0][2] / size;
	}
	else
	{
		size = sqrt (axes[1][0] * axes[1][0] + axes[1][2] * axes[1][2]) * (axes[0][1] < 0.0 ? 1.0 : -1.0);
		if (size == 0.0)
			return FALSE;
		out->ahead[0] = axes[1][0] / size;
		out->ahead[1] = axes[1][2] / size;
	}
	size = sqrt (axes[2][0] * axes[2][0] + axes[2][2] * axes[2][2]);
	out->tilt = size > 0.2 ? CLAMP (axes[2][1] / size, -2.0, 2.0) : 0.0;
	out->width = (gdouble) self->width;
	out->height = (gdouble) self->height;
	/* between its face and the ground behind it: a share leans back */
	{
		const gdouble back_along = -(axes[1][0] * out->ahead[0] + axes[1][2] * out->ahead[1]);

		out->rake = CLAMP (lrg_det_atan2 (axes[1][1], back_along), 0.3, 2.6);
		if (axes[1][1] < 0.0)
			out->rake = back_along > 0.0 ? 0.3 : 2.6;
	}
	return TRUE;
}

static void
put_saved (LrgGroundToolComponent *self)
{
	g_autoptr(GBytes)         saved = g_steal_pointer (&self->saved);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (saved);
	g_autoptr(GError)         error = NULL;

	if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, &error))
		g_warning ("ground-tool3d: what was saved does not fit: %s", error->message);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *before,
                        LrgDynamicsWorld *now)
{
	(void) before;
	(void) now;
	let_go (LRG_GROUND_TOOL_COMPONENT (client));
}

/* Before a step: how much the soil can hold it with */
static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (client);
	LrgEntity3D            *of;
	const guint             body = find_body (self, &of);
	LrgGroundComponent     *ground;
	LrgGroundEdge           edge;
	gdouble                 axes[3][3];
	gfloat                  gravity[3];
	guint                   k;

	(void) dt;
	if (body == LRG_PHYSICS_NO_BODY)
	{
		let_go (self);
		return;
	}
	if (body != self->body || physics != self->physics)
	{
		g_autoptr(GError) error = NULL;

		let_go (self);
		self->push = g_object_new (LRG_TYPE_GROUND_TOOL_PUSH, NULL);
		(void) lrg_physics_constraint_set_bodies (LRG_PHYSICS_CONSTRAINT (self->push), body, G_MAXUINT);
		if (!lrg_dynamics_world_add_constraint (physics, LRG_PHYSICS_CONSTRAINT (self->push), NULL, &error))
		{
			g_warning ("ground-tool3d: %s", error->message);
			g_clear_object (&self->push);
			return;
		}
		self->physics = g_object_ref (physics);
		self->body = body;
	}
	if (self->saved != NULL)
		put_saved (self);

	ground = find_ground (self);
	if (ground != self->through || (ground != NULL && _lrg_ground_component_get_first_body (ground) != self->through_first))
	{
		stop_through (self);
		if (ground != NULL)
		{
			g_set_weak_pointer (&self->through, ground);
			self->through_first = _lrg_ground_component_get_first_body (ground);
			_lrg_ground_component_let_through (ground, body, TRUE);
			take_arms (self, of);
		}
	}
	self->in_soil = FALSE;
	memset (&self->hold, 0, sizeof self->hold);
	if (!find_edge (self, physics, of, &edge, axes, self->push->at))
		return;
	if (!self->known)
	{
		self->was = edge;
		self->known = TRUE;
	}
	if (ground != NULL)
		self->in_soil = lrg_ground_feel_edge (lrg_ground_component_get_ground (ground), &edge, &self->hold);
	self->hold.back = CLAMP (self->hold.back, 0.0, FIRM);
	self->hold.down = CLAMP (self->hold.down, 0.0, FIRM);
	self->hold.up = CLAMP (self->hold.up, -FIRM, FIRM);
	for (k = 0; k < 3u; k++)
	{
		self->push->rows[0][k] = k == 1u ? 0.0f : (gfloat) -edge.ahead[k / 2u];
		self->push->rows[1][k] = k == 1u ? 1.0f : 0.0f;
	}
	self->push->rows[2][0] = (gfloat) -edge.ahead[1];
	self->push->rows[2][1] = 0.0f;
	self->push->rows[2][2] = (gfloat) edge.ahead[0];
	self->push->least[0] = self->push->least[1] = 0.0;
	self->push->most[0] = self->hold.back;
	self->push->most[1] = self->hold.down;
	self->push->most[2] = ASIDE * self->hold.back;
	self->push->least[2] = -self->push->most[2];
	self->push->lifts = self->hold.up;
	/* what it carries weighs in the middle of the bucket */
	lrg_dyn_world_get_gravity (physics, gravity);
	{
		gfloat  q[4];
		gdouble back[4], out[3], in[3];

		(void) lrg_dynamics_world_get_orientation (physics, body, q, NULL);
		for (k = 0; k < 3u; k++)
		{
			back[k] = (gdouble) -q[k];
			out[k] = (gdouble) self->height * (LOAD_UP * axes[1][k] - LOAD_IN * axes[0][k]);
		}
		back[3] = (gdouble) q[3];
		turn (back, out, in);
		for (k = 0; k < 3u; k++)
		{
			self->push->weight[k] = gravity[k] * (gfloat) self->load;
			self->push->middle[k] = self->push->at[k] + (gfloat) in[k];
		}
	}
}

/* How much of a load stays in a mouth that looks up or down by this sine */
static gdouble
keeps (gdouble looks)
{
	return CLAMP (1.0 - (-looks - STEEP) / (EMPTY - STEEP), 0.0, 1.0);
}

static void
spill (LrgGroundToolComponent *self,
       LrgGround              *ground,
       const LrgGroundEdge    *edge,
       gdouble                 looks,
       gdouble                 seconds)
{
	const gdouble stays = keeps (looks) * (gdouble) self->capacity;
	const gdouble falls = MIN (self->load - stays, MAX ((gdouble) self->capacity, self->load) * seconds / SPILLS);
	gdouble       part, load = 0.0;
	gdouble       fell;
	guint         i;

	if (!(falls > 0.0) || !(self->load > 0.0))
		return;
	part = falls / self->load;
	/* the last of it goes at once: nothing is lost in crumbs */
	if (self->load - falls < NOTHING || (stays <= 0.0 && part > 0.98))
		part = 1.0;
	for (i = 0; i < LRG_GROUND_SOILS; i++)
	{
		if (self->masses[i] <= 0.0)
			continue;
		fell = lrg_ground_pour (ground, edge->at[0] + 0.25 * edge->height * edge->ahead[0], edge->at[2] + 0.25 * edge->height * edge->ahead[1],
		                        0.4 * edge->width, i, part * self->masses[i]);
		self->masses[i] = MAX (self->masses[i] - fell, 0.0);
		self->fallen[i] = MIN (self->fallen[i] + fell, 2000.0);
		if (part == 1.0 && self->masses[i] < 1e-3)
			self->masses[i] = 0.0;
		load += self->masses[i];
	}
	self->load = load;
}

const gdouble *
_lrg_ground_tool_component_get_masses (LrgGroundToolComponent *self,
                                       LrgGround              *ground,
                                       gdouble                *load)
{
	*load = self->capacity > 0.0f ? self->load / (gdouble) self->capacity : 0.0;
	if (!(*load > 0.0) || self->through == NULL || lrg_ground_component_get_ground (self->through) != ground)
		return NULL;
	return self->masses;
}

gboolean
_lrg_ground_tool_component_take_fallen (LrgGroundToolComponent *self,
                                        LrgGround              *ground,
                                        gdouble                *masses)
{
	gdouble all = 0.0;
	guint   i;

	if (self->through == NULL || lrg_ground_component_get_ground (self->through) != ground)
		return FALSE;
	for (i = 0; i < LRG_GROUND_SOILS; i++)
	{
		all += masses[i] = self->fallen[i];
		self->fallen[i] = 0.0;
	}
	return all > 0.0;
}

/* After it: the soil goes where the edge went */
static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (client);
	LrgGround              *ground = self->through != NULL ? lrg_ground_component_get_ground (self->through) : NULL;
	LrgEntity3D            *of;
	LrgGroundEdge           edge;
	LrgGroundCut            cut;
	gdouble                 axes[3][3];
	gfloat                  local[3];
	guint                   i;

	if (self->push == NULL || !self->known || find_body (self, &of) != self->body || !find_edge (self, physics, of, &edge, axes, local))
		return;
	if (ground != NULL)
	{
		const gdouble room = MAX ((gdouble) self->capacity * keeps (axes[0][1]) - self->load, 0.0);

		(void) lrg_ground_move_edge (ground, &self->was, &edge, room, &cut);
		for (i = 0; i < LRG_GROUND_SOILS; i++)
			self->masses[i] += cut.masses[i];
		self->load += cut.taken;
		/* what stands before it keeps it in */
		if (!self->in_soil)
			spill (self, ground, &edge, axes[0][1], (gdouble) dt);
	}
	self->was = edge;
}

static const LrgPhysicsClientClass tool_client = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_ground_tool_component_world_entered (LrgComponent *component,
                                         LrgWorld3D   *world)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (component);

	self->home = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &tool_client);
}

static void
lrg_ground_tool_component_world_exited (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (component);

	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	let_go (self);
	self->home = NULL;
}

/* ==== saving ==== */

static const gchar *
lrg_ground_tool_component_get_state_id (LrgSimStateful *stateful)
{
	(void) stateful;
	return "ground-tool3d";
}

static void
lrg_ground_tool_component_save_state (LrgSimStateful *stateful,
                                      LrgStateBuffer *buffer)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (stateful);
	LrgBodyState            body;
	const gboolean          there = self->push != NULL && _lrg_body_state_get (self->physics, self->body, &body);
	guint                   i;

	lrg_state_buffer_write_uint32 (buffer, STATE_VERSION);
	for (i = 0; i < LRG_GROUND_SOILS; i++)
		lrg_state_buffer_write_double (buffer, self->masses[i]);
	lrg_state_buffer_write_boolean (buffer, there);
	if (!there)
		return;
	_lrg_body_state_write (&body, buffer);
	for (i = 0; i < ROWS; i++)
		lrg_state_buffer_write_double (buffer, self->push->impulse[i]);
	lrg_state_buffer_write_double (buffer, self->push->used);
}

static gboolean
lrg_ground_tool_component_load_state (LrgSimStateful  *stateful,
                                      LrgStateBuffer  *buffer,
                                      GError         **error)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (stateful);
	const guint32           version = lrg_state_buffer_read_uint32 (buffer);
	gdouble                 masses[LRG_GROUND_SOILS], impulse[ROWS] = { 0.0, 0.0, 0.0 }, used = 0.0, load = 0.0;
	gboolean                there, sane = version == STATE_VERSION;
	LrgBodyState            body, now;
	guint                   i;

	for (i = 0; i < LRG_GROUND_SOILS; i++)
	{
		masses[i] = lrg_state_buffer_read_double (buffer);
		sane = sane && masses[i] >= 0.0 && masses[i] <= 1e9;
		load += masses[i];
	}
	there = lrg_state_buffer_read_boolean (buffer);
	if (there)
	{
		_lrg_body_state_read (&body, buffer);
		for (i = 0; i < ROWS; i++)
		{
			impulse[i] = lrg_state_buffer_read_double (buffer);
			sane = sane && fabs (impulse[i]) <= 1e9;
		}
		used = lrg_state_buffer_read_double (buffer);
		sane = sane && used >= 0.0 && used <= 1.0;
	}
	if (!lrg_state_buffer_check (buffer, error))
		return FALSE;
	if (!sane || (there && (self->push == NULL || !_lrg_body_state_is_sane (&body) || !_lrg_body_state_get (self->physics, self->body, &now))))
	{
		g_set_error_literal (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE, "This is not the state of this tool");
		return FALSE;
	}
	if (there)
	{
		LrgEntity3D *of;
		gdouble      axes[3][3];
		gfloat       local[3];

		_lrg_body_state_put (self->physics, self->body, &body);
		memcpy (self->push->impulse, impulse, sizeof impulse);
		self->push->used = used;
		self->known = find_body (self, &of) == self->body && find_edge (self, self->physics, of, &self->was, axes, local);
	}
	memcpy (self->masses, masses, sizeof masses);
	self->load = load;
	return TRUE;
}

static void
lrg_ground_tool_component_stateful_init (LrgSimStatefulInterface *iface)
{
	iface->get_state_id = lrg_ground_tool_component_get_state_id;
	iface->save_state = lrg_ground_tool_component_save_state;
	iface->load_state = lrg_ground_tool_component_load_state;
}

static const gchar *
lrg_ground_tool_component_get_save_id (LrgSaveable *saveable)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (saveable);
	LrgEntity3D            *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "ground-tool";
	g_free (self->save_id);
	self->save_id = g_strconcat ("ground-tool-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_ground_tool_component_save (LrgSaveable     *saveable,
                                LrgSaveContext  *context,
                                GError         **error)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (saveable);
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

		lrg_ground_tool_component_save_state (LRG_SIM_STATEFUL (self), buffer);
		bytes = lrg_state_buffer_to_bytes (buffer);
	}
	data = g_bytes_get_data (bytes, &size);
	text = g_base64_encode (data, size);
	lrg_save_context_write_string (context, "tool", text);
	return TRUE;
}

static gboolean
lrg_ground_tool_component_load (LrgSaveable     *saveable,
                                LrgSaveContext  *context,
                                GError         **error)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (saveable);
	const gchar            *text = lrg_save_context_read_string (context, "tool", NULL);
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
lrg_ground_tool_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_ground_tool_component_get_save_id;
	iface->save = lrg_ground_tool_component_save;
	iface->load = lrg_ground_tool_component_load;
}

/* ==== the class ==== */

gdouble
lrg_ground_tool_component_get_load (LrgGroundToolComponent *self,
                                    gdouble                *masses)
{
	g_return_val_if_fail (LRG_IS_GROUND_TOOL_COMPONENT (self), 0.0);
	if (masses != NULL)
		memcpy (masses, self->masses, sizeof self->masses);
	return self->load;
}

gboolean
lrg_ground_tool_component_get_hold (LrgGroundToolComponent *self,
                                    LrgGroundHold          *hold)
{
	g_return_val_if_fail (LRG_IS_GROUND_TOOL_COMPONENT (self), FALSE);
	g_return_val_if_fail (hold != NULL, FALSE);
	*hold = self->hold;
	return self->in_soil;
}

static void
lrg_ground_tool_component_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WIDTH:
		g_value_set_float (value, self->width);
		break;
	case PROP_HEIGHT:
		g_value_set_float (value, self->height);
		break;
	case PROP_CAPACITY:
		g_value_set_float (value, self->capacity);
		break;
	case PROP_LOAD:
		g_value_set_float (value, (gfloat) self->load);
		break;
	case PROP_FORCE:
		g_value_set_float (value, self->push != NULL && self->in_soil ? (gfloat) (self->push->used * self->hold.back) : 0.0f);
		break;
	case PROP_DEPTH:
		g_value_set_float (value, (gfloat) self->hold.depth);
		break;
	case PROP_ARMS:
		g_value_set_uint (value, self->arms);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ground_tool_component_set_property (GObject      *object,
                                        guint         prop_id,
                                        const GValue *value,
                                        GParamSpec   *pspec)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_WIDTH:
		self->width = g_value_get_float (value);
		break;
	case PROP_HEIGHT:
		self->height = g_value_get_float (value);
		break;
	case PROP_CAPACITY:
		self->capacity = g_value_get_float (value);
		break;
	case PROP_ARMS:
		stop_through (self);
		self->arms = g_value_get_uint (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ground_tool_component_dispose (GObject *object)
{
	let_go (LRG_GROUND_TOOL_COMPONENT (object));
	G_OBJECT_CLASS (lrg_ground_tool_component_parent_class)->dispose (object);
}

static void
lrg_ground_tool_component_finalize (GObject *object)
{
	LrgGroundToolComponent *self = LRG_GROUND_TOOL_COMPONENT (object);

	g_free (self->save_id);
	g_clear_pointer (&self->saved, g_bytes_unref);
	G_OBJECT_CLASS (lrg_ground_tool_component_parent_class)->finalize (object);
}

static void
lrg_ground_tool_component_class_init (LrgGroundToolComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags  ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->get_property = lrg_ground_tool_component_get_property;
	object_class->set_property = lrg_ground_tool_component_set_property;
	object_class->dispose = lrg_ground_tool_component_dispose;
	object_class->finalize = lrg_ground_tool_component_finalize;
	component_class->world_entered = lrg_ground_tool_component_world_entered;
	component_class->world_exited = lrg_ground_tool_component_world_exited;

	/**
	 * LrgGroundToolComponent:width:
	 *
	 * Metres that the edge is long.
	 *
	 * Since: 0.47
	 */
	properties[PROP_WIDTH] = g_param_spec_float ("width", NULL, "Length of the edge (m)", 0.05f, 20.0f, 3.0f, rw);
	/**
	 * LrgGroundToolComponent:height:
	 *
	 * Metres that its face goes up; higher soil flows over it.
	 *
	 * Since: 0.47
	 */
	properties[PROP_HEIGHT] = g_param_spec_float ("height", NULL, "Height of the face (m)", 0.05f, 10.0f, 1.0f, rw);
	/**
	 * LrgGroundToolComponent:capacity:
	 *
	 * Kilograms that a bucket holds; 0 for a blade, which only pushes.
	 *
	 * Since: 0.47
	 */
	properties[PROP_CAPACITY] = g_param_spec_float ("capacity", NULL, "It can carry (kg); 0: a blade", 0.0f, 1e6f, 0.0f, rw);
	/**
	 * LrgGroundToolComponent:load:
	 *
	 * Kilograms that are in it.
	 *
	 * Since: 0.47
	 */
	properties[PROP_LOAD] = g_param_spec_float ("load", NULL, "It carries (kg)", 0.0f, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgGroundToolComponent:force:
	 *
	 * Newtons by which soil holds it back now.
	 *
	 * Since: 0.47
	 */
	properties[PROP_FORCE] = g_param_spec_float ("force", NULL, "Soil holds it back by (N)", 0.0f, G_MAXFLOAT, 0.0f, ro);
	/**
	 * LrgGroundToolComponent:depth:
	 *
	 * Metres of soil that stand at the edge.
	 *
	 * Since: 0.47
	 */
	properties[PROP_DEPTH] = g_param_spec_float ("depth", NULL, "Soil at the edge (m)", 0.0f, G_MAXFLOAT, 0.0f, ro);

	/**
	 * LrgGroundToolComponent:arms:
	 *
	 * How many bodies further up do not collide with the ground either: the push frame of a
	 * blade, which follows it into its slot.
	 *
	 * Since: 0.47
	 */
	properties[PROP_ARMS] = g_param_spec_uint ("arms", NULL, "Bodies above that go through the ground too", 0, MOST_ARMS, 0, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_ground_tool_component_init (LrgGroundToolComponent *self)
{
	self->width = 3.0f;
	self->height = 1.0f;
	self->body = self->through_first = LRG_PHYSICS_NO_BODY;
	self->more[0] = self->more[1] = self->more[2] = self->more[3] = LRG_PHYSICS_NO_BODY;
}

LrgGroundToolComponent *
lrg_ground_tool_component_new (gfloat width,
                               gfloat height,
                               gfloat capacity)
{
	return g_object_new (LRG_TYPE_GROUND_TOOL_COMPONENT, "width", (gdouble) width, "height", (gdouble) height, "capacity", (gdouble) capacity, NULL);
}
