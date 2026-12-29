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

#include "lrg-make-level-private.h"
#include "lrg-weight-component.h"
#include "lrg-condition-component-private.h"
#include "lrg-substance-parts.h"
#include "lrg-failure-settings-private.h"
#include "lrg-filling-private.h"
#include "lrg-substance-bridge.h"
#include "lrg-touch.h"
#include "lrg-weight-settings-private.h"
#include "lrg-substance-private.h"
#include "lrg-weight-component-private.h"
#include "lrg-made-of-private.h"
#include "lrg-weight-private.h"
#include "../core/lrg-detmath-private.h"
#include "../air/lrg-contact-sounds-private.h"
#include "../core/lrg-math3d.h"
#include "../lrg-log.h"
#include "../physics/lrg-dynamics-private.h"
#include "../save/lrg-save-context.h"
#include "../save/lrg-saveable.h"
#include "../scene/lrg-mesh-data.h"
#include "../world3d/components/lrg-cloth-component.h"
#include "../world3d/components/lrg-collider-component3d.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"
#include "../world3d/components/lrg-rigid-body-component-private.h"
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
	gdouble            film;          /* kg/m2 of water that lies on it */
	gdouble            seen[6];       /* of the condition3d beside it, when it was last taken over */
	gdouble            temperature;
	gdouble            ice;

	LrgWorld3D        *world;
	LrgWeight         *weight;
	guint              looked;        /* hash of the shapes @weight is of */
	gdouble            area;          /* m2 of cloth @weight is of */
	guint              changes;       /* of the materials @weight was told its state with */
	LrgWeightLink     *link;
	guint              body;          /* the one that knows us */
	gboolean           stale;         /* @body has to be told anew */
	gboolean           weighed;       /* @body has its mass from a link that is gone */
	LrgPhysicsShape   *shape;         /* it had when it was weighed; only compared */
	LrgWeightSettings *settings;      /* what counts for this thing */
	guint64            said;          /* what was said when that was found out */
	WeightRules        going_by;      /* what @body was made to go by */
	gboolean           touching;      /* @body is known to the LrgTouches */
	gboolean           sounding;      /* and to the LrgContactSounds */
	gboolean           bears;         /* the world helps light things to bear heavy ones for us */
	gboolean           touch_dirty;
	gfloat             typed[2];      /* friction and bounce by hand, or NAN */
	gboolean           has_joins;
	gfloat             joins[3];
	gchar             *save_id;
	guint              asked;         /* what was said of the parts when it was asked whether it remembers */
	LrgFailureSettings *breaking;     /* what was said of it when it was asked last */
	guint              heat_asked;    /* the same for what warms it */
	gdouble            heat_share;    /* of what it loses; 0: that is gone */
	gdouble            heat_seen;     /* J that its body had lost when it was looked at last */
	gdouble            heat_holds;    /* J/K */
	gdouble            heat_airs;     /* W/K */
	gdouble            heat_risen;    /* K of @temperature that come of it */
	guint              heat_body;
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

static guint
hash_floats (guint         hash,
             const gfloat *numbers,
             guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
	{
		guint32 bits;

		memcpy (&bits, &numbers[i], sizeof bits);
		hash = (hash ^ bits) * 16777619u;
	}
	return hash;
}

/* a number that is another one when a collider is another one, is of another size or
 * lies elsewhere, or the thing is scaled */
