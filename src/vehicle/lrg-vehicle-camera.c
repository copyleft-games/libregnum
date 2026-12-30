/* lrg-vehicle-camera.c
 *
 * Copyright 2025 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "lrg-vehicle-camera.h"
#include "../physics/lrg-dynamics.h"
#include "../world3d/lrg-world3d.h"
#include "../world3d/components/lrg-rigid-body-component.h"

/* Default values */
#define DEFAULT_FOLLOW_DISTANCE     8.0f
#define DEFAULT_FOLLOW_HEIGHT       3.0f
#define DEFAULT_SMOOTHING           0.8f
#define DEFAULT_LOOK_AHEAD_DISTANCE 5.0f
#define DEFAULT_FREE_DISTANCE       12.0f
#define DEFAULT_FREE_PITCH          0.3f /* radians */

typedef struct _LrgVehicleCameraPrivate
{
    /* Target vehicle */
    LrgVehicle *vehicle;
    LrgEntity3D *entity;            /* weak; with a motor-vehicle3d */
    gfloat   heading;               /* it films the entity along this */
    gfloat   height;                /* of the entity, without its bumps */
    gboolean settled;               /* both are known */
    gboolean cockpit_set;

    /* Camera mode */
    LrgVehicleCameraMode mode;

    /* Follow mode settings */
    gfloat follow_distance;
    gfloat follow_height;

    /* Smoothing */
    gfloat smoothing;

    /* Look-ahead */
    gboolean look_ahead;
    gfloat look_ahead_distance;

    /* Fixed camera offsets */
    gfloat hood_offset_x;
    gfloat hood_offset_y;
    gfloat hood_offset_z;
    gfloat cockpit_offset_x;
    gfloat cockpit_offset_y;
    gfloat cockpit_offset_z;

    /* Free camera state */
    gfloat free_yaw;
    gfloat free_pitch;
    gfloat free_distance;

    /* Current smoothed position */
    gfloat current_x;
    gfloat current_y;
    gfloat current_z;
} LrgVehicleCameraPrivate;

G_DEFINE_TYPE_WITH_PRIVATE (LrgVehicleCamera, lrg_vehicle_camera, LRG_TYPE_CAMERA3D)

enum
{
    PROP_0,
    PROP_VEHICLE,
    PROP_MODE,
    PROP_FOLLOW_DISTANCE,
    PROP_FOLLOW_HEIGHT,
    PROP_SMOOTHING,
    PROP_LOOK_AHEAD,
    PROP_LOOK_AHEAD_DISTANCE,
    PROP_ENTITY,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

/* Forward declaration */
static void lrg_vehicle_camera_real_update (LrgVehicleCamera *self, gfloat delta);

static void
lrg_vehicle_camera_dispose (GObject *object)
{
    LrgVehicleCamera *self;
    LrgVehicleCameraPrivate *priv;

    self = LRG_VEHICLE_CAMERA (object);
    priv = lrg_vehicle_camera_get_instance_private (self);

    g_clear_object (&priv->vehicle);
    g_clear_weak_pointer (&priv->entity);

    G_OBJECT_CLASS (lrg_vehicle_camera_parent_class)->dispose (object);
}

static void
lrg_vehicle_camera_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    LrgVehicleCamera *self;
    LrgVehicleCameraPrivate *priv;

    self = LRG_VEHICLE_CAMERA (object);
    priv = lrg_vehicle_camera_get_instance_private (self);

