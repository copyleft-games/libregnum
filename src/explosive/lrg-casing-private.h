/* lrg-casing-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-casing.h"

G_BEGIN_DECLS

/* The larger pieces of @casing fly from @at now.  @body, if it is none of G_MAXUINT, is what they
 * come out of.  Returns how many flew. */
G_GNUC_INTERNAL guint _lrg_casing_throw (LrgWorld3D      *world,
                                         const LrgCasing *casing,
                                         const gchar     *explosive,
                                         gdouble          charge,
                                         const gfloat    *at,
                                         const gfloat    *turn,
                                         guint            body,
                                         gdouble          time,
                                         guint64          seed);

G_END_DECLS
