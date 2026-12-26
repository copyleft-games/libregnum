/* lrg-strap-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStrapComponent, and the constraint a strap is for two bodies.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../physics/lrg-contact-solver.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-make-level-private.h"
#include "lrg-strap-component.h"
#include "lrg-substance-parts.h"

/* ==== what it does to two bodies ==== */

#define LRG_TYPE_STRAP_PULL (lrg_strap_pull_get_type ())
G_DECLARE_FINAL_TYPE (LrgStrapPull, lrg_strap_pull, LRG, STRAP_PULL, LrgPhysicsConstraint)

struct _LrgStrapPull
{
	LrgPhysicsConstraint parent_instance;

	LrgStrap *strap;                /* owned: a world may keep this for longer than the component */
	gfloat    at[2][3];             /* in the space of each body */
	gfloat    place[2][3];
	gfloat    way[3];
	gdouble   beyond;               /* m of it that are not between the two */
	gdouble   pull;                 /* N where they are now */
	gdouble   gives;                /* N s for each m/s they part with */
	gdouble   inverse;              /* m/s for each N s along it */
	gdouble   impulse;
	gboolean  active;
};

G_DEFINE_FINAL_TYPE (LrgStrapPull, lrg_strap_pull, LRG_TYPE_PHYSICS_CONSTRAINT)

static gdouble
yields_to (const LrgSolverBody *body,
           const gfloat        *place,
           const gfloat        *way)
{
	gfloat arm[3];
	gfloat turn[3];
	gfloat spun[3];
	guint  k;

	for (k = 0; k < 3; k++)
		arm[k] = place[k] - body->position[k];
	turn[0] = arm[1] * way[2] - arm[2] * way[1];
	turn[1] = arm[2] * way[0] - arm[0] * way[2];
	turn[2] = arm[0] * way[1] - arm[1] * way[0];
	lrg_solver_body_mul_inv_inertia (body, turn, spun);
	return (gdouble) body->inv_mass + turn[0] * spun[0] + turn[1] * spun[1] + turn[2] * spun[2];
}

static void
lrg_strap_pull_setup (LrgPhysicsConstraint *constraint,
                      LrgSolverBody        *a,
                      LrgSolverBody        *b,
                      gfloat                dt)
{
	LrgStrapPull *self = LRG_STRAP_PULL (constraint);
	gdouble       distance = 0.0;
	gdouble       stiffness = 0.0;
	gdouble       swing;
	gdouble       later;
	guint         k;

	self->active = FALSE;
	if (self->strap == NULL)
		return;
	lrg_solver_body_local_to_world (a, self->at[0], self->place[0]);
	lrg_solver_body_local_to_world (b, self->at[1], self->place[1]);
	for (k = 0; k < 3; k++)
	{
		self->way[k] = self->place[1][k] - self->place[0][k];
		distance += (gdouble) self->way[k] * self->way[k];
	}
	distance = sqrt (distance);
	if (distance < 1e-6 || dt <= 0.0f)
		return;
	for (k = 0; k < 3; k++)
		self->way[k] /= (gfloat) distance;
	self->pull = lrg_strap_get_pull (self->strap, distance + self->beyond, &stiffness);
	self->inverse = yields_to (a, self->place[0], self->way) + yields_to (b, self->place[1], self->way);
	if (self->inverse <= 0.0 || (self->pull <= 0.0 && stiffness <= 0.0))
		return;
	/* Where a swing takes many steps the pull of the place they are in keeps its
	 * energy; where it takes few, the pull of where they will be keeps it from
	 * running away.  Four straps on a crate swing twice as fast as one. */
	swing = dt * sqrt (stiffness * self->inverse);
	later = CLAMP (2.0 * swing - 0.6, 0.0, 1.0);
	self->gives = dt * (later * dt * stiffness + 0.05 * sqrt (stiffness / self->inverse));
	self->pull *= dt;
	self->active = TRUE;
}

static void
apply (LrgStrapPull  *self,
       LrgSolverBody *a,
       LrgSolverBody *b,
       gdouble        impulse)
{
	gfloat push[3];
	guint  k;

	for (k = 0; k < 3; k++)
		push[k] = (gfloat) (impulse * self->way[k]);
	lrg_solver_body_apply_impulse (b, push, self->place[1]);
	for (k = 0; k < 3; k++)
		push[k] = -push[k];
	lrg_solver_body_apply_impulse (a, push, self->place[0]);
}

static void
lrg_strap_pull_warm_start (LrgPhysicsConstraint *constraint,
                           LrgSolverBody        *a,
                           LrgSolverBody        *b,
                           gfloat                ratio)
{
	LrgStrapPull *self = LRG_STRAP_PULL (constraint);

	if (!self->active)
	{
		self->impulse = 0.0;
		return;
	}
	self->impulse *= ratio;
	apply (self, a, b, self->impulse);
}

static gboolean
lrg_strap_pull_solve_velocity (LrgPhysicsConstraint *constraint,
                               LrgSolverBody        *a,
                               LrgSolverBody        *b,
                               gfloat                dt)
{
	LrgStrapPull *self = LRG_STRAP_PULL (constraint);
	gfloat        v[2][3];
	gdouble       parting = 0.0;
	gdouble       next;
	guint         k;

	if (!self->active)
		return FALSE;
	lrg_solver_body_get_point_velocity (a, self->place[0], v[0]);
	lrg_solver_body_get_point_velocity (b, self->place[1], v[1]);
	for (k = 0; k < 3; k++)
		parting += (gdouble) (v[1][k] - v[0][k]) * self->way[k];
	/* the impulse is -(pull + gives v), with v that which comes of it; and it
	 * never pushes */
	next = self->impulse - (self->impulse + self->pull + self->gives * parting) / (1.0 + self->gives * self->inverse);
	next = MIN (next, 0.0);
	parting = next - self->impulse;
	self->impulse = next;
	apply (self, a, b, parting);
	return fabs (parting) > 1e-9;
}

static gboolean
lrg_strap_pull_solve_position (LrgPhysicsConstraint *constraint,
                               LrgSolverBody        *a,
                               LrgSolverBody        *b,
                               gfloat                dt,
                               gfloat                baumgarte)
{
	return FALSE;
}

static void
lrg_strap_pull_reset_warm_start (LrgPhysicsConstraint *constraint)
{
	LRG_STRAP_PULL (constraint)->impulse = 0.0;
}

static void
lrg_strap_pull_finalize (GObject *object)
{
	g_clear_object (&LRG_STRAP_PULL (object)->strap);
	G_OBJECT_CLASS (lrg_strap_pull_parent_class)->finalize (object);
}

static void
lrg_strap_pull_class_init (LrgStrapPullClass *klass)
{
	LrgPhysicsConstraintClass *constraint_class = LRG_PHYSICS_CONSTRAINT_CLASS (klass);

	G_OBJECT_CLASS (klass)->finalize = lrg_strap_pull_finalize;
	constraint_class->setup = lrg_strap_pull_setup;
	constraint_class->warm_start = lrg_strap_pull_warm_start;
	constraint_class->solve_velocity = lrg_strap_pull_solve_velocity;
	constraint_class->solve_position = lrg_strap_pull_solve_position;
	constraint_class->reset_warm_start = lrg_strap_pull_reset_warm_start;
}

static void
lrg_strap_pull_init (LrgStrapPull *self)
{
}

/* ==== the component ==== */

struct _LrgStrapComponent
{
	LrgComponent  parent_instance;

