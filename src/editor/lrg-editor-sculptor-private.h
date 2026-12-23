/* lrg-editor-sculptor-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the scene renderer needs of lrg-editor-sculptor.c.
 */

#pragma once

#include "lrg-editor-sculptor.h"
#include "../world3d/components/lrg-mesh-renderer-component.h"

G_BEGIN_DECLS

/* What draws the sculpt of a node, or NULL when it has none. */
G_GNUC_INTERNAL LrgMeshRendererComponent * editor_sculptor_get_renderer (LrgEditor *editor,
                                                                         LrgNode   *node);

G_END_DECLS