static guint
hash_colliders (LrgEntity3D *entity)
{
	g_autoptr(GPtrArray) colliders = colliders_of (entity);
	guint                hash = 2166136261u + colliders->len;
	gfloat               scale[3];
	guint                i;

	lrg_entity3d_get_world_scale (entity, scale);
	hash = hash_floats (hash, scale, 3);
	for (i = 0; i < colliders->len; i++)
	{
		LrgColliderComponent3D    *c = g_ptr_array_index (colliders, i);
		g_autoptr(LrgPhysicsShape) shape = lrg_collider_component3d_build_shape (c, scale);
		gfloat                     numbers[14] = { 0.0f };

		lrg_collider_component3d_get_local_transform (c, scale, numbers, numbers + 3);
		if (shape != NULL)
		{
			lrg_physics_shape_get_local_bounds (shape, numbers + 7, numbers + 10);
			numbers[13] = (gfloat) lrg_physics_shape_get_volume (shape);
		}
		hash = hash_floats ((hash ^ g_direct_hash (c)) * 16777619u, numbers, G_N_ELEMENTS (numbers));
	}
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

/* what counts for this thing, found out again when anything was said anywhere */
static const WeightRules *
rules_of (LrgWeightComponent *self)
{
	const guint64 said = _lrg_weight_settings_get_said (self->world);

	if (self->settings == NULL || self->said != said)
	{
		LrgWeightSettings *old = self->settings;

		self->settings = _lrg_weight_settings_new_for (self->world, entity_of (self));
		self->said = said;
		g_clear_object (&old);
	}
	return _lrg_weight_settings_get_rules (self->settings);
}

/* cloth is a sheet; what has no collider but is drawn weighs what is drawn */
static void
look_without_colliders (LrgWeightComponent *self,
                        LrgEntity3D        *entity,
                        const gfloat       *scale)
{
	LrgClothComponent        *cloth = (LrgClothComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_CLOTH_COMPONENT);
	LrgMeshRendererComponent *drawn = (LrgMeshRendererComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	g_autoptr(GError)         error = NULL;
	g_auto(GStrv)             lists = g_strsplit (self->made_of, ";", 2);
	g_autoptr(LrgLayers)      layers = lrg_layers_new_from_text (lists[0] != NULL ? lists[0] : "", &error);
	gfloat                    size[3];

	if (layers == NULL)
	{
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "entity '%s': made-of: %s", lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "?",
		             error->message);
		return;
	}
	if (cloth != NULL)
	{
		static const guint corners[6] = { 0, 1, 2, 0, 2, 3 };
		gfloat             p[12] = { 0.0f };

		g_object_get (cloth, "width", &size[0], "height", &size[1], NULL);
		self->area = (gdouble) size[0] * size[1];
		p[3] = p[6] = size[0];
		p[7] = p[10] = -size[1];
		lrg_weight_add_mesh (self->weight, lrg_entity3d_get_name (entity), p, 12, corners, 6, layers);
		return;
	}
	if (drawn == NULL)
		return;
	if (lrg_mesh_renderer_component_get_mesh_data (drawn) != NULL)
	{
		const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (drawn);
		gsize              n_floats = 0;
		gsize              n = 0;
		const gfloat      *p = lrg_mesh_data_get_positions (mesh, &n_floats);
		const guint32     *indices = lrg_mesh_data_get_indices (mesh, &n);
		g_autofree gfloat *scaled = NULL;
		guint              i;

		if (p == NULL || n_floats == 0)
			return;
		scaled = g_memdup2 (p, n_floats * sizeof (gfloat));
		for (i = 0; i < n_floats; i++)
			scaled[i] *= scale[i % 3];
		lrg_weight_add_mesh (self->weight, lrg_entity3d_get_name (entity), scaled, (guint) n_floats, indices, (guint) n, layers);
		return;
	}
	if (lrg_mesh_renderer_component_get_mesh_asset (drawn) == NULL && lrg_mesh_renderer_component_get_primitive (drawn) == LRG_PRIMITIVE_CUBE)
	{
		g_autoptr(LrgPhysicsShape) box = NULL;

		lrg_mesh_renderer_component_get_size (drawn, size);
		box = lrg_physics_shape_new_box (0.5f * size[0] * scale[0], 0.5f * size[1] * scale[1], 0.5f * size[2] * scale[2]);
		if (box != NULL)
			lrg_weight_add_part (self->weight, lrg_entity3d_get_name (entity), box, layers, NULL, NULL);
	}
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
	self->area = 0.0;
	if (entity == NULL || self->made_of == NULL || *self->made_of == '\0')
		return;
	self->weight = lrg_weight_new ();
	self->looked = hash_colliders (entity);
	lrg_entity3d_get_world_scale (entity, scale);
	colliders = colliders_of (entity);
	if (colliders->len == 0)
		look_without_colliders (self, entity, scale);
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
	self->changes = _lrg_substance_get_changes ();
	apply_state (self);
	apply_filling (self);
}

LrgWeight *
lrg_weight_component_get_weight (LrgWeightComponent *self)
{
	g_return_val_if_fail (LRG_IS_WEIGHT_COMPONENT (self), NULL);
	if (self->weight == NULL)
		look (self);
	else if (self->changes != _lrg_substance_get_changes ())
	{
		/* a material was changed: as wet by what it weighs now */
		self->changes = _lrg_substance_get_changes ();
		apply_state (self);
	}
	return self->weight;
}

static void
changed (LrgWeightComponent *self)
{
	/* the body gets what is new at the next step; which one that was is kept, for there
	 * is more to take back from it */
	self->weighed = self->weighed || self->link != NULL;
	g_clear_object (&self->weight);
	g_clear_object (&self->link);
	self->stale = TRUE;
}

/* ==========================================================================
 * Its body
 * ========================================================================== */

/* Its body as it was made, when that is the one that got its mass from us: it goes on
 * without. */
static void
take_back_mass (LrgWeightComponent *self)
{
	LrgEntity3D  *entity = entity_of (self);
	LrgComponent *body = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;

	if (self->body != LRG_PHYSICS_NO_BODY && (self->link != NULL || self->weighed) && body != NULL &&
	    lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (body)) == self->body)
		lrg_rigid_body_component_rebuild (LRG_RIGID_BODY_COMPONENT (body));
}