	gchar        *material;
	gchar        *guid;
	gfloat        from[3];
	gfloat        to[3];
	gfloat        width;
	gfloat        thickness;
	gfloat        make[3];
	gfloat        length;
	gfloat        preload;
	gfloat        frayed;
	gfloat        frayed_at;
	guint         segments;
	gboolean      lively;
	gboolean      collides;
	gfloat        shaking;
	gfloat        shaking_low;
	gfloat        shaking_high;
	gboolean      sounds;
	gfloat        panel_size;
	gfloat        panel_thickness;
	gfloat        turn;                 /* radians, about its line; only seen */
	gchar        *panel;

	MakeBodies    bodies;
	LrgStuff     *stuff;            /* said by lrg_strap_component_set_stuff() */
	LrgStrap     *strap;
	LrgStrapPull *pull;             /* on what it is fastened to, or goes over first */
	LrgStrapPull *second;           /* from what it goes over on; NULL: nothing in its way */
	gchar        *over_guid;
	LrgEntity3D  *over;             /* weak */
	guint         over_body;
	gfloat        edge_radius;
	MakeSwitch    power;
	gdouble       loudness;
	gdouble       heard;            /* s since its sound was handed on */
	gboolean      drawn;            /* as it is now */
	gboolean      snapped;
	gdouble       last_far[3];          /* where its other end was */
	gboolean      placed;               /* that is known */
	gboolean      lost;                 /* what that hung on is gone, and that half with it */
	gfloat        normal[3];        /* of the wall it pulls at, in the space of its body */
	gchar        *past;
	gchar        *save_id;
};

static void lrg_strap_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgStrapComponent, lrg_strap_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_strap_component_saveable_init))

enum
{
	PROP_0,
	PROP_MATERIAL,
	PROP_TARGET_GUID,
	PROP_FROM_X,
	PROP_FROM_Y,
	PROP_FROM_Z,
	PROP_TO_X,
	PROP_TO_Y,
	PROP_TO_Z,
	PROP_WIDTH,
	PROP_THICKNESS,
	PROP_TURN,
	PROP_STIFFNESS_SHARE,
	PROP_STRENGTH_SHARE,
	PROP_MASS_SHARE,
	PROP_LENGTH,
	PROP_PRELOAD,
	PROP_FRAYED,
	PROP_FRAYED_AT,
	PROP_SEGMENTS,
	PROP_LIVELY,
	PROP_COLLIDES,
	PROP_SHAKING,
	PROP_SHAKING_LOW,
	PROP_SHAKING_HIGH,
	PROP_SOUNDS,
	PROP_PANEL_SIZE,
	PROP_PANEL_THICKNESS,
	PROP_PANEL_MATERIAL,
	PROP_OVER_GUID,
	PROP_EDGE_RADIUS,
	PROP_TENSION,
	PROP_WHOLE,
	N_PROPS
};

enum
{
	SIGNAL_SNAPPED,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

static void
drop_one (LrgStrapComponent  *self,
          LrgStrapPull      **pull)
{
	if (*pull == NULL)
		return;
	if (self->bodies.physics != NULL && lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (*pull)))
		lrg_dynamics_world_remove_constraint (self->bodies.physics, LRG_PHYSICS_CONSTRAINT (*pull));
	/* within a step a world keeps it: then it pulls no more */
	g_clear_object (&(*pull)->strap);
	g_clear_object (pull);
}

static void
drop_pull (LrgStrapComponent *self)
{
	drop_one (self, &self->pull);
	drop_one (self, &self->second);
}

static void
forget_over (LrgStrapComponent *self)
{
	if (self->over != NULL)
		g_object_remove_weak_pointer (G_OBJECT (self->over), (gpointer *) &self->over);
	self->over = NULL;
}

static void
read_past (LrgStrapComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autoptr(GError)         error = NULL;

	if (self->strap == NULL || self->past == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	if (!lrg_strap_load_state (self->strap, buffer, &error))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a strap was saved otherwise: %s", error->message);
	self->snapped = lrg_strap_get_snapped (self->strap, NULL);
	self->drawn = FALSE;
	g_clear_pointer (&self->past, g_free);
}

static void
write_past (LrgStrapComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	if (self->strap == NULL)
		return;
	lrg_strap_save_state (self->strap, buffer);
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
}

/* The body it is on: that of its entity, or of the first one above that has one. */
static LrgEntity3D *
holder_of (LrgStrapComponent *self)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

	while (entity != NULL && lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) == NULL &&
	       lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D) == NULL)
		entity = lrg_entity3d_get_parent (entity);
	return entity;
}

/* What it pulls at: the face of the box its start is on, or a wall of
 * `panel-size`. */
static void
make_plate (LrgStrapComponent *self)
{
	LrgEntity3D         *holder = holder_of (self);
	g_autoptr(GPtrArray) colliders = holder != NULL ? lrg_entity3d_get_components_of_type (holder, LRG_TYPE_COLLIDER_COMPONENT3D) : NULL;
	g_autoptr(LrgStuff)  wall = lrg_stuff_find (self->panel);
	LrgSoundingPlate     plate;
	gfloat               size[3] = { 1.0f, 0.8f, 1.0f };
	gfloat               at[2] = { 0.34f, 0.31f };
	gfloat               nearest = G_MAXFLOAT;
	guint                i;
	guint                k;

	memset (self->normal, 0, sizeof self->normal);
	for (i = 0; self->panel_size <= 0.0f && colliders != NULL && i < colliders->len; i++)
	{
		LrgColliderComponent3D *collider = g_ptr_array_index (colliders, i);
		gfloat                  half[3];
		gfloat                  offset[3];

		if (lrg_collider_component3d_get_kind (collider) != LRG_COLLIDER3D_BOX)
			continue;
		lrg_collider_component3d_get_half_extents (collider, half);
		lrg_collider_component3d_get_offset (collider, offset);
		for (k = 0; k < 3; k++)
		{
			const gfloat out = self->from[k] - offset[k];
			const guint  u = (k + 1u) % 3u;
			const guint  v = (k + 2u) % 3u;

			/* rounding decides nothing: of two faces it is as near to, the larger */
			if (fabsf (half[k] - fabsf (out)) > nearest - 1e-4f)
				continue;
			nearest = fabsf (half[k] - fabsf (out));
			size[0] = 2.0f * half[u];
			size[1] = 2.0f * half[v];
			at[0] = CLAMP (0.5f + 0.5f * (self->from[u] - offset[u]) / half[u], 0.03f, 0.97f);
			at[1] = CLAMP (0.5f + 0.5f * (self->from[v] - offset[v]) / half[v], 0.03f, 0.97f);
			memset (self->normal, 0, sizeof self->normal);
			self->normal[k] = out < 0.0f ? -1.0f : 1.0f;
		}
	}
	if (self->panel_size > 0.0f)
	{
		size[0] = self->panel_size;
		size[1] = 0.8f * self->panel_size;
	}
	lrg_sounding_plate_init (&plate, wall, size[0], size[1], self->panel_thickness);
	plate.at_x = at[0];
	plate.at_y = at[1];
	lrg_strap_set_plate (self->strap, 1, &plate);
}

