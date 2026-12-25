/* lrg-swimmer-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSwimmerComponent: a capsule in the physics that LrgSwimmer pushes in water
 * and legs push on land.  It stands upright all the time; how the body lies is
 * shown by the entity alone.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-swimmer-component.h"
#include "lrg-swimmer-private.h"
#include "lrg-ocean-component-private.h"
#include "../air/lrg-air-flow-component-private.h"
#include "../air/lrg-air-gas-private.h"
#include "../core/lrg-math3d.h"
#include "../liquid/lrg-liquid-component-private.h"
#include "../person/lrg-person-component.h"
#include "../save/lrg-saveable.h"
#include "../save/lrg-save-context.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"

#define NOBODY   (G_MAXUINT)
#define RADIUS   (0.22f)
#define REACH    (0.75f)       /* m above the water, or above the hips on land */

struct _LrgSwimmerComponent
{
	LrgComponent       parent_instance;

	/* the properties */
	gfloat             mass;
	gfloat             height;
	gfloat             fat;
	gfloat             clothes;
	gfloat             clothes_air;
	gfloat             neoprene;
	gfloat             load;
	gfloat             load_volume;
	gfloat             bottle;
	gfloat             bottle_pressure;
	gboolean           fins;
	gfloat             training;
	gfloat             water_temperature;
	gfloat             walk_speed;
	gboolean           hold_breath;

	LrgSwimmer        *swimmer;
	gboolean           changed;
	gboolean           refilled;       /* the bottle is another one */
	gboolean           dressed;        /* and so are the clothes */
	LrgWorld3D        *home;           /* weak */
	LrgDynamicsWorld  *physics;
	LrgPhysicsShape   *shape;
	LrgLiquidFloating *floats;
	guint              body;
	gfloat             center[3];
	gfloat             speed[3];       /* of the next body: m/s */
	gfloat             way[3];
	gfloat             effort;
	gfloat             heading;        /* radians, x towards -z like the entity's turn */
	gfloat             lie[4];         /* the turn that is shown */
	gfloat             swim;           /* 0 on land .. 1 */
	gboolean           standing;
	guint              ground;

	gboolean           climbs;
	guint              ledge;          /* the body it belongs to */
	gfloat             edge[3];        /* in the space of that body, or the world */
	gfloat             outside[3];     /* where one hangs beside it, there too */
	gfloat             above;          /* m that the feet are below it */
	gfloat             clings;         /* 0 .. 1, how much of the climb is shown */
	gfloat             climbed;        /* s */
	gchar             *save_id;
	gchar             *saved;
	OceanVoice         breath;
	gfloat             was_under;
	gfloat             due;            /* bubbles */

	GWeakRef           air;            /* LrgAirFlowComponent */
	guint              air_wait;
	gboolean           elsewhere;      /* breathes what a room has */
};

static void lrg_swimmer_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSwimmerComponent, lrg_swimmer_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_swimmer_component_saveable_init))

enum
{
	PROP_0,
	PROP_MASS,
	PROP_HEIGHT,
	PROP_FAT,
	PROP_CLOTHES,
	PROP_CLOTHES_AIR,
	PROP_NEOPRENE,
	PROP_LOAD,
	PROP_LOAD_VOLUME,
	PROP_BOTTLE,
	PROP_BOTTLE_PRESSURE,
	PROP_FINS,
	PROP_TRAINING,
	PROP_WATER_TEMPERATURE,
	PROP_WALK_SPEED,
	PROP_HOLD_BREATH,
	N_PROPS
};

static GParamSpec *props[N_PROPS];

/* ==========================================================================
 * The body
 * ========================================================================== */

static void
drop_body (LrgSwimmerComponent *self)
{
	_lrg_ocean_voice_stop (&self->breath);
	if (self->physics != NULL && self->body != NOBODY)
		lrg_dynamics_world_remove_body (self->physics, self->body, NULL);
	self->body = NOBODY;
	self->climbs = FALSE;
	self->standing = FALSE;
	g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
	g_clear_object (&self->physics);
	g_clear_object (&self->shape);
}

static void
apply (LrgSwimmerComponent *self)
{
	if (self->dressed)
		lrg_swimmer_set_clothes (self->swimmer, self->clothes, self->clothes_air, self->neoprene);
	lrg_swimmer_set_load (self->swimmer, self->load, self->load_volume);
	/* only what is new: a diver who turns to other water has breathed from it */
	if (self->refilled)
		lrg_swimmer_set_bottle (self->swimmer, self->bottle, self->bottle_pressure, 0.21f, 0.0f);
	lrg_swimmer_set_fins (self->swimmer, self->fins);
	lrg_swimmer_set_training (self->swimmer, self->training);
	lrg_swimmer_set_surroundings (self->swimmer, 101325.0f, 0.2095f, self->water_temperature);
	self->changed = self->refilled = self->dressed = FALSE;
}