static void
forget_body (LrgWeightComponent *self,
             LrgDynamicsWorld   *physics)
{
	g_clear_object (&self->link);
	self->stale = self->weighed = FALSE;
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
	if (self->bears && physics != NULL)
		lrg_dyn_world_bear (physics, 0.0f);
	self->bears = FALSE;
	self->body = LRG_PHYSICS_NO_BODY;
}

/* how much of a film of water is on it: what drinks is as wet as it is full, and what
 * it cannot take in stands on it */
static gdouble
wet_outside (LrgWeightComponent *self)
{
	const gdouble from = rules_of (self)->wet_from;
	gdouble       water;
	gdouble       room;
	gdouble       area;

	if (self->weight == NULL || lrg_weight_get_n_parts (self->weight) == 0 || !(self->wetness > 0.0 || self->film > 0.0))
		return 0.0;
	water = lrg_weight_get_water (self->weight, 0);
	room = lrg_weight_get_water_capacity (self->weight, 0);
	area = _lrg_weight_part_get_area (self->weight, 0);
	return CLAMP (MAX (room > 0.0 ? water / room : 0.0, (area > 0.0 ? MAX (water - room, 0.0) / area : 0.0) / from + self->film / from), 0.0, 1.0);
}

void
_lrg_weight_component_set_film (LrgWeightComponent *self,
                                gdouble             film)
{
	if (film == self->film)
		return;
	self->film = film;
	self->touch_dirty = TRUE;
}