static void
make_strap (LrgStrapComponent *self,
            gdouble            distance)
{
	g_autoptr(LrgStuff) stuff = self->stuff != NULL ? lrg_stuff_copy (self->stuff) : lrg_stuff_find (self->material);
	gdouble             length = self->length;

	GObject            *thing = G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)));
	const gdouble       stretch = MAX (lrg_substance_part_get_setting (thing, "joints", "strap-stretch"), 1e-6);
	const gdouble       stiffness = self->make[0] / stretch;

	if (stuff == NULL)
		stuff = lrg_stuff_find ("polyester-yarn");
	if (stuff == NULL)
		stuff = lrg_stuff_new ();
	self->strap = lrg_strap_new (stuff, MAX (distance, 1e-3), self->width, self->thickness);
	lrg_strap_set_make (self->strap, stiffness, self->make[1] * self->power.factor, self->make[2]);
	lrg_strap_set_pace (self->strap, lrg_substance_part_get_setting (thing, "joints", "strap-damping"), lrg_substance_part_get_setting (thing, "joints", "strap-ageing"),
	                    lrg_substance_part_get_setting (thing, "joints", "strap-sawing"));
	lrg_strap_set_creaks (self->strap, lrg_substance_part_get_setting (thing, "joints", "strap-creaks"));
	self->loudness = lrg_substance_part_get_setting (thing, "joints", "strap-loudness");
	if (length <= 0.0)
	{
		/* as long as it takes to pull with the preload there */
		const gdouble area = (gdouble) self->width * self->thickness * (self->width == self->thickness ? 0.25 * G_PI : 1.0);
		const gdouble section = MAX (lrg_stuff_ask_or (stuff, "stiffness", 1e10) * area * stiffness, 1e-6);

		length = distance / (1.0 + self->preload / section);
	}
	lrg_strap_set_length (self->strap, length);
	lrg_strap_set_segments (self->strap, self->segments);
	if (self->over != NULL)
	{
		/* what it goes over saws at it if it is hard */
		g_autoptr(LrgStuff) under = _lrg_make_stuff_of (self->over);

		lrg_strap_set_edge (self->strap, self->edge_radius, under != NULL ? lrg_stuff_ask_or (under, "hardness", 0.0) : 0.0);
	}
	lrg_strap_set_lively (self->strap, self->lively);
	lrg_strap_set_shaking (self->strap, self->shaking, self->shaking_low, self->shaking_high);
	lrg_strap_cut (self->strap, self->frayed_at, self->frayed);
	if (self->sounds)
		make_plate (self);
	read_past (self);
}

static void
set_boxes (LrgStrapComponent *self)
{
	static const gfloat one[3] = { 1.0f, 1.0f, 1.0f };
	LrgEntity3D        *sides[3];
	guint               n = 0;
	guint               s;
	guint               i;

	sides[0] = holder_of (self);
	sides[1] = self->bodies.target;
	/* what it goes over it lies on already */
	sides[2] = self->second == NULL ? self->over : NULL;
	for (s = 0; s < 3 && self->collides; s++)
	{
		g_autoptr(GPtrArray) colliders = sides[s] != NULL ? lrg_entity3d_get_components_of_type (sides[s], LRG_TYPE_COLLIDER_COMPONENT3D) : NULL;

		for (i = 0; colliders != NULL && i < colliders->len && n < 8; i++)
		{
			LrgColliderComponent3D *collider = g_ptr_array_index (colliders, i);
			gfloat                  local[16];
			gfloat                  world[16];
			gfloat                  all[16];
			gfloat                  half[3];
			gfloat                  at[3];
			gfloat                  turn[4];

			if (lrg_collider_component3d_get_kind (collider) != LRG_COLLIDER3D_BOX || lrg_collider_component3d_get_trigger (collider))
				continue;
			lrg_collider_component3d_get_half_extents (collider, half);
			lrg_collider_component3d_get_local_transform (collider, NULL, at, turn);
			lrg_math3d_compose_quat (at, turn, one, local);
			lrg_entity3d_get_world_matrix (sides[s], world);
			lrg_math3d_multiply (world, local, all);
			lrg_strap_set_box (self->strap, n++, all, half);
		}
	}
	for (; n < 8; n++)
		lrg_strap_set_box (self->strap, n, NULL, NULL);
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (client);

	(void) old_physics;
	drop_pull (self);
	self->bodies.physics = new_physics;
}

