/* lrg-inflatable-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgInflatableComponent: a skin with gas in it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-flow-component.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../scene/lrg-mesh-data.h"
#include "../substance/lrg-fastened.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-inflatable-component.h"
#include "lrg-soft-holder-private.h"
#include "lrg-soft-private.h"

struct _LrgInflatableComponent
{
	LrgComponent parent_instance;

	gchar       *shape;
	gchar       *material;
	gfloat       size[3];
	gfloat       cell;
	gfloat       skin, pressure, gives;
	gfloat       keeps, eats;
	gfloat       hole;
	gfloat       gas_density, drag;

	guint        pumps;             /* steps left */
	gdouble      goal;
	guint        ripped;
	gboolean     sounds;
	SoftHolder   holder;
};

static void lrg_inflatable_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgInflatableComponent, lrg_inflatable_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_inflatable_component_saveable_init))

enum
{
	PROP_0,
	PROP_SHAPE,
	PROP_MATERIAL,
	PROP_SIZE_X,
	PROP_SIZE_Y,
	PROP_SIZE_Z,
	PROP_CELL,
	PROP_SKIN,
	PROP_PRESSURE,
	PROP_GIVES,
	PROP_SKIN_KEEPS,
	PROP_SKIN_EATS,
	PROP_HOLE_AREA,
	PROP_GAS_DENSITY,
	PROP_DRAG,
	PROP_HELD,
	PROP_SOUNDS,
	PROP_GAS,
	PROP_GAS_MASS,
	PROP_LEAK,
	PROP_LOAD,
	N_PROPS
};

enum
{
	SIGNAL_BURST,
	N_SIGNALS
};

static GParamSpec *properties[N_PROPS];
static guint       signals[N_SIGNALS];

#define PUMPS (60u)                /* steps that a pump goes on */

static gboolean
read_more (LrgComponent   *component,
           LrgStateBuffer *buffer)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (component);

	(void) buffer;
	/* it has the gas it had */
	self->pumps = 0;
	(void) lrg_soft_body_get_hole (self->holder.body, &self->ripped);
	return TRUE;
}

static LrgSoftBody *
make_body (LrgComponent *component)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (component);
	g_autoptr(LrgStuff)     stuff = _lrg_soft_level_find_stuff (component, NULL, self->material, "soft-pvc", self->holder.power.factor);
	const gfloat            half[3] = { 0.5f * self->size[0], 0.5f * self->size[1], 0.5f * self->size[2] };
	const gdouble           longest = MAX (self->size[0], MAX (self->size[1], self->size[2]));
	const gboolean          ball = g_strcmp0 (self->shape, "ball") == 0;
	const gdouble           cell = self->cell > 0.0f ? self->cell : ball ? 0.0 : CLAMP (0.5 * self->size[1], longest / 20.0, longest / 4.0);
	LrgSoftBody            *body = ball ? lrg_soft_body_new_ball (stuff, half[0], cell) : lrg_soft_body_new_box (stuff, half, cell);

	if (body == NULL)
		return NULL;
	if (!lrg_soft_body_set_gas (body, self->skin, self->pressure, 0.0))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "an inflatable cannot have a skin of %g m", self->skin);
	else
	{
		(void) lrg_soft_body_set_film (body, self->gives);
		if (!lrg_soft_body_set_skin (body, self->keeps, self->eats))
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "what a bounce takes has to be more than what the skin is worth");
	}
	lrg_soft_body_set_lift (body, self->gas_density, self->drag);
	lrg_soft_body_set_leak (body, self->hole);
	self->goal = self->pressure;
	self->pumps = PUMPS;
	self->ripped = 0;
	return body;
}

/* ==== what others are told ==== */

static gdouble
get_mark (LrgComponent *component)
{
	return _lrg_soft_holder_mark (&LRG_INFLATABLE_COMPONENT (component)->holder);
}

static gboolean
write_state (LrgComponent   *component,
             LrgStateBuffer *buffer)
{
	return _lrg_soft_holder_write (&LRG_INFLATABLE_COMPONENT (component)->holder, buffer);
}

