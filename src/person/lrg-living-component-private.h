/* lrg-living-component-private.h - what feet tell somebody with a body
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-living-component.h"

G_BEGIN_DECLS

/* Physics has the body: for @seconds the soles hold with no more than @grip of the load,
 * whatever they are on.  Does nothing while nobody has the body. */
G_GNUC_INTERNAL void _lrg_living_component_set_grip (LrgLivingComponent *self,
                                                     gfloat              grip,
                                                     gfloat              seconds);

G_END_DECLS
