/* lrg-air-flow-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirFlowComponent.  In the fixed update, before the physics: look at the
 * world, step the air, push the bodies.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../flame/lrg-flame-level-private.h"
#include "lrg-air-flow-component-private.h"
#include "lrg-air-flow-private.h"
#include "lrg-air-follow.h"
#include "lrg-air-share-private.h"
#include "lrg-air-smoke-component.h"
#include "lrg-air-smoke-private.h"
#include "../world3d/lrg-entity3d.h"

typedef struct
{
	GWeakRef component;
	void   (*rest) (LrgComponent *component);
} Watched;

struct _LrgAirFlowComponent
{
	LrgComponent  parent_instance;

	gfloat        size[3];
	gfloat        cell;
	gfloat        wind_speed;
	gfloat        wind_heading;
	gfloat        roughness;
	gfloat        turbulence;
	guint         seed;
	gfloat        pressure;
	gfloat        temperature;
	gfloat        humidity;
	gfloat        gravity;
	gboolean      push;
	gboolean      layered;
	gfloat        thickness;
	gboolean      follow_all;
	gboolean      live;
	gboolean      smoky;
	gboolean      smokeless;        /* it could not be made */
	gfloat        smoke_size[3];
	guint         smoke_level;

	AirShare     *share;
	LrgAirFlow   *early;           /* made, but its grid is not */
	LrgAirFlow   *flow;
	LrgAirForces *forces;
	LrgAirSmoke  *smoke;
	LrgWorld3D   *shown_in;         /* not a reference */
	gboolean      wind_new;
	gboolean      outside_new;
	guint         turn;
	gfloat        action[3];        /* where something went off, */
	gdouble       action_until;     /* and how long that is looked at */
	guint         pace;             /* steps of the level for one of the smoke */
	guint         waited;
	gdouble       cost[2];          /* ms */
	GPtrArray    *watched;          /* Watched */
};

G_DEFINE_FINAL_TYPE (LrgAirFlowComponent, lrg_air_flow_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_WIND_SPEED,
	PROP_WIND_HEADING,
	PROP_ROUGHNESS,
	PROP_TURBULENCE,
	PROP_SEED,
	PROP_PRESSURE,
	PROP_TEMPERATURE,
	PROP_HUMIDITY,
	PROP_GRAVITY,
	PROP_PUSH_BODIES,
	PROP_LAYERS,
	PROP_LAYER_THICKNESS,
	PROP_FOLLOW_ALL,
	PROP_LIVE,
	PROP_SMOKE,
	PROP_SMOKE_SIZE_X,
	PROP_SMOKE_SIZE_Y,
	PROP_SMOKE_SIZE_Z,
	PROP_SMOKE_LEVEL,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* Where the renderer looks for it. */
static void
show_smoke (LrgAirFlowComponent *self,
            LrgWorld3D          *world)
{
	if (self->shown_in == world)
		return;
	/* another one of the level may be there by now */
	if (self->shown_in != NULL && g_object_get_data (G_OBJECT (self->shown_in), "lrg-air-smoke") == self->smoke)
		g_object_set_data (G_OBJECT (self->shown_in), "lrg-air-smoke", NULL);
	self->shown_in = world;
	if (world != NULL)
		g_object_set_data (G_OBJECT (world), "lrg-air-smoke", self->smoke);
}

static void
drop_smoke (LrgAirFlowComponent *self)
{
	show_smoke (self, NULL);
	g_clear_object (&self->smoke);
	self->smokeless = FALSE;
}

static void
drop (LrgAirFlowComponent *self)
{
	drop_smoke (self);
	if (self->flow != NULL)
		_lrg_air_follow_drop_level (self->flow);
	g_clear_object (&self->forces);
	g_clear_object (&self->flow);
	g_clear_object (&self->early);
	g_clear_pointer (&self->share, _lrg_air_share_leave);
}

/* Switched off nothing of it is seen or felt; what it knows stays. */
static void
on_enabled (LrgAirFlowComponent *self)
{
	if (lrg_component_get_enabled (LRG_COMPONENT (self)))
		return;
	show_smoke (self, NULL);
	if (self->flow != NULL)
		_lrg_air_follow_drop_level (self->flow);
	self->turn = 0;
}

static void
apply_settings (LrgAirFlowComponent *self)
{
	if (self->wind_new)
		g_object_set (lrg_air_flow_get_wind (self->flow), "speed", self->wind_speed, "heading", self->wind_heading,
		              "roughness", self->roughness, "turbulence", self->turbulence, "seed", self->seed, NULL);
	if (self->outside_new)
	{
		LrgAirSample air;

		lrg_air_sample_init_standard (&air, self->pressure, self->temperature, self->humidity);
		lrg_air_gas_set_outside (lrg_air_flow_get_gas (self->flow), &air);
		g_object_set (lrg_air_flow_get_gas (self->flow), "gravity", (gdouble) self->gravity, NULL);
		if (lrg_component_get_entity (LRG_COMPONENT (self)) != NULL)
			g_object_set (lrg_air_flow_get_gas (self->flow), "radiation", _lrg_flames_are_on (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)))), NULL);
	}
	if (self->layered != (lrg_air_flow_get_layers (self->flow) != NULL))
	{
		if (self->layered)
		{
			lrg_air_flow_set_layered (self->flow, TRUE);
			g_object_set (lrg_air_flow_get_layers (self->flow), "thickness", (gdouble) self->thickness, NULL);
			/* the layers of a room follow from how thick they are */
			if (lrg_air_flow_get_grid (self->flow) != NULL)
			{
				g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (self->flow));

				lrg_air_layers_set_snapshot (lrg_air_flow_get_layers (self->flow), snap);
			}
		}
		else
			lrg_air_flow_set_layered (self->flow, FALSE);
	}
	self->wind_new = self->outside_new = FALSE;
}

