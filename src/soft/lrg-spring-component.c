/* lrg-spring-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSpringComponent: springs between two bodies of a level.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../substance/lrg-substance-parts.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-world3d-physics-private.h"
#include "lrg-spring-component.h"
#include "lrg-soft-level-private.h"
#include "lrg-soft-private.h"

struct _LrgSpringComponent
{
	LrgComponent   parent_instance;

	gchar         *material;
	gchar         *guid;
	gfloat         from[3], to[3];
	gchar         *kind;
	gfloat         wire, width, turns;
	guint          leaves;
	gfloat         reach;
	gfloat         length;
	gboolean       guided;

	MakeBodies     bodies;
	LrgStuff      *stuff;            /* said by lrg_spring_component_set_stuff() */
	LrgSoftSpring *spring;
	MakeSwitch     power;
	guint          fit[2];           /* the bodies it is between */
	gdouble        free;             /* m that it was made with */
	gdouble        now;              /* m that it is long */
	gdouble        seen;             /* m that it was drawn with */
	gboolean       guest;
	gchar         *past;
	gchar         *save_id;
};

static void lrg_spring_component_saveable_init (LrgSaveableInterface *iface);
static void read_past (LrgSpringComponent *self);
static void write_past (LrgSpringComponent *self);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgSpringComponent, lrg_spring_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_spring_component_saveable_init))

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
	PROP_KIND,
	PROP_WIRE,
	PROP_WIDTH,
	PROP_TURNS,
	PROP_LEAVES,
	PROP_REACH,
	PROP_LENGTH,
	PROP_GUIDED,
	PROP_FORCE,
	PROP_RATE,
	PROP_SET,
	PROP_TIRED,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

enum
{
	SIGNAL_SNAPPED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

static LrgSoftSpringKind
kind_of (LrgSpringComponent *self)
{
	if (g_strcmp0 (self->kind, "leaf") == 0)
		return LRG_SOFT_SPRING_LEAF;
	if (g_strcmp0 (self->kind, "torsion") == 0)
		return LRG_SOFT_SPRING_TORSION;
	return LRG_SOFT_SPRING_COIL;
}

static void
on_snapped (LrgSoftSpring      *spring,
            LrgSpringComponent *self)
{
	(void) spring;
	self->seen = -1.0;
	g_signal_emit (self, signals[SIGNAL_SNAPPED], 0);
}

static void
put_away (LrgSpringComponent *self)
{
	if (self->spring == NULL)
		return;
	g_signal_handlers_disconnect_by_data (self->spring, self);
	lrg_soft_spring_take_out (self->spring);
	g_clear_object (&self->spring);
	self->fit[0] = self->fit[1] = LRG_PHYSICS_NO_BODY;
	self->seen = -1.0;
}

/* Its two bodies and the places on them; FALSE while one of the two is missing. */
static gboolean
find_ends (LrgSpringComponent *self,
           gfloat              ends[2][3])
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));
	LrgEntity3D *holder;
	guint        near;
	gdouble      at[3];
	guint        k;

	/* its start is in the space of its own entity, which may lie below that of the body */
	holder = _lrg_soft_level_find_holder (LRG_COMPONENT (self), &near);
	if (holder == NULL || near == LRG_PHYSICS_NO_BODY)
		return FALSE;
	{
		LrgComponent *beside = lrg_entity3d_get_component (holder, LRG_TYPE_RIGID_BODY_COMPONENT);

		if (beside == NULL)
			beside = lrg_entity3d_get_component (holder, LRG_TYPE_COLLIDER_COMPONENT3D);
		if (!_lrg_make_find_bodies (&self->bodies, beside, self->guid))
			return FALSE;
	}
	if (holder == entity)
		memcpy (ends[0], self->from, sizeof ends[0]);
	else
	{
		gfloat world[3];

		lrg_entity3d_transform_point (entity, self->from, world);
		lrg_entity3d_inverse_transform_point (holder, world, ends[0]);
	}
	_lrg_make_body_point (&self->bodies, self->bodies.near, ends[0], at);
	{
		gdouble there[3];

		_lrg_make_body_point (&self->bodies, self->bodies.far, self->to, there);
		for (k = 0; k < 3; k++)
			at[k] = there[k] - at[k];
	}
	memcpy (ends[1], self->to, sizeof ends[1]);
	if (kind_of (self) != LRG_SOFT_SPRING_TORSION)
		self->now = soft_length (at);
	return TRUE;
}

