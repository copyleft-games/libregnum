/* lrg-world3d-renderer-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the film renderer needs of LrgWorld3DRenderer.  Internal.
 */

#pragma once

#include "lrg-world3d-renderer.h"

G_BEGIN_DECLS

/*
 * _lrg_world3d_renderer_set_sampling:
 * While on, the views drawn are samples of pictures somebody else averages
 * and exposes: no history between them, no camera shot, lens, shutter or
 * change of the exposure, and the game's own history stays as it is.
 * @plain: the scene is drawn into the target itself, for its depth, without
 * anything done to the picture.
 */
G_GNUC_INTERNAL
void _lrg_world3d_renderer_set_sampling (LrgWorld3DRenderer *self,
                                         gboolean            sampling,
                                         gboolean            plain);

G_END_DECLS