LrgAirFlow *
lrg_air_flow_component_get_flow (LrgAirFlowComponent *self)
{
	LrgWorld3D  *world;
	LrgEntity3D *entity;
	LrgAirSample air;
	gfloat       matrix[16];
	gfloat       min[3];

	g_return_val_if_fail (LRG_IS_AIR_FLOW_COMPONENT (self), NULL);

	if (self->flow != NULL)
		return self->flow;
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (world == NULL || entity == NULL)
		return NULL;
	lrg_entity3d_get_world_matrix (entity, matrix);
	min[0] = matrix[12] - 0.5f * self->size[0];
	min[1] = matrix[13];
	min[2] = matrix[14] - 0.5f * self->size[2];
	if (self->share == NULL)
		self->share = _lrg_air_share_join_gas (world, min, self->size, self->cell);
	_lrg_air_share_sync (self->share, FALSE);
	/* the first gusts take a while to make: now, and not in the frame in which
	 * the grid comes */
	if (self->early == NULL)
		self->early = lrg_air_flow_new (_lrg_air_share_get_grid (self->share));
	/* another thread is at it: rooms that come later would come without air */
	if (!_lrg_air_share_is_ready (self->share))
		return NULL;
	self->flow = g_steal_pointer (&self->early);
	self->wind_new = self->outside_new = TRUE;
	apply_settings (self);
	lrg_air_gas_get_outside (lrg_air_flow_get_gas (self->flow), &air);
	/* indoors it is 20 degrees, unless a game says otherwise; in space there
	 * is air where it is closed */
	if (air.pressure <= 0.0)
		air.pressure = 101325.0;
	lrg_air_sample_init_standard (&air, air.pressure, 293.15, 0.5);
	(void) lrg_air_gas_fill (lrg_air_flow_get_gas (self->flow), 0, &air);
	if (lrg_air_flow_get_layers (self->flow) != NULL)
		lrg_air_layers_take_from_gas (lrg_air_flow_get_layers (self->flow));
	lrg_air_flow_step (self->flow, 0.0);
	self->forces = lrg_air_forces_new (self->flow);
	return self->flow;
}

LrgAirForces *
lrg_air_flow_component_get_forces (LrgAirFlowComponent *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FLOW_COMPONENT (self), NULL);
	return lrg_air_flow_component_get_flow (self) != NULL ? self->forces : NULL;
}