/* Friction and bounce that somebody typed in, at the body or at its collider. */
static void
find_typed (LrgWeightComponent *self,
            gfloat             *typed)
{
	LrgEntity3D  *entity = entity_of (self);
	LrgComponent *body = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;
	LrgComponent *collider = entity != NULL ? lrg_entity3d_get_component (entity, LRG_TYPE_COLLIDER_COMPONENT3D) : NULL;

	typed[0] = typed[1] = NAN;
	if (body != NULL)
		_lrg_rigid_body_component_get_typed (LRG_RIGID_BODY_COMPONENT (body), &typed[0], &typed[1]);
	if (collider != NULL && lrg_collider_component3d_get_friction (LRG_COLLIDER_COMPONENT3D (collider)) >= 0.0f)
		typed[0] = lrg_collider_component3d_get_friction (LRG_COLLIDER_COMPONENT3D (collider));
	if (collider != NULL && lrg_collider_component3d_get_restitution (LRG_COLLIDER_COMPONENT3D (collider)) >= 0.0f)
		typed[1] = lrg_collider_component3d_get_restitution (LRG_COLLIDER_COMPONENT3D (collider));
}

static void
tell_touch (LrgWeightComponent *self,
            LrgDynamicsWorld   *physics)
{
	g_autoptr(LrgWeightSettings) all = NULL;
	LrgLayers                   *layers = NULL;
	guint                        i;

	self->touch_dirty = FALSE;
	if (self->weight == NULL)
		return;
	for (i = 0; i < lrg_weight_get_n_parts (self->weight) && layers == NULL; i++)
		layers = lrg_weight_get_layers (self->weight, i);
	if (layers == NULL)
		return;
	/* what is wet through is wet outside */
	all = _lrg_weight_settings_new_for (self->world, NULL);
	lrg_touches_set_settings (lrg_touches_get (physics), all);
	lrg_touches_set_body_layers (lrg_touches_get (physics), self->body, layers, self->temperature, wet_outside (self), self->ice);
	{
		const WeightRules *mine = rules_of (self);
		const WeightRules *ours = _lrg_weight_settings_get_rules (all);
		const gboolean     apart = mine->friction_scale != ours->friction_scale || mine->bounce_scale != ours->bounce_scale || mine->rolling_scale != ours->rolling_scale;

		_lrg_touches_set_body_scale (lrg_touches_get (physics), self->body, apart ? self->settings : NULL);
		find_typed (self, self->typed);
		_lrg_touches_set_body_typed (lrg_touches_get (physics), self->body, self->typed[0], self->typed[1]);
	}
	self->touching = TRUE;
}

static void
tell_sound (LrgWeightComponent *self)
{
	LrgContactSounds    *sounds;
	g_autoptr(LrgMadeOf) made = NULL;
	ImpactStuff          stuff;
	LrgImpact            impact;

	/* only a world that makes sounds of blows has them */
	sounds = self->world != NULL ? g_object_get_data (G_OBJECT (self->world), "lrg-contact-sounds") : NULL;
	if (sounds == NULL || _lrg_air_surface_is_said (entity_of (self)))
		return;
	made = lrg_made_of_find (entity_of (self));
	if (made == NULL)
		return;
	_lrg_made_of_fill_impact (made, &stuff);
	stuff.into_boards = lrg_substance_part_get_setting (G_OBJECT (entity_of (self)), "impacts", "into-boards");
	lrg_impact_init (&impact, LRG_IMPACT_BODY_BLOCK, stuff.nearest, LRG_IMPACT_MATERIAL_CONCRETE);
	impact.mass = MAX (lrg_dynamics_world_get_mass (lrg_world3d_get_physics (self->world), self->body), 0.0f);
	_lrg_impact_shape (&impact, &stuff);
	_lrg_contact_sounds_set_stuff (sounds, self->body, &impact, &stuff);
	self->sounding = TRUE;
}

/* whether a body that goes by @a has to begin anew to go by @b; what touching goes by
 * is told without that */
