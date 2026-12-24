/* lrg-camera-rig.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCameraRig: targets, damping, and running the rigs of an entity in
 * stage order on top of the pose it was authored with.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-camera-rig.h"
#include "lrg-camera-rig-private.h"
#include "lrg-physical-camera.h"
#include "../core/lrg-math3d.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-camera-component.h"

typedef struct
{
	gchar    *target;
	gfloat    offset[3];
	gfloat    damping;
	gfloat    weight;
	GWeakRef  entity;        /* the target found last */
	gboolean  warned;
} LrgCameraRigPrivate;

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE (LrgCameraRig, lrg_camera_rig, LRG_TYPE_COMPONENT)

enum
{
	PROP_0,
	PROP_TARGET,
	PROP_TARGET_X,
	PROP_TARGET_Y,
	PROP_TARGET_Z,
	PROP_DAMPING,
	PROP_WEIGHT,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

#define PRIV(self) ((LrgCameraRigPrivate *) lrg_camera_rig_get_instance_private (self))

GType
lrg_camera_rig_stage_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_CAMERA_RIG_STAGE_BODY, "LRG_CAMERA_RIG_STAGE_BODY", "body" },
			{ LRG_CAMERA_RIG_STAGE_AIM, "LRG_CAMERA_RIG_STAGE_AIM", "aim" },
			{ LRG_CAMERA_RIG_STAGE_LENS, "LRG_CAMERA_RIG_STAGE_LENS", "lens" },
			{ LRG_CAMERA_RIG_STAGE_NOISE, "LRG_CAMERA_RIG_STAGE_NOISE", "noise" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgCameraRigStage", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
set_target_name (LrgCameraRig *self,
                 const gchar  *target)
{
	LrgCameraRigPrivate *priv = PRIV (self);

	if (target != NULL && *target == '\0')
		target = NULL;
	if (g_strcmp0 (priv->target, target) == 0)
		return;
	g_free (priv->target);
	priv->target = g_strdup (target);
	priv->warned = FALSE;
	g_weak_ref_set (&priv->entity, NULL);
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_TARGET]);
}

static void
set_float (LrgCameraRig *self,
           gfloat       *slot,
           gfloat        value,
           guint         prop)
{
	if (!isfinite (value) || *slot == value)
		return;
	*slot = value;
	g_object_notify_by_pspec (G_OBJECT (self), properties[prop]);
}

static void
lrg_camera_rig_finalize (GObject *object)
{
	LrgCameraRigPrivate *priv = PRIV (LRG_CAMERA_RIG (object));

	g_clear_pointer (&priv->target, g_free);
	g_weak_ref_clear (&priv->entity);

	G_OBJECT_CLASS (lrg_camera_rig_parent_class)->finalize (object);
}