    switch (prop_id)
    {
    case PROP_VEHICLE:
        g_value_set_object (value, priv->vehicle);
        break;

    case PROP_MODE:
        g_value_set_int (value, priv->mode);
        break;

    case PROP_FOLLOW_DISTANCE:
        g_value_set_float (value, priv->follow_distance);
        break;

    case PROP_FOLLOW_HEIGHT:
        g_value_set_float (value, priv->follow_height);
        break;

    case PROP_SMOOTHING:
        g_value_set_float (value, priv->smoothing);
        break;

    case PROP_LOOK_AHEAD:
        g_value_set_boolean (value, priv->look_ahead);
        break;

    case PROP_LOOK_AHEAD_DISTANCE:
        g_value_set_float (value, priv->look_ahead_distance);
        break;

    case PROP_ENTITY:
        g_value_set_object (value, priv->entity);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_vehicle_camera_set_property (GObject      *object,
                                 guint         prop_id,
                                 const GValue *value,
                                 GParamSpec   *pspec)
{
    LrgVehicleCamera *self;
    LrgVehicleCameraPrivate *priv;

    self = LRG_VEHICLE_CAMERA (object);
    priv = lrg_vehicle_camera_get_instance_private (self);

    switch (prop_id)
    {
    case PROP_VEHICLE:
        lrg_vehicle_camera_set_vehicle (self, g_value_get_object (value));
        break;

    case PROP_MODE:
        lrg_vehicle_camera_set_mode (self, g_value_get_int (value));
        break;

    case PROP_FOLLOW_DISTANCE:
        priv->follow_distance = g_value_get_float (value);
        break;

    case PROP_FOLLOW_HEIGHT:
        priv->follow_height = g_value_get_float (value);
        break;

    case PROP_SMOOTHING:
        priv->smoothing = g_value_get_float (value);
        break;

    case PROP_LOOK_AHEAD:
        priv->look_ahead = g_value_get_boolean (value);
        break;

    case PROP_LOOK_AHEAD_DISTANCE:
        priv->look_ahead_distance = g_value_get_float (value);
        break;

    case PROP_ENTITY:
        lrg_vehicle_camera_set_entity (self, g_value_get_object (value));
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
    }
}

static void
lrg_vehicle_camera_class_init (LrgVehicleCameraClass *klass)
{
    GObjectClass *object_class;

    object_class = G_OBJECT_CLASS (klass);

    object_class->dispose = lrg_vehicle_camera_dispose;
    object_class->get_property = lrg_vehicle_camera_get_property;
    object_class->set_property = lrg_vehicle_camera_set_property;

    klass->update_camera = lrg_vehicle_camera_real_update;

    properties[PROP_VEHICLE] =
        g_param_spec_object ("vehicle",
                             "Vehicle",
                             "Vehicle to follow",
                             LRG_TYPE_VEHICLE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS |
                             G_PARAM_EXPLICIT_NOTIFY);

    properties[PROP_MODE] =
        g_param_spec_int ("mode",
                          "Mode",
                          "Camera mode",
                          LRG_VEHICLE_CAMERA_FOLLOW, LRG_VEHICLE_CAMERA_FREE,
                          LRG_VEHICLE_CAMERA_FOLLOW,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_FOLLOW_DISTANCE] =
        g_param_spec_float ("follow-distance",
                            "Follow Distance",
                            "Distance behind vehicle in follow mode",
                            1.0f, 100.0f, DEFAULT_FOLLOW_DISTANCE,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_FOLLOW_HEIGHT] =
        g_param_spec_float ("follow-height",
                            "Follow Height",
                            "Height above vehicle in follow mode",
                            0.0f, 50.0f, DEFAULT_FOLLOW_HEIGHT,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_SMOOTHING] =
        g_param_spec_float ("smoothing",
                            "Smoothing",
                            "Camera movement smoothing (0=instant, 1=max)",
                            0.0f, 1.0f, DEFAULT_SMOOTHING,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_LOOK_AHEAD] =
        g_param_spec_boolean ("look-ahead",
                              "Look Ahead",
                              "Whether camera looks ahead based on speed",
                              TRUE,
                              G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    properties[PROP_LOOK_AHEAD_DISTANCE] =
        g_param_spec_float ("look-ahead-distance",
                            "Look Ahead Distance",
                            "Maximum look-ahead distance at full speed",
                            0.0f, 50.0f, DEFAULT_LOOK_AHEAD_DISTANCE,
                            G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    /**
     * LrgVehicleCamera:entity:
     *
     * The entity of a `motor-vehicle3d` to film.
     *
     * Since: 0.46
     */
    properties[PROP_ENTITY] =
        g_param_spec_object ("entity", NULL, "Entity with the vehicle to film",
                             LRG_TYPE_ENTITY3D,
                             G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_vehicle_camera_init (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->vehicle = NULL;
    priv->mode = LRG_VEHICLE_CAMERA_FOLLOW;

    priv->follow_distance = DEFAULT_FOLLOW_DISTANCE;
    priv->follow_height = DEFAULT_FOLLOW_HEIGHT;

    priv->smoothing = DEFAULT_SMOOTHING;

    priv->look_ahead = TRUE;
    priv->look_ahead_distance = DEFAULT_LOOK_AHEAD_DISTANCE;

    /* Default hood offset: front of car, hood level */
    priv->hood_offset_x = 0.0f;
    priv->hood_offset_y = 1.2f;
    priv->hood_offset_z = 1.5f;

    /* Default cockpit offset: driver's seat */
    priv->cockpit_offset_x = -0.3f;
    priv->cockpit_offset_y = 1.0f;
    priv->cockpit_offset_z = 0.5f;

    /* Free camera initial state */
    priv->free_yaw = 0.0f;
    priv->free_pitch = DEFAULT_FREE_PITCH;
    priv->free_distance = DEFAULT_FREE_DISTANCE;

    /* Current position */
    priv->current_x = 0.0f;
    priv->current_y = 10.0f;
    priv->current_z = 10.0f;
}

/*
 * smooth_lerp:
 *
 * Smooth interpolation with delta time compensation.
 */
static gfloat
smooth_lerp (gfloat current,
             gfloat target,
             gfloat smoothing,
             gfloat delta)
{
    gfloat rate;

    if (smoothing <= 0.0f)
        return target;

    rate = 1.0f - powf (smoothing, delta * 10.0f);

    return current + (target - current) * rate;
}

/* Where the eyes of a sitting driver are over the hips: a guess for 1.75 m of height. */
#define EYES_AHEAD 0.06f
#define EYES_UP    0.68f

static LrgEntity3D *
find_below (LrgEntity3D *entity,
            const gchar *name)
{
    g_autoptr(GPtrArray) children = lrg_entity3d_get_children (entity);
    guint                i;

    for (i = 0; i < children->len; i++)
    {
        LrgEntity3D *child = g_ptr_array_index (children, i);
        LrgEntity3D *found;

        if (g_strcmp0 (lrg_entity3d_get_name (child), name) == 0)
            return child;
        found = find_below (child, name);
        if (found != NULL)
            return found;
    }
    return NULL;
}

/* A point of the vehicle in the world: ahead, up and to the right of its origin. */
static void
place (const gfloat *m,
       gfloat        ahead,
       gfloat        up,
       gfloat        right,
       gfloat       *out)
{
    guint k;

    for (k = 0; k < 3; k++)
        out[k] = m[k] * ahead + m[4 + k] * up + m[8 + k] * right + m[12 + k];
}

/*
 * film_entity:
 *
 * The camera for a vehicle that is a body in a level. Its frame is +X ahead, +Y up and
 * +Z to the right; the offsets of the class are right, up and ahead.
 */
static void
film_entity (LrgVehicleCamera *self,
             gfloat            delta)
{
    LrgVehicleCameraPrivate *priv = lrg_vehicle_camera_get_instance_private (self);
    LrgRigidBodyComponent   *body;
    LrgWorld3D              *world = lrg_entity3d_get_world (priv->entity);
    LrgDynamicsWorld        *physics = world != NULL ? lrg_world3d_get_physics (world) : NULL;
    gfloat                   m[16], at[3], look[3], up[3] = { 0.0f, 1.0f, 0.0f }, velocity[3] = { 0.0f, 0.0f, 0.0f };
    gfloat                   along[2], speed, len, turn;
    guint                    id;
    guint                    k;

    lrg_entity3d_get_world_matrix (priv->entity, m);
    body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (priv->entity, LRG_TYPE_RIGID_BODY_COMPONENT);
    id = body != NULL ? lrg_rigid_body_component_get_body_id (body) : G_MAXUINT;
    if (body != NULL)
        lrg_rigid_body_component_get_linear_velocity (body, velocity);
    speed = sqrtf (velocity[0] * velocity[0] + velocity[2] * velocity[2]);

    switch (priv->mode)
    {
    case LRG_VEHICLE_CAMERA_HOOD:
        place (m, priv->hood_offset_z, priv->hood_offset_y, priv->hood_offset_x, at);
        break;
    case LRG_VEHICLE_CAMERA_COCKPIT:
        {
            LrgEntity3D *driver = priv->cockpit_set ? NULL : find_below (priv->entity, "driver");

            if (driver != NULL)
            {
                gfloat seat[16];

                lrg_entity3d_get_world_matrix (driver, seat);
                place (m, EYES_AHEAD, EYES_UP, 0.0f, at);
                for (k = 0; k < 3; k++)
                    at[k] += seat[12 + k] - m[12 + k];
            }
            else
                place (m, priv->cockpit_offset_z, priv->cockpit_offset_y, priv->cockpit_offset_x, at);
        }
        break;
    case LRG_VEHICLE_CAMERA_FREE:
        look[0] = m[12];
        look[1] = m[13] + 1.0f;
        look[2] = m[14];
        at[0] = m[12] + sinf (priv->free_yaw) * cosf (priv->free_pitch) * priv->free_distance;
        at[1] = m[13] + sinf (priv->free_pitch) * priv->free_distance;
        at[2] = m[14] + cosf (priv->free_yaw) * cosf (priv->free_pitch) * priv->free_distance;
        break;
    case LRG_VEHICLE_CAMERA_FOLLOW:
    default:
        /* half where it points, half where it goes once it goes there */
        along[0] = m[0];
        along[1] = m[2];
        len = sqrtf (along[0] * along[0] + along[1] * along[1]);
        if (len > 1e-3f)
        {
            along[0] /= len;
            along[1] /= len;
        }
        if (velocity[0] * along[0] + velocity[2] * along[1] > 0.0f && speed > 0.1f)
        {
            const gfloat share = MIN (speed / 8.0f, 1.0f) / speed;

            along[0] += velocity[0] * share;
            along[1] += velocity[2] * share;
        }
        turn = atan2f (along[1], along[0]);
        if (!priv->settled)
        {
            priv->heading = turn;
            priv->height = m[13];
            priv->settled = TRUE;
        }
        turn = remainderf (turn - priv->heading, 2.0f * (gfloat) G_PI);
        priv->heading += smooth_lerp (0.0f, turn, priv->smoothing, delta);
        priv->height = smooth_lerp (priv->height, m[13], priv->smoothing, delta);
        along[0] = cosf (priv->heading);
        along[1] = sinf (priv->heading);
        len = priv->follow_distance * (1.0f + 0.15f * MIN (speed / 50.0f, 1.0f));
        at[0] = m[12] - along[0] * len;
        at[1] = priv->height + priv->follow_height;
        at[2] = m[14] - along[1] * len;
        len = priv->look_ahead ? priv->look_ahead_distance * MIN (speed / 50.0f, 1.0f) : 0.0f;
        look[0] = m[12] + along[0] * len;
        look[1] = priv->height + 1.0f;
        look[2] = m[14] + along[1] * len;
        break;
    }
    if (priv->mode == LRG_VEHICLE_CAMERA_HOOD || priv->mode == LRG_VEHICLE_CAMERA_COCKPIT)
        for (k = 0; k < 3; k++)
        {
            look[k] = at[k] + m[k] * 50.0f;
            up[k] = m[4 + k];
        }
    else if (physics != NULL)
    {
        /* closer when a wall or a hill is between them */
        const gfloat from[3] = { m[12], m[13] + 1.0f, m[14] };
        const gfloat to[3] = { at[0] - from[0], at[1] - from[1], at[2] - from[2] };
        LrgRayHit    hit;

        if (lrg_dynamics_world_raycast (physics, from, to, 1.0f, G_MAXUINT32, id, &hit))
            for (k = 0; k < 3; k++)
                at[k] = from[k] + to[k] * MAX (hit.fraction * 0.92f, 0.1f);
    }
    lrg_camera3d_set_position_xyz (LRG_CAMERA3D (self), at[0], at[1], at[2]);
    lrg_camera3d_set_target_xyz (LRG_CAMERA3D (self), look[0], look[1], look[2]);
    lrg_camera3d_set_up_xyz (LRG_CAMERA3D (self), up[0], up[1], up[2]);
}

/*
 * lrg_vehicle_camera_real_update:
 *
 * Default implementation of camera update.
 */
static void
lrg_vehicle_camera_real_update (LrgVehicleCamera *self,
                                gfloat            delta)
{
    LrgVehicleCameraPrivate *priv;
    gfloat veh_x, veh_y, veh_z;
    gfloat forward_x, forward_y, forward_z;
    gfloat target_cam_x, target_cam_y, target_cam_z;
    gfloat target_look_x, target_look_y, target_look_z;
    gfloat heading;
    gfloat speed;
    gfloat max_speed;

    priv = lrg_vehicle_camera_get_instance_private (self);

    if (priv->entity != NULL)
    {
        film_entity (self, delta);
        return;
    }
    if (priv->vehicle == NULL)
        return;

    /* Get vehicle state */
    lrg_vehicle_get_position (priv->vehicle, &veh_x, &veh_y, &veh_z);
    lrg_vehicle_get_forward_vector (priv->vehicle, &forward_x, &forward_y, &forward_z);
    heading = lrg_vehicle_get_heading (priv->vehicle);
    speed = lrg_vehicle_get_speed (priv->vehicle);
    max_speed = lrg_vehicle_get_max_speed (priv->vehicle);

    switch (priv->mode)
    {
    case LRG_VEHICLE_CAMERA_FOLLOW:
        {
            gfloat look_ahead_offset;

            /* Calculate camera position behind vehicle */
            target_cam_x = veh_x - forward_x * priv->follow_distance;
            target_cam_y = veh_y + priv->follow_height;
            target_cam_z = veh_z - forward_z * priv->follow_distance;

            /* Look-ahead based on speed */
            look_ahead_offset = 0.0f;
            if (priv->look_ahead && max_speed > 0.0f)
            {
                look_ahead_offset = (speed / max_speed) * priv->look_ahead_distance;
            }

            target_look_x = veh_x + forward_x * look_ahead_offset;
            target_look_y = veh_y + 1.0f; /* Look at roof level */
            target_look_z = veh_z + forward_z * look_ahead_offset;
        }
        break;

    case LRG_VEHICLE_CAMERA_HOOD:
        {
            /* Camera attached to hood, rotates with vehicle */
            gfloat cos_yaw = cosf (heading);
            gfloat sin_yaw = sinf (heading);

            /* Rotate hood offset by vehicle heading */
            target_cam_x = veh_x + priv->hood_offset_x * cos_yaw -
                           priv->hood_offset_z * sin_yaw;
            target_cam_y = veh_y + priv->hood_offset_y;
            target_cam_z = veh_z + priv->hood_offset_x * sin_yaw +
                           priv->hood_offset_z * cos_yaw;

            /* Look ahead in vehicle's forward direction */
            target_look_x = veh_x + forward_x * 50.0f;
            target_look_y = veh_y + 1.0f;
            target_look_z = veh_z + forward_z * 50.0f;
        }
        break;

    case LRG_VEHICLE_CAMERA_COCKPIT:
        {
            /* Camera inside cockpit */
            gfloat cos_yaw = cosf (heading);
            gfloat sin_yaw = sinf (heading);

            /* Rotate cockpit offset by vehicle heading */
            target_cam_x = veh_x + priv->cockpit_offset_x * cos_yaw -
                           priv->cockpit_offset_z * sin_yaw;
            target_cam_y = veh_y + priv->cockpit_offset_y;
            target_cam_z = veh_z + priv->cockpit_offset_x * sin_yaw +
                           priv->cockpit_offset_z * cos_yaw;

            /* Look ahead in vehicle's forward direction */
            target_look_x = veh_x + forward_x * 50.0f;
            target_look_y = veh_y + 1.0f;
            target_look_z = veh_z + forward_z * 50.0f;
        }
        break;

    case LRG_VEHICLE_CAMERA_FREE:
        {
            /* Orbit camera around vehicle */
            gfloat cos_yaw = cosf (priv->free_yaw);
            gfloat sin_yaw = sinf (priv->free_yaw);
            gfloat cos_pitch = cosf (priv->free_pitch);
            gfloat sin_pitch = sinf (priv->free_pitch);

            target_cam_x = veh_x + sin_yaw * cos_pitch * priv->free_distance;
            target_cam_y = veh_y + sin_pitch * priv->free_distance;
            target_cam_z = veh_z + cos_yaw * cos_pitch * priv->free_distance;

            target_look_x = veh_x;
            target_look_y = veh_y + 1.0f;
            target_look_z = veh_z;
        }
        break;

    default:
        return;
    }

    /* Apply smoothing to camera position */
    priv->current_x = smooth_lerp (priv->current_x, target_cam_x, priv->smoothing, delta);
    priv->current_y = smooth_lerp (priv->current_y, target_cam_y, priv->smoothing, delta);
    priv->current_z = smooth_lerp (priv->current_z, target_cam_z, priv->smoothing, delta);

    /* Update base camera */
    lrg_camera3d_set_position_xyz (LRG_CAMERA3D (self),
                                   priv->current_x, priv->current_y, priv->current_z);
    lrg_camera3d_set_target_xyz (LRG_CAMERA3D (self),
                                 target_look_x, target_look_y, target_look_z);
}

/*
 * Public API
 */

LrgVehicleCamera *
lrg_vehicle_camera_new (void)
{
    return g_object_new (LRG_TYPE_VEHICLE_CAMERA, NULL);
}

void
lrg_vehicle_camera_set_vehicle (LrgVehicleCamera *self,
                                LrgVehicle       *vehicle)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));
    g_return_if_fail (vehicle == NULL || LRG_IS_VEHICLE (vehicle));

    priv = lrg_vehicle_camera_get_instance_private (self);

    if (priv->vehicle == vehicle)
        return;

    g_clear_object (&priv->vehicle);
    if (vehicle != NULL)
        priv->vehicle = g_object_ref (vehicle);

    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_VEHICLE]);
}

LrgVehicle *
lrg_vehicle_camera_get_vehicle (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), NULL);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->vehicle;
}