static void
make_spring (LrgSpringComponent *self)
{
	g_autoptr(LrgStuff)     stuff = _lrg_soft_level_find_stuff (LRG_COMPONENT (self), self->stuff, self->material != NULL && *self->material != '\0' ? self->material : "hard-steel",
	                                                            "hard-steel", self->power.factor);
	const LrgSoftSpringKind kind = kind_of (self);

	/* what stands beside it is not what it is made of */
	self->free = self->length > 0.0f ? self->length : (kind == LRG_SOFT_SPRING_TORSION ? 0.0 : self->now);
	if (kind == LRG_SOFT_SPRING_COIL)
		self->spring = lrg_soft_spring_new_coil (stuff, self->wire, self->width, self->turns, self->free);
	else if (kind == LRG_SOFT_SPRING_LEAF)
		self->spring = lrg_soft_spring_new_leaf (stuff, self->reach, self->width, self->wire, self->leaves, self->free);
	else
	{
		self->free = self->length * G_PI / 180.0;
		self->spring = lrg_soft_spring_new_torsion (stuff, self->wire, self->width, self->turns, self->free);
	}
	if (self->spring == NULL)
		return;
	lrg_soft_spring_set_guided (self->spring, self->guided);
	g_signal_connect (self->spring, "snapped", G_CALLBACK (on_snapped), self);
	self->seen = -1.0;
	self->guest = FALSE;
}

/* What the part says, and nothing for good on a guest. */
static void
set_pace (LrgSpringComponent *self)
{
	GObject       *thing = G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self)));
	const gboolean guest = _lrg_soft_level_is_guest (self->bodies.world);

	lrg_soft_spring_set_pace (self->spring, MAX (lrg_substance_part_get_setting (thing, "soft", "damping"), 0.0),
	                          guest ? 0.0 : CLAMP (lrg_substance_part_get_setting (thing, "soft", "yielding"), 0.0, 1.0),
	                          guest ? 0.0 : MAX (lrg_substance_part_get_setting (thing, "soft", "tiring"), 0.0),
	                          guest ? 0.0 : MAX (lrg_substance_part_get_setting (thing, "soft", "sagging"), 0.0) * SOFT_SAGGING);
	self->guest = guest;
}

/* ==== what others are told, and what is saved ==== */

static gboolean
write_state (LrgComponent   *component,
             LrgStateBuffer *buffer)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (component);

	if (self->spring == NULL)
		return FALSE;
	lrg_state_buffer_write_double (buffer, self->free);
	lrg_soft_spring_save_state (self->spring, buffer);
	return TRUE;
}

static gboolean
read_state (LrgComponent   *component,
            LrgStateBuffer *buffer)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (component);
	gdouble             free;

	if (self->spring == NULL || lrg_state_buffer_get_remaining (buffer) < sizeof free)
		return FALSE;
	free = lrg_state_buffer_read_double (buffer);
	if (!(free >= 0.0) || free > 1e5)
		return FALSE;
	if (free != self->free && self->length <= 0.0f && kind_of (self) != LRG_SOFT_SPRING_TORSION)
	{
		/* it was made where its ends were otherwise apart */
		const gdouble now = self->now;

		put_away (self);
		self->now = free;
		make_spring (self);
		self->now = now;
		if (self->spring == NULL)
			return FALSE;
		set_pace (self);
	}
	self->seen = -1.0;
	return lrg_soft_spring_load_state (self->spring, buffer, NULL);
}

