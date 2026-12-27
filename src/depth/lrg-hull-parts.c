/* lrg-hull-parts.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHullRoomComponent and LrgHullPartComponent: what a level file says of the
 * rooms and walls of a hull, and what their walls look like when they have borne
 * too much.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../substance/lrg-made-of-private.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "lrg-hull-component-private.h"
#include "../electric/lrg-powered.h"

GType
lrg_hull_room_kind_get_type (void)
{
	static gsize type = 0;

	if (g_once_init_enter (&type))
	{
		static const GEnumValue values[] = {
			{ LRG_HULL_ROOM_CABIN, "LRG_HULL_ROOM_CABIN", "cabin" },
			{ LRG_HULL_ROOM_TANK, "LRG_HULL_ROOM_TANK", "tank" },
			{ LRG_HULL_ROOM_BOTTLE, "LRG_HULL_ROOM_BOTTLE", "bottle" },
			{ 0, NULL, NULL }
		};

		g_once_init_leave (&type, g_enum_register_static ("LrgHullRoomKind", values));
	}
	return type;
}

/* ==========================================================================
 * Rooms
 * ========================================================================== */

struct _LrgHullRoomComponent
{
	LrgComponent      parent_instance;

	LrgHullRoomKind   kind;
	LrgCollider3DKind shape;
	gfloat            size[3];
	gfloat            volume;
	gfloat            pressure;
	gfloat            temperature;
	gfloat            water;
	gfloat            port;
	gfloat            vent;
	gfloat            valve;
	gfloat            pump_rate;
	gfloat            pump_pressure;
	gfloat            flood;
	gfloat            blow;
	gfloat            pump;
	LrgHullComponent *hull;             /* weak */
	guint             number;
	gfloat            speed;            /* of its pump by the current, 1 when it runs by itself */
};

static void lrg_hull_room_component_powered_init (LrgPoweredInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgHullRoomComponent, lrg_hull_room_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_POWERED, lrg_hull_room_component_powered_init))

enum
{
	ROOM_0,
	ROOM_KIND,
	ROOM_SHAPE,
	ROOM_SIZE_X,
	ROOM_SIZE_Y,
	ROOM_SIZE_Z,
	ROOM_VOLUME,
	ROOM_PRESSURE,
	ROOM_TEMPERATURE,
	ROOM_WATER,
	ROOM_PORT,
	ROOM_VENT,
	ROOM_VALVE,
	ROOM_PUMP_RATE,
	ROOM_PUMP_PRESSURE,
	ROOM_FLOOD,
	ROOM_BLOW,
	ROOM_PUMP,
	ROOM_N
};

static GParamSpec *room_props[ROOM_N];

gboolean
_lrg_hull_room_component_plan (LrgHullRoomComponent *self,
                               HullRoomPlan         *out)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       m[16];
	gfloat       size[3];
	guint        k;

	memset (out, 0, sizeof *out);
	if (entity == NULL)
		return FALSE;
	lrg_entity3d_get_world_matrix (entity, m);
	for (k = 0; k < 3; k++)
	{
		size[k] = self->size[k] * sqrtf (m[4 * k] * m[4 * k] + m[4 * k + 1] * m[4 * k + 1] + m[4 * k + 2] * m[4 * k + 2]);
		if (!(size[k] >= 1e-3f && size[k] <= 1e5f))
			return FALSE;
	}
	out->kind = self->kind;
	out->volume = self->volume;
	out->pressure = self->pressure;
	out->temperature = self->temperature;
	out->water = self->water;
	out->port = self->port;
	out->vent = self->vent;
	out->valve = self->valve;
	out->pump_rate = self->pump_rate;
	out->pump_pressure = self->pump_pressure;
	out->flood = self->flood;
	out->blow = self->blow;
	out->pump = self->pump * self->speed;
	if (self->kind == LRG_HULL_ROOM_BOTTLE)
		return TRUE;
	switch (self->shape)
	{
	case LRG_COLLIDER3D_SPHERE:   out->shape = lrg_physics_shape_new_sphere (0.5f * size[0]); break;
	case LRG_COLLIDER3D_CYLINDER: out->shape = lrg_physics_shape_new_cylinder (0.5f * size[0], 0.5f * size[1]); break;
	case LRG_COLLIDER3D_CAPSULE:
		out->shape = lrg_physics_shape_new_capsule (0.5f * size[0], MAX (0.5f * (size[1] - size[0]), 1e-3f));
		break;
	default:                      out->shape = lrg_physics_shape_new_box (0.5f * size[0], 0.5f * size[1], 0.5f * size[2]); break;
	}
	return out->shape != NULL;
}

void
_lrg_hull_room_component_join (LrgHullRoomComponent *self,
                               LrgHullComponent     *hull,
                               guint                 number)
{
	g_set_weak_pointer (&self->hull, hull);
	self->number = number;
}

guint
lrg_hull_room_component_get_number (LrgHullRoomComponent *self)
{
	g_return_val_if_fail (LRG_IS_HULL_ROOM_COMPONENT (self), 0);
	return self->hull != NULL ? self->number : 0;
}