void
lrg_vehicle_camera_set_mode (LrgVehicleCamera     *self,
                             LrgVehicleCameraMode  mode)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    if (priv->mode != mode)
    {
        priv->mode = mode;

        /* Reset free camera when switching to free mode */
        if (mode == LRG_VEHICLE_CAMERA_FREE)
        {
            priv->free_yaw = lrg_vehicle_get_heading (priv->vehicle) + G_PI;
            priv->free_pitch = DEFAULT_FREE_PITCH;
            priv->free_distance = DEFAULT_FREE_DISTANCE;
        }

        g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_MODE]);
    }
}

LrgVehicleCameraMode
lrg_vehicle_camera_get_mode (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), LRG_VEHICLE_CAMERA_FOLLOW);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->mode;
}

void
lrg_vehicle_camera_cycle_mode (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;
    LrgVehicleCameraMode new_mode;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    new_mode = (priv->mode + 1) % 4;
    lrg_vehicle_camera_set_mode (self, new_mode);
}

void
lrg_vehicle_camera_set_follow_distance (LrgVehicleCamera *self,
                                        gfloat            distance)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));
    g_return_if_fail (distance > 0.0f);

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->follow_distance = distance;
}

gfloat
lrg_vehicle_camera_get_follow_distance (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), DEFAULT_FOLLOW_DISTANCE);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->follow_distance;
}

