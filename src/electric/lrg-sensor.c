/* lrg-sensor.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a sensor3d measures.  Nothing is remembered here: the net has the number.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-private.h"
#include "../core/lrg-detmath-private.h"
#include "../destruction/lrg-fire-component.h"
#include "../lighting/lrg-environment.h"
#include "../liquid/lrg-liquid-component.h"
#include "../liquid/lrg-liquid-field.h"
#include "../ocean/lrg-ocean-component.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-nav-agent-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-control-component-private.h"

#define BULB  0.3               /* m around a light in which nothing hides it: its shade */
#define SKY   1000.0            /* m in which something hides the sky or the sun */
#define GRAVITY 9.81

static gdouble
luma (const gfloat *c)
{
	return 0.2126 * (gdouble) c[0] + 0.7152 * (gdouble) c[1] + 0.0722 * (gdouble) c[2];
}

/* The body of the thing it is fastened to, or G_MAXUINT. */
static guint
own_body (LrgEntity3D *entity)
{
	LrgComponent *body = lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);

	if (body != NULL)
		return lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body));
	body = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	return body != NULL ? lrg_collider_component3d_get_body_id (LRG_COLLIDER_COMPONENT3D (body)) : G_MAXUINT;
}

/* Whether something is in the way over @far metres; @out_body is what. */
static gboolean
is_hidden (LrgDynamicsWorld *physics,
           const gfloat     *at,
           const gfloat     *way,
           gdouble           far,
           guint             own,
           guint            *out_body)
{
	LrgRayHit hit;

	if (physics == NULL || !(far > 0.0) || !lrg_dynamics_world_raycast (physics, at, way, (gfloat) far, LRG_PHYSICS_LAYERS_ALL, own, &hit))
		return FALSE;
	if (out_body != NULL)
		*out_body = hit.body;
	return TRUE;
}

/* ==========================================================================
 * Light
 * ========================================================================== */