static gboolean
ensure_body (LrgSwimmerComponent *self,
             LrgWorld3D          *world,
             LrgEntity3D         *entity)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);

	if (self->swimmer == NULL)
	{
		self->swimmer = lrg_swimmer_new (self->mass, self->height, self->fat);
		self->changed = self->refilled = self->dressed = TRUE;
	}
	if (self->changed)
		apply (self);
	if (self->saved != NULL)
	{
		if (!_lrg_swimmer_from_text (self->swimmer, self->saved))
			g_warning ("LrgSwimmerComponent: the saved body cannot be read, so it is as new");
		g_clear_pointer (&self->saved, g_free);
	}
	if (self->physics != physics || self->home != world)
	{
		drop_body (self);
		g_set_weak_pointer (&self->home, world);
		g_set_object (&self->physics, physics);
	}
	if (physics == NULL)
		return FALSE;
	if (self->body != NOBODY)
	{
		LrgDynamicsBodyKind kind;

		if (lrg_dynamics_world_get_body_kind (physics, self->body, &kind, NULL))
			return TRUE;
		/* somebody took it away */
		self->body = NOBODY;
		g_clear_pointer (&self->floats, _lrg_liquid_floating_leave);
		g_clear_object (&self->shape);
	}
	{
		const gfloat h = lrg_swimmer_get_height (self->swimmer);
		const gfloat y[3] = { 0.0f, 1.0f, 0.0f };
		const gfloat z[3] = { 0.0f, 0.0f, 1.0f };
		gfloat       p[3];
		gfloat       q[4];
		gfloat       up[3];
		gfloat       side[3];
		guint        k;

		lrg_entity3d_get_world_position (entity, p);
		lrg_entity3d_get_world_rotation (entity, q);
		if (!isfinite (p[0]) || !isfinite (p[1]) || !isfinite (p[2]) || !isfinite (q[0] + q[1] + q[2] + q[3]))
			return FALSE;
		/* The entity is at the feet of a body that may lie, with its head down
		 * even (show()): the middle is along the body, and only the axis across
		 * says where it heads. */
		lrg_math3d_quat_rotate_vector (q, y, up);
		lrg_math3d_quat_rotate_vector (q, z, side);
		self->heading = atan2f (side[0], side[2]);
		for (k = 0; k < 3; k++)
			p[k] += 0.5f * h * up[k];
		memcpy (self->lie, q, sizeof q);
		if (up[1] < 0.7f)
			self->swim = 1.0f;
		self->shape = lrg_physics_shape_new_capsule (RADIUS, 0.5f * h - RADIUS);
		if (!lrg_dynamics_world_add_body (physics, self->shape, LRG_DYNAMICS_BODY_DYNAMIC, lrg_swimmer_get_mass (self->swimmer), p, NULL, &self->body,
		                                  NULL))
		{
			self->body = NOBODY;
			return FALSE;
		}
		memcpy (self->center, p, sizeof p);
		lrg_dynamics_world_set_linear_velocity (physics, self->body, self->speed, NULL);
		memset (self->speed, 0, sizeof self->speed);
		/* it does not fall over, and its legs do the rubbing */
		lrg_dynamics_world_set_inertia_diagonal (physics, self->body, 1e6f, 1e6f, 1e6f, NULL);
		lrg_dynamics_world_set_body_material (physics, self->body, 0.0f, 0.0f, NULL);
		lrg_dynamics_world_set_allow_sleep (physics, self->body, FALSE, NULL);
		lrg_dynamics_world_set_damping (physics, self->body, 0.0f, 0.0f, NULL);
		self->floats = _lrg_liquid_floating_join (physics);
		lrg_buoyancy_set_body_enabled (self->floats->buoyancy, self->body, FALSE);
	}
	return TRUE;
}

/* How a point of a body moves; a static one does not. */
static void
speed_of (LrgSwimmerComponent *self,
          guint                body,
          const gfloat        *point,
          gfloat              *out)
{
	gfloat v[3] = { 0.0f, 0.0f, 0.0f };
	gfloat w[3] = { 0.0f, 0.0f, 0.0f };
	gfloat c[3] = { 0.0f, 0.0f, 0.0f };
	gfloat r[3];
	guint  k;

	memset (out, 0, 3 * sizeof (gfloat));
	if (body == NOBODY || !lrg_dynamics_world_get_linear_velocity (self->physics, body, v, NULL))
		return;
	(void) lrg_dynamics_world_get_angular_velocity (self->physics, body, w, NULL);
	(void) lrg_dynamics_world_get_center_of_mass (self->physics, body, c, NULL);
	for (k = 0; k < 3; k++)
		r[k] = point[k] - c[k];
	out[0] = v[0] + w[1] * r[2] - w[2] * r[1];
	out[1] = v[1] + w[2] * r[0] - w[0] * r[2];
	out[2] = v[2] + w[0] * r[1] - w[1] * r[0];
}

/* Pushes the body, and what it pushes against the other way. */
static void
push (LrgSwimmerComponent *self,
      const gfloat        *force,
      guint                against,
      const gfloat        *point)
{
	LrgDynamicsBodyKind kind;
	gfloat              back[3] = { -force[0], -force[1], -force[2] };

	lrg_dynamics_world_apply_force (self->physics, self->body, force, NULL);
	if (against != NOBODY && lrg_dynamics_world_get_body_kind (self->physics, against, &kind, NULL) && kind == LRG_DYNAMICS_BODY_DYNAMIC)
		lrg_dynamics_world_apply_force_at_point (self->physics, against, back, point, NULL);
}

/* ==========================================================================
 * Climbing
 * ========================================================================== */

/* A place in the space of a body, or back. */
static void
from_body (LrgSwimmerComponent *self,
           guint                body,
           const gfloat        *in,
           gfloat              *out)
{
	gfloat m[16];
	guint  k;

	if (body == NOBODY || !lrg_dynamics_world_get_transform (self->physics, body, m, NULL))
	{
		memcpy (out, in, 3 * sizeof (gfloat));
		return;
	}
	for (k = 0; k < 3; k++)
		out[k] = m[k] * in[0] + m[4 + k] * in[1] + m[8 + k] * in[2] + m[12 + k];
}

static void
into_body (LrgSwimmerComponent *self,
           guint                body,
           const gfloat        *in,
           gfloat              *out)
{
	gfloat m[16];
	guint  k;

	if (body == NOBODY || !lrg_dynamics_world_get_transform (self->physics, body, m, NULL))
	{
		memcpy (out, in, 3 * sizeof (gfloat));
		return;
	}
	for (k = 0; k < 3; k++)
		out[k] = m[k * 4] * (in[0] - m[12]) + m[k * 4 + 1] * (in[1] - m[13]) + m[k * 4 + 2] * (in[2] - m[14]);
}

