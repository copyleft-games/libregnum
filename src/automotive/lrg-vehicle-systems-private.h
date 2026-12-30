/* lrg-vehicle-systems-private.h - the switches of vehicles, for the list of all parts
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

/* Tells what they are called and what they mean; the list of parts asks for it. */
G_GNUC_INTERNAL void _lrg_vehicle_systems_know (void);

G_END_DECLS
