/* lrg-depth-prepass-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal; not installed, not scanned.
 */

#pragma once

#include "lrg-depth-prepass.h"

G_BEGIN_DECLS

/* The sized internal format (GL_DEPTH_COMPONENT24, ...) of the depth buffer
 * of @fbo, 0 the window's; 0 when it has none or the driver does not say.
 * Leaves @fbo bound for reading. */
G_GNUC_INTERNAL
guint _lrg_depth_format_of (guint fbo);

/* A depth texture of a format of _lrg_depth_format_of(), point sampled and
 * clamped; of the driver's choice when @format is 0. */
G_GNUC_INTERNAL
guint _lrg_depth_texture_new (guint format,
                              gint  width,
                              gint  height);

/* Copies depth between framebuffers of the same size.  A blit is the one
 * way OpenGL ES has, and it wants the same format on both sides.  FALSE when
 * the driver refuses.  Leaves them bound for reading and drawing. */
G_GNUC_INTERNAL
gboolean _lrg_depth_blit (guint from,
                          guint to,
                          gint  width,
                          gint  height);

/* The format of the recorded depth, 0 when unknown. */
G_GNUC_INTERNAL
guint _lrg_depth_prepass_get_format (LrgDepthPrepass *self);

/* Copies the recorded depth into the depth attachment of @fbo, of the same
 * size.  FALSE when there is none or the formats differ; the next recording
 * is then made in the format of @fbo.  Leaves the framebuffers bound for
 * reading and drawing. */
G_GNUC_INTERNAL
gboolean _lrg_depth_prepass_copy_depth (LrgDepthPrepass *self,
                                        guint            fbo,
                                        gint             width,
                                        gint             height);

G_END_DECLS