static void
stop_climbing (LrgSwimmerComponent *self)
{
	if (self->climbs && self->ledge != NOBODY)
		lrg_dynamics_world_set_collision_between (self->physics, self->body, self->ledge, TRUE, NULL);
	self->climbs = FALSE;
}

gboolean
lrg_swimmer_component_climb (LrgSwimmerComponent *self)
{
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	LrgSwimmerState state;
	gfloat       ahead[3];
	gfloat       top;
	guint        i;

	g_return_val_if_fail (LRG_IS_SWIMMER_COMPONENT (self), FALSE);
	if (self->body == NOBODY || self->climbs)
		return self->climbs;
	lrg_swimmer_get_state (self->swimmer, &state);
	if (!state.conscious)
		return FALSE;
	ahead[0] = cosf (self->heading);
	ahead[1] = 0.0f;
	ahead[2] = -sinf (self->heading);
	/* the arms reach that far above the shoulders */
	top = self->center[1] + 0.32f * lrg_swimmer_get_height (self->swimmer) + REACH;
	/* the nearest place ahead that is flat and within reach */
	for (i = 0; i < 6; i++)
	{
		const gfloat far = RADIUS + 0.12f + 0.12f * (gfloat) i;
		const gfloat from[3] = { self->center[0] + far * ahead[0], top, self->center[2] + far * ahead[2] };
		LrgRayHit    hit;

		if (!lrg_dynamics_world_raycast (self->physics, from, down, top - self->center[1] + 0.3f, G_MAXUINT32, self->body, &hit))
			continue;
		if (hit.normal[1] < 0.7f)
			continue;
		/* not on the very edge, if there is more of it */
		{
			const gfloat in[3] = { from[0] + 0.3f * ahead[0], top, from[2] + 0.3f * ahead[2] };
			LrgRayHit    further;

			if (lrg_dynamics_world_raycast (self->physics, in, down, top - self->center[1] + 0.3f, G_MAXUINT32, self->body, &further) &&
			    further.body == hit.body && further.normal[1] > 0.7f && fabsf (further.point[1] - hit.point[1]) < 0.3f)
				hit = further;
		}
		/* Nobody comes up through a deck: over the head there has to be nothing up
		 * to where one will crouch, and nothing over the edge either. */
		{
			const gfloat room = 0.75f * lrg_swimmer_get_height (self->swimmer);
			const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
			const gfloat over[3] = { hit.point[0], hit.point[1] + 0.02f, hit.point[2] };
			const gfloat far_up = hit.point[1] + room - self->center[1];
			LrgRayHit    roof;

			if (far_up > 0.0f && lrg_dynamics_world_raycast (self->physics, self->center, up, far_up, G_MAXUINT32, self->body, &roof))
				return FALSE;
			if (lrg_dynamics_world_raycast (self->physics, over, up, room, G_MAXUINT32, self->body, &roof))
				continue;
		}
		self->ledge = hit.body;
		into_body (self, hit.body, hit.point, self->edge);
		/* and where to hang until the feet are nearly as high */
		{
			const gfloat back = MAX (RADIUS + 0.12f - far, 0.0f);
			const gfloat out[3] = { self->center[0] - back * ahead[0], hit.point[1], self->center[2] - back * ahead[2] };

			into_body (self, hit.body, out, self->outside);
		}
		self->climbed = 0.0f;
		self->climbs = TRUE;
		/* the knees go over the edge, not through the wood */
		lrg_dynamics_world_set_collision_between (self->physics, self->body, self->ledge, FALSE, NULL);
		return TRUE;
	}
	return FALSE;
}

/* First up along the edge, then over it.  Returns FALSE when it is over. */
static gboolean
climb (LrgSwimmerComponent *self,
       const gfloat        *velocity,
       gfloat               step)
{
	const gfloat        h = lrg_swimmer_get_height (self->swimmer);
	const gfloat        mass = lrg_swimmer_get_mass (self->swimmer);
	LrgSwimmerState     state;
	LrgDynamicsBodyKind kind;
	gfloat              edge[3];
	gfloat              hangs[3];
	gfloat              moves[3];
	gfloat              want[3];
	gfloat              force[3];
	gfloat              most;
	gfloat              len;
	guint               k;

	lrg_swimmer_get_state (self->swimmer, &state);
	self->climbed += step;
	if (!state.conscious || self->climbed > 20.0f || (self->ledge != NOBODY && !lrg_dynamics_world_get_body_kind (self->physics, self->ledge, &kind, NULL)))
		return FALSE;
	from_body (self, self->ledge, self->edge, edge);
	from_body (self, self->ledge, self->outside, hangs);
	speed_of (self, self->ledge, edge, moves);
	{
		const gfloat above = edge[1] + 0.5f * h + 0.05f - self->center[1];
		const gfloat dx = edge[0] - self->center[0];
		const gfloat dz = edge[2] - self->center[2];
		/* nearly up before one goes over it; the way there is outside */
		const gfloat over = CLAMP (1.0f - above / 0.35f, 0.0f, 1.0f);

		if (hypotf (dx, dz) > 1.5f)
			return FALSE;
		if (above < 0.12f && hypotf (dx, dz) < 0.12f)
			return FALSE;
		self->above = above;
		want[0] = 3.5f * (dx * over + (hangs[0] - self->center[0]) * (1.0f - over));
		/* a pull-up and a knee over the edge take two seconds */
		want[1] = CLAMP (3.0f * above, -1.0f, 0.6f);
		want[2] = 3.5f * (dz * over + (hangs[2] - self->center[2]) * (1.0f - over));
	}
	for (k = 0; k < 3; k++)
		force[k] = mass * (want[k] + moves[k] - velocity[k]) / 0.12f;
	force[1] += mass * 9.81f;
	/* what arms can do: a pull-up and a little more, less when cold or spent,
	 * and wet clothes hang on them as well */
	most = 1.5f * 9.81f * self->mass * MAX (state.strength, 0.0f);
	/* first to hold on, then to pull: who is spent hangs on the edge, half
	 * carried by the water, until there is breath for more */
	len = hypotf (force[0], force[2]);
	if (len > 0.6f * most)
	{
		force[0] *= 0.6f * most / len;
		force[2] *= 0.6f * most / len;
		len = 0.6f * most;
	}
	force[1] = CLAMP (force[1], -sqrtf (most * most - len * len), sqrtf (most * most - len * len));
	push (self, force, self->ledge, edge);
	return TRUE;
}