/* Bodies and the places on them; FALSE while one of the two is missing. */
static gboolean
find_ends (LrgStrapComponent *self,
           gdouble            ends[2][3])
{
	LrgEntity3D  *holder = holder_of (self);
	LrgComponent *beside = holder != NULL ? lrg_entity3d_get_component (holder, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;

	if (holder != NULL && beside == NULL)
		beside = lrg_entity3d_get_component (holder, LRG_TYPE_COLLIDER_COMPONENT3D);
	if (beside == NULL || (!_lrg_make_find_bodies (&self->bodies, beside, self->guid) &&
	                       (self->over_guid == NULL || self->bodies.near == LRG_PHYSICS_NO_BODY || self->bodies.near != self->bodies.far)))
		return FALSE;
	_lrg_make_body_point (&self->bodies, self->bodies.near, self->from, ends[0]);
	_lrg_make_body_point (&self->bodies, self->bodies.far, self->to, ends[1]);
	return TRUE;
}

/* The body it goes over, if it is to; FALSE while that is missing. */
static gboolean
find_over (LrgStrapComponent *self)
{
	self->over_body = LRG_PHYSICS_NO_BODY;
	if (self->over_guid == NULL || *self->over_guid == '\0')
		return TRUE;
	if (self->over == NULL)
	{
		self->over = lrg_world3d_find_by_guid (self->bodies.world, self->over_guid);
		if (self->over == NULL)
			return FALSE;
		g_object_add_weak_pointer (G_OBJECT (self->over), (gpointer *) &self->over);
	}
	self->over_body = _lrg_make_body_of (self->over);
	return self->over_body != LRG_PHYSICS_NO_BODY;
}

/* Where it bends on its way from @ends[0] to @ends[1]. */
static guint
find_bends (LrgStrapComponent *self,
            gdouble            ends[2][3],
            gdouble           *out)
{
	LrgPhysicsShape    *shape = self->over_body != LRG_PHYSICS_NO_BODY ? lrg_dynamics_world_get_shape (self->bodies.physics, self->over_body) : NULL;
	LrgPhysicsSettings  settings;
	gdouble             corners[3u * 66u];
	gdouble             over[3];
	gdouble             frame[3][3];
	gdouble             dot = 0.0;
	gdouble             size;
	gfloat              turned[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	guint               n = 0;
	guint               i;
	guint               k;

	if (shape == NULL || !lrg_physics_shape_is_convex (shape))
		return 0;
	lrg_dynamics_world_get_settings (self->bodies.physics, &settings);
	for (k = 0; k < 3; k++)
	{
		frame[0][k] = ends[1][k] - ends[0][k];
		over[k] = -settings.gravity[k];
	}
	if (make_length (over) <= 0.0)
		over[1] = 1.0;
	/* what it is wound round is seen from the way it goes: along, over and across.  A
	 * drum that turns looks the same then. */
	for (k = 0; k < 3; k++)
		dot += frame[0][k] * over[k];
	size = MAX (make_length (frame[0]), 1e-9);
	for (k = 0; k < 3; k++)
	{
		frame[0][k] /= size;
		frame[1][k] = over[k] - dot / size * frame[0][k];
	}
	size = make_length (frame[1]);
	if (size < 1e-6)
		return 0;
	for (k = 0; k < 3; k++)
		frame[1][k] /= size;
	for (k = 0; k < 3; k++)
		frame[2][k] = frame[0][(k + 1u) % 3u] * frame[1][(k + 2u) % 3u] - frame[0][(k + 2u) % 3u] * frame[1][(k + 1u) % 3u];
	lrg_dynamics_world_get_orientation (self->bodies.physics, self->over_body, turned, NULL);
	for (k = 0; k < 3; k++)
		turned[k] = -turned[k];
	/* what is farthest out in many directions: all corners of a box, enough of others */
	for (i = 0; i < 66u; i++)
	{
		const gdouble high = i < 64u ? 1.0 - (2.0 * (i / 8u) + 1.0) / 8.0 : (i == 64u ? 1.0 : -1.0);
		const gdouble wide = sqrt (MAX (1.0 - high * high, 0.0));
		const gdouble turn = 2.0 * G_PI * (i % 8u) / 8.0;
		gfloat        world[3];
		gfloat        way[3];
		gfloat        at[3];
		guint         j;

		for (k = 0; k < 3; k++)
			world[k] = (gfloat) (wide * cos (turn) * frame[0][k] + high * frame[1][k] + wide * sin (turn) * frame[2][k]);
		lrg_math3d_quat_rotate_vector (turned, world, way);
		if (!lrg_physics_shape_support (shape, way, at))
			return 0;
		_lrg_make_body_point (&self->bodies, self->over_body, at, corners + 3u * n);
		for (j = 0; j < n; j++)
			if (fabs (corners[3u * j] - corners[3u * n]) + fabs (corners[3u * j + 1u] - corners[3u * n + 1u]) + fabs (corners[3u * j + 2u] - corners[3u * n + 2u]) < 1e-5)
				break;
		n += j == n;
	}
	return lrg_strap_find_way (ends[0], ends[1], corners, n, over, out, LRG_STRAP_MOST_BENDS);
}

static void
set_pull (LrgStrapComponent  *self,
          LrgStrapPull      **pull,
          guint               a,
          const gfloat       *at_a,
          guint               b,
          const gfloat       *at_b,
          gdouble             beyond)
{
	if (*pull != NULL)
	{
		guint is[2];

		g_object_get (*pull, "body-a", &is[0], "body-b", &is[1], NULL);
		if (is[0] != a || is[1] != b || !lrg_physics_constraint_get_in_world (LRG_PHYSICS_CONSTRAINT (*pull)))
		{
			drop_one (self, pull);
		}
	}
	if (*pull == NULL)
	{
		*pull = g_object_new (LRG_TYPE_STRAP_PULL, "body-a", a, "body-b", b, NULL);
		if (!lrg_dynamics_world_add_constraint (self->bodies.physics, LRG_PHYSICS_CONSTRAINT (*pull), NULL, NULL))
		{
			g_clear_object (pull);
			return;
		}
	}
	g_set_object (&(*pull)->strap, self->strap);
	(*pull)->beyond = beyond;
	memcpy ((*pull)->at[0], at_a, sizeof (*pull)->at[0]);
	memcpy ((*pull)->at[1], at_b, sizeof (*pull)->at[1]);
}

/* What it pulls at in the coming step: its two ends, or each of them and what it goes
 * over, which both ends of it press down. */
static void
set_pulls (LrgStrapComponent *self,
           gdouble            ends[2][3],
           const gdouble     *bends,
           guint              n_bends)
{
	gdouble all = 0.0;
	gdouble first = 0.0;
	gdouble last = 0.0;
	gfloat  at[2][3];
	guint   i;

	if (self->snapped)
	{
		drop_pull (self);
		return;
	}
	if (n_bends == 0)
	{
		if (self->second != NULL)
			drop_pull (self);
		if (self->bodies.near != self->bodies.far)
			set_pull (self, &self->pull, self->bodies.near, self->from, self->bodies.far, self->to, 0.0);
		return;
	}
	if (self->second == NULL)
		drop_pull (self);
	for (i = 0; i <= n_bends; i++)
	{
		const gdouble *a = i == 0 ? ends[0] : bends + 3u * (i - 1u);
		const gdouble *b = i == n_bends ? ends[1] : bends + 3u * i;
		const gdouble  way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		const gdouble  length = make_length (way);

		all += length;
		if (i == 0)
			first = length;
		if (i == n_bends)
			last = length;
	}
	for (i = 0; i < 2; i++)
	{
		const gdouble *p = bends + (i == 0 ? 0u : 3u * (n_bends - 1u));
		const gfloat   world[3] = { (gfloat) p[0], (gfloat) p[1], (gfloat) p[2] };

		_lrg_make_to_body (&self->bodies, self->over_body, world, at[i]);
	}
	if (self->bodies.near != self->over_body)
		set_pull (self, &self->pull, self->bodies.near, self->from, self->over_body, at[0], all - first);
	if (self->bodies.far != self->over_body)
		set_pull (self, &self->second, self->over_body, at[1], self->bodies.far, self->to, all - last);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (client);
	gdouble            ends[2][3];
	gdouble            bends[3u * LRG_STRAP_MOST_BENDS];
	guint              n_bends;
	guint              i;

	(void) dt;
	self->bodies.physics = physics;
	if (_lrg_make_switch_changed (&self->power, G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "joints") && self->power.on && self->strap != NULL)
	{
		write_past (self);
		g_clear_object (&self->strap);
	}
	if (!self->power.on)
	{
		drop_pull (self);
		return;
	}
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)) || !lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (LRG_COMPONENT (self))) ||
	    !find_ends (self, ends) || !find_over (self))
	{
		drop_pull (self);
		return;
	}
	n_bends = find_bends (self, ends, bends);
	if (self->strap == NULL)
	{
		const gdouble *a = ends[0];
		gdouble        all = 0.0;

		for (i = 0; i <= n_bends; i++)
		{
			const gdouble *b = i == n_bends ? ends[1] : bends + 3u * i;
			const gdouble  way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };

			all += make_length (way);
			a = b;
		}
		make_strap (self, all);
	}
	if (self->strap == NULL)
		return;
	set_pulls (self, ends, bends, n_bends);
}

