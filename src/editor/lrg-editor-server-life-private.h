/* lrg-editor-server-life-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include <json-glib/json-glib.h>

#include "lrg-editor-life-private.h"

G_BEGIN_DECLS

/* A creature: @whole with what it senses, remembers and whom it knows, as life.read says
 * it, or in short, as life.info does. */
G_GNUC_INTERNAL JsonObject * editor_life_creature_to_json (const EditorLifeCreature *c,
                                                           gboolean                  whole);

G_END_DECLS