void
lrg_vehicle_camera_set_follow_height (LrgVehicleCamera *self,
                                      gfloat            height)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->follow_height = height;
}

gfloat
lrg_vehicle_camera_get_follow_height (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), DEFAULT_FOLLOW_HEIGHT);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->follow_height;
}

void
lrg_vehicle_camera_set_smoothing (LrgVehicleCamera *self,
                                  gfloat            smoothing)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->smoothing = CLAMP (smoothing, 0.0f, 1.0f);
}

gfloat
lrg_vehicle_camera_get_smoothing (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), DEFAULT_SMOOTHING);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->smoothing;
}

void
lrg_vehicle_camera_set_look_ahead (LrgVehicleCamera *self,
                                   gboolean          enabled)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->look_ahead = enabled;
}

gboolean
lrg_vehicle_camera_get_look_ahead (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), TRUE);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->look_ahead;
}

void
lrg_vehicle_camera_set_look_ahead_distance (LrgVehicleCamera *self,
                                            gfloat            distance)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));
    g_return_if_fail (distance >= 0.0f);

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->look_ahead_distance = distance;
}

gfloat
lrg_vehicle_camera_get_look_ahead_distance (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), DEFAULT_LOOK_AHEAD_DISTANCE);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->look_ahead_distance;
}