/* The bends into the strap, ends the other way round as in client_post_step(). */
static void
bend_strap (LrgStrapComponent *self,
            const gdouble     *bends,
            guint              n)
{
	gdouble back[3u * LRG_STRAP_MOST_BENDS];
	guint   i;

	for (i = 0; i < n; i++)
		memcpy (back + 3u * i, bends + 3u * (n - 1u - i), 3u * sizeof (gdouble));
	lrg_strap_set_bends (self->strap, back, n);
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgStrapComponent  *self = LRG_STRAP_COMPONENT (client);
	LrgPhysicsSettings  settings;
	gdouble             ends[2][3];
	gdouble             gravity[3];
	gboolean            snapped;
	gdouble             bends[3u * LRG_STRAP_MOST_BENDS];
	guint               k;

	if (!self->power.on || self->strap == NULL)
		return;
	if (find_ends (self, ends))
	{
		memcpy (self->last_far, ends[1], sizeof self->last_far);
		self->placed = TRUE;
		self->lost = FALSE;
	}
	else if (self->snapped && self->placed && self->bodies.target == NULL && holder_of (self) != NULL)
	{
		/* its near half still hangs there */
		self->bodies.near = _lrg_make_body_of (holder_of (self));
		if (self->bodies.near == LRG_PHYSICS_NO_BODY)
			return;
		_lrg_make_body_point (&self->bodies, self->bodies.near, self->from, ends[0]);
		memcpy (ends[1], self->last_far, sizeof self->last_far);
		self->lost = TRUE;
	}
	else
		return;
	if (!find_over (self))
		return;
	lrg_dynamics_world_get_settings (physics, &settings);
	for (k = 0; k < 3; k++)
		gravity[k] = settings.gravity[k];
	lrg_strap_set_gravity (self->strap, gravity);
	if (self->lively || self->snapped)
		set_boxes (self);
	/* The strap goes from the far end to the near one, for what is shaken is the
	 * deck, which is mostly the far one, and what is heard the crate.  Ends are
	 * the other way round here. */
	bend_strap (self, bends, self->snapped ? 0 : find_bends (self, ends, bends));
	lrg_strap_set_ends (self->strap, ends[1], ends[0]);
	if (self->sounds)
	{
		static const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
		gdouble             normal[3];
		gdouble             middle[3];

		_lrg_make_body_point (&self->bodies, self->bodies.near, self->normal, normal);
		_lrg_make_body_point (&self->bodies, self->bodies.near, zero, middle);
		for (k = 0; k < 3; k++)
			normal[k] -= middle[k];
		lrg_strap_set_normal (self->strap, 1, normal);
	}
	snapped = lrg_strap_step (self->strap, dt);
	/* somebody may have cut it through between two steps */
	snapped = snapped || (!self->snapped && lrg_strap_get_snapped (self->strap, NULL));
	self->drawn = FALSE;
	self->heard += dt;
	if (self->sounds && (self->heard >= 0.045 || snapped))
	{
		LrgAirPulse *sound;

		/* its start is the far end: listen at the near one */
		sound = lrg_strap_make_sound (self->strap, 1, lrg_world3d_get_fixed_time (self->bodies.world) + dt - self->heard);
		if (sound != NULL && self->loudness != 1.0)
			sound = _lrg_make_louder (sound, self->loudness);
		_lrg_make_emit (self->bodies.world, sound);
		self->heard = 0.0;
	}
	if (snapped)
	{
		self->snapped = TRUE;
		drop_pull (self);
		g_signal_emit (self, signals[SIGNAL_SNAPPED], 0);
	}
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

/* ==== how it looks ==== */

/* A band, or a round bar, along points in the space of the entity. */
static void
add_band (LrgMeshData *mesh,
          GArray      *uvs,            /* across, and along: both in widths */
          gfloat       (*p)[3],
          guint        n,
          gfloat       width,
          gfloat       thickness,
          gfloat       narrow_from,
          gfloat       narrow_to,
          const gfloat *flat)
{
	const guint round = width == thickness ? 8u : 4u;
	gfloat      side[3] = { flat[0], flat[1], flat[2] };
	gfloat      gone = 0.0f;
	guint       i;
	guint       j;
	guint       k;

	for (i = 0; i < n; i++)
	{
		const gfloat *a = p[i > 0 ? i - 1u : 0];
		const gfloat *b = p[i + 1u < n ? i + 1u : n - 1u];
		const gfloat  s = n > 1 ? (gfloat) i / (gfloat) (n - 1u) : 0.0f;
		const gfloat  part = narrow_from + s * (narrow_to - narrow_from);
		gfloat        way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
		gfloat        up[3];
		gfloat        length = MAX (sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-9f);
		gfloat        along;

		for (k = 0; k < 3; k++)
			way[k] /= length;
		/* the way across is carried along, so that it does not twist by itself */
		along = side[0] * way[0] + side[1] * way[1] + side[2] * way[2];
		for (k = 0; k < 3; k++)
			side[k] -= along * way[k];
		length = sqrtf (side[0] * side[0] + side[1] * side[1] + side[2] * side[2]);
		if (length < 1e-4f)
		{
			side[0] = way[1];
			side[1] = -way[0];
			side[2] = 0.0f;
			length = sqrtf (side[0] * side[0] + side[1] * side[1]);
			if (length < 1e-4f)
			{
				side[0] = 1.0f;
				length = 1.0f;
			}
		}
		for (k = 0; k < 3; k++)
			side[k] /= length;
		up[0] = way[1] * side[2] - way[2] * side[1];
		up[1] = way[2] * side[0] - way[0] * side[2];
		up[2] = way[0] * side[1] - way[1] * side[0];
		if (i > 0)
			gone += sqrtf ((p[i][0] - p[i - 1u][0]) * (p[i][0] - p[i - 1u][0]) + (p[i][1] - p[i - 1u][1]) * (p[i][1] - p[i - 1u][1]) + (p[i][2] - p[i - 1u][2]) * (p[i][2] - p[i - 1u][2]));
		for (j = 0; j < round * 2u; j++)
		{
			/* every corner twice, for edges that are sharp */
			const guint  corner = ((j + 1u) / 2u) % round;
			const gfloat turn = 2.0f * (gfloat) G_PI * ((gfloat) corner + 0.5f) / (gfloat) round;
			const gfloat x = round == 4u ? (cosf (turn) > 0.0f ? 0.5f : -0.5f) * width * part : 0.5f * width * part * cosf (turn);
			const gfloat y = round == 4u ? (sinf (turn) > 0.0f ? 0.5f : -0.5f) * thickness : 0.5f * thickness * part * sinf (turn);
			const guint  vertex = lrg_mesh_data_add_vertex (mesh, p[i][0] + x * side[0] + y * up[0], p[i][1] + x * side[1] + y * up[1], p[i][2] + x * side[2] + y * up[2]);
			const gfloat uv[2] = { round == 4u ? x / width + 0.5f : (gfloat) ((j + 1u) / 2u) / (gfloat) round, gone / MAX (width, 1e-5f) };

			g_array_append_vals (uvs, uv, 2);
			if (i > 0 && j % 2u == 1u)
				lrg_mesh_data_add_quad (mesh, vertex - 2u * round - 1u, vertex - 2u * round, vertex, vertex - 1u);
		}
	}
}

/* Threads that stand out where it is frayed or torn. */
static void
add_threads (LrgStrapComponent *self,
             LrgMeshData       *mesh,
             GArray            *uvs,
             const gfloat      *at,
             const gfloat      *way,
             const gfloat      *flat,
             const gfloat      *down,
             gfloat             share,
             guint64            seed)
{
	const guint n = (guint) (18.0f * share);
	guint       i;
	guint       j;
	guint       k;

	for (i = 0; i < n; i++)
	{
		const gfloat off = ((gfloat) make_unit (&seed) - 0.5f) * self->width;
		const gfloat length = self->width * (0.4f + 1.3f * (gfloat) make_unit (&seed));
		const gfloat aside = 1.6f * ((gfloat) make_unit (&seed) - 0.5f);
		const gfloat out = 1.2f * ((gfloat) make_unit (&seed) - 0.5f);
		gfloat       p[4][3];

		for (j = 0; j < 4; j++)
		{
			const gfloat s = (gfloat) j / 3.0f;

			for (k = 0; k < 3; k++)
				p[j][k] = at[k] + off * flat[k] + length * s * (way[k] + aside * s * flat[k] + 0.5f * s * s * down[k] + out * s * (way[(k + 1u) % 3u] * flat[(k + 2u) % 3u] - way[(k + 2u) % 3u] * flat[(k + 1u) % 3u]));
		}
		add_band (mesh, uvs, p, 4, 0.03f * self->width, 0.03f * self->width, 1.0f, 0.5f, flat);
	}
}

static void
lrg_strap_component_late_update (LrgComponent *component,
                                 gfloat        delta)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (component);
	LrgEntity3D       *entity = lrg_component_get_entity (component);
	LrgComponent      *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	LrgMeshData       *mesh;
	g_autoptr(GArray)  uvs = NULL;
	gfloat             p[129][3];
	gfloat             flat[3];
	gfloat             down[3];
	gfloat             origin[3];
	gfloat             way[3];
	gfloat             length;
	gfloat             whole;
	guint              n;
	guint              cut;
	guint              i;
	guint              k;

	(void) delta;
	/* a body draws itself; a strap needs an entity of its own */
	if (renderer == NULL || self->strap == NULL || self->drawn || holder_of (self) == entity)
		return;
	self->drawn = TRUE;
	n = lrg_strap_get_n_points (self->strap);
	cut = lrg_strap_get_break (self->strap);
	for (i = 0; i < n; i++)
	{
		gdouble at[3];
		gfloat  world[3];

		lrg_strap_get_point (self->strap, i, at, NULL);
		for (k = 0; k < 3; k++)
			world[k] = (gfloat) at[k];
		lrg_entity3d_inverse_transform_point (entity, world, p[i]);
	}
	/* its flat side is down, or towards where it goes aside */
	origin[0] = origin[2] = 0.0f;
	origin[1] = -1.0f;
	{
		gfloat zero[3] = { 0.0f, 0.0f, 0.0f };
		gfloat a[3];
		gfloat b[3];

		lrg_entity3d_inverse_transform_point (entity, origin, a);
		lrg_entity3d_inverse_transform_point (entity, zero, b);
		for (k = 0; k < 3; k++)
			down[k] = a[k] - b[k];
	}
	for (k = 0; k < 3; k++)
		way[k] = p[1][k] - p[0][k];
	flat[0] = way[1] * down[2] - way[2] * down[1];
	flat[1] = way[2] * down[0] - way[0] * down[2];
	flat[2] = way[0] * down[1] - way[1] * down[0];
	length = sqrtf (flat[0] * flat[0] + flat[1] * flat[1] + flat[2] * flat[2]);
	for (k = 0; k < 3; k++)
		flat[k] = length > 1e-5f ? flat[k] / length : (k == 0 ? 1.0f : 0.0f);
	if (self->turn != 0.0f)
	{
		gfloat other[3];

		length = MAX (sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-9f);
		other[0] = (way[1] * flat[2] - way[2] * flat[1]) / length;
		other[1] = (way[2] * flat[0] - way[0] * flat[2]) / length;
		other[2] = (way[0] * flat[1] - way[1] * flat[0]) / length;
		for (k = 0; k < 3; k++)
			flat[k] = flat[k] * cosf (self->turn) + other[k] * sinf (self->turn);
	}
	mesh = lrg_mesh_data_new ();
	uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	whole = (gfloat) lrg_strap_get_whole (self->strap);
	if (self->snapped)
	{
		if (cut > 0 && !self->lost)
			add_band (mesh, uvs, p, cut + 1u, self->width, self->thickness, 1.0f, 1.0f, flat);
		if (cut + 2u < n)
			add_band (mesh, uvs, p + cut + 1u, n - cut - 1u, self->width, self->thickness, 1.0f, 1.0f, flat);
		for (i = 0; i < 2; i++)
		{
			const guint at = i == 0 ? cut : cut + 1u;
			const guint from = i == 0 ? (cut > 0 ? cut - 1u : 0) : MIN (cut + 2u, n - 1u);

			if (i == 0 && self->lost)
				continue;
			length = 0.0f;
			for (k = 0; k < 3; k++)
			{
				way[k] = p[at][k] - p[from][k];
				length += way[k] * way[k];
			}
			for (k = 0; k < 3; k++)
				way[k] /= MAX (sqrtf (length), 1e-6f);
			if (length > 0.0f)
				add_threads (self, mesh, uvs, p[at], way, flat, down, 1.0f, 11u + i);
		}
	}
	else if (whole >= 0.999f)
		add_band (mesh, uvs, p, n, self->width, self->thickness, 1.0f, 1.0f, flat);
	else
	{
		/* the middle of the weak segment is narrower, with loose threads */
		gfloat waist[3][3];

		for (k = 0; k < 3; k++)
		{
			waist[0][k] = p[cut][k];
			waist[1][k] = 0.5f * (p[cut][k] + p[cut + 1u][k]);
			waist[2][k] = p[cut + 1u][k];
			way[k] = p[cut + 1u][k] - p[cut][k];
		}
		add_band (mesh, uvs, p, cut + 1u, self->width, self->thickness, 1.0f, 1.0f, flat);
		add_band (mesh, uvs, waist, 2, self->width, self->thickness, 1.0f, whole, flat);
		add_band (mesh, uvs, waist + 1, 2, self->width, self->thickness, whole, 1.0f, flat);
		add_band (mesh, uvs, p + cut + 1u, n - cut - 1u, self->width, self->thickness, 1.0f, 1.0f, flat);
		length = MAX (sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-6f);
		for (i = 0; i < 2; i++)
		{
			for (k = 0; k < 3; k++)
				way[k] = (p[cut + 1u][k] - p[cut][k]) / length * (i == 0 ? 0.6f : -0.6f);
			add_threads (self, mesh, uvs, waist[1], way, flat, down, 1.0f - whole, 11u + i);
		}
	}
	(void) lrg_mesh_data_set_uvs (mesh, (const gfloat *) (gpointer) uvs->data, uvs->len);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

/* ==== the object ==== */

static void
lrg_strap_component_world_entered (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (component);

	self->bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &client_class);
}