LrgAirSmoke *
lrg_air_flow_component_get_smoke (LrgAirFlowComponent *self)
{
	LrgWorld3D        *world;
	g_autoptr(GError)  error = NULL;
	gfloat             matrix[16];
	gfloat             center[3];

	g_return_val_if_fail (LRG_IS_AIR_FLOW_COMPONENT (self), NULL);

	if (self->smoke != NULL || !self->smoky || self->smokeless || lrg_air_flow_component_get_flow (self) == NULL)
		return self->smoke;
	world = lrg_component_get_world3d (LRG_COMPONENT (self));
	lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (self)), matrix);
	center[0] = matrix[12];
	center[1] = matrix[13] + 0.5f * self->smoke_size[1];
	center[2] = matrix[14];
	_lrg_air_share_tame_place (center, center);
	/* it begins with the air there is: in films not with what the other thread
	 * happened to have by now */
	if (_lrg_air_share_is_offline (world))
	{
		lrg_air_wind_finish (lrg_air_flow_get_wind (self->flow));
		lrg_air_flow_step (self->flow, 0.0);
	}
	self->smoke = lrg_air_smoke_new (self->flow, center, self->smoke_size, self->smoke_level, LRG_AIR_BACKEND_AUTO, NULL, &error);
	if (self->smoke == NULL)
	{
		g_warning ("LrgAirFlowComponent: no smoke: %s", error->message);
		/* the property stays what the level says */
		self->smokeless = TRUE;
		return NULL;
	}
	show_smoke (self, world);
	return self->smoke;
}

/* Whether a point is well inside the box of detailed air. */
static gboolean
smoke_has (LrgAirFlowComponent *self,
           const gfloat        *point)
{
	gfloat min[3];
	gfloat max[3];
	guint  k;

	lrg_air_smoke_get_box (self->smoke, min, max, NULL);
	for (k = 0; k < 3; k++)
	{
		const gfloat edge = MIN (0.15f * (max[k] - min[k]), 1.0f);

		if (point[k] < min[k] + (k == 1 ? 0.0f : edge) || point[k] > max[k] - edge)
			return FALSE;
	}
	return TRUE;
}

/* Which of @places (3 numbers each) is nearest to who listens, else to the box.
 * Another one has to be nearer by a quarter than the one the box is at. */
static void
nearest_place (LrgAirFlowComponent *self,
               LrgWorld3D          *world,
               const GArray        *places,
               gfloat              *out)
{
	LrgEntity3D *ears = lrg_world3d_get_audio_listener (world);
	gfloat       min[3];
	gfloat       max[3];
	gfloat       from[3];
	gfloat       best = G_MAXFLOAT;
	guint        i;
	guint        k;

	lrg_air_smoke_get_box (self->smoke, min, max, NULL);
	for (k = 0; k < 3; k++)
		from[k] = 0.5f * (min[k] + max[k]);
	if (ears != NULL)
	{
		gfloat at[3];

		lrg_entity3d_get_world_position (ears, at);
		if (isfinite (at[0]) && isfinite (at[1]) && isfinite (at[2]))
			memcpy (from, at, sizeof from);
	}
	memcpy (out, &g_array_index (places, gfloat, 0), 3 * sizeof (gfloat));
	for (i = 0; i < places->len; i++)
	{
		const gfloat *p = &g_array_index (places, gfloat, 3u * i);
		gfloat        far = hypotf (hypotf (p[0] - from[0], p[1] - from[1]), p[2] - from[2]);

		if (smoke_has (self, p))
			far *= 0.75f;
		if (far < best)
		{
			best = far;
			memcpy (out, p, 3 * sizeof (gfloat));
		}
	}
}