static gboolean
is_other_weight (const WeightRules *a,
                 const WeightRules *b)
{
	return a->weight != b->weight || a->moving != b->moving || a->impacts != b->impacts || a->weight_scale != b->weight_scale ||
	       a->moving_damping != b->moving_damping || a->moving_speed != b->moving_speed || a->rest_angle != b->rest_angle || a->keep_up != b->keep_up || a->bears != b->bears;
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
	const WeightRules     *rules;
	guint                  id;

	(void) dt;
	if (entity == NULL)
		return;
	_lrg_failure_component_take_part (entity, &self->breaking);
	rules = rules_of (self);
	body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	id = body != NULL && lrg_component_get_enabled (LRG_COMPONENT (self)) ? lrg_rigid_body_component_get_body_id (body) : LRG_PHYSICS_NO_BODY;
	if (id != LRG_PHYSICS_NO_BODY && id == self->body && memcmp (&self->going_by, rules, sizeof *rules) != 0 &&
	    !is_other_weight (&self->going_by, rules))
	{
		self->going_by = *rules;
		if (rules->touching)
		{
			if (lrg_weight_component_get_weight (self) != NULL)
				tell_touch (self, physics);
		}
		else if (self->touching)
		{
			lrg_touches_set_body (lrg_touches_get (physics), self->body, NULL, 0.0);
			self->touching = FALSE;
		}
	}
	if (id != LRG_PHYSICS_NO_BODY && id == self->body && memcmp (&self->going_by, rules, sizeof *rules) != 0)
	{
		/* something was switched: begin with the body as it is without this */
		const gboolean changed_it = self->link != NULL || self->weighed;

		forget_body (self, physics);
		if (changed_it)
		{
			lrg_rigid_body_component_rebuild (body);
			return;
		}
	}
	if (id != self->body || self->stale)
	{
		/* a new body: its colliders may be others, and it is as fast as the old
		 * one was at its balance point */
		const gboolean weighs = rules->weight;
		const gboolean moves = rules->moving;
		const gboolean touches = rules->touching;
		const gboolean sounds = rules->impacts;
		const gboolean weighed = id != LRG_PHYSICS_NO_BODY && id == self->body && self->weighed;
		gfloat         v[3];
		gfloat         w[3];
		LrgMass        mass;

		/* switched off, its body is still there */
		if (id == LRG_PHYSICS_NO_BODY)
			take_back_mass (self);
		forget_body (self, physics);
		self->going_by = *rules;
		if (id == LRG_PHYSICS_NO_BODY)
			return;
		self->body = id;
		if (!weighs && !moves && !touches && !sounds)
			return;
		if (self->weight == NULL || self->looked != hash_colliders (entity))
			look (self);
		/* nothing is said of what it is made of any more, or nobody knows it */
		if (weighed && (self->weight == NULL || !lrg_weight_get_mass (self->weight, &mass)))
		{
			lrg_rigid_body_component_rebuild (body);
			return;
		}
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
				self->link = _lrg_weight_link_new_by (self->weight, physics, id, self->settings, moves, total);
				lrg_dynamics_world_set_linear_velocity (physics, id, v, NULL);
				lrg_dynamics_world_set_angular_velocity (physics, id, w, NULL);
				self->shape = lrg_dynamics_world_get_shape (physics, id);
			}
		}
		if ((weighs || touches) && rules->bears > 0.0)
		{
			lrg_dyn_world_bear (physics, (gfloat) rules->bears);
			self->bears = TRUE;
		}
		if (touches)
			tell_touch (self, physics);
		if (sounds)
			tell_sound (self);
		return;
	}
	if (self->link != NULL)
	{
		lrg_weight_component_get_weight (self);
		if (lrg_dynamics_world_get_shape (physics, id) != self->shape)
		{
			/* dented: another shape, which the world took for one that is full of
			 * the same stuff everywhere */
			self->shape = lrg_dynamics_world_get_shape (physics, id);
			if (lrg_weight_get_n_parts (self->weight) == 1)
				_lrg_weight_set_dented_shape (self->weight, 0, self->shape);
			_lrg_weight_link_forget (self->link);
		}
		lrg_weight_link_update (self->link, self->has_joins ? LRG_DYNAMICS_MASS_JOINS : LRG_DYNAMICS_MASS_LEAVES, self->has_joins ? self->joins : NULL);
		self->has_joins = FALSE;
	}
	if (self->touching && !self->touch_dirty)
	{
		gfloat typed[2];

		/* typed while it runs; two that are no number are the same */
		find_typed (self, typed);
		self->touch_dirty = memcmp (typed, self->typed, sizeof typed) != 0;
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

/* What its body lost by rubbing and blows, where the setting "from-losses" of the part "heat" has
 * it warm things.  One lump: it is as warm all through.  What the air or a condition3d make of its
 * temperature goes on beside it. */
static void
take_losses (LrgWeightComponent *self,
             gdouble             dt)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (self->world);
	gdouble           rubbed, struck, risen;

	if (self->heat_asked != lrg_substance_parts_get_generation () || self->heat_body != self->body)
	{
		self->heat_asked = lrg_substance_parts_get_generation ();
		self->heat_body = self->body;
		self->heat_share = _lrg_make_ask_losses (G_OBJECT (entity_of (self)));
		self->heat_holds = 0.0;
		/* switched off: what had come of it goes with it */
		if (!(self->heat_share > 0.0) && self->heat_risen != 0.0)
		{
			self->temperature -= self->heat_risen;
			self->heat_risen = 0.0;
			self->touch_dirty = TRUE;
		}
		if (self->heat_share > 0.0 && physics != NULL && self->body != LRG_PHYSICS_NO_BODY)
		{
			g_autoptr(LrgStuff) stuff = _lrg_make_stuff_of (entity_of (self));
			LrgPhysicsShape    *shape = lrg_dynamics_world_get_shape (physics, self->body);
			gfloat              low[3] = { 0.0f, 0.0f, 0.0f }, high[3] = { 0.0f, 0.0f, 0.0f };

			if (stuff != NULL && shape != NULL)
			{
				lrg_physics_shape_get_local_bounds (shape, low, high);
				self->heat_holds = lrg_weight_component_get_mass (self) * lrg_stuff_ask_or (stuff, "heat-capacity", 1000.0);
				/* W/(m2 K) into still air, as things of a condition3d have it */
				self->heat_airs = 10.0 * 2.0 * ((gdouble) (high[0] - low[0]) * (high[1] - low[1]) + (gdouble) (high[1] - low[1]) * (high[2] - low[2]) + (gdouble) (high[2] - low[2]) * (high[0] - low[0]));
				(void) lrg_dynamics_world_set_body_effusivity (physics, self->body, lrg_stuff_ask_or (stuff, "heat-effusivity", 0.0));
			}
			(void) lrg_dynamics_world_get_body_losses (physics, self->body, &rubbed, &struck);
			self->heat_seen = rubbed + struck;
		}
	}
	if (!(self->heat_share > 0.0) || !(self->heat_holds > 0.0) || physics == NULL || !lrg_dynamics_world_get_body_losses (physics, self->body, &rubbed, &struck))
		return;
	risen = self->heat_risen + self->heat_share * MAX (rubbed + struck - self->heat_seen, 0.0) / self->heat_holds;
	risen *= lrg_det_exp (-self->heat_airs * dt / self->heat_holds);
	self->heat_seen = MAX (rubbed + struck, self->heat_seen);
	if (risen == self->heat_risen)
		return;
	self->temperature += risen - self->heat_risen;
	/* whoever rubs on it asks its warmth anew where that makes a difference */
	if (floor (risen) != floor (self->heat_risen))
		self->touch_dirty = TRUE;
	self->heat_risen = risen;
}

