/* lrg-ragdoll-component.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Puts an LrgRagdoll into the physics of its world and the bones back into the model.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ragdoll-component.h"
#include "lrg-rigid-body-component.h"
#include "lrg-skinned-model-component.h"
#include "../lrg-entity3d.h"
#include "../lrg-world3d.h"
#include "../../animation/lrg-gltf-animation.h"
#include "../../lrg-log.h"
#include "../../substance/lrg-handling.h"
#include "../../substance/lrg-weight-settings-private.h"

struct _LrgRagdollComponent
{
	LrgComponent       parent_instance;

	gchar             *asset_path;
	gchar             *skeleton_path;
	gdouble            body_mass;
	gdouble            female;
	gboolean           limp;

	LrgRagdoll        *ragdoll;
	LrgWeightSettings *settings;      /* what counts for this thing */
	guint64            said;
	gboolean           weighs;        /* @ragdoll was made with weight on */
	gdouble            scale;
	gboolean           failed;        /* until something is changed */
	LrgComponent      *upright;       /* the body it has while it stands, switched off */
};

G_DEFINE_FINAL_TYPE (LrgRagdollComponent, lrg_ragdoll_component, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_ASSET_PATH,
	PROP_SKELETON_PATH,
	PROP_BODY_MASS,
	PROP_FEMALE,
	PROP_LIMP,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
stand_up (LrgRagdollComponent *self)
{
	if (self->ragdoll != NULL && lrg_ragdoll_get_world (self->ragdoll) != NULL)
		lrg_ragdoll_remove_from_world (self->ragdoll);
	g_clear_object (&self->ragdoll);
	if (self->upright != NULL && lrg_component_get_entity (self->upright) == lrg_component_get_entity (LRG_COMPONENT (self)))
		lrg_component_set_enabled (self->upright, TRUE);
	g_clear_object (&self->upright);
}

static LrgSkeleton *
find_skeleton (LrgRagdollComponent  *self,
               LrgEntity3D          *entity,
               GError              **error)
{
	LrgSkinnedModelComponent *model = (LrgSkinnedModelComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_SKINNED_MODEL_COMPONENT);
	const gchar              *path = self->skeleton_path;
	LrgSkeleton              *skeleton;

	if (model != NULL && lrg_skinned_model_component_get_skeleton (model) != NULL)
		return g_object_ref (lrg_skinned_model_component_get_skeleton (model));
	if (path == NULL && model != NULL)
		path = lrg_skinned_model_component_get_model_path (model);
	if (path == NULL)
	{
		g_set_error_literal (error, LRG_RAGDOLL_ERROR, LRG_RAGDOLL_ERROR_STATE, "there is no skeleton: give it a skinned-model or a skeleton-path");
		return NULL;
	}
	skeleton = lrg_gltf_load_skeleton (path, 0, error);
	if (skeleton != NULL && model != NULL)
		lrg_skinned_model_component_set_skeleton (model, skeleton);
	return skeleton;
}

static gboolean
fall (LrgRagdollComponent  *self,
      LrgEntity3D          *entity,
      LrgDynamicsWorld     *physics,
      GError              **error)
{
	g_autoptr(LrgSkeleton)     skeleton = find_skeleton (self, entity, error);
	g_autoptr(LrgPhysicsAsset) asset = NULL;
	g_autoptr(LrgRagdoll)      ragdoll = NULL;
	LrgRigidBodyComponent     *body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	LrgBonePose                root;
	gfloat                     p[3];
	gfloat                     q[4];
	gfloat                     v[3];

	if (skeleton == NULL)
		return FALSE;
	asset = self->asset_path != NULL ? lrg_physics_asset_new_from_file (self->asset_path, error)
	                                 : lrg_physics_asset_new_from_skeleton (skeleton, (gfloat) self->body_mass, 0.25f);
	if (asset == NULL)
		return FALSE;
	if (self->weighs && !lrg_physics_asset_set_person_mass (asset, self->body_mass * self->scale, self->female))
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "entity '%s': the names of its bones do not tell which part of a body they are; the masses of the asset stay",
		             lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "?");
	ragdoll = lrg_ragdoll_new (asset, skeleton, error);
	if (ragdoll == NULL)
		return FALSE;
	lrg_entity3d_get_world_position (entity, p);
	lrg_entity3d_get_world_rotation (entity, q);
	lrg_bone_pose_set_identity (&root);
	root.position_x = p[0];
	root.position_y = p[1];
	root.position_z = p[2];
	root.rotation_x = q[0];
	root.rotation_y = q[1];
	root.rotation_z = q[2];
	root.rotation_w = q[3];
	lrg_ragdoll_set_root_transform (ragdoll, &root);
	if (!lrg_ragdoll_add_to_world (ragdoll, physics, error))
		return FALSE;
	/* one that walked falls on in that direction */
	if (body != NULL && lrg_rigid_body_component_get_body_id (body) != LRG_PHYSICS_NO_BODY)
	{
		lrg_rigid_body_component_get_linear_velocity (body, v);
		lrg_ragdoll_set_linear_velocity (ragdoll, v);
		/* the capsule it walked about in would lie in the middle of it */
		self->upright = g_object_ref (LRG_COMPONENT (body));
		lrg_component_set_enabled (self->upright, FALSE);
	}
	self->ragdoll = g_steal_pointer (&ragdoll);
	return TRUE;
}