static void
lrg_strap_component_world_exited (LrgComponent *component,
                                  LrgWorld3D   *world)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (component);

	drop_pull (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->bodies.world = NULL;
	self->bodies.physics = NULL;
	_lrg_make_forget_target (&self->bodies);
	forget_over (self);
}

LrgStrapComponent *
lrg_strap_component_new (void)
{
	return g_object_new (LRG_TYPE_STRAP_COMPONENT, NULL);
}

void
lrg_strap_component_set_stuff (LrgStrapComponent *self,
                               const LrgStuff    *stuff)
{
	g_return_if_fail (LRG_IS_STRAP_COMPONENT (self));
	lrg_stuff_free (self->stuff);
	self->stuff = stuff != NULL ? lrg_stuff_copy (stuff) : NULL;
	lrg_strap_component_repair (self);
}

LrgStrap *
lrg_strap_component_get_strap (LrgStrapComponent *self)
{
	g_return_val_if_fail (LRG_IS_STRAP_COMPONENT (self), NULL);
	return self->strap;
}

void
lrg_strap_component_repair (LrgStrapComponent *self)
{
	g_return_if_fail (LRG_IS_STRAP_COMPONENT (self));
	drop_pull (self);
	g_clear_object (&self->strap);
	g_clear_pointer (&self->past, g_free);
	self->snapped = FALSE;
	self->drawn = FALSE;
	self->heard = 0.0;
}

static const gchar *
lrg_strap_component_get_save_id (LrgSaveable *saveable)
{
	LrgStrapComponent *self = (LrgStrapComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "strap", &self->save_id);
}

static gboolean
lrg_strap_component_save (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	LrgStrapComponent *self = (LrgStrapComponent *) saveable;

	(void) error;
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	return TRUE;
}

static gboolean
lrg_strap_component_load (LrgSaveable     *saveable,
                          LrgSaveContext  *context,
                          GError         **error)
{
	LrgStrapComponent *self = (LrgStrapComponent *) saveable;

	(void) error;
	g_free (self->past);
	self->past = g_strdup (lrg_save_context_read_string (context, "past", NULL));
	/* it was saved before it had borne anything: it is new */
	if (self->past == NULL)
		lrg_strap_component_repair (self);
	read_past (self);
	return TRUE;
}

static void
lrg_strap_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_strap_component_get_save_id;
	iface->save = lrg_strap_component_save;
	iface->load = lrg_strap_component_load;
}