static gdouble
get_mark (LrgComponent *component)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (component);

	if (self->spring == NULL)
		return 0.0;
	return (lrg_soft_spring_get_snapped (self->spring) ? 1000.0 : 0.0) + (self->free - lrg_soft_spring_get_length (self->spring)) / MAX (self->free, 1e-3);
}

const SoftTold *
_lrg_spring_component_told (void)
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
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (client);

	(void) old_physics;
	write_past (self);
	put_away (self);
	self->bodies.physics = new_physics;
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (client);
	const gboolean      news = _lrg_make_switch_changed (&self->power, G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (self))), "soft");
	gfloat              ends[2][3];

	(void) dt;
	self->bodies.physics = physics;
	if (news && self->spring != NULL)
	{
		write_past (self);
		put_away (self);
	}
	if (!self->power.on)
		return;
	if (!_lrg_soft_level_is_there (LRG_COMPONENT (self)) || !find_ends (self, ends))
	{
		if (self->spring != NULL)
			lrg_soft_spring_take_out (self->spring);
		self->fit[0] = self->fit[1] = LRG_PHYSICS_NO_BODY;
		return;
	}
	if (self->spring == NULL)
	{
		make_spring (self);
		if (self->spring == NULL)
			return;
		set_pace (self);
		read_past (self);
		if (self->spring == NULL)
			return;
	}
	if (self->guest != _lrg_soft_level_is_guest (self->bodies.world))
		set_pace (self);
	if ((self->fit[0] != self->bodies.near || self->fit[1] != self->bodies.far) && !lrg_soft_spring_get_snapped (self->spring) &&
	    lrg_soft_spring_fit (self->spring, physics, self->bodies.near, ends[0], self->bodies.far, ends[1], NULL))
	{
		self->fit[0] = self->bodies.near;
		self->fit[1] = self->bodies.far;
	}
}

static const LrgPhysicsClientClass client_class = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_spring_component_late_update (LrgComponent *component,
                                  gfloat        delta)
{
	LrgSpringComponent     *self = LRG_SPRING_COMPONENT (component);
	LrgEntity3D            *entity = lrg_component_get_entity (component);
	LrgComponent           *renderer = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	g_autoptr(LrgSoftRods)  rods = NULL;
	LrgMeshData            *mesh;
	gfloat                  a[3], b[3];
	gdouble                 at[2][3];
	guint                   body, k;

	(void) delta;
	if (renderer == NULL || self->spring == NULL || self->fit[0] == LRG_PHYSICS_NO_BODY || _lrg_soft_level_find_holder (component, &body) == entity)
		return;
	lrg_entity3d_transform_point (entity, self->from, a);
	_lrg_make_body_point (&self->bodies, self->bodies.far, self->to, at[1]);
	for (k = 0; k < 3; k++)
	{
		b[k] = (gfloat) at[1][k];
		at[0][k] = (gdouble) b[k] - a[k];
	}
	/* seen from its entity it is another one when its far end is elsewhere */
	lrg_entity3d_inverse_transform_point (entity, b, a);
	{
		const gdouble mark = a[0] + 1.7 * a[1] + 2.9 * a[2] + 1000.0;

		if (fabs (mark - self->seen) < 1e-5)
			return;
		self->seen = mark;
	}
	lrg_entity3d_transform_point (entity, self->from, a);
	rods = lrg_soft_spring_make_rods (self->spring, a, b);
	if (rods == NULL)
		return;
	if (lrg_soft_spring_get_snapped (self->spring))
		(void) lrg_soft_rods_cut (rods, 0, 0.5 * lrg_soft_rods_get_length (rods, 0));
	mesh = _lrg_soft_level_draw (rods, entity, kind_of (self) == LRG_SOFT_SPRING_LEAF, kind_of (self) == LRG_SOFT_SPRING_LEAF ? self->width / self->wire : 1.0);
	lrg_mesh_renderer_component_set_mesh_data (LRG_MESH_RENDERER_COMPONENT (renderer), mesh);
	lrg_mesh_data_free (mesh);
}