/* The box stands round what smokes, or where something just went off. */
static void
lead_smoke (LrgAirFlowComponent *self,
            LrgWorld3D          *world)
{
	g_autoptr(GPtrArray) sources = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_SMOKE_COMPONENT);
	gfloat               lo[3] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
	gfloat               hi[3] = { -G_MAXFLOAT, -G_MAXFLOAT, -G_MAXFLOAT };
	gfloat               center[3];
	gfloat               near[3];
	g_autoptr(GArray)    places = NULL;
	guint                i;
	guint                k;

	if (lrg_world3d_get_fixed_time (world) < self->action_until)
	{
		if (!smoke_has (self, self->action))
			lrg_air_smoke_set_center (self->smoke, self->action);
		return;
	}
	places = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));
	for (i = 0; i < sources->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (sources, i);
		gfloat        m[16];

		if (!lrg_component_get_enabled (c) || lrg_component_get_entity (c) == NULL
		    || !lrg_entity3d_is_active_in_hierarchy (lrg_component_get_entity (c)))
			continue;
		lrg_entity3d_get_world_matrix (lrg_component_get_entity (c), m);
		if (isfinite (m[12]) && isfinite (m[13]) && isfinite (m[14]))
			g_array_append_vals (places, m + 12, 1);
	}
	if (places->len == 0)
		return;
	/* A box in the middle of two fires far apart would have neither: it is for the
	 * one that is nearest to the ears of the level, or to where it is, and for what
	 * fits in with that. */
	nearest_place (self, world, places, near);
	for (i = 0; i < places->len; i++)
	{
		const gfloat *p = &g_array_index (places, gfloat, 3u * i);
		gboolean      fits = TRUE;

		for (k = 0; k < 3; k++)
			fits = fits && MAX (MAX (hi[k], p[k]), near[k]) - MIN (MIN (lo[k], p[k]), near[k]) <= 0.7f * self->smoke_size[k];
		for (k = 0; k < 3 && fits; k++)
		{
			lo[k] = MIN (lo[k], p[k]);
			hi[k] = MAX (hi[k], p[k]);
		}
	}
	for (k = 0; k < 3; k++)
	{
		lo[k] = MIN (lo[k], near[k]);
		hi[k] = MAX (hi[k], near[k]);
	}
	for (k = 0; k < 3; k++)
		center[k] = 0.5f * (lo[k] + hi[k]);
	/* smoke rises: two thirds of the box lie over it */
	center[1] += 0.17f * self->smoke_size[1];
	lrg_air_smoke_set_center (self->smoke, center);
}

LrgAirFlowComponent *
lrg_air_flow_component_find (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = NULL;
	guint                i;

	g_return_val_if_fail (LRG_IS_WORLD3D (world), NULL);
	all = lrg_world3d_get_components_of_type (world, LRG_TYPE_AIR_FLOW_COMPONENT);
	for (i = 0; i < all->len; i++)
		if (lrg_component_get_enabled (g_ptr_array_index (all, i)))
			return g_ptr_array_index (all, i);
	return NULL;
}

LrgAirFlowComponent *
_lrg_air_flow_component_seek (GWeakRef   *known,
                              guint      *wait,
                              LrgWorld3D *world)
{
	g_autoptr(GObject)   last = g_weak_ref_get (known);
	LrgAirFlowComponent *air = (LrgAirFlowComponent *) last;

	if (air != NULL && lrg_component_get_enabled (LRG_COMPONENT (air)) && lrg_component_get_world3d (LRG_COMPONENT (air)) == world)
		return air;
	if (*wait > 0)
	{
		(*wait)--;
		return NULL;
	}
	*wait = 30;
	air = lrg_air_flow_component_find (world);
	g_weak_ref_set (known, air);
	return air;
}

void
_lrg_air_flow_component_burst (LrgAirFlowComponent *self,
                               const gfloat        *point,
                               gfloat               radius,
                               const gfloat        *velocity,
                               gfloat               soot,
                               gfloat               joules)
{
	LrgAirFlow  *flow = lrg_air_flow_component_get_flow (self);
	LrgAirSample air;
	guint        i;

	if (flow == NULL || !isfinite (point[0]) || !isfinite (point[1]) || !isfinite (point[2]) || !isfinite (soot) || !isfinite (joules))
		return;
	if (lrg_air_flow_component_get_smoke (self) != NULL)
	{
		memcpy (self->action, point, sizeof self->action);
		self->action_until = lrg_world3d_get_fixed_time (lrg_component_get_world3d (LRG_COMPONENT (self))) + 20.0;
		if (!smoke_has (self, point))
			lrg_air_smoke_set_center (self->smoke, point);
		lrg_air_smoke_puff (self->smoke, point, radius, velocity, soot, joules);
		return;
	}
	/* what stands on a floor may have its middle in it */
	for (i = 0; i < 4; i++)
	{
		const gfloat at[3] = { point[0], point[1] + 0.15f * (gfloat) i, point[2] };

		if (lrg_air_flow_sample (flow, at, &air))
			break;
	}
	if (i == 4 || air.outside)
		return;
	/* where the rooms have layers it goes in at the height of the blast */
	if (lrg_air_flow_get_layers (flow) != NULL)
	{
		lrg_air_layers_heat (lrg_air_flow_get_layers (flow), air.room, (gdouble) point[1], joules);
		(void) lrg_air_layers_release (lrg_air_flow_get_layers (flow), air.room, (gdouble) point[1], LRG_AIR_SOOT, soot,
		                               air.temperature);
		return;
	}
	lrg_air_gas_heat (lrg_air_flow_get_gas (flow), air.room, joules);
	(void) lrg_air_gas_release (lrg_air_flow_get_gas (flow), air.room, LRG_AIR_SOOT, soot, air.temperature);
}

