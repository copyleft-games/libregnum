/* lrg-failure-net-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-component.h"
#include "lrg-failure-net.h"
#include "lrg-failure-sheet-private.h"

G_BEGIN_DECLS

/* whether somebody else says what happens in @world */
G_GNUC_INTERNAL
gboolean _lrg_failure_net_is_guest (LrgWorld3D *world);
/* a scar was added to @sheet, the layer @layer of @thing */
G_GNUC_INTERNAL
void _lrg_failure_net_tell (LrgWorld3D        *world,
                            LrgEntity3D       *thing,
                            LrgFailureSheet   *sheet,
                            guint              layer);
/* @thing can have scars from now on: what was heard of it before is played */
G_GNUC_INTERNAL
void _lrg_failure_net_arrived (LrgWorld3D  *world,
                               LrgEntity3D *thing);

G_END_DECLS
