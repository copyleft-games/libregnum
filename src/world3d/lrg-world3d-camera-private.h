/* lrg-world3d-camera-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lrg_world3d_get_active_camera() taken apart, for code that borrows the
 * active camera and has to give back exactly what was there.
 */

#pragma once

#include "lrg-world3d.h"

G_BEGIN_DECLS

/* The camera given to lrg_world3d_set_active_camera(), or NULL */
LrgCamera * _lrg_world3d_get_forced_camera   (LrgWorld3D *self);

/* The registered camera of the highest priority, or NULL */
LrgCamera * _lrg_world3d_get_priority_camera (LrgWorld3D *self);

G_END_DECLS