gboolean
lrg_hull_room_component_get_state (LrgHullRoomComponent *self,
                                   LrgHullRoomState     *out)
{
	LrgHull *hull;

	g_return_val_if_fail (LRG_IS_HULL_ROOM_COMPONENT (self) && out != NULL, FALSE);
	hull = self->hull != NULL ? lrg_hull_component_get_hull (self->hull) : NULL;
	if (hull == NULL)
	{
		memset (out, 0, sizeof *out);
		return FALSE;
	}
	return lrg_hull_get_room (hull, self->number, out);
}

/* What only turns valves does so at once; everything else is another hull. */
static void
room_changed (LrgHullRoomComponent *self,
              guint                 prop_id)
{
	if (self->hull == NULL)
		return;
	if (prop_id == ROOM_FLOOD || prop_id == ROOM_BLOW || prop_id == ROOM_PUMP)
	{
		HullRoomPlan plan;

		memset (&plan, 0, sizeof plan);
		plan.flood = self->flood;
		plan.blow = self->blow;
		plan.pump = self->pump * self->speed;
		_lrg_hull_component_steer_room (self->hull, self->number, &plan);
	}
	else
		lrg_hull_component_rebuild (self->hull);
}

/* What an appliance on the same entity gives it; NULL: it runs by itself. */
static gdouble
lrg_hull_room_component_set_power (LrgPowered     *powered,
                                   const LrgPower *power)
{
	LrgHullRoomComponent *self = LRG_HULL_ROOM_COMPONENT (powered);
	const gfloat speed = power != NULL ? (gfloat) MIN (power->speed, 1.0) : 1.0f;

	if (speed != self->speed)
	{
		self->speed = speed;
		if (self->pump != 0.0f)
			room_changed (self, ROOM_PUMP);
	}
	return 0.0;
}

static void
lrg_hull_room_component_powered_init (LrgPoweredInterface *iface)
{
	iface->set_power = lrg_hull_room_component_set_power;
}