LrgSoftSpring *
lrg_spring_component_get_spring (LrgSpringComponent *self)
{
	g_return_val_if_fail (LRG_IS_SPRING_COMPONENT (self), NULL);
	return self->spring;
}

/* ==== saving ==== */

static void
write_past (LrgSpringComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	if (!write_state (LRG_COMPONENT (self), buffer))
		return;
	g_free (self->past);
	self->past = _lrg_make_to_text (buffer);
}

static void
read_past (LrgSpringComponent *self)
{
	g_autoptr(LrgStateBuffer) buffer = NULL;

	if (self->past == NULL)
		return;
	buffer = _lrg_make_from_text (self->past);
	g_clear_pointer (&self->past, g_free);
	if (!read_state (LRG_COMPONENT (self), buffer))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "a spring was saved otherwise than it is described now: it is new");
}

static const gchar *
lrg_spring_component_get_save_id (LrgSaveable *saveable)
{
	LrgSpringComponent *self = (LrgSpringComponent *) saveable;

	return _lrg_make_save_id (LRG_COMPONENT (saveable), "spring", &self->save_id);
}

static gboolean
lrg_spring_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgSpringComponent *self = (LrgSpringComponent *) saveable;

	(void) error;
	write_past (self);
	if (self->past != NULL)
		lrg_save_context_write_string (context, "past", self->past);
	if (self->spring != NULL)
		g_clear_pointer (&self->past, g_free);
	return TRUE;
}

static gboolean
lrg_spring_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	LrgSpringComponent *self = (LrgSpringComponent *) saveable;
	g_autofree gchar *past = g_strdup (lrg_save_context_read_string (context, "past", NULL));

	(void) error;
	/* as new, and then as it was; what is not made yet waits for that */
	lrg_spring_component_repair (self);
	self->past = g_steal_pointer (&past);
	return TRUE;
}

static void
lrg_spring_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_spring_component_get_save_id;
	iface->save = lrg_spring_component_save;
	iface->load = lrg_spring_component_load;
}

/* ==== the object ==== */

static void
lrg_spring_component_world_entered (LrgComponent *component,
                                 LrgWorld3D   *world)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (component);

	self->bodies.world = world;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_JOINT, &client_class);
}

static void
lrg_spring_component_world_exited (LrgComponent *component,
                                LrgWorld3D   *world)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (component);

	put_away (self);
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->bodies.world = NULL;
	self->bodies.physics = NULL;
	_lrg_make_forget_target (&self->bodies);
}

LrgSpringComponent *
lrg_spring_component_new (void)
{
	return g_object_new (LRG_TYPE_SPRING_COMPONENT, NULL);
}

void
lrg_spring_component_set_stuff (LrgSpringComponent *self,
                                const LrgStuff *stuff)
{
	g_return_if_fail (LRG_IS_SPRING_COMPONENT (self));
	lrg_stuff_free (self->stuff);
	self->stuff = stuff != NULL ? lrg_stuff_copy (stuff) : NULL;
	lrg_spring_component_repair (self);
}

void
lrg_spring_component_repair (LrgSpringComponent *self)
{
	g_return_if_fail (LRG_IS_SPRING_COMPONENT (self));
	put_away (self);
	g_clear_pointer (&self->past, g_free);
}

