/* lrg-gait-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-gait.h"
#include "lrg-rig-private.h"

G_BEGIN_DECLS

/* The bones as the last step has them, relative to their parents. */
G_GNUC_INTERNAL
const LrgBonePose * _lrg_gait_get_pose (LrgGait *self);

G_END_DECLS
