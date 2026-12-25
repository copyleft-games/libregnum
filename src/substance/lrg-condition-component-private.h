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

G_END_DECLS