static void
lrg_hull_room_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgHullRoomComponent *self = LRG_HULL_ROOM_COMPONENT (object);

	switch (prop_id)
	{
	case ROOM_KIND: g_value_set_enum (value, self->kind); break;
	case ROOM_SHAPE: g_value_set_enum (value, self->shape); break;
	case ROOM_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case ROOM_SIZE_Y: g_value_set_float (value, self->size[1]); break;
	case ROOM_SIZE_Z: g_value_set_float (value, self->size[2]); break;
	case ROOM_VOLUME: g_value_set_float (value, self->volume); break;
	case ROOM_PRESSURE: g_value_set_float (value, self->pressure); break;
	case ROOM_TEMPERATURE: g_value_set_float (value, self->temperature); break;
	case ROOM_WATER: g_value_set_float (value, self->water); break;
	case ROOM_PORT: g_value_set_float (value, self->port); break;
	case ROOM_VENT: g_value_set_float (value, self->vent); break;
	case ROOM_VALVE: g_value_set_float (value, self->valve); break;
	case ROOM_PUMP_RATE: g_value_set_float (value, self->pump_rate); break;
	case ROOM_PUMP_PRESSURE: g_value_set_float (value, self->pump_pressure); break;
	case ROOM_FLOOD: g_value_set_float (value, self->flood); break;
	case ROOM_BLOW: g_value_set_float (value, self->blow); break;
	case ROOM_PUMP: g_value_set_float (value, self->pump); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hull_room_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgHullRoomComponent *self = LRG_HULL_ROOM_COMPONENT (object);

	/* a script may have worked out nonsense */
	if (G_VALUE_HOLDS_FLOAT (value) && isnan (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case ROOM_KIND: self->kind = g_value_get_enum (value); break;
	case ROOM_SHAPE: self->shape = g_value_get_enum (value); break;
	case ROOM_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case ROOM_SIZE_Y: self->size[1] = g_value_get_float (value); break;
	case ROOM_SIZE_Z: self->size[2] = g_value_get_float (value); break;
	case ROOM_VOLUME: self->volume = g_value_get_float (value); break;
	case ROOM_PRESSURE: self->pressure = g_value_get_float (value); break;
	case ROOM_TEMPERATURE: self->temperature = g_value_get_float (value); break;
	case ROOM_WATER: self->water = g_value_get_float (value); break;
	case ROOM_PORT: self->port = g_value_get_float (value); break;
	case ROOM_VENT: self->vent = g_value_get_float (value); break;
	case ROOM_VALVE: self->valve = g_value_get_float (value); break;
	case ROOM_PUMP_RATE: self->pump_rate = g_value_get_float (value); break;
	case ROOM_PUMP_PRESSURE: self->pump_pressure = g_value_get_float (value); break;
	case ROOM_FLOOD: self->flood = g_value_get_float (value); break;
	case ROOM_BLOW: self->blow = g_value_get_float (value); break;
	case ROOM_PUMP: self->pump = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	room_changed (self, prop_id);
}

static void
lrg_hull_room_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgHullRoomComponent *self = LRG_HULL_ROOM_COMPONENT (component);

	if (self->hull != NULL)
		lrg_hull_component_rebuild (self->hull);
	_lrg_hull_room_component_join (self, NULL, 0);
}

static void
lrg_hull_room_component_dispose (GObject *object)
{
	_lrg_hull_room_component_join (LRG_HULL_ROOM_COMPONENT (object), NULL, 0);
	G_OBJECT_CLASS (lrg_hull_room_component_parent_class)->dispose (object);
}

static void
lrg_hull_room_component_class_init (LrgHullRoomComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_hull_room_component_dispose;
	object_class->get_property = lrg_hull_room_component_get_property;
	object_class->set_property = lrg_hull_room_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_hull_room_component_world_exited;

	/**
	 * LrgHullRoomComponent:kind:
	 *
	 * What it is for.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_KIND] = g_param_spec_enum ("kind", NULL, "What it is for", LRG_TYPE_HULL_ROOM_KIND, LRG_HULL_ROOM_CABIN, flags);

	/**
	 * LrgHullRoomComponent:shape:
	 *
	 * A box, sphere, cylinder or capsule; the round ones stand along y.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_SHAPE] = g_param_spec_enum ("shape", NULL, "Shape of its inside", LRG_TYPE_COLLIDER3D_KIND, LRG_COLLIDER3D_BOX, flags);

	/**
	 * LrgHullRoomComponent:size-x:
	 *
	 * Metres along x of its entity: the width of a box, twice the radius of
	 * the round shapes.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x of its entity", 0.01f, 10000.0f, 2.0f, flags);

	/**
	 * LrgHullRoomComponent:size-y:
	 *
	 * Metres along y: the height of a box, the length of a cylinder or a
	 * capsule.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres along y", 0.01f, 10000.0f, 2.0f, flags);

	/**
	 * LrgHullRoomComponent:size-z:
	 *
	 * Metres along z, for a box.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z", 0.01f, 10000.0f, 2.0f, flags);

	/**
	 * LrgHullRoomComponent:volume:
	 *
	 * m3 of a bottle.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_VOLUME] = g_param_spec_float ("volume", NULL, "m3 of a bottle", 1e-5f, 1e6f, 0.05f, flags);

	/**
	 * LrgHullRoomComponent:pressure:
	 *
	 * Pascal, absolute, it begins with; 2e7 for a full bottle.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pascal", 0.0f, 1e9f, 101325.0f, flags);

	/**
	 * LrgHullRoomComponent:temperature:
	 *
	 * Kelvin it begins with.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_TEMPERATURE] = g_param_spec_float ("temperature", NULL, "Kelvin it begins with", 1.0f, 5000.0f, 293.15f, flags);

	/**
	 * LrgHullRoomComponent:water:
	 *
	 * How much of it is water when it begins, 0 to 1.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_WATER] = g_param_spec_float ("water", NULL, "How much of it is water when it begins", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgHullRoomComponent:port:
	 *
	 * m2 of the flood port at its bottom, which is always open to the sea.  0
	 * for a cabin or a trim tank, which only its pump fills.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_PORT] = g_param_spec_float ("port", NULL, "m2 of the flood port at its bottom", 0.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgHullRoomComponent:vent:
	 *
	 * m2 of the vent at its top; #LrgHullRoomComponent:flood opens it.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_VENT] = g_param_spec_float ("vent", NULL, "m2 of the vent at its top", 0.0f, 1000.0f, 0.002f, flags);

	/**
	 * LrgHullRoomComponent:valve:
	 *
	 * m2 of the valve to the bottles of the hull; #LrgHullRoomComponent:blow
	 * opens it.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_VALVE] = g_param_spec_float ("valve", NULL, "m2 of the valve to the bottles of the hull", 0.0f, 1.0f, 2e-5f, flags);

	/**
	 * LrgHullRoomComponent:pump-rate:
	 *
	 * m3/s of its pump, 0 for none.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_PUMP_RATE] = g_param_spec_float ("pump-rate", NULL, "m3/s of its pump", 0.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgHullRoomComponent:pump-pressure:
	 *
	 * Pascal against which the pump moves nothing.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_PUMP_PRESSURE] = g_param_spec_float ("pump-pressure", NULL, "Pascal against which the pump moves nothing", 1.0f, 1e9f, 4e6f, flags);

	/**
	 * LrgHullRoomComponent:flood:
	 *
	 * How far the vent is open: the air leaves and water comes in through the
	 * port.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_FLOOD] = g_param_spec_float ("flood", NULL, "How far the vent is open", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgHullRoomComponent:blow:
	 *
	 * How far the valve of compressed air is open.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_BLOW] = g_param_spec_float ("blow", NULL, "How far the valve of compressed air is open", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgHullRoomComponent:pump:
	 *
	 * How fast the pump runs: above 0 water goes out to the sea, below 0 it
	 * comes in.
	 *
	 * Since: 0.36
	 */
	room_props[ROOM_PUMP] = g_param_spec_float ("pump", NULL, "How fast the pump runs", -1.0f, 1.0f, 0.0f, flags);

	g_object_class_install_properties (object_class, ROOM_N, room_props);
}

static void
lrg_hull_room_component_init (LrgHullRoomComponent *self)
{
	self->speed = 1.0f;
	self->shape = LRG_COLLIDER3D_BOX;
	self->size[0] = 2.0f;
	self->size[1] = 2.0f;
	self->size[2] = 2.0f;
	self->volume = 0.05f;
	self->pressure = 101325.0f;
	self->temperature = 293.15f;
	self->vent = 0.002f;
	self->valve = 2e-5f;
	self->pump_pressure = 4e6f;
}

LrgHullRoomComponent *
lrg_hull_room_component_new (LrgHullRoomKind kind)
{
	return g_object_new (LRG_TYPE_HULL_ROOM_COMPONENT, "kind", kind, NULL);
}

/* ==========================================================================
 * Walls
 * ========================================================================== */

struct _LrgHullPartComponent
{
	LrgComponent      parent_instance;

	LrgHullShape      shape;
	gfloat            size[3];
	gfloat            thickness;
	gfloat            spacing;
	gfloat            rib[2];
	gfloat            quality;
	gfloat            out_of_round;
	gfloat            holds;
	gchar            *material;
	gchar            *from;
	gchar            *to;
	gboolean          clamped;
	gfloat            open;
	gboolean          broken;
	gboolean          bends;
	gboolean          half;
	LrgHullComponent *hull;             /* weak */
	guint             number;
	/* what is shown */
	gfloat            shown;            /* m of all it is bent, G_MAXFLOAT: nothing yet */
	gfloat            solid;            /* the same of its collider */
	gfloat            cracks;
	gboolean          hidden;
};

G_DEFINE_FINAL_TYPE (LrgHullPartComponent, lrg_hull_part_component, LRG_TYPE_COMPONENT)

enum
{
	PART_0,
	PART_SHAPE,
	PART_MATERIAL,
	PART_FROM,
	PART_TO,
	PART_CLAMPED,
	PART_OPEN,
	PART_BROKEN,
	PART_BENDS,
	PART_HALF,
	PART_LOAD,
	PART_SIZE_X,
	PART_SIZE_Y,
	PART_SIZE_Z,
	PART_THICKNESS,
	PART_SPACING,
	PART_RIB_HEIGHT,
	PART_RIB_THICKNESS,
	PART_QUALITY,
	PART_HOLDS,
	PART_OUT_OF_ROUND,
	PART_N
};

static GParamSpec *part_props[PART_N];

/* The sizes in metres of what is there, and which of them goes through. */
static gboolean
measure (LrgHullPartComponent *self,
         gfloat               *size,
         guint                *out_thin)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent *drawn;
	gfloat        m[16];
	guint         k;

	if (entity == NULL)
		return FALSE;
	memcpy (size, self->size, 3 * sizeof (gfloat));
	drawn = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	if (size[0] <= 0.0f && size[1] <= 0.0f && size[2] <= 0.0f && drawn != NULL)
		lrg_mesh_renderer_component_get_size (LRG_MESH_RENDERER_COMPONENT (drawn), size);
	lrg_entity3d_get_world_matrix (entity, m);
	*out_thin = 0;
	for (k = 0; k < 3; k++)
	{
		size[k] *= sqrtf (m[4 * k] * m[4 * k] + m[4 * k + 1] * m[4 * k + 1] + m[4 * k + 2] * m[4 * k + 2]);
		if (!(size[k] >= 0.0f && size[k] <= 1e5f))
			return FALSE;
		if (size[k] < size[*out_thin])
			*out_thin = k;
	}
	return TRUE;
}

