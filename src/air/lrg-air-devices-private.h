/* lrg-air-devices-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-devices.h"

G_BEGIN_DECLS

/* Exchanges what a tank holds, for saved games and other machines. */
G_GNUC_INTERNAL void _lrg_air_tank_component_set_content (LrgAirTankComponent *self,
                                                          const LrgAirSample  *air);

G_END_DECLS