/* ==========================================================================
 * Steps
 * ========================================================================== */

/* Legs on a ground, which may be a deck that moves.  Returns whether there is
 * one. */
static gboolean
walk (LrgSwimmerComponent *self,
      const gfloat        *velocity,
      gfloat               wet)
{
	const gfloat down[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat h = lrg_swimmer_get_height (self->swimmer);
	const gfloat mass = lrg_swimmer_get_mass (self->swimmer);
	LrgRayHit    hit;
	gfloat       moves[3];
	gfloat       force[3] = { 0.0f, 0.0f, 0.0f };
	gfloat       most;
	gfloat       len;

	self->ground = NOBODY;
	if (!lrg_dynamics_world_raycast (self->physics, self->center, down, 0.5f * h + 0.12f, G_MAXUINT32, self->body, &hit) || hit.normal[1] < 0.6f)
		return FALSE;
	self->ground = hit.body;
	speed_of (self, hit.body, hit.point, moves);
	/* what is under water carries, and leaves less weight on the feet */
	most = 0.8f * mass * 9.81f * CLAMP (1.0f - wet, 0.0f, 1.0f);
	force[0] = mass * (self->way[0] * self->effort * self->walk_speed + moves[0] - velocity[0]) / 0.12f;
	force[2] = mass * (self->way[2] * self->effort * self->walk_speed + moves[2] - velocity[2]) / 0.12f;
	len = hypotf (force[0], force[2]);
	if (len > most)
	{
		force[0] *= most / len;
		force[2] *= most / len;
	}
	push (self, force, hit.body, hit.point);
	return TRUE;
}

/* Turns the entity, and its person, to how the body lies. */
static void
show (LrgSwimmerComponent *self,
      LrgEntity3D         *entity,
      gfloat               step)
{
	LrgPersonComponent *person = LRG_PERSON_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT));
	const gfloat        h = lrg_swimmer_get_height (self->swimmer);
	LrgSwimmerState     state;
	gfloat              up[3];
	gfloat              want[4];
	gfloat              c, s, lean;
	gfloat              q[4];
	gfloat              foot[3];
	gfloat              dot;
	guint               k;

	lrg_swimmer_get_state (self->swimmer, &state);
	/* arms on the edge, bent over it while it is between knees and chest */
	self->clings += ((self->climbs ? 1.0f : 0.0f) - self->clings) * (1.0f - expf (-(self->climbs ? 8.0f : 5.0f) * step));
	self->swim += ((state.stroke != LRG_SWIMMER_STROKE_DRY && !self->standing && !self->climbs ? 1.0f : 0.0f) - self->swim) * (1.0f - expf (-5.0f * step));
	_lrg_swimmer_get_axis (self->swimmer, up);
	if (self->way[0] != 0.0f || self->way[2] != 0.0f)
	{
		const gfloat to = atan2f (-self->way[2], self->way[0]);

		self->heading += remainderf (to - self->heading, 2.0f * (gfloat) G_PI) * (1.0f - expf (-(self->standing ? 8.0f : 3.0f) * step));
		self->heading = remainderf (self->heading, 2.0f * (gfloat) G_PI);
	}
	/* turned by the heading about y, then laid forwards about z */
	lean = (0.5f * (gfloat) G_PI - state.pitch) * self->swim + 0.65f * self->clings * CLAMP (4.0f * self->above / h * (1.0f - self->above / h), 0.0f, 1.0f);
	c = cosf (0.5f * self->heading);
	s = sinf (0.5f * self->heading);
	{
		const gfloat cl = cosf (-0.5f * lean);
		const gfloat sl = sinf (-0.5f * lean);

		want[0] = s * sl;
		want[1] = s * cl;
		want[2] = c * sl;
		want[3] = c * cl;
	}
	dot = want[0] * self->lie[0] + want[1] * self->lie[1] + want[2] * self->lie[2] + want[3] * self->lie[3];
	for (k = 0; k < 4; k++)
		q[k] = self->lie[k] + ((dot < 0.0f ? -want[k] : want[k]) - self->lie[k]) * (1.0f - expf (-10.0f * step));
	dot = sqrtf (q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
	for (k = 0; k < 4; k++)
		self->lie[k] = dot > 1e-6f ? q[k] / dot : k == 3 ? 1.0f : 0.0f;
	/* the feet are half a height below the middle, along the body */
	up[0] = 2.0f * (self->lie[0] * self->lie[1] - self->lie[3] * self->lie[2]);
	up[1] = 1.0f - 2.0f * (self->lie[0] * self->lie[0] + self->lie[2] * self->lie[2]);
	up[2] = 2.0f * (self->lie[1] * self->lie[2] + self->lie[3] * self->lie[0]);
	for (k = 0; k < 3; k++)
		foot[k] = self->center[k] - 0.5f * h * up[k];
	lrg_entity3d_set_world_position (entity, foot);
	lrg_entity3d_set_world_rotation (entity, self->lie);
	if (person != NULL && self->clings > (self->climbs ? 0.0f : 0.02f))
		lrg_person_component_set_swim (person, LRG_PERSON_SWIM_CLIMB, self->above / h, MAX (self->clings, self->swim));
	else if (person != NULL)
		lrg_person_component_set_swim (person,
		                               state.stroke == LRG_SWIMMER_STROKE_CRAWL  ? LRG_PERSON_SWIM_CRAWL
		                               : state.stroke == LRG_SWIMMER_STROKE_DIVE ? LRG_PERSON_SWIM_DIVE
		                               : state.stroke == LRG_SWIMMER_STROKE_REST ? LRG_PERSON_SWIM_FLOAT
		                                                                         : LRG_PERSON_SWIM_TREAD,
		                               state.phase, self->swim);
}