gboolean
_lrg_hull_part_component_plan (LrgHullPartComponent *self,
                               HullPartPlan         *out)
{
	LrgHullWall *w = &out->wall;
	gfloat       size[3];
	guint        thin;

	memset (out, 0, sizeof *out);
	if (!measure (self, size, &thin))
		return FALSE;
	lrg_hull_wall_init (w, self->shape, 1.0, 0.01, NULL);
	if (self->material != NULL && self->material[0] != '\0')
	{
		out->own_material = TRUE;
		if (!lrg_hull_material_init_preset (&w->material, self->material))
			g_warning ("hull-part3d: there is no material \"%s\"; it is mild steel now", self->material);
	}
	else
	{
		/* nobody said it for the hull: it is what the part, or what it hangs on, is made of */
		g_autoptr(LrgMadeOf) made = lrg_made_of_find_for (lrg_component_get_entity (LRG_COMPONENT (self)), "breaking");

		if (made != NULL && lrg_made_of_fill_hull_material (made, &w->material))
		{
			gboolean hollow;

			out->made = TRUE;
			out->made_thickness = _lrg_made_of_get_wall (made, &hollow);
			/* "steel" of a boiler does not say how thick it is */
			if (!hollow && (self->shape == LRG_HULL_CYLINDER || self->shape == LRG_HULL_SPHERE))
				out->made_thickness = 0.0;
		}
	}
	switch (self->shape)
	{
	case LRG_HULL_CYLINDER:
		w->radius = 0.5 * size[0];
		w->width = size[1];
		break;
	case LRG_HULL_SPHERE:
		w->radius = 0.5 * size[0];
		break;
	case LRG_HULL_DISC:
		w->radius = 0.25 * (size[(thin + 1u) % 3u] + size[(thin + 2u) % 3u]);
		break;
	default:
		w->width = size[(thin + 1u) % 3u];
		w->height = size[(thin + 2u) % 3u];
		break;
	}
	out->own_thickness = self->thickness > 0.0f;
	w->thickness = self->thickness;
	out->own_ribs = self->spacing != 0.0f || self->shape != LRG_HULL_CYLINDER;
	w->spacing = MAX (self->spacing, 0.0f);
	w->rib_height = self->rib[0];
	w->rib_thickness = self->rib[1];
	w->quality = self->quality;
	w->clamped = self->clamped;
	out->holds = self->holds;
	out->half = self->half && self->shape == LRG_HULL_SPHERE;
	w->out_of_round = self->out_of_round;
	out->open = self->open;
	out->broken = self->broken;
	out->from = self->from != NULL && self->from[0] != '\0' ? self->from : NULL;
	out->to = self->to != NULL && self->to[0] != '\0' ? self->to : NULL;
	return TRUE;
}