static void
lrg_strap_component_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MATERIAL: g_value_set_string (value, self->material); break;
	case PROP_TARGET_GUID: g_value_set_string (value, self->guid); break;
	case PROP_FROM_X: g_value_set_float (value, self->from[0]); break;
	case PROP_FROM_Y: g_value_set_float (value, self->from[1]); break;
	case PROP_FROM_Z: g_value_set_float (value, self->from[2]); break;
	case PROP_TO_X: g_value_set_float (value, self->to[0]); break;
	case PROP_TO_Y: g_value_set_float (value, self->to[1]); break;
	case PROP_TO_Z: g_value_set_float (value, self->to[2]); break;
	case PROP_WIDTH: g_value_set_float (value, self->width); break;
	case PROP_THICKNESS: g_value_set_float (value, self->thickness); break;
	case PROP_TURN: g_value_set_float (value, self->turn * 180.0f / (gfloat) G_PI); break;
	case PROP_STIFFNESS_SHARE: g_value_set_float (value, self->make[0]); break;
	case PROP_STRENGTH_SHARE: g_value_set_float (value, self->make[1]); break;
	case PROP_MASS_SHARE: g_value_set_float (value, self->make[2]); break;
	case PROP_LENGTH: g_value_set_float (value, self->length); break;
	case PROP_PRELOAD: g_value_set_float (value, self->preload); break;
	case PROP_FRAYED: g_value_set_float (value, self->frayed); break;
	case PROP_FRAYED_AT: g_value_set_float (value, self->frayed_at); break;
	case PROP_SEGMENTS: g_value_set_uint (value, self->segments); break;
	case PROP_LIVELY: g_value_set_boolean (value, self->lively); break;
	case PROP_COLLIDES: g_value_set_boolean (value, self->collides); break;
	case PROP_SHAKING: g_value_set_float (value, self->shaking); break;
	case PROP_SHAKING_LOW: g_value_set_float (value, self->shaking_low); break;
	case PROP_SHAKING_HIGH: g_value_set_float (value, self->shaking_high); break;
	case PROP_SOUNDS: g_value_set_boolean (value, self->sounds); break;
	case PROP_PANEL_SIZE: g_value_set_float (value, self->panel_size); break;
	case PROP_PANEL_THICKNESS: g_value_set_float (value, self->panel_thickness); break;
	case PROP_PANEL_MATERIAL: g_value_set_string (value, self->panel); break;
	case PROP_OVER_GUID: g_value_set_string (value, self->over_guid); break;
	case PROP_EDGE_RADIUS: g_value_set_float (value, self->edge_radius); break;
	case PROP_TENSION: g_value_set_float (value, self->strap != NULL ? (gfloat) lrg_strap_get_tension (self->strap) : 0.0f); break;
	case PROP_WHOLE: g_value_set_float (value, self->strap != NULL ? (gfloat) lrg_strap_get_whole (self->strap) : 1.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_strap_component_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_MATERIAL: g_free (self->material); self->material = g_value_dup_string (value); break;
	case PROP_TARGET_GUID: g_free (self->guid); self->guid = g_value_dup_string (value); break;
	case PROP_FROM_X: self->from[0] = g_value_get_float (value); break;
	case PROP_FROM_Y: self->from[1] = g_value_get_float (value); break;
	case PROP_FROM_Z: self->from[2] = g_value_get_float (value); break;
	case PROP_TO_X: self->to[0] = g_value_get_float (value); break;
	case PROP_TO_Y: self->to[1] = g_value_get_float (value); break;
	case PROP_TO_Z: self->to[2] = g_value_get_float (value); break;
	case PROP_WIDTH: self->width = g_value_get_float (value); break;
	case PROP_THICKNESS: self->thickness = g_value_get_float (value); break;
	case PROP_TURN: self->turn = g_value_get_float (value) * (gfloat) G_PI / 180.0f; self->drawn = FALSE; break;
	case PROP_STIFFNESS_SHARE: self->make[0] = g_value_get_float (value); break;
	case PROP_STRENGTH_SHARE: self->make[1] = g_value_get_float (value); break;
	case PROP_MASS_SHARE: self->make[2] = g_value_get_float (value); break;
	case PROP_LENGTH: self->length = g_value_get_float (value); break;
	case PROP_PRELOAD: self->preload = g_value_get_float (value); break;
	case PROP_FRAYED: self->frayed = g_value_get_float (value); break;
	case PROP_FRAYED_AT: self->frayed_at = g_value_get_float (value); break;
	case PROP_SEGMENTS: self->segments = g_value_get_uint (value); break;
	case PROP_LIVELY: self->lively = g_value_get_boolean (value); break;
	case PROP_COLLIDES: self->collides = g_value_get_boolean (value); break;
	case PROP_SHAKING: self->shaking = g_value_get_float (value); break;
	case PROP_SHAKING_LOW: self->shaking_low = g_value_get_float (value); break;
	case PROP_SHAKING_HIGH: self->shaking_high = g_value_get_float (value); break;
	case PROP_SOUNDS: self->sounds = g_value_get_boolean (value); break;
	case PROP_PANEL_SIZE: self->panel_size = g_value_get_float (value); break;
	case PROP_PANEL_THICKNESS: self->panel_thickness = g_value_get_float (value); break;
	case PROP_PANEL_MATERIAL: g_free (self->panel); self->panel = g_value_dup_string (value); break;
	case PROP_OVER_GUID: g_free (self->over_guid); self->over_guid = g_value_dup_string (value); forget_over (self); break;
	case PROP_EDGE_RADIUS: self->edge_radius = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (self->strap == NULL)
	{
		if (prop_id == PROP_TARGET_GUID)
			_lrg_make_forget_target (&self->bodies);
		return;
	}
	/* what may change while it hangs there; anything else makes a new one */
	switch (prop_id)
	{
	case PROP_LIVELY:
		lrg_strap_set_lively (self->strap, self->lively);
		break;
	case PROP_LENGTH:
		if (self->length > 0.0f)
			lrg_strap_set_length (self->strap, self->length);
		break;
	case PROP_SHAKING:
	case PROP_SHAKING_LOW:
	case PROP_SHAKING_HIGH:
		lrg_strap_set_shaking (self->strap, self->shaking, self->shaking_low, self->shaking_high);
		break;
	case PROP_COLLIDES:
	case PROP_TURN:
		break;
	default:
		if (prop_id == PROP_TARGET_GUID)
			_lrg_make_forget_target (&self->bodies);
		lrg_strap_component_repair (self);
	}
}

static void
lrg_strap_component_finalize (GObject *object)
{
	LrgStrapComponent *self = LRG_STRAP_COMPONENT (object);

	drop_pull (self);
	_lrg_make_forget_target (&self->bodies);
	forget_over (self);
	g_clear_object (&self->strap);
	g_free (self->over_guid);
	lrg_stuff_free (self->stuff);
	g_free (self->material);
	g_free (self->guid);
	g_free (self->panel);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_strap_component_parent_class)->finalize (object);
}

