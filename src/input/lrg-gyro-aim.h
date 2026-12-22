/* lrg-gyro-aim.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gyro aiming: turns a controller's angular velocity into a camera look
 * delta, with sensitivity, a dead band against drift, a ratchet button
 * and a choice of local or player space.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../lrg-enums.h"
#include "lrg-controller.h"

G_BEGIN_DECLS

#define LRG_TYPE_GYRO_AIM (lrg_gyro_aim_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGyroAim, lrg_gyro_aim, LRG, GYRO_AIM, GObject)

/**
 * LrgGyroAim:
 *
 * Gyro aiming, the way Steam Input's "gyro to mouse" works: the pad's
 * rotation rate times the time it lasted is how far the camera turns.
 * Feed it one #LrgControllerMotion per frame (from
 * lrg_input_steam_controller_get_motion() or #LrgSteamInput) and add the
 * yaw and pitch it returns to the camera.
 *
 * - #LrgGyroAim:sensitivity scales degrees of pad rotation to degrees of
 *   camera rotation (1.0: one to one, "real world" sensitivity).
 * - #LrgGyroAim:dead-band, in degrees per second, swallows the small
 *   rotation of hands at rest and sensor drift; above it the rate is
 *   rescaled so there is no jump.
 * - The ratchet, held (a grip or a trackpad touch is usual), stops the
 *   aim so the player can re-centre the pad, like lifting a mouse.
 * - #LrgGyroAim:space picks the yaw axis (see #LrgGyroAimSpace).
 *
 * Output: yaw positive turns right, pitch positive looks up, in degrees.
 * The sign conventions follow the Linux axes documented on
 * #LrgControllerMotion; #LrgGyroAim:invert-yaw and #LrgGyroAim:invert-pitch
 * flip them for a player who wants it the other way.
 *
 * Since: 0.33
 */

/**
 * lrg_gyro_aim_new:
 *
 * Returns: (transfer full): a new #LrgGyroAim with sensitivity 1.0, a dead
 *   band of 1.0 degree per second, local space and nothing inverted
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgGyroAim * lrg_gyro_aim_new (void);

/**
 * lrg_gyro_aim_apply:
 * @self: an #LrgGyroAim
 * @motion: a motion sample
 * @ratchet: %TRUE while the ratchet button is held (no aim)
 * @dt: the seconds the sample's rate lasted (a frame's time)
 * @yaw: (out) (optional): degrees to turn right
 * @pitch: (out) (optional): degrees to look up
 *
 * The pure step: rate times @dt, through the space, dead band, sensitivity
 * and inversion.  Use it when the motion source has no timestamps (Steam
 * Input) or the game wants its own clock.
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_apply (LrgGyroAim                *self,
                         const LrgControllerMotion *motion,
                         gboolean                   ratchet,
                         gfloat                     dt,
                         gfloat                    *yaw,
                         gfloat                    *pitch);

/**
 * lrg_gyro_aim_update:
 * @self: an #LrgGyroAim
 * @motion: the latest motion sample
 * @ratchet: %TRUE while the ratchet button is held (no aim)
 * @yaw: (out) (optional): degrees to turn right
 * @pitch: (out) (optional): degrees to look up
 *
 * lrg_gyro_aim_apply() with the time since the previous sample, from the
 * samples' timestamps.  The first sample, a sample with the same timestamp
 * as the last (no new data since the last frame), and a gap of more than a
 * quarter second (the pad went quiet) all give no movement.
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_update (LrgGyroAim                *self,
                          const LrgControllerMotion *motion,
                          gboolean                   ratchet,
                          gfloat                    *yaw,
                          gfloat                    *pitch);

/**
 * lrg_gyro_aim_reset:
 * @self: an #LrgGyroAim
 *
 * Forgets the last timestamp, so the next lrg_gyro_aim_update() starts
 * afresh (after a pause menu, a pad swap).
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_reset (LrgGyroAim *self);

/**
 * lrg_gyro_aim_set_sensitivity:
 * @self: an #LrgGyroAim
 * @sensitivity: camera degrees per degree of pad rotation, at least 0
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_set_sensitivity (LrgGyroAim *self,
                                   gfloat      sensitivity);

/**
 * lrg_gyro_aim_get_sensitivity:
 * @self: an #LrgGyroAim
 *
 * Returns: the sensitivity
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_gyro_aim_get_sensitivity (LrgGyroAim *self);

/**
 * lrg_gyro_aim_set_dead_band:
 * @self: an #LrgGyroAim
 * @degrees_per_second: rotation rates below this give no aim, at least 0
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_set_dead_band (LrgGyroAim *self,
                                 gfloat      degrees_per_second);

/**
 * lrg_gyro_aim_get_dead_band:
 * @self: an #LrgGyroAim
 *
 * Returns: the dead band in degrees per second
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_gyro_aim_get_dead_band (LrgGyroAim *self);

/**
 * lrg_gyro_aim_set_space:
 * @self: an #LrgGyroAim
 * @space: the yaw space
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_set_space (LrgGyroAim      *self,
                             LrgGyroAimSpace  space);

/**
 * lrg_gyro_aim_get_space:
 * @self: an #LrgGyroAim
 *
 * Returns: the yaw space
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
LrgGyroAimSpace lrg_gyro_aim_get_space (LrgGyroAim *self);

/**
 * lrg_gyro_aim_set_invert:
 * @self: an #LrgGyroAim
 * @invert_yaw: whether turning the pad right turns the camera left
 * @invert_pitch: whether tilting the pad up looks down
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_set_invert (LrgGyroAim *self,
                              gboolean    invert_yaw,
                              gboolean    invert_pitch);

/**
 * lrg_gyro_aim_get_invert:
 * @self: an #LrgGyroAim
 * @invert_yaw: (out) (optional): whether yaw is inverted
 * @invert_pitch: (out) (optional): whether pitch is inverted
 *
 * Since: 0.33
 */
LRG_AVAILABLE_IN_ALL
void lrg_gyro_aim_get_invert (LrgGyroAim *self,
                              gboolean   *invert_yaw,
                              gboolean   *invert_pitch);

G_END_DECLS
