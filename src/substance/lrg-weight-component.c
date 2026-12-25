/* lrg-weight-component.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * It takes its turn after the rigid body in each fixed step: by then the body is
 * there, and is made new when the colliders have changed.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-weight-component.h"
#include "lrg-filling-private.h"
#include "lrg-substance-bridge.h"
#include "lrg-touch.h"
#include "lrg-weight-settings-private.h"
#include "../air/lrg-contact-sounds.h"
#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d-physics-private.h"

struct _LrgWeightComponent
{
	LrgComponent       parent_instance;

	gchar             *made_of;
	gchar             *filling;
	gdouble            level;
	LrgWeightFilling   filling_kind;
	gdouble            wetness;
	gdouble            lost;
	gdouble            charred;
	gdouble            load;
	gdouble            temperature;
	gdouble            ice;
	LrgWeightSwitch    weighs;
	LrgWeightSwitch    touches;
	LrgWeightSwitch    moves;
	LrgWeightSwitch    sounds;

	LrgWorld3D        *world;
	LrgWeight         *weight;
	guint              looked;        /* hash of the colliders @weight is of */
	LrgWeightLink     *link;
	guint              body;          /* the one that knows us */
	guint              rules;         /* version of the settings @body goes by */
	gboolean           switched;      /* a switch of this thing was turned */
	gboolean           touching;      /* @body is known to the LrgTouches */
	gboolean           sounding;      /* and to the LrgContactSounds */
	gboolean           touch_dirty;
	gboolean           has_joins;
	gfloat             joins[3];
	gchar             *save_id;
};

static void lrg_weight_component_saveable_init (LrgSaveableInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgWeightComponent, lrg_weight_component, LRG_TYPE_COMPONENT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SAVEABLE, lrg_weight_component_saveable_init))

enum
{
	PROP_0,
	PROP_MADE_OF,
	PROP_FILLING,
	PROP_FILLING_LEVEL,
	PROP_FILLING_KIND,
	PROP_WETNESS,
	PROP_LOST,
	PROP_CHARRED,
	PROP_LOAD,
	PROP_TEMPERATURE,
	PROP_ICE,
	PROP_WEIGHS,
	PROP_TOUCHES,
	PROP_MOVES,
	PROP_SOUNDS,
	PROP_MASS,
	PROP_EXPLANATION,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* ==========================================================================
 * What it is
 * ========================================================================== */

static LrgEntity3D *
entity_of (LrgWeightComponent *self)
{
	return lrg_component_get_entity (LRG_COMPONENT (self));
}

static GPtrArray *
colliders_of (LrgEntity3D *entity)
{
	g_autoptr(GPtrArray) all = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_COLLIDER_COMPONENT3D);
	GPtrArray           *out = g_ptr_array_new ();
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		LrgColliderComponent3D *c = g_ptr_array_index (all, i);

		if (!lrg_collider_component3d_get_trigger (c) && lrg_component_get_enabled (LRG_COMPONENT (c)))
			g_ptr_array_add (out, c);
	}
	return out;
}

/* a number that is another one when a collider is another one */
static guint
hash_colliders (LrgEntity3D *entity)
{
	g_autoptr(GPtrArray) colliders = colliders_of (entity);
	guint                hash = colliders->len;
	guint                i;

	for (i = 0; i < colliders->len; i++)
		hash = hash * 31u + g_direct_hash (g_ptr_array_index (colliders, i));
	return hash;
}

/* what it has been through, into every part of it */
static void
apply_state (LrgWeightComponent *self)
{
	guint i;

	if (self->weight == NULL)
		return;
	for (i = 0; i < lrg_weight_get_n_parts (self->weight); i++)
	{
		lrg_weight_set_loss (self->weight, i, self->lost, self->charred);
		lrg_weight_set_wetness (self->weight, i, self->wetness);
		lrg_weight_set_load (self->weight, i, i == 0 ? self->load : 0.0);
	}
}

static void
apply_filling (LrgWeightComponent *self)
{
	if (self->weight != NULL && lrg_weight_get_n_parts (self->weight) > 0)
		lrg_weight_set_filling (self->weight, 0, self->filling, self->level, self->filling_kind);
}