void
_lrg_air_flow_component_set_pace (LrgAirFlowComponent *self,
                                  guint                every)
{
	self->pace = MAX (every, 1u);
}

void
_lrg_air_flow_component_take_cost (LrgAirFlowComponent *self,
                                   gdouble             *out_rooms,
                                   gdouble             *out_smoke)
{
	*out_rooms = self->cost[0];
	*out_smoke = self->cost[1];
	self->cost[0] = self->cost[1] = 0.0;
}

static void
watched_free (gpointer data)
{
	g_weak_ref_clear (&((Watched *) data)->component);
	g_free (data);
}

void
_lrg_air_flow_component_watch (LrgAirFlowComponent *self,
                               LrgComponent        *component,
                               void               (*rest) (LrgComponent *component))
{
	Watched *watched;
	guint    i;

	for (i = 0; i < self->watched->len; i++)
	{
		g_autoptr(GObject) known = g_weak_ref_get (&((Watched *) g_ptr_array_index (self->watched, i))->component);

		if (known == (GObject *) component)
			return;
	}
	watched = g_new0 (Watched, 1);
	g_weak_ref_init (&watched->component, component);
	watched->rest = rest;
	g_ptr_array_add (self->watched, watched);
}

/* Tells those that were switched off since. */
static void
look_after (LrgAirFlowComponent *self)
{
	guint i;

	for (i = self->watched->len; i > 0; i--)
	{
		Watched                *watched = g_ptr_array_index (self->watched, i - 1u);
		g_autoptr(LrgComponent) component = g_weak_ref_get (&watched->component);
		LrgEntity3D            *entity = component != NULL ? lrg_component_get_entity (component) : NULL;

		if (entity != NULL && lrg_component_get_enabled (component) && lrg_entity3d_is_active_in_hierarchy (entity))
			continue;
		if (component != NULL)
			watched->rest (component);
		g_ptr_array_remove_index_fast (self->watched, i - 1u);
	}
}

static void
lrg_air_flow_component_fixed_update (LrgComponent *component,
                                     gfloat        step)
{
	LrgAirFlowComponent *self = LRG_AIR_FLOW_COMPONENT (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgDynamicsWorld    *physics;
	gint64               start;

	/* air and liquid were joined, or parted: another grid */
	if (self->share != NULL && _lrg_air_share_is_stale (self->share))
		drop (self);
	if (!lrg_component_get_enabled (component) || world == NULL || lrg_air_flow_component_get_flow (self) == NULL)
		return;
	start = g_get_monotonic_time ();
	look_after (self);
	apply_settings (self);
	if (self->live)
		_lrg_air_share_sync (self->share, FALSE);
	/* the grid counts for itself */
	self->cost[0] -= _lrg_air_share_get_last (self->share);
	/* who follows changes seldom */
	if (self->turn++ % 30u == 0)
		_lrg_air_follow_world (self->flow, lrg_world3d_get_root (world), self->follow_all);
	/* another thread works the wind out for new settings and new walls */
	if (_lrg_air_share_is_offline (world))
		lrg_air_wind_finish (lrg_air_flow_get_wind (self->flow));
	lrg_air_flow_step (self->flow, step);
	if (_lrg_air_share_is_offline (world))
		lrg_air_wind_finish (lrg_air_flow_get_wind (self->flow));
	physics = lrg_world3d_get_physics (world);
	if (self->push && physics != NULL)
		(void) lrg_air_forces_apply (self->forces, physics, step);
	self->cost[0] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
	start = g_get_monotonic_time ();
	if (lrg_air_flow_component_get_smoke (self) != NULL)
	{
		show_smoke (self, world);
		if (self->turn % 15u == 0)
			lead_smoke (self, world);
		if (++self->waited >= self->pace)
		{
			_lrg_air_smoke_set_live (self->smoke, _lrg_air_share_is_live (world));
			_lrg_air_smoke_set_offline (self->smoke, _lrg_air_share_is_offline (world));
			lrg_air_smoke_step (self->smoke, MIN (step * (gfloat) self->waited, 0.1f));
			self->waited = 0;
		}
	}
	self->cost[1] += (gdouble) (g_get_monotonic_time () - start) * 1e-3;
}

static void
lrg_air_flow_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	drop (LRG_AIR_FLOW_COMPONENT (component));
}

