/* lrg-world3d-frame-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWorld3DFrameRenderer: an #LrgFrameRenderer that draws with
 * #LrgWorld3DRenderer, so a film looks like the game.
 *
 * It renders offscreen, larger than the picture when supersampling, and
 * reads the pixels back.  Depth of field is either the photo mode's
 * post-process blur or real: every sample of the frame looks through
 * another point of the lens.  Needs a window (a hidden one will do).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "lrg-frame-renderer.h"

G_BEGIN_DECLS

/**
 * LrgFrameDof:
 * @LRG_FRAME_DOF_OFF: everything sharp
 * @LRG_FRAME_DOF_POST: #LrgPhotoDof on the finished picture: quick and
 *   smooth with one sample, but it does not see through transparent things
 *   and sharp edges stay sharp in front of a blurred foreground
 * @LRG_FRAME_DOF_LENS: each sample of the frame moves to another point of
 *   the lens; right in every case, with round (or, squeezed, oval)
 *   highlights, and as smooth as the frame has samples (32 or more)
 *
 * How #LrgWorld3DFrameRenderer blurs what is out of focus.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_FRAME_DOF_OFF,
	LRG_FRAME_DOF_POST,
	LRG_FRAME_DOF_LENS
} LrgFrameDof;

/**
 * lrg_frame_dof_get_type:
 *
 * Returns: the #GType of #LrgFrameDof
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_frame_dof_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FRAME_DOF (lrg_frame_dof_get_type ())

#define LRG_TYPE_WORLD3D_FRAME_RENDERER (lrg_world3d_frame_renderer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWorld3DFrameRenderer, lrg_world3d_frame_renderer, LRG, WORLD3D_FRAME_RENDERER, GObject)

/**
 * lrg_world3d_frame_renderer_new:
 * @renderer: (nullable) (transfer none): the renderer to draw with, set up
 *   as the game's (base directory, environment, post stack, flags), or
 *   %NULL for a new one
 *
 * Creates a frame renderer without supersampling, with
 * %LRG_FRAME_DOF_LENS.
 *
 * Returns: (transfer full): a new #LrgWorld3DFrameRenderer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DFrameRenderer * lrg_world3d_frame_renderer_new (LrgWorld3DRenderer *renderer);

/**
 * lrg_world3d_frame_renderer_get_renderer:
 * @self: an #LrgWorld3DFrameRenderer
 *
 * Returns: (transfer none): the renderer it draws with
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgWorld3DRenderer * lrg_world3d_frame_renderer_get_renderer (LrgWorld3DFrameRenderer *self);

/**
 * lrg_world3d_frame_renderer_get_supersampling:
 * @self: an #LrgWorld3DFrameRenderer
 *
 * Returns: the factor each side is drawn larger by
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_world3d_frame_renderer_get_supersampling (LrgWorld3DFrameRenderer *self);

/**
 * lrg_world3d_frame_renderer_set_supersampling:
 * @self: an #LrgWorld3DFrameRenderer
 * @factor: 1 (off) .. 8; 2 draws four times the pixels
 *
 * Draws larger and averages down in linear light.  Takes effect at the
 * next lrg_frame_renderer_begin().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_frame_renderer_set_supersampling (LrgWorld3DFrameRenderer *self,
                                                   guint                    factor);

/**
 * lrg_world3d_frame_renderer_get_dof:
 * @self: an #LrgWorld3DFrameRenderer
 *
 * Returns: how what is out of focus is blurred
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgFrameDof lrg_world3d_frame_renderer_get_dof (LrgWorld3DFrameRenderer *self);

/**
 * lrg_world3d_frame_renderer_set_dof:
 * @self: an #LrgWorld3DFrameRenderer
 * @dof: how to blur
 *
 * Sets the depth of field.  A shot through a pinhole (a camera without an
 * #LrgPhysicalCamera) is sharp whatever this is.  Takes effect at the next
 * lrg_frame_renderer_begin().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_world3d_frame_renderer_set_dof (LrgWorld3DFrameRenderer *self,
                                         LrgFrameDof              dof);

/**
 * lrg_world3d_frame_renderer_get_photo_dof:
 * @self: an #LrgWorld3DFrameRenderer
 *
 * The effect behind %LRG_FRAME_DOF_POST.  The shot sets its lens; only
 * its largest blur (lrg_photo_dof_set_max_blur()) is yours to set.
 *
 * Returns: (transfer none): the effect
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPhotoDof * lrg_world3d_frame_renderer_get_photo_dof (LrgWorld3DFrameRenderer *self);

G_END_DECLS
