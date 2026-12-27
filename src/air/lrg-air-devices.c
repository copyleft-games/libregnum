/* lrg-air-devices.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirVentComponent, LrgAirTankComponent and LrgAirSourceComponent.  They
 * keep ids of the LrgAirGas and the LrgAirFlow of their level.  Those can be
 * made anew while the level runs (another quality), so every step looks whether
 * they are still the same.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../world3d/lrg-entity3d.h"
#include "lrg-air-devices-private.h"
#include "lrg-air-flow-component-private.h"
#include "lrg-air-gas-private.h"
#include "../electric/lrg-powered.h"

#define BEFORE 0.15f     /* m, from a grille to where its air is looked for: its cell is often in the wall */

/* What each of them needs to stay with the air of its level. */
typedef struct
{
	GWeakRef air;            /* the LrgAirFlowComponent found last */
	guint    wait;
	GWeakRef flow;           /* that the ids belong to */
	guint    gas;            /* ids, 0 for none */
	guint    jet;
	gfloat   at[3];          /* where it was when they were made */
	gfloat   ahead[3];
	gboolean stale;          /* a property changed */
} Link;

static void
link_init (Link *link)
{
	g_weak_ref_init (&link->air, NULL);
	g_weak_ref_init (&link->flow, NULL);
	link->stale = TRUE;
}

static void
link_drop (Link *link)
{
	g_autoptr(GObject) flow = g_weak_ref_get (&link->flow);

	if (flow != NULL && link->gas != 0)
		lrg_air_gas_remove (lrg_air_flow_get_gas (LRG_AIR_FLOW (flow)), link->gas);
	if (flow != NULL && link->jet != 0)
		lrg_air_flow_remove_jet (LRG_AIR_FLOW (flow), link->jet);
	link->gas = link->jet = 0;
	link->stale = TRUE;
}

static void
link_clear (Link *link)
{
	link_drop (link);
	g_weak_ref_clear (&link->air);
	g_weak_ref_clear (&link->flow);
}

/* The air of the level, NULL for none.  @out_anew: what it knew of this thing is
 * gone or no longer right, and has been taken away.  @rest is called when the
 * component or its entity is switched off, for then this is not. */
static LrgAirFlow *
link_follow (Link         *link,
             LrgComponent *component,
             void        (*rest) (LrgComponent *component),
             gboolean     *out_anew)
{
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgAirFlowComponent *air = world != NULL && entity != NULL ? _lrg_air_flow_component_seek (&link->air, &link->wait, world) : NULL;
	LrgAirFlow          *flow = air != NULL ? lrg_air_flow_component_get_flow (air) : NULL;
	g_autoptr(GObject)   known = g_weak_ref_get (&link->flow);
	gfloat               at[3];
	gfloat               ahead[3];
	guint                k;

	*out_anew = FALSE;
	if (flow == NULL)
		return NULL;
	lrg_entity3d_get_world_position (entity, at);
	lrg_entity3d_get_forward (entity, ahead);
	for (k = 0; k < 3; k++)
		if (fabsf (at[k] - link->at[k]) > 0.01f || fabsf (ahead[k] - link->ahead[k]) > 0.01f)
			link->stale = TRUE;
	if (known != (GObject *) flow)
	{
		/* those ids are of another one, which may still be there */
		link_drop (link);
		g_weak_ref_set (&link->flow, flow);
	}
	if (link->stale)
	{
		link_drop (link);
		memcpy (link->at, at, sizeof at);
		memcpy (link->ahead, ahead, sizeof ahead);
		link->stale = FALSE;
		_lrg_air_flow_component_watch (air, component, rest);
		*out_anew = TRUE;
	}
	return flow;
}

/* The air a thing at @at is in.  A bottle and a heater are solid themselves and
 * stand on floors, so their middle is in no room, which would be the outside:
 * then it is the nearest air within a metre, above and before it first. */