static void
lrg_camera_rig_get_property (GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
	LrgCameraRigPrivate *priv = PRIV (LRG_CAMERA_RIG (object));

	switch (prop_id)
	{
	case PROP_TARGET:
		g_value_set_string (value, priv->target);
		break;
	case PROP_TARGET_X:
	case PROP_TARGET_Y:
	case PROP_TARGET_Z:
		g_value_set_float (value, priv->offset[prop_id - PROP_TARGET_X]);
		break;
	case PROP_DAMPING:
		g_value_set_float (value, priv->damping);
		break;
	case PROP_WEIGHT:
		g_value_set_float (value, priv->weight);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
lrg_camera_rig_set_property (GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
	LrgCameraRig        *self = LRG_CAMERA_RIG (object);
	LrgCameraRigPrivate *priv = PRIV (self);

	switch (prop_id)
	{
	case PROP_TARGET:
		set_target_name (self, g_value_get_string (value));
		break;
	case PROP_TARGET_X:
	case PROP_TARGET_Y:
	case PROP_TARGET_Z:
		set_float (self, &priv->offset[prop_id - PROP_TARGET_X], g_value_get_float (value), prop_id);
		break;
	case PROP_DAMPING:
		lrg_camera_rig_set_damping (self, g_value_get_float (value));
		break;
	case PROP_WEIGHT:
		lrg_camera_rig_set_weight (self, g_value_get_float (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static gboolean
is_first_rig (LrgCameraRig *self,
              LrgEntity3D  *entity)
{
	g_autoptr(GPtrArray) rigs = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_CAMERA_RIG);
	guint                i;

	for (i = 0; i < rigs->len; i++)
	{
		LrgComponent *c = g_ptr_array_index (rigs, i);

		if (lrg_component_get_enabled (c))
			return c == LRG_COMPONENT (self);
	}
	return FALSE;
}

/* The first enabled rig of an entity runs them all, once. */
static void
lrg_camera_rig_late_update (LrgComponent *component,
                            gfloat        delta)
{
	LrgEntity3D *entity = lrg_component_get_entity (component);

	if (entity != NULL && is_first_rig (LRG_CAMERA_RIG (component), entity))
		lrg_camera_rig_update_entity (entity, delta);
}

static void
lrg_camera_rig_class_init (LrgCameraRigClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_camera_rig_finalize;
	object_class->get_property = lrg_camera_rig_get_property;
	object_class->set_property = lrg_camera_rig_set_property;
	LRG_COMPONENT_CLASS (klass)->late_update = lrg_camera_rig_late_update;

	/**
	 * LrgCameraRig:target:
	 *
	 * GUID or name of the entity the rig works on; unset for a point.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TARGET] =
		g_param_spec_string ("target", NULL, "GUID or name of the target entity", NULL, rw);

	/**
	 * LrgCameraRig:target-x:
	 *
	 * World X added to the target, or the point's X without a target.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TARGET_X] =
		g_param_spec_float ("target-x", NULL, "Target offset X", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, rw);

	/**
	 * LrgCameraRig:target-y:
	 *
	 * As #LrgCameraRig:target-x, for Y.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TARGET_Y] =
		g_param_spec_float ("target-y", NULL, "Target offset Y", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, rw);

	/**
	 * LrgCameraRig:target-z:
	 *
	 * As #LrgCameraRig:target-x, for Z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_TARGET_Z] =
		g_param_spec_float ("target-z", NULL, "Target offset Z", -G_MAXFLOAT, G_MAXFLOAT, 0.0f, rw);

	/**
	 * LrgCameraRig:damping:
	 *
	 * Time constant in seconds of the rig's lag, 0 for none.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DAMPING] =
		g_param_spec_float ("damping", NULL, "Lag in seconds", 0.0f, 60.0f, 0.0f, rw);

	/**
	 * LrgCameraRig:weight:
	 *
	 * How much of the rig's result is used, 0 .. 1.
	 *
	 * Since: 0.34
	 */
	properties[PROP_WEIGHT] =
		g_param_spec_float ("weight", NULL, "Blend of the rig", 0.0f, 1.0f, 1.0f, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_camera_rig_init (LrgCameraRig *self)
{
	LrgCameraRigPrivate *priv = PRIV (self);

	priv->weight = 1.0f;
	g_weak_ref_init (&priv->entity, NULL);
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

const gchar *
lrg_camera_rig_get_target (LrgCameraRig *self)
{
	g_return_val_if_fail (LRG_IS_CAMERA_RIG (self), NULL);

	return PRIV (self)->target;
}

void
lrg_camera_rig_set_target (LrgCameraRig *self,
                           const gchar  *target,
                           gfloat        x,
                           gfloat        y,
                           gfloat        z)
{
	LrgCameraRigPrivate *priv;

	g_return_if_fail (LRG_IS_CAMERA_RIG (self));

	priv = PRIV (self);
	g_object_freeze_notify (G_OBJECT (self));
	set_target_name (self, target);
	set_float (self, &priv->offset[0], x, PROP_TARGET_X);
	set_float (self, &priv->offset[1], y, PROP_TARGET_Y);
	set_float (self, &priv->offset[2], z, PROP_TARGET_Z);
	g_object_thaw_notify (G_OBJECT (self));
}

LrgEntity3D *
lrg_camera_rig_find_entity (LrgCameraRig *self,
                            const gchar  *name)
{
	LrgEntity3D *owner, *found;
	LrgWorld3D  *world;

	g_return_val_if_fail (LRG_IS_CAMERA_RIG (self), NULL);

	owner = lrg_component_get_entity (LRG_COMPONENT (self));
	world = (owner != NULL) ? lrg_entity3d_get_world (owner) : NULL;
	if (world == NULL || name == NULL || *name == '\0')
		return NULL;
	found = lrg_world3d_find_by_guid (world, name);
	return (found != NULL) ? found : lrg_world3d_find_by_name (world, name);
}

/* position, then rotation */
static GQuark
anchor_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-camera-rig-anchor");
	return quark;
}

static const gfloat *
rig_anchor (LrgCameraRig *self)
{
	LrgEntity3D *owner = lrg_component_get_entity (LRG_COMPONENT (self));

	return (owner != NULL) ? g_object_get_qdata (G_OBJECT (owner), anchor_quark ()) : NULL;
}

gboolean
lrg_camera_rig_get_target_position (LrgCameraRig *self,
                                    gfloat       *out)
{
	LrgCameraRigPrivate *priv;
	LrgEntity3D         *entity;
	LrgEntity3D         *owner;
	const gfloat        *anchor;
	gfloat               offset[3];
	guint                i;

	g_return_val_if_fail (LRG_IS_CAMERA_RIG (self), FALSE);
	g_return_val_if_fail (out != NULL, FALSE);

	priv = PRIV (self);
	anchor = rig_anchor (self);
	memcpy (offset, priv->offset, sizeof offset);
	if (anchor != NULL)
		lrg_math3d_quat_rotate_vector (anchor + 3, priv->offset, offset);
	if (priv->target == NULL)
	{
		for (i = 0; i < 3; i++)
			out[i] = (anchor != NULL) ? anchor[i] + offset[i] : offset[i];
		return TRUE;
	}

	/* The one found last, while it is still in our world */
	owner = lrg_component_get_entity (LRG_COMPONENT (self));
	entity = g_weak_ref_get (&priv->entity);
	if (entity != NULL)
	{
		g_object_unref (entity);   /* its world holds it for this call */
		if (owner == NULL || lrg_entity3d_get_world (entity) != lrg_entity3d_get_world (owner))
			entity = NULL;
	}
	if (entity == NULL)
	{
		entity = lrg_camera_rig_find_entity (self, priv->target);
		g_weak_ref_set (&priv->entity, entity);
	}
	if (entity == NULL)
	{
		if (!priv->warned)
			g_message ("%s: no entity '%s' to work on", G_OBJECT_TYPE_NAME (self), priv->target);
		priv->warned = TRUE;
		return FALSE;
	}
	lrg_entity3d_get_world_position (entity, out);
	for (i = 0; i < 3; i++)
		out[i] += offset[i];
	return TRUE;
}

gfloat
lrg_camera_rig_get_damping (LrgCameraRig *self)
{
	g_return_val_if_fail (LRG_IS_CAMERA_RIG (self), 0.0f);

	return PRIV (self)->damping;
}

void
lrg_camera_rig_set_damping (LrgCameraRig *self,
                            gfloat        seconds)
{
	g_return_if_fail (LRG_IS_CAMERA_RIG (self));

	set_float (self, &PRIV (self)->damping, CLAMP (seconds, 0.0f, 60.0f), PROP_DAMPING);
}

gfloat
lrg_camera_rig_get_damping_factor (LrgCameraRig *self,
                                   gfloat        delta)
{
	gfloat tau;

	g_return_val_if_fail (LRG_IS_CAMERA_RIG (self), 1.0f);

	tau = PRIV (self)->damping;
	if (tau <= 0.0f)
		return 1.0f;
	return -expm1f (-MAX (delta, 0.0f) / tau);
}

gfloat
lrg_camera_rig_get_weight (LrgCameraRig *self)
{
	g_return_val_if_fail (LRG_IS_CAMERA_RIG (self), 0.0f);

	return PRIV (self)->weight;
}

void
lrg_camera_rig_set_weight (LrgCameraRig *self,
                           gfloat        weight)
{
	g_return_if_fail (LRG_IS_CAMERA_RIG (self));

	set_float (self, &PRIV (self)->weight, CLAMP (weight, 0.0f, 1.0f), PROP_WEIGHT);
}

void
lrg_camera_rig_reset (LrgCameraRig *self)
{
	LrgCameraRigClass *klass;

	g_return_if_fail (LRG_IS_CAMERA_RIG (self));

	klass = LRG_CAMERA_RIG_GET_CLASS (self);
	if (klass->reset != NULL)
		klass->reset (self);
}

void
lrg_camera_rig_solve_aim (const gfloat *direction,
                          gfloat        view_x,
                          gfloat        view_y,
                          gfloat       *out_yaw,
                          gfloat       *out_pitch)
{
	gfloat len, dy, reach, pitch, depth;

	g_return_if_fail (direction != NULL);
	g_return_if_fail (out_yaw != NULL && out_pitch != NULL);

	len = sqrtf (direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	if (!(len > 0.0f))
	{
		*out_yaw = *out_pitch = 0.0f;
		return;
	}

	/* The ray (view_x, view_y, -1), unit length, pitched about X so its
	 * height matches the direction's, then turned about Y onto it. */
	dy = direction[1] / len * sqrtf (view_x * view_x + view_y * view_y + 1.0f);
	reach = sqrtf (view_y * view_y + 1.0f);
	pitch = asinf (CLAMP (dy / reach, -1.0f, 1.0f)) - atan2f (view_y, 1.0f);
	depth = cosf (pitch) - view_y * sinf (pitch);
	*out_pitch = pitch;
	*out_yaw = atan2f (-direction[0], -direction[2]) - atan2f (-view_x, depth);
}

/* ==========================================================================
 * Running the rigs of an entity
 * ========================================================================== */

/* What an entity was authored with and what its rigs made of it, so a pose
 * nobody touched since goes back to the authored one. */
typedef struct
{
	gboolean valid;
	gfloat   base_position[3];   /* local */
	gfloat   base_rotation[4];
	gfloat   last_position[3];
	gfloat   last_rotation[4];
	gfloat   base_focal, last_focal;
	gfloat   base_focus, last_focus;
} Authored;

static GQuark
authored_quark (void)
{
	static GQuark quark = 0;

	if (quark == 0)
		quark = g_quark_from_static_string ("lrg-camera-rig-authored");
	return quark;
}

/*
 * Reads the authored pose: what the rigs wrote last is replaced by what
 * was there before, channel by channel, because a sequence may key only
 * some of them (and copies the others back from the entity).
 */
static void
read_authored (LrgEntity3D *entity,
               Authored    *a,
               gfloat       focal,
               gfloat       focus)
{
	gfloat p[3], q[4];
	guint  i;

	lrg_entity3d_get_position (entity, p);
	lrg_entity3d_get_rotation (entity, q);
	if (!a->valid)
	{
		memcpy (a->base_position, p, sizeof p);
		memcpy (a->base_rotation, q, sizeof q);
		a->base_focal = focal;
		a->base_focus = focus;
		a->valid = TRUE;
		return;
	}

	for (i = 0; i < 3; i++)
	{
		if (p[i] != a->last_position[i])
			a->base_position[i] = p[i];
	}
	if (memcmp (q, a->last_rotation, sizeof q) != 0)
	{
		gfloat   now[3], last[3], base[3];
		gboolean partial = FALSE;

		lrg_entity3d_get_rotation_euler (entity, now);
		lrg_math3d_quat_to_euler (a->last_rotation, last);
		lrg_math3d_quat_to_euler (a->base_rotation, base);
		for (i = 0; i < 3; i++)
		{
			if (now[i] == last[i])
			{
				now[i] = base[i];
				partial = TRUE;
			}
		}
		if (partial)
			lrg_math3d_euler_to_quat (now, a->base_rotation);
		else
			memcpy (a->base_rotation, q, sizeof q);
	}
	if (focal != a->last_focal)
		a->base_focal = focal;
	if (focus != a->last_focus)
		a->base_focus = focus;
}

static gint
compare_stage (gconstpointer a,
               gconstpointer b)
{
	LrgCameraRig *ra = *(LrgCameraRig * const *) a;
	LrgCameraRig *rb = *(LrgCameraRig * const *) b;

	return (gint) LRG_CAMERA_RIG_GET_CLASS (ra)->stage - (gint) LRG_CAMERA_RIG_GET_CLASS (rb)->stage;
}

/* pose = blend of before and pose */
static void
blend_pose (const LrgCameraRigPose *before,
            LrgCameraRigPose       *pose,
            gfloat                  w)
{
	guint i;

	for (i = 0; i < 3; i++)
		pose->position[i] = before->position[i] + (pose->position[i] - before->position[i]) * w;
	lrg_math3d_quat_slerp (before->rotation, pose->rotation, w, pose->rotation);
	pose->focal_length = before->focal_length * powf (pose->focal_length / before->focal_length, w);
	pose->focus_distance = 1.0f / ((1.0f - w) / before->focus_distance + w / pose->focus_distance);
}

void
lrg_camera_rig_update_entity (LrgEntity3D *entity,
                              gfloat       delta)
{
	g_autoptr(GPtrArray)  rigs = NULL;
	LrgCameraComponent   *camera;
	LrgPhysicalCamera    *lens;
	Authored             *authored;
	LrgCameraRigPose      pose;
	gfloat                focal, focus = 10.0f, given_focal, given_focus;
	guint                 i;

	g_return_if_fail (LRG_IS_ENTITY3D (entity));

	rigs = lrg_entity3d_get_components_of_type (entity, LRG_TYPE_CAMERA_RIG);
	if (rigs->len == 0)
		return;
	/* g_ptr_array_sort() is stable: rigs of one stage keep their order */
	g_ptr_array_sort (rigs, compare_stage);

	memset (&pose, 0, sizeof pose);
	camera = (LrgCameraComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_CAMERA_COMPONENT);
	lens = lrg_physical_camera_from_entity (entity);
	if (camera != NULL)
		g_object_get (camera, "aspect", &pose.aspect, NULL);
	if (lens != NULL)
	{
		gfloat aspect = 0.0f, w = 36.0f, h = 24.0f, squeeze = 1.0f;

		g_object_get (lens, "aspect", &aspect, "squeeze", &squeeze, NULL);
		if (aspect > 0.0f)
			pose.aspect = aspect;
		lrg_physical_camera_get_sensor_size (lens, &w, &h);
		if (!(pose.aspect > 0.0f))
			pose.aspect = w * squeeze / h;
		pose.picture_height = lrg_physical_camera_get_picture_height (lens, pose.aspect);
		focal = lrg_physical_camera_get_focal_length (lens);
		focus = lrg_physical_camera_get_focus_distance (lens);
	}
	else
	{
		gfloat fov = (camera != NULL) ? lrg_camera_component_get_fov (camera) : 60.0f;

		pose.picture_height = 24.0f;
		focal = 12.0f / tanf (fov * (gfloat) G_PI / 360.0f);
	}
	if (!(pose.aspect > 0.0f))
		pose.aspect = 16.0f / 9.0f;

	/* --- From the authored pose ----------------------------------------- */
	authored = g_object_get_qdata (G_OBJECT (entity), authored_quark ());
	if (authored == NULL)
	{
		authored = g_new0 (Authored, 1);
		g_object_set_qdata_full (G_OBJECT (entity), authored_quark (), authored, g_free);
	}
	read_authored (entity, authored, focal, focus);
	lrg_entity3d_set_position (entity, authored->base_position);
	lrg_entity3d_set_rotation (entity, authored->base_rotation);
	lrg_entity3d_get_world_position (entity, pose.position);
	lrg_entity3d_get_world_rotation (entity, pose.rotation);
	pose.focal_length = given_focal = authored->base_focal;
	pose.focus_distance = given_focus = authored->base_focus;

	/* --- The rigs --------------------------------------------------------- */
	for (i = 0; i < rigs->len; i++)
	{
		LrgCameraRig           *rig = g_ptr_array_index (rigs, i);
		LrgCameraRigClass      *klass = LRG_CAMERA_RIG_GET_CLASS (rig);
		const LrgCameraRigPose  before = pose;
		gfloat                  weight = PRIV (rig)->weight;

		if (klass->apply == NULL || !lrg_component_get_enabled (LRG_COMPONENT (rig)))
			continue;
		/* At weight 0 it still runs, so its damping is settled when it
		 * is faded in */
		klass->apply (rig, entity, &pose, delta);
		pose.focal_length = MAX (pose.focal_length, 1.0f);
		pose.focus_distance = MAX (pose.focus_distance, 0.01f);
		if (weight <= 0.0f)
			pose = before;
		else if (weight < 1.0f)
			blend_pose (&before, &pose, weight);
	}

	/* --- Write it back ---------------------------------------------------- */
	lrg_entity3d_set_world_position (entity, pose.position);
	lrg_entity3d_set_world_rotation (entity, pose.rotation);
	lrg_entity3d_get_position (entity, authored->last_position);
	lrg_entity3d_get_rotation (entity, authored->last_rotation);
	if (lens != NULL)
	{
		lrg_physical_camera_set_focal_length (lens, pose.focal_length);
		lrg_physical_camera_set_focus_distance (lens, pose.focus_distance);
		authored->last_focal = lrg_physical_camera_get_focal_length (lens);
		authored->last_focus = lrg_physical_camera_get_focus_distance (lens);
	}
	else
	{
		authored->last_focal = focal;
		authored->last_focus = given_focus;
		if (camera != NULL && (pose.focal_length != given_focal || focal != given_focal))
		{
			gfloat fov;

			lrg_camera_component_set_fov (camera, 2.0f * atanf (12.0f / pose.focal_length) * 180.0f / (gfloat) G_PI);
			fov = lrg_camera_component_get_fov (camera);
			authored->last_focal = 12.0f / tanf (fov * (gfloat) G_PI / 360.0f);
		}
	}
	if (camera != NULL)
		lrg_camera_component_sync (camera);
}

/* ==========================================================================
 * Lending a camera to a cutscene
 * ========================================================================== */

gpointer
_lrg_camera_rig_dup_authored (LrgEntity3D *entity)
{
	const Authored *a = g_object_get_qdata (G_OBJECT (entity), authored_quark ());

	return (a != NULL && a->valid) ? g_memdup2 (a, sizeof *a) : NULL;
}

void
_lrg_camera_rig_set_authored (LrgEntity3D   *entity,
                              gconstpointer  authored)
{
	g_object_set_qdata_full (G_OBJECT (entity), authored_quark (),
	                         authored != NULL ? g_memdup2 (authored, sizeof (Authored)) : NULL, g_free);
}

void
_lrg_camera_rig_set_anchor (LrgEntity3D  *entity,
                            const gfloat *position,
                            const gfloat *rotation)
{
	gfloat *anchor = NULL;

	if (position != NULL && rotation != NULL)
	{
		anchor = g_new (gfloat, 7);
		memcpy (anchor, position, 3 * sizeof (gfloat));
		memcpy (anchor + 3, rotation, 4 * sizeof (gfloat));
	}
	g_object_set_qdata_full (G_OBJECT (entity), anchor_quark (), anchor, g_free);
}

gfloat
_lrg_camera_rig_get_anchor_yaw (LrgCameraRig *rig)
{
	static const gfloat  ahead[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat        *anchor = rig_anchor (rig);
	gfloat               d[3];

	if (anchor == NULL)
		return 0.0f;
	lrg_math3d_quat_rotate_vector (anchor + 3, ahead, d);
	return atan2f (d[0], d[2]);
}

gboolean
_lrg_camera_rig_unapply (LrgEntity3D *entity)
{
	const Authored    *a = g_object_get_qdata (G_OBJECT (entity), authored_quark ());
	LrgPhysicalCamera *lens;
	gfloat             p[3], q[4];

	if (a == NULL || !a->valid)
		return FALSE;
	lrg_entity3d_get_position (entity, p);
	lrg_entity3d_get_rotation (entity, q);
	if (memcmp (p, a->last_position, sizeof p) == 0)
		lrg_entity3d_set_position (entity, a->base_position);
	if (memcmp (q, a->last_rotation, sizeof q) == 0)
		lrg_entity3d_set_rotation (entity, a->base_rotation);
	lens = lrg_physical_camera_from_entity (entity);
	if (lens != NULL)
	{
		if (lrg_physical_camera_get_focal_length (lens) == a->last_focal)
			lrg_physical_camera_set_focal_length (lens, a->base_focal);
		if (lrg_physical_camera_get_focus_distance (lens) == a->last_focus)
			lrg_physical_camera_set_focus_distance (lens, a->base_focus);
	}
	return TRUE;
}
