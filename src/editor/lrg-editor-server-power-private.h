/* lrg-editor-server-power-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <json-glib/json-glib.h>

#include "lrg-editor-power-private.h"

G_BEGIN_DECLS

/* A part and what it does, as power.info and power.read say it. */
G_GNUC_INTERNAL JsonObject * editor_power_part_to_json (const EditorPowerPart *part);

G_END_DECLS
