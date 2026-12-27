/* lrg-environment-private.h - The light of a sky for those who do not draw it
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-environment.h"

G_BEGIN_DECLS

/* Looks at the sky itself when it has changed since its light was summed up, be it by the
 * renderer or here. */
G_GNUC_INTERNAL void _lrg_environment_refresh_light (LrgEnvironment *self);

G_END_DECLS
