/* lrg-living-effort-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How hard the muscles of a living body work.  Not installed.
 */

#pragma once

#include "lrg-living-body.h"

G_BEGIN_DECLS

/* The muscles over the joint of the part of @bone, 0 limp to 1 all that a healthy one gives;
 * what they gave in the last step.  0 without such a joint. */
G_GNUC_INTERNAL gfloat _lrg_living_body_get_effort (LrgLivingBody *self,
                                                    const gchar   *bone);

G_END_DECLS
