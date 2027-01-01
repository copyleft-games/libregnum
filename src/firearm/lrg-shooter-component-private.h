/* lrg-shooter-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-shooter-component.h"

G_BEGIN_DECLS

/* How far the gun is up: 0 held low, 1 with its sights at the eye. */
G_GNUC_INTERNAL
gfloat _lrg_shooter_component_get_high (LrgShooterComponent *self);

G_END_DECLS