/* with the steps of the physics, so that it is as warm at any frame rate */
static void
lrg_weight_component_fixed_update (LrgComponent *component,
                                   gfloat        delta)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (component);

	if (self->world != NULL)
		take_losses (self, delta);
}

/* once a frame: what it has been through since */
static void
lrg_weight_component_update (LrgComponent *component,
                             gfloat        delta)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (component);
	const WeightRules  *rules;

	if (self->world == NULL)
		return;
	rules = rules_of (self);
	if (self->asked != lrg_substance_parts_get_generation () && entity_of (self) != NULL && self->made_of != NULL && *self->made_of != '\0')
	{
		self->asked = lrg_substance_parts_get_generation ();
		_lrg_condition_component_take_part (entity_of (self));
	}
	if (rules->weight || rules->touching)
		_lrg_weight_component_follow (self, entity_of (self), self->seen);
}

static void
lrg_weight_component_world_entered (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (component);

	self->world = world;
	self->body = LRG_PHYSICS_NO_BODY;
	self->stale = self->weighed = FALSE;
	g_clear_object (&self->settings);
	_lrg_world3d_physics_add_client (world, G_OBJECT (self), LRG_PHYSICS_CLIENT_COLLIDER, &weight_client);
}

static void
lrg_weight_component_world_exited (LrgComponent *component,
                                   LrgWorld3D   *world)
{
	LrgWeightComponent *self = LRG_WEIGHT_COMPONENT (component);

	take_back_mass (self);
	forget_body (self, lrg_world3d_get_physics (world));
	_lrg_world3d_physics_remove_client (world, G_OBJECT (self));
	g_clear_object (&self->settings);
	self->world = NULL;
}