static void
air_beside (LrgAirFlow   *flow,
            const gfloat *at,
            const gfloat *ahead,
            gfloat       *out)
{
	const gfloat              ways[7][3] = { { ahead[0], ahead[1], ahead[2] }, { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
		                                     { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f }, { 0.0f, -1.0f, 0.0f } };
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     far;
	guint                     i;
	guint                     k;

	memcpy (out, at, 3 * sizeof (gfloat));
	if (lrg_air_flow_get_grid (flow) == NULL)
		return;
	snap = lrg_air_grid_ref_snapshot (lrg_air_flow_get_grid (flow));
	if (lrg_air_snapshot_get_room_at (snap, at) != 0)
		return;
	for (far = 1; far <= 16; far++)
		for (i = 0; i < 7; i++)
		{
			gfloat p[3];

			for (k = 0; k < 3; k++)
				p[k] = at[k] + ways[i][k] * 0.0625f * (gfloat) far;
			if (lrg_air_snapshot_get_room_at (snap, p) == 0)
				continue;
			memcpy (out, p, sizeof p);
			return;
		}
}

/* ==========================================================================
 * LrgAirVentComponent
 * ========================================================================== */

struct _LrgAirVentComponent
{
	LrgComponent   parent_instance;

	Link           link;
	LrgAirVentKind kind;
	gfloat         flow;           /* m3/s */
	gfloat         pressure;       /* Pa */
	gfloat         radius;         /* m */
	gfloat         depth;          /* m */
	gboolean       running;
	gfloat         speed;          /* by its current, 1 when it runs by itself */
};

static void lrg_air_vent_component_powered_init (LrgPoweredInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAirVentComponent, lrg_air_vent_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_POWERED, lrg_air_vent_component_powered_init))

enum
{
	VENT_0,
	VENT_KIND,
	VENT_FLOW,
	VENT_PRESSURE,
	VENT_RADIUS,
	VENT_DEPTH,
	VENT_RUNNING,
	VENT_N
};

static GParamSpec *vent_props[VENT_N];

GType
lrg_air_vent_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_AIR_VENT_FAN, "LRG_AIR_VENT_FAN", "fan" },
			{ LRG_AIR_VENT_SUPPLY, "LRG_AIR_VENT_SUPPLY", "supply" },
			{ LRG_AIR_VENT_EXHAUST, "LRG_AIR_VENT_EXHAUST", "exhaust" },
			{ LRG_AIR_VENT_THROUGH, "LRG_AIR_VENT_THROUGH", "through" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgAirVentKind", values));
	}
	return (GType) type;
}

static void
rest_vent (LrgComponent *component)
{
	link_drop (&LRG_AIR_VENT_COMPONENT (component)->link);
}

static void
lrg_air_vent_component_fixed_update (LrgComponent *component,
                                     gfloat        step)
{
	LrgAirVentComponent *self = LRG_AIR_VENT_COMPONENT (component);
	const gfloat         area = (gfloat) G_PI * self->radius * self->radius;
	/* a fan moves air by its speed, and presses by the square of it */
	const gfloat         moves = self->flow * self->speed;
	LrgAirFlow          *flow;
	gfloat               front[3];
	gfloat               back[3];
	gfloat               outside[3];
	gfloat               way[3];
	gboolean             anew;
	guint                k;

	(void) step;
	if (!self->running || self->speed <= 0.0f)
	{
		if (self->link.gas != 0 || self->link.jet != 0)
			link_drop (&self->link);
		return;
	}
	flow = link_follow (&self->link, component, rest_vent, &anew);
	if (flow == NULL || !anew || moves <= 0.0f)
		return;
	for (k = 0; k < 3; k++)
	{
		front[k] = self->link.at[k] + self->link.ahead[k] * BEFORE;
		back[k] = self->link.at[k] - self->link.ahead[k] * self->depth;
	}
	air_beside (flow, front, self->link.ahead, front);
	if (self->kind == LRG_AIR_VENT_FAN)
	{
		self->link.jet = lrg_air_flow_add_jet (flow, front, self->link.ahead, area, moves / area);
		return;
	}
	/* a point in no room is the outside; at the same height, for the air in
	 * the duct has a weight */
	memcpy (outside, front, sizeof outside);
	outside[0] += 1e7f;
	self->link.gas = lrg_air_gas_add_fan (lrg_air_flow_get_gas (flow),
	                                      self->kind == LRG_AIR_VENT_SUPPLY ? outside : self->kind == LRG_AIR_VENT_EXHAUST ? front : back,
	                                      self->kind == LRG_AIR_VENT_EXHAUST ? outside : front, moves,
	                                      self->pressure * self->speed * self->speed);
	for (k = 0; k < 3; k++)
		way[k] = self->kind == LRG_AIR_VENT_EXHAUST ? -self->link.ahead[k] : self->link.ahead[k];
	_lrg_air_gas_set_grille (lrg_air_flow_get_gas (flow), self->link.gas, front, way, area);
}