static gboolean
read_state (LrgComponent   *component,
            LrgStateBuffer *buffer)
{
	return _lrg_soft_holder_read (&LRG_INFLATABLE_COMPONENT (component)->holder, buffer);
}

const SoftTold *
_lrg_inflatable_component_told (void)
{
	static const SoftTold told = { get_mark, write_state, read_state };

	return &told;
}

/* ==== the level ==== */

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	(void) old_physics;
	_lrg_soft_holder_physics (&LRG_INFLATABLE_COMPONENT (client)->holder, new_physics);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (client);

	(void) dt;
	if (!_lrg_soft_holder_begin (&self->holder, physics, self->material, "soft-pvc"))
		return;
	if (self->pumps > 0)
	{
		self->pumps--;
		(void) lrg_soft_body_inflate (self->holder.body, self->goal);
	}
}

static void
client_post_step (GObject          *client,
                  LrgDynamicsWorld *physics,
                  gfloat            dt)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (client);

	_lrg_soft_holder_end (&self->holder, dt, self->sounds);
	(void) physics;
	if (self->holder.body != NULL)
	{
		guint ripped;

		(void) lrg_soft_body_get_hole (self->holder.body, &ripped);
		if (ripped > self->ripped)
		{
			self->ripped = ripped;
			g_signal_emit (self, signals[SIGNAL_BURST], 0);
		}
	}
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	client_post_step,
	NULL
};

static void
lrg_inflatable_component_late_update (LrgComponent *component,
                                      gfloat        delta)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (component);

	(void) delta;
	_lrg_soft_holder_draw (&self->holder);
}

static void
lrg_inflatable_component_world_entered (LrgComponent *component,
                                        LrgWorld3D   *world)
{
	_lrg_soft_holder_enter (&LRG_INFLATABLE_COMPONENT (component)->holder, world, &client_class);
}

static void
lrg_inflatable_component_world_exited (LrgComponent *component,
                                       LrgWorld3D   *world)
{
	_lrg_soft_holder_leave (&LRG_INFLATABLE_COMPONENT (component)->holder, world);
}

void
lrg_inflatable_component_inflate (LrgInflatableComponent *self,
                                  gdouble                 pressure)
{
	g_return_if_fail (LRG_IS_INFLATABLE_COMPONENT (self));
	g_return_if_fail (pressure >= 0.0 && isfinite (pressure));
	self->goal = pressure;
	self->pumps = PUMPS;
}

void
lrg_inflatable_component_puncture (LrgInflatableComponent *self,
                                   gdouble                 area)
{
	g_return_if_fail (LRG_IS_INFLATABLE_COMPONENT (self));
	g_return_if_fail (area >= 0.0 && isfinite (area));
	if (self->holder.body == NULL)
		return;
	/* nobody pumps any more */
	self->pumps = 0;
	lrg_soft_body_set_leak (self->holder.body, lrg_soft_body_get_leak (self->holder.body) + area);
}

void
lrg_inflatable_component_patch (LrgInflatableComponent *self)
{
	g_return_if_fail (LRG_IS_INFLATABLE_COMPONENT (self));
	if (self->holder.body != NULL)
		lrg_soft_body_sew (self->holder.body);
}

void
lrg_inflatable_component_repair (LrgInflatableComponent *self)
{
	g_return_if_fail (LRG_IS_INFLATABLE_COMPONENT (self));
	_lrg_soft_holder_renew (&self->holder);
}


/* ==== saving ==== */

static const gchar *
lrg_inflatable_component_get_save_id (LrgSaveable *saveable)
{
	return _lrg_soft_holder_save_id (&((LrgInflatableComponent *) saveable)->holder);
}

static gboolean
lrg_inflatable_component_save (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	(void) error;
	_lrg_soft_holder_save (&((LrgInflatableComponent *) saveable)->holder, context);
	return TRUE;
}

static gboolean
lrg_inflatable_component_load (LrgSaveable     *saveable,
                               LrgSaveContext  *context,
                               GError         **error)
{
	(void) error;
	_lrg_soft_holder_load (&((LrgInflatableComponent *) saveable)->holder, context);
	return TRUE;
}

