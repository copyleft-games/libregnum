/* lrg-camera-rig.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCameraRig: the base of the components that move, aim and focus a
 * camera.
 *
 * Any number of rigs sit on a camera entity.  Once per world step, in late
 * update (after the game and the sequence moved everything), they run in
 * the order of their stage: body rigs place the camera (dolly, crane,
 * orbit), aim rigs turn it (framing), lens rigs focus and zoom (focus
 * pull, dolly zoom) and noise rigs shake it (handheld).  What they start
 * from every time is the pose and lens the entity was given by its level,
 * the game or a sequence, never their own last result, so nothing
 * accumulates.
 *
 * Settings are plain #GObject properties, for level files and for
 * #LrgSequence property tracks.  Everything runs on the step's delta, with
 * no clock and no global randomness: the same steps give the same shot.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * LrgCameraRigStage:
 * @LRG_CAMERA_RIG_STAGE_BODY: places the camera
 * @LRG_CAMERA_RIG_STAGE_AIM: turns it
 * @LRG_CAMERA_RIG_STAGE_LENS: focuses and zooms
 * @LRG_CAMERA_RIG_STAGE_NOISE: moves the finished shot
 *
 * When a rig runs.  Rigs of one stage run in the order they were added.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_CAMERA_RIG_STAGE_BODY,
	LRG_CAMERA_RIG_STAGE_AIM,
	LRG_CAMERA_RIG_STAGE_LENS,
	LRG_CAMERA_RIG_STAGE_NOISE
} LrgCameraRigStage;

/**
 * lrg_camera_rig_stage_get_type:
 *
 * Returns: the #GType of #LrgCameraRigStage
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_camera_rig_stage_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CAMERA_RIG_STAGE (lrg_camera_rig_stage_get_type ())

typedef struct _LrgCameraRigPose LrgCameraRigPose;

/**
 * LrgCameraRigPose:
 * @position: the camera in world space
 * @rotation: its world rotation (x, y, z, w); it looks down its -Z
 * @focal_length: focal length in millimetres
 * @picture_height: millimetres of the sensor the picture is tall
 * @aspect: width over height of the picture
 * @focus_distance: distance in focus, world units
 *
 * What the rigs of one entity hand from one to the next.
 *
 * Since: 0.34
 */
struct _LrgCameraRigPose
{
	gfloat position[3];
	gfloat rotation[4];
	gfloat focal_length;
	gfloat picture_height;
	gfloat aspect;
	gfloat focus_distance;
};

#define LRG_TYPE_CAMERA_RIG (lrg_camera_rig_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgCameraRig, lrg_camera_rig, LRG, CAMERA_RIG, LrgComponent)

/**
 * LrgCameraRigClass:
 * @parent_class: the parent class
 * @stage: when the rig runs
 * @apply: changes the pose; @delta is 0 on a first or settling
 *   step
 * @reset: forgets what was remembered from earlier steps (damping,
 *   distance travelled), so the next @apply goes straight to its goal
 *
 * The class structure of #LrgCameraRig.
 *
 * Since: 0.34
 */
struct _LrgCameraRigClass
{
	LrgComponentClass parent_class;

	LrgCameraRigStage stage;

	void (*apply) (LrgCameraRig     *self,
	               LrgEntity3D      *entity,
	               LrgCameraRigPose *pose,
	               gfloat            delta);
	void (*reset) (LrgCameraRig     *self);

	/*< private >*/
	gpointer _reserved[8];
};

