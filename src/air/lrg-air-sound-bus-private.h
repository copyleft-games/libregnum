/* lrg-air-sound-bus-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-air-sound-bus.h"

G_BEGIN_DECLS

/* Whether a sound would get to anybody: a server and a test need not make any */
G_GNUC_INTERNAL gboolean _lrg_air_sound_bus_is_heard (LrgAirSoundBus *self);

G_END_DECLS