static void
lrg_spring_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (object);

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
	case PROP_KIND: g_value_set_string (value, self->kind); break;
	case PROP_WIRE: g_value_set_float (value, self->wire); break;
	case PROP_WIDTH: g_value_set_float (value, self->width); break;
	case PROP_TURNS: g_value_set_float (value, self->turns); break;
	case PROP_LEAVES: g_value_set_uint (value, self->leaves); break;
	case PROP_REACH: g_value_set_float (value, self->reach); break;
	case PROP_LENGTH: g_value_set_float (value, self->length); break;
	case PROP_GUIDED: g_value_set_boolean (value, self->guided); break;
	case PROP_FORCE: g_value_set_float (value, self->spring != NULL ? (gfloat) lrg_soft_spring_get_force (self->spring, self->now, NULL) : 0.0f); break;
	case PROP_RATE: g_value_set_float (value, self->spring != NULL ? (gfloat) lrg_soft_spring_get_rate (self->spring) : 0.0f); break;
	case PROP_SET: g_value_set_float (value, self->spring != NULL ? (gfloat) (self->free - lrg_soft_spring_get_length (self->spring)) : 0.0f); break;
	case PROP_TIRED: g_value_set_float (value, self->spring != NULL ? (gfloat) lrg_soft_spring_get_tired (self->spring) : 0.0f); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_spring_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (object);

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
	case PROP_KIND: g_free (self->kind); self->kind = g_value_dup_string (value); break;
	case PROP_WIRE: self->wire = g_value_get_float (value); break;
	case PROP_WIDTH: self->width = g_value_get_float (value); break;
	case PROP_TURNS: self->turns = g_value_get_float (value); break;
	case PROP_LEAVES: self->leaves = g_value_get_uint (value); break;
	case PROP_REACH: self->reach = g_value_get_float (value); break;
	case PROP_LENGTH: self->length = g_value_get_float (value); break;
	case PROP_GUIDED: self->guided = g_value_get_boolean (value); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec); return;
	}
	if (prop_id == PROP_TARGET_GUID)
		_lrg_make_forget_target (&self->bodies);
	/* another one: made in the next step */
	lrg_spring_component_repair (self);
}

static void
lrg_spring_component_finalize (GObject *object)
{
	LrgSpringComponent *self = LRG_SPRING_COMPONENT (object);

	put_away (self);
	_lrg_make_forget_target (&self->bodies);
	lrg_stuff_free (self->stuff);
	g_free (self->material);
	g_free (self->guid);
	g_free (self->kind);
	g_free (self->past);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_spring_component_parent_class)->finalize (object);
}