/* Breath that is heard, bubbles, splashes of hands and of falling in. */
static void
show_breath (LrgSwimmerComponent   *self,
             LrgWorld3D            *world,
             const LrgSwimmerState *s,
             const gfloat          *velocity,
             gfloat                 surface,
             gfloat                 step)
{
	const gfloat still[3] = { 0.0f, 0.0f, 0.0f };
	gfloat       up[3];
	gfloat       mouth[3];
	guint        k;

	_lrg_swimmer_get_axis (self->swimmer, up);
	for (k = 0; k < 3; k++)
		mouth[k] = self->center[k] + 0.41f * lrg_swimmer_get_height (self->swimmer) * up[k];
	if (_lrg_ocean_voice_play (&self->breath, world, mouth, 0.0f, 41u))
	{
		lrg_ocean_sound_set_breath (self->breath.sound, s->bubbles > 0.0f ? 0.0f : s->breath, s->bubbles);
		/* falls in */
		if (s->submerged > 0.35f && self->was_under <= 0.35f && velocity[1] < -1.0f)
			lrg_ocean_sound_slap (self->breath.sound, -15.0f * velocity[1], 0.5f);
	}
	if (s->submerged > 0.35f && self->was_under <= 0.35f && velocity[1] < -1.0f)
	{
		const gfloat at[3] = { self->center[0], surface, self->center[2] };

		_lrg_ocean_component_splash (world, at, 0.35f, lrg_swimmer_get_mass (self->swimmer), velocity);
	}
	self->was_under = s->submerged;
	/* a bubble of a centimetre and a half has 2 ml */
	self->due = MIN (self->due + s->bubbles * step / 6e-6f, 30.0f);
	if (self->due >= 1.0f)
	{
		const guint n = (guint) self->due;

		self->due -= (gfloat) n;
		_lrg_ocean_component_spray (world, TRUE, mouth, 0.05f, still, 0.25f, n);
	}
	/* hands that go in, feet that beat */
	if (s->stroke == LRG_SWIMMER_STROKE_CRAWL && s->power > 300.0f && fmodf (s->phase, 0.5f) < 0.04f)
	{
		const gfloat at[3] = { self->center[0] + 1.0f * up[0], surface, self->center[2] + 1.0f * up[2] };
		const gfloat behind[3] = { self->center[0] - 0.9f * up[0], surface, self->center[2] - 0.9f * up[2] };
		const gfloat hand[3] = { velocity[0], -1.8f, velocity[2] };
		const gfloat foot[3] = { velocity[0], -1.2f - 0.8f * self->effort, velocity[2] };

		/* a hand and what of the arm goes in with it, and shins that beat */
		_lrg_ocean_component_splash (world, at, 0.10f, 1.5f, hand);
		_lrg_ocean_component_splash (world, behind, 0.16f, 3.0f, foot);
	}
}

/* The air over the water is that of the room, the ship or the sky: a flooded cellar
 * full of gas is no place to come up in. */
static void
breathe (LrgSwimmerComponent *self,
         LrgWorld3D          *world)
{
	LrgAirFlowComponent *home = _lrg_air_flow_component_seek (&self->air, &self->air_wait, world);
	LrgAirFlow          *flow = home != NULL ? lrg_air_flow_component_get_flow (home) : NULL;
	const gfloat         mouth[3] = { self->center[0], self->center[1] + 0.45f * lrg_swimmer_get_height (self->swimmer), self->center[2] };
	LrgAirSample         air;
	gdouble              all = 0.0;
	guint                i;

	if (flow == NULL || !lrg_air_flow_sample (flow, mouth, &air) || !(air.density > 0.0f))
	{
		/* without rooms it is that of apply() */
		if (self->elsewhere)
			lrg_swimmer_set_surroundings (self->swimmer, 101325.0f, 0.2095f, self->water_temperature);
		self->elsewhere = FALSE;
		return;
	}
	self->elsewhere = TRUE;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		const gdouble molar = _lrg_air_species_molar (i);

		all += molar > 0.0 ? air.content[i] / molar : 0.0;
	}
	lrg_swimmer_set_surroundings (self->swimmer, (gfloat) air.pressure,
	                              all > 0.0 ? (gfloat) (air.content[LRG_AIR_OXYGEN] / _lrg_air_species_molar (LRG_AIR_OXYGEN) / all) : 0.2095f,
	                              self->water_temperature);
}