static void
lrg_inflatable_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_inflatable_component_get_save_id;
	iface->save = lrg_inflatable_component_save;
	iface->load = lrg_inflatable_component_load;
}

/* ==== the object ==== */

LrgInflatableComponent *
lrg_inflatable_component_new (void)
{
	return g_object_new (LRG_TYPE_INFLATABLE_COMPONENT, NULL);
}

LrgSoftBody *
lrg_inflatable_component_get_body (LrgInflatableComponent *self)
{
	g_return_val_if_fail (LRG_IS_INFLATABLE_COMPONENT (self), NULL);
	return self->holder.body;
}

static void
lrg_inflatable_component_get_property (GObject    *object,
                                       guint       prop_id,
                                       GValue     *value,
                                       GParamSpec *pspec)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (object);
	LrgSoftBody *body = self->holder.body;

	switch (prop_id)
	{
	case PROP_SHAPE: g_value_set_string (value, self->shape); break;
	case PROP_MATERIAL: g_value_set_string (value, self->material); break;
	case PROP_SIZE_X: g_value_set_float (value, self->size[0]); break;
	case PROP_SIZE_Y: g_value_set_float (value, self->size[1]); break;
	case PROP_SIZE_Z: g_value_set_float (value, self->size[2]); break;
	case PROP_CELL: g_value_set_float (value, self->cell); break;
	case PROP_SKIN: g_value_set_float (value, self->skin); break;
	case PROP_PRESSURE: g_value_set_float (value, self->pressure); break;
	case PROP_GIVES: g_value_set_float (value, self->gives); break;
	case PROP_SKIN_KEEPS: g_value_set_float (value, self->keeps); break;
	case PROP_SKIN_EATS: g_value_set_float (value, self->eats); break;
	case PROP_HOLE_AREA: g_value_set_float (value, self->hole); break;
	case PROP_GAS_DENSITY: g_value_set_float (value, self->gas_density); break;
	case PROP_DRAG: g_value_set_float (value, self->drag); break;
	case PROP_HELD: g_value_set_string (value, self->holder.held); break;
	case PROP_SOUNDS: g_value_set_boolean (value, self->sounds); break;
	case PROP_GAS: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_body_get_pressure (body)) : 0.0f); break;
	case PROP_GAS_MASS: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_body_get_gas (body)) : 0.0f); break;
	case PROP_LEAK: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_body_get_leak (body)) : 0.0f); break;
	case PROP_LOAD: g_value_set_float (value, body != NULL ? (gfloat) (lrg_soft_body_get_load (body, NULL)) : 0.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_inflatable_component_set_property (GObject      *object,
                                       guint         prop_id,
                                       const GValue *value,
                                       GParamSpec   *pspec)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (object);

	if (G_VALUE_HOLDS_FLOAT (value) && !isfinite (g_value_get_float (value)))
		return;
	switch (prop_id)
	{
	case PROP_SHAPE: g_free (self->shape); self->shape = g_value_dup_string (value); break;
	case PROP_MATERIAL: g_free (self->material); self->material = g_value_dup_string (value); break;
	case PROP_SIZE_X: self->size[0] = g_value_get_float (value); break;
	case PROP_SIZE_Y: self->size[1] = g_value_get_float (value); break;
	case PROP_SIZE_Z: self->size[2] = g_value_get_float (value); break;
	case PROP_CELL: self->cell = g_value_get_float (value); break;
	case PROP_SKIN: self->skin = g_value_get_float (value); break;
	case PROP_PRESSURE: self->pressure = g_value_get_float (value); break;
	case PROP_GIVES: self->gives = g_value_get_float (value); break;
	case PROP_SKIN_KEEPS: self->keeps = g_value_get_float (value); break;
	case PROP_SKIN_EATS: self->eats = g_value_get_float (value); break;
	case PROP_HOLE_AREA: self->hole = g_value_get_float (value); break;
	case PROP_GAS_DENSITY: self->gas_density = g_value_get_float (value); break;
	case PROP_DRAG: self->drag = g_value_get_float (value); break;
	case PROP_HELD: g_free (self->holder.held); self->holder.held = g_value_dup_string (value); break;
	case PROP_SOUNDS: self->sounds = g_value_get_boolean (value); return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	/* another one: made in the next step */
	lrg_inflatable_component_repair (self);
}

static void
lrg_inflatable_component_finalize (GObject *object)
{
	LrgInflatableComponent *self = LRG_INFLATABLE_COMPONENT (object);

	_lrg_soft_holder_clear (&self->holder);
	g_free (self->shape);
	g_free (self->material);
	G_OBJECT_CLASS (lrg_inflatable_component_parent_class)->finalize (object);
}

static void
lrg_inflatable_component_class_init (LrgInflatableComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags seen = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_inflatable_component_finalize;
	object_class->get_property = lrg_inflatable_component_get_property;
	object_class->set_property = lrg_inflatable_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_inflatable_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_inflatable_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_inflatable_component_late_update;

	/**
	 * LrgInflatableComponent:shape:
	 *
	 * `box` or `ball`.
	 *
	 * Since: 0.40
	 */
	properties[PROP_SHAPE] = g_param_spec_string ("shape", NULL, "box or ball", "box", flags);

	/**
	 * LrgInflatableComponent:material:
	 *
	 * What its skin is made of, by name; empty for what its entity says it is made of.
	 *
	 * Since: 0.40
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What its skin is made of", "soft-pvc", flags);

	/**
	 * LrgInflatableComponent:size-x:
	 *
	 * Metres along x: of a box; a ball is as wide as this.
	 *
	 * Since: 0.40
	 */
	properties[PROP_SIZE_X] = g_param_spec_float ("size-x", NULL, "Metres along x", 0.01f, 100.0f, 0.8f, flags);

	/**
	 * LrgInflatableComponent:size-y:
	 *
	 * Metres from bottom to top.
	 *
	 * Since: 0.40
	 */
	properties[PROP_SIZE_Y] = g_param_spec_float ("size-y", NULL, "Metres high", 0.01f, 100.0f, 0.18f, flags);

	/**
	 * LrgInflatableComponent:size-z:
	 *
	 * Metres along z.
	 *
	 * Since: 0.40
	 */
	properties[PROP_SIZE_Z] = g_param_spec_float ("size-z", NULL, "Metres along z", 0.01f, 100.0f, 1.9f, flags);

	/**
	 * LrgInflatableComponent:cell:
	 *
	 * Metres: the edge of the cubes it is worked out with; 0: by its size.
	 *
	 * Since: 0.40
	 */
	properties[PROP_CELL] = g_param_spec_float ("cell", NULL, "Edge of a cube, m; 0: by its size", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgInflatableComponent:skin:
	 *
	 * Metres: how thick its skin is.
	 *
	 * Since: 0.40
	 */
	properties[PROP_SKIN] = g_param_spec_float ("skin", NULL, "Thickness of its skin, m", 0.000001f, 0.1f, 0.0004f, flags);

	/**
	 * LrgInflatableComponent:pressure:
	 *
	 * Pascals in it above the air outside, at first.
	 *
	 * Since: 0.40
	 */
	properties[PROP_PRESSURE] = g_param_spec_float ("pressure", NULL, "Pascals in it at first", 0.0f, 10000000.0f, 3000.0f, flags);

	/**
	 * LrgInflatableComponent:gives:
	 *
	 * The share its gas stretches it by; without gas it lies in folds then.  0: a skin that is as firm
	 * as its material and holds its shape, as that of a football.
	 *
	 * Since: 0.40
	 */
	properties[PROP_GIVES] = g_param_spec_float ("gives", NULL, "Share its gas stretches it by; 0: it holds its shape", 0.0f, 1.0f, 0.1f, flags);

	/**
	 * LrgInflatableComponent:skin-keeps:
	 *
	 * Pascals that the skin of a ball is worth: see lrg_soft_body_set_skin().
	 *
	 * Since: 0.40
	 */
	properties[PROP_SKIN_KEEPS] = g_param_spec_float ("skin-keeps", NULL, "Pa that its skin is worth", 0.0f, 10000000.0f, 0.0f, flags);

	/**
	 * LrgInflatableComponent:skin-eats:
	 *
	 * Pascals that a bounce takes: see there; 0: it loses by the `damping` of its material.
	 *
	 * Since: 0.40
	 */
	properties[PROP_SKIN_EATS] = g_param_spec_float ("skin-eats", NULL, "Pa that a bounce takes; 0: by its material", 0.0f, 10000000.0f, 0.0f, flags);

	/**
	 * LrgInflatableComponent:hole-area:
	 *
	 * Square metres of a hole that it has from the start.
	 *
	 * Since: 0.40
	 */
	properties[PROP_HOLE_AREA] = g_param_spec_float ("hole-area", NULL, "m2 of a hole", 0.0f, 1.0f, 0.0f, flags);

	/**
	 * LrgInflatableComponent:gas-density:
	 *
	 * kg/m3 of its gas under 1 bar, and it is weighed against the air it pushes away: 1.2 for air,
	 * 0.17 for helium.  0: that is left out, as for what is heavy.
	 *
	 * Since: 0.40
	 */
	properties[PROP_GAS_DENSITY] = g_param_spec_float ("gas-density", NULL, "kg/m3 of its gas; 0: weighs nothing", 0.0f, 100.0f, 0.0f, flags);

	/**
	 * LrgInflatableComponent:drag:
	 *
	 * Its drag coefficient, 0.47 for a ball; 0: air does not brake it.
	 *
	 * Since: 0.40
	 */
	properties[PROP_DRAG] = g_param_spec_float ("drag", NULL, "Drag coefficient", 0.0f, 10.0f, 0.0f, flags);

	/**
	 * LrgInflatableComponent:held:
	 *
	 * Which side its entity holds: `none`, `bottom` or `all`, for a cushion on a chair.  What is held
	 * goes with its entity, and does not move it.
	 *
	 * Since: 0.40
	 */
	properties[PROP_HELD] = g_param_spec_string ("held", NULL, "What holds it", "none", flags);

	/**
	 * LrgInflatableComponent:sounds:
	 *
	 * Whether it is heard.
	 *
	 * Since: 0.40
	 */
	properties[PROP_SOUNDS] = g_param_spec_boolean ("sounds", NULL, "Is heard", TRUE, flags);

	/**
	 * LrgInflatableComponent:gas:
	 *
	 * Pascals in it now, above the air outside.
	 *
	 * Since: 0.40
	 */
	properties[PROP_GAS] = g_param_spec_float ("gas", NULL, "Pa in it now", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgInflatableComponent:gas-mass:
	 *
	 * Kilograms of air in it.
	 *
	 * Since: 0.40
	 */
	properties[PROP_GAS_MASS] = g_param_spec_float ("gas-mass", NULL, "kg of air in it", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgInflatableComponent:leak:
	 *
	 * Square metres that gas gets out by.
	 *
	 * Since: 0.40
	 */
	properties[PROP_LEAK] = g_param_spec_float ("leak", NULL, "m2 that gas gets out by", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	/**
	 * LrgInflatableComponent:load:
	 *
	 * Newton that press it, the floor included.
	 *
	 * Since: 0.40
	 */
	properties[PROP_LOAD] = g_param_spec_float ("load", NULL, "N that press it", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, seen);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgInflatableComponent::burst:
	 * @self: the component
	 *
	 * It was cut open, or its gas was too much for it.
	 *
	 * Since: 0.40
	 */
	signals[SIGNAL_BURST] = g_signal_new ("burst", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_inflatable_component_init (LrgInflatableComponent *self)
{
	self->holder.component = LRG_COMPONENT (self);
	self->holder.tag = "inflatable";
	self->holder.held = g_strdup ("none");
	self->holder.make = make_body;
	self->sounds = TRUE;
	self->shape = g_strdup ("box");
	self->material = g_strdup ("soft-pvc");
	self->size[0] = 0.8f;
	self->size[1] = 0.18f;
	self->size[2] = 1.9f;
	self->skin = 0.0004f;
	self->pressure = 3000.0f;
	self->gives = 0.1f;
	self->holder.read = read_more;
}
