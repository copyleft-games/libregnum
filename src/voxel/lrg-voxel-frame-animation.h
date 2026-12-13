/* lrg-voxel-frame-animation.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelFrameAnimation - plays a model's flipbook frames (MagicaVoxel
 * animation frames, .rvoxel part frames) at a frame rate, meshing each
 * frame once and keeping the meshes.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-model.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_FRAME_ANIMATION (lrg_voxel_frame_animation_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelFrameAnimation, lrg_voxel_frame_animation, LRG, VOXEL_FRAME_ANIMATION, GObject)

/**
 * lrg_voxel_frame_animation_new:
 * @model: the model (referenced)
 *
 * Creates a player at frame 0, 8 frames a second, looping, playing.
 *
 * Returns: (transfer full): a new #LrgVoxelFrameAnimation
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelFrameAnimation *
lrg_voxel_frame_animation_new (LrgVoxelModel *model);

/**
 * lrg_voxel_frame_animation_get_model:
 * @self: an #LrgVoxelFrameAnimation
 *
 * Returns: (transfer none): the model
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_frame_animation_get_model (LrgVoxelFrameAnimation *self);

/**
 * lrg_voxel_frame_animation_set_fps:
 * @self: an #LrgVoxelFrameAnimation
 * @fps: frames per second (> 0)
 *
 * Sets the playback rate.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_frame_animation_set_fps (LrgVoxelFrameAnimation *self,
                                   gfloat                  fps);

/**
 * lrg_voxel_frame_animation_get_fps:
 * @self: an #LrgVoxelFrameAnimation
 *
 * Returns: frames per second
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_frame_animation_get_fps (LrgVoxelFrameAnimation *self);

/**
 * lrg_voxel_frame_animation_set_loop:
 * @self: an #LrgVoxelFrameAnimation
 * @loop: whether playback wraps to frame 0
 *
 * Without looping, playback stops on the last frame.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_frame_animation_set_loop (LrgVoxelFrameAnimation *self,
                                    gboolean                loop);

/**
 * lrg_voxel_frame_animation_set_playing:
 * @self: an #LrgVoxelFrameAnimation
 * @playing: whether update() advances
 *
 * Pauses or resumes.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_frame_animation_set_playing (LrgVoxelFrameAnimation *self,
                                       gboolean                playing);

/**
 * lrg_voxel_frame_animation_is_playing:
 * @self: an #LrgVoxelFrameAnimation
 *
 * Returns: whether it plays (a non-looping player stops at its end)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_frame_animation_is_playing (LrgVoxelFrameAnimation *self);

/**
 * lrg_voxel_frame_animation_update:
 * @self: an #LrgVoxelFrameAnimation
 * @delta: seconds since the last update (>= 0)
 *
 * Advances the time. Deterministic: the frame is floor (time x fps).
 *
 * Returns: %TRUE when the frame changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_frame_animation_update (LrgVoxelFrameAnimation *self,
                                  gfloat                  delta);

/**
 * lrg_voxel_frame_animation_get_frame:
 * @self: an #LrgVoxelFrameAnimation
 *
 * Returns: the current frame
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_frame_animation_get_frame (LrgVoxelFrameAnimation *self);

/**
 * lrg_voxel_frame_animation_set_frame:
 * @self: an #LrgVoxelFrameAnimation
 * @frame: a frame (wrapped into the model's frame count)
 *
 * Jumps to a frame and resets the time to its start.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_frame_animation_set_frame (LrgVoxelFrameAnimation *self,
                                     guint                   frame);

/**
 * lrg_voxel_frame_animation_get_mesh:
 * @self: an #LrgVoxelFrameAnimation
 * @frame: a frame
 * @out_transparent: (out) (optional) (transfer none): its transparent mesh
 *
 * The frame's meshes (lrg_voxel_model_mesh() in model space), built on
 * first use and kept until lrg_voxel_frame_animation_invalidate().
 *
 * Returns: (transfer none): the frame's opaque mesh
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelMeshData *
lrg_voxel_frame_animation_get_mesh (LrgVoxelFrameAnimation  *self,
                                    guint                    frame,
                                    LrgVoxelMeshData       **out_transparent);

/**
 * lrg_voxel_frame_animation_invalidate:
 * @self: an #LrgVoxelFrameAnimation
 *
 * Drops the kept meshes (after editing the model).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_frame_animation_invalidate (LrgVoxelFrameAnimation *self);

G_END_DECLS