static void
lrg_swimmer_component_fixed_update (LrgComponent *component,
                                    gfloat        step)
{
	LrgSwimmerComponent *self = LRG_SWIMMER_COMPONENT (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgLiquidSample      water;
	LrgSwimmerState      state;
	gfloat               velocity[3];
	gfloat               force[3];
	const gfloat         none[3] = { 0.0f, 0.0f, 0.0f };
	gboolean             has;

	if (entity == NULL || world == NULL || !(step > 0.0f) || !isfinite (step) || !ensure_body (self, world, entity))
		return;
	if (!lrg_dynamics_world_get_position (self->physics, self->body, self->center, NULL) ||
	    !lrg_dynamics_world_get_linear_velocity (self->physics, self->body, velocity, NULL))
		return;
	{
		const gfloat mass = lrg_swimmer_get_mass (self->swimmer);

		/* clothes that fill with water */
		if (fabsf (lrg_dynamics_world_get_mass (self->physics, self->body) - mass) > 0.25f)
		{
			lrg_dynamics_world_set_mass (self->physics, self->body, mass, NULL);
			lrg_dynamics_world_set_inertia_diagonal (self->physics, self->body, 1e6f, 1e6f, 1e6f, NULL);
		}
	}
	has = _lrg_buoyancy_sample (self->floats->buoyancy, self->center, &water) && water.surface > self->center[1] - 0.6f * lrg_swimmer_get_height (self->swimmer);
	if (!has && !_lrg_buoyancy_sample (self->floats->buoyancy, self->center, &water))
		water.surface = -G_MAXFLOAT;
	lrg_swimmer_steer (self->swimmer, self->climbs ? none : self->way, self->climbs ? 0.0f : self->effort, self->hold_breath);
	breathe (self, world);
	lrg_swimmer_advance (self->swimmer, has ? &water : NULL, self->center, velocity, 9.81f, step, force);
	lrg_swimmer_get_state (self->swimmer, &state);
	if (has)
	{
		/* lift is the weight of the water in the way, less that of the body */
		const gdouble volume = (state.lift / 9.81 + lrg_swimmer_get_mass (self->swimmer)) / MAX (water.density, 1.0f);

		lrg_dynamics_world_apply_force (self->physics, self->body, force, NULL);
		_lrg_buoyancy_tell_room (self->floats->buoyancy, self->body, self->center, 0.25f * lrg_swimmer_get_height (self->swimmer),
		                         MAX (volume, 0.0) * CLAMP (state.submerged, 0.0f, 1.0f));
	}
	else
		_lrg_buoyancy_tell_room (self->floats->buoyancy, self->body, self->center, 0.0f, 0.0);
	if (self->climbs && !climb (self, velocity, step))
		stop_climbing (self);
	self->standing = !self->climbs && state.conscious && state.submerged < 0.75f && walk (self, velocity, state.submerged);
	show (self, entity, step);
	show_breath (self, world, &state, velocity, has ? water.surface : self->center[1], step);
}

static void
lrg_swimmer_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	(void) world;
	drop_body (LRG_SWIMMER_COMPONENT (component));
}

static void
on_enabled (LrgSwimmerComponent *self)
{
	if (!lrg_component_get_enabled (LRG_COMPONENT (self)))
		drop_body (self);
}

/* ==========================================================================
 * The object
 * ========================================================================== */

static void
lrg_swimmer_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgSwimmerComponent *self = LRG_SWIMMER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MASS: g_value_set_float (value, self->mass); break;
	case PROP_HEIGHT: g_value_set_float (value, self->height); break;
	case PROP_FAT: g_value_set_float (value, self->fat); break;
	case PROP_CLOTHES: g_value_set_float (value, self->clothes); break;
	case PROP_CLOTHES_AIR: g_value_set_float (value, self->clothes_air); break;
	case PROP_NEOPRENE: g_value_set_float (value, self->neoprene); break;
	case PROP_LOAD: g_value_set_float (value, self->load); break;
	case PROP_LOAD_VOLUME: g_value_set_float (value, self->load_volume); break;
	case PROP_BOTTLE: g_value_set_float (value, self->bottle); break;
	case PROP_BOTTLE_PRESSURE: g_value_set_float (value, self->bottle_pressure); break;
	case PROP_FINS: g_value_set_boolean (value, self->fins); break;
	case PROP_TRAINING: g_value_set_float (value, self->training); break;
	case PROP_WATER_TEMPERATURE: g_value_set_float (value, self->water_temperature); break;
	case PROP_WALK_SPEED: g_value_set_float (value, self->walk_speed); break;
	case PROP_HOLD_BREATH: g_value_set_boolean (value, self->hold_breath); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_swimmer_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgSwimmerComponent *self = LRG_SWIMMER_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MASS: self->mass = g_value_get_float (value); break;
	case PROP_HEIGHT: self->height = g_value_get_float (value); break;
	case PROP_FAT: self->fat = g_value_get_float (value); break;
	case PROP_CLOTHES: self->clothes = g_value_get_float (value); break;
	case PROP_CLOTHES_AIR: self->clothes_air = g_value_get_float (value); break;
	case PROP_NEOPRENE: self->neoprene = g_value_get_float (value); break;
	case PROP_LOAD: self->load = g_value_get_float (value); break;
	case PROP_LOAD_VOLUME: self->load_volume = g_value_get_float (value); break;
	case PROP_BOTTLE: self->bottle = g_value_get_float (value); break;
	case PROP_BOTTLE_PRESSURE: self->bottle_pressure = g_value_get_float (value); break;
	case PROP_FINS: self->fins = g_value_get_boolean (value); break;
	case PROP_TRAINING: self->training = g_value_get_float (value); break;
	case PROP_WATER_TEMPERATURE: self->water_temperature = g_value_get_float (value); break;
	case PROP_WALK_SPEED: self->walk_speed = g_value_get_float (value); break;
	case PROP_HOLD_BREATH: self->hold_breath = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (prop_id == PROP_HOLD_BREATH || prop_id == PROP_WALK_SPEED)
		return;
	self->changed = TRUE;
	self->refilled = self->refilled || prop_id == PROP_BOTTLE || prop_id == PROP_BOTTLE_PRESSURE;
	self->dressed = self->dressed || prop_id == PROP_CLOTHES || prop_id == PROP_CLOTHES_AIR || prop_id == PROP_NEOPRENE;
	/* another body */
	if (prop_id == PROP_MASS || prop_id == PROP_HEIGHT || prop_id == PROP_FAT)
	{
		/* but the same way through the water */
		if (self->body != NOBODY)
			(void) lrg_dynamics_world_get_linear_velocity (self->physics, self->body, self->speed, NULL);
		drop_body (self);
		g_clear_object (&self->swimmer);
	}
}

