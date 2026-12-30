/* lrg-editor-server-vehicle-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <json-glib/json-glib.h>

#include "lrg-editor-vehicle-private.h"
#include "../automotive/lrg-crash-test.h"

G_BEGIN_DECLS

/* The vehicle that "node" names (it, or a part of it); without "node" the one that is
 * selected, or the only one of the level. */
G_GNUC_INTERNAL LrgNode * editor_vehicle_named   (LrgEditor   *editor,
                                                  JsonObject  *params,
                                                  GError     **error);
/* As numbers are said: four digits. */
G_GNUC_INTERNAL gdouble   editor_vehicle_rounded (gdouble      v);

/* What "speed" (km/h), "side", "overlap", "from", "into", "mass", "yields", "belted" and
 * "seconds" say; what is absent stays as it is in @setup. */
G_GNUC_INTERNAL gboolean     editor_vehicle_read_crash    (JsonObject         *params,
                                                           LrgCrashTestSetup  *setup,
                                                           GError            **error);
/* What came out, with the curve and what broke. */
G_GNUC_INTERNAL JsonObject * editor_vehicle_crash_to_json (LrgCrashTest       *hall);

G_END_DECLS
