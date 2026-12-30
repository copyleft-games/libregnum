/* lrg-editor-server-vehicle-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <json-glib/json-glib.h>

#include "lrg-editor-vehicle-private.h"

G_BEGIN_DECLS

/* The vehicle that "node" names (it, or a part of it); without "node" the one that is
 * selected, or the only one of the level. */
G_GNUC_INTERNAL LrgNode * editor_vehicle_named   (LrgEditor   *editor,
                                                  JsonObject  *params,
                                                  GError     **error);
/* As numbers are said: four digits. */
G_GNUC_INTERNAL gdouble   editor_vehicle_rounded (gdouble      v);

G_END_DECLS