/* What an appliance on the same entity gives it; NULL: it runs by itself. */
static gdouble
lrg_air_vent_component_set_power (LrgPowered     *powered,
                                  const LrgPower *power)
{
	LrgAirVentComponent *self = LRG_AIR_VENT_COMPONENT (powered);
	/* each change is another jet, so small ones are left out */
	const gfloat speed = power != NULL ? (gfloat) (floor (MIN (power->speed, 10.0) * 64.0 + 0.5) / 64.0) : 1.0f;

	if (speed != self->speed)
	{
		self->speed = speed;
		self->link.stale = TRUE;
	}
	return 0.0;
}

static void
lrg_air_vent_component_powered_init (LrgPoweredInterface *iface)
{
	iface->set_power = lrg_air_vent_component_set_power;
}

static void
lrg_air_vent_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	(void) world;
	link_drop (&LRG_AIR_VENT_COMPONENT (component)->link);
}

static void
lrg_air_vent_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgAirVentComponent *self = LRG_AIR_VENT_COMPONENT (object);

	switch (prop_id)
	{
	case VENT_KIND:     g_value_set_enum (value, (gint) self->kind); break;
	case VENT_FLOW:     g_value_set_float (value, self->flow); break;
	case VENT_PRESSURE: g_value_set_float (value, self->pressure); break;
	case VENT_RADIUS:   g_value_set_float (value, self->radius); break;
	case VENT_DEPTH:    g_value_set_float (value, self->depth); break;
	case VENT_RUNNING:  g_value_set_boolean (value, self->running); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_vent_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgAirVentComponent *self = LRG_AIR_VENT_COMPONENT (object);

	switch (prop_id)
	{
	case VENT_KIND:     self->kind = (LrgAirVentKind) g_value_get_enum (value); break;
	case VENT_FLOW:     self->flow = g_value_get_float (value); break;
	case VENT_PRESSURE: self->pressure = g_value_get_float (value); break;
	case VENT_RADIUS:   self->radius = g_value_get_float (value); break;
	case VENT_DEPTH:    self->depth = g_value_get_float (value); break;
	case VENT_RUNNING:  self->running = g_value_get_boolean (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	self->link.stale = TRUE;
}

static void
lrg_air_vent_component_finalize (GObject *object)
{
	link_clear (&LRG_AIR_VENT_COMPONENT (object)->link);
	G_OBJECT_CLASS (lrg_air_vent_component_parent_class)->finalize (object);
}

static void
lrg_air_vent_component_class_init (LrgAirVentComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_vent_component_finalize;
	object_class->get_property = lrg_air_vent_component_get_property;
	object_class->set_property = lrg_air_vent_component_set_property;
	component_class->fixed_update = lrg_air_vent_component_fixed_update;
	component_class->world_exited = lrg_air_vent_component_world_exited;

	/**
	 * LrgAirVentComponent:kind:
	 *
	 * What it joins.
	 *
	 * Since: 0.36
	 */
	vent_props[VENT_KIND] = g_param_spec_enum ("kind", NULL, "What it joins", LRG_TYPE_AIR_VENT_KIND, LRG_AIR_VENT_FAN, rw);

	/**
	 * LrgAirVentComponent:flow:
	 *
	 * m3/s that it moves with nothing against it: 0.03 for a bathroom, 0.5 for a
	 * table fan, 5 for a tunnel.
	 *
	 * Since: 0.36
	 */
	vent_props[VENT_FLOW] = g_param_spec_float ("flow", NULL, "m3/s", 0.0f, 10000.0f, 0.5f, rw);

	/**
	 * LrgAirVentComponent:pressure:
	 *
	 * Pascal against which it moves nothing: 30 for a bathroom fan, 100 to 500 for
	 * one in a duct.  A #LrgAirVentKind that only stirs has no use for it.
	 *
	 * Since: 0.36
	 */
	vent_props[VENT_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pa it stalls at", 0.1f, 1e6f, 100.0f, rw);

	/**
	 * LrgAirVentComponent:radius:
	 *
	 * Metres, of the grille or the blades: the air leaves at the flow over the
	 * area.
	 *
	 * Since: 0.36
	 */
	vent_props[VENT_RADIUS] = g_param_spec_float ("radius", NULL, "m of the grille", 0.01f, 50.0f, 0.2f, rw);

	/**
	 * LrgAirVentComponent:depth:
	 *
	 * Metres behind the entity where %LRG_AIR_VENT_THROUGH takes its air: past the
	 * wall it is in.
	 *
	 * Since: 0.36
	 */
	vent_props[VENT_DEPTH] = g_param_spec_float ("depth", NULL, "m to the air behind it", 0.0f, 1000.0f, 0.6f, rw);

	/**
	 * LrgAirVentComponent:running:
	 *
	 * Whether it is on.
	 *
	 * Since: 0.36
	 */
	vent_props[VENT_RUNNING] = g_param_spec_boolean ("running", NULL, "Whether it is on", TRUE, rw);
	g_object_class_install_properties (object_class, VENT_N, vent_props);
}

static void
lrg_air_vent_component_init (LrgAirVentComponent *self)
{
	self->speed = 1.0f;
	link_init (&self->link);
	self->flow = 0.5f;
	self->pressure = 100.0f;
	self->radius = 0.2f;
	self->depth = 0.6f;
	self->running = TRUE;
}

LrgAirVentComponent *
lrg_air_vent_component_new (LrgAirVentKind kind,
                            gfloat         flow)
{
	return g_object_new (LRG_TYPE_AIR_VENT_COMPONENT, "kind", kind, "flow", flow, NULL);
}

/* ==========================================================================
 * LrgAirTankComponent
 * ========================================================================== */

struct _LrgAirTankComponent
{
	LrgComponent parent_instance;

	Link         link;
	gchar       *gas;
	gfloat       volume;           /* m3 */
	gfloat       pressure;         /* Pa */
	gfloat       temperature;      /* K */
	gfloat       hole;             /* m */
	gboolean     open;
	gboolean     full;             /* @content follows from the properties */
	LrgAirSample content;          /* at the last look */
};

G_DEFINE_FINAL_TYPE (LrgAirTankComponent, lrg_air_tank_component, LRG_TYPE_COMPONENT)

enum
{
	TANK_0,
	TANK_GAS,
	TANK_VOLUME,
	TANK_PRESSURE,
	TANK_TEMPERATURE,
	TANK_HOLE,
	TANK_OPEN,
	TANK_N
};

static GParamSpec *tank_props[TANK_N];

/* what the properties say is in it */
static void
fill_tank (LrgAirTankComponent *self)
{
	LrgAirSample *air = &self->content;

	if (!self->full)
		return;
	lrg_air_sample_init_standard (air, self->pressure, self->temperature, 0.0);
	if (self->gas != NULL && *self->gas != '\0' && strcmp (self->gas, "air") != 0)
	{
		const GEnumValue *species;
		GEnumClass       *klass = g_type_class_ref (LRG_TYPE_AIR_SPECIES);

		species = g_enum_get_value_by_nick (klass, self->gas);
		if (species == NULL || species->value == LRG_AIR_SOOT || species->value == LRG_AIR_TRACER)
			g_warning ("LrgAirTankComponent: no gas is called \"%s\", it holds air", self->gas);
		else
		{
			gdouble r;
			gdouble cv;

			memset (air->content, 0, sizeof air->content);
			air->content[species->value] = 1.0f;
			/* p = rho R T */
			_lrg_air_heat_capacity (air->content, self->temperature, &r, &cv);
			air->density = air->content[species->value] = (gfloat) (self->pressure / (r * self->temperature));
		}
		g_type_class_unref (klass);
	}
}

/* what is in it now goes into @content, before the tank of the gas goes away */
static void
look_into (LrgAirTankComponent *self)
{
	g_autoptr(GObject) flow = g_weak_ref_get (&self->link.flow);
	LrgAirSample       now;

	if (flow != NULL && self->link.gas != 0 && lrg_air_gas_get_tank (lrg_air_flow_get_gas (LRG_AIR_FLOW (flow)), self->link.gas, &now, NULL))
	{
		self->content = now;
		self->full = FALSE;
	}
}

static void
set_hole (LrgAirTankComponent *self,
          LrgAirFlow          *flow)
{
	lrg_air_gas_set_hole (lrg_air_flow_get_gas (flow), self->link.gas,
	                      self->open ? 0.25 * G_PI * self->hole * self->hole : 0.0);
}

/* Shut, with what is left in it. */
static void
rest_tank (LrgComponent *component)
{
	look_into (LRG_AIR_TANK_COMPONENT (component));
	link_drop (&LRG_AIR_TANK_COMPONENT (component)->link);
}

static void
lrg_air_tank_component_fixed_update (LrgComponent *component,
                                     gfloat        step)
{
	LrgAirTankComponent *self = LRG_AIR_TANK_COMPONENT (component);
	LrgAirFlow          *flow;
	gfloat               at[3];
	gboolean             anew;

	(void) step;
	look_into (self);
	flow = link_follow (&self->link, component, rest_tank, &anew);
	if (flow == NULL || !anew)
		return;
	fill_tank (self);
	air_beside (flow, self->link.at, self->link.ahead, at);
	self->link.gas = lrg_air_gas_add_tank (lrg_air_flow_get_gas (flow), at, self->volume, &self->content);
	set_hole (self, flow);
}

static void
lrg_air_tank_component_world_exited (LrgComponent *component,
                                     LrgWorld3D   *world)
{
	(void) world;
	rest_tank (component);
}

gdouble
lrg_air_tank_component_get_content (LrgAirTankComponent *self,
                                    LrgAirSample        *out_air)
{
	g_autoptr(GObject) flow = NULL;
	gdouble            rate = 0.0;

	g_return_val_if_fail (LRG_IS_AIR_TANK_COMPONENT (self) && out_air != NULL, 0.0);

	flow = g_weak_ref_get (&self->link.flow);
	if (flow != NULL && self->link.gas != 0 && !self->link.stale
	    && lrg_air_gas_get_tank (lrg_air_flow_get_gas (LRG_AIR_FLOW (flow)), self->link.gas, out_air, &rate))
		return rate;
	fill_tank (self);
	*out_air = self->content;
	return 0.0;
}

void
_lrg_air_tank_component_set_content (LrgAirTankComponent *self,
                                     const LrgAirSample  *air)
{
	link_drop (&self->link);
	self->content = *air;
	self->full = FALSE;
}

static void
lrg_air_tank_component_get_property (GObject    *object,
                                     guint       prop_id,
                                     GValue     *value,
                                     GParamSpec *pspec)
{
	LrgAirTankComponent *self = LRG_AIR_TANK_COMPONENT (object);

	switch (prop_id)
	{
	case TANK_GAS:         g_value_set_string (value, self->gas); break;
	case TANK_VOLUME:      g_value_set_float (value, self->volume); break;
	case TANK_PRESSURE:    g_value_set_float (value, self->pressure); break;
	case TANK_TEMPERATURE: g_value_set_float (value, self->temperature); break;
	case TANK_HOLE:        g_value_set_float (value, self->hole); break;
	case TANK_OPEN:        g_value_set_boolean (value, self->open); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_tank_component_set_property (GObject      *object,
                                     guint         prop_id,
                                     const GValue *value,
                                     GParamSpec   *pspec)
{
	LrgAirTankComponent *self = LRG_AIR_TANK_COMPONENT (object);

	/* the valve lets it keep what it has, the rest fills it again */
	if (prop_id == TANK_HOLE || prop_id == TANK_OPEN)
	{
		g_autoptr(GObject) flow = g_weak_ref_get (&self->link.flow);

		if (prop_id == TANK_HOLE)
			self->hole = g_value_get_float (value);
		else
			self->open = g_value_get_boolean (value);
		if (flow != NULL && self->link.gas != 0)
			set_hole (self, LRG_AIR_FLOW (flow));
		return;
	}
	switch (prop_id)
	{
	case TANK_GAS:
		g_free (self->gas);
		self->gas = g_value_dup_string (value);
		break;
	case TANK_VOLUME:      self->volume = g_value_get_float (value); break;
	case TANK_PRESSURE:    self->pressure = g_value_get_float (value); break;
	case TANK_TEMPERATURE: self->temperature = g_value_get_float (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	link_drop (&self->link);
	self->full = TRUE;
}

static void
lrg_air_tank_component_finalize (GObject *object)
{
	LrgAirTankComponent *self = LRG_AIR_TANK_COMPONENT (object);

	link_clear (&self->link);
	g_free (self->gas);
	G_OBJECT_CLASS (lrg_air_tank_component_parent_class)->finalize (object);
}

static void
lrg_air_tank_component_class_init (LrgAirTankComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_tank_component_finalize;
	object_class->get_property = lrg_air_tank_component_get_property;
	object_class->set_property = lrg_air_tank_component_set_property;
	component_class->fixed_update = lrg_air_tank_component_fixed_update;
	component_class->world_exited = lrg_air_tank_component_world_exited;

	/**
	 * LrgAirTankComponent:gas:
	 *
	 * What it holds: `air`, or the nick of an #LrgAirSpecies that is a gas, such as
	 * `oxygen` or `carbon-dioxide`.
	 *
	 * Since: 0.36
	 */
	tank_props[TANK_GAS] = g_param_spec_string ("gas", NULL, "What it holds", "air", rw);

	/**
	 * LrgAirTankComponent:volume:
	 *
	 * m3 inside: 0.012 for a diver's bottle.
	 *
	 * Since: 0.36
	 */
	tank_props[TANK_VOLUME] = g_param_spec_float ("volume", NULL, "m3", 1e-6f, 1e6f, 0.012f, rw);

	/**
	 * LrgAirTankComponent:pressure:
	 *
	 * Absolute pressure in pascal when the level begins: 200 bar are 2e7.
	 *
	 * Since: 0.36
	 */
	tank_props[TANK_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pa, absolute", 0.0f, 1e9f, 2e7f, rw);

	/**
	 * LrgAirTankComponent:temperature:
	 *
	 * Of the gas, in kelvin, when the level begins.
	 *
	 * Since: 0.36
	 */
	tank_props[TANK_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K", 1.0f, 5000.0f, 293.15f, rw);

	/**
	 * LrgAirTankComponent:hole:
	 *
	 * Metres across the hole or the open valve.
	 *
	 * Since: 0.36
	 */
	tank_props[TANK_HOLE] = g_param_spec_float ("hole", NULL, "m across", 0.0f, 100.0f, 0.004f, rw);

	/**
	 * LrgAirTankComponent:open:
	 *
	 * Whether gas can leave.
	 *
	 * Since: 0.36
	 */
	tank_props[TANK_OPEN] = g_param_spec_boolean ("open", NULL, "Whether gas can leave", FALSE, rw);
	g_object_class_install_properties (object_class, TANK_N, tank_props);
}

static void
lrg_air_tank_component_init (LrgAirTankComponent *self)
{
	link_init (&self->link);
	self->gas = g_strdup ("air");
	self->volume = 0.012f;
	self->pressure = 2e7f;
	self->temperature = 293.15f;
	self->hole = 0.004f;
	self->full = TRUE;
}

LrgAirTankComponent *
lrg_air_tank_component_new (const gchar *gas,
                            gfloat       volume,
                            gfloat       pressure)
{
	return g_object_new (LRG_TYPE_AIR_TANK_COMPONENT, "gas", gas != NULL ? gas : "air", "volume", volume, "pressure", pressure, NULL);
}

/* ==========================================================================
 * LrgAirSourceComponent
 * ========================================================================== */

struct _LrgAirSourceComponent
{
	LrgComponent  parent_instance;

	Link          link;
	LrgAirSpecies species;
	gfloat        rate;            /* g/s */
	gfloat        watts;
	gfloat        temperature;     /* K */
	gboolean      running;
	gfloat        share;           /* by its current, 1 when it runs by itself */
	gfloat        heat;            /* W it gets, below 0 when it runs by itself */
};

static void lrg_air_source_component_powered_init (LrgPoweredInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAirSourceComponent, lrg_air_source_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_POWERED, lrg_air_source_component_powered_init))

enum
{
	SOURCE_0,
	SOURCE_SPECIES,
	SOURCE_RATE,
	SOURCE_WATTS,
	SOURCE_TEMPERATURE,
	SOURCE_RUNNING,
	SOURCE_N
};

static GParamSpec *source_props[SOURCE_N];

/* What an appliance on the same entity gives it; NULL: it runs by itself. */
static gdouble
lrg_air_source_component_set_power (LrgPowered     *powered,
                                    const LrgPower *power)
{
	LrgAirSourceComponent *self = LRG_AIR_SOURCE_COMPONENT (powered);
	/* it warms with what there is, and cools by its share of what it can.  Each change
	 * is another source, so small ones are left out */
	const gfloat           share = power != NULL ? (gfloat) (floor (MIN (power->share, 10.0) * 64.0 + 0.5) / 64.0) : 1.0f;
	const gfloat           heat = power == NULL ? -1.0f : self->running && self->watts > 0.0f ? (gfloat) power->watts : 0.0f;

	if (share != self->share || (heat < 0.0f) != (self->heat < 0.0f) || fabsf (heat - self->heat) > 0.01f * MAX (heat, self->heat))
	{
		self->share = share;
		self->heat = heat;
		self->link.stale = TRUE;
	}
	return power != NULL ? (gdouble) heat : 0.0;
}

static void
lrg_air_source_component_powered_init (LrgPoweredInterface *iface)
{
	iface->set_power = lrg_air_source_component_set_power;
}

static void
rest_source (LrgComponent *component)
{
	link_drop (&LRG_AIR_SOURCE_COMPONENT (component)->link);
}

static void
lrg_air_source_component_fixed_update (LrgComponent *component,
                                       gfloat        step)
{
	LrgAirSourceComponent *self = LRG_AIR_SOURCE_COMPONENT (component);
	LrgAirFlow            *flow;
	gfloat                 at[3];
	gboolean               anew;

	(void) step;
	if (!self->running)
	{
		if (self->link.gas != 0)
			link_drop (&self->link);
		return;
	}
	flow = link_follow (&self->link, component, rest_source, &anew);
	if (flow == NULL || !anew)
		return;
	air_beside (flow, self->link.at, self->link.ahead, at);
	self->link.gas = lrg_air_gas_add_source (lrg_air_flow_get_gas (flow), at, self->species, 1e-3 * self->rate * self->share, self->temperature,
	                                         self->watts > 0.0f && self->heat >= 0.0f ? self->heat : self->watts * self->share);
}

static void
lrg_air_source_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	(void) world;
	link_drop (&LRG_AIR_SOURCE_COMPONENT (component)->link);
}

static void
lrg_air_source_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgAirSourceComponent *self = LRG_AIR_SOURCE_COMPONENT (object);

	switch (prop_id)
	{
	case SOURCE_SPECIES:     g_value_set_enum (value, (gint) self->species); break;
	case SOURCE_RATE:        g_value_set_float (value, self->rate); break;
	case SOURCE_WATTS:       g_value_set_float (value, self->watts); break;
	case SOURCE_TEMPERATURE: g_value_set_float (value, self->temperature); break;
	case SOURCE_RUNNING:     g_value_set_boolean (value, self->running); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_air_source_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgAirSourceComponent *self = LRG_AIR_SOURCE_COMPONENT (object);

	switch (prop_id)
	{
	case SOURCE_SPECIES:     self->species = (LrgAirSpecies) g_value_get_enum (value); break;
	case SOURCE_RATE:        self->rate = g_value_get_float (value); break;
	case SOURCE_WATTS:       self->watts = g_value_get_float (value); break;
	case SOURCE_TEMPERATURE: self->temperature = g_value_get_float (value); break;
	case SOURCE_RUNNING:     self->running = g_value_get_boolean (value); break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		return;
	}
	self->link.stale = TRUE;
}

static void
lrg_air_source_component_finalize (GObject *object)
{
	link_clear (&LRG_AIR_SOURCE_COMPONENT (object)->link);
	G_OBJECT_CLASS (lrg_air_source_component_parent_class)->finalize (object);
}

static void
lrg_air_source_component_class_init (LrgAirSourceComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_air_source_component_finalize;
	object_class->get_property = lrg_air_source_component_get_property;
	object_class->set_property = lrg_air_source_component_set_property;
	component_class->fixed_update = lrg_air_source_component_fixed_update;
	component_class->world_exited = lrg_air_source_component_world_exited;

	/**
	 * LrgAirSourceComponent:species:
	 *
	 * What comes out.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_SPECIES] = g_param_spec_enum ("species", NULL, "What comes out", LRG_TYPE_AIR_SPECIES, LRG_AIR_METHANE, rw);

	/**
	 * LrgAirSourceComponent:rate:
	 *
	 * Grams a second: 0.01 of carbon dioxide for a person at rest, 0.2 of methane
	 * for an open burner of a stove.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_RATE] = g_param_spec_float ("rate", NULL, "Grams a second", 0.0f, 1e6f, 0.0f, rw);

	/**
	 * LrgAirSourceComponent:watts:
	 *
	 * Heat that it gives off besides; less than 0 cools.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_WATTS] = g_param_spec_float ("watts", NULL, "W", -1e8f, 1e8f, 0.0f, rw);

	/**
	 * LrgAirSourceComponent:temperature:
	 *
	 * Of what comes out, in kelvin.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "K", 1.0f, 5000.0f, 293.15f, rw);

	/**
	 * LrgAirSourceComponent:running:
	 *
	 * Whether it is on.
	 *
	 * Since: 0.36
	 */
	source_props[SOURCE_RUNNING] = g_param_spec_boolean ("running", NULL, "Whether it is on", TRUE, rw);
	g_object_class_install_properties (object_class, SOURCE_N, source_props);
}

static void
lrg_air_source_component_init (LrgAirSourceComponent *self)
{
	self->share = 1.0f;
	self->heat = -1.0f;
	link_init (&self->link);
	self->species = LRG_AIR_METHANE;
	self->temperature = 293.15f;
	self->running = TRUE;
}

LrgAirSourceComponent *
lrg_air_source_component_new (LrgAirSpecies species,
                              gfloat        rate,
                              gfloat        watts)
{
	return g_object_new (LRG_TYPE_AIR_SOURCE_COMPONENT, "species", species, "rate", 1e3f * rate, "watts", watts, NULL);
}