/* As the shader has it, but from all sides: linear light. */
static gdouble
measure_light (LrgWorld3D       *world,
               LrgDynamicsWorld *physics,
               const gfloat     *at,
               guint             own)
{
	static const gfloat  up[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(GPtrArray) lights = lrg_world3d_get_lights (world);
	LrgEnvironment      *env = lrg_world3d_get_environment (world);
	gdouble              sum = 0.0;
	guint                i;
	guint                k;

	for (i = 0; i < lights->len; i++)
	{
		const LrgLight3DDesc *light = g_ptr_array_index (lights, i);
		gfloat                way[3];
		gfloat                linear[3];
		gdouble               far = SKY;
		gdouble               share = 1.0;

		if (!light->enabled || !(light->intensity > 0.0f))
			continue;
		if (light->kind == LRG_LIGHT3D_DIRECTIONAL)
		{
			for (k = 0; k < 3; k++)
				way[k] = -light->direction[k];
		}
		else
		{
			for (k = 0; k < 3; k++)
				way[k] = light->position[k] - at[k];
			far = sqrt ((gdouble) way[0] * (gdouble) way[0] + (gdouble) way[1] * (gdouble) way[1] + (gdouble) way[2] * (gdouble) way[2]);
			if (!(far < (gdouble) light->range))
				continue;
			for (k = 0; k < 3 && far > 1e-6; k++)
				way[k] = (gfloat) ((gdouble) way[k] / far);
			share = 1.0 - far / (gdouble) light->range;
			share *= share;
			if (light->kind == LRG_LIGHT3D_SPOT && far > 1e-6)
			{
				const gdouble along = -((gdouble) way[0] * (gdouble) light->direction[0] + (gdouble) way[1] * (gdouble) light->direction[1] +
				                        (gdouble) way[2] * (gdouble) light->direction[2]);
				const gdouble in = cos ((gdouble) light->inner_angle);
				const gdouble out = cos ((gdouble) light->outer_angle);
				const gdouble t = in > out ? CLAMP ((along - out) / (in - out), 0.0, 1.0) : along >= out ? 1.0 : 0.0;

				share *= t * t * (3.0 - 2.0 * t);
			}
			far -= BULB;
		}
		if (!(share > 0.0) || is_hidden (physics, at, way, far, own, NULL))
			continue;
		for (k = 0; k < 3; k++)
			linear[k] = (gfloat) pow (MAX ((gdouble) light->color[k] * (gdouble) light->intensity * share, 0.0), 2.2);
		sum += luma (linear);
	}
	if (env != NULL && !is_hidden (physics, at, up, SKY, own, NULL))
	{
		gfloat sky[3] = { 0.0f, 0.0f, 0.0f };

		lrg_environment_sample_diffuse (env, up, sky);
		if (sky[0] + sky[1] + sky[2] <= 0.0f && !lrg_environment_is_baked (env))
		{
			/* before the first picture: a rough look at the sky will do */
			lrg_environment_compute_sh (env, 8, NULL);
			lrg_environment_sample_diffuse (env, up, sky);
		}
		sum += MAX (luma (sky), 0.0);
	}
	return sum;
}

/* ==========================================================================
 * Heat, water, pressure
 * ========================================================================== */

static gdouble
measure_heat (LrgWorld3D   *world,
              LrgAirFlow   *flow,
              const gfloat *at,
              gdouble       ambient)
{
	LrgFireSystem *fire = lrg_fire_component_find (world);
	LrgAirSample   sample;
	gdouble        warm = ambient;

	if (flow != NULL && lrg_air_flow_sample (flow, at, &sample) && sample.temperature > 1.0f)
		warm = (gdouble) sample.temperature;
	if (fire != NULL)
	{
		const gdouble there[3] = { (gdouble) at[0], (gdouble) at[1], (gdouble) at[2] };

		warm = MAX (warm, lrg_fire_system_sample_temperature (fire, there));
	}
	return warm;
}

/* Metres of liquid over it, and how heavy that is. */
static gdouble
measure_water (LrgWorld3D   *world,
               const gfloat *at,
               gdouble      *out_density)
{
	g_autoptr(GPtrArray) liquids = lrg_world3d_get_components_of_type (world, LRG_TYPE_LIQUID_COMPONENT);
	g_autoptr(GPtrArray) oceans = lrg_world3d_get_components_of_type (world, LRG_TYPE_OCEAN_COMPONENT);
	gdouble              most = 0.0;
	guint                i;

	*out_density = 0.0;
	for (i = 0; i < liquids->len + oceans->len; i++)
	{
		gpointer        field;
		LrgLiquidSample s;

		if (i < liquids->len)
			field = lrg_liquid_component_get_flow (g_ptr_array_index (liquids, i));
		else
			field = lrg_ocean_component_get_ocean (g_ptr_array_index (oceans, i - liquids->len));
		if (field == NULL || !lrg_liquid_field_sample (LRG_LIQUID_FIELD (field), at, &s) || !(s.surface > at[1]) || !(s.surface > s.floor) ||
		    at[1] < s.floor - 0.1f || !((gdouble) s.surface - (gdouble) at[1] > most))
			continue;
		most = (gdouble) s.surface - (gdouble) at[1];
		*out_density = (gdouble) s.density;
	}
	return most;
}

static gdouble
measure_pressure (LrgWorld3D   *world,
                  LrgAirFlow   *flow,
                  const gfloat *at)
{
	LrgAirSample  sample;
	gdouble       density;
	const gdouble deep = measure_water (world, at, &density);
	gdouble       more = deep * density * GRAVITY;

	if (flow != NULL)
	{
		g_autoptr(LrgAirState) state = lrg_air_flow_ref_state (flow);

		if (lrg_air_state_sample (state, at, &sample))
			more += sample.pressure - _lrg_air_state_get_pressure_outside (state, (gdouble) at[1]);
	}
	return more;
}

/* ==========================================================================
 * Motion and weight
 * ========================================================================== */

static gdouble
length_of (const gfloat *v)
{
	return sqrt ((gdouble) v[0] * (gdouble) v[0] + (gdouble) v[1] * (gdouble) v[1] + (gdouble) v[2] * (gdouble) v[2]);
}

static gboolean
sees (LrgDynamicsWorld *physics,
      const gfloat     *at,
      const gfloat     *forward,
      const gfloat     *there,
      gdouble           range,
      gdouble           least,
      guint             own,
      guint             body)
{
	gfloat  way[3];
	gdouble far;
	guint   hit = G_MAXUINT;
	guint   k;

	for (k = 0; k < 3; k++)
		way[k] = there[k] - at[k];
	far = length_of (way);
	if (far > range)
		return FALSE;
	if (far < 1e-4)
		return TRUE;
	for (k = 0; k < 3; k++)
		way[k] = (gfloat) ((gdouble) way[k] / far);
	if ((gdouble) way[0] * (gdouble) forward[0] + (gdouble) way[1] * (gdouble) forward[1] + (gdouble) way[2] * (gdouble) forward[2] < least)
		return FALSE;
	return !is_hidden (physics, at, way, far, own, &hit) || hit == body;
}

static gdouble
measure_motion (LrgWorld3D       *world,
                LrgDynamicsWorld *physics,
                LrgEntity3D      *entity,
                const gfloat     *at,
                gdouble           range,
                gdouble           angle,
                guint             own)
{
	g_autoptr(GPtrArray) agents = lrg_world3d_get_components_of_type (world, LRG_TYPE_NAV_AGENT_COMPONENT);
	const gdouble        least = angle >= 360.0 ? -2.0 : lrg_det_cos (angle * G_PI / 360.0) - 1e-9;
	gdouble              most = 0.0;
	gfloat               forward[3];
	gfloat               there[3];
	gfloat               velocity[3];
	guint                i;

	lrg_entity3d_get_forward (entity, forward);
	if (physics != NULL)
	{
		const gfloat      low[3] = { at[0] - (gfloat) range, at[1] - (gfloat) range, at[2] - (gfloat) range };
		const gfloat      high[3] = { at[0] + (gfloat) range, at[1] + (gfloat) range, at[2] + (gfloat) range };
		g_autoptr(GArray) bodies = lrg_dynamics_world_overlap_aabb (physics, low, high, LRG_PHYSICS_LAYERS_ALL);

		for (i = 0; i < bodies->len; i++)
		{
			const guint         id = g_array_index (bodies, guint, i);
			LrgDynamicsBodyKind kind;

			if (id == own || lrg_dynamics_world_get_sensor (physics, id) || !lrg_dynamics_world_get_body_kind (physics, id, &kind, NULL) ||
			    kind == LRG_DYNAMICS_BODY_STATIC || !lrg_dynamics_world_get_linear_velocity (physics, id, velocity, NULL) ||
			    !(length_of (velocity) > most) || !lrg_dynamics_world_get_position (physics, id, there, NULL) ||
			    !sees (physics, at, forward, there, range, least, own, id))
				continue;
			most = length_of (velocity);
		}
	}
	/* who walks by the navigation has a body of its own only at times */
	for (i = 0; i < agents->len; i++)
	{
		LrgComponent *agent = g_ptr_array_index (agents, i);
		LrgEntity3D  *who = lrg_component_get_entity (agent);

		if (who == NULL || who == entity || !lrg_component_get_enabled (agent) || !lrg_entity3d_is_active_in_hierarchy (who))
			continue;
		lrg_nav_agent_get_velocity (lrg_nav_agent_component_get_agent (LRG_NAV_AGENT_COMPONENT (agent)), velocity);
		if (!(length_of (velocity) > most))
			continue;
		lrg_entity3d_get_world_position (who, there);
		/* not the soles, which the ground hides */
		there[1] += 1.0f;
		if (sees (physics, at, forward, there, range, least, own, own_body (who)))
			most = length_of (velocity);
	}
	return most;
}

/* What presses it down, by the contacts of the last step: all that stands on what stands
 * on it counts, as on a real scale, and so does a thing that lands on it. */
static gdouble
measure_weight (LrgWorld3D       *world,
                LrgDynamicsWorld *physics,
                guint             own)
{
	const gdouble step = (gdouble) lrg_world3d_get_fixed_step (world);
	gdouble       down = 0.0;
	guint         i;

	if (physics == NULL || own == G_MAXUINT || !(step > 0.0))
		return 0.0;
	for (i = 0; i < lrg_dynamics_world_get_contact_count (physics); i++)
	{
		LrgDynamicsContact c;

		if (!lrg_dynamics_world_get_contact_info (physics, i, &c, NULL) || (c.body_a != own && c.body_b != own))
			continue;
		/* the normal points from A to B, and so B is pushed along it */
		down += (gdouble) c.normal_impulse * (c.body_b == own ? -(gdouble) c.normal[1] : (gdouble) c.normal[1]);
	}
	return MAX (down / (step * GRAVITY), 0.0);
}

void
_lrg_sensor_look (LrgSensorComponent *self,
                  LrgWorld3D         *world,
                  LrgAirFlow         *flow,
                  gboolean            still,
                  gdouble             ambient)
{
	LrgEntity3D      *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (world);
	LrgSensorKind     senses;
	gfloat            at[3];
	gfloat            range;
	gfloat            angle;
	gdouble           density;
	gdouble           now = 0.0;
	guint             own;

	if (entity == NULL)
		return;
	g_object_get (self, "senses", &senses, "range", &range, "angle", &angle, NULL);
	lrg_entity3d_get_world_position (entity, at);
	own = own_body (entity);
	switch (senses)
	{
	case LRG_SENSOR_KIND_HEAT: now = measure_heat (world, flow, at, ambient); break;
	case LRG_SENSOR_KIND_WATER: now = measure_water (world, at, &density); break;
	case LRG_SENSOR_KIND_MOTION: now = measure_motion (world, physics, entity, at, (gdouble) range, (gdouble) angle, own); break;
	case LRG_SENSOR_KIND_WEIGHT: now = measure_weight (world, physics, own); break;
	case LRG_SENSOR_KIND_PRESSURE: now = measure_pressure (world, flow, at); break;
	case LRG_SENSOR_KIND_LIGHT:
	default: now = still ? 0.0 : measure_light (world, physics, at, own); break;
	}
	_lrg_sensor_put (self, isfinite (now) ? now : 0.0);
}