/* ==========================================================================
 * What else is made of it: cloth, pieces, what carries
 * ========================================================================== */

static LrgRigidBodyComponent *
typed (LrgWeightComponent *self)
{
	LrgEntity3D           *entity = entity_of (self);
	LrgRigidBodyComponent *body = entity != NULL ? (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT) : NULL;

	return body != NULL && lrg_rigid_body_component_get_mass_given (body) ? body : NULL;
}

LrgWeightComponent *
_lrg_weight_component_of (LrgEntity3D *entity)
{
	LrgWeightComponent *self = entity != NULL ? (LrgWeightComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_WEIGHT_COMPONENT) : NULL;

	if (self == NULL || !lrg_component_get_enabled (LRG_COMPONENT (self)) || !rules_of (self)->weight)
		return NULL;
	return lrg_weight_component_get_weight (self) != NULL && lrg_weight_get_n_parts (self->weight) > 0 ? self : NULL;
}

const WeightRules *
_lrg_weight_component_get_rules (LrgWeightComponent *self)
{
	return rules_of (self);
}

gdouble
_lrg_weight_component_get_area_mass (LrgWeightComponent *self)
{
	return self->area > 0.0 ? lrg_weight_component_get_mass (self) / self->area : 0.0;
}

gdouble
_lrg_weight_component_get_matter (LrgWeightComponent *self)
{
	LrgMass mass;
	LrgMass inside;
	gdouble sum = 0.0;
	guint   i;

	/* a mass that was typed in is what its pieces have together */
	if (typed (self) != NULL)
		return lrg_rigid_body_component_get_mass (typed (self));
	if (!lrg_weight_get_mass (self->weight, &mass))
		return 0.0;
	/* what is in it runs out when it breaks */
	for (i = 0; i < lrg_weight_get_n_parts (self->weight); i++)
		if (lrg_weight_get_filling (self->weight, i, &inside))
			sum += inside.mass;
	return (mass.mass - sum) * rules_of (self)->weight_scale;
}

