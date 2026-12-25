/* lrg-condition-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-condition-component.h"

G_BEGIN_DECLS

/* What its condition is written in; NULL while nothing is remembered of it. */
G_GNUC_INTERNAL LrgConditionKinds *_lrg_condition_component_get_kinds (LrgConditionComponent *self);

/* A thing that says what it is made of remembers what happens to it while soaking or decay
 * is on, also without a condition3d of its own: it gets one. */
G_GNUC_INTERNAL void _lrg_condition_component_take_part (LrgEntity3D *entity);

G_END_DECLS