gboolean
_lrg_hull_entity_place (LrgEntity3D *entity,
                        LrgEntity3D *home,
                        gfloat      *out)
{
	gfloat m[2][16];
	guint  i;
	guint  j;
	guint  k;

	lrg_entity3d_get_world_matrix (home, m[0]);
	lrg_entity3d_get_world_matrix (entity, m[1]);
	for (i = 0; i < 2; i++)
		for (k = 0; k < 3; k++)
		{
			const gfloat length = sqrtf (m[i][4 * k] * m[i][4 * k] + m[i][4 * k + 1] * m[i][4 * k + 1] + m[i][4 * k + 2] * m[i][4 * k + 2]);

			if (!(length > 1e-9f && length < 1e9f) || !(fabsf (m[i][12 + k]) < 1e7f))
				return FALSE;
			for (j = 0; j < 3; j++)
				m[i][4 * k + j] /= length;
		}
	/* turned back by the hull: its axes are at right angles */
	for (k = 0; k < 4; k++)
	{
		gfloat v[3];

		for (j = 0; j < 3; j++)
			v[j] = m[1][4 * k + j] - (k == 3 ? m[0][12 + j] : 0.0f);
		for (j = 0; j < 3; j++)
			out[4 * k + j] = m[0][4 * j] * v[0] + m[0][4 * j + 1] * v[1] + m[0][4 * j + 2] * v[2];
		out[4 * k + 3] = k == 3 ? 1.0f : 0.0f;
	}
	return TRUE;
}

gboolean
_lrg_hull_part_component_place (LrgHullPartComponent *self,
                                LrgEntity3D          *home,
                                gfloat               *out)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	gfloat       m[16];
	gfloat       size[3];
	guint        thin;
	guint        k;

	if (entity == NULL || !measure (self, size, &thin) || !_lrg_hull_entity_place (entity, home, m))
		return FALSE;
	memcpy (out, m, 16 * sizeof (gfloat));
	if (self->shape != LRG_HULL_PLATE && self->shape != LRG_HULL_DISC)
		return TRUE;
	/* x, y, z of the wall: its width, its height, the way through */
	for (k = 0; k < 3; k++)
	{
		memcpy (out + 4 * k, m + 4 * ((thin + 1u + k) % 3u), 3 * sizeof (gfloat));
	}
	return TRUE;
}

void
_lrg_hull_part_component_join (LrgHullPartComponent *self,
                               LrgHullComponent     *hull,
                               guint                 number)
{
	g_set_weak_pointer (&self->hull, hull);
	self->number = number;
}

guint
lrg_hull_part_component_get_number (LrgHullPartComponent *self)
{
	g_return_val_if_fail (LRG_IS_HULL_PART_COMPONENT (self), 0);
	return self->hull != NULL ? self->number : 0;
}

gboolean
lrg_hull_part_component_get_state (LrgHullPartComponent *self,
                                   LrgHullPartState     *out)
{
	LrgHull *hull;

	g_return_val_if_fail (LRG_IS_HULL_PART_COMPONENT (self) && out != NULL, FALSE);
	hull = self->hull != NULL ? lrg_hull_component_get_hull (self->hull) : NULL;
	if (hull == NULL)
	{
		memset (out, 0, sizeof *out);
		return FALSE;
	}
	return lrg_hull_get_part (hull, self->number, out);
}

/* The wall as it is bent, in the space of its entity. */
static LrgMeshData *
make_bent (LrgHullPartComponent *self,
           const HullBend       *bend,
           const HullPart       *part,
           const gfloat         *pose)
{
	const gfloat down[3] = { -pose[1], -pose[5], -pose[9] };
	guint        axis[3] = { 0, 1, 2 };
	gfloat       size[3];
	gfloat       scale[3];
	gfloat       m[16];
	guint        thin;
	guint        k;

	if (!measure (self, size, &thin))
		return NULL;
	lrg_entity3d_get_world_matrix (lrg_component_get_entity (LRG_COMPONENT (self)), m);
	for (k = 0; k < 3; k++)
		scale[k] = 1.0f / MAX (sqrtf (m[4 * k] * m[4 * k] + m[4 * k + 1] * m[4 * k + 1] + m[4 * k + 2] * m[4 * k + 2]), 1e-6f);
	if (self->shape == LRG_HULL_PLATE || self->shape == LRG_HULL_DISC)
	{
		for (k = 0; k < 3; k++)
			axis[k] = (thin + 1u + k) % 3u;
		return _lrg_hull_bend_make_mesh (bend, part, axis, scale, MAX (size[thin], 0.002f), down);
	}
	return _lrg_hull_bend_make_mesh (bend, part, axis, scale, MAX ((gfloat) bend->wall.thickness, 0.004f), down);
}