static void
lrg_strap_component_class_init (LrgStrapComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_strap_component_finalize;
	object_class->get_property = lrg_strap_component_get_property;
	object_class->set_property = lrg_strap_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_strap_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_strap_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_strap_component_late_update;

	/**
	 * LrgStrapComponent:material:
	 *
	 * The name of what it is made of (lrg_stuff_set_finder()); polyester yarn when
	 * nobody knows it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is made of", NULL, flags);

	/**
	 * LrgStrapComponent:target-guid:
	 *
	 * The entity its other end is fastened to; empty for the level itself.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The other entity", NULL, flags);

	/**
	 * LrgStrapComponent:from-x:
	 *
	 * Its start in the space of the body it is on, x in metres.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FROM_X] = g_param_spec_float ("from-x", NULL, "Its start, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgStrapComponent:from-y:
	 *
	 * Its start, y.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FROM_Y] = g_param_spec_float ("from-y", NULL, "Its start, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgStrapComponent:from-z:
	 *
	 * Its start, z.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FROM_Z] = g_param_spec_float ("from-z", NULL, "Its start, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgStrapComponent:to-x:
	 *
	 * Its end in the space of the target, or of the level, x in metres.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "Its end, x", -G_MAXFLOAT, G_MAXFLOAT, 1.0f, flags);

	/**
	 * LrgStrapComponent:to-y:
	 *
	 * Its end, y.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "Its end, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgStrapComponent:to-z:
	 *
	 * Its end, z.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "Its end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgStrapComponent:width:
	 *
	 * Metres; the same as #LrgStrapComponent:thickness for a round one.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WIDTH] = g_param_spec_float ("width", NULL, "Metres", 0.0001f, 10.0f, 0.05f, flags);

	/**
	 * LrgStrapComponent:thickness:
	 *
	 * Metres.
	 *
	 * Since: 0.38
	 */
	properties[PROP_THICKNESS] = g_param_spec_float ("thickness", NULL, "Metres", 0.0001f, 10.0f, 0.0025f, flags);

	/**
	 * LrgStrapComponent:turn:
	 *
	 * How far its flat side is turned about its own line, in degrees; at 0 it lies
	 * flat.  Only the looks change.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TURN] = g_param_spec_float ("turn", NULL, "Degrees about its line", -180.0f, 180.0f, 0.0f, flags);

	/**
	 * LrgStrapComponent:stiffness-share:
	 *
	 * Its stiffness by that of solid material: see lrg_strap_set_make().
	 *
	 * Since: 0.38
	 */
	properties[PROP_STIFFNESS_SHARE] = g_param_spec_float ("stiffness-share", NULL, "By that of solid material", 0.0001f, 10.0f, 0.4f, flags);

	/**
	 * LrgStrapComponent:strength-share:
	 *
	 * Its strength by that of solid material.
	 *
	 * Since: 0.38
	 */
	properties[PROP_STRENGTH_SHARE] = g_param_spec_float ("strength-share", NULL, "By that of solid material", 0.0001f, 10.0f, 0.4f, flags);

	/**
	 * LrgStrapComponent:mass-share:
	 *
	 * Its mass by that of solid material.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MASS_SHARE] = g_param_spec_float ("mass-share", NULL, "By that of solid material", 0.0001f, 10.0f, 0.7f, flags);

	/**
	 * LrgStrapComponent:length:
	 *
	 * Metres without load; 0 for as long as its ends are apart, wound in until it
	 * pulls with #LrgStrapComponent:preload.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "Metres, 0: taut", 0.0f, 100000.0f, 0.0f, flags);

	/**
	 * LrgStrapComponent:preload:
	 *
	 * Newtons a ratchet has given it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_PRELOAD] = g_param_spec_float ("preload", NULL, "Newtons", 0.0f, 1e9f, 0.0f, flags);

	/**
	 * LrgStrapComponent:frayed:
	 *
	 * The share of its strands that is cut from the start.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FRAYED] = g_param_spec_float ("frayed", NULL, "Share of its strands", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgStrapComponent:frayed-at:
	 *
	 * Where along it that is.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FRAYED_AT] = g_param_spec_float ("frayed-at", NULL, "Where, 0 to 1", 0.0f, 1.0f, 0.5f, flags);

	/**
	 * LrgStrapComponent:segments:
	 *
	 * How finely it is cut.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SEGMENTS] = g_param_spec_uint ("segments", NULL, "Segments", 4, 128, 16, flags);

	/**
	 * LrgStrapComponent:lively:
	 *
	 * Whether it swings and is heard; without, it only pulls.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LIVELY] = g_param_spec_boolean ("lively", NULL, "Moves by itself", TRUE, flags);

	/**
	 * LrgStrapComponent:collides:
	 *
	 * Whether it lies on and slaps against the box colliders of the two it is
	 * fastened to.
	 *
	 * Since: 0.38
	 */
	properties[PROP_COLLIDES] = g_param_spec_boolean ("collides", NULL, "Lies on boxes", TRUE, flags);

	/**
	 * LrgStrapComponent:shaking:
	 *
	 * What the place of its end is shaken with, by an engine or a road, in m/s2 root
	 * mean square.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SHAKING] = g_param_spec_float ("shaking", NULL, "m/s2", 0.0f, 100000.0f, 0.0f, flags);

	/**
	 * LrgStrapComponent:shaking-low:
	 *
	 * The lowest note of that.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SHAKING_LOW] = g_param_spec_float ("shaking-low", NULL, "Hz", 0.5f, 5000.0f, 20.0f, flags);

	/**
	 * LrgStrapComponent:shaking-high:
	 *
	 * The highest note of that.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SHAKING_HIGH] = g_param_spec_float ("shaking-high", NULL, "Hz", 0.5f, 5000.0f, 90.0f, flags);

	/**
	 * LrgStrapComponent:sounds:
	 *
	 * Whether it is heard.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SOUNDS] = g_param_spec_boolean ("sounds", NULL, "Is heard", TRUE, flags);

	/**
	 * LrgStrapComponent:panel-size:
	 *
	 * Metres of the wall or deck it pulls at, for how that sounds; 0 for the face
	 * of the box its entity collides as.
	 *
	 * Since: 0.38
	 */
	properties[PROP_PANEL_SIZE] = g_param_spec_float ("panel-size", NULL, "Metres, 0: its box", 0.0f, 50.0f, 0.0f, flags);

	/**
	 * LrgStrapComponent:panel-thickness:
	 *
	 * Metres that wall is thick.
	 *
	 * Since: 0.38
	 */
	properties[PROP_PANEL_THICKNESS] = g_param_spec_float ("panel-thickness", NULL, "Metres", 0.0001f, 2.0f, 0.018f, flags);

	/**
	 * LrgStrapComponent:panel-material:
	 *
	 * The name of what that wall is made of; wood when nobody knows it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_PANEL_MATERIAL] = g_param_spec_string ("panel-material", NULL, "What that wall is made of", NULL, flags);

	/**
	 * LrgStrapComponent:over-guid:
	 *
	 * A third entity, or one of the two, that it goes over on its way: a crate on a deck
	 * with both ends of the strap at the deck.  Its body may be of any convex shape.  The
	 * strap goes round it on the upper side and presses it down.  Empty: straight.
	 *
	 * Since: 0.38
	 */
	properties[PROP_OVER_GUID] = g_param_spec_string ("over-guid", NULL, "What it goes over", NULL, flags);

	/**
	 * LrgStrapComponent:edge-radius:
	 *
	 * Metres: how round the edges are that it goes over.  Sharp ones saw through it, the
	 * faster the harder they are and the more it slides to and fro.
	 *
	 * Since: 0.38
	 */
	properties[PROP_EDGE_RADIUS] = g_param_spec_float ("edge-radius", NULL, "Metres", 0.00001f, 100.0f, 0.005f, flags);

	/**
	 * LrgStrapComponent:tension:
	 *
	 * Newtons in it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TENSION] = g_param_spec_float ("tension", NULL, "Newtons in it", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgStrapComponent:whole:
	 *
	 * The share of its strands that hold.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WHOLE] = g_param_spec_float ("whole", NULL, "Share of its strands", 0.0f, 1.0f, 1.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgStrapComponent::snapped:
	 * @self: an #LrgStrapComponent
	 *
	 * It is in two.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_strap_component_init (LrgStrapComponent *self)
{
	self->to[0] = 1.0f;
	self->width = 0.05f;
	self->thickness = 0.0025f;
	self->make[0] = self->make[1] = 0.4f;
	self->make[2] = 0.7f;
	self->frayed_at = 0.5f;
	self->segments = 16;
	self->lively = self->collides = self->sounds = TRUE;
	self->shaking_low = 20.0f;
	self->shaking_high = 90.0f;
	self->panel_thickness = 0.018f;
	self->edge_radius = 0.005f;
	self->loudness = 1.0;
}