static void
look (LrgWeightComponent *self)
{
	LrgEntity3D         *entity = entity_of (self);
	g_autoptr(GPtrArray) colliders = NULL;
	g_auto(GStrv)        lists = NULL;
	gfloat               scale[3];
	guint                i;
	guint                n_lists;

	g_clear_object (&self->weight);
	if (entity == NULL || self->made_of == NULL || *self->made_of == '\0')
		return;
	self->weight = lrg_weight_new ();
	self->looked = hash_colliders (entity);
	lrg_entity3d_get_world_scale (entity, scale);
	colliders = colliders_of (entity);
	lists = g_strsplit (self->made_of, ";", -1);
	n_lists = g_strv_length (lists);
	for (i = 0; i < colliders->len; i++)
	{
		LrgColliderComponent3D    *c = g_ptr_array_index (colliders, i);
		g_autoptr(LrgPhysicsShape) shape = lrg_collider_component3d_build_shape (c, scale);
		g_autoptr(GError)          error = NULL;
		g_autoptr(LrgLayers)       layers = lrg_layers_new_from_text (lists[MIN (i, n_lists - 1u)], &error);
		g_autofree gchar          *name = colliders->len > 1 ? g_strdup_printf ("collider %u", i + 1u) : g_strdup (lrg_entity3d_get_name (entity));
		gfloat                     p[3];
		gfloat                     q[4];
		gdouble                    at[3];
		gdouble                    turned[4];
		guint                      k;

		if (layers == NULL)
		{
			lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "entity '%s': made-of: %s", lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "?",
			             error->message);
			continue;
		}
		if (shape == NULL)
			continue;
		lrg_collider_component3d_get_local_transform (c, scale, p, q);
		for (k = 0; k < 4; k++)
		{
			if (k < 3)
				at[k] = p[k];
			turned[k] = q[k];
		}
		lrg_weight_add_part (self->weight, name, shape, layers, at, turned);
	}
	apply_state (self);
	apply_filling (self);
}

LrgWeight *
lrg_weight_component_get_weight (LrgWeightComponent *self)
{
	g_return_val_if_fail (LRG_IS_WEIGHT_COMPONENT (self), NULL);
	if (self->weight == NULL)
		look (self);
	return self->weight;
}

static void
changed (LrgWeightComponent *self)
{
	/* the body gets what is new at the next step */
	g_clear_object (&self->weight);
	g_clear_object (&self->link);
	self->body = LRG_PHYSICS_NO_BODY;
}

/* ==========================================================================
 * Its body
 * ========================================================================== */

static void
forget_body (LrgWeightComponent *self,
             LrgDynamicsWorld   *physics)
{
	g_clear_object (&self->link);
	if (self->touching && physics != NULL)
		lrg_touches_set_body (lrg_touches_get (physics), self->body, NULL, 0.0);
	self->touching = FALSE;
	if (self->sounding && self->world != NULL)
	{
		LrgContactSounds *sounds = g_object_get_data (G_OBJECT (self->world), "lrg-contact-sounds");

		if (sounds != NULL)
			lrg_contact_sounds_set_body (sounds, self->body, NULL);
	}
	self->sounding = FALSE;
	self->body = LRG_PHYSICS_NO_BODY;
}

/* how much of a film of water is on it */
static gdouble
wet_outside (LrgWeightComponent *self)
{
	return CLAMP (self->wetness / _lrg_weight_settings_get_rules (lrg_weight_settings_get (self->world))->wet_from, 0.0, 1.0);
}

static gboolean
is_on (LrgWeightSwitch own,
       gboolean        level)
{
	return own == LRG_WEIGHT_SWITCH_ON || (own == LRG_WEIGHT_SWITCH_AS_LEVEL && level);
}