static void
lrg_swimmer_component_dispose (GObject *object)
{
	LrgSwimmerComponent *self = LRG_SWIMMER_COMPONENT (object);

	drop_body (self);
	g_clear_weak_pointer (&self->home);
	g_clear_object (&self->swimmer);
	G_OBJECT_CLASS (lrg_swimmer_component_parent_class)->dispose (object);
}

static void
lrg_swimmer_component_finalize (GObject *object)
{
	g_weak_ref_clear (&LRG_SWIMMER_COMPONENT (object)->air);
	g_free (LRG_SWIMMER_COMPONENT (object)->save_id);
	g_free (LRG_SWIMMER_COMPONENT (object)->saved);
	G_OBJECT_CLASS (lrg_swimmer_component_parent_class)->finalize (object);
}

static void
lrg_swimmer_component_class_init (LrgSwimmerComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_swimmer_component_dispose;
	object_class->finalize = lrg_swimmer_component_finalize;
	object_class->get_property = lrg_swimmer_component_get_property;
	object_class->set_property = lrg_swimmer_component_set_property;
	component_class->fixed_update = lrg_swimmer_component_fixed_update;
	component_class->world_exited = lrg_swimmer_component_world_exited;

	/**
	 * LrgSwimmerComponent:mass:
	 *
	 * What the body weighs, kg.
	 *
	 * Since: 0.36
	 */
	props[PROP_MASS] = g_param_spec_float ("mass", NULL, "kg", 10.0f, 300.0f, 75.0f, rw);

	/**
	 * LrgSwimmerComponent:height:
	 *
	 * Metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_HEIGHT] = g_param_spec_float ("height", NULL, "Metres", 0.8f, 2.4f, 1.78f, rw);

	/**
	 * LrgSwimmerComponent:fat:
	 *
	 * The share of fat; it makes one float.
	 *
	 * Since: 0.36
	 */
	props[PROP_FAT] = g_param_spec_float ("fat", NULL, "Share of the body", 0.03f, 0.6f, 0.18f, rw);

	/**
	 * LrgSwimmerComponent:clothes:
	 *
	 * kg of clothes, dry.
	 *
	 * Since: 0.36
	 */
	props[PROP_CLOTHES] = g_param_spec_float ("clothes", NULL, "kg, dry", 0.0f, 50.0f, 1.5f, rw);

	/**
	 * LrgSwimmerComponent:clothes-air:
	 *
	 * m3 of air caught in the clothes; it goes out in a minute or two.
	 *
	 * Since: 0.36
	 */
	props[PROP_CLOTHES_AIR] = g_param_spec_float ("clothes-air", NULL, "Air caught in them, m3", 0.0f, 0.1f, 0.002f, rw);

	/**
	 * LrgSwimmerComponent:neoprene:
	 *
	 * Thickness of a diving suit, metres.
	 *
	 * Since: 0.36
	 */
	props[PROP_NEOPRENE] = g_param_spec_float ("neoprene", NULL, "Thickness of a diving suit, metres", 0.0f, 0.03f, 0.0f, rw);

	/**
	 * LrgSwimmerComponent:load:
	 *
	 * kg that is carried.
	 *
	 * Since: 0.36
	 */
	props[PROP_LOAD] = g_param_spec_float ("load", NULL, "kg carried", 0.0f, 500.0f, 0.0f, rw);

	/**
	 * LrgSwimmerComponent:load-volume:
	 *
	 * m3 that the load takes in the water; 0.015 and a kilogram for a life vest.
	 *
	 * Since: 0.36
	 */
	props[PROP_LOAD_VOLUME] = g_param_spec_float ("load-volume", NULL, "m3 it takes in water", 0.0f, 0.5f, 0.0f, rw);

	/**
	 * LrgSwimmerComponent:bottle:
	 *
	 * Volume of a diving bottle of air, m3; 0 for none.
	 *
	 * Since: 0.36
	 */
	props[PROP_BOTTLE] = g_param_spec_float ("bottle", NULL, "Volume of a diving bottle, m3", 0.0f, 1.0f, 0.0f, rw);

	/**
	 * LrgSwimmerComponent:bottle-pressure:
	 *
	 * What is in the bottle at the start, Pa.
	 *
	 * Since: 0.36
	 */
	props[PROP_BOTTLE_PRESSURE] = g_param_spec_float ("bottle-pressure", NULL, "Pa", 0.0f, 1e8f, 2e7f, rw);

	/**
	 * LrgSwimmerComponent:fins:
	 *
	 * Whether there are fins on the feet.
	 *
	 * Since: 0.36
	 */
	props[PROP_FINS] = g_param_spec_boolean ("fins", NULL, "Fins on the feet", FALSE, rw);

	/**
	 * LrgSwimmerComponent:training:
	 *
	 * 0 for somebody who can swim, 1 for a free diver.
	 *
	 * Since: 0.36
	 */
	props[PROP_TRAINING] = g_param_spec_float ("training", NULL, "0 can swim, 1 a free diver", 0.0f, 1.0f, 0.3f, rw);

	/**
	 * LrgSwimmerComponent:water-temperature:
	 *
	 * Temperature of the water, K.
	 *
	 * Since: 0.36
	 */
	props[PROP_WATER_TEMPERATURE] = g_param_spec_float ("water-temperature", NULL, "K", 250.0f, 400.0f, 290.0f, rw);

	/**
	 * LrgSwimmerComponent:walk-speed:
	 *
	 * How fast he or she goes on land with all effort, m/s.
	 *
	 * Since: 0.36
	 */
	props[PROP_WALK_SPEED] = g_param_spec_float ("walk-speed", NULL, "m/s", 0.0f, 20.0f, 3.0f, rw);

	/**
	 * LrgSwimmerComponent:hold-breath:
	 *
	 * Whether to hold the breath; one takes a deep one first where there is air.
	 *
	 * Since: 0.36
	 */
	props[PROP_HOLD_BREATH] = g_param_spec_boolean ("hold-breath", NULL, "Holds the breath, after a deep one", FALSE, rw);

	g_object_class_install_properties (object_class, N_PROPS, props);
}