gboolean
_lrg_hull_part_component_show (LrgHullPartComponent *self,
                               LrgHull              *hull,
                               gfloat                scale,
                               gboolean              may)
{
	LrgEntity3D    *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgComponent   *drawn;
	LrgComponent   *solid;
	const HullPart *part = self->number > 0 && self->number <= hull->parts->len ? g_ptr_array_index (hull->parts, self->number - 1u) : NULL;
	HullBend        bend;
	LrgMeshData    *mesh;
	gfloat          looks;
	gfloat          cracks = 0.0f;
	gboolean        gone;
	guint           i;

	if (entity == NULL || part == NULL)
		return FALSE;
	self->broken = part->broken;
	self->open = (gfloat) part->open;
	/* what is brittle is not there any more once it is broken; metal hangs in rags */
	gone = part->broken && part->wall.material.stretch <= 0.0 && !part->folding && (part->fold.x <= 0.0 || part->fold.x > 0.9);
	gone = gone || (part->broken && part->holds > 0.0 && (self->shape == LRG_HULL_PLATE || self->shape == LRG_HULL_DISC));
	if (gone != self->hidden)
	{
		self->hidden = gone;
		lrg_entity3d_set_visible (entity, !gone);
	}
	if (!self->bends || gone)
		return FALSE;
	drawn = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	solid = lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	if (solid != NULL && lrg_collider_component3d_get_kind (LRG_COLLIDER_COMPONENT3D (solid)) != LRG_COLLIDER3D_MESH)
		solid = NULL;
	if (drawn == NULL && solid == NULL)
		return FALSE;
	_lrg_hull_bend_init (&bend, part, scale, self->half);
	looks = _lrg_hull_bend_measure (&bend);
	for (i = 0; i < HULL_CRACKS && !part->broken; i++)
		cracks += _lrg_hull_crack_leaks (part, &part->cracks[i]) ? 1.0f + 10.0f * (gfloat) _lrg_hull_crack_length (&part->cracks[i]) : 0.0f;
	/* a new shape for what can be seen: half a millimetre, or a fiftieth of all; wet
	 * steel each 5 cm of a crack */
	if (self->shown != G_MAXFLOAT && fabsf (looks - self->shown) < MAX (5e-4f, 0.02f * self->shown) && fabsf (cracks - self->cracks) < 0.5f)
		return FALSE;
	if (!may && self->shown != G_MAXFLOAT)
		return FALSE;
	mesh = make_bent (self, &bend, part, hull->pose);
	if (mesh == NULL)
		return FALSE;
	if (drawn != NULL)
		lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (drawn), mesh);
	/* what one bumps into: a new tree of triangles for half a centimetre, and not
	 * while it falls in */
	if (solid != NULL && !part->folding && (self->solid == G_MAXFLOAT || fabsf (looks - self->solid) > 5e-3f))
	{
		gsize          n_floats;
		gsize          n_indices;
		const gfloat  *vertices = lrg_mesh_data_get_positions (mesh, &n_floats);
		const guint32 *indices = lrg_mesh_data_get_indices (mesh, &n_indices);

		lrg_collider_component3d_set_mesh_data (LRG_COLLIDER_COMPONENT3D (solid), vertices, n_floats, indices, n_indices);
		self->solid = looks;
	}
	lrg_mesh_data_free (mesh);
	self->shown = looks;
	self->cracks = cracks;
	return TRUE;
}