static void
tell_touch (LrgWeightComponent *self,
            LrgDynamicsWorld   *physics)
{
	LrgLayers *layers = NULL;
	guint      i;

	self->touch_dirty = FALSE;
	if (self->weight == NULL)
		return;
	for (i = 0; i < lrg_weight_get_n_parts (self->weight) && layers == NULL; i++)
		layers = lrg_weight_get_layers (self->weight, i);
	if (layers == NULL)
		return;
	/* what is wet through is wet outside */
	lrg_touches_set_settings (lrg_touches_get (physics), lrg_weight_settings_get (self->world));
	lrg_touches_set_body_layers (lrg_touches_get (physics), self->body, layers, self->temperature, wet_outside (self), self->ice);
	self->touching = TRUE;
}

static void
tell_sound (LrgWeightComponent *self)
{
	LrgLayers       *layers = lrg_weight_get_layers (self->weight, 0);
	LrgSubstance    *substance = layers != NULL ? lrg_layers_get_substance (layers, 0) : NULL;
	LrgContactSounds *sounds;
	LrgImpact        impact;
	LrgPhysicsShape *shape;
	gdouble          volume;
	gdouble          wall;

	/* only a world that makes sounds of blows has them */
	sounds = self->world != NULL ? g_object_get_data (G_OBJECT (self->world), "lrg-contact-sounds") : NULL;
	if (sounds == NULL || substance == NULL)
		return;
	shape = lrg_dynamics_world_get_shape (lrg_world3d_get_physics (self->world), self->body);
	if (shape == NULL)
		return;
	lrg_impact_init (&impact, LRG_IMPACT_BODY_BLOCK, lrg_substance_get_impact_material (substance), LRG_IMPACT_MATERIAL_CONCRETE);
	volume = lrg_physics_shape_get_volume (shape);
	impact.mass = MAX (lrg_dynamics_world_get_mass (lrg_world3d_get_physics (self->world), self->body), 0.0f);
	if (volume > 0.0)
		impact.size = MAX (cbrt (volume), 1e-3);
	wall = lrg_layers_get_wall (layers);
	impact.wall = isfinite (wall) ? wall : impact.size;
	lrg_contact_sounds_set_body (sounds, self->body, &impact);
	self->sounding = TRUE;
}

static void
client_physics_changed (GObject          *client,
                        LrgDynamicsWorld *old_physics,
                        LrgDynamicsWorld *new_physics)
{
	(void) new_physics;
	forget_body (LRG_WEIGHT_COMPONENT (client), old_physics);
}

static void
client_pre_step (GObject          *client,
                 LrgDynamicsWorld *physics,
                 gfloat            dt)
{
	LrgWeightComponent    *self = LRG_WEIGHT_COMPONENT (client);
	LrgEntity3D           *entity = entity_of (self);
	LrgRigidBodyComponent *body;
	LrgWeightSettings     *settings;
	const WeightRules     *rules;
	guint                  id;

	(void) dt;
	if (entity == NULL)
		return;
	settings = lrg_weight_settings_get (self->world);
	rules = _lrg_weight_settings_get_rules (settings);
	body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	id = body != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)) ? lrg_rigid_body_component_get_body_id (body) : LRG_PHYSICS_NO_BODY;
	if (id != LRG_PHYSICS_NO_BODY && id == self->body && (self->switched || self->rules != _lrg_weight_settings_get_version (settings)))
	{
		/* something was switched: begin with the body as it is without this */
		const gboolean changed_it = self->link != NULL;

		forget_body (self, physics);
		if (changed_it)
		{
			lrg_rigid_body_component_rebuild (body);
			return;
		}
	}
	if (id != self->body)
	{
		/* a new body: its colliders may be others, and it is as fast as the old
		 * one was at its balance point */
		const gboolean weighs = is_on (self->weighs, rules->weight);
		const gboolean moves = is_on (self->moves, rules->moving);
		const gboolean touches = is_on (self->touches, rules->touching);
		const gboolean sounds = is_on (self->sounds, rules->impacts);
		gfloat         v[3];
		gfloat         w[3];

		forget_body (self, physics);
		self->rules = _lrg_weight_settings_get_version (settings);
		self->switched = FALSE;
		if (id == LRG_PHYSICS_NO_BODY)
			return;
		self->body = id;
		if (!weighs && !moves && !touches && !sounds)
			return;
		if (self->weight == NULL || self->looked != hash_colliders (entity))
			look (self);
		if (self->weight == NULL)
			return;
		if (lrg_rigid_body_component_get_body_kind (body) == LRG_DYNAMICS_BODY_DYNAMIC)
		{
			/* a mass that was typed in, or that it has without this, stays what it
			 * is, and what moves in it is a part of it */
			const gboolean own = weighs && !lrg_rigid_body_component_get_mass_given (body);
			const gdouble  total = own ? 0.0 : lrg_rigid_body_component_get_mass (body);

			if (own || (moves && self->filling != NULL && self->filling_kind != LRG_WEIGHT_FILLING_FIXED))
			{
				lrg_dynamics_world_get_linear_velocity (physics, id, v, NULL);
				lrg_dynamics_world_get_angular_velocity (physics, id, w, NULL);
				self->link = _lrg_weight_link_new_by (self->weight, physics, id, settings, moves, total);
				lrg_dynamics_world_set_linear_velocity (physics, id, v, NULL);
				lrg_dynamics_world_set_angular_velocity (physics, id, w, NULL);
			}
		}
		if (touches)
			tell_touch (self, physics);
		if (sounds)
			tell_sound (self);
		return;
	}
	if (self->link != NULL)
	{
		lrg_weight_link_update (self->link, self->has_joins ? LRG_DYNAMICS_MASS_JOINS : LRG_DYNAMICS_MASS_LEAVES, self->has_joins ? self->joins : NULL);
		self->has_joins = FALSE;
	}
	if (self->touch_dirty && self->touching)
		tell_touch (self, physics);
}