static void
lrg_ragdoll_component_fixed_update (LrgComponent *component,
                                    gfloat        dt)
{
	LrgRagdollComponent *self = LRG_RAGDOLL_COMPONENT (component);
	LrgEntity3D         *entity = lrg_component_get_entity (component);
	LrgWorld3D          *world = lrg_component_get_world3d (component);
	g_autoptr(GError)    error = NULL;
	guint64              said;

	(void) dt;
	if (entity == NULL || world == NULL)
		return;
	if (!self->limp || !lrg_component_get_enabled (component))
	{
		stand_up (self);
		return;
	}
	said = _lrg_weight_settings_get_said (world);
	if (self->settings == NULL || said != self->said)
	{
		const WeightRules *rules;

		g_clear_object (&self->settings);
		self->settings = _lrg_weight_settings_new_for (world, entity);
		self->said = said;
		rules = _lrg_weight_settings_get_rules (self->settings);
		if (rules->weight != self->weighs || (rules->weight && rules->weight_scale != self->scale))
		{
			/* a body that lies there goes on lying: only its next fall is another */
			self->weighs = rules->weight;
			self->scale = rules->weight_scale;
		}
	}
	if (self->ragdoll != NULL)
	{
		lrg_ragdoll_write_pose (self->ragdoll);
		return;
	}
	if (self->failed || lrg_world3d_get_physics (world) == NULL)
		return;
	if (!fall (self, entity, lrg_world3d_get_physics (world), &error))
	{
		self->failed = TRUE;
		lrg_warning (LRG_LOG_DOMAIN_WORLD3D, "entity '%s': ragdoll3d: %s", lrg_entity3d_get_name (entity) != NULL ? lrg_entity3d_get_name (entity) : "?",
		             error != NULL ? error->message : "?");
	}
}

static void
lrg_ragdoll_component_world_exited (LrgComponent *component,
                                    LrgWorld3D   *world)
{
	LrgRagdollComponent *self = LRG_RAGDOLL_COMPONENT (component);

	(void) world;
	stand_up (self);
	g_clear_object (&self->settings);
}

LrgRagdoll *
lrg_ragdoll_component_get_ragdoll (LrgRagdollComponent *self)
{
	g_return_val_if_fail (LRG_IS_RAGDOLL_COMPONENT (self), NULL);
	return self->ragdoll;
}