void
lrg_vehicle_camera_set_hood_offset (LrgVehicleCamera *self,
                                    gfloat            x,
                                    gfloat            y,
                                    gfloat            z)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->hood_offset_x = x;
    priv->hood_offset_y = y;
    priv->hood_offset_z = z;
}

void
lrg_vehicle_camera_set_cockpit_offset (LrgVehicleCamera *self,
                                       gfloat            x,
                                       gfloat            y,
                                       gfloat            z)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->cockpit_set = TRUE;
    priv->cockpit_offset_x = x;
    priv->cockpit_offset_y = y;
    priv->cockpit_offset_z = z;
}

void
lrg_vehicle_camera_rotate_free (LrgVehicleCamera *self,
                                gfloat            yaw_delta,
                                gfloat            pitch_delta)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->free_yaw += yaw_delta;
    priv->free_pitch += pitch_delta;

    /* Clamp pitch to prevent flipping */
    priv->free_pitch = CLAMP (priv->free_pitch, 0.1f, G_PI / 2.0f - 0.1f);

    /* Keep yaw in range */
    while (priv->free_yaw > G_PI * 2.0f)
        priv->free_yaw -= G_PI * 2.0f;
    while (priv->free_yaw < 0.0f)
        priv->free_yaw += G_PI * 2.0f;
}