/**
 * lrg_camera_rig_get_target:
 * @self: an #LrgCameraRig
 *
 * Returns: (nullable): the GUID or name of the entity the rig works on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_camera_rig_get_target (LrgCameraRig *self);

/**
 * lrg_camera_rig_set_target:
 * @self: an #LrgCameraRig
 * @target: (nullable): the GUID, else the name, of an entity of the rig's
 *   world, or %NULL to work on a point
 * @x: world X added to the target's position, or the point's X
 * @y: the same for Y
 * @z: the same for Z
 *
 * Sets #LrgCameraRig:target and #LrgCameraRig:target-x, -y and -z.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_rig_set_target (LrgCameraRig *self,
                                const gchar  *target,
                                gfloat        x,
                                gfloat        y,
                                gfloat        z);

/**
 * lrg_camera_rig_get_target_position:
 * @self: an #LrgCameraRig
 * @out: (out caller-allocates) (array fixed-size=3): the position
 *
 * Where the target is now, offset included.
 *
 * Returns: %FALSE when a target is named that the world does not have (a
 *   rig then leaves the camera alone)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_camera_rig_get_target_position (LrgCameraRig *self,
                                             gfloat       *out);

/**
 * lrg_camera_rig_find_entity:
 * @self: an #LrgCameraRig
 * @name: (nullable): a GUID, or a name
 *
 * Looks an entity of the rig's world up, by GUID first.
 *
 * Returns: (transfer none) (nullable): the entity
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgEntity3D * lrg_camera_rig_find_entity (LrgCameraRig *self,
                                          const gchar  *name);

/**
 * lrg_camera_rig_get_damping:
 * @self: an #LrgCameraRig
 *
 * Returns: the damping time in seconds
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_camera_rig_get_damping (LrgCameraRig *self);

/**
 * lrg_camera_rig_set_damping:
 * @self: an #LrgCameraRig
 * @seconds: the time constant (0: none): after this long 63 % of the way
 *   to a goal is covered, after three times this long 95 %
 *
 * Sets how lazily the rig follows.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_rig_set_damping (LrgCameraRig *self,
                                 gfloat        seconds);

/**
 * lrg_camera_rig_get_damping_factor:
 * @self: an #LrgCameraRig
 * @delta: seconds since the last step
 *
 * For subclasses: the part of the remaining way to cover in this step, 1 -
 * exp (-@delta / damping).  Two half steps cover what one whole step does.
 *
 * Returns: 0 .. 1, 1 without damping
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_camera_rig_get_damping_factor (LrgCameraRig *self,
                                          gfloat        delta);

/**
 * lrg_camera_rig_get_weight:
 * @self: an #LrgCameraRig
 *
 * Returns: how much of the rig's result is used
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_camera_rig_get_weight (LrgCameraRig *self);

/**
 * lrg_camera_rig_set_weight:
 * @self: an #LrgCameraRig
 * @weight: 0 (the rig changes nothing) .. 1 (all of it)
 *
 * Sets the blend between the pose the rig was given and the one it made.
 * Key it in a sequence to ease a rig in or out.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_rig_set_weight (LrgCameraRig *self,
                                gfloat        weight);

/**
 * lrg_camera_rig_reset:
 * @self: an #LrgCameraRig
 *
 * Forgets damping and travelled distance: the next step snaps to the goal.
 * Call it after teleporting a target.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_rig_reset (LrgCameraRig *self);

/**
 * lrg_camera_rig_update_entity:
 * @entity: a camera entity
 * @delta: seconds since the last step
 *
 * Runs every enabled rig of @entity once, then moves the entity and
 * updates its #LrgPhysicalCamera and #LrgCameraComponent.  Late update
 * does this; call it only for an entity whose world is not stepped.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_rig_update_entity (LrgEntity3D *entity,
                                   gfloat       delta);

/**
 * lrg_camera_rig_solve_aim:
 * @direction: (array fixed-size=3): where the target is, from the camera
 * @view_x: where it should appear: X of a direction in view space whose
 *   depth is 1 (screen position times tan (horizontal field of view / 2))
 * @view_y: the same upward
 * @out_yaw: (out): radians about world Y
 * @out_pitch: (out): radians about the camera's X
 *
 * The level camera rotation (yaw, then pitch, no roll) that shows a target
 * at a given place in the picture.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_rig_solve_aim (const gfloat *direction,
                               gfloat        view_x,
                               gfloat        view_y,
                               gfloat       *out_yaw,
                               gfloat       *out_pitch);

G_END_DECLS