static void
lrg_air_flow_component_finalize (GObject *object)
{
	drop (LRG_AIR_FLOW_COMPONENT (object));
	g_ptr_array_unref (LRG_AIR_FLOW_COMPONENT (object)->watched);
	G_OBJECT_CLASS (lrg_air_flow_component_parent_class)->finalize (object);
}

static void
lrg_air_flow_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgAirFlowComponent *self = LRG_AIR_FLOW_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:       g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y:       g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z:       g_value_set_float (value, self->size[2]); break;
	case PROP_CELL:         g_value_set_float (value, self->cell); break;
	case PROP_WIND_SPEED:   g_value_set_float (value, self->wind_speed); break;
	case PROP_WIND_HEADING: g_value_set_float (value, self->wind_heading); break;
	case PROP_ROUGHNESS:    g_value_set_float (value, self->roughness); break;
	case PROP_TURBULENCE:   g_value_set_float (value, self->turbulence); break;
	case PROP_SEED:         g_value_set_uint (value, self->seed); break;
	case PROP_PRESSURE:     g_value_set_float (value, self->pressure); break;
	case PROP_TEMPERATURE:  g_value_set_float (value, self->temperature); break;
	case PROP_HUMIDITY:     g_value_set_float (value, self->humidity); break;
	case PROP_GRAVITY:      g_value_set_float (value, self->gravity); break;
	case PROP_PUSH_BODIES:  g_value_set_boolean (value, self->push); break;
	case PROP_LAYERS:       g_value_set_boolean (value, self->layered); break;
	case PROP_LAYER_THICKNESS: g_value_set_float (value, self->thickness); break;
	case PROP_FOLLOW_ALL:   g_value_set_boolean (value, self->follow_all); break;
	case PROP_LIVE:         g_value_set_boolean (value, self->live); break;
	case PROP_SMOKE:        g_value_set_boolean (value, self->smoky); break;
	case PROP_SMOKE_SIZE_X: g_value_set_float (value, self->smoke_size[0]); break;
	case PROP_SMOKE_SIZE_Y: g_value_set_float (value, self->smoke_size[1]); break;
	case PROP_SMOKE_SIZE_Z: g_value_set_float (value, self->smoke_size[2]); break;
	case PROP_SMOKE_LEVEL:  g_value_set_uint (value, self->smoke_level); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

/* Another place: all is made anew with the next step. */
static void
resize (LrgAirFlowComponent *self,
        gfloat              *number,
        gfloat               value)
{
	if (*number == value)
		return;
	*number = value;
	drop (self);
}