void
lrg_vehicle_camera_zoom_free (LrgVehicleCamera *self,
                              gfloat            delta)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));

    priv = lrg_vehicle_camera_get_instance_private (self);

    priv->free_distance -= delta;
    priv->free_distance = CLAMP (priv->free_distance, 3.0f, 50.0f);
}

void
lrg_vehicle_camera_update (LrgVehicleCamera *self,
                           gfloat            delta)
{
    LrgVehicleCameraClass *klass;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));
    g_return_if_fail (delta > 0.0f);

    klass = LRG_VEHICLE_CAMERA_GET_CLASS (self);

    if (klass->update_camera != NULL)
        klass->update_camera (self, delta);
}

void
lrg_vehicle_camera_set_entity (LrgVehicleCamera *self,
                               LrgEntity3D      *entity)
{
    LrgVehicleCameraPrivate *priv;

    g_return_if_fail (LRG_IS_VEHICLE_CAMERA (self));
    g_return_if_fail (entity == NULL || LRG_IS_ENTITY3D (entity));

    priv = lrg_vehicle_camera_get_instance_private (self);

    if (!g_set_weak_pointer (&priv->entity, entity))
        return;
    priv->settled = FALSE;
    /* it may have leaned with a cockpit */
    if (entity == NULL)
        lrg_camera3d_set_up_xyz (LRG_CAMERA3D (self), 0.0f, 1.0f, 0.0f);
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_ENTITY]);
}

LrgEntity3D *
lrg_vehicle_camera_get_entity (LrgVehicleCamera *self)
{
    LrgVehicleCameraPrivate *priv;

    g_return_val_if_fail (LRG_IS_VEHICLE_CAMERA (self), NULL);

    priv = lrg_vehicle_camera_get_instance_private (self);

    return priv->entity;
}