static const LrgPhysicsClientClass weight_client = {
	client_physics_changed,
	client_pre_step,
	NULL,
	NULL
};

static void
lrg_weight_component_world_entered (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (component);

	self->world = world;
	self->body = LRG_PHYSICS_NO_BODY;
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &weight_client);
}

static void
lrg_weight_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (component);

	forget_body (self, lrg_world3d_get_physics (world));
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	self->world = NULL;
}

/* ==========================================================================
 * Answers
 * ========================================================================== */

static LrgRigidBodyComponent *
typed (LrgWeightComponent *self)
{
	LrgEntity3D           *entity = entity_of (self);
	LrgRigidBodyComponent *body = entity != NULL ? (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;

	return body != NULL && lrg_rigid_body_component_get_mass_given (body) ? body : NULL;
}

gdouble
lrg_weight_component_get_mass (LrgWeightComponent *self)
{
	LrgRigidBodyComponent *body;
	LrgMass                mass;

	g_return_val_if_fail (LRG_IS_WEIGHT_COMPONENT (self), 0.0);
	body = typed (self);
	if (body != NULL)
		return lrg_rigid_body_component_get_mass (body);
	if (lrg_weight_component_get_weight (self) == NULL)
		return 0.0;
	lrg_weight_get_mass (self->weight, &mass);
	return mass.mass * _lrg_weight_settings_get_rules (lrg_weight_settings_get (self->world))->weight_scale;
}

gchar *
lrg_weight_component_explain (LrgWeightComponent *self)
{
	LrgRigidBodyComponent *body;
	g_autofree gchar      *text = NULL;
	LrgMass                mass;

	g_return_val_if_fail (LRG_IS_WEIGHT_COMPONENT (self), NULL);
	if (lrg_weight_component_get_weight (self) == NULL)
		return g_strdup (self->made_of == NULL || *self->made_of == '\0' ? "nothing is said of what it is made of\n" : "it belongs to nothing yet\n");
	if (lrg_weight_get_n_parts (self->weight) == 0)
		return g_strdup ("it has no colliders, so there is no shape to weigh\n");
	text = lrg_weight_to_text (self->weight);
	body = typed (self);
	if (!is_on (self->weighs, _lrg_weight_settings_get_rules (lrg_weight_settings_get (self->world))->weight))
		return g_strdup_printf ("%sswitched off: its body goes on with the mass it has without this\n", text);
	if (body == NULL)
		return g_steal_pointer (&text);
	lrg_weight_get_mass (self->weight, &mass);
	return g_strdup_printf ("%smass typed in           %10.4g kg: this one counts%s\n", text, (gdouble) lrg_rigid_body_component_get_mass (body),
	                        mass.mass > 0.0 && (lrg_rigid_body_component_get_mass (body) > 2.0 * mass.mass || lrg_rigid_body_component_get_mass (body) < 0.5 * mass.mass)
	                            ? "\n  ! that is less than half or more than twice what it is made of"
	                            : "");
}

void
lrg_weight_component_joins (LrgWeightComponent *self,
                            const gfloat       *velocity)
{
	g_return_if_fail (LRG_IS_WEIGHT_COMPONENT (self) && velocity != NULL);
	if (!isfinite (velocity[0] + velocity[1] + velocity[2]))
		return;
	memcpy (self->joins, velocity, sizeof self->joins);
	self->has_joins = TRUE;
}

LrgWeightLink *
lrg_weight_component_get_link (LrgWeightComponent *self)
{
	g_return_val_if_fail (LRG_IS_WEIGHT_COMPONENT (self), NULL);
	return self->link;
}

gboolean
lrg_weight_component_get_handling (LrgWeightComponent *self,
                                   const gfloat       *direction,
                                   gdouble             hands,
                                   gdouble             friction_at_rest,
                                   LrgHandling        *out)
{
	LrgEntity3D               *entity;
	g_autoptr(GPtrArray)       colliders = NULL;
	g_autoptr(LrgPhysicsShape) shape = NULL;
	LrgMass                    mass;
	LrgTouchSide               side;
	gfloat                     q[4];
	gfloat                     m[16];
	gfloat                     lo[3];
	gfloat                     hi[3];
	gdouble                    low[3];
	gdouble                    high[3];
	gdouble                    way[3];
	gdouble                    turned[4];
	gdouble                    slides;
	guint                      k;

	g_return_val_if_fail (LRG_IS_WEIGHT_COMPONENT (self) && direction != NULL && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	entity = entity_of (self);
	if (lrg_weight_component_get_weight (self) == NULL || !lrg_weight_get_mass (self->weight, &mass))
		return FALSE;
	colliders = colliders_of (entity);
	shape = _lrg_physics_build_shape (entity, colliders);
	if (shape == NULL)
		return FALSE;
	/* as it stands: turned, but not moved */
	lrg_entity3d_get_world_rotation (entity, q);
	memset (m, 0, sizeof m);
	m[0] = 1.0f - 2.0f * (q[1] * q[1] + q[2] * q[2]);
	m[1] = 2.0f * (q[0] * q[1] + q[3] * q[2]);
	m[2] = 2.0f * (q[0] * q[2] - q[3] * q[1]);
	m[4] = 2.0f * (q[0] * q[1] - q[3] * q[2]);
	m[5] = 1.0f - 2.0f * (q[0] * q[0] + q[2] * q[2]);
	m[6] = 2.0f * (q[1] * q[2] + q[3] * q[0]);
	m[8] = 2.0f * (q[0] * q[2] + q[3] * q[1]);
	m[9] = 2.0f * (q[1] * q[2] - q[3] * q[0]);
	m[10] = 1.0f - 2.0f * (q[0] * q[0] + q[1] * q[1]);
	m[15] = 1.0f;
	lrg_physics_shape_get_world_bounds (shape, m, lo, hi);
	for (k = 0; k < 4; k++)
	{
		turned[k] = q[k];
		if (k < 3)
		{
			low[k] = lo[k];
			high[k] = hi[k];
			way[k] = direction[k];
		}
	}
	lrg_mass_transform (&mass, NULL, turned);
	if (typed (self) != NULL)
		lrg_mass_scale (&mass, lrg_weight_component_get_mass (self) / mass.mass);
	slides = friction_at_rest;
	if (!(friction_at_rest >= 0.0))
	{
		LrgLayers *layers = lrg_weight_get_layers (self->weight, 0);

		if (layers == NULL || !lrg_touch_side_init (&side, layers, self->temperature, wet_outside (self), self->ice))
			side.friction = side.friction_at_rest = 0.5;
		friction_at_rest = side.friction_at_rest;
		slides = side.friction;
	}
	return lrg_handling_init (out, &mass, low, high, way, hands, friction_at_rest, slides, 9.80665);
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

static void
lrg_weight_component_get_property (GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MADE_OF:
		g_value_set_string (value, self->made_of);
		break;
	case PROP_FILLING:
		g_value_set_string (value, self->filling);
		break;
	case PROP_FILLING_LEVEL:
		/* it may have been poured from */
		g_value_set_double (value, self->weight != NULL && self->filling != NULL ? lrg_weight_get_level (self->weight, 0) : self->level);
		break;
	case PROP_FILLING_KIND:
		g_value_set_enum (value, (gint) self->filling_kind);
		break;
	case PROP_WETNESS:
		g_value_set_double (value, self->wetness);
		break;
	case PROP_LOST:
		g_value_set_double (value, self->lost);
		break;
	case PROP_CHARRED:
		g_value_set_double (value, self->charred);
		break;
	case PROP_LOAD:
		g_value_set_double (value, self->load);
		break;
	case PROP_TEMPERATURE:
		g_value_set_double (value, self->temperature);
		break;
	case PROP_ICE:
		g_value_set_double (value, self->ice);
		break;
	case PROP_WEIGHS:
		g_value_set_enum (value, (gint) self->weighs);
		break;
	case PROP_TOUCHES:
		g_value_set_enum (value, (gint) self->touches);
		break;
	case PROP_MOVES:
		g_value_set_enum (value, (gint) self->moves);
		break;
	case PROP_SOUNDS:
		g_value_set_enum (value, (gint) self->sounds);
		break;
	case PROP_MASS:
		g_value_set_double (value, lrg_weight_component_get_mass (self));
		break;
	case PROP_EXPLANATION:
		g_value_take_string (value, lrg_weight_component_explain (self));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_weight_component_set_property (GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_MADE_OF:
		if (g_set_str (&self->made_of, g_value_get_string (value)))
			changed (self);
		break;
	case PROP_FILLING:
		g_set_str (&self->filling, g_value_get_string (value));
		apply_filling (self);
		break;
	case PROP_FILLING_LEVEL:
		self->level = g_value_get_double (value);
		apply_filling (self);
		break;
	case PROP_FILLING_KIND:
		self->filling_kind = (LrgWeightFilling) g_value_get_enum (value);
		apply_filling (self);
		break;
	case PROP_WETNESS:
		self->wetness = g_value_get_double (value);
		self->touch_dirty = TRUE;
		apply_state (self);
		break;
	case PROP_LOST:
		self->lost = g_value_get_double (value);
		apply_state (self);
		break;
	case PROP_CHARRED:
		self->charred = g_value_get_double (value);
		apply_state (self);
		break;
	case PROP_LOAD:
		self->load = g_value_get_double (value);
		apply_state (self);
		break;
	case PROP_TEMPERATURE:
		self->temperature = g_value_get_double (value);
		self->touch_dirty = TRUE;
		break;
	case PROP_ICE:
		self->ice = g_value_get_double (value);
		self->touch_dirty = TRUE;
		break;
	case PROP_WEIGHS:
		self->weighs = (LrgWeightSwitch) g_value_get_enum (value);
		self->switched = TRUE;
		break;
	case PROP_TOUCHES:
		self->touches = (LrgWeightSwitch) g_value_get_enum (value);
		self->switched = TRUE;
		break;
	case PROP_MOVES:
		self->moves = (LrgWeightSwitch) g_value_get_enum (value);
		self->switched = TRUE;
		break;
	case PROP_SOUNDS:
		self->sounds = (LrgWeightSwitch) g_value_get_enum (value);
		self->switched = TRUE;
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_weight_component_finalize (GObject *object)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (object);

	g_clear_object (&self->link);
	g_clear_object (&self->weight);
	g_free (self->made_of);
	g_free (self->filling);
	g_free (self->save_id);
	G_OBJECT_CLASS (lrg_weight_component_parent_class)->finalize (object);
}

static void
lrg_weight_component_class_init (LrgWeightComponentClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;
	const GParamFlags  ro = G_PARAM_READABLE | G_PARAM_STATIC_STRINGS;

	object_class->finalize = lrg_weight_component_finalize;
	object_class->get_property = lrg_weight_component_get_property;
	object_class->set_property = lrg_weight_component_set_property;
	component_class->world_entered = lrg_weight_component_world_entered;
	component_class->world_exited = lrg_weight_component_world_exited;

	/**
	 * LrgWeightComponent:made-of:
	 *
	 * Materials from the outside in: "oak", "steel 0.8 mm", "oak 0.6 mm,
	 * cardboard-honeycomb".  With ";" between, one list for each collider.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MADE_OF] = g_param_spec_string ("made-of", NULL, "Materials from the outside in", NULL, rw);
	/**
	 * LrgWeightComponent:filling:
	 *
	 * What is in the first collider, which then has to be hollow: a liquid or a
	 * material.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FILLING] = g_param_spec_string ("filling", NULL, "What is in it", NULL, rw);
	/**
	 * LrgWeightComponent:filling-level:
	 *
	 * How much of the room in it that fills, 0 to 1.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FILLING_LEVEL] = g_param_spec_double ("filling-level", NULL, "How full it is", 0.0, 1.0, 1.0, rw);
	/**
	 * LrgWeightComponent:filling-kind:
	 *
	 * Whether that is packed, liquid or loose.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FILLING_KIND] =
		g_param_spec_enum ("filling-kind", NULL, "How that lies in it", LRG_TYPE_WEIGHT_FILLING, LRG_WEIGHT_FILLING_LIQUID, rw);
	/**
	 * LrgWeightComponent:wetness:
	 *
	 * Water in and on it, kg by kg of the dry thing.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WETNESS] = g_param_spec_double ("wetness", NULL, "Water in it (kg/kg)", 0.0, 1000.0, 0.0, rw);
	/**
	 * LrgWeightComponent:lost:
	 *
	 * Thickness that is rusted, worn or burnt away all round, m.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LOST] = g_param_spec_double ("lost", NULL, "Thickness gone (m)", 0.0, 100.0, 0.0, rw);
	/**
	 * LrgWeightComponent:charred:
	 *
	 * Thickness below that which has turned to char, m.
	 *
	 * Since: 0.36
	 */
	properties[PROP_CHARRED] = g_param_spec_double ("charred", NULL, "Thickness charred (m)", 0.0, 100.0, 0.0, rw);
	/**
	 * LrgWeightComponent:load:
	 *
	 * What lies all over its surface, snow or mud, kg.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LOAD] = g_param_spec_double ("load", NULL, "On its surface (kg)", 0.0, 1e9, 0.0, rw);
	/**
	 * LrgWeightComponent:temperature:
	 *
	 * Kelvin.  It counts for how it touches, not for what it weighs.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_double ("temperature", NULL, "Temperature (K)", 1.0, 1e5, 293.15, rw);
	/**
	 * LrgWeightComponent:ice:
	 *
	 * 0 none, 1 ice all over it.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ICE] = g_param_spec_double ("ice", NULL, "Ice on it", 0.0, 1.0, 0.0, rw);
	/**
	 * LrgWeightComponent:weighs:
	 *
	 * Whether its body has the mass, balance and inertia that follow from its
	 * material.  A mass that was typed into the rigid body stays.
	 *
	 * Since: 0.36
	 */
	properties[PROP_WEIGHS] =
		g_param_spec_enum ("weighs", NULL, "Weighs what it is made of", LRG_TYPE_WEIGHT_SWITCH, LRG_WEIGHT_SWITCH_AS_LEVEL, rw);
	/**
	 * LrgWeightComponent:touches:
	 *
	 * Whether friction and bounce against others that do so too follow from the
	 * materials.
	 *
	 * Since: 0.36
	 */
	properties[PROP_TOUCHES] =
		g_param_spec_enum ("touches", NULL, "Touches by its material", LRG_TYPE_WEIGHT_SWITCH, LRG_WEIGHT_SWITCH_AS_LEVEL, rw);
	/**
	 * LrgWeightComponent:moves:
	 *
	 * Whether a liquid or loose filling moves in it.  Without #LrgWeightComponent:weighs
	 * it is a part of the mass the body has.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MOVES] =
		g_param_spec_enum ("moves", NULL, "What is in it moves", LRG_TYPE_WEIGHT_SWITCH, LRG_WEIGHT_SWITCH_AS_LEVEL, rw);
	/**
	 * LrgWeightComponent:sounds:
	 *
	 * Whether blows sound by what it is made of, in a level that lets blows sound.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SOUNDS] =
		g_param_spec_enum ("sounds", NULL, "Blows sound by its material", LRG_TYPE_WEIGHT_SWITCH, LRG_WEIGHT_SWITCH_AS_LEVEL, rw);
	/**
	 * LrgWeightComponent:mass:
	 *
	 * What it weighs, kg.
	 *
	 * Since: 0.36
	 */
	properties[PROP_MASS] = g_param_spec_double ("mass", NULL, "Weighs (kg)", 0.0, G_MAXDOUBLE, 0.0, ro);
	/**
	 * LrgWeightComponent:explanation:
	 *
	 * lrg_weight_component_explain().
	 *
	 * Since: 0.36
	 */
	properties[PROP_EXPLANATION] = g_param_spec_string ("explanation", NULL, "What it weighs and why", NULL, ro);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_weight_component_init (LrgWeightComponent *self)
{
	self->level = 1.0;
	self->filling_kind = LRG_WEIGHT_FILLING_LIQUID;
	self->temperature = 293.15;
	self->body = LRG_PHYSICS_NO_BODY;
}

LrgWeightComponent *
lrg_weight_component_new (const gchar *made_of)
{
	return g_object_new (LRG_TYPE_WEIGHT_COMPONENT, "made-of", made_of, NULL);
}

/* ==========================================================================
 * LrgSaveable: what it has been through
 * ========================================================================== */

static const gchar *
lrg_weight_component_get_save_id (LrgSaveable *saveable)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (saveable);
	LrgEntity3D        *entity = entity_of (self);

	if (entity == NULL)
		return "weight";
	g_free (self->save_id);
	self->save_id = g_strconcat ("weight-", lrg_entity3d_ensure_guid (entity), NULL);
	return self->save_id;
}

static const gchar *const saved[] = { "filling-level", "wetness", "lost", "charred", "load", "temperature", "ice" };

static gboolean
lrg_weight_component_save (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	guint i;

	(void) error;
	for (i = 0; i < G_N_ELEMENTS (saved); i++)
	{
		gchar   number[G_ASCII_DTOSTR_BUF_SIZE];
		gdouble value = 0.0;

		g_object_get (saveable, saved[i], &value, NULL);
		lrg_save_context_write_string (context, saved[i], g_ascii_dtostr (number, sizeof number, value));
	}
	return TRUE;
}

static gboolean
lrg_weight_component_load (LrgSaveable     *saveable,
                           LrgSaveContext  *context,
                           GError         **error)
{
	guint i;

	(void) error;
	for (i = 0; i < G_N_ELEMENTS (saved); i++)
	{
		const gchar *text = lrg_save_context_read_string (context, saved[i], NULL);
		gdouble      value = text != NULL ? g_ascii_strtod (text, NULL) : NAN;
		GParamSpec  *pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (saveable), saved[i]);

		if (isfinite (value))
			g_object_set (saveable, saved[i], CLAMP (value, G_PARAM_SPEC_DOUBLE (pspec)->minimum, G_PARAM_SPEC_DOUBLE (pspec)->maximum), NULL);
	}
	return TRUE;
}

static void
lrg_weight_component_saveable_init (LrgSaveableInterface *iface)
{
	iface->get_save_id = lrg_weight_component_get_save_id;
	iface->save = lrg_weight_component_save;
	iface->load = lrg_weight_component_load;
}