static void
lrg_ragdoll_component_get_property (GObject    *object,
                                    guint       prop_id,
                                    GValue     *value,
                                    GParamSpec *pspec)
{
	LrgRagdollComponent *self = LRG_RAGDOLL_COMPONENT (object);

	switch (prop_id)
	{
	case PROP_ASSET_PATH:
		g_value_set_string (value, self->asset_path);
		break;
	case PROP_SKELETON_PATH:
		g_value_set_string (value, self->skeleton_path);
		break;
	case PROP_BODY_MASS:
		g_value_set_double (value, self->body_mass);
		break;
	case PROP_FEMALE:
		g_value_set_double (value, self->female);
		break;
	case PROP_LIMP:
		g_value_set_boolean (value, self->limp);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ragdoll_component_set_property (GObject      *object,
                                    guint         prop_id,
                                    const GValue *value,
                                    GParamSpec   *pspec)
{
	LrgRagdollComponent *self = LRG_RAGDOLL_COMPONENT (object);

	self->failed = FALSE;
	switch (prop_id)
	{
	case PROP_ASSET_PATH:
		if (g_set_str (&self->asset_path, g_value_get_string (value)))
			stand_up (self);
		break;
	case PROP_SKELETON_PATH:
		if (g_set_str (&self->skeleton_path, g_value_get_string (value)))
			stand_up (self);
		break;
	case PROP_BODY_MASS:
		self->body_mass = g_value_get_double (value);
		break;
	case PROP_FEMALE:
		self->female = g_value_get_double (value);
		break;
	case PROP_LIMP:
		self->limp = g_value_get_boolean (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_ragdoll_component_dispose (GObject *object)
{
	LrgRagdollComponent *self = LRG_RAGDOLL_COMPONENT (object);

	stand_up (self);
	g_clear_object (&self->settings);
	G_OBJECT_CLASS (lrg_ragdoll_component_parent_class)->dispose (object);
}

static void
lrg_ragdoll_component_finalize (GObject *object)
{
	LrgRagdollComponent *self = LRG_RAGDOLL_COMPONENT (object);

	g_free (self->asset_path);
	g_free (self->skeleton_path);
	G_OBJECT_CLASS (lrg_ragdoll_component_parent_class)->finalize (object);
}

static void
lrg_ragdoll_component_class_init (LrgRagdollComponentClass *klass)
{
	GObjectClass     *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS;

	object_class->dispose = lrg_ragdoll_component_dispose;
	object_class->finalize = lrg_ragdoll_component_finalize;
	object_class->get_property = lrg_ragdoll_component_get_property;
	object_class->set_property = lrg_ragdoll_component_set_property;
	LRG_COMPONENT_CLASS (klass)->fixed_update = lrg_ragdoll_component_fixed_update;
	LRG_COMPONENT_CLASS (klass)->world_exited = lrg_ragdoll_component_world_exited;

	/**
	 * LrgRagdollComponent:asset-path:
	 *
	 * A physics asset: shapes, joints and masses by bone.  Without one there is a
	 * capsule for each bone.
	 *
	 * Since: 0.36
	 */
	properties[PROP_ASSET_PATH] = g_param_spec_string ("asset-path", NULL, "Physics asset", NULL, rw);
	/**
	 * LrgRagdollComponent:skeleton-path:
	 *
	 * A glTF file with its skeleton, where no skinned model beside it has one.
	 *
	 * Since: 0.36
	 */
	properties[PROP_SKELETON_PATH] = g_param_spec_string ("skeleton-path", NULL, "glTF file with the skeleton", NULL, rw);
	/**
	 * LrgRagdollComponent:body-mass:
	 *
	 * What the whole person weighs, kg.  An asset has masses of its own, which count
	 * while weight is off.
	 *
	 * Since: 0.36
	 */
	properties[PROP_BODY_MASS] = g_param_spec_double ("body-mass", NULL, "The person weighs (kg)", 0.001, 1e6, 75.0, rw);
	/**
	 * LrgRagdollComponent:female:
	 *
	 * 0 for the shares of a man, 1 for those of a woman, or in between.
	 *
	 * Since: 0.36
	 */
	properties[PROP_FEMALE] = g_param_spec_double ("female", NULL, "Shares of a man (0) or a woman (1)", 0.0, 1.0, 0.5, rw);
	/**
	 * LrgRagdollComponent:limp:
	 *
	 * Whether it falls.
	 *
	 * Since: 0.36
	 */
	properties[PROP_LIMP] = g_param_spec_boolean ("limp", NULL, "Falls", TRUE, rw);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_ragdoll_component_init (LrgRagdollComponent *self)
{
	self->body_mass = 75.0;
	self->female = 0.5;
	self->limp = TRUE;
	self->scale = 1.0;
}

LrgRagdollComponent *
lrg_ragdoll_component_new (void)
{
	return g_object_new (LRG_TYPE_RAGDOLL_COMPONENT, NULL);
}
