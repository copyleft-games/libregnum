/* lrg-walker-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-walker-component.h"

G_BEGIN_DECLS

/* What foot @side has just left goes into the trail of the level, for those who follow it.  @who is
 * the creature that walks, or 0. */
G_GNUC_INTERNAL void _lrg_walker_component_leave_print (LrgWalkerComponent *self,
                                                        guint               side,
                                                        guint               who);

G_END_DECLS
