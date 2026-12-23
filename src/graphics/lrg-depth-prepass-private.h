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

/* Copies the recorded depth into the depth attachment of @fbo, of the same
 * size.  FALSE when there is none or the formats differ.  Leaves the
 * framebuffers bound for reading and drawing. */
G_GNUC_INTERNAL
gboolean _lrg_depth_prepass_copy_depth (LrgDepthPrepass *self,
                                        guint            fbo,
                                        gint             width,
                                        gint             height);

G_END_DECLS
