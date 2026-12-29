/* lrg-life-land-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The land of `landscape3d`, which is no body of the physics, for those who stand on it.
 */

#pragma once

#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

G_GNUC_INTERNAL gboolean _lrg_life_land_height (LrgWorld3D *world, gfloat x, gfloat z, gfloat *out_y);

G_END_DECLS