static void
lrg_hull_part_component_get_property (GObject    *object,
                                      guint       prop_id,
                                      GValue     *value,
                                      GParamSpec *pspec)
{
	LrgHullPartComponent *self = LRG_HULL_PART_COMPONENT (object);
	LrgHullPartState      state;

	switch (prop_id)
	{
	case PART_SHAPE: g_value_set_enum (value, self->shape); break;
	case PART_MATERIAL: g_value_set_string (value, self->material); break;
	case PART_FROM: g_value_set_string (value, self->from); break;
	case PART_TO: g_value_set_string (value, self->to); break;
	case PART_CLAMPED: g_value_set_boolean (value, self->clamped); break;
	case PART_OPEN: g_value_set_float (value, self->open); break;
	case PART_BROKEN: g_value_set_boolean (value, self->broken); break;
	case PART_BENDS: g_value_set_boolean (value, self->bends); break;
	case PART_HALF: g_value_set_boolean (value, self->half); break;
	case PART_LOAD:
		(void) lrg_hull_part_component_get_state (self, &state);
		g_value_set_float (value, (gfloat) state.load);
		break;
	case PART_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case PART_SIZE_Y: g_value_set_float (value, self->size[1]); break;
	case PART_SIZE_Z: g_value_set_float (value, self->size[2]); break;
	case PART_THICKNESS: g_value_set_float (value, self->thickness); break;
	case PART_SPACING: g_value_set_float (value, self->spacing); break;
	case PART_RIB_HEIGHT: g_value_set_float (value, self->rib[0]); break;
	case PART_RIB_THICKNESS: g_value_set_float (value, self->rib[1]); break;
	case PART_QUALITY: g_value_set_float (value, self->quality); break;
	case PART_HOLDS: g_value_set_float (value, self->holds); break;
	case PART_OUT_OF_ROUND: g_value_set_float (value, self->out_of_round); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_hull_part_component_set_property (GObject      *object,
                                      guint         prop_id,
                                      const GValue *value,
                                      GParamSpec   *pspec)
{
	LrgHullPartComponent *self = LRG_HULL_PART_COMPONENT (object);
	LrgHull              *hull = self->hull != NULL ? lrg_hull_component_get_hull (self->hull) : NULL;

	if (G_VALUE_HOLDS_FLOAT (value) && isnan (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PART_SHAPE: self->shape = g_value_get_enum (value); break;
	case PART_MATERIAL:
		g_free (self->material);
		self->material = g_value_dup_string (value);
		break;
	case PART_FROM:
		g_free (self->from);
		self->from = g_value_dup_string (value);
		break;
	case PART_TO:
		g_free (self->to);
		self->to = g_value_dup_string (value);
		break;
	case PART_CLAMPED: self->clamped = g_value_get_boolean (value); break;
	case PART_BENDS: self->bends = g_value_get_boolean (value); return;
	case PART_HALF:
		self->half = g_value_get_boolean (value);
		self->shown = G_MAXFLOAT;
		return;
	case PART_OPEN:
		self->open = g_value_get_float (value);
		if (hull != NULL)
			lrg_hull_set_door (hull, self->number, self->open);
		return;
	case PART_BROKEN:
		if (self->broken == g_value_get_boolean (value))
			return;
		self->broken = g_value_get_boolean (value);
		if (hull != NULL && self->broken)
			lrg_hull_damage (hull, self->number, 1.0);
		else if (hull != NULL)
			(void) lrg_hull_weld (hull, self->number, 1.0);
		return;
	case PART_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case PART_SIZE_Y: self->size[1] = g_value_get_float (value); break;
	case PART_SIZE_Z: self->size[2] = g_value_get_float (value); break;
	case PART_THICKNESS: self->thickness = g_value_get_float (value); break;
	case PART_SPACING: self->spacing = g_value_get_float (value); break;
	case PART_RIB_HEIGHT: self->rib[0] = g_value_get_float (value); break;
	case PART_RIB_THICKNESS: self->rib[1] = g_value_get_float (value); break;
	case PART_QUALITY: self->quality = g_value_get_float (value); break;
	case PART_HOLDS: self->holds = g_value_get_float (value); break;
	case PART_OUT_OF_ROUND: self->out_of_round = g_value_get_float (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (self->hull != NULL)
		lrg_hull_component_rebuild (self->hull);
}

static void
lrg_hull_part_component_world_exited (LrgComponent *component,
                                      LrgWorld3D   *world)
{
	LrgHullPartComponent *self = LRG_HULL_PART_COMPONENT (component);

	if (self->hull != NULL)
		lrg_hull_component_rebuild (self->hull);
	_lrg_hull_part_component_join (self, NULL, 0);
}

static void
lrg_hull_part_component_dispose (GObject *object)
{
	_lrg_hull_part_component_join (LRG_HULL_PART_COMPONENT (object), NULL, 0);
	G_OBJECT_CLASS (lrg_hull_part_component_parent_class)->dispose (object);
}

static void
lrg_hull_part_component_finalize (GObject *object)
{
	LrgHullPartComponent *self = LRG_HULL_PART_COMPONENT (object);

	g_free (self->material);
	g_free (self->from);
	g_free (self->to);
	G_OBJECT_CLASS (lrg_hull_part_component_parent_class)->finalize (object);
}

static void
lrg_hull_part_component_class_init (LrgHullPartComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_hull_part_component_dispose;
	object_class->finalize = lrg_hull_part_component_finalize;
	object_class->get_property = lrg_hull_part_component_get_property;
	object_class->set_property = lrg_hull_part_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_hull_part_component_world_exited;

	/**
	 * LrgHullPartComponent:shape:
	 *
	 * Plate, disc, cylinder along y of its entity, or sphere.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SHAPE] = g_param_spec_enum ("shape", NULL, "What it is", LRG_TYPE_HULL_SHAPE, LRG_HULL_PLATE, flags);

	/**
	 * LrgHullPartComponent:material:
	 *
	 * A preset of #LrgHullMaterial; empty for that of the hull.
	 *
	 * Since: 0.36
	 */
	part_props[PART_MATERIAL] = g_param_spec_string ("material", NULL, "Preset, empty for the hull's", NULL, flags);

	/**
	 * LrgHullPartComponent:from:
	 *
	 * The name of the room on its first side, "sea" for outside.  Empty to look
	 * what is there.
	 *
	 * Since: 0.36
	 */
	part_props[PART_FROM] = g_param_spec_string ("from", NULL, "Room before it, empty to look", NULL, flags);

	/**
	 * LrgHullPartComponent:to:
	 *
	 * The name of the room on its other side, "sea" for outside.
	 *
	 * Since: 0.36
	 */
	part_props[PART_TO] = g_param_spec_string ("to", NULL, "Room behind it, empty to look", NULL, flags);

	/**
	 * LrgHullPartComponent:clamped:
	 *
	 * Whether a flat wall is welded in; windows and hatches lie on their edge.
	 *
	 * Since: 0.36
	 */
	part_props[PART_CLAMPED] = g_param_spec_boolean ("clamped", NULL, "Whether it is welded in", TRUE, flags);

	/**
	 * LrgHullPartComponent:open:
	 *
	 * How far a hatch is open, 0 to 1.
	 *
	 * Since: 0.36
	 */
	part_props[PART_OPEN] = g_param_spec_float ("open", NULL, "How far it is open", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgHullPartComponent:broken:
	 *
	 * Whether it is torn open.  Setting it makes it so in the next step; taking
	 * it back puts a new wall in.
	 *
	 * Since: 0.36
	 */
	part_props[PART_BROKEN] = g_param_spec_boolean ("broken", NULL, "Whether it is torn open", FALSE, flags);

	/**
	 * LrgHullPartComponent:bends:
	 *
	 * Whether the mesh of its entity is drawn as it is bent, and a collider3d of
	 * kind mesh on it follows.  The mesh is then one of its own shape and size,
	 * with a metre of texture for each metre; frames of tubes stand on its inside.
	 *
	 * Since: 0.36
	 */
	part_props[PART_BENDS] = g_param_spec_boolean ("bends", NULL, "Whether it is seen to bend", TRUE, flags);

	/**
	 * LrgHullPartComponent:half:
	 *
	 * Whether only the half of a sphere towards y of its entity is drawn: the
	 * dome at the end of a tube.
	 *
	 * Since: 0.36
	 */
	part_props[PART_HALF] = g_param_spec_boolean ("half", NULL, "Whether a sphere is a dome", FALSE, flags);

	/**
	 * LrgHullPartComponent:load:
	 *
	 * What is on it against what it holds; at 1 it goes.
	 *
	 * Since: 0.36
	 */
	part_props[PART_LOAD] = g_param_spec_float ("load", NULL, "Share of what it holds", 0.0f, G_MAXFLOAT, 0.0f,
	                                            G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgHullPartComponent:size-x:
	 *
	 * Metres along x of its entity; 0 for the size of what is drawn there.
	 * Flat walls go through along their thinnest side; round shapes have twice
	 * their radius along x.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x of its entity", 0.0f, 10000.0f, 0.0f, flags);

	/**
	 * LrgHullPartComponent:size-y:
	 *
	 * Metres along y: the length of a cylinder.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres along y", 0.0f, 10000.0f, 0.0f, flags);

	/**
	 * LrgHullPartComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z", 0.0f, 10000.0f, 0.0f, flags);

	/**
	 * LrgHullPartComponent:thickness:
	 *
	 * Metres of the wall, however thick it is drawn; 0 for that of the hull.
	 *
	 * Since: 0.36
	 */
	part_props[PART_THICKNESS] = g_param_spec_float ("thickness", NULL, "Metres of the wall", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgHullPartComponent:spacing:
	 *
	 * Metres between frames or ribs; 0 for those of the hull (cylinders only),
	 * below 0 for none.
	 *
	 * Since: 0.36
	 */
	part_props[PART_SPACING] = g_param_spec_float ("spacing", NULL, "Metres between frames or ribs", -1.0f, 1000.0f, 0.0f, flags);

	/**
	 * LrgHullPartComponent:rib-height:
	 *
	 * Metres of a frame or rib away from the wall, with a
	 * #LrgHullPartComponent:spacing of its own.
	 *
	 * Since: 0.36
	 */
	part_props[PART_RIB_HEIGHT] = g_param_spec_float ("rib-height", NULL, "Metres of a frame or rib away from the wall", 0.0f, 100.0f, 0.1f, flags);

	/**
	 * LrgHullPartComponent:rib-thickness:
	 *
	 * Metres of a frame or rib along the wall, with a
	 * #LrgHullPartComponent:spacing of its own.
	 *
	 * Since: 0.36
	 */
	part_props[PART_RIB_THICKNESS] = g_param_spec_float ("rib-thickness", NULL, "Metres of a frame or rib along the wall", 0.0f, 10.0f, 0.01f, flags);

	/**
	 * LrgHullPartComponent:quality:
	 *
	 * How well it is made, see #LrgHullWall.
	 *
	 * Since: 0.36
	 */
	part_props[PART_QUALITY] = g_param_spec_float ("quality", NULL, "How well it is made", 0.01f, 10.0f, 1.0f, flags);

	/**
	 * LrgHullPartComponent:holds:
	 *
	 * Pascal at which it fails when that is known: doors have it on a plate.
	 * 0 to work it out.
	 *
	 * Since: 0.36
	 */
	part_props[PART_HOLDS] = g_param_spec_float ("holds", NULL, "Pressure at which it fails when that is known, Pa", 0.0f, 1e10f, 0.0f, flags);

	/**
	 * LrgHullPartComponent:out-of-round:
	 *
	 * Metres by which a shell is out of round; 0 for half a hundredth of its
	 * radius, over its #LrgHullPartComponent:quality.
	 *
	 * Since: 0.36
	 */
	part_props[PART_OUT_OF_ROUND] = g_param_spec_float ("out-of-round", NULL, "Metres a shell is out of round", 0.0f, 100.0f, 0.0f, flags);

	g_object_class_install_properties (object_class, PART_N, part_props);
}

static void
lrg_hull_part_component_init (LrgHullPartComponent *self)
{
	self->shape = LRG_HULL_PLATE;
	self->shown = self->solid = G_MAXFLOAT;
	self->clamped = TRUE;
	self->bends = TRUE;
	self->rib[0] = 0.1f;
	self->rib[1] = 0.01f;
	self->quality = 1.0f;
}

LrgHullPartComponent *
lrg_hull_part_component_new (LrgHullShape shape)
{
	return g_object_new (LRG_TYPE_HULL_PART_COMPONENT, "shape", shape, NULL);
}