static void
lrg_spring_component_class_init (LrgSpringComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags flags = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_spring_component_finalize;
	object_class->get_property = lrg_spring_component_get_property;
	object_class->set_property = lrg_spring_component_set_property;
	LRG_COMPONENT_CLASS (klass)->world_entered = lrg_spring_component_world_entered;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_spring_component_world_exited;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_spring_component_late_update;

	/**
	 * LrgSpringComponent:material:
	 *
	 * What it is made of, by name (lrg_stuff_find()); empty for hard steel.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MATERIAL] = g_param_spec_string ("material", NULL, "What it is made of", NULL, flags);

	/**
	 * LrgSpringComponent:target-guid:
	 *
	 * The entity of the other body; empty for the level itself.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TARGET_GUID] = g_param_spec_string ("target-guid", NULL, "The other entity", NULL, flags);

	/**
	 * LrgSpringComponent:from-x:
	 *
	 * Its start in the space of its entity, x in metres.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FROM_X] = g_param_spec_float ("from-x", NULL, "Its start, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgSpringComponent:from-y:
	 *
	 * Its start, y.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FROM_Y] = g_param_spec_float ("from-y", NULL, "Its start, y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgSpringComponent:from-z:
	 *
	 * Its start, z.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FROM_Z] = g_param_spec_float ("from-z", NULL, "Its start, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgSpringComponent:to-x:
	 *
	 * Its end in the space of the target, or of the level, x in metres.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TO_X] = g_param_spec_float ("to-x", NULL, "Its end, x", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgSpringComponent:to-y:
	 *
	 * Its end, y.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TO_Y] = g_param_spec_float ("to-y", NULL, "Its end, y", -G_MAXFLOAT, G_MAXFLOAT, 1.0f, flags);

	/**
	 * LrgSpringComponent:to-z:
	 *
	 * Its end, z.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TO_Z] = g_param_spec_float ("to-z", NULL, "Its end, z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, flags);

	/**
	 * LrgSpringComponent:kind:
	 *
	 * `coil`, `leaf` or `torsion`.  Of a torsion spring the start is the axis it turns about, in
	 * the space of its body.
	 *
	 * Since: 0.38
	 */
	properties[PROP_KIND] = g_param_spec_string ("kind", NULL, "coil, leaf or torsion", "coil", flags);

	/**
	 * LrgSpringComponent:wire:
	 *
	 * Metres: how thick the wire is; of a leaf spring each leaf.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WIRE] = g_param_spec_float ("wire", NULL, "Thickness of its wire, m", 0.00001f, 10.0f, 0.004f, flags);

	/**
	 * LrgSpringComponent:width:
	 *
	 * Metres: how wide the coil is, from wire to wire; of a leaf spring its leaves.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WIDTH] = g_param_spec_float ("width", NULL, "Width of its coil, m", 0.0001f, 100.0f, 0.04f, flags);

	/**
	 * LrgSpringComponent:turns:
	 *
	 * How many turns work.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TURNS] = g_param_spec_float ("turns", NULL, "Turns that work", 0.5f, 10000.0f, 8.0f, flags);

	/**
	 * LrgSpringComponent:leaves:
	 *
	 * How many leaves a leaf spring has.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LEAVES] = g_param_spec_uint ("leaves", NULL, "Leaves", 1, 50, 1, flags);

	/**
	 * LrgSpringComponent:reach:
	 *
	 * Metres from where a leaf spring is held to where it is loaded.
	 *
	 * Since: 0.38
	 */
	properties[PROP_REACH] = g_param_spec_float ("reach", NULL, "How long a leaf is, m", 0.001f, 100.0f, 0.5f, flags);

	/**
	 * LrgSpringComponent:length:
	 *
	 * Metres without load, of a torsion spring degrees; 0: as far as its ends are apart when it
	 * is made.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LENGTH] = g_param_spec_float ("length", NULL, "Metres without load, 0: as it is", 0.0f, 100000.0f, 0.0f, flags);

	/**
	 * LrgSpringComponent:guided:
	 *
	 * Whether it runs on a rod or in a tube, so that it cannot go aside.
	 *
	 * Since: 0.38
	 */
	properties[PROP_GUIDED] = g_param_spec_boolean ("guided", NULL, "On a rod", FALSE, flags);

	/**
	 * LrgSpringComponent:force:
	 *
	 * Newtons it pushes with now, less than 0: it pulls.  Of a torsion spring newton metres.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FORCE] = g_param_spec_float ("force", NULL, "Newtons it pushes with", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgSpringComponent:rate:
	 *
	 * Newtons for each metre.
	 *
	 * Since: 0.38
	 */
	properties[PROP_RATE] = g_param_spec_float ("rate", NULL, "Newtons for a metre", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgSpringComponent:set:
	 *
	 * Metres it is shorter for good.
	 *
	 * Since: 0.38
	 */
	properties[PROP_SET] = g_param_spec_float ("set", NULL, "Metres it lost", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgSpringComponent:tired:
	 *
	 * How much of its life is gone; at 1 it snaps.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TIRED] = g_param_spec_float ("tired", NULL, "Share of its life that is gone", 0.0f, G_MAXFLOAT, 0.0f, G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);

	/**
	 * LrgSpringComponent::snapped:
	 * @self: an #LrgSpringComponent
	 *
	 * It is in two.
	 *
	 * Since: 0.38
	 */
	signals[SIGNAL_SNAPPED] = g_signal_new ("snapped", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST, 0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
lrg_spring_component_init (LrgSpringComponent *self)
{
	self->kind = g_strdup ("coil");
	self->to[1] = 1.0f;
	self->wire = 0.004f;
	self->width = 0.04f;
	self->turns = 8.0f;
	self->leaves = 1;
	self->reach = 0.5f;
	self->fit[0] = self->fit[1] = LRG_PHYSICS_NO_BODY;
	self->seen = -1.0;
}