/* ==========================================================================
 * Answers
 * ========================================================================== */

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
	return mass.mass * rules_of (self)->weight_scale;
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
		return g_strdup ("it has no colliders, no cloth and nothing drawn whose shape is known, so there is nothing to weigh\n");
	text = lrg_weight_to_text (self->weight);
	body = typed (self);
	if (!rules_of (self)->weight)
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
	g_clear_object (&self->settings);
	g_free (self->made_of);
	g_free (self->filling);
	g_free (self->save_id);
	g_clear_object (&self->breaking);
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
	component_class->update = lrg_weight_component_update;
	component_class->fixed_update = lrg_weight_component_fixed_update;
	component_class->world_entered = lrg_weight_component_world_entered;
	component_class->world_exited = lrg_weight_component_world_exited;

	/**
	 * LrgWeightComponent:made-of:
	 *
	 * Materials from the outside in: "oak", "steel 0.8 mm", "oak 0.6 mm,
	 * cardboard-honeycomb".  With ";" between, one list for each collider.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MADE_OF] = g_param_spec_string ("made-of", NULL, "Materials from the outside in", NULL, rw);
	/**
	 * LrgWeightComponent:filling:
	 *
	 * What is in the first collider, which then has to be hollow: a liquid or a
	 * material.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FILLING] = g_param_spec_string ("filling", NULL, "What is in it", NULL, rw);
	/**
	 * LrgWeightComponent:filling-level:
	 *
	 * How much of the room in it that fills, 0 to 1.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FILLING_LEVEL] = g_param_spec_double ("filling-level", NULL, "How full it is", 0.0, 1.0, 1.0, rw);
	/**
	 * LrgWeightComponent:filling-kind:
	 *
	 * Whether that is packed, liquid or loose.
	 *
	 * Since: 0.38
	 */
	properties[PROP_FILLING_KIND] =
		g_param_spec_enum ("filling-kind", NULL, "How that lies in it", LRG_TYPE_WEIGHT_FILLING, LRG_WEIGHT_FILLING_LIQUID, rw);
	/**
	 * LrgWeightComponent:wetness:
	 *
	 * Water in and on it, kg by kg of the dry thing.
	 *
	 * Since: 0.38
	 */
	properties[PROP_WETNESS] = g_param_spec_double ("wetness", NULL, "Water in it (kg/kg)", 0.0, 1000.0, 0.0, rw);
	/**
	 * LrgWeightComponent:lost:
	 *
	 * Thickness that is rusted, worn or burnt away all round, m.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LOST] = g_param_spec_double ("lost", NULL, "Thickness gone (m)", 0.0, 100.0, 0.0, rw);
	/**
	 * LrgWeightComponent:charred:
	 *
	 * Thickness below that which has turned to char, m.
	 *
	 * Since: 0.38
	 */
	properties[PROP_CHARRED] = g_param_spec_double ("charred", NULL, "Thickness charred (m)", 0.0, 100.0, 0.0, rw);
	/**
	 * LrgWeightComponent:load:
	 *
	 * What lies all over its surface, snow or mud, kg.
	 *
	 * Since: 0.38
	 */
	properties[PROP_LOAD] = g_param_spec_double ("load", NULL, "On its surface (kg)", 0.0, 1e9, 0.0, rw);
	/**
	 * LrgWeightComponent:temperature:
	 *
	 * Kelvin.  It counts for how it touches, not for what it weighs.
	 *
	 * Since: 0.38
	 */
	properties[PROP_TEMPERATURE] = g_param_spec_double ("temperature", NULL, "Temperature (K)", 1.0, 1e5, 293.15, rw);
	/**
	 * LrgWeightComponent:ice:
	 *
	 * 0 none, 1 ice all over it.
	 *
	 * Since: 0.38
	 */
	properties[PROP_ICE] = g_param_spec_double ("ice", NULL, "Ice on it", 0.0, 1.0, 0.0, rw);
	/**
	 * LrgWeightComponent:mass:
	 *
	 * What it weighs, kg.
	 *
	 * Since: 0.38
	 */
	properties[PROP_MASS] = g_param_spec_double ("mass", NULL, "Weighs (kg)", 0.0, G_MAXDOUBLE, 0.0, ro);
	/**
	 * LrgWeightComponent:explanation:
	 *
	 * lrg_weight_component_explain().
	 *
	 * Since: 0.38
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
	return _lrg_make_save_id (LRG_COMPONENT (saveable), "weight", &LRG_WEIGHT_COMPONENT (saveable)->save_id);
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