static void
lrg_air_flow_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgAirFlowComponent *self = LRG_AIR_FLOW_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_SIZE_X:       resize (self, &self->size[0], g_value_get_float (value)); break;
	case PROP_SIZE_Y:       resize (self, &self->size[1], g_value_get_float (value)); break;
	case PROP_SIZE_Z:       resize (self, &self->size[2], g_value_get_float (value)); break;
	case PROP_CELL:         resize (self, &self->cell, g_value_get_float (value)); break;
	case PROP_WIND_SPEED:   self->wind_speed = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_WIND_HEADING: self->wind_heading = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_ROUGHNESS:    self->roughness = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_SEED:
		self->seed = g_value_get_uint (value);
		self->wind_new = TRUE;
		break;
	case PROP_TURBULENCE:   self->turbulence = g_value_get_float (value); self->wind_new = TRUE; break;
	case PROP_PRESSURE:     self->pressure = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_TEMPERATURE:  self->temperature = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_HUMIDITY:     self->humidity = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_GRAVITY:      self->gravity = g_value_get_float (value); self->outside_new = TRUE; break;
	case PROP_PUSH_BODIES:  self->push = g_value_get_boolean (value); break;
	case PROP_LAYERS:       self->layered = g_value_get_boolean (value); break;
	case PROP_LAYER_THICKNESS:
		self->thickness = g_value_get_float (value);
		if (self->flow != NULL && lrg_air_flow_get_layers (self->flow) != NULL)
			g_object_set (lrg_air_flow_get_layers (self->flow), "thickness", (gdouble) self->thickness, NULL);
		break;
	case PROP_FOLLOW_ALL:   self->follow_all = g_value_get_boolean (value); break;
	case PROP_LIVE:         self->live = g_value_get_boolean (value); break;
	case PROP_SMOKE:        self->smoky = g_value_get_boolean (value); drop_smoke (self); break;
	case PROP_SMOKE_SIZE_X: self->smoke_size[0] = g_value_get_float (value); drop_smoke (self); break;
	case PROP_SMOKE_SIZE_Y: self->smoke_size[1] = g_value_get_float (value); drop_smoke (self); break;
	case PROP_SMOKE_SIZE_Z: self->smoke_size[2] = g_value_get_float (value); drop_smoke (self); break;
	case PROP_SMOKE_LEVEL:  self->smoke_level = g_value_get_uint (value); drop_smoke (self); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_flow_component_class_init (LrgAirFlowComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_flow_component_finalize;
	object_class->get_property = lrg_air_flow_component_get_property;
	object_class->set_property = lrg_air_flow_component_set_property;
	component_class->fixed_update = lrg_air_flow_component_fixed_update;
	component_class->world_exited = lrg_air_flow_component_world_exited;

	/**
	 * LrgAirFlowComponent:size-x:
	 *
	 * Metres along x that are looked at in cells, about the entity.  Outside
	 * of them the wind blows over open land.  Changing it, one of the other two
	 * or the cell while the level runs begins with new air in all rooms.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "m along x", 1.0f, 4096.0f, 64.0f, flags);

	/**
	 * LrgAirFlowComponent:size-y:
	 *
	 * Metres up from the entity.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "m up", 1.0f, 1024.0f, 16.0f, flags);

	/**
	 * LrgAirFlowComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "m along z", 1.0f, 4096.0f, 64.0f, flags);

	/**
	 * LrgAirFlowComponent:cell:
	 *
	 * The edge of the finest cell in metres (lrg_air_grid_new()).
	 *
	 * Since: 0.36
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Finest cell in m", 0.02f, 4.0f, 0.125f, flags);

	/**
	 * LrgAirFlowComponent:wind-speed:
	 *
	 * #LrgAirWind:speed.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WIND_SPEED] = g_param_spec_float ("wind-speed", NULL, "m/s at 10 m", 0.0f, 150.0f, 0.0f, flags);

	/**
	 * LrgAirFlowComponent:wind-heading:
	 *
	 * #LrgAirWind:heading.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WIND_HEADING] = g_param_spec_float ("wind-heading", NULL, "Degrees from x to z", -36000.0f, 36000.0f, 0.0f, flags);

	/**
	 * LrgAirFlowComponent:roughness:
	 *
	 * #LrgAirWind:roughness.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ROUGHNESS] = g_param_spec_float ("roughness", NULL, "Roughness of the land in m", 0.0003f, 3.0f, 0.05f, flags);

	/**
	 * LrgAirFlowComponent:turbulence:
	 *
	 * #LrgAirWind:turbulence.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TURBULENCE] = g_param_spec_float ("turbulence", NULL, "Strength of gusts", 0.0f, 3.0f, 1.0f, flags);

	/**
	 * LrgAirFlowComponent:seed:
	 *
	 * Of the gusts: the same seed blows the same gusts everywhere.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SEED] = g_param_spec_uint ("seed", NULL, "Of the gusts", 0, G_MAXUINT, 1, flags);

	/**
	 * LrgAirFlowComponent:pressure:
	 *
	 * Pascal outside; 0 is space.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pa outside", 0.0f, 1e8f, 101325.0f, flags);

	/**
	 * LrgAirFlowComponent:temperature:
	 *
	 * Kelvin outside.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K outside", 50.0f, 2000.0f, 293.15f, flags);

	/**
	 * LrgAirFlowComponent:humidity:
	 *
	 * Relative humidity outside.
	 *
	 * Since: 0.36
	 */
	properties[PROP_HUMIDITY] = g_param_spec_float ("humidity", NULL, "Relative humidity", 0.0f, 1.0f, 0.5f, flags);

	/**
	 * LrgAirFlowComponent:gravity:
	 *
	 * #LrgAirGas:gravity.
	 *
	 * Since: 0.36
	 */
	properties[PROP_GRAVITY] = g_param_spec_float ("gravity", NULL, "m/s2", 0.0f, 1000.0f, 9.81f, flags);

	/**
	 * LrgAirFlowComponent:push-bodies:
	 *
	 * Whether the air moves the bodies of the level's physics.
	 *
	 * Since: 0.36
	 */
	properties[PROP_PUSH_BODIES] = g_param_spec_boolean ("push-bodies", NULL, "Forces on rigid bodies", TRUE, flags);

	/**
	 * LrgAirFlowComponent:layers:
	 *
	 * Whether the rooms have horizontal layers (#LrgAirLayers), so that propane
	 * and carbon dioxide sink into cellars and pits and methane, hydrogen and
	 * hot air gather under ceilings, and every question about the air is
	 * answered for the height it is asked at.  It costs some tenths of a
	 * millisecond a frame for a building.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LAYERS] = g_param_spec_boolean ("layers", NULL, "Air by height in rooms", FALSE, flags);

	/**
	 * LrgAirFlowComponent:layer-thickness:
	 *
	 * #LrgAirLayers:thickness: metres of one layer.  A room gets as many as its
	 * height needs, at most %LRG_AIR_MOST_LAYERS.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LAYER_THICKNESS] = g_param_spec_float ("layer-thickness", NULL, "m of a layer", 0.25f, 100.0f, 0.6f, flags);

	/**
	 * LrgAirFlowComponent:follow-all:
	 *
	 * Whether all cloth, grooms, landscapes and particles of the level follow
	 * the air, not only those with an #LrgAirFollowComponent.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FOLLOW_ALL] = g_param_spec_boolean ("follow-all", NULL, "Everything soft follows", FALSE, flags);

	/**
	 * LrgAirFlowComponent:live:
	 *
	 * Whether it looks every step for what moved and broke.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LIVE] = g_param_spec_boolean ("live", NULL, "Follows doors and destruction", TRUE, flags);

	/**
	 * LrgAirFlowComponent:smoke:
	 *
	 * Whether there is a box of detailed air with smoke that can be seen
	 * (#LrgAirSmoke).  It goes with the #LrgAirSmokeComponents of the level.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SMOKE] = g_param_spec_boolean ("smoke", NULL, "Air in detail near the action", FALSE, flags);

	/**
	 * LrgAirFlowComponent:smoke-size-x:
	 *
	 * Metres of that box along x.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SMOKE_SIZE_X] = g_param_spec_float ("smoke-size-x", NULL, "m along x", 1.0f, 256.0f, 6.0f, flags);

	/**
	 * LrgAirFlowComponent:smoke-size-y:
	 *
	 * Metres up.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SMOKE_SIZE_Y] = g_param_spec_float ("smoke-size-y", NULL, "m up", 1.0f, 256.0f, 4.0f, flags);

	/**
	 * LrgAirFlowComponent:smoke-size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SMOKE_SIZE_Z] = g_param_spec_float ("smoke-size-z", NULL, "m along z", 1.0f, 256.0f, 6.0f, flags);

	/**
	 * LrgAirFlowComponent:smoke-level:
	 *
	 * How large its cells are: 0 for #LrgAirFlowComponent:cell, 1 for twice
	 * and 2 for four times that.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SMOKE_LEVEL] = g_param_spec_uint ("smoke-level", NULL, "Level of the grid", 0, 2, 0, flags);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_air_flow_component_init (LrgAirFlowComponent *self)
{
	self->watched = g_ptr_array_new_with_free_func (watched_free);
	g_signal_connect (self, "notify::enabled", G_CALLBACK (on_enabled), NULL);
	self->size[0] = self->size[2] = 64.0f;
	self->size[1] = 16.0f;
	self->cell = 0.125f;
	self->pace = 1;
	self->roughness = 0.05f;
	self->turbulence = 1.0f;
	self->seed = 1;
	self->pressure = 101325.0f;
	self->temperature = 293.15f;
	self->humidity = 0.5f;
	self->gravity = 9.81f;
	self->push = TRUE;
	self->thickness = 0.6f;
	self->live = TRUE;
	self->smoke_size[0] = self->smoke_size[2] = 6.0f;
	self->smoke_size[1] = 4.0f;
}

LrgAirFlowComponent *
lrg_air_flow_component_new (void)
{
	return g_object_new (LRG_TYPE_AIR_FLOW_COMPONENT, NULL);
}