static void
lrg_swimmer_component_init (LrgSwimmerComponent *self)
{
	g_weak_ref_init (&self->air, NULL);
	self->mass = 75.0f;
	self->height = 1.78f;
	self->fat = 0.18f;
	self->clothes = 1.5f;
	self->clothes_air = 0.002f;
	self->bottle_pressure = 2e7f;
	self->training = 0.3f;
	self->water_temperature = 290.0f;
	self->walk_speed = 3.0f;
	self->body = NOBODY;
	self->ledge = NOBODY;
	self->ground = NOBODY;
	self->lie[3] = 1.0f;
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
}

LrgSwimmerComponent *
lrg_swimmer_component_new (void)
{
	return g_object_new (LRG_TYPE_SWIMMER_COMPONENT, NULL);
}

LrgSwimmer *
lrg_swimmer_component_get_swimmer (LrgSwimmerComponent *self)
{
	g_return_val_if_fail (LRG_IS_SWIMMER_COMPONENT (self), NULL);
	if (self->swimmer == NULL)
	{
		self->swimmer = lrg_swimmer_new (self->mass, self->height, self->fat);
		apply (self);
	}
	return self->swimmer;
}

void
lrg_swimmer_component_steer (LrgSwimmerComponent *self,
                             const gfloat        *way,
                             gfloat               effort)
{
	gfloat len;
	guint  k;

	g_return_if_fail (LRG_IS_SWIMMER_COMPONENT (self));
	g_return_if_fail (way != NULL);
	len = sqrtf (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
	for (k = 0; k < 3; k++)
		self->way[k] = isfinite (len) && len > 1e-4f ? way[k] / len : 0.0f;
	self->effort = isfinite (effort) ? CLAMP (effort, 0.0f, 1.0f) : 0.0f;
}

gboolean
lrg_swimmer_component_is_climbing (LrgSwimmerComponent *self)
{
	g_return_val_if_fail (LRG_IS_SWIMMER_COMPONENT (self), FALSE);
	return self->climbs;
}

gboolean
lrg_swimmer_component_is_standing (LrgSwimmerComponent *self)
{
	g_return_val_if_fail (LRG_IS_SWIMMER_COMPONENT (self), FALSE);
	return self->standing;
}

void
lrg_swimmer_component_get_eyes (LrgSwimmerComponent *self,
                                gfloat              *out)
{
	gfloat       h;
	const gfloat *q;

	g_return_if_fail (LRG_IS_SWIMMER_COMPONENT (self));
	g_return_if_fail (out != NULL);
	h = 0.44f * self->height;
	q = self->lie;
	/* along the body, and a hand in front of it */
	out[0] = self->center[0] + h * 2.0f * (q[0] * q[1] - q[3] * q[2]) + 0.12f * (1.0f - 2.0f * (q[1] * q[1] + q[2] * q[2]));
	out[1] = self->center[1] + h * (1.0f - 2.0f * (q[0] * q[0] + q[2] * q[2])) + 0.12f * 2.0f * (q[0] * q[1] + q[3] * q[2]);
	out[2] = self->center[2] + h * 2.0f * (q[1] * q[2] + q[3] * q[0]) + 0.12f * 2.0f * (q[0] * q[2] - q[3] * q[1]);
}

guint
lrg_swimmer_component_get_body_id (LrgSwimmerComponent *self)
{
	g_return_val_if_fail (LRG_IS_SWIMMER_COMPONENT (self), G_MAXUINT);
	return self->body;
}

/* ==========================================================================
 * LrgSaveable
 * ========================================================================== */

static const gchar *
lrg_swimmer_component_get_save_id (LrgSaveable *saveable)
{
	LrgSwimmerComponent *self = LRG_SWIMMER_COMPONENT (saveable);
	LrgEntity3D         *entity = lrg_component_get_entity (LRG_COMPONENT (saveable));

	if (entity == NULL)
		return "swimmer";
	g_free (self->save_id);
	self->save_id = g_strconcat ("swimmer-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static gboolean
lrg_swimmer_component_save (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgSwimmerComponent *self = LRG_SWIMMER_COMPONENT (saveable);
	g_autofree gchar    *text = self->saved != NULL ? g_strdup (self->saved) : _lrg_swimmer_to_text (lrg_swimmer_component_get_swimmer (self));
	gfloat               speed[3];

	(void) error;
	lrg_save_context_write_string (context, "body", text);
	memcpy (speed, self->speed, sizeof speed);
	if (self->body != NOBODY)
		(void) lrg_dynamics_world_get_linear_velocity (self->physics, self->body, speed, NULL);
	_lrg_ocean_write_speed (context, "speed", speed);
	return TRUE;
}

static gboolean
lrg_swimmer_component_load (LrgSaveable     *saveable,
                            LrgSaveContext  *context,
                            GError         **error)
{
	LrgSwimmerComponent *self = LRG_SWIMMER_COMPONENT (saveable);
	const gchar         *text = lrg_save_context_read_string (context, "body", NULL);

	(void) error;
	if (text != NULL)
	{
		g_free (self->saved);
		self->saved = g_strdup (text);
		/* where it stands the entity knows */
		drop_body (self);
		_lrg_ocean_read_speed (context, "speed", self->speed);
	}
	return TRUE;
}

static void
lrg_swimmer_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_swimmer_component_get_save_id;
	iface->save = lrg_swimmer_component_save;
	iface->load = lrg_swimmer_component_load;
}
